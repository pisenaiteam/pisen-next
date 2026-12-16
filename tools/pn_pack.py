#!/usr/bin/env python3
"""升级包：打包、签名、核对。格式见 packages/pn_brain/lib/src/ota/pack.dart 开头，签名见 docs/02 §5.2 的 typ 5。

要用带 cryptography 的 Python，IDF 自带的那个就有：
  PY=~/esp/tools-mosaico-v6.1/python_env/idf6.1_py3.11_env/bin/python

  $PY tools/pn_pack.py keygen 私钥.pem              生成一把签名私钥（只有自己能读），打印公钥，填进 sdkconfig.release
  $PY tools/pn_pack.py pub 私钥.pem                 再看一次公钥
  $PY tools/pn_pack.py make -o 0.2.0.pnpk --key 私钥.pem --p4 p4.bin --c6 c6.bin --res-ver 2 [--res assets.bin] [--notes 说明.txt]
  $PY tools/pn_pack.py check 0.2.0.pnpk --pub <公钥>
  $PY tools/pn_pack.py split 0.2.0.pnpk --base https://下载地址/ -o 目录      拆成云端要的清单和三个文件

版本号从固件里读，不用自己填。开发时用 --dev 代替 --key：拿仓库里公开的测试私钥签，只有开发版固件认。
私钥不进仓库，也不要写在命令行里；文件加了密码的话会当场问。
"""
import argparse, getpass, hashlib, json, os, re, struct, sys

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAGIC, PRODUCT = b'PNPK', 'pisen-next'
TARGET = {'p4': 1, 'c6': 2, 'res': 3}                 # docs/02 §5.2
CHIP = {'p4': 0x12, 'c6': 0x0D}                       # IDF esp_app_format.h，固件第 12 字节
NAME = {'p4': 'pisen_next_p4', 'c6': 'pisen_next_c6'}
LIMIT = {'p4': 0x480000, 'c6': 0x1E0000, 'res': 0x300000}      # 两份 partitions.csv
VER = re.compile(r'[0-9A-Za-z][0-9A-Za-z.+_-]{0,23}')
SHA256 = ec.ECDSA(hashes.SHA256())


class Bad(Exception):
    pass


def need(ok, msg):
    if not ok: raise Bad(msg)


def slurp(path):
    with open(path, 'rb') as f: return f.read()


def repo_json(p):
    return json.loads(slurp(os.path.join(ROOT, p)))


# ---------- 固件镜像 ----------
def app_version(target, b):
    """核对这真的是给那颗芯片的、没被截断的固件，返回里面写的版本号。"""
    need(len(b) > 288 and b[0] == 0xE9, f'{target}：不是 ESP 固件')
    chip = struct.unpack_from('<H', b, 12)[0]
    need(chip == CHIP[target], f'{target}：这份固件是给别的芯片的（编号 {chip:#x}）')
    need(b[23] == 1 and hashlib.sha256(b[:-32]).digest() == b[-32:], f'{target}：文件不完整，末尾的校验对不上')
    magic = struct.unpack_from('<I', b, 32)[0]
    need(magic == 0xABCD5432, f'{target}：里面没有版本信息')
    text = lambda at, n: b[at:at + n].split(b'\0')[0].decode('ascii', 'replace')
    need(text(80, 32) == NAME[target], f'{target}：工程名是 {text(80, 32)}，不是 {NAME[target]}')
    v = text(48, 32)
    need(VER.fullmatch(v), f'{target}：版本号 {v!r} 不合规矩（最多 24 个字母、数字和 . + _ -）')
    return v


# ---------- 签名 ----------
def signed_bytes(kid, target, ver, size, sha):
    v = ver.encode('ascii')
    return b'PN1' + bytes([5, kid, TARGET[target], len(v)]) + v + struct.pack('<I', size) + sha


def sign(key, data):
    r, s = utils.decode_dss_signature(key.sign(data, SHA256))
    return r.to_bytes(32, 'big') + s.to_bytes(32, 'big')


def verify(pub, data, sig):
    der = utils.encode_dss_signature(int.from_bytes(sig[:32], 'big'), int.from_bytes(sig[32:], 'big'))
    try: pub.verify(der, data, SHA256); return True
    except InvalidSignature: return False


