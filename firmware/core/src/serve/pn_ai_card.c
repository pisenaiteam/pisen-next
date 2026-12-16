/*
 * pn_ai_card.c —— 说话的结果卡：屏上写什么、两颗键和按钮、倒计时、撤销、自动做。
 *
 * 按钮的规矩：
 *   - 左键 = 第一颗，右键 = 收起。手机没给按钮就补一颗「好」。
 *   - 花钱、对外答应的事（叫车、取消、回复会议），AI 说完不算数，要再按一次；卡刚出来一秒内按的不认。
 *   - 问「取消这趟车？」时，左键落在「先不取消」上，和叫车弹层一样。
 *   - 撤没撤成以手机说的为准，送到了不等于撤掉了。
 */
#define PN_TAG "ai"
#include "pn_ai_i.h"
#include <string.h>

#define COUNT_MS 200            /* 倒计时多久刷一次 */
#define IDLE_MS  500            /* 不倒计时的卡：多久看一眼还在不在 */

static bool has_run(const pn_m_btn_t *b) { return (b->has & PN_M_BTN_HAS_RUN) && b->run != PNE_RUN_NONE; }
static bool has_do(const pn_m_btn_t *b) { return (b->has & PN_M_BTN_HAS_DO) && b->do_.type != PNE_ACTION_TYPE_NONE; }
static bool plain(const pn_m_btn_t *b) { return !has_run(b) && !has_do(b); }            /* 「好」「先不叫」：按了就是收起 */

/* ==================== 出卡 ==================== */

static void show(pn_core_t *c, ai_t *s, uint8_t phase, uint8_t tone, uint32_t ms)
{
    if (s->inl) { s->inl = false; pn_talk_voice(c, 0, NULL); }
    pn_timer_stop(c, &s->t_auto);
    s->st = AI_CARD; s->phase = phase; s->tone = tone;
    s->undoing = false; s->act_no = 0; s->saving = NULL; s->wait[0] = 0;
    s->shown_at = pn_now(c); s->guard_at = s->shown_at + PN_GUARD_MS; s->undo_to = 0;
    pn_ai_wait(c, s, ms, ms ? COUNT_MS : IDLE_MS);
    pn_ov_open(c, PN_OV_AI); pn_touch_ov(c, PN_OV_AI);
    pn_wake(c, "ai");
}

static void add(pn_q_ai_put_t *r, const char *label)
{
    pn_m_btn_t *b = &r->btns[r->n_btns++];
    memset(b, 0, sizeof *b);
    PN_COPY(b->label, label);
}

static void buttons(pn_q_ai_put_t *r)
{
    int n = 0, no = -1;
    bool cancel = false;
    for (int i = 0; i < r->n_btns; i++) if (r->btns[i].label[0]) { if (n != i) r->btns[n] = r->btns[i]; n++; }
    if (!(r->has & PN_Q_AI_PUT_HAS_LINK) || !r->link.label[0]) r->has &= ~PN_Q_AI_PUT_HAS_LINK;
    else if (!n) { r->btns[n++] = r->link; r->has &= ~PN_Q_AI_PUT_HAS_LINK; }           /* 没别的按钮，链接就当第一颗：「看日程」「好」 */
    r->n_btns = (uint8_t)n;
    if (!n || (n == 1 && !plain(&r->btns[0]))) add(r, r->phase == PNE_AI_PHASE_NEED_CONFIRM ? "先不办" : "好");
    for (int i = 0; i < r->n_btns; i++) {
        cancel |= has_run(&r->btns[i]) && r->btns[i].run == PNE_RUN_RIDE_CANCEL;
        if (no < 0 && plain(&r->btns[i])) no = i;
    }
    if (cancel && no > 0) { pn_m_btn_t t = r->btns[no]; memmove(&r->btns[1], &r->btns[0], (size_t)no * sizeof t); r->btns[0] = t; }
}

