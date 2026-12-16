/*
 * pn_rec_ui.c —— 听记的三页：MEET 入口、REC 录音中、MINUTES 刚录完。
 * 文字、按钮、能不能按都在这里定，界面只管画。
 */
#include "pn_rec_i.h"
#include <string.h>

#define TICK_MS     100                                /* 波形一格、撤销的进度线都按这个走（调研 03 §4.4） */
#define WAVE_LO     (-60)                              /* 波形的上下限，dBFS：安静的屋子到凑近说话。待样机定 */
#define WAVE_HI     (-12)
#define WINDOW_MS   60000                              /* 时间线至少这么长，录长了留四分之一空白（调研 01 §1.4.10） */
#define DOTS        ((int)PN_ARRAY_LEN(((pn_rec_vm_t *)0)->dots))
#define LINE_MS     450                                /* 三句话每隔这么久出一句（调研 01 §1.4.11） */
#define WAIT_MS     8000                               /* 等这么久还没好，就让人先去忙（docs/03 G08） */
#define LOW_MIN     120                                /* 还能录不到 2 小时变橙（docs/03 G02） */

/* ==================== 共用的 ==================== */

static bool lit(rec_t *s) { return pn_screen(s->c) >= PN_SCR_DIM; }
static const pn_sum_t *sum_of(rec_t *s) { return s->min.id[0] ? pn_lib_sum(s->c, s->min.id) : NULL; }
static bool undoing(const rec_t *s) { return s->can_undo && s->last && !strcmp(s->last->r.id, s->min.id); }

/* 三句话现在出到第几句 */
static int shown(rec_t *s, const pn_sum_t *m)
{
    if (!m || !s->min.line_at) return 0;
    const int64_t n = 1 + (pn_now(s->c) - s->min.line_at) / LINE_MS;
    return (int)PN_MIN(n, (int64_t)m->n_lines);
}

static void tick(pn_core_t *c, void *a)
{
    rec_t *s = a;
    if (pn_page(c) == PN_PG_REC) {
        const pn_port_t *p = pn_port(c); const int db = p->audio->mic_level(p->ctx);
        memmove(&s->wave[0], &s->wave[1], PN_WAVE_N - 1);
        s->wave[PN_WAVE_N - 1] = (uint8_t)PN_CLAMP((db - WAVE_LO) * 100 / (WAVE_HI - WAVE_LO), 0, 100);
        pn_touch_page(c, PN_PG_REC);
        return;
    }
    pn_touch_page(c, PN_PG_MINUTES);
    rec_ui_state(s);
}

/* 只有人看着、又真的在动的时候才每 100 毫秒刷一次 */
void rec_ui_state(rec_t *s)
{
    pn_core_t *c = s->c; const pn_page_t pg = pn_page(c); bool on = false;
    if (lit(s) && pg == PN_PG_REC) {
        on = s->cur && !s->paused;
        if (!s->cur && !s->off) { pn_replace(c, PN_PG_MEET, NULL); return; }   /* 没在录，这一页没有东西可看。要关机时画面归 power */
    } else if (lit(s) && pg == PN_PG_MINUTES) {
        const pn_sum_t *m = sum_of(s);
        if (m && m->n_lines && !s->min.line_at) s->min.line_at = pn_now(c);
        on = undoing(s) || shown(s, m) < (m ? m->n_lines : 0) || (s->min.id[0] && !m && pn_now(c) - s->min.since <= WAIT_MS);
    }
    if (on && !s->t_ui.on) pn_timer_every(c, &s->t_ui, TICK_MS, tick, s);
    else if (!on) pn_timer_stop(c, &s->t_ui);
    pn_touch_page(c, PN_PG_REC); pn_touch_page(c, PN_PG_MEET); pn_touch_page(c, PN_PG_MINUTES);
}

static void minutes_reset(rec_t *s, const char *id, const char *why)
{
    memset(&s->min, 0, sizeof s->min);
    PN_COPY(s->min.id, id); PN_COPY(s->min.why, why);
    s->min.since = pn_now(s->c);
}

void rec_ui_minutes(rec_t *s, const char *id, const char *why, bool wake)
{
    pn_core_t *c = s->c; const pn_page_t pg = pn_page(c);
    if (!pn_can_popup(c) && pg != PN_PG_REC) return;
    minutes_reset(s, id, why);
    if (wake && !lit(s)) pn_wake(c, "rec");            /* 黑着屏结束录音也点亮，让人看到存好了（调研 01 §2.3） */
    if (pg == PN_PG_REC || pg == PN_PG_MINUTES) pn_replace(c, PN_PG_MINUTES, id); else pn_go(c, PN_PG_MINUTES, id);
}

