/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "call_session_i.h"

#define RING_MS       60000            /* 响这么久还没结果就当结束 */
#define HANDOFF_MS    15000
#define LEFT_MS       1000             /* 信息晚到、等待时间变短时，至少再留这么久让本人看见 */
#define OP_MS         6000
#define CLOSE_MS      5000             /* 已经挂断 / 拒接，「结束」的消息没来 */
#define GUESS_MS      15000            /* 猜是本人接的：这么久之内云端报接通，仍算转给了 AI */
#define LINK_MS       30000
#define CALL_MS       3600000
#define QUIET_MS      30000            /* 旁听时没人声，又不知道电话什么时候结束 */
#define QUIET_ASK_MS  10000

static const char *const k_phase[] = {"ringing", "handoff", "ai", "owner", "ended"};
static const char *const k_op[OP_N] = {"answer", "reject", "handoff", "hangup", "takeover", "speaker", "listen"};

/* ---- 输出 ---- */

cJSON *cs_new(const char *what)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "do", what);
    return o;
}

void cs_emit(call_session_t *s, cJSON *o)
{
    char *t = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    char **v = t ? ca_room(s->out, s->out_n, sizeof(*v)) : NULL;
    if (!v) {
        free(t);
        return;
    }
    s->out = v;
    v[s->out_n++] = t;
}

char *call_session_next(call_session_t *s)
{
    if (s->out_head == s->out_n) {
        s->out_head = s->out_n = 0;
        return NULL;
    }
    char *t = s->out[s->out_head];
    s->out[s->out_head++] = NULL;
    return t;
}

void cs_tip(call_session_t *s, const char *code, const char *text)
{
    cJSON *o = cs_new("tip");
    cJSON_AddStringToObject(o, "code", code);
    cJSON_AddStringToObject(o, "text", text);
    cs_emit(s, o);
}

void cs_cmd_done(call_session_t *s, const char *cmd, const char *err, int seq, const char *cid)
{
    cJSON *o = cs_new("cmd_done");
    cJSON_AddStringToObject(o, "cmd", cmd);
    cJSON_AddBoolToObject(o, "ok", !err);
    if (err) {
        cJSON_AddStringToObject(o, "err", err);
    }
    if (seq) {
        cJSON_AddNumberToObject(o, "seq", seq);
    }
    if (ca_nz(cid)) {
        cJSON_AddStringToObject(o, "cid", cid);
    }
    cs_emit(s, o);
}

void cs_phone(call_session_t *s, op_t op, const char *cmd, bool on, const char *sms)
{
    cJSON *o = cs_new("phone");
    cJSON_AddStringToObject(o, "op", k_op[op]);
    if (op == OP_SPEAKER || op == OP_LISTEN) {
        cJSON_AddBoolToObject(o, "on", on);
    }
    if (op == OP_HANDOFF) {
        cJSON_AddBoolToObject(o, "drop", s->drop);
    }
    if (ca_nz(sms)) {
        cJSON_AddStringToObject(o, "sms", sms);
    }
    cs_emit(s, o);
    s->op_wait[op] = true;
    s->op_on[op] = on;
    s->op_cmd[op] = cmd;
    /* 转接这两样要等对方接通，另有时限 */
    s->tm[T_OP + op] = op == OP_HANDOFF || op == OP_TAKEOVER ? 0 : s->now + OP_MS;
}

bool cs_settle(call_session_t *s, op_t op, const char *err)
{
    if (!s->op_wait[op]) {
        return false;
    }
    s->op_wait[op] = false;
    s->tm[T_OP + op] = 0;
    if (s->op_cmd[op]) {
        cs_cmd_done(s, s->op_cmd[op], err, 0, NULL);
    }
    s->op_cmd[op] = NULL;
    return true;
}

static void line_out(call_session_t *s, int seq, ca_who_t who, const char *text, bool partial, const char *st)
{
    static const char *const nm[] = {"peer", "ai", "owner"};
    cJSON *o = cs_new("line");
    cJSON_AddNumberToObject(o, "seq", seq);
    cJSON_AddStringToObject(o, "who", nm[who]);
    cJSON_AddStringToObject(o, "text", text);
    if (partial) {
        cJSON_AddTrueToObject(o, "partial");
    }
    if (st) {
        cJSON_AddStringToObject(o, "st", st);
    }
    cs_emit(s, o);
}

int cs_line(call_session_t *s, ca_who_t who, const char *text, const char *st)
{
    /* 半句先占了号的，整句接着用同一个 */
    int seq = who == CA_WHO_PEER && s->part_seq ? s->part_seq : ++s->seq;
    s->part_seq = who == CA_WHO_PEER ? 0 : s->part_seq;
    cs_line_t *v = s->n_lines < CS_LINES_MAX ? ca_room(s->lines, s->n_lines, sizeof(*v)) : NULL;
    char *t = v ? ca_dup(text, SIZE_MAX) : NULL;
    if (v) {
        s->lines = v;
    }
    if (t) {
        v[s->n_lines++] = (cs_line_t){.seq = seq, .who = who, .at = s->now - s->t0, .text = t};
    }
    line_out(s, seq, who, text, false, st);
    return seq;
}

