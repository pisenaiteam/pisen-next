"""emu_test.py —— 真的 C6 镜像在乐鑫仿真器里跑，从手机和 P4 两头一起看它对不对。用 run_emu.sh 启动。

仿真器没有射频、没有 32.768 kHz 晶振，轻睡时也认不出 GPIO 唤醒；这些和电流、吞吐一样，只能上实板量。
"""
import re
import socket
import struct
import sys
import time
import traceback

from bench import *
from fake_phone import ANCS, AttError, Gone, PairFailed, uuid16, uuid128

TESTS = []
SECRET = "张三丰的验证码 8848"         # 当通知内容用，最后要确认日志里没有它


def test(fn):
    TESTS.append(fn)
    return fn


def until(what, cond, wait=20):
    end = time.monotonic() + wait
    while not cond():
        assert time.monotonic() < end, f"没等到：{what}"
        time.sleep(0.01)


def refuses(codes, fn, *args):
    try:
        fn(*args)
    except AttError as e:
        assert e.code in codes, f"错误码是 0x{e.code:02x}"
        return e.code
    raise AssertionError("居然让过了")


BIND, DATA = "5b793f{}-279b-451e-9f84-a4291d745151", "f96b58{}-c6a0-46cf-9be8-b2db56bf9c65"
R, WNR, W, N = 0x02, 0x04, 0x08, 0x10
# docs/02-协议.md 第 1 节：通道 → (UUID, 属性, 没加密时能不能用)
TABLE = {
    DEV_INFO: (uuid128(BIND.format("c5")), R, True),
    SIGNED_CMD: (uuid128(BIND.format("c6")), W, True),
    BIND_REQ: (uuid128(BIND.format("c7")), W, False),
    BIND_EVT: (uuid128(BIND.format("c8")), N, True),
    BIND_STATE: (uuid128(BIND.format("c9")), R | N, False),
    CTL_RX: (uuid128(DATA.format("de")), W, False),
    CTL_TX: (uuid128(DATA.format("df")), N, False),
    BULK_RX: (uuid128(DATA.format("e0")), WNR, False),
    BULK_TX: (uuid128(DATA.format("e1")), N, False),
}


def h(p, chan):
    return p.chars[TABLE[chan][0]]["h"]


def ccc(p, chan):
    return p.chars[TABLE[chan][0]]["ccc"]


def credits(b, conn, want, wait=20):
    """把还格加起来，够数为止。返回其中丢掉的"""
    got = dropped = 0
    while got < want:
        m = b.p4.wait("E_CREDIT", wait, lambda m: m.conn == conn)
        got, dropped = got + m.n, dropped + m.dropped
    assert got == want, f"还了 {got} 格，该还 {want}"
    return dropped


# GPIO2（叫醒 P4 的线）、GPIO3（NFC）、GPIO9（P4 叫醒 C6 的线）。地址见 soc/gpio_reg.h、io_mux_reg.h
GPIO_OUT, GPIO_ENABLE, GPIO_PIN0 = 0x60091004, 0x60091020, 0x60091074


def pad(pin):
    return 0x60090004 + 4 * pin


def line(b):
    return b.gdb.peek(GPIO_OUT) >> 2 & 1


def pull(b, pin, down):
    """外面没接东西，只好动片内上下拉来造出电平"""
    v = b.gdb.peek(pad(pin)) & ~(3 << 7)
    b.gdb.poke(pad(pin), v | (1 << 7 if down else 1 << 8))


# ---------------------------------------------------------------- 启动、广播、连接

@test
def 启动和重报(b):
    m = b.hello()
    assert m.proto == 1 and m.credits == 16 and m.bonds == 0, m
    assert re.fullmatch(rb"\d+\.\d+\.\d+", m.fw.rstrip(b"\0")), m
    assert m.addr[0] >> 6 == 3, "随机静态地址的最高两位应该是 1"
    assert m.addr[::-1] == b.ctl.random_addr, "报给 P4 的地址和空口用的不是一个"


@test
def 引脚(b):
    assert b.gdb.peek(GPIO_ENABLE) == 0xF0F0 | 1 << 2, "只有空脚和叫醒线是输出"
    assert b.gdb.peek(GPIO_OUT) == 0, "平时都是低"
    for pin in (2, 3, 9):
        assert b.gdb.peek(pad(pin)) & 1 << 1 == 0, f"GPIO{pin} 轻睡时会被切成悬空"
    for pin in (3, 9):                  # 位 10 是能叫醒，位 9 是电平触发（边沿在轻睡里叫不醒）
        assert b.gdb.peek(GPIO_PIN0 + 4 * pin) >> 9 & 3 == 3, f"GPIO{pin} 叫不醒轻睡"


@test
def 广播内容和节奏(b):
    b.adv(ADV_PAIR, flags=0x05, seconds=2)
    a = dict(b.ctl.adv)
    assert a["data"] == b"\x02\x01\x06\x11\x07" + uuid128(BIND.format("c4")) + b"\x09\xff\xff\xff\x01\x05\x4e\x1a\0\0", a
    assert len(a["data"]) == 31
    assert a["rsp"] == b"\x11\x15" + ANCS["svc"] + b"\x0b\x09PISEN 4E1A", a
    assert (a["type"], a["own"]) == (0, 1), "要可连接、可扫描，用随机地址"
    assert 32 <= a["itvl"] <= a["itvl_max"] <= 48, "配对模式 20–30 ms"
    until("配对模式到点自己停", lambda: not b.ctl.adv["on"])
    b.adv(ADV_SLOW)
    until("慢速广播", lambda: b.ctl.adv["on"] and b.ctl.adv["itvl"] == 1636)
    b.adv(ADV_OFF)
    until("停", lambda: not b.ctl.adv["on"])