void rec_ui_blocked(rec_t *s, const char *why)
{
    pn_core_t *c = s->c;
    if (!pn_can_popup(c) || pn_page(c) == PN_PG_PAIR) return;
    if (!lit(s)) pn_wake(c, "rec");
    PN_COPY(s->meet_why, why);
    if (pn_page(c) == PN_PG_REC) pn_replace(c, PN_PG_MEET, NULL);
    else if (pn_page(c) != PN_PG_MEET) pn_go(c, PN_PG_MEET, NULL);
    pn_touch_page(c, PN_PG_MEET);
}

/* 开录以后去录音页。黑着屏开的不点亮，等屏亮了再去 */
void rec_ui_live(rec_t *s)
{
    pn_core_t *c = s->c; const pn_page_t pg = pn_page(c);
    s->owe_page = !lit(s);
    if (s->owe_page || pg == PN_PG_REC || !pn_can_popup(c)) return;
    if (pg == PN_PG_MINUTES) pn_replace(c, PN_PG_REC, NULL); else pn_go(c, PN_PG_REC, NULL);
}

void rec_ui_bus(rec_t *s, const pn_bus_t *b)
{
    pn_core_t *c = s->c;
    switch (b->id) {
    case PN_BUS_PAGE:
        if (pn_page(c) == PN_PG_MINUTES && strcmp(pn_page_arg(c), s->min.id)) minutes_reset(s, pn_page_arg(c), "");      /* 通知到的时候可能又换了页，一律看现在 */
        if (pn_page(c) != PN_PG_MEET) s->meet_why[0] = 0;
        rec_ui_state(s);
        break;
    case PN_BUS_SCREEN:
        if (s->owe_page && lit(s)) { s->owe_page = false; if (s->cur) rec_ui_live(s); }
        rec_ui_state(s);
        break;
    case PN_BUS_REC_CHANGED: if (b->s[0] && strcmp(b->s, s->min.id) && pn_page(c) == PN_PG_MINUTES) break;      /* 别的录音有变化 */
        rec_ui_state(s);
        break;
    case PN_BUS_REC: case PN_BUS_SESSION: case PN_BUS_SETTINGS: case PN_BUS_FS: case PN_BUS_BATT: case PN_BUS_CALL: case PN_BUS_CALL_TALK: case PN_BUS_BOUND: case PN_BUS_DAY: case PN_BUS_TIME_SET:
        if (pn_page(c) == PN_PG_MEET || pn_page(c) == PN_PG_REC || pn_page(c) == PN_PG_MINUTES) rec_ui_state(s);
        break;
    default: break;
    }
}

/* ==================== 按键和点屏 ==================== */

static int todos_left(const pn_sum_t *m) { int n = 0; for (int i = 0; m && i < m->n_todos; i++) n += !m->todos[i].added; return n; }

static void minutes_primary(rec_t *s)
{
    pn_core_t *c = s->c; const pn_sum_t *m = sum_of(s);
    if (!m) { pn_home(c, PN_SHEET_MID); return; }      /* 还没整理好，页上只有「完成」 */
    if (shown(s, m) < m->n_lines) { s->min.line_at = 1; pn_touch_page(c, PN_PG_MINUTES); return; }       /* 字还在一句句出来：先都显示出来 */
    if (!todos_left(m)) { pn_go(c, PN_PG_TEXT, s->min.id); return; }
    if (pn_lib_todos_add(c, s->min.id) < 0) { pn_fx(c, PN_HAP_EDGE); return; }
    pn_fx(c, PN_HAP_DONE);
    pn_replace(c, PN_PG_AGENDA, NULL);
}

static void meet_primary(rec_t *s, uint8_t via) { if (s->cur) pn_go(s->c, PN_PG_REC, NULL); else rec_start(s, NULL, NULL, via, NULL); }

bool rec_ui_key(rec_t *s, pn_gesture_t g)
{
    if (g != PN_G_LEFT) return false;                  /* 右键照常返回上一页，长按归 keys */
    switch (pn_page(s->c)) {
    case PN_PG_MEET: meet_primary(s, PNE_VIA_KEY); return true;
    case PN_PG_REC: pn_rec_mark(s->c); return true;
    case PN_PG_MINUTES: minutes_primary(s); return true;
    default: return false;
    }
}