void cs_line_update(call_session_t *s, int seq, const char *text, const char *st)
{
    for (int i = s->n_lines - 1; i >= 0; i--) {
        cs_line_t *l = &s->lines[i];
        if (l->seq == seq) {
            char *t = text && strcmp(text, l->text) ? ca_dup(text, SIZE_MAX) : NULL;
            if (t) {
                free(l->text);
                l->text = t;
            }
            l->off = !strcmp(st, "failed") || !strcmp(st, "cancelled");
            line_out(s, seq, l->who, l->text, false, st);
            return;
        }
    }
}

/* ---- 谁打来的 ---- */

int64_t cs_epoch(const call_session_t *s) { return s->epoch ? s->epoch + (s->now - s->t0) / 1000 : 0; }

const char *cs_he(const call_session_t *s) { return s->set.owner_call[0] ? s->set.owner_call : "他"; }

bool cs_trusted(const call_session_t *s) { return s->route.tier == CALL_TIER_KNOWN || s->route.tier == CALL_TIER_VIP; }

/* 从自己的云端号码打来的 = AI 把电话转回给本人 */
static bool from_relay(const call_session_t *s) { return s->cfg.relay_no[0] && !strcmp(s->number, s->cfg.relay_no); }

static void reroute(call_session_t *s)
{
    const call_persona_t *p = call_persona_match(&s->book->personas, s->number, s->contact ? s->name : NULL);
    s->route = call_route(s->book, &s->cfg, s->number, s->name, s->contact, p, s->owner, cs_epoch(s));
    s->own_persona = p != NULL;
    if (!p && s->route.tier != CALL_TIER_BLOCK) {
        int i = call_persona_find(&s->book->personas, s->set.persona);
        p = i >= 0 ? &s->book->personas.v[i] : call_persona_builtin_find(s->set.persona);
    }
    call_persona_resolve(p ? p : call_persona_builtin_find(s->route.persona), &s->persona);
    if (!s->own_persona) {
        s->persona.name[0] = '\0';   /* 这是模板的名字，不是这个人的备注 */
    }
    s->dlg.trusted = cs_trusted(s);
}

static bool may_handoff(const call_session_t *s)
{
    return s->brain && !s->down && (s->can & CAN_HANDOFF) && s->system && !s->busy_call && !from_relay(s) && s->route.tier != CALL_TIER_BLOCK;
}

static void update_ring(call_session_t *s)
{
    if (s->phase != PH_RINGING) {
        return;
    }
    s->tm[T_HANDOFF] = 0;
    if (s->route.tier == CALL_TIER_BLOCK && !from_relay(s)) {
        if (!s->rejected && !s->no_auto && (s->can & CAN_REJECT)) {
            s->rejected = true;
            cs_phone(s, OP_REJECT, NULL, true, NULL);
        }
        return;
    }
    if (may_handoff(s) && !s->no_auto && !s->rejected && s->route.wait_ms >= 0) {
        int64_t at = (s->route.from_number ? s->at_number : s->at_ring) + s->route.wait_ms;
        s->tm[T_HANDOFF] = at < s->now + LEFT_MS ? s->now + LEFT_MS : at;
    }
}

/* 名字栏里其实是号码：iPhone 对没存过的人这样给 */
static bool is_number(const char *t)
{
    return t[0] && strspn(t, "0123456789+-() ") == strlen(t) && strcspn(t, "0123456789") < strlen(t);
}

static void read_info(call_session_t *s, const cJSON *o)
{
    const cJSON *num = cJSON_GetObjectItemCaseSensitive(o, "number"), *name = cJSON_GetObjectItemCaseSensitive(o, "name");
    const cJSON *note = cJSON_GetObjectItemCaseSensitive(o, "owner_note"), *can = cJSON_GetObjectItemCaseSensitive(o, "can");
    const char *owner = ca_json_ptr(o, "owner");
    if (cJSON_IsString(num)) {
        call_number(num->valuestring, s->number, sizeof(s->number));
    }
    if (cJSON_IsString(name)) {
        ca_copy_n(s->name, sizeof(s->name), name->valuestring, 20);
        s->contact = ca_json_bool(o, "contact", false);
        if (is_number(s->name)) {
            if (!s->number[0]) {
                call_number(s->name, s->number, sizeof(s->number));
            }
            s->name[0] = '\0';
        }
    }
    if (s->at_number < 0 && (s->number[0] || s->name[0])) {
        s->at_number = s->now;
    }
    s->can = ca_json_int_in(can, 0, 0xFFFF) ? (unsigned)can->valueint : s->can;
    s->owner = owner ? call_owner_parse(owner) : s->owner;
    if (cJSON_IsString(note)) {
        ca_copy_n(s->owner_note, sizeof(s->owner_note), note->valuestring, 40);
    }
    s->free_at = (int64_t)ca_json_num(o, "free_at", (double)s->free_at);
    s->busy_call = ca_json_bool(o, "busy_call", s->busy_call);
    s->brain = ca_json_bool(o, "brain", s->brain);
}

