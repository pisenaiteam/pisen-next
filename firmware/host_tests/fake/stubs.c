/*
 * stubs.c —— 假服务。全是弱符号：真模块编进来就自动换成真的。
 * 只做「让别的模块测得起来」的最少行为，并把调用记在 f->sv 里。
 */
#include "fake.h"
#define W __attribute__((weak))
#define SV fake_sv_t *s = &fake_of(c)->sv

/* ==================== 模块占位：name 为空 = 不启用 ==================== */
#define NOMOD(n) W const pn_module_t n = { 0 };
NOMOD(pn_mod_conn) NOMOD(pn_mod_session) NOMOD(pn_mod_rpc) NOMOD(pn_mod_xfer) NOMOD(pn_mod_voice) NOMOD(pn_mod_lan)
NOMOD(pn_mod_bind) NOMOD(pn_mod_wipe) NOMOD(pn_mod_power) NOMOD(pn_mod_screen) NOMOD(pn_mod_fx) NOMOD(pn_mod_keys)
NOMOD(pn_mod_confirm) NOMOD(pn_mod_settings) NOMOD(pn_mod_state) NOMOD(pn_mod_net) NOMOD(pn_mod_trace) NOMOD(pn_mod_diag) NOMOD(pn_mod_ota)
NOMOD(pn_mod_fsman) NOMOD(pn_mod_reclib) NOMOD(pn_mod_rec) NOMOD(pn_mod_play) NOMOD(pn_mod_call) NOMOD(pn_mod_agenda)
NOMOD(pn_mod_card) NOMOD(pn_mod_act) NOMOD(pn_mod_ride) NOMOD(pn_mod_price) NOMOD(pn_mod_badge) NOMOD(pn_mod_ai) NOMOD(pn_mod_home)

/* 假的页面栈：只认最基本的几个意图 */
static bool nav_in(pn_core_t *c, void *st, const pn_intent_t *in)
{
    switch (in->type) {
    case PN_IN_GO: pn_go(c, (pn_page_t)in->a, in->s); return true;
    case PN_IN_BACK: pn_back(c); return true;
    case PN_IN_HOME: pn_home(c, PN_SHEET_MID); return true;
    case PN_IN_OV_CLOSE: pn_ov_close(c); return true;
    case PN_IN_SHEET: pn_sheet_set(c, (pn_sheet_t)in->a); return true;
    default: return false;
    }
}
static int nav_init(pn_core_t *c, void *st) { SV; if (!s->n_nav) { s->nav[0].p = PN_PG_HOME; s->n_nav = 1; } pn_model(c)->nav.page = s->nav[s->n_nav - 1].p; pn_touch_page(c, s->nav[s->n_nav - 1].p); return 0; }
W const pn_module_t pn_mod_nav = { .name = "nav(假)", .init = nav_init, .on_intent = nav_in };

static void show(pn_core_t *c)
{
    SV; pn_model_t *m = pn_model(c);
    m->nav.page = s->nav[s->n_nav - 1].p; m->nav.page_seq++;
    pn_touch_page(c, m->nav.page);
    pn_bus(c, PN_BUS_PAGE, m->nav.page, s->nav[s->n_nav - 1].arg);
}
W pn_page_t pn_page(pn_core_t *c) { SV; return s->n_nav ? s->nav[s->n_nav - 1].p : PN_PG_NONE; }
W pn_overlay_t pn_ov(pn_core_t *c) { return pn_model(c)->nav.ov; }
W const char *pn_page_arg(pn_core_t *c) { SV; return s->n_nav ? s->nav[s->n_nav - 1].arg : ""; }
W void pn_go(pn_core_t *c, pn_page_t p, const char *a) { SV; if (s->n_nav < 16) s->n_nav++; s->nav[s->n_nav - 1].p = p; PN_COPY(s->nav[s->n_nav - 1].arg, a); show(c); }
W void pn_replace(pn_core_t *c, pn_page_t p, const char *a) { SV; if (!s->n_nav) s->n_nav = 1; s->nav[s->n_nav - 1].p = p; PN_COPY(s->nav[s->n_nav - 1].arg, a); show(c); }
W void pn_back(pn_core_t *c) { SV; if (pn_ov(c)) { pn_ov_close(c); return; } if (s->n_nav > 1) { s->n_nav--; show(c); } }
W void pn_home(pn_core_t *c, pn_sheet_t sh) { SV; s->n_nav = 1; s->nav[0].p = PN_PG_HOME; s->nav[0].arg[0] = 0; s->sheet = sh; show(c); }
W void pn_ov_open(pn_core_t *c, pn_overlay_t ov) { pn_model_t *m = pn_model(c); if (m->nav.ov != ov) { m->nav.ov = ov; m->nav.ov_seq++; } pn_touch_ov(c, ov); }
W void pn_ov_close(pn_core_t *c) { pn_model_t *m = pn_model(c); if (m->nav.ov) { m->nav.ov = PN_OV_NONE; m->nav.ov_seq++; } }
W void pn_sheet_set(pn_core_t *c, pn_sheet_t v) { SV; s->sheet = v; pn_touch_page(c, PN_PG_HOME); }
W pn_sheet_t pn_sheet(pn_core_t *c) { SV; return s->sheet; }
W bool pn_can_popup(pn_core_t *c) { SV; return !s->no_popup; }
W bool pn_onboarding(pn_core_t *c) { SV; return s->onboarding; }
W void pn_pair_done(pn_core_t *c) { SV; s->n_pair_done++; pn_home(c, PN_SHEET_MID); }

