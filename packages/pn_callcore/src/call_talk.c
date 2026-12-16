/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "call_session_i.h"

#define MAX_TURNS      6
#define ASK_MS         8000
#define ASK_GRACE_MS   1500     /* 宿主自己先超时；它没回音才轮到这里 */
#define SAY_BASE_MS    8000     /* 念完的消息最多等这么久，再按字数加 */
#define SAY_CHAR_MS    300
#define IDLE_MS        12000
#define SILENT_MS      120000
#define ALERT_MS       15000
#define TAKEOVER_MS    25000
#define ECHO_TAIL_MS   2000     /* 念完这么久以内到的：断句加识别的时间，最可能是回声 */
#define ECHO_MS        8000     /* 再往后就不疑心是回声了 */
#define CID_MS         60000
#define UNSENT_MAX     3000
#define HEARD_MAX      16384

typedef struct {
    ca_known_t k;
    ca_say_ctx_t g;
    const char *secrets[9];
    char persona[CALL_PERSONA_BLOCK_MAX + 512], scene[1600], index[800], note[256], now[64];
} know_t;

static bool parcel(const call_session_t *s) { return s->scene && call_scene_is_parcel(s->scene->intent); }

/* 机主的近况能说多少：重要的人说得出原因，熟人只说在忙，别人一句没有 */
static const char *owner_note(const call_session_t *s, char *buf, size_t cap)
{
    size_t n = 0;
    int64_t now = cs_epoch(s);
    buf[0] = '\0';
    if (!cs_trusted(s) || !strcmp(s->persona.disclose, "none")) {
        return NULL;
    }
    if (s->route.tier == CALL_TIER_VIP && s->owner_note[0]) {
        ca_cat(buf, cap, &n, s->owner_note);
    } else if (s->owner != CALL_OWNER_FREE || s->owner_note[0]) {
        ca_cat(buf, cap, &n, "他在忙");
    }
    if (now && s->free_at > now && s->free_at - now < 12 * 3600) {
        char t[32];
        ca_tm_t f = ca_local(s->free_at, s->tz);
        snprintf(t, sizeof(t), "%s大概%d:%02d后有空", n ? "，" : "", f.hour, f.min);
        ca_cat(buf, cap, &n, t);
    }
    return n ? buf : NULL;
}

static const ca_known_t *know(const call_session_t *s, know_t *b)
{
    bool confirmed = s->dlg.istate == CA_ISTATE_CONFIRMED;
    int64_t now = cs_epoch(s);
    memset(b, 0, sizeof(*b));
    size_t n = call_persona_block(&s->persona, b->persona, CALL_PERSONA_BLOCK_MAX + 1);
    const call_person_t *p = call_book_person(s->book, s->number, s->contact ? s->name : NULL);
    const char *who = s->own_persona ? "" : s->contact && s->name[0] ? s->name : p ? p->name : "";
    if (who[0] || (p && p->note[0])) {
        ca_cat(b->persona, sizeof(b->persona), &n, "名单里写的是「");
        ca_cat(b->persona, sizeof(b->persona), &n, who);
        ca_cat(b->persona, sizeof(b->persona), &n, who[0] && p && p->note[0] ? "，" : "");
        ca_cat(b->persona, sizeof(b->persona), &n, p ? p->note : "");
        ca_cat(b->persona, sizeof(b->persona), &n, "」，只给你认人，不要说出口。");
    }
    ca_cat(b->persona, sizeof(b->persona), &n,
           s->route.tier == CALL_TIER_VIP     ? "这个号码是机主很重要的人，不要盘问来历。"
           : s->route.tier == CALL_TIER_KNOWN ? "这个号码机主认识，不要盘问来历。"
           : s->route.tier == CALL_TIER_SERVICE ? "这个号码以前给机主送过东西。" : "");
    /* 地址要本人许了、来电的类型确认了、对方也说得清自己是谁才给 */
    if (confirmed && s->scene) {
        bool addr = s->set.tell_address && (parcel(s) ? call_scene_peer_named(s->heard.p) : cs_trusted(s));
        call_scene_block(s->scene, addr, b->scene, sizeof(b->scene));
    }
    call_scene_index(&s->book->scenes, b->index, sizeof(b->index));
    if (now) {
        ca_now_text(now, s->tz, b->now, sizeof(b->now));
    }
    for (int i = 0; i < s->set.n_secrets; i++) {
        b->secrets[i] = s->set.secrets[i];
    }
    b->g = (ca_say_ctx_t){.heard = s->heard.p, .note = owner_note(s, b->note, sizeof(b->note)), .given = confirmed ? b->scene : b->index,
                          .owner_said = s->told.p, .owner_name = s->set.owner_name, .owner_call = s->set.owner_call, .secrets = b->secrets};
    b->k = (ca_known_t){.number = s->number, .caller = s->caller, .purpose = s->purpose, .urgency = s->urgency, .category = s->category,
                        .turns = s->turns, .greeting = s->greeting, .owner_ctx = b->g.note, .owner_call = s->set.owner_call, .now_text = b->now,
                        .max_turns = MAX_TURNS, .mode = s->turn.mode, .persona_block = b->persona,
                        .persona_name = s->own_persona ? s->persona.name : who, .scene_block = b->scene, .scene_index_line = b->index,
                        .guard = &b->g};
    return &b->k;
}

/* ---- 说 ---- */

