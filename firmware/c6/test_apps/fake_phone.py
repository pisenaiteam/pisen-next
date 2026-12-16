"""fake_phone.py —— 给仿真器里的 C6 当空口和手机用，只实现用得到的那一点。

Controller 站在控制器的位置上：仿真器把固件发出的 HCI 命令经 TCP 交过来（H4 格式），这里照规矩回应。
Phone 是空口对面的手机：会连、会断、会读写、会配对，还带一个假的 iPhone 通知服务。

规格出处：蓝牙核心规范 卷 4 部分 E（HCI）、卷 3 部分 F（ATT）、部分 H（SMP）；苹果 ANCS 规范（通知服务）。
"""
import os
import queue
import socket
import struct
import threading
import time

from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.ciphers import algorithms
from cryptography.hazmat.primitives.cmac import CMAC

ATT, SMP = 4, 6
LL_MAX = 251            # 一个链路层包最多装这么多


class Timeout(Exception):
    pass


class Gone(Exception):
    """连接断了"""


def _next(q, wait, what):
    try:
        item = q.get(timeout=wait)
    except queue.Empty:
        raise Timeout(what) from None
    if item is None:
        raise Gone(what)
    return item


# ---------------- 安全连接的几个函数，参数都是高字节在前（卷 3 部分 H 2.2.6 起） ----------------

def _cmac(key, msg):
    c = CMAC(algorithms.AES(key))
    c.update(msg)
    return c.finalize()


def f4(u, v, x, z):
    return _cmac(x, u + v + bytes([z]))


def g2(u, v, x, y):
    return int.from_bytes(_cmac(x, u + v + y)[-4:], "big") % 1000000


def f5(w, n1, n2, a1, a2):
    t = _cmac(bytes.fromhex("6C888391AAF5A53860370BDB5A6083BE"), w)
    both = [_cmac(t, bytes([i]) + b"btle" + n1 + n2 + a1 + a2 + b"\x01\x00") for i in (0, 1)]
    return both[0], both[1]         # MacKey, LTK


def f6(w, n1, n2, r, iocap, a1, a2):
    return _cmac(w, n1 + n2 + r + iocap + a1 + a2)


# ---------------- 控制器 ---------------- #

