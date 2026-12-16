"""test_platform.py —— 只测平台层：不管核心里哪些模块写好了，都该过。"""
import hashlib, http.server, os, re, threading, time, unittest
from simlib import *

_shared = {}


def text(path):
    with open(path) as f:
        return f.read()


def shared():
    """大多数测试共用一台，用完把故障、连接这些复原"""
    s = _shared.get("s")
    if not s or s.p.poll() is not None:
        s = _shared["s"] = Sim()
    return s


def tearDownModule():
    if _shared:
        s = _shared.pop("s")
        s.stop()
        s.kill()


class Base(unittest.TestCase):
    def setUp(self):
        self.s = shared()

    def phone(self):
        p = Phone(self.s)
        self.addCleanup(p.close)
        return p

    def paired(self):
        """配好对、没开会话的手机：第一次走完整流程，以后拿旧钥匙连。核心不会往里插自己的消息"""
        s = self.s
        if not hasattr(s, "ltk"):
            with Phone(s) as p:
                s.ltk = p.join(s).ltk
            s.wait("sim.conns.length", eq=0)
        p = self.phone()
        self.assertTrue(p.resume(s.ltk)["ok"])
        s.wait("sim.conns.0.enc", eq="true")
        return p

    def tearDown(self):
        s = self.s
        if s.p.poll() is None:
            s.fault()
            s.post("/link", {"act": "allow"})
            s.post("/link", {"act": "slow", "kbps": 60, "mtu": 247})
            s.wait("sim.conns.length", eq=0, ms=3000, must=False)
            self.assertEqual(s.sim("violations"), 0, [l for l in s.log()["lines"] if l["lv"] == "E"][-5:])


class Boot(unittest.TestCase):
    def test_ready_line_and_state(self):
        with Sim() as s:
            self.assertEqual(sorted(s.r), ["ble", "data", "http", "pid", "power", "ready", "usb"])
            m = s.sim()
            for k in ("now_ms epoch_ms clock_ok screen leds haptics nfc_url conns bonds sleep mic_open spk wifi slots faults stubs").split():
                self.assertIn(k, m)
            self.assertEqual((m["power"], m["boots"], m["boot_why"], m["violations"]), ("on", 1, "power_on", 0))
            self.assertIn("page", s.model())
            self.assertTrue(os.path.samefile(s.usb, os.path.join(s.data, "usb")))
            s.wait("sim.events.RADIO_BOOT", eq=1)

    def test_one_process_per_directory(self):
        with Sim() as s:
            p = subprocess.run([BIN, "--data", s.data], capture_output=True, text=True)
            self.assertEqual(p.returncode, 1)
            self.assertIn("正被另一个", p.stderr)

    def test_identity_follows_directory(self):
        with Sim() as a, Sim() as b:
            ia, ib = a.sim("ble.addr"), b.sim("ble.addr")
            self.assertNotEqual(ia, ib)
            a.power("restart")
            self.assertEqual(a.sim("ble.addr"), ia)

    def test_dies_with_parent(self):
        code = "import sys; sys.path.insert(0, %r); from simlib import *; s = Sim(); print(s.r['pid'], flush=True); os._exit(0)" % os.path.dirname(os.path.abspath(__file__))
        pid = int(subprocess.run(["python3", "-c", code], capture_output=True, text=True, check=True).stdout)
        end = time.monotonic() + 10
        while time.monotonic() < end:
            try:
                os.kill(pid, 0)
            except ProcessLookupError:
                return
            time.sleep(0.1)
        os.kill(pid, 9)
        self.fail("爸爸没了，它还活着")

    def test_restart_twenty_times(self):
        with Sim() as s:
            ports = (s.http, s.ble, s.usb)
            for i in range(20):
                r = s.power("restart")
                self.assertEqual((r["http"], r["ble"], r["usb"]), ports)
            self.assertEqual(s.sim("boots"), 21)
            self.assertEqual(s.raw("GET", "/screen.png")[0], 200)


class Api(Base):
    def test_errors_are_readable(self):
        s = self.s
        for m, path, body, code in (("GET", "/nope", None, 404), ("POST", "/nope", {}, 404), ("PUT", "/state", {}, 405), ("POST", "/key", {}, 400), ("POST", "/key", {"key": "x"}, 400),
                                    ("POST", "/key", b"{oops", 400), ("POST", "/touch", {}, 400), ("POST", "/touch", {"text": "没有这几个字"}, 404), ("POST", "/time", {}, 400),
                                    ("POST", "/batt", {"pct": 101}, 400), ("POST", "/link", {"act": "x"}, 400), ("POST", "/power", {"act": "x"}, 400), ("POST", "/fault", {"part": "x", "mode": "dead"}, 400),
                                    ("POST", "/fault", {"part": "sd", "mode": "x"}, 400), ("POST", "/ancs", {"event": "x"}, 400), ("POST", "/wifi", {"fail": "x"}, 400), ("GET", "/wait?path=model.page", None, 400),
                                    ("POST", "/usb", {"act": "x"}, 400), ("POST", "/port", {"fn": "x"}, 400), ("POST", "/sd", {}, 400), ("GET", "/../src/api.c", None, 404)):
            st, b, _ = s.raw(m, path, body)
            self.assertEqual(st, code, (m, path, body, b))
            self.assertRegex(json.loads(b)["error"], "[一-鿿]")

    def test_panel_page(self):
        st, b, h = self.s.raw("GET", "/")
        self.assertEqual(st, 200)
        self.assertIn("text/html", h["Content-Type"])
        self.assertIn(b"<html", b)

    def test_screen_and_texts(self):
        s = self.s
        st, b, h = s.raw("GET", "/screen.png")
        self.assertEqual((st, h["Content-Type"], b[:8]), (200, "image/png", b"\x89PNG\r\n\x1a\n"))
        self.assertEqual(struct.unpack(">II", b[16:24]), (768, 1024))
        self.assertIn(h["X-Screen"], ("on", "aod", "off"))
        self.assertGreater(int(h["X-Version"]), 0)
        self.assertIn("texts", s.get("/texts"))

    def test_wait_is_not_a_spin(self):
        s = self.s
        pid = str(s.r["pid"])

        def cpu():
            m, sec = subprocess.run(["ps", "-o", "time=", "-p", pid], capture_output=True, text=True).stdout.strip().rsplit(":", 1)
            return int(m.replace(":", "")) * 60 + float(sec)

        a, t = cpu(), time.monotonic()
        self.assertIsNone(s.wait("sim.nfc_url", eq="永远不会有", ms=3000, must=False))
        self.assertAlmostEqual(time.monotonic() - t, 3, delta=0.6)
        self.assertLess(cpu() - a, 1.2)

    def test_wait_operators(self):
        s = self.s
        s.wait("sim.power", eq="on"); s.wait("sim.power", ne="off"); s.wait("sim.now_ms", gt=1); s.wait("sim.boots", lt=1000)
        s.wait("sim.data_or_whatever", exists="false"); s.wait("sim.faults", exists="true"); s.wait("sim.stubs.length", gt=-1)
        s.fault("led", "dead")
        s.wait("sim.faults", has="dead")

    def test_log(self):
        s = self.s
        n = s.log()["next"]
        s.fault("spk", "weak")
        new = s.log(n)
        self.assertTrue(any("spk" in l["msg"] for l in new["lines"]), new)

    def test_key_press_waits(self):
        s = self.s
        t = time.monotonic()
        self.assertTrue(s.press("ai", 400)["felt"])
        self.assertGreaterEqual(time.monotonic() - t, 0.39)
        s.post("/key", {"key": "left", "act": "down"})
        s.post("/key", {"key": "right", "act": "down"})
        self.assertEqual(s.sim("keys"), {"left": True, "right": True, "ai": False})
        s.post("/key", {"key": "left", "act": "down"}, want=400)
        s.post("/key", {"key": "left", "act": "up"})
        s.post("/key", {"key": "right", "act": "up"})


