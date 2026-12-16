"""simlib.py —— 起一台 pn_sim，当它的手机，当插着它的电脑。只用 Python 标准库（Opus 用 ctypes 叫系统里的 libopus）。"""
import array, atexit, ctypes, hashlib, hmac, http.client, io, json, math, os, re, select, shutil, socket, struct, subprocess, sys, tempfile, termios, time, tty, urllib.parse, wave, zlib

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.realpath(__file__)), "../../.."))
BIN = os.environ.get("PN_SIM_BIN") or os.path.expanduser("~/esp/pisen-next-build/sim/asan/pn_sim")
TMP = os.environ.get("PN_SIM_TMP") or tempfile.gettempdir()
OK, AGAIN, ARG, NOTFOUND, EXIST, IO, NOSPACE, TIMEOUT, CRC, STATE, TOOBIG, LINK = 0, -1, -2, -4, -5, -6, -7, -8, -9, -11, -13, -15


class Sim:
    """一台背夹。with Sim() as s: …；data 不给就用临时目录，用完删掉。"""

    def __init__(self, *args, data=None, onboard=False):
        self.own = data is None
        self.data = data or tempfile.mkdtemp(prefix="pnsim-", dir=TMP)
        self.err = self.data.rstrip("/") + ".err"
        with open(self.err, "ab") as e:
            self.p = subprocess.Popen([BIN, "--data", self.data, "--die-with-parent", *(["--onboard"] if onboard else []), *args], stdout=subprocess.PIPE, stderr=e)
        self.next_ready()
        atexit.register(self.kill)

    def next_ready(self):
        """读下一行 ready：开机、重启、关机以后各有一行。"""
        line = self.p.stdout.readline()
        if not line:
            raise RuntimeError("pn_sim 没起来，退出码 %s：\n%s" % (self.p.wait(), self.stderr()))
        self.r = json.loads(line)
        self.http, self.ble, self.usb = self.r["http"], self.r["ble"], self.r["usb"]
        return self.r

    def stderr(self):
        with open(self.err, errors="replace") as f:
            return f.read()

    def caught(self):
        """检查器（地址、未定义行为、线程）报的第一条，地址翻成函数名和行号；没报过是空串"""
        e = self.stderr()
        i = min((e.find(k) for k in ("Sanitizer", "runtime error:") if k in e), default=-1)
        if i < 0:
            return ""
        e = e[max(0, e.rfind("\n", 0, i)):][:6000]
        a = sorted(set(re.findall(r"pn_sim:\w+\+(0x[0-9a-f]+)\)", e)))
        if a:
            out = subprocess.run(["atos", "-o", BIN, *a], capture_output=True, text=True, timeout=60).stdout.splitlines()
            e = re.sub(r"\(\S*pn_sim:\w+\+(0x[0-9a-f]+)\)", lambda m: dict(zip(a, out)).get(m[1], m[0]), e)
        return e

    # ---------- HTTP ----------
    def raw(self, method, path, body=None, timeout=90):
        c = http.client.HTTPConnection("127.0.0.1", self.http, timeout=timeout)
        try:
            c.request(method, path, body if isinstance(body, (bytes, type(None))) else json.dumps(body).encode())
            r = c.getresponse()
            return r.status, r.read(), dict(r.getheaders())
        finally:
            c.close()

    def get(self, path, **q):
        st, b, _ = self.raw("GET", path + ("?" + urllib.parse.urlencode(q) if q else ""))
        assert st == 200, (path, st, b[:300])
        return json.loads(b)

    def post(self, path, obj=None, want=200, **q):
        st, b, _ = self.raw("POST", path + ("?" + urllib.parse.urlencode(q) if q else ""), {} if obj is None else obj)
        assert want is None or st == want, (path, obj if not isinstance(obj, bytes) else len(obj), st, b[:300])
        return json.loads(b)

    def sim(self, path=""):
        return at(self.get("/state")["sim"], path)

    def model(self, path=""):
        return at(self.get("/state")["model"], path)

    def wait(self, path, ms=5000, must=True, **op):
        st, b, _ = self.raw("GET", "/wait?" + urllib.parse.urlencode(dict(op, path=path, ms=ms)), timeout=ms / 1000 + 60)
        if must:
            assert st == 200, b.decode()
        return json.loads(b).get("value") if st == 200 else None

    def port(self, fn, want=OK, **k):
        r = self.post("/port", dict(k, fn=fn))
        assert want is None or r["r"] == want, (fn, k if len(str(k)) < 300 else "…", r)
        return r

    def stub(self, name):
        return name in self.sim("stubs")

    def buzzed(self):
        """马达一共动过几次"""
        h = self.sim("haptics")
        return h[-1]["n"] + 1 if h else 0

    def log(self, since=0):
        return self.get("/log", since=since)

    # ---------- 常用的几件事 ----------
    def press(self, key, ms=200):
        return self.post("/key", {"key": key, "ms": ms})

    def advance(self, ms, **k):
        return self.post("/time", dict(k, advance_ms=ms))

    def fault(self, part=None, mode=None, **k):
        return self.post("/fault", dict(k, part=part, mode=mode) if part else {"clear": True})

    def power(self, act, **k):
        self.post("/power", dict(k, act=act))
        if act == "cut":
            assert self.p.wait(20) == 0
            return None
        return self.next_ready()

    def stop(self):
        """正常收尾（SIGTERM）。地址检查、线程检查报过什么都算没过。"""
        if self.p.poll() is None:
            self.p.terminate()
        code, e = self.p.wait(60), self.caught()
        assert code == 0 and not e, "退出码 %s\n%s" % (code, e or self.stderr()[-3000:])

    def kill(self):
        if self.p.poll() is None:
            self.p.kill()
            self.p.wait()
        self.p.stdout.close()
        if self.own:
            shutil.rmtree(self.data, ignore_errors=True)
            if os.path.exists(self.err) and not os.path.getsize(self.err):
                os.unlink(self.err)

    def __enter__(self):
        return self

    def __exit__(self, t, *_):
        try:
            if t is None:
                self.stop()
            elif self.caught():                                     # 连不上、等不到，多半是因为它已经倒了：把真正的原因打出来
                print(self.caught(), file=sys.stderr)
        finally:
            self.kill()


