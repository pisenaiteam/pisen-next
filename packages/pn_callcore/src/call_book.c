/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "call_book.h"

#include <stdlib.h>
#include <string.h>

#include "ca_json.h"

/* ---- 设置 ---- */

static const char *const k_mode[] = {"auto", "typed", "listen", NULL};
static const char *const k_sales[] = {"probe", "block", NULL};

typedef struct {
    const char *key;
    enum { F_BOOL, F_INT, F_TAG, F_ID, F_TEXT } type;
    size_t off, cap;
    int lo, hi;                 /* F_TEXT 时 hi = 最多几个字 */
    const char *const *set;
} field_t;
#define OFF(f) offsetof(call_settings_t, f), sizeof(((call_settings_t *)0)->f)
static const field_t k_fields[] = {
    {"mode", F_TAG, OFF(mode), 0, 0, k_mode},
    {"typed_wait_s", F_INT, OFF(typed_wait_s), 5, 60, NULL},
    {"polish", F_BOOL, OFF(polish), 0, 0, NULL},
    {"sales_mode", F_TAG, OFF(sales_mode), 0, 0, k_sales},
    {"sales_max_turns", F_INT, OFF(sales_max_turns), 1, 12, NULL},
    {"interests", F_TEXT, OFF(interests), 0, 120, NULL},
    {"persona", F_ID, OFF(persona), 0, 0, NULL},
    {"voice", F_ID, OFF(voice), 0, 0, NULL},
    {"opener", F_TEXT, OFF(opener), 0, 40, NULL},
    {"learn_my_calls", F_BOOL, OFF(learn_my_calls), 0, 0, NULL},
    {"tell_address", F_BOOL, OFF(tell_address), 0, 0, NULL},
    {"owner_call", F_TEXT, OFF(owner_call), 0, 10, NULL},
    {"owner_name", F_TEXT, OFF(owner_name), 0, 10, NULL},
};
#define N_FIELDS (sizeof(k_fields) / sizeof(k_fields[0]))

bool call_settings_patch(call_settings_t *io, const cJSON *patch, ca_err_t *err)
{
    call_settings_t s = *io;
    if (!cJSON_IsObject(patch)) {
        return ca_fail(err, "bad_field", "settings");
    }
    for (size_t i = 0; i < N_FIELDS; i++) {
        const field_t *f = &k_fields[i];
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(patch, f->key);
        char *at = (char *)&s + f->off;
        if (!v) {
            continue;
        }
        bool ok = cJSON_IsString(v);
        switch (f->type) {
        case F_BOOL:
            ok = cJSON_IsBool(v);
            *(bool *)at = cJSON_IsTrue(v);
            break;
        case F_INT:
            ok = ca_json_int_in(v, f->lo, f->hi);
            *(int *)at = ok ? v->valueint : 0;
            break;
        case F_TAG:
            ok = ok && v->valuestring[0];
            break;
        case F_ID:
            ok = ok && (!v->valuestring[0] || ca_id_ok(v->valuestring, f->cap));
            break;
        case F_TEXT:
            break;
        }
        if (!ok) {
            return ca_fail(err, "bad_field", f->key);
        }
        if (f->type == F_TAG ? !ca_json_tag(patch, f->key, f->key, at, f->cap, f->set, err)
                             : f->type >= F_ID && !ca_json_text(patch, f->key, f->key, at, f->cap, f->type == F_ID ? (int)f->cap : f->hi, false, err)) {
            return false;
        }
    }
    if (cJSON_GetObjectItemCaseSensitive(patch, "private") &&
        !ca_json_list(patch, "private", "private", s.secrets[0], sizeof(s.secrets[0]), 8, 40, false, &s.n_secrets, err)) {
        return false;
    }
    *io = s;
    return true;
}

