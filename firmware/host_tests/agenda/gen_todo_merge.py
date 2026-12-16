#!/usr/bin/env python3
"""生成 protocol/fixtures/todo_merge.json：待办合并和重复待办的样本，固件（C）和 App（Dart）共用。

期望结果不是用被测代码算的：每个样本里「哪一组听谁的」是照 docs/02-协议.md 第 11 节人手写的（pick），
下面的 rules() 再按文档另推一遍，两者不一致就报错退出。重复待办用逐日试的笨办法算，和固件的公式无关。

用法：python3 firmware/host_tests/agenda/gen_todo_merge.py          重写样本
      python3 firmware/host_tests/agenda/gen_todo_merge.py --check  只核对文件是不是最新的
"""
import calendar
import json
import sys
from datetime import date, datetime, timedelta, timezone
from pathlib import Path

OUT = Path(__file__).resolve().parents[3] / "protocol/fixtures/todo_merge.json"
CN = timezone(timedelta(hours=8))
VALID = 1735689600  # 2025-01-01，比它小就是没对过时


def at(mon, day, h=0, m=0, s=0, year=2026, tz=CN):
    return int(datetime(year, mon, day, h, m, s, tzinfo=tz).timestamp())


# ------------------------------------------------------------------ 合并

TEXT = ["title", "note", "src", "assignee", "action", "pri", "g_text"]
TIME = ["due", "all_day", "remind_at", "snooze_until", "repeat", "g_time"]
STATE = ["state", "done_at", "g_state"]
GROUPS = {"text": TEXT, "time": TIME, "state": STATE}

C0 = at(12, 14, 10)  # 建的时候
T = [at(12, 16, 9, 10 * i) for i in range(6)]  # 后来的六个时刻：09:00 09:10 … 09:50
DUE = at(12, 16, 16)


def todo(**kw):
    """一条两边都有、很久没动过的待办。kw 里给 None 表示去掉这个字段。"""
    t = dict(id="td-0011223344556677", title="确认物料清单", due=DUE, state="open", created_at=C0, updated_at=C0,
             rev=7, g_text=C0, g_time=C0, g_state=C0)
    t.update(kw)
    return {k: v for k, v in t.items() if v is not None}


def mk(t, **kw):
    """在 t 上改几个字段"""
    return {k: v for k, v in {**t, **kw}.items() if v is not None}


def done(t, when, stamp=None):
    s = when if stamp is None else stamp
    return mk(t, state="done", done_at=s or None, g_state=s, updated_at=max(t["updated_at"], s))


def gone(t, when):
    return mk(t, state="deleted", g_state=when, updated_at=max(t["updated_at"], when))


def reopen(t, when):
    return mk(t, state="open", done_at=None, g_state=when, updated_at=max(t["updated_at"], when))


def title(t, s, when, **kw):
    return mk(t, title=s, g_text=when, updated_at=max(t["updated_at"], when), **kw)


def due(t, d, when):
    return mk(t, due=d, g_time=when, updated_at=max(t["updated_at"], when))


def later(t, until, when):
    return mk(t, snooze_until=until, g_time=when, updated_at=max(t["updated_at"], when))


def ok(x):
    return x >= VALID


def rules(base, clip, phone):
    """照文档再推一遍：每一组听谁的。"""
    out = {}
    for g, key in (("text", "g_text"), ("time", "g_time")):
        c, p = clip.get(key, 0), phone.get(key, 0)
        if base is not None:
            c_mod, p_mod = c != base.get(key, 0), p != base.get(key, 0)
        else:
            c_mod, p_mod = c > clip["created_at"], p > phone["created_at"]
        if not ok(c):
            who = "phone"  # 规则 4
        elif c_mod and not p_mod:
            who = "clip"
        elif p_mod and not c_mod:
            who = "phone"
        elif not c_mod and base is not None:
            who = "phone"
        else:
            who = "clip" if c > p else "phone"
        out[g] = who
    cs, ps = clip["state"], phone["state"]
    c, p = clip.get("g_state", 0), phone.get("g_state", 0)
    if base is not None:
        key = lambda t: (t.get("g_state", 0), t["state"])
        c_mod, p_mod = key(clip) != key(base), key(phone) != key(base)
        if not c_mod or not p_mod:
            out["state"] = "clip" if c_mod else "phone"
            return out
    else:
        if (cs == "deleted") != (ps == "deleted"):
            out["state"] = "clip" if cs == "deleted" else "phone"
            return out
        c_mod = cs != "open" or c > clip["created_at"]
        p_mod = ps != "open" or p > phone["created_at"]
        if c_mod != p_mod:
            out["state"] = "clip" if c_mod else "phone"
            return out
    if (cs == "deleted") != (ps == "deleted"):  # 规则 1
        out["state"] = "clip" if cs == "deleted" else "phone"
    elif not ok(c):  # 规则 4
        out["state"] = "clip" if cs == "done" else "phone"
    else:
        out["state"] = "clip" if c > p else "phone"
    return out