def png_rows(b):
    """把 /screen.png 拆成一行一行的像素（8 位 RGB，行首过滤方式都是 0：模拟器自己的写法）"""
    i, d = 8, b""
    while i < len(b):
        n, t = struct.unpack_from(">I4s", b, i)
        if t == b"IHDR":
            w, h, depth, kind = struct.unpack_from(">IIBB", b, i + 8)
        if t == b"IDAT":
            d += b[i + 8:i + 8 + n]
        i += n + 12
    assert (w, h, depth, kind) == (768, 1024, 8, 2)
    d = zlib.decompress(d)
    step = w * 3 + 1
    assert len(d) == step * h and not any(d[::step])
    return [d[y * step + 1:(y + 1) * step] for y in range(h)]


def is_black(b):
    return not any(map(any, png_rows(b)))


def at(o, path):
    for k in path.split(".") if path else []:
        o = (o[int(k)] if isinstance(o, list) else o.get(k)) if o is not None else None
    return o


# ==================== 手机 ====================

DEV_INFO, SIGNED, BIND_REQ, BIND_EVT, BIND_STATE, CTL_RX, CTL_TX, BULK_RX, BULK_TX, LC = 1, 2, 3, 4, 5, 0x10, 0x11, 0x12, 0x13, 0xF0


class Closed(Exception):
    pass


