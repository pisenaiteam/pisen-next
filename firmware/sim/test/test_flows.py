"""
test_flows.py —— 隔着真核心走业务：按键、点屏、手机那头的协议，看屏上写了什么、盘上存了什么。
用到的模块还顶着就跳过（看 sim.stubs），写好一个自动多测几条。
"""
import glob, os, random, sys, time, unittest
from simlib import *


class Flow(unittest.TestCase):
    need = ""
    bound = True

    @classmethod
    def setUpClass(cls):
        with Sim() as s:
            cls.stubs = set(s.sim("stubs"))

    def setUp(self):
        lack = self.stubs & set((self.need + " " + getattr(getattr(self, self._testMethodName), "need", "")).split())
        if lack:
            self.skipTest("还顶着：" + " ".join(sorted(lack)))
        self.s = Sim()
        self.addCleanup(self.s.kill)
        if self.bound:
            self.p = Phone(self.s).join(self.s)
            self.addCleanup(lambda: self.p.close())
            self.home()

    def tearDown(self):
        s = self.s
        if s.p.poll() is None:
            bad = s.sim("violations")
            lines = [x for x in s.log()["lines"] if x["tag"] == "违规"]
            s.stop()
            self.assertEqual(bad, 0, lines[-5:])

    def home(self):
        """绑定收尾那几屏（核对、绑好了、开机动画）走完，停在主页"""
        s = self.s
        end = time.monotonic() + 20
        while s.model("page") != "HOME":
            self.assertLess(time.monotonic(), end, s.model("page"))
            s.advance(3000)
            s.press("left", 60)
        s.advance(2000)                                                                 # 刚换到主页那一下不认按键
        self.assertEqual(s.model("ov"), "NONE")

    def texts(self):
        return [t["text"] for t in self.s.get("/texts")["texts"]]

    def sees(self, word, ms=5000):
        """屏上出现这几个字"""
        end = time.monotonic() + ms / 1000
        while not any(word in t for t in self.texts()):
            self.assertLess(time.monotonic(), end, (word, self.texts()))
            time.sleep(0.1)

    def reboot(self, power="restart"):
        """存盘攒着的先写完，再重启，手机自己连回来"""
        self.s.advance(1500)
        self.p.close()
        self.s.power(power)
        self.p = Phone(self.s).back(self.s, self.p)

    def saved(self):
        """等录音在盘上封好，取最新那场"""
        end = time.monotonic() + 15
        while True:
            it = self.p.ask(op="rec_list", limit=10)["data"]["items"]
            if it and it[0]["state"] != "recording" and it[0]["dur_ms"]:
                return it[0]
            self.assertLess(time.monotonic(), end, it)
            time.sleep(0.2)


def also(mods):
    """这一条还要用到哪些模块"""
    def deco(f):
        f.need = mods
        return f
    return deco


class Bind(Flow):
    need = "conn session rpc bind"
    bound = False

    def test_bind_then_come_back(self):
        s = self.s
        p = Phone(s)
        i = p.read(DEV_INFO)
        self.assertEqual(i["st"], "unbound")
        p.join(s)
        self.assertEqual(p.read(BIND_STATE)["st"], "bound")
        s.wait("model.sys.linked", eq="true")
        p.close()
        s.wait("model.sys.linked", ne="true")
        for how in ("restart", "cut"):
            if how == "cut":
                s.own = False
                d = s.data
                s.advance(1500)
                s.power("cut")
                s.p.stdout.close()
                s.__init__(data=d)
                s.own = True
            else:
                s.power("restart")
            q = Phone(s).back(s, p)
            self.assertEqual(q.read(DEV_INFO)["id"], i["id"])
            q.close()

    def test_local_issuer(self):
        with Phone(self.s) as p:
            p.pair(self.s)
            self.assertEqual(p.bind(self.s, kid=255, acct="这台手机")["code"], "OK")
            self.assertTrue(p.open()["ok"])

    def test_numbers_differ(self):
        s = self.s
        with Phone(s) as p:
            p.lc(lc="pair")
            n = p.lc_recv()
            s.wait("model.pair.code", eq="%06d" % n["code"])
            s.press("right", 60)
            self.assertEqual(p.lc_recv()["why"], "USER_NO")
        self.assertEqual(s.sim("bonds"), 0)

    def test_low_battery_refuses(self):
        s = self.s
        s.post("/batt", {"pct": 6, "ext": False})
        with Phone(s) as p:
            p.pair(s)
            self.assertEqual(p.bind(s)["code"], "LOW_BATT")

    def test_old_token_refused(self):
        """读到挑战数以后过了 5 分钟才来"""
        s = self.s
        with Phone(s) as p:
            p.pair(s)
            chal = p.read(DEV_INFO)["chal"]
            s.advance(301_000)
            self.assertIn(chal, (chal, p.read(DEV_INFO)["chal"]))
            self.assertEqual(p.bind(s)["code"], "TOKEN_EXPIRED")


