/*
 * pn_fsman_page.c —— STORAGE、FILES 两页，和手机的 fs_*、usb_drive 操作。
 *
 * 行怎么点：照 pn_model.h 里 pn_row_vm_t.arg 的约定，arg > 0 = 去那一页（s = id），arg < 0 = 直接发编号是 -arg 的意图（s = id）。
 * 所以界面不用认得每一行是什么。
 */
#define PN_TAG "fsman"
#include "pn_fsman_i.h"
#include <string.h>

static const char *const KIND[PNE_FS_KIND__N] = { "rec", "memo", "call", "export", "log", "trash" };                    /* 进 FILES 页时带的参数，和协议里的写法一样 */
static const char *const KIND_CN[PNE_FS_KIND__N] = { "录音", "闪记和对话", "通话", "导出的文件", "日志", "最近删除" };
#define NEWER "newer"                                  /* 「看更近的」那一行的 id */
#define WIN   PN_LIST_MAX                              /* 一屏窗口几行 */
#define STEP  16                                       /* 滚到底往下挪几行 */

/* 一类里包含哪几种记录：对话没有单独一类，跟着闪记 */
static int mask_of(int kind) { return kind == PNE_FS_KIND_REC ? 1 << PNE_REC_KIND_MEETING : kind == PNE_FS_KIND_MEMO ? 1 << PNE_REC_KIND_MEMO | 1 << PNE_REC_KIND_CHAT : kind == PNE_FS_KIND_CALL ? 1 << PNE_REC_KIND_CALL : 0xFF; }
static bool by_index(int kind) { return kind != PNE_FS_KIND_EXPORT && kind != PNE_FS_KIND_LOG; }                        /* 索引里有；另外两类要去盘上看 */

/* ==================== 短提示 ==================== */

static void msg_off(pn_core_t *c, void *a) { fsman_t *s = a; s->msg[0] = 0; pn_touch_page(c, PN_PG_STORAGE); pn_touch_page(c, PN_PG_FILES); }
void fsp_msg(fsman_t *s, const char *t)
{
    PN_COPY(s->msg, t);
    pn_timer_start(s->c, &s->t_msg, 4000, msg_off, s);
    pn_touch_page(s->c, PN_PG_STORAGE); pn_touch_page(s->c, PN_PG_FILES);
}

/* ==================== STORAGE ==================== */

static pn_row_vm_t *row(pn_storage_vm_t *v, const char *id, uint8_t icon, const char *title, int arg)
{
    pn_row_vm_t *r = &v->rows[v->n++];
    PN_COPY(r->id, id); PN_COPY(r->title, title);
    r->kind = PN_ROW_NAV; r->icon = icon; r->tone = PN_TONE_T3; r->arg = (int16_t)arg;
    return r;
}
static void kb_text(char *dst, size_t cap, uint32_t kb) { if (kb) pn_fmt_size(dst, cap, (uint64_t)kb * 1024); else pn_copy(dst, "", cap); }