static cJSON *settings_json(const call_settings_t *s)
{
    cJSON *o = cJSON_CreateObject();
    for (size_t i = 0; i < N_FIELDS; i++) {
        const field_t *f = &k_fields[i];
        const char *at = (const char *)s + f->off;
        if (f->type == F_BOOL) {
            cJSON_AddBoolToObject(o, f->key, *(const bool *)at);
        } else if (f->type == F_INT) {
            cJSON_AddNumberToObject(o, f->key, *(const int *)at);
        } else {
            cJSON_AddStringToObject(o, f->key, at);
        }
    }
    cJSON_AddItemToObject(o, "private", ca_json_arr(s->secrets[0], sizeof(s->secrets[0]), s->n_secrets));
    return o;
}

/* ---- 名单 ---- */

static const char *const k_tiers[] = {"vip", "known", "service", "block", NULL};

static int person_find(const call_book_t *b, const char *number, const char *name)
{
    char num[CALL_NUMBER_LEN];
    call_number(number, num, sizeof(num));
    for (int i = 0; num[0] && i < b->n_people; i++) {
        if (!strcmp(b->people[i].number, num)) {
            return i;
        }
    }
    for (int i = 0; ca_nz(name) && i < b->n_people; i++) {
        if (!strcmp(b->people[i].name, name)) {
            return i;
        }
    }
    return -1;
}

const call_person_t *call_book_person(const call_book_t *b, const char *number, const char *name)
{
    int i = person_find(b, number, name);
    return i < 0 ? NULL : &b->people[i];
}

/* 名单里的这一条是不是说的同一个：号码一样；或者有一边没号码、名字一样 */
static int person_same(const call_book_t *b, const call_person_t *p)
{
    int i = person_find(b, p->number, NULL);
    for (int k = 0; i < 0 && p->name[0] && k < b->n_people; k++) {
        i = !strcmp(b->people[k].name, p->name) && (!p->number[0] || !b->people[k].number[0]) ? k : -1;
    }
    return i;
}

static bool person_parse(const cJSON *o, call_person_t *p, bool lenient, ca_err_t *err)
{
    memset(p, 0, sizeof(*p));
    if (!cJSON_IsObject(o)) {
        return ca_fail(err, "bad_field", "person");
    }
    const char *num = ca_json_ptr(o, "number");
    if (num && call_number(num, p->number, sizeof(p->number)) < 3) {
        return ca_fail(err, "bad_field", "number");
    }
    if (!ca_json_text(o, "name", "name", p->name, sizeof(p->name), 12, lenient, err) ||
        !ca_json_text(o, "note", "note", p->note, sizeof(p->note), 20, lenient, err) ||
        !ca_json_tag(o, "tier", "tier", p->tier, sizeof(p->tier), k_tiers, err)) {
        return false;
    }
    if (!p->number[0] && !p->name[0]) {
        return ca_fail(err, "bad_field", "number");
    }
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(o, "seen");
    static const char *const keys[] = {"calls", "deliveries", "scams", "streak"};
    int *const to[] = {&p->calls, &p->deliveries, &p->scams, &p->streak};
    for (int i = 0; i < 4; i++) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(s, keys[i]);
        *to[i] = ca_json_int_in(v, 0, 1000000) ? v->valueint : 0;
    }
    p->last = (int64_t)ca_json_num(s, "last", 0);
    return true;
}

static cJSON *person_json(const call_person_t *p)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "number", p->number);
    cJSON_AddStringToObject(o, "name", p->name);
    cJSON_AddStringToObject(o, "note", p->note);
    cJSON_AddStringToObject(o, "tier", p->tier);
    cJSON *s = cJSON_AddObjectToObject(o, "seen");
    cJSON_AddNumberToObject(s, "calls", p->calls);
    cJSON_AddNumberToObject(s, "deliveries", p->deliveries);
    cJSON_AddNumberToObject(s, "scams", p->scams);
    cJSON_AddNumberToObject(s, "streak", p->streak);
    cJSON_AddNumberToObject(s, "last", (double)p->last);
    return o;
}