class Clock(Base):
    def test_advance_and_set(self):
        s = self.s
        a = s.sim()
        r = s.advance(3600_000, max_ms=3000)
        self.assertAlmostEqual(r["now_ms"] - a["now_ms"], 3600_000, delta=8000)
        self.assertAlmostEqual(r["epoch_ms"] - a["epoch_ms"], 3600_000, delta=8000)
        r = s.post("/time", {"epoch_ms": 1800000000000})
        self.assertAlmostEqual(r["epoch_ms"], 1800000000000, delta=2000)
        self.assertTrue(r["clock_ok"])
        self.assertFalse(s.post("/time", {"valid": False})["clock_ok"])
        self.assertFalse(s.sim("c6.clock_ok"))
        s.post("/time", {"epoch_ms": int(time.time() * 1000)})

    def test_advance_runs_due_things_in_order(self):
        """拨 10 分钟：每分钟报一次电量的定时一次都不能少"""
        s = self.s
        n = s.sim("events.BATT")
        r = s.advance(600_000, max_ms=20000)
        self.assertFalse(r["jumped"], r)
        self.assertGreaterEqual(s.sim("events.BATT") - n, 10)

    def test_alarm_and_wake(self):
        s = self.s
        e = s.post("/time", {"epoch_ms": 1800000000000})["epoch_ms"]
        s.port("radio.alarm", id=2, at_ms=e + 60_000)
        s.wait("sim.c6.alarms.2", gt=0)
        n, w = s.sim("events.ALARM") or 0, s.sim("events.WAKE") or 0
        s.advance(61_000)
        s.wait("sim.events.ALARM", gt=n)
        if s.stub("power"):                                                             # 管睡觉的模块写好以后由它说什么时候醒
            s.port("sys.allow_sleep", level=1, wake_at=e + 90_000)
            s.advance(31_000)
        else:
            for _ in range(20):
                z = s.sim("sleep")
                if z["wake_at"] and z["level"] != "none":
                    s.advance(max(1, z["wake_at"] - s.sim("epoch_ms") + 1))
                    if (s.sim("events.WAKE") or 0) > w:
                        break
                s.advance(15_000)
        s.wait("sim.events.WAKE", gt=w)
        s.post("/time", {"epoch_ms": int(time.time() * 1000)})


class Files(unittest.TestCase):
    def test_power_cut_drops_what_was_not_synced(self):
        s = Sim()
        d = s.data
        s.own = False
        for v in ("data", "sd"):
            if v == "sd":
                s.port("fs.mount", want=None, vol=v)
            h = s.port("fs.open", vol=v, path="new.txt", mode="w")["h"]
            s.port("fs.write", vol=v, h=h, text="从没同步过")
            h = s.port("fs.open", vol=v, path="part.txt", mode="w")["h"]
            s.port("fs.write", vol=v, h=h, text="存好了|")
            s.port("fs.sync", vol=v, h=h)
            s.port("fs.write", vol=v, h=h, text="没存")
            h = s.port("fs.open", vol=v, path="done.txt", mode="w")["h"]
            s.port("fs.write", vol=v, h=h, text="关过")
            s.port("fs.close", vol=v, h=h)
            h = s.port("fs.open", vol=v, path="done.txt", mode="rw")["h"]
            s.port("fs.write", vol=v, h=h, text="改")
        for v in ("data", "sd"):
            self.assertTrue(os.path.exists(os.path.join(d, v, "new.txt")))
        s.power("cut")
        for v in ("data", "sd"):
            p = lambda n: os.path.join(d, v, n)
            self.assertFalse(os.path.exists(p("new.txt")))
            self.assertEqual(text(p("part.txt")), "存好了|")
            self.assertEqual(text(p("done.txt")), "关过")
        with Sim(data=d) as s:
            self.assertEqual(s.sim("boots"), 2)
        shutil.rmtree(d)

    def test_truncate_old_file_then_cut(self):
        s = Sim()
        d = s.data
        s.own = False
        h = s.port("fs.open", path="a.txt", mode="w")["h"]; s.port("fs.write", h=h, text="旧的"); s.port("fs.close", h=h)
        h = s.port("fs.open", path="a.txt", mode="w")["h"]; s.port("fs.write", h=h, text="新的，没同步")
        s.power("cut")
        self.assertEqual(text(os.path.join(d, "data", "a.txt")), "旧的")
        shutil.rmtree(d)

    def test_stays_inside_its_directory(self):
        with Sim() as s:
            for p in ("../x", "a/../../x", "/etc/../x", "..", "a//b", "./a"):
                s.port("fs.open", want=NOTFOUND, path=p, mode="w")

    def test_sd_faults(self):
        with Sim() as s:
            s.port("fs.mount", want=None, vol="sd")
            h = s.port("fs.open", vol="sd", path="f.bin", mode="w")["h"]
            s.port("fs.write", vol="sd", h=h, text="abc")
            s.port("fs.sync", vol="sd", h=h)
            s.fault("sd", "weak")
            s.port("fs.write", want=IO, vol="sd", h=h, text="x")
            s.fault("sd", "slow", ms=400)
            t = time.monotonic(); s.port("fs.write", vol="sd", h=h, text="x"); self.assertGreaterEqual(time.monotonic() - t, 0.38)
            s.fault("sd", "full")
            s.port("fs.write", want=NOSPACE, vol="sd", h=h, text="y" * 40000)
            self.assertEqual(s.port("fs.space", vol="sd")["free"], 0)
            s.fault("sd", "noisy")
            s.port("fs.seek", vol="sd", h=h)
            self.assertNotEqual(s.port("fs.read", want=None, vol="sd", h=h, n=3)["hex"], b"abc".hex())
            s.fault("sd", "flaky")
            self.assertEqual(sorted({s.port("fs.sync", want=None, vol="sd", h=h)["r"] for _ in range(6)}), [IO, OK])
            s.fault()
            s.post("/sd", {"cap": 1000})
            s.port("fs.write", want=NOSPACE, vol="sd", h=h, text="y" * 40000)
            s.port("fs.close", vol="sd", h=h)
            s.fault("sd", "dead")
            s.port("fs.open", want=NOTFOUND, vol="sd", path="f.bin")


