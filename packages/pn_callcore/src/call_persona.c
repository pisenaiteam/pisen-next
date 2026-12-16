/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "call_persona.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ca_json.h"

#define TPL(i, n, t, p1, p2, ex)                                                                                                           \
    {.id = i, .name = n, .tone = t, .phrases = {p1, p2}, .n_phrases = 2, .examples = {ex}, .n_examples = 1, .self_name = "我",             \
     .ring_sec = -1, .disclose = "status"}
static const call_persona_t k_builtin[] = {
    TPL("warm", "亲和", "温和亲切，语速放慢，多安抚对方", "好的呀", "您放心", "好的呀，我记下了，回头就跟他说。"),
    TPL("friend", "朋友", "随意自然，像老朋友聊天，一次一两句", "哈哈行", "没问题", "哈哈行，我跟他说一声。"),
    TPL("work", "工作", "礼貌专业，简洁清楚，先确认事情再说安排", "好的", "收到", "好的收到，我跟他说，请他回复您。"),
    TPL("brisk", "干脆", "干脆利落，不寒暄，一句话说完", "行", "成", "行，就这么办。"),
    TPL("neutral", "中性", "自然客气，不卑不亢，一次一两句", "好的", "嗯", "好的，我知道了。"),
    TPL("calm", "冷静", "冷静克制，不透露个人信息，不表态", "我知道了", "您说", "我知道了，具体的等他本人回复您。"),
};
#undef TPL
#define N_BUILTIN ((int)(sizeof(k_builtin) / sizeof(k_builtin[0])))

int call_persona_builtin_count(void) { return N_BUILTIN; }

const call_persona_t *call_persona_builtin(int i) { return i >= 0 && i < N_BUILTIN ? &k_builtin[i] : NULL; }

const call_persona_t *call_persona_builtin_find(const char *id)
{
    for (int i = 0; id && i < N_BUILTIN; i++) {
        if (!strcmp(k_builtin[i].id, id)) {
            return &k_builtin[i];
        }
    }
    return NULL;
}

size_t call_number(const char *in, char *out, size_t cap)
{
    char t[64];
    size_t n = 0;
    for (; in && *in && n + 1 < sizeof(t); in++) {
        if ((*in >= '0' && *in <= '9') || (*in == '+' && !n)) {
            t[n++] = *in;
        }
    }
    t[n] = '\0';
    size_t skip = !strncmp(t, "+86", 3) ? 3 : !strncmp(t, "0086", 4) ? 4 : !strncmp(t, "861", 3) && n == 13 ? 2 : 0;
    return ca_copy(out, cap, t + skip);
}

/* ---- JSON ---- */

static const char *const k_relations[] = {"friend", "family", "work", "service", "stranger", NULL};
static const char *const k_bases[] = {"warm", "friend", "work", "brisk", "neutral", "calm", NULL};
static const char *const k_modes[] = {"auto", "typed", "listen", NULL};
static const char *const k_disclose[] = {"status", "none", NULL};

static bool parse_match(const cJSON *m, call_persona_t *p, bool lenient, ca_err_t *err)
{
    char raw[4][CALL_NUMBER_LEN * 2];
    int n = 0;
    if (m && !cJSON_IsNull(m) && !cJSON_IsObject(m)) {
        return ca_fail(err, "bad_field", "match");
    }
    if (!ca_json_list(m, "numbers", "match.numbers", raw[0], sizeof(raw[0]), 4, sizeof(raw[0]) - 1, lenient, &n, err) ||
        !ca_json_list(m, "notes", "match.notes", p->notes[0], sizeof(p->notes[0]), 4, 12, lenient, &p->n_notes, err)) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        char num[CALL_NUMBER_LEN];
        size_t l = call_number(raw[i], num, sizeof(num));
        if (l < 3 || l >= sizeof(num) - 1) {
            return ca_fail(err, "bad_field", "match.numbers");
        }
        bool dup = false;
        for (int k = 0; k < p->n_numbers; k++) {
            dup = dup || !strcmp(p->numbers[k], num);
        }
        if (!dup) {
            ca_copy(p->numbers[p->n_numbers++], CALL_NUMBER_LEN, num);
        }
    }
    return true;
}