/* ---- 状态 ---- */

static unsigned can_now(const call_session_t *s)
{
    switch (s->phase) {
    case PH_RINGING:
        return s->rejected ? 0 : s->can & (CAN_ANSWER | CAN_REJECT | CAN_SMS | (may_handoff(s) ? CAN_HANDOFF : 0u));
    case PH_AI:
        return s->hanging || s->remote ? 0 : (s->can & (CAN_HANGUP | CAN_TAKEOVER)) | CAN_SAY | CAN_MODE;
    case PH_OWNER:
        return s->hanging ? 0 : s->can & (CAN_HANGUP | CAN_SPEAKER | CAN_LISTEN);
    default:
        return 0;
    }
}

void cs_label(const call_session_t *s, char *out, size_t cap)
{
    const char *hint = s->dlg.intent == CA_INTENT_DELIVERY ? call_scene_parcel_hint(s->heard.p) : NULL;
    ca_dialog_intent_label(&s->dlg, hint && !strcmp(hint, "delivery") ? "外卖" : NULL, s->urgency, out, cap);
}

static void label_of(const call_session_t *s, char *out, size_t cap)
{
    out[0] = '\0';
    if (s->phase == PH_RINGING || s->phase == PH_HANDOFF) {
        const char *t = from_relay(s) ? "转给你" : s->route.tier == CALL_TIER_BLOCK ? "名单里拦下的号码" : s->busy_call ? "又来一通"
                        : s->route.tier == CALL_TIER_SERVICE ? "常送东西的号码" : "";
        if (!t[0] && s->route.repeat > 1) {
            snprintf(out, cap, "刚打过，第 %d 次", s->route.repeat);
        } else {
            ca_copy(out, cap, t);
        }
        return;
    }
    if (s->ai_spoke) {
        cs_label(s, out, cap);
    }
    if (!out[0] && s->guess) {
        ca_copy(out, cap, "已在手机上处理");
    }
}

static void push_state(call_session_t *s)
{
    char label[64];
    const call_person_t *p = call_book_person(s->book, s->number, s->contact ? s->name : NULL);
    label_of(s, label, sizeof(label));
    cJSON *o = cs_new("state");
    cJSON_AddStringToObject(o, "phase", k_phase[s->phase]);
    cJSON_AddStringToObject(o, "name", s->name[0] ? s->name : p ? p->name : "");
    cJSON_AddStringToObject(o, "number", s->number);
    cJSON_AddStringToObject(o, "label", label);
    cJSON_AddStringToObject(o, "by", s->by);
    cJSON_AddStringToObject(o, "reason", s->reason);
    cJSON_AddNumberToObject(o, "can", can_now(s));
    cJSON_AddStringToObject(o, "tier", call_tier_name(s->route.tier));
    cJSON_AddNumberToObject(o, "repeat", s->route.repeat);
    cJSON_AddBoolToObject(o, "demo", s->demo);
    if (s->phase == PH_AI && !s->remote) {
        cJSON_AddStringToObject(o, "mode", ca_dialog_mode_name(s->turn.mode));
        cJSON_AddStringToObject(o, "risk", s->dlg.risk_why);
    }
    if (s->phase == PH_OWNER) {
        cJSON_AddBoolToObject(o, "listening", s->listening);
    }
    if (s->connected && s->epoch) {
        cJSON_AddNumberToObject(o, "started", (double)(s->epoch + (s->at_conn - s->t0) / 1000));
    }
    if (s->phase == PH_ENDED) {
        cJSON_AddNumberToObject(o, "dur_ms", (double)s->dur);
    }
    /* 倒数按到点的时刻比，没变就不重发；发出去的是剩多少 */
    int64_t at = s->phase == PH_RINGING && !s->down ? s->tm[T_HANDOFF] : 0;
    cJSON *left = at ? cJSON_AddNumberToObject(o, "handoff_ms", (double)at) : NULL;
    char *key = cJSON_PrintUnformatted(o);
    if (key && (!s->last_state || strcmp(key, s->last_state))) {
        free(s->last_state);
        s->last_state = key;
        if (left) {
            cJSON_SetNumberValue(left, (double)(at - s->now));
        }
        cs_emit(s, o);
        return;
    }
    free(key);
    cJSON_Delete(o);
}

/* ---- 阶段 ---- */

static bool will_todo(const call_session_t *s)
{
    return s->cfg.missed_todo && (s->number[0] || s->name[0]) && s->route.tier != CALL_TIER_BLOCK && !from_relay(s);
}

/* 往后没有要等的了：按了还没回音的都给个交代，计时全停 */
static void stop_all(call_session_t *s)
{
    for (int i = 0; i < OP_N; i++) {
        cs_settle(s, (op_t)i, i == OP_HANGUP || i == OP_REJECT ? NULL : "call_ended");
    }
    memset(s->tm, 0, sizeof(s->tm));
}