/* 满了先挤掉最久没来电、本人也没指定过的 */
static call_person_t *person_add(call_book_t *b, const call_person_t *p, ca_err_t *err)
{
    if (b->n_people >= CALL_PEOPLE_MAX) {
        int old = -1;
        for (int i = 0; i < b->n_people; i++) {
            if (!b->people[i].tier[0] && !b->people[i].note[0] && (old < 0 || b->people[i].last < b->people[old].last)) {
                old = i;
            }
        }
        if (old < 0) {
            ca_fail(err, "full", NULL);
            return NULL;
        }
        b->people[old] = *p;
        return &b->people[old];
    }
    call_person_t *v = ca_room(b->people, b->n_people, sizeof(*v));
    if (!v) {
        ca_fail(err, "no_mem", NULL);
        return NULL;
    }
    b->people = v;
    v[b->n_people] = *p;
    return &v[b->n_people++];
}

static bool hotwords_set(call_book_t *b, const cJSON *req, bool lenient, ca_err_t *err)
{
    char(*v)[CALL_HOTWORD_LEN] = calloc(CALL_HOTWORD_MAX, sizeof(*v));
    int n = 0;
    if (!v) {
        return ca_fail(err, "no_mem", NULL);
    }
    if (!ca_json_list(req, "hotwords", "hotwords", v[0], sizeof(v[0]), CALL_HOTWORD_MAX, 10, lenient, &n, err)) {
        free(v);
        return false;
    }
    free(b->hotwords);
    b->hotwords = v;
    b->n_hotwords = n;
    return true;
}

/* ---- 整份 ---- */

static void seed(call_book_t *b)
{
    static const struct {
        const char *name, *intent, *instruction, *example;
    } k[] = {
        {"快递放门口", "express", "放门口就行，不用打电话。", "放门口就行，辛苦了。"},
        {"外卖放门口", "delivery", "放门口就行，不用敲门。", "放门口就行，不用敲门，谢谢啊。"},
        {"工作来电", "work", "说他现在不方便接，问清什么事，忙完让他回电。", "他现在不方便接，您说什么事，我让他忙完回您。"},
        {"亲友约事", "friend", "约见面、约时间都不替他答应，说晚点让他自己回。", "行，我跟他说，让他晚点回你。"},
    };
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        call_scene_t s = {0};
        ca_copy(s.name, sizeof(s.name), k[i].name);
        ca_copy(s.intent, sizeof(s.intent), k[i].intent);
        ca_copy(s.instruction, sizeof(s.instruction), k[i].instruction);
        ca_copy(s.preference, sizeof(s.preference), k[i].instruction);
        ca_copy(s.say_example, sizeof(s.say_example), k[i].example);
        call_scene_put(&b->scenes, &s, 0, NULL);
    }
}

static const cJSON *arr_of(const cJSON *root, const char *key)
{
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(root, key);
    return cJSON_IsArray(a) ? a : NULL;
}

static void load(call_book_t *b, const cJSON *root)
{
    const cJSON *it, *a;
    /* 设置逐项读：一项坏了（比如新版 App 写了这版不认识的取值）只丢那一项 */
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(root, "settings"))
    {
        cJSON *one = cJSON_CreateObject();
        if (it->string && cJSON_AddItemReferenceToObject(one, it->string, (cJSON *)it)) {
            b->dropped += !call_settings_patch(&b->set, one, NULL);
        }
        cJSON_Delete(one);
    }
    a = arr_of(root, "scenes");
    cJSON_ArrayForEach(it, a)
    {
        call_scene_t s;
        bool ok = b->scenes.n < CALL_SCENE_MAX && call_scene_parse(it, &s, true, NULL) && s.id[0] && call_scene_find(&b->scenes, s.id) < 0;
        call_scene_t *v = ok ? ca_room(b->scenes.v, b->scenes.n, sizeof(*v)) : NULL;
        if (v) {
            b->scenes.v = v;
            v[b->scenes.n++] = s;
        }
        b->dropped += !v;
    }
    a = arr_of(root, "personas");
    cJSON_ArrayForEach(it, a)
    {
        call_persona_t p;
        bool ok = b->personas.n < CALL_PERSONA_MAX && call_persona_parse(it, &p, true, NULL) && p.id[0] &&
                  call_persona_find(&b->personas, p.id) < 0;
        call_persona_t *v = ok ? ca_room(b->personas.v, b->personas.n, sizeof(*v)) : NULL;
        if (v) {
            b->personas.v = v;
            v[b->personas.n++] = p;
        }
        b->dropped += !v;
    }
    a = arr_of(root, "persona_drafts");
    cJSON_ArrayForEach(it, a)
    {
        call_persona_draft_t d;
        bool ok = b->personas.n_drafts < CALL_PERSONA_DRAFT_MAX && call_persona_draft_parse(it, &d);
        if (ok) {
            b->personas.drafts[b->personas.n_drafts++] = d;
        }
        b->dropped += !ok;
    }
    a = arr_of(root, "people");
    cJSON_ArrayForEach(it, a)
    {
        call_person_t p;
        b->dropped += !(b->n_people < CALL_PEOPLE_MAX && person_parse(it, &p, true, NULL) && person_same(b, &p) < 0 && person_add(b, &p, NULL));
    }
    hotwords_set(b, root, true, NULL);
}