class Phone:
    """TCP 当蓝牙的那一头。收到的帧按通道排在 self.q 里。"""

    def __init__(self, sim, rcvbuf=0):
        self.s = socket.socket()
        if rcvbuf:
            self.s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, rcvbuf)
        self.s.connect(("127.0.0.1", sim.ble))
        self.s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.b, self.q, self.closed, self.mid = b"", {}, False, 0
        self.part, self.pushed = {}, []

    def send(self, chan, data=b""):
        self.s.sendall(struct.pack("<BH", chan, len(data)) + data)

    def pump(self, timeout):
        """收一口。False = 这么久没来东西"""
        if self.closed:
            raise Closed()
        if not select.select([self.s], [], [], timeout)[0]:
            return False
        try:
            d = self.s.recv(65536)
        except ConnectionResetError:
            d = b""
        if not d:
            self.closed = True
            raise Closed()
        self.b += d
        self.split()
        return True

    def split(self):
        while len(self.b) >= 3 and len(self.b) >= 3 + (n := struct.unpack_from("<H", self.b, 1)[0]):
            self.q.setdefault(self.b[0], []).append(self.b[3:3 + n])
            self.b = self.b[3 + n:]

    def recv(self, chan, timeout=5):
        end = time.monotonic() + timeout
        while not self.q.get(chan):
            left = end - time.monotonic()
            if left <= 0 or not self.pump(left):
                raise TimeoutError("通道 %02x 没来东西" % chan)
        return self.q[chan].pop(0)

    def wait_closed(self, timeout=5):
        end = time.monotonic() + timeout
        try:
            while time.monotonic() < end:
                self.pump(max(0, end - time.monotonic()))
        except Closed:
            return True
        return False

    def lc(self, **o):
        self.send(LC, json.dumps(o).encode())

    def lc_recv(self, timeout=5):
        return json.loads(self.recv(LC, timeout))

    def read(self, chan):
        """读 dev_info、bind_state。背夹还没准备好就照 App 的办法：200 毫秒后重读，最多 10 次"""
        for _ in range(10):
            self.send(chan)
            d = self.recv(chan)
            while d[:1] != b"{":                                                        # 主动通知走同一个通道，带控制帧头
                d = self.recv(chan)
            o = json.loads(d)
            if o["st"] != "wait":
                return o
            time.sleep(0.2)
        return o

    def pair(self, s, yes="key"):
        """走完蓝牙配对。背夹那边的「一样」：管绑定的模块是真的就按左键，还没写就由模拟器自己点；yes="port" = 越过屏幕直接答应"""
        real = not s.stub("bind")
        self.lc(lc="pair")
        n = self.lc_recv()
        assert n["lc"] == "num", n
        if real and yes == "key":
            s.wait("model.pair.code", eq="%06d" % n["code"])
            s.press("left", 60)
        elif real:
            s.port("radio.numcmp", conn=0, ok=True)
        self.lc(lc="num_ok", ok=True)
        r = self.lc_recv()
        assert r.get("ok"), r
        self.ltk = r["ltk"]
        return n["code"]

    def bind(self, s, kid=1, acct="138****6688", name="iPhone 测试"):
        """第一次绑定：令牌 → 提交（docs/02 §5）。签名用 protocol/fixtures 里公开的测试钥匙"""
        i = self.info = self.read(DEV_INFO)
        priv, pub = test_key(kid)
        self.bid, self.key = os.urandom(16), os.urandom(32)
        iat, me = s.sim("epoch_ms") // 1000, acct.encode()
        t = b"PN1" + bytes([1, kid, len(i["id"])]) + i["id"].encode() + self.bid + os.urandom(8) + bytes.fromhex(i["chal"]) + struct.pack("<II", iat, iat + 300) + bytes([len(me)]) + me
        q = {"t": t.hex(), "s": sign(priv, t).hex(), "k": self.key.hex(), "pid": "sim-phone", "pn": name}
        if kid == 255:
            q["pub"] = pub
        self.ctl(q, chan=BIND_REQ, want=False)
        r = self.msg(BIND_EVT)[2]
        if r["code"] != "OK":
            return r
        assert r["op"] == "bind" and r["bid"] == self.bid.hex(), r
        self.ctl({"commit": self.bid.hex()}, chan=BIND_REQ, want=False)
        return self.msg(BIND_EVT)[2]

    def open(self, platform="ios"):
        """开场：hello → auth → time_set（docs/02 §4）"""
        self.n_app = n_app = os.urandom(16)
        h = self.ask(op="hello", n_app=n_app.hex(), proto=1, app_ver="sim", platform=platform)
        self.n_clip = n_clip = bytes.fromhex(h["data"]["n_clip"])
        mac = lambda who, a, b: hmac.new(self.key, who + a + b + self.bid, hashlib.sha256).hexdigest()
        a = self.ask(op="auth", mac=mac(b"app", n_clip, n_app))
        if a["ok"]:
            assert a["data"]["mac"] == mac(b"clip", n_app, n_clip), "背夹的证明不对"
            self.ask(op="time_set", epoch_ms=int(time.time() * 1000), tz_min=480)
        return a

    def join(self, s, platform="ios"):
        """从没见过到会话开好。绑定模块还没写时只配对"""
        self.pair(s)
        if s.stub("bind"):
            return self
        r = self.bind(s)
        assert r["code"] == "OK", r
        r = self.open(platform)
        assert r["ok"], r
        return self

    def back(self, s, old, platform="ios"):
        """断了再连回来：拿旧钥匙，不用人管"""
        r = self.resume(old.ltk)
        assert r["ok"], r
        self.ltk = old.ltk
        if not s.stub("bind"):
            self.bid, self.key = old.bid, old.key
            r = self.open(platform)
            assert r["ok"], r
        return self

    def resume(self, ltk):
        self.lc(lc="resume", ltk=ltk)
        return self.lc_recv()

    # ---------- 控制消息：8 字节头切片（docs/02 §2） ----------
    def ctl(self, obj, chan=CTL_RX, mtu=244, want=True):
        """发一条，want = 要应答。返回消息号"""
        self.mid = self.mid % 65535 + 1 if want else 0
        d = json.dumps(obj, ensure_ascii=False).encode()
        step, i = mtu - 8, 0
        while i < len(d) or i == 0:
            last = i + step >= len(d)
            self.send(chan, struct.pack("<BBBBHH", 0x43, 1, (i == 0) | last << 1 | want << 3, 0, self.mid, len(d)) + d[i:i + step])
            i += step
        return self.mid

    def msg(self, chan=CTL_TX, timeout=5):
        """收一条拼好的控制消息：(标志, 消息号, 内容)"""
        while True:
            f = self.recv(chan, timeout)
            m, v, flags, _, mid, n = struct.unpack_from("<BBBBHH", f)
            assert m == 0x43 and v == 1, f[:8]
            p = b"" if flags & 1 else self.part.get(chan, b"")
            p += f[8:]
            self.part[chan] = p
            if flags & 2:
                assert len(p) == n, (len(p), n)
                return flags, mid, json.loads(p)

    def got(self, timeout=5):
        """收一条，该应的先应了：(标志, 消息号, 内容)。背夹推来的存进 self.pushed"""
        flags, m, o = self.msg(timeout=timeout)
        if flags & 8:
            d = b'{"ok":true}'
            self.send(CTL_RX, struct.pack("<BBBBHH", 0x43, 1, 1 | 2 | 4, 0, m, len(d)) + d)
        if not flags & 4:
            self.pushed.append(o)
        return flags, m, o

    def ask(self, timeout=5, **op):
        """发一个 op，等它的应答"""
        mid, end = self.ctl(op), time.monotonic() + timeout
        while True:
            flags, m, o = self.got(max(0, end - time.monotonic()))
            if flags & 4 and m == mid:
                return o

    def push(self, kind, timeout=5, **want):
        """等背夹推来一条 type=kind、字段都对得上的。收过的也算，拿走就没了"""
        end = time.monotonic() + timeout
        while True:
            for i, o in enumerate(self.pushed):
                if o.get("type") == kind and all(o.get(k) == v for k, v in want.items()):
                    return self.pushed.pop(i)
            self.got(max(0, end - time.monotonic()))

    # ---------- 大数据通道：声音和文件（docs/02 §2、§7） ----------
    def say(self, stream, pkts):
        """往背夹送声音：要放的回复"""
        for i, k in enumerate(pkts):
            self.send(BULK_RX, struct.pack("<BBBBHH", 0x56, 1, 3, stream, i, len(k)) + k)

    def heard(self, stream, n, timeout=3):
        """背夹送来的某一路声音，收齐 n 个 Opus 包。大数据和控制是两个通道，ai_end 可能先到（docs/02 §16）；蓝牙上不该丢，序号断了就算错"""
        out, end = [b""], time.monotonic() + timeout
        while len(out) <= n:
            q = self.q.setdefault(BULK_TX, [])
            i = next((i for i, f in enumerate(q) if f[0] == 0x56 and f[3] == stream), None)
            if i is None:
                if not self.pump(max(0, end - time.monotonic())):
                    raise TimeoutError("这一路声音该有 %d 包，只来了 %d 包" % (n, len(out) - 1))
                continue
            f = q.pop(i)
            seq, size = struct.unpack_from("<HH", f, 4)
            assert seq == len(out) - 1, (seq, len(out) - 1)
            out[-1] += f[8:]
            if f[2] & 2:
                assert len(out[-1]) == size, (len(out[-1]), size)
                out.append(b"")
        return out[:-1]

    def fetch(self, src, id, file, off=0, until=None, timeout=20):
        """从背夹取一个文件：每收满半个窗口确认一次。until(收了多少) 每收一块叫一次，回真就不收了。返回 (这次收到的, 整个多大)"""
        r = self.ask(op="file_open", src=src, id=id, file=file, off=off)
        assert r["ok"], r
        x, size, got, said = r["data"]["xfer"], r["data"]["size"], b"", 0
        while off + len(got) < size:
            if until and until(len(got)):
                return got, size
            f = self.recv(BULK_TX, timeout)
            if f[0] != 0x46 or f[3] != x:
                continue
            assert struct.unpack_from("<I", f, 4)[0] == off + len(got), "位置不对"
            got += f[8:]
            if len(got) - said >= 32768 or off + len(got) == size:
                said = len(got)
                assert self.ask(op="xfer_ack", xfer=x, off=off + said, crc32=zlib.crc32(got))["ok"]
        e = self.push("xfer_end", xfer=x)
        assert e["ok"] and e["crc32"] == zlib.crc32(got), e
        return got, size

    def put(self, xfer, data, off=0, until=None):
        """往背夹送一个文件（升级包）：没确认的不超过一个窗口。until(确认到哪了) 每确认一次叫一次，回真就不送了"""
        at = done = off
        while done < len(data) and not (until and until(done)):
            while at < min(len(data), done + 65536):
                k = data[at:at + 236]
                self.send(BULK_RX, struct.pack("<BBBBI", 0x46, 1, 2 * (at + len(k) == len(data)), xfer, at) + k)
                at += len(k)
            a = self.push("xfer_ack", timeout=20, xfer=xfer)
            assert a["crc32"] == zlib.crc32(data[off:a["off"]]), a
            done = a["off"]

    def close(self):
        self.s.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


