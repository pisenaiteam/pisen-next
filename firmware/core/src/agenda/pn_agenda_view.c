/*
 * pn_agenda_view.c —— 「我的」页和操作面板。
 *
 * 每次重画都拿数据现算一遍，不留中间状态。重画只在数据变了、过了一分钟、撤销倒计时的时候。
 * 行上的胶囊和面板上的按钮出自同一张单子（ev_acts、td_acts）：排第一的那样就是胶囊。
 */
#include "pn_agenda_i.h"
#include <stdlib.h>
#include <string.h>

#define PN_TAG "agenda"
#define CAP(a)     ((int)PN_ARRAY_LEN(a))
#define JOIN_S     600                          /* 开了这么久的会，多半已经进去了：「听记」排到「入会」前面（调研 01 §1.4.7） */
#define NEAR_S     (6 * 3600)                   /* 半夜看明天一早的日程，也能入会、叫车。待样机定 */
#define LATE_KEEP  10                           /* 一页放不下时，过期的待办至少留几条：今天的安排更要紧 */
#define CUT        48                           /* 撤销条里的标题最多多少字节 */
enum { R_LATE = 0 /* 今天以前没办完的 */, R_DAY /* 整天的 */, R_TIME /* 有钟点的 */, R_ANY /* 没写时间的 */ };

static const struct { const char *word; uint8_t icon; } LOOK[PNE_ACTION_TYPE__N] = {
    [PNE_ACTION_TYPE_JOIN]       = { "入会",     PN_IC_VIDEO },
    [PNE_ACTION_TYPE_RECORD]     = { "听记",     PN_IC_MIC },
    [PNE_ACTION_TYPE_RIDE]       = { "叫车",     PN_IC_CAR },
    [PNE_ACTION_TYPE_NAVIGATE]   = { "导航",     PN_IC_NAV },
    [PNE_ACTION_TYPE_CALLBACK]   = { "回电",     PN_IC_PHONE },
    [PNE_ACTION_TYPE_PRICE]      = { "看方案",   PN_IC_PLANE },
    [PNE_ACTION_TYPE_OPEN_PHONE] = { "发到手机", PN_IC_IPHONE },
    [PNE_ACTION_TYPE_BADGE]      = { "亮名片",   PN_IC_CARD },
    [PNE_ACTION_TYPE_OPEN_REC]   = { "看纪要",   PN_IC_DOC },
    [PNE_ACTION_TYPE_WIFI]       = { "连网络",   PN_IC_WIFI },
    [PNE_ACTION_TYPE_OTA]        = { "去升级",   PN_IC_UPLOAD },
};
/* 「从哪来」的两个字，和那一条没说明时写什么 */
static const struct { const char *tag, *line, *pre, *post; /* 知道是谁时写「前 + 名字 + 后」 */ uint8_t icon; } FROM[PNE_SRC_TYPE__N] = {
    [PNE_SRC_TYPE_MANUAL]   = { "手动", "",                   NULL, NULL,             PN_IC_CHECK },
    [PNE_SRC_TYPE_CALENDAR] = { "日历", "来自日程",           NULL, NULL,             PN_IC_CAL },
    [PNE_SRC_TYPE_MINUTES]  = { "纪要", "来自会议纪要",       NULL, NULL,             PN_IC_DOC },
    [PNE_SRC_TYPE_VOICE]    = { "语音", "你说的，助理记下的", NULL, NULL,             PN_IC_MIC },
    [PNE_SRC_TYPE_CALL]     = { "通话", "来自通话",           "和", "的通话",         PN_IC_PHONE },
    [PNE_SRC_TYPE_DINGTALK] = { "钉钉", "来自钉钉",           "",   "在钉钉上发来的", PN_IC_MSG },
    [PNE_SRC_TYPE_REMINDER] = { "提醒", "来自提醒事项",       NULL, NULL,             PN_IC_BELL },
    [PNE_SRC_TYPE_MESSAGE]  = { "消息", "来自消息",           "",   "发来的消息",     PN_IC_MSG },
};

/* ==================== 文字 ==================== */

/* 用「 · 」接在后面，空的不接 */
static void add(char *out, size_t cap, const char *more)
{
    size_t n = strlen(out);
    if (more && *more) pn_fmt(out + n, cap - n, "%s%s", n ? " · " : "", more);
}

static const char *name(const char *title) { return title[0] ? title : "没写标题"; }
static int64_t day_of(int64_t at, int tz) { return pn_day_start(at * 1000, tz) / 1000; }
static void hm(char *out, size_t cap, int64_t at, int tz) { pn_fmt_hm(out, cap, at * 1000, tz); }
static void md(char *out, size_t cap, int64_t at, int tz) { pn_tm_t w; pn_tm(at * 1000, tz, &w); pn_fmt(out, cap, "%d/%d", w.mon, w.day); }
/* 14:05 / 明天 10:00 / 11月26日；整天的只写哪天 */
static void when(char *out, size_t cap, int64_t at, bool all_day, int64_t now, int tz)
{
    if (!now) { md(out, cap, at, tz); if (!all_day) { char t[8]; hm(t, sizeof t, at, tz); size_t n = strlen(out); pn_fmt(out + n, cap - n, " %s", t); } return; }
    pn_fmt_when(out, cap, at * 1000, now * 1000, tz);
    if (!all_day) return;
    char *sp = strchr(out, ' ');                /* 「明天 00:00」只留前半 */
    if (sp) *sp = 0; else if (day_of(at, tz) == day_of(now, tz)) pn_copy(out, "今天", cap);
}