static void fill_storage(fsman_t *s, pn_storage_vm_t *v)
{
    pn_core_t *c = s->c; const pn_m_fs_info_t *i = &s->info; lib_use_t u; char z[PN_S_SHORT];
    uint32_t rev = v->rev; memset(v, 0, sizeof *v); v->rev = rev;
    lib_use(c, &u);
    bool bad = s->st == V_FAULT, none = i->st == PNE_FS_STATE_NONE, usb = s->st == V_USB;
    if (none) PN_COPY(v->left, "录音盘不可用");
    else if (bad) PN_COPY(v->left, "录音盘有问题");
    else if (!s->total) PN_COPY(v->left, "正在看录音盘…");
    else if (!i->free_min) PN_COPY(v->left, "录不下了");
    else { pn_fmt_span(z, sizeof z, i->free_min); PN_FMT(v->left, "还能录约 %s", z); }
    if (none) PN_COPY(v->err, "录不了音，别的功能照常用");
    else if (bad) PN_FMT(v->err, "%s，现在录不了音", i->err);

    if (!none && !bad && i->total) {
        uint32_t junk = i->cleanable + i->trash, rec = i->rec > u.ack ? i->rec - u.ack : 0, text = i->text + i->export + i->log;
        const uint32_t kb[4] = { rec, text, junk, i->free }; static const char *const NAME[4] = { "录音", "文字", "可清理", "空闲" };
        for (int k = 0; k < 4; k++) {
            v->seg[k] = (uint16_t)PN_MIN((uint64_t)kb[k] * 1000 / i->total, 1000u);
            if (kb[k] && !v->seg[k]) v->seg[k] = 1;    /* 有一点就画一点 */
            pn_fmt_size(z, sizeof z, (uint64_t)kb[k] * 1024); PN_FMT(v->seg_text[k], "%s %s", NAME[k], z);
        }
    }
    if (i->unsynced) PN_FMT(v->unsynced, "%u 场还没传到手机", i->unsynced);

    v->busy = (s->fx && !usb) || s->cl.on;
    if (s->fx == FX_CHECK) { if (s->x.i) PN_FMT(v->busy_text, "正在检查 %d / %d", PN_MIN(s->x.i, s->x.n), s->x.n); else PN_COPY(v->busy_text, "正在检查…"); }
    else if (s->fx == FX_FORMAT || s->fx == FX_WIPE) PN_COPY(v->busy_text, "正在清空…");
    else if (s->fx == FX_USB) PN_COPY(v->busy_text, usb ? "电脑正在使用" : "正在交给电脑…");
    else if (s->cl.on) PN_COPY(v->busy_text, "正在清理…");
    else PN_COPY(v->busy_text, s->msg);

    pn_row_vm_t *r;
    if (bad) { r = row(v, "repair", PN_IC_WARN, "修复", -PN_IN_FS_REPAIR); r->tone = PN_TONE_WARN; PN_COPY(r->sub, "先检查，不会删录音"); }
    if (!none) { r = row(v, KIND[0], PN_IC_MIC, KIND_CN[0], PN_PG_FILES); PN_FMT(r->sub, "%u 场", u.n_rec); kb_text(r->value, sizeof r->value, i->rec); }
    r = row(v, KIND[1], PN_IC_DOC, KIND_CN[1], PN_PG_FILES); PN_FMT(r->sub, "%u 条", u.n_memo);
    r = row(v, KIND[2], PN_IC_PHONE, KIND_CN[2], PN_PG_FILES); PN_FMT(r->sub, "%u 通", u.n_call);
    if (!none && !bad) {
        if (i->cleanable) { r = row(v, "clean", PN_IC_TRASH, "清理", -PN_IN_FS_CLEAN); PN_COPY(r->sub, "声音已经在手机里的"); kb_text(r->value, sizeof r->value, i->cleanable); }
        if (i->export) { r = row(v, KIND[3], PN_IC_FOLDER, KIND_CN[3], PN_PG_FILES); PN_COPY(r->sub, "24 小时后自动清掉"); kb_text(r->value, sizeof r->value, i->export); }
    }
    r = row(v, KIND[5], PN_IC_TRASH, KIND_CN[5], PN_PG_FILES); PN_FMT(r->sub, "%u 条 · 7 天后清掉", u.n_trash); kb_text(r->value, sizeof r->value, i->trash);
    if (!none && !bad) {
        if (v->n < 7 && i->log) { r = row(v, KIND[4], PN_IC_FOLDER, KIND_CN[4], PN_PG_FILES); kb_text(r->value, sizeof r->value, i->log); }
        if (pn_has(c, PN_CAP_USB_DRIVE)) { r = row(v, "usb", PN_IC_USB, usb ? "结束连电脑" : "连电脑", -PN_IN_FS_USB); PN_COPY(r->sub, "电脑只能看和拷"); }
    }
}

/* ==================== FILES ==================== */

static int page_kind(fsman_t *s)
{
    const char *a = pn_page_arg(s->c);
    for (int k = 0; a && k < PNE_FS_KIND__N; k++) if (!strcmp(a, KIND[k])) return k;
    return PNE_FS_KIND_REC;
}

/* 到期那天夜里过 0 点时清（reclib 的 expire），所以按日历天数说 */
static void days_left(char *dst, size_t cap, int64_t exp, int64_t now_ms, int tz)
{
    if (!exp || !now_ms) { pn_copy(dst, "7 天后清掉", cap); return; }
    int d = pn_day(exp * 1000, tz) - pn_day(now_ms, tz);
    if (d < 1) pn_copy(dst, "今天清掉", cap); else pn_fmt(dst, cap, "还剩 %d 天", d);
}