class Ble(Base):
    def test_pair_resume_and_forget(self):
        with Sim() as s:
            with Phone(s) as p:
                self.assertTrue(100000 <= p.pair(s) <= 999999)
                self.assertEqual(s.sim("conns.0.enc"), True)
                self.assertEqual(s.sim("conns.0.subs"), [BIND_EVT, BIND_STATE, CTL_TX, BULK_TX])
                if not s.stub("bind"):
                    self.assertEqual(p.bind(s)["code"], "OK")
                self.assertNotIn(p.ltk, json.dumps(s.get("/state")) + json.dumps(s.log()))
            s.wait("sim.conns.length", eq=0)
            with Phone(s) as q:
                self.assertTrue(q.resume(p.ltk)["ok"])
            s.wait("sim.conns.length", eq=0)
            with Phone(s) as q:
                r = q.resume("ab" * 16)
                self.assertEqual((r["ok"], r["why"]), (False, "NOT_BOUND"))

    def test_phone_says_no(self):
        with Sim() as s, Phone(s) as p:
            p.lc(lc="pair"); p.lc_recv(); p.lc(lc="num_ok", ok=False)
            self.assertEqual(p.lc_recv()["why"], "USER_NO")

    def test_unencrypted_is_dropped(self):
        s = self.s
        p = self.phone()
        n = s.sim("ble.rx_frames")
        for c in (BIND_REQ, CTL_RX, BULK_RX):
            p.send(c, b"x" * 20)
        self.assertEqual(p.read(DEV_INFO)["v"], 1)
        self.assertEqual(s.sim("ble.rx_frames"), n)

    def test_frame_limits(self):
        s = self.s
        p = self.paired()
        n = s.sim("ble.rx_frames")
        p.send(CTL_RX, b"x" * 244)
        p.send(CTL_RX, b"x" * 245)                  # 比 MTU − 3 长：蓝牙上根本写不进去
        s.wait("sim.ble.rx_frames", eq=n + 1)
        p.s.sendall(b"\x77\x01\x00x")               # 没有这个通道：断开
        self.assertTrue(p.wait_closed())

    def test_two_connections_at_most(self):
        s = self.s
        a, b = self.phone(), self.phone()
        s.wait("sim.conns.length", eq=2)
        self.assertTrue(self.phone().wait_closed())
        a.close()
        s.wait("sim.conns.length", eq=1)
        self.phone()
        s.wait("sim.conns.length", eq=2)
        b.close()

    def test_link_control(self):
        s = self.s
        p = self.phone()
        s.wait("sim.conns.length", eq=1)
        s.post("/link", {"act": "drop", "ms": 800})
        self.assertTrue(p.wait_closed())
        self.assertTrue(self.phone().wait_closed())
        time.sleep(0.9)
        self.phone().read(DEV_INFO)
        s.post("/link", {"act": "refuse"})
        self.assertTrue(self.phone().wait_closed())

    def test_backpressure_and_bandwidth(self):
        """一次能放 16 帧；放满回 AGAIN；约 60 KB/s；不丢不乱"""
        s = self.s
        p = self.paired()
        for kbps in (60, 20):
            s.post("/link", {"act": "slow", "kbps": kbps})
            # 配对后最后一帧的 CREDIT 仍可能在路上。先验证 16 个空位，再测满队列。
            end = time.monotonic() + 3
            while s.port("radio.room", want=None, conn=0)["r"] < 16:
                self.assertLess(time.monotonic(), end, "CREDIT 没有归还全部 16 个空位")
                p.pump(0.02)
            no, got, t0 = 0, 0, time.monotonic()
            r = s.port("radio.send", want=None, conn=0, n=244, count=100, no=0)
            self.assertEqual(r["r"], AGAIN)
            self.assertGreaterEqual(r["sent"], 16)
            no = r["sent"]
            rooms = s.sim("events.LINK_ROOM") or 0
            while time.monotonic() - t0 < 3:
                no += s.port("radio.send", want=None, conn=0, n=244, count=100, no=no)["sent"]
                p.pump(0.02)
            while got < no:
                self.assertEqual(struct.unpack_from("<I", p.recv(BULK_TX))[0], got)
                got += 1
            rate = no * 247 / 1024 / (time.monotonic() - t0)
            self.assertAlmostEqual(rate, kbps, delta=kbps * 0.2)
            self.assertGreater(s.sim("events.LINK_ROOM"), rooms)

    def test_control_goes_before_bulk(self):
        s = self.s
        p = self.paired()
        s.post("/link", {"act": "slow", "kbps": 10})
        n = s.port("radio.send", want=None, conn=0, n=244, count=8)["sent"]
        s.port("radio.send", conn=0, chan=CTL_TX, n=20, count=1)
        end, first = time.monotonic() + 5, None
        while first is None and time.monotonic() < end:
            p.pump(1)
            if CTL_TX in p.q:
                first = len(p.q.get(BULK_TX, []))
        self.assertLess(first, n - 2)

    def test_connection_survives_p4_restart(self):
        with Sim() as s:
            p = Phone(s).join(s)
            s.power("restart")
            s.wait("sim.events.LINK_ENC", gt=0)
            self.assertTrue(s.sim("conns.0.enc"))
            self.assertEqual(p.read(DEV_INFO)["v"], 1)
            self.assertFalse(p.closed)
            p.close()

    def test_rules_when_told(self):
        """窗口、点「配对」、清配对、换地址：把核心该说的话直接说给平台"""
        with Sim() as s:
            if not s.stub("bind"):
                self.skipTest("绑定模块是真的，由它说了算，见 test_flows")
            s.port("radio.adv", mode=1, flags=1)
            s.port("radio.pair_window", on=False)
            with Phone(s) as p:
                p.lc(lc="pair")
                self.assertEqual(p.lc_recv()["why"], "PAIR_TIMEOUT")
                s.wait("sim.ble.rejects", eq=1)
                s.advance(10_500)
                self.assertTrue(p.wait_closed(), "陌生手机 10 秒后该请走")
            s.port("radio.pair_window", on=True, seconds=180)
            with Phone(s) as p:
                p.pair(s)
                s.wait("sim.bonds", eq=1)
                s.port("radio.pair_window", on=False)
                with Phone(s) as q:
                    q.lc(lc="pair")
                    self.assertEqual(q.lc_recv()["why"], "BUSY_BOUND")
                a = s.sim("ble.addr")
                s.port("radio.bond_clear")
                self.assertTrue(p.wait_closed())
                s.wait("sim.bonds", eq=0)
                s.port("radio.addr_rotate")
                s.wait("sim.ble.addr", ne=a)
            s.port("radio.adv", mode=0)
            with Phone(s) as p:
                self.assertTrue(p.wait_closed(), "没在广播，连不上")