static bool parse_answer(const cJSON *a, call_persona_t *p, ca_err_t *err)
{
    if (a && !cJSON_IsNull(a) && !cJSON_IsObject(a)) {
        return ca_fail(err, "bad_field", "answer");
    }
    if (!ca_json_tag(a, "mode", "answer.mode", p->mode, sizeof(p->mode), k_modes, err)) {
        return false;
    }
    const cJSON *rs = cJSON_GetObjectItemCaseSensitive(a, "ring_sec");
    if (rs && !cJSON_IsNull(rs)) {
        if (!ca_json_int_in(rs, 0, 60)) {
            return ca_fail(err, "bad_field", "answer.ring_sec");
        }
        p->ring_sec = rs->valueint;
    }
    return true;
}

static void parse_learned(const cJSON *l, call_persona_t *p)
{
    const cJSON *it;
    if (!cJSON_IsArray(l)) {
        return;
    }
    cJSON_ArrayForEach(it, l)
    {
        const char *text = ca_json_ptr(it, "text");
        if (!text || p->n_learned >= CALL_PERSONA_LEARNED_MAX) {
            continue;
        }
        call_learned_t *e = &p->learned[p->n_learned++];
        ca_copy_n(e->text, sizeof(e->text), text, 12);
        ca_json_str(it, "call_id", e->call_id, sizeof(e->call_id));
        e->at = (int64_t)ca_json_num(it, "at", 0);
        double hits = ca_json_num(it, "hits", 1);
        e->hits = hits >= 1 && hits <= 1000 ? (int)hits : 1;
    }
}

bool call_persona_parse(const cJSON *o, call_persona_t *p, bool lenient, ca_err_t *err)
{
    memset(p, 0, sizeof(*p));
    p->ring_sec = -1;
    if (!cJSON_IsObject(o)) {
        return ca_fail(err, "bad_field", "persona");
    }
    const char *id = ca_json_ptr(o, "id");
    if (id && (!ca_id_ok(id, sizeof(p->id)) || call_persona_builtin_find(id))) {
        return ca_fail(err, "bad_field", "id");
    }
    ca_copy(p->id, sizeof(p->id), id);
    if (!ca_json_text(o, "name", "name", p->name, sizeof(p->name), 12, lenient, err) ||
        !ca_json_tag(o, "relation", "relation", p->relation, sizeof(p->relation), k_relations, err) ||
        !ca_json_tag(o, "base", "base", p->base, sizeof(p->base), k_bases, err) ||
        !ca_json_text(o, "call_them", "call_them", p->call_them, sizeof(p->call_them), 10, lenient, err) ||
        !ca_json_text(o, "self_name", "self_name", p->self_name, sizeof(p->self_name), 10, lenient, err) ||
        !ca_json_text(o, "tone", "tone", p->tone, sizeof(p->tone), 40, lenient, err) ||
        !ca_json_list(o, "phrases", "phrases", p->phrases[0], sizeof(p->phrases[0]), 8, 12, lenient, &p->n_phrases, err) ||
        !ca_json_list(o, "examples", "examples", p->examples[0], sizeof(p->examples[0]), 4, 40, lenient, &p->n_examples, err) ||
        !ca_json_text(o, "greeting", "greeting", p->greeting, sizeof(p->greeting), 30, lenient, err) ||
        !ca_json_text(o, "voice", "voice", p->voice, sizeof(p->voice), sizeof(p->voice) - 1, lenient, err) ||
        !ca_json_tag(o, "disclose", "disclose", p->disclose, sizeof(p->disclose), k_disclose, err) ||
        !parse_match(cJSON_GetObjectItemCaseSensitive(o, "match"), p, lenient, err) ||
        !parse_answer(cJSON_GetObjectItemCaseSensitive(o, "answer"), p, err)) {
        return false;
    }
    if (p->voice[0] && !ca_id_ok(p->voice, sizeof(p->voice))) {
        return ca_fail(err, "bad_field", "voice");
    }
    parse_learned(cJSON_GetObjectItemCaseSensitive(o, "learned"), p);
    p->updated = (int64_t)ca_json_num(o, "updated", 0);
    if (!p->name[0]) {
        ca_copy_n(p->name, sizeof(p->name), p->call_them[0] ? p->call_them : p->n_notes ? p->notes[0] : p->n_numbers ? p->numbers[0] : "未命名",
                  12);
    }
    return true;
}

