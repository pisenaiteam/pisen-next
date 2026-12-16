/*
 * pn_call_ask.c —— 用户按了什么：请谁办、办没办成、怎么说。
 *
 * iPhone 的来电由背夹按它的通知（能、不能两个动作），别的都推 call_cmd 请手机办。
 * 一次只问一件：没有下文以前同样的按钮是灰的，不会接连发两次。没办成就说清楚，绝不自动再试：
 * 再试的时候响着的可能已经是下一通，会误拒（05 §4.14）。
 */
#define PN_TAG "call"
#include "pn_call_i.h"

/* ==================== 能做什么 ==================== */

/* 现在响着、能接的那一通：平时是手上这通；AI 替他说着的时候，是云端转回来给本人的那一通 */
static const slot_t *ringing(const call_t *s) { return s->st == CS_AI && s->xfer ? &s->wait : &s->cur; }

/* 它有没有一条能按的 iPhone 通知 */
static const note_t *note(const call_t *s)
{
    const note_t *n = &ringing(s)->n;
    return n->on && (s->st == CS_RING || s->xfer) ? n : NULL;
}

/* 缺一样都不许替他拒接：拒了却没人接，这通就漏了。微信这类来电拒了不会转走；从云端号码打来的再转就绕圈；
 * 连上时已经在响的，不知道响了多久，只有他自己按才转（05 §4.3、§4.8） */
bool pn_call_may_hand(pn_core_t *c, const call_t *s, bool self)
{
    const one_t *k = &s->cur.k; const note_t *n = &s->cur.n; const pn_m_call_cfg_t *g = pn_set_call(c);
    return s->st == CS_RING && n->on && (n->acts & 2) && !(self && n->old) && g->handoff_ok && pn_linked(c) && k->told && (k->can & CAN_HAND)
        && pn_call_sys(k) && !(g->relay_no[0] && pn_call_same_no(k->no, g->relay_no));
}

uint16_t pn_call_can(pn_core_t *c, const call_t *s)
{
    const one_t *k = &s->cur.k; const note_t *n = note(s); const bool app = k->told && pn_linked(c), ancs = k->via == PNE_CALL_BACKEND_ANCS;
    uint16_t can = 0;
    switch (s->st) {
    case CS_RING:
        if (n) can = (n->acts & 1 ? CAN_ANSWER : 0) | (n->acts & 2 ? CAN_REJECT : 0) | (pn_call_may_hand(c, s, false) ? CAN_HAND : 0);
        else if (app) can = k->can & (CAN_ANSWER | CAN_REJECT | CAN_SMS | CAN_HAND);
        break;
    case CS_AI:
        if (s->xfer) can = n ? n->acts & 1 ? CAN_ANSWER : 0 : app ? s->wait.k.can & CAN_ANSWER : 0;
        else if (app) can = k->can & (CAN_HANGUP | CAN_TAKEOVER | CAN_SAY);
        break;
    case CS_OWNER:
        if (!ancs && app) can = k->can & (CAN_HANGUP | CAN_SPEAKER | CAN_LISTEN);
        if (!pn_call_can_listen(c)) can &= (uint16_t)~CAN_LISTEN; else if (ancs) can |= CAN_LISTEN;
        break;
    case CS_END: if (k->out == OUT_GUESS && pn_call_can_listen(c)) can = CAN_LISTEN; break;     /* 他在手机上接了：要旁听还来得及 */
    default: break;
    }
    return can;
}

/* ==================== 说一句 ==================== */

static void on_said(pn_core_t *c, void *arg) { call_t *s = arg; s->said[0] = 0; pn_touch_page(c, PN_PG_CALL); }

void pn_call_say(pn_core_t *c, call_t *s, uint8_t tone, const char *text)
{
    PN_COPY(s->said, text); s->said_tone = tone;
    pn_timer_start(c, &s->t_said, SAID_MS, on_said, s);
    pn_touch_page(c, PN_PG_CALL);
}

const char *pn_call_doing(const call_t *s)
{
    switch (s->ask.cmd) {
    case PNE_CALL_CMD_ANSWER: return "正在接听…";
    case PNE_CALL_CMD_REJECT: return "正在拒接…";
    case PNE_CALL_CMD_HANDOFF: return "正在转给 AI…";
    case PNE_CALL_CMD_HANGUP: return "正在挂断…";
    case PNE_CALL_CMD_TAKEOVER: return "正在转给你…";
    case PNE_CALL_CMD_SAY: return "正在告诉 AI…";
    default: return NULL;
    }
}

/* ==================== 问 ==================== */

