/*
 * pn_rec.c —— 听记：收音、开、停、撤销、标记、备注、字幕，和手机发来的操作。
 *
 * 停了就是停了：先关麦，再做别的。撤销是重新开麦接着录，中间那几秒没有声音，时间线上留一个 gap。
 * 按下左键就开麦先攒着，满 1 秒松手（keys 调 pn_rec_start）才算数，开头不丢；没算数就关麦、丢掉。
 */
#include "pn_rec_i.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PN_TAG "rec"
#define EVENT_NEAR_S   600                             /* 日程开始的前后 10 分钟内算是在开这个会（docs/03 G13） */
#define SEGS_MAX       500                             /* 一场最多几段：reclib 的段表放得下 512 段 */
#define CAP_RETRY_MS   5000                            /* 字幕没开成，多久以后再试。待样机定 */
#define CAP_STALE_MS   8000                            /* 这么久没有新字幕就收掉：手机那边可能断了。待样机定 */
#define LEVEL_MS       1000                            /* rec_level 一秒一次（docs/02 §9） */
#define CARD_KEEP_S    (7 * 86400)

typedef enum { BY_HAND /* 按键、点屏 */, BY_PHONE, BY_SELF /* 满了、坏了、太热、没电 */, BY_OFF /* 要关机、要清空 */ } by_t;

rec_t *rec_of(pn_core_t *c) { return pn_state(c, &pn_mod_rec); }

static void pump(pn_core_t *c, void *a);
static void undo_over(pn_core_t *c, void *a);
static void late_over(pn_core_t *c, void *a);
static void level_eval(rec_t *s);
static void cap_eval(rec_t *s);
static void cap_end(rec_t *s, bool cancelled);
static bool stop(rec_t *s, uint8_t end, by_t by);

/* ==================== 麦 ==================== */

static void sink(void *u, const uint8_t *pkt, uint16_t n, uint32_t t_ms) { rec_t *s = u; pn_ring_put(&s->ring, t_ms, pkt, n); }     /* 采集线程里 */

static int mic_on(rec_t *s)
{
    const pn_port_t *p = pn_port(s->c);
    pn_ring_clear(&s->ring);
    s->tag_ok = false;
    int r = p->audio->mic_open(p->ctx, PN_MIC_REC, sink, s);
    if (r) return r;
    s->mic = true; s->mic_at = s->heard_at = s->pump_at = pn_now(s->c);
    return PN_OK;
}
static void mic_off(rec_t *s)
{
    const pn_port_t *p = pn_port(s->c);
    if (s->mic) p->audio->mic_close(p->ctx, PN_MIC_REC);
    s->mic = false;
}

static void disarm(rec_t *s)
{
    pn_timer_stop(s->c, &s->t_arm);
    if (!s->armed) return;
    s->armed = false;
    mic_off(s);
    pn_ring_clear(&s->ring);
}
static void arm_over(pn_core_t *c, void *a) { (void)c; disarm(a); }
static void arm(rec_t *s)
{
    const char *w; char why[PN_S_HEAD];
    if (s->cur || s->mic || rec_check(s, &w, why)) return;                     /* 不能录的时候一下麦也不开 */
    if (mic_on(s)) return;                             /* 松手开录时会再试一次，那时候再说 */
    s->armed = true;
    pn_timer_start(s->c, &s->t_arm, REC_ARM_MS, arm_over, s);
}

/* ==================== 一场录音 ==================== */

void rec_take_rec(const rec_take_t *t, uint8_t state, pn_m_rec_t *out)
{
    *out = t->r;
    out->state = state;
    out->dur_ms = REC_MS(t->pkts);
    out->segs = (uint16_t)(t->open ? t->seg - 1 : t->seg);
    out->bytes = t->bytes; out->marks = t->marks; out->notes = t->notes;
    out->has |= PN_M_REC_HAS_SEGS | PN_M_REC_HAS_BYTES | PN_M_REC_HAS_MARKS | PN_M_REC_HAS_NOTES;
}

static void lib_put(rec_t *s, const rec_take_t *t, uint8_t state) { rec_take_rec(t, state, &s->u.rec); pn_lib_put(s->c, &s->u.rec); }

/* 盘不好、收尾拖久了，reclib 会当这一场断过电，先替我们收掉，手机那时听到的是少一截的。
 * 已经收掉的再说一遍收好了，它不会再告诉手机，所以先说还在录，让它当成重新停了一次 */
int rec_lib_saved(rec_t *s, pn_m_rec_t *r)
{
    const pn_m_rec_t *had = pn_lib_find(s->c, r->id);
    if (had && had->state != PNE_REC_STATE_RECORDING && (had->recovered != r->recovered || had->segs != r->segs || had->dur_ms != r->dur_ms)) {
        r->state = PNE_REC_STATE_RECORDING;
        pn_lib_put(s->c, r);
    }
    r->state = PNE_REC_STATE_SAVED;
    return pn_lib_put(s->c, r);
}

static void no_event_title(rec_t *s, rec_take_t *t)
{
    pn_tm_t m;
    if (!t->r.start) { PN_COPY(t->r.title, "录音"); return; }
    pn_tm(t->r.start * 1000, pn_tz(s->c), &m);
    PN_FMT(t->r.title, "录音 %02d-%02d %02d:%02d", m.mon, m.day, m.hour, m.min);
}