# ==================== 局域网直连 ====================

_ssl = None


def gcm(key, n, aad, data, tag=None):
    """AES-256-GCM，随机数 = 4 字节 0 ‖ u64 n。tag 为空 = 加密，返回密文 + 标签；给了就是解密"""
    global _ssl
    if not _ssl:
        _ssl = ctypes.CDLL(os.environ.get("PN_SIM_CRYPTO", "/opt/homebrew/opt/openssl@3/lib/libcrypto.dylib"))
        P, B, I = ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int
        for f, res, arg in (("EVP_CIPHER_CTX_new", P, ()), ("EVP_CIPHER_CTX_free", None, (P,)), ("EVP_aes_256_gcm", P, ()), ("EVP_CipherInit_ex", I, (P, P, P, B, B, I)),
                            ("EVP_CipherUpdate", I, (P, P, P, B, I)), ("EVP_CipherFinal_ex", I, (P, P, P)), ("EVP_CIPHER_CTX_ctrl", I, (P, I, I, P))):
            getattr(_ssl, f).restype, getattr(_ssl, f).argtypes = res, arg
    x, k, out = _ssl.EVP_CIPHER_CTX_new(), ctypes.c_int(), ctypes.create_string_buffer(len(data) + 16)
    try:
        assert _ssl.EVP_CipherInit_ex(x, _ssl.EVP_aes_256_gcm(), None, key, struct.pack("<IQ", 0, n), int(tag is None))
        _ssl.EVP_CipherUpdate(x, None, ctypes.byref(k), aad, len(aad))
        _ssl.EVP_CipherUpdate(x, out, ctypes.byref(k), data, len(data))
        if tag is not None:
            _ssl.EVP_CIPHER_CTX_ctrl(x, 0x11, 16, ctypes.create_string_buffer(tag, 16))
        assert _ssl.EVP_CipherFinal_ex(x, ctypes.create_string_buffer(16), ctypes.byref(k)), "标签不对"
        if tag is not None:
            return out.raw[:len(data)]
        t = ctypes.create_string_buffer(16)
        _ssl.EVP_CIPHER_CTX_ctrl(x, 0x10, 16, t)
        return out.raw[:len(data)] + t.raw
    finally:
        _ssl.EVP_CIPHER_CTX_free(x)


