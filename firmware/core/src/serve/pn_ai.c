/*
 * pn_ai.c —— 按住 AI 键说话。流程在 docs/07 第 6 节。
 *
 *   按下      先开麦攒着，开头不丢
 *   按满半秒  出「在听」；手机连着就边收边发
 *   松开      太短丢掉；连着就等手机回话；没连就记下来，连上后先问再办（pn_ai_save.c）
 *   回话      出结果卡（pn_ai_card.c）
 *
 * 一句话从说完到有结果可能隔十几秒，这段时间里他可能又说了一句、关掉了卡、来了电话。
 * 所以每一句都有自己的账（ask_t）：屏上只显示最近那一句，别的晚到了只悄悄收尾（进记录、挂备注）。
 */
#define PN_TAG "ai"
#include "pn_ai_i.h"
#include "pn_diag_gen.h"
#include <string.h>

#define ARM_MS   500            /* 按到这时 keys 才叫我们「在听」。只用来算还能听多久 */
#define LEVEL_MS 100            /* 在听：音量多久刷一次 */
#define WATCH_MS 500            /* 在想：多久看一眼画面还在不在 */
#define HOLD_MS  300            /* 手指按着的时候卡先不收，过这么久再看 */

ai_t *pn_ai(pn_core_t *c) { return pn_state(c, &pn_mod_ai); }

/* ==================== 画面还在不在 ==================== */

static bool shown(pn_core_t *c, const ai_t *s)
{
    if (pn_screen(c) < PN_SCR_DIM) return false;
    return s->inl ? pn_page(c) == PN_PG_HOME && pn_sheet(c) == PN_SHEET_MAX && !pn_ov(c) : pn_ov(c) == PN_OV_AI;
}

static void mic_off(pn_core_t *c, ai_t *s)
{
    if (s->h) pn_voice_end(c, s->h, true);
    s->h = 0;
}

static void light(pn_core_t *c, ai_t *s, bool on)
{
    if (s->lit == on) return;
    s->lit = on;
    pn_keep_on(c, "ai", on);
}

void pn_ai_leave(pn_core_t *c, ai_t *s)
{
    if (s->st == AI_LISTEN) { mic_off(c, s); s->cur->dead = true; }
    if (s->keep && !s->undoing) pn_ai_keep(c, s, s->cur, &s->res);
    if (s->st == AI_CARD && s->cur->asking && s->cur->ck[0]) pn_card_result(c, s->cur->ck, "没确认，没办", false);       /* 之后在手机上按了，on_put 会再改 */
    pn_timer_stop(c, &s->t_end); pn_timer_stop(c, &s->t_tick); pn_timer_stop(c, &s->t_auto); pn_timer_stop(c, &s->t_lit);
    light(c, s, false);
    if (s->inl) pn_talk_voice(c, 0, NULL);
    s->st = AI_IDLE;
    s->inl = s->keep = s->undoing = false;
    s->act_no = 0; s->until = s->undo_to = 0; s->saving = NULL; s->wait[0] = 0;
}

void pn_ai_close(pn_core_t *c, ai_t *s)
{
    bool ours = !s->inl && pn_ov(c) == PN_OV_AI;
    pn_ai_leave(c, s);
    if (!ours) return;
    switch (s->under) {                                         /* 说话前开着的，还有东西可看就还回去 */
    case PN_OV_CARD: if (!pn_card_find(c, s->under_id)) break; pn_ov_open(c, PN_OV_CARD); return;
    case PN_OV_RIDE: pn_ride_back(c); return;
    case PN_OV_PRICE: pn_price_back(c); return;
    default: break;                                             /* 操作面板：话说完那一条多半已经改了，不再盖回去 */
    }
    pn_ov_close(c);
}

/* 弹层被换掉、换了页、熄了屏，没有哪个通知专门告诉我们，所以每次要用时自己看一眼 */
void pn_ai_tidy(pn_core_t *c, ai_t *s)
{
    if (!s->st || shown(c, s)) return;
    if (s->st == AI_LISTEN) pn_fx(c, PN_HAP_EDGE);              /* 还按着键说着：让他知道这句没有了 */
    pn_ai_leave(c, s);
}

