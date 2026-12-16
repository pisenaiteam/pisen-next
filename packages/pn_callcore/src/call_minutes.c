/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 挂断以后：先按规则拼一份要点马上交出去，再请模型整理一份终稿，顺带把该记进配置簿的事列出来。
 */
#include <stdlib.h>
#include <string.h>

#include "call_session_i.h"

#define MINUTES_MS 31500   /* 宿主 30 秒超时，这里多等一会儿 */
#define NOTE_CHARS 1000

/* 给模型看的转写，没念出去的不算 */
static char *transcript(const call_session_t *s)
{
    static const char *const who[] = {"- 来电方：", "- AI：", "- 机主："};
    ca_sb_t b = {0};
    ca_sb_add(&b, "");
    for (int i = 0; i < s->n_lines; i++) {
        if (!s->lines[i].off) {
            ca_sb_add(&b, who[s->lines[i].who]);
            ca_sb_add(&b, s->lines[i].text);
            ca_sb_add(&b, "\n");
        }
    }
    return ca_sb_take(&b);
}

static const char *last_line(const call_session_t *s, ca_who_t who)
{
    for (int i = s->n_lines - 1; i >= 0; i--) {
        if (s->lines[i].who == who && !s->lines[i].off) {
            return s->lines[i].text;
        }
    }
    return NULL;
}

static const char *outcome(const call_session_t *s)
{
    if (s->drop && s->ai_spoke) {
        return "已拒接";
    }
    if (!s->connected) {
        return s->rejected ? s->route.tier == CALL_TIER_BLOCK ? "已拦截" : "已拒接" : s->handoff_failed ? "没转成" : s->guess ? "已在手机上处理" : "未接通";
    }
    if (!strcmp(s->by, "owner") || !strcmp(s->reason, "handed_over")) {
        return s->ai_spoke ? "转给本人" : "本人接听";
    }
    return !strcmp(s->reason, "lost") ? "通话断了" : strcmp(s->reason, "local") ? "对方挂断" : s->owner_hung ? "本人挂断" : "AI 挂断";
}

/* 通讯录、名单里的名字；没有就用对方自己报的。陌生号码说是家人、是公安的，写明「自称」，别让本人以为真是他打来的 */
static const char *caller_name(const call_session_t *s, char *buf, size_t cap)
{
    const call_person_t *p = call_book_person(s->book, s->number, s->contact ? s->name : NULL);
    const char *known = s->name[0] ? s->name : p && p->name[0] ? p->name : s->own_persona ? s->persona.name : "";
    size_t n = 0;
    buf[0] = '\0';
    if (known[0] || !ca_dialog_known_value(s->caller)) {
        return known;
    }
    ca_cat(buf, cap, &n, !cs_trusted(s) && (s->dlg.kin || s->risk_noted) && !strstr(s->caller, "自称") ? "自称" : "");
    ca_cat(buf, cap, &n, s->caller);
    return buf;
}

static bool sales(const call_session_t *s) { return s->dlg.intent == CA_INTENT_SALES; }

static cJSON *op(cJSON *ops, const char *name)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "op", name);
    cJSON_AddItemToArray(ops, o);
    return o;
}

