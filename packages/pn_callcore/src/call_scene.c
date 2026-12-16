/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "call_scene.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ca_json.h"
#include "call_addr.h"

#define NAME_CHARS    20
#define KEYWORD_CHARS 10
#define TEXT_CHARS    120
#define ADDR_CHARS    (2 * TEXT_CHARS + 1)   /* 装得下「原地址，原偏好」 */
#define EXAMPLE_CHARS 60

/* ---- 意图 ---- */

static const char *const k_codes[] = {"delivery", "express", "sales", "work", "friend", "scam", "other", NULL};
static const char *const k_labels[] = {"外卖", "快递", "推销", "工作", "亲友", "诈骗嫌疑", "其他"};

const char *call_scene_code(const char *intent)
{
    for (int i = 0; intent && k_codes[i]; i++) {
        if (!strcmp(intent, k_codes[i]) || !strcmp(intent, k_labels[i])) {
            return k_codes[i];
        }
    }
    return !intent ? NULL : !strcmp(intent, "快递外卖") ? "delivery" : !strcmp(intent, "诈骗") ? "scam" : NULL;
}

const char *call_scene_label(const char *code)
{
    int i = 0;
    while (k_codes[i + 1] && !(code && !strcmp(code, k_codes[i]))) {
        i++;
    }
    return k_labels[i];
}

bool call_scene_is_parcel(const char *code) { return code && (!strcmp(code, "delivery") || !strcmp(code, "express")); }

static const char *const k_express[] = {"快递", "顺丰", "丰巢", "驿站", "菜鸟", "中通", "圆通", "韵达", "申通", "极兔", "京东", "邮政",
                                        "德邦", "包裹", "取件", NULL};
static const char *const k_food[] = {"外卖", "美团", "饿了么", "送餐", "骑手", "订餐", "餐到了", "盒马", "叮咚", NULL};

const char *call_scene_parcel_hint(const char *text)
{
    int e = 0, f = 0;
    for (int i = 0; text && k_express[i]; i++) {
        e += strstr(text, k_express[i]) != NULL;
    }
    for (int i = 0; text && k_food[i]; i++) {
        f += strstr(text, k_food[i]) != NULL;
    }
    return e > f ? "express" : f > e ? "delivery" : NULL;
}

bool call_scene_peer_named(const char *heard)
{
    static const char *const firms[] = {"顺丰", "中通", "圆通", "韵达", "申通", "极兔", "京东", "邮政", "德邦", "菜鸟", "丰巢", "美团",
                                        "饿了么", "盒马", "叮咚", "达达", "闪送", "淘宝", "拼多多", "唯品会", NULL};
    const char *e = heard ? heard + strlen(heard) : NULL;
    if (!e || ca_has(heard, e, firms)) {
        return e != NULL;
    }
    int run = 0;   /* 尾号、单号：连着 4 位以上数字，识别结果里也可能是汉字数字 */
    for (const char *p = heard; p < e;) {
        static const char *const digits[] = {"零", "幺", "一", "二", "三", "四", "五", "六", "七", "八", "九", NULL};
        size_t l = *p >= '0' && *p <= '9' ? 1 : ca_at(p, e, digits);
        run = l ? run + 1 : 0;
        if (run >= 4) {
            return true;
        }
        uint32_t cp;
        p += l ? l : (size_t)ca_u8(p, &cp);
    }
    return false;
}

/* ---- JSON ---- */

static const char *const k_status[] = {"confirmed", "off", "draft", NULL};   /* 次序同 call_scene_st_t */
static const char *const k_by[] = {"extract", "typed", "app", NULL};

int call_scene_st_parse(const char *s)
{
    for (int i = 0; s && k_status[i]; i++) {
        if (!strcmp(s, k_status[i])) {
            return i;
        }
    }
    return -1;
}