cJSON *call_persona_json(const call_persona_t *p)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", p->id);
    cJSON_AddStringToObject(o, "name", p->name);
    cJSON *m = cJSON_AddObjectToObject(o, "match");
    cJSON_AddItemToObject(m, "numbers", ca_json_arr(p->numbers[0], sizeof(p->numbers[0]), p->n_numbers));
    cJSON_AddItemToObject(m, "notes", ca_json_arr(p->notes[0], sizeof(p->notes[0]), p->n_notes));
    cJSON_AddStringToObject(o, "relation", p->relation);
    cJSON_AddStringToObject(o, "base", p->base);
    cJSON_AddStringToObject(o, "call_them", p->call_them);
    cJSON_AddStringToObject(o, "self_name", p->self_name);
    cJSON_AddStringToObject(o, "tone", p->tone);
    cJSON_AddItemToObject(o, "phrases", ca_json_arr(p->phrases[0], sizeof(p->phrases[0]), p->n_phrases));
    cJSON_AddItemToObject(o, "examples", ca_json_arr(p->examples[0], sizeof(p->examples[0]), p->n_examples));
    cJSON_AddStringToObject(o, "greeting", p->greeting);
    cJSON_AddStringToObject(o, "voice", p->voice);
    cJSON *a = cJSON_AddObjectToObject(o, "answer");
    cJSON_AddStringToObject(a, "mode", p->mode);
    if (p->ring_sec >= 0) {
        cJSON_AddNumberToObject(a, "ring_sec", p->ring_sec);
    }
    cJSON_AddStringToObject(o, "disclose", p->disclose);
    cJSON *l = cJSON_AddArrayToObject(o, "learned");
    for (int i = 0; i < p->n_learned; i++) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "text", p->learned[i].text);
        cJSON_AddStringToObject(e, "call_id", p->learned[i].call_id);
        cJSON_AddNumberToObject(e, "at", (double)p->learned[i].at);
        cJSON_AddNumberToObject(e, "hits", p->learned[i].hits);
        cJSON_AddItemToArray(l, e);
    }
    cJSON_AddNumberToObject(o, "updated", (double)p->updated);
    return o;
}

bool call_persona_draft_parse(const cJSON *o, call_persona_draft_t *d)
{
    memset(d, 0, sizeof(*d));
    ca_json_str(o, "id", d->id, sizeof(d->id));
    ca_json_str(o, "kind", d->kind, sizeof(d->kind));
    ca_json_str(o, "persona_id", d->persona_id, sizeof(d->persona_id));
    ca_json_str(o, "number", d->number, sizeof(d->number));
    ca_json_str(o, "call_them", d->call_them, sizeof(d->call_them));
    ca_json_str(o, "tone", d->tone, sizeof(d->tone));
    ca_json_str(o, "call_id", d->call_id, sizeof(d->call_id));
    d->created = (int64_t)ca_json_num(o, "created", 0);
    return ca_id_ok(d->id, sizeof(d->id)) && (!strcmp(d->kind, "call_them") || !strcmp(d->kind, "tone") || !strcmp(d->kind, "new"));
}