class Controller:
    def __init__(self, log):
        self.log = log
        self.srv = socket.socket()
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(("127.0.0.1", 0))
        self.srv.listen(1)
        self.port = self.srv.getsockname()[1]
        self.sock = None
        self.lock = threading.RLock()
        self.links = {}
        self.resolving = {}         # 身份地址 → 对方的 IRK；固件没往这里加过的手机，换了随机地址就认不出来
        self.adv = {"on": False, "itvl": 0, "type": 0, "own": 0, "data": b"", "rsp": b"", "since": 0}
        self.random_addr = bytes(6)
        self.unknown = []           # 没实现的命令，测试最后要看一眼
        self.nearby = []            # 扫描时报告的（地址，信号）
        self.resets = 0
        threading.Thread(target=self._accept, daemon=True).start()

    # ---- 收发 ----

    def _accept(self):
        while True:
            s, _ = self.srv.accept()
            s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            with self.lock:
                self.sock = s
            threading.Thread(target=self._read, args=(s,), daemon=True).start()

    def _read(self, s):
        f = s.makefile("rb")
        while True:
            kind = f.read(1)
            if not kind:
                return
            if kind == b"\x01":
                op, n = struct.unpack("<HB", f.read(3))
                self._command(op, f.read(n))
            elif kind == b"\x02":
                h, n = struct.unpack("<HH", f.read(4))
                self._acl(h, f.read(n))
            else:
                raise RuntimeError(f"HCI 流乱了：{kind}")

    def _send(self, data):
        with self.lock:
            self.sock.sendall(data)

    def event(self, code, body):
        self._send(b"\x04" + bytes([code, len(body)]) + body)

    def le(self, sub, body):
        self.event(0x3E, bytes([sub]) + body)

    def done(self, op, body=b"\x00"):
        self.event(0x0E, struct.pack("<BH", 1, op) + body)

    def started(self, op, status=0):
        self.event(0x0F, struct.pack("<BBH", status, 1, op))

    def to_host(self, handle, cid, pdu):
        raw = struct.pack("<HH", len(pdu), cid) + pdu
        for at in range(0, len(raw), LL_MAX):
            part = raw[at:at + LL_MAX]
            flags = 0x2000 if at == 0 else 0x1000
            self._send(b"\x02" + struct.pack("<HH", handle | flags, len(part)) + part)

    def _acl(self, h, part):
        link = self.links.get(h & 0xFFF)
        if link:
            link._air(part, first=(h >> 12) & 3 != 1)

    # ---- 命令 ----

    def _command(self, op, p):
        self.log("HCI", f"cmd {op:04x} {p.hex()}")
        fn = getattr(self, f"_op_{op:04x}", None)
        if fn:
            fn(op, p)
        elif op >> 10 == 0x3F:
            self.done(op)               # 厂商自己的命令
        else:
            self.unknown.append(op)
            self.done(op, b"\x01")      # 不认识的命令

    def _ok(self, op, p):
        self.done(op)

    _op_0c01 = _op_0c63 = _op_2001 = _op_2007 = _op_202d = _op_202e = _op_204e = _op_2031 = _op_2024 = _op_200b = _ok
    _op_2074 = _ok

    def _op_0c03(self, op, p):          # 复位
        self.resets += 1
        gone, self.links = self.links, {}
        for link in gone.values():
            link._gone(0x08)            # 手机那边过一会儿才发现（连接超时）
        self.resolving.clear()
        self.adv.update(on=False)
        self.done(op)

    def _op_1001(self, op, p):
        self.done(op, struct.pack("<BBHBHH", 0, 12, 0, 12, 0x02E5, 0))

    def _op_1002(self, op, p):
        self.done(op, b"\x00" + b"\xff" * 64)

    def _op_1003(self, op, p):
        self.done(op, b"\x00" + bytes(4) + b"\x60" + bytes(3))          # 不支持经典蓝牙、支持低功耗

    def _op_2003(self, op, p):
        self.done(op, b"\x00" + struct.pack("<Q", 0x01FF))              # 加密、参数请求、长包、地址解析、2M

    def _op_2002(self, op, p):
        self.done(op, struct.pack("<BHB", 0, LL_MAX, 12))

    def _op_2060(self, op, p):
        self.done(op, struct.pack("<BHBHB", 0, LL_MAX, 12, 0, 0))

    def _op_1009(self, op, p):
        self.done(op, b"\x00" + bytes.fromhex("030000c40a24"))

    def _op_2005(self, op, p):
        self.random_addr = p
        self.done(op)

    def _op_2006(self, op, p):
        lo, hi, kind, own = struct.unpack_from("<HHBB", p)
        self.adv.update(itvl=lo, itvl_max=hi, type=kind, own=own)
        self.done(op)

    def _op_2008(self, op, p):
        self.adv["data"] = p[1:1 + p[0]]
        self.done(op)

    def _op_2009(self, op, p):
        self.adv["rsp"] = p[1:1 + p[0]]
        self.done(op)

    def _op_200a(self, op, p):
        self.adv.update(on=p[0] == 1, since=time.monotonic())
        self.done(op)

    def _op_200c(self, op, p):          # 扫描开关
        self.done(op)
        if p[0]:
            for addr, rssi in self.nearby:
                self.le(0x02, bytes([1, 0, 1]) + addr + b"\x00" + struct.pack("b", rssi))

    def _op_2017(self, op, p):
        key, text = p[:16][::-1], p[16:32][::-1]
        from cryptography.hazmat.primitives.ciphers import Cipher, modes
        e = Cipher(algorithms.AES(key), modes.ECB()).encryptor()
        self.done(op, b"\x00" + (e.update(text) + e.finalize())[::-1])

    def _op_2018(self, op, p):
        self.done(op, b"\x00" + os.urandom(8))

    def _op_2027(self, op, p):
        self.resolving[(p[0], p[1:7])] = p[7:23]
        self.done(op)

    def _op_2028(self, op, p):
        self.resolving.pop((p[0], p[1:7]), None)
        self.done(op)

    def _op_2029(self, op, p):
        self.resolving.clear()
        self.done(op)

    def _op_202a(self, op, p):
        self.done(op, b"\x00\x10")

    def _op_2022(self, op, p):
        h = struct.unpack_from("<H", p)[0]
        self.done(op, b"\x00" + p[:2])
        self.le(0x07, struct.pack("<HHHHH", h, LL_MAX, 2120, LL_MAX, 2120))

    def _op_2023(self, op, p):
        self.done(op, struct.pack("<BHH", 0, 27, 328))

    def _op_202f(self, op, p):
        self.done(op, struct.pack("<BHHHH", 0, LL_MAX, 2120, LL_MAX, 2120))

    def _op_2030(self, op, p):
        self.done(op, b"\x00" + p[:2] + b"\x02\x02")

    def _op_2032(self, op, p):
        h, _, tx, rx, _ = struct.unpack("<HBBBH", p)
        if h in self.links:
            self.links[h].phy = (tx, rx)
        self.started(op)
        self.le(0x0C, b"\x00" + p[:2] + b"\x02\x02")

    def _op_1405(self, op, p):
        self.done(op, b"\x00" + p[:2] + struct.pack("b", -57))

    def _op_2016(self, op, p):
        self.started(op)
        self.le(0x04, b"\x00" + p[:2] + struct.pack("<Q", 0x01FF))

    def _op_041d(self, op, p):
        self.started(op)
        self.event(0x0C, b"\x00" + p[:2] + struct.pack("<BHH", 12, 0x004C, 0))

    def _op_2013(self, op, p):
        h, lo, hi, lat, sup = struct.unpack_from("<HHHHH", p)
        self.started(op)
        link = self.links.get(h)
        if link:
            link.params = (lo, hi, lat, sup)
            self.le(0x03, struct.pack("<BHHHH", 0, h, hi, lat, sup))

    def _op_2020(self, op, p):
        self.done(op, b"\x00" + p[:2])

    def _op_201a(self, op, p):
        h = struct.unpack_from("<H", p)[0]
        self.done(op, b"\x00" + p[:2])
        if h in self.links:
            self.links[h].ltk_answer.put(p[2:18])

    def _op_201b(self, op, p):
        h = struct.unpack_from("<H", p)[0]
        self.done(op, b"\x00" + p[:2])
        if h in self.links:
            self.links[h].ltk_answer.put(None)

    def _op_0406(self, op, p):
        h, why = struct.unpack("<HB", p)
        self.started(op)
        link = self.links.pop(h, None)
        if link:
            link._gone(why)
            self.event(0x05, struct.pack("<BHB", 0, h, 0x16))       # 0x16 = 本端断开