W void pn_confirm(pn_core_t *c, const pn_confirm_t *q)
{
    SV; pn_confirm_t old = s->confirm; bool had = s->confirm_on;
    s->confirm = *q; s->confirm_on = true;
    PN_COPY(s->confirm_title, q->title); PN_COPY(s->confirm_body, q->body); PN_COPY(s->confirm_yes, q->yes);
    if (had && old.fn) old.fn(c, old.arg, false);
}
void fake_answer(fake_t *f, bool yes)
{
    fake_sv_t *s = &f->sv;
    if (!s->confirm_on) { fake_bad(f, "没有在等确认"); return; }
    s->confirm_on = false;
    if (s->confirm.fn) s->confirm.fn(f->c, s->confirm.arg, yes);
    fake_settle(f);
}

W void pn_notice(pn_core_t *c, const pn_notice_t *n) { SV; s->n_notice++; s->notice_on = true; s->notice = *n; PN_COPY(s->notice_title, n->title); PN_COPY(s->notice_body, n->body); s->notice.title = s->notice.body = s->notice.btn = NULL; pn_go(c, PN_PG_NOTICE, NULL); }
W void pn_notice_end(pn_core_t *c) { SV; if (s->notice_on) { s->notice_on = false; pn_back(c); } }

W pn_screen_t pn_screen(pn_core_t *c) { SV; return s->screen; }
W void pn_wake(pn_core_t *c, const char *why) { SV; s->n_wake++; if (s->screen != PN_SCR_ON) { s->screen = PN_SCR_ON; pn_bus(c, PN_BUS_SCREEN, PN_SCR_ON, NULL); } }
W void pn_sleep_now(pn_core_t *c) { SV; s->screen = PN_SCR_OFF; pn_bus(c, PN_BUS_SCREEN, PN_SCR_OFF, NULL); }
W void pn_keep_on(pn_core_t *c, const char *who, bool on) { SV; s->n_keep_on += on ? 1 : -1; }
W void pn_activity(pn_core_t *c) { SV; s->n_activity++; }
W void pn_fx(pn_core_t *c, pn_haptic_t h) { SV; s->fx[h]++; s->last_fx = h; }
W void pn_led(pn_core_t *c, const char *who, pn_led_t l, pn_led_mode_t m) { SV; s->led[l] = m; }

/* ==================== 电源 ==================== */
W int pn_batt(pn_core_t *c) { SV; return s->batt; }
W bool pn_ext_power(pn_core_t *c) { SV; return s->ext_power; }
W bool pn_batt_low(pn_core_t *c) { SV; return s->batt >= 0 && s->batt <= 15 && !s->ext_power; }          /* 没有回差，测回差用真的 */
W bool pn_batt_crit(pn_core_t *c) { SV; return s->batt >= 0 && s->batt <= 5 && !s->ext_power; }
W void pn_power_off(pn_core_t *c, pn_off_why_t w) { SV; s->n_off++; s->off_why = w; pn_bus(c, PN_BUS_POWER_OFF, w, NULL); }
W void pn_power_reboot(pn_core_t *c, const char *w) { SV; s->n_reboot++; }
W void pn_no_sleep(pn_core_t *c, const char *who, bool on) { SV; s->n_no_sleep += on ? 1 : -1; }
W void pn_settling(pn_core_t *c, const char *who, bool on) { SV; s->n_settling += on ? 1 : -1; if (s->n_settling < 0) fake_bad(fake_of(c), "pn_settling(%s) 关的次数比开的多", who); }
W bool pn_settled(pn_core_t *c) { SV; return s->n_settling == 0; }

/* ==================== 整机状态 ==================== */
W void pn_state_dirty(pn_core_t *c) { SV; s->n_state_dirty++; }
W void pn_state_fill(pn_core_t *c, pn_p_state_t *o) { memset(o, 0, sizeof *o); o->fs = *pn_fs(c); o->net = *pn_net(c); o->fw = *pn_fw(c); }
W void pn_state_revs(pn_core_t *c, pn_m_revs_t *o) { SV; o->cal = pn_cal_rev(c); o->todo = pn_todo_rev(c); o->set = s->set.rev; o->badge = pn_badge_rev(c); o->call = s->call.rev; }
W const pn_m_fw_t *pn_fw(pn_core_t *c) { SV; return &s->fw; }
W uint32_t pn_boot_id(pn_core_t *c) { return 7; }
W const pn_m_net_t *pn_net(pn_core_t *c) { SV; return &s->net; }
W int pn_net_rows(pn_core_t *c, pn_row_vm_t *r, int cap) { if (cap < 1) return 0; memset(r, 0, sizeof *r); r->kind = PN_ROW_NAV; r->icon = PN_IC_WIFI; PN_COPY(r->id, "PISEN-Office"); PN_COPY(r->title, "PISEN-Office"); return 1; }