static ct_st_t state_of(const call_session_t *s)
{
    return s->say_id ? CT_SPEAK : s->hanging ? CT_OTHER : s->ask_id ? CT_THINK : s->talking ? CT_CAPTURE : CT_LISTEN;
}

static void speak(call_session_t *s, const char *text, const char *kind, ca_after_t after, int seq)
{
    char *t = ca_dup(text, SIZE_MAX);
    int n = t ? ca_u8_count(t) : 0;
    free(s->say_text);
    s->say_text = t;
    s->say_id = ++s->ids;
    s->say_seq = seq;
    s->say_kind = kind;
    s->after = after;
    s->tm[T_SAY] = s->now + SAY_BASE_MS + SAY_CHAR_MS * (int64_t)n;
    s->tm[T_IDLE] = s->tm[T_SILENT] = 0;
    cJSON *o = cs_new("say");
    cJSON_AddNumberToObject(o, "id", s->say_id);
    cJSON_AddStringToObject(o, "text", t ? t : "");
    cJSON_AddStringToObject(o, "voice", s->persona.voice[0] ? s->persona.voice : s->set.voice);
    cJSON_AddStringToObject(o, "who", seq ? "owner" : "ai");
    cJSON_AddStringToObject(o, "kind", kind);
    cs_emit(s, o);
}

static void note_echo(call_session_t *s, const char *text)
{
    enum { N = sizeof(s->said) / sizeof(s->said[0]) };
    if (s->n_said == N) {
        free(s->said[0].text);
        memmove(&s->said[0], &s->said[1], sizeof(s->said[0]) * (N - 1));
        s->n_said--;
    }
    s->said[s->n_said].text = ca_dup(text, SIZE_MAX);
    s->said[s->n_said++].end = 0;
}

static void echo_end(call_session_t *s)
{
    if (s->n_said && !s->said[s->n_said - 1].end) {
        s->said[s->n_said - 1].end = s->now;
    }
}

static void ai_say(call_session_t *s, const char *text, const char *kind, ca_after_t after)
{
    if (s->say_id) {   /* 「您稍等」还没念完，答复就来了：接在后面 */
        free(s->next_say);
        s->next_say = ca_dup(text, SIZE_MAX);
        s->next_kind = kind;
        s->next_after = after;
        return;
    }
    s->ai_spoke = true;
    s->say_retry = false;
    ca_dialog_note_said(&s->dlg, text);
    note_echo(s, text);
    cs_line(s, CA_WHO_AI, text, NULL);
    speak(s, text, kind, after, 0);
}

static void cancel(call_session_t *s, int *id)
{
    if (*id) {
        cJSON *o = cs_new("cancel_ask");
        cJSON_AddNumberToObject(o, "id", *id);
        cs_emit(s, o);
        *id = 0;
    }
}

static void cancel_reply(call_session_t *s)
{
    cancel(s, &s->ask_id);
    s->tm[T_ASK] = 0;
    s->tries = 0;
}

static void stop_say(call_session_t *s)
{
    cJSON *o = cs_new("stop_say");
    cJSON_AddNumberToObject(o, "id", s->say_id);
    cs_emit(s, o);
}

/* 正在念的停下来，排着的不念了 */
static void hush(call_session_t *s)
{
    free(s->next_say);
    s->next_say = NULL;
    if (!s->say_id) {
        return;
    }
    stop_say(s);
    if (s->say_seq) {
        cs_line_update(s, s->say_seq, NULL, ca_turn_msg_status_name(CA_MSG_CANCELLED));
    }
    s->say_id = s->say_seq = 0;
    s->after = CA_AFTER_LISTEN;
    s->tm[T_SAY] = 0;
    echo_end(s);
}

void talk_hang(call_session_t *s, const char *cmd)
{
    if (!s->hanging) {
        talk_stop(s);
        s->hanging = true;
        cs_phone(s, OP_HANGUP, cmd, true, NULL);
    }
}

/* ---- 问 ---- */

static int ask(call_session_t *s, const char *kind, bool smart, const char *sys, const char *user, bool history, int max_tokens, int timeout_ms,
               bool backup)
{
    if (!sys || !user) {
        return 0;
    }
    cJSON *o = cs_new("ask");
    cJSON_AddNumberToObject(o, "id", ++s->ids);
    cJSON_AddStringToObject(o, "kind", kind);
    cJSON_AddStringToObject(o, "tier", smart ? "smart" : "fast");
    cJSON *m = cJSON_AddArrayToObject(o, "messages");
    const char *const ends[][2] = {{"system", sys}, {"user", user}};
    for (int i = -1; i <= s->n_hist; i++) {
        bool h = i >= 0 && i < s->n_hist;
        for (int side = 0; side < (h && history ? 2 : h ? 0 : 1); side++) {
            cJSON *one = cJSON_CreateObject();
            cJSON_AddStringToObject(one, "role", h ? side ? "assistant" : "user" : ends[i < 0 ? 0 : 1][0]);
            cJSON_AddStringToObject(one, "text", h ? side ? s->hist[i].ai : s->hist[i].user : ends[i < 0 ? 0 : 1][1]);
            cJSON_AddItemToArray(m, one);
        }
    }
    cJSON_AddTrueToObject(o, "json");
    cJSON_AddNumberToObject(o, "max_tokens", max_tokens);
    cJSON_AddNumberToObject(o, "temperature", smart ? 0.2 : 0.5);
    cJSON_AddNumberToObject(o, "timeout_ms", timeout_ms);
    cJSON_AddBoolToObject(o, "backup", backup);
    cs_emit(s, o);
    s->stat.asks++;
    return s->ids;
}

