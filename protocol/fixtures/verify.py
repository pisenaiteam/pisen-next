#!/usr/bin/env python3
"""独立复算这个目录里的样本。样本是 Dart 生成的，这里照 docs/02-协议.md 用 Python 另写一遍来核对。

  python3 -I protocol/fixtures/verify.py

只用标准库；签名和 AES-GCM 要 cryptography 包（ESP-IDF 的 Python 环境里有），没有就跳过并说明。
兼容 Python 3.9。
"""
import binascii
import hashlib
import hmac
import json
import os
import struct
import sys
import zlib

try:
    from cryptography.exceptions import InvalidSignature
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.hazmat.primitives.asymmetric.utils import encode_dss_signature
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM
except ImportError:
    ec = None

HERE = os.path.dirname(os.path.abspath(__file__))
X = bytes.fromhex
count = {}
fails = []


def check(name, ok, what):
    count[name] = count.get(name, 0) + 1
    if not ok:
        fails.append('%s：%s' % (name, what))


def load(name):
    with open(os.path.join(HERE, name), encoding='utf-8') as f:
        return json.load(f)


def H(k, *parts):
    return hmac.new(k, b''.join(parts), hashlib.sha256).digest()


# ---------------------------------------------------------------- crc
def v_crc():
    j = load('crc.json')
    for c in j['crc32']:
        check('crc', zlib.crc32(X(c['hex'])) == c['crc'], c['name'])
    run = 0
    for c in j['crc32_chain']:
        run = zlib.crc32(X(c['hex']), run)
        check('crc', run == c['crc'], 'chain')
    for c in j['crc16']:
        check('crc', binascii.crc_hqx(X(c['hex']), 0xFFFF) == c['crc'], 'crc16 ' + c['name'])


# ---------------------------------------------------------------- 分帧
def slice_(magic, flags, sub, ident, body, mx):
    room, out = mx - 8, []
    parts = [body[i:i + room] for i in range(0, len(body), room)]
    for i, p in enumerate(parts):
        fl = flags | (1 if i == 0 else 0) | (2 if i == len(parts) - 1 else 0)
        out.append(struct.pack('<BBBBHH', magic, 1, fl, sub, ident, len(body)) + p)
    return out


class Parser:
    def __init__(self):
        self.part, self.last, self.bad, self.lost, self.items = {}, {}, 0, 0, []

    def add(self, f):
        if len(f) < 8 or f[1] != 1 or f[0] not in (0x43, 0x56, 0x46):
            self.bad += 1
            return
        magic, _, fl, sub, a, b = struct.unpack('<BBBBHH', f[:8])
        data = f[8:]
        if magic == 0x46:
            self.items.append({'kind': 'file', 'xfer': sub, 'off': a | b << 16, 'last': bool(fl & 2), 'body': data.hex()})
            return
        key = 'ctl' if magic == 0x43 else sub
        cur = self.part.pop(key, None)
        lost = False
        if fl & 1:
            lost = cur is not None
            cur = {'id': a, 'total': b, 'fl': fl, 'buf': b''}
            if b == 0 or b > (8192 if magic == 0x43 else 4096):
                self.bad += 1
                return
        if cur is None or cur['id'] != a or cur['total'] != b or len(cur['buf']) + len(data) > b:
            self.bad += 1
            return
        cur['buf'] += data
        if not fl & 2:
            self.part[key] = cur
            self.bad += lost
            return
        if len(cur['buf']) != b:
            self.bad += 1
            return
        self.bad += lost
        if magic == 0x43:
            self.items.append({'kind': 'ctl', 'id': a, 'ack': bool(cur['fl'] & 4), 'need_ack': bool(cur['fl'] & 8), 'body': cur['buf'].hex()})
            return
        n = 0
        if sub in self.last:
            d = (a - self.last[sub]) % 65536
            if d == 0 or d >= 32768:
                self.bad += 1
                return
            n = d - 1
        self.last[sub] = a
        self.lost += n
        self.items.append({'kind': 'voice', 'stream': sub, 'seq': a, 'lost': n, 'body': cur['buf'].hex()})