class C6(Base):
    def test_dead_and_back(self):
        with Sim() as s:
            with Phone(s) as p:
                p.join(s)
                s.fault("c6", "dead")
                self.assertTrue(p.wait_closed())
            s.wait("sim.radio.up", eq="false", ms=30000)
            s.wait("sim.events.RADIO_LOST", gt=0)
            s.fault()
            s.wait("sim.radio.up", eq="true", ms=40000)
            s.wait("sim.c6.talking", eq="true")
            with Phone(s) as p:
                self.assertEqual(p.read(DEV_INFO)["v"], 1)

    def test_clock_comes_back_from_c6(self):
        with Sim("--clock", "1800000000000") as s:
            self.assertTrue(s.sim("clock_ok"))
            s.power("restart")
            s.wait("sim.clock_ok", eq="true")
            self.assertAlmostEqual(s.sim("epoch_ms"), 1800000000000, delta=60_000)
            s.power("off"); s.power("on")
            s.wait("sim.clock_ok", eq="true")

    def test_never_set_clock(self):
        with Sim("--clock", "none") as s:
            self.assertFalse(s.sim("clock_ok"))
            self.assertFalse(s.sim("c6.clock_ok"))

    def test_ancs(self):
        with Sim() as s, Phone(s) as p:
            s.port("radio.ancs_enable", on=True)
            self.assertFalse(s.post("/ancs", {"event": "added", "category": "incoming_call", "title": "王经理"})["seen"])
            p.join(s)
            s.wait("sim.ancs.st", eq="ready")
            s.wait("sim.events.ANCS_NOTIF", gt=0)
            s.port("radio.ancs_enable", on=True)
            uid = s.post("/ancs", {"event": "added", "category": "other", "title": "张工", "flags": ["positive"]})["uid"]
            n = s.sim("events.ANCS_ATTR") or 0
            s.port("radio.ancs_get", uid=uid)
            s.wait("sim.events.ANCS_ATTR", gt=n)
            s.port("radio.ancs_act", uid=uid, positive=True)
            s.wait("sim.ancs.acts.length", gt=0)
            self.assertEqual((s.sim("ancs.acts")[-1]["uid"], s.sim("ancs.acts")[-1]["positive"]), (uid, True))
            self.assertNotIn(uid, s.sim("ancs.uids"))
            u = s.post("/ancs", {"event": "added", "category": "missed_call", "title": "张工"})["uid"]
            s.post("/ancs", {"event": "modified", "uid": u, "message": "2 个未接"})
            s.post("/ancs", {"event": "removed", "uid": u})
            s.post("/ancs", {"event": "removed", "uid": u}, want=400)
            s.post("/ancs", {"allow": False})
            s.wait("sim.ancs.st", eq="denied")
            s.post("/ancs", {"allow": True})
            p.close()
            s.wait("sim.ancs.st", eq="lost")


class UsbPort(Base):
    def test_framing_and_resync(self):
        s = self.s
        s.post("/usb", {"act": "plug"})
        n = s.sim("events.RX") or 0
        with Usb(os.path.join(s.data, "usb")) as u:
            u.flush()
            u.send(CTL_RX, b"\x43" + b"a" * 30, crc=0x1234)                             # CRC 错：丢掉
            os.write(u.fd, b"\x7e\x7e\x10\xff\x7f\x00junk")                              # 杂字节
            time.sleep(0.3)
            u.send(LC, b'{"lc":"usb"}')
            s.wait("sim.events.RX", gt=n)
            s.port("radio.send", conn=3, chan=CTL_TX, n=1000, count=3)
            for i in range(3):
                while True:
                    c, d = u.recv()
                    if c == CTL_TX and len(d) == 1000:
                        break
                self.assertEqual(struct.unpack_from("<I", d)[0], i)

    def test_unplugged_is_deaf(self):
        s = self.s
        s.post("/usb", {"act": "plug"})
        s.post("/usb", {"act": "unplug"})
        self.assertFalse(s.sim("usb.in"))
        n = s.sim("events.RX") or 0
        with Usb(s.usb) as u:
            u.send(LC, b'{"lc":"usb"}')
            time.sleep(0.4)
        self.assertEqual(s.sim("events.RX") or 0, n)
        s.port("radio.send", want=LINK, conn=3, n=10)
        s.post("/usb", {"act": "plug"})