def expect(base, clip, phone, pick):
    if pick is None:
        return None
    if phone is None:
        return clip
    if clip is None:
        return phone
    out = {"id": phone["id"]}
    side = {"clip": clip, "phone": phone}
    for g, fields in GROUPS.items():
        for f in fields:
            if f in side[pick[g]]:
                out[f] = side[pick[g]][f]
    made = [t["created_at"] for t in (clip, phone) if ok(t["created_at"])]
    out["created_at"] = min(made) if made else phone["created_at"]
    out["updated_at"] = max(clip["updated_at"], phone["updated_at"])
    if "reminded_at" in clip or "reminded_at" in phone:
        out["reminded_at"] = max(clip.get("reminded_at", 0), phone.get("reminded_at", 0))
    if "rev" in phone:
        out["rev"] = phone["rev"]
    return out


CASES = []


def case(name, base, clip, phone, pick):
    """pick = 'CPC' 这样三个字母：文字、时间、状态各听谁的（C 背夹，P 手机）；None = 这一条不该留着；'*' = 只有一边有"""
    if pick in (None, "*"):
        want = None if pick is None else {}
    else:
        want = dict(zip(("text", "time", "state"), ({"C": "clip", "P": "phone"}[x] for x in pick)))
        again = rules(base, clip, phone)
        if want != again:
            sys.exit(f"「{name}」手写的是 {want}，按规则推出来是 {again}")
    for t in (base, clip, phone):  # 协议里的上限。样本超了，背夹解码时会截短，比的就不是合并了
        if t and (len(t["title"].encode()) > 120 or len(t.get("note", "").encode()) > 360):
            sys.exit(f"「{name}」的文字超过协议上限")
    CASES.append(dict(name=name, base=base, clip=clip, phone=phone, expect=expect(base, clip, phone, want)))


