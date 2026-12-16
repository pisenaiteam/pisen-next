/*
 * pn_reclib_page.c —— 记录列表、一条记录、听记全文三页。
 *
 * 文字照 docs/03 H 区和 G 区：没连手机也能看记录和三句话，没下载过的全文要说明白去哪看，
 * 不能出声的时候说清楚为什么。
 */
#define PN_TAG "reclib"
#include "pn_reclib_i.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#define POS_MS 500                                     /* 放着的时候多久刷一次进度 */

static const struct { const char *name, *badge; uint8_t icon; } KIND[] = {
    [PNE_REC_KIND_MEETING] = { "纪要", "纪", PN_IC_DOC }, [PNE_REC_KIND_MEMO] = { "闪记", "记", PN_IC_MIC },
    [PNE_REC_KIND_CHAT] = { "对话", "聊", PN_IC_MSG },    [PNE_REC_KIND_CALL] = { "通话", "通", PN_IC_PHONE },
};
static const char *const EMPTY[] = { [PNE_REC_KIND_MEETING] = "还没有纪要 · 按住左键就能录一段", [PNE_REC_KIND_MEMO] = "还没有闪记 · 按住 AI 键说一句就能记", [PNE_REC_KIND_CHAT] = "还没有对话", [PNE_REC_KIND_CALL] = "还没有通话" };

static void touch_all(pn_core_t *c) { pn_touch_page(c, PN_PG_RECORDS); pn_touch_page(c, PN_PG_RECORD); pn_touch_page(c, PN_PG_TEXT); }
static lib_rec_t *cur(reclib_t *l) { pn_page_t p = pn_page(l->c); lib_rec_t *e = p == PN_PG_RECORD || p == PN_PG_TEXT ? lib_find_e(l, pn_page_arg(l->c)) : NULL; return e && !e->del ? e : NULL; }

/* ---------- 短提示 ---------- */

static void msg_fire(pn_core_t *c, void *a) { reclib_t *l = a; l->msg[0] = 0; touch_all(c); }
void lib_note(pn_core_t *c, const char *t)
{
    reclib_t *l = lib(c);
    PN_COPY(l->msg, t);
    pn_timer_start(c, &l->t_msg, LIB_MSG_MS, msg_fire, l);
    touch_all(c);
}

/* ---------- 一条记录怎么说 ---------- */

/* 通话没存名字时标题可能就是号码：屏上只露后四位（docs/03 H04） */
static bool is_number(const char *s, char tail[5])
{
    int n = 0; char d[4] = { 0 };
    for (; *s; s++) { if (isdigit((unsigned char)*s)) { memmove(d, d + 1, 3); d[3] = *s; n++; } else if (!strchr("+-() ", *s)) return false; }
    memcpy(tail, d, 4); tail[4] = 0;
    return n >= 5;
}
const char *lib_title(pn_core_t *c, const lib_rec_t *e, char *buf, size_t cap)
{
    char tail[5]; (void)c;
    if (e->r.kind == PNE_REC_KIND_CALL && is_number(e->r.title, tail)) pn_fmt(buf, cap, "尾号 %s", tail);
    else if (e->r.title[0]) pn_copy(buf, e->r.title, cap);
    else if (e->r.kind == PNE_REC_KIND_MEETING) pn_copy(buf, "一段录音", cap);
    else if (e->r.kind == PNE_REC_KIND_CALL) pn_copy(buf, "一通电话", cap);
    else pn_copy(buf, e->body[0] ? e->body : e->r.line[0] ? e->r.line : "没有内容", cap);
    return buf;
}

/* 没整理成是因为手机上的服务没填、登录过期、没权限、额度用完（docs/05 的 svc 表里算「没配置」的四个，手机给的就是这几个名字）：
 * 再整理多少次都一样，要先去手机上弄好。别的原因返回 NULL */