static bool usable(const pn_m_event_t *e) { return e && !e->cancelled && !e->all_day && e->title[0]; }
static void set_title(rec_t *s, rec_take_t *t, const char *title, const char *event_id)
{
    pn_core_t *c = s->c; const int64_t at = t->r.start;
    const pn_m_event_t *e = event_id && event_id[0] ? pn_cal_find(c, event_id) : NULL;
    if (!e && at && !(title && title[0])) {            /* 刚开始的、马上要开始的、开了一阵的，按这个先后 */
        const pn_m_event_t *on = pn_cal_now(c, at), *next = pn_cal_next(c, at);
        if (!usable(on)) on = NULL;
        if (!usable(next) || next->start - at > EVENT_NEAR_S) next = NULL;
        e = on && at - on->start <= EVENT_NEAR_S ? on : next ? next : on;
    }
    if (e) { PN_COPY(t->r.event_id, e->id); t->r.has |= PN_M_REC_HAS_EVENT_ID; }
    if (title && title[0]) PN_COPY(t->r.title, title);
    else if (e && e->title[0]) PN_COPY(t->r.title, e->title);
    else no_event_title(s, t);
}

static void new_id(rec_t *s, rec_take_t *t)
{
    pn_core_t *c = s->c; const pn_port_t *p = pn_port(c); pn_tm_t m; uint8_t h[2]; bool used;
    do {
        p->crypto->random(p->ctx, h, sizeof h);
        if (t->r.start) {
            pn_tm(t->r.start * 1000, pn_tz(c), &m);
            PN_FMT(t->r.id, "r%02d%02d%02d-%02d%02d-%02x%02x", m.year % 100, m.mon, m.day, m.hour, m.min, h[0], h[1]);
        } else PN_FMT(t->r.id, "r0-%u-%02x%02x", (unsigned)pn_boot_id(c), h[0], h[1]);
        used = pn_lib_find(c, t->r.id) != NULL;
        for (const rec_take_t *x = s->takes; x; x = x->next) if (!strcmp(x->r.id, t->r.id)) used = true;
    } while (used);
}

static rec_take_t *new_take(rec_t *s, int64_t born)
{
    pn_core_t *c = s->c; int64_t e = pn_epoch(c);
    rec_take_t *t = pn_new(c, sizeof *t);
    if (!t) return NULL;
    t->qt = &t->q; t->nt = &t->nq; t->part = 1; t->meta = true; t->born = born;
    t->r.kind = PNE_REC_KIND_MEETING; t->r.state = PNE_REC_STATE_RECORDING;
    if (e) { t->r.start = (e - (pn_now(c) - born)) / 1000; t->r.clock = true; }
    new_id(s, t);
    pn_rec_dir(t->dir, t->r.id);
    rec_take_t **p = &s->takes;
    while (*p) p = &(*p)->next;
    *p = t;
    return t;
}

static void tell_mark(rec_t *s, const rec_take_t *t, uint8_t kind, uint32_t ms, const char *text)
{
    if (!pn_linked(s->c)) return;                      /* 手机连上以后 rec_get 会把标记都带过去，不用补 */
    pn_p_rec_mark_t m = { .mark = { .ms = ms, .kind = kind } };
    PN_COPY(m.id, t->r.id);
    if (text && text[0]) { PN_COPY(m.mark.text, text); m.mark.has = PN_M_MARK_HAS_TEXT; }
    pn_push(s->c, pn_p_rec_mark_enc(&m), PN_P_REC_MARK_FLAGS, NULL, NULL);
}
static void note(rec_t *s, rec_take_t *t, uint8_t kind, uint32_t ms, uint32_t dur_ms, const char *text)
{
    rec_save_note(s, t, kind, ms, dur_ms, text);
    tell_mark(s, t, kind, ms, text);
    pn_touch_page(s->c, PN_PG_REC);
}

/* 这一场封口、转入收尾。body 还掉，停了以后只剩几 KB */
static void close_take(rec_t *s, rec_take_t *t, uint8_t end)
{
    if (!rec_save_seal(s, t)) t->hurt = true;          /* 内存不够，末页出不来：盘上的 .part 留给断电恢复那一套 */
    t->open = false;
    pn_del(s->c, t->body); t->body = NULL;
    t->r.end = end; t->r.has |= PN_M_REC_HAS_END;
    t->stop_at = pn_now(s->c); t->retry_at = 0;
    t->ph = TK_CLOSING; t->meta = t->push = true;
    s->cur = NULL;
}

/* 满 4 小时：不关麦，换一场接着录（docs/03 G15） */
static bool roll(rec_t *s)
{
    pn_core_t *c = s->c; rec_take_t *o = s->cur, *t; char base[PN_S_TITLE - 8]; char *p;
    close_take(s, o, PNE_REC_END_LIMIT);
    pn_bus(c, PN_BUS_REC, 0, o->r.id);
    if (!(t = new_take(s, pn_now(c)))) { s->cur = o; return false; }
    t->part = o->part + 1;
    PN_COPY(base, o->r.title);
    if (o->part > 1 && (p = strrchr(base, '(')) && p > base) p[-1] = 0;        /* 「周会 (2)」→「周会」→「周会 (3)」 */
    PN_FMT(t->r.title, "%s (%d)", base, t->part);
    PN_COPY(t->r.event_id, o->r.event_id); t->r.has |= o->r.has & PN_M_REC_HAS_EVENT_ID;
    t->cap_off = o->cap_off; t->first_pkt = true;
    s->cur = t; s->shown_ms = 0;
    PN_LOGI(c, "%s 满 4 小时，接着录 %s", o->r.id, t->r.id);
    cap_end(s, false);                                 /* 字幕跟着新的编号重开 */
    pn_trace(c, PN_T_REC_START, true, 0, 0);            /* 0：不是谁叫开的 */
    pn_bus(c, PN_BUS_REC, 1, t->r.id);
    pn_state_dirty(c);
    return true;
}