@test
def 快播三十秒后自己降速(b):
    b.adv(ADV_FAST)
    assert b.ctl.adv["itvl"] == 32
    t = b.clock()
    until("降速", lambda: b.ctl.adv["on"] and b.ctl.adv["itvl"] == 1636, 180)
    assert 28000 < b.clock() - t < 34000, "该是 30 秒"


@test
def 连上和断开(b):
    p = b.phone()
    b.adv(ADV_FAST)
    c = b.join(p, mtu=False)
    assert (c.conn, c.bonded, c.mtu, c.itvl) == (0, 0, 23, 24), c
    until("要 2M 速率", lambda: p.phy == (3, 3))
    until("连着一台时继续慢播", lambda: b.ctl.adv["on"] and b.ctl.adv["itvl"] == 1636)
    assert p.grow_mtu() == 498
    assert b.p4.wait("E_MTU").mtu == 498
    p.disconnect()
    d = b.p4.wait("E_DISC")
    assert (d.conn, d.reason) == (0, 0x13), d


@test
def P4_重启后重报现状(b):
    p = b.owner()
    p.subscribe(ccc(p, CTL_TX))
    b.sync()
    b.p4.take()
    b.p4.send("C_HELLO", struct.pack("<BB24s", 1, 0, b"emu"))
    b.sync()
    got = [m.name for m in b.p4.take()]
    assert got == ["E_BOOT", "E_CONN", "E_MTU", "E_ENC", "E_SUB", "E_ANCS_STATE"], got


# ---------------------------------------------------------------- GATT 表和权限

@test
def 属性表(b):
    p = b.phone()
    b.join(p)
    p.explore()
    ours = {u: (c["props"], c["svc"]) for u, c in p.chars.items() if len(u) == 16}
    want = {u: (props, uuid128((BIND.format("c4") if chan < 0x10 else DATA.format("dd"))))
            for chan, (u, props, _) in TABLE.items()}
    assert ours == want, ours
    assert p.chars[uuid16(0x2A19)]["props"] & (R | N) == R | N, "电量"
    assert p.read(p.chars[uuid16(0x2A00)]["h"]) == b"PISEN 4E1A", "名字"
    names = {s[2] for s in p.services if len(s[2]) == 2}
    assert names == {uuid16(x) for x in (0x1800, 0x1801, 0x180F)}, f"多余的服务 {names}"


def try_everything(b, p, allowed):
    """每个特征值都碰一遍。allowed = 这个通道该不该让过"""
    no = (0x05, 0x0F)                   # 没认证、没加密：手机看到这两个才会去配对
    for chan, (_, props, _) in TABLE.items():
        ok = allowed(chan)
        if props & R:
            p.read(h(p, chan)) if ok else refuses(no, p.read, h(p, chan))
        if props & W:
            text = b"w%02x" % chan
            if ok:
                p.write(h(p, chan), text)
                m = b.p4.wait("E_RX")
                assert (m.conn, m.chan, m.data) == (p.conn, chan, text), m
            else:
                refuses(no, p.write, h(p, chan), text)
        if props & WNR:
            p.write_cmd(h(p, chan), b"cmd")
            if ok:
                assert b.p4.wait("E_RX").chan == chan
        if props & N:
            if ok:
                p.subscribe(ccc(p, chan))
                m = b.p4.wait("E_SUB")
                assert (m.conn, m.chan, m.on) == (p.conn, chan, 1), m
            else:
                refuses(no, p.subscribe, ccc(p, chan))
    b.p4.quiet(0.3, "E_RX", "E_SUB")


@test
def 没加密时只开放三个(b):
    p = b.phone()
    b.join(p)
    p.explore()
    try_everything(b, p, lambda chan: TABLE[chan][2])


@test
def 配对后全部可用(b):
    p = b.owner()
    try_everything(b, p, lambda chan: True)


@test
def 读取内容的缓存(b):
    wait, dev, mine = b'{"v":1,"st":"wait"}', b"D" * 300 + b"end", b"M" * 512
    p = b.phone()
    b.join(p, mtu=False)
    p.explore()
    info = h(p, DEV_INFO)
    assert p.read(info) == wait
    b.cache(ANY, DEV_INFO, dev)
    until("放进去了", lambda: p.read(info) == dev)          # MTU 23，要分 14 次读
    p.grow_mtu()
    assert p.read(info) == dev
    b.cache(p.conn, DEV_INFO, mine)
    until("自己的那份优先", lambda: p.read(info) == mine)
    b.cache(p.conn, DEV_INFO, b"X" * 513)
    time.sleep(0.2)
    assert p.read(info) == mine, "超长的不该收"
    # 读到一半换了内容：这一遍得读完旧的
    first = p.ask(b"\x0a" + struct.pack("<H", info))[1:]
    b.cache(p.conn, DEV_INFO, dev)
    time.sleep(0.2)
    rest = p.ask(b"\x0c" + struct.pack("<HH", info, len(first)))[1:]
    assert first + rest == mine, "新旧拼在一起了"
    assert p.read(info) == dev
    p.disconnect()
    q = b.phone(2)
    b.join(q)
    b.cache(ANY, DEV_INFO, b"any")
    until("上一台专用的不留给下一台", lambda: q.read(info) == b"any")
    b.hello()
    assert q.read(info) == wait, "P4 重启后旧内容要作废"