static const char *setup_text(const lib_rec_t *e)
{
    static const struct { const char *err, *t; } T[] = { { "notConfigured", "填好语音服务后能整理" }, { "auth", "手机上的服务要重新登录" }, { "denied", "手机上的服务没开通" }, { "quota", "手机上的服务额度用完了" } };
    for (size_t i = 0; e->r.state == PNE_REC_STATE_FAILED && i < PN_ARRAY_LEN(T); i++) if (!strcmp(e->r.err, T[i].err)) return T[i].t;
    return NULL;
}
static bool sound(const lib_rec_t *e) { return lib_has_audio(e) || e->r.audio == PNE_AUDIO_WHERE_PHONE; }

/* 处理到哪了。返回空串 = 都好了。*busy = 正在动 */
static void state_text(reclib_t *l, const lib_rec_t *e, char *out, size_t cap, uint8_t *tone, bool *busy)
{
    bool on = pn_linked(l->c);
    out[0] = 0; *tone = PN_TONE_T2; *busy = false;
    if (e->r.kind != PNE_REC_KIND_MEETING) return;
    switch (e->r.state) {
    case PNE_REC_STATE_RECORDING: pn_copy(out, "录音中", cap); *tone = PN_TONE_ACCENT; break;
    case PNE_REC_STATE_SAVED: {                        /* 没同意上云时手机只说「存好了」，为什么不往下走由这里说 */
        bool there = lib_phone_has(e);
        pn_copy(out, !on ? "连上手机后继续" : !there && !pn_set(l->c)->rec_sync ? "只存在背夹里" : !pn_set(l->c)->cloud_ok ? "等你在手机上同意转写" : there ? "等手机整理" : "等手机来取", cap); break;
    }
    case PNE_REC_STATE_UPLOADING:
        if (!on) pn_copy(out, "连上手机后继续", cap); else if (e->pct) pn_fmt(out, cap, "正在传 %u%%", e->pct); else pn_copy(out, "正在传", cap);
        *busy = on; break;
    case PNE_REC_STATE_TRANSCRIBING: pn_copy(out, "正在转成文字", cap); *busy = true; break;
    case PNE_REC_STATE_SUMMARIZING: pn_copy(out, "正在整理…", cap); *busy = true; break;
    case PNE_REC_STATE_FAILED: pn_copy(out, setup_text(e) ? setup_text(e) : sound(e) ? "没整理成，原声在" : "没整理成", cap); *tone = PN_TONE_WARN; return;
    default: return;
    }
    if (*busy) *tone = PN_TONE_ACCENT;
}

static void when_text(pn_core_t *c, const lib_rec_t *e, char *out, size_t cap)
{
    int64_t now = pn_epoch(c);
    if (e->r.start < PN_EPOCH_MIN / 1000 || !now) pn_copy(out, e->r.start >= PN_EPOCH_MIN / 1000 ? "时间还没对上" : "没记下时间", cap);      /* 背夹没对过时：不编一个时间出来 */
    else pn_fmt_when(out, cap, e->r.start * 1000, now, pn_tz(c));
}

/* ==================== 列表 ==================== */

static void fill_records(reclib_t *l, pn_records_vm_t *v)
{
    pn_core_t *c = l->c; const lib_rec_t *e; int mask = l->filter < 0 ? 0xFF : 1 << l->filter, total = 0, k = 0, room = PN_ARRAY_LEN(v->rows); uint32_t rev = v->rev;
    memset(v, 0, sizeof *v); v->rev = rev; v->filter = l->filter;
    for (int i = 0; i < l->n; i++) total += mask >> l->e[l->ord[i]].r.kind & 1;
    if (l->from >= total) l->from = 0;                 /* 删剩没几条了 */
    if (l->from) {                                     /* 窗口往下滑过：给一条路回去 */
        pn_row_vm_t *r = &v->rows[v->n++];
        PN_COPY(r->id, "newer"); r->icon = PN_IC_CHEV_UP; r->kind = PN_ROW_VALUE; r->tone = PN_TONE_T2; PN_COPY(r->title, "看更近的");       /* VALUE：点得动、右边没有箭头 */
    }
    for (int at = 0; (at = lib_walk(c, at, false, mask, &e)) >= 0; k++) {
        if (k < l->from) continue;
        if (k >= l->from + l->rows || v->n >= room) break;
        pn_row_vm_t *r = &v->rows[v->n++]; char st[PN_S_NAME], when[PN_S_NAME]; bool busy;
        PN_COPY(r->id, e->r.id); r->kind = PN_ROW_NAV; r->icon = KIND[e->r.kind].icon; PN_COPY(r->badge, KIND[e->r.kind].badge);
        lib_title(c, e, r->title, sizeof r->title);
        state_text(l, e, st, sizeof st, &r->tone, &busy); when_text(c, e, when, sizeof when);
        if (busy) r->pct = e->pct;
        PN_FMT(r->sub, "%s · %s%s", st[0] ? st : KIND[e->r.kind].name, when, e->r.audio == PNE_AUDIO_WHERE_PHONE ? " · 声音在手机" : "");
    }
    v->total = (uint16_t)total; v->more = l->from + l->rows < total;
    if (!total) PN_COPY(v->empty, l->filter < 0 ? "还没有记录 · 按住左键就能录一段" : EMPTY[l->filter]);
}