/* 环里有多少取多少。false = 内存不够了 */
static bool take_in(rec_t *s)
{
    uint32_t tag = 0; int n; const int64_t now = pn_now(s->c);
    if (s->paused) { pn_ring_clear(&s->ring); return true; }
    while ((n = pn_ring_get(&s->ring, &tag, s->pkt, sizeof s->pkt)) != -1) {
        rec_take_t *t = s->cur;
        s->heard_at = now; s->deaf = false;
        if (s->tag_ok && tag > s->tag) t->lost += (tag - s->tag + PN_LIM_OPUS_FRAME_MS / 2) / PN_LIM_OPUS_FRAME_MS - 1;     /* 时间戳跳了几帧，就是丢了几帧 */
        s->tag = tag; s->tag_ok = true;
        if (n <= 0) { t->lost++; continue; }           /* 空的，或者比一帧 Opus 能有的还大 */
        if (!t->first_pkt) { t->first_pkt = true; pn_trace(s->c, PN_T_REC_ENC, true, 0, 0); }
        if (!rec_save_pkt(s, t, s->pkt, n)) return false;
        if ((t->pkts >= REC_LIMIT_PKTS || (t->seg >= SEGS_MAX && !t->open)) && !roll(s)) return false;
    }
    s->pump_at = now;
    return true;
}

/* ==================== 能不能开始 ==================== */

int rec_check(rec_t *s, const char **wire, char why[PN_S_HEAD])
{
    pn_core_t *c = s->c; const char *t = NULL; int r = PN_E_STATE, b = pn_batt(c);
    why[0] = 0;
    if (!pn_bound(c)) { *wire = PN_ERR_NOT_BOUND; t = "先绑定手机，才能录音"; }
    else if (s->cur) { *wire = PN_ERR_RECORDING; t = "已经在录了"; }
    else if (s->off || pn_wiping(c)) { *wire = PN_ERR_BUSY; t = "正在关机"; }
    else if (pn_onboarding(c) || pn_page(c) == PN_PG_PAIR) { *wire = PN_ERR_BUSY; t = "先把设置走完再录"; }
    else if (pn_ota_on(c)) { *wire = PN_ERR_BUSY; t = "正在升级，升完再录"; }
    else if (pn_diag_on(c)) { *wire = PN_ERR_BUSY; t = "正在自检，做完再录"; }
    else if (pn_call_on(c)) { *wire = PN_ERR_IN_CALL; t = "正在通话，挂了再录"; }
    else if (b >= 0 && b < REC_BATT_MIN && !pn_ext_power(c)) { *wire = PN_ERR_LOW_BATT; t = "电量太低，先充一会儿再录"; }
    if (t) { pn_copy(why, t, PN_S_HEAD); return r; }
    if (pn_fs_can_rec(c, why, PN_S_HEAD)) return PN_OK;
    switch (pn_fs(c)->st) {
    case PNE_FS_STATE_NONE: case PNE_FS_STATE_FAULT: *wire = PN_ERR_NO_MEDIA; return PN_E_UNSUPPORTED;
    case PNE_FS_STATE_USB: case PNE_FS_STATE_BUSY: *wire = PN_ERR_BUSY; return PN_E_STATE;
    default: *wire = PN_ERR_NO_SPACE; return PN_E_NOSPACE;
    }
}

/* ==================== 开、停、撤销 ==================== */

/* 开麦以后的事，开始和接着录都一样 */
static void go_live(rec_t *s, rec_take_t *t)
{
    pn_core_t *c = s->c;
    s->cur = t; s->armed = s->paused = s->called = s->deaf = false;
    s->shown_ms = REC_MS(t->pkts); s->flush_until = 0;
    pn_timer_stop(c, &s->t_arm);
    pn_timer_every(c, &s->t_pump, REC_PUMP_MS, pump, s);
    pn_no_sleep(c, "rec", true);
    pn_led(c, "rec", PN_LED_REC, PN_LED_BREATH);
    pn_fx(c, PN_HAP_START);
    pn_bus(c, PN_BUS_REC, 1, t->r.id);
    pn_state_dirty(c);
    s->meet_why[0] = 0;
    cap_eval(s); level_eval(s);
    pump(c, s);                                        /* 按下左键以来攒的先收进来，顺便把目录建上 */
}

/* 上一场的撤销期到此为止 */
static void settle_last(rec_t *s)
{
    rec_take_t *t = s->last;
    pn_timer_stop(s->c, &s->t_undo); pn_timer_stop(s->c, &s->t_late);
    s->last = NULL; s->can_undo = false;
    if (t) rec_counted(s, t);
    rec_save_step(s);                                  /* 顺便把收完尾的放掉 */
}

int rec_start(rec_t *s, const char *title, const char *event_id, uint8_t via, const char **wire)
{
    pn_core_t *c = s->c; char why[PN_S_HEAD]; const char *w = NULL; rec_take_t *t = NULL; bool mic = false;
    const int32_t by = via == PNE_VIA_KEY ? 1 : via == PNE_VIA_TOUCH ? 2 : 3;
    int r = rec_check(s, &w, why);
    if (!r && !(t = new_take(s, s->armed ? s->mic_at : pn_now(c)))) { r = PN_E_NOMEM; w = PN_ERR_INTERNAL; PN_COPY(why, "内存不够，重启一下再试"); }
    pn_trace(c, PN_T_REC_START, !r, r ? r : by, 0);
    if (!r) {
        mic = true;
        if (!s->mic && (r = mic_on(s))) { w = PN_ERR_IO; PN_COPY(why, "麦克风打不开，再试一次"); }
        pn_trace(c, PN_T_REC_MIC, !r, r, 0);
    }
    if (r) {
        PN_LOGW(c, "没开成：%s", w);
        if (t) rec_take_free(s, t);
        if (!mic) disarm(s);
        if (wire) *wire = w;
        if (by != 3) { pn_fx(c, PN_HAP_EDGE); rec_ui_blocked(s, why); }        /* 手机叫开的，手机自己会说 */
        return r;
    }
    set_title(s, t, title, event_id);
    settle_last(s);
    PN_LOGI(c, "开始录 %s", t->r.id);
    go_live(s, t);
    rec_ui_live(s);
    rec_ui_state(s);
    return PN_OK;
}