int cs_ask_minutes(call_session_t *s, const char *sys, const char *user, bool backup)
{
    return ask(s, "extract", true, sys, user, false, CA_EXTRACT_MAX_TOKENS, 30000, backup);
}

static void ask_reply(call_session_t *s);
static void listen(call_session_t *s);

/* 机主在打字、在旁听：AI 不替他道别，也不替他挂（10-30 实机：被拦下后连说三遍再见）。认出是骗子的除外 */
static bool owner_on_it(const call_session_t *s) { return s->engaged && s->turn.mode != CA_MODE_AUTO && !s->risk_noted; }

/* 听不清、模型答不上来，试够了 */
static void give_up(call_session_t *s, const char *bye)
{
    if (owner_on_it(s)) {
        cs_tip(s, "model_failed", "AI 这会儿答不上来，请你打字回他");
        listen(s);
    } else {
        ai_say(s, bye, "bye", CA_AFTER_END);
    }
}

static void reply_failed(call_session_t *s)
{
    s->ask_id = 0;
    s->tm[T_ASK] = 0;
    s->stat.fails++;
    if (s->tries < 2) {
        ai_say(s, "您稍等。", "wait", CA_AFTER_LISTEN);
        ask_reply(s);
        return;
    }
    s->tries = 0;
    s->model_failed = true;
    give_up(s, "我先记下来，让他回您，再见。");
}

static void ask_reply(call_session_t *s)
{
    know_t b;
    char *sys = ca_dialog_prompt(&s->dlg, know(s, &b));
    s->asked = s->unsent ? strlen(s->unsent) : 0;
    s->ask_id = ask(s, "reply", false, sys, s->unsent, true, 400, ASK_MS, s->tries > 0);
    free(sys);
    s->tries++;
    s->tm[T_ASK] = s->now + ASK_MS + ASK_GRACE_MS;
    if (!s->ask_id) {
        reply_failed(s);
    }
}

/* ---- 历史 ---- */

static void remember(call_session_t *s, char *user, char *ai)
{
    if (!user || !ai) {
        free(user);
        free(ai);
        return;
    }
    if (s->n_hist == CS_HISTORY) {
        free(s->hist[0].user);
        free(s->hist[0].ai);
        memmove(&s->hist[0], &s->hist[1], sizeof(s->hist[0]) * (CS_HISTORY - 1));
        s->n_hist--;
    }
    s->hist[s->n_hist++] = (cs_turn_t){user, ai};
}

/* 太长就丢最早的几句 */
static void unsent_add(call_session_t *s, const char *text)
{
    ca_sb_t b = {0};
    const char *old = s->unsent ? s->unsent : "";
    while (strlen(old) + strlen(text) > UNSENT_MAX && strchr(old, '\n')) {
        old = strchr(old, '\n') + 1;
    }
    ca_sb_add(&b, strlen(old) + strlen(text) > UNSENT_MAX ? "" : old);
    ca_sb_add(&b, b.n ? "\n" : "");
    ca_sb_add(&b, text);
    char *t = ca_sb_take(&b);
    if (t) {
        free(s->unsent);
        s->unsent = t;
        s->asked = 0;
    }
}

/* 取走已经交给模型的那一段；后来又说的留着下一轮 */
static char *unsent_take(call_session_t *s, size_t n)
{
    ca_sb_t b = {0};
    const char *t = s->unsent ? s->unsent : "";
    size_t all = strlen(t);
    n = n < all ? n : all;
    ca_sb_addn(&b, t, n);
    char *rest = n < all ? ca_dup(t + n + (t[n] == '\n'), SIZE_MAX) : NULL;
    free(s->unsent);
    s->unsent = rest;
    s->asked = 0;
    return ca_sb_take(&b);
}

/* ---- 轮到谁 ---- */

static void misheard(call_session_t *s)
{
    s->errors++;
    s->misheard++;
    if (s->errors >= 3 || s->misheard >= 4) {
        give_up(s, ca_dialog_giveup_line());
    } else {
        ai_say(s, ca_dialog_misheard_line(s->misheard), "reply", CA_AFTER_LISTEN);
    }
}

static void note_risk(call_session_t *s)
{
    s->risk_noted = s->risk_noted || s->dlg.risk;
}

static void answer(call_session_t *s)
{
    know_t b;
    char out[512];
    if (ca_dialog_refuse_now(&s->dlg, know(s, &b), out, sizeof(out))) {
        note_risk(s);
        remember(s, unsent_take(s, SIZE_MAX), ca_reply_history(NULL, out, CA_ACT_END));
        ai_say(s, out, "bye", CA_AFTER_END);
        return;
    }
    s->tries = 0;
    ask_reply(s);
}

static void suggest(call_session_t *s)
{
    know_t b;
    cancel(s, &s->sug_id);
    s->n_opt = 0;
    s->round++;
    ca_copy(s->hold, sizeof(s->hold), ca_default_hold());
    char *sys = ca_suggest_prompt(&s->dlg, know(s, &b));
    s->sug_id = ask(s, "suggest", false, sys, s->unsent, false, 300, ASK_MS, false);
    free(sys);
}

void talk_resume(call_session_t *s)
{
    if (!s->fresh || s->say_id || s->ask_id || s->hanging || s->wait) {
        return;
    }
    s->fresh = false;
    if (ca_turn_peer_done(&s->turn, s->now)) {
        answer(s);
    } else if (s->turn.waiting) {
        suggest(s);
    }
}