def v_frames():
    j = load('frames.json')
    for c in j['slice']:
        body = X(c['body'])
        if c['kind'] == 'ctl':
            got = slice_(0x43, (4 if c['ack'] else 0) | (8 if c['need_ack'] else 0), 0, c['id'], body, c['max_frame'])
        elif c['kind'] == 'voice':
            got = slice_(0x56, 0, c['stream'], c['seq'], body, c['max_frame'])
        else:
            got = [struct.pack('<BBBBI', 0x46, 1, 2 if c['last'] else 0, c['xfer'], c['off']) + body]
        check('frames', [g.hex() for g in got] == c['frames'], 'slice ' + c['name'])
    for c in j['parse']:
        p = Parser()
        for f in c['frames']:
            p.add(X(f))
        check('frames', p.items == c['items'], 'parse ' + c['name'])
        check('frames', (p.bad, p.lost) == (c['bad'], c['lost_voice']), 'parse 计数 %s：%s' % (c['name'], (p.bad, p.lost)))
    for c in j['tcp']:
        b, out = X(''.join(c['chunks'])), []
        while b:
            chan, n = struct.unpack('<BH', b[:3])
            out.append({'chan': chan, 'hex': b[3:3 + n].hex()})
            b = b[3 + n:]
        check('frames', out == c['frames'], 'tcp ' + c['name'])


# ---------------------------------------------------------------- USB
CHANS = {1, 2, 3, 4, 5, 0x10, 0x11, 0x12, 0x13, 0xF0}


def usb_scan(buf, idle):
    """返回 (解出的帧, 剩下的字节, 丢掉的 0x7E 个数)"""
    out, bad = [], 0
    while True:
        i = buf.find(b'\x7e')
        if i < 0:
            return out, b'', bad
        buf = buf[i:]
        n = struct.unpack('<H', buf[2:4])[0] if len(buf) >= 4 else 0
        wrong = (len(buf) >= 2 and buf[1] not in CHANS) or n > 4096
        if not wrong and (len(buf) < 4 or len(buf) < 6 + n):
            if not idle:
                return out, buf, bad
            wrong = True
        if not wrong:
            body, crc = buf[1:4 + n], struct.unpack('<H', buf[4 + n:6 + n])[0]
            if binascii.crc_hqx(body, 0xFFFF) == crc:
                out.append({'chan': body[0], 'hex': body[3:].hex()})
                buf = buf[6 + n:]
                continue
        bad += 1
        buf = buf[1:]


def v_usb():
    j = load('usb.json')
    for c in j['encode']:
        body = struct.pack('<BH', c['chan'], len(X(c['frame']))) + X(c['frame'])
        check('usb', (b'\x7e' + body + struct.pack('<H', binascii.crc_hqx(body, 0xFFFF))).hex() == c['hex'], 'encode')
    for c in j['decode']:
        buf, out, bad = b'', [], 0
        for s in c['steps']:
            o, buf, b = usb_scan(buf + X(s.get('rx', '')), 'idle' in s)
            out += o
            bad += b
        check('usb', out == c['frames'], 'decode ' + c['name'])
        check('usb', bad == c['bad'], 'decode 计数 %s：%d' % (c['name'], bad))


# ---------------------------------------------------------------- 会话、证明
def v_session():
    for c in load('session.json')['cases']:
        k, b, na, nc = (X(c[n]) for n in ('bind_key', 'bind_id', 'n_app', 'n_clip'))
        check('session', H(k, b'app', nc, na, b).hex() == c['app_mac'] == c['auth']['mac'], 'app')
        check('session', H(k, b'clip', na, nc, b).hex() == c['clip_mac'], 'clip')
        check('session', all(w['mac'] != c['app_mac'] for w in c['wrong_app_mac']), 'wrong')