/* 自己停的要说为什么。kept 为假 = 还不到 3 秒，没存 */
static const char *why_text(const rec_take_t *t, uint8_t end, bool kept)
{
    switch (end) {
    case PNE_REC_END_STORAGE_FULL: return kept ? "录音盘满了，已经自动存好" : "录音盘满了，没录成";
    case PNE_REC_END_LOW_BATT: return kept ? "电量太低，已经自动存好" : "电量太低，没录成";
    case PNE_REC_END_THERMAL: return kept ? "有点热，先歇一会儿，录的都存好了" : "有点热，先歇一会儿再录";
    case PNE_REC_END_ERROR:
        if (t->fails) return !kept ? "录音盘写不进去，没录成" : t->first_sync ? "录音盘写不进去，前面的存好了" : "录音盘写不进去，还在试着存";
        return kept ? "麦克风没有声音，前面的存好了" : "麦克风没有声音，没录成";
    default: return "";
    }
}

/* 停。返回 false = 太短，没存 */
static bool stop(rec_t *s, uint8_t end, by_t by)
{
    pn_core_t *c = s->c; rec_take_t *t; char id[PN_S_ID];
    mic_off(s);                                        /* 先关麦 */
    if (!take_in(s)) s->cur->hurt = true;              /* 关麦以前收到的 */
    pn_timer_stop(c, &s->t_pump);
    t = s->cur;
    const bool kept = t->pkts >= REC_MIN_PKTS; const char *why = why_text(t, end, kept);
    PN_COPY(id, t->r.id);
    cap_end(s, !kept);
    settle_last(s);
    if (kept) {
        close_take(s, t, end);
        s->last = t; s->can_undo = end == PNE_REC_END_USER;
        if (s->can_undo) pn_timer_start(c, &s->t_undo, REC_UNDO_MS, undo_over, s);
        pn_timer_start(c, &s->t_late, REC_LATE_MS, late_over, s);
    } else {
        if (t->known) lib_put(s, t, PNE_REC_STATE_DELETED);
        pn_trace(c, PN_T_REC_CANCEL, true, 0, 0);
        t->ph = TK_DROP; t->stop_at = pn_now(c); t->retry_at = 0;
        s->cur = NULL;
    }
    s->paused = false;
    PN_LOGI(c, "停了 %s，%u 秒，原因 %d", id, (unsigned)(REC_MS(t->pkts) / 1000), (int)end);
    pn_led(c, "rec", PN_LED_REC, PN_LED_OFF);
    pn_no_sleep(c, "rec", false);
    if (by != BY_OFF) pn_fx(c, by == BY_SELF || !kept ? PN_HAP_END : PN_HAP_DONE);
    pn_bus(c, PN_BUS_REC, 0, id);
    pn_state_dirty(c);
    level_eval(s);
    rec_save_step(s);
    const bool here = pn_page(c) == PN_PG_REC, seen = here && pn_screen(c) >= PN_SCR_DIM;
    if (by == BY_HAND) rec_ui_minutes(s, kept ? id : "", kept ? why : "太短，没存", true);
    else if (by == BY_SELF && !kept) rec_ui_blocked(s, why);                   /* 刚开就坏了，等于没开成 */
    else if (by != BY_OFF && here) { if (kept) rec_ui_minutes(s, id, why, false); else pn_back(c); }
    if (by == BY_SELF && kept && !seen && (end == PNE_REC_END_STORAGE_FULL || end == PNE_REC_END_ERROR)) {        /* 人没看着，录音自己停了，要说一声。太热和没电 power 会整屏说 */
        char pill[PN_S_HEAD];
        PN_FMT(pill, "录音停了：%s", why);
        rec_info_card(s, id, pill, "录音自己停了", why);
    }
    rec_ui_state(s);
    return kept;
}

void rec_halt(rec_t *s, uint8_t end) { if (s->cur) stop(s, end, BY_SELF); }

int rec_resume(rec_t *s)
{
    pn_core_t *c = s->c; rec_take_t *t = s->last; const char *w; char why[PN_S_HEAD]; int r;
    if (!t || !s->can_undo || s->cur) return PN_E_NOTFOUND;
    if ((r = rec_check(s, &w, why))) { pn_fx(c, PN_HAP_EDGE); rec_ui_blocked(s, why); return r; }
    if (!s->mic && (r = mic_on(s))) { pn_fx(c, PN_HAP_EDGE); rec_ui_blocked(s, "麦克风打不开，再试一次"); return r; }
    pn_ring_clear(&s->ring);                           /* 左键按下时攒的不要：接着录从现在开始 */
    pn_timer_stop(c, &s->t_undo); pn_timer_stop(c, &s->t_late);
    s->last = NULL; s->can_undo = false;
    t->ph = TK_LIVE; t->meta = true;
    t->r.end = 0; t->r.has &= ~(uint64_t)PN_M_REC_HAS_END;
    PN_LOGI(c, "接着录 %s", t->r.id);
    rec_save_note(s, t, PNE_MARK_KIND_GAP, REC_MS(t->pkts), 0, NULL);
    tell_mark(s, t, PNE_MARK_KIND_GAP, REC_MS(t->pkts), NULL);
    t->told = false;
    lib_put(s, t, PNE_REC_STATE_RECORDING);
    go_live(s, t);
    rec_ui_live(s);
    rec_ui_state(s);
    return PN_OK;
}