bool rec_ui_intent(rec_t *s, const pn_intent_t *in)
{
    pn_core_t *c = s->c; const bool here = pn_page(c) == PN_PG_MINUTES && !pn_ov(c);
    switch (in->type) {
    case PN_IN_REC_START: meet_primary(s, PNE_VIA_TOUCH); return true;
    case PN_IN_REC_STOP: if (s->cur) pn_rec_stop(c, PNE_REC_END_USER); return true;
    case PN_IN_REC_MARK: if (s->cur) pn_rec_mark(c); return true;
    case PN_IN_REC_RESUME: rec_resume(s); return true;
    case PN_IN_UNDO: if (!here || !undoing(s)) return false; rec_resume(s); return true;
    case PN_IN_REC_TODOS: if (!here) return false; minutes_primary(s); return true;
    case PN_IN_SECONDARY: if (!here) return false; pn_home(c, PN_SHEET_MID); return true;
    case PN_IN_TOUCH:                                  /* 点一下不用等字一句句出来。别人也要听这一下，不吞掉 */
        if (here && s->min.line_at > 1) { s->min.line_at = 1; pn_touch_page(c, PN_PG_MINUTES); }
        return false;
    default: return false;
    }
}

/* ==================== 三页的内容 ==================== */

static void fill_last(rec_t *s, pn_meet_vm_t *v)
{
    pn_core_t *c = s->c; const pn_m_rec_t *r = pn_lib_last(c, PNE_REC_KIND_MEETING); char when[PN_S_NAME] = "", span[PN_S_SHORT];
    v->has_last = r && r->state != PNE_REC_STATE_RECORDING;
    if (!v->has_last) return;
    pn_row_vm_t *w = &v->last;
    memset(w, 0, sizeof *w);
    PN_COPY(w->id, r->id); PN_COPY(w->title, r->title); PN_COPY(w->badge, "纪");
    w->kind = PN_ROW_NAV; w->tone = PN_TONE_T3; w->arg = -PN_IN_REC_OPEN;
    if (r->start) pn_fmt_when(when, sizeof when, r->start * 1000, pn_epoch(c), pn_tz(c));
    rec_span(span, r->dur_ms);
    PN_FMT(w->sub, "%s%s%s", when, when[0] ? " · " : "", span);
}

static void fill_meet(rec_t *s, pn_meet_vm_t *v)
{
    pn_core_t *c = s->c; const pn_m_fs_info_t *f = pn_fs(c); char t[PN_S_SHORT]; const char *w;
    const bool dead = f->st == PNE_FS_STATE_NONE || f->st == PNE_FS_STATE_FAULT;
    pn_fmt_span(t, sizeof t, f->free_min);
    if (dead) PN_COPY(v->left, "录音盘不可用"); else PN_FMT(v->left, "还能录约 %s", t);
    v->low = !dead && f->free_min < LOW_MIN;
    v->blocked = false; v->why[0] = 0;
    if (!s->cur) { v->blocked = rec_check(s, &w, v->why) != 0; if (!v->blocked && s->meet_why[0]) PN_COPY(v->why, s->meet_why); }
    PN_COPY(v->btn, s->cur ? "回到录音" : "开始录音");
    fill_last(s, v);
}

static void rec_warn(rec_t *s, char *d, size_t cap)
{
    pn_core_t *c = s->c; const rec_take_t *t = s->cur;
    const uint32_t min = s->free_ok ? (s->free_kb > REC_KEEP_KB ? (s->free_kb - REC_KEEP_KB) / REC_KB_PER_MIN : 0) : pn_fs(c)->free_min;
    if (s->paused) pn_copy(d, "正在通话，先停着，挂了接着录", cap);
    else if (t->paged - t->saved >= REC_SLOW_PKTS) pn_copy(d, "录音盘有点慢，先攒着", cap);
    else if (min <= REC_WARN_MIN) pn_fmt(d, cap, "还能录 %u 分钟", (unsigned)min);
    else if (s->cap.low) pn_fmt(d, cap, "电量 %d%%，字幕先关了", pn_batt(c));
    else d[0] = 0;
}

static void fill_rec(rec_t *s, pn_rec_vm_t *v)
{
    const rec_take_t *t = s->cur;
    if (!t) return;
    const uint32_t ms = pn_rec_ms(s->c), win = PN_MAX((uint32_t)WINDOW_MS, ms + ms / 4);
    PN_COPY(v->title, t->r.title);
    pn_fmt_clock(v->clock, sizeof v->clock, ms);
    if (s->paused) memset(v->wave, 0, sizeof v->wave); else memcpy(v->wave, s->wave, sizeof v->wave);
    v->n_marks = t->marks; v->n_notes = t->notes;
    v->now_permille = (uint16_t)((uint64_t)ms * 1000 / win);
    v->n_dots = 0;
    for (int i = PN_MAX(0, t->n_dots - DOTS); i < t->n_dots; i++) {            /* 画不下就只画最近的 */
        v->dots[v->n_dots].permille = (uint16_t)((uint64_t)t->dot[i].ms * 1000 / win);
        v->dots[v->n_dots++].note = t->dot[i].note;
    }
    PN_FMT(v->count, "%u 处重点 · %u 条备注", (unsigned)t->marks, (unsigned)t->notes);
    if (s->cap.text[0]) PN_COPY(v->caption, s->cap.text);
    else PN_COPY(v->caption, pn_linked(s->c) ? "" : "离线录音中，连上后转写");
    rec_warn(s, v->warn, sizeof v->warn);
}