void cs_end(call_session_t *s, const char *reason)
{
    if (s->phase == PH_ENDED) {
        return;
    }
    if (s->phase == PH_AI && !s->remote) {
        talk_stop(s);
    }
    stop_all(s);
    /* 响着就断了 = 没接到 */
    s->reason = s->phase == PH_RINGING && !s->rejected && !strcmp(reason, "remote") ? "missed" : s->rejected && !s->connected ? "rejected" : reason;
    s->dur = s->connected ? s->now - s->at_conn : 0;
    s->phase = PH_ENDED;
    s->listening = false;
    s->todo_missed = will_todo(s);
    push_state(s);
    minutes_begin(s);
}

static void handoff_fail(call_session_t *s)
{
    s->handoff_failed = true;
    cs_tip(s, "handoff_failed", will_todo(s) ? "没转成，已记到待办" : "没转成");
    cs_end(s, "lost");
}

static void handoff(call_session_t *s, bool drop, const char *cmd)
{
    s->drop = drop;
    s->tm[T_HANDOFF] = 0;
    s->tm[T_PHASE] = s->now + HANDOFF_MS;
    s->phase = PH_HANDOFF;
    s->by = "ai";
    cs_phone(s, OP_HANDOFF, cmd, true, NULL);
}

static void listen_clock(call_session_t *s)
{
    bool on = s->phase == PH_OWNER && s->listening && !s->ends;
    s->tm[T_SILENT] = on ? s->now + QUIET_MS : 0;
    s->tm[T_WAIT] = 0;
}

static void op_result(call_session_t *s, op_t op, bool ok, const char *err)
{
    if (!cs_settle(s, op, ok ? NULL : ca_nz(err) ? err : "failed")) {
        return;
    }
    if (op == OP_HANDOFF) {
        if (!ok) {
            handoff_fail(s);
        }
    } else if (op == OP_TAKEOVER) {
        if (!ok) {
            talk_takeover_failed(s);
        }
    } else if (op == OP_LISTEN) {
        s->listening = ok ? s->op_on[op] : s->listening;
        if (ok && !s->listening && !s->ends) {
            cs_end(s, "guess");    /* 不知道电话完没完，不听了就当讲完 */
            return;
        }
        s->tm[T_PHASE] = s->listening && !s->ends ? s->at_conn + CALL_MS : s->tm[T_PHASE];
        listen_clock(s);
    } else if (ok) {
        if (op == OP_REJECT) {
            cs_tip(s, "rejected", s->route.tier == CALL_TIER_BLOCK ? "已拦下" : will_todo(s) ? "已拒接，记到待办" : "已拒接");
        }
        s->answered = s->answered || op == OP_ANSWER;
        s->tm[T_PHASE] = op == OP_SPEAKER ? s->tm[T_PHASE] : s->now + CLOSE_MS;
    } else if (op == OP_HANGUP) {
        s->hanging = s->phase == PH_AI;   /* AI 已经道别了，不再接着聊 */
        s->tm[T_PHASE] = s->now + RING_MS;
        cs_tip(s, "hangup_failed", "没挂断，请在手机上挂断");
    } else {
        /* 不重试：号码已经换了人的话会误拒下一通。本人明确动过手，也不再自动交给 AI */
        s->rejected = op == OP_REJECT ? false : s->rejected;
        s->no_auto = s->no_auto || op != OP_SPEAKER;
        cs_tip(s, "op_failed", "没成功，请在手机上操作");
        update_ring(s);
    }
}

static void active(call_session_t *s, const char *by)
{
    bool ai = !strcmp(by, "ai"), guess = !strcmp(by, "guess"), talking = s->phase == PH_AI || s->phase == PH_OWNER;
    /* 已经知道谁在讲了，猜的、迟到的都不算数；只有 AI 在讲时本人接过去、猜成本人接的以后来了准信例外 */
    if (s->phase == PH_ENDED || (talking && (guess || (!s->guess && (ai || s->phase == PH_OWNER))))) {
        return;
    }
    if (guess && (s->rejected || s->phase == PH_HANDOFF)) {
        op_result(s, OP_REJECT, true, NULL);   /* 是我们拒的、转走的，来电通知当然没了，不是本人接的 */
        return;
    }
    s->tm[T_HANDOFF] = s->tm[T_PHASE] = 0;
    s->guess = guess;
    s->connected = s->connected || !guess;
    s->rejected = false;       /* 拒接以后网络转给了 AI：算 AI 接的 */
    if (!ai && s->phase == PH_AI) {
        talk_stop(s);
    } else if (ai || !talking) {
        s->at_conn = s->now;   /* AI 转给本人的，时长从 AI 接起算 */
    }
    s->answered = false;
    s->by = ai ? "ai" : "owner";
    s->reason = guess ? "guess" : "none";
    s->phase = ai ? PH_AI : PH_OWNER;
    cs_settle(s, OP_HANDOFF, NULL);
    cs_settle(s, OP_ANSWER, ai ? "late" : NULL);
    cs_settle(s, OP_REJECT, ai ? NULL : "late");   /* 网络转给了 AI = 拒成了 */
    cs_settle(s, OP_TAKEOVER, NULL);
    if (ai && s->remote) {
        stop_all(s);
        s->finished = true;    /* 往后归云端那份会话 */
        push_state(s);
        cs_emit(s, cs_new("done"));
    } else if (ai) {
        s->tm[T_PHASE] = s->now + CALL_MS;
        talk_begin(s);
    } else if (!s->ends) {
        s->tm[T_PHASE] = s->now + (guess ? GUESS_MS : CALL_MS);
    }
}