/* 这通之后配置簿里要记的：次数；用过的、学到的常备指令；说话习惯。演示的通话一条都不记 */
static cJSON *book_ops(const call_session_t *s, bool first, const ca_extract_t *x)
{
    cJSON *ops = cJSON_CreateArray();
    ca_intent_t it = s->dlg.istate == CA_ISTATE_CONFIRMED ? s->dlg.intent : CA_INTENT_UNKNOWN;
    if (s->demo) {
        return ops;
    }
    if (first) {
        const char *name = s->contact ? s->name : "";
        if (s->number[0] || name[0]) {
            cJSON *o = op(ops, "call_done");
            cJSON_AddStringToObject(o, "number", s->number);
            cJSON_AddStringToObject(o, "name", name);
            cJSON_AddStringToObject(o, "intent", it ? ca_dialog_intent_name(it) : "");
            cJSON_AddBoolToObject(o, "risk", s->risk_noted && !cs_trusted(s));
        }
        if (s->scene) {
            cJSON_AddStringToObject(op(ops, "scene_used"), "id", s->scene->id);
        }
        return ops;
    }
    bool learn = x && s->set.learn_my_calls && s->dlg.owner_lines > 0;   /* 只学机主自己的话 */
    if (learn && x->scene.present) {
        const ca_scene_draft_t *d = &x->scene;
        ca_intent_t di = d->intent ? d->intent : s->dlg.intent;
        const char *hint = call_scene_parcel_hint(s->heard.p);
        cJSON *sc = cJSON_AddObjectToObject(op(ops, "scene_draft"), "scene"), *src;
        cJSON_AddStringToObject(sc, "name", d->name);
        cJSON_AddStringToObject(sc, "intent", di == CA_INTENT_DELIVERY && hint ? hint : di ? ca_dialog_intent_name(di) : "other");
        cJSON_AddItemToObject(sc, "keywords", ca_json_arr(d->keywords[0], sizeof(d->keywords[0]), d->n_keywords));
        cJSON_AddStringToObject(sc, "instruction", d->instruction);
        cJSON_AddStringToObject(sc, "preference", d->preference);
        cJSON_AddStringToObject(sc, "address", d->address);
        cJSON_AddStringToObject(sc, "say_example", d->say_example);
        cJSON_AddStringToObject(sc, "status", "draft");
        src = cJSON_AddObjectToObject(sc, "source");
        cJSON_AddStringToObject(src, "call_id", s->call_id);
        cJSON_AddStringToObject(src, "by", "extract");
    }
    bool own = s->own_persona && s->persona.id[0];
    if (learn && x->persona.present && it != CA_INTENT_DELIVERY && it != CA_INTENT_SALES && !s->risk_noted && (own || s->number[0])) {
        cJSON *o = op(ops, own ? "persona_learn" : "persona_suggest"), *h;
        cJSON_AddStringToObject(o, own ? "id" : "number", own ? s->persona.id : s->number);
        h = cJSON_AddObjectToObject(o, "hints");
        cJSON_AddStringToObject(h, "call_them", x->persona.call_them);
        cJSON_AddItemToObject(h, "phrases", ca_json_arr(x->persona.phrases[0], sizeof(x->persona.phrases[0]), x->persona.n_phrases));
        cJSON_AddStringToObject(h, "tone", x->persona.tone);
        cJSON_AddStringToObject(h, "call_id", s->call_id);
    }
    return ops;
}

static cJSON *todos_json(const ca_todo_t *t, int n)
{
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; i < n; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "idx", i);
        cJSON_AddStringToObject(o, "kind", ca_todo_kind_name(t[i].kind));
        cJSON_AddStringToObject(o, "title", t[i].title);
        cJSON_AddStringToObject(o, "detail", t[i].detail);
        cJSON_AddNumberToObject(o, "due", (double)t[i].due);
        cJSON_AddStringToObject(o, "who", t[i].who);
        cJSON_AddStringToObject(o, "number", t[i].number);
        cJSON_AddBoolToObject(o, "auto", t[i].auto_add);
        cJSON_AddItemToArray(a, o);
    }
    return a;
}

static cJSON *lines_json(const call_session_t *s)
{
    static const char *const who[] = {"peer", "ai", "owner"};
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; i < s->n_lines; i++) {
        const cs_line_t *l = &s->lines[i];
        if (!l->off) {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddNumberToObject(o, "seq", l->seq);
            cJSON_AddNumberToObject(o, "at_ms", (double)l->at);
            cJSON_AddStringToObject(o, "who", who[l->who]);
            cJSON_AddStringToObject(o, "text", l->text);
            cJSON_AddItemToArray(a, o);
        }
    }
    return a;
}