def build_cases():
    b = todo()
    new_phone = lambda t: mk(t, rev=9)  # 手机改过，版本号会变大

    # —— 只有一边动过 ——
    case("两边都没动", b, b, b, "PPP")
    case("只有背夹完成", b, done(b, T[1]), b, "PPC")
    case("只有背夹推迟", b, later(b, at(12, 16, 20), T[1]), b, "PCP")
    case("只有背夹删除", b, gone(b, T[1]), b, "PPC")
    case("只有手机改标题", b, b, new_phone(title(b, "确认物料清单和交期", T[1])), "PPP")
    case("只有手机改到期时间", b, b, new_phone(due(b, at(12, 17, 10), T[1])), "PPP")
    case("只有手机完成", b, b, new_phone(done(b, T[1])), "PPP")
    case("只有手机删除", b, b, new_phone(gone(b, T[1])), "PPP")
    d = done(b, T[0])
    case("完成以后背夹重新打开", d, reopen(d, T[2]), d, "PPC")
    case("完成以后手机重新打开", d, d, new_phone(reopen(d, T[2])), "PPP")

    case("背夹完成又改回没做，手机没动", b, reopen(done(b, T[1]), T[2]), b, "PPC")
    case("背夹改了标题和说明，手机改了到期时间", b, title(b, "确认物料清单和交期", T[1], note="先看注塑件", pri=1, assignee="王敏", action=dict(type="callback", label="回电", arg="cl-7"),
         src=dict(type="call", ref="cl-7", who="王敏")), new_phone(due(b, at(12, 17, 10), T[2])), "CPP")

    # —— 规则 1：删除赢 ——
    case("规则1 背夹删除，手机后来改了标题", b, gone(b, T[1]), new_phone(title(b, "确认新版物料清单", T[3])), "PPC")
    case("规则1 背夹删除，手机后来改了到期时间", b, gone(b, T[1]), new_phone(due(b, at(12, 18, 9), T[3])), "PPC")
    case("规则1 背夹删除，手机后来完成了", b, gone(b, T[1]), new_phone(done(b, T[3])), "PPC")
    case("规则1 手机删除，背夹后来推迟了", b, later(b, at(12, 17, 9), T[3]), new_phone(gone(b, T[1])), "PCP")
    case("规则1 手机删除，背夹后来完成了", b, done(b, T[3]), new_phone(gone(b, T[1])), "PPP")
    case("规则1 两边都删了", b, gone(b, T[3]), new_phone(gone(b, T[1])), "PPC")
    g = gone(b, T[0])
    case("手机从最近删除里找回，背夹没再动", g, g, new_phone(reopen(g, T[2])), "PPP")
    case("手机找回并改了标题，背夹没再动", g, g, new_phone(title(reopen(g, T[2]), "找回来的清单", T[3])), "PPP")

    # —— 规则 2：完成和改文字、改时间都留下 ——
    case("规则2 背夹完成，手机后来改了标题", b, done(b, T[1]), new_phone(title(b, "确认物料清单（第二版）", T[3])), "PPC")
    case("规则2 背夹完成，手机先改了标题", b, done(b, T[3]), new_phone(title(b, "确认物料清单（第二版）", T[1])), "PPC")
    case("规则2 背夹完成，手机改了到期时间", b, done(b, T[1]), new_phone(due(b, at(12, 17, 10), T[3])), "PPC")
    case("规则2 手机完成，背夹改了到期时间", b, due(b, at(12, 17, 10), T[3]), new_phone(done(b, T[1])), "PCP")
    case("规则2 背夹重新打开，手机改了标题", d, reopen(d, T[2]), new_phone(title(d, "再确认一次物料清单", T[3])), "PPC")

    # —— 规则 3：完成赢推迟 ——
    case("规则3 手机完成，背夹后来推迟", b, later(b, at(12, 16, 20), T[3]), new_phone(done(b, T[1])), "PCP")
    case("规则3 背夹完成，手机后来推迟", b, done(b, T[1]), new_phone(later(b, at(12, 17, 9), T[3])), "PPC")
    case("规则3 背夹先推迟再完成，手机也推迟", b, done(later(b, at(12, 16, 20), T[1]), T[2]), new_phone(later(b, at(12, 17, 9), T[3])), "PPC")

    # —— 两边改了同一组：新的赢，一样新听手机 ——
    case("两边都改标题，手机新", b, title(b, "背夹改的标题", T[1]), new_phone(title(b, "手机改的标题", T[3])), "PPP")
    case("两边都改标题，背夹新", b, title(b, "背夹改的标题", T[3]), new_phone(title(b, "手机改的标题", T[1])), "CPP")
    case("两边都改标题，一样新", b, title(b, "背夹改的标题", T[2]), new_phone(title(b, "手机改的标题", T[2])), "PPP")
    case("两边都推迟，手机新", b, later(b, at(12, 16, 20), T[1]), new_phone(later(b, at(12, 17, 9), T[3])), "PPP")
    case("两边都推迟，背夹新", b, later(b, at(12, 16, 20), T[3]), new_phone(later(b, at(12, 17, 9), T[1])), "PCP")
    case("两边都推迟，一样新", b, later(b, at(12, 16, 20), T[2]), new_phone(later(b, at(12, 17, 9), T[2])), "PPP")
    case("背夹推迟，手机后来把时间整个去掉", b, later(b, at(12, 16, 20), T[1]), new_phone(mk(b, due=None, g_time=T[3], updated_at=T[3])), "PPP")
    case("两边都完成，背夹晚", b, done(b, T[3]), new_phone(done(b, T[1])), "PPC")
    case("两边都完成，同一秒", b, done(b, T[2]), new_phone(done(b, T[2])), "PPP")
    case("背夹完成，手机完成后又打开", b, done(b, T[1]), new_phone(reopen(done(b, T[2]), T[3])), "PPP")
    case("背夹完成，手机同一秒标成忽略", b, done(b, T[2]), new_phone(mk(b, state="dismissed", g_state=T[2], updated_at=T[2])), "PPP")
    case("三组各改各的：背夹推迟又完成，手机改标题", b, done(later(b, at(12, 16, 20), T[1]), T[2]),
         new_phone(title(b, "三组都有改动", T[3])), "PCC")

    # —— 背夹那份是截短过的 ——
    long = "把第三季度所有供应商的物料清单按交期重新排一遍，标出晚于十二月的，发给李娜和采购"
    full = todo(title=long, note="先看注塑件，再看电子料。有替代料的写上型号和价格。")
    short = todo(title=long[:20], note=None)
    case("背夹上的标题是截短的，背夹完成：标题仍听手机的", full, done(short, T[1]), full, "PPC")
    case("背夹上的标题是截短的，两边都没动", full, short, full, "PPP")

    # —— 规则 4：背夹没对过时 ——
    case("规则4 背夹没对时完成，手机没动", b, done(b, 0), b, "PPC")
    case("规则4 背夹没对时完成，手机改了标题和时间", b, done(b, 0), new_phone(due(title(b, "改过的标题", T[1]), at(12, 18, 9), T[2])), "PPC")
    case("规则4 背夹没对时完成，手机重新打开过：完成不丢", b, done(b, 0), new_phone(reopen(done(b, T[1]), T[2])), "PPC")
    case("规则4 背夹没对时改了时间，手机没动：听手机的", b, mk(b, due=at(1, 1, 0, year=2000), g_time=0), b, "PPP")
    case("规则4 背夹没对时改了标题和时间，手机也改了", b, mk(b, title="背夹乱改的", due=1000, g_text=0, g_time=0), new_phone(due(title(b, "手机改的", T[1]), at(12, 18, 9), T[1])), "PPP")
    case("规则4 背夹没对时删除，手机改了标题：删除赢", b, gone(b, 0), new_phone(title(b, "改过的标题", T[1])), "PPC")
    case("规则4 背夹没对时删除，手机也完成了：删除赢", b, gone(b, 0), new_phone(done(b, T[1])), "PPC")
    case("规则4 背夹没对时重新打开，手机没动", d, reopen(d, 0), d, "PPC")
    case("规则4 背夹没对时重新打开，手机后来又完成一次", d, reopen(d, 0), new_phone(done(d, T[3])), "PPP")
    case("规则4 时间戳是 2000 年也算没对过时", b, done(title(b, "背夹改的", at(1, 1, 8, year=2000)), at(1, 1, 9, year=2000)), new_phone(title(b, "手机改的", T[1])), "PPC")
    u = mk(b, g_state=0)
    case("规则4 状态从来没盖过时间戳，背夹没对时完成：只有状态不同也算改过", u, done(u, 0), u, "PPC")
    n0 = todo(id="td-8899aabbccddeeff", title="回王敏电话", created_at=0, updated_at=0, rev=None, g_text=0, g_time=0, g_state=0)
    case("规则4 背夹没对时新建，手机还没有：新建不丢", None, n0, None, "*")
    case("规则4 背夹没对时新建又完成，手机还没有", None, done(n0, 0), None, "*")

    # —— 双方新建同编号（会后待办 mt-、通话待办 ct-、重复待办的下一次） ——
    def made(when, **kw):
        return todo(**{**dict(id="mt-261216-0900-7f3a-1", title="把样机照片发给李娜", due=None, created_at=when, updated_at=when, g_text=when, g_time=when, g_state=when,
                              src=dict(type="minutes", ref="meeting:r261216-0900-7f3a", at_ms=61000, who="李娜")), **kw})
    case("双方新建同编号，手机后建", None, made(T[1], rev=None), made(T[2], title="把样机照片发给李娜和采购", due=at(12, 17, 15)), "PPP")
    case("双方新建同编号，背夹后建", None, made(T[3], rev=None, title="把样机照片发给李娜（背夹）"), made(T[2], due=at(12, 17, 15)), "CCC")
    case("双方新建同编号，同一秒", None, made(T[2], rev=None, title="背夹的写法"), made(T[2], title="手机的写法"), "PPP")
    case("双方新建同编号，背夹建完就完成，手机后建：完成不丢", None, done(made(T[0], rev=None), T[1]), made(T[3]), "PPC")
    case("双方新建同编号，手机建完就完成，背夹后建：完成不丢", None, made(T[3], rev=None), done(made(T[0]), T[1]), "CCP")
    case("双方新建同编号，手机改过标题，背夹后建：改过的不丢", None, made(T[3], rev=None), title(made(T[0]), "手机上改好的标题", T[1]), "PCC")
    case("双方新建同编号，背夹没对过时", None, made(0, rev=None, title="背夹的写法"), made(T[2], title="手机的写法"), "PPP")
    case("双方新建同编号，背夹没对过时又完成了", None, done(made(0, rev=None), 0), made(T[2]), "PPC")
    case("双方新建同编号，背夹建完又删了", None, gone(made(T[1], rev=None), T[2]), made(T[3]), "PPC")

    case("双方新建同编号，手机那份一来就是办完的，背夹后建：完成不丢", None, made(T[3], rev=None), mk(made(T[2]), state="done", done_at=T[2]), "CCP")

    # —— 不知道以前的样子（base 为空），不是新建 ——
    case("不知道以前：背夹完成又改回没做，手机没动", None, reopen(done(b, T[1]), T[2]), b, "PPC")
    case("不知道以前：背夹完成，手机后来重新打开", None, done(b, T[1]), new_phone(reopen(done(b, T[2]), T[3])), "PPP")
    case("不知道以前：背夹完成，手机改标题", None, done(b, T[1]), new_phone(title(b, "改过的标题", T[3])), "PPC")
    case("不知道以前：背夹推迟，手机完成", None, later(b, at(12, 16, 20), T[3]), new_phone(done(b, T[1])), "PCP")
    case("不知道以前：背夹删除，手机后来改时间", None, gone(b, T[1]), new_phone(due(b, at(12, 18, 9), T[3])), "PPC")
    case("不知道以前：手机删除，背夹后来完成", None, done(b, T[3]), new_phone(gone(b, T[1])), "PPP")
    case("不知道以前：分不出是不是找回，按删除算", None, gone(b, T[1]), new_phone(reopen(gone(b, T[1]), T[3])), "PPC")
    case("不知道以前：两边都完成，手机晚", None, done(b, T[1]), new_phone(done(b, T[3])), "PPP")
    case("不知道以前：两边一模一样", None, b, b, "PPP")

    # —— 重复待办 ——
    r = todo(id="td-0011223344556677", title="填日报", due=at(12, 16, 18), repeat="workday")
    nx = lambda when, **kw: todo(**{**dict(id="td-0011223344556677-20261217", title="填日报", due=at(12, 17, 18), repeat="workday",
                                           created_at=when, updated_at=when, g_text=when, g_time=when, g_state=when), **kw})
    case("重复待办：两边都完成了这一次", r, done(r, T[1]), new_phone(done(r, T[2])), "PPP")
    case("重复待办：两边各生成了下一次，编号一样，合成一条", None, nx(T[1], rev=None), nx(T[2], rev=10), "PPP")
    case("重复待办：背夹生成的下一次已经完成，手机刚生成", None, done(nx(T[1], rev=None), T[2]), nx(T[3], rev=10), "PPC")
    case("重复待办：背夹完成，手机改成不再重复", r, done(r, T[1]), new_phone(mk(r, repeat="none", g_time=T[2], updated_at=T[2])), "PPC")

    # —— 只有一边有；记账的字段 ——
    case("背夹没有，手机有", None, None, b, "*")
    case("手机清掉了，背夹没动过", b, b, None, None)
    case("手机清掉了，背夹改过：删除赢", b, later(b, at(12, 16, 20), T[3]), None, None)
    case("提醒过的时刻取晚的", b, mk(b, reminded_at=DUE + 2), new_phone(mk(b, reminded_at=DUE + 1)), "PPP")
    case("只有背夹提醒过", b, mk(b, reminded_at=DUE + 2), new_phone(title(b, "改过的标题", T[1])), "PPP")
    case("描述类字段跟着文字走", b, b, new_phone(title(b, "确认物料清单", T[1], pri=1, assignee="王敏", action=dict(type="callback", label="回电"))), "PPP")