@test
def 长写(b):
    p = b.phone()
    b.join(p, mtu=False)
    p.explore()
    text = bytes(i & 0xFF for i in range(512))
    p.write_long(h(p, SIGNED_CMD), text)
    assert b.p4.wait("E_RX").data == text
    refuses(range(1, 256), p.write_long, h(p, SIGNED_CMD), text + b"!")
    p.grow_mtu()
    p.write(h(p, SIGNED_CMD), text[:495])
    assert b.p4.wait("E_RX").data == text[:495]
    b.p4.quiet(0.3, "E_RX")


# ---------------------------------------------------------------- 配对

@test
def 窗口关着不让配对(b):
    p = b.phone()
    b.join(p)
    for k in range(2):
        try:
            p.pair()
            raise AssertionError("居然配上了")
        except PairFailed as e:
            assert e.code == 0x07, f"协议栈窗口外该回「不支持这个命令」，回了 {e.code}"
        if k == 0:
            first = b.p4.wait("E_REJECT").n
            assert first >= 1
    b.p4.quiet(0.5, "E_REJECT", "E_PAIR_END", "E_NUMCMP", "E_ENC")      # 60 秒内只算一次
    assert p.handle is not None, "只是拒绝，不断开"


@test
def 配对成功(b):
    p = b.phone()
    b.join(p)
    e = b.pair(p)
    assert (e.conn, e.ok, e.authenticated, e.bonded, e.key_size, e.status) == (p.conn, 1, 1, 1, 16, 0), e
    assert p.pair_rsp[0] == 1 and p.pair_rsp[2] & 0x0D == 0x0D, "背夹要报：能显示能确认、绑定、防中间人、安全连接"
    assert b.hello().bonds == 1


@test
def 比对被拒(b):
    p = b.phone()
    b.join(p)
    try:
        b.pair(p, ok=0)
        raise AssertionError("P4 说不行还是配上了")
    except PairFailed as e:
        assert e.code == 0x0C, f"该回「数字不符」，回了 {e.code}"
    assert b.p4.wait("E_PAIR_END").conn == p.conn
    b.window(1, p.conn)
    try:
        p.pair(accept=False)            # 这回是用户在手机上点了取消
    except PairFailed:
        pass
    b.p4.wait("E_NUMCMP")
    b.p4.wait("E_PAIR_END")
    assert b.hello().bonds == 0
    b.p4.take()
    assert b.pair(p).ok == 1, "被拒之后还能再来"


@test
def 只许窗口点名的那台(b):
    p, q = b.phone(1), b.phone(2)
    b.join(p)
    b.join(q)
    b.window(1, p.conn)
    try:
        q.pair(accept=False)
    except Gone:
        pass
    q.wait_gone()
    b.p4.wait("E_DISC", where=lambda m: m.conn == q.conn)
    assert not [m for m in b.p4.take() if m.name in ("E_NUMCMP", "E_ENC")], "不该走到比对"
    assert b.pair(p).ok == 1
    assert b.hello().bonds == 1


@test
def 不能比对数字的手机(b):
    """没有屏幕键盘的设备会走「直接通过」，这种不能算数。bind_state 在表里只要求加密，协议栈在
    「只许安全连接」时把它也提到了「比对过」（ble_att_svr_check_perms），比表严，正好"""
    p = b.phone(io=3, auth=0x09)
    b.join(p)
    b.window(1, p.conn)
    try:
        p.pair()
        e = b.p4.wait("E_ENC")
        assert e.authenticated == 0, e
        p.explore()
        try_everything(b, p, lambda chan: TABLE[chan][2])
        b.p4.send("C_DISCONNECT", bytes([p.conn]))      # P4 该这么做（docs/02 5.5）
        p.wait_gone()
        b.log("结果", "配上了，但没有权限")
    except PairFailed as e:
        b.log("结果", f"配对被拒 0x{e.code:02x}")
        b.p4.wait("E_PAIR_END")
    assert b.hello().bonds == 0, "不算数的配对留下来了"


@test
def 旧式配对不接(b):
    p = b.phone(auth=0x05)
    b.join(p)
    b.window(1, p.conn)
    try:
        p.send(6, bytes([1, 1, 0, 0x05, 16, 3, 3]))
        p._smp(0x02)
        raise AssertionError("接了旧式配对")
    except PairFailed as e:
        assert e.code == 0x03, f"该回「达不到认证要求」，回了 {e.code}"


@test
def 配对没人理(b):
    p = b.phone()
    b.join(p)
    b.window(1, p.conn, 180)
    t = b.clock()
    try:
        p.pair(code_wait=180)
        raise AssertionError("没人答应却配上了")
    except Gone:                                        # 超时后这条连接不能再配对，背夹主动断开
        pass
    assert 28000 < b.clock() - t < 34000, "该是 30 秒"
    b.p4.wait("E_NUMCMP")
    b.p4.wait("E_DISC")
    got = [m for m in b.p4.take() if m.name in ("E_PAIR_END", "E_ENC")]
    assert [(m.name, m.status) for m in got] == [("E_PAIR_END", 13)], got       # 只报一次
    b.join(p)
    assert b.pair(p).ok == 1


