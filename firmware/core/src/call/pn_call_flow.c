/*
 * pn_call_flow.c —— 一通电话走到哪一步。
 * 状态只在这里换。换完叫 pn_call_sync：屏、灯、振动、对外的通知都从状态重新算，不会漏关哪一样。
 */
#define PN_TAG "call"
#include "pn_call_i.h"

static void on_st(pn_core_t *c, void *arg);

/* ==================== 能不能管 ==================== */

bool pn_call_ready(pn_core_t *c) { return pn_bound(c) && !pn_onboarding(c) && !pn_wiping(c); }
bool pn_call_is(const one_t *k, const char *id) { return id[0] && (!strcmp(k->id, id) || !strcmp(k->alt, id)); }

/* 这几样占着屏的时候盖不上去，等它们完了再翻出来。给对方看的名片、推送卡、没电提示都让来电：它只响几十秒 */
static bool blocked(pn_core_t *c)
{
    const pn_page_t p = pn_page(c);
    return pn_diag_on(c) || pn_ota_on(c) || p == PN_PG_BOOT || p == PN_PG_PAIR || p == PN_PG_DOWN || p == PN_PG_DIAG || p == PN_PG_OTA;
}

/* 编号和记录的编号一个写法（docs/07 第 16 节），存的时候直接拿来用，两端不会各存一条 */
void pn_call_new(pn_core_t *c, one_t *k, int64_t t0)
{
    const pn_port_t *p = pn_port(c); const int64_t e = pn_epoch(c); uint8_t h[2];
    memset(k, 0, sizeof *k);
    p->crypto->random(p->ctx, h, sizeof h);
    k->t0 = t0;
    if (e) {
        const int64_t at = e - (pn_now(c) - t0); pn_tm_t m;
        k->start = at / 1000;
        pn_tm(at, pn_tz(c), &m);
        PN_FMT(k->id, "p%02d%02d%02d-%02d%02d-%02x%02x", m.year % 100, m.mon, m.day, m.hour, m.min, h[0], h[1]);
    } else PN_FMT(k->id, "p0-%u-%02x%02x", (unsigned)pn_boot_id(c), h[0], h[1]);
}

/* ==================== 对外的样子 ==================== */

static void on_tick(pn_core_t *c, void *arg)
{
    call_t *s = arg; const int64_t now = pn_now(c);
    if (s->alert_end && now >= s->alert_end) s->alert_end = 0;                          /* 没按：手机那头会记一条紧急回电 */
    if (s->opts_end && now >= s->opts_end) { s->opts_end = 0; s->n_opts = 0; }
    if (s->mic.on && pn_voice_ms(c, s->mic.h) >= SPEAK_MS) pn_call_ai_key(c, s, PN_G_AI_UP, SPEAK_MS);      /* 说得太久：到这儿为止，先发出去 */
    pn_call_sync(c, s);
}

static void lamp(pn_core_t *c, call_t *s, pn_led_t l, pn_led_mode_t m)
{
    if (s->lamp[l] == m) return;
    s->lamp[l] = (uint8_t)m;
    pn_led(c, "call", l, m);
}

static bool felt(pn_core_t *c) { const pn_m_settings_t *g = pn_set(c); return g->haptic && pn_set_call(c)->vibrate && !g->dnd && !pn_is_night(c); }

void pn_call_sync(pn_core_t *c, call_t *s)
{
    const one_t *k = &s->cur.k; const uint8_t st = s->st;
    const bool here = pn_page(c) == PN_PG_CALL, ring = st == CS_RING && s->shown && !s->hush;
    const bool on = pn_call_live(s) && (!pn_call_blind(s) || s->lis.on);                /* iPhone 接起来以后不知道什么时候挂：不占着，录音、睡眠、推送照常 */
    const bool talk = st == CS_OWNER && !k->demo && (k->via == PNE_CALL_BACKEND_PHONE || k->via == PNE_CALL_BACKEND_RELAY);
    const bool keep = here && (st == CS_RING || st == CS_GONE || st == CS_HANDOFF || ((st == CS_AI || s->lis.on) && !pn_batt_low(c)));
    const bool count = s->hand_end || s->alert_end || s->opts_end || s->lis.ask_end || s->mic.on;
    const uint32_t every = !here ? 0 : count ? TICK_MS : pn_call_live(s) ? 1000 : 0;

    if (on != s->on) { s->on = on; pn_bus(c, PN_BUS_CALL, on, NULL); }
    if (talk != s->talk) { s->talk = talk; pn_bus(c, PN_BUS_CALL_TALK, talk, NULL); }
    if (ring != s->buzz) {
        s->buzz = ring;
        pn_fx(c, ring ? PN_HAP_RING : PN_HAP_NONE);
        if (ring && !s->buzzed && felt(c)) { s->buzzed = true; pn_trace(c, PN_T_RING_BUZZ, true, 0, 0); }
    }
    lamp(c, s, PN_LED_LEFT, ring ? PN_LED_RING : st == CS_AI ? PN_LED_ON : PN_LED_OFF);
    lamp(c, s, PN_LED_RIGHT, ring ? PN_LED_RING : PN_LED_OFF);
    lamp(c, s, PN_LED_REC, s->lis.on ? PN_LED_ON : PN_LED_OFF);                          /* 麦开着就要看得见，和录音一个规矩 */
    if (keep != s->keep) { s->keep = keep; pn_keep_on(c, "call", keep); }
    if (every != s->every) {
        s->every = every;
        if (every) pn_timer_every(c, &s->t_tick, every, on_tick, s); else pn_timer_stop(c, &s->t_tick);
    }
    pn_touch_page(c, PN_PG_CALL);
}