static const char *guess_code(const call_scene_t *s)
{
    static const struct {
        const char *code;
        const char *const kw[12];
    } k[] = {
        {"sales", {"推销", "广告", "贷款", "保险", "宽带", "卖房", "理财", "课程"}},
        {"scam", {"诈骗", "骗子"}},
        {"work", {"工作", "同事", "客户", "公司", "项目", "合作", "开会"}},
        {"friend", {"朋友", "家人", "亲戚", "同学", "约饭", "聚会"}},
    };
    char t[sizeof(s->name) + sizeof(s->keywords) + 16];
    size_t n = 0;
    t[0] = '\0';
    ca_cat(t, sizeof(t), &n, s->name);
    for (int i = 0; i < s->n_keywords; i++) {
        ca_cat(t, sizeof(t), &n, " ");
        ca_cat(t, sizeof(t), &n, s->keywords[i]);
    }
    const char *p = call_scene_parcel_hint(t);
    for (size_t i = 0; !p && i < sizeof(k) / sizeof(k[0]); i++) {
        p = ca_has(t, t + n, k[i].kw) ? k[i].code : NULL;
    }
    return p ? p : "other";
}

bool call_scene_parse(const cJSON *o, call_scene_t *s, bool lenient, ca_err_t *err)
{
    char status[12] = "";
    memset(s, 0, sizeof(*s));
    if (!cJSON_IsObject(o)) {
        return ca_fail(err, "bad_field", "scene");
    }
    const char *id = ca_json_ptr(o, "id"), *intent = ca_json_ptr(o, "intent");
    if (id && !ca_id_ok(id, sizeof(s->id))) {
        return ca_fail(err, "bad_field", "id");
    }
    if (intent && !call_scene_code(intent)) {
        return ca_fail(err, "bad_field", "intent");
    }
    ca_copy(s->id, sizeof(s->id), id);
    if (!ca_json_text(o, "instruction", "instruction", s->instruction, sizeof(s->instruction), TEXT_CHARS, lenient, err) ||
        !ca_json_text(o, "name", "name", s->name, sizeof(s->name), NAME_CHARS, lenient, err) ||
        !ca_json_text(o, "say_example", "say_example", s->say_example, sizeof(s->say_example), EXAMPLE_CHARS, lenient, err) ||
        !ca_json_text(o, "preference", "preference", s->preference, sizeof(s->preference), TEXT_CHARS, lenient, err) ||
        !ca_json_text(o, "address", "address", s->address, sizeof(s->address), ADDR_CHARS, lenient, err) ||
        !ca_json_list(o, "keywords", "keywords", s->keywords[0], sizeof(s->keywords[0]), 8, KEYWORD_CHARS, lenient, &s->n_keywords, err) ||
        !ca_json_tag(o, "status", "status", status, sizeof(status), k_status, err)) {
        return false;
    }
    if (ca_blank(s->instruction)) {
        return ca_fail(err, "bad_field", "instruction");
    }
    const cJSON *src = cJSON_GetObjectItemCaseSensitive(o, "source");
    if (src && !cJSON_IsNull(src) && !cJSON_IsObject(src)) {
        return ca_fail(err, "bad_field", "source");
    }
    if (!ca_json_tag(src, "by", "source.by", s->by, sizeof(s->by), k_by, err) ||
        !ca_json_text(src, "call_id", "source.call_id", s->call_id, sizeof(s->call_id), 32, lenient, err)) {
        return false;
    }
    s->learned_at = (int64_t)ca_json_num(src, "learned_at", 0);
    s->st = status[0] ? (call_scene_st_t)call_scene_st_parse(status) : CALL_SCENE_ON;
    double uses = ca_json_num(o, "uses", 0);
    s->uses = uses > 0 && uses < 1e9 ? (uint32_t)uses : 0;
    s->last_used = (int64_t)ca_json_num(o, "last_used", 0);
    if (!s->name[0]) {
        ca_copy_n(s->name, sizeof(s->name), s->instruction, 10);
    }
    ca_copy(s->intent, sizeof(s->intent), intent ? call_scene_code(intent) : guess_code(s));
    /* 分成「谁都能说的」和「地址」。认出一处地址就整句算地址：词表不全，留下的半句里可能还有小区名、店名 */
    if (!s->preference[0] && !s->address[0]) {
        ca_copy(call_addr_has(s->instruction) ? s->address : s->preference, sizeof(s->preference), s->instruction);
    } else if (call_addr_has(s->preference)) {
        size_t n = strlen(s->address);
        if (n) {
            ca_cat(s->address, sizeof(s->address), &n, "，");
        }
        ca_cat(s->address, sizeof(s->address), &n, s->preference);
        s->preference[0] = '\0';
        if (ca_u8_count(s->address) > ADDR_CHARS) {
            char t[sizeof(s->address)];
            if (!lenient) {
                return ca_fail(err, "too_long", "address");
            }
            ca_copy(t, sizeof(t), s->address);
            ca_copy_n(s->address, sizeof(s->address), t, ADDR_CHARS);
        }
    }
    return true;
}