static void late_text(char *out, size_t cap, int64_t at, bool all_day, int64_t now, int tz)
{
    int m = (int)((now - at) / 60), d = all_day ? (int)((day_of(now, tz) - day_of(at, tz)) / AG_DAY_S) : m / 1440;
    if (d > 0) pn_fmt(out, cap, "已过 %d 天", d);
    else if (all_day || m < 1) out[0] = 0;
    else if (m >= 120) pn_fmt(out, cap, "已过 %d 小时", m / 60);
    else if (m > 60) pn_fmt(out, cap, "已过 1 小时 %d 分", m - 60);
    else if (m == 60) pn_copy(out, "已过 1 小时", cap);
    else pn_fmt(out, cap, "已过 %d 分", m);
}

/* 行上的第二行、面板上的说明。d0 = 看的是哪天，昨晚就开始的要说清楚；0 = 不用 */
static void ev_sub(char *out, size_t cap, const pn_m_event_t *e, int64_t d0, int tz)
{
    char w[PN_S_HEAD];
    out[0] = 0;
    if (e->cancelled) { pn_copy(out, "已取消", cap); return; }
    if (e->resp == PNE_RESP_DECLINED) add(out, cap, "已回绝");
    if (!e->all_day && e->start < d0) {
        char t[8]; hm(t, sizeof t, e->start, tz);
        if (day_of(e->start, tz) == d0 - AG_DAY_S) PN_FMT(w, "昨天 %s 开始", t); else { md(t, sizeof t, e->start, tz); PN_FMT(w, "%s 开始", t); }
        add(out, cap, w);
    }
    if (e->hint[0]) { add(out, cap, e->hint); return; }                     /* 助理做到哪一步了，比别的都要紧 */
    add(out, cap, e->place[0] ? e->place : e->join || e->kind == PNE_EVENT_KIND_ONLINE ? "线上会议" : "");
    if (e->who[0]) { PN_FMT(w, "%s发起", e->who); add(out, cap, w); }
    if (e->people > 1) { PN_FMT(w, "%d 人", e->people); add(out, cap, w); }
}

static void td_sub(char *out, size_t cap, const pn_m_todo_t *t, int64_t now, int tz)
{
    static const char *const AGAIN[PNE_REPEAT__N] = { "", "每天", "工作日", "每周", "每月" };
    char w[PN_S_HEAD], line[PN_S_HINT]; const char *nl = strchr(t->note, '\n');
    out[0] = 0;
    if (t->assignee[0]) { PN_FMT(w, "%s负责", t->assignee); add(out, cap, w); }
    if (t->snooze_until) {
        PN_COPY(w, "推迟过");
        if (t->due) { char o[PN_S_SHORT]; when(o, sizeof o, t->due, t->all_day, now, tz); PN_FMT(w, "推迟过 · 原定 %s", o); }
        add(out, cap, w);
    }
    add(out, cap, t->repeat < PNE_REPEAT__N ? AGAIN[t->repeat] : "");
    pn_copy(line, t->note, nl ? PN_MIN((size_t)(nl - t->note) + 1, sizeof line) : sizeof line);
    if (line[0]) { add(out, cap, line); return; }
    if (t->src.type >= PNE_SRC_TYPE__N) return;
    PN_COPY(w, FROM[t->src.type].line);
    if (t->src.who[0] && FROM[t->src.type].post) PN_FMT(w, "%s%s%s", FROM[t->src.type].pre, t->src.who, FROM[t->src.type].post);
    add(out, cap, w);
}

/* ==================== 能办什么 ==================== */

typedef struct { ag_btn_t *b; int n, cap; } list_t;

/* 加一样能办的。同一种只要一颗；手机没给字就用默认的 */
static void put(list_t *l, uint8_t type, const char *word, const char *arg)
{
    if (l->n >= l->cap || type >= PNE_ACTION_TYPE__N || !LOOK[type].word) return;
    for (int i = 0; i < l->n; i++) if (l->b[i].kind == AG_B_ACT && l->b[i].act.type == type) return;
    ag_btn_t *b = &l->b[l->n++];
    memset(b, 0, sizeof *b);
    b->icon = LOOK[type].icon; b->act.type = type;
    PN_COPY(b->label, word && *word ? word : LOOK[type].word);
    PN_COPY(b->act.arg, arg);
    if (b->act.arg[0]) b->act.has |= PN_M_ACTION_HAS_ARG;
}
/* 背夹自己算出来能办的。手机正好也给了这一样，就用它的字 */
static void put_if(list_t *l, uint8_t type, const pn_m_action_t *a) { const bool same = a->type == type; put(l, type, same ? a->label : NULL, same ? a->arg : NULL); }
static void put_own(list_t *l, uint8_t kind, uint8_t icon, const char *word, bool danger)
{
    if (l->n >= l->cap) return;
    ag_btn_t *b = &l->b[l->n++];
    memset(b, 0, sizeof *b);
    b->kind = kind; b->icon = icon; b->danger = danger;
    PN_COPY(b->label, word);
}

