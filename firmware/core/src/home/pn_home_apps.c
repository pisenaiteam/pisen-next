/*
 * pn_home_apps.c —— 总览：能办的事、背夹自己的功能、设置，每行的副文案是现在的真实状态。
 * 分组照调研 01 的 1.4.13，另加来电助理、存储、硬件自检三项。
 *
 * 界面怎么点：row.arg > 0 = 去那一页（PN_IN_GO）；0 = 要先判断再决定开什么，发 PN_IN_BTN、s = 行的 id。
 */
#include "pn_home_i.h"
#include <string.h>

typedef enum { A_DING = 0, A_RIDE, A_PRICE, A_MEET, A_BADGE, A_AI, A_CALL, A_FS, A_SET, A_DIAG, A_N } app_t;
static const struct { const char *id, *title; uint8_t icon, page; } APP[A_N] = {
    [A_DING]  = { "ding",  "钉钉会议", PN_IC_VIDEO, 0 },
    [A_RIDE]  = { "ride",  "叫车",     PN_IC_CAR,   0 },
    [A_PRICE] = { "price", "比价",     PN_IC_PLANE, 0 },
    [A_MEET]  = { "meet",  "会议纪要", PN_IC_DOC,   PN_PG_MEET },
    [A_BADGE] = { "badge", "名片",     PN_IC_CARD,  PN_PG_BADGE },
    [A_AI]    = { "ai",    "AI 助理",  PN_IC_MIC,   0 },
    [A_CALL]  = { "call",  "来电助理", PN_IC_PHONE, PN_PG_CALL_SET },
    [A_FS]    = { "fs",    "存储",     PN_IC_DISK,  PN_PG_STORAGE },
    [A_SET]   = { "set",   "设置",     PN_IC_GEAR,  PN_PG_SETTINGS },
    [A_DIAG]  = { "diag",  "硬件自检", PN_IC_CHIP,  PN_PG_DIAG },
};
#define PRICE_FROM "飞猪 · 途牛 · 同程"

static int page_of(pn_core_t *c, int a) { return a == A_MEET && pn_rec_on(c) ? PN_PG_REC : APP[a].page; }      /* 正在录的时候去看那一场 */

typedef struct { int64_t from, to; home_ev_t what; const pn_m_event_t *best; } pick_t;
static int pick(void *u, const pn_m_event_t *e)
{
    pick_t *p = u;
    if (e->cancelled || e->all_day) return 0;
    if (p->what == HOME_EV_NOW) {                               /* 两件叠着时说后开始的那件 */
        if (e->start <= p->from && e->end > p->from && (!p->best || e->start > p->best->start)) p->best = e;
        return 0;
    }
    bool want = p->what == HOME_EV_ANY || (p->what == HOME_EV_RIDE ? e->ride : e->join || e->kind == PNE_EVENT_KIND_ONLINE);
    if (want && e->start > p->from && e->start < p->to && (!p->best || e->start < p->best->start)) p->best = e;
    return 0;
}
const pn_m_event_t *pn_home_event(pn_core_t *c, home_ev_t what)
{
    int64_t e = pn_epoch(c);
    pick_t p = { .from = e / 1000, .to = e ? pn_day_start(e, pn_tz(c)) / 1000 + 86400 : 0, .what = what };
    if (e) pn_cal_each(c, pick, &p);
    return p.best;
}

static void event_line(pn_core_t *c, char *dst, size_t cap, const pn_m_event_t *e)
{
    char w[8], name[PN_S_NAME];
    pn_fmt_hm(w, sizeof w, e->start * 1000, pn_tz(c));
    pn_home_brief(name, sizeof name, e->title);
    pn_fmt(dst, cap, "%s %s", w, name);
}