static void listen(call_session_t *s)
{
    s->tm[T_IDLE] = s->now + IDLE_MS;
    s->tm[T_SILENT] = s->now + SILENT_MS;
    talk_resume(s);
}

void talk_hear(call_session_t *s, const char *raw, bool fail)
{
    char *in = ca_dup(raw, 1000);
    size_t cap = in ? strlen(in) + 1 : 1;
    char *text = malloc(cap);
    s->talking = false;
    s->tm[T_TALK] = 0;
    if (!in || !text) {
        goto out;
    }
    ca_collapse_repeats(in, text, cap);
    if (ca_blank(text)) {
        bool ours = s->turn.mode == CA_MODE_AUTO || (s->turn.mode == CA_MODE_TYPED && !s->engaged);
        if (s->say_id || s->ask_id || s->hanging || s->wait || !ours) {
            goto out;
        }
        if (!fail && !s->errors && ++s->nospeech < 2) {
            goto out;          /* 多半是噪声：头一回不吭声，接着听，冷场的计时不重来。已经请他再说一遍了就要马上应 */
        }
        s->nospeech = 0;
        misheard(s);
        goto out;
    }
    for (int i = 0; i < s->n_said; i++) {
        int64_t ago = s->said[i].end ? s->now - s->said[i].end : 0;
        if (s->said[i].text && ago <= ECHO_MS && ca_is_echo(text, s->said[i].text, ago <= ECHO_TAIL_MS)) {
            s->stat.echoes++;  /* 对方开着免提，我方的话又收了回来 */
            goto out;
        }
    }
    s->nospeech = 0;
    s->tm[T_IDLE] = 0;
    s->tm[T_SILENT] = s->now + SILENT_MS;
    cs_line(s, CA_WHO_PEER, text, NULL);
    ca_dialog_note_heard(&s->dlg, text);
    if (s->heard.n < HEARD_MAX) {
        ca_sb_add(&s->heard, text);
        ca_sb_add(&s->heard, "\n");
    }
    unsent_add(s, text);
    s->fresh = true;
    if (s->ask_id) {
        cancel_reply(s);       /* 还在想上一句，又说了一句：并在一起重新问 */
    }
    talk_resume(s);
out:
    free(in);
    free(text);
}

/* ---- 模型回来了 ---- */

static void keep_note(char *dst, size_t cap, const char *val, const ca_say_ctx_t *say)
{
    char t[256];
    ca_say_ctx_t g = *say;
    g.note_only = true;
    ca_copy(t, sizeof(t), val);
    /* 出口检查会改的内容也不记：它会进结束语和纪要 */
    if (ca_dialog_known_value(t) && !ca_guard_say(t, sizeof(t), &g)) {
        ca_copy(dst, cap, t);
    }
}

static void pick_scene(call_session_t *s)
{
    const char *code = call_scene_code(ca_dialog_intent_name(s->dlg.intent));
    if (s->dlg.istate == CA_ISTATE_CONFIRMED && code) {
        s->scene = call_scene_match(&s->book->scenes, code, s->heard.p);
    }
}

static void on_reply(call_session_t *s, const char *text)
{
    ca_model_t m;
    know_t b;
    char out[1100];
    ca_reply_st_t st = ca_reply_parse(text, &m);
    s->ask_id = 0;
    s->tm[T_ASK] = 0;
    s->tries = 0;
    if (st == CA_REPLY_BLANK) {
        misheard(s);
        return;
    }
    if (st == CA_REPLY_BAD) {
        if (++s->errors >= 3) {
            give_up(s, ca_dialog_giveup_line());
        } else {
            ai_say(s, ca_dialog_invalid_line(), "reply", CA_AFTER_LISTEN);
        }
        return;
    }
    s->turns++;
    s->errors = 0;
    const ca_known_t *k = know(s, &b);
    keep_note(s->caller, sizeof(s->caller), m.caller, &b.g);
    keep_note(s->purpose, sizeof(s->purpose), m.purpose, &b.g);
    keep_note(s->urgency, sizeof(s->urgency), m.urgency, &b.g);
    keep_note(s->category, sizeof(s->category), m.category, &b.g);
    const ca_reply_t r = ca_reply_view(&m);
    ca_act_t act = ca_dialog_on_reply(&s->dlg, k, &r, out, sizeof(out));
    s->stat.guarded += strcmp(out, m.say) != 0;
    note_risk(s);
    pick_scene(s);
    if (act == CA_ACT_END && owner_on_it(s)) {
        cs_tip(s, "can_end", "对方没别的事了，你可以挂断");
        listen(s);
        return;
    }
    remember(s, unsent_take(s, s->asked), ca_reply_history(text, out, act));
    s->fresh = s->fresh || (s->unsent && s->unsent[0]);
    ai_say(s, out, act == CA_ACT_END ? "bye" : "reply",
           act == CA_ACT_END ? CA_AFTER_END : act == CA_ACT_TRANSFER ? CA_AFTER_OWNER : CA_AFTER_LISTEN);
}

