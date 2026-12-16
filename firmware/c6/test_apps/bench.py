"""bench.py —— 测试台：两个仿真器（真的 C6 镜像，和 relay/ 那个假 P4）、一个假空口，加上从 P4 那头说话的手段。

仿真器（esp-emu 1.5.0）有四处和真芯片不一样，测试里要绕开：
  - 超过 251 字节的 ACL 包它替固件切成几个，「发完了」的数目随后也是它改过的。真芯片上一帧就是一个包。
    要看流控时，帧别超过 244 字节。
  - 固件正在进轻睡时，它也直接插进来调蓝牙的回调，FreeRTOS 就断言失败。真芯片上这一步由控制器自己的任务做。
    所以平时用 light_sleep(False) 关着，只有看「睡得进去」的那一条打开，且那时没有蓝牙往来。
  - 轻睡时认不出 GPIO 唤醒。
  - 请求长包的命令（LE Set Data Length）它自己应掉，不交给假空口，这里看不到。
"""
import os
import queue
import re
import socket
import struct
import subprocess
import threading
import time
from pathlib import Path

from fake_phone import Controller, Phone, Timeout

HERE = Path(__file__).resolve().parent
BUILD = Path.home() / "esp/pisen-next-build"
EMU = BUILD / "tools/esp-emu/esp-emu-1.5.0-aarch64-apple-darwin/esp-emu"
OUT = BUILD / "c6-emu"
TYPE = {n: int(v, 16) for n, v in
        re.findall(r"PN_RL_([EC]_\w+)\s*=\s*(0x\w+)", (HERE / "../../common/include/pn_rl.h").read_text())}
NAME = {v: n for n, v in TYPE.items()}

ANY = 0xFF
DEV_INFO, SIGNED_CMD, BIND_REQ, BIND_EVT, BIND_STATE = 1, 2, 3, 4, 5
CTL_RX, CTL_TX, BULK_RX, BULK_TX = 0x10, 0x11, 0x12, 0x13
ADV_OFF, ADV_PAIR, ADV_FAST, ADV_SLOW = 0, 1, 2, 3
LIGHT, DEEP = 1, 2

# 收到的消息正文按这个拆（pn_rl.h）
FIELDS = {
    "E_BOOT": ("<BBBBqIHB6s24s", "proto reset_reason rtc_xtal32k time_valid epoch_ms up_ms credits bonds addr fw"),
    "E_CONN": ("<BBHH", "conn bonded mtu itvl"),
    "E_DISC": ("<BB", "conn reason"),
    "E_MTU": ("<BH", "conn mtu"),
    "E_ENC": ("<BBBBBh", "conn ok authenticated bonded key_size status"),
    "E_NUMCMP": ("<BI", "conn code"),
    "E_SUB": ("<BBB", "conn chan on"),
    "E_RX": ("<BB", "conn chan"),
    "E_CREDIT": ("<BHH", "conn n dropped"),
    "E_REJECT": ("<H", "n"),
    "E_PAIR_END": ("<Bh", "conn status"),
    "E_NFC_FD": ("<B", "near"),
    "E_TIME": ("<qBB", "epoch_ms valid src"),
    "E_ALARM": ("<B", "id"),
    "E_ANCS_STATE": ("<B", "state"),
    "E_ANCS_NOTIF": ("<BBBBI", "event flags category count uid"),
    "E_ANCS_ATTR": ("<IBB", "uid last n"),
    "E_ANCS_RESULT": ("<IBH", "uid action err"),
    "E_SLEEP_ACK": ("<B", "level"),
    "E_STATS": ("<IIIIIIIbbH", "free_heap min_heap rx_frames tx_frames tx_dropped wifi_sleep ble_sleep temp_c rssi parked"),
    "E_LOG": ("<B", "level"),
    "E_DIAG": ("<BBii", "what ok val val2"),
}


class Msg:
    def __init__(self, raw):
        self.ver, kind, self.seq, self.re, n = struct.unpack_from("<BBHHH", raw)
        assert len(raw) == 8 + n, "长度对不上"
        self.name = NAME[kind]
        fmt, names = FIELDS[self.name]
        self.__dict__.update(zip(names.split(), struct.unpack_from(fmt, raw, 8)))
        self.data = raw[8 + struct.calcsize(fmt):]

    def __repr__(self):
        skip = ("ver", "name", "data")
        text = " ".join(f"{k}={v.hex() if isinstance(v, bytes) else v}" for k, v in self.__dict__.items() if k not in skip)
        return f"{self.name} {text}" + (f" +{len(self.data)}" if self.data else "")