@test
def 认得回来的手机(b):
    p = b.owner()
    p.subscribe(ccc(p, CTL_TX))
    b.p4.wait("E_SUB")
    p.disconnect()
    b.p4.wait("E_DISC")
    p.new_addr()                        # iPhone 的空口地址一直在换
    c = b.join(p, mtu=False)
    assert c.bonded == 1, "换了地址就不认识了"
    assert p.encrypt(), "存着的钥匙不对"
    e = b.p4.wait("E_ENC")
    assert (e.ok, e.authenticated, e.bonded) == (1, 1, 1), e
    assert b.p4.wait("E_SUB").chan == CTL_TX, "订阅要自动恢复"
    b.p4.take()
    b.tx(p.conn, CTL_TX, b"hi")
    assert p.got() == (h(p, CTL_TX), b"hi")
    assert credits(b, p.conn, 1) == 0


@test
def 手机忘了背夹(b):
    p = b.owner()
    p.disconnect()
    b.p4.wait("E_DISC")
    b.join(p)
    try:
        p.pair()
        raise AssertionError("窗口关着还能重新配")
    except PairFailed as e:
        assert e.code == 0x07, e
    b.p4.take()
    assert b.pair(p).ok == 1, "开了窗口就能重新配"
    assert b.hello().bonds == 1, "同一台手机不该占两个位置"


@test
def 清配对(b):
    p = b.owner(1)
    q = b.owner(2)
    assert b.hello().bonds == 2
    b.p4.take()
    b.p4.send("C_BOND_CLEAR", bytes([p.conn]))
    q.wait_gone()
    assert b.p4.wait("E_DISC").conn == q.conn
    assert b.hello().bonds == 1 and p.handle is not None
    q.new_addr()
    assert b.join(q).bonded == 0, "清掉的还认得"
    b.p4.send("C_BOND_CLEAR", bytes([ANY]))
    p.wait_gone()
    assert b.hello().bonds == 0


@test
def 换地址(b):
    old = b.hello().addr
    b.p4.send("C_ADDR_ROTATE")
    b.adv(ADV_PAIR)
    until("新地址用上了", lambda: b.ctl.adv["on"] and b.ctl.random_addr != old[::-1])
    new = b.hello().addr
    assert new == b.ctl.random_addr[::-1] != old and new[0] >> 6 == 3
    p = b.phone()
    b.join(p)
    assert b.pair(p).ok == 1, "地址也参与配对的计算，换完要算得对"


# ---------------------------------------------------------------- 发通知

@test
def 通知按序到达并还格(b):
    p = b.owner()
    p.subscribe(ccc(p, CTL_TX))
    p.subscribe(ccc(p, BULK_TX))
    b.p4.take()
    sent = [bytes([i]) * (495 if i % 3 == 0 else 20) for i in range(16)]
    for x in sent:
        b.tx(p.conn, CTL_TX, x)
    assert [p.got()[1] for _ in sent] == sent
    assert credits(b, p.conn, 16) == 0


@test
def 真发完了才还格(b):
    p = b.owner()
    for c in (CTL_TX, BULK_TX):
        p.subscribe(ccc(p, c))
    b.p4.take()
    p.hold = True                       # 空口堵住：收下了，但不报发完
    for i in range(9):
        b.tx(p.conn, BULK_TX, bytes([i]) * 244)
    for i in range(2):
        b.tx(p.conn, CTL_TX, bytes([100 + i]))
    b.p4.quiet(0.5, "E_CREDIT")
    assert p.held == 6, f"同时在途 6 帧，实际 {p.held}"
    p.read(h(p, DEV_INFO))              # 别的包也占「发完了」的数，不能算到我们头上
    for _ in range(6):
        p.release(1)
        assert credits(b, p.conn, 1) == 0
    b.p4.quiet(0.3, "E_CREDIT")
    p.hold = False
    p.release()
    order = [p.got()[1][0] for _ in range(11)]
    assert order == [0, 1, 2, 3, 4, 5, 100, 101, 6, 7, 8], f"控制类要插到大数据前面：{order}"
    assert credits(b, p.conn, 5) == 0


@test
def 超格和不该发的要丢并还格(b):
    p = b.phone()
    b.join(p)
    p.explore()
    b.tx(p.conn, BIND_EVT, b"no")       # 没订阅
    assert credits(b, p.conn, 1) == 1
    p.subscribe(ccc(p, BIND_EVT))
    b.tx(p.conn, BIND_EVT, b"yes")
    assert p.got()[1] == b"yes"
    assert credits(b, p.conn, 1) == 0
    b.tx(p.conn, CTL_TX, b"no")         # 没加密
    assert credits(b, p.conn, 1) == 1
    b.tx(p.conn, BIND_EVT, b"x" * 496)  # 超过 MTU − 3
    assert credits(b, p.conn, 1) == 1
    p.hold = True
    for i in range(18):
        b.tx(p.conn, BIND_EVT, bytes([i]))
    assert credits(b, p.conn, 2) == 2, "超过 16 格的两条要退回来"
    p.hold = False
    p.release()
    assert [p.got()[1][0] for _ in range(16)] == list(range(16))
    assert credits(b, p.conn, 16) == 0
    b.p4.quiet(0.3, "E_CREDIT")