call_book_t *call_book_new(const char *json, int64_t now, ca_err_t *err)
{
    call_book_t *b = calloc(1, sizeof(*b));
    if (!b) {
        ca_fail(err, "no_mem", NULL);
        return NULL;
    }
    atomic_init(&b->refs, 1);
    b->set = (call_settings_t){.mode = "auto", .typed_wait_s = 15, .sales_mode = "probe", .sales_max_turns = 6, .learn_my_calls = true};
    if (!json) {
        seed(b);
        return b;
    }
    cJSON *root = cJSON_Parse(json);
    const char *schema = ca_json_ptr(root, "schema");
    if (!cJSON_IsObject(root) || !schema || strcmp(schema, CALL_BOOK_SCHEMA)) {
        ca_fail(err, cJSON_IsObject(root) ? "bad_schema" : "bad_json", NULL);
        cJSON_Delete(root);
        call_book_free(b);
        return NULL;
    }
    load(b, root);
    cJSON_Delete(root);
    call_scene_expire(&b->scenes, now);
    call_persona_expire(&b->personas, now);
    call_scene_sort(&b->scenes);
    return b;
}

call_book_t *call_book_keep(call_book_t *b)
{
    atomic_fetch_add(&b->refs, 1);
    return b;
}

void call_book_free(call_book_t *b)
{
    if (b && atomic_fetch_sub(&b->refs, 1) == 1) {
        free(b->scenes.v);
        free(b->personas.v);
        free(b->people);
        free(b->hotwords);
        free(b);
    }
}

static cJSON *scenes_json(const call_book_t *b)
{
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; i < b->scenes.n; i++) {
        cJSON_AddItemToArray(a, call_scene_json(&b->scenes.v[i]));
    }
    return a;
}

static cJSON *personas_json(const call_book_t *b)
{
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; i < b->personas.n; i++) {
        cJSON_AddItemToArray(a, call_persona_json(&b->personas.v[i]));
    }
    return a;
}

static cJSON *drafts_json(const call_book_t *b)
{
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; i < b->personas.n_drafts; i++) {
        cJSON_AddItemToArray(a, call_persona_draft_json(&b->personas.drafts[i]));
    }
    return a;
}

static cJSON *people_json(const call_book_t *b)
{
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; i < b->n_people; i++) {
        cJSON_AddItemToArray(a, person_json(&b->people[i]));
    }
    return a;
}

char *call_book_json(const call_book_t *b)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "schema", CALL_BOOK_SCHEMA);
    cJSON_AddItemToObject(o, "settings", settings_json(&b->set));
    cJSON_AddItemToObject(o, "scenes", scenes_json(b));
    cJSON_AddItemToObject(o, "personas", personas_json(b));
    cJSON_AddItemToObject(o, "persona_drafts", drafts_json(b));
    cJSON_AddItemToObject(o, "people", people_json(b));
    cJSON_AddItemToObject(o, "hotwords", ca_json_arr(b->hotwords ? b->hotwords[0] : NULL, CALL_HOTWORD_LEN, b->n_hotwords));
    char *t = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    return t;
}