static void fail(pn_core_t *c, call_t *s, int err, const char *why, int32_t raw);
static void act(pn_core_t *c, call_t *s);

void pn_call_ask_drop(pn_core_t *c, call_t *s) { memset(&s->ask, 0, sizeof s->ask); pn_timer_stop(c, &s->t_ask); }

static void on_ask(pn_core_t *c, void *arg)
{
    call_t *s = arg;
    if (s->ask.first) act(c, s);                                                        /* 一秒没回音：照样按，云端允许晚一点知道（05 §4.3） */
    else if (s->ask.ok) { pn_call_ask_drop(c, s); pn_call_sync(c, s); }                  /* 手机说办了，可这通没动静：按钮还给他 */
    else fail(c, s, PN_E_TIMEOUT, NULL, 0);
}

static void ask(pn_core_t *c, call_t *s, uint8_t cmd, uint32_t ms)
{
    pn_call_ask_drop(c, s);
    s->ask.cmd = cmd; s->ask.no = ++s->ask_no;
    s->said[0] = 0;
    pn_timer_start(c, &s->t_ask, ms, on_ask, s);
}

void pn_call_ask_wait(pn_core_t *c, call_t *s, uint8_t cmd) { ask(c, s, cmd, ASK_MS); s->ask.ok = true; }

static int push(pn_core_t *c, const one_t *k, uint8_t cmd, const char *arg, bool drop, pn_push_cb_t cb, void *u)
{
    pn_p_call_cmd_t m;
    memset(&m, 0, sizeof m);
    PN_COPY(m.call_id, k->id); m.cmd = cmd;
    if (arg && arg[0]) { PN_COPY(m.arg, arg); m.has |= PN_P_CALL_CMD_HAS_ARG; }
    if (drop) { m.drop = true; m.has |= PN_P_CALL_CMD_HAS_DROP; }
    return pn_push(c, pn_p_call_cmd_enc(&m), PN_P_CALL_CMD_FLAGS, cb, u);
}

int pn_call_cmd(pn_core_t *c, const one_t *k, uint8_t cmd, const char *arg) { return push(c, k, cmd, arg, false, NULL, NULL); }

/* 手机收到命令了（0），或者没收到。收到不等于办成：办成没有看 call_cmd_done 和新的阶段 */
static void acked(pn_core_t *c, void *arg, int err)
{
    call_t *s = pn_state(c, &pn_mod_call);
    if (!s->ask.cmd || s->ask.no != (uint32_t)(uintptr_t)arg) return;
    if (!s->ask.first) { if (err) fail(c, s, err, NULL, 0); return; }
    if (err == PN_E_LINK && s->ask.cmd == PNE_CALL_CMD_HANDOFF) fail(c, s, err, NULL, 0); else act(c, s);    /* 没网了还替他拒接，这通就没人接了 */
}

static void request(pn_core_t *c, call_t *s, uint8_t cmd, const char *arg, bool drop, uint32_t ms)
{
    ask(c, s, cmd, ms);
    const int r = push(c, cmd == PNE_CALL_CMD_ANSWER ? &ringing(s)->k : &s->cur.k, cmd, arg, drop, acked, (void *)(uintptr_t)s->ask.no);
    if (r) fail(c, s, r, NULL, 0); else pn_call_sync(c, s);
}

/* 按 iPhone 通知上的「能」或「不能」 */
static void act(pn_core_t *c, call_t *s)
{
    const pn_port_t *p = pn_port(c); const note_t *n = note(s);
    s->ask.first = false;
    const int r = n ? p->radio->ancs_act(p->ctx, n->uid, s->ask.cmd == PNE_CALL_CMD_ANSWER) : PN_E_NOTFOUND;
    if (r) { fail(c, s, r, NULL, 0); return; }
    pn_timer_start(c, &s->t_ask, ASK_MS, on_ask, s);
    pn_call_sync(c, s);
}

/* tell = 先告诉手机（它转告云端）再按。顺序反了，云端接到电话时还不知道是谁的（05 §4.3） */
static void press_note(pn_core_t *c, call_t *s, uint8_t cmd, bool tell, bool drop)
{
    ask(c, s, cmd, HAND_ACK_MS);
    s->ask.ancs = true; s->ask.first = tell;
    const int r = tell ? push(c, &s->cur.k, cmd, NULL, drop, acked, (void *)(uintptr_t)s->ask.no) : PN_OK;
    if (r && cmd == PNE_CALL_CMD_HANDOFF) fail(c, s, r, NULL, 0);
    else if (r || !tell) act(c, s);
    else pn_call_sync(c, s);
}