@test
def 断线时清账(b):
    p = b.owner()
    p.subscribe(ccc(p, CTL_TX))
    b.p4.take()
    p.hold = True
    before = b.stats().tx_dropped
    for i in range(10):
        b.tx(p.conn, CTL_TX, bytes([i]))
    until("在途六帧", lambda: p.held == 6)
    time.sleep(0.2)
    p.disconnect()
    b.p4.wait("E_DISC", where=lambda m: any(x.name == "E_CREDIT" for x in b.p4.inbox))     # 先还格再报断线
    c = b.p4.wait("E_CREDIT")
    assert (c.n, c.dropped) == (10, 10), c
    assert b.stats().tx_dropped == before + 10


@test
def 断开前把话说完(b):
    p = b.phone()
    b.join(p)
    p.explore()
    p.subscribe(ccc(p, BIND_EVT))
    b.p4.take()
    b.tx(p.conn, BIND_EVT, b"bye")
    b.p4.send("C_DISCONNECT", bytes([p.conn]))
    assert p.got()[1] == b"bye"
    assert p.wait_gone() == 0x13
    b.p4.wait("E_DISC")


@test
def 两台手机(b):
    p, q = b.owner(1), b.owner(2)
    assert {p.conn, q.conn} == {0, 1}
    for x in (p, q):
        x.subscribe(ccc(x, CTL_TX))
    b.p4.take()
    b.tx(p.conn, CTL_TX, b"p")
    b.tx(q.conn, CTL_TX, b"q")
    assert (p.got()[1], q.got()[1]) == (b"p", b"q")
    assert credits(b, p.conn, 1) == credits(b, q.conn, 1) == 0
    time.sleep(0.5)
    assert not b.ctl.adv["on"], "两台占满了就别播了"
    q.disconnect()
    until("空出一个位置就接着播", lambda: b.ctl.adv["on"])
    p.write(h(p, CTL_RX), b"still")
    assert b.p4.wait("E_RX").data == b"still"


@test
def 连接参数三档(b):
    p = b.owner()
    for k, want in enumerate([(60, 72, 10, 600), (24, 48, 0, 600), (12, 24, 0, 600)]):
        b.p4.send("C_CONN_PROFILE", bytes([p.conn, k]))
        until(f"第 {k} 档", lambda: p.params == want)


# ---------------------------------------------------------------- iPhone 通知

NONE, FOUND, READY, DENIED, LOST = range(5)


def iphone(b, want=READY, **kw):
    p = b.owner(7)
    p.__dict__.update(kw)
    b.p4.take()
    b.p4.send("C_ANCS_ENABLE", b"\x01")
    b.p4.wait("E_ANCS_STATE", where=lambda m: m.state == want)
    return p


def get(b, uid, mask, top):
    return b.p4.send("C_ANCS_GET", struct.pack("<IHH", uid, mask, top))


def attrs(m):
    out, i = {}, 0
    for _ in range(m.n):
        k, n = struct.unpack_from("<BH", m.data, i)
        out[k] = m.data[i + 3:i + 3 + n]
        i += 3 + n
    assert i == len(m.data), "个数和内容对不上"
    return out


@test
def 苹果通知_订阅次序和内容(b):
    p = iphone(b)
    assert p.ccc_order == [(4, b"\2\0"), (18, b"\1\0"), (13, b"\1\0")], p.ccc_order      # 先数据源再通知源
    p.note(0xA1B2C3D4, flags=0x18, category=1, a0="com.apple.mobilephone", a1=SECRET, a3="来电")
    m = b.p4.wait("E_ANCS_NOTIF")
    assert (m.event, m.flags, m.category, m.count, m.uid) == (0, 0x18, 1, 1, 0xA1B2C3D4), m
    seq = get(b, m.uid, 0b1011, 64)
    r = b.p4.wait("E_ANCS_ATTR")
    assert (r.re, r.uid, r.last) == (seq, m.uid, 1), r
    assert attrs(r) == {0: b"com.apple.mobilephone", 1: SECRET.encode(), 3: "来电".encode()}
    long = ("长" * 170).encode()
    for piece in (1, 7, 244, 495):      # iPhone 每片发多长都行
        p.ancs_piece = piece
        p.notes[5] = {1: long, 2: b"", 3: long, 5: b"20261216T050000"}
        get(b, 5, 0b101110, 512)
        assert attrs(b.p4.wait("E_ANCS_ATTR")) == {1: long, 2: b"", 3: long, 5: b"20261216T050000"}, piece


@test
def 苹果通知_一次只办一条(b):
    p = iphone(b)
    for uid in range(1, 9):
        p.notes[uid] = {1: b"n%d" % uid}
    seqs = [get(b, uid, 0b10, 32) for uid in range(1, 9)]
    for uid, seq in zip(range(1, 9), seqs):
        r = b.p4.wait("E_ANCS_ATTR")
        assert (r.uid, r.re, attrs(r)) == (uid, seq, {1: b"n%d" % uid}), r
    get(b, 999, 0b10, 32)               # iPhone 说没有这条
    r = b.p4.wait("E_ANCS_ATTR")
    assert (r.uid, r.last, r.n) == (999, 1, 0), r
    p.mute_ctrl = True                  # 收下了命令，内容一直不来
    t = b.clock()
    get(b, 1, 0b10, 32)
    r = b.p4.wait("E_ANCS_ATTR", 60)
    assert (r.uid, r.last, r.n) == (1, 1, 0), r
    assert 4500 < b.clock() - t < 7000, "该等 5 秒"
    p.mute_ctrl = False
    get(b, 2, 0b10, 32)
    assert attrs(b.p4.wait("E_ANCS_ATTR")) == {1: b"n2"}, "超时之后要能接着用"