/* ==================== 这一句 ==================== */

ask_t *pn_ai_ask(ai_t *s)
{
    ask_t *a;
    do a = &s->ask[s->n_ask++ % AI_ASKS]; while (s->st && a == s->cur);         /* 屏上正说着的那句不能让位 */
    memset(a, 0, sizeof *a);
    return a;
}

ask_t *pn_ai_find(ai_t *s, const char *req_id)
{
    if (*req_id) for (int i = 0; i < AI_ASKS; i++) if (!strcmp(s->ask[i].b.req_id, req_id)) return &s->ask[i];
    return NULL;
}

#define SET(b, f, F, v) do { PN_COPY((b)->f, v); if ((b)->f[0]) (b)->has |= PN_P_AI_BEGIN_HAS_##F; } while (0)

/* 卡上那件事是哪条日程、待办：背夹自己出的提醒卡手机不认得编号，得告诉它卡说的是谁 */
static void ref_of(pn_core_t *c, pn_p_ai_begin_t *b, const char *ref)
{
    if (!ref[0]) return;
    if (pn_cal_find(c, ref)) SET(b, event_id, EVENT_ID, ref);
    else if (pn_todo_find(c, ref)) SET(b, todo_id, TODO_ID, ref);
}

static void card_of(pn_core_t *c, pn_p_ai_begin_t *b, const pn_m_card_t *k) { if (k) { SET(b, card_id, CARD_ID, k->id); ref_of(c, b, k->ref); } }

static void trip_of(pn_p_ai_begin_t *b, pn_serve_ctx_t x) { SET(b, act_id, ACT_ID, x.act_id); SET(b, card_id, CARD_ID, x.card_id); SET(b, event_id, EVENT_ID, x.event_id); }

/* 记下说话前眼前是什么。结果卡还开着又说一句时不用重记：说的还是同一件事 */
static void look(pn_core_t *c, ai_t *s, bool dark)
{
    pn_overlay_t ov = pn_ov(c);
    if (ov == PN_OV_AI && s->st) return;
    s->under = dark ? PN_OV_NONE : ov;
    PN_COPY(s->under_id, s->under == PN_OV_CARD ? pn_model(c)->card.id : s->under == PN_OV_ACT ? pn_agenda_open(c) : "");
    s->where[0] = 0;
    if (dark) return;
    cJSON *j = pn_vm_dump(pn_model(c), "nav");                  /* 页和弹层的名字，和诊断里看到的一样 */
    PN_COPY(s->where, pn_js(j, ov ? "ov" : "page", ""));
    cJSON_Delete(j);
}

/* 「这个」「改到五点」指什么，手机全靠这里带过去的编号 */
static void about(pn_core_t *c, const ai_t *s, pn_p_ai_begin_t *b, bool dark)
{
    const pn_m_card_t *k = NULL;
    pn_page_t p = pn_page(c);
    b->kind = PNE_VOICE_KIND_ASK;
    if (s->rec_id[0]) {                                         /* 录音中说的是会上的私人备注，不办事 */
        b->kind = PNE_VOICE_KIND_NOTE;
        SET(b, rec_id, REC_ID, s->rec_id);
        b->rec_ms = s->rec_ms; b->has |= PN_P_AI_BEGIN_HAS_REC_MS;
        return;
    }
    if (dark) return;
    SET(b, page, PAGE, s->where);
    switch (s->under) {
    case PN_OV_CARD: card_of(c, b, k = pn_card_find(c, s->under_id)); break;
    case PN_OV_RIDE: trip_of(b, pn_ride_ctx(c)); break;
    case PN_OV_PRICE: trip_of(b, pn_price_ctx(c)); break;
    case PN_OV_ACT: ref_of(c, b, s->under_id); break;
    case PN_OV_NONE:
        if (p == PN_PG_HOME) card_of(c, b, pn_card_top(c));
        if ((p == PN_PG_RECORD || p == PN_PG_TEXT || p == PN_PG_MINUTES) && pn_id_ok(pn_page_arg(c))) SET(b, rec_id, REC_ID, pn_page_arg(c));
        break;
    default: break;
    }
    /* 推送卡、叫车卡开着时说的是「改这张」。比价的条件改了就是重新查，按平常的问处理 */
    if (k || (s->under == PN_OV_RIDE && b->card_id[0])) b->kind = PNE_VOICE_KIND_EDIT;
}