static const char *ride_word(uint8_t st)
{
    switch (st) {
    case PNE_RIDE_ST_SUBMIT: case PNE_RIDE_ST_MATCH: return "正在叫车";
    case PNE_RIDE_ST_CALLED:  return "车在路上";
    case PNE_RIDE_ST_ARRIVED: return "车到了";
    case PNE_RIDE_ST_TRIP:    return "行程中";
    default:                  return "去手机确认";
    }
}

/* 录着的是不是这一场。刚开录那几秒还没进记录，就看是不是正在开的这场 */
static bool recording(pn_core_t *c, const pn_m_event_t *e, bool on)
{
    const pn_m_rec_t *r = pn_rec_on(c) ? pn_lib_find(c, pn_rec_id(c)) : NULL;
    return r && r->event_id[0] ? !strcmp(r->event_id, e->id) : pn_rec_on(c) && on;
}

static int ev_acts(pn_core_t *c, const pn_m_event_t *e, int64_t now, ag_btn_t *b, int cap)
{
    list_t l = { b, 0, cap }; const pn_m_action_t *a = &e->act; const pn_m_ride_t *r = pn_ride(c); const int tz = pn_tz(c);
    const bool over = now && ag_ev_end(e) <= now, on = now && e->start <= now && !over;
    const bool near = now && !over && (e->start - now < NEAR_S || day_of(e->start, tz) == day_of(now, tz));
    const bool join = near && (e->join || a->type == PNE_ACTION_TYPE_JOIN);
    if (e->cancelled) return 0;
    if (r && !strcmp(r->event_id, e->id)) put(&l, PNE_ACTION_TYPE_RIDE, ride_word(r->st), NULL);
    if (over) { if (a->type == PNE_ACTION_TYPE_OPEN_REC) put(&l, a->type, a->label, a->arg); return l.n; }
    if (recording(c, e, on)) put(&l, PNE_ACTION_TYPE_RECORD, "回到录音", NULL);
    if (join && now < e->start + JOIN_S) put_if(&l, PNE_ACTION_TYPE_JOIN, a);
    if (a->type != PNE_ACTION_TYPE_JOIN && a->type != PNE_ACTION_TYPE_RIDE && a->type != PNE_ACTION_TYPE_RECORD) put(&l, a->type, a->label, a->arg);
    if (near && !on && (e->ride || a->type == PNE_ACTION_TYPE_RIDE)) put_if(&l, PNE_ACTION_TYPE_RIDE, a);
    if (near && !pn_rec_on(c) && (ag_meeting(e) || a->type == PNE_ACTION_TYPE_RECORD)) put_if(&l, PNE_ACTION_TYPE_RECORD, a);
    if (join) put_if(&l, PNE_ACTION_TYPE_JOIN, a);              /* 迟到的：前面没放就排这儿 */
    if (e->place[0] && e->kind != PNE_EVENT_KIND_ONLINE) put_if(&l, PNE_ACTION_TYPE_NAVIGATE, a);
    return l.n;
}

/* all：面板上多给一样「看纪要」；行上只给要办的事 */
static int td_acts(const pn_m_todo_t *t, bool all, ag_btn_t *b, int cap)
{
    list_t l = { b, 0, cap }; char arg[PN_S_NAME];
    if (t->state != PNE_TODO_STATE_OPEN) return 0;
    put(&l, t->action.type, t->action.label, t->action.arg);
    if (!l.n && t->src.type == PNE_SRC_TYPE_REMINDER) { PN_FMT(arg, "todo:%s", t->id); put(&l, PNE_ACTION_TYPE_OPEN_PHONE, NULL, arg); }
    if (all && !strncmp(t->src.ref, "meeting:", 8)) put(&l, PNE_ACTION_TYPE_OPEN_REC, NULL, t->src.ref + 8);
    return l.n;
}

static const pn_m_track_t *track_find(const agenda_t *s, const char *id)
{
    for (int i = 0; i < s->n_track; i++) if (!strcmp(s->track[i].id, id)) return &s->track[i];
    return NULL;
}

/* 没连手机就办不了的 */
static bool needs_phone(pn_core_t *c, const pn_m_action_t *a)
{
    switch (a->type) {
    case PNE_ACTION_TYPE_JOIN: case PNE_ACTION_TYPE_NAVIGATE: case PNE_ACTION_TYPE_CALLBACK: case PNE_ACTION_TYPE_OPEN_PHONE: return true;
    case PNE_ACTION_TYPE_RIDE:     return !pn_ride(c);
    case PNE_ACTION_TYPE_OPEN_REC: return !pn_lib_find(c, a->arg);
    default:                       return false;                            /* 看方案：查过的还能看，没查过的那边会说 */
    }
}

/* ==================== 一天的单子 ==================== */

static int by_time(const void *a, const void *b)
{
    const ag_row_t *x = a, *y = b;
    if (x->cls != y->cls) return x->cls < y->cls ? -1 : 1;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    if (x->ev != y->ev) return x->ev ? -1 : 1;
    return x->i - y->i;
}

static bool just_ticked(const agenda_t *s, const pn_m_todo_t *t) { return s->undo.on && s->undo.op == AG_DONE && t->state == PNE_TODO_STATE_DONE && !strcmp(s->undo.id, t->id); }