static void fill_files(fsman_t *s, pn_list_vm_t *v)
{
    pn_core_t *c = s->c; int kind = page_kind(s); int64_t now = pn_epoch(c); char z[PN_S_NAME], w[PN_S_NAME];
    uint32_t rev = v->rev; memset(v, 0, sizeof *v); v->rev = rev;
    PN_COPY(v->title, KIND_CN[kind]);
    int total = 0;
    if (by_index(kind)) {
        bool tr = kind == PNE_FS_KIND_TRASH; const lib_rec_t *e; int at = 0, skip = 0;
        lib_use_t u; lib_use(c, &u);
        total = tr ? u.n_trash : kind == PNE_FS_KIND_REC ? u.n_rec : kind == PNE_FS_KIND_MEMO ? u.n_memo : u.n_call;
        if (s->from) { pn_row_vm_t *r = &v->rows[v->n++]; PN_COPY(r->id, NEWER); PN_COPY(r->title, "看更近的"); r->kind = PN_ROW_VALUE; r->icon = PN_IC_CHEV_UP; r->tone = PN_TONE_T2; r->arg = -PN_IN_FS_KIND; }
        while (v->n < WIN && (at = lib_walk(c, at, tr, mask_of(kind), &e)) >= 0) {
            if (skip++ < s->from) continue;
            pn_row_vm_t *r = &v->rows[v->n++];
            PN_COPY(r->id, e->r.id); r->kind = PN_ROW_NAV; r->tone = PN_TONE_T3;
            lib_title(c, e, r->title, sizeof r->title);
            r->arg = (int16_t)-(tr ? PN_IN_FS_RESTORE : PN_IN_REC_OPEN);
            r->icon = e->r.kind == PNE_REC_KIND_MEETING ? PN_IC_MIC : e->r.kind == PNE_REC_KIND_CALL ? PN_IC_PHONE : PN_IC_DOC;
            if (e->r.clock) pn_fmt_when(w, sizeof w, e->r.start * 1000, now, pn_tz(c)); else PN_COPY(w, "没有时间");
            if (tr) { days_left(z, sizeof z, e->exp, now, pn_tz(c)); PN_FMT(r->sub, "%s · %s", w, z); }
            else if (lib_on_sd(e)) {
                pn_fmt_clock(z, sizeof z, e->r.dur_ms);
                const char *where = e->r.state == PNE_REC_STATE_RECORDING ? "录音中" : !lib_has_audio(e) ? (e->r.audio == PNE_AUDIO_WHERE_PHONE ? "声音在手机" : "没有声音") : lib_phone_has(e) ? "两边都有" : "只在背夹";
                PN_FMT(r->sub, "%s · %s · %s", w, z, where);
                if (lib_has_audio(e) && !lib_phone_has(e)) r->tone = PN_TONE_WARN;
            } else PN_COPY(r->sub, w);
            if (e->akb + e->tkb) pn_fmt_size(r->value, sizeof r->value, (uint64_t)(e->akb + e->tkb) * 1024);
        }
        if (tr) { PN_COPY(v->foot, v->n ? "点一条可以放回去，7 天后自动清掉" : "删掉的记录在这里留 7 天"); if (v->n) { PN_COPY(v->main.label, "全部清掉"); v->main.on = !s->cl.on; v->main.danger = true; } }
        else if (!v->n) PN_COPY(v->foot, kind == PNE_FS_KIND_REC ? "还没有录音，按住左键就能录一段" : kind == PNE_FS_KIND_MEMO ? "还没有闪记，按住右侧的 AI 键说一句" : "还没有通话记录");
    } else {
        int d = kind == PNE_FS_KIND_LOG;
        total = s->dir[d].n; v->busy = s->listing;
        for (int i = 0; i < s->dir[d].n && v->n < WIN; i++) {
            const fs_file_t *f = &s->dir[d].f[i]; pn_row_vm_t *r = &v->rows[v->n++];
            PN_COPY(r->id, f->name); PN_COPY(r->title, f->name); r->kind = PN_ROW_NAV; r->tone = PN_TONE_T3; r->icon = PN_IC_FOLDER; r->arg = -PN_IN_FS_DELETE;
            if (f->at >= PN_EPOCH_MIN / 1000) pn_fmt_when(r->sub, sizeof r->sub, f->at * 1000, now, pn_tz(c));
            pn_fmt_size(r->value, sizeof r->value, f->bytes);
        }
        if (!fsm_ok(c)) PN_COPY(v->foot, fsm_say(s->fx || s->st == V_USB ? PN_ERR_BUSY : PN_ERR_NO_MEDIA));
        else if (v->busy && !v->n) PN_COPY(v->foot, "正在看录音盘…");
        else PN_COPY(v->foot, !v->n ? "没有文件" : d ? "点一个可以删掉" : "点一个可以删掉，24 小时后自动清掉");
    }
    PN_FMT(v->sub, "%d 条", total);
    if (s->msg[0]) PN_COPY(v->foot, s->msg);
}

void fsp_fill(fsman_t *s, pn_model_t *m, pn_page_t pg) { if (pg == PN_PG_STORAGE) fill_storage(s, &m->storage); else if (pg == PN_PG_FILES) fill_files(s, &m->list); }

/* ==================== 按键和点击 ==================== */

