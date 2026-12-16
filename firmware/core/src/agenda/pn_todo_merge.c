#include "pn_todo_merge.h"
#include "base/pn_base.h"
#include <string.h>

#define H(x) PN_M_TODO_HAS_##x
#define DAY_S 86400

/* 三组字段。标题和说明之外的描述类字段跟着文字走，「多久重复一次」跟着时间走。 */
#define TEXT_BITS  (H(NOTE) | H(SRC) | H(ASSIGNEE) | H(ACTION) | H(PRI) | H(G_TEXT))
#define TIME_BITS  (H(DUE) | H(ALL_DAY) | H(REMIND_AT) | H(SNOOZE_UNTIL) | H(REPEAT) | H(G_TIME))
#define STATE_BITS (H(DONE_AT) | H(G_STATE))

static bool clock_ok(int64_t t) { return t >= PN_EPOCH_MIN; }

static void take_text(pn_m_todo_t *o, const pn_m_todo_t *s)
{
    o->has = (o->has & ~TEXT_BITS) | (s->has & TEXT_BITS);
    memcpy(o->title, s->title, sizeof o->title);
    memcpy(o->note, s->note, sizeof o->note);
    memcpy(o->assignee, s->assignee, sizeof o->assignee);
    o->src = s->src; o->action = s->action; o->pri = s->pri; o->g_text = s->g_text;
}

static void take_time(pn_m_todo_t *o, const pn_m_todo_t *s)
{
    o->has = (o->has & ~TIME_BITS) | (s->has & TIME_BITS);
    o->due = s->due; o->all_day = s->all_day; o->remind_at = s->remind_at; o->snooze_until = s->snooze_until;
    o->repeat = s->repeat; o->g_time = s->g_time;
}

static void take_state(pn_m_todo_t *o, const pn_m_todo_t *s)
{
    o->has = (o->has & ~STATE_BITS) | (s->has & STATE_BITS);
    o->state = s->state; o->done_at = s->done_at; o->g_state = s->g_state;
}

/*
 * 文字组、时间组用哪一边。g = 这一组的时间戳，cr = 那一边的创建时间。
 * 「改没改过」看时间戳，不看内容：背夹上的标题可能是截短过的，内容不同不等于用户改过。
 */
static bool clip_wins(bool has_base, int64_t g_base, int64_t g_clip, int64_t g_phone, int64_t cr_clip, int64_t cr_phone)
{
    if (!clock_ok(g_clip)) return false;                        /* 规则 4：背夹没对过时，文字和时间听手机的 */
    /* 不知道以前的样子时，新建那一刻盖的时间戳不算「改过」 */
    bool c = has_base ? g_clip != g_base : g_clip > cr_clip;
    bool p = has_base ? g_phone != g_base : g_phone > cr_phone;
    if (c != p) return c;
    if (has_base && !c) return false;                           /* 都没改：手机是主库 */
    return g_clip > g_phone;                                    /* 一样新：手机 */
}

static bool state_clip_wins(const pn_m_todo_t *b, const pn_m_todo_t *k, const pn_m_todo_t *p)
{
    bool kd = k->state == PNE_TODO_STATE_DELETED, pd = p->state == PNE_TODO_STATE_DELETED;
    bool kc, pc;
    if (b) {
        kc = k->g_state != b->g_state || k->state != b->state;   /* 没对过时的改动时间戳是 0，所以还要比状态 */
        pc = p->g_state != b->g_state || p->state != b->state;
        if (kc != pc) return kc;                                /* 只有一边动过。找回删掉的也走这里 */
        if (!kc) return false;
    } else {
        if (kd != pd) return kd;                                /* 规则 1。不知道以前的样子，分不出「找回」，按删除算 */
        kc = k->state != PNE_TODO_STATE_OPEN || k->g_state > k->created_at;
        pc = p->state != PNE_TODO_STATE_OPEN || p->g_state > p->created_at;
        if (kc != pc) return kc;                                /* 背夹先完成、手机后来才建同一条：完成不能被「新建」盖掉 */
    }
    if (kd != pd) return kd;                                    /* 规则 1 */
    if (!clock_ok(k->g_state)) return k->state == PNE_TODO_STATE_DONE;   /* 规则 4：完成不丢 */
    return k->g_state > p->g_state;
}

bool pn_todo_merge(pn_m_todo_t *out, const pn_m_todo_t *base, const pn_m_todo_t *clip, const pn_m_todo_t *phone)
{
    if (!clip && !phone) return false;
    if (!phone) {                                               /* 以前有、手机现在没有 = 手机删掉并清干净了 */
        if (base) return false;
        *out = *clip;
        return true;
    }
    if (out != phone) *out = *phone;                            /* 就合在 phone 上也行：下面每一组都是先看完 phone 的时间戳再改 out */
    if (!clip) return true;
    if (clip_wins(base, base ? base->g_text : 0, clip->g_text, phone->g_text, clip->created_at, phone->created_at)) take_text(out, clip);
    if (clip_wins(base, base ? base->g_time : 0, clip->g_time, phone->g_time, clip->created_at, phone->created_at)) take_time(out, clip);
    if (state_clip_wins(base, clip, phone)) take_state(out, clip);

    if (clock_ok(clip->created_at) && (!clock_ok(phone->created_at) || clip->created_at < phone->created_at)) out->created_at = clip->created_at;
    out->updated_at = PN_MAX(clip->updated_at, phone->updated_at);
    if (clip->has & H(REMINDED_AT)) {                           /* 哪边提醒过都算提醒过 */
        out->reminded_at = PN_MAX(clip->reminded_at, phone->reminded_at);
        out->has |= H(REMINDED_AT);
    }
    return true;
}