static void owner_speak(call_session_t *s, const char *said)
{
    const ca_msg_t *h = ca_turn_head(&s->turn);
    if (!h) {
        return;
    }
    if (s->say_id) {   /* AI 正说着「您稍等，他马上来接」：等它念完，别两句叠在一起 */
        char *t = ca_dup(said, SIZE_MAX);
        free(s->typed);
        s->typed = t;
        ca_turn_put_back(&s->turn);
        return;
    }
    int seq = (int)h->id;
    ca_sb_t u = {0};
    ca_sb_add(&u, s->unsent);
    ca_sb_add(&u, u.n ? "\n" : "");
    ca_sb_add(&u, "【机主打字】");
    ca_sb_add(&u, h->text);
    remember(s, ca_sb_take(&u), ca_owner_history(said));
    free(unsent_take(s, SIZE_MAX));
    s->fresh = false;
    ca_dialog_note_owner(&s->dlg, said);
    if (s->told.n < HEARD_MAX) {
        ca_sb_add(&s->told, said);
        ca_sb_add(&s->told, "\n");
    }
    note_echo(s, said);
    cs_line_update(s, seq, said, ca_turn_msg_status_name(CA_MSG_SPEAKING));
    speak(s, said, "owner", CA_AFTER_LISTEN, seq);
    ca_turn_owner_done(&s->turn);
    s->after = ca_turn_owner_after(&s->turn);
}

static void owner_go(call_session_t *s)
{
    const ca_msg_t *h = ca_turn_head(&s->turn);
    if (!h) {
        return;
    }
    cancel_reply(s);
    cancel(s, &s->sug_id);
    if (s->typed) {
        char *t = s->typed;
        s->typed = NULL;
        owner_speak(s, t);
        free(t);
        return;
    }
    if (h->raw) {
        s->stat.raw++;
        owner_speak(s, h->text);
        return;
    }
    know_t b;
    char *sys = ca_rewrite_prompt(&s->dlg, know(s, &b)), *user = ca_rewrite_user_msg(h->text);
    s->rw_id = ask(s, "rewrite", false, sys, user, false, 120, CA_TURN_REWRITE_MS, false);
    free(sys);
    free(user);
    if (!s->rw_id) {
        owner_speak(s, h->text);
        return;
    }
    cs_line_update(s, (int)h->id, NULL, ca_turn_msg_status_name(CA_MSG_REWRITING));
    ca_turn_rewrite_sent(&s->turn, s->now);
}

static void on_rewrite(call_session_t *s, const char *text)
{
    const ca_msg_t *h = ca_turn_head(&s->turn);
    char said[CA_SAY_MAX];
    s->rw_id = 0;
    /* 丢了「不要」、改了数字、答非所问：宁可念原文 */
    bool ok = h && text && ca_rewrite_parse(text, said, sizeof(said)) && ca_rewrite_ok(h->text, said);
    s->stat.rewritten += ok;
    s->stat.raw += !ok;
    owner_speak(s, ok ? said : h ? h->text : "");
}

static void on_suggest(call_session_t *s, const char *text)
{
    know_t b;
    s->sug_id = 0;
    if (text && s->turn.waiting) {
        s->n_opt = ca_suggest_parse(text, s->opt, s->hold, sizeof(s->hold));
        know(s, &b);
        ca_guard_say(s->hold, sizeof(s->hold), &b.g);   /* 这句没经机主点头就会念出去 */
    }
}

bool talk_model(call_session_t *s, int id, const char *text)
{
    if (s->phase != PH_AI) {
        return false;
    }
    if (id == s->ask_id) {
        if (text) {
            on_reply(s, text);
        } else {
            reply_failed(s);
        }
    } else if (id == s->rw_id) {
        on_rewrite(s, text);
    } else if (id == s->sug_id) {
        on_suggest(s, text);
    } else {
        return false;   /* 已经作废的 */
    }
    return true;
}

/* ---- 请本人来接 ---- */

static void alert(call_session_t *s, const char *reason, int ms)
{
    cJSON *o = cs_new("alert");
    cJSON_AddStringToObject(o, "reason", reason);
    cJSON_AddNumberToObject(o, "deadline_ms", ms);
    cs_emit(s, o);
}

static void wait_over(call_session_t *s)
{
    if (s->wait == WO_ALERT) {
        alert(s, "", 0);
    }
    s->wait = WO_NONE;
    s->tm[T_WAIT] = 0;
}

static void nobody_came(call_session_t *s)
{
    wait_over(s);
    s->transfer_failed = true;
    if (owner_on_it(s) || s->turn.n || s->say_seq) {
        /* 本人打着字呢，只是没接过来：接着聊。「马上来接」已经说出口，没他的话顶上就圆一句 */
        s->fresh = s->unsent && s->unsent[0];
        if (!s->say_id && !s->turn.n) {
            ai_say(s, "不好意思，他这会儿接不过来，您接着说。", "reply", CA_AFTER_LISTEN);
        }
        return;
    }
    hush(s);
    ai_say(s, "他这会儿走不开，我记下来了，他看到就回您，再见。", "bye", CA_AFTER_END);
}

static void take_now(call_session_t *s)
{
    wait_over(s);
    s->wait = WO_TAKEOVER;
    s->tm[T_WAIT] = s->now + TAKEOVER_MS;
    cs_phone(s, OP_TAKEOVER, s->take_cmd, true, NULL);
    s->take_cmd = NULL;
}

static void need_owner(call_session_t *s)
{
    if (s->take_cmd) {
        take_now(s);
    } else if (!s->route.transfer || !(s->can & CAN_TAKEOVER)) {
        nobody_came(s);
    } else {
        const char *last = s->unsent && s->unsent[0] ? s->unsent : s->n_hist ? s->hist[s->n_hist - 1].user : "";
        char why[121];
        ca_copy_n(why, sizeof(why), ca_dialog_known_value(s->purpose) ? s->purpose : last, 40);
        s->wait = WO_ALERT;
        s->tm[T_WAIT] = s->now + ALERT_MS;
        alert(s, why[0] ? why : "对方有急事", ALERT_MS);
    }
}