static void clean_yes(pn_core_t *c, void *a, bool yes)
{
    fsman_t *s = a;
    if (!yes) return;
    const char *w = fsm_guard(s);
    if (w || !fsm_ok(c)) { fsp_msg(s, fsm_say(w ? w : PN_ERR_NO_MEDIA)); return; }
    if (pn_xfer_busy(c)) { fsp_msg(s, "正在传文件，传完再清理"); return; }
    fsm_clean_start(s, 0);
}
static void ask_clean(fsman_t *s)
{
    uint32_t kb; int n = fsm_clean_calc(s, &kb); char z[PN_S_SHORT], t[PN_S_HEAD]; lib_use_t u;
    if (s->cl.on) return;
    if (!n) { fsp_msg(s, "没有可以清理的，先把录音传到手机"); return; }
    lib_use(s->c, &u);
    pn_fmt_size(z, sizeof z, (uint64_t)kb * 1024);
    if (u.n_ack) PN_FMT(t, "删掉 %u 场录音的声音？", u.n_ack); else PN_COPY(t, "删掉过期的导出文件？");
    char b[PN_S_BODY]; PN_FMT(b, "%s约 %s。文字和三句话都留着。", u.n_ack ? "这些声音手机里都有了，" : "", z);
    pn_confirm(s->c, &(pn_confirm_t){ .tone = PN_TONE_ACCENT, .icon = PN_IC_TRASH, .kicker = "清理", .title = t, .body = b, .yes = "清理", .no = "取消", .fn = clean_yes, .arg = s });
}
static void press_usb(fsman_t *s)
{
    pn_core_t *c = s->c; const pn_port_t *p = pn_port(c); const char *w;
    if (s->st == V_USB) { fsm_usb_end(s); return; }
    if ((w = fsm_guard(s)) != NULL || !fsm_ok(c)) { fsp_msg(s, fsm_say(w ? w : PN_ERR_NO_MEDIA)); return; }
    if (pn_xfer_busy(c)) { fsp_msg(s, "正在传文件，传完再来"); return; }
    if (!p->sys->usb_attached(p->ctx)) { fsp_msg(s, "先用数据线把背夹接到电脑上"); return; }
    fsm_ask_usb(s, 0);
}
static void press_repair(fsman_t *s)
{
    const char *w = fsm_guard(s);
    if (!w && s->st == V_NONE) w = PN_ERR_NO_MEDIA;
    if (w) fsp_msg(s, fsm_say(w)); else if (pn_xfer_busy(s->c)) fsp_msg(s, "正在传文件，传完再来"); else fsm_ask_check(s, 0, true);
}

typedef struct { fsman_t *s; uint8_t kind; char id[PN_S_NAME]; } one_t;
typedef struct { fsman_t *s; uint32_t gen, token, kb; uint8_t kind; int n, gone; bool ran; char name[20][PN_S_NAME]; } del_t;
static void del_work(void *v)
{
    del_t *j = v; const pn_port_t *p = pn_port(j->s->c); char path[PN_S_URL]; pn_stat_t st;
    j->ran = true;
    for (int i = 0; i < j->n; i++) {
        PN_FMT(path, "%s/%s", KIND[j->kind], j->name[i]);
        if (p->fs->stat_(p->ctx, PN_VOL_SD, path, &st) || st.dir || p->fs->unlink_(p->ctx, PN_VOL_SD, path)) continue;
        j->gone++; j->kb += (uint32_t)((st.size + 1023) / 1024);
    }
}
static void del_done(void *v)
{
    del_t *j = v; fsman_t *s = j->s; pn_core_t *c = s->c;
    if (j->token) { pn_r_fs_remove_t a = { .n = (uint16_t)j->gone, .freed_kb = j->kb }; pn_rpc_finish(c, j->token, j->ran ? PN_OK : PN_E_IO, j->ran ? pn_r_fs_remove_enc(&a) : NULL); }
    else if (j->gen == s->gen) fsp_msg(s, j->gone ? "删掉了" : "没删成，过一会儿再试");
    if (j->gen == s->gen && j->gone) fsm_list(s, 0, 0, 0, NULL);
    pn_del(c, j);
}
/* 删导出和日志。名字已经查过 */
static int del_files(fsman_t *s, uint32_t token, int kind, const char (*names)[PN_S_NAME], int n)
{
    del_t *j = pn_new(s->c, sizeof *j);
    if (!j) return PN_E_NOMEM;
    j->s = s; j->gen = s->gen; j->token = token; j->kind = (uint8_t)kind;
    for (int i = 0; i < n && j->n < 20; i++) if (fsm_name_ok(names[i])) PN_COPY(j->name[j->n++], names[i]);
    int r = pn_sd_job(s->c, del_work, del_done, j);
    if (r) pn_del(s->c, j);
    return r;
}