/* ---- 命令 ---- */

/* 上一次按的还没回音又按了一下：一样的算已经在做了，反着的要等 */
static const char *press(call_session_t *s, op_t op, const char *cmd, bool on, const char *sms)
{
    if (s->op_wait[op]) {
        return s->op_on[op] == on ? NULL : "busy";
    }
    cs_phone(s, op, cmd, on, sms);
    return "";
}

static const char *cmd_ringing(call_session_t *s, const char *cmd, const char *arg, bool drop)
{
    if (!strcmp(cmd, "answer") || !strcmp(cmd, "takeover")) {
        if (!(can_now(s) & CAN_ANSWER)) {
            return "not_supported";
        }
        s->no_auto = true;
        update_ring(s);
        return press(s, OP_ANSWER, cmd, true, NULL);
    }
    if (!strcmp(cmd, "reject") || !strcmp(cmd, "hangup")) {
        if (!(can_now(s) & CAN_REJECT) || (ca_nz(arg) && !(s->can & CAN_SMS))) {
            return "not_supported";
        }
        if (drop && may_handoff(s)) {
            handoff(s, true, cmd);
            return "";
        }
        s->rejected = true;
        update_ring(s);
        return press(s, OP_REJECT, cmd, true, arg);
    }
    if (!strcmp(cmd, "handoff")) {
        if (!may_handoff(s)) {
            return "not_supported";
        }
        handoff(s, false, cmd);
        return "";
    }
    if (!strcmp(cmd, "dismiss")) {
        s->no_auto = true;   /* 这一通别交给 AI，让它响着 */
        update_ring(s);
        return NULL;
    }
    if (!strcmp(cmd, "mode")) {
        if (ca_dialog_mode_parse(arg) < 0) {
            return "bad_arg";
        }
        ca_copy(s->call_mode, sizeof(s->call_mode), arg);
        return NULL;
    }
    return "no_call";
}

static const char *cmd_owner(call_session_t *s, const char *cmd, const char *arg)
{
    static const struct {
        const char *cmd;
        op_t op;
        unsigned can;
    } k[] = {{"hangup", OP_HANGUP, CAN_HANGUP}, {"speaker", OP_SPEAKER, CAN_SPEAKER}, {"listen", OP_LISTEN, CAN_LISTEN}};
    if (s->hanging) {
        return "call_ending";
    }
    for (int i = 0; i < 3; i++) {
        if (!strcmp(cmd, k[i].cmd)) {
            if (!(can_now(s) & k[i].can)) {
                return "not_supported";
            }
            s->hanging = k[i].op == OP_HANGUP;
            return press(s, k[i].op, k[i].cmd, !(arg && !strcmp(arg, "off")), NULL);
        }
    }
    if (!strcmp(cmd, "dismiss")) {
        if (!s->ends) {
            cs_end(s, "guess");   /* 背夹不知道电话完没完，本人说完了 */
        }
        return NULL;
    }
    return !strcmp(cmd, "answer") || !strcmp(cmd, "takeover") ? NULL : "not_supported";
}