/* 那一天的挑出来排好，返回几条。d0 = 那天 0 点。没对过时不知道今天是哪天：只列待办，有时间的按先后排 */
static int collect(agenda_t *s, int64_t now, int64_t d0)
{
    int n = 0; const int64_t d1 = d0 + AG_DAY_S;
    for (int i = 0; now && i < s->n_ev; i++) {
        const pn_m_event_t *e = &s->ev[i]->e; const int64_t end = ag_ev_end(e);
        if (e->start >= d1 || end <= d0) continue;
        s->row[n++] = (ag_row_t){ .key = PN_MAX(e->start, d0), .i = (int16_t)i, .cls = e->all_day || (e->start <= d0 && end >= d1) ? R_DAY : R_TIME, .ev = true };
    }
    for (int i = 0; i < PN_MAX_TODOS; i++) {
        const pn_m_todo_t *t = s->td[i].t; bool all_day; ag_row_t k = { .i = (int16_t)i, .cls = R_TIME };
        if (!t || (t->state != PNE_TODO_STATE_OPEN && !just_ticked(s, t))) continue;      /* 刚勾掉的留在原处，等撤销条收了再挪走 */
        k.key = ag_todo_when(t, &all_day);
        if (!k.key) { k.cls = R_ANY; k.key = (t->pri ? -(1LL << 40) : 0) - t->created_at; }                          /* 重要的在前，其次新记的在前 */
        else if (now && k.key < d0) k.cls = R_LATE;
        else if (now && k.key >= d1) continue;
        else if (now && all_day) k.cls = R_DAY;
        if (s->day && (k.cls == R_LATE || k.cls == R_ANY)) continue;
        s->row[n++] = k;
    }
    qsort(s->row, (size_t)n, sizeof s->row[0], by_time);
    return n;
}

static void ev_row(pn_core_t *c, pn_agenda_row_t *r, const pn_m_event_t *e, uint8_t cls, int64_t now, int64_t d0)
{
    const int tz = pn_tz(c); const bool over = ag_ev_end(e) <= now, on = e->start <= now && !over, go = !e->cancelled && e->resp != PNE_RESP_DECLINED; ag_btn_t b;
    PN_COPY(r->id, e->id); PN_COPY(r->title, name(e->title)); PN_COPY(r->src, "日历");
    if (cls == R_DAY) PN_COPY(r->time, "全天"); else hm(r->time, sizeof r->time, PN_MAX(e->start, d0), tz);
    ev_sub(r->sub, sizeof r->sub, e, d0, tz);
    r->icon = e->join || e->kind == PNE_EVENT_KIND_ONLINE ? PN_IC_VIDEO : e->kind == PNE_EVENT_KIND_TRAVEL ? PN_IC_PLANE : e->ride ? PN_IC_CAR : e->place[0] ? PN_IC_PIN : PN_IC_CAL;
    r->past = over || e->cancelled;
    r->tone = r->past ? PN_TONE_T3 : on && go && cls == R_TIME ? PN_TONE_ACCENT : PN_TONE_T1;
    if (r->tone == PN_TONE_ACCENT) PN_COPY(r->late, "进行中");
    if (go && ev_acts(c, e, now, &b, 1)) PN_COPY(r->act, b.label);
}

static void td_row(pn_core_t *c, agenda_t *s, pn_agenda_row_t *r, const pn_m_todo_t *t, uint8_t cls, int64_t now)
{
    const int tz = pn_tz(c); bool all_day; const int64_t at = ag_todo_when(t, &all_day); ag_btn_t b;
    const uint8_t from = t->src.type < PNE_SRC_TYPE__N ? t->src.type : PNE_SRC_TYPE_MANUAL;
    PN_COPY(r->id, t->id); PN_COPY(r->title, name(t->title)); PN_COPY(r->src, FROM[from].tag);
    r->is_todo = true; r->done = t->state == PNE_TODO_STATE_DONE; r->important = t->pri > 0;
    r->icon = t->action.type < PNE_ACTION_TYPE__N && LOOK[t->action.type].word ? LOOK[t->action.type].icon : FROM[from].icon;
    r->past = now && at && !all_day ? at <= now : cls == R_LATE;
    r->tone = r->past ? PN_TONE_T3 : PN_TONE_T1;
    if (cls == R_ANY) PN_COPY(r->time, "随时");
    else if (!now) md(r->time, sizeof r->time, at, tz);
    else if (cls == R_DAY) PN_COPY(r->time, s->day ? "当天" : "今天");
    else if (cls == R_TIME) hm(r->time, sizeof r->time, at, tz);
    else {
        const int d = (int)((day_of(now, tz) - day_of(at, tz)) / AG_DAY_S); pn_tm_t w;
        pn_tm(at * 1000, tz, &w);
        if (d == 1) PN_COPY(r->time, "昨天"); else if (d < 7) PN_COPY(r->time, pn_wday_cn(w.wday)); else md(r->time, sizeof r->time, at, tz);
    }
    if (!now && at && !all_day) hm(r->sub, sizeof r->sub, at, tz);          /* 没对过时：那一列写了哪天，几点写在这儿 */
    size_t n = strlen(r->sub);
    if (n) { char w[PN_S_HINT]; td_sub(w, sizeof w, t, now, tz); add(r->sub, sizeof r->sub, w); } else td_sub(r->sub, sizeof r->sub, t, now, tz);
    if (r->past && !r->done) late_text(r->late, sizeof r->late, at, all_day, now, tz);
    if (td_acts(t, false, &b, 1)) PN_COPY(r->act, b.label);
}

/* ==================== 「我的」页 ==================== */