/* 换掉卡上的内容之前：原来那张还欠着「记录」的，先记上 */
static void keep_now(pn_core_t *c, ai_t *s)
{
    if (s->keep) pn_ai_keep(c, s, s->cur, &s->res);
    s->keep = false;
}

void pn_ai_say(pn_core_t *c, ai_t *s, uint8_t phase, uint32_t ms, const char *kicker, const char *head, const char *body)
{
    pn_q_ai_put_t *r = &s->res;
    keep_now(c, s);
    memset(r, 0, sizeof *r);
    r->phase = phase == PN_AI_FAIL ? PNE_AI_PHASE_FAIL : PNE_AI_PHASE_RESULT;
    PN_COPY(r->kicker, kicker); PN_COPY(r->head, head); PN_COPY(r->body, body);
    buttons(r);
    show(c, s, phase, phase == PN_AI_RESULT ? PN_TONE_ACCENT : phase == PN_AI_SHORT ? PN_TONE_T2 : PN_TONE_WARN, ms);
}

void pn_ai_note(pn_core_t *c, ai_t *s, int err, const char *body)
{
    if (!err) { pn_ai_say(c, s, PN_AI_RESULT, AI_CARD_MS, "会议备注", "已挂到会议时间点", body); return; }
    PN_LOGW(c, "备注没挂上：%s", pn_err_name(err));
    pn_ai_say(c, s, PN_AI_FAIL, AI_CARD_MS, "会议备注", err == PN_E_NOSPACE ? "标记满了，没挂上" : "没挂上", "录音里有这句，整理出来的文字里找得到。");
}

/* 在展开的对话里说的：答案由手机写进对话，不另出卡。要按键的、对话里放不下的才出 */
static bool pops(const pn_q_ai_put_t *q)
{
    if (q->phase == PNE_AI_PHASE_NEED_CONFIRM || q->undo || (q->has & PN_Q_AI_PUT_HAS_AUTO)) return true;
    if (q->phase == PNE_AI_PHASE_FAIL && !q->say[0]) return true;                       /* 什么都没听清的，手机不往对话里写 */
    for (int i = 0; i < q->n_btns; i++) if (q->btns[i].label[0] && !plain(&q->btns[i])) return true;
    return false;
}

/* 自动做的只许是「给他看」：亮名片、打开一条记录或待办。别的就算手机写了也不自动 */
static bool can_auto(const pn_q_ai_put_t *r)
{
    uint8_t t = r->auto_.type;
    return r->phase == PNE_AI_PHASE_RESULT && (r->has & PN_Q_AI_PUT_HAS_AUTO)
        && (t == PNE_ACTION_TYPE_BADGE || t == PNE_ACTION_TYPE_OPEN_REC || t == PNE_ACTION_TYPE_OPEN_TODO);
}

static void on_auto(pn_core_t *c, void *arg);

void pn_ai_put(pn_core_t *c, ai_t *s, bool first)
{
    if (s->inl && !pops(&s->in)) { pn_ai_leave(c, s); return; }
    keep_now(c, s);
    pn_q_ai_put_t *r = &s->res;
    *r = s->in;
    bool ask = r->phase == PNE_AI_PHASE_NEED_CONFIRM, fail = r->phase == PNE_AI_PHASE_FAIL;
    if (!r->kicker[0]) PN_COPY(r->kicker, ask ? "等你确认" : fail ? "没办成" : "");
    if (!r->head[0] && !r->body[0]) {
        PN_COPY(r->head, fail ? "没听清" : ask ? "要办吗" : "办好了");
        if (fail) PN_COPY(r->body, "可以说：叫车、比价、亮出名片、问日程。");
    }
    buttons(r);
    show(c, s, fail ? PN_AI_FAIL : PN_AI_RESULT, fail ? PN_TONE_WARN : PN_TONE_ACCENT, ask || r->keep ? 0 : r->undo ? AI_UNDO_MS : AI_CARD_MS);
    if (r->undo) s->undo_to = s->shown_at + AI_UNDO_MS;
    s->keep = first && r->undo && pn_ai_keeps(r) && !s->cur->kept;
    if (first && can_auto(r)) pn_timer_start(c, &s->t_auto, AI_AUTO_MS, on_auto, s);
}