/* ==================== 设置 ==================== */
W const pn_m_settings_t *pn_set(pn_core_t *c) { SV; return &s->set; }
W const pn_m_call_cfg_t *pn_set_call(pn_core_t *c) { SV; return &s->call; }
W void pn_set_change(pn_core_t *c, const pn_m_settings_t *p, const pn_m_call_cfg_t *k)
{
    SV;                                              /* 假的：认「有值」位，通过 JSON 合并 */
    if (p) { cJSON *a = pn_m_settings_enc(&s->set), *b = pn_m_settings_enc(p); for (cJSON *i = b->child; i; i = i->next) { cJSON_DeleteItemFromObject(a, i->string); cJSON_AddItemToObject(a, i->string, cJSON_Duplicate(i, 1)); } pn_m_settings_dec(a, &s->set); cJSON_Delete(a); cJSON_Delete(b); }
    if (k) { cJSON *a = pn_m_call_cfg_enc(&s->call), *b = pn_m_call_cfg_enc(k); for (cJSON *i = b->child; i; i = i->next) { cJSON_DeleteItemFromObject(a, i->string); cJSON_AddItemToObject(a, i->string, cJSON_Duplicate(i, 1)); } pn_m_call_cfg_dec(a, &s->call); cJSON_Delete(a); cJSON_Delete(b); }
    pn_bus(c, PN_BUS_SETTINGS, 0, NULL);
}
W bool pn_is_night(pn_core_t *c) { SV; return s->night; }
W bool pn_quiet(pn_core_t *c) { SV; return s->quiet || s->night || s->set.dnd || pn_rec_on(c) || pn_call_on(c); }

/* ==================== 操作和推送 ==================== */
W void pn_rpc_on(pn_core_t *c, pn_op_t op, pn_rpc_fn fn, void *st) { SV; if (s->op[op].fn) fake_bad(fake_of(c), "操作 %s 被注册了两次", PN_OPS[op].name); s->op[op].fn = fn; s->op[op].st = st; }
W void pn_rpc_finish(pn_core_t *c, uint32_t t, int err, cJSON *rsp)
{
    SV;
    for (int i = 0; i < 16; i++) if (s->later[i].used && s->later[i].token == t && !s->later[i].done) { s->later[i].done = true; s->later[i].err = err; s->later[i].rsp = rsp; return; }
    fake_bad(fake_of(c), "应答了一个不存在或已经应答过的请求 %u", (unsigned)t);
    cJSON_Delete(rsp);
}
/* 名字只能用 protocol.json 的 errors 里有的；和 link/ 里的真实现同一张表 */
W const char *pn_err_wire(int e)
{
    switch (e) {
    case PN_OK: return "ok";
    case PN_E_ARG: return "bad_field";
    case PN_E_NOTFOUND: return "not_found";
    case PN_E_AGAIN: case PN_E_EXIST: case PN_E_STATE: return "busy";
    case PN_E_NOSPACE: return "no_space";
    case PN_E_UNSUPPORTED: return "not_supported";
    case PN_E_IO: return "io";
    case PN_E_TOOBIG: return "too_big";
    case PN_E_TIMEOUT: return "timeout";
    case PN_E_CRC: return "bad_hash";
    case PN_E_SIG: return "bad_sig";
    case PN_E_CANCELLED: return "cancelled";
    default: return "internal";
    }
}
cJSON *fake_rpc(fake_t *f, const char *op, const char *json, const char **err)
{
    static char e[64]; fake_sv_t *s = &f->sv; pn_core_t *c = f->c;
    *err = e; PN_COPY(e, "ok");
    int k = pn_op_from(op);
    if (k < 0 || k >= PN_OP__N) { fake_bad(f, "没有这个操作：%s", op); PN_COPY(e, "not_supported"); return NULL; }
    if (!s->op[k].fn) { fake_bad(f, "操作 %s 没人注册", op); PN_COPY(e, "not_supported"); return NULL; }
    cJSON *q = json && *json ? cJSON_Parse(json) : cJSON_CreateObject();
    if (!q) { fake_bad(f, "测试里的 JSON 写错了：%s", json); PN_COPY(e, "bad_json"); return NULL; }
    pn_rpc_t r = { .op = (pn_op_t)k, .req = q, .token = ++s->next_token };
    int slot = (int)(r.token % 16);
    s->later[slot].token = r.token; s->later[slot].used = true; s->later[slot].done = false; s->later[slot].rsp = NULL;
    int n = s->op[k].fn(c, s->op[k].st, &r);
    cJSON_Delete(q);
    if (n == PN_RPC_LATER) {
        fake_settle(f);
        for (int i = 0; i < 600 && !s->later[slot].done; i++) fake_run(f, 100);
        if (!s->later[slot].done) { fake_bad(f, "%s 一直没有应答", op); PN_COPY(e, "timeout"); return NULL; }
        n = s->later[slot].err; r.rsp = s->later[slot].rsp; r.field = NULL; r.err = NULL;
    }
    s->later[slot].used = false;
    if (n != PN_OK) { if (r.err) PN_COPY(e, r.err); else if (n == PN_E_ARG && r.field) PN_FMT(e, "bad_field:%s", r.field); else PN_COPY(e, pn_err_wire(n)); cJSON_Delete(r.rsp); r.rsp = NULL; }
    fake_settle(f);
    return r.rsp;
}