/* 把备注挂到录音的时间点上。同一个时间点再挂一次是补字，不会多出一条。
 * 那场早就停了、在录别的了：返回 PN_E_STATE，手机会另外写回来（mark_put） */
static int hang(pn_core_t *c, const ai_t *s, ask_t *a, const char *text)
{
    if (a->noted) return PN_OK;
    if (strcmp(pn_rec_on(c) ? pn_rec_id(c) : s->last_rec, a->b.rec_id)) return PN_E_STATE;
    a->noted = text[0] != 0;
    return pn_rec_note(c, a->b.rec_ms, a->ms, text);
}

/* ==================== 等 ==================== */

static void finish(pn_core_t *c, ai_t *s);

/* 等不到了。这一句没有作废：晚到的结果还认，卡还开着就换上去 */
static void give_up(pn_core_t *c, ai_t *s)
{
    ask_t *a = s->cur;
    bool cut = !pn_linked(c);
    if (a->ck[0]) pn_card_result(c, a->ck, cut ? "说给手机以后断开了，去手机上看看" : "手机没回话，去手机上看看", false);
    if (a->b.kind == PNE_VOICE_KIND_NOTE) pn_ai_note(c, s, hang(c, s, a, ""), "手机还没听出来，先记了时间点。录音里有这句。");
    else if (cut) pn_ai_say(c, s, PN_AI_OFFLINE, AI_CARD_MS, "没连上", "手机断开了", "刚才那句不一定送到了。连上后还没动静，就再说一遍。");
    else pn_ai_say(c, s, PN_AI_FAIL, AI_CARD_MS, "还在等", "网络有点慢", "有了结果会留在主页的对话里。也可以再说一遍。");
    pn_fx(c, PN_HAP_EDGE);
}

static void on_end(pn_core_t *c, void *arg)
{
    ai_t *s = arg;
    pn_ai_tidy(c, s);
    switch (s->st) {
    case AI_LISTEN: s->held = s->armed = false; finish(c, s); break;
    case AI_THINK: if (s->saving) pn_ai_close(c, s); else give_up(c, s); break;
    case AI_CARD:
        if (s->undoing) pn_ai_undo_fail(c, s, "不知道撤掉没有", "手机没回话，去手机上看看。");
        else if (s->held) pn_timer_start(c, &s->t_end, HOLD_MS, on_end, s);     /* 正要说下一句：这会儿收掉，屏上会闪一下 */
        else pn_ai_close(c, s);
        break;
    default: break;
    }
}

static void on_tick(pn_core_t *c, void *arg)
{
    ai_t *s = arg;
    pn_ai_tidy(c, s);
    if (s->st == AI_CARD && (s->until || s->undo_to)) pn_touch_ov(c, PN_OV_AI);
    if (s->st != AI_LISTEN || s->inl) return;
    uint8_t v = (uint8_t)PN_CLAMP(pn_voice_level(c, s->h), 0, 100);
    if (v == s->level) return;
    s->level = v;
    pn_touch_ov(c, PN_OV_AI);
}

static void on_lit(pn_core_t *c, void *arg) { light(c, arg, false); }

void pn_ai_wait(pn_core_t *c, ai_t *s, uint32_t ms, uint32_t tick)
{
    s->span = ms; s->until = ms ? pn_now(c) + ms : 0;
    if (ms) { pn_timer_start(c, &s->t_end, ms, on_end, s); pn_timer_stop(c, &s->t_lit); }
    else { pn_timer_stop(c, &s->t_end); pn_timer_start(c, &s->t_lit, AI_LIT_MS, on_lit, s); }
    pn_timer_every(c, &s->t_tick, tick, on_tick, s);
    light(c, s, true);
}