class Sound(Base):
    def setUp(self):
        super().setUp()
        self.s.raw("POST", "/mic?clear=1&loop=0", b"")

    def tearDown(self):
        for u in ("rec", "ask", "listen"):
            self.s.port("mic.close", use=u)
        self.s.port("play.stop")
        super().tearDown()

    def grab(self, use="listen", n=15):
        s, pk, t = self.s, [], []
        end = time.monotonic() + 20
        while len(pk) < n:
            self.assertLess(time.monotonic(), end, "麦没出声")
            r = s.port("mic.take", use=use)
            pk += [bytes.fromhex(x) for x in r["pkts"]]
            if r["pkts"]:
                t.append((r["t0"], r["t1"], len(r["pkts"])))
            time.sleep(0.05)
        return pk, t

    def test_mic_hears_what_was_pushed(self):
        s = self.s
        s.raw("POST", "/mic?clear=1", tone(440, 3000))
        s.port("mic.open", use="listen")
        pk, t = self.grab(n=20)
        self.assertEqual(t[0][0], 0)
        for a, b in zip(t, t[1:]):
            self.assertEqual(b[0], a[1] + 60)                                           # 时间轴一包 60，不跳
        pcm = Opus().dec(pk)
        self.assertAlmostEqual(pitch(pcm[6400:]), 440, delta=15)
        self.assertGreater(rms_db(pcm[6400:]), -20)
        self.assertGreater(s.sim("mic.level"), -25)
        self.assertLess(sum(map(len, pk)) / len(pk) * 8 / 0.06, 40000)

    def test_quiet_room(self):
        s = self.s
        s.port("mic.open", use="rec")
        pk, _ = self.grab("rec")
        self.assertLess(rms_db(Opus().dec(pk)), -70)
        self.assertLess(s.sim("mic.level"), -80)

    def test_three_uses_together(self):
        s = self.s
        s.raw("POST", "/mic?clear=1&loop=1", tone(600, 1200))
        for u in ("rec", "ask", "listen"):
            s.port("mic.open", use=u)
        s.port("mic.open", want=STATE, use="ask")
        s.wait("sim.mic_open.length", eq=3)
        for u in ("rec", "ask", "listen"):
            pk, t = self.grab(u, 12)
            self.assertEqual(t[0][0], 0)
            self.assertAlmostEqual(pitch(Opus().dec(pk)[6400:]), 600, delta=20)
        s.port("mic.close", use="ask")
        s.port("mic.take", use="ask")
        time.sleep(0.3)
        self.assertEqual(s.port("mic.take", use="ask")["pkts"], [])

    def test_broken_mics(self):
        s = self.s
        s.raw("POST", "/mic?clear=1&loop=1", tone(500, 1200))
        s.fault("mic1", "dead")
        s.port("mic.open", use="rec")
        self.assertGreater(rms_db(Opus().dec(self.grab("rec")[0])[6400:]), -20, "坏一颗，另外三颗顶得上")
        for i in (2, 3, 4):
            s.fault("mic%d" % i, "dead")
        time.sleep(0.2)
        s.port("mic.take", use="rec")
        self.assertLess(rms_db(Opus().dec(self.grab("rec")[0])[9600:]), -80, "全坏了就是静音")
        s.wait("sim.mic.level", eq=-96)

    def feed(self, pk, id=1):
        s, i = self.s, 0
        while i < len(pk):
            i += s.port("play.feed", want=None, id=id, pkts=[p.hex() for p in pk[i:i + 40]])["fed"]
            if i < len(pk):
                time.sleep(0.1)

    def test_speaker_plays_in_real_time(self):
        s = self.s
        s.port("volume", pct=100)
        n = s.sim("events.PLAY") or 0
        t0 = s.sim("now_ms")
        s.port("play.open", id=7)
        self.feed(Opus().enc(tone(700, 1500)), 7)
        s.port("play.eof", id=7)
        self.assertGreater(s.sim("spk.buffered_ms"), 900)
        s.wait("sim.events.PLAY", gt=n + 1)
        took = s.sim("now_ms") - t0
        self.assertTrue(1400 < took < 3500, took)
        pcm = wav(s.raw("GET", "/spk.wav?since=%d" % t0)[1])
        self.assertAlmostEqual(len(pcm) / 32, s.sim("now_ms") - t0, delta=400)
        loud = [i for i in range(0, len(pcm) - 640, 640) if rms_db(pcm[i:i + 640]) > -30]
        self.assertAlmostEqual(len(loud) * 20, 1500, delta=150)
        self.assertAlmostEqual(pitch(pcm[loud[5]:loud[-5]]), 700, delta=20)

    def test_tone_volume_and_broken_speaker(self):
        s = self.s

        def beep():
            t = s.sim("now_ms")
            s.port("tone", hz=1000, ms=300)
            s.wait("sim.spk.tones", eq=0)
            time.sleep(0.1)
            return rms_db(max((lambda w: [w[i:i + 3200] for i in range(0, len(w), 3200)])(wav(s.raw("GET", "/spk.wav?since=%d" % t)[1])), key=rms_db))
        s.port("volume", pct=100)
        full = beep()
        self.assertAlmostEqual(full, -12, delta=1.5)
        s.port("volume", pct=50)
        self.assertAlmostEqual(beep(), full - 11, delta=1.5)
        s.fault("spk", "weak"); self.assertAlmostEqual(beep(), full - 31, delta=2)
        s.fault("spk", "dead"); self.assertLess(beep(), -90)

    def test_half_duplex(self):
        """喇叭在说话时：说一句、旁听拿到静音包，听记照录；时间都不断"""
        s = self.s
        s.raw("POST", "/mic?clear=1&loop=1", tone(500, 1200))
        pk = Opus().enc(tone(900, 4000))
        s.port("play.open", id=2)
        self.feed(pk, 2)
        s.wait("sim.spk.st", eq="play")
        for u in ("rec", "ask"):
            s.port("mic.open", use=u)
        rec, ask = self.grab("rec")[0], self.grab("ask")[0]
        self.assertGreater(rms_db(Opus().dec(rec)[6400:]), -20)
        self.assertLess(rms_db(Opus().dec(ask[:10])), -80)
        s.port("play.stop")
        s.wait("sim.spk.st", eq="idle")
        s.port("mic.take", use="ask")
        self.assertGreater(rms_db(Opus().dec(self.grab("ask")[0])[6400:]), -20)

    def test_starve_and_give_up(self):
        s = self.s
        a = s.sim("spk.starves")
        s.port("play.open", id=3)
        self.feed(Opus().enc(tone(900, 600)), 3)
        s.wait("sim.spk.starves", gt=a, ms=8000)
        self.assertEqual(s.sim("spk.st"), "wait")
        s.advance(9000)
        s.wait("sim.spk.st", eq="idle")