void talk_takeover(call_session_t *s, const char *cmd)
{
    if (s->wait == WO_TAKEOVER || s->take_cmd) {
        cs_cmd_done(s, cmd, NULL, 0, NULL);   /* 已经在请了 */
        return;
    }
    s->take_cmd = cmd;
    if (s->wait == WO_ALERT) {
        take_now(s);           /* 「您稍等，我请他接」已经说过 */
        return;
    }
    hush(s);
    cancel_reply(s);
    cancel(s, &s->sug_id);
    ca_turn_stop_wait(&s->turn);
    char t[96];
    snprintf(t, sizeof(t), "您稍等，%s马上来接。", cs_he(s));
    ai_say(s, t, "wait", CA_AFTER_OWNER);
}

void talk_takeover_failed(call_session_t *s)
{
    if (s->wait == WO_TAKEOVER) {
        nobody_came(s);
    }
}

void talk_dismiss(call_session_t *s)
{
    if (s->wait == WO_ALERT) {
        nobody_came(s);
    }
}

/* ---- 念完了 ---- */

static void said_done(call_session_t *s, bool ok)
{
    ca_after_t after = s->after;
    if (!ok && !s->say_seq && !s->say_retry && s->say_text) {
        char *t = s->say_text;   /* 没念成：对方什么都没听到，再念一次 */
        s->say_text = NULL;
        s->say_retry = true;
        speak(s, t, s->say_kind, after, 0);
        free(t);
        return;
    }
    bool mute = !ok && !s->say_seq;
    if (s->say_seq) {
        cs_line_update(s, s->say_seq, NULL, ca_turn_msg_status_name(ok ? CA_MSG_SPOKEN : CA_MSG_FAILED));
    }
    s->say_id = s->say_seq = 0;
    s->tm[T_SAY] = 0;
    echo_end(s);
    if (mute) {
        s->model_failed = true;
        cs_tip(s, "tts_failed", "声音合成没响应，这通先挂了");
        talk_hang(s, NULL);
        return;
    }
    if (s->next_say) {
        char *t = s->next_say;
        s->next_say = NULL;
        ai_say(s, t, s->next_kind, s->next_after);
        free(t);
        return;
    }
    after = ca_turn_drain_end(&s->turn, after);
    if (after == CA_AFTER_END) {
        talk_hang(s, NULL);
    } else if (after == CA_AFTER_OWNER) {
        need_owner(s);
    } else {
        listen(s);
    }
}

/* 「念完了」的消息丢了：按念完算，不能就这么卡着。万一还在念，叫它停，别两句叠在一起 */
static void said_lost(call_session_t *s)
{
    stop_say(s);
    said_done(s, true);
}

void talk_said(call_session_t *s, int id, bool ok)
{
    if (s->phase == PH_AI && id == s->say_id) {   /* 迟到的、已经打断的不算 */
        said_done(s, ok);
    }
}

/* ---- 本人打字、换方式 ---- */

/* 本人有动静：「两边都没说话」重新数 */
static void alive(call_session_t *s) { s->tm[T_SILENT] = s->tm[T_SILENT] ? s->now + SILENT_MS : 0; }

void talk_say(call_session_t *s, const char *text, int raw, const char *cid)
{
    int bad = ca_turn_check_text(text);
    char id[33];
    ca_copy(id, sizeof(id), cid);
    for (int i = 0; id[0] && i < s->n_cids; i++) {
        if (!strcmp(s->cids[i].cid, id) && s->now - s->cids[i].at <= CID_MS) {
            cs_cmd_done(s, "say", NULL, s->cids[i].seq, id);   /* 上次的应答丢了、又发了一遍：不念第二遍 */
            return;
        }
    }
    if (bad || s->turn.n >= CA_MSGQ_MAX) {
        cs_cmd_done(s, "say", bad == -2 ? "too_long" : bad ? "bad_arg" : "queue_full", 0, id);
        return;
    }
    char *t = ca_dup(text, CA_TYPED_CHARS);
    if (!t) {
        cs_cmd_done(s, "say", "no_mem", 0, id);
        return;
    }
    int seq = cs_line(s, CA_WHO_OWNER, t, ca_turn_msg_status_name(CA_MSG_QUEUED)), err;
    cs_cmd_done(s, "say", NULL, seq, id);
    if (id[0]) {
        if (s->n_cids == CS_CIDS) {
            memmove(&s->cids[0], &s->cids[1], sizeof(s->cids[0]) * (CS_CIDS - 1));
            s->n_cids--;
        }
        ca_copy(s->cids[s->n_cids].cid, sizeof(s->cids[0].cid), id);
        s->cids[s->n_cids].at = s->now;
        s->cids[s->n_cids++].seq = seq;
    }
    if (s->wait == WO_ALERT) {
        wait_over(s);          /* 本人打字回了，就是不接 */
    }
    if (!s->engaged && s->turn.mode == CA_MODE_AUTO) {
        /* 机主一开口，AI 就不再自己接话、也不自己挂（10-30 实机：对方同时听到「我」和「助理」两种口吻） */
        talk_mode(s, ca_dialog_mode_name(CA_MODE_TYPED));
    }
    s->engaged = true;
    alive(s);
    if (ca_turn_enqueue(&s->turn, state_of(s), t, raw < 0 ? !s->set.polish : raw, (uint32_t)seq, s->now, &err) == CT_OWNER_NOW) {
        owner_go(s);
    }
    free(t);
}