/* ==================== 一条 ==================== */

typedef enum { B_NONE = 0, B_TEXT, B_RETRY, B_SETUP, B_TODOS, B_SEND, B_CALL } act_t;

/* 主钮、次钮各是什么。画面和按键都从这里问，不会画的是一样、按下去是另一样 */
static act_t button(reclib_t *l, const lib_rec_t *e, bool alt, pn_btn_vm_t *b)
{
    act_t a = B_NONE; lib_sum_t *s = lib_sum_e(l, e->r.id); int left = 0; pn_btn_vm_t tmp;
    if (!b) b = &tmp;
    memset(b, 0, sizeof *b);
    for (int i = 0; s && i < s->s.n_todos; i++) left += !((s->s.todos[i].has & PN_M_MTODO_HAS_ADDED) && s->s.todos[i].added);
    switch (e->r.kind) {
    case PNE_REC_KIND_MEETING:
        if (e->r.state == PNE_REC_STATE_RECORDING) break;
        if (!alt) a = e->r.state != PNE_REC_STATE_FAILED ? (e->pages ? B_TEXT : B_NONE) : setup_text(e) ? B_SETUP : sound(e) ? B_RETRY : B_NONE;       /* 原声没了就没法重新整理 */
        else a = s && s->s.n_todos ? B_TODOS : B_SEND;
        break;
    case PNE_REC_KIND_MEMO: a = alt ? B_SEND : B_TODOS; break;
    case PNE_REC_KIND_CHAT: a = alt ? B_NONE : B_SEND; break;
    default: a = alt ? B_TODOS : B_CALL; break;
    }
    if (a == B_NONE) return a;
    b->on = true;
    switch (a) {
    case B_TEXT: if (e->n_utt) PN_FMT(b->label, "看全文 · %u 句", e->n_utt); else PN_COPY(b->label, "看全文"); break;
    case B_RETRY: PN_COPY(b->label, "重新整理"); break;
    case B_SETUP: PN_COPY(b->label, "去手机上看看"); break;
    case B_SEND: PN_COPY(b->label, "发到手机"); break;
    case B_CALL: PN_COPY(b->label, "回拨"); break;
    default:
        if (lib_on_sd(e) || (s && s->s.n_todos)) { if (left) PN_FMT(b->label, "转成待办 · %d", left); else b->on = false; }
        else if (e->flags & LF_TODO) b->on = false; else PN_COPY(b->label, "转成待办");
        if (!b->on) { PN_COPY(b->label, "已转成待办"); return B_NONE; }
        break;
    }
    return a;
}

static bool can_play(const lib_rec_t *e) { return lib_on_sd(e) && lib_has_audio(e) && e->r.state != PNE_REC_STATE_RECORDING; }