static void one_yes(pn_core_t *c, void *v, bool yes)
{
    one_t *o = v; fsman_t *s = o->s;
    if (yes) {
        if (!by_index(o->kind)) { if (del_files(s, 0, o->kind, &o->id, 1)) fsp_msg(s, "录音盘正忙，过一会儿再来"); }
        else if (!o->id[0]) lib_empty_trash(c, true, 0, NULL);
        else if (lib_delete(c, o->id, o->kind == PNE_FS_KIND_TRASH) == PN_E_STATE) fsp_msg(s, "正在录音，停了再来");
        pn_touch_page(c, PN_PG_FILES);
    }
    pn_del(c, o);
}
static void ask_one(fsman_t *s, int kind, const char *id, const char *title, const char *body, const char *yes)
{
    one_t *o = pn_new(s->c, sizeof *o);
    if (!o) return;
    o->s = s; o->kind = (uint8_t)kind; PN_COPY(o->id, id);
    pn_confirm(s->c, &(pn_confirm_t){ .tone = PN_TONE_DANGER, .icon = PN_IC_TRASH, .kicker = KIND_CN[kind], .title = title, .body = body, .yes = yes, .no = "取消", .fn = one_yes, .arg = o });
}
static void back_yes(pn_core_t *c, void *v, bool yes)
{
    one_t *o = v;
    if (yes) fsp_msg(o->s, lib_restore(c, o->id) == PN_OK ? "放回去了" : "放不回去，它已经被清掉了");
    pn_del(c, o);
}
static void ask_back(fsman_t *s, const char *id)
{
    const lib_rec_t *e = lib_get(s->c, id); one_t *o = e && e->del ? pn_new(s->c, sizeof *o) : NULL; char t[PN_S_TITLE];
    if (!o) { pn_touch_page(s->c, PN_PG_FILES); return; }
    o->s = s; PN_COPY(o->id, id);
    lib_title(s->c, e, t, sizeof t);
    pn_confirm(s->c, &(pn_confirm_t){ .tone = PN_TONE_ACCENT, .icon = PN_IC_FOLDER, .kicker = KIND_CN[PNE_FS_KIND_TRASH], .title = "放回去？", .body = t, .yes = "放回去", .no = "取消", .fn = back_yes, .arg = o });
}

static bool files_intent(fsman_t *s, const pn_intent_t *in)
{
    pn_core_t *c = s->c; int kind = page_kind(s);
    switch (in->type) {
    case PN_IN_SCROLL_END: {
        lib_use_t u; lib_use(c, &u);
        int total = kind == PNE_FS_KIND_TRASH ? u.n_trash : kind == PNE_FS_KIND_REC ? u.n_rec : kind == PNE_FS_KIND_MEMO ? u.n_memo : kind == PNE_FS_KIND_CALL ? u.n_call : 0;
        if (s->from + WIN - (s->from ? 1 : 0) < total) { s->from += STEP; pn_touch_page(c, PN_PG_FILES); }
        return true; }
    case PN_IN_FS_RESTORE: ask_back(s, in->s); return true;
    case PN_IN_FS_DELETE: {
        char t[PN_S_TITLE];
        if (by_index(kind)) {
            const lib_rec_t *e = lib_get(c, in->s);
            if (!e) return true;
            lib_title(c, e, t, sizeof t);
            if (kind == PNE_FS_KIND_TRASH) ask_one(s, kind, in->s, "现在就删掉？", "删了就找不回来了。", "删掉");
            else ask_one(s, kind, in->s, "删掉这条？", t, "删掉");
        } else if (fsm_name_ok(in->s)) ask_one(s, kind, in->s, "删掉这个文件？", in->s, "删掉");
        return true; }
    case PN_IN_PRIMARY: return false;                  /* nav 会转成左键 */
    default: return false;
    }
}

bool fsp_intent(fsman_t *s, const pn_intent_t *in)
{
    pn_core_t *c = s->c; pn_page_t pg = pn_page(c);
    if (in->type == PN_IN_FS_KIND && (pg == PN_PG_STORAGE || pg == PN_PG_FILES)) {
        if (!strcmp(in->s, NEWER)) { s->from = s->from > STEP ? (uint16_t)(s->from - STEP) : 0; pn_touch_page(c, PN_PG_FILES); return true; }
        if (in->a >= 0 && in->a < PNE_FS_KIND__N) pn_go(c, PN_PG_FILES, KIND[in->a]);
        return true;
    }
    if (in->type == PN_IN_FS_CLEAN || in->type == PN_IN_FS_REPAIR || in->type == PN_IN_FS_USB) {
        if (pg != PN_PG_STORAGE) return false;
        if (in->type == PN_IN_FS_CLEAN) { const char *w = fsm_guard(s); if (w) fsp_msg(s, fsm_say(w)); else ask_clean(s); }
        else if (in->type == PN_IN_FS_REPAIR) press_repair(s);
        else press_usb(s);
        return true;
    }
    if (pg != PN_PG_FILES || (in->type == PN_IN_SCROLL_END && in->a != PN_PG_FILES)) return false;
    return files_intent(s, in);
}