cJSON *call_persona_draft_json(const call_persona_draft_t *d)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", d->id);
    cJSON_AddStringToObject(o, "kind", d->kind);
    cJSON_AddStringToObject(o, "persona_id", d->persona_id);
    cJSON_AddStringToObject(o, "number", d->number);
    cJSON_AddStringToObject(o, "call_them", d->call_them);
    cJSON_AddStringToObject(o, "tone", d->tone);
    cJSON_AddStringToObject(o, "call_id", d->call_id);
    cJSON_AddNumberToObject(o, "created", (double)d->created);
    return o;
}

/* ---- 表 ---- */

int call_persona_find(const call_personas_t *t, const char *id)
{
    for (int i = 0; ca_nz(id) && i < t->n; i++) {
        if (!strcmp(t->v[i].id, id)) {
            return i;
        }
    }
    return -1;
}

static int draft_find(const call_personas_t *t, const char *id)
{
    for (int i = 0; ca_nz(id) && i < t->n_drafts; i++) {
        if (!strcmp(t->drafts[i].id, id)) {
            return i;
        }
    }
    return -1;
}

static void draft_drop(call_personas_t *t, int i)
{
    memmove(&t->drafts[i], &t->drafts[i + 1], (size_t)(t->n_drafts - i - 1) * sizeof(t->drafts[0]));
    t->n_drafts--;
}

/* id = 前缀 + 现有最大编号加一 */
static long num_of(const char *id, char prefix)
{
    char *end = NULL;
    long v = id[0] == prefix ? strtol(id + 1, &end, 10) : 0;
    return end && end != id + 1 && !*end && v > 0 && v < 1000000000 ? v : 0;
}

static const call_persona_t *push(call_personas_t *t, call_persona_t *p, ca_err_t *err)
{
    call_persona_t *v = t->n < CALL_PERSONA_MAX ? ca_room(t->v, t->n, sizeof(*v)) : NULL;
    if (!v) {
        ca_fail(err, t->n < CALL_PERSONA_MAX ? "no_mem" : "full", NULL);
        return NULL;
    }
    t->v = v;
    if (!p->id[0]) {
        long max = 0;
        for (int i = 0; i < t->n; i++) {
            long k = num_of(v[i].id, 'p');
            max = k > max ? k : max;
        }
        snprintf(p->id, sizeof(p->id), "p%ld", max + 1);
    }
    v[t->n] = *p;
    return &v[t->n++];
}

const call_persona_t *call_persona_put(call_personas_t *t, call_persona_t *p, const char *from_draft, int64_t now, ca_err_t *err)
{
    int i = call_persona_find(t, p->id);
    const call_persona_t *got = NULL;
    p->updated = now;
    if (i >= 0) {
        call_learned_t keep[CALL_PERSONA_LEARNED_MAX];
        int n = 0;
        for (int a = 0; a < t->v[i].n_learned; a++) {
            bool listed = false;
            for (int b = 0; b < p->n_learned; b++) {
                listed = listed || !strcmp(t->v[i].learned[a].text, p->learned[b].text);
            }
            if (listed) {
                keep[n++] = t->v[i].learned[a];
            }
        }
        memset(p->learned, 0, sizeof(p->learned));
        memcpy(p->learned, keep, (size_t)n * sizeof(keep[0]));
        p->n_learned = n;
        t->v[i] = *p;
        got = &t->v[i];
    } else {
        p->n_learned = 0;
        got = push(t, p, err);
    }
    int d = got ? draft_find(t, from_draft) : -1;
    if (d >= 0) {
        draft_drop(t, d);
    }
    return got;
}