/* ==================== 进「记录」 ==================== */

bool pn_ai_keeps(const pn_q_ai_put_t *q)
{
    return q->phase == PNE_AI_PHASE_RESULT && (q->has & PN_Q_AI_PUT_HAS_RECORD) && (q->record == PNE_REC_KIND_MEMO || q->record == PNE_REC_KIND_CHAT);
}

/* 手机自己也留一份，再靠「同一类、时间挨着、开头一样」把两份认成一条，所以这里的写法要和它一样（pn_brain 的 doer.dart） */
void pn_ai_keep(pn_core_t *c, ai_t *s, ask_t *a, const pn_q_ai_put_t *q)
{
    pn_m_rec_t *r = &s->u.rec;
    char text[PN_S_BODY];
    a->kept = true;
    memset(r, 0, sizeof *r);
    r->kind = q->record;
    if (q->record == PNE_REC_KIND_CHAT) {
        PN_COPY(r->title, q->say[0] ? q->say : q->head);
        PN_FMT(text, "%s%s%s", q->head, q->head[0] && q->body[0] ? "。" : "", q->body);
    } else {
        PN_COPY(r->title, q->head[0] ? q->head : q->say);
        PN_COPY(text, q->body[0] ? q->body : q->say);
    }
    r->start = a->b.at ? a->b.at : a->at / 1000;                /* b.at 是发给手机的那个时刻 */
    r->dur_ms = a->ms;
    r->state = PNE_REC_STATE_READY;
    r->audio = PNE_AUDIO_WHERE_NONE; r->has = PN_M_REC_HAS_AUDIO | PN_M_REC_HAS_LINE;
    PN_COPY(r->line, text);
    int e = pn_lib_add(c, r, text);
    if (e) PN_LOGE(c, "没留成记录：%s", pn_err_name(e));
}

/* ==================== 按下去 ==================== */

/* 换到别的画面去了（叫车、入会）就收场；交给手机了就等它；就地办完了关掉；没办起来就说一声，按钮留着 */
static void after(pn_core_t *c, ai_t *s, int r)
{
    pn_ai_tidy(c, s);
    if (!s->st) return;
    if (!r) { pn_ai_close(c, s); return; }
    if (r > 0) {
        s->act_no = r; s->undo_to = 0;
        pn_ai_wait(c, s, 0, IDLE_MS);
    } else {
        PN_COPY(s->res.body, r == PN_E_LINK ? "手机没连上，连上以后再按一次。" : r == PN_E_AGAIN || r == PN_E_NOMEM ? "没发出去，再按一次。" : "这里办不了，去手机上看看。");
        pn_fx(c, PN_HAP_EDGE);
    }
    pn_touch_ov(c, PN_OV_AI);
}

/* 说的是哪一件：按钮写明了就是它，没写就是说话时眼前那件。叫车、比价只认日程，待办的编号对它们没有用 */
static const char *which(const ask_t *a, const char *arg, bool trip)
{
    if (pn_id_ok(arg)) return arg;
    return a->b.event_id[0] ? a->b.event_id : trip ? NULL : pn_nz(a->b.todo_id);
}

/* 名片、叫车、比价在这边有自己的画面，其余交给 act：它分得清在背夹上办还是请手机办。返回负数 = 没办起来 */
static int do_action(pn_core_t *c, ai_t *s, const pn_m_action_t *m, const char *arg)
{
    const ask_t *a = s->cur;
    int r = 0;
    switch (m->type) {
    case PNE_ACTION_TYPE_BADGE: pn_badge_show(c, true); break;
    case PNE_ACTION_TYPE_RIDE:  pn_ride_open(c, NULL, which(a, arg, true)); break;
    case PNE_ACTION_TYPE_PRICE: pn_price_open(c, NULL, which(a, arg, true)); break;
    default: r = pn_act_run(c, m, which(a, arg, false)); break;
    }
    after(c, s, r);
    return r;
}