/* 「来电弹屏」关着就不打扰。模拟来电是他自己在手机上点的，照出 */
bool pn_call_show(pn_core_t *c, call_t *s)
{
    s->want = false;
    if (!s->st || !(pn_set_call(c)->popup || s->cur.k.demo)) return false;
    if (blocked(c)) { s->want = true; return false; }
    if (pn_page(c) != PN_PG_CALL) pn_go(c, PN_PG_CALL, NULL); else if (pn_ov(c)) pn_ov_close(c);
    if (pn_page(c) != PN_PG_CALL) return false;                                         /* 正在关机 */
    s->up = s->shown = true;
    s->guard = pn_now(c) + GUARD_MS;
    pn_wake(c, "call");
    return true;
}

/* ==================== 埋点 ==================== */

static void ring_over(pn_core_t *c, call_t *s, int how)
{
    if (!s->rung) return;
    s->rung = false;
    pn_trace(c, PN_T_RING_END, true, how, (int32_t)((pn_now(c) - s->cur.k.t0) / 1000));
}

static void take(pn_core_t *c, call_t *s, int how)
{
    if (!s->cur.k.demo || s->taken) return;
    s->taken = true;
    pn_trace(c, PN_T_CALL_TAKE, true, how, 0);
}

/* ==================== 开始 ==================== */

static void settle_down(pn_core_t *c, call_t *s)                                        /* 不再响了：倒数、问到一半的都作废 */
{
    pn_call_ask_drop(c, s);
    pn_call_count(c, s, 0);
    s->alert_end = s->opts_end = 0; s->n_opts = 0;
    s->said[0] = 0;
}

one_t *pn_call_bury(call_t *s, const one_t *k)
{
    memmove(&s->past[1], &s->past[0], sizeof s->past - sizeof s->past[0]);
    s->past[0] = *k;
    return &s->past[0];
}

static void reset(pn_core_t *c, call_t *s)
{
    pn_timer_stop(c, &s->t_st); pn_timer_stop(c, &s->t_hand); pn_timer_stop(c, &s->t_said);
    pn_call_ask_drop(c, s);
    memset(&s->cur, 0, sizeof s->cur);
    s->st = CS_NONE;
    s->shown = s->want = s->hush = s->rung = s->buzzed = s->named = s->taken = s->chose = s->spk = s->shut = s->thinking = s->has_sum = false;
    s->hand_end = s->alert_end = s->opts_end = 0;
    s->said[0] = s->reason[0] = 0;
    s->n_opts = s->n_line = 0;
}

void pn_call_shelve(pn_core_t *c, call_t *s)
{
    one_t *k = &s->cur.k;
    if (!s->st) return;
    pn_call_mic_off(c, s); pn_call_listen_off(c, s);
    if (s->st != CS_END) {                                                              /* 没走到头就被顶掉：iPhone 上接了的、刚没声的、演示 */
        k->end = pn_now(c);
        k->out = pn_call_blind(s) ? OUT_OWNER : s->st == CS_GONE ? OUT_GUESS : OUT_NONE;
        ring_over(c, s, 5);
        if (k->out == OUT_GUESS) pn_call_settle(c, s, k, false);
    } else pn_call_settle(c, s, k, true);
    pn_call_bury(s, k);
    reset(c, s);
    pn_call_sync(c, s);
}