static bool act_same(const pn_m_action_t *a, const pn_m_action_t *b) { return a->has == b->has && a->type == b->type && !strcmp(a->label, b->label) && !strcmp(a->arg, b->arg); }
static bool src_same(const pn_m_src_t *a, const pn_m_src_t *b) { return a->has == b->has && a->type == b->type && a->at_ms == b->at_ms && !strcmp(a->ref, b->ref) && !strcmp(a->who, b->who); }

bool pn_todo_same(const pn_m_todo_t *a, const pn_m_todo_t *b)
{
    return (a->has & ~H(REV)) == (b->has & ~H(REV))
        && a->state == b->state && a->done_at == b->done_at && a->g_state == b->g_state
        && a->due == b->due && a->all_day == b->all_day && a->remind_at == b->remind_at && a->snooze_until == b->snooze_until && a->repeat == b->repeat && a->g_time == b->g_time
        && a->pri == b->pri && a->g_text == b->g_text && a->created_at == b->created_at && a->reminded_at == b->reminded_at
        && !strcmp(a->title, b->title) && !strcmp(a->note, b->note) && !strcmp(a->assignee, b->assignee)
        && act_same(&a->action, &b->action) && src_same(&a->src, &b->src);
}

/* ==================== 重复 ==================== */

static int64_t day_at(int32_t day, int64_t tod, int tz) { return (int64_t)day * DAY_S - tz * 60 + tod; }   /* 当地第 day 天的第 tod 秒 */
static int32_t day_of(int64_t sec, int tz) { return pn_day(sec * 1000, tz); }
static int wday_of(int32_t day) { return (int)(((int64_t)day + 4) % 7); }                                  /* 1970-01-01 是周四；0 = 周日 */

/* 从 (年, 月) 起第 n 个月的 dom 号；那个月没有这一天就取月末 */
static int32_t month_day(int year, int mon, int n, int dom)
{
    static const uint8_t LEN[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int m = mon - 1 + n, y = year + m / 12, mm = m % 12 + 1;
    int len = LEN[mm - 1] + (mm == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0));
    pn_tm_t t = { .year = y, .mon = mm, .day = PN_MIN(dom, len) };
    return pn_day(pn_tm_to_epoch(&t, 0), 0);
}

/* 不早于 from、又在 anchor 之后的第一个重复日 */
static int32_t next_day(uint8_t repeat, int32_t anchor, int32_t from)
{
    int32_t d = PN_MAX(anchor + 1, from);
    if (repeat == PNE_REPEAT_WORKDAY) { while (wday_of(d) == 0 || wday_of(d) == 6) d++; }
    else if (repeat == PNE_REPEAT_WEEKLY) d = anchor + (d - anchor + 6) / 7 * 7;
    else if (repeat == PNE_REPEAT_MONTHLY) {
        pn_tm_t a, t;
        pn_tm((int64_t)anchor * DAY_S * 1000, 0, &a);
        pn_tm((int64_t)d * DAY_S * 1000, 0, &t);
        int n = PN_MAX(1, (t.year - a.year) * 12 + t.mon - a.mon);
        int32_t r = month_day(a.year, a.mon, n, a.day);
        d = r >= d ? r : month_day(a.year, a.mon, n + 1, a.day);
    }
    return d;
}

bool pn_todo_next(pn_m_todo_t *out, const pn_m_todo_t *t, int64_t now, int tz)
{
    if (!(t->has & H(REPEAT)) || t->repeat == PNE_REPEAT_NONE) return false;
    bool timed = clock_ok(now), has_due = t->due > 0, has_rem = t->remind_at > 0;
    if (!timed && !has_due && !has_rem) return false;
    int64_t at = has_due ? t->due : has_rem ? t->remind_at : now;
    bool all_day = has_due ? t->all_day : !has_rem;             /* 什么时间都没写的，下一次算「那一天」 */
    int32_t day0 = day_of(at, tz), today = timed ? day_of(now, tz) : day0 + 1;
    int64_t tod = at - day_at(day0, 0, tz);
    int32_t d = next_day(t->repeat, day0, today);
    if (timed && !all_day && day_at(d, tod, tz) <= now) d = next_day(t->repeat, day0, d + 1);   /* 拖过了好几次：跳到还没到的那一次 */

    *out = *t;
    int64_t shift = (int64_t)(d - day0) * DAY_S;
    if (has_due) out->due = t->due + shift;
    if (has_rem) out->remind_at = t->remind_at + shift;
    if (!has_due && !has_rem) { out->due = day_at(d, 0, tz); out->all_day = true; out->has |= H(DUE) | H(ALL_DAY); }
    pn_tm_t w;
    pn_tm((int64_t)d * DAY_S * 1000, 0, &w);
    pn_fmt(out->id, sizeof out->id, "%.20s-%04d%02d%02d", t->id, w.year, w.mon, w.day);
    out->state = PNE_TODO_STATE_OPEN;
    out->done_at = out->snooze_until = out->reminded_at = 0; out->rev = 0;
    out->created_at = out->updated_at = out->g_text = out->g_time = out->g_state = timed ? now : 0;
    out->has &= ~(H(DONE_AT) | H(SNOOZE_UNTIL) | H(REMINDED_AT) | H(REV));
    out->has |= H(G_TEXT) | H(G_TIME) | H(G_STATE);
    return true;
}