bool fsp_key(fsman_t *s, pn_gesture_t g)
{
    if (g != PN_G_LEFT) return false;
    pn_page_t pg = pn_page(s->c);
    if (pg == PN_PG_STORAGE) {
        if (s->st == V_FAULT) { press_repair(s); return true; }
        uint32_t kb; if (s->fx || s->cl.on || !fsm_ok(s->c) || !fsm_clean_calc(s, &kb)) return false;
        const char *w = fsm_guard(s); if (w) fsp_msg(s, fsm_say(w)); else ask_clean(s);
        return true;
    }
    lib_use_t u; lib_use(s->c, &u);
    if (pg != PN_PG_FILES || page_kind(s) != PNE_FS_KIND_TRASH || !u.n_trash) return false;
    char b[PN_S_BODY]; PN_FMT(b, "%u 条记录会彻底删掉，找不回来。手机里的不受影响。", u.n_trash);
    ask_one(s, PNE_FS_KIND_TRASH, "", "全部清掉？", b, "清掉");
    return true;
}

void fsp_bus(fsman_t *s, const pn_bus_t *b)
{
    pn_core_t *c = s->c;
    if (b->id == PN_BUS_REC_CHANGED) { fsm_usage(c); pn_touch_page(c, PN_PG_FILES); }
    if (b->id != PN_BUS_PAGE || b->n != PN_PG_FILES) return;
    int k = page_kind(s);
    if (k != s->kind) { s->kind = (uint8_t)k; s->from = 0; }
    if (!by_index(k)) fsm_list(s, 0, 0, 0, NULL);      /* 别人（日志、导出）什么时候写的不知道，进来就看一遍 */
}

/* ==================== 手机操作 ==================== */

/* 列一页。cursor 是上一页最后一条的编号 */
cJSON *fsp_list_rsp(fsman_t *s, uint8_t kind, uint8_t limit, const char *cursor, int *err)
{
    pn_core_t *c = s->c; cJSON *a = cJSON_CreateArray(); pn_r_fs_list_t r = { .items = a }; int n = 0; bool more = false, seen = !cursor[0]; char last[PN_S_NAME] = "";
    *err = PN_OK;
    limit = PN_MIN(limit, 16);
    if (by_index(kind)) {
        const lib_rec_t *e; int at = 0;
        while ((at = lib_walk(c, at, kind == PNE_FS_KIND_TRASH, mask_of(kind), &e)) >= 0) {
            if (!seen) { seen = !strcmp(e->r.id, cursor); continue; }
            if (n >= limit) { more = true; break; }
            pn_m_fs_item_t i = { .kind = kind, .bytes = lib_on_sd(e) ? e->r.bytes : (uint32_t)strlen(e->body), .at = e->r.start };
            PN_COPY(i.id, e->r.id); lib_title(c, e, i.title, sizeof i.title);
            if (lib_on_sd(e)) { i.audio = e->r.audio; i.files = e->r.segs; i.has |= PN_M_FS_ITEM_HAS_AUDIO | PN_M_FS_ITEM_HAS_FILES; }
            if (e->del && e->exp) { i.expire = e->exp; i.has |= PN_M_FS_ITEM_HAS_EXPIRE; }
            cJSON_AddItemToArray(a, pn_m_fs_item_enc(&i)); PN_COPY(last, i.id); n++;
        }
    } else {
        int d = kind == PNE_FS_KIND_LOG;
        for (int k = 0; k < s->dir[d].n; k++) {
            const fs_file_t *f = &s->dir[d].f[k];
            if (!seen) { seen = !strcmp(f->name, cursor); continue; }
            if (n >= limit) { more = true; break; }
            pn_m_fs_item_t i = { .kind = kind, .bytes = f->bytes, .at = f->at };
            PN_COPY(i.id, f->name); PN_COPY(i.title, f->name);
            if (!d && f->at >= PN_EPOCH_MIN / 1000) { i.expire = f->at + FS_EXPORT_S; i.has |= PN_M_FS_ITEM_HAS_EXPIRE; }
            cJSON_AddItemToArray(a, pn_m_fs_item_enc(&i)); PN_COPY(last, i.id); n++;
        }
    }
    if (!seen) { cJSON_Delete(a); *err = PN_E_NOTFOUND; return NULL; }
    if (more) { PN_COPY(r.next, last); r.has = PN_R_FS_LIST_HAS_NEXT; }
    return pn_r_fs_list_enc(&r);
}

static int op_stat(pn_core_t *c, void *st, pn_rpc_t *r) { (void)c; fsman_t *s = st; fsm_calc(s); pn_r_fs_stat_t a = { .info = s->info }; r->rsp = pn_r_fs_stat_enc(&a); return PN_OK; }