/* ---- 操作 ---- */

static bool op_scene_put(call_book_t *b, const cJSON *op, int64_t now, cJSON *out, ca_err_t *err)
{
    const cJSON *js = cJSON_GetObjectItemCaseSensitive(op, "scene");
    const char *id = ca_json_ptr(op, "id"), *st = ca_json_ptr(op, "status");
    const call_scene_t *got = NULL;
    if (js || !id) {
        call_scene_t s;
        got = call_scene_parse(js, &s, false, err) ? call_scene_put(&b->scenes, &s, now, err) : NULL;
    } else if (call_scene_st_parse(st) < 0) {
        ca_fail(err, "bad_field", "status");
    } else {
        got = call_scene_set_st(&b->scenes, id, (call_scene_st_t)call_scene_st_parse(st), now, err);
    }
    if (got) {
        cJSON_AddItemToObject(out, "scene", call_scene_json(got));
    }
    return got;
}

static bool op_scene_draft(call_book_t *b, const cJSON *op, int64_t now, cJSON *out, ca_err_t *err)
{
    call_scene_t s;
    bool dup;
    if (!call_scene_parse(cJSON_GetObjectItemCaseSensitive(op, "scene"), &s, true, err)) {
        return false;
    }
    const call_scene_t *got = call_scene_add_draft(&b->scenes, &s, now, &dup, err);
    if (got) {
        cJSON_AddItemToObject(out, "scene", call_scene_json(got));
        cJSON_AddBoolToObject(out, "dup", dup);
    }
    return got;
}

static bool op_persona_put(call_book_t *b, const cJSON *op, int64_t now, cJSON *out, ca_err_t *err)
{
    const cJSON *jp = cJSON_GetObjectItemCaseSensitive(op, "persona");
    const char *id = ca_json_ptr(op, "id"), *st = ca_json_ptr(op, "status");
    const call_persona_t *got = NULL;
    if (jp || !id) {
        call_persona_t p;
        got = call_persona_parse(jp, &p, false, err) ? call_persona_put(&b->personas, &p, ca_json_ptr(op, "from_draft"), now, err) : NULL;
    } else if (!st || strcmp(st, "confirmed")) {
        ca_fail(err, "bad_field", "status");
    } else {
        got = call_persona_accept(&b->personas, id, now, err);
    }
    if (got) {
        cJSON_AddItemToObject(out, "persona", call_persona_json(got));
    }
    return got;
}

static bool op_person_put(call_book_t *b, const cJSON *op, cJSON *out, ca_err_t *err)
{
    call_person_t p;
    if (!person_parse(cJSON_GetObjectItemCaseSensitive(op, "person"), &p, false, err)) {
        return false;
    }
    int i = person_same(b, &p);
    call_person_t *got;
    if (i >= 0) {
        got = &b->people[i];
        ca_copy(got->number, sizeof(got->number), p.number[0] ? p.number : got->number);
        ca_copy(got->name, sizeof(got->name), p.name);
        ca_copy(got->note, sizeof(got->note), p.note);
        ca_copy(got->tier, sizeof(got->tier), p.tier);
        got->scams = 0;   /* 本人重新认定过：以前判的诈骗不再算数 */
    } else {
        p.calls = p.deliveries = p.scams = p.streak = 0;
        p.last = 0;
        got = person_add(b, &p, err);
    }
    if (got) {
        cJSON_AddItemToObject(out, "person", person_json(got));
    }
    return got;
}

/* 一通电话结束：记次数、算连着打 */
static bool op_call_done(call_book_t *b, const cJSON *op, int64_t now, ca_err_t *err)
{
    const char *intent = call_scene_code(ca_json_ptr(op, "intent"));
    call_person_t p = {0};
    ca_copy_n(p.name, sizeof(p.name), ca_json_ptr(op, "name"), 12);
    if (call_number(ca_json_ptr(op, "number"), p.number, sizeof(p.number)) < 3) {
        p.number[0] = '\0';
        if (!p.name[0]) {
            return ca_fail(err, "bad_field", "number");   /* 隐藏号码：没法认，不记 */
        }
    }
    int i = person_same(b, &p);
    call_person_t *x = i >= 0 ? &b->people[i] : person_add(b, &p, err);
    if (!x) {
        return false;
    }
    x->calls++;
    x->deliveries += call_scene_is_parcel(intent);
    x->scams += ca_json_bool(op, "risk", false);
    x->streak = now && x->last && now - x->last <= CALL_REPEAT_S ? x->streak + 1 : 1;
    x->last = now;
    return true;
}