static int since_monday(int64_t now, int tz) { pn_tm_t w; pn_tm(now * 1000, tz, &w); return (w.wday + 6) % 7; }

static void fill_week(pn_core_t *c, const agenda_t *s, pn_agenda_vm_t *v, int64_t now)
{
    const int tz = pn_tz(c), back = since_monday(now, tz);
    for (int i = 0; i < 7; i++) {
        const int64_t a = day_of(now, tz) + (i - back) * AG_DAY_S; pn_tm_t w;
        pn_tm(a * 1000, tz, &w);
        v->week[i].off = (int8_t)(i - back);
        PN_COPY(v->week[i].wd, pn_wday_cn(w.wday) + strlen("周")); PN_FMT(v->week[i].dd, "%d", w.day);
        for (int k = 0; k < s->n_ev && !v->week[i].dot; k++) { const pn_m_event_t *e = &s->ev[k]->e; v->week[i].dot = !e->cancelled && e->start < a + AG_DAY_S && ag_ev_end(e) > a; }
    }
}

/* 那天办完的，新的在前 */
static void fill_done(agenda_t *s, pn_agenda_vm_t *v, int64_t d0)
{
    int16_t top[CAP(v->done)]; int n = 0;
    for (int i = 0; i < PN_MAX_TODOS; i++) {
        const pn_m_todo_t *t = s->td[i].t; int k = n;
        if (!t || t->state != PNE_TODO_STATE_DONE || just_ticked(s, t)) continue;
        if (t->done_at ? t->done_at < d0 || t->done_at >= d0 + AG_DAY_S : s->day != 0) continue;       /* 没对过时勾掉的没有时刻，算今天的 */
        for (; k > 0 && s->td[top[k - 1]].t->done_at < t->done_at; k--) if (k < CAP(top)) top[k] = top[k - 1];
        if (k >= CAP(top)) continue;
        top[k] = (int16_t)i;
        if (n < CAP(top)) n++;
    }
    for (int i = 0; i < n; i++) { PN_COPY(v->done[i].id, s->td[top[i]].t->id); PN_COPY(v->done[i].title, s->td[top[i]].t->title); }
    v->n_done = (uint8_t)n;
}

static void fill_undo(pn_core_t *c, const agenda_t *s, pn_agenda_vm_t *v, int64_t now)
{
    const int i = s->undo.on ? ag_find(s, s->undo.id) : -1;
    if (i < 0) return;
    const pn_m_todo_t *t = s->td[i].t; const size_t n = strlen(t->title), k = pn_utf8_clip(t->title, n, CUT); char w[PN_S_SHORT] = "";
    if (s->undo.op == AG_LATER) when(w, sizeof w, t->snooze_until, false, now, pn_tz(c));
    PN_FMT(v->undo, "%s%s「%.*s%s」", s->undo.op == AG_DONE ? "已完成" : s->undo.op == AG_DEL ? "已删除" : "已推迟到 ", w, (int)k, t->title, k < n ? "…" : "");
    v->undo_permille = (uint16_t)PN_CLAMP((s->undo.end - pn_now(c)) * 1000 / AG_UNDO_MS, 0, 1000);
}

static void fill_page(pn_core_t *c, agenda_t *s, pn_agenda_vm_t *v)
{
    const int64_t now = ag_now(c); const int tz = pn_tz(c); uint32_t rev = v->rev; char w[PN_S_SHORT];
    memset(v, 0, sizeof *v);
    v->rev = rev;                                               /* rev 归框架，清空时要留住 */
    if (!now) s->day = 0;
    const int64_t d0 = now ? day_of(now, tz) + s->day * AG_DAY_S : 0;
    const int n = collect(s, now, d0); int late = 0, todos = 0, evs = 0;
    bool line = now && !s->day;                                 /* 现在线还没画 */
    for (int i = 0; i < n; i++) {
        const ag_row_t *k = &s->row[i];
        if (k->ev) evs += !s->ev[k->i]->e.cancelled; else todos += s->td[k->i].t->state == PNE_TODO_STATE_OPEN;
        late += k->cls == R_LATE;
    }
    v->day = s->day; v->n_total = (uint16_t)n;
    v->track_open = s->track_open; v->done_open = s->done_open;
    const int skip = PN_CLAMP(n - CAP(v->rows), 0, PN_MAX(late - LATE_KEEP, 0));                  /* 放不下时先藏最早的过期待办 */
    for (int i = skip; i < n && v->n < CAP(v->rows); i++) {
        const ag_row_t *k = &s->row[i]; pn_agenda_row_t *r = &v->rows[v->n++];
        if (k->ev) ev_row(c, r, &s->ev[k->i]->e, k->cls, now, d0); else td_row(c, s, r, s->td[k->i].t, k->cls, now);
        if (line && ((k->cls == R_TIME && k->key >= now) || k->cls == R_ANY)) { r->now_line_before = true; line = false; }
    }
    if (todos) { PN_FMT(w, "%d 件待办", todos); add(v->count, sizeof v->count, w); }
    if (evs) { PN_FMT(w, "%d 个日程", evs); add(v->count, sizeof v->count, w); }

    if (pn_linked(c)) { if (!now) PN_COPY(v->synced, "正在和手机对时"); }
    else if (!now) PN_COPY(v->synced, "时间没对上，连上手机后自动对");
    else if (s->sync_at) { pn_fmt_when(w, sizeof w, s->sync_at * 1000, now * 1000, tz); PN_FMT(v->synced, "手机没连上 · 上次同步 %s", w); }
    else PN_COPY(v->synced, "手机没连上");

    if (now) fill_week(c, s, v, now);
    if (now && !s->day && v->n) { hm(w, sizeof w, now, tz); PN_FMT(v->now_text, "现在 %s", w); }
    if (!s->day && pn_linked(c)) for (; v->n_track < s->n_track; v->n_track++) {                  /* 没连着时助理没在跑，不写「在跟进」 */
        const pn_m_track_t *k = &s->track[v->n_track];
        PN_COPY(v->track[v->n_track].id, k->id); PN_COPY(v->track[v->n_track].title, k->title); PN_COPY(v->track[v->n_track].hint, k->hint);
    }
    fill_done(s, v, d0);
    fill_undo(c, s, v, now);

    if (v->n) return;
    PN_COPY(v->empty2, "按住 AI 键说一句，加一件事");
    if (!s->cal_rev && !s->n_td) { PN_COPY(v->empty, "连上钉钉日历，日程才会出现"); PN_COPY(v->empty2, "在手机 App 里授权"); }
    else if (!now) { PN_COPY(v->empty, "时间还没对上，日程先不显示"); PN_COPY(v->empty2, "连上手机后自动对时"); }
    else if (s->cal_to && (d0 >= s->cal_to || d0 + AG_DAY_S <= s->cal_from)) PN_COPY(v->empty, "这天的日程在手机上看");
    else if (s->day) PN_COPY(v->empty, "这天没有安排");
    else PN_COPY(v->empty, v->n_done ? "今天的都办完了" : "今天没有安排");
}