# ---------------- 手机 ---------------- #

class AttError(Exception):
    def __init__(self, code):
        super().__init__(f"ATT 错误 0x{code:02x}")
        self.code = code


def uuid16(n):
    return struct.pack("<H", n)


def uuid128(text):
    return bytes.fromhex(text.replace("-", ""))[::-1]


ANCS = {
    "svc": uuid128("7905F431-B5CE-4E99-A40F-4B1E122D00D0"),
    "notif": uuid128("9FBF120D-6301-42D9-8C58-25E699A21DBD"),
    "ctrl": uuid128("69D1D8F3-45E1-49A8-9821-9BBDFDAAD9D9"),
    "data": uuid128("22EAC6E9-24D6-4BB5-BE44-B36ACE7C7BFB"),
}


class Phone:
    """addr 是空口上看到的地址；identity 是配对后才告诉对方的真实地址。iPhone 就是这样，空口地址一直在换。"""

    def __init__(self, ctl, n, io=1, auth=0x0D):
        self.ctl, self.n = ctl, n
        self.identity = bytes([n, 2, 3, 4, 5, 6])               # 公共地址，低字节在前
        self.irk = bytes([n]) * 16
        self.new_addr()
        self.io, self.auth = io, auth
        self.ltk = None
        self.handle = None
        self.why_gone = None
        self.params = None
        self.db = {}
        self.ancs_on = True         # 有没有通知服务
        self.ancs_allowed = True    # 用户在 iPhone 上许没许「共享系统通知」
        self.ancs_piece = 20        # 属性应答每片多长
        self.notes = {}             # 通知编号 → {属性: 内容}
        self.acts = []              # 收到的动作
        self.act_error = 0
        self.mute_ctrl = False      # 写了取属性的命令，但不给内容
        self._reset_link()

    def new_addr(self):
        r = bytearray(os.urandom(6))
        r[5] = (r[5] & 0x3F) | 0x40                             # 可解析的随机地址：最高两位 01
        self.addr = bytes(r)

    def _reset_link(self):
        self.mtu = 23
        self.phy = None             # 背夹要的速率（发、收）：位 0 = 1M，位 1 = 2M
        self.encrypted = False
        self.rx = b""
        self.answers = queue.Queue()
        self.smp_in = queue.Queue()
        self.notified = queue.Queue()
        self.ltk_answer = queue.Queue()
        self.ccc = {4: b"\0\0", 13: b"\0\0", 18: b"\0\0"}
        self.n_air = 0              # 空口上一共收到几包
        self.hold = False           # 为真时收下数据但不报「发完了」，用来看流控
        self.held = 0

    # ---- 连接 ----

    def connect(self, wait=20):
        until = time.monotonic() + wait
        while not self.ctl.adv["on"]:
            if time.monotonic() > until:
                raise Timeout("没在广播，连不上")
            time.sleep(0.01)
        self._reset_link()
        self.why_gone = None
        self.handle = next(h for h in range(1, 9) if h not in self.ctl.links)
        self.ctl.links[self.handle] = self
        self.ctl.adv["on"] = False                              # 被连上后控制器自己停
        self.peer = (1, self.ctl.random_addr) if self.ctl.adv["own"] & 1 else (0, bytes(6))
        known = (0, self.identity) in self.ctl.resolving
        kind, shown, rpa = (2, self.identity, self.addr) if known else (1, self.addr, bytes(6))
        self.ctl.le(0x0A, struct.pack("<BHBB", 0, self.handle, 1, kind) + shown + bytes(6) + rpa +
                    struct.pack("<HHHB", 24, 0, 72, 0))
        return self

    def disconnect(self, why=0x13):
        h = self.handle
        if h is not None and self.ctl.links.pop(h, None):
            self._gone(why)
            self.ctl.event(0x05, struct.pack("<BHB", 0, h, why))

    def _gone(self, why):
        self.why_gone = why
        self.handle = None
        for q in (self.answers, self.smp_in, self.notified):
            q.put(None)

    def wait_gone(self, wait=20):
        until = time.monotonic() + wait
        while self.handle is not None:
            if time.monotonic() > until:
                raise Timeout("等它来断，没断")
            time.sleep(0.01)
        return self.why_gone

    # ---- 空口上的包 ----

    def _air(self, part, first):
        self.n_air += 1
        if self.hold:
            self.held += 1
        else:
            self.ctl.event(0x13, struct.pack("<BHH", 1, self.handle, 1))
        self.rx = part if first else self.rx + part
        if len(self.rx) >= 4:
            n, cid = struct.unpack_from("<HH", self.rx)
            if len(self.rx) >= 4 + n:
                pdu, self.rx = self.rx[4:4 + n], b""
                self._pdu(cid, pdu)

    def release(self, n=None):
        """报告又发完了几包"""
        n = self.held if n is None else n
        self.held -= n
        if n:
            self.ctl.event(0x13, struct.pack("<BHH", 1, self.handle, n))

    def _pdu(self, cid, pdu):
        self.ctl.log(f"手机{self.n}收", f"cid {cid} {pdu[:40].hex()}{'…' if len(pdu) > 40 else ''} 共 {len(pdu)}")
        if cid == SMP:
            self.smp_in.put(pdu)
        elif cid == ATT:
            op = pdu[0]
            if op == 0x1B:
                self.notified.put((struct.unpack_from("<H", pdu, 1)[0], pdu[3:]))
            elif op in (0x02, 0x04, 0x06, 0x08, 0x0A, 0x0C, 0x10, 0x12, 0x52):
                self._serve(op, pdu)
            elif op == 0x1E:
                self.confirmed = True
            elif op == 0x1D:
                self.send(ATT, b"\x1e")
            else:
                self.answers.put(pdu)

    def send(self, cid, pdu):
        if self.handle is None:
            raise Gone("已经断了，发不出去")
        self.ctl.log(f"手机{self.n}发", f"cid {cid} {pdu[:40].hex()}{'…' if len(pdu) > 40 else ''} 共 {len(pdu)}")
        self.ctl.to_host(self.handle, cid, pdu)

    # ---- 当客户端：读写背夹 ----

    def ask(self, pdu, wait=20):
        self.send(ATT, pdu)
        r = _next(self.answers, wait, f"ATT 没回 {pdu[:1].hex()}")
        if r[0] == 0x01:
            raise AttError(r[4])
        return r

    def grow_mtu(self, mine=517):
        r = self.ask(b"\x02" + struct.pack("<H", mine))
        self.mtu = min(mine, struct.unpack_from("<H", r, 1)[0])
        return self.mtu

    def read(self, h):
        """读到底：一次装不下就接着读"""
        out = self.ask(b"\x0a" + struct.pack("<H", h))[1:]
        piece = out
        while len(piece) == self.mtu - 1:
            piece = self.ask(b"\x0c" + struct.pack("<HH", h, len(out)))[1:]
            out += piece
        return out

    def write(self, h, data):
        self.ask(b"\x12" + struct.pack("<H", h) + data)

    def write_cmd(self, h, data):
        self.send(ATT, b"\x52" + struct.pack("<H", h) + data)

    def write_long(self, h, data):
        at = 0
        while at < len(data):
            part = data[at:at + self.mtu - 5]
            self.ask(b"\x16" + struct.pack("<HH", h, at) + part)
            at += len(part)
        self.ask(b"\x18\x01")

    def subscribe(self, h, on=1):
        self.write(h, struct.pack("<H", on))

    def got(self, wait=20):
        return _next(self.notified, wait, "没等到通知")

    def explore(self):
        """把背夹的属性表整个读一遍：{特征 UUID: {h, props, ccc}}，另存服务的 UUID"""
        self.services, self.chars, at = [], {}, 1
        while at <= 0xFFFF:
            try:
                r = self.ask(b"\x10" + struct.pack("<HHH", at, 0xFFFF, 0x2800))
            except AttError:
                break
            for i in range(2, len(r), r[1]):
                first, end = struct.unpack_from("<HH", r, i)
                self.services.append((first, end, r[i + 4:i + r[1]]))
                at = end + 1
        for first, end, svc in self.services:
            at, found = first, []
            while at <= end:
                try:
                    r = self.ask(b"\x08" + struct.pack("<HHH", at, end, 0x2803))
                except AttError:
                    break
                for i in range(2, len(r), r[1]):
                    decl, props, val = struct.unpack_from("<HBH", r, i)
                    found.append((val, props, r[i + 5:i + r[1]]))
                    at = decl + 1
            for k, (val, props, uuid) in enumerate(found):
                stop = found[k + 1][0] - 2 if k + 1 < len(found) else end
                ccc = None
                if val < stop:
                    r = self.ask(b"\x04" + struct.pack("<HH", val + 1, stop))
                    step = 4 if r[1] == 1 else 18
                    for i in range(2, len(r), step):
                        if r[i + 2:i + step] == uuid16(0x2902):
                            ccc = struct.unpack_from("<H", r, i)[0]
                self.chars[uuid] = {"h": val, "props": props, "ccc": ccc, "svc": svc}
        return self.chars

    # ---- 配对 ----

    def _smp(self, want, wait=20):
        p = _next(self.smp_in, wait, f"SMP 没等到 {want:02x}")
        if p[0] == 0x05 and want != 0x05:
            raise PairFailed(p[1])
        assert p[0] == want, f"SMP 该来 {want:02x}，来了 {p.hex()}"
        return p[1:]

    def pair(self, accept=True, legacy=False, code_wait=20):
        """按发起方走完安全连接配对。accept 是用户在手机上点的；返回六位数"""
        auth = self.auth & ~0x08 if legacy else self.auth
        req = bytes([self.io, 0, auth, 16, 0x03, 0x03])
        self.send(SMP, b"\x01" + req)
        rsp = self._smp(0x02)
        self.pair_rsp = rsp
        key = ec.generate_private_key(ec.SECP256R1())
        pub = key.public_key().public_numbers()
        ax, ay = pub.x.to_bytes(32, "big"), pub.y.to_bytes(32, "big")
        self.send(SMP, b"\x0c" + ax[::-1] + ay[::-1])
        pkb = self._smp(0x0C)
        bx, by = pkb[:32][::-1], pkb[32:][::-1]
        dh = key.exchange(ec.ECDH(), ec.EllipticCurvePublicNumbers(
            int.from_bytes(bx, "big"), int.from_bytes(by, "big"), ec.SECP256R1()).public_key())
        cb = self._smp(0x03)[::-1]
        na = os.urandom(16)
        self.send(SMP, b"\x04" + na[::-1])
        nb = self._smp(0x04)[::-1]
        assert cb == f4(bx, ax, nb, 0), "确认值对不上"
        self.code = g2(ax, bx, na, nb)
        ok = accept(self.code) if callable(accept) else accept
        if not ok:
            self.send(SMP, b"\x05\x0c")
            raise PairFailed(0x0C)
        a = b"\x01" + self.addr[::-1]
        b = bytes([self.peer[0]]) + self.peer[1][::-1]
        mac, ltk = f5(dh, na, nb, a, b)
        zero = bytes(16)
        self.send(SMP, b"\x0d" + f6(mac, na, nb, zero, bytes([auth, 0, self.io]), a, b)[::-1])
        eb = self._smp(0x0D, wait=code_wait)[::-1]
        assert eb == f6(mac, nb, na, zero, bytes([rsp[2], rsp[1], rsp[0]]), b, a), "校验值对不上"
        self.ltk = ltk
        assert self.encrypt(), "配好了却加密不了"
        if rsp[5] & 0x02:
            self.peer_irk = self._smp(0x08)
            self.peer_identity = self._smp(0x09)
        self.send(SMP, b"\x08" + self.irk[::-1])
        self.send(SMP, b"\x09\x00" + self.identity)
        return self.code

    def encrypt(self, wait=20):
        """用存着的钥匙加密。返回 False = 背夹不认这把钥匙"""
        self.ctl.le(0x05, struct.pack("<HQH", self.handle, 0, 0))
        try:
            theirs = self.ltk_answer.get(timeout=wait)
        except queue.Empty:
            raise Timeout("问钥匙没回") from None
        self.encrypted = theirs is not None and theirs[::-1] == self.ltk
        self.ctl.event(0x08, struct.pack("<BHB", 0 if self.encrypted else 0x06, self.handle, self.encrypted))
        return self.encrypted

    # ---- 当服务端：假的 iPhone 通知服务 ----

    def _attrs(self):
        t = [(1, uuid16(0x2800), uuid16(0x1801)), (2, uuid16(0x2803), b""), (3, uuid16(0x2A05), b""),
             (4, uuid16(0x2902), b"")]
        if self.ancs_on:
            t += [(10, uuid16(0x2800), ANCS["svc"]), (11, uuid16(0x2803), b""), (12, ANCS["notif"], b""),
                  (13, uuid16(0x2902), b""), (14, uuid16(0x2803), b""), (15, ANCS["ctrl"], b""),
                  (16, uuid16(0x2803), b""), (17, ANCS["data"], b""), (18, uuid16(0x2902), b"")]
        return t

    def _refuse(self, op, h, code):
        self.send(ATT, b"\x01" + struct.pack("<BHB", op, h, code))

    def _serve(self, op, pdu):
        if op == 0x02:
            self.send(ATT, b"\x03" + struct.pack("<H", 517))
        elif op == 0x06:                                        # 按 UUID 找服务
            lo, hi = struct.unpack_from("<HH", pdu, 1)
            hits = [h for h, t, v in self._attrs() if lo <= h <= hi and t == uuid16(0x2800) and v == pdu[7:]]
            if hits:
                self.send(ATT, b"\x07" + struct.pack("<HH", hits[0], 4 if hits[0] == 1 else 18))
            else:
                self._refuse(op, lo, 0x0A)
        elif op == 0x04:                                        # 数属性
            lo, hi = struct.unpack_from("<HH", pdu, 1)
            hits = [(h, t) for h, t, _ in self._attrs() if lo <= h <= hi]
            if not hits:
                return self._refuse(op, lo, 0x0A)
            size, out = len(hits[0][1]), b""
            for h, t in hits:
                if len(t) != size or 2 + len(out) + 2 + size > self.mtu:
                    break
                out += struct.pack("<H", h) + t
            self.send(ATT, bytes([5, 1 if size == 2 else 2]) + out)
        elif op == 0x12:
            self._written(struct.unpack_from("<H", pdu, 1)[0], pdu[3:])
        else:
            self._refuse(op, 0, 0x06)

    def _written(self, h, data):
        if h in self.ccc:
            if h != 4 and not self.ancs_allowed:
                return self._refuse(0x12, h, 0x08)
            self.ccc[h] = data
            self.ccc_order = getattr(self, "ccc_order", []) + [(h, data)]
            return self.send(ATT, b"\x13")
        if h != 15:
            return self._refuse(0x12, h, 0x03)
        uid = struct.unpack_from("<I", data, 1)[0]
        if uid not in self.notes:
            return self._refuse(0x12, h, 0xA2)                  # 没有这条通知
        if data[0] == 2:
            self.acts.append((uid, data[5]))
            return self._refuse(0x12, h, self.act_error) if self.act_error else self.send(ATT, b"\x13")
        self.send(ATT, b"\x13")
        if self.mute_ctrl:
            return
        self.asked = data
        out, i = data[:5], 5
        while i < len(data):
            attr, top = data[i], None
            i += 1
            if attr in (1, 2, 3):
                top = struct.unpack_from("<H", data, i)[0]
                i += 2
            text = self.notes[uid].get(attr, b"")[:top]
            out += bytes([attr]) + struct.pack("<H", len(text)) + text
        for at in range(0, len(out), self.ancs_piece):
            self.send(ATT, b"\x1b" + struct.pack("<H", 17) + out[at:at + self.ancs_piece])

    def note(self, uid, event=0, flags=0, category=4, count=1, **attrs):
        """弹一条通知。attrs：app 标题 副标题 正文 日期 等，按编号给"""
        self.notes[uid] = {int(k[1:]): v.encode() for k, v in attrs.items()}
        self.send(ATT, b"\x1b" + struct.pack("<HBBBBI", 12, event, flags, category, count, uid))

    def services_changed(self, lo=10, hi=18):
        self.send(ATT, b"\x1d" + struct.pack("<HHH", 3, lo, hi))


class PairFailed(Exception):
    def __init__(self, code):
        super().__init__(f"配对失败 0x{code:02x}")
        self.code = code