cJSON *call_scene_json(const call_scene_t *s)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", s->id);
    cJSON_AddStringToObject(o, "name", s->name);
    cJSON_AddStringToObject(o, "intent", s->intent);
    cJSON_AddItemToObject(o, "keywords", ca_json_arr(s->keywords[0], sizeof(s->keywords[0]), s->n_keywords));
    cJSON_AddStringToObject(o, "instruction", s->instruction);
    cJSON_AddStringToObject(o, "preference", s->preference);
    cJSON_AddStringToObject(o, "address", s->address);
    cJSON_AddStringToObject(o, "say_example", s->say_example);
    cJSON *src = cJSON_AddObjectToObject(o, "source");
    cJSON_AddStringToObject(src, "call_id", s->call_id);
    cJSON_AddNumberToObject(src, "learned_at", (double)s->learned_at);
    cJSON_AddStringToObject(src, "by", s->by);
    cJSON_AddStringToObject(o, "status", k_status[s->st]);
    cJSON_AddNumberToObject(o, "uses", s->uses);
    cJSON_AddNumberToObject(o, "last_used", (double)s->last_used);
    return o;
}

/* ---- 表 ---- */

int call_scene_find(const call_scenes_t *t, const char *id)
{
    for (int i = 0; ca_nz(id) && i < t->n; i++) {
        if (!strcmp(t->v[i].id, id)) {
            return i;
        }
    }
    return -1;
}

static int drafts(const call_scenes_t *t)
{
    int n = 0;
    for (int i = 0; i < t->n; i++) {
        n += t->v[i].st == CALL_SCENE_DRAFT;
    }
    return n;
}

static void drop(call_scenes_t *t, int i)
{
    memmove(&t->v[i], &t->v[i + 1], (size_t)(t->n - i - 1) * sizeof(*t->v));
    t->n--;
}

static void new_id(const call_scenes_t *t, char *out, size_t cap)
{
    long max = 0;
    for (int i = 0; i < t->n; i++) {
        char *end = NULL;
        long v = t->v[i].id[0] == 's' ? strtol(t->v[i].id + 1, &end, 10) : 0;
        max = end && !*end && v > max && v < 1000000000 ? v : max;
    }
    snprintf(out, cap, "s%ld", max + 1);
}

static const call_scene_t *push(call_scenes_t *t, const call_scene_t *s, ca_err_t *err)
{
    call_scene_t *v = t->n < CALL_SCENE_MAX ? ca_room(t->v, t->n, sizeof(*v)) : NULL;
    if (!v) {
        ca_fail(err, t->n < CALL_SCENE_MAX ? "no_mem" : "full", NULL);
        return NULL;
    }
    t->v = v;
    v[t->n] = *s;
    return &v[t->n++];
}

const call_scene_t *call_scene_put(call_scenes_t *t, call_scene_t *s, int64_t now, ca_err_t *err)
{
    int i = call_scene_find(t, s->id);
    if (s->st == CALL_SCENE_DRAFT && (i < 0 || t->v[i].st != CALL_SCENE_DRAFT) && drafts(t) >= CALL_SCENE_DRAFT_MAX) {
        ca_fail(err, "drafts_full", NULL);
        return NULL;
    }
    if (i < 0) {
        s->uses = 0;
        s->last_used = 0;
    } else {
        s->uses = t->v[i].uses;
        s->last_used = t->v[i].last_used;
    }
    if (!s->by[0]) {
        ca_copy(s->by, sizeof(s->by), i < 0 ? "app" : t->v[i].by);
    }
    if (!s->learned_at) {
        s->learned_at = i < 0 ? now : t->v[i].learned_at;
    }
    if (i >= 0) {
        t->v[i] = *s;
        return &t->v[i];
    }
    if (!s->id[0]) {
        new_id(t, s->id, sizeof(s->id));
    }
    return push(t, s, err);
}

const call_scene_t *call_scene_set_st(call_scenes_t *t, const char *id, call_scene_st_t st, int64_t now, ca_err_t *err)
{
    int i = call_scene_find(t, id);
    if (i < 0) {
        ca_fail(err, "not_found", NULL);
        return NULL;
    }
    call_scene_t *s = &t->v[i];
    if (st == CALL_SCENE_DRAFT && s->st != st) {
        if (drafts(t) >= CALL_SCENE_DRAFT_MAX) {
            ca_fail(err, "drafts_full", NULL);
            return NULL;
        }
        s->learned_at = now;   /* 退回草稿：重新算 7 天 */
    }
    s->st = st;
    return s;
}