void rec_counted(rec_t *s, rec_take_t *t)
{
    pn_core_t *c = s->c; uint32_t n = 0, sec = REC_MS(t->pkts) / 1000; int i = (int)PN_ARRAY_LEN(t->hist);
    if (t->ph != TK_DONE || t->counted || (s->last == t && s->can_undo)) return;
    t->counted = true;
    while (i > 0 && n * 100 < t->n_sync) n += t->hist[--i];                    /* 从最慢的往回数，数满 1% */
    pn_trace(c, PN_T_REC_STOP, true, (int32_t)sec, t->seg);
    pn_trace(c, PN_T_AUDIO_DROP, true, (int32_t)t->lost, (int32_t)sec);
    pn_trace(c, PN_T_STORE_SYNC, true, i * 8 + 8 > t->sync_max ? t->sync_max : i * 8 + 8, t->sync_max);
}

static void undo_over(pn_core_t *c, void *a)
{
    rec_t *s = a;
    s->can_undo = false;
    if (s->last) rec_counted(s, s->last);
    pn_touch_page(c, PN_PG_MINUTES);
    rec_ui_state(s);
}
static void late_over(pn_core_t *c, void *a) { (void)c; settle_last(a); }

/* 会上本人接了电话：对方的话不该录进来。关麦、封口，挂了接着录，还是同一场（docs/03 G12） */
static void hold(rec_t *s)
{
    if (!s->cur || s->paused) return;
    mic_off(s);
    bool ok = take_in(s);
    s->paused = true;
    if (!ok || !rec_save_seal(s, s->cur)) { rec_halt(s, PNE_REC_END_ERROR); return; }
    pn_timer_stop(s->c, &s->t_pump);
    s->cur->push = true;
    PN_LOGI(s->c, "在接电话，先停着");
    note(s, s->cur, PNE_MARK_KIND_PAUSE, REC_MS(s->cur->pkts), 0, NULL);
    cap_eval(s); level_eval(s);
    rec_save_step(s);
    rec_ui_state(s);
}
static void unhold(rec_t *s)
{
    if (!s->cur || !s->paused) return;
    s->paused = false;
    note(s, s->cur, PNE_MARK_KIND_RESUME, REC_MS(s->cur->pkts), 0, NULL);
    if (mic_on(s)) { rec_halt(s, PNE_REC_END_ERROR); return; }
    pn_timer_every(s->c, &s->t_pump, REC_PUMP_MS, pump, s);
    PN_LOGI(s->c, "电话挂了，接着录");
    cap_eval(s); level_eval(s);
    rec_ui_state(s);
}

/* ==================== 每 200 毫秒 ==================== */

static void pump(pn_core_t *c, void *a)
{
    rec_t *s = a; const int64_t now = pn_now(c);
    if (!s->cur) return;
    bool ok = take_in(s);
    rec_take_t *t = s->cur;
    if (ok && now < s->flush_until) ok = rec_save_early(s, t);
    if (!ok) { PN_LOGE(c, "内存不够，录不下去了"); rec_halt(s, PNE_REC_END_ERROR); return; }
    if (t->paged - t->saved >= REC_HOLD_PKTS) { PN_LOGE(c, "攒了 80 秒还写不进盘"); t->fails = PN_MAX(t->fails, 1); rec_halt(s, PNE_REC_END_ERROR); return; }
    if (s->mic && now - s->heard_at >= REC_DEAF_MS) {  /* 麦没声音：关了重开一次，再不行就停 */
        pn_trace(c, PN_T_REC_ENC, false, PN_E_TIMEOUT, 0);
        if (s->deaf) { rec_halt(s, PNE_REC_END_ERROR); return; }
        PN_LOGW(c, "%d 秒没有声音，重开麦", REC_DEAF_MS / 1000);
        mic_off(s);
        if (mic_on(s)) { rec_halt(s, PNE_REC_END_ERROR); return; }
        s->deaf = true; t->first_pkt = false;
        note(s, t, PNE_MARK_KIND_GAP, REC_MS(t->pkts), 0, NULL);
    }
    if (!t->known && t->pkts >= REC_MIN_PKTS) { t->known = true; lib_put(s, t, PNE_REC_STATE_RECORDING); }       /* 满 3 秒才算有这一场：太短的不该在记录里闪一下 */
    if (s->cap.text[0] && now - s->cap.at >= CAP_STALE_MS) { s->cap.text[0] = 0; pn_touch_page(c, PN_PG_REC); }
    if (!s->cap.h) cap_eval(s);
    rec_save_step(s);
}

/* ==================== 字幕（docs/02 §14） ==================== */

static void cap_end(rec_t *s, bool cancelled)
{
    if (s->cap.h > 0) pn_voice_end(s->c, s->cap.h, cancelled);
    s->cap.h = 0;
    if (s->cap.text[0]) { s->cap.text[0] = 0; pn_touch_page(s->c, PN_PG_REC); }
}