/* ==================== 操作面板 ==================== */

/* 推迟到什么时候。过了晚上八点「今晚」就是一小时后，周日「明早」就是下周一：一样的只留一颗 */
static void fill_later(pn_core_t *c, list_t *l, int64_t now)
{
    static const char *const W[] = { [PN_SNOOZE_1H] = "1 小时后", [PN_SNOOZE_TONIGHT] = "今晚", [PN_SNOOZE_TOMORROW] = "明早", [PN_SNOOZE_WEEK] = "下周一" };
    for (int k = 0; now && k < CAP(W); k++) {
        const int64_t at = ag_snooze_at(now * 1000, pn_tz(c), k); bool dup = false; char t[8], w[PN_S_SHORT];
        for (int i = 0; i < l->n; i++) dup |= l->b[i].at == at;
        if (dup) continue;
        hm(t, sizeof t, at, pn_tz(c));
        PN_FMT(w, "%s %s", W[k], t);
        put_own(l, AG_B_SNOOZE, PN_IC_CLOCK, w, false);
        l->b[l->n - 1].at = at;
    }
}

static void fill_todo(pn_core_t *c, agenda_t *s, pn_act_vm_t *v, list_t *l, const pn_m_todo_t *t, int64_t now)
{
    const int tz = pn_tz(c); bool all_day; const int64_t at = ag_todo_when(t, &all_day); char arg[PN_S_NAME];
    if (at) when(v->kicker, sizeof v->kicker, at, all_day, now, tz); else PN_COPY(v->kicker, "随时");
    add(v->kicker, sizeof v->kicker, FROM[t->src.type < PNE_SRC_TYPE__N ? t->src.type : PNE_SRC_TYPE_MANUAL].tag);
    PN_COPY(v->title, name(t->title));
    if (t->state != PNE_TODO_STATE_OPEN) s->act_later = false;  /* 正选着，手机那边把它办完了 */
    if (s->act_later) { PN_COPY(v->state, "推迟到什么时候？"); fill_later(c, l, now); return; }
    td_sub(v->state, sizeof v->state, t, now, tz);
    l->n = td_acts(t, true, l->b, l->cap);
    if (t->state == PNE_TODO_STATE_OPEN) {
        put_own(l, AG_B_DONE, PN_IC_CHECK, "完成", false);
        put_own(l, AG_B_LATER, PN_IC_CLOCK, "推迟", false);
        l->b[l->n - 1].off = !now;                              /* 没对过时，「一小时后」说不出是几点 */
    } else put_own(l, AG_B_REOPEN, PN_IC_RESET, "改回没做", false);
    put_own(l, AG_B_DEL, PN_IC_TRASH, "删除", true);
    PN_FMT(arg, "todo:%s", t->id);
    put(l, PNE_ACTION_TYPE_OPEN_PHONE, "交给手机", arg);
}

static void fill_event(pn_core_t *c, pn_act_vm_t *v, list_t *l, const pn_m_event_t *e, int64_t now)
{
    const int tz = pn_tz(c); char arg[PN_S_NAME];
    when(v->kicker, sizeof v->kicker, e->start, e->all_day, now, tz);
    if (e->all_day) add(v->kicker, sizeof v->kicker, "全天");
    add(v->kicker, sizeof v->kicker, "日历");
    PN_COPY(v->title, name(e->title));
    ev_sub(v->state, sizeof v->state, e, 0, tz);
    l->n = ev_acts(c, e, now, l->b, l->cap - 1);                /* 留一颗给「交给手机」 */
    PN_FMT(arg, "event:%s", e->id);
    put(l, PNE_ACTION_TYPE_OPEN_PHONE, "交给手机", arg);
}