/* ==================== 办没办成 ==================== */

static bool of_ring(uint8_t cmd) { return cmd == PNE_CALL_CMD_ANSWER || cmd == PNE_CALL_CMD_REJECT || cmd == PNE_CALL_CMD_HANDOFF; }

static const char *sorry(uint8_t cmd, int err, const char *why)
{
    if (err == PN_E_LINK) return "手机没连上，请在手机上操作";
    if (why && !strcmp(why, "queue_full")) return "前面的还没说完";
    if (cmd == PNE_CALL_CMD_SAY) return "没说出去，再点一次";
    if (cmd == PNE_CALL_CMD_TAKEOVER && why && !strcmp(why, "no_answer")) return "你没接到，AI 接着替你说";
    if (cmd == PNE_CALL_CMD_HANDOFF) return "没转成，请在手机上操作";
    return "没成功，请在手机上操作";
}

static void fail(pn_core_t *c, call_t *s, int err, const char *why, int32_t raw)
{
    const uint8_t cmd = s->ask.cmd; const bool ancs = s->ask.ancs;
    if (s->rung && of_ring(cmd)) pn_trace(c, PN_T_RING_ACT, false, err, raw);
    PN_LOGW(c, "命令 %d 没办成：%s（%d）", cmd, pn_err_name(err), (int)raw);
    pn_call_ask_drop(c, s);
    s->chose = false;
    if (ancs && cmd != PNE_CALL_CMD_ANSWER) pn_call_tell(c, &s->cur.k, PNE_CALL_PHASE_RINGING, PNE_CALL_REASON_NONE);     /* 刚才说了要拒、要转，其实还在响 */
    pn_call_say(c, s, PN_TONE_WARN, sorry(cmd, err, why));
    pn_fx(c, PN_HAP_EDGE);
    pn_call_sync(c, s);
}

bool pn_call_ask_ancs(const call_t *s) { return s->ask.cmd && s->ask.ancs && !s->ask.first; }

void pn_call_acted(pn_core_t *c, call_t *s)
{
    const uint8_t cmd = s->ask.cmd;
    if (s->rung) pn_trace(c, PN_T_RING_ACT, true, 0, 0);
    pn_call_ask_drop(c, s);
    if (s->st == CS_AI) { pn_call_wait_gone(c, s); pn_call_owner(c, s, 0); return; }      /* 云端转回来的，接起来了 */
    switch (cmd) {
    case PNE_CALL_CMD_ANSWER: pn_call_owner(c, s, 0); break;
    case PNE_CALL_CMD_REJECT: pn_call_end(c, s, OUT_REJECT, 0); break;
    case PNE_CALL_CMD_HANDOFF: pn_call_handing(c, s); break;
    default: break;
    }
}

/* iPhone 回的错：0xA2 这条通知已经没了，0xA3 做不到；0xFFFF 是 C6 那头没办成 */
void pn_call_refused(pn_core_t *c, call_t *s, uint16_t err) { fail(c, s, err == 0xA2 ? PN_E_NOTFOUND : PN_E_STATE, NULL, err); }

void pn_call_cmd_done(pn_core_t *c, call_t *s, const pn_q_call_cmd_done_t *q)
{
    if (q->cmd == PNE_CALL_CMD_LISTEN && !q->ok && s->lis.on) {
        pn_call_listen_off(c, s);
        pn_call_say(c, s, PN_TONE_WARN, "手机没能打开旁听");
        pn_call_sync(c, s);
        return;
    }
    if (!s->ask.cmd || s->ask.cmd != q->cmd || s->ask.ancs) return;                      /* 早就不等了；iPhone 那两个动作只听 iPhone 的 */
    if (!q->ok) { fail(c, s, PN_E_STATE, q->err, 0); return; }
    if (s->rung && of_ring(q->cmd) && !s->ask.ok) pn_trace(c, PN_T_RING_ACT, true, 0, 0);
    switch (q->cmd) {
    case PNE_CALL_CMD_SAY: s->opts_end = 0; s->n_opts = 0; pn_call_ask_drop(c, s); break;
    case PNE_CALL_CMD_SPEAKER: s->spk = !s->spk; pn_call_ask_drop(c, s); break;
    default: s->ask.ok = true; pn_timer_start(c, &s->t_ask, ASK_MS, on_ask, s); break;   /* 接、拒、挂、转：等它报新阶段 */
    }
    pn_call_sync(c, s);
}

/* ==================== 按了什么 ==================== */