@test
def 苹果通知_接听拒接(b):
    p = iphone(b)
    p.note(3, category=1)
    b.p4.wait("E_ANCS_NOTIF")
    seq = b.p4.send("C_ANCS_ACT", struct.pack("<IB", 3, 0))
    r = b.p4.wait("E_ANCS_RESULT")
    assert (r.re, r.uid, r.action, r.err) == (seq, 3, 0, 0), r
    assert p.acts == [(3, 0)]
    p.act_error = 0xA3
    b.p4.send("C_ANCS_ACT", struct.pack("<IB", 3, 1))
    assert b.p4.wait("E_ANCS_RESULT").err == 0xA3
    b.p4.send("C_ANCS_ACT", struct.pack("<IB", 404, 1))
    assert b.p4.wait("E_ANCS_RESULT").err == 0xA2


@test
def 苹果通知_授权和服务来去(b):
    p = iphone(b, want=DENIED, ancs_allowed=False)
    p.ancs_allowed = True
    p.services_changed()                # 用户后来在 iPhone 上放开了
    b.p4.wait("E_ANCS_STATE", where=lambda m: m.state == READY)
    p.ancs_on = False
    p.services_changed()
    b.p4.wait("E_ANCS_STATE", where=lambda m: m.state == LOST)
    b.p4.wait("E_ANCS_STATE", where=lambda m: m.state == NONE)
    get(b, 1, 2, 32)
    assert b.p4.wait("E_ANCS_ATTR").n == 0, "没就绪要马上回，不能不吭声"
    p.ancs_on = True
    p.services_changed()
    b.p4.wait("E_ANCS_STATE", where=lambda m: m.state == READY)
    b.p4.take()
    p.services_changed(lo=40, hi=50)    # 别的服务变了，和我们无关
    b.p4.quiet(0.5, "E_ANCS_STATE")
    b.p4.send("C_ANCS_ENABLE", b"\x00")
    b.p4.wait("E_ANCS_STATE", where=lambda m: m.state == NONE)
    until("退订", lambda: p.ccc[13] == p.ccc[18] == b"\0\0")


@test
def 苹果通知_没加密不去碰(b):
    b.p4.send("C_ANCS_ENABLE", b"\x01")
    p = b.phone()
    b.join(p)
    b.p4.quiet(0.5, "E_ANCS_STATE")
    b.pair(p)
    b.p4.wait("E_ANCS_STATE", where=lambda m: m.state == READY)
    p.disconnect()
    b.p4.wait("E_ANCS_STATE", where=lambda m: m.state == NONE)


# ---------------------------------------------------------------- P4 睡着

def sleep(b, level=LIGHT):
    b.p4.take()
    b.p4.send("C_SLEEP", bytes([level]))
    ack = b.p4.wait("E_SLEEP_ACK")
    assert ack.level == level
    time.sleep(0.2)
    late = [m for m in b.p4.take() if m.seq > ack.seq]
    assert not late, f"答应了让 P4 睡，又说话了 {late}"


def wake(b):
    b.p4.send("C_WAKE_ACK")


@test
def P4_睡了自己也轻睡(b):
    def naps():
        return (OUT / "c6.log").read_text(errors="replace").count("HP light sleep")
    b.light_sleep(True)
    time.sleep(1)
    n = naps()
    time.sleep(1)
    assert naps() == n, "P4 醒着时不该睡，SDIO 会断"
    sleep(b)
    time.sleep(2)
    assert naps() > n, "P4 睡了，自己没跟着睡"
    wake(b)
    b.light_sleep(False)
    assert b.stats()


@test
def 睡着时一个字都不发(b):
    p = iphone(b)
    p.subscribe(ccc(p, CTL_TX))
    sleep(b)
    assert line(b) == 0
    p.write_cmd(h(p, BULK_RX), b"bulk")                 # 大数据不叫醒
    p.note(1, category=4, a1=SECRET)                    # 微信之类的不叫醒
    p.note(2, event=2, category=1)                      # 来电结束也不叫醒
    b.p4.quiet(1)
    assert line(b) == 0, "为不急的事把 P4 叫起来了"
    p.note(3, category=1, a1=SECRET)                    # 来电要叫醒
    until("拉高 GPIO2", lambda: line(b) == 1)
    b.p4.quiet(1)                                       # 但没说醒之前还是不许发
    assert line(b) == 1, "没等到 WAKE_ACK 就放低了"
    wake(b)
    b.p4.wait("E_ANCS_NOTIF", where=lambda m: m.uid == 3 and len(b.p4.inbox) >= 4)
    got = [(m.name, getattr(m, "uid", 0)) for m in b.p4.take()]
    assert got == [("E_RX", 0), ("E_ANCS_NOTIF", 1), ("E_ANCS_NOTIF", 2)], f"补发的次序不对 {got}"
    assert line(b) == 0