void pn_ai_think(pn_core_t *c, ai_t *s, uint32_t ms)
{
    s->st = AI_THINK;
    pn_ai_wait(c, s, ms, WATCH_MS);
    if (s->inl) { pn_talk_voice(c, 2, s->heard); return; }
    pn_ov_open(c, PN_OV_AI); pn_touch_ov(c, PN_OV_AI);
    pn_wake(c, "ai");
}

/* ==================== 听 ==================== */

static void mic_on(pn_core_t *c, ai_t *s)
{
    int h = pn_voice_open(c, PN_MIC_ASK);
    s->h = h > 0 ? h : 0;
    s->mic_err = h > 0 ? PN_OK : h < 0 ? h : PN_E_INTERNAL;
    if (h <= 0) PN_LOGW(c, "没开成麦：%s", pn_err_name(s->mic_err));
    pn_trace(c, PN_T_PTT_MIC, h > 0, s->mic_err, 0);
}

static void send(pn_core_t *c, ai_t *s)
{
    if (s->sent || !pn_linked(c)) return;
    int r = pn_voice_send(c, s->h, &s->cur->b);
    s->sent = r >= 0;
    pn_trace(c, PN_T_PTT_BEGIN, s->sent, s->sent ? 0 : r, 0);
    if (!s->inl) pn_touch_ov(c, PN_OV_AI);
}

static void key_down(pn_core_t *c, ai_t *s)
{
    if (s->st == AI_LISTEN) pn_ai_close(c, s);                  /* 上一次松开没等到 */
    mic_off(c, s);
    s->held = true; s->armed = false;
    if (pn_playing(c)) pn_play_stop(c);                         /* 它还在念、在放录音：停下，不然喇叭里的也录进去了 */
    s->down_at = pn_epoch(c);
    PN_COPY(s->rec_id, pn_rec_on(c) ? pn_rec_id(c) : ""); s->rec_ms = pn_rec_ms(c);
    pn_trace(c, PN_T_PTT_DOWN, true, pn_linked(c), 0);
    mic_on(c, s);
}

/* 说了也没用的，一开始就拦下来，别让他白说一大段 */
static void refuse(pn_core_t *c, ai_t *s, uint8_t phase, const char *kicker, const char *head, const char *body)
{
    s->cur->dead = true;
    mic_off(c, s);
    pn_ai_say(c, s, phase, AI_CARD_MS, kicker, head, body);
    pn_fx(c, PN_HAP_EDGE);
}

static void key_arm(pn_core_t *c, ai_t *s)
{
    if (!s->held || s->armed) return;
    s->armed = true;
    bool dark = pn_screen(c) < PN_SCR_DIM, note = s->rec_id[0] != 0;
    bool inl = !dark && !note && pn_page(c) == PN_PG_HOME && pn_sheet(c) == PN_SHEET_MAX && !pn_ov(c);
    if (!s->h) mic_on(c, s);                                    /* 刚才可能是放音还没让开 */
    look(c, s, dark);
    ask_t *a = pn_ai_ask(s);
    about(c, s, &a->b, dark);
    pn_new_id(c, a->b.req_id, "rq-");
    a->at = s->down_at;
    /* 屏熄着，下面还停在名片上：先回主页。不然屏一亮，名片就跟着亮给别人看、标签也写上了 */
    if (dark && (pn_page(c) == PN_PG_BADGE || pn_page(c) == PN_PG_SHOWCARD)) pn_home(c, PN_SHEET_MIN);
    pn_ai_leave(c, s);                                          /* 上一句的卡、上一句还在想：都让位 */
    s->cur = a;
    s->heard[0] = 0; s->level = 0; s->sent = false;
    if (!note && pn_batt_crit(c)) { refuse(c, s, PN_AI_FAIL, "电量太低", "先接电源再说话", "剩下的电留着录音。"); return; }        /* 录着音的备注算录音的一部分 */
    if (!s->h) { refuse(c, s, PN_AI_FAIL, "没听到", "麦克风没打开", "再按一次试试。还是不行，就关机再开一次。"); return; }
    if (!note && !pn_linked(c) && pn_ai_save_full(s)) { refuse(c, s, PN_AI_OFFLINE, "没连上", "已经记了 3 句", "先连上手机，把前面几句办了再说新的。"); return; }
    s->st = AI_LISTEN; s->inl = inl;
    if (inl) pn_talk_voice(c, 1, NULL); else { pn_ov_open(c, PN_OV_AI); pn_touch_ov(c, PN_OV_AI); }
    pn_wake(c, "ai");                                           /* 先开弹层再亮：不闪出下面那一页 */
    pn_ai_wait(c, s, AI_LISTEN_MS - ARM_MS, LEVEL_MS);
    pn_fx(c, PN_HAP_START);
    send(c, s);
}