/* 返回 NULL = 马上就成了，"" = 结果另外回，其它 = 错误码。cmd 是下面表里的那一份，可以一直留着 */
static const char *command(call_session_t *s, const char *cmd, const cJSON *ev)
{
    const char *arg = ca_json_ptr(ev, "arg");
    if (!strcmp(cmd, "silence")) {
        return NULL;   /* 停的是背夹自己的振动，这里没事可做 */
    }
    if (!strcmp(cmd, "note") || !strcmp(cmd, "callback") || !strcmp(cmd, "todo_accept")) {
        return "not_supported";   /* 挂断以后的事，宿主自己做 */
    }
    if (s->phase == PH_ENDED || s->finished) {
        return "no_call";
    }
    if (s->phase == PH_HANDOFF) {
        return "busy";
    }
    if (s->phase == PH_RINGING) {
        return s->rejected ? "call_ending" : cmd_ringing(s, cmd, arg, ca_json_bool(ev, "drop", false));
    }
    if (s->phase == PH_OWNER) {
        return cmd_owner(s, cmd, arg);
    }
    if (!strcmp(cmd, "dismiss")) {
        talk_dismiss(s);
        return NULL;
    }
    if (s->hanging) {
        return "call_ending";
    }
    if (!strcmp(cmd, "say")) {
        const cJSON *raw = cJSON_GetObjectItemCaseSensitive(ev, "raw");
        talk_say(s, arg, cJSON_IsBool(raw) ? cJSON_IsTrue(raw) : -1, ca_json_ptr(ev, "cid"));
        return "";
    }
    if (!strcmp(cmd, "mode") || !strcmp(cmd, "listen")) {
        const char *m = !strcmp(cmd, "listen") ? arg && !strcmp(arg, "off") ? "auto" : "listen" : arg;
        if (ca_dialog_mode_parse(m) < 0 || (!strcmp(m, "listen") && !strcmp(s->backend, "relay"))) {
            return "bad_arg";
        }
        talk_mode(s, m);
        return NULL;
    }
    if (!strcmp(cmd, "takeover") || !strcmp(cmd, "answer")) {
        if (!(s->can & CAN_TAKEOVER)) {
            return "not_supported";
        }
        talk_takeover(s, cmd);
        return "";
    }
    if (!strcmp(cmd, "hangup") || !strcmp(cmd, "reject")) {
        if (!(s->can & CAN_HANGUP)) {
            return "not_supported";
        }
        s->owner_hung = true;
        talk_hang(s, cmd);
        return "";
    }
    return "not_supported";
}

/* ---- 计时 ---- */

static void fire(call_session_t *s, int t)
{
    if (t >= T_OP) {
        op_result(s, (op_t)(t - T_OP), false, "timeout");
    } else if (t == T_HANDOFF) {
        handoff(s, false, NULL);
    } else if (t == T_PHASE) {
        if (s->phase == PH_HANDOFF) {
            cs_settle(s, OP_HANDOFF, "timeout");
            handoff_fail(s);
        } else if (s->phase == PH_RINGING && s->answered) {
            active(s, "guess");        /* 手机说接了，接通的消息没来 */
        } else if (s->phase == PH_AI && !s->hanging) {
            talk_hang(s, NULL);        /* 一通最多聊这么久 */
        } else {
            cs_end(s, s->phase == PH_RINGING ? "missed" : s->hanging ? "local" : "guess");
        }
    } else if (t == T_MINUTES) {
        minutes_timeout(s);
    } else if (s->phase == PH_OWNER) {
        if (t == T_SILENT) {
            cs_tip(s, "still_on", "通话结束了吗？");
            s->tm[T_WAIT] = s->now + QUIET_ASK_MS;
        } else if (t == T_WAIT) {
            cs_end(s, "guess");
        }
    } else if (s->phase == PH_AI) {
        talk_fire(s, t);
    }
}

/* 断网时只等这一个：响铃和本人通话不靠网络，别的等太久就算了 */
static int64_t link_limit(const call_session_t *s)
{
    return s->phase == PH_OWNER || s->finished ? INT64_MAX : s->down_at + (s->phase == PH_RINGING ? RING_MS : LINK_MS);
}

static int soonest(const call_session_t *s)
{
    int k = -1;
    for (int i = 0; i < T_N; i++) {
        k = s->tm[i] && (k < 0 || s->tm[i] < s->tm[k]) ? i : k;
    }
    return k;
}

static void run(call_session_t *s)
{
    if (s->down) {
        if (s->now >= link_limit(s)) {
            if (s->phase == PH_ENDED) {
                minutes_timeout(s);
            } else {
                cs_tip(s, "link_down", "网络断了，这通没接完");
                cs_end(s, s->phase == PH_RINGING ? "missed" : "lost");
            }
            s->down = false;
        }
        return;
    }
    for (int i = 0; i < 64; i++) {   /* 一次迟到的 tick 可能补好几个；设上限防止互相触发 */
        if (s->phase == PH_AI && !s->finished) {
            talk_tick(s);
        }
        int t = soonest(s);
        if (t < 0 || s->tm[t] > s->now) {
            break;
        }
        s->tm[t] = 0;
        fire(s, t);
    }
}

int64_t call_session_deadline(const call_session_t *s)
{
    int64_t at = INT64_MAX;
    if (s->down) {
        at = link_limit(s);
    } else {
        int t = soonest(s);
        at = t >= 0 ? s->tm[t] : at;
        int64_t n = s->phase == PH_AI && !s->finished ? talk_next(s) : INT64_MAX;
        at = n < at ? n : at;
    }
    return at == INT64_MAX ? -1 : at;
}

static void link_set(call_session_t *s, bool up)
{
    if (up == !s->down) {
        return;
    }
    s->down = !up;
    if (!up) {
        s->down_at = s->now;
        return;
    }
    int64_t gap = s->now - s->down_at;
    for (int i = 0; i < T_N; i++) {
        s->tm[i] += s->tm[i] ? gap : 0;
    }
    if (s->phase == PH_AI && !s->remote) {
        ca_turn_shift(&s->turn, gap);
        talk_relink(s);
    } else if (s->phase == PH_RINGING) {
        s->tm[T_PHASE] -= s->tm[T_PHASE] ? gap : 0;   /* 手机照样在响 */
        update_ring(s);
    } else if (s->phase == PH_ENDED && s->minutes_id) {
        minutes_timeout(s);      /* 断网前问的多半收不到了 */
    }
}