bool call_scene_remove(call_scenes_t *t, const char *id)
{
    int i = call_scene_find(t, id);
    if (i >= 0) {
        drop(t, i);
    }
    return i >= 0;
}

const call_scene_t *call_scene_add_draft(call_scenes_t *t, call_scene_t *s, int64_t now, bool *dup, ca_err_t *err)
{
    *dup = false;
    for (int i = 0; i < t->n; i++) {
        const call_scene_t *x = &t->v[i];
        if (!strcmp(x->intent, s->intent) && (!strcmp(x->name, s->name) || !strcmp(x->instruction, s->instruction))) {
            *dup = true;
            return x;
        }
    }
    if (drafts(t) >= CALL_SCENE_DRAFT_MAX || t->n >= CALL_SCENE_MAX) {
        int old = -1;
        for (int i = 0; i < t->n; i++) {
            old = t->v[i].st == CALL_SCENE_DRAFT && (old < 0 || t->v[i].learned_at < t->v[old].learned_at) ? i : old;
        }
        if (old >= 0) {
            drop(t, old);
        }
    }
    s->st = CALL_SCENE_DRAFT;
    s->uses = 0;
    s->last_used = 0;
    s->learned_at = now;
    if (!s->by[0]) {
        ca_copy(s->by, sizeof(s->by), "extract");
    }
    if (!s->id[0] || call_scene_find(t, s->id) >= 0) {
        new_id(t, s->id, sizeof(s->id));
    }
    return push(t, s, err);
}

bool call_scene_used(call_scenes_t *t, const char *id, int64_t now)
{
    int i = call_scene_find(t, id);
    if (i >= 0) {
        t->v[i].uses++;
        t->v[i].last_used = now ? now : t->v[i].last_used;
    }
    return i >= 0;
}

int call_scene_expire(call_scenes_t *t, int64_t now)
{
    int gone = 0;
    for (int i = 0; now && i < t->n;) {
        call_scene_t *s = &t->v[i];
        if (s->st == CALL_SCENE_DRAFT && !s->learned_at) {
            s->learned_at = now;   /* 没记时间的从现在算起 */
        }
        if (s->st == CALL_SCENE_DRAFT && now - s->learned_at > CALL_DRAFT_TTL_S) {
            drop(t, i);
            gone++;
        } else {
            i++;
        }
    }
    return gone;
}

static int by_order(const void *a, const void *b)
{
    const call_scene_t *x = a, *y = b;
    if (x->st != y->st) {
        return (int)x->st - (int)y->st;
    }
    int64_t tx = x->last_used ? x->last_used : x->learned_at, ty = y->last_used ? y->last_used : y->learned_at;
    return tx > ty ? -1 : tx < ty ? 1 : strcmp(x->id, y->id);
}

void call_scene_sort(call_scenes_t *t)
{
    if (t->n) {
        qsort(t->v, (size_t)t->n, sizeof(*t->v), by_order);
    }
}

const call_scene_t *call_scene_match(const call_scenes_t *t, const char *intent, const char *heard)
{
    const char *code = call_scene_code(intent);
    bool parcel = call_scene_is_parcel(code), any = code && strcmp(code, "sales") && strcmp(code, "scam");
    const char *hint = parcel ? call_scene_parcel_hint(heard) : NULL;
    const call_scene_t *best = NULL;
    int best_score = 0;
    for (int i = 0; code && i < t->n; i++) {
        const call_scene_t *s = &t->v[i];
        int hits = 0;
        for (int k = 0; heard && k < s->n_keywords; k++) {
            hits += strstr(heard, s->keywords[k]) != NULL;
        }
        bool same = parcel ? call_scene_is_parcel(s->intent) : !strcmp(s->intent, code);
        if (s->st != CALL_SCENE_ON || !(same || (any && hits && !strcmp(s->intent, "other")))) {
            continue;
        }
        int score = hits + (hint && !strcmp(hint, s->intent) ? 1000 : 0);
        if (!best || score > best_score || (score == best_score && s->last_used > best->last_used)) {
            best = s;
            best_score = score;
        }
    }
    return best;
}