/* ==================== 说完 ==================== */

static void finish(pn_core_t *c, ai_t *s)
{
    ask_t *a = s->cur;
    a->ms = pn_voice_ms(c, s->h); a->up_at = pn_now(c);
    pn_fx(c, PN_HAP_END);
    send(c, s);                                                 /* 说到一半才连上、刚才没推出去的：整段补发 */
    if (s->sent && pn_voice_end(c, s->h, false) >= 0) {         /* 断着线时它会说 PN_E_LINK，声音还在，改成存下来 */
        s->h = 0;
        pn_ai_think(c, s, AI_THINK_MS);
    } else if (a->b.kind == PNE_VOICE_KIND_NOTE) {              /* 没连也照样挂上，字先空着；声音留着，连上后自己补发，不用问 */
        int r = hang(c, s, a, "");
        bool kept = pn_ai_save(c, s);
        pn_ai_note(c, s, r, kept ? "手机没连上，字等连上后补。" : "手机没连上，只记了时间点。录音里有这句。");
        if (r) pn_fx(c, PN_HAP_EDGE);
    } else pn_ai_save(c, s);
}

static void key_up(pn_core_t *c, ai_t *s, uint32_t ms)
{
    bool armed = s->armed;
    if (!s->held) return;
    s->held = s->armed = false;
    if (!armed || s->st != AI_LISTEN) { mic_off(c, s); return; }            /* 只碰了一下（亮屏、振动由 keys 管）；或者听的时候被来电、右键打断了 */
    if (ms >= AI_SHORT_MS) { finish(c, s); return; }
    pn_trace(c, PN_T_PTT_SHORT, true, (int32_t)ms, 0);
    mic_off(c, s);
    s->cur->dead = true;
    pn_ai_say(c, s, PN_AI_SHORT, AI_TINY_MS, "太短了", "没听清，没存", "按住 AI 键再说一遍，说完再松开。");
    pn_fx(c, PN_HAP_EDGE);
}

static void key_cancel(pn_core_t *c, ai_t *s)                   /* 另一颗键加进来，变成双键了 */
{
    s->held = s->armed = false;
    if (s->st == AI_LISTEN) pn_ai_close(c, s); else mic_off(c, s);
}

/* ==================== 手机回话 ==================== */

/* 还没有结果：边说边出的字、「还在想，再等一下」 */
static void meanwhile(pn_core_t *c, ai_t *s, const pn_q_ai_put_t *q, uint32_t ms)
{
    if (s->st == AI_CARD) return;                               /* 已经说过「网络有点慢」了，等真正的结果来换 */
    if (q->say[0]) PN_COPY(s->heard, q->say);
    PN_COPY(s->wait, q->head);
    if (s->st == AI_THINK) pn_ai_think(c, s, ms);
    else if (s->inl) pn_talk_voice(c, 1, s->heard);
    else pn_touch_ov(c, PN_OV_AI);
}

/* 一句话有了下文。屏上是不是它都要做的事：备注挂上、问过「现在办吗」的那张卡写上结果、进「记录」。
 * asked = 原来在等他确认；rec = 现在就能进「记录」。返回备注挂上了没有 */