static bool run(call_book_t *b, const char *op, const cJSON *q, int64_t now, cJSON *out, ca_err_t *err)
{
    const char *id = ca_json_ptr(q, "id");
#define IS(s) (!strcmp(op, s))
    if (IS("settings_set")) {
        call_settings_t s = b->set;
        bool ok = call_settings_patch(&s, cJSON_GetObjectItemCaseSensitive(q, "settings"), err);
        if (ok && s.persona[0] && !call_persona_builtin_find(s.persona) && call_persona_find(&b->personas, s.persona) < 0) {
            ok = ca_fail(err, "bad_field", "persona");
        }
        b->set = ok ? s : b->set;
        cJSON_AddItemToObject(out, "settings", settings_json(&b->set));
        return ok;
    }
    if (IS("scene_put")) {
        return op_scene_put(b, q, now, out, err);
    }
    if (IS("scene_draft")) {
        return op_scene_draft(b, q, now, out, err);
    }
    if (IS("scene_remove")) {
        return call_scene_remove(&b->scenes, id) || ca_fail(err, "not_found", NULL);
    }
    if (IS("scene_used")) {
        return call_scene_used(&b->scenes, id, now) || ca_fail(err, "not_found", NULL);
    }
    if (IS("persona_put")) {
        return op_persona_put(b, q, now, out, err);
    }
    if (IS("persona_remove")) {
        if (!call_persona_remove(&b->personas, id)) {
            return ca_fail(err, "not_found", NULL);
        }
        if (!strcmp(id, b->set.persona)) {
            b->set.persona[0] = '\0';
        }
        return true;
    }
    if (IS("persona_learn")) {
        return call_persona_learn(&b->personas, id, cJSON_GetObjectItemCaseSensitive(q, "hints"), now, err);
    }
    if (IS("persona_suggest")) {
        return call_persona_suggest(&b->personas, ca_json_ptr(q, "number"), cJSON_GetObjectItemCaseSensitive(q, "hints"), now, err);
    }
    if (IS("person_put")) {
        return op_person_put(b, q, out, err);
    }
    if (IS("person_remove")) {
        int i = person_find(b, ca_json_ptr(q, "number"), ca_json_ptr(q, "name"));
        if (i < 0) {
            return ca_fail(err, "not_found", NULL);
        }
        memmove(&b->people[i], &b->people[i + 1], (size_t)(b->n_people - i - 1) * sizeof(*b->people));
        b->n_people--;
        return true;
    }
    if (IS("call_done")) {
        return op_call_done(b, q, now, err);
    }
    if (IS("hotwords_set")) {
        if (!cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(q, "hotwords"))) {
            return ca_fail(err, "bad_field", "hotwords");
        }
        return hotwords_set(b, q, false, err);
    }
#undef IS
    return ca_fail(err, "bad_op", NULL);
}

cJSON *call_book_op(call_book_t *b, const cJSON *q, int64_t now)
{
    const char *op = ca_json_ptr(q, "op");
    ca_err_t err = {"bad_op"};
    cJSON *out = cJSON_CreateObject();
    bool ok = atomic_load(&b->refs) == 1 || ca_fail(&err, "busy", NULL);
    if (ok) {
        call_scene_expire(&b->scenes, now);
        call_persona_expire(&b->personas, now);
        ok = op && run(b, op, q, now, out, &err);
        call_scene_sort(&b->scenes);
    }
    cJSON_AddBoolToObject(out, "ok", ok);
    if (!ok) {
        cJSON_AddStringToObject(out, "error", err.code);
    }
    return out;
}