def pub_hex(key):
    n = key.public_key().public_numbers()
    return f'{n.x:064x}{n.y:064x}'


def load_pub(h):
    need(re.fullmatch(r'[0-9a-fA-F]{128}', h), '公钥要写成 128 个十六进制字')
    try: return ec.EllipticCurvePublicNumbers(int(h[:64], 16), int(h[64:], 16), ec.SECP256R1()).public_key()
    except ValueError: raise Bad('这不是一把有效的公钥')


def dev_keys(kid):
    k = next((k for k in repo_json('protocol/fixtures/sign.json')['keys'] if k['kid'] == kid), None)
    need(k, f'样本里没有编号 {kid} 的测试私钥')
    return ec.derive_private_key(int(k['priv'], 16), ec.SECP256R1())


def load_key(path):
    data = slurp(path)
    try: key = serialization.load_pem_private_key(data, None)
    except TypeError:
        key = serialization.load_pem_private_key(data, getpass.getpass('私钥的密码：').encode())
    need(isinstance(key, ec.EllipticCurvePrivateKey) and isinstance(key.curve, ec.SECP256R1), '私钥要是 P-256 的')
    if os.stat(path).st_mode & 0o077: print(f'注意：{path} 别的用户也能读，改成 chmod 600', file=sys.stderr)
    return key


# ---------- 包 ----------
def read_pack(path):
    f = slurp(path)
    need(f[:4] == MAGIC and len(f) > 8, '这不是升级包')
    n = struct.unpack_from('<I', f, 4)[0]
    need(n <= 64 * 1024 and 8 + n <= len(f), '包不完整')
    head = json.loads(f[8:8 + n].decode('utf-8'))
    at, body = 8 + n, {}
    for p in head['parts']:
        body[p['target']] = f[at:at + p['size']]; at += p['size']
    need(at == len(f), '包的长度和里面写的对不上')
    return head, body


def check_pack(head, body, pub=None):
    need(head['v'] == 1 and head['product'] == PRODUCT, '不是 PISEN Next 的升级包')
    for p in head['parts']:
        t, b = p['target'], body[p['target']]
        need(p['ver'] == head['set'][t], f'{t}：版本和配套表对不上')
        need(0 < len(b) <= LIMIT[t], f'{t}：大小 {len(b)} 放不进去，最多 {LIMIT[t]}')
        need(hashlib.sha256(b).hexdigest() == p['sha256'], f'{t}：内容和校验值对不上')
        if t in CHIP: need(app_version(t, b) == p['ver'], f'{t}：固件里写的版本和包上写的不一样')
        if pub: need(verify(pub, signed_bytes(p['kid'], t, p['ver'], p['size'], bytes.fromhex(p['sha256'])), bytes.fromhex(p['sig'])), f'{t}：签名不对')


def write(path, data):
    """先写旁边再换过去，打到一半断了不会留半个包。"""
    tmp = path + '.tmp'
    with open(tmp, 'wb') as f: f.write(data)
    os.replace(tmp, path)


def cmd_make(a):
    need(a.dev != bool(a.key), '--key 和 --dev 要给、也只能给一个')
    key = dev_keys(a.kid) if a.dev else load_key(a.key)
    body = {t: slurp(p) for t, p in (('p4', a.p4), ('c6', a.c6), ('res', a.res)) if p}
    need(VER.fullmatch(a.res_ver), '--res-ver 不合规矩')
    vers = {'p4': app_version('p4', body['p4']), 'c6': app_version('c6', body['c6']), 'res': a.res_ver}
    v = repo_json('protocol/protocol.json')['version']
    parts = []
    for t, b in body.items():
        sha = hashlib.sha256(b).digest()
        parts.append({'target': t, 'ver': vers[t], 'size': len(b), 'sha256': sha.hex(), 'kid': a.kid,
                      'sig': sign(key, signed_bytes(a.kid, t, vers[t], len(b), sha)).hex()})
    head = {'v': 1, 'product': PRODUCT, 'ver': a.ver or vers['p4'],
            'notes': slurp(a.notes).decode('utf-8').strip() if a.notes else '', 'proto': [v, v], 'set': vers, 'parts': parts}
    check_pack(head, body, key.public_key())
    h = json.dumps(head, ensure_ascii=False, separators=(',', ':')).encode('utf-8')
    write(a.out, MAGIC + struct.pack('<I', len(h)) + h + b''.join(body[p['target']] for p in parts))
    show(a.out, head)
    if a.dev: print('用的是仓库里公开的测试私钥：只有开发版固件认，不能发给别人')