static int settle(pn_core_t *c, ai_t *s, ask_t *a, const pn_q_ai_put_t *q, bool asked, bool rec)
{
    int r = PN_OK;
    bool done = q->phase == PNE_AI_PHASE_RESULT && !q->keep;    /* 「还在办」不算办好 */
    if (a->b.kind == PNE_VOICE_KIND_NOTE) {
        r = hang(c, s, a, q->phase == PNE_AI_PHASE_FAIL ? "" : q->say);
        if (r == PN_E_STATE) r = PN_OK;                         /* 那场已经停了，手机会写回来 */
    }
    if (a->ck[0]) {
        bool ask = q->phase == PNE_AI_PHASE_NEED_CONFIRM, chat = (q->has & PN_Q_AI_PUT_HAS_RECORD) && q->record == PNE_REC_KIND_CHAT;
        /* 后来在手机上按了，或者放着过期了：标题还是当时问的那句，怎么样了写在正文里。两种分不出来，所以不算办成一件 */
        if (asked && !ask) pn_card_result(c, a->ck, q->body[0] ? q->body : q->head, false);
        else pn_card_result(c, a->ck, ask ? "在等你确认" : q->head[0] ? q->head : q->body, done && !chat);     /* 问一句话不算「替你办了一件」 */
    }
    if (rec && pn_ai_keeps(q) && !a->kept) pn_ai_keep(c, s, a, q);
    return r;
}

static int on_put(pn_core_t *c, void *st, pn_rpc_t *r)
{
    ai_t *s = st; pn_q_ai_put_t *q = &s->in;
    PN_DEC(r, ai_put, q);
    if (!pn_id_ok(q->req_id)) { r->field = "req_id"; return PN_E_ARG; }
    if (!pn_enum_known(PN_EN_AI_PHASE, pn_js(r->req, "phase", ""))) { r->field = "phase"; return PN_E_ARG; }
    if (!pn_enum_known(PN_EN_REC_KIND, pn_js(r->req, "record", ""))) q->has &= ~PN_Q_AI_PUT_HAS_RECORD;     /* 新版 App 才有的种类会被解成「听记」 */
    ask_t *a = pn_ai_find(s, q->req_id);
    if (!a) return PN_E_NOTFOUND;
    if (a->dead) return PN_OK;
    pn_ai_tidy(c, s);
    bool mine = s->st && a == s->cur, fail = q->phase == PNE_AI_PHASE_FAIL;
    bool more = q->phase == PNE_AI_PHASE_RESULT && q->keep;     /* 「还在办，好了告诉你」：真正的结果随后就到 */
    if (q->phase == PNE_AI_PHASE_THINKING || q->phase == PNE_AI_PHASE_PARTIAL || (more && mine && s->inl)) {
        if (mine) meanwhile(c, s, q, more ? AI_SEND_MS : AI_THINK_MS);
        return PN_OK;
    }
    if (!q->undo && !strcmp(q->req_id, s->undo_req)) s->undo_req[0] = 0;        /* 撤没撤成，手机说话了 */
    if ((fail && !strcmp(q->err, "undo")) || (mine && s->undoing)) { pn_ai_undone(c, s, mine); return PN_OK; }
    bool first = !a->done, asked = a->asking;
    if (!first && (mine ? s->act_no != 0 : !asked)) return PN_OK;       /* 重发的。已经按了卡上的按钮，别把进展盖掉 */
    a->done |= !more; a->asking = q->phase == PNE_AI_PHASE_NEED_CONFIRM;
    if (mine && s->st == AI_LISTEN) mic_off(c, s);              /* 还没说完就有了定论，比如没填语音服务的 key：别让他白说 */
    int note = settle(c, s, a, q, asked, first && !(mine && q->undo));          /* 还能撤销的等卡收起再进「记录」；重发的不再记一次 */
    if (!a->shown && !a->redo) pn_trace(c, PN_T_PTT_SHOW, mine, !mine ? PN_E_CANCELLED : a->up_at ? (int32_t)(pn_now(c) - a->up_at) : 0, 0);
    a->shown = true;
    if (!mine) return PN_OK;
    if (q->say[0]) PN_COPY(s->heard, q->say);
    if (note) pn_ai_note(c, s, note, ""); else pn_ai_put(c, s, first);
    if (first) pn_fx(c, fail || note ? PN_HAP_EDGE : q->phase == PNE_AI_PHASE_RESULT && !more ? PN_HAP_DONE : PN_HAP_SOFT);
    return PN_OK;
}