void talk_mode(call_session_t *s, const char *mode)
{
    ca_mode_t m = (ca_mode_t)ca_dialog_mode_parse(mode);
    if (m == s->turn.mode) {
        return;
    }
    ca_turn_set_mode(&s->turn, m);
    if (m != CA_MODE_AUTO) {
        s->engaged = true;
        if (!s->risk_noted) {  /* 正在道别：机主接手了，念完不挂 */
            s->after = s->after == CA_AFTER_END ? CA_AFTER_LISTEN : s->after;
            s->next_after = s->next_after == CA_AFTER_END ? CA_AFTER_LISTEN : s->next_after;
            s->turn.end_hold = s->turn.end_hold == CA_AFTER_END ? CA_AFTER_LISTEN : s->turn.end_hold;
        }
        s->fresh = s->fresh || s->ask_id;
        cancel_reply(s);
        if (m == CA_MODE_LISTEN) {
            hush(s);
        }
    } else {
        s->fresh = s->unsent && s->unsent[0];
    }
    if (!s->say_id) {
        listen(s);
    }
}

void talk_typing(call_session_t *s)
{
    if (s->phase == PH_AI) {
        (void)ca_turn_typing(&s->turn, s->now);
        alive(s);
    }
}

/* ---- 计时 ---- */

/* 打字模式在等本人：候选、剩余时间变了就推一次 */
static void push_options(call_session_t *s)
{
    int64_t until = s->turn.waiting ? s->turn.deadline_ms : 0;
    if (until == s->opt_until && (!until || (s->n_opt == s->opt_n && s->round == s->opt_round))) {
        return;
    }
    cJSON *o = cs_new("options"), *a;
    cJSON_AddNumberToObject(o, "turn", s->round);
    a = cJSON_AddArrayToObject(o, "options");
    for (int i = 0; until && i < s->n_opt; i++) {
        cJSON_AddItemToArray(a, cJSON_CreateString(s->opt[i]));
    }
    cJSON_AddNumberToObject(o, "deadline_ms", until > s->now ? (double)(until - s->now) : 0);
    cs_emit(s, o);
    s->opt_until = until;
    s->opt_n = s->n_opt;
    s->opt_round = s->round;
}

void talk_tick(call_session_t *s)
{
    for (int i = 0; i < 8; i++) {
        ct_act_t a = ca_turn_tick(&s->turn, state_of(s), s->now);
        if (a == CT_NONE) {
            break;
        }
        if (a == CT_OWNER_NOW) {
            owner_go(s);
        } else if (a == CT_OWNER_RAW) {
            const ca_msg_t *h = ca_turn_head(&s->turn);
            cancel(s, &s->rw_id);
            s->stat.raw++;
            owner_speak(s, h ? h->text : "");
        } else if (a == CT_HOLD) {
            ai_say(s, s->hold, "hold", CA_AFTER_LISTEN);
        } else if (a == CT_FALLBACK) {
            cancel(s, &s->sug_id);
            answer(s);
        }
    }
    push_options(s);
}

int64_t talk_next(const call_session_t *s) { return ca_turn_next(&s->turn, state_of(s)); }

void talk_fire(call_session_t *s, int t)
{
    if (t == T_SAY) {
        said_lost(s);
    } else if (t == T_ASK) {
        cancel(s, &s->ask_id);
        reply_failed(s);
    } else if (t == T_WAIT) {
        cs_settle(s, OP_TAKEOVER, "timeout");
        nobody_came(s);
    } else if (t == T_TALK) {
        s->talking = false;
    } else if (t == T_SILENT) {
        cs_tip(s, "silent", "两边都没说话，挂断了");
        talk_hang(s, NULL);
    } else if (t == T_IDLE && state_of(s) == CT_LISTEN && !s->wait && !ca_turn_quiet(&s->turn) &&
               (s->turn.mode == CA_MODE_AUTO || !s->engaged)) {
        bool again = s->idle_asked;
        s->idle_asked = true;
        ai_say(s, again ? ca_dialog_giveup_line() : ca_dialog_idle_line(), again ? "bye" : "idle", again ? CA_AFTER_END : CA_AFTER_LISTEN);
    }
}

/* 断了一阵又通了：之前问的、念的都当没回音 */
void talk_relink(call_session_t *s)
{
    bool gap = s->now - s->down_at >= 5000;
    cancel(s, &s->sug_id);
    if (s->rw_id) {
        cancel(s, &s->rw_id);
        owner_go(s);
        return;
    }
    if (s->ask_id) {
        cancel_reply(s);
        ask_reply(s);
        return;
    }
    if (s->say_id) {
        said_lost(s);
    }
    if (gap && state_of(s) == CT_LISTEN && !s->wait && !ca_turn_quiet(&s->turn)) {
        ai_say(s, "不好意思，刚才断了一下，您接着说。", "reply", CA_AFTER_LISTEN);
    }
}

/* ---- 开始、结束 ---- */

static bool says_ai(const char *t)
{
    static const char *const kw[] = {"AI", "ai", "Ai", "ＡＩ", "人工智能", "机器人", NULL};
    return ca_has(t, t + strlen(t), kw);
}