static int bad(pn_rpc_t *r, const char *field) { r->field = field; return PN_E_ARG; }
static int op_list(pn_core_t *c, void *st, pn_rpc_t *r)
{
    fsman_t *s = st; pn_q_fs_list_t q; int err;
    PN_DEC(r, fs_list, &q);
    if (!pn_enum_known(PN_EN_FS_KIND, pn_js(r->req, "kind", ""))) return bad(r, "kind");
    if (!q.limit) return bad(r, "limit");
    if (!(q.has & PN_Q_FS_LIST_HAS_CURSOR)) q.cursor[0] = 0;
    if (by_index(q.kind)) { r->rsp = fsp_list_rsp(s, q.kind, q.limit, q.cursor, &err); return err; }
    int e = fsm_list(s, r->token, q.kind, q.limit, q.cursor);
    if (e == PN_E_UNSUPPORTED || e == PN_E_STATE || e == PN_E_AGAIN) r->err = fsm_wire(c);
    return e ? e : PN_RPC_LATER;
}

static int op_remove(pn_core_t *c, void *st, pn_rpc_t *r)
{
    fsman_t *s = st; pn_q_fs_remove_t *q = pn_new(c, sizeof *q); int e = PN_OK;
    if (!q) return PN_E_NOMEM;
    const char *f = pn_q_fs_remove_dec(r->req, q);
    if (!f && !pn_enum_known(PN_EN_FS_KIND, pn_js(r->req, "kind", ""))) f = "kind";
    if (!f && !q->n_ids) f = "ids";
    for (int i = 0; !f && i < q->n_ids; i++) if (by_index(q->kind) ? !pn_id_ok(q->ids[i]) : !fsm_name_ok(q->ids[i])) f = "ids";
    if (f) { pn_del(c, q); return bad(r, f); }
    if (!by_index(q->kind)) {
        e = del_files(s, r->token, q->kind, (const char (*)[PN_S_NAME])q->ids, q->n_ids);
        if (e) r->err = fsm_wire(c);
        pn_del(c, q);
        return e ? e : PN_RPC_LATER;
    }
    pn_r_fs_remove_t a = { 0 }; bool tr = q->kind == PNE_FS_KIND_TRASH, hard = tr || ((q->has & PN_Q_FS_REMOVE_HAS_HARD) && q->hard);
    for (int i = 0; i < q->n_ids; i++) {
        const lib_rec_t *x = lib_get(c, q->ids[i]);
        if (!x || (x->del != 0) != tr || !(mask_of(q->kind) >> x->r.kind & 1)) continue;           /* 不是这一类的不动，也不算数 */
        uint32_t kb = hard ? x->akb + x->tkb : 0;
        int d = lib_delete(c, q->ids[i], hard);
        if (!d) { a.n++; a.freed_kb += kb; } else e = d;
    }
    pn_del(c, q);
    if (!a.n && e) { if (e == PN_E_STATE) r->err = PN_ERR_RECORDING; return e; }
    r->rsp = pn_r_fs_remove_enc(&a);
    return PN_OK;
}

static int op_restore(pn_core_t *c, void *st, pn_rpc_t *r)
{
    (void)st; pn_q_fs_restore_t *q = pn_new(c, sizeof *q); pn_r_fs_restore_t a = { 0 };
    if (!q) return PN_E_NOMEM;
    const char *f = pn_q_fs_restore_dec(r->req, q);
    if (!f && !q->n_ids) f = "ids";
    for (int i = 0; !f && i < q->n_ids; i++) if (!pn_id_ok(q->ids[i])) f = "ids";
    for (int i = 0; !f && i < q->n_ids; i++) if (!lib_restore(c, q->ids[i])) a.n++;
    pn_del(c, q);
    if (f) return bad(r, f);
    r->rsp = pn_r_fs_restore_enc(&a);
    return PN_OK;
}

static int op_clean(pn_core_t *c, void *st, pn_rpc_t *r)
{
    fsman_t *s = st; pn_q_fs_clean_t q; pn_r_fs_clean_t a = { 0 }; const char *w;
    PN_DEC(r, fs_clean, &q);
    a.n = (uint16_t)fsm_clean_calc(s, &a.freed_kb);
    if (!q.dry && a.n) {
        if ((w = fsm_guard(s)) != NULL) { r->err = w; return PN_E_STATE; }
        if (!fsm_ok(c)) { r->err = fsm_wire(c); return PN_E_STATE; }
        if (pn_xfer_busy(c) || s->cl.on) return PN_E_AGAIN;                    /* 正在传的那个文件不能删 */
        fsm_clean_start(s, r->token);
        if (s->cl.token) return PN_RPC_LATER;
    }
    r->rsp = pn_r_fs_clean_enc(&a);
    return PN_OK;
}