static void cap_eval(rec_t *s)
{
    pn_core_t *c = s->c; const pn_m_settings_t *set = pn_set(c); const int b = pn_batt(c); const int64_t now = pn_now(c);
    if (pn_ext_power(c) || b < 0 || b >= REC_BATT_CAP + 2) s->cap.low = false; else if (b < REC_BATT_CAP) s->cap.low = true;
    const bool link = pn_linked(c), want = s->cur && !s->paused && !s->cur->cap_off && set->caption && set->cloud_ok && link && !s->cap.low;
    if (!want) { if (s->cap.h) cap_end(s, !link); return; }
    if (s->cap.h || now < s->cap.retry_at) return;
    int h = pn_voice_open(c, PN_MIC_LISTEN);
    if (h > 0) {
        pn_p_ai_begin_t *b2 = &s->u.ask;
        memset(b2, 0, sizeof *b2);
        pn_new_id(c, b2->req_id, "rq-");
        b2->kind = PNE_VOICE_KIND_CAPTION;
        PN_COPY(b2->rec_id, s->cur->r.id); b2->rec_ms = pn_rec_ms(c);
        b2->has = PN_P_AI_BEGIN_HAS_REC_ID | PN_P_AI_BEGIN_HAS_REC_MS;
        if (pn_voice_send(c, h, b2)) { pn_voice_end(c, h, true); h = 0; }
    }
    if (h > 0) s->cap.h = h; else s->cap.retry_at = now + CAP_RETRY_MS;        /* 字幕开不成不影响录音 */
}

static void level_tick(pn_core_t *c, void *a)
{
    rec_t *s = a; const pn_port_t *p = pn_port(c);
    pn_p_rec_level_t v = { .ms = pn_rec_ms(c), .db = p->audio->mic_level(p->ctx) };
    PN_COPY(v.id, s->cur->r.id);
    pn_push(c, pn_p_rec_level_enc(&v), PN_P_REC_LEVEL_FLAGS, NULL, NULL);
}
static void level_eval(rec_t *s)
{
    const bool on = s->watch && s->cur && !s->paused && pn_linked(s->c);
    if (on && !s->t_level.on) pn_timer_every(s->c, &s->t_level, LEVEL_MS, level_tick, s);
    else if (!on) pn_timer_stop(s->c, &s->t_level);
}

/* ==================== 别的模块叫的 ==================== */

bool pn_rec_on(pn_core_t *c) { return rec_of(c)->cur != NULL; }

/* 停了但文件还没收好时，说的是正在收尾的那一场：reclib 靠它知道哪个目录现在不能动 */
const char *pn_rec_id(pn_core_t *c)
{
    const rec_t *s = rec_of(c);
    return s->cur ? s->cur->r.id : rec_save_id(s);
}

uint32_t pn_rec_ms(pn_core_t *c)
{
    rec_t *s = rec_of(c);
    if (!s->cur) return 0;
    uint32_t ms = REC_MS(s->cur->pkts);
    if (s->mic) ms += (uint32_t)PN_CLAMP(pn_now(c) - s->pump_at, 0, REC_PUMP_MS + 100);          /* 上次取包以后又过了多久 */
    return s->shown_ms = PN_MAX(s->shown_ms, ms);
}

int pn_rec_start(pn_core_t *c, const char *title, const char *event_id, uint8_t via) { return rec_start(rec_of(c), title, event_id, via, NULL); }

int pn_rec_stop(pn_core_t *c, uint8_t why)
{
    rec_t *s = rec_of(c);
    if (!s->cur) return PN_E_NOTFOUND;
    stop(s, why, why == PNE_REC_END_USER ? BY_HAND : why == PNE_REC_END_POWER_OFF || why == PNE_REC_END_UNBIND ? BY_OFF : BY_SELF);
    return PN_OK;
}

int pn_rec_mark(pn_core_t *c)
{
    rec_t *s = rec_of(c);
    if (!s->cur) return PN_E_NOTFOUND;
    if (!take_in(s)) return PN_E_NOMEM;                /* 下一次取包会停下来并说明 */
    rec_take_t *t = s->cur;
    if (t->marks + t->notes < REC_MARKS_MAX && !rec_marked(t, REC_MS(t->pkts), false)) note(s, t, PNE_MARK_KIND_MARK, REC_MS(t->pkts), 0, NULL);
    pn_fx(c, PN_HAP_TICK);
    return PN_OK;
}

int pn_rec_note(pn_core_t *c, uint32_t at_ms, uint32_t dur_ms, const char *text)
{
    rec_t *s = rec_of(c); rec_take_t *t = s->cur ? s->cur : s->last;
    if (!t || t->hurt) return PN_E_NOTFOUND;
    at_ms = PN_MIN(at_ms, REC_MS(t->pkts));
    if (t->marks + t->notes >= REC_MARKS_MAX && !rec_marked(t, at_ms, true)) return PN_E_NOSPACE;
    note(s, t, PNE_MARK_KIND_NOTE, at_ms, dur_ms, text);
    if (t->ph == TK_DONE) { t->ph = TK_CLOSING; t->told = false; t->stop_at = pn_now(c); }       /* 已经收好了的，再收一次尾 */
    if (t->ph != TK_LIVE) rec_save_step(s);
    return PN_OK;
}

/* 停了，而且 fsman 现在拆盘不会弄丢东西。一直写不进去的也算：多半要重挂才能好，内存里的等挂好了再写 */
bool pn_rec_idle(pn_core_t *c)
{
    const rec_t *s = rec_of(c);
    if (s->cur || s->job) return false;
    for (const rec_take_t *t = s->takes; t; t = t->next) if (rec_save_left(t) && t->fails < REC_FAULT_AT) return false;
    return true;
}

void pn_rec_flush(pn_core_t *c)
{
    rec_t *s = rec_of(c);
    if (!s->cur || s->paused) return;
    s->flush_until = pn_now(c) + REC_FLUSH_MS;
    pump(c, s);
}