static void on_auto(pn_core_t *c, void *arg)
{
    ai_t *s = arg;
    pn_ai_tidy(c, s);
    if (s->st != AI_CARD || s->held) return;
    const pn_m_action_t m = s->res.auto_;                       /* 抄一份：办的时候卡就换掉了 */
    do_action(c, s, &m, m.arg);
}

static int do_run(pn_core_t *c, ai_t *s, const pn_m_btn_t *b)
{
    const ask_t *a = s->cur;
    int64_t seen = s->shown_at;
    bool asked = s->res.phase == PNE_AI_PHASE_NEED_CONFIRM;
    pn_serve_ctx_t x = pn_ride_ctx(c);
    bool same = b->arg[0] && !strcmp(x.act_id, b->arg);         /* 卡上说的就是现在这一单 */
    int r = 0;
    switch (b->run) {
    case PNE_RUN_RIDE_ORDER: case PNE_RUN_RIDE_OPEN:
        if (same) pn_ride_go(c, a->ck, seen, b->run == PNE_RUN_RIDE_ORDER); else pn_ride_open(c, NULL, which(a, "", true));
        break;
    case PNE_RUN_RIDE_CANCEL:   if (same) pn_ride_cancel(c, asked ? seen : 0); else pn_ride_open(c, NULL, NULL); break;
    case PNE_RUN_RIDE_ESTIMATE: pn_ride_open(c, NULL, which(a, b->arg, true)); break;
    case PNE_RUN_PRICE_QUERY: case PNE_RUN_PRICE_PICK: pn_price_open(c, NULL, which(a, b->arg, true)); break;
    default: r = pn_act_do(c, b->run, pn_nz(a->ck), which(a, b->arg, false), b->arg, true); break;
    }
    after(c, s, r);
    return r;
}

/* 会花钱、会让别人知道的 */
static bool grave(const pn_m_btn_t *b)
{
    if (!has_run(b)) return false;
    switch (b->run) {
    case PNE_RUN_RIDE_ORDER: case PNE_RUN_RIDE_OPEN: case PNE_RUN_RIDE_CANCEL: case PNE_RUN_PRICE_PICK:
    case PNE_RUN_DING_ACCEPT: case PNE_RUN_DING_DECLINE: case PNE_RUN_CALLBACK: return true;
    default: return false;
    }
}

static void press(pn_core_t *c, ai_t *s, const pn_m_btn_t *p)
{
    const pn_m_btn_t b = *p;                                    /* 抄一份：办的时候卡就换掉了 */
    ask_t *a = s->cur;
    bool asked = a->asking;
    if (plain(&b)) { pn_fx(c, PN_HAP_TICK); pn_ai_close(c, s); return; }
    if (s->act_no || s->undoing) { pn_fx(c, PN_HAP_EDGE); return; }                     /* 上一下还没办完 */
    if (pn_now(c) < s->guard_at && (grave(&b) || s->res.phase == PNE_AI_PHASE_NEED_CONFIRM)) { pn_fx(c, PN_HAP_EDGE); return; }
    pn_fx(c, PN_HAP_TICK);
    a->asking = false;                                          /* 先改：办的时候卡就收了，别被当成没按 */
    int r = has_do(&b) ? do_action(c, s, &b.do_, b.do_.arg[0] ? b.do_.arg : b.arg) : do_run(c, s, &b);
    if (r < 0) { a->asking = asked; return; }                   /* 没发出去，按钮还在：还是等他按 */
    if (!asked || !a->ck[0]) return;
    char t[PN_S_NAME];
    PN_FMT(t, "按了「%s」", b.label);
    pn_card_result(c, a->ck, t, false);                         /* 按了不等于办成：成了 act、叫车会再写一次，那时才算一件 */
}