static void fill_record(reclib_t *l, pn_record_vm_t *v)
{
    pn_core_t *c = l->c; const lib_rec_t *e = cur(l); uint32_t rev = v->rev; char when[PN_S_NAME], span[PN_S_SHORT] = ""; play_rec_t p;
    memset(v, 0, sizeof *v); v->rev = rev;
    if (!e) { PN_COPY(v->title, "这条记录不在了"); PN_COPY(v->foot, "删掉的 7 天内能在「最近删除」里找回"); return; }
    const pn_sum_t *s = pn_lib_sum(c, e->r.id);
    PN_COPY(v->id, e->r.id); v->kind = e->r.kind;
    when_text(c, e, when, sizeof when);
    if ((e->r.kind == PNE_REC_KIND_MEETING || e->r.kind == PNE_REC_KIND_CALL) && e->r.dur_ms) { if (e->r.dur_ms < 60000) PN_FMT(span, "%u 秒", (unsigned)(e->r.dur_ms / 1000)); else pn_fmt_span(span, sizeof span, e->r.dur_ms / 60000); }
    PN_FMT(v->kicker, "%s · %s%s%s", KIND[e->r.kind].name, when, span[0] ? " · " : "", span);
    lib_title(c, e, v->title, sizeof v->title);
    if (e->r.kind == PNE_REC_KIND_MEETING) for (int i = 0; s && i < s->n_lines; i++) PN_COPY(v->lines[v->n_lines++], s->lines[i]);
    else PN_COPY(v->body, e->body);
    state_text(l, e, v->state, sizeof v->state, &v->state_tone, &v->busy);
    button(l, e, false, &v->main); button(l, e, true, &v->alt);
    v->can_play = can_play(e);
    if (v->can_play) {
        play_rec_get(c, &p);
        bool mine = !strcmp(p.id, e->r.id);
        v->playing = mine && p.on; v->pos_ms = mine ? p.pos_ms : 0; v->dur_ms = e->r.dur_ms;
        pn_fmt_clock(v->pos_text, sizeof v->pos_text, v->pos_ms); pn_fmt_clock(v->dur_text, sizeof v->dur_text, v->dur_ms);
    }
    /* 大模型写的要标出来（docs/08 §13，国家规定）：三句话、对话的回答、来电摘要。闪记是自己说的，不标 */
    if (l->msg[0]) PN_COPY(v->foot, l->msg);
    else if (e->r.kind == PNE_REC_KIND_CHAT && v->body[0]) PN_COPY(v->foot, "回答由 AI 生成，可能有错");
    else if (e->r.kind == PNE_REC_KIND_CALL && v->body[0]) PN_COPY(v->foot, "摘要由 AI 生成，可能有错");
    else if (e->r.kind == PNE_REC_KIND_MEETING && e->r.state != PNE_REC_STATE_RECORDING) {
        bool phone = e->r.audio == PNE_AUDIO_WHERE_PHONE, text = v->n_lines || e->pages;                      /* 还没有文字时不提「改文字」 */
        const char *where = phone ? "原声在手机 App" : e->r.audio == PNE_AUDIO_WHERE_NONE ? "声音已经不在了" : "";
        PN_FMT(v->foot, "%s%s%s%s", v->n_lines ? "AI 生成 · " : "", where, where[0] && text ? " · " : "", !text ? "" : phone ? "改文字也去手机" : "改文字去手机");
    }
}

static void pos_fire(pn_core_t *c, void *a) { (void)a; pn_touch_page(c, PN_PG_RECORD); }
/* 进度条只在看得见、正放着的时候刷：熄了屏不留半秒一次的定时器 */
static void pos_eval(reclib_t *l)
{
    play_rec_t p; play_rec_get(l->c, &p);
    bool want = p.on && pn_page(l->c) == PN_PG_RECORD && pn_screen(l->c) == PN_SCR_ON;
    if (want && !l->t_pos.on) pn_timer_every(l->c, &l->t_pos, POS_MS, pos_fire, l);
    if (!want) pn_timer_stop(l->c, &l->t_pos);
}