void pn_call_begin(pn_core_t *c, call_t *s, const slot_t *a)
{
    pn_call_shelve(c, s);
    pn_timer_stop(c, &s->t_leave);
    s->cur = *a;
}

/* since：从哪一刻算「知道有来电」。排队等着的那一通轮到时从现在算 */
static void ring_in(pn_core_t *c, call_t *s, int64_t since)
{
    const one_t *k = &s->cur.k; const int64_t now = pn_now(c);
    s->st = CS_RING; s->rung = true;
    pn_trace(c, PN_T_RING_IN, true, k->demo ? 3 : k->via == PNE_CALL_BACKEND_ANCS ? 1 : 2, 0);
    if (k->demo) pn_trace(c, PN_T_CALL_RING, true, 0, 0);
    pn_timer_start(c, &s->t_st, (uint32_t)PN_CLAMP(k->t0 + RING_MS - now, 1, RING_MS), on_st, s);
    const bool up = pn_call_show(c, s);
    pn_trace(c, PN_T_RING_SHOW, true, (int32_t)PN_CLAMP(now - since, 0, RING_MS), !up);  /* b = 1：按设置没亮屏，或者这一刻不能盖 */
    if (k->name[0] || k->no[0]) { s->named = true; pn_trace(c, PN_T_RING_NAME, true, 0, 0); }
    pn_call_tell(c, k, PNE_CALL_PHASE_RINGING, PNE_CALL_REASON_NONE);
    pn_call_sync(c, s);
}

/* 他刚按了「我来接」，或者是云端那个号码打来的：这一通是转回来给他的（05 §4.3 时序二） */
static bool handed_back(pn_core_t *c, const call_t *s)
{
    const char *no = pn_set_call(c)->relay_no;
    return s->st == CS_AI && s->cur.k.via == PNE_CALL_BACKEND_RELAY && !s->cur.k.demo
        && (s->ask.cmd == PNE_CALL_CMD_TAKEOVER || (no[0] && pn_call_same_no(s->wait.k.no, no)));
}

/* 又来的那一通：来了、或者刚知道是谁。一次只管一通，不倒数，不盖住现在这通（05 §4.14） */
void pn_call_wait_who(pn_core_t *c, call_t *s)
{
    char who[PN_S_NAME], t[PN_S_HEAD];
    if (!s->waiting || s->xfer) return;
    if (handed_back(c, s)) {
        s->xfer = true;
        settle_down(c, s);
        pn_call_show(c, s);
        pn_call_sync(c, s);
        pn_fx(c, PN_HAP_URGENT);
        return;
    }
    pn_call_who(&s->wait.k, who, sizeof who, true);
    PN_FMT(t, "又来一通：%s", who);
    pn_call_say(c, s, PN_TONE_WARN, t);
}

void pn_call_ring(pn_core_t *c, call_t *s, const slot_t *a, int64_t since)
{
    if (pn_call_live(s)) {
        if (s->cur.k.demo && !a->k.demo) pn_call_cmd(c, &s->cur.k, PNE_CALL_CMD_HANGUP, NULL);       /* 真电话来了，演示让开 */
        else if (s->st != CS_GONE && !pn_call_blind(s)) {
            s->wait = *a; s->waiting = true; s->xfer = false;
            pn_call_wait_who(c, s);
            if (!s->xfer) pn_fx(c, PN_HAP_SOFT);
            return;
        }                                                                               /* iPhone 上又打进来一通，前一通多半讲完了（05 §4.3） */
    }
    pn_call_begin(c, s, a);
    ring_in(c, s, since);
}

void pn_call_wait_gone(pn_core_t *c, call_t *s)
{
    s->waiting = s->xfer = false;
    memset(&s->wait, 0, sizeof s->wait);
    pn_call_sync(c, s);
}

/* ==================== 往下走 ==================== */

/* 协议里的时刻是 Unix 秒，换成 pn_now 的时刻。没给、没对过时、给得离谱的都当成现在 */
static int64_t moment(pn_core_t *c, int64_t sec)
{
    const int64_t now = pn_now(c), e = pn_epoch(c), ago = e / 1000 - sec;
    return e && sec > 0 && ago > 0 && ago <= LONG_MS / 1000 ? now - ago * 1000 : now;
}

void pn_call_gone(pn_core_t *c, call_t *s)
{
    settle_down(c, s);
    s->st = CS_GONE;
    pn_timer_start(c, &s->t_st, GONE_MS, on_st, s);
    pn_call_sync(c, s);
}