static void fill_act(pn_core_t *c, agenda_t *s, pn_act_vm_t *v)
{
    const int64_t now = ag_now(c); uint32_t rev = v->rev; list_t l = { s->btn, 0, CAP(s->btn) };
    const pn_m_event_t *e = pn_cal_find(c, s->act_id); const pn_m_todo_t *t = pn_todo_find(c, s->act_id); const pn_m_track_t *k = track_find(s, s->act_id);
    const pn_act_t *a = s->act_no ? pn_act_get(c, s->act_no) : NULL; bool grey = false;
    memset(v, 0, sizeof *v);
    v->rev = rev;                                               /* rev 归框架，清空时要留住 */
    PN_COPY(v->id, s->act_id);
    if (t) fill_todo(c, s, v, &l, t, now);
    else if (e) fill_event(c, v, &l, e, now);
    else if (k) {
        PN_COPY(v->kicker, "助理在跟进"); PN_COPY(v->title, k->title); PN_COPY(v->state, k->hint);
        put(&l, k->act.type, k->act.label, k->act.arg);
        if (!l.n) put(&l, PNE_ACTION_TYPE_OPEN_PHONE, "在手机上看", NULL);
    }
    s->n_btn = l.n;
    for (int i = 0; i < l.n; i++) {
        ag_btn_t *b = &l.b[i];
        if (b->kind == AG_B_ACT && !pn_linked(c) && needs_phone(c, &b->act)) b->off = grey = true;
        v->btns[i].icon = b->icon; v->btns[i].b.on = !b->off; v->btns[i].b.danger = b->danger;
        PN_COPY(v->btns[i].b.label, b->label);
    }
    v->n = (uint8_t)l.n;
    if (s->act_note[0]) PN_COPY(v->state, s->act_note); else if (a && a->text[0] && !s->act_later) PN_COPY(v->state, a->text);
    PN_COPY(v->hint, grey ? "手机没连上，灰的要连上才能办" : s->act_later ? "右键返回上一步" : "想改？按住 AI 键说一句");
}

void ag_view_fill(pn_core_t *c, agenda_t *s, pn_model_t *m, pn_page_t page, pn_overlay_t ov)
{
    if (page == PN_PG_AGENDA) fill_page(c, s, &m->agenda);
    if (ov == PN_OV_ACT) fill_act(c, s, &m->act);
}

/* ==================== 点、按 ==================== */

void ag_view_reset(agenda_t *s)
{
    s->day = 0; s->track_open = s->done_open = false;
    s->act_later = false; s->act_no = 0; s->n_btn = 0;
    memset(s->act_id, 0, sizeof s->act_id); memset(s->act_note, 0, sizeof s->act_note); memset(s->btn, 0, sizeof s->btn);
}

static bool open_on(pn_core_t *c, agenda_t *s, const char *id)
{
    if (!pn_cal_find(c, id) && !pn_todo_find(c, id) && !track_find(s, id)) return false;
    PN_COPY(s->act_id, id);
    s->act_later = false; s->act_no = 0; s->act_note[0] = 0; s->n_btn = 0;
    pn_ov_open(c, PN_OV_ACT);
    return true;
}
void ag_view_open(pn_core_t *c, agenda_t *s, const char *id) { pn_fx(c, open_on(c, s, id) ? PN_HAP_TICK : PN_HAP_EDGE); }

void ag_show(pn_core_t *c, const char *id)
{
    pn_go(c, PN_PG_AGENDA, NULL);
    ag_view_open(c, pn_state(c, &pn_mod_agenda), id);
}

void ag_view_page(pn_core_t *c, agenda_t *s, int page)
{
    /* 回到别的菜单页才算离开：从面板去看了纪要再回来，还停在原来那天 */
    if (page == PN_PG_HOME || page == PN_PG_INBOX || page == PN_PG_RECORDS) { s->day = 0; s->track_open = s->done_open = false; }
    if (page == PN_PG_AGENDA && pn_page(c) == PN_PG_AGENDA && *pn_page_arg(c)) ag_view_open(c, s, pn_page_arg(c));       /* 指名道姓来的 */
}

/* 办一样。办得怎么样写在面板上；从行上的胶囊直接按的，要交给手机时也把面板打开，不然不知道成没成 */
static void run(pn_core_t *c, agenda_t *s, const pn_m_action_t *a, const char *what)
{
    char id[PN_S_ID]; PN_COPY(id, what);
    const int r = pn_act_run(c, a, id);
    if (!r) { if (pn_ov(c) == PN_OV_ACT) pn_ov_close(c); return; }           /* 背夹上就办了 */
    if (r > 0 && pn_ov(c) == PN_OV_JOIN) return;                            /* 入会有它自己的弹层 */
    if (pn_ov(c) != PN_OV_ACT || strcmp(s->act_id, id)) open_on(c, s, id);
    s->act_no = PN_MAX(r, 0); s->act_note[0] = 0;
    if (r < 0) {
        PN_COPY(s->act_note, r == PN_E_LINK ? "手机没连上，连上以后再按一次" : "没发出去，再按一次");
        if (a->type == PNE_ACTION_TYPE_RECORD) { char why[PN_S_HEAD]; if (!pn_fs_can_rec(c, why, sizeof why)) PN_COPY(s->act_note, why); else PN_COPY(s->act_note, "没录上，再按一次"); }
    }
    pn_fx(c, r > 0 ? PN_HAP_TICK : PN_HAP_EDGE);
    pn_touch_ov(c, PN_OV_ACT);
}