/* ---- 喂入 ---- */

static void hear(call_session_t *s, const cJSON *ev)
{
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(ev, "text");
    const char *text = cJSON_IsString(t) ? t->valuestring : "", *who = ca_json_ptr(ev, "who");
    bool listen = s->phase == PH_OWNER && s->listening;
    if (s->phase != PH_AI && !listen) {
        return;
    }
    if (ca_json_bool(ev, "partial", false)) {
        char *c = ca_dup(text, 200);
        if (c && c[0]) {
            s->part_seq = s->part_seq ? s->part_seq : ++s->seq;
            s->talking = true;
            s->tm[T_TALK] = s->phase == PH_AI ? s->now + 20000 : 0;
            line_out(s, s->part_seq, CA_WHO_PEER, c, true, NULL);
        }
        free(c);
    } else if (s->phase == PH_AI) {
        talk_hear(s, text, ca_json_bool(ev, "fail", false));
    } else {
        char *c = ca_dup(text, 1000);
        if (c && !ca_blank(c)) {
            cs_line(s, who && !strcmp(who, "owner") ? CA_WHO_OWNER : CA_WHO_PEER, c, NULL);
            s->own_lines++;
        }
        free(c);
    }
    if (listen) {
        listen_clock(s);
    }
    if (s->part_seq && !ca_json_bool(ev, "partial", false)) {
        line_out(s, s->part_seq, CA_WHO_PEER, "", false, NULL);   /* 半句最后没认出来：撤掉 */
        s->part_seq = 0;
    }
}

/* 字段是 set 里的哪一个（返回表里那份）；没给返回 dflt，不认识返回 NULL */
static const char *pick(const cJSON *o, const char *key, const char *const *set, const char *dflt)
{
    const char *v = ca_json_ptr(o, key);
    for (int i = 0; v && set[i]; i++) {
        if (!strcmp(v, set[i])) {
            return set[i];
        }
    }
    return v ? NULL : dflt;
}

static const char *handle(call_session_t *s, const char *k, const cJSON *ev)
{
#define IS(x) (!strcmp(k, x))
    const cJSON *jid = cJSON_GetObjectItemCaseSensitive(ev, "id");
    int id = ca_json_int_in(jid, 1, INT32_MAX) ? jid->valueint : 0;
    if (IS("tick")) {
        return NULL;
    }
    if (IS("info")) {
        read_info(s, ev);
        if (s->phase != PH_ENDED) {
            reroute(s);
            update_ring(s);
        }
        return NULL;
    }
    if (IS("active")) {
        static const char *const who[] = {"owner", "ai", "guess", NULL};
        const char *by = pick(ev, "by", who, NULL);
        if (!by) {
            return "bad_field:by";
        }
        active(s, by);
        return NULL;
    }
    if (IS("ended")) {
        static const char *const why[] = {"none", "remote", "local", "rejected", "missed", "handed_over", "lost", "guess", NULL};
        const char *r = pick(ev, "reason", why, "none");
        cs_end(s, r ? r : "none");   /* 原因不认识，结束了总是真的 */
        return r ? NULL : "bad_field:reason";
    }
    if (IS("hear")) {
        hear(s, ev);
        return NULL;
    }
    if (IS("talking")) {
        bool on = ca_json_bool(ev, "on", true);
        if (s->phase == PH_AI) {
            s->talking = on;
            s->tm[T_TALK] = on ? s->now + 20000 : 0;
        } else {
            listen_clock(s);
        }
        return NULL;
    }
    if (IS("model") || IS("model_fail")) {
        const cJSON *t = cJSON_GetObjectItemCaseSensitive(ev, "text");
        const char *text = IS("model") && cJSON_IsString(t) ? t->valuestring : NULL;
        if (!id) {
            return "bad_field:id";
        }
        if (!minutes_model(s, id, text)) {
            talk_model(s, id, text);
        }
        return NULL;
    }
    if (IS("said")) {
        if (!id) {
            return "bad_field:id";
        }
        talk_said(s, id, ca_json_bool(ev, "ok", true));
        return NULL;
    }
    if (IS("op")) {
        const char *op = ca_json_ptr(ev, "op");
        for (int i = 0; op && i < OP_N; i++) {
            if (!strcmp(op, k_op[i])) {
                op_result(s, (op_t)i, ca_json_bool(ev, "ok", false), ca_json_ptr(ev, "err"));
                return NULL;
            }
        }
        return "bad_field:op";
    }
    if (IS("cmd")) {
        static const char *const k_cmd[] = {"answer", "reject", "handoff", "hangup", "takeover", "say", "mode", "listen", "silence", "note",
                                            "callback", "todo_accept", "dismiss", "speaker", NULL};
        const char *cmd = pick(ev, "cmd", k_cmd, NULL);
        if (!cmd) {
            return "bad_field:cmd";
        }
        const char *err = command(s, cmd, ev);
        if (!err || err[0]) {
            cs_cmd_done(s, cmd, err, 0, ca_json_ptr(ev, "cid"));
        }
        return NULL;
    }
    if (IS("typing")) {
        talk_typing(s);
        return NULL;
    }
    if (IS("link")) {
        link_set(s, ca_json_bool(ev, "up", true));
        return NULL;
    }
    if (IS("note")) {
        minutes_note(s, ca_json_ptr(ev, "text"));
        return NULL;
    }
#undef IS
    return "bad_field:ev";
}