void pn_call_handing(pn_core_t *c, call_t *s)
{
    if (s->st == CS_HANDOFF) return;
    ring_over(c, s, 4); take(c, s, s->chose ? 1 : 2);
    settle_down(c, s);
    s->st = CS_HANDOFF;
    pn_timer_start(c, &s->t_st, HAND_MS, on_st, s);
    pn_call_tell(c, &s->cur.k, PNE_CALL_PHASE_HANDOFF, PNE_CALL_REASON_NONE);
    pn_call_sync(c, s);
}

void pn_call_ai(pn_core_t *c, call_t *s, int64_t started)
{
    one_t *k = &s->cur.k;
    pn_timer_start(c, &s->t_st, AI_SILENT_MS, on_st, s);
    if (s->st == CS_AI) { pn_call_sync(c, s); return; }
    ring_over(c, s, 4); take(c, s, s->chose ? 1 : 2);
    settle_down(c, s);
    if (!k->demo) s->hand_fail = 0;
    k->talk = moment(c, started);
    s->st = CS_AI;
    if (pn_page(c) != PN_PG_CALL) pn_call_show(c, s);                                   /* 「已在手机上处理」收掉以后云端才接起来：再弹出来（05 §4.3） */
    pn_call_sync(c, s);
    pn_fx(c, PN_HAP_TICK);                                                              /* 放在最后：停振会把它一起停掉 */
}

void pn_call_owner(pn_core_t *c, call_t *s, int64_t started)
{
    one_t *k = &s->cur.k; const uint8_t was = s->st;
    if (was == CS_OWNER) { pn_call_sync(c, s); return; }
    ring_over(c, s, 1); take(c, s, 3);
    settle_down(c, s);
    if (was != CS_AI) k->talk = moment(c, started);                                     /* AI 转给本人的，从 AI 接起那一刻接着算 */
    s->st = CS_OWNER;
    if (pn_call_blind(s)) {                                                             /* 以后可能再没有消息了：现在就记下，也告诉手机 */
        pn_timer_start(c, &s->t_st, BLIND_MS, on_st, s);
        k->out = OUT_OWNER;
        pn_call_save(c, s, k, NULL);
        pn_call_tell(c, k, PNE_CALL_PHASE_OWNER, PNE_CALL_REASON_NONE);
    } else pn_timer_stop(c, &s->t_st);
    if (was == CS_AI) pn_call_say(c, s, PN_TONE_OK, "已转给你");
    pn_call_sync(c, s);
}

/* ==================== 几秒后转给 AI ==================== */

static void on_hand(pn_core_t *c, void *arg)
{
    call_t *s = arg;
    s->hand_end = 0;
    if (s->st != CS_RING) return;
    if (!s->cur.n.on) pn_call_ask_wait(c, s, PNE_CALL_CMD_HANDOFF);                     /* 手机自己会转，马上就有下文 */
    else if (pn_call_may_hand(c, s, true)) pn_call_hand(c, s);                          /* 倒数到了可条件变了（断网、关了）：就让它响着 */
    pn_call_sync(c, s);
}

void pn_call_count(pn_core_t *c, call_t *s, uint32_t ms)
{
    if (!ms) { s->hand_end = 0; pn_timer_stop(c, &s->t_hand); return; }
    ms = PN_MIN(ms, RING_MS);
    if (!s->hand_end || ms > s->hand_all) s->hand_all = ms;                             /* 环从满格走：中途改短了不跳回满格 */
    s->hand_end = pn_now(c) + ms;
    pn_timer_start(c, &s->t_hand, ms, on_hand, s);
}

/* ==================== 完了 ==================== */

/* 连着两次替他拒接了、AI 却没接起来：多半是运营商那头没开通。再试就是连着漏他的电话，先关掉（05 §4.14） */
static void shut(pn_core_t *c, call_t *s)
{
    pn_m_call_cfg_t g;
    s->hand_fail = 0; s->shut = true;
    if (!pn_set_call(c)->handoff_ok) return;
    memset(&g, 0, sizeof g);
    g.has = PN_M_CALL_CFG_HAS_HANDOFF_OK;
    pn_set_change(c, NULL, &g);
    PN_LOGW(c, "连着 %d 次没转成，先不转了", HAND_FAILS);
}

