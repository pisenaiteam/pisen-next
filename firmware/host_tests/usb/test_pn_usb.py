#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""tools/pn_usb.py 的自测。对面是内存里的假背夹、假串口，一个真串口都不开。

分帧拿 protocol/fixtures/ 里的样本对，和 C、Dart 两边用的是同一份；发出去的每条操作拿 protocol.json 核一遍。
"""
import collections
import contextlib
import io
import json
import os
import random
import struct
import sys
import tempfile
import threading
import time
import unittest
import zlib

SRC = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(SRC, 'tools'))
import pn_usb as pn                                                     # noqa: E402

real_pyserial = pn.pyserial


def no_serial():
    raise AssertionError('自测不许碰真串口')


pn.pyserial = no_serial


def load(name):
    with open(os.path.join(SRC, 'protocol', name), encoding='utf-8') as f:
        return json.load(f)


def read(path):
    with open(path, 'rb') as f:
        return f.read()


PROTO = load('protocol.json')
OPS = {o['op']: o for o in PROTO['ops']}
PROOF = load('fixtures/proof.json')


# ==================== 假的那一头 ====================

class FakePort:
    """电脑写进来的交给 heard；背夹要说的用 say 塞进来，给了 rng 就随机切碎了再给电脑。"""

    def __init__(self, heard, rng=None):
        self.heard, self.rng, self.buf, self.closed = heard, rng, bytearray(), False
        self.cv = threading.Condition()

    def say(self, data):
        with self.cv:
            self.buf += data
            self.cv.notify()

    @property
    def in_waiting(self):
        return len(self.buf)

    def read(self, n=1):
        with self.cv:
            if not self.buf:
                self.cv.wait(0.01)
            n = min(n, len(self.buf))
            if n and self.rng:
                n = self.rng.randint(1, n)
            out = bytes(self.buf[:n])
            del self.buf[:n]
            return out

    def write(self, data):
        self.heard(bytes(data))
        return len(data)

    def close(self):
        self.closed = True


class Deny(Exception):
    pass


class FakeClip:
    """假背夹。ops 是 {操作名: 函数(请求)}，函数返回 data，或者 (data, 应答发出去以后再做的事)，或者抛 Deny(错误名)。"""

    INFO = {'v': 1, 'id': 'PSN-4E1A-07C2', 'chal': PROOF['chal']}

    def __init__(self, ops=None, seed=None):
        self.port = FakePort(self.on_bytes, None if seed is None else random.Random(seed))
        self.ops, self.outer, self.joiner = ops or {}, pn.Outer(), pn.Joiner()
        self.lc, self.got, self.acks = [], [], []
        self.deaf = 0                       # 接下来这么多条请求装作没收到
        self.waits = 0                      # 设备信息先答这么多次「等一下」

    def say(self, chan, frame):
        self.port.say(pn.wrap(chan, frame))

    def ctl(self, flags, mid, j, frame_max=400):
        for s in pn.slices(flags, mid, json.dumps(j, ensure_ascii=False).encode(), frame_max):
            self.say(pn.CH_CTL_TX, s)

    def push(self, j, mid=0):
        self.ctl(pn.NEED_ACK if mid else 0, mid, j)

    def on_bytes(self, data):
        for chan, f in self.outer.feed(data):
            if chan == pn.CH_LINK:
                self.lc.append(json.loads(f.decode()))
            elif chan == pn.CH_DEV_INFO:
                self.waits -= 1
                self.say(chan, json.dumps({'v': 1, 'st': 'wait'} if self.waits >= 0 else self.INFO).encode())
            elif chan == pn.CH_CTL_RX:
                m = self.joiner.feed(f)
                if m:
                    self.on_msg(m[0], m[1], json.loads(m[2].decode()))

    def on_msg(self, flags, mid, j):
        if flags & pn.RSP:
            self.acks.append((mid, j))
            return
        check_req(j)
        self.got.append((mid, j))
        if self.deaf:
            self.deaf -= 1
            return
        after = None
        try:
            if j['op'] not in self.ops:
                raise Deny('bad_op')
            r = self.ops[j['op']](j)
            if isinstance(r, tuple):
                r, after = r
            r = dict(ok=True, **({'data': r} if r else {}))
        except Deny as e:
            r = {'ok': False, 'error': str(e)}
        if flags & pn.NEED_ACK:
            self.ctl(pn.RSP, mid, r)
        if after:
            after()


def check_req(j):
    """工具发出来的东西和 protocol.json 对得上：有这个操作、USB 上放行、必填的都有、没有多余的字段。"""
    o = OPS[j['op']]
    assert o.get('stage') in ('usb', 'bound_or_usb') or j['op'] in ('xfer_ack', 'xfer_abort') \
        or (j['op'] == 'file_open' and j['src'] == 'crash'), 'USB 上不放行 %s' % j['op']
    names = [f.split(':')[0] for f in o['req']]
    have = set(j) - {'op'}
    assert {n for n in names if not n.endswith('?')} <= have, '%s 缺字段：%s' % (j['op'], have)
    assert have <= {n.rstrip('?') for n in names}, '%s 多字段：%s' % (j['op'], have)


class FakeFile:
    """假背夹里发文件的那一头：没确认的不超过 65536，每个 xfer_ack 都核一遍累计校验（docs/02 第 7 节）。"""

    def __init__(self, data, lose=(), lie=0):
        self.data, self.lose, self.lie = data, set(lose), lie       # lose：这些位置的块丢一次；lie：前几次硬说校验不对
        self.xfer, self.opened, self.most = 40, [], 0

    def open(self, off):
        self.xfer += 1
        self.opened.append(off)
        self.start = self.sent = self.acked = off
        return {'xfer': self.xfer, 'size': len(self.data), 'crc32': zlib.crc32(self.data)}

    def go(self):
        while self.sent < len(self.data) and self.sent - self.acked < pn.WINDOW:
            off, part = self.sent, self.data[self.sent:self.sent + 4000]
            self.sent += len(part)
            if off in self.lose:
                self.lose.remove(off)
                continue
            last = pn.LAST if self.sent == len(self.data) else 0
            self.clip.say(pn.CH_BULK_TX, struct.pack('<BBBBHH', pn.FILE, 1, last, self.xfer, off & 0xFFFF, off >> 16) + part)
        self.most = max(self.most, self.sent - self.acked)

    def ack(self, j):
        if j['xfer'] != self.xfer:
            return None
        crc = zlib.crc32(self.data[self.start:j['off']])
        end = {'type': 'xfer_end', 'xfer': self.xfer, 'ok': True, 'size': len(self.data), 'crc32': crc}
        if j.get('crc32', crc) != crc or (self.lie and j['off']):
            self.lie -= 1
            self.xfer += 1
            return None, lambda: self.clip.push(dict(end, ok=False, err='bad_hash'))
        self.acked = j['off']
        if self.acked == len(self.data):
            return None, lambda: self.clip.push(end)
        return None, self.go


# ==================== 分帧 ====================

class Framing(unittest.TestCase):
    def test_usb_fixture(self):
        fx = load('fixtures/usb.json')
        for c in fx['encode']:
            self.assertEqual(pn.wrap(c['chan'], bytes.fromhex(c['frame'])).hex(), c['hex'])
        for c in fx['decode']:
            o, got = pn.Outer(), []
            for s in c['steps']:
                got += o.idle() if s.get('idle') else o.feed(bytes.fromhex(s['rx']))
            self.assertEqual([(f['chan'], f['hex']) for f in c['frames']], [(k, b.hex()) for k, b in got], c['name'])
            self.assertEqual(c['bad'], o.bad, c['name'])

    def test_frames_fixture(self):
        fx, n = load('fixtures/frames.json'), 0
        for c in fx['slice']:
            if c['kind'] != 'ctl':
                continue
            flags = (pn.RSP if c['ack'] else 0) | (pn.NEED_ACK if c['need_ack'] else 0)
            self.assertEqual([s.hex() for s in pn.slices(flags, c['id'], bytes.fromhex(c['body']), c['max_frame'])], c['frames'], c['name'])
            n += 1
        for c in fx['parse']:
            if any(f[:2] in ('56', '46') for f in c['frames']):         # 语音、文件帧不归这一层
                continue
            j, got = pn.Joiner(), []
            for f in c['frames']:
                m = j.feed(bytes.fromhex(f))
                if m:
                    got.append({'kind': 'ctl', 'id': m[1], 'ack': bool(m[0] & pn.RSP), 'need_ack': bool(m[0] & pn.NEED_ACK), 'body': m[2].hex()})
            self.assertEqual(got, c['items'], c['name'])
            self.assertEqual(j.bad, c['bad'], c['name'])
            n += 1
        self.assertGreater(n, 15)

    def test_random_cuts_and_junk(self):
        """中间夹垃圾、随便怎么切，好帧一个不少、一个不多，顺序不变。"""
        r = random.Random(20261216)
        for _ in range(60):
            sent, wire = [], bytearray()
            for _ in range(r.randint(1, 12)):
                if r.random() < 0.5:
                    wire += bytes(r.choice((0x7E, 0x11, 0x00, r.randrange(256))) for _ in range(r.randint(1, 40)))
                f = (r.choice(sorted(pn.CHANNELS)), bytes(r.randrange(256) for _ in range(r.choice((0, 1, 9, 300, 4096)))))
                sent.append(f)
                wire += pn.wrap(*f)
            o, got, at = pn.Outer(), [], 0
            while at < len(wire):
                n = r.randint(1, 900)
                got += o.feed(bytes(wire[at:at + n]))
                at += n
            self.assertEqual(sent, got + o.idle())

    def test_unknown_channel(self):
        """通道不认识的马上放弃，不等它说的那么多字节，也不往上交。"""
        o = pn.Outer()
        self.assertEqual(o.feed(pn.wrap(0x77, b'abc') + pn.wrap(0x11, b'ok')), [(0x11, b'ok')])
        self.assertEqual(o.feed(b'\x7e\x77\xff\x0f' + pn.wrap(0x11, b'ok')), [(0x11, b'ok')])

    def test_one_bad_bit(self):
        """错一位只丢那一帧。"""
        r = random.Random(7)
        for _ in range(200):
            frames = [(0x11, bytes(r.randrange(256) for _ in range(40))) for _ in range(3)]
            wire = bytearray(b''.join(pn.wrap(*f) for f in frames))
            bit = r.randrange(46 * 8, 92 * 8)                           # 落在第二帧里
            wire[bit // 8] ^= 1 << bit % 8
            o = pn.Outer()
            got = o.feed(bytes(wire)) + o.idle()
            self.assertIn(frames[0], got)
            self.assertIn(frames[2], got)
            self.assertNotIn(frames[1], got)


# ==================== 会话 ====================

class Session(unittest.TestCase):
    def talk(self, ops=None, seed=None, **kw):
        fake = FakeClip(ops, seed)
        for k, v in kw.items():
            setattr(fake, k, v)
        clip = pn.Clip(fake.port)
        clip.RSP_S = 0.15
        self.assertEqual(fake.lc, [{'lc': 'usb'}])                      # 一打开就声明产线会话
        return fake, clip

    def test_ok_empty_and_error(self):
        def deny(j):
            raise Deny('bad_field:ms')
        fake, clip = self.talk({'fac_info': lambda j: {'sn': '序列号' * 300}, 'fac_lock': lambda j: None, 'fac_key': deny}, seed=1)
        self.assertEqual(clip.call('fac_info'), {'sn': '序列号' * 300})    # 应答切成好几片
        self.assertEqual(clip.call('fac_lock'), {})                     # 应答里没有 data
        with self.assertRaises(pn.OpError) as e:
            clip.call('fac_key', key='ai', ms=100)
        self.assertIn('bad_field:ms', str(e.exception))
        self.assertEqual([m for m, _ in fake.got], [1, 2, 3])

    def test_resend_same_id_then_give_up(self):
        fake, clip = self.talk({'fac_info': lambda j: {'sn': 'A'}}, deaf=2)
        self.assertEqual(clip.call('fac_info'), {'sn': 'A'})
        self.assertEqual([m for m, _ in fake.got], [1, 1, 1])
        fake.deaf = 3
        with self.assertRaises(pn.NoAnswer):
            clip.call('fac_info')
        self.assertEqual([m for m, _ in fake.got][3:], [2, 2, 2])

    def test_false_head_before_the_answer(self):
        """杂字节凑成的假帧头说后面有 4095 字节，把真的应答压在下面：停 100 ms 就该放弃它，不用等到重发。"""
        fake, clip = self.talk({'fac_info': lambda j: {'sn': 'A'}})
        clip.RSP_S = 2
        fake.port.say(b'\x7e\x11\xff\x0f')
        self.assertEqual((clip.call('fac_info'), len(fake.got)), ({'sn': 'A'}, 1))

    def test_message_id_skips_zero(self):
        fake, clip = self.talk({'fac_info': lambda j: None})
        clip.mid = 0xFFFE
        clip.call('fac_info')
        clip.call('fac_info')
        self.assertEqual([m for m, _ in fake.got], [0xFFFF, 1])

    def test_push_is_answered_once_delivered_once(self):
        fake, clip = self.talk()
        fake.push({'type': 'evt_batch', 'from': 1, 'items': []}, mid=9)
        fake.push({'type': 'evt_batch', 'from': 1, 'items': []}, mid=9)     # 没听见应答，又发一遍
        fake.push({'type': '没见过的'}, mid=10)
        fake.push({'type': 'diag_item'})                                    # 不要应答的
        got = [clip.push(0.2) for _ in range(4)]
        self.assertEqual([g and g['type'] for g in got], ['evt_batch', '没见过的', 'diag_item', None])
        self.assertEqual(fake.acks, [(9, {'ok': True}), (9, {'ok': True}), (10, {'ok': True})])

    def test_dev_info_waits(self):
        fake, clip = self.talk(waits=2)
        self.assertEqual(clip.dev_info(), fake.INFO)
        fake.waits = 99
        with self.assertRaises(pn.NoAnswer):
            clip.dev_info()

    def test_errors_table_matches_protocol(self):
        self.assertEqual(set(pn.ERRORS), set(PROTO['errors']))
        self.assertEqual(list(pn.SUITES), PROTO['enums']['diag_suite'])
        self.assertEqual(set(pn.STATES), set(PROTO['enums']['diag_st']))


class Files(unittest.TestCase):
    DATA = random.Random(3).getrandbits(8 * 200001).to_bytes(200001, 'little')

    def get(self, ops=None, seed=None, **kw):
        file = FakeFile(self.DATA, **kw)

        def opened(j):
            self.assertEqual((j['src'], j['file']), ('crash', 'last.bin'))
            return file.open(j['off']), file.go                          # 第一块紧跟在应答后面，两样会一起读进来
        fake = FakeClip({'crash_get': lambda j: {'found': True, 'ver': '1.2.3', 'size': len(self.DATA)},
                         'file_open': opened, 'xfer_ack': file.ack, 'xfer_abort': lambda j: None}, seed)
        file.clip = fake
        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, 'dump')
            code, _, err = run(fake, ['crash', '-o', out])
            got = read(out) if os.path.exists(out) else None
        return file, code, got, err

    def test_windowed(self):
        file, code, got, _ = self.get(seed=5)
        self.assertEqual((code, got == self.DATA, file.opened), (0, True, [0]))     # 一次打开就取完，没有重来
        self.assertLessEqual(file.most, pn.WINDOW + 4000)

    def test_lost_blocks_resume(self):
        file, code, got, _ = self.get(lose=(0, 100000))
        self.assertEqual((code, got == self.DATA, file.opened), (0, True, [0, 0, 100000]))

    def test_bad_hash_starts_over(self):
        file, code, got, _ = self.get(lie=1)
        self.assertEqual((code, got == self.DATA, file.opened), (0, True, [0, 0]))

    def test_gives_up(self):
        file, code, got, _ = self.get(lie=99)
        self.assertIn('没取成', code)
        self.assertIsNone(got)

    def test_shot(self):
        """截屏没有 file_open：工具先说 xfer_ack(off=0)，背夹才发。图存成 PNG，拆开看颜色对不对。"""
        w, h = 48, 64
        px = [0xF800, 0x07E0, 0x001F, 0xFFFF] * (w * h // 4)
        file = FakeFile(struct.pack('<%dH' % len(px), *px))

        def shot(j):
            r = file.open(0)
            return {'xfer': r['xfer'], 'w': w, 'h': h, 'size': r['size']}
        fake = FakeClip({'fac_shot': shot, 'xfer_ack': file.ack})
        file.clip = fake
        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, 'a.png')
            self.assertEqual(run(fake, ['fac', 'shot', '-o', out])[0], 0)
            png = read(out)
        self.assertEqual(struct.unpack('>II', png[16:24]), (w, h))
        at, raw = 8, b''
        while at < len(png):
            n, kind = struct.unpack('>I4s', png[at:at + 8])
            self.assertEqual(zlib.crc32(png[at + 4:at + 8 + n]), struct.unpack('>I', png[at + 8 + n:at + 12 + n])[0])
            raw += png[at + 8:at + 8 + n] if kind == b'IDAT' else b''
            at += 12 + n
        row = zlib.decompress(raw)[:1 + w * 3]
        self.assertEqual(row, b'\0' + (b'\xff\0\0' + b'\0\xff\0' + b'\0\0\xff' + b'\xff\xff\xff') * (w // 4))


# ==================== 命令 ====================

def run(fake, argv, log=None, stdin=''):
    """照命令行跑一遍。返回 (退出码或退出时说的话, 标准输出, 标准错误)。"""
    keep = pn.find, pn.open_port, pn.Clip.RSP_S, sys.stdin
    pn.find = lambda a: ('cmd', 'log' if log else None)
    pn.open_port = {'cmd': fake.port, 'log': log and log.port}.get
    pn.Clip.RSP_S = 0.2
    sys.stdin = io.StringIO(stdin)
    out, err = io.StringIO(), io.StringIO()
    try:
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = pn.main(argv)
    except SystemExit as e:
        code = e.code
    finally:
        pn.find, pn.open_port, pn.Clip.RSP_S, sys.stdin = keep
    assert fake.port.closed, '用完没关串口'
    return code, out.getvalue(), err.getvalue()


class Diag(unittest.TestCase):
    """自检：逐项推，要人看的问人，答完才有下一项。"""

    def fake(self):
        def item(i, **kw):
            return {'type': 'diag_item', 'run': 7, 'i': i, 'n': 3, 'item': kw}

        def start(j):
            self.asked = j
            return {'run': 7, 'n': 3}, lambda: [f.push(p) for p in (
                {'type': 'diag_done', 'run': 6, 'pass': 0, 'fail': 9, 'absent': 0, 'skip': 0, 'human': 0, 'ms': 1},    # 上一次的尾巴
                item(0, id='usb.enum', st='running', ask='请用数据线把背夹接到电脑'),
                item(0, id='usb.enum', st='pass', val=480, lo=480, hi=480, unit='Mbps'),
                item(1, id='spk.hear', st='human', ask='听到一声「嘀」了吗？'))]

        def answered(j):
            return None, lambda: rest('pass' if j['ok'] else 'fail')

        def rest(st):
            f.push(item(1, id='spk.hear', st=st, why='喇叭排线没插好'))
            f.push(item(2, id='sd.write', st='fail', val=3.5, lo=8, why='录音盘写得慢', extra='原始读数 3.5'))
            f.push({'type': 'diag_done', 'run': 7, 'pass': 2, 'fail': 1, 'absent': 0, 'skip': 0, 'human': 0, 'ms': 2300}, mid=88)
        f = FakeClip({'diag_start': start, 'diag_human': answered}, seed=2)
        self.rest = rest
        return f

    def test_suite_with_human(self):
        f, asked = self.fake(), []
        keep = pn.run_diag.__defaults__
        pn.run_diag.__defaults__ = (keep[0], lambda c, t: asked.append(t) or True, keep[2])
        try:
            code, out, err = run(f, ['diag', 'quick'])
        finally:
            pn.run_diag.__defaults__ = keep
        self.assertEqual(code, 1)                                       # 有一项没过
        self.assertEqual(self.asked, {'op': 'diag_start', 'suite': 'quick'})
        self.assertIn('听到一声「嘀」了吗？', asked[0])
        self.assertIn({'op': 'diag_human', 'id': 'spk.hear', 'ok': True}, [j for _, j in f.got])
        self.assertIn('过  usb.enum  480 Mbps（要 480–480）', out)
        self.assertIn('没过  sd.write  3.5（要 8–）', out)
        self.assertIn('录音盘写得慢', out)
        self.assertIn('过 2，没过 1，没装 0，跳过 0，要人看 0，用了 2.3 秒', out)
        self.assertIn('请用数据线', err)
        self.assertEqual(f.acks, [(88, {'ok': True})])

    def test_ids_and_json(self):
        f = self.fake()
        start = f.ops['diag_start']
        f.ops['diag_start'] = lambda j: (start(j)[0], lambda: (start(j)[1](), self.rest('skip')))     # 没人答，背夹自己超时往下走
        code, out, err = run(f, ['diag', '--json', 'usb.enum', 'spk.hear', 'sd.write'])
        self.assertEqual((code, self.asked), (1, {'op': 'diag_start', 'ids': ['usb.enum', 'spk.hear', 'sd.write']}))
        lines = [json.loads(x) for x in out.splitlines()]
        self.assertEqual([x['type'] for x in lines], ['diag_item'] * 5 + ['diag_done'])
        self.assertIn('没有人能回答', err)

    def test_stuck(self):
        f = FakeClip({'diag_start': lambda j: {'run': 1, 'n': 5}})
        clip = pn.Clip(f.port)
        with contextlib.redirect_stdout(io.StringIO()), self.assertRaises(pn.NoAnswer):
            pn.run_diag(clip, [], idle_s=0.1)


class Commands(unittest.TestCase):
    INFO = {'device_id': 'PSN-4E1A-07C2', 'sn': 'SN1', 'hw': 'V3', 'mac_c6': '', 'locked': False, 'fw': {}}

    def test_info(self):
        code, out, _ = run(FakeClip({'fac_info': lambda j: self.INFO}), ['info'])
        self.assertEqual((code, json.loads(out)), (0, {'dev_info': FakeClip.INFO, 'fac_info': self.INFO}))

        def denied(j):
            raise Deny('denied')
        code, out, _ = run(FakeClip({'fac_info': denied}), ['info'])        # 锁定以后还能看设备信息
        self.assertEqual(code, 0)
        self.assertIn('denied', json.loads(out)['fac_info'])

    def test_evt_pages(self):
        evts = [{'t': 1700000000 + i, 'up': i, 'n': 'boot.step', 'a': i} for i in range(70)]

        def pull(j):
            items = evts[max(j['since'], 5):][:j['limit']]
            return {'items': items, 'next': max(j['since'], 5) + len(items), 'lost': max(5 - j['since'], 0)}
        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, 'e.jsonl')
            f = FakeClip({'evt_pull': pull})
            code, _, err = run(f, ['evt', '-o', out])
            with open(out, encoding='utf-8') as h:
                self.assertEqual([json.loads(x) for x in h], evts[5:])
        self.assertEqual(code, 0)
        self.assertIn('65 条', err)
        self.assertIn('另有 5 条', err)
        self.assertIn('--since 70', err)
        self.assertEqual([j['since'] for _, j in f.got], [0, 35, 65, 70])
        self.assertEqual(len(run(FakeClip({'evt_pull': pull}), ['evt', '--since', '68'])[1].splitlines()), 2)

    def test_write_never_shows_secret(self):
        secret = PROOF['device_key']                                    # 样本里公开的测试密钥
        good = next(c['mac'] for c in PROOF['cases'] if c['kind'] == 'info')
        f = FakeClip({'fac_write': lambda j: {'info_mac': good}})
        argv = ['fac', 'write', '--id', 'PSN-4E1A-07C2', '--sn', 'SN1', '--hw', 'V3', '--secret-file', '-']
        code, out, err = run(f, argv, stdin=secret.upper() + '\n')
        self.assertEqual(code, 0)
        self.assertEqual(f.got[0][1], {'op': 'fac_write', 'device_id': 'PSN-4E1A-07C2', 'sn': 'SN1', 'hw': 'V3', 'secret': secret})
        self.assertNotIn(secret[:16], (out + err).lower())
        code, out, err = run(FakeClip({'fac_write': lambda j: {'info_mac': 'ab' * 32}}), argv, stdin=secret)
        self.assertIn('核对不上', code)                                 # 背夹存下的不是这把
        self.assertNotIn(secret[:16], code + out + err)
        f = FakeClip()
        code, out, err = run(f, argv, stdin=secret[:-1])
        self.assertIn('64 个', code)
        self.assertNotIn(secret[:16], code + out + err)
        self.assertEqual(f.got, [])

        def refused(j):
            raise Deny('busy')
        code, out, err = run(FakeClip({'fac_write': refused}), argv, stdin=secret)
        self.assertIn('正在忙', code)
        self.assertNotIn(secret[:16], code + out + err)

    def test_lock_needs_yes(self):
        f = FakeClip({'fac_lock': lambda j: None})
        self.assertIn('不能撤销', run(f, ['fac', 'lock'])[0])
        self.assertEqual(f.got, [])
        self.assertEqual(run(f, ['fac', 'lock', '--yes'])[0], 0)
        self.assertEqual(f.got[0][1], {'op': 'fac_lock'})

    def test_key_tap_op(self):
        f = FakeClip({'fac_key': lambda j: None, 'fac_tap': lambda j: None})
        for argv, want in ((['fac', 'key', 'ai'], {'op': 'fac_key', 'key': 'ai', 'ms': 100}),
                           (['fac', 'key', 'left', '1500'], {'op': 'fac_key', 'key': 'left', 'ms': 1500}),
                           (['fac', 'tap', '10', '20'], {'op': 'fac_tap', 'x': 10, 'y': 20}),
                           (['fac', 'tap', '10', '20', '30', '40', '--ms', '200'], {'op': 'fac_tap', 'x': 10, 'y': 20, 'x2': 30, 'y2': 40, 'ms': 200}),
                           (['op', 'fac_key', 'key=right', 'ms=80'], {'op': 'fac_key', 'key': 'right', 'ms': 80})):
            self.assertEqual(run(f, argv)[0], 0, argv)
            self.assertEqual(f.got[-1][1], want)

    def test_op_shows_pushes(self):
        f = FakeClip({})
        f.ops['diag_stop'] = lambda j: (None, lambda: f.push({'type': 'op_done', 'op_id': 3, 'op': 'diag_stop', 'ok': True}, mid=4))
        code, out, _ = run(f, ['op', 'diag_stop', '--wait', '0.2'])
        self.assertEqual((code, json.loads(out.splitlines()[-1])['type']), (0, 'op_done'))

    def test_unplugged(self):
        f = FakeClip()

        def gone(n=1):
            raise OSError('device reports readiness to read but returned no data')
        f.port.read = gone
        self.assertIn('出错了', run(f, ['op', 'fac_info'])[0])

    def test_every_command_in_the_help_parses(self):
        for argv in ('ports', 'info', 'diag', 'diag usb.enum usb.echo', 'evt --since 3 -o a', 'crash -o a', 'fac lock --yes',
                     'fac write --id a --sn b --hw c --secret-file d', 'fac key ai 900', 'fac tap 1 2 3 4 --ms 5', 'fac shot -o a.png',
                     'op fac_info a=1', 'log -o a', '--port x --log-port y info'):
            pn.parser().parse_args(argv.split())
        self.assertEqual(pn.value('3'), 3)
        self.assertIs(pn.value('true'), True)
        self.assertEqual(pn.value('早上好'), '早上好')


# ==================== 日志串口、找串口 ====================

class FakeLog:
    """日志串口的那一头，照 usb_log.c：说 @ECHO，收多少发回多少（hurt 弄坏它），然后等电脑报数，最后接着出日志。"""

    def __init__(self, n, hurt=lambda b: b):
        self.n, self.hurt, self.got, self.report, self.done = n, hurt, bytearray(), b'', threading.Event()
        self.port = FakePort(self.on_bytes)
        self.port.say('I (10) 前一行\r\n\r\n@ECHO {}\r\n'.format(n).encode())

    def on_bytes(self, data):
        if len(self.got) < self.n:
            self.got += data
            if len(self.got) >= self.n:
                self.port.say(self.hurt(bytes(self.got)))
            return
        self.report += data
        if self.report.endswith(b'\n'):
            self.port.say('I (99) 后一行\r\n'.encode())
            self.done.set()


class LogPort(unittest.TestCase):
    def echo(self, n, hurt=lambda b: b):
        far, lines, keep = FakeLog(n, hurt), [], pn.LogPort.STILL_S
        pn.LogPort.STILL_S = 0.2
        try:
            log = pn.LogPort(far.port, lines.append)
            self.assertTrue(far.done.wait(10))
            end = time.monotonic() + 2
            while len(lines) < 3 and time.monotonic() < end:
                time.sleep(0.01)
            log.stop()
        finally:
            pn.LogPort.STILL_S = keep
        self.assertEqual((lines[0], lines[-1]), ('I (10) 前一行', 'I (99) 后一行'))     # 前后的日志都还在
        self.assertTrue(far.port.closed)
        block = pn.echo_block()
        want = (block * (n // len(block) + 1))[:n]
        self.assertEqual(bytes(far.got), want)                          # 发出去的就是约定的花样
        back = hurt(want)
        naive = sum(a != b for a, b in zip(back, want)) + n - min(n, len(back))
        self.assertEqual(far.report, b'%08x\n' % naive)
        return naive

    def test_pattern_matches_firmware(self):
        b = pn.echo_block()                                             # usb_logic.c 的 usb_echo_check，test_usb_logic.c 里核的是同样几个数
        self.assertEqual((len(b), list(b[:8]), b[4092]), (4093, [0, 7, 14, 21, 28, 35, 42, 49], 0x63))

    def test_clean(self):
        self.assertEqual(self.echo(300000), 0)

    def test_flipped(self):
        self.assertEqual(self.echo(50000, lambda b: b[:777] + bytes([b[777] ^ 1]) + b[778:]), 1)

    def test_lost(self):
        self.assertGreater(self.echo(50000, lambda b: b[:30000] + b[30010:]), 10)

    def test_counting_is_fast_enough(self):
        """背夹只等 1 秒。最坏的情形：头上丢一个字节，后面 10 MB 全错位。"""
        want = (pn.echo_block() * 2600)[:10 << 20]
        t0 = time.monotonic()
        self.assertGreater(pn.count_wrong(want[1:], want), 10 << 19)
        self.assertLess(time.monotonic() - t0, 0.8)

    def test_diag_brings_its_own_log_port(self):
        """产线那套里的 10 MB 回传：diag 自己把日志串口也开着。"""
        far = FakeLog(20000)
        f = FakeClip({'diag_start': lambda j: ({'run': 1, 'n': 1}, later)})

        def later():
            threading.Thread(target=lambda: far.done.wait(10) and f.push(
                {'type': 'diag_done', 'run': 1, 'pass': 1, 'fail': 0, 'absent': 0, 'skip': 0, 'human': 0, 'ms': 10}, mid=5), daemon=True).start()
        code, _, err = run(f, ['diag', 'usb.echo'], log=far)
        self.assertEqual((code, far.report), (0, b'00000000\n'))
        self.assertIn('回传 20000 字节，电脑这边数出来错 0', err)


Port = collections.namedtuple('Port', 'device vid pid product serial_number location')


class Finding(unittest.TestCase):
    def test_three_systems(self):
        ours, name = (0x303A, 0x4002), 'PISEN Next'
        mac = [Port('/dev/cu.usbmodemAA3', *ours, name, 'AA', '20-1.4'), Port('/dev/cu.usbmodemAA1', *ours, name, 'AA', '20-1.4'),
               Port('/dev/cu.Bluetooth-Incoming-Port', None, None, None, None, None)]
        self.assertEqual(pn.pick(mac), [('AA', '/dev/cu.usbmodemAA1', '/dev/cu.usbmodemAA3')])
        linux = [Port('/dev/ttyACM0', *ours, name, 'AA', '1-2:1.2'), Port('/dev/ttyACM1', *ours, name, 'AA', '1-2:1.0'),
                 Port('/dev/ttyACM2', *ours, 'ESP32-S3 Sample', 'BB', '1-3:1.0')]
        self.assertEqual(pn.pick(linux), [('AA', '/dev/ttyACM1', '/dev/ttyACM0')])
        win = [Port('COM7', *ours, None, 'AA', '1-5:x.2'), Port('COM9', *ours, None, 'AA', '1-5:x.0'), Port('COM3', *ours, None, 'CC', '1-6:x.0')]
        self.assertEqual(pn.pick(win), [('AA', 'COM9', 'COM7'), ('CC', 'COM3', None)])

    def test_missing_pyserial(self):
        keep = {k: v for k, v in sys.modules.items() if k.split('.')[0] == 'serial'}
        for k in keep:
            del sys.modules[k]
        sys.modules['serial'] = None
        try:
            with self.assertRaises(SystemExit) as e:
                real_pyserial()
        finally:
            del sys.modules['serial']
            sys.modules.update(keep)
        self.assertIn('pip install', e.exception.code)

    def test_none_and_many(self):
        class Ports:
            class tools:
                class list_ports:
                    comports = staticmethod(lambda: found)
        args = pn.parser().parse_args(['info'])
        keep, pn.pyserial = pn.pyserial, lambda: Ports
        try:
            found = []
            with self.assertRaises(SystemExit) as e:
                pn.find(args)
            self.assertIn('没找到背夹', e.exception.code)
            found = [Port('COM%d' % i, 0x303A, 0x4002, None, 'S%d' % i, '1-%d:x.0' % i) for i in range(2)]
            with self.assertRaises(SystemExit) as e:
                pn.find(args)
            self.assertIn('COM1', e.exception.code)
            found = found[:1]
            self.assertEqual(pn.find(args), ('COM0', None))
            self.assertEqual(pn.find(pn.parser().parse_args(['--port', 'x', '--log-port', 'y', 'info'])), ('x', 'y'))
        finally:
            pn.pyserial = keep


if __name__ == '__main__':
    unittest.main()