# ------------------------------------------------------------------ 重复待办的下一次

REPEATS = []


def brute_next(t, now, tz_min):
    """从原来那天的后一天起一天一天试，第一个符合周期、而且还没过去的。"""
    tz = timezone(timedelta(minutes=tz_min))
    rep = t.get("repeat", "none")
    anchor = t.get("due") or t.get("remind_at") or now
    if rep == "none" or not anchor:
        return None
    a = datetime.fromtimestamp(anchor, tz)
    whole_day = t.get("all_day", False) if t.get("due") else not t.get("remind_at")
    d = a.date()
    while True:
        d += timedelta(days=1)
        if rep == "workday" and d.weekday() >= 5:
            continue
        if rep == "weekly" and d.weekday() != a.weekday():
            continue
        if rep == "monthly" and d.day != min(a.day, calendar.monthrange(d.year, d.month)[1]):
            continue
        when = datetime.combine(d, a.timetz())
        if now:
            here = datetime.fromtimestamp(now, tz)
            if (d < here.date()) if whole_day else (when.timestamp() <= now):
                continue
        break
    out = {k: v for k, v in t.items() if k not in ("done_at", "snooze_until", "reminded_at", "rev")}
    shift = int(when.timestamp()) - anchor
    if t.get("due"):
        out["due"] = t["due"] + shift
    if t.get("remind_at"):
        out["remind_at"] = t["remind_at"] + shift
    if not t.get("due") and not t.get("remind_at"):
        out["due"] = int(datetime.combine(d, datetime.min.time(), tz).timestamp())
        out["all_day"] = True
    out["id"] = t["id"].encode()[:20].decode() + "-" + d.strftime("%Y%m%d")
    out["state"] = "open"
    for k in ("created_at", "updated_at", "g_text", "g_time", "g_state"):
        out[k] = now
    return out