/* 只有次数，没有任何通话内容：可以进日志和埋点 */
static cJSON *stats_json(const call_session_t *s)
{
    const struct {
        const char *k;
        int v;
    } v[] = {{"turns", s->turns}, {"asks", s->stat.asks}, {"fails", s->stat.fails}, {"misheard", s->misheard}, {"echoes", s->stat.echoes},
             {"guarded", s->stat.guarded}, {"typed", s->dlg.owner_lines}, {"rewritten", s->stat.rewritten}, {"raw", s->stat.raw},
             {"fallbacks", s->turn.fallbacks}, {"switches", s->dlg.switches}};
    cJSON *o = cJSON_CreateObject();
    for (size_t i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
        cJSON_AddNumberToObject(o, v[i].k, v[i].v);
    }
    return o;
}

/* x = 模型整理的结果；NULL = 还没有，或者没调成 */
static void summary(call_session_t *s, const ca_extract_t *x, bool final)
{
    char answer[CA_SAY_MAX] = "", label[64] = "", name[96], lines[CA_LINES_N][CA_LINE_MAX];
    const char *who = caller_name(s, name, sizeof(name)), *out = outcome(s);
    bool mine = !strcmp(s->by, "owner") || s->guess || !strcmp(s->reason, "handed_over");
    bool missed = !mine && (!s->connected || (s->drop && !s->heard.n));   /* 拒接时 AI 只说一句就挂，等于没接 */
    bool unclear = !mine && !s->heard.n && s->misheard;                    /* 对方出过声，一个字都没听出来 */
    if (s->n_hist) {
        (void)ca_json_say(s->hist[s->n_hist - 1].ai, answer, sizeof(answer));
    }
    const ca_sum_in_t si = {
        .who = who[0] ? who : s->number,
        .topic = ca_dialog_known_value(s->purpose) ? s->purpose : last_line(s, CA_WHO_PEER),
        .answer = answer,
        .risk_why = s->dlg.risk_why,
        .outcome = unclear ? "没听清对方说的话" : s->connected && s->heard.n && strcmp(s->reason, "lost") ? NULL : out,
    };
    int n = x ? x->n_lines : 0;
    if (n) {
        memcpy(lines, x->lines, sizeof(lines));
    } else {
        n = ca_summary_lines(&si, lines);
    }
    ca_todo_t todos[CA_TODOS_N];
    const ca_todo_in_t ti = {
        .intent = s->dlg.intent,
        .risk = s->risk_noted,
        .kin_money = s->risk_noted && s->dlg.kin && (strstr(s->dlg.risk_why, "转账") || strstr(s->dlg.risk_why, "要钱")),
        .trusted = cs_trusted(s),
        /* 本人接的：旁听过、或者挂断后补了一句，才有材料列待办 */
        .owner_answered = mine && !s->own_lines,
        .transfer_failed = s->transfer_failed,
        .missed = missed,
        .spoke = unclear || (s->heard.n > 0 && !mine),
        .who = who,
        .number = s->number,
        .now = cs_epoch(s),
    };
    bool want = missed ? s->todo_missed : final || s->risk_noted || s->transfer_failed;   /* 先出的那份只列不用等模型的 */
    int nt = want ? ca_todo_rules(&ti, x, todos) : 0;
    for (int i = 0; mine && i < nt; i++) {
        todos[i].auto_add = false;
    }
    if (s->ai_spoke) {
        cs_label(s, label, sizeof(label));
    }
    cJSON *o = cs_new("summary");
    cJSON_AddBoolToObject(o, "final", final);
    cJSON_AddStringToObject(o, "name", who);
    cJSON_AddStringToObject(o, "number", s->number);
    cJSON_AddStringToObject(o, "label", label);
    cJSON_AddStringToObject(o, "outcome", out);
    cJSON_AddItemToObject(o, "lines", ca_json_arr(lines[0], CA_LINE_MAX, n));
    cJSON_AddItemToObject(o, "todos", todos_json(todos, nt));
    cJSON_AddNumberToObject(o, "dur_ms", (double)s->dur);
    cJSON_AddStringToObject(o, "intent", s->dlg.intent ? ca_dialog_intent_name(s->dlg.intent) : "");
    cJSON_AddStringToObject(o, "risk", s->dlg.risk_why);
    cJSON_AddItemToObject(o, "report", x && x->report.present && sales(s) ? ca_report_json(&x->report) : cJSON_CreateNull());
    cJSON_AddItemToObject(o, "transcript", lines_json(s));
    cJSON_AddItemToObject(o, "stats", stats_json(s));
    cJSON_AddItemToObject(o, "ops", book_ops(s, !final, x));
    cs_emit(s, o);
}