def show(path, head):
    print(f'{path}　{os.path.getsize(path) / 1e6:.2f} MB　版本 {head["ver"]}　协议 {head["proto"]}')
    for p in head['parts']: print(f'  {p["target"]:3}  {p["ver"]:12} {p["size"]:>9} 字节  sha256 {p["sha256"][:16]}…  公钥编号 {p["kid"]}')
    for t in TARGET:
        if t not in {p['target'] for p in head['parts']}: print(f'  {t:3}  没带，背夹上要已经是 {head["set"][t]}')


def cmd_check(a):
    head, body = read_pack(a.file)
    check_pack(head, body, load_pub(a.pub) if a.pub else None)
    show(a.file, head)
    print('签名、校验值、芯片、大小都对' if a.pub else '校验值、芯片、大小都对；没给公钥，签名没验')


def cmd_split(a):
    need(re.match(r'https://[^/@\s]+.*/$', a.base), '下载地址要以 https:// 开头、以 / 结尾')
    head, body = read_pack(a.file)
    check_pack(head, body)
    os.makedirs(a.out, exist_ok=True)
    for p in head['parts']:
        name = f'{p["target"]}-{p["ver"]}-{p["sha256"][:12]}.bin'
        write(os.path.join(a.out, name), body[p['target']])
        p['url'] = a.base + name
    write(os.path.join(a.out, 'manifest.json'), json.dumps(head, ensure_ascii=False, indent=1).encode('utf-8'))
    print(f'清单和 {len(body)} 个文件在 {a.out}')


def cmd_keygen(a):
    key = ec.generate_private_key(ec.SECP256R1())
    pw = getpass.getpass('给私钥设一个密码（直接回车 = 不设）：') if sys.stdin.isatty() else ''
    enc = serialization.BestAvailableEncryption(pw.encode()) if pw else serialization.NoEncryption()
    pem = key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, enc)
    with os.fdopen(os.open(a.file, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), 'wb') as f: f.write(pem)
    print(f'私钥在 {a.file}，备份好：丢了以后发不了升级，漏了谁都能给背夹装固件\n公钥 {pub_hex(key)}')


def main():
    ap = argparse.ArgumentParser(description='PISEN Next 升级包：打包、签名、核对')
    sub = ap.add_subparsers(dest='cmd', required=True)
    m = sub.add_parser('make', help='打包并签名'); m.set_defaults(fn=cmd_make)
    m.add_argument('-o', '--out', required=True); m.add_argument('--p4', required=True); m.add_argument('--c6', required=True)
    m.add_argument('--res', help='字库分区镜像，没改就不带'); m.add_argument('--res-ver', required=True, help='配套的字库版本')
    m.add_argument('--key', help='私钥文件'); m.add_argument('--dev', action='store_true', help='用仓库里的测试私钥')
    m.add_argument('--kid', type=int, default=3, choices=range(1, 255), metavar='公钥编号'); m.add_argument('--ver'); m.add_argument('--notes')
    c = sub.add_parser('check', help='核对一个包'); c.set_defaults(fn=cmd_check); c.add_argument('file'); c.add_argument('--pub')
    s = sub.add_parser('split', help='拆成云端清单'); s.set_defaults(fn=cmd_split)
    s.add_argument('file'); s.add_argument('--base', required=True); s.add_argument('-o', '--out', required=True)
    k = sub.add_parser('keygen', help='生成私钥'); k.set_defaults(fn=cmd_keygen); k.add_argument('file')
    p = sub.add_parser('pub', help='看公钥'); p.set_defaults(fn=lambda a: print(pub_hex(load_key(a.file)))); p.add_argument('file')
    a = ap.parse_args()
    try: a.fn(a)
    except (Bad, OSError, ValueError, KeyError) as e:
        print(f'没做成：{e}', file=sys.stderr); return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