def dial(port, what, wait=20):
    until = time.monotonic() + wait
    while True:
        try:
            s = socket.create_connection(("127.0.0.1", port))
            s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            return s
        except OSError:
            if time.monotonic() > until:
                raise Timeout(f"{what} 连不上") from None
            time.sleep(0.05)


class P4:
    """站在 P4 固件的位置上收发 pn_rl 消息"""

    def __init__(self, port, log):
        self.log, self.sock = log, dial(port, "假 P4")
        self.cv = threading.Condition()
        self.inbox, self.net, self.acks, self.refused = [], [], queue.Queue(), 0
        self.seq = self.last = self.gaps = 0
        self.up = threading.Event()
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        f = self.sock.makefile("rb")
        while len(head := f.read(3)) == 3:
            kind, n = struct.unpack("<cH", head)
            data = f.read(n)
            if kind == b"U":
                self.up.set()
            elif kind == b"I":
                self.log("网络", data.decode())
                with self.cv:
                    self.net.append(data.decode())
                    self.cv.notify_all()
            elif kind == b"A":
                self.acks.put(struct.unpack("<i", data)[0])
            elif kind == b"E":
                self.refused += 1
                self.log("P4", f"没发出去 {data[:8].hex()}")
            elif kind == b"M":
                m = Msg(data)
                self.log("C6→P4", repr(m))
                with self.cv:
                    if m.name == "E_BOOT" and m.re == 0:
                        self.last = 0                       # C6 重启过，序号从头来
                    if self.last and m.seq != (self.last + 1 if self.last != 0xFFFF else 1):
                        self.gaps += 1
                        self.log("P4", f"断号：{self.last} 之后是 {m.seq}")
                    self.last = m.seq
                    self.inbox.append(m)
                    self.cv.notify_all()

    def raw(self, kind, data):
        self.sock.sendall(kind + struct.pack("<H", len(data)) + data)

    def send(self, name, body=b""):
        self.seq = self.seq % 0xFFFF + 1
        self.log("P4→C6", f"{name} #{self.seq} {body[:24].hex()}{'…' if len(body) > 24 else ''}")
        self.raw(b"M", struct.pack("<BBHHH", 1, TYPE[name], self.seq, 0, len(body)) + body)
        return self.seq

    def wait(self, name, wait=20, where=lambda m: True):
        """等一条，取走它；在它前面的别的消息留着"""
        until = time.monotonic() + wait
        with self.cv:
            while True:
                for i, m in enumerate(self.inbox):
                    if m.name == name and where(m):
                        return self.inbox.pop(i)
                left = until - time.monotonic()
                if left <= 0 or not self.cv.wait(left):
                    raise Timeout(f"P4 没等到 {name}，手上有 {self.inbox}")

    def quiet(self, secs, *names):
        """这段时间里不许来这些消息（不写 = 什么都不许来）"""
        time.sleep(secs)
        with self.cv:
            bad = [m for m in self.inbox if not names or m.name in names]
        assert not bad, f"不该来：{bad}"

    def take(self):
        with self.cv:
            out, self.inbox = self.inbox, []
        return out