static const char *play_say(pn_core_t *c, const lib_rec_t *e, int err)
{
    if (err == PN_E_STATE && play_why(c)) return play_why(c);
    if (err == PN_E_NOTFOUND) return e->r.audio == PNE_AUDIO_WHERE_PHONE ? "声音在手机上，去手机听" : "这段声音不在了";
    return err == PN_E_UNSUPPORTED ? "录音盘没认出来，放不了" : "录音盘正忙，等一会儿再听";
}
static void play_at(reclib_t *l, const lib_rec_t *e, uint32_t ms)
{
    int r = can_play(e) ? play_rec(l->c, e->r.id, ms) : PN_E_NOTFOUND;
    if (r) { lib_note(l->c, play_say(l->c, e, r)); pn_fx(l->c, PN_HAP_EDGE); }
    pos_eval(l);
}

static void ask(reclib_t *l, uint8_t run, const char *id, const char *arg, const char *ok, const char *no)
{
    int r = pn_act_do(l->c, run, "", id, arg, true);
    l->ask_no = PN_MAX(r, 0);
    lib_note(l->c, r > 0 ? ok : r == PN_E_LINK ? no : "没发出去，再按一次");
    pn_fx(l->c, r > 0 ? PN_HAP_DONE : PN_HAP_EDGE);
}
static bool go(reclib_t *l, const lib_rec_t *e, act_t a)
{
    pn_core_t *c = l->c; char id[PN_S_ID], arg[PN_S_ID + 8]; PN_COPY(id, e->r.id);
    switch (a) {
    case B_TEXT: pn_go(c, PN_PG_TEXT, id); return true;
    case B_RETRY: ask(l, PNE_RUN_REC_RETRY, id, "", "手机正在重新整理", "连上手机再整理"); return true;
    case B_SETUP: ask(l, PNE_RUN_OPEN_PHONE, "", "setup:", "到手机上接着弄", "没连手机，连上再弄"); return true;      /* 手机没说是哪一项服务，打开的是总表（docs/02 §13） */
    case B_SEND: PN_FMT(arg, "rec:%s", id); ask(l, PNE_RUN_OPEN_PHONE, id, arg, "到手机上接着看", "没连手机，连上再发"); return true;
    case B_CALL: ask(l, PNE_RUN_CALLBACK, id, "", "手机正在拨号", "没连手机，拨不了"); return true;
    case B_TODOS: { char t[PN_S_NAME]; int n = pn_lib_todos_add(c, id); if (n) PN_FMT(t, "加了 %d 条待办", n); else PN_COPY(t, "都加过了"); lib_note(c, t); pn_fx(c, n ? PN_HAP_DONE : PN_HAP_EDGE); return true; }
    default: return false;
    }
}

static void del_yes(pn_core_t *c, void *a, bool yes)
{
    reclib_t *l = a; char id[PN_S_ID]; PN_COPY(id, l->del_id); l->del_id[0] = 0;
    if (!yes || !id[0]) return;
    int r = lib_delete(c, id, false);
    if (r == PN_E_STATE) { lib_note(c, "正在录，停下再删"); pn_fx(c, PN_HAP_EDGE); return; }
    pn_fx(c, PN_HAP_DONE);
    if (pn_page(c) == PN_PG_RECORD && !strcmp(pn_page_arg(c), id)) pn_back(c);
}
static void ask_del(reclib_t *l, const lib_rec_t *e)
{
    pn_core_t *c = l->c; bool only = lib_has_audio(e) && !lib_phone_has(e);
    if (lib_rec_now(l, e->r.id)) { lib_note(c, "正在录，停下再删"); pn_fx(c, PN_HAP_EDGE); return; }
    PN_COPY(l->del_id, e->r.id);
    pn_confirm(c, &(pn_confirm_t){ .tone = PN_TONE_DANGER, .icon = PN_IC_TRASH, .kicker = "删除", .title = only ? "这段录音还没传到手机，要删吗" : "删掉这条记录？",
        .body = only ? "手机上没有它的声音。删掉后先放进「最近删除」，7 天后彻底清掉。" : "先放进「最近删除」，7 天内能找回。", .yes = "删除", .no = "留着", .fn = del_yes, .arg = l });
}

/* ==================== 全文 ==================== */