void rec_info_card(rec_t *s, const char *rec_id, const char *pill, const char *title, const char *body)
{
    pn_m_card_t *k = &s->u.card; const int64_t now = pn_epoch(s->c) / 1000; const uint32_t h = pn_crc32(0, rec_id, strlen(rec_id));
    memset(k, 0, sizeof *k);
    PN_FMT(k->id, "ck-%08x%08x", (unsigned)h, (unsigned)pn_crc32(h, title, strlen(title)));      /* 同一件事说两遍还是同一张卡 */
    k->kind = PNE_CARD_KIND_INFO; k->pri = 2; k->rev = 1;
    k->show_at = now; k->expire_at = now ? now + CARD_KEEP_S : 0;
    PN_COPY(k->pill, pill); PN_COPY(k->title, title); PN_COPY(k->body, body);
    PN_COPY(k->yes, "看看"); PN_COPY(k->no, "知道了"); PN_COPY(k->ref, rec_id);
    k->has = PN_M_CARD_HAS_BODY | PN_M_CARD_HAS_NO | PN_M_CARD_HAS_REF;
    pn_card_put(s->c, k);
}

void rec_span(char out[PN_S_SHORT], uint32_t ms)
{
    if (ms < 60000) pn_fmt(out, PN_S_SHORT, "%u 秒", (unsigned)(ms / 1000)); else pn_fmt_span(out, PN_S_SHORT, ms / 60000);
}

void rec_hurt_card(rec_t *s, const char *rec_id, uint32_t kept_ms)
{
    char how[PN_S_SHORT], body[PN_S_BODY];
    rec_span(how, kept_ms);
    if (kept_ms) PN_FMT(body, "录音盘写不进去，保住了 %s。去「存储」里检查一下。", how); else PN_COPY(body, "录音盘写不进去。去「存储」里检查一下。");
    rec_info_card(s, rec_id, "刚才的录音没存全", "刚才的录音没存全", body);
}

/* ==================== 手机发来的 ==================== */

static int op_ctl(pn_core_t *c, void *st, pn_rpc_t *r)
{
    rec_t *s = st; pn_r_rec_ctl_t a = { 0 }; char title[PN_S_TITLE] = "", event[PN_S_ID] = ""; int e;
    PN_DEC(r, rec_ctl, &s->u.ctl);
    if (!pn_enum_known(PN_EN_REC_DO, pn_js(r->req, "do", NULL))) { r->field = "do"; return PN_E_ARG; }        /* 协议说不认识的枚举按第一个算，这里的第一个是「开始录」：以后加的新动作不能变成偷偷开录 */
    const uint8_t what = s->u.ctl.do_;
    if (s->u.ctl.has & PN_Q_REC_CTL_HAS_TITLE) PN_COPY(title, s->u.ctl.title);
    if (s->u.ctl.has & PN_Q_REC_CTL_HAS_EVENT_ID) PN_COPY(event, s->u.ctl.event_id);
    if (event[0] && !pn_id_ok(event)) { r->field = "event_id"; return PN_E_ARG; }
    if (what == PNE_REC_DO_START) {
        if ((e = rec_start(s, title, event, PNE_VIA_AUTO, &r->err))) return e;
        a.state = PNE_REC_STATE_RECORDING;
    } else if (!s->cur) return PN_E_NOTFOUND;
    if (s->cur) PN_COPY(a.id, s->cur->r.id);
    switch (what) {
    case PNE_REC_DO_START: break;
    case PNE_REC_DO_MARK:
        if ((e = pn_rec_mark(c))) return e;
        a.state = PNE_REC_STATE_RECORDING;
        break;
    case PNE_REC_DO_STOP: a.state = stop(s, PNE_REC_END_USER, BY_PHONE) ? PNE_REC_STATE_SAVED : PNE_REC_STATE_DELETED; break;
    case PNE_REC_DO_CANCEL: {                          /* 不要了：和太短一样处理 */
        rec_take_t *t = s->cur;
        mic_off(s); pn_ring_clear(&s->ring);
        if (t->open) { t->open = false; pn_del(c, t->body); t->body = NULL; }
        t->pkts = 0;
        stop(s, PNE_REC_END_USER, BY_PHONE);
        a.state = PNE_REC_STATE_DELETED;
        break;
    }
    default: r->field = "do"; return PN_E_ARG;
    }
    a.has = PN_R_REC_CTL_HAS_ID | PN_R_REC_CTL_HAS_STATE;
    r->rsp = pn_r_rec_ctl_enc(&a);
    return PN_OK;
}

static int op_caption(pn_core_t *c, void *st, pn_rpc_t *r)
{
    rec_t *s = st; const pn_q_caption_put_t *q = &s->u.cap;
    PN_DEC(r, caption_put, &s->u.cap);
    if (!s->cur || strcmp(q->id, s->cur->r.id)) return PN_E_NOTFOUND;
    if (!q->text[0] && q->final) {                     /* 手机没有边说边出字的服务：这一场不再开 */
        s->cur->cap_off = true;
        cap_end(s, true);
        return PN_OK;
    }
    if (!s->cap.h) return PN_OK;                       /* 刚关掉，手机上的还在路上 */
    PN_COPY(s->cap.text, q->text);
    s->cap.at = pn_now(c);
    pn_touch_page(c, PN_PG_REC);
    return PN_OK;
}

static int op_watch(pn_core_t *c, void *st, pn_rpc_t *r)
{
    (void)c;
    rec_t *s = st; pn_q_rec_watch_t q;
    PN_DEC(r, rec_watch, &q);
    s->watch = q.on;
    level_eval(s);
    return PN_OK;
}