static int op_check(pn_core_t *c, void *st, pn_rpc_t *r)
{
    fsman_t *s = st; pn_q_fs_check_t q; const char *w;
    PN_DEC(r, fs_check, &q);
    if ((w = fsm_guard(s)) != NULL) { r->err = w; return PN_E_STATE; }
    if (s->st == V_NONE) { r->err = PN_ERR_NO_MEDIA; return PN_E_UNSUPPORTED; }
    if (pn_xfer_busy(c)) return PN_E_AGAIN;
    pn_r_fs_check_t a = { .op_id = pn_op_new(c) };
    r->rsp = pn_r_fs_check_enc(&a);
    fsm_ask_check(s, a.op_id, (q.has & PN_Q_FS_CHECK_HAS_REPAIR) && q.repair);
    return PN_OK;
}

static int op_format(pn_core_t *c, void *st, pn_rpc_t *r)
{
    fsman_t *s = st; const char *w;
    if ((w = fsm_guard(s)) != NULL) { r->err = w; return PN_E_STATE; }
    if (s->st == V_NONE) { r->err = PN_ERR_NO_MEDIA; return PN_E_UNSUPPORTED; }
    if (pn_xfer_busy(c)) return PN_E_AGAIN;
    pn_r_fs_format_t a = { .op_id = pn_op_new(c) };
    r->rsp = pn_r_fs_format_enc(&a);
    fsm_ask_format(s, a.op_id, false);
    return PN_OK;
}

static int op_usb(pn_core_t *c, void *st, pn_rpc_t *r)
{
    fsman_t *s = st; pn_q_usb_drive_t q; const pn_port_t *p = pn_port(c); const char *w;
    PN_DEC(r, usb_drive, &q);
    pn_r_usb_drive_t a = { 0 };
    if (q.on) {
        if (!pn_has(c, PN_CAP_USB_DRIVE)) return PN_E_UNSUPPORTED;
        if (s->st != V_USB) {
            if ((w = fsm_guard(s)) != NULL) { r->err = w; return PN_E_STATE; }
            if (!fsm_ok(c)) { r->err = fsm_wire(c); return PN_E_STATE; }
            if (pn_xfer_busy(c)) return PN_E_AGAIN;
        }
    }
    a.op_id = pn_op_new(c);
    r->rsp = pn_r_usb_drive_enc(&a);
    if (!q.on) { fsm_usb_end(s); pn_op_done(c, a.op_id, PN_OP_USB_DRIVE, PN_OK, NULL); }
    else if (s->st == V_USB) pn_op_done(c, a.op_id, PN_OP_USB_DRIVE, PN_OK, "已经交给电脑");
    else if (!p->sys->usb_attached(p->ctx)) pn_op_done(c, a.op_id, PN_OP_USB_DRIVE, PN_E_STATE, "先用数据线把背夹接到电脑上");
    else fsm_ask_usb(s, a.op_id);
    return PN_OK;
}

/* 传文件时来问路径。名字只许字母、数字、点、横线，拼不出别的目录 */
static int res_file(void *st, bool log, const char *id, const char *file, pn_xfer_file_t *out)
{
    fsman_t *s = st;
    const char *name = file && file[0] ? file : id;
    if (!fsm_name_ok(name)) return PN_E_ARG;
    memset(out, 0, sizeof *out); out->vol = PN_VOL_SD;
    PN_FMT(out->path, "%s/%s", log ? "log" : "export", name);
    for (int i = 0; i < s->dir[log].n; i++) if (!strcmp(s->dir[log].f[i].name, name)) out->size = s->dir[log].f[i].bytes;
    return PN_OK;
}
static int res_export(pn_core_t *c, void *st, const char *id, const char *file, pn_xfer_file_t *out) { (void)c; return res_file(st, false, id, file, out); }
static int res_log(pn_core_t *c, void *st, const char *id, const char *file, pn_xfer_file_t *out) { (void)c; return res_file(st, true, id, file, out); }

void fsp_init(fsman_t *s)
{
    pn_core_t *c = s->c;
    pn_rpc_on(c, PN_OP_FS_STAT, op_stat, s); pn_rpc_on(c, PN_OP_FS_LIST, op_list, s); pn_rpc_on(c, PN_OP_FS_REMOVE, op_remove, s);
    pn_rpc_on(c, PN_OP_FS_RESTORE, op_restore, s); pn_rpc_on(c, PN_OP_FS_CLEAN, op_clean, s); pn_rpc_on(c, PN_OP_FS_CHECK, op_check, s);
    pn_rpc_on(c, PN_OP_FS_FORMAT, op_format, s); pn_rpc_on(c, PN_OP_USB_DRIVE, op_usb, s);
    pn_xfer_on(c, PNE_XFER_SRC_EXPORT, res_export, s); pn_xfer_on(c, PNE_XFER_SRC_LOG, res_log, s);
}