def rep(name, t, now, want_day, tz=480):
    """want_day 是人手写的答案（下一次是哪天），和算出来的对一遍"""
    n = brute_next(t, now, tz)
    got = None if n is None else n["id"][-8:]
    want = None if want_day is None else want_day.strftime("%Y%m%d")
    if got != want:
        sys.exit(f"重复「{name}」手写的是 {want}，算出来是 {got}")
    REPEATS.append(dict(name=name, tz=tz, now=now, todo=t, next=n))


def build_repeats():
    """2026-12-16 是周三"""
    def r(repeat, d, **kw):
        return todo(**{**dict(title="重复的事", due=d, repeat=repeat, state="done", done_at=T[1], g_state=T[1], updated_at=T[1]), **kw})
    day = date
    rep("不重复", r("none", DUE), T[1], None)
    rep("没写重复", r(None, DUE), T[1], None)
    rep("每天，当天按时完成", r("daily", at(12, 16, 9)), T[1], day(2026, 12, 17))
    rep("每天，提前一天做完", r("daily", at(12, 17, 9)), T[1], day(2026, 12, 18))
    rep("每天，昨晚的拖到今早，今晚那次还没到", r("daily", at(12, 15, 21)), T[1], day(2026, 12, 16))
    rep("每天，拖了五天，今天的时间也过了", r("daily", at(12, 11, 8)), T[1], day(2026, 12, 17))
    rep("每天，只写了日子，昨天的今天才做", r("daily", at(12, 15), all_day=True), T[1], day(2026, 12, 16))
    rep("工作日，周五做完", r("workday", at(12, 18, 18)), at(12, 18, 17), day(2026, 12, 21))
    rep("工作日，周五的拖到周日", r("workday", at(12, 18, 18)), at(12, 20, 10), day(2026, 12, 21))
    rep("工作日，周三做完", r("workday", at(12, 16, 18)), T[1], day(2026, 12, 17))
    rep("每周", r("weekly", at(12, 16, 16)), T[1], day(2026, 12, 23))
    rep("每周，拖了三周", r("weekly", at(11, 25, 16)), at(12, 16, 17), day(2026, 12, 23))
    rep("每周，拖了三周，但今天这次还没到点", r("weekly", at(11, 25, 16)), T[1], day(2026, 12, 16))
    rep("每月，跨年", r("monthly", at(12, 15, 10)), T[1], day(2027, 1, 15))
    rep("每月 31 号，下个月没有 31 号", r("monthly", at(1, 31, 10, year=2027)), at(1, 31, 11, year=2027), day(2027, 2, 28))
    rep("每月 31 号，闰年二月", r("monthly", at(1, 31, 10, year=2028)), at(1, 31, 11, year=2028), day(2028, 2, 29))
    rep("每月，拖了两个半月", r("monthly", at(10, 1, 10)), T[1], day(2027, 1, 1))
    rep("每天，正好在那一刻做完", r("daily", at(12, 15, 9, 10)), T[1], day(2026, 12, 17))
    rep("每月，上个月的拖到今天，今天这次还没到点", r("monthly", at(11, 16, 16)), T[1], day(2026, 12, 16))
    rep("每月，拖了一年多", r("monthly", at(1, 15, 10)), at(3, 20, 9, year=2027), day(2027, 4, 15))
    rep("提醒时间跟着一起挪，推迟和提醒记录清掉", r("daily", at(12, 16, 18), remind_at=at(12, 16, 17, 30), snooze_until=at(12, 16, 20), reminded_at=at(12, 16, 17, 30)), at(12, 16, 19), day(2026, 12, 17))
    rep("只有提醒时间，没有到期时间", r("daily", None, remind_at=at(12, 16, 8)), T[1], day(2026, 12, 17))
    rep("只有提醒时间，拖了两天，今天的时间也过了", r("daily", None, remind_at=at(12, 14, 8)), T[1], day(2026, 12, 17))
    rep("什么时间都没写，按完成那天算", r("weekly", None), T[1], day(2026, 12, 23))
    rep("下一次的下一次：编号还是前 20 字节", r("daily", at(12, 17, 18), id="td-0011223344556677-20261217"), at(12, 17, 18, 5), day(2026, 12, 18))
    rep("编号很长的", r("daily", at(12, 16, 9), id="mt-261216-0900-7f3a-1"), T[1], day(2026, 12, 17))
    rep("没对过时，有到期时间：按原来的日子往后推", r("daily", at(12, 16, 9)), 0, day(2026, 12, 17))
    rep("没对过时，也没有任何时间：生成不了", r("daily", None), 0, None)
    rep("换了时区：东京晚上已经是第二天", r("daily", at(12, 16, 23, 30)), T[1], day(2026, 12, 18), tz=540)
    rep("西半球", r("workday", at(12, 18, 9, tz=timezone(timedelta(hours=-5)))), at(12, 18, 10, tz=timezone(timedelta(hours=-5))), day(2026, 12, 21), tz=-300)