/* ==================== 给别的模块 ==================== */

bool pn_ai_busy(pn_core_t *c)
{
    const ai_t *s = pn_ai(c);
    return s->held || (s->st && shown(c, s));
}

void pn_ai_key(pn_core_t *c, pn_gesture_t g, uint32_t ms)
{
    ai_t *s = pn_ai(c);
    if (s->off || pn_wiping(c) || !pn_bound(c)) return;         /* 没有主人不听（docs/01 D21） */
    pn_ai_tidy(c, s);
    switch (g) {
    case PN_G_AI_DOWN: key_down(c, s); break;
    case PN_G_AI_ARM: key_arm(c, s); break;
    case PN_G_AI_UP: key_up(c, s, ms); break;
    case PN_G_AI_CANCEL: key_cancel(c, s); break;
    default: break;
    }
}

/* ==================== 模块 ==================== */

static void wipe(pn_core_t *c, ai_t *s)
{
    s->keep = false;                                            /* 正在清空，不往「记录」「已处理」里添了 */
    if (s->cur) s->cur->asking = false;
    pn_ai_leave(c, s);
    mic_off(c, s);
    s->held = s->armed = false;
    s->cur = NULL;
    memset(s->ask, 0, sizeof s->ask); memset(&s->in, 0, sizeof s->in); memset(&s->res, 0, sizeof s->res); memset(&s->u, 0, sizeof s->u);
    s->heard[0] = s->rec_id[0] = s->last_rec[0] = s->under_id[0] = s->where[0] = s->undo_req[0] = 0;
    s->under = PN_OV_NONE;
    PN_BLANK(&pn_model(c)->ai);
    if (pn_ov(c) == PN_OV_AI) pn_ov_close(c);
    pn_ai_save_wipe(c, s);
}

static void on_session(pn_core_t *c, ai_t *s, bool up)
{
    if (up) {
        if (s->st == AI_LISTEN) send(c, s);
        if (s->st == AI_THINK && !s->saving) { s->wait[0] = 0; pn_ai_think(c, s, AI_THINK_MS); }     /* 断着的时候手机有了结果，连上会补送 */
        pn_ai_save_tick(c, s);
    } else if (s->st == AI_LISTEN && s->sent) {                 /* 说到一半断了。再连上时换个编号从头发：手机那边前半句已经当断了处理 */
        s->sent = false;
        pn_new_id(c, s->cur->b.req_id, "rq-");
        pn_touch_ov(c, PN_OV_AI);
    } else if (s->st == AI_THINK && !s->saving) {               /* 多半一会儿就连回来了，先不说没办成；真连不上，到点再说 */
        PN_COPY(s->wait, "手机断开了，等它连回来…");
        pn_touch_ov(c, PN_OV_AI);
    }
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    ai_t *s = st;
    pn_ai_tidy(c, s);
    switch (b->id) {
    case PN_BUS_SESSION: on_session(c, s, b->n != 0); break;
    case PN_BUS_REC: if (!b->n) PN_COPY(s->last_rec, b->s); break;
    case PN_BUS_ACT: pn_ai_act(c, s, (int)b->n); break;
    case PN_BUS_TICK_MIN: pn_ai_save_tick(c, s); break;
    case PN_BUS_WIPE: wipe(c, s); break;
    case PN_BUS_POWER_OFF: s->off = true; s->held = s->armed = false; pn_ai_leave(c, s); mic_off(c, s); break;
    default: break;
    }
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    ai_t *s = st;
    if (ev->type == PN_EV_KEY && ev->u.key.down) pn_timer_stop(c, &s->t_auto);              /* 按了哪颗键都算他有别的意思，不再替他自动做 */
}

static int init(pn_core_t *c, void *st)
{
    pn_rpc_on(c, PN_OP_AI_PUT, on_put, st);
    pn_ai_save_init(c, st);
    return PN_OK;
}

const pn_module_t pn_mod_ai = {
    .name = "ai", .state_size = sizeof(ai_t), .ovs = 1u << PN_OV_AI,
    .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = pn_ai_card_intent, .on_key = pn_ai_card_key, .fill = pn_ai_fill,
};