class Owner(Flow):
    """已经有主人了"""
    need = "conn session rpc bind settings state"

    def test_stranger_is_turned_away(self):
        s, p = self.s, self.p
        with Phone(s) as q:
            q.lc(lc="pair")
            self.assertEqual(q.lc_recv()["why"], "BUSY_BOUND")
            p.push("reject_evt")
            s.advance(11_000)
            self.assertTrue(q.wait_closed())
        self.assertTrue(p.ask(op="state_get")["ok"])

    def test_settings_survive_restart(self):
        s = self.s
        self.assertTrue(self.p.ask(op="settings_set", set={"bri": 33})["ok"])
        s.wait("model.sys.bri", eq=33)
        self.reboot()
        s.wait("model.sys.bri", eq=33)

    def test_battery_reaches_phone(self):
        s = self.s
        s.post("/batt", {"pct": 8, "ext": False, "temp_c": 31})
        self.assertTrue(self.p.push("state", batt=8)["low"])

    @also("wipe")
    def test_unbind_wipes_everything(self):
        s, p = self.s, self.p
        addr = s.sim("ble.addr")
        i = p.read(DEV_INFO)
        priv, _ = test_key(1)
        t = b"PN1" + bytes([2, 1, len(i["id"])]) + i["id"].encode() + p.bid + os.urandom(16) + struct.pack("<I", s.sim("epoch_ms") // 1000)
        p.ctl({"t": t.hex(), "s": sign(priv, t).hex()}, chan=SIGNED, want=False)
        r = p.msg(BIND_EVT)[2]
        self.assertEqual((r["op"], r["code"]), ("unbind", "OK"))
        self.assertTrue(p.wait_closed(15))
        s.wait("sim.bonds", eq=0, ms=15000)
        s.wait("sim.ble.addr", ne=addr, ms=15000)
        for _ in range(50):
            try:
                with Phone(s) as q:
                    j = q.read(DEV_INFO)
            except (Closed, OSError):
                j = {}
            if j.get("st") == "unbound":
                break
            time.sleep(0.2)
        self.assertEqual((j["st"], j["ended"]["why"], j["ended"]["bid"]), ("unbound", "unbind", p.bid.hex()))


class Day(Flow):
    need = "conn session rpc bind"

    @also("card")
    def test_card_pops_on_time_and_left_key_answers(self):
        s, p = self.s, self.p
        now = s.sim("epoch_ms") // 1000
        self.assertTrue(p.ask(op="card_put", card={"id": "c1", "kind": "info", "pri": 1, "show_at": now + 600, "expire_at": now + 3600, "pill": "王敏改了时间", "title": "王敏把会改到四点", "yes": "知道了", "no": "晚点再说", "rev": 1})["ok"])
        p.close()                                                                       # 手机不在身边也照常弹
        s.advance(601_000)
        s.wait("model.home.card_id", eq="c1")
        self.assertEqual(s.sim("screen.mode"), "on")                                    # 到点把屏点亮，振一下
        self.assertEqual(s.sim("haptics")[-1]["kind"], "soft")
        self.sees("王敏把会改到四点")
        s.advance(1100)                                                                 # 刚冒出来的一秒内按了不算，怕手指正要按别的
        s.press("left", 60)
        s.wait("model.home.card_id", ne="c1")
        self.p = Phone(s).back(s, p)
        self.assertEqual(self.p.push("card_ack", id="c1")["key"], "yes")

    @also("agenda card")
    def test_meeting_card_before_it_starts(self):
        """日程早就同步好，手机不在身边，开会前背夹自己提醒（手机在的话由手机发入会卡）"""
        s, p = self.s, self.p
        at = (s.sim("epoch_ms") // 60000 + 40) * 60
        self.assertTrue(p.ask(op="cal_sync", rev=1, full=True, first=True, more=False, events=[{"id": "e1", "title": "产品评审", "start": at, "end": at + 3600, "place": "3 楼会议室", "join": True}])["ok"])
        p.close()
        s.advance(at * 1000 - s.sim("epoch_ms") - 298_000)                              # 提前 5 分钟，刚过 2 秒
        s.wait("model.home.has_card", eq="true")
        self.sees("产品评审")
        self.sees("手机没连上，没法替你加入")

    @also("agenda")
    def test_todo_syncs_and_survives(self):
        s, p = self.s, self.p
        now = s.sim("epoch_ms") // 1000
        self.assertTrue(p.ask(op="todo_sync", rev=1, full=True, first=True, more=False, items=[{"id": "t1", "title": "把合同发给张工", "due": now + 900, "remind_at": now + 900, "state": "open", "created_at": now, "updated_at": now}])["ok"])
        r = p.ask(op="todo_pull", limit=8)
        self.assertEqual([t["id"] for t in r["data"]["items"]], ["t1"])
        self.reboot()
        r = self.p.ask(op="todo_pull", limit=8)
        self.assertEqual([t["title"] for t in r["data"]["items"]], ["把合同发给张工"])

    @also("badge")
    def test_badge_by_nfc(self):
        """BADGE-01：右键亮名片，别的手机贴上来读得到网址；收起以后碰了没反应"""
        s, p = self.s, self.p
        self.assertTrue(p.ask(op="badge_set", badge={"rev": 1, "ready": True, "name": "林先生", "org": "PISEN", "title": "产品", "url": "https://card.example/7", "nfc": True})["ok"])
        s.press("right", 60)
        s.wait("model.page", eq="BADGE")
        s.wait("sim.nfc_url", eq="https://card.example/7")
        self.assertEqual(s.post("/nfc", {"tap": True})["url"], "https://card.example/7")
        self.assertTrue(p.push("badge_show", tapped=True))
        s.press("right", 60)
        s.wait("model.page", ne="BADGE")
        s.wait("sim.nfc_url", eq="")
        self.assertEqual(s.post("/nfc", {"tap": True})["url"], "")

    @also("net")
    def test_wifi_from_phone(self):
        s, p = self.s, self.p
        self.assertTrue(p.ask(op="wifi_scan")["ok"])
        while True:
            e = p.push("wifi_evt", timeout=10)
            if e.get("scan"):
                break
        self.assertIn("PISEN-Lab", [a["ssid"] for a in e["scan"]])
        self.assertTrue(p.ask(op="wifi_set", ssid="PISEN-Lab", psk="pisen2026")["ok"])
        s.wait("sim.wifi.st", eq="up", ms=10000)
        self.reboot()                                                                   # 记住了，开机自己连
        s.wait("sim.wifi.st", eq="up", ms=15000)
        self.assertEqual([a["ssid"] for a in self.p.ask(op="wifi_list")["data"]["saved"]], ["PISEN-Lab"])


class Line(Flow):
    """三条线：蓝牙上的长消息、局域网直连、USB 产线会话"""
    need = "conn session rpc bind"

    @also("agenda")
    def test_long_message_both_ways(self):
        """一条 6 KB 的消息切成三十来片，去和回都要拼得对。每片多大跟着 MTU 走"""
        s, p = self.s, self.p
        now = s.sim("epoch_ms") // 1000
        items = [{"id": "t%d" % i, "title": "第%d条" % i + "长" * 36, "note": "说明" * 59, "state": "open", "created_at": now, "updated_at": now} for i in range(8)]
        self.assertTrue(p.ask(op="todo_sync", rev=1, full=True, first=True, more=False, items=items)["ok"])
        n = s.sim("ble.tx_frames")
        r = p.ask(op="todo_pull", limit=8)["data"]["items"]
        self.assertGreater(s.sim("ble.tx_frames") - n, 15)
        self.assertEqual({t["id"]: (t["title"], t["note"]) for t in r}, {t["id"]: (t["title"], t["note"]) for t in items})

    @also("lan net agenda")
    def test_lan_direct(self):
        s, p = self.s, self.p
        self.assertEqual(p.ask(op="lan_open", ttl_s=20)["ok"], False)                   # 还没连上 Wi-Fi
        self.assertTrue(p.ask(op="wifi_set", ssid="PISEN-Lab", psk="pisen2026")["ok"])
        s.wait("sim.wifi.st", eq="up", ms=10000)
        r = p.ask(op="lan_open", ttl_s=20)
        self.assertTrue(r["ok"], r)
        with Lan(p, r["data"]) as q:
            self.assertTrue(q.ask(op="state_get")["ok"])
            now = s.sim("epoch_ms") // 1000
            q.ctl({"op": "todo_sync", "rev": 2, "full": True, "first": True, "more": False, "items": [{"id": "a", "title": "走局域网来的", "state": "open", "created_at": now, "updated_at": now}]}, mtu=4096)
            self.assertTrue(q.got()[2]["ok"])
            self.assertEqual(p.ask(op="todo_pull", limit=8)["data"]["items"][0]["title"], "走局域网来的")      # 两条线是同一个会话
            s.post("/wifi", {"up": False})                                              # 热点没了，直连跟着断
            self.assertTrue(q.wait_closed(15))
        s.wait("sim.wifi.lan", eq="off", ms=10000)


class Factory(Flow):
    need = "conn session rpc bind"
    bound = False

    def test_usb_session(self):
        """产线：写号、按键、锁定，全走 USB。锁定以后一律拒绝"""
        s = self.s
        s.post("/usb", {"act": "plug"})
        with Usb(s.usb) as u:
            u.flush()
            os.write(u.fd, u.frame(LC, b'{"lc":"usb"}') + u.frame(DEV_INFO))            # 产线工具一打开串口就是这样连着说两句
            c, d = u.recv()
            self.assertEqual((c, json.loads(d)["st"]), (DEV_INFO, "unbound"))
            self.assertTrue(u.op(op="fac_info")["ok"])
            self.assertFalse(u.op(op="todo_pull", limit=1)["ok"])                       # 业务的东西不从产线口出去
            self.assertEqual(u.op(op="fac_lock")["error"], "not_found")                 # 号都没写，不许锁
            r = u.op(op="fac_write", device_id="PSN-4E1A-07C2", sn="SN0001", hw="V3", secret=os.urandom(32).hex())
            self.assertTrue(r["ok"], r)
            r = u.op(op="fac_info")["data"]
            self.assertEqual((r["device_id"], r["sn"], r["hw"], r["locked"]), ("PSN-4E1A-07C2", "SN0001", "V3", False))
            s.wait("sim.ble.name", has="4E1A")
            s.advance(120_000)
            self.assertEqual(s.sim("screen.mode"), "off")
            self.assertTrue(u.op(op="fac_key", key="right", ms=100)["ok"])              # 不碰键，用命令按一下：屏亮了
            s.wait("sim.screen.mode", eq="on")
            self.assertTrue(u.op(op="fac_lock")["ok"])
            self.assertEqual(u.op(op="fac_key", key="right", ms=100)["error"], "denied")
        self.assertTrue(s.sim("shipped"))
        s.power("restart")
        with Phone(s) as p:
            self.assertEqual(p.read(DEV_INFO)["id"], "PSN-4E1A-07C2")


class Talk(Flow):
    """按住 AI 键说话"""
    need = "conn session rpc bind ai voice keys"

    def hold(self, ms=2500):
        """按住说这么久再松开"""
        s = self.s
        s.raw("POST", "/mic?clear=1&loop=1", tone(440, 1000))
        s.post("/key", {"key": "ai", "act": "down"})
        s.wait("sim.mic_open", has="ask")
        time.sleep(ms / 1000)
        s.post("/key", {"key": "ai", "act": "up"})

    def asked(self):
        """手机这头收到的那一句：(ai_begin, PCM)"""
        b = self.p.push("ai_begin")
        e = self.p.push("ai_end", timeout=15, req_id=b["req_id"])
        self.assertFalse(e["cancelled"])
        pcm = Opus().dec(self.p.heard(b["stream"], e["ms"] // 60))
        self.assertAlmostEqual(pitch(pcm[16000:]), 440, delta=15)
        return b, pcm

    @also("play")
    def test_ask_and_answer(self):
        """边按边说，手机一字不落收到；回话上屏，声音从喇叭出来"""
        s, p = self.s, self.p
        self.hold()
        b, pcm = self.asked()
        self.assertEqual((b["kind"], b["page"]), ("ask", "HOME"))
        self.assertGreater(len(pcm) / 32, 2300)                                         # 一按下就开麦，开头不丢
        s.wait("sim.mic_open.length", eq=0)
        self.assertTrue(p.ask(op="ai_put", req_id=b["req_id"], phase="thinking", say="明天几点开会")["ok"])
        s.wait("model.ai.say", eq="明天几点开会")
        self.assertTrue(p.ask(op="ai_put", req_id=b["req_id"], phase="result", say="明天几点开会", head="明天 10:00 产品评审", body="三楼会议室", keep=True)["ok"])
        s.wait("model.ai.head", eq="明天 10:00 产品评审")
        self.assertEqual(p.ask(op="play_begin", play_id=9, kind="reply")["error"], "denied")                     # 回复默认不出声
        self.assertTrue(p.ask(op="settings_set", set={"say_reply": True, "night": False})["ok"])
        n = s.sim("now_ms")
        self.assertTrue(p.ask(op="play_begin", play_id=9, kind="reply")["ok"])
        p.say(9, Opus().enc(tone(660, 1800)))
        self.assertTrue(p.ask(op="play_end", play_id=9)["ok"])
        p.push("play_evt", play_id=9, st="started")
        self.assertFalse(p.push("play_evt", timeout=15, play_id=9, st="done").get("lost"))
        out = wav(s.raw("GET", "/spk.wav?since=%d" % n)[1])
        loud = [out[i:i + 3200] for i in range(0, len(out) - 3199, 3200) if rms_db(out[i:i + 3200]) > -30]      # 每 100 毫秒看一眼响没响
        self.assertAlmostEqual(len(loud) * 100, 1800, delta=250)
        self.assertAlmostEqual(pitch(b"".join(loud[1:-1])), 660, delta=20)

    def test_too_short_is_dropped(self):
        s = self.s
        s.press("ai", 700)
        s.wait("sim.mic_open.length", eq=0)
        s.advance(1000)
        with self.assertRaises(TimeoutError):
            self.p.push("ai_end", timeout=1, cancelled=False)

    @also("card")
    def test_said_while_away(self):
        """手机不在身边：先记在背夹里，断电也还在；连上以后先问一句，答应了才补发"""
        s, p = self.s, self.p
        p.close()
        s.wait("model.sys.linked", ne="true")
        self.hold()
        s.wait("model.ai.body", has="先记下")
        s.advance(3000)
        s.power("off")
        s.power("on")
        self.p = Phone(s).back(s, p)
        s.advance(4000)                                                                 # 开机动画走完
        s.wait("model.home.has_card", eq="true", ms=10000)
        self.assertNotIn("ai_begin", [m["type"] for m in self.p.pushed])                # 还没点头，不替他做主
        s.advance(1100)
        s.press("left", 60)
        self.asked()


class Files(Flow):
    """手机把录音取走"""
    need = "conn session rpc bind rec reclib fsman keys nav xfer"

    def setUp(self):
        super().setUp()
        s = self.s
        s.raw("POST", "/mic?clear=1&loop=1", tone(440, 1000))
        s.press("left", 1700)
        s.wait("sim.mic_open", has="rec")
        s.advance(45_000)                                                               # 一段够大：超过一个窗口（64 KB），要确认了才接着发
        s.press("left", 1700)
        s.wait("sim.mic_open.length", eq=0, ms=10000)
        self.rec = self.saved()
        self.segs = self.p.ask(op="rec_get", id=self.rec["id"])["data"]["segs"]
        self.assertGreater(self.segs[0]["bytes"], 65536)

    def disk(self, seg):
        f = glob.glob(os.path.join(self.s.data, "sd/rec/*", self.rec["id"], "seg_%04d.opus" % seg["n"]))
        self.assertEqual(len(f), 1)
        with open(f[0], "rb") as h:
            return h.read()

    def test_fetch_and_resume(self):
        """取到一半走远了，连回来从断的地方接着取，拼起来和盘上一个字节不差"""
        s, p, g = self.s, self.p, self.segs[0]
        name = "seg_%04d" % g["n"]
        a, size = p.fetch("rec", self.rec["id"], name, until=lambda n: n >= 20000)
        p.close()
        self.p = p = Phone(s).back(s, p)
        b, _ = p.fetch("rec", self.rec["id"], name, off=len(a))
        self.assertEqual((a + b, size, zlib.crc32(a + b)), (self.disk(g), g["bytes"], g["crc32"]))
        self.assertEqual(p.ask(op="rec_ack", id=self.rec["id"], seg=g["n"], crc32=g["crc32"])["data"]["acked"], 1)

    def test_speed_follows_the_air(self):
        """蓝牙慢，文件就慢；期间别的消息照样插得进来"""
        s, p, g = self.s, self.p, self.segs[0]
        s.post("/link", {"act": "slow", "kbps": 40})
        t = time.monotonic()
        p.fetch("rec", self.rec["id"], "seg_%04d" % g["n"], until=lambda n: n >= 60000)
        took = time.monotonic() - t
        self.assertGreater(took, 60000 / 40960 * 0.6)
        t = time.monotonic()
        self.assertTrue(p.ask(op="state_get")["ok"])
        self.assertLess(time.monotonic() - t, 3)

    @also("lan net")
    def test_fetch_over_lan(self):
        s, p = self.s, self.p
        self.assertTrue(p.ask(op="wifi_set", ssid="PISEN-Lab", psk="pisen2026")["ok"])
        s.wait("sim.wifi.st", eq="up", ms=10000)
        g = self.segs[0]
        with Lan(p, p.ask(op="lan_open", ttl_s=20)["data"]) as q:
            self.assertEqual(q.fetch("rec", self.rec["id"], "seg_%04d" % g["n"])[0], self.disk(g))
            self.assertEqual(q.fetch("rec", self.rec["id"], "seg_%04d" % g["n"], until=lambda n: n > 30000 and p.close())[0], self.disk(g))       # 取到一半蓝牙断了：这条线还在，接着传完

    def test_no_such_file(self):
        for name in ("seg_0099", "../meta", "/etc/hosts", "seg_0001/.."):
            r = self.p.ask(op="file_open", src="rec", id=self.rec["id"], file=name)
            self.assertFalse(r["ok"], (name, r))


class Update(Flow):
    """手机送升级包来。签名用 protocol/fixtures 里公开的测试钥匙"""
    need = "conn session rpc bind xfer ota"

    def begin(self, target, ver, img, kid=3):
        h = hashlib.sha256(img).digest()
        t = b"PN1" + bytes([5, 3, {"p4": 1, "c6": 2, "res": 3}[target], len(ver)]) + ver.encode() + struct.pack("<I", len(img)) + h
        return self.p.ask(op="ota_begin", target=target, ver=ver, size=len(img), sha256=h.hex(), kid=3, sig=sign(test_key(kid)[0], t).hex())

    def load(self, target, ver, size=90_000):
        """送完、验过，就等换上"""
        p, img = self.p, b"PNSIM %s\n" % ver.encode() + os.urandom(size)
        r = self.begin(target, ver, img)
        self.assertTrue(r["ok"], r)
        p.put(r["data"]["xfer"], img)
        self.assertTrue(p.ask(op="ota_end", target=target)["ok"])
        p.push("ota_evt", timeout=15, st="ready", target=target)

    def back(self):
        self.p.close()
        self.p = Phone(self.s).back(self.s, self.p)

    def test_resume_then_take_over(self):
        """送到一半走远了，回来从写好的地方接着送；换上以后自己试运行，没事就转正，告诉手机"""
        s, img = self.s, b"PNSIM 1.2.0\n" + os.urandom(200_000)
        r = self.begin("p4", "1.2.0", img)
        self.assertEqual(r["data"]["off"], 0)
        self.p.put(r["data"]["xfer"], img, until=lambda n: n > 80_000)
        self.back()
        r = self.begin("p4", "1.2.0", img)["data"]
        self.assertGreater(r["off"], 60_000)
        self.p.put(r["xfer"], img, off=r["off"])
        self.assertTrue(self.p.ask(op="ota_end", target="p4")["ok"])
        self.p.push("ota_evt", timeout=15, st="ready")
        self.assertTrue(self.p.ask(op="ota_apply")["ok"])
        s.next_ready()                                                                  # 它自己重启
        self.assertEqual((s.sim("slots.p4"), s.sim("slots.st"), s.sim("boot_why")), ("1.2.0", "trial", "ota"))
        self.back()
        s.advance(6000)
        s.wait("sim.slots.st", eq="confirmed")
        self.assertEqual(self.p.push("ota_evt", st="done")["ver"], "1.2.0")
        self.assertEqual(self.p.read(DEV_INFO)["fw"], "1.2.0")

    def test_bad_version_falls_back(self):
        """新版本起来以后无线一直不通：两分钟没过检查，自己退回旧版本，下次连上告诉手机"""
        s, v0 = self.s, self.s.sim("slots.p4")
        self.load("p4", "1.3.0")
        self.assertTrue(self.p.ask(op="ota_apply")["ok"])
        s.fault("c6", "dead")
        s.next_ready()
        self.assertEqual((s.sim("slots.p4"), s.sim("slots.st")), ("1.3.0", "trial"))
        s.advance(125_000)
        s.next_ready()
        s.fault()
        self.assertEqual((s.sim("slots.p4"), s.sim("slots.st")), (v0, "confirmed"))
        s.wait("sim.radio.up", eq="true", ms=20000)
        self.back()
        self.assertEqual(self.p.push("ota_evt", st="failed")["ver"], "1.3.0")

    def test_radio_chip(self):
        """给无线芯片换程序：主控不重启，蓝牙断一会儿自己回来"""
        s = self.s
        self.load("c6", "0.2.7", 3000)
        n = s.sim("boots")
        self.assertTrue(self.p.ask(op="ota_apply")["ok"])
        self.assertTrue(self.p.wait_closed(30))
        s.wait("sim.slots.c6", eq="0.2.7", ms=30000)
        s.wait("sim.radio.up", eq="true", ms=20000)
        self.back()
        self.p.push("ota_evt", timeout=15, st="done", target="c6")
        self.assertEqual(s.sim("boots"), n)

    def test_refuses(self):
        s, img = self.s, b"PNSIM 9.9.9\n" + os.urandom(1000)
        self.assertEqual(self.begin("p4", "9.9.9", img, kid=1)["error"], "bad_sig")     # 别人签的，一个字节都不许写
        s.post("/batt", {"pct": 20, "ext": False})
        self.assertEqual(self.begin("p4", "9.9.9", img)["error"], "low_batt")
        self.assertFalse(self.p.ask(op="ota_apply")["ok"])


class Rec(Flow):
    need = "conn session rpc bind rec reclib fsman keys nav"

    def start(self):
        s = self.s
        s.press("left", 1700)
        s.wait("sim.mic_open", has="rec")
        s.wait("sim.leds.rec", ne="off")

    def finish(self):
        self.s.press("left", 1700)
        self.s.wait("sim.mic_open.length", eq=0, ms=10000)
        return self.saved()

    def sound(self, rec):
        """把盘上这场的每一段拆出来解码，接成一条 PCM"""
        f = sorted(glob.glob(os.path.join(self.s.data, "sd/rec/*", rec["id"], "seg_*.opus")))
        self.assertTrue(f, rec)
        return Opus().dec([k for p in f for k in ogg_packets(p)])

    def test_record_by_left_key(self):
        """REC-02 的前半：按 1.7 秒开始，短按标一下，再按 1.7 秒结束；录到的就是说的"""
        s = self.s
        s.raw("POST", "/mic?clear=1&loop=1", tone(440, 1000))
        self.start()
        time.sleep(3)
        s.press("left", 60)
        time.sleep(2)
        r = self.finish()
        self.assertGreater(r["dur_ms"], 4500)
        self.assertEqual(r["marks"], 1)
        pcm = self.sound(r)
        self.assertAlmostEqual(len(pcm) / 32, r["dur_ms"], delta=400)
        self.assertAlmostEqual(pitch(pcm[32000:]), 440, delta=15)
        self.assertGreater(rms_db(pcm[32000:]), -20)

    def test_short_and_long_press_do_not_start(self):
        s = self.s
        s.press("left", 800)
        s.press("left", 3400)
        time.sleep(0.5)
        self.assertEqual(s.sim("mic_open"), [])

    def test_broken_mics_record_silence(self):
        s = self.s
        s.raw("POST", "/mic?clear=1&loop=1", tone(440, 1000))
        for i in (1, 2, 3, 4):
            s.fault("mic%d" % i, "dead")
        self.start()
        time.sleep(3)
        self.assertLess(rms_db(self.sound(self.finish())), -80)

    def test_power_cut_keeps_what_was_recorded(self):
        """REC-09：录着录着断电，开机后那一场还在，最多丢最后几秒"""
        s = self.s
        s.raw("POST", "/mic?clear=1&loop=1", tone(440, 1000))
        self.start()
        time.sleep(8)
        s.power("off")
        self.p.close()
        s.power("on")
        self.p = Phone(s).back(s, self.p)
        r = self.saved()
        self.assertTrue(r.get("recovered"), r)
        self.assertGreater(r["dur_ms"], 4000)
        self.assertAlmostEqual(pitch(self.sound(r)[32000:]), 440, delta=15)

    def test_no_disk(self):
        """FS-10：录音盘不在，别的照常，按住左键写不可用，不开始录"""
        s = self.s
        s.fault("sd", "dead")
        self.reboot()
        self.home()
        s.post("/key", {"key": "left", "act": "down"})
        self.sees("录音盘")
        s.post("/key", {"key": "left", "act": "up"})
        time.sleep(1)
        self.assertEqual(s.sim("mic_open"), [])

    def test_disk_dies_while_recording(self):
        """FS-15 的后半：录着录着一直报错，自己停下，存好的还在"""
        s = self.s
        s.raw("POST", "/mic?clear=1&loop=1", tone(440, 1000))
        self.start()
        time.sleep(6)
        s.fault("sd", "weak")
        s.advance(90_000, max_ms=30_000)                                                # 写不进的先攒在内存里，攒满 80 秒才认输
        s.wait("sim.mic_open.length", eq=0)
        s.fault()
        s.advance(60_000)                                                               # 盘好了，过一阵自己重挂，把内存里的补写进去
        r = self.saved()
        self.assertGreater(r["dur_ms"], 80_000)
        self.assertEqual(r["end"], "error")
        self.assertAlmostEqual(pitch(self.sound(r)[32000:]), 440, delta=15)


if __name__ == "__main__":
    unittest.main(verbosity=2)


class TouchWorkflow(Flow):
    """Navigate the real tab bar and tap visible controls. Read back over the phone link."""
    def shot(self, name):
        folder = os.getenv('PN_E2E_SHOTS')
        if folder:
            time.sleep(.4)
            with open(os.path.join(folder, name + '.png'), 'wb') as image:
                image.write(self.s.raw('GET', '/screen.png')[1])

    def tap_text(self, text):
        self.sees(text)
        time.sleep(.45)  # page transition input guard
        self.assertTrue(self.s.post('/touch', {'text': text})['felt'])

    def test_complete_and_record(self):
        s, p = self.s, self.p
        self.assertFalse(self.stubs)
        now = s.sim('epoch_ms') // 1000
        title = '核对样机装配清单'
        todo = dict(id='t1', title=title, due=now+900, remind_at=now+900,
                    state='open', created_at=now, updated_at=now)
        self.assertTrue(p.ask(op='todo_sync', rev=1, full=True, first=True, more=False, items=[todo])['ok'])
        self.shot('home')
        s.post('/touch', {'tap': [466, 945]})
        self.sees(title)
        self.shot('agenda')
        self.tap_text(title)
        self.sees('推迟')
        self.shot('actions')
        self.tap_text('完成')
        self.sees('已完成')
        self.shot('done')
        saved = p.ask(op='todo_pull', limit=8)['data']['items'][0]
        self.assertEqual((saved['id'], saved['state']), ('t1', 'done'))
        time.sleep(.45)
        s.post('/touch', {'tap': [564, 945]})
        self.sees('开始会议听记')
        self.shot('records')
        self.tap_text('开始会议听记')
        self.sees('开始录音')
        self.shot('meet')
        s.raw('POST', '/mic?clear=1&loop=1', tone(440, 1000))
        self.tap_text('开始录音')
        self.sees('标记此处')
        self.shot('rec')
        self.tap_text('标记此处')
        self.sees('1 处重点')
        self.shot('marked')
        time.sleep(3)
        self.tap_text('结束录音')
        self.sees('完成')
        self.shot('minutes')
        row = self.saved()
        self.assertEqual((row['marks'],row['state']), (1,'saved'))
        self.assertGreater(row['bytes'],0)
        self.assertGreaterEqual(row['dur_ms'],3000)
        print('readback',row['state'],row['dur_ms'],row['bytes'],row['marks'])