class Lan(Phone):
    """docs/02 §8。phone 是开好会话的那部，r 是 lan_open 回的 data"""

    def __init__(self, phone, r):
        self.s = socket.create_connection((r["ip"], r["port"]))
        self.b, self.q, self.closed, self.mid, self.part, self.pushed = b"", {}, False, 0, {}, []
        self.main = phone
        self.k = [hmac.new(phone.key, d + bytes.fromhex(r["sid"]) + phone.n_app + phone.n_clip, hashlib.sha256).digest() for d in (b"lan a2c", b"lan c2a")]
        self.n = [0, 0]
        self.lc(lc="lan")

    def push(self, kind, timeout=5, **want):
        """声音和文件优先走这条，推送还是走蓝牙；蓝牙断了才走这条"""
        away = self.main.closed or self.main.s.fileno() < 0
        return super().push(kind, timeout, **want) if away else self.main.push(kind, timeout, **want)

    def send(self, chan, data=b""):
        n = struct.pack("<H", len(data) + 17)
        self.s.sendall(n + gcm(self.k[0], self.n[0], n, bytes([chan]) + data))
        self.n[0] += 1

    def split(self):
        while len(self.b) >= 2 and len(self.b) >= 2 + (n := struct.unpack_from("<H", self.b)[0]):
            p = gcm(self.k[1], self.n[1], self.b[:2], self.b[2:n - 14], self.b[n - 14:n + 2])
            self.n[1] += 1
            self.q.setdefault(p[0], []).append(p[1:])
            self.b = self.b[n + 2:]