static void tx_late(pn_core_t *c, void *a);
static void tx_ask(reclib_t *l)
{
    pn_core_t *c = l->c; pn_p_text_need_t n = { .page = l->tx.page }; PN_COPY(n.id, l->tx.id);
    l->tx.asked = pn_push(c, pn_p_text_need_enc(&n), PN_P_TEXT_NEED_FLAGS, NULL, NULL) >= 0;
    if (l->tx.asked) pn_timer_start(c, &l->tx.tm, LIB_NEED_MS, tx_late, l);
    pn_touch_page(c, PN_PG_TEXT);
}
/* 3 秒没来：再要一次，屏上换个说法。之后等手机自己来，不一直催 */
static void tx_late(pn_core_t *c, void *a) { reclib_t *l = a; (void)c; if (l->tx.have || !l->tx.id[0]) return; bool again = !l->tx.late; l->tx.late = true; if (again) tx_ask(l); pn_touch_page(c, PN_PG_TEXT); }

static void tx_open(reclib_t *l, const char *id, uint16_t page)
{
    pn_core_t *c = l->c; const lib_rec_t *e = lib_find_e(l, id);
    pn_timer_stop(c, &l->tx.tm);
    memset(&l->tx, 0, sizeof l->tx);
    pn_touch_page(c, PN_PG_TEXT);
    if (!e || e->del || !e->pages) return;
    PN_COPY(l->tx.id, id); l->tx.page = PN_MIN(page, (uint16_t)(e->pages - 1));
    if (lib_on_sd(e) && !fsm_why(c) && !lsd_text_get(l, e, l->tx.page)) { l->tx.reading = true; return; }
    tx_ask(l);
}
void lpg_text_got(reclib_t *l, const char *id, const lib_text_t *t)
{
    if (strcmp(l->tx.id, id) || l->tx.page != t->page) return;
    pn_timer_stop(l->c, &l->tx.tm);
    l->tx.t = *t; l->tx.have = true; l->tx.reading = l->tx.late = l->tx.asked = false;
    pn_touch_page(l->c, PN_PG_TEXT);
}
void lpg_text_miss(reclib_t *l, const char *id, uint16_t page)
{
    if (strcmp(l->tx.id, id) || l->tx.page != page || l->tx.have) return;
    l->tx.reading = false;
    tx_ask(l);
}

static void fill_text(reclib_t *l, pn_text_vm_t *v)
{
    pn_core_t *c = l->c; const lib_rec_t *e = cur(l); uint32_t rev = v->rev; bool on = pn_linked(c);
    memset(v, 0, sizeof *v); v->rev = rev;
    if (!e) { PN_COPY(v->title, "这条记录不在了"); return; }
    PN_COPY(v->id, e->r.id); lib_title(c, e, v->title, sizeof v->title);
    if (e->n_utt) PN_FMT(v->kicker, "听记全文 · %u 句", e->n_utt); else PN_COPY(v->kicker, "听记全文");
    v->pages = e->pages; v->page = l->tx.page;
    if (!e->pages) {
        bool busy; uint8_t tone; char st[PN_S_HEAD]; state_text(l, e, st, sizeof st, &tone, &busy);
        PN_COPY(v->note, busy ? st : lib_has_audio(e) || e->r.audio == PNE_AUDIO_WHERE_PHONE ? "没有文字，能听原声" : "没有文字");
        return;
    }
    if (!l->tx.have) {
        v->loading = l->tx.reading || on;
        PN_COPY(v->note, l->tx.reading ? "正在打开…" : !on ? "全文在手机上，连上手机再看" : l->tx.late ? "手机还没回，打开手机上的 App 试试" : "正在向手机要…");
        return;
    }
    lib_sum_t *s = lib_sum_e(l, e->r.id);
    for (int i = 0; i < l->tx.t.n && v->n < PN_ARRAY_LEN(v->rows); i++) {
        const pn_m_utt_t *u = &l->tx.t.u[i];
        pn_fmt_clock(v->rows[v->n].at, sizeof v->rows[0].at, u->t0_ms);
        if (u->spk) { if (s && u->spk <= LIB_WHO && s->who[u->spk - 1][0]) PN_COPY(v->rows[v->n].who, s->who[u->spk - 1]); else PN_FMT(v->rows[v->n].who, "说话人 %u", u->spk); }       /* 0 = 没分过谁说的，不写 */
        PN_COPY(v->rows[v->n].text, u->text); v->rows[v->n].mark = (u->has & PN_M_UTT_HAS_MARK) && u->mark;
        v->n++;
    }
    PN_COPY(v->note, l->msg[0] ? l->msg : "橙线是会上标记过的句子 · 改字和分享去手机");
}