/* ==================== 模块 ==================== */

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    rec_t *s = st;
    (void)c;
    switch (ev->type) {
    case PN_EV_BOOT: rec_fix_boot(s, ev->u.boot.why); break;
    case PN_EV_KEY:                                    /* keys 先收到：松手要开录的话，这时已经开了 */
        if (ev->u.key.key == PN_KEY_LEFT && ev->u.key.down) arm(s);
        else if (s->armed && ev->u.key.down) disarm(s);                        /* 又按了别的键，不是要录音 */
        else if (s->armed && ev->u.key.key == PN_KEY_LEFT) pn_timer_start(c, &s->t_arm, REC_ARM_UP_MS, arm_over, s);
        break;
    case PN_EV_THERMAL: if (ev->u.n == 1) rec_halt(s, PNE_REC_END_THERMAL); break;
    default: break;
    }
}

/* 录着的时候才对上时间：倒推出几点开始的。编号和目录不变 */
static void clock_in(rec_t *s)
{
    pn_core_t *c = s->c; rec_take_t *t = s->cur; const int64_t e = pn_epoch(c);
    if (!t || t->r.start || !e) return;
    const bool plain = !strcmp(t->r.title, "录音");
    t->r.start = (e - (pn_now(c) - t->born)) / 1000; t->r.clock = true;
    if (plain) no_event_title(s, t);
    t->meta = true;
    if (t->known) lib_put(s, t, PNE_REC_STATE_RECORDING);
    rec_save_step(s);
    pn_touch_page(c, PN_PG_REC);
}

static void wipe(rec_t *s)
{
    pn_core_t *c = s->c;
    pn_timer_t *T[] = { &s->t_pump, &s->t_arm, &s->t_undo, &s->t_late, &s->t_retry, &s->t_level, &s->t_ui };
    s->gen++;
    mic_off(s);
    pn_ring_clear(&s->ring);
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) pn_timer_stop(c, T[i]);
    if (s->cur) { pn_led(c, "rec", PN_LED_REC, PN_LED_OFF); pn_no_sleep(c, "rec", false); }
    cap_end(s, true);
    rec_save_wipe(s);
    rec_fix_wipe(s);
    if (s->settling) { s->settling = false; pn_settling(c, "rec", false); }
    s->armed = s->paused = s->called = s->watch = s->can_undo = false;
    s->cur = s->last = NULL;
    memset(&s->min, 0, sizeof s->min); memset(&s->u, 0, sizeof s->u); memset(s->pkt, 0, sizeof s->pkt);
    memset(s->wave, 0, sizeof s->wave); memset(s->ring_mem, 0, REC_RING_BYTES);
    s->meet_why[0] = 0; s->shown_ms = 0;
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    rec_t *s = st; const int batt = pn_batt(c);
    switch (b->id) {
    case PN_BUS_SESSION:
        if (!b->n) s->watch = false;
        cap_eval(s); level_eval(s);
        break;
    case PN_BUS_SETTINGS: cap_eval(s); break;
    case PN_BUS_BATT:
        if (s->cur && batt >= 0 && batt <= REC_BATT_STOP && !pn_ext_power(c)) rec_halt(s, PNE_REC_END_LOW_BATT);
        else cap_eval(s);
        break;
    case PN_BUS_CALL:                                  /* 来电不接不断，录音不停，时间线上记一笔 */
        if (!b->n) { s->called = false; unhold(s); }
        else if (s->cur && !s->called) { s->called = true; take_in(s); note(s, s->cur, PNE_MARK_KIND_CALL, REC_MS(s->cur->pkts), 0, NULL); }
        break;
    case PN_BUS_CALL_TALK: if (b->n) hold(s); else unhold(s); break;
    case PN_BUS_FS: case PN_BUS_CAP:                   /* 盘可能刚好：没写完的、没救完的接着来 */
        for (rec_take_t *t = s->takes; t; t = t->next) t->retry_at = 0;
        rec_save_step(s); rec_fix_disk(s, true);
        break;
    case PN_BUS_TICK_MIN: rec_fix_disk(s, false); break;
    case PN_BUS_TIME_SET: clock_in(s); break;
    case PN_BUS_WIPE: wipe(s); return;
    case PN_BUS_POWER_OFF:
        s->off = true;
        disarm(s);
        if (s->cur) stop(s, b->n == PN_OFF_LOWBATT ? PNE_REC_END_LOW_BATT : b->n == PN_OFF_THERMAL ? PNE_REC_END_THERMAL : PNE_REC_END_POWER_OFF, BY_OFF);
        if (s->can_undo) undo_over(c, s);
        if (!s->settling && !rec_save_all(s)) { s->settling = true; pn_settling(c, "rec", true); }
        break;
    default: break;
    }
    rec_ui_bus(s, b);
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in) { (void)c; return rec_ui_intent(st, in); }
static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms) { (void)c; (void)ms; return rec_ui_key(st, g); }
static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov) { (void)c; (void)ov; rec_ui_fill(st, m, page); }

static int init(pn_core_t *c, void *st)
{
    rec_t *s = st;
    s->c = c;
    if (!(s->ring_mem = pn_new(c, REC_RING_BYTES))) return PN_E_NOMEM;
    pn_ring_init(&s->ring, s->ring_mem, REC_RING_BYTES);
    pn_rpc_on(c, PN_OP_REC_CTL, op_ctl, s);
    pn_rpc_on(c, PN_OP_CAPTION_PUT, op_caption, s);
    pn_rpc_on(c, PN_OP_REC_WATCH, op_watch, s);
    return PN_OK;
}

const pn_module_t pn_mod_rec = {
    .name = "rec", .state_size = sizeof(rec_t),
    .pages = 1ULL << PN_PG_MEET | 1ULL << PN_PG_REC | 1ULL << PN_PG_MINUTES,
    .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = fill,
};