void pn_ai_act(pn_core_t *c, ai_t *s, int no)
{
    const pn_act_t *a = s->st == AI_CARD && s->act_no && no == s->act_no ? pn_act_get(c, no) : NULL;
    if (!a || a->st == PNE_ACT_ST_ACCEPTED || a->st == PNE_ACT_ST_RUNNING) return;
    char kicker[PN_S_NAME];
    PN_COPY(kicker, s->res.kicker);
    const char *head;
    bool ok = true;
    switch (a->st) {
    case PNE_ACT_ST_HANDED_OFF:   head = "已在手机上打开"; break;
    case PNE_ACT_ST_NEED_PHONE:   head = "去手机上点一下"; break;
    case PNE_ACT_ST_NEED_CONFIRM: head = "要你再确认一次"; break;             /* 在哪儿确认，act 会写进主页对话 */
    case PNE_ACT_ST_SUBMITTED:    head = "已经提交，等结果"; break;
    case PNE_ACT_ST_SUCCESS:      head = "办好了"; break;
    default: head = a->waiting || a->st == PNE_ACT_ST_UNKNOWN ? "没收到结果" : "没办成"; ok = false; break;      /* waiting = 手机没说过话，是 act 自己判的 */
    }
    pn_ai_say(c, s, ok ? PN_AI_RESULT : PN_AI_FAIL, AI_CARD_MS, kicker, head, strcmp(a->text, head) ? a->text : "");      /* 手机没多说什么时，act 给的就是同一句 */
    pn_fx(c, ok ? PN_HAP_DONE : PN_HAP_EDGE);
}

/* ==================== 撤销 ==================== */

void pn_ai_undo_fail(pn_core_t *c, ai_t *s, const char *head, const char *body)
{
    s->undoing = false; s->undo_req[0] = 0;
    if (s->cur->ck[0]) pn_card_result(c, s->cur->ck, head, true);
    pn_ai_say(c, s, PN_AI_FAIL, AI_CARD_MS, "撤销", head, body);
    pn_fx(c, PN_HAP_EDGE);
}

static void undo_sent(pn_core_t *c, void *arg, int err)
{
    ai_t *s = pn_ai(c);
    if (!err || s->gen != (uint32_t)(uintptr_t)arg || !s->undo_req[0] || s->off || pn_wiping(c)) return;        /* 送到了就接着等它说撤没撤成 */
    if (s->undoing) { pn_ai_undo_fail(c, s, "没撤掉", "没送到手机，去手机上撤。"); return; }
    s->undo_req[0] = 0;                                         /* 卡已经关了，他还以为撤掉了 */
    pn_talk_add(c, PNE_TALK_WHO_SYS, "没撤掉", "刚才要撤销的那件没送到手机，去手机上撤。", NULL);
}

static void undo(pn_core_t *c, ai_t *s)
{
    if (s->undoing || !s->undo_to || pn_now(c) >= s->undo_to) { pn_fx(c, PN_HAP_EDGE); return; }
    pn_p_ai_undo_t u;
    memset(&u, 0, sizeof u);
    PN_COPY(u.req_id, s->cur->b.req_id); PN_COPY(s->undo_req, u.req_id);
    pn_timer_stop(c, &s->t_auto);
    s->undoing = true; s->undo_to = 0; s->gen++;
    pn_ai_wait(c, s, AI_THINK_MS, IDLE_MS);
    pn_fx(c, PN_HAP_TICK);
    pn_touch_ov(c, PN_OV_AI);
    int r = pn_push(c, pn_p_ai_undo_enc(&u), PN_P_AI_UNDO_FLAGS, undo_sent, (void *)(uintptr_t)s->gen);
    if (r < 0) undo_sent(c, (void *)(uintptr_t)s->gen, r);
}