/* ==================== 操作 ==================== */

static void scroll(reclib_t *l)
{
    int mask = l->filter < 0 ? 0xFF : 1 << l->filter, total = 0;
    for (int i = 0; i < l->n; i++) total += mask >> l->e[l->ord[i]].r.kind & 1;
    if (l->from + l->rows >= total) return;
    if (l->rows < LIB_WIN - 1) l->rows = PN_MIN(l->rows + LIB_PAGE_ROWS, LIB_WIN - 1);                          /* 留一行给「看更近的」 */
    else l->from += LIB_PAGE_ROWS;
    pn_touch_page(l->c, PN_PG_RECORDS);
}

bool lpg_intent(reclib_t *l, const pn_intent_t *in)
{
    pn_core_t *c = l->c; pn_page_t pg = pn_page(c); lib_rec_t *e = in->s[0] ? lib_find_e(l, in->s) : cur(l);
    if (e && e->del) e = NULL;
    switch (in->type) {
    case PN_IN_REC_FILTER:
        if (in->a < -1 || in->a >= PNE_REC_KIND__N) return true;
        l->filter = (int8_t)in->a; l->from = 0; l->rows = LIB_PAGE_ROWS; pn_touch_page(c, PN_PG_RECORDS);
        return true;
    case PN_IN_REC_OPEN:
        if (!strcmp(in->s, "newer")) { l->from = l->from > LIB_PAGE_ROWS ? l->from - LIB_PAGE_ROWS : 0; pn_touch_page(c, PN_PG_RECORDS); return true; }
        if (e) pn_go(c, PN_PG_RECORD, e->r.id); else pn_touch_page(c, pg);                                       /* 刚被手机删了：重画一遍，这一行就没了 */
        return true;
    case PN_IN_REC_TEXT: if (e) pn_go(c, PN_PG_TEXT, e->r.id); return true;
    case PN_IN_REC_TEXT_PAGE:
        if (pg == PN_PG_TEXT && e && in->a >= 0 && in->a < e->pages && in->a != l->tx.page) tx_open(l, e->r.id, (uint16_t)in->a);
        return true;
    case PN_IN_SCROLL_END:
        if (in->a == PN_PG_RECORDS) { scroll(l); return true; }
        if (in->a != PN_PG_TEXT) return false;
        if (pg == PN_PG_TEXT && e && l->tx.have && l->tx.page + 1 < e->pages) tx_open(l, e->r.id, (uint16_t)(l->tx.page + 1));
        return true;
    case PN_IN_REC_PLAY: {
        play_rec_t p; play_rec_get(c, &p);
        if (!in->a) { play_rec_pause(c); pos_eval(l); return true; }
        if (e && !(p.on && !strcmp(p.id, e->r.id))) play_at(l, e, !strcmp(p.id, e->r.id) ? p.pos_ms : 0);
        return true; }
    case PN_IN_REC_SEEK: if (e && in->a >= 0) play_at(l, e, PN_MIN((uint32_t)in->a, e->r.dur_ms)); return true;
    case PN_IN_REC_SEND: if (e) go(l, e, B_SEND); return true;
    case PN_IN_REC_RETRY: if (e) go(l, e, B_RETRY); return true;
    case PN_IN_REC_DELETE: if (e) ask_del(l, e); return true;
    case PN_IN_REC_TODOS: if (pg != PN_PG_RECORD) return false; if (e) go(l, e, B_TODOS); return true;          /* 会议刚结束那页归 rec */
    case PN_IN_SECONDARY: if (pg != PN_PG_RECORD || pn_ov(c) != PN_OV_NONE) return false; if (e) go(l, e, button(l, e, true, NULL)); return true;
    default: return false;
    }
}