W int pn_push(pn_core_t *c, cJSON *b, int flags, pn_push_cb_t cb, void *arg)
{
    SV;
    if (!s->linked && !(flags & PN_PUSH_KEEP)) { cJSON_Delete(b); return PN_E_LINK; }
    if (s->n_push >= (int)PN_ARRAY_LEN(s->push)) { fake_bad(fake_of(c), "推送太多"); cJSON_Delete(b); return PN_E_AGAIN; }
    s->push[s->n_push++] = (fake_push_t){ b, flags, cb, arg, false };
    return PN_OK;
}
W uint32_t pn_op_new(pn_core_t *c) { SV; return ++s->next_token; }
W void pn_op_done(pn_core_t *c, uint32_t id, pn_op_t op, int err, const char *text)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "type", "op_done"); cJSON_AddNumberToObject(o, "op_id", id); cJSON_AddStringToObject(o, "op", PN_OPS[op].name);
    cJSON_AddBoolToObject(o, "ok", err == PN_OK);
    if (err) cJSON_AddStringToObject(o, "err", pn_err_wire(err));
    if (text) cJSON_AddStringToObject(o, "text", text);
    pn_push(c, o, PN_PUSH_ACK, NULL, NULL);
}
W int pn_outbox_count(pn_core_t *c) { return 0; }
static int push_at(fake_t *f, const char *type, int nth)
{
    int n = fake_push_n(f, type), k = 0;
    if (nth < 0) nth += n;
    for (int i = 0; i < f->sv.n_push; i++) if (!strcmp(pn_js(f->sv.push[i].body, "type", ""), type) && k++ == nth) return i;
    return -1;
}
int fake_push_n(fake_t *f, const char *type) { int n = 0; for (int i = 0; i < f->sv.n_push; i++) if (!strcmp(pn_js(f->sv.push[i].body, "type", ""), type)) n++; return n; }
const cJSON *fake_push(fake_t *f, const char *type, int nth) { int i = push_at(f, type, nth); return i < 0 ? NULL : f->sv.push[i].body; }
void fake_push_ack(fake_t *f, const char *type, int nth, int err)
{
    int i = push_at(f, type, nth);
    if (i < 0) { fake_bad(f, "没有推送 %s 第 %d 条", type, nth); return; }
    fake_push_t *p = &f->sv.push[i];
    if (p->done) { fake_bad(f, "推送 %s 已经确认过了", type); return; }
    p->done = true;
    if (p->cb) p->cb(f->c, p->arg, err);
    fake_settle(f);
}
void fake_push_clear(fake_t *f) { for (int i = 0; i < f->sv.n_push; i++) cJSON_Delete(f->sv.push[i].body); f->sv.n_push = 0; }

/* ==================== 线路和身份 ==================== */
W bool pn_linked(pn_core_t *c) { SV; return s->linked; }
W bool pn_usb_session(pn_core_t *c) { SV; return s->usb; }
W int pn_link_platform(pn_core_t *c) { SV; return s->linked ? s->platform : 0; }
W void pn_link_kick(pn_core_t *c, const char *why) { SV; s->n_kick++; }
W int pn_bulk_send(pn_core_t *c, const uint8_t *d, size_t n)
{
    SV;
    if (!s->linked) return PN_E_LINK;
    if (s->room <= 0) return PN_E_AGAIN;
    s->room--;
    if (n > sizeof s->bulk[0].d) { fake_bad(fake_of(c), "一帧太长：%zu", n); return PN_E_TOOBIG; }
    int i = s->n_bulk++ % 64; s->bulk[i].n = n; memcpy(s->bulk[i].d, d, n);
    return PN_OK;
}
W size_t pn_bulk_max(pn_core_t *c) { return 509; }
W void pn_link_fast(pn_core_t *c, const char *who, bool on) { SV; s->n_fast += on ? 1 : -1; if (s->n_fast < 0) fake_bad(fake_of(c), "pn_link_fast(%s) 关的次数比开的多", who); }
W void pn_bulk_on(pn_core_t *c, uint8_t m, pn_bulk_rx_fn rx, pn_bulk_room_fn room, void *arg)
{
    SV; int i = m == PN_MAGIC_FILE;
    if (rx) { if (s->bulk_rx[i]) fake_bad(fake_of(c), "0x%02X 的收方登记了两次", m); s->bulk_rx[i] = rx; s->bulk_rx_arg[i] = arg; }
    if (room) { if (s->bulk_room[i]) fake_bad(fake_of(c), "0x%02X 的发方登记了两次", m); s->bulk_room[i] = room; s->bulk_room_arg[i] = arg; }
}
void fake_bulk_in(fake_t *f, uint8_t m, const pn_fhdr_t *h, const void *b, uint16_t n) { int i = m == PN_MAGIC_FILE; if (!f->sv.bulk_rx[i]) { fake_bad(f, "没人收这种帧"); return; } f->sv.bulk_rx[i](f->c, f->sv.bulk_rx_arg[i], h, b, n); fake_settle(f); }
void fake_bulk_room(fake_t *f, int n) { f->sv.room = n; for (int i = 0; i < 2; i++) if (f->sv.bulk_room[i]) f->sv.bulk_room[i](f->c, f->sv.bulk_room_arg[i]); fake_settle(f); }