void pn_call_end(pn_core_t *c, call_t *s, uint8_t out, uint32_t ms)
{
    static const uint8_t HOW[OUT_N] = { [OUT_NONE] = 5, [OUT_MISSED] = 3, [OUT_REJECT] = 2, [OUT_GUESS] = 5, [OUT_NOHAND] = 4, [OUT_LOST] = 5, [OUT_BLANK] = 5, [OUT_OWNER] = 1, [OUT_AI] = 4 };
    one_t *k = &s->cur.k;
    k->end = pn_now(c); k->out = out;
    k->ms = PN_MIN(ms ? ms : k->talk ? (uint32_t)(k->end - k->talk) : 0, LONG_MS);
    k->sms = out == OUT_REJECT && s->ask.sms;
    ring_over(c, s, HOW[out]);
    pn_call_mic_off(c, s); pn_call_listen_off(c, s);
    settle_down(c, s);
    s->cur.n.on = false;
    s->st = CS_END;
    if (out == OUT_NOHAND && !k->demo && ++s->hand_fail >= HAND_FAILS) shut(c, s);
    pn_call_settle(c, s, k, false);
    if (s->waiting && !s->xfer) {                                                       /* 又来的那一通还在响：轮到它 */
        pn_call_begin(c, s, &s->wait);
        pn_call_wait_gone(c, s);
        ring_in(c, s, pn_now(c));
        return;
    }
    if (pn_page(c) != PN_PG_CALL) { pn_call_shelve(c, s); return; }                      /* 没在看：不为一句结果再弹一次 */
    pn_call_linger(c, s);
    pn_call_sync(c, s);
}

void pn_call_linger(pn_core_t *c, call_t *s) { pn_timer_start(c, &s->t_st, pn_call_stay(&s->cur.k), on_st, s); }

static void leave(pn_core_t *c, void *arg)
{
    call_t *s = arg;
    if (s->st || pn_page(c) != PN_PG_CALL) return;
    if (pn_ov(c)) pn_timer_start(c, &s->t_leave, LEAVE_MS, leave, s); else pn_back(c);
}

void pn_call_quit(pn_core_t *c, call_t *s) { pn_call_shelve(c, s); leave(c, s); }

/* 以为完了，其实没有：从完了的那几通里拿出来 */
void pn_call_take_back(pn_core_t *c, call_t *s, one_t *k, slot_t *a)
{
    memset(a, 0, sizeof *a);
    a->k = *k;
    a->k.out = OUT_NONE; a->k.end = 0;
    if (k == &s->cur.k) { reset(c, s); return; }
    memmove(k, k + 1, (size_t)(&s->past[PAST_N - 1] - k) * sizeof *k);
    memset(&s->past[PAST_N - 1], 0, sizeof *k);
}

static void on_st(pn_core_t *c, void *arg)
{
    call_t *s = arg;
    switch (s->st) {
    case CS_RING: pn_call_end(c, s, OUT_BLANK, 0); break;
    case CS_GONE: pn_call_end(c, s, OUT_GUESS, 0); break;
    case CS_HANDOFF: pn_call_end(c, s, OUT_NOHAND, 0); break;
    case CS_AI: pn_call_end(c, s, OUT_LOST, 0); break;
    case CS_OWNER: if (s->lis.on) pn_timer_start(c, &s->t_st, BLIND_MS, on_st, s); else pn_call_quit(c, s); break;
    case CS_END:
        if (s->mic.on) pn_timer_start(c, &s->t_st, OVER_MS, on_st, s);                  /* 正按着说 */
        else if (s->thinking) {
            s->thinking = false;
            pn_call_say(c, s, PN_TONE_WARN, "没整理出来，可以在手机上补");
            pn_timer_start(c, &s->t_st, OVER_MS, on_st, s);
        } else pn_call_quit(c, s);
        break;
    default: break;
    }
}

void pn_call_drop_all(pn_core_t *c, call_t *s)
{
    const pn_port_t *p = pn_port(c); const uint8_t ancs = s->ancs; const uint32_t no = s->ask_no;
    pn_call_mic_off(c, s);
    if (s->lis.on) { pn_voice_end(c, s->lis.h, true); s->lis.on = false; }
    if (s->ancs_on) p->radio->ancs_enable(p->ctx, false);
    reset(c, s);
    pn_call_sync(c, s);                                                                 /* 灯、振动、常亮、「通话中」都收掉 */
    pn_timer_stop(c, &s->t_lis); pn_timer_stop(c, &s->t_get); pn_timer_stop(c, &s->t_leave);
    memset(s, 0, sizeof *s);
    s->ancs = ancs; s->ask_no = no;                                                     /* 编号接着数：晚到的回音对不上，不会当成新的 */
    CALL_BLANK(&pn_model(c)->call);
}