/* 有没有这一类的卡在等。有就写进 r，返回 true */
static bool card_line(pn_core_t *c, uint8_t kind, pn_row_vm_t *r)
{
    bool live; char w[PN_S_SHORT];
    const pn_m_card_t *k = pn_card_kind(c, kind, &live);
    if (!k) return false;
    if (live) { PN_COPY(r->sub, "有一件等你决定"); r->tone = PN_TONE_ACCENT; return true; }
    pn_fmt_when(w, sizeof w, k->show_at * 1000, pn_epoch(c), pn_tz(c));
    PN_FMT(r->sub, "%s 提醒你", w);
    return true;
}

static void line_ding(pn_core_t *c, pn_row_vm_t *r)
{
    const pn_m_event_t *e;
    if (!pn_set(c)->push_join) PN_COPY(r->sub, "入会提醒关着");
    else if (card_line(c, PNE_CARD_KIND_JOIN, r)) return;
    else if ((e = pn_home_event(c, HOME_EV_MEET)) != NULL) event_line(c, r->sub, sizeof r->sub, e);
    else PN_FMT(r->sub, "钉钉日历 · 会前 %d 分钟叫你", pn_set(c)->join_before_min);
}

static void line_ride(pn_core_t *c, pn_row_vm_t *r)
{
    char head[PN_S_NAME], text[PN_S_HEAD]; uint8_t tone = 0; const pn_m_event_t *e;
    if (pn_ride_line(c, head, sizeof head, text, sizeof text, &tone)) { PN_COPY(r->sub, head); r->tone = tone; }
    else if (card_line(c, PNE_CARD_KIND_RIDE, r)) return;
    else if (!pn_linked(c)) PN_COPY(r->sub, "手机没连上");
    else if ((e = pn_home_event(c, HOME_EV_RIDE)) != NULL) event_line(c, r->sub, sizeof r->sub, e);
    else PN_COPY(r->sub, "滴滴 · 高德算路程");
}

static void line_fs(pn_core_t *c, pn_row_vm_t *r)
{
    const pn_m_fs_info_t *f = pn_fs(c); char w[PN_S_SHORT];
    switch (f->st) {
    case PNE_FS_STATE_NONE:  PN_COPY(r->sub, "没找到录音盘"); r->tone = PN_TONE_WARN; return;
    case PNE_FS_STATE_FAULT: PN_COPY(r->sub, "录音盘有问题，点开看看"); r->tone = PN_TONE_WARN; return;
    case PNE_FS_STATE_USB:   PN_COPY(r->sub, "正连着电脑"); return;
    default: break;
    }
    pn_fmt_span(w, sizeof w, f->free_min);
    PN_FMT(r->sub, "还能录约 %s", w);
    if (f->unsynced) { char s[PN_S_SHORT]; PN_FMT(s, " · %u 场没回传", (unsigned)f->unsynced); size_t n = strlen(r->sub); pn_copy(r->sub + n, s, sizeof r->sub - n); }
}

static void line_call(pn_core_t *c, pn_row_vm_t *r)
{
    const pn_m_call_cfg_t *k = pn_set_call(c);
    if (!k->popup) PN_COPY(r->sub, "来电弹屏关着");
    else if (!k->handoff_ok || k->answer_when == PNE_CALL_WHEN_NEVER) PN_COPY(r->sub, "来电弹出来给你看");      /* 转接没验证过就接不了，不说替你接 */
    else PN_COPY(r->sub, k->answer_when == PNE_CALL_WHEN_BUSY ? "你没空时替你接" : "来电都先替你接");
}

