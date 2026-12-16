#!/usr/bin/env python3
"""pn_pack.py 的测试。假固件现造，签名拿协议样本核对。跑法：IDF 的 Python -I tools/test_pn_pack.py"""
import hashlib, importlib.util, json, os, struct, subprocess, sys, tempfile, unittest

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('pn_pack', os.path.join(HERE, 'pn_pack.py'))
pk = importlib.util.module_from_spec(spec); spec.loader.exec_module(pk)
FIX = pk.repo_json('protocol/fixtures/sign.json')
PUB3 = next(k['pub'] for k in FIX['keys'] if k['kid'] == 3)


def image(target, ver, n=3000, chip=None, name=None):
    b = bytearray(os.urandom(n))
    b[0:24] = struct.pack('<4BIB3xH2xHH4xB', 0xE9, 1, 2, 0, 0x40000000, 0, pk.CHIP[target] if chip is None else chip, 0, 0xFFFF, 1)[:24].ljust(24, b'\0')
    b[12:14] = struct.pack('<H', pk.CHIP[target] if chip is None else chip); b[23] = 1
    b[32:36] = struct.pack('<I', 0xABCD5432)
    b[48:80] = ver.encode().ljust(32, b'\0'); b[80:112] = (name or pk.NAME[target]).encode().ljust(32, b'\0')
    return bytes(b) + hashlib.sha256(bytes(b)).digest()


class T(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.TemporaryDirectory(); self.addCleanup(self.d.cleanup)
        self.put('p4.bin', image('p4', '0.2.0')); self.put('c6.bin', image('c6', '0.2.1')); self.put('res.bin', b'PNRS' + os.urandom(500))

    def p(self, n): return os.path.join(self.d.name, n)
    def put(self, n, b):
        with open(self.p(n), 'wb') as f: f.write(b)

    def run_(self, *a):
        r = subprocess.run([sys.executable, '-I', os.path.join(HERE, 'pn_pack.py'), *a], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        return r.returncode, r.stdout + r.stderr

    def make(self, *more):
        return self.run_('make', '-o', self.p('a.pnpk'), '--p4', self.p('p4.bin'), '--c6', self.p('c6.bin'), '--res-ver', '2', *more)

    def test_sign_bytes_match_samples(self):
        """要签的字节和样本一字不差，样本里的签名也验得过。"""
        n = 0
        for c in FIX['cases']:
            if c['typ'] != 5: continue
            f = c['fields']; t = {v: k for k, v in pk.TARGET.items()}[f['target']]
            b = pk.signed_bytes(c['kid'], t, f['ver'], f['size'], bytes.fromhex(f['sha256']))
            self.assertEqual(b.hex(), c['bytes'])
            self.assertTrue(pk.verify(pk.load_pub(PUB3), b, bytes.fromhex(c['sig']))); n += 1
        self.assertEqual(n, 3)

    def test_make_and_check(self):
        rc, out = self.make('--dev', '--res', self.p('res.bin')); self.assertEqual(rc, 0, out)
        self.assertIn('测试私钥', out)
        rc, out = self.run_('check', self.p('a.pnpk'), '--pub', PUB3); self.assertEqual(rc, 0, out)
        head, body = pk.read_pack(self.p('a.pnpk'))
        self.assertEqual(head['set'], {'p4': '0.2.0', 'c6': '0.2.1', 'res': '2'})
        self.assertEqual(body['c6'], pk.slurp(self.p('c6.bin')))

    def test_res_left_out(self):
        rc, out = self.make('--dev'); self.assertEqual(rc, 0, out); self.assertIn('背夹上要已经是 2', out)

    def test_refuses(self):
        for what, n, b in (('芯片不对', 'p4.bin', image('p4', '0.2.0', chip=0x0D)), ('截断', 'p4.bin', image('p4', '0.2.0')[:-100]),
                           ('两颗装反', 'p4.bin', image('c6', '0.2.0')), ('工程不对', 'c6.bin', image('c6', '0.2.1', name='hello')),
                           ('版本太长', 'c6.bin', image('c6', '0.2.1-' + 'x' * 25)), ('太大', 'c6.bin', image('c6', '0.2.1', n=0x1E0000))):
            with self.subTest(what):
                old = pk.slurp(self.p(n)); self.put(n, b)
                rc, out = self.make('--dev'); self.assertEqual(rc, 1, what + out); self.assertFalse(os.path.exists(self.p('a.pnpk')))
                self.put(n, old)

    def test_tampered(self):
        self.make('--dev'); good = pk.slurp(self.p('a.pnpk')); n = struct.unpack_from('<I', good, 4)[0]
        for at in (8 + n + 40, len(good) - 40):
            b = bytearray(good); b[at] ^= 1; self.put('b.pnpk', bytes(b))
            self.assertEqual(self.run_('check', self.p('b.pnpk'), '--pub', PUB3)[0], 1)
        self.put('b.pnpk', good[:-1]); self.assertEqual(self.run_('check', self.p('b.pnpk'))[0], 1)
        sig = pk.read_pack(self.p('a.pnpk'))[0]['parts'][0]['sig'].encode()
        self.put('b.pnpk', good.replace(sig, sig[:-1] + (b'0' if sig[-1:] != b'0' else b'1')))
        self.assertEqual(self.run_('check', self.p('b.pnpk'), '--pub', PUB3)[0], 1)

    def test_own_key(self):
        rc, out = self.run_('keygen', self.p('k.pem')); self.assertEqual(rc, 0, out)
        self.assertEqual(os.stat(self.p('k.pem')).st_mode & 0o777, 0o600)
        self.assertNotIn('PRIVATE', out); self.assertEqual(self.run_('keygen', self.p('k.pem'))[0], 1, '不能盖掉已有的私钥')
        pub = self.run_('pub', self.p('k.pem'))[1].strip()
        self.assertEqual(self.make('--key', self.p('k.pem'))[0], 0)
        self.assertEqual(self.run_('check', self.p('a.pnpk'), '--pub', pub)[0], 0)
        self.assertEqual(self.run_('check', self.p('a.pnpk'), '--pub', PUB3)[0], 1)

    def test_split(self):
        self.make('--dev', '--res', self.p('res.bin'))
        self.assertEqual(self.run_('split', self.p('a.pnpk'), '--base', 'http://x/', '-o', self.p('o'))[0], 1)
        rc, out = self.run_('split', self.p('a.pnpk'), '--base', 'https://dl.example.com/fw/', '-o', self.p('o')); self.assertEqual(rc, 0, out)
        m = json.loads(pk.slurp(self.p('o/manifest.json')))
        for x in m['parts']:
            b = pk.slurp(self.p('o/' + x['url'].rsplit('/', 1)[1]))
            self.assertEqual(hashlib.sha256(b).hexdigest(), x['sha256'])


if __name__ == '__main__':
    unittest.main()