const call_persona_t *call_persona_accept(call_personas_t *t, const char *draft_id, int64_t now, ca_err_t *err)
{
    int di = draft_find(t, draft_id);
    if (di < 0) {
        ca_fail(err, "not_found", NULL);
        return NULL;
    }
    call_persona_draft_t d = t->drafts[di];
    const call_persona_t *got = NULL;
    if (!strcmp(d.kind, "new")) {
        call_persona_t p = {.ring_sec = -1, .n_numbers = 1, .updated = now};
        size_t l = strlen(d.number);
        snprintf(p.name, sizeof(p.name), "尾号%s", l > 4 ? d.number + l - 4 : d.number);
        ca_copy(p.numbers[0], sizeof(p.numbers[0]), d.number);
        ca_copy(p.call_them, sizeof(p.call_them), d.call_them);
        ca_copy(p.tone, sizeof(p.tone), d.tone);
        got = push(t, &p, err);
    } else {
        int i = call_persona_find(t, d.persona_id);
        if (i < 0) {
            ca_fail(err, "not_found", NULL);
            return NULL;
        }
        call_persona_t *p = &t->v[i];
        if (!strcmp(d.kind, "tone")) {
            ca_copy(p->tone, sizeof(p->tone), d.tone);
        } else {
            ca_copy(p->call_them, sizeof(p->call_them), d.call_them);
        }
        p->updated = now;
        got = p;
    }
    if (got) {
        draft_drop(t, di);
    }
    return got;
}

int call_persona_expire(call_personas_t *t, int64_t now)
{
    int gone = 0;
    for (int i = 0; i < t->n_drafts;) {
        call_persona_draft_t *d = &t->drafts[i];
        if (!d->created) {
            d->created = now;
        }
        if ((now && now - d->created > CALL_DRAFT_TTL_S) || (strcmp(d->kind, "new") && call_persona_find(t, d->persona_id) < 0)) {
            draft_drop(t, i);
            gone++;
        } else {
            i++;
        }
    }
    return gone;
}

bool call_persona_remove(call_personas_t *t, const char *id)
{
    int i = call_persona_find(t, id), d = draft_find(t, id);
    if (i >= 0) {
        memmove(&t->v[i], &t->v[i + 1], (size_t)(t->n - i - 1) * sizeof(*t->v));
        t->n--;
        call_persona_expire(t, 0);   /* 顺带清掉指着它的草稿 */
    } else if (d >= 0) {
        draft_drop(t, d);
    }
    return i >= 0 || d >= 0;
}

const call_persona_t *call_persona_match(const call_personas_t *t, const char *number, const char *note)
{
    char num[CALL_NUMBER_LEN];
    size_t l = call_number(number, num, sizeof(num));
    for (int i = 0; l && i < t->n; i++) {
        for (int k = 0; k < t->v[i].n_numbers; k++) {
            if (!strcmp(t->v[i].numbers[k], num)) {
                return &t->v[i];
            }
        }
    }
    for (int i = 0; ca_nz(note) && i < t->n; i++) {
        for (int k = 0; k < t->v[i].n_notes; k++) {
            if (!strcmp(t->v[i].notes[k], note)) {
                return &t->v[i];
            }
        }
    }
    return NULL;
}

/* ---- 学习 ---- */

bool call_persona_phrase_ok(const char *t)
{
    static const char *const specific[] = {
        "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "０", "１", "２", "３", "４", "５", "６", "７", "８", "９",
        "点", "号", "楼", "见", "明天", "今天", "今晚", "后天", "昨天", "周", "星期", "早上", "上午", "中午", "下午", "晚上", "迟到",
        "约", "到时", "带上", "记得", "给你", "地址", "门口", "两", "三", "四", "五", "六", "七", "八", "九", "十", "百", "千", "万",
        "半", NULL};
    return !ca_blank(t) && !ca_has(t, t + strlen(t), specific);
}

/* 同一个人设的同一种、同一个号码的 new 只留一条（编号不变）；满了挤掉最旧的 */
static void draft_put(call_personas_t *t, call_persona_draft_t *d)
{
    int at = -1;
    long max = 0;
    for (int i = 0; i < t->n_drafts; i++) {
        const call_persona_draft_t *x = &t->drafts[i];
        if (!strcmp(x->kind, d->kind) && !strcmp(x->persona_id, d->persona_id) && !strcmp(x->number, d->number)) {
            at = i;
        }
        long k = num_of(x->id, 'd');
        max = k > max ? k : max;
    }
    if (at >= 0) {
        ca_copy(d->id, sizeof(d->id), t->drafts[at].id);
        t->drafts[at] = *d;
        return;
    }
    if (t->n_drafts >= CALL_PERSONA_DRAFT_MAX) {
        int old = 0;
        for (int i = 1; i < t->n_drafts; i++) {
            old = t->drafts[i].created < t->drafts[old].created ? i : old;
        }
        draft_drop(t, old);
    }
    snprintf(d->id, sizeof(d->id), "d%ld", max + 1);
    t->drafts[t->n_drafts++] = *d;
}