bool lpg_key(reclib_t *l, pn_gesture_t g)
{
    lib_rec_t *e = g == PN_G_LEFT && pn_page(l->c) == PN_PG_RECORD ? cur(l) : NULL;
    return e && go(l, e, button(l, e, false, NULL));
}

void lpg_bus(reclib_t *l, const pn_bus_t *b)
{
    pn_core_t *c = l->c; pn_page_t pg = pn_page(c);
    switch (b->id) {
    case PN_BUS_PAGE: {
        play_rec_t p; play_rec_get(c, &p);
        l->ask_no = 0; l->msg[0] = 0; pn_timer_stop(c, &l->t_msg);                                              /* 上一条的话别带到下一条上 */
        bool in = pg == PN_PG_RECORD || pg == PN_PG_TEXT;
        if (!in && pg != PN_PG_RECORDS) { l->from = 0; l->rows = LIB_PAGE_ROWS; l->filter = -1; }               /* 下次从头看；看完一条回来还在原来的地方 */
        if (p.id[0] && (!in || strcmp(p.id, pn_page_arg(c)))) play_rec_drop(c, NULL);                           /* 离开了就没有地方能停它，别让它一直响 */
        if (pg == PN_PG_TEXT) { if (strcmp(l->tx.id, pn_page_arg(c)) || !l->tx.have) tx_open(l, pn_page_arg(c), 0); }
        else { pn_timer_stop(c, &l->tx.tm); l->tx.id[0] = 0; l->tx.have = false; }
        pos_eval(l);
        break; }
    case PN_BUS_SCREEN: case PN_BUS_PLAY: pos_eval(l); break;
    case PN_BUS_ACT: {                                 /* 请手机办的那件有结果了。重新整理没成只有这里会讲（agenda/pn_act.c 的 mine） */
        const pn_act_t *a = l->ask_no && b->n == l->ask_no ? pn_act_get(c, b->n) : NULL;
        if (!a || a->st == PNE_ACT_ST_ACCEPTED || a->st == PNE_ACT_ST_RUNNING) break;
        bool ok = a->st == PNE_ACT_ST_HANDED_OFF || a->st == PNE_ACT_ST_SUBMITTED || a->st == PNE_ACT_ST_SUCCESS;
        l->ask_no = 0;
        if (!ok || a->run != PNE_RUN_REC_RETRY) lib_note(c, a->st == PNE_ACT_ST_NEED_PHONE ? "去手机上点一下通知" : a->text);       /* 开始重新整理了：状态那一行自己会变，不用再说 */
        break; }
    case PN_BUS_SESSION:
        if (b->n && pg == PN_PG_TEXT && l->tx.id[0] && !l->tx.have && !l->tx.reading) { l->tx.late = false; tx_ask(l); }
        touch_all(c);                                  /* 「连上手机后继续」之类的话跟着变 */
        break;
    case PN_BUS_REC_CHANGED:                           /* 正开着的全文换了一版，或者刚刚才有 */
        if (pg == PN_PG_TEXT && !strcmp(b->s, pn_page_arg(c)) && !l->tx.have && !l->tx.reading && !l->tx.asked) tx_open(l, b->s, l->tx.page);
        break;
    case PN_BUS_TICK_MIN: case PN_BUS_SETTINGS: pn_touch_page(c, PN_PG_RECORDS); pn_touch_page(c, PN_PG_RECORD); break;
    default: break;
    }
}

void lpg_fill(reclib_t *l, pn_model_t *m, pn_page_t pg)
{
    if (pg == PN_PG_RECORDS) fill_records(l, &m->records);
    else if (pg == PN_PG_RECORD) fill_record(l, &m->record);
    else if (pg == PN_PG_TEXT) fill_text(l, &m->text);
}