/* ---- 提示词 ---- */

/* 这句里有没有地址：词表认得出，或者和已知的地址有三个字连着一样（店名、小区名词表认不全）。「放门口」这类放哪的话不算 */
static bool leaks(const char *text, const char *address)
{
    static const char *const common[] = {"门口", "敲门", "货架", "楼下", "丰巢", "驿站", "快递", "外卖", "电话", "不用", "不要", "放", NULL};
    if (call_addr_has(text)) {
        return true;
    }
    for (const char *p = address; *p;) {
        uint32_t cp;
        size_t step = (size_t)ca_u8(p, &cp), n = 0;
        int words = 0;
        while (words < 3 && p[n]) {
            size_t l = (size_t)ca_u8(p + n, &cp);
            if (!ca_cp_word(cp)) {
                break;
            }
            n += l;
            words++;
        }
        if (words == 3 && !ca_has(p, p + n, common) && ca_mem(text, text + strlen(text), p, n)) {
            return true;
        }
        p += step;
    }
    return false;
}

static int by_use(const void *a, const void *b)
{
    const call_scene_t *x = *(const call_scene_t *const *)a, *y = *(const call_scene_t *const *)b;
    if (x->uses != y->uses) {
        return x->uses > y->uses ? -1 : 1;
    }
    return x->last_used > y->last_used ? -1 : x->last_used < y->last_used ? 1 : strcmp(x->id, y->id);
}

void call_scene_index(const call_scenes_t *t, char *buf, size_t cap)
{
    const call_scene_t *ord[CALL_SCENE_MAX];
    int n = 0;
    size_t o = 0;
    buf[0] = '\0';
    for (int i = 0; i < t->n && n < CALL_SCENE_MAX; i++) {
        if (t->v[i].st == CALL_SCENE_ON) {
            ord[n++] = &t->v[i];
        }
    }
    if (n) {
        qsort(ord, (size_t)n, sizeof(ord[0]), by_use);
    }
    for (int i = 0; i < n && i < CALL_SCENE_INDEX_ITEMS; i++) {
        char pref[CALL_SCENE_INDEX_CHARS * 4 + 1];
        ca_copy_n(pref, sizeof(pref), leaks(ord[i]->preference, ord[i]->address) ? "" : ord[i]->preference, CALL_SCENE_INDEX_CHARS);
        ca_cat(buf, cap, &o, i ? "；" : "已有常备指令：");
        ca_cat(buf, cap, &o, call_scene_label(ord[i]->intent));
        if (pref[0]) {
            ca_cat(buf, cap, &o, "（");
            ca_cat(buf, cap, &o, pref);
            ca_cat(buf, cap, &o, "）");
        }
    }
}

size_t call_scene_block(const call_scene_t *s, bool with_address, char *buf, size_t cap)
{
    const char *label = call_scene_label(s->intent);
    bool pref = s->preference[0] && (with_address || !leaks(s->preference, s->address));
    bool addr = with_address && s->address[0];
    size_t o = 0;
    buf[0] = '\0';
    if (!pref && !addr) {
        return 0;
    }
    ca_cat(buf, cap, &o, "【常备指令·");
    ca_cat(buf, cap, &o, with_address ? s->name : label);
    ca_cat(buf, cap, &o, "】");
    ca_cat(buf, cap, &o, pref ? s->preference : "");
    ca_cat(buf, cap, &o, addr ? pref ? "；地址：" : "地址：" : "");
    ca_cat(buf, cap, &o, addr ? s->address : "");
    if (!ca_ends_with(buf, o, "。") && !ca_ends_with(buf, o, "！") && !ca_ends_with(buf, o, "？")) {
        ca_cat(buf, cap, &o, "。");
    }
    if (s->say_example[0] && (with_address || !leaks(s->say_example, s->address))) {
        ca_cat(buf, cap, &o, "可以这样说：「");
        ca_cat(buf, cap, &o, s->say_example);
        ca_cat(buf, cap, &o, "」。");
    }
    ca_cat(buf, cap, &o, "对方是");
    ca_cat(buf, cap, &o, label);
    ca_cat(buf, cap, &o, "时直接按此答复并道别，");
    ca_cat(buf, cap, &o, call_scene_is_parcel(s->intent) ? "不要再问放哪。" : "不要再重复追问这件事。");
    return o;
}