class Gdb:
    """借仿真器的调试口看 C6 的寄存器。只在取数的一瞬间停住它"""

    def __init__(self, port):
        self.port = port

    def _ask(self, f, s, text):
        body = text.encode()
        s.sendall(b"$" + body + b"#%02x" % (sum(body) & 0xFF))
        while (c := f.read(1)) != b"$":
            assert c, "调试口断了"
        out = b""
        while (c := f.read(1)) != b"#":
            out += c
        f.read(2)
        s.sendall(b"+")
        return out

    def _with(self, fn):
        s = dial(self.port, "调试口")
        s.settimeout(5)
        f = s.makefile("rb")
        self._ask(f, s, "?")
        try:
            return fn(lambda t: self._ask(f, s, t))
        finally:
            self._ask(f, s, "D")
            s.close()

    def peek(self, addr, n=4):
        return int.from_bytes(bytes.fromhex(self._with(lambda ask: ask(f"m{addr:x},{n:x}")).decode()), "little")

    def dump(self, addr, n):
        def grab(ask):
            return b"".join(bytes.fromhex(ask(f"m{addr + i:x},{min(512, n - i):x}").decode()) for i in range(0, n, 512))
        return self._with(grab)

    def poke(self, addr, val, n=4):
        self._with(lambda ask: ask(f"M{addr:x},{n:x}:" + val.to_bytes(n, "little").hex()))


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class Bench:
    def __init__(self):
        OUT.mkdir(exist_ok=True)
        self.t0 = time.monotonic()
        self.trace = open(OUT / "trace.log", "w")
        self.trace_lock = threading.Lock()
        self.ctl = Controller(self.log)
        self.procs, self.phones, self.left = [], [], {}
        self.sock = f"/tmp/pnc6-{os.getpid()}.sock"
        gdb, uart, self.web, self.knob = free_port(), free_port(), free_port(), free_port()
        c6, relay = BUILD / "fw-c6", BUILD / "c6-relay"
        self._run("c6", "--chip", "esp32c6", "--firmware", c6 / "merged_flash.bin", "--elf", c6 / "pisen_next_c6.elf",
                  "--hosted", f"bridge:slave:{self.sock}", "--net", f"user,hostfwd=tcp::{self.web}-:8000", "--gdb", gdb,
                  "--ble-hci", f"tcp:127.0.0.1:{self.ctl.port}", "--control-tcp", f"127.0.0.1:{self.knob}")
        until = time.monotonic() + 20
        while not os.path.exists(self.sock):
            if time.monotonic() > until:
                raise Timeout("C6 仿真器没起来")
            time.sleep(0.05)
        self._run("p4", "--chip", "esp32p4", "--firmware", relay / "merged_flash.bin", "--elf", relay / "c6_relay.elf",
                  "--psram-size", "32M", "--hosted", f"bridge:host:{self.sock}", "--hosted-reset-gpio", 15,
                  "--uart1-tcp", f"127.0.0.1:{uart}")
        self.p4 = P4(uart, self.log)
        if not self.p4.up.wait(60):
            raise Timeout("假 P4 没和 C6 连上")
        self.gdb = Gdb(gdb)
        syms = subprocess.run(["riscv32-esp-elf-nm", c6 / "pisen_next_c6.elf"], capture_output=True, text=True, check=True).stdout
        self.sleep_en = int(re.search(r"^(\w+) \w s_light_sleep_en$", syms, re.M)[1], 16)      # esp_pm/pm_impl.c
        self.light_sleep(False)

    def _run(self, name, *args):
        out = open(OUT / f"{name}.log", "w")
        self.procs.append(subprocess.Popen([str(EMU), *map(str, args), "--log-color", "never"],
                                           stdout=out, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL))

    def log(self, who, text):
        with self.trace_lock:
            self.trace.write(f"{time.monotonic() - self.t0:8.3f} {who:8} {text}\n")
            self.trace.flush()

    def close(self):
        for p in self.procs:
            p.terminate()
        for p in self.procs:
            p.wait()
        if os.path.exists(self.sock):
            os.unlink(self.sock)

    def light_sleep(self, on):
        self.gdb.poke(self.sleep_en, int(on), 1)

    # ---- 重启、升级 ----

    def _boots(self):
        return re.findall(r"offset 0x(\w+)\n(?:(?!Loaded app)[\s\S])*? 起来了", (OUT / "c6.log").read_text(errors="replace"))

    @property
    def slot(self):
        """C6 最近一次是从哪个槽起来的"""
        return self._boots()[-1]

    def _ask(self, kind, data=b""):
        self.p4.raw(kind, data)
        e = self.p4.acks.get(timeout=60)
        assert e == 0, f"{kind} 出错 {e}"

    def _restarted(self, boots):
        """等 C6 又起来一次，把链路重新接上"""
        until = time.monotonic() + 60
        while len(self._boots()) == boots:
            if time.monotonic() > until:
                raise Timeout("C6 没重启")
            time.sleep(0.05)
        self.p4.up.clear()
        self.p4.raw(b"R", b"")
        if not self.p4.up.wait(60):
            raise Timeout("C6 重启后链路没接上")
        self.light_sleep(False)

    def restart(self):
        n = len(self._boots())
        self.note_stacks()
        self._ask(b"D")
        with dial(self.knob, "仿真器的控制口") as s:
            s.sendall(b"reset\n")
            s.recv(64)
        self._restarted(n)

    def upgrade(self, image):
        n = len(self._boots())
        self.note_stacks()
        for at in range(0, len(image) + 4096, 4096):        # 最后一截是空的 = 写完了
            self._ask(b"O", image[at:at + 4096])
        self._restarted(n)

    # ---- P4 常说的几句话 ----

    def hello(self):
        """P4 刚起来说的第一句。后面跟着重报的现状（E_ANCS_STATE 收尾）在这里吃掉，免得当成新发生的事"""
        seq = self.p4.send("C_HELLO", struct.pack("<BB24s", 1, 0, b"emu"))
        boot = self.p4.wait("E_BOOT", where=lambda m: m.re == seq)
        last = self.p4.wait("E_ANCS_STATE", where=lambda m: m.seq > boot.seq)
        with self.p4.cv:
            self.p4.inbox = [m for m in self.p4.inbox if not boot.seq < m.seq < last.seq]
        return boot

    def sync(self):
        """等前面的命令都办完"""
        seq = self.p4.send("C_TIME_GET")
        self.p4.wait("E_TIME", where=lambda m: m.re == seq)

    def adv(self, mode, flags=0, seconds=0, tail=b"\x4e\x1a", name=b"PISEN 4E1A"):
        self.p4.send("C_ADV", struct.pack("<BB2sH12s", mode, flags, tail, seconds, name))
        self.sync()

    def window(self, on, conn=ANY, seconds=120):
        self.p4.send("C_PAIR_WINDOW", struct.pack("<BBH", on, conn, seconds))
        self.sync()

    def tx(self, conn, chan, data):
        self.p4.send("C_TX", bytes([conn, chan]) + data)

    def cache(self, conn, chan, data):
        self.p4.send("C_CACHE", bytes([conn, chan]) + data)

    def diag(self, what, arg=0, data=b""):
        seq = self.p4.send("C_DIAG", struct.pack("<Bi", what, arg) + data)
        return self.p4.wait("E_DIAG", where=lambda m: m.re == seq)

    def note_stacks(self):
        """几个任务的栈最多用到过哪儿，还剩多少字节。FreeRTOS 建任务时把栈填满 0xA5。重启就从头算，所以重启前也要记一次"""
        ram, base = self.gdb.dump(0x40800000, 0x80000), 0x40800000
        for name in ("nimble_host", "rl_tx", "wake", "sys_evt", "esp_timer"):
            for m in re.finditer(re.escape(name.encode()) + b"\0", ram):
                at = m.start() - 4                                  # TCB：pxStack 后面就是 pcTaskName（freertos/tasks.c）
                stack = int.from_bytes(ram[at:at + 4], "little") - base if at >= 0 else -1
                if 0 < stack < len(ram) and ram[stack:stack + 16] == b"\xa5" * 16:
                    n = len(ram[stack:]) - len(ram[stack:].lstrip(b"\xa5"))
                    self.left[name] = min(n, self.left.get(name, n))

    def clock(self):
        """C6 自己的钟，毫秒。仿真比真实时间慢，电脑越忙越慢，所以量时长要用它，不能看墙上的"""
        while True:
            seq = self.p4.send("C_TIME_GET")
            t = self.p4.wait("E_TIME", where=lambda m: m.re == seq)
            if t.valid:
                return t.epoch_ms
            self.p4.send("C_TIME_SET", struct.pack("<qBB", int(time.time() * 1000), 1, 1))

    def stats(self):
        seq = self.p4.send("C_STATS_GET")
        return self.p4.wait("E_STATS", where=lambda m: m.re == seq)

    # ---- 场面 ----

    def phone(self, n=1, **kw):
        p = Phone(self.ctl, n, **kw)
        self.phones.append(p)
        return p

    def fresh(self):
        """回到没人连、没有配对、什么都没设的样子"""
        for p in self.phones:
            p.disconnect()
        self.phones = []
        self.p4.send("C_WAKE_ACK")
        self.adv(ADV_OFF)
        self.window(0)
        self.p4.send("C_ANCS_ENABLE", b"\x00")
        self.p4.send("C_BOND_CLEAR", b"\xff")
        b = self.hello()
        assert b.bonds == 0, "配对没清干净"
        time.sleep(0.1)
        self.p4.take()

    def join(self, phone, mtu=True):
        """手机连上来。返回 P4 看到的 E_CONN"""
        if not self.ctl.adv["on"]:
            self.adv(ADV_PAIR)
        phone.connect()
        c = self.p4.wait("E_CONN")
        phone.conn = c.conn
        if mtu:
            phone.grow_mtu()
            self.p4.wait("E_MTU", where=lambda m: m.conn == c.conn)
        return c

    def pair(self, phone, ok=1):
        """开窗口、比对数字、配对。P4 这头自动答应"""
        self.window(1, phone.conn)

        def confirm(code):
            n = self.p4.wait("E_NUMCMP")
            assert (n.conn, n.code) == (phone.conn, code), f"两边数字不一样：{n} 手机 {code}"
            self.p4.send("C_NUMCMP", bytes([phone.conn, ok]))
            return True
        phone.pair(accept=confirm)
        e = self.p4.wait("E_ENC")
        self.window(0)
        return e

    def owner(self, n=1, **kw):
        """一台连着的、配好对的手机，属性表也读过了"""
        p = self.phone(n, **kw)
        self.join(p)
        self.pair(p)
        p.explore()
        return p