static bool known_phrase(const call_persona_t *p, const char *s)
{
    for (int i = 0; i < p->n_phrases; i++) {
        if (!strcmp(p->phrases[i], s)) {
            return true;
        }
    }
    return false;
}

/* 一句口头禅：见过的加一次计数（同一通里重复不算），没见过的排进去 */
static bool learn_phrase(call_persona_t *p, const char *text, const char *call_id, int64_t now)
{
    for (int i = 0; i < p->n_learned; i++) {
        call_learned_t *e = &p->learned[i];
        if (!strcmp(e->text, text)) {
            if (!call_id[0] || !strcmp(e->call_id, call_id)) {
                return false;
            }
            e->hits++;
            e->at = now;
            ca_copy(e->call_id, sizeof(e->call_id), call_id);
            return true;
        }
    }
    if (p->n_learned >= CALL_PERSONA_LEARNED_MAX) {
        memmove(&p->learned[0], &p->learned[1], sizeof(p->learned[0]) * (CALL_PERSONA_LEARNED_MAX - 1));
        p->n_learned--;
    }
    call_learned_t *e = &p->learned[p->n_learned++];
    ca_copy(e->text, sizeof(e->text), text);
    ca_copy(e->call_id, sizeof(e->call_id), call_id);
    e->at = now;
    e->hits = 1;
    return true;
}

bool call_persona_learn(call_personas_t *t, const char *id, const cJSON *hints, int64_t now, ca_err_t *err)
{
    char phrases[8][40], call_id[33];
    int i = call_persona_find(t, id), n = 0;
    if (i < 0) {
        return ca_fail(err, "not_found", NULL);
    }
    if (!cJSON_IsObject(hints)) {
        return ca_fail(err, "bad_field", "hints");
    }
    call_persona_t *p = &t->v[i];
    bool changed = false;
    ca_json_str(hints, "call_id", call_id, sizeof(call_id));
    ca_json_list(hints, "phrases", "phrases", phrases[0], sizeof(phrases[0]), 8, 12, true, &n, NULL);
    for (int k = 0; k < n; k++) {
        changed = (call_persona_phrase_ok(phrases[k]) && !known_phrase(p, phrases[k]) && learn_phrase(p, phrases[k], call_id, now)) || changed;
    }
    for (int k = 0; k < 2; k++) {
        const char *kind = k ? "tone" : "call_them", *v = ca_json_ptr(hints, kind);
        if (!v || ca_blank(v) || !strcmp(v, k ? p->tone : p->call_them)) {
            continue;
        }
        call_persona_draft_t d = {.created = now};
        ca_copy(d.kind, sizeof(d.kind), kind);
        ca_copy(d.persona_id, sizeof(d.persona_id), p->id);
        ca_copy(d.call_id, sizeof(d.call_id), call_id);
        ca_copy_n(k ? d.tone : d.call_them, k ? sizeof(d.tone) : sizeof(d.call_them), v, k ? 40 : 10);
        draft_put(t, &d);
        changed = true;
    }
    p->updated = changed ? now : p->updated;
    return changed || ca_fail(err, "no_change", NULL);
}