const char *call_session_feed(call_session_t *s, const cJSON *ev, int64_t now)
{
    const char *k = ca_json_ptr(ev, "ev");
    s->now = now > s->now ? now : s->now;
    if (s->finished && k && strcmp(k, "note") && strcmp(k, "cmd")) {
        return NULL;   /* 完了以后只认补一句；命令照样要有个回音 */
    }
    const char *err = k ? handle(s, k, ev) : "bad_field:ev";
    run(s);
    if (s->phase != PH_ENDED && !s->finished) {
        push_state(s);
    }
    return err;
}

/* ---- 生死 ---- */

call_session_t *call_session_new(call_book_t *book, const cJSON *start, int64_t now, ca_err_t *err)
{
    static const char *const backends[] = {"ancs", "phone", "relay", "sim", NULL}, *const stages[] = {"ring", "ai", NULL};
    const char *id = ca_json_ptr(start, "call_id"), *backend = pick(start, "backend", backends, "phone"), *stage = pick(start, "stage", stages, "ring");
    const char *app = ca_json_ptr(start, "app"), *mode = ca_json_ptr(start, "mode");
    const cJSON *patch = cJSON_GetObjectItemCaseSensitive(start, "settings"), *tz = cJSON_GetObjectItemCaseSensitive(start, "tz_min"),
                *seed = cJSON_GetObjectItemCaseSensitive(start, "seed");
    call_settings_t set = book->set;
    if (!ca_id_ok(id, sizeof(((call_session_t *)0)->call_id)) || !backend || !stage) {
        ca_fail(err, "bad_field", !backend ? "backend" : !stage ? "stage" : "call_id");
        return NULL;
    }
    if (patch && !cJSON_IsNull(patch) && !call_settings_patch(&set, patch, err)) {
        return NULL;
    }
    call_session_t *s = calloc(1, sizeof(*s));
    if (!s) {
        ca_fail(err, "no_mem", NULL);
        return NULL;
    }
    s->book = call_book_keep(book);
    s->set = set;
    call_cfg_parse(cJSON_GetObjectItemCaseSensitive(start, "cfg"), &s->cfg);
    ca_copy(s->call_id, sizeof(s->call_id), id);
    ca_copy(s->backend, sizeof(s->backend), backend);
    ca_copy(s->call_mode, sizeof(s->call_mode), ca_dialog_mode_parse(mode) >= 0 ? mode : "");
    s->demo = ca_json_bool(start, "demo", !strcmp(backend, "sim"));
    s->remote = ca_json_bool(start, "remote", false);
    s->system = !app || strcmp(app, "other");
    s->brain = true;
    s->ends = ca_json_bool(start, "ends", true);
    s->epoch = (int64_t)ca_json_num(start, "epoch", 0);
    s->tz = ca_json_int_in(tz, -840, 840) ? tz->valueint : 480;
    s->seed = ca_json_int_in(seed, 0, INT32_MAX) ? (unsigned)seed->valueint : 0;
    s->drop = ca_json_bool(start, "drop", false);
    s->t0 = s->now = s->at_ring = now;
    s->at_number = -1;
    s->by = s->reason = "none";
    read_info(s, start);
    reroute(s);
    if (!strcmp(stage, "ai")) {
        active(s, "ai");
    } else {
        s->tm[T_PHASE] = now + RING_MS;
        update_ring(s);
    }
    push_state(s);
    return s;
}

void call_session_free(call_session_t *s)
{
    if (!s) {
        return;
    }
    for (int i = s->out_head; i < s->out_n; i++) {
        free(s->out[i]);
    }
    for (int i = 0; i < s->n_lines; i++) {
        free(s->lines[i].text);
    }
    for (int i = 0; i < s->n_hist; i++) {
        free(s->hist[i].user);
        free(s->hist[i].ai);
    }
    for (int i = 0; i < s->n_said; i++) {
        free(s->said[i].text);
    }
    free(s->out);
    free(s->lines);
    free(s->last_state);
    free(s->heard.p);
    free(s->told.p);
    free(s->unsent);
    free(s->say_text);
    free(s->next_say);
    free(s->typed);
    call_book_free(s->book);
    free(s);
}