/* ==================== 上行语音、文件收发 ==================== */
W int pn_voice_open(pn_core_t *c, pn_mic_use_t u) { SV; int h = (int)u; if (s->voice_fail) return s->voice_fail; if (s->voice[h].on) return PN_E_STATE; memset(&s->voice[h], 0, sizeof s->voice[h]); s->voice[h].on = true; s->voice[h].t0 = pn_now(c); s->n_voice_open++; return h; }
W int pn_voice_send(pn_core_t *c, int h, pn_p_ai_begin_t *b)
{
    SV;
    if (h <= 0 || h > 3 || !s->voice[h].on) return PN_E_STATE;
    if (!s->linked) return PN_E_LINK;
    b->stream = (uint8_t)(0x10 + h); b->at = pn_epoch(c) / 1000; s->voice[h].sent = true; PN_COPY(s->voice[h].req, b->req_id);
    return pn_push(c, pn_p_ai_begin_enc(b), PN_P_AI_BEGIN_FLAGS, NULL, NULL);
}
W int pn_voice_end(pn_core_t *c, int h, bool cancelled)
{
    SV;
    if (h <= 0 || h > 3 || !s->voice[h].on) return PN_E_STATE;
    pn_p_ai_end_t e = { .ms = (uint32_t)(pn_now(c) - s->voice[h].t0), .cancelled = cancelled };
    PN_COPY(e.req_id, s->voice[h].req);
    if (s->voice[h].sent) pn_push(c, pn_p_ai_end_enc(&e), PN_P_AI_END_FLAGS, NULL, NULL);
    s->voice[h].on = false; s->n_voice_end++; s->voice_cancelled = cancelled;
    return PN_OK;
}
W uint32_t pn_voice_ms(pn_core_t *c, int h) { SV; return h > 0 && h <= 3 && s->voice[h].on ? (uint32_t)(pn_now(c) - s->voice[h].t0) : 0; }
W int pn_voice_level(pn_core_t *c, int h) { return 40; }
static void voice_back(pn_core_t *c, pn_voice_done_fn done, void *arg, int err) { SV; if (s->voice_async) { s->voice_done = done; s->voice_arg = arg; } else if (done) done(c, arg, err); }
void fake_voice_done(fake_t *f, int err) { pn_voice_done_fn d = f->sv.voice_done; if (!d) { fake_bad(f, "没有在存或补发的语音"); return; } f->sv.voice_done = NULL; d(f->c, f->sv.voice_arg, err); fake_settle(f); }
W int pn_voice_save(pn_core_t *c, int h, const char *path, pn_voice_done_fn done, void *arg) { SV; if (h <= 0 || h > 3 || !s->voice[h].on) return PN_E_STATE; s->voice[h].on = false; s->n_voice_save++; PN_COPY(s->voice_path, path); voice_back(c, done, arg, s->voice_save_err); return PN_OK; }
W int pn_voice_replay(pn_core_t *c, const char *path, pn_p_ai_begin_t *b, pn_voice_done_fn done, void *arg) { SV; if (!s->linked) return PN_E_LINK; s->n_voice_replay++; PN_COPY(s->voice_path, path); pn_push(c, pn_p_ai_begin_enc(b), PN_P_AI_BEGIN_FLAGS, NULL, NULL); voice_back(c, done, arg, s->voice_replay_err); return PN_OK; }

W void pn_xfer_on(pn_core_t *c, uint8_t src, pn_xfer_res_fn fn, void *st) { SV; if (src >= 8) return; if (s->xfer_fn[src]) fake_bad(fake_of(c), "文件来源 %d 登记了两次", src); s->xfer_fn[src] = fn; s->xfer_st[src] = st; }
int fake_xfer_path(fake_t *f, uint8_t src, const char *id, const char *file, pn_xfer_file_t *out) { memset(out, 0, sizeof *out); if (src >= 8 || !f->sv.xfer_fn[src]) return PN_E_UNSUPPORTED; return f->sv.xfer_fn[src](f->c, f->sv.xfer_st[src], id, file, out); }
W bool pn_xfer_busy(pn_core_t *c) { SV; return s->xfer_busy; }
W void pn_xfer_stop_all(pn_core_t *c) { SV; s->n_xfer_stop++; }
W int pn_xfer_send_mem(pn_core_t *c, void *mem, uint32_t size, uint8_t *x) { SV; s->n_send_mem++; s->send_mem_size = size; if (x) *x = 9; pn_del(c, mem); return PN_OK; }
W int pn_xfer_recv(pn_core_t *c, uint32_t size, uint32_t off, pn_xfer_sink_fn sink, pn_xfer_gone_fn gone, void *arg, uint8_t *x) { SV; if (s->recv.on) return PN_E_AGAIN; s->recv.on = true; s->recv.size = size; s->recv.off = s->recv.committed = off; s->recv.sink = sink; s->recv.gone = gone; s->recv.arg = arg; if (x) *x = 7; return PN_OK; }
W void pn_xfer_commit(pn_core_t *c, uint8_t x, uint32_t off) { SV; s->recv.committed = off; }
W void pn_xfer_recv_end(pn_core_t *c, uint8_t x) { SV; s->recv.on = false; }
int fake_recv(fake_t *f, const uint8_t *d, uint16_t n) { fake_sv_t *s = &f->sv; if (!s->recv.on) return PN_E_STATE; uint32_t o = s->recv.off; s->recv.off += n; int r = s->recv.sink(f->c, s->recv.arg, o, d, n, s->recv.off >= s->recv.size); fake_settle(f); return r; }
void fake_recv_gone(fake_t *f, int err) { fake_sv_t *s = &f->sv; if (!s->recv.on) return; s->recv.on = false; if (s->recv.gone) s->recv.gone(f->c, s->recv.arg, err); fake_settle(f); }
W bool pn_session_nonces(pn_core_t *c, uint8_t a[16], uint8_t b[16]) { SV; if (!s->linked) return false; memset(a, 0xA1, 16); memset(b, 0xB2, 16); return true; }
W const pn_ident_t *pn_ident(pn_core_t *c) { SV; s->ident.bound = s->bound; return &s->ident; }
W bool pn_bound(pn_core_t *c) { SV; return s->bound; }
W void pn_dev_mac(pn_core_t *c, const void *m, size_t n, uint8_t out[32]) { static const uint8_t k[32] = { 7 }; pn_port(c)->crypto->hmac(pn_port(c)->ctx, k, 32, m, n, out); }
W void pn_bind_refresh_info(pn_core_t *c) { }
W int pn_wipe_start(pn_core_t *c, uint8_t why) { SV; s->n_wipe++; pn_bus(c, PN_BUS_WIPE, why, NULL); return PN_OK; }
W bool pn_wiping(pn_core_t *c) { SV; return s->wiping; }