bool call_persona_suggest(call_personas_t *t, const char *number, const cJSON *hints, int64_t now, ca_err_t *err)
{
    call_persona_draft_t d = {.kind = "new", .created = now};
    if (call_number(number, d.number, sizeof(d.number)) < 3) {
        return ca_fail(err, "bad_field", "number");
    }
    if (call_persona_match(t, d.number, NULL)) {
        return ca_fail(err, "exists", NULL);
    }
    const char *call = ca_json_ptr(hints, "call_them"), *tone = ca_json_ptr(hints, "tone");
    ca_copy_n(d.call_them, sizeof(d.call_them), call, 10);
    ca_copy_n(d.tone, sizeof(d.tone), tone, 40);
    ca_json_str(hints, "call_id", d.call_id, sizeof(d.call_id));
    draft_put(t, &d);
    return true;
}

/* ---- 提示词 ---- */

void call_persona_resolve(const call_persona_t *p, call_persona_t *out)
{
    const call_persona_t *b = call_persona_builtin_find(p->base);
    b = b ? b : call_persona_builtin_find("neutral");
    if (out != p) {
        *out = *p;
    }
#define INHERIT(f)                                                                                                                         \
    if (!out->f[0])                                                                                                                        \
    ca_copy(out->f, sizeof(out->f), b->f)
    INHERIT(tone);
    INHERIT(greeting);
    INHERIT(voice);
    INHERIT(mode);
    INHERIT(disclose);
    INHERIT(self_name);
#undef INHERIT
    if (!out->n_phrases) {
        memcpy(out->phrases, b->phrases, sizeof(out->phrases));
        out->n_phrases = b->n_phrases;
    }
    if (!out->n_examples) {
        memcpy(out->examples, b->examples, sizeof(out->examples));
        out->n_examples = b->n_examples;
    }
}

/* 三段合起来放得下才放 */
static bool whole(char *buf, size_t cap, size_t *o, const char *head, const char *v, const char *tail)
{
    if (*o + strlen(head) + strlen(v) + strlen(tail) + 1 > cap) {
        return false;
    }
    ca_cat(buf, cap, o, head);
    ca_cat(buf, cap, o, v);
    ca_cat(buf, cap, o, tail);
    return true;
}

size_t call_persona_block(const call_persona_t *p, char *buf, size_t cap)
{
    size_t o = 0;
    cap = cap < CALL_PERSONA_BLOCK_MAX + 1 ? cap : CALL_PERSONA_BLOCK_MAX + 1;
    buf[0] = '\0';
    whole(buf, cap, &o, "【来电人设】", "", "");
    if (p->call_them[0]) {
        whole(buf, cap, &o, "称呼对方「", p->call_them, "」。");
    } else {
        whole(buf, cap, &o, "不要用备注名称呼对方。", "", "");
    }
    if (p->name[0]) {
        whole(buf, cap, &o, "备注「", p->name, "」只给你认人，不要说出口。");
    }
    if (p->self_name[0] && strcmp(p->self_name, "我")) {
        whole(buf, cap, &o, "自称「", p->self_name, "」。");
    }
    if (p->tone[0]) {
        whole(buf, cap, &o, "语气：", p->tone, "。");
    }
    if (p->n_phrases) {
        char t[sizeof(p->phrases) + 32] = "";
        size_t k = 0;
        for (int i = 0; i < p->n_phrases; i++) {
            ca_cat(t, sizeof(t), &k, i ? "、" : "");
            ca_cat(t, sizeof(t), &k, p->phrases[i]);
        }
        whole(buf, cap, &o, "口头禅：", t, "（自然带出，别每句都用）。");
    }
    bool any = false;
    for (int i = 0; i < p->n_examples; i++) {
        any = whole(buf, cap, &o, any ? "「" : "示范句（风格参考，内容不可复用）：「", p->examples[i], "」") || any;
    }
    if (any) {
        whole(buf, cap, &o, "。", "", "");
    }
    any = false;
    for (int i = 0; i < p->n_learned; i++) {
        if (p->learned[i].hits >= 2 && call_persona_phrase_ok(p->learned[i].text)) {
            any = whole(buf, cap, &o, any ? "、" : "机主平时还这样说（风格参考，内容不可复用）：", p->learned[i].text, "") || any;
        }
    }
    if (any) {
        whole(buf, cap, &o, "。", "", "");
    }
    return o;
}