/* 纪要还没来时说什么：先说要用户做的，再说等着就行的 */
static void wait_text(rec_t *s, const pn_m_rec_t *r, bool stuck, pn_minutes_vm_t *v)
{
    pn_core_t *c = s->c; const bool failed = r->state == PNE_REC_STATE_FAILED;
    v->busy = !failed;
    if (s->min.why[0]) { PN_COPY(v->busy_text, s->min.why); v->busy = false; }
    else if (stuck) PN_COPY(v->busy_text, "录音盘写不进去，还在试着存");
    else if ((r->has & PN_M_REC_HAS_ERR) && !strcmp(r->err, "notConfigured")) { PN_COPY(v->busy_text, "填好语音服务后能整理，原声已存好"); v->busy = false; }
    else if (failed) PN_COPY(v->busy_text, "没整理成，原声在");
    else if (!pn_set(c)->cloud_ok) { PN_COPY(v->busy_text, "等你在手机上同意把录音发去转写"); v->busy = false; }
    else if (!pn_linked(c)) { PN_COPY(v->busy_text, "连上手机后继续"); v->busy = false; }
    else if (pn_now(c) - s->min.since > WAIT_MS) PN_COPY(v->busy_text, "整理好了会告诉你，先去忙");
    else PN_COPY(v->busy_text, "正在整理…");
}

static void fill_minutes(rec_t *s, pn_minutes_vm_t *v)
{
    pn_core_t *c = s->c; const uint32_t rev = v->rev; const pn_m_rec_t *r = NULL; char clk[12]; const pn_sum_t *m = sum_of(s);
    memset(v, 0, sizeof *v);
    v->rev = rev;
    PN_COPY(v->done.label, "完成"); v->done.on = true;
    bool stuck = false;
    for (const rec_take_t *t = s->takes; t && s->min.id[0]; t = t->next) {
        if (strcmp(t->r.id, s->min.id) || t->told) continue;
        rec_take_rec(t, PNE_REC_STATE_SAVED, &s->u.rec); r = &s->u.rec;        /* 刚停，reclib 那边还没更新 */
        stuck = t->fails >= REC_FAULT_AT;
    }
    if (!r && s->min.id[0]) r = pn_lib_find(c, s->min.id);
    if (!r) { PN_COPY(v->kicker, "听记"); PN_COPY(v->title, s->min.why[0] ? s->min.why : "这条记录不在了"); return; }     /* 太短没存、已经删了 */
    PN_COPY(v->id, r->id);
    pn_fmt_clock(clk, sizeof clk, r->dur_ms);
    if (r->marks) PN_FMT(v->kicker, "纪要 · %s · ★ %u", clk, (unsigned)r->marks); else PN_FMT(v->kicker, "纪要 · %s", clk);
    if (undoing(s)) v->undo_permille = (uint16_t)PN_CLAMP((REC_UNDO_MS - (pn_now(c) - s->last->stop_at)) * 1000 / REC_UNDO_MS, 1, 1000);
    if (!m) { PN_COPY(v->title, r->title); wait_text(s, r, stuck, v); return; }
    PN_FMT(v->title, "%s · 三句话", r->title);
    for (int n = shown(s, m); v->n_lines < n; v->n_lines++) PN_COPY(v->lines[v->n_lines], m->lines[v->n_lines]);
    if (m->n_utt) PN_FMT(v->full, "看全文 · %u 句", (unsigned)m->n_utt); else if (m->pages) PN_COPY(v->full, "看全文");
    const int left = todos_left(m);
    if (left) PN_FMT(v->todos.label, "转成待办 · %d", left); else PN_COPY(v->todos.label, "看全文");
    v->todos.on = left || m->pages || m->n_utt;
}

void rec_ui_fill(rec_t *s, pn_model_t *m, pn_page_t pg)
{
    if (pg == PN_PG_MEET) fill_meet(s, &m->meet);
    else if (pg == PN_PG_REC) fill_rec(s, &m->rec);
    else if (pg == PN_PG_MINUTES) fill_minutes(s, &m->minutes);
}