static void key(pn_core_t *c, call_t *s, int which) { if (s->rung) pn_trace(c, PN_T_RING_KEY, true, which, 0); }

static void reject(pn_core_t *c, call_t *s, const char *sms)
{
    key(c, s, 2);
    pn_call_count(c, s, 0);
    /* 开了遇忙转移以后，网络上没有真的「拒接」，会转去云端：先说一声，让 AI 只说一句就挂（05 §4.3 的 drop） */
    if (note(s)) { const bool tell = pn_call_may_hand(c, s, false); press_note(c, s, PNE_CALL_CMD_REJECT, tell, tell); return; }
    request(c, s, PNE_CALL_CMD_REJECT, sms, pn_set_call(c)->handoff_ok, ASK_MS);
    s->ask.sms = s->ask.cmd && sms;
}

void pn_call_hand(pn_core_t *c, call_t *s)
{
    pn_call_count(c, s, 0);
    if (note(s)) press_note(c, s, PNE_CALL_CMD_HANDOFF, true, false); else request(c, s, PNE_CALL_CMD_HANDOFF, NULL, false, ASK_MS);
}

static void dismiss(pn_core_t *c, call_t *s)
{
    if (s->st == CS_END) pn_call_quit(c, s);
    else if (pn_call_blind(s)) pn_call_end(c, s, OUT_OWNER, 0);                          /* 「讲完了」「结束了」 */
    else if (s->st == CS_AI && s->alert_end) {                                           /* 「让 AI 记下」 */
        s->alert_end = 0;
        pn_call_cmd(c, &s->cur.k, PNE_CALL_CMD_DISMISS, NULL);
        pn_call_sync(c, s);
    }
}

void pn_call_press(pn_core_t *c, call_t *s, const pn_intent_t *in)
{
    const uint16_t can = pn_call_can(c, s);
    if (pn_now(c) < s->guard) return;
    switch (in->type) {
    case PN_IN_CALL_DISMISS: dismiss(c, s); return;
    case PN_IN_CALL_TODO: pn_call_todos(c, s); return;
    case PN_IN_CALL_BACK: pn_call_back(c, s); return;
    case PN_IN_CALL_LISTEN: if (s->lis.on || can & CAN_LISTEN) pn_call_listen(c, s); return;
    default: break;
    }
    if (s->ask.cmd) return;                                                             /* 上一下还没有下文 */
    switch (in->type) {
    case PN_IN_CALL_ANSWER:
        if (!(can & CAN_ANSWER)) return;
        key(c, s, 1); pn_call_count(c, s, 0);
        if (note(s)) press_note(c, s, PNE_CALL_CMD_ANSWER, false, false); else request(c, s, PNE_CALL_CMD_ANSWER, NULL, false, ASK_MS);
        return;
    case PN_IN_CALL_REJECT: if (can & CAN_REJECT) reject(c, s, NULL); return;
    case PN_IN_CALL_HANDOFF: if (can & CAN_HAND) { key(c, s, 3); s->chose = true; pn_call_hand(c, s); } return;
    case PN_IN_CALL_HANGUP: if (can & CAN_HANGUP) request(c, s, PNE_CALL_CMD_HANGUP, NULL, false, ASK_MS); return;
    case PN_IN_CALL_TAKEOVER: if (can & CAN_TAKEOVER) { s->alert_end = 0; request(c, s, PNE_CALL_CMD_TAKEOVER, NULL, false, TAKE_MS); } return;
    case PN_IN_CALL_SPEAKER: if (can & CAN_SPEAKER) request(c, s, PNE_CALL_CMD_SPEAKER, s->spk ? "off" : "on", false, ASK_MS); return;
    case PN_IN_CALL_SAY:
        if (in->a < 0) return;
        if (s->st == CS_RING && can & CAN_SMS) { const char *t = pn_call_sms(c, in->a); if (t) reject(c, s, t); }
        else if (s->st == CS_AI && can & CAN_SAY && in->a < s->n_opts) request(c, s, PNE_CALL_CMD_SAY, s->opts[in->a], false, ASK_MS);
        return;
    default: return;
    }
}

/* 拒接时能带的三句。手机上没写过就用自带的 */
const char *pn_call_sms(pn_core_t *c, int i)
{
    static const char *const OWN[3] = { "我在开会，晚点回你。", "现在不方便，发信息说。", "马上到。" };
    const pn_m_call_cfg_t *g = pn_set_call(c);
    if (i < 0 || i >= (g->n_sms ? g->n_sms : 3)) return NULL;
    return !g->n_sms ? OWN[i] : g->sms[i][0] ? g->sms[i] : NULL;
}