def main():
    build_cases()
    build_repeats()
    names = [c["name"] for c in CASES] + [c["name"] for c in REPEATS]
    if len(set(names)) != len(names):
        sys.exit("样本重名")
    doc = {
        "about": "待办合并和重复待办的样本，固件和 App 用同一份。由 firmware/host_tests/agenda/gen_todo_merge.py 生成，不要手改。"
                 "base = 两边上次一致时的样子，null = 不知道；clip、phone 为 null = 那一边没有这一条；expect 为 null = 合并后不该留着。"
                 "比对时字段要完全一样，包括「没有这个字段」。",
        "rules": [
            "三组字段整组搬，连同自己的时间戳（g_text、g_time、g_state）：见 groups。",
            "改没改过看时间戳，不看内容：背夹上的标题可能截短过。状态组另外比一下 state，因为没对过时的改动时间戳是 0。",
            "有 base：时间戳和 base 不同就是改过。没有 base：时间戳比自己的 created_at 大才算改过，新建那一刻盖的不算；state 不是 open 一律算改过。",
            "只有一边改过，用改过的那边。都没改：有 base 用手机的，没有 base 比新旧。",
            "两边都改：时间戳大的赢，相等用手机的。",
            "删除赢（规则 1）。例外：base 已经是 deleted、只有一边动过，那是找回，用找回的。没有 base 分不出找回，按删除算。",
            "背夹的时间戳 < 2025-01-01（规则 4）：文字、时间用手机的；两边都动过状态时，背夹是 done 就用背夹的，否则用手机的。",
            "created_at 取两边有效值里小的，updated_at 和 reminded_at 取大的，rev 用手机的。",
            "repeat：在 todo.due（没有就 remind_at，再没有就 now）那天之后，第一个符合周期而且还没过去的日子；只写日子的（all_day）今天也算没过去。"
            "due、remind_at 一起平移。每月：那个月没有这一天就取月末。编号 = 原编号前 20 字节 + '-' + 下一次的当地日期。",
        ],
        "groups": GROUPS,
        "epoch_min": VALID,
        "cases": CASES,
        "repeat": REPEATS,
    }
    txt = json.dumps(doc, ensure_ascii=False, indent=1) + "\n"
    if "--check" in sys.argv:
        if not OUT.exists() or OUT.read_text() != txt:
            sys.exit("todo_merge.json 不是最新的，重跑 gen_todo_merge.py")
    else:
        OUT.write_text(txt)
    print(f"合并 {len(CASES)} 组，重复 {len(REPEATS)} 组")


main()