@test
def 该叫醒的几类(b):
    p = b.owner()
    now = int(time.time() * 1000)
    b.p4.send("C_TIME_SET", struct.pack("<qBB", now, 1, 1))

    def wakes(what, name, act):
        sleep(b)
        act()
        until(f"{what} 要叫醒", lambda: line(b) == 1)
        b.p4.quiet(0.2)
        wake(b)
        m = b.p4.wait(name)
        until("放低", lambda: line(b) == 0)
        return m
    assert wakes("控制通道写入", "E_RX", lambda: p.write(h(p, CTL_RX), b"c")).data == b"c"
    assert wakes("NFC 靠近", "E_NFC_FD", lambda: pull(b, 3, True)).near == 1
    sleep(b)
    pull(b, 3, False)
    b.p4.quiet(0.5)
    assert line(b) == 0, "NFC 离开不用叫醒"
    wake(b)
    assert b.p4.wait("E_NFC_FD").near == 0
    b.p4.send("C_ALARM_SET", struct.pack("<Bq", 2, int(time.time() * 1000) + 2500))
    assert wakes("闹钟", "E_ALARM", lambda: None).id == 2
    assert wakes("断线", "E_DISC", p.disconnect).conn == p.conn


@test
def 陌生手机不叫醒(b):
    p = b.phone()
    b.adv(ADV_SLOW)
    sleep(b)
    p.connect()
    p.grow_mtu()
    p.disconnect()
    b.p4.quiet(1)
    assert line(b) == 0
    wake(b)
    b.p4.wait("E_DISC")
    b.cache(ANY, DEV_INFO, b"here")
    sleep(b)
    p.connect()
    p.explore()
    assert p.read(h(p, DEV_INFO)) == b"here"
    b.p4.quiet(0.5)
    assert line(b) == 0, "有缓存就不用叫"
    refuses((0x05, 0x0F), p.read, h(p, BIND_STATE))
    wake(b)
    b.hello()                           # 缓存清了
    sleep(b)
    p.read(h(p, DEV_INFO))
    until("没缓存时有人来读，要叫醒 P4 来放", lambda: line(b) == 1)


@test
def 睡着时发通知(b):
    """P4 回完 SLEEP_ACK 之前发的通知，空口还在走：还格要先攒着"""
    p = b.owner()
    p.subscribe(ccc(p, CTL_TX))
    b.p4.take()
    p.hold = True
    for i in range(3):
        b.tx(p.conn, CTL_TX, bytes([i]))
    sleep(b)
    p.hold = False
    p.release()
    b.p4.quiet(0.5)
    assert line(b) == 0
    wake(b)
    assert credits(b, p.conn, 3) == 0


@test
def 积压满了丢最旧的(b):
    p = iphone(b)
    sleep(b)
    p.note(1000, event=0, category=12)                  # 放一条 12（通话中），它不是来电，也能丢
    for uid in range(100):
        p.note(uid, category=4)
    p.write_cmd(h(p, BULK_RX), b"keep")
    p.read(p.chars[uuid16(0x2A19)]["h"])                # 问一句电量，回来了就说明前面的 C6 都收下了
    b.p4.quiet(0.2)
    wake(b)
    b.p4.wait("E_RX")
    uids = [m.uid for m in b.p4.take() if m.name == "E_ANCS_NOTIF"]
    assert 50 <= len(uids) <= 64 and uids == list(range(100 - len(uids), 100)), uids
    b.stats()


@test
def 联网(b):
    """两颗芯片共用一个地址：C6 去拿，P4 要能用，没写明归谁的包给 P4"""
    b.p4.raw(b"W", b"myssid\0mypassword\0")             # 仿真器自带的热点

    def net(text, wait):
        with b.p4.cv:
            assert b.p4.cv.wait_for(lambda: any(x.startswith(text) for x in b.p4.net), wait), f"没等到 {text}，有 {b.p4.net}"

    def ping(text, wait=5):
        with socket.create_connection(("127.0.0.1", b.web), 5) as s:
            s.settimeout(wait)
            s.sendall(text)
            return s.recv(64)
    net("ip 192.168.4.2", 40)
    assert ping(b"awake") == b"awake"
    sleep(b)
    try:
        assert not ping(b"asleep", 1.5), "P4 睡着了还把 Wi-Fi 的包往它那儿送"
    except OSError:
        pass
    assert line(b) == 0, "为 Wi-Fi 的包把 P4 叫起来了"
    wake(b)
    b.sync()
    assert ping(b"again") == b"again"
    b.p4.net.clear()
    b.p4.raw(b"w", b"")
    net("ip 192.168.4.2", 40)
    assert ping(b"back") == b"back", "关了再开，连不回来"


# ---------------------------------------------------------------- 时间、自检、统计

@test
def 对时和闹钟(b):
    def get_time():
        seq = b.p4.send("C_TIME_GET")
        return b.p4.wait("E_TIME", where=lambda m: m.re == seq)

    def alarm(i, at):
        b.p4.send("C_ALARM_SET", struct.pack("<Bq", i, at))
    base = 1797382800000                # 2026-12-16 之后的一个整点
    b.p4.send("C_TIME_SET", struct.pack("<qBB", 1000, 1, 1))        # 1970 年，不该收
    b.p4.send("C_TIME_SET", struct.pack("<qBB", base, 1, 1))
    t = get_time()
    assert t.valid == 1 and 0 <= t.epoch_ms - base < 2000, t
    alarm(0, base + 1500)
    alarm(1, base + 800)
    alarm(3, base + 600000)
    assert b.p4.wait("E_ALARM").id == 1
    assert b.p4.wait("E_ALARM").id == 0
    alarm(2, base - 5)                  # 已经过了就马上报
    assert b.p4.wait("E_ALARM").id == 2
    b.p4.send("C_TIME_SET", struct.pack("<qBB", base + 600001, 1, 2))
    assert b.p4.wait("E_ALARM").id == 3, "时间跳过去了也要报"
    alarm(0, base + 601000)
    alarm(0, 0)
    b.p4.quiet(1.5, "E_ALARM")