/* ==================== 日程、待办 ==================== */
W const pn_m_event_t *pn_cal_find(pn_core_t *c, const char *id) { SV; for (int i = 0; i < s->n_ev; i++) if (!strcmp(s->ev[i].id, id ? id : "")) return &s->ev[i]; return NULL; }
W const pn_m_event_t *pn_cal_now(pn_core_t *c, int64_t at) { SV; for (int i = 0; i < s->n_ev; i++) if (!s->ev[i].all_day && s->ev[i].start <= at && at < s->ev[i].end) return &s->ev[i]; return NULL; }
W const pn_m_event_t *pn_cal_next(pn_core_t *c, int64_t at) { SV; const pn_m_event_t *b = NULL; for (int i = 0; i < s->n_ev; i++) if (!s->ev[i].all_day && s->ev[i].start > at && (!b || s->ev[i].start < b->start)) b = &s->ev[i]; return b; }
W int pn_cal_each(pn_core_t *c, int (*fn)(void *, const pn_m_event_t *), void *u) { SV; for (int i = 0; i < s->n_ev; i++) { int r = fn(u, &s->ev[i]); if (r) return r; } return 0; }
W uint32_t pn_cal_rev(pn_core_t *c) { SV; return s->cal_rev; }
W uint32_t pn_todo_rev(pn_core_t *c) { SV; return s->todo_rev; }
W const pn_m_todo_t *pn_todo_find(pn_core_t *c, const char *id) { SV; for (int i = 0; i < s->n_todo; i++) if (!strcmp(s->todo[i].id, id ? id : "")) return &s->todo[i]; return NULL; }
W int pn_todo_add(pn_core_t *c, pn_m_todo_t *t) { SV; if (s->n_todo >= 16) return PN_E_NOSPACE; if (!t->id[0]) pn_new_id(c, t->id, "td-"); s->todo[s->n_todo++] = *t; pn_bus(c, PN_BUS_AGENDA, 0, NULL); return PN_OK; }
static pn_m_todo_t *td(pn_core_t *c, const char *id) { return (pn_m_todo_t *)(uintptr_t)pn_todo_find(c, id); }
W int pn_todo_set_done(pn_core_t *c, const char *id, bool d) { pn_m_todo_t *t = td(c, id); if (!t) return PN_E_NOTFOUND; t->state = d ? PNE_TODO_STATE_DONE : PNE_TODO_STATE_OPEN; pn_bus(c, PN_BUS_AGENDA, 0, id); return PN_OK; }
W int pn_todo_snooze(pn_core_t *c, const char *id, int64_t u) { pn_m_todo_t *t = td(c, id); if (!t) return PN_E_NOTFOUND; t->snooze_until = u; t->has |= PN_M_TODO_HAS_SNOOZE_UNTIL; pn_bus(c, PN_BUS_AGENDA, 0, id); return PN_OK; }
W int pn_todo_delete(pn_core_t *c, const char *id) { pn_m_todo_t *t = td(c, id); if (!t) return PN_E_NOTFOUND; t->state = PNE_TODO_STATE_DELETED; pn_bus(c, PN_BUS_AGENDA, 0, id); return PN_OK; }
W const char *pn_agenda_open(pn_core_t *c) { SV; return s->agenda_open; }

/* ==================== 推送卡、办事 ==================== */
W int pn_card_count(pn_core_t *c) { SV; return s->n_card; }
W const pn_m_card_t *pn_card_top(pn_core_t *c) { SV; return s->n_card ? &s->card[0] : NULL; }
W const pn_m_card_t *pn_card_find(pn_core_t *c, const char *id) { SV; for (int i = 0; i < s->n_card; i++) if (!strcmp(s->card[i].id, id ? id : "")) return &s->card[i]; return NULL; }
W int pn_card_put(pn_core_t *c, const pn_m_card_t *k)
{
    SV;
    for (int i = 0; i < s->n_card; i++) if (!strcmp(s->card[i].id, k->id)) { s->card[i] = *k; return PN_OK; }
    if (s->n_card >= 24) return PN_E_NOSPACE;
    s->card[s->n_card++] = *k; pn_bus(c, PN_BUS_CARD, 0, k->id);
    return PN_OK;
}
W void pn_card_drop(pn_core_t *c, const char *id) { SV; for (int i = 0; i < s->n_card; i++) if (!strcmp(s->card[i].id, id)) { s->card[i] = s->card[--s->n_card]; pn_bus(c, PN_BUS_CARD, 0, id); return; } }
W int pn_card_answer(pn_core_t *c, const char *id, uint8_t key, uint8_t via, const char *chip) { SV; if (s->n_answer < 32) { PN_COPY(s->answer[s->n_answer].id, id); s->answer[s->n_answer].key = key; s->answer[s->n_answer].via = via; PN_COPY(s->answer[s->n_answer].chip, chip); s->n_answer++; } return PN_OK; }
W void pn_card_result(pn_core_t *c, const char *id, const char *t, bool counted) { SV; if (s->n_result < 32) { PN_COPY(s->result[s->n_result].id, id); PN_COPY(s->result[s->n_result].text, t); s->result[s->n_result++].counted = counted; } }
W int pn_card_done_today(pn_core_t *c) { SV; int n = 0; for (int i = 0; i < s->n_result; i++) n += s->result[i].counted; return n; }