# ==================== 测试用的签名：P-256，只给 protocol/fixtures 里公开的测试钥匙用 ====================

P = 2 ** 256 - 2 ** 224 + 2 ** 192 + 2 ** 96 - 1
N = 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551
G = (0x6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296, 0x4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5)


def _add(a, b):
    if not a or not b:
        return a or b
    if a[0] == b[0] and (a[1] + b[1]) % P == 0:
        return None
    m = (3 * (a[0] * a[0] - 1) * pow(2 * a[1], -1, P) if a == b else (b[1] - a[1]) * pow(b[0] - a[0], -1, P)) % P
    x = (m * m - a[0] - b[0]) % P
    return x, (m * (a[0] - x) - a[1]) % P


def sign(priv, msg):
    h, d = int.from_bytes(hashlib.sha256(msg).digest(), "big"), int(priv, 16)
    k, q, r = int.from_bytes(os.urandom(32), "big") % (N - 1) + 1, G, None
    for i in range(256):
        if k >> i & 1:
            r = _add(r, q)
        q = _add(q, q)
    x = r[0] % N
    return x.to_bytes(32, "big") + (pow(k, -1, N) * (h + x * d) % N).to_bytes(32, "big")


def test_key(kid):
    with open(os.path.join(ROOT, "protocol/fixtures/sign.json")) as f:
        k = next(k for k in json.load(f)["keys"] if k["kid"] == kid)
    return k["priv"], k["pub"]


# ==================== USB ====================