def v_proof():
    j = load('proof.json')
    k, did = X(j['device_key']), j['device_id'].encode()
    for c in j['cases']:
        tail = {'info': X(j['chal']), 'bind': X(j['bind_id']), 'unbind': X(j['bind_id']) + X(j['cmd_id']),
                'cloud': X(j['nonce'])}.get(c['kind'])
        if c['kind'] == 'ended':
            tail = X(j['bind_id']) + struct.pack('<BI', c['why'], c['ctr'])
        msg = c['kind'].encode() + did + tail
        check('proof', msg.hex() == c['msg'] and H(k, msg).hex() == c['mac'], c['kind'])


# ---------------------------------------------------------------- 签名
def v_sign():
    j = load('sign.json')
    keys = {k['kid']: k for k in j['keys']}
    s8 = lambda s: struct.pack('<B', len(s.encode())) + s.encode()
    for c in j['cases']:
        f, t = c['fields'], c['typ']
        b = b'PN1' + struct.pack('<BB', t, c['kid'])
        if t == 5:
            b += struct.pack('<B', f['target']) + s8(f['ver']) + struct.pack('<I', f['size']) + X(f['sha256'])
        else:
            b += s8(f['device_id']) + X(f['bind_id'])
            if t == 1:
                b += X(f['account_tag']) + X(f['chal']) + struct.pack('<II', f['iat'], f['exp']) + s8(f['acct_mask'])
            elif t == 2:
                b += X(f['cmd_id']) + struct.pack('<I', f['iat'])
            else:
                b += X(f['chal']) + X(f['new_bind_id']) + struct.pack('<I', f['iat'])
        check('sign', b.hex() == c['bytes'] and hashlib.sha256(b).hexdigest() == c['sha256'], '字节 ' + c['name'])
        if ec is None:
            continue
        pub = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), b'\x04' + X(keys[c['kid']]['pub']))

        def ok(data, sig):
            try:
                pub.verify(encode_dss_signature(int.from_bytes(sig[:32], 'big'), int.from_bytes(sig[32:], 'big')), data,
                           ec.ECDSA(hashes.SHA256()))
                return True
            except InvalidSignature:
                return False

        sig = X(c['sig'])
        check('sign', ok(b, sig), '验签 ' + c['name'])
        for i in c['flip_bytes']:
            check('sign', not ok(b[:i] + bytes([b[i] ^ 1]) + b[i + 1:], sig), '改内容第 %d 字节还能过' % i)
        for i in c['flip_sig']:
            check('sign', not ok(b, sig[:i] + bytes([sig[i] ^ 1]) + sig[i + 1:]), '改签名第 %d 字节还能过' % i)
    if ec is not None:
        for k in keys.values():
            n = ec.derive_private_key(int(k['priv'], 16), ec.SECP256R1()).public_key().public_numbers()
            check('sign', '%064x%064x' % (n.x, n.y) == k['pub'], '公钥 kid %d' % k['kid'])


# ---------------------------------------------------------------- 局域网
def v_lan():
    j = load('lan.json')
    k, sid, na, nc = (X(j[n]) for n in ('bind_key', 'sid', 'n_app', 'n_clip'))
    keys = {'a2c': H(k, b'lan a2c', sid, na, nc), 'c2a': H(k, b'lan c2a', sid, na, nc)}
    check('lan', keys['a2c'].hex() == j['k_a2c'] and keys['c2a'].hex() == j['k_c2a'], '钥匙')
    if ec is None:
        return
    for r in j['records']:
        plain = bytes([r['chan']]) + X(r['frame'])
        ln = struct.pack('<H', len(plain) + 16)
        got = ln + AESGCM(keys[r['dir']]).encrypt(b'\0' * 4 + struct.pack('<Q', r['n']), plain, ln)
        check('lan', got.hex() == r['record'], '%s 第 %d 条' % (r['dir'], r['n']))
    for r in j['bad_first']:
        b = X(r['record'])
        try:
            AESGCM(keys['a2c']).decrypt(b'\0' * 12, b[2:], b[:2])
            check('lan', False, r['why'])
        except Exception:
            check('lan', True, '')