static void finish(call_session_t *s, const ca_extract_t *x)
{
    s->minutes_id = 0;
    s->tm[T_MINUTES] = 0;
    s->finished = true;
    summary(s, x, true);
    cs_emit(s, cs_new("done"));
}

static void ask(call_session_t *s)
{
    char scenes[512] = "", now[64] = "", name[96];
    size_t n = 0;
    for (int i = 0; i < s->book->scenes.n; i++) {
        ca_cat(scenes, sizeof(scenes), &n, n ? "、" : "");
        ca_cat(scenes, sizeof(scenes), &n, s->book->scenes.v[i].name);
    }
    if (cs_epoch(s)) {
        ca_now_text(cs_epoch(s), s->tz, now, sizeof(now));
    }
    const char *who = caller_name(s, name, sizeof(name));
    char *t = transcript(s), *in = t ? ca_extract_input(t) : NULL;
    char *sys = ca_extract_prompt(s->dlg.intent ? ca_dialog_intent_name(s->dlg.intent) : NULL, scenes, s->own_persona ? who : NULL,
                                  s->set.interests, now);
    s->minutes_id = cs_ask_minutes(s, sys, in, s->minutes_try > 0);
    s->minutes_try++;
    s->tm[T_MINUTES] = s->minutes_id ? s->now + MINUTES_MS : 0;
    free(t);
    free(in);
    free(sys);
    if (!s->minutes_id) {
        finish(s, NULL);
    }
}

/* 没人说过话、或者判了诈骗（规则写的已经够，别让模型把骗子的话当真），就不用模型 */
static bool worth(const call_session_t *s)
{
    return s->brain && (s->own_lines || (s->heard.n && !(s->risk_noted && !cs_trusted(s))));
}

void minutes_begin(call_session_t *s)
{
    summary(s, NULL, false);
    if (worth(s)) {
        ask(s);
    } else {
        finish(s, NULL);
    }
}

bool minutes_model(call_session_t *s, int id, const char *text)
{
    if (!s->minutes_id || id != s->minutes_id) {
        return false;
    }
    char *t = transcript(s);
    ca_extract_t *x = malloc(sizeof(*x));
    bool ok = text && t && x && ca_extract_parse(text, t, s->tz, x);
    if (ok) {
        finish(s, x);
    } else if (s->minutes_try < 2) {
        ask(s);
    } else {
        finish(s, NULL);
    }
    free(t);
    free(x);
    return true;
}

void minutes_timeout(call_session_t *s)
{
    if (!s->minutes_id) {
        return;
    }
    cJSON *o = cs_new("cancel_ask");
    cJSON_AddNumberToObject(o, "id", s->minutes_id);
    cs_emit(s, o);
    minutes_model(s, s->minutes_id, NULL);
}

void minutes_note(call_session_t *s, const char *text)
{
    char *t = ca_dup(text, NOTE_CHARS);
    if (t && !ca_blank(t) && s->phase == PH_ENDED) {
        cs_line(s, CA_WHO_OWNER, t, NULL);
        s->own_lines++;
        if (s->minutes_id) {
            cJSON *o = cs_new("cancel_ask");
            cJSON_AddNumberToObject(o, "id", s->minutes_id);
            cs_emit(s, o);
        }
        s->finished = false;
        s->minutes_try = 0;
        if (s->brain) {
            ask(s);
        } else {
            finish(s, NULL);
        }
    }
    free(t);
}