W int pn_act_do(pn_core_t *c, uint8_t run, const char *card, const char *ref, const char *arg, bool confirmed)
{
    SV;
    if (!s->linked) return PN_E_LINK;
    if (s->n_act >= 32) return PN_E_AGAIN;
    int i = s->n_act++; pn_act_t *a = &s->act[i];
    memset(a, 0, sizeof *a);
    a->no = (uint32_t)i + 1; a->run = run; a->waiting = true; a->at = pn_now(c); pn_new_id(c, a->act_id, "ac-");
    PN_COPY(a->card_id, card); PN_COPY(a->ref, ref); s->act_confirmed[i] = confirmed; PN_COPY(s->act_arg[i], arg);
    return i + 1;
}
W const pn_act_t *pn_act_get(pn_core_t *c, int no) { SV; return no > 0 && no <= s->n_act ? &s->act[no - 1] : NULL; }
W int pn_act_run(pn_core_t *c, const pn_m_action_t *a, const char *ref) { return pn_act_do(c, PNE_RUN_OPEN_PHONE, NULL, ref, a->arg, true); }

/* ==================== 叫车、比价、名片、说话 ==================== */
W const pn_m_ride_t *pn_ride(pn_core_t *c) { SV; return s->has_ride ? &s->ride : NULL; }
W bool pn_ride_line(pn_core_t *c, char *h, size_t hc, char *t, size_t tc, uint8_t *tone) { return false; }
W void pn_ride_open(pn_core_t *c, const char *card, const char *ev) { SV; s->n_ride_open++; PN_COPY(s->open_card, card); PN_COPY(s->open_event, ev); pn_ov_open(c, PN_OV_RIDE); }
W int pn_ride_chips(pn_core_t *c, char out[PN_MAX_CHIPS][PN_S_SHORT]) { return -1; }
W void pn_price_open(pn_core_t *c, const char *card, const char *ev) { SV; s->n_price_open++; PN_COPY(s->open_card, card); PN_COPY(s->open_event, ev); pn_ov_open(c, PN_OV_PRICE); }
W void pn_badge_show(pn_core_t *c, bool on) { if (on) pn_go(c, PN_PG_SHOWCARD, NULL); else pn_back(c); }
W bool pn_badge_ready(pn_core_t *c) { SV; return s->badge_ready; }
W uint32_t pn_badge_rev(pn_core_t *c) { SV; return s->badge_rev; }
W bool pn_ai_busy(pn_core_t *c) { SV; return s->ai_busy; }
W void pn_ai_key(pn_core_t *c, pn_gesture_t g, uint32_t ms) { SV; s->n_ai_key++; s->last_ai_key = g; }
W void pn_ai_resume(pn_core_t *c, const char *id, bool yes) { SV; s->n_ai_resume++; s->ai_resume_yes = yes; }
W void pn_talk_voice(pn_core_t *c, uint8_t v, const char *heard) { SV; s->talk_voice = v; PN_COPY(s->talk_heard, heard); }
W void pn_talk_add(pn_core_t *c, uint8_t who, const char *h, const char *t, const pn_m_btn_t *l) { SV; if (s->n_talk < 64) { s->talk[s->n_talk].who = who; PN_COPY(s->talk[s->n_talk].head, h); PN_COPY(s->talk[s->n_talk].text, t); PN_COPY(s->talk[s->n_talk].link, l ? l->label : ""); s->n_talk++; } }
W int pn_play(pn_core_t *c, uint8_t k, pn_pkt_src_t src, void *arg) { SV; if (s->n_play < 32) s->play[s->n_play].kind = k; s->n_play++; s->play_src = src; s->play_arg = arg; s->playing = true; return s->n_play; }
W void pn_play_stop(pn_core_t *c) { SV; s->playing = false; }
W bool pn_playing(pn_core_t *c) { SV; return s->playing; }
W bool pn_call_on(pn_core_t *c) { SV; return s->call_on; }