/* 没写怎么称呼对方时，「喂，{caller}？」念成「喂？」 */
static void drop_caller(char *t)
{
    static const char k[] = "{caller}";
    static const char *const comma[] = {"，", "、", ",", NULL};
    char *p;
    while ((p = strstr(t, k))) {
        const char *q = p + sizeof(k) - 1, *e = q + strlen(q);
        if (p == t) {
            q += ca_at(q, e, comma);
        }
        for (int i = 0; comma[i] && ca_at(q, e, ca_marks); i++) {
            if (ca_ends_with(t, (size_t)(p - t), comma[i])) {
                p -= strlen(comma[i]);
                break;
            }
        }
        memmove(p, q, (size_t)(e - q) + 1);
    }
}

/* 第一句。开了告知（或者要留录音）就一定说得出自己是 AI、在录音，不管开场白是谁写的 */
static void greet(const call_session_t *s, char *out, size_t cap)
{
    char t[256], call[40];
    size_t n = 0;
    const char *he = cs_he(s);
    bool tell = s->cfg.disclose || s->cfg.keep_audio, known = cs_trusted(s);
    const char *own = s->persona.greeting[0] ? s->persona.greeting : s->set.opener;
    t[0] = '\0';
    if (own[0]) {
        const ca_kv_t kv[] = {{"caller", s->persona.call_them}, {NULL, NULL}};
        char own_t[sizeof(s->set.opener)], *f;
        ca_copy(own_t, sizeof(own_t), own);
        if (!s->persona.call_them[0]) {
            drop_caller(own_t);
        }
        f = ca_tpl_fill(own_t, kv);
        ca_cat(t, sizeof(t), &n, f ? f : "");
        free(f);
        if (tell && !says_ai(t)) {
            snprintf(call, sizeof(call), "%s我是%s的 AI 助理。", ca_ends_mark(t, n) ? "" : "。", he);
            ca_cat(t, sizeof(t), &n, call);
        }
    } else if (tell) {
        ca_cat(t, sizeof(t), &n, "您好，");
        ca_cat(t, sizeof(t), &n, he);
        ca_cat(t, sizeof(t), &n, "现在不方便接电话，我是他的 AI 助理，");
        ca_cat(t, sizeof(t), &n, known ? "有什么事跟我说就行。" : "您是哪位？");
    } else if (known) {
        ca_cat(t, sizeof(t), &n, "喂，您好，");
        ca_cat(t, sizeof(t), &n, he);
        ca_cat(t, sizeof(t), &n, "现在不方便接，有什么事跟我说就行。");
    } else {
        ca_cat(t, sizeof(t), &n, "喂，你好，哪位？");
    }
    if (s->cfg.keep_audio) {
        ca_cat(t, sizeof(t), &n, "这通电话会录音。");
    }
    int64_t now = cs_epoch(s);
    ca_dialog_greeting(t, now ? ca_local(now, s->tz).hour : -1, out, cap);
}

void talk_begin(call_session_t *s)
{
    int64_t now = cs_epoch(s);
    ca_mode_t mode = ca_turn_resolve_mode(s->call_mode, s->persona.mode, s->set.mode);
    /* 电话是 AI 接起来的，总得有人先开口：旁听只能通话中再切 */
    ca_turn_reset(&s->turn, mode == CA_MODE_LISTEN ? CA_MODE_AUTO : mode, s->set.typed_wait_s);
    if (s->hanging || s->route.tier == CALL_TIER_BLOCK) {
        talk_hang(s, NULL);
        return;
    }
    greet(s, s->greeting, sizeof(s->greeting));
    if (s->drop) {
        size_t n = 0;
        char *t = s->greeting;
        t[0] = '\0';
        if (s->cfg.disclose || s->cfg.keep_audio) {
            ca_cat(t, sizeof(s->greeting), &n, "您好，我是");
            ca_cat(t, sizeof(s->greeting), &n, cs_he(s));
            ca_cat(t, sizeof(s->greeting), &n, "的 AI 助理。");
        }
        ca_cat(t, sizeof(s->greeting), &n, n ? "他" : cs_he(s));
        ca_cat(t, sizeof(s->greeting), &n, "现在不方便接，稍后给您回电，再见。");
    }
    ca_dialog_reset(&s->dlg, s->greeting, now ? ca_local(now, s->tz).hour : -1, s->seed);
    ca_dialog_set_sales(&s->dlg, strcmp(s->set.sales_mode, "block") ? CA_SALES_PROBE : CA_SALES_BLOCK, s->set.sales_max_turns);
    s->dlg.trusted = cs_trusted(s);
    ai_say(s, s->greeting, s->drop ? "bye" : "greeting", s->drop ? CA_AFTER_END : CA_AFTER_LISTEN);
}

void talk_stop(call_session_t *s)
{
    uint32_t ids[CA_MSGQ_MAX];
    hush(s);
    cancel_reply(s);
    cancel(s, &s->rw_id);
    cancel(s, &s->sug_id);
    wait_over(s);
    if (s->take_cmd) {         /* 「您稍等」还没念完，电话就没了 */
        cs_cmd_done(s, s->take_cmd, "call_ended", 0, NULL);
        s->take_cmd = NULL;
    }
    free(s->typed);
    s->typed = NULL;
    int n = ca_turn_drain(&s->turn, ids);
    for (int i = 0; i < n; i++) {
        cs_line_update(s, (int)ids[i], NULL, ca_turn_msg_status_name(CA_MSG_CANCELLED));
    }
    ca_turn_stop_wait(&s->turn);
    push_options(s);
    for (int i = T_SAY; i <= T_TALK; i++) {
        s->tm[i] = 0;
    }
    s->talking = s->fresh = false;
}
