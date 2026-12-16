"""
test_monkey.py —— 乱来两分钟：乱按、乱点、乱划、拨时间、断线、弄坏、插拔、重启，手机那头乱发，同时一直有人在看画面和状态。
不许崩（地址检查版会把越界、用错内存都报出来），不许卡死，也不许有人不按约定用平台。
PN_SIM_SEED=编号 重来一遍同样的顺序；PN_SIM_MONKEY_S=秒数 改长短。
"""
import os, random, sys, threading, time, unittest
from simlib import *

PARTS = "mic1 mic2 mic3 mic4 spk sd flash touch nfc ble wifi batt temp motor led key_left key_right key_ai".split()
BAD = (Closed, TimeoutError, OSError, http.client.HTTPException, ValueError, AssertionError)
WORDS = ("", "产品评审", "把合同发给张工", "A" * 120, "💡 emoji 和 ✓", "第一行\n第二行", "会" * 40)


class Monkey:
    def __init__(self, s, r):
        self.s, self.r, self.owner, self.p, self.n = s, r, None, None, 0

    def pt(self):
        return [self.r.randrange(768), self.r.randrange(1024)]

    def key(self):
        s, r = self.s, self.r
        k = r.choice(("left", "right", "ai"))
        if r.random() < 0.8:
            s.press(k, r.choice((30, 80, 80, 300, 1200, 1800, 3500)))
        else:                                                                           # 两颗一起按
            for a in ("down", "up"):
                for j in ("left", "right"):
                    s.post("/key", {"key": j, "act": a})
                s.advance(r.choice((200, 2200)))

    def tap(self):
        s, r = self.s, self.r
        t = [t for t in s.get("/texts")["texts"] if t.get("tap")] if r.random() < 0.6 else None
        s.post("/touch", {"tap": [r.choice(t)["x"] + 8, r.choice(t)["y"] + 8] if t else self.pt()})

    def swipe(self):
        a, b, k = self.pt(), self.pt(), self.r.randrange(3, 12)
        self.s.post("/touch", {"path": [[a[0] + (b[0] - a[0]) * i // k, a[1] + (b[1] - a[1]) * i // k, i * 16] for i in range(k + 1)]})

    def fault(self):
        r = self.r
        if r.random() < 0.6:
            self.s.fault()
        else:
            self.s.fault(r.choice(PARTS), r.choice("dead weak noisy slow flaky".split()), ms=r.randrange(20, 400))

    def phone(self):
        """断开；或者连上：主人回来，没有主人就重新配，偶尔是个乱发的陌生人"""
        s, r = self.s, self.r
        if self.p:
            self.p.close()
            self.p = None
            return
        self.p = Phone(s)
        if r.random() < 0.2:
            for c in (DEV_INFO, SIGNED, BIND_REQ, CTL_RX, BULK_RX):
                self.p.send(c, b"" if c == DEV_INFO else r.randbytes(r.randrange(0, 60)))
            self.p.lc(lc=r.choice(["pair", "resume", "num_ok", "?"]), ok=True, ltk="00" * 16)
        elif self.owner and r.random() < 0.9:
            self.p.back(s, self.owner)
        else:
            self.owner = self.p.join(s)

    def op(self):
        """主人发一条：一半像样，一半缺东少西"""
        s, r, p = self.s, self.r, self.p
        if not p or p is not self.owner and not getattr(p, "key", None):
            return
        now, w, i = s.sim("epoch_ms") // 1000, lambda: r.choice(WORDS), lambda: "x%d" % r.randrange(6)
        at = lambda: now + r.choice((-3600, 5, 60, 600, 90000))
        q = r.choice((
            dict(op="card_put", card=dict(id=i(), kind=r.choice(("info", "join", "ride", "price", "todo")), pri=r.randrange(3), show_at=at(), due_at=at(), expire_at=now + 7200, pill=w(), title=w(), body=w(), yes="好", no="不", rev=r.randrange(9))),
            dict(op="todo_sync", rev=r.randrange(99), full=r.random() < 0.5, first=True, more=False, items=[dict(id=i(), title=w(), note=w(), due=at(), remind_at=at(), state=r.choice(("open", "done")), created_at=now, updated_at=now) for _ in range(r.randrange(8))]),
            dict(op="cal_sync", rev=r.randrange(99), full=r.random() < 0.5, first=True, more=False, events=[dict(id=i(), title=w(), start=at(), end=now + 9000, place=w(), join=True) for _ in range(r.randrange(12))]),
            dict(op="settings_set", set=dict(bri=r.randrange(101), vol=r.randrange(101), aod=r.random() < 0.5, dnd=r.random() < 0.3, reduce=r.random() < 0.3, wifi_on=r.random() < 0.8)),
            dict(op="badge_set", badge=dict(rev=r.randrange(99), ready=True, name=w(), org=w(), url="https://card.example/7", nfc=True)),
            dict(op="rec_ctl", do=r.choice(("start", "stop", "mark", "cancel"))), dict(op="rec_list", limit=10), dict(op="rec_watch", on=True), dict(op="fs_stat"), dict(op="state_get"), dict(op="wifi_scan"),
            dict(op="wifi_set", ssid="PISEN-Lab", psk=r.choice(("pisen2026", "wrong"))), dict(op="locate", on=r.random() < 0.5), dict(op="talk_put", items=[dict(id=i(), at=now, who="ai", text=w())]),
            dict(op="ai_put", req_id=i(), phase="result", say=w(), head=w(), body=w()), dict(op="act_put", act_id=i(), run="ding_join", st="running"), dict(op="fs_clean", dry=False),
            dict(op="lan_open", ttl_s=30), dict(op="time_set", epoch_ms=r.choice((0, now * 1000, 4e12)), tz_min=r.choice((480, -480))), dict(op="nope")))
        if r.random() < 0.3 and len(q) > 1:
            q[r.choice([k for k in q if k != "op"])] = r.choice((None, -1, "x" * 400, [], {}, 1e300))
        p.ctl(q)
        for _ in range(3):
            p.pump(0.02)
        p.q.clear()                                                                     # 应答不看，也不回「收到」：核心得自己重发、自己放弃

    def outside(self):
        """身外的事"""
        s, r = self.s, self.r
        r.choice((
            lambda: s.post("/link", {"act": "drop", "ms": r.choice((0, 2000))}), lambda: s.post("/link", {"act": "slow", "kbps": r.choice((4, 60)), "ms": r.choice((0, 80)), "mtu": r.choice((23, 185, 247))}),
            lambda: s.post("/batt", {"pct": r.choice((3, 8, 20, 80, 100)), "ext": r.random() < 0.6, "temp_c": r.randrange(-5, 55)}), lambda: s.post("/thermal", {"on": r.random() < 0.5}),
            lambda: s.post("/usb", {"act": r.choice(("plug", "unplug", "eject"))}, want=None), lambda: s.post("/wifi", {"up": r.random() < 0.7, "fail": r.choice(("", "", "auth", "timeout"))}),
            lambda: s.post("/ancs", {"event": "added", "category": r.choice(("incoming_call", "missed_call", "other")), "title": r.choice(WORDS)}, want=None), lambda: s.post("/nfc", {"tap": True}, want=None),
            lambda: s.raw("POST", "/mic?clear=1&loop=%d" % r.randrange(2), tone(r.randrange(200, 2000), 500)), lambda: s.post("/sd", {"cap": r.choice((10 << 20, 480000000))})))()

    def step(self):
        s, r = self.s, self.r
        r.choices((self.key, self.tap, self.swipe, self.op, self.phone, self.fault, self.outside, lambda: s.advance(r.choice((300, 3000, 60_000, 900_000)), max_ms=1500),
                   lambda: self.power(r.choice(("restart", "restart", "off")), why=r.choice(("soft", "panic", "wdt")))), (10, 14, 8, 14, 3, 2, 4, 6, 0.5))[0]()
        self.n += 1

    def power(self, act, **k):
        self.s.power(act, **(k if act == "restart" else {}))

    def revive(self):
        """刚才那一步没成。进程没了就是崩了；自己关了机、重启了就接着来"""
        s = self.s
        time.sleep(0.2)
        while select.select([s.p.stdout], [], [], 0)[0]:
            s.next_ready()                                                              # 没有下一行 = 进程退了，这里会报错
        for _ in range(50):
            try:
                if s.sim("power") == "on":
                    return
                s.fault()
                s.post("/batt", {"pct": 80, "ext": True, "temp_c": 28})
                s.post("/power", {"act": "on"})
                s.next_ready()
            except BAD:
                assert s.p.poll() is None, "进程退了：\n" + s.stderr()[-6000:]
                time.sleep(0.2)
        raise AssertionError("10 秒没缓过来")


class TestMonkey(unittest.TestCase):
    def test_two_minutes(self):
        seed, secs = int(os.environ.get("PN_SIM_SEED") or time.time()), float(os.environ.get("PN_SIM_MONKEY_S") or 120)
        print("PN_SIM_SEED=%d" % seed, end=" ", file=sys.stderr, flush=True)
        with Sim() as s:
            m, end = Monkey(s, random.Random(seed)), time.monotonic() + secs
            m.owner = m.p = Phone(s).join(s)

            def watch():
                r = random.Random(seed + 1)
                while time.monotonic() < end:
                    try:
                        s.raw("GET", r.choice(("/state", "/texts", "/screen.png", "/log", "/spk.wav", "/wait?path=sim.boots&eq=0&ms=100")), timeout=30)
                    except BAD:
                        pass
                    time.sleep(0.1)

            t = threading.Thread(target=watch)
            t.start()
            while time.monotonic() < end:
                try:
                    m.step()
                except BAD:
                    m.revive()
            t.join()
            print("%d 下，开机 %d 次" % (m.n, s.sim("boots")), end=" ", file=sys.stderr, flush=True)
            if m.p:
                m.p.close()
            self.assertEqual([x for x in s.log()["lines"] if x["tag"] == "违规"], [])


if __name__ == "__main__":
    unittest.main(verbosity=2)