# ---------------------------------------------------------------- Ogg
def ogg_crc(d):
    c = 0
    for x in d:
        c ^= x << 24
        for _ in range(8):
            c = (c << 1 ^ 0x04C11DB7) & 0xFFFFFFFF if c & 0x80000000 else c << 1
    return c


def demux(d):
    """返回 (包, 最后一个好页的 granule, 有没有结尾标记)。包里含 OpusHead 和 OpusTags。"""
    p, part, out, gran, seq = 0, b'', [], 0, 0
    while d[p:p + 4] == b'OggS' and p + 27 <= len(d):
        typ, g, _, n, crc, nseg = struct.unpack('<xBqIIIB', d[p + 4:p + 27])
        lace = d[p + 27:p + 27 + nseg]
        end = p + 27 + nseg + sum(lace)
        if len(lace) < nseg or end > len(d) or ogg_crc(d[p:p + 22] + b'\0' * 4 + d[p + 26:end]) != crc or n != seq:
            break
        o, gran, seq = p + 27 + nseg, g, seq + 1
        for x in lace:
            part += d[o:o + x]
            o += x
            if x < 255:
                out.append(part)
                part = b''
        p = end
        if typ & 4:
            return out, gran, True
    return out, gran, False


def v_ogg():
    j = load('ogg.json')
    for c in j['crc']:
        check('ogg', ogg_crc(X(c['hex'])) == c['crc'], 'crc')
    for c in j['cases']:
        out, gran, eos = demux(X(c['ogg']))
        want = [p for p in c['packets'] if p]
        head = struct.pack('<8sBBHIhB', b'OpusHead', 1, j['channels'], j['pre_skip'], j['input_rate'], 0, 0)
        v = c['vendor'].encode()
        check('ogg', out[0] == head and out[1] == b'OpusTags' + struct.pack('<I', len(v)) + v + b'\0' * 4, '头 ' + c['name'])
        check('ogg', [p.hex() for p in out[2:]] == want and eos, '包 ' + c['name'])
        check('ogg', gran == c['granule'] == j['pre_skip'] + len(want) * 48 * c['frame_ms'], 'granule ' + c['name'])
    for c in j['broken']:
        out, gran, eos = demux(X(c['ogg']))
        check('ogg', (len(out) - 2, gran, eos) == (c['n_packets'], c['granule'], c['complete']), c['why'])


# ---------------------------------------------------------------- 消息样例：只核对数量和大小，内容由 C、Dart 两边的解码函数核对
def v_messages():
    j, p = load('messages.json'), json.load(open(os.path.join(HERE, '..', 'protocol.json'), encoding='utf-8'))
    check('messages', [o['op'] for o in j['ops']] == [o['op'] for o in p['ops']], '操作不全，重新生成')
    check('messages', [o['type'] for o in j['pushes']] == [o['type'] for o in p['pushes']], '推送不全，重新生成')
    for o in j['ops'] + j['pushes']:
        for k, v in o.items():
            if isinstance(v, dict):
                check('messages', len(json.dumps(v, ensure_ascii=False).encode()) <= 8192, '%s 太大' % k)


for fn in (v_crc, v_frames, v_usb, v_session, v_proof, v_sign, v_lan, v_ogg, v_messages):
    fn()
print('  '.join('%s %d' % kv for kv in count.items()))
if ec is None:
    print('没有 cryptography 包：验签和 AES-GCM 没核对')
for f in fails:
    print('不对 ' + f)
print('%d 处不对' % len(fails) if fails else '全部对得上')
sys.exit(1 if fails else 0)