def crc16(d):
    c = 0xFFFF
    for b in d:
        c ^= b << 8
        for _ in range(8):
            c = (c << 1 ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF
    return c


class Usb:
    """像开真串口一样打开 <数据目录>/usb"""

    def __init__(self, path):
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        tty.setraw(self.fd)
        self.b, self.mid, self.pushed = b"", 0, []

    @staticmethod
    def frame(chan, data=b"", crc=None):
        m = struct.pack("<BH", chan, len(data)) + data
        return b"\x7e" + m + struct.pack("<H", crc16(m) if crc is None else crc)

    def send(self, chan, data=b"", crc=None):
        os.write(self.fd, self.frame(chan, data, crc))

    def recv(self, timeout=5):
        end = time.monotonic() + timeout
        while True:
            i = self.b.find(b"\x7e")
            if i >= 0 and len(self.b) >= i + 6:
                n = struct.unpack_from("<H", self.b, i + 2)[0]
                if len(self.b) >= i + n + 6:
                    m, c = self.b[i + 1:i + 4 + n], struct.unpack_from("<H", self.b, i + 4 + n)[0]
                    assert crc16(m) == c, "CRC 不对"
                    self.b = self.b[i + 6 + n:]
                    return m[0], m[3:]
            left = end - time.monotonic()
            if left <= 0 or not select.select([self.fd], [], [], left)[0]:
                raise TimeoutError("USB 没来东西")
            self.b += os.read(self.fd, 65536)

    def op(self, timeout=5, **q):
        """产线会话里发一条，等它的应答（docs/02 §9）。推来的存进 self.pushed"""
        self.mid += 1
        d, part = json.dumps(q, ensure_ascii=False).encode(), b""
        self.send(CTL_RX, struct.pack("<BBBBHH", 0x43, 1, 1 | 2 | 8, 0, self.mid, len(d)) + d)
        while True:
            c, f = self.recv(timeout)
            if c != CTL_TX:
                continue
            part = (b"" if f[2] & 1 else part) + f[8:]
            if f[2] & 2:
                o = json.loads(part)
                if f[2] & 4 and struct.unpack_from("<H", f, 4)[0] == self.mid:
                    return o
                self.pushed.append(o)

    def flush(self):
        termios.tcflush(self.fd, termios.TCIOFLUSH)
        self.b = b""

    def close(self):
        os.close(self.fd)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


# ==================== 声音 ====================

FS = 16000


def tone(hz, ms, amp=0.3):
    """16 kHz 单声道 PCM"""
    return array.array("h", (int(32767 * amp * math.sin(2 * math.pi * hz * i / FS)) for i in range(FS * ms // 1000))).tobytes()


def rms_db(pcm):
    a = array.array("h", pcm)
    s = sum(x * x for x in a) / max(1, len(a))
    return 10 * math.log10(s / 32768 ** 2) if s else -120


def pitch(pcm):
    """数过零次数估频率，够分清放的是哪一声"""
    a = array.array("h", pcm)
    z = sum((a[i] >= 0) != (a[i + 1] >= 0) for i in range(len(a) - 1))
    return z * FS / 2 / max(1, len(a))


def wav(b):
    with wave.open(io.BytesIO(b)) as w:
        assert (w.getframerate(), w.getnchannels(), w.getsampwidth()) == (FS, 1, 2)
        return w.readframes(w.getnframes())


def ogg_packets(path):
    """Ogg 文件里的 Opus 包，不含开头的 OpusHead、OpusTags"""
    with open(path, "rb") as f:
        b = f.read()
    i, part, out = 0, b"", []
    while i + 27 <= len(b) and b[i:i + 4] == b"OggS":
        n = b[i + 26]
        at = i + 27 + n
        for k in b[i + 27:at]:
            part += b[at:at + k]
            at += k
            if k < 255:
                out.append(part)
                part = b""
        i = at
    return [p for p in out if p[:8] not in (b"OpusHead", b"OpusTags")]


class Opus:
    def __init__(self):
        self.l = ctypes.CDLL(next(p for p in ("/opt/homebrew/lib/libopus.dylib", "/usr/local/lib/libopus.dylib") if os.path.exists(p)))
        self.l.opus_encoder_create.restype = self.l.opus_decoder_create.restype = ctypes.c_void_p
        e = ctypes.c_int()
        self.e = ctypes.c_void_p(self.l.opus_encoder_create(FS, 1, 2048, ctypes.byref(e)))
        self.d = ctypes.c_void_p(self.l.opus_decoder_create(FS, 1, ctypes.byref(e)))

    def enc(self, pcm, frame=960):
        out = []
        for i in range(0, len(pcm) - frame * 2 + 1, frame * 2):
            b = ctypes.create_string_buffer(1275)
            n = self.l.opus_encode(self.e, pcm[i:i + frame * 2], frame, b, 1275)
            assert n > 0
            out.append(b.raw[:n])
        return out

    def dec(self, pkts):
        out = b""
        for p in pkts:
            b = ctypes.create_string_buffer(5760 * 2)
            n = self.l.opus_decode(self.d, p, len(p), b, 5760, 0)
            assert n > 0, n
            out += b.raw[:n * 2]
        return out