@test
def 自检(b):
    echo = bytes(range(256)) * 15
    r = b.diag(1, 0, echo)
    assert r.ok == 1 and r.val == len(echo) and r.data == echo
    assert b.diag(3).val == 1 and b.diag(7).val == 1, "NFC 和启动脚平时都是高"
    b.diag(2, 1)
    assert line(b) == 1
    b.diag(2, 0)
    assert line(b) == 0
    assert b.diag(5).ok == 1
    b.ctl.nearby = [(bytes([i, 1, 2, 3, 4, 0xC5]), -70 + i) for i in range(5)]
    r = b.diag(6, 1)
    assert (r.ok, r.val, r.val2) == (1, 5, -66), r
    assert b.diag(6, 0).ok == 0 and b.diag(99).ok == 0
    b.log("结果", f"32 kHz：{b.diag(4)}（仿真器里没有这颗晶振）")


@test
def 统计(b):
    p = b.owner()
    p.subscribe(ccc(p, CTL_TX))
    a = b.stats()
    for i in range(3):
        b.tx(p.conn, CTL_TX, b"x")
        p.write(h(p, CTL_RX), b"y")
    credits(b, p.conn, 3)
    s = b.stats()
    assert (s.tx_frames - a.tx_frames, s.rx_frames - a.rx_frames, s.tx_dropped - a.tx_dropped) == (3, 3, 0), s
    assert s.rssi == -57 and 0 < s.min_heap <= s.free_heap, s
    b.log("结果", repr(s))


@test
def 电量(b):
    p = b.phone()
    b.join(p)
    p.explore()
    c = p.chars[uuid16(0x2A19)]
    b.p4.send("C_BATT", bytes([73]))
    until("读到 73", lambda: p.read(c["h"]) == b"\x49")
    p.subscribe(c["ccc"])
    b.p4.send("C_BATT", bytes([72]))
    assert p.got() == (c["h"], b"\x48")


@test
def 陌生手机赖着不走(b):
    p = b.phone()
    b.join(p)
    t = b.clock()
    p.wait_gone(60)
    assert 8000 < b.clock() - t < 12000, "该是 10 秒"
    b.p4.wait("E_DISC")


# ---------------------------------------------------------------- 重启、升级

@test
def C6_自己重启(b):
    """配对和地址要留得住，别的 P4 会重发"""
    p = b.owner()
    addr = b.hello().addr
    b.restart()
    boot = b.p4.wait("E_BOOT")
    assert (boot.re, boot.bonds, boot.addr) == (0, 1, addr), boot
    b.hello()
    assert not b.ctl.adv["on"], "P4 还没说，自己就广播了"
    b.join(p)
    p.encrypt()
    e = b.p4.wait("E_ENC")
    assert (e.ok, e.authenticated, e.bonded) == (1, 1, 1), e


@test
def 升级和退回(b):
    """新固件和 P4 说上话才算数；没说上就又重启了，要退回旧的"""
    image = (BUILD / "fw-c6" / "pisen_next_c6.bin").read_bytes()
    assert b.slot == "20000"
    b.upgrade(image)
    assert b.slot == "200000", "没切过去"
    b.restart()
    assert b.slot == "20000", "没退回来"
    b.upgrade(image)
    b.hello()
    b.restart()
    assert b.slot == "200000", "说上话了还退"


# ---------------------------------------------------------------- 最后

def check_logs(b):
    text = (OUT / "c6.log").read_text(errors="replace")
    bad = []
    if SECRET in text:
        bad.append("日志里有通知内容")
    if re.search(r"^(?!\[INFO).*(Guru Meditation|abort\(\)|assert failed|stack overflow)", text, re.M):
        bad.append("C6 崩过，见 c6.log")
    if "ESP_ERROR_CHECK_WITHOUT_ABORT failed" in text:
        bad.append("有一项没设上，见 c6.log")
    errors = sorted({re.sub(r"\(\d+\)", "", x) for x in re.findall(r"^E \(\d+\) .*", text, re.M)})
    print("C6 日志里的错误级别：", *errors, sep="\n  ")
    return bad


def main():
    want = sys.argv[1:]
    b = Bench()
    bad = []
    try:
        for fn in TESTS:
            if want and not any(w in fn.__name__ for w in want):
                continue
            t = time.monotonic()
            b.log("====", fn.__name__)
            try:
                b.fresh()
                fn(b)
                word = "通过"
            except Exception:
                word = "没过"
                bad.append(fn.__name__)
                b.log("没过", traceback.format_exc())
                traceback.print_exc()
            print(f"{word} {fn.__name__}（{time.monotonic() - t:.1f} 秒）", flush=True)
        print(b.stats())
        b.note_stacks()
        print("任务栈最少还剩（字节）：", b.left)
        bad += [f"{k} 的栈快满了" for k, v in b.left.items() if v < 512]
        if b.p4.gaps:
            bad.append(f"消息断号 {b.p4.gaps} 次")
        if b.ctl.unknown:
            print("没实现的 HCI 命令：", " ".join(f"{op:04x}" for op in sorted(set(b.ctl.unknown))))
    finally:
        b.close()
    bad += check_logs(b)
    print(f"没过 {len(bad)} 项：{bad}" if bad else "全部通过")
    sys.exit(bool(bad))


main()