class Ota(unittest.TestCase):
    def put(self, s, target, img, step=40000):
        off = s.port("ota.begin", target=target, size=len(img))["off"]
        while off < len(img):
            s.port("ota.write", off=off, hex=img[off:off + step].hex())
            off += len(img[off:off + step])
        return s.port("ota.finish", sha256=hashlib.sha256(img).hexdigest())

    def img(self, ver, n=100_000):
        return b"PNSIM %s\n" % ver.encode() + os.urandom(n)

    def test_trial_confirm_and_rollback(self):
        with Sim() as s:
            v0 = s.sim("slots.p4")
            self.put(s, 1, self.img("1.2.0"))
            s.port("ota.apply")
            self.assertEqual(s.sim("slots.st"), "ready")
            s.power("restart")
            self.assertEqual((s.sim("slots.p4"), s.sim("slots.st"), s.sim("boot_why")), ("1.2.0", "trial", "ota"))
            s.port("ota.begin", want=STATE, target=1, size=100)                          # 没确认时不许再升 P4
            s.power("restart")                                                          # 没确认就重启：退回
            self.assertEqual((s.sim("slots.p4"), s.sim("slots.st"), s.sim("boot_why")), (v0, "confirmed", "ota"))
            self.put(s, 1, self.img("1.3.0"))
            s.port("ota.apply")
            s.power("restart")
            s.port("ota.on_trial", want=1)
            s.port("ota.confirm")
            s.power("restart")
            self.assertEqual((s.sim("slots.p4"), s.sim("slots.st")), ("1.3.0", "confirmed"))

    def test_refuses(self):
        with Sim() as s:
            s.port("ota.begin", want=-12, target=9, size=10)
            s.port("ota.begin", want=ARG, target=1, size=0)
            s.port("ota.begin", want=TOOBIG, target=1, size=0x480001)
            s.port("ota.write", want=STATE, off=0, text="x")
            s.port("ota.begin", target=1, size=10)
            s.port("ota.write", want=STATE, off=5, text="x")
            s.port("ota.write", want=TOOBIG, off=0, text="x" * 11)
            s.port("ota.write", off=0, text="0123456789")
            s.port("ota.apply", want=STATE)
            s.port("ota.finish", want=CRC, sha256="00" * 32)
            s.port("ota.apply", want=STATE)
            self.put(s, 1, b"not an image at all, but the hash is right")
            s.port("ota.apply", want=CRC)

    def test_resume_at_block_after_restart(self):
        with Sim() as s:
            img = self.img("2.0.0", 200_000)
            s.port("ota.begin", target=1, size=len(img))
            for off in range(0, 160_000, 40_000):
                s.port("ota.write", off=off, hex=img[off:off + 40_000].hex())
            self.assertEqual(s.port("ota.begin", target=1, size=len(img), off=160_000)["off"], 160_000)
            s.power("restart")
            off = s.port("ota.begin", target=1, size=len(img), off=160_000)["off"]
            self.assertEqual(off, 131_072)
            s.port("ota.write", off=off, hex=img[off:].hex())
            s.port("ota.finish", sha256=hashlib.sha256(img).hexdigest())

    def test_c6_and_res(self):
        with Sim() as s:
            self.put(s, 2, self.img("0.2.7", 3000))
            n = s.sim("events.RADIO_BOOT")
            s.port("ota.apply")
            s.wait("sim.events.RADIO_BOOT", gt=n, ms=15000)
            self.assertEqual(s.sim("slots.c6"), "0.2.7")
            self.put(s, 3, self.img("0.5.0", 3000))
            s.port("ota.apply")
            s.power("restart")
            self.assertEqual((s.sim("slots.c6"), s.sim("slots.res")), ("0.2.7", "0.5.0"))


class Diag(Base):
    # 部件 → 完全坏掉时哪一项该报出来
    PART = {"mic1": "mic.ch1.noise mic.alive", "mic2": "mic.alive", "mic3": "mic.alive", "mic4": "mic.map", "spk": "spk.loop", "sd": "sd.mount", "flash": "flash.rw data.rw", "touch": "tp.id tp.grid",
            "panel": "disp.dsi", "nfc": "nfc.tag nfc.rw", "c6": "c6.sdio.echo", "ble": "rf.ble", "wifi": "rf.wifi", "batt": "pwr.batt_in", "motor": "motor.run"}

    def all(self):
        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../protocol/selftest.json")) as f:
            return json.load(f)["items"]

    def test_every_item_has_a_believable_reading(self):
        s = self.s
        self.paired()
        s.port("radio.ancs_enable", on=True)
        s.port("radio.wifi_join", ssid="PISEN-Lab", psk="pisen2026")
        s.wait("sim.wifi.st", eq="up")
        s.post("/batt", {"ext": True})
        s.post("/usb", {"act": "plug"})
        for it in self.all():
            i = it["id"]
            if i in ("key.left", "key.right", "key.ai", "c6.reset"):
                continue
            r = s.port("diag.run", id=i)
            self.assertEqual(r["judge"], "human" if it["by"] == "human" else "pass", (i, r))
        s.port("radio.wifi_leave")
        s.post("/batt", {"ext": False})

    def test_keys_wait_for_a_person(self):
        s = self.s
        for i, k in (("key.left", "left"), ("key.right", "right"), ("key.ai", "ai")):
            got = []
            t = threading.Thread(target=lambda: got.append(s.port("diag.run", id=i)))
            t.start()
            time.sleep(0.5)
            s.press(k, 150)
            t.join(15)
            self.assertEqual(got[0]["judge"], "pass")
            self.assertAlmostEqual(got[0]["val"], 150, delta=80)

    def test_c6_reset(self):
        self.assertEqual(self.s.port("diag.run", id="c6.reset")["judge"], "pass")

    def test_broken_parts_show_up(self):
        s = self.s
        for part, items in self.PART.items():
            s.fault()
            s.fault(part, "dead")
            bad = {i: s.port("diag.run", id=i)["judge"] for i in items.split()}
            self.assertTrue(any(v in ("fail", "absent") for v in bad.values()), (part, bad))
            s.fault()
            if part == "c6":
                s.wait("sim.radio.up", eq="true", ms=40000)
                s.wait("sim.c6.talking", eq="true", ms=20000)

    def test_unknown_and_crash(self):
        s = self.s
        s.port("diag.run", want=-12, id="no.such")
        with Sim() as t:
            t.port("diag.crash", want=NOTFOUND)
            t.power("restart", why="panic")
            self.assertEqual(t.sim("boot_why"), "panic")
            self.assertEqual(t.port("diag.crash")["size"], os.path.getsize(os.path.join(t.data, "data/crash/last.bin")))
            self.assertEqual(t.port("diag.run", id="chip.crash")["judge"], "fail")