void pn_ai_undone(pn_core_t *c, ai_t *s, bool mine)
{
    const pn_q_ai_put_t *q = &s->in;
    bool ok = q->phase == PNE_AI_PHASE_RESULT;
    if (ok && q->undo) return;                                  /* 撤之前就发出来的那一份 */
    if (!mine) { pn_talk_add(c, PNE_TALK_WHO_SYS, q->head, q->body, NULL); return; }    /* 卡已经关了，他还以为撤掉了。这句手机不写对话，得背夹说 */
    s->undoing = false;
    if (ok) s->keep = s->cur->asking = false;
    if (s->cur->ck[0]) pn_card_result(c, s->cur->ck, ok ? "已撤销" : "没撤掉", !ok);
    pn_ai_put(c, s, false);
    pn_fx(c, ok ? PN_HAP_DONE : PN_HAP_EDGE);
}

/* ==================== 键和手指 ==================== */

bool pn_ai_card_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms)
{
    ai_t *s = st;
    pn_ai_tidy(c, s);
    if (g == PN_G_LEFT && s->st == AI_CARD) { press(c, s, &s->res.btns[0]); return true; }      /* 还在听、还在想：没有能办的，nav 会振一下 */
    if (g == PN_G_RIGHT) { pn_fx(c, PN_HAP_TICK); pn_ai_close(c, s); return true; }
    return false;
}

bool pn_ai_card_intent(pn_core_t *c, void *st, const pn_intent_t *in)
{
    ai_t *s = st;
    if (pn_ov(c) != PN_OV_AI || (in->type != PN_IN_BTN && in->type != PN_IN_LINK && in->type != PN_IN_UNDO)) return false;
    pn_ai_tidy(c, s);
    bool card = s->st == AI_CARD;
    if (card && in->type == PN_IN_UNDO) undo(c, s);
    else if (card && in->type == PN_IN_LINK && (s->res.has & PN_Q_AI_PUT_HAS_LINK)) press(c, s, &s->res.link);
    else if (card && in->type == PN_IN_BTN && in->a >= 0 && in->a < s->res.n_btns) press(c, s, &s->res.btns[in->a]);
    else pn_fx(c, PN_HAP_EDGE);
    return true;
}

/* ==================== 画面 ==================== */

static void fill_card(pn_core_t *c, const ai_t *s, pn_ai_vm_t *v)
{
    const pn_q_ai_put_t *r = &s->res;
    int64_t now = pn_now(c);
    bool idle = !s->act_no && !s->undoing;
    v->phase = s->phase; v->tone = s->tone;
    PN_COPY(v->kicker, r->kicker); PN_COPY(v->head, r->head);
    PN_COPY(v->body, s->act_no ? "正在请手机办…" : s->undoing ? "正在撤销…" : r->body);
    if (r->has & PN_Q_AI_PUT_HAS_LINK) PN_COPY(v->link, r->link.label);
    for (int i = 0; i < r->n_btns; i++) {
        PN_COPY(v->btns[i].label, r->btns[i].label);
        v->btns[i].on = idle || plain(&r->btns[i]);
        v->btns[i].danger = has_run(&r->btns[i]) && r->btns[i].run == PNE_RUN_RIDE_CANCEL;
    }
    if (s->until && idle) v->left_permille = (uint16_t)PN_CLAMP((s->until - now) * 1000 / s->span, 1, 1000);
    v->can_undo = idle && s->undo_to && now < s->undo_to;
}

void pn_ai_fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov)
{
    const ai_t *s = st;
    pn_ai_vm_t *v = &m->ai;
    if (ov != PN_OV_AI) return;
    PN_BLANK(v);
    if (!s->st) return;
    v->note = s->cur->b.kind == PNE_VOICE_KIND_NOTE;
    PN_COPY(v->say, s->heard);
    switch (s->st) {
    case AI_LISTEN:
        v->phase = PN_AI_LISTEN; v->level = s->level;
        PN_COPY(v->title, v->note ? "会议备注 · 录音不停" : s->sent ? "AI 在听…" : "没连手机 · 先记下");
        break;
    case AI_THINK:
        v->phase = PN_AI_THINK;
        PN_COPY(v->title, s->saving ? "正在记下…" : s->wait[0] ? s->wait : "正在理解…");
        break;
    default: fill_card(c, s, v); break;
    }
}