static void press(pn_core_t *c, agenda_t *s, int k)
{
    if (k < 0 || k >= s->n_btn || s->btn[k].off) { pn_fx(c, PN_HAP_EDGE); return; }
    const ag_btn_t b = s->btn[k]; int r = PN_OK;                            /* 办的时候面板会重画，先抄下来 */
    switch (b.kind) {
    case AG_B_ACT:    run(c, s, &b.act, s->act_id); return;
    case AG_B_LATER:  s->act_later = true; s->act_note[0] = 0; s->n_btn = 0; pn_touch_ov(c, PN_OV_ACT); pn_fx(c, PN_HAP_TICK); return;
    case AG_B_DONE:   r = pn_todo_set_done(c, s->act_id, true); break;
    case AG_B_REOPEN: r = pn_todo_set_done(c, s->act_id, false); break;
    case AG_B_DEL:    r = pn_todo_delete(c, s->act_id); break;
    case AG_B_SNOOZE: r = pn_todo_snooze(c, s->act_id, b.at); break;
    }
    if (r) { PN_COPY(s->act_note, "没办成，再按一次"); pn_touch_ov(c, PN_OV_ACT); pn_fx(c, PN_HAP_EDGE); return; }
    pn_fx(c, b.kind == AG_B_DONE ? PN_HAP_DONE : PN_HAP_TICK);
    pn_ov_close(c);
}

static void row_act(pn_core_t *c, agenda_t *s, const char *id)
{
    const pn_m_event_t *e = pn_cal_find(c, id); const pn_m_todo_t *t = pn_todo_find(c, id); ag_btn_t b;
    if (e && e->resp != PNE_RESP_DECLINED ? ev_acts(c, e, ag_now(c), &b, 1) : t ? td_acts(t, false, &b, 1) : 0) run(c, s, &b.act, id);
    else pn_fx(c, PN_HAP_EDGE);
}

static void pick_day(pn_core_t *c, agenda_t *s, int off)
{
    const int64_t now = ag_now(c); const int back = now ? since_monday(now, pn_tz(c)) : 0;
    if (!now || off < -back || off > 6 - back) { pn_fx(c, PN_HAP_EDGE); return; }
    s->day = (int8_t)off;
    pn_touch_page(c, PN_PG_AGENDA);
    pn_fx(c, PN_HAP_TICK);
}

static int todo_intent(pn_core_t *c, const pn_intent_t *in)
{
    const pn_m_todo_t *t = pn_todo_find(c, in->s); const int64_t now = ag_now(c);
    if (!t) return PN_E_NOTFOUND;
    if (in->type == PN_IN_TODO_DELETE) return pn_todo_delete(c, in->s);
    if (in->type == PN_IN_TODO_TOGGLE) return pn_todo_set_done(c, in->s, t->state != PNE_TODO_STATE_DONE);
    if (in->a < PN_SNOOZE_1H || in->a > PN_SNOOZE_WEEK) return PN_E_ARG;
    return pn_todo_snooze(c, in->s, now ? ag_snooze_at(now * 1000, pn_tz(c), in->a) : 0);
}

bool ag_view_intent(pn_core_t *c, agenda_t *s, const pn_intent_t *in)
{
    const bool page = pn_page(c) == PN_PG_AGENDA, ov = pn_ov(c) == PN_OV_ACT;
    switch (in->type) {
    case PN_IN_DAY:       if (page) pick_day(c, s, in->a); return page;
    case PN_IN_ITEM_OPEN: if (page) ag_view_open(c, s, in->s); return page;
    case PN_IN_ITEM_ACT:  if (page) row_act(c, s, in->s); return page;
    case PN_IN_FOLD:
        if (!page) return false;
        if (in->a) s->done_open = !s->done_open; else s->track_open = !s->track_open;
        pn_touch_page(c, PN_PG_AGENDA);
        pn_fx(c, PN_HAP_TICK);
        return true;
    case PN_IN_BTN:       if (ov) press(c, s, in->a); return ov;
    case PN_IN_UNDO:      if (page || ov) ag_undo(c, s); return page || ov;
    case PN_IN_TODO_TOGGLE: case PN_IN_TODO_SNOOZE: case PN_IN_TODO_DELETE: {
        if (!page && !ov) return false;
        const pn_m_todo_t *t = pn_todo_find(c, in->s); const bool tick = t && in->type == PN_IN_TODO_TOGGLE && t->state != PNE_TODO_STATE_DONE;
        pn_fx(c, todo_intent(c, in) ? PN_HAP_EDGE : tick ? PN_HAP_DONE : PN_HAP_TICK);
        return true;
    }
    default: return false;
    }
}

bool ag_view_key(pn_core_t *c, agenda_t *s, pn_gesture_t g)
{
    if (pn_ov(c) != PN_OV_ACT) return false;                                /* 页面上：左键没有事做，右键照常退一步 */
    if (g == PN_G_LEFT) { press(c, s, 0); return true; }                    /* 第一颗 = 白钮 = 左键 */
    if (g != PN_G_RIGHT || !s->act_later) return false;
    s->act_later = false; s->n_btn = 0;
    pn_touch_ov(c, PN_OV_ACT);
    return true;
}