class Faults(Base):
    """坏了的部件，真功能也真的坏"""

    def test_keys_touch_motor_led_nfc(self):
        s = self.s
        s.fault("key_ai", "dead")
        self.assertFalse(s.press("ai", 50)["felt"])
        s.fault("touch", "dead")
        self.assertFalse(s.post("/touch", {"tap": [384, 500]})["felt"])
        s.fault("motor", "dead")
        n = s.buzzed()
        s.port("sys.haptic", h=1)
        self.assertEqual(s.buzzed(), n)
        s.fault("led", "dead")
        s.port("sys.led", led=2, mode=1)
        self.assertEqual(s.sim("leds.rec"), "off")
        s.fault("nfc", "dead")
        s.port("sys.nfc_url", want=IO, url="https://x")
        s.post("/nfc", {"tap": True}, want=400)
        s.fault()
        self.assertTrue(s.press("ai", 50)["felt"])
        n = s.buzzed()
        s.port("sys.haptic", h=1)
        self.assertGreater(s.buzzed(), n)
        self.assertEqual(s.sim("leds.rec"), "on")
        s.port("sys.led", led=2, mode=0)
        s.port("sys.nfc_url", url="https://card.example/7")
        n = s.sim("events.NFC_FIELD") or 0
        self.assertEqual(s.post("/nfc", {"tap": True})["url"], "https://card.example/7")
        self.assertEqual(s.sim("events.NFC_FIELD"), n + 2)

    def test_panel_dead_is_black(self):
        s = self.s
        self.assertFalse(is_black(s.raw("GET", "/screen.png")[1]))
        s.fault("panel", "dead")
        self.assertTrue(is_black(s.raw("GET", "/screen.png")[1]))

    def test_battery_and_temperature(self):
        s = self.s
        s.post("/batt", {"pct": 40, "temp_c": 30})
        s.fault("batt", "weak")
        self.assertLess(s.sim("batt.pct"), 40)
        s.fault("temp", "weak")
        self.assertGreater(s.sim("batt.temp_c"), 45)

    def test_weak_and_flaky_ble(self):
        s, p = self.s, self.paired()
        s.fault("ble", "weak")
        t = time.monotonic()
        n = s.port("radio.send", want=None, conn=0, n=244, count=16)["sent"]
        for _ in range(n):
            p.recv(BULK_TX)
        self.assertGreater(time.monotonic() - t, n * 0.02)                              # 60 KB/s 的六分之一
        s.fault("ble", "flaky")
        self.assertTrue(p.wait_closed(15))
        s.fault("ble", "dead")
        with Phone(s) as p:
            self.assertTrue(p.wait_closed())