/* ==================== 听记和文件 ==================== */
W bool pn_rec_on(pn_core_t *c) { SV; return s->rec_on; }
W const char *pn_rec_id(pn_core_t *c) { SV; return s->rec_on || !s->rec_idle || s->rec_tail ? s->rec_id : ""; }
W uint32_t pn_rec_ms(pn_core_t *c) { SV; return s->rec_on ? s->rec_ms : 0; }
W int pn_rec_start(pn_core_t *c, const char *t, const char *ev, uint8_t via) { SV; if (s->rec_on) return PN_E_STATE; s->n_rec_start++; PN_COPY(s->last_rec_title, t); PN_COPY(s->last_rec_event, ev); s->rec_on = true; s->rec_idle = false; PN_COPY(s->rec_id, "rc-fake"); pn_bus(c, PN_BUS_REC, 1, s->rec_id); return PN_OK; }
W int pn_rec_stop(pn_core_t *c, uint8_t why) { SV; if (!s->rec_on) return PN_E_STATE; s->n_rec_stop++; s->rec_why = why; s->rec_on = false; s->rec_idle = true; pn_bus(c, PN_BUS_REC, 0, s->rec_id); return PN_OK; }
W int pn_rec_mark(pn_core_t *c) { SV; if (!s->rec_on) return PN_E_STATE; s->n_marks++; return PN_OK; }
W int pn_rec_note(pn_core_t *c, uint32_t at, uint32_t d, const char *t) { SV; if (s->note_err) return s->note_err; if (!s->rec_on) return PN_E_STATE; s->n_marks++; if (s->n_note < 16) { s->note[s->n_note].at = at; s->note[s->n_note].dur = d; PN_COPY(s->note[s->n_note].text, t); s->n_note++; } return PN_OK; }
W bool pn_rec_idle(pn_core_t *c) { SV; return s->rec_idle; }
W void pn_rec_flush(pn_core_t *c) { SV; s->n_rec_flush++; }
W int pn_sd_job(pn_core_t *c, void (*work)(void *), void (*done)(void *), void *arg)
{
    SV; fake_t *f = fake_of(c);
    if (s->fs.st == PNE_FS_STATE_NONE) return PN_E_UNSUPPORTED;
    if (s->fs.st == PNE_FS_STATE_FAULT || s->fs.st == PNE_FS_STATE_USB) return PN_E_STATE;
    f->mounted[PN_VOL_SD] = true;                    /* 假的：直接算挂上了 */
    return pn_job(c, PN_LANE_SD, work, done, arg);
}
W void pn_sd_fault(pn_core_t *c, int err) { SV; s->n_sd_fault++; }
W int pn_lib_put(pn_core_t *c, const pn_m_rec_t *r)
{
    SV;
    for (int i = 0; i < s->n_rec; i++) if (!strcmp(s->rec[i].id, r->id)) { s->rec[i] = *r; pn_bus(c, PN_BUS_REC_CHANGED, 0, r->id); return PN_OK; }
    if (s->n_rec >= 16) return PN_E_NOSPACE;
    s->rec[s->n_rec++] = *r; pn_bus(c, PN_BUS_REC_CHANGED, 0, r->id);
    return PN_OK;
}
W int pn_lib_add(pn_core_t *c, pn_m_rec_t *r, const char *body) { SV; if (!r->id[0]) pn_new_id(c, r->id, "nt-"); PN_COPY(s->lib_body, body); return pn_lib_put(c, r); }
W int pn_lib_seg(pn_core_t *c, const char *id, const pn_m_segment_t *g) { SV; if (s->n_seg < 64) { PN_COPY(s->seg[s->n_seg].id, id); s->seg[s->n_seg].s = *g; } s->n_seg++; pn_bus(c, PN_BUS_REC_SEG, g->n, id); return PN_OK; }
W const pn_m_rec_t *pn_lib_last(pn_core_t *c, int kind) { SV; for (int i = s->n_rec - 1; i >= 0; i--) if (kind < 0 || s->rec[i].kind == kind) return &s->rec[i]; return NULL; }
W const pn_sum_t *pn_lib_sum(pn_core_t *c, const char *id) { SV; return s->has_sum ? &s->sum : NULL; }
W int pn_lib_todos_add(pn_core_t *c, const char *id) { SV; s->n_todos_add++; return s->has_sum ? s->sum.n_todos : 0; }
W const pn_m_rec_t *pn_lib_find(pn_core_t *c, const char *id) { SV; for (int i = 0; i < s->n_rec; i++) if (!strcmp(s->rec[i].id, id ? id : "")) return &s->rec[i]; return NULL; }
W const pn_m_fs_info_t *pn_fs(pn_core_t *c) { SV; return &s->fs; }
W bool pn_fs_can_rec(pn_core_t *c, char *why, size_t cap) { SV; bool ok = s->fs.st == PNE_FS_STATE_OK && s->fs.free_min > 5; if (why) pn_copy(why, ok ? "" : "存不下了", cap); return ok; }

/* ==================== 自检、埋点、升级 ==================== */
W bool pn_diag_on(pn_core_t *c) { SV; return s->diag_on; }
W void pn_trace(pn_core_t *c, uint16_t code, bool ok, int32_t a, int32_t b) { SV; if (s->n_trace < 1024) { s->trace[s->n_trace].code = code; s->trace[s->n_trace].ok = ok; s->trace[s->n_trace].a = a; s->trace[s->n_trace].b = b; } s->n_trace++; }
int fake_trace_n(fake_t *f, uint16_t code) { int n = 0; for (int i = 0; i < PN_MIN(f->sv.n_trace, 1024); i++) n += f->sv.trace[i].code == code; return n; }
W bool pn_ota_on(pn_core_t *c) { SV; return s->ota_on; }

/* ==================== 默认值 ==================== */
void fake_sv_init(fake_t *f)
{
    fake_sv_t *s = &f->sv;
    s->linked = true; s->bound = true; s->platform = PNE_PLATFORM_IOS; s->batt = 82; s->room = 1000000; s->screen = PN_SCR_ON; s->rec_idle = true;
    PN_COPY(s->ident.device_id, "PSN-4E1A-07C2"); PN_COPY(s->ident.acct, "138****6688"); PN_COPY(s->ident.phone, "iPhone 15 Pro"); s->ident.dev = true;
    s->fs = (pn_m_fs_info_t){ .st = PNE_FS_STATE_OK, .total = 468750, .free = 400000, .free_min = 1860 };
    s->set = (pn_m_settings_t){ .rev = 1, .bri = 70, .vol = 60, .call_vol = 70, .night_from = 22 * 60, .night_to = 8 * 60, .aod = true, .auto_off = true, .off_home_s = 15, .off_page_s = 30,
        .haptic = true, .say_reply = true, .rec_sync = true, .caption = true, .cloud_ok = true, .auto_clean = true, .push_join = true, .push_ride = true, .push_price = true, .push_todo = true, .join_before_min = 5 };
    PN_COPY(s->set.lang, "zh");
    s->cal_rev = 3; s->todo_rev = 4; s->badge_rev = 5; s->net.st = PNE_WIFI_ST_IDLE;
    PN_COPY(s->fw.p4, "1.0.0"); PN_COPY(s->fw.c6, "1.0.0"); PN_COPY(s->fw.res, "1"); PN_COPY(s->fw.core, "1.0.0");
    s->call = (pn_m_call_cfg_t){ .rev = 1, .popup = true, .vibrate = true, .answer_when = PNE_CALL_WHEN_BUSY, .answer_sec = 20, .vip_sec = 35, .disclose = true, .missed_todo = true };
}