static void line(pn_core_t *c, app_t a, pn_row_vm_t *r)
{
    char why[PN_S_HEAD] = "";
    switch (a) {
    case A_DING: line_ding(c, r); break;
    case A_RIDE: line_ride(c, r); break;
    case A_PRICE: if (!card_line(c, PNE_CARD_KIND_PRICE, r)) PN_COPY(r->sub, pn_linked(c) ? PRICE_FROM : "手机没连上"); break;
    case A_MEET:
        if (pn_rec_on(c)) { PN_COPY(r->sub, "正在录音"); r->tone = PN_TONE_DANGER; }
        else if (!pn_fs_can_rec(c, why, sizeof why)) { PN_COPY(r->sub, why[0] ? why : "现在不能录音"); r->tone = PN_TONE_WARN; }
        else PN_COPY(r->sub, "按住左键就能录");
        break;
    case A_BADGE: PN_COPY(r->sub, pn_badge_ready(c) ? "见面时亮出来 · 主页按右键" : "先在手机 App 里做一张"); break;
    case A_AI: PN_COPY(r->sub, "按住侧边 AI 键说"); break;
    case A_CALL: line_call(c, r); break;
    case A_FS: line_fs(c, r); break;
    case A_SET: PN_COPY(r->sub, pn_set(c)->dnd ? "勿扰开着" : "设备与账号 · 勿扰 · 关机"); break;
    case A_DIAG: PN_COPY(r->sub, pn_diag_on(c) ? "正在自检" : "查一遍屏、声音、按键和连接"); break;
    default: break;
    }
    if (!r->tone) r->tone = PN_TONE_T2;
}

void pn_apps_fill(pn_core_t *c, pn_list_vm_t *v, const char *note)
{
    static const struct { const char *name; uint8_t from, to; } GROUP[] = {
        { "助理能办的事", A_DING, A_PRICE }, { "背夹自己的", A_MEET, A_FS }, { "更多", A_SET, A_DIAG },
    };
    HOME_BLANK(v);
    PN_COPY(v->title, "总览");
    PN_COPY(v->foot, note[0] ? note : "右键单按 · 回主页");
    for (int g = 0; g < (int)PN_ARRAY_LEN(GROUP); g++) {
        pn_row_vm_t *h = &v->rows[v->n++];
        h->kind = PN_ROW_HEADER;
        PN_COPY(h->title, GROUP[g].name);
        for (int a = GROUP[g].from; a <= GROUP[g].to; a++) {
            pn_row_vm_t *r = &v->rows[v->n++];
            r->kind = PN_ROW_NAV; r->icon = APP[a].icon; r->arg = (int16_t)page_of(c, a);
            PN_COPY(r->id, APP[a].id); PN_COPY(r->title, APP[a].title);
            line(c, (app_t)a, r);
        }
    }
}

static void no_phone(pn_core_t *c, const char *text) { pn_home_say(c, PN_PG_APPS, text); pn_fx(c, PN_HAP_EDGE); }

bool pn_apps_tap(pn_core_t *c, const char *id)
{
    int a = 0; bool live;
    while (a < A_N && strcmp(APP[a].id, id)) a++;
    if (a >= A_N) return false;
    if (page_of(c, a)) { pn_go(c, (pn_page_t)page_of(c, a), NULL); return true; }
    const pn_m_card_t *k = pn_card_kind(c, a == A_DING ? PNE_CARD_KIND_JOIN : a == A_RIDE ? PNE_CARD_KIND_RIDE : PNE_CARD_KIND_PRICE, &live);
    switch (a) {
    case A_DING:                                                /* 有入会卡就看那张，没到点也能先看；没有就去日程里看 */
        if (k) pn_card_open(c, k->id); else pn_go(c, PN_PG_AGENDA, NULL);
        break;
    case A_RIDE: {
        const pn_m_event_t *e = pn_home_event(c, HOME_EV_RIDE);
        if (pn_ride(c)) pn_ride_open(c, NULL, NULL);
        else if (!pn_linked(c)) no_phone(c, "手机没连上，现在叫不了车");
        else if (k) pn_ride_open(c, k->id, k->ref[0] ? k->ref : NULL);
        else pn_ride_open(c, NULL, e ? e->id : NULL);
        break;
    }
    case A_PRICE:
        if (!pn_linked(c)) no_phone(c, "手机没连上，现在查不了价");
        else if (k) pn_price_open(c, k->id, k->ref[0] ? k->ref : NULL);
        else pn_price_open(c, NULL, NULL);
        break;
    default:                                                    /* AI 助理没有页面，告诉他怎么用 */
        pn_home_say(c, PN_PG_APPS, "按住侧边的 AI 键，说完松开");
        pn_fx(c, PN_HAP_TICK);
    }
    return true;
}