class Web(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    seen = []

    def go(self):
        n = int(self.headers.get("Content-Length") or 0)
        Web.seen.append((self.command, self.path, dict(self.headers), self.rfile.read(n)))
        code, body, extra = 200, b"hello", {}
        if self.path == "/jump":
            code, extra = 302, {"Location": "/ok"}
        if self.path == "/away":
            code, extra = 302, {"Location": "http://example.com/"}
        if self.path == "/big":
            body = b"x" * 300_000
        if self.path == "/slow":
            time.sleep(3)
        self.send_response(code)
        for k, v in extra.items():
            self.send_header(k, v)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    do_GET = do_POST = do_PUT = go

    def log_message(self, *_):
        pass


class Server(http.server.ThreadingHTTPServer):
    def handle_error(self, *_):                                                         # 那头故意中途挂断的，不用打印
        pass


class Net(Base):
    @classmethod
    def setUpClass(cls):
        cls.web = Server(("127.0.0.1", 0), Web)
        threading.Thread(target=cls.web.serve_forever, daemon=True).start()
        cls.url = "http://127.0.0.1:%d" % cls.web.server_port

    @classmethod
    def tearDownClass(cls):
        cls.web.shutdown()
        cls.web.server_close()

    def up(self):
        self.s.port("radio.wifi_join", ssid="PISEN-Lab", psk="pisen2026")
        self.s.wait("sim.wifi.st", eq="up")
        self.addCleanup(lambda: (self.s.port("radio.wifi_leave"), self.s.wait("sim.wifi.st", eq="off")))

    def test_wifi(self):
        s = self.s
        n = s.sim("events.WIFI_SCAN") or 0
        s.port("radio.wifi_scan")
        s.wait("sim.events.WIFI_SCAN", gt=n)
        s.port("radio.wifi_join", ssid="PISEN-Lab", psk="wrongwrong")
        s.wait("sim.wifi.st", eq="failed")
        s.port("radio.wifi_join", want=ARG, ssid="PISEN-Lab", psk="short")
        self.up()
        s.post("/wifi", {"up": False})
        s.wait("sim.wifi.st", ne="up")
        s.post("/wifi", {"up": True})
        s.wait("sim.wifi.st", eq="up", ms=40000)
        s.port("radio.wifi_leave")
        s.wait("sim.wifi.st", eq="off")
        s.post("/wifi", {"aps": [{"ssid": "隔壁", "rssi": -80, "psk": "12345678"}]})
        s.port("radio.wifi_join", ssid="PISEN-Lab", psk="pisen2026")
        s.wait("sim.wifi.st", eq="failed")
        s.post("/wifi", {"aps": [{"ssid": "PISEN-Lab", "rssi": -47, "psk": "pisen2026"}, {"ssid": "PISEN-Guest", "rssi": -60}]})
        self.assertNotIn("pisen2026", json.dumps(s.get("/state")) + json.dumps(s.log()))

    def test_http(self):
        s = self.s
        s.port("http", want=LINK, url=self.url + "/ok")                                  # 没连 Wi-Fi
        self.up()
        self.assertEqual(s.port("http", url=self.url + "/ok")["body"], "hello")
        self.assertEqual(s.port("http", url=self.url + "/jump")["status"], 200)
        Web.seen.clear()
        s.port("http", method="POST", url=self.url + "/p", headers="X-A: 1\nContent-Type: text/plain", text="正文")
        m, p, h, b = Web.seen[-1]
        self.assertEqual((m, p, h["X-A"], h["User-Agent"], b.decode()), ("POST", "/p", "1", "PISEN-Next", "正文"))
        for u in ("http://example.com/", "https://127.0.0.1.example.com/", "http://user@127.0.0.1/", "ftp://127.0.0.1/", self.url + "/away"):
            s.port("http", want=LINK, url=u)
        s.port("http", want=TOOBIG, url=self.url + "/big")
        s.port("http", want=TIMEOUT, url=self.url + "/slow", timeout_ms=800)
        h = s.port("fs.open", path="up.bin", mode="w")["h"]
        s.port("fs.write", h=h, text="file body"); s.port("fs.close", h=h)
        s.port("http", method="PUT", url=self.url + "/up", path="up.bin")
        self.assertEqual((Web.seen[-1][0], Web.seen[-1][3]), ("PUT", b"file body"))
        s.port("http", want=NOTFOUND, method="PUT", url=self.url + "/up", path="none.bin")
        s.port("fs.unlink", path="up.bin")

    def test_lan_records(self):
        s = self.s
        s.port("radio.lan_listen", want=LINK)
        self.up()
        port = s.port("radio.lan_listen", ttl_s=20)["port"]
        n, d = s.sim("events.RX") or 0, s.sim("events.LINK_DOWN") or 0
        c = socket.create_connection(("127.0.0.1", port))
        s.wait("sim.wifi.lan", eq="up")
        c.sendall(struct.pack("<H", 40) + b"z" * 40)                                     # 解不开的：真核心会关掉它
        s.wait("sim.events.RX", gt=n)
        with self.assertRaises(OSError):
            socket.create_connection(("127.0.0.1", port), timeout=1).recv(1) or (_ for _ in ()).throw(OSError())
        c.close()
        s.wait("sim.events.LINK_DOWN", gt=d)
        s.wait("sim.wifi.lan", eq="off")
        s.port("radio.lan_listen", ttl_s=5)
        s.advance(6000)
        s.wait("sim.wifi.lan", eq="off")


class Power(unittest.TestCase):
    def test_off_on_and_long_hold(self):
        with Sim() as s:
            s.post("/batt", {"pct": 55})
            r = s.power("off")
            self.assertEqual(r["power"], "off")
            self.assertIsNone(s.get("/state")["model"])
            s.post("/touch", {"tap": [1, 1]}, want=409)
            with Phone(s) as p:
                self.assertTrue(p.wait_closed())
            s.press("left")
            self.assertEqual(s.next_ready()["power"], "on")
            self.assertEqual(s.sim("batt.pct"), 55)
            s.post("/key", {"key": "left", "act": "down"})
            s.advance(8100)                                                             # 左键按住 8 秒：硬件直接断电
            self.assertEqual(s.next_ready()["power"], "off")

    def test_outside_world_outlives_the_clip(self):
        """坏了的部件、盘多大、周围的热点、空中的快慢、电量和插着的线，不归背夹管：重启、关机再开都还在"""
        with Sim() as s:
            s.fault("mic2", "noisy")
            s.fault("sd", "slow", ms=70)
            s.post("/sd", {"cap": 64 << 20})
            s.post("/wifi", {"aps": [{"ssid": "咖啡店", "rssi": -61, "psk": "latte-2026"}], "fail": "timeout"})
            s.post("/link", {"act": "slow", "kbps": 20, "ms": 15, "mtu": 185})
            s.post("/batt", {"pct": 33, "ext": True, "temp_c": 31})
            s.post("/usb", {"act": "plug"})

            def look():
                t = s.sim()
                return [t["faults"], t["fs"]["sd"]["cap"], t["wifi"]["aps"], t["wifi"]["fail"], [t["ble"][k] for k in ("kbps", "lag_ms", "mtu")], [t["batt"][k] for k in ("pct", "ext", "temp_c")], t["usb"]["in"]]
            was = look()
            self.assertEqual(was, [{"mic2": "noisy", "sd": "slow"}, 64 << 20, ["咖啡店"], "timeout", [20, 15, 185], [33, True, 31], True])
            s.power("restart", why="wdt")
            self.assertEqual(look(), was)
            s.power("off")
            s.power("on")
            self.assertEqual(look(), was)

    def test_shipped_needs_long_press(self):
        with Sim() as s:
            s.port("sys.shipped")
            s.power("off")
            s.post("/key", {"key": "left", "ms": 300}, want=400)
            s.post("/key", {"key": "left", "ms": 2300})
            self.assertEqual(s.next_ready()["power"], "on")

    def test_usb_drive_needs_unmounted_disk(self):
        with Sim() as s:
            s.port("fs.unmount", want=None, vol="sd")
            s.port("sys.usb_drive", on=True)
            s.port("fs.mount", want=STATE, vol="sd")
            n = s.sim("events.USB_DRIVE_END") or 0
            s.post("/usb", {"act": "eject"})
            s.wait("sim.events.USB_DRIVE_END", gt=n)


if __name__ == "__main__":
    unittest.main(verbosity=2)
