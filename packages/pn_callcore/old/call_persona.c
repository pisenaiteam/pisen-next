/*
 * 电话助手·来电人设存储实现，见 call_persona.h。
 * 纯 C + cJSON + pthread 互斥锁：设备与宿主同一份代码，文件读写经 call_store_io_t。
 */
#include "call_persona.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static call_store_io_t s_io;
static bool s_has_io;
static call_persona_t *s_tab;   /* PSRAM：CALL_PERSONA_MAX 条 */
static size_t s_n;
static char s_errbuf[48];       /* 带字段名的错误码；只在持锁时写 */
static call_persona_draft_t s_drafts[CALL_PERSONA_DRAFT_MAX];   /* 约 3 KB，静态（PSRAM 不够细分，量小） */
static size_t s_nd;

/* qwen3-tts-flash 系统音色（voice_cloud 默认 Cherry）。按服务商文档整理，未逐个实机验证。 */
static const char *const k_voices[] = {"Cherry", "Ethan", "Serena", "Chelsie", "Nofish", "Jennifer", "Ryan",
                                       "Katerina", "Elias", "Jada", "Dylan", "Sunny", "Li", "Marcus", "Roy",
                                       "Peter", "Rocky", "Kiki", "Eric"};

const char *const *call_persona_voices(size_t *n)
{
    if (n) {
        *n = sizeof(k_voices) / sizeof(k_voices[0]);
    }
    return k_voices;
}

/* ------------------------------------------------------------------ 内置模板 */

#define TPL(i, n, t, p1, p2, ex)                                                                                       \
    {.id = i, .name = n, .tone = t, .phrases = {p1, p2}, .n_phrases = 2, .examples = {ex}, .n_examples = 1,             \
     .self_name = "我", .ring_sec = -1, .disclose = "status", .builtin = true}
static const call_persona_t k_builtin[CALL_PERSONA_BUILTIN_COUNT] = {
    TPL("warm", "亲和", "温和亲切，语速放慢，多安抚对方", "好的呀", "您放心", "好的呀，我记下了，回头就跟他说。"),
    TPL("friend", "朋友", "随意自然，像老朋友聊天，一次一两句", "哈哈行", "没问题", "哈哈行，那就这么定了。"),
    TPL("work", "工作", "礼貌专业，简洁清楚，先确认事情再说安排", "好的", "收到", "好的收到，我这边确认一下再回复您。"),
    TPL("brisk", "干脆", "干脆利落，不寒暄，一句话说完", "行", "成", "行，就这么办。"),
    TPL("neutral", "中性", "自然客气，不卑不亢，一次一两句", "好的", "嗯", "好的，我知道了。"),
    TPL("calm", "冷静", "冷静克制，不透露个人信息，不表态", "我知道了", "您说", "我知道了，具体的等他本人回复您。"),
};
#undef TPL

const call_persona_t *call_persona_builtin(size_t idx)
{
    return idx < CALL_PERSONA_BUILTIN_COUNT ? &k_builtin[idx] : NULL;
}

const call_persona_t *call_persona_builtin_find(const char *id)
{
    for (size_t i = 0; id && i < CALL_PERSONA_BUILTIN_COUNT; i++) {
        if (!strcmp(k_builtin[i].id, id)) {
            return &k_builtin[i];
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ 号码 */

size_t call_persona_normalize_number(const char *in, char *out, size_t cap)
{
    char tmp[64];
    size_t n = 0;
    if (!out || !cap) {
        return 0;
    }
    for (size_t i = 0; in && in[i] && n + 1 < sizeof(tmp); i++) {
        char c = in[i];
        if ((c >= '0' && c <= '9') || (c == '+' && n == 0)) {
            tmp[n++] = c;
        }
        /* 空格、横线、括号、点及其他符号丢掉 */
    }
    tmp[n] = 0;
    const char *p = tmp;
    if (!strncmp(p, "+86", 3)) {
        p += 3;
    } else if (!strncmp(p, "0086", 4)) {
        p += 4;
    } else if (!strncmp(p, "86", 2) && strlen(p) == 13 && p[2] == '1') {
        p += 2;   /* 86 + 11 位手机号 */
    }
    snprintf(out, cap, "%s", p);
    return strlen(out);
}

/* ------------------------------------------------------------------ JSON ↔ 结构 */

static const char *seterr(const char *kind, const char *field)
{
    snprintf(s_errbuf, sizeof(s_errbuf), "%s:%s", kind, field);
    return s_errbuf;
}

static bool get_str(const cJSON *o, const char *key, const char *errname, char *dst, size_t cap, size_t max_chars,
                    bool lenient, const char **err)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!v || cJSON_IsNull(v)) {
        return true;
    }
    if (!cJSON_IsString(v)) {
        *err = seterr("bad_field", errname);
        return false;
    }
    if (!lenient && call_store_utf8_len(v->valuestring) > max_chars) {
        *err = seterr("too_long", errname);
        return false;
    }
    call_store_utf8_copy(dst, cap, v->valuestring, max_chars);
    return true;
}

static bool one_of(const char *v, const char *const *set)
{
    if (!v[0]) {
        return true;   /* 空 = 未设 */
    }
    for (; *set; set++) {
        if (!strcmp(v, *set)) {
            return true;
        }
    }
    return false;
}

/* 字符串数组 → 定长二维数组 */
static bool get_list(const cJSON *o, const char *key, const char *errname, char *base, size_t stride, size_t max_n,
                     size_t max_chars, uint8_t *n, bool lenient, const char **err)
{
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(o, key), *it;
    *n = 0;
    if (!arr || cJSON_IsNull(arr)) {
        return true;
    }
    if (!cJSON_IsArray(arr)) {
        *err = seterr("bad_field", errname);
        return false;
    }
    cJSON_ArrayForEach(it, arr)
    {
        if (!cJSON_IsString(it)) {
            *err = seterr("bad_field", errname);
            return false;
        }
        if (!it->valuestring[0]) {
            continue;
        }
        if (*n >= max_n || (!lenient && call_store_utf8_len(it->valuestring) > max_chars)) {
            if (lenient) {
                break;
            }
            *err = seterr("too_long", errname);
            return false;
        }
        call_store_utf8_copy(base + stride * *n, stride, it->valuestring, max_chars);
        (*n)++;
    }
    return true;
}

static int64_t get_num(const cJSON *o, const char *key, int64_t dflt)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsNumber(v) ? (int64_t)v->valuedouble : dflt;
}

static const char *const k_relations[] = {"friend", "family", "work", "service", "stranger", NULL};
static const char *const k_modes[] = {"auto", "typed", "listen", NULL};
static const char *const k_disclose[] = {"status", "none", NULL};

static bool persona_from_json(const cJSON *o, call_persona_t *p, bool lenient, const char **err)
{
    if (!cJSON_IsObject(o)) {
        *err = "bad_field:persona";
        return false;
    }
    const cJSON *schema = cJSON_GetObjectItemCaseSensitive(o, "schema");
    if (schema && !(cJSON_IsString(schema) && !strcmp(schema->valuestring, CALL_PERSONA_SCHEMA))) {
        *err = "bad_schema";
        return false;
    }
    memset(p, 0, sizeof(*p));
    p->ring_sec = -1;
    if (!get_str(o, "id", "id", p->id, sizeof(p->id), sizeof(p->id), true, err)) {
        return false;
    }
    if (p->id[0] && (!call_store_id_ok(p->id, CALL_PERSONA_ID_LEN) || call_persona_builtin_find(p->id))) {
        *err = "bad_field:id";
        return false;
    }
    if (!get_str(o, "name", "name", p->name, sizeof(p->name), CALL_PERSONA_NAME_CHARS, lenient, err) ||
        !get_str(o, "relation", "relation", p->relation, sizeof(p->relation), 10, true, err) ||
        !get_str(o, "base", "base", p->base, sizeof(p->base), 10, true, err) ||
        !get_str(o, "call_them", "call_them", p->call_them, sizeof(p->call_them), CALL_PERSONA_CALL_CHARS, lenient,
                 err) ||
        !get_str(o, "self_name", "self_name", p->self_name, sizeof(p->self_name), CALL_PERSONA_CALL_CHARS, lenient,
                 err) ||
        !get_str(o, "tone", "tone", p->tone, sizeof(p->tone), CALL_PERSONA_TONE_CHARS, lenient, err) ||
        !get_str(o, "greeting", "greeting", p->greeting, sizeof(p->greeting), CALL_PERSONA_GREET_CHARS, lenient,
                 err) ||
        !get_str(o, "voice", "voice", p->voice, sizeof(p->voice), sizeof(p->voice) - 1, lenient, err) ||
        !get_str(o, "disclose", "disclose", p->disclose, sizeof(p->disclose), 10, true, err)) {
        return false;
    }
    if (!one_of(p->relation, k_relations)) {
        *err = "bad_field:relation";
        return false;
    }
    if (p->base[0] && !call_persona_builtin_find(p->base)) {
        *err = "bad_field:base";
        return false;
    }
    if (!one_of(p->disclose, k_disclose)) {
        *err = "bad_field:disclose";
        return false;
    }
    if (p->voice[0] && !call_store_id_ok(p->voice, sizeof(p->voice))) {
        *err = "bad_field:voice";
        return false;
    }
    /* match */
    const cJSON *m = cJSON_GetObjectItemCaseSensitive(o, "match");
    if (m && !cJSON_IsNull(m)) {
        char raw[CALL_PERSONA_NUMBERS_MAX][CALL_PERSONA_NUMBER_LEN * 2];
        uint8_t nr = 0;
        if (!cJSON_IsObject(m) ||
            !get_list(m, "numbers", "match.numbers", &raw[0][0], sizeof(raw[0]), CALL_PERSONA_NUMBERS_MAX,
                      sizeof(raw[0]) - 1, &nr, lenient, err) ||
            !get_list(m, "notes", "match.notes", &p->notes[0][0], CALL_PERSONA_NOTE_LEN, CALL_PERSONA_NOTES_MAX,
                      CALL_PERSONA_NOTE_CHARS, &p->n_notes, lenient, err)) {
            if (!cJSON_IsObject(m)) {
                *err = "bad_field:match";
            }
            return false;
        }
        for (uint8_t i = 0; i < nr; i++) {
            char num[CALL_PERSONA_NUMBER_LEN];
            size_t l = call_persona_normalize_number(raw[i], num, sizeof(num));
            if (l < 3 || l >= CALL_PERSONA_NUMBER_LEN - 1) {
                *err = "bad_field:match.numbers";
                return false;
            }
            bool dup = false;
            for (uint8_t k = 0; k < p->n_numbers; k++) {
                dup |= !strcmp(p->numbers[k], num);
            }
            if (!dup) {
                snprintf(p->numbers[p->n_numbers++], CALL_PERSONA_NUMBER_LEN, "%s", num);
            }
        }
    }
    if (!get_list(o, "phrases", "phrases", &p->phrases[0][0], CALL_PERSONA_PHRASE_LEN, CALL_PERSONA_PHRASES_MAX,
                  CALL_PERSONA_PHRASE_CHARS, &p->n_phrases, lenient, err) ||
        !get_list(o, "examples", "examples", &p->examples[0][0], CALL_PERSONA_EXAMPLE_LEN, CALL_PERSONA_EXAMPLES_MAX,
                  CALL_PERSONA_EXAMPLE_CHARS, &p->n_examples, lenient, err)) {
        return false;
    }
    /* answer */
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(o, "answer");
    if (a && !cJSON_IsNull(a)) {
        if (!cJSON_IsObject(a) ||
            !get_str(a, "mode", "answer.mode", p->answer_mode, sizeof(p->answer_mode), 10, true, err)) {
            if (!cJSON_IsObject(a)) {
                *err = "bad_field:answer";
            }
            return false;
        }
        if (!one_of(p->answer_mode, k_modes)) {
            *err = "bad_field:answer.mode";
            return false;
        }
        const cJSON *rs = cJSON_GetObjectItemCaseSensitive(a, "ring_sec");
        if (rs && !cJSON_IsNull(rs)) {
            if (!cJSON_IsNumber(rs) || rs->valuedouble < 0 || rs->valuedouble > 60) {
                *err = "bad_field:answer.ring_sec";
                return false;
            }
            p->ring_sec = (int16_t)rs->valuedouble;
        }
    }
    /* learned（只在读文件、或 put 时与已有条目对照用） */
    const cJSON *l = cJSON_GetObjectItemCaseSensitive(o, "learned"), *it;
    if (cJSON_IsArray(l)) {
        cJSON_ArrayForEach(it, l)
        {
            const cJSON *t = cJSON_IsObject(it) ? cJSON_GetObjectItemCaseSensitive(it, "text") : it;
            if (!cJSON_IsString(t) || !t->valuestring[0] || p->n_learned >= CALL_PERSONA_LEARNED_MAX) {
                continue;
            }
            call_persona_learned_t *e = &p->learned[p->n_learned++];
            call_store_utf8_copy(e->text, sizeof(e->text), t->valuestring, CALL_PERSONA_PHRASE_CHARS);
            e->from = cJSON_IsObject(it) ? (uint32_t)get_num(it, "from", 0) : 0;
            e->at = cJSON_IsObject(it) ? get_num(it, "at", 0) : 0;
            int64_t hits = cJSON_IsObject(it) ? get_num(it, "hits", 1) : 1;
            e->hits = (uint8_t)(hits < 1 ? 1 : hits > 255 ? 255 : hits);
        }
    }
    p->updated = get_num(o, "updated", 0);
    if (!p->name[0]) {
        snprintf(p->name, sizeof(p->name), "%s",
                 p->call_them[0] ? p->call_them : p->n_numbers ? p->numbers[0] : p->n_notes ? p->notes[0] : "未命名");
    }
    return true;
}

static cJSON *str_array(const char *base, size_t stride, size_t n)
{
    cJSON *a = cJSON_CreateArray();
    for (size_t i = 0; a && i < n; i++) {
        cJSON_AddItemToArray(a, cJSON_CreateString(base + stride * i));
    }
    return a;
}

cJSON *call_persona_to_json(const call_persona_t *p)
{
    cJSON *o = cJSON_CreateObject();
    if (!o || !p) {
        return o;
    }
    cJSON_AddStringToObject(o, "schema", CALL_PERSONA_SCHEMA);
    cJSON_AddStringToObject(o, "id", p->id);
    cJSON_AddStringToObject(o, "name", p->name);
    cJSON *m = cJSON_AddObjectToObject(o, "match");
    if (m) {
        cJSON_AddItemToObject(m, "numbers", str_array(&p->numbers[0][0], CALL_PERSONA_NUMBER_LEN, p->n_numbers));
        cJSON_AddItemToObject(m, "notes", str_array(&p->notes[0][0], CALL_PERSONA_NOTE_LEN, p->n_notes));
    }
    cJSON_AddStringToObject(o, "relation", p->relation);
    cJSON_AddStringToObject(o, "base", p->base);
    cJSON_AddStringToObject(o, "call_them", p->call_them);
    cJSON_AddStringToObject(o, "self_name", p->self_name);
    cJSON_AddStringToObject(o, "tone", p->tone);
    cJSON_AddItemToObject(o, "phrases", str_array(&p->phrases[0][0], CALL_PERSONA_PHRASE_LEN, p->n_phrases));
    cJSON_AddItemToObject(o, "examples", str_array(&p->examples[0][0], CALL_PERSONA_EXAMPLE_LEN, p->n_examples));
    cJSON_AddStringToObject(o, "greeting", p->greeting);
    cJSON_AddStringToObject(o, "voice", p->voice);
    cJSON *a = cJSON_AddObjectToObject(o, "answer");
    if (a) {
        cJSON_AddStringToObject(a, "mode", p->answer_mode);
        if (p->ring_sec >= 0) {
            cJSON_AddNumberToObject(a, "ring_sec", p->ring_sec);
        } else {
            cJSON_AddNullToObject(a, "ring_sec");
        }
    }
    cJSON_AddStringToObject(o, "disclose", p->disclose);
    cJSON *l = cJSON_AddArrayToObject(o, "learned");
    for (size_t i = 0; l && i < p->n_learned; i++) {
        cJSON *e = cJSON_CreateObject();
        if (e) {
            cJSON_AddStringToObject(e, "text", p->learned[i].text);
            cJSON_AddNumberToObject(e, "from", p->learned[i].from);
            cJSON_AddNumberToObject(e, "at", (double)p->learned[i].at);
            cJSON_AddNumberToObject(e, "hits", p->learned[i].hits ? p->learned[i].hits : 1);
            cJSON_AddItemToArray(l, e);
        }
    }
    cJSON_AddNumberToObject(o, "updated", (double)p->updated);
    if (p->builtin) {
        cJSON_AddBoolToObject(o, "builtin", true);
    }
    return o;
}

/* ------------------------------------------------------------------ 表（持锁） */

static int find_locked(const char *id)
{
    for (size_t i = 0; id && i < s_n; i++) {
        if (!strcmp(s_tab[i].id, id)) {
            return (int)i;
        }
    }
    return -1;
}

static void draft_remove_at_locked(size_t i);

static size_t drafts_expire_locked(int64_t now)
{
    size_t removed = 0;
    for (size_t i = 0; i < s_nd;) {
        call_persona_draft_t *d = &s_drafts[i];
        if (now && !d->at) {
            d->at = now;
        }
        bool stale = now && now - d->at > CALL_PERSONA_DRAFT_TTL_S;
        bool orphan = strcmp(d->kind, "new") && find_locked(d->persona_id) < 0;
        if (stale || orphan) {
            draft_remove_at_locked(i);
            removed++;
            continue;
        }
        i++;
    }
    return removed;
}

static void gen_id_locked(char *out, size_t cap)
{
    unsigned max = 0;
    for (size_t i = 0; i < s_n; i++) {
        if (s_tab[i].id[0] == 'p') {
            char *end = NULL;
            unsigned long v = strtoul(s_tab[i].id + 1, &end, 10);
            if (end && end != s_tab[i].id + 1 && !*end && v > max) {
                max = (unsigned)v;
            }
        }
    }
    snprintf(out, cap, "p%u", max + 1);
}

/* ------------------------------------------------------------------ 草稿（持锁） */

/* 协议 v0.2 固定形状：{id, kind:"call_them"|"tone"|"new", persona_id, number, call_them, tone, created}；
 * full = true 时再带 title / from（存盘、learn 的 changed 用，App 不读） */
static cJSON *draft_json_ex(const call_persona_draft_t *d, bool full)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return NULL;
    }
    cJSON_AddStringToObject(o, "id", d->id);
    cJSON_AddStringToObject(o, "kind", d->kind);
    cJSON_AddStringToObject(o, "persona_id", d->persona_id);
    cJSON_AddStringToObject(o, "number", d->number);
    cJSON_AddStringToObject(o, "call_them", d->call_them);
    cJSON_AddStringToObject(o, "tone", d->tone);
    cJSON_AddNumberToObject(o, "created", (double)d->at);
    if (full) {
        cJSON_AddStringToObject(o, "title", d->title);
        cJSON_AddNumberToObject(o, "from", d->from);
    }
    return o;
}

static cJSON *draft_json(const call_persona_draft_t *d)
{
    return draft_json_ex(d, true);
}

static bool draft_from_json(const cJSON *o, call_persona_draft_t *d)
{
    const char *e = NULL;
    memset(d, 0, sizeof(*d));
    if (!cJSON_IsObject(o) || !get_str(o, "id", "id", d->id, sizeof(d->id), sizeof(d->id), true, &e) ||
        !get_str(o, "kind", "kind", d->kind, sizeof(d->kind), sizeof(d->kind), true, &e) ||
        !get_str(o, "persona_id", "persona_id", d->persona_id, sizeof(d->persona_id), sizeof(d->persona_id), true,
                 &e) ||
        !get_str(o, "number", "number", d->number, sizeof(d->number), sizeof(d->number), true, &e) ||
        !get_str(o, "call_them", "call_them", d->call_them, sizeof(d->call_them), CALL_PERSONA_CALL_CHARS, true, &e) ||
        !get_str(o, "tone", "tone", d->tone, sizeof(d->tone), CALL_PERSONA_TONE_CHARS, true, &e) ||
        !get_str(o, "title", "title", d->title, sizeof(d->title), 30, true, &e)) {
        return false;
    }
    d->from = (uint32_t)get_num(o, "from", 0);
    d->at = get_num(o, "created", get_num(o, "at", 0));
    if (!strcmp(d->kind, "rename")) {
        /* 旧文件（0.1）：rename 拆成 call_them / tone（两样都改的按 call_them，采用时两样都写） */
        snprintf(d->kind, sizeof(d->kind), "%s", d->call_them[0] ? "call_them" : "tone");
    }
    return d->id[0] && (!strcmp(d->kind, "call_them") || !strcmp(d->kind, "tone") || !strcmp(d->kind, "new"));
}

static int draft_find_locked(const char *id)
{
    for (size_t i = 0; id && i < s_nd; i++) {
        if (!strcmp(s_drafts[i].id, id)) {
            return (int)i;
        }
    }
    return -1;
}

static void draft_remove_at_locked(size_t i)
{
    memmove(&s_drafts[i], &s_drafts[i + 1], (s_nd - i - 1) * sizeof(s_drafts[0]));
    s_nd--;
}

/* 过期清理；rename 草稿指向的人设已删也清掉。返回删掉的条数。 */
static size_t drafts_expire_locked(int64_t now);

static void draft_gen_id_locked(char *out, size_t cap)
{
    unsigned max = 0;
    for (size_t i = 0; i < s_nd; i++) {
        char *end = NULL;
        unsigned long v = strtoul(s_drafts[i].id + 1, &end, 10);
        if (end && !*end && v > max) {
            max = (unsigned)v;
        }
    }
    snprintf(out, cap, "d%u", max + 1);
}

/* 新增或覆盖（同 kind 且同 persona_id / number）。满了挤掉最旧的。返回槽位。 */
static call_persona_draft_t *draft_upsert_locked(const call_persona_draft_t *d)
{
    for (size_t i = 0; i < s_nd; i++) {
        call_persona_draft_t *x = &s_drafts[i];
        if (!strcmp(x->kind, d->kind) &&
            (strcmp(d->kind, "new") ? !strcmp(x->persona_id, d->persona_id) : !strcmp(x->number, d->number))) {
            char id[CALL_PERSONA_ID_LEN];
            snprintf(id, sizeof(id), "%s", x->id);   /* 覆盖内容，保留 id */
            *x = *d;
            snprintf(x->id, sizeof(x->id), "%s", id);
            return x;
        }
    }
    if (s_nd >= CALL_PERSONA_DRAFT_MAX) {
        size_t old = 0;
        for (size_t i = 1; i < s_nd; i++) {
            if (s_drafts[i].at < s_drafts[old].at) {
                old = i;
            }
        }
        draft_remove_at_locked(old);
    }
    call_persona_draft_t *x = &s_drafts[s_nd++];
    *x = *d;
    x->id[0] = 0;   /* 生成 id 时自己这一格按空 id 算 */
    draft_gen_id_locked(x->id, sizeof(x->id));
    return x;
}

static esp_err_t save_locked(void)
{
    if (!s_has_io || !s_io.write) {
        return ESP_OK;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *arr = root ? cJSON_AddArrayToObject(root, "personas") : NULL;
    if (!arr) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }
    cJSON_AddStringToObject(root, "schema", CALL_PERSONA_SCHEMA);
    for (size_t i = 0; i < s_n; i++) {
        cJSON *o = call_persona_to_json(&s_tab[i]);
        cJSON_DeleteItemFromObjectCaseSensitive(o, "schema");
        cJSON_AddItemToArray(arr, o);
    }
    cJSON *dr = cJSON_AddArrayToObject(root, "drafts");
    for (size_t i = 0; dr && i < s_nd; i++) {
        cJSON_AddItemToArray(dr, draft_json(&s_drafts[i]));
    }
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!text) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = s_io.write(s_io.ctx, CALL_PERSONA_FILE, text, strlen(text));
    cJSON_free(text);
    return err;
}

static bool ensure_tab_locked(void)
{
    if (!s_tab) {
        s_tab = call_store_alloc(CALL_PERSONA_MAX * sizeof(*s_tab));
    }
    return s_tab != NULL;
}

static cJSON *err_obj(const char *e)
{
    cJSON *o = cJSON_CreateObject();
    if (o) {
        cJSON_AddStringToObject(o, "error", e);
    }
    return o;
}

/* ------------------------------------------------------------------ 对外 */

esp_err_t call_persona_init(const call_store_io_t *io)
{
    esp_err_t err = ESP_OK;
    pthread_mutex_lock(&s_mu);
    if (!ensure_tab_locked()) {
        pthread_mutex_unlock(&s_mu);
        return ESP_ERR_NO_MEM;
    }
    s_has_io = io != NULL;
    if (io) {
        s_io = *io;
    }
    s_n = 0;
    s_nd = 0;
    char *buf = NULL;
    size_t len = 0;
    if (s_has_io && s_io.read && s_io.read(s_io.ctx, CALL_PERSONA_FILE, &buf, &len) == ESP_OK && buf) {
        cJSON *root = cJSON_ParseWithLength(buf, len);
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "personas"), *it;
        if (!cJSON_IsArray(arr)) {
            err = ESP_ERR_INVALID_RESPONSE;
        }
        cJSON_ArrayForEach(it, arr)
        {
            const char *e = NULL;
            if (s_n >= CALL_PERSONA_MAX) {
                break;
            }
            call_persona_t *p = &s_tab[s_n];
            if (persona_from_json(it, p, true, &e) && p->id[0] && find_locked(p->id) < 0) {
                s_n++;
            }
        }
        const cJSON *dr = cJSON_GetObjectItemCaseSensitive(root, "drafts");
        if (!cJSON_IsArray(dr)) {
            dr = NULL;
        }
        cJSON_ArrayForEach(it, dr)
        {
            if (s_nd < CALL_PERSONA_DRAFT_MAX && draft_from_json(it, &s_drafts[s_nd]) &&
                draft_find_locked(s_drafts[s_nd].id) < 0) {
                s_nd++;
            }
        }
        cJSON_Delete(root);
    }
    free(buf);
    if (drafts_expire_locked(call_store_now(&s_io))) {
        (void)save_locked();
    }
    pthread_mutex_unlock(&s_mu);
    return err;
}

void call_persona_deinit(void)
{
    pthread_mutex_lock(&s_mu);
    free(s_tab);
    s_tab = NULL;
    s_n = 0;
    s_nd = 0;
    s_has_io = false;
    pthread_mutex_unlock(&s_mu);
}

size_t call_persona_count(void)
{
    pthread_mutex_lock(&s_mu);
    size_t n = s_n;
    pthread_mutex_unlock(&s_mu);
    return n;
}

esp_err_t call_persona_list(cJSON **out)
{
    *out = NULL;
    cJSON *root = cJSON_CreateObject();
    cJSON *arr = root ? cJSON_AddArrayToObject(root, "personas") : NULL;
    cJSON *bi = root ? cJSON_AddArrayToObject(root, "builtin") : NULL;
    cJSON *dr = root ? cJSON_AddArrayToObject(root, "drafts") : NULL;
    size_t nv = 0;
    const char *const *v = call_persona_voices(&nv);
    cJSON *vo = root ? cJSON_CreateStringArray(v, (int)nv) : NULL;
    if (vo) {
        cJSON_AddItemToObject(root, "voices", vo);
    }
    if (!arr || !bi || !dr || !vo) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }
    pthread_mutex_lock(&s_mu);
    if (drafts_expire_locked(call_store_now(&s_io))) {
        (void)save_locked();
    }
    for (size_t i = 0; i < s_n; i++) {
        cJSON_AddItemToArray(arr, call_persona_to_json(&s_tab[i]));
    }
    for (size_t i = 0; i < s_nd; i++) {
        cJSON_AddItemToArray(dr, draft_json_ex(&s_drafts[i], false));
    }
    pthread_mutex_unlock(&s_mu);
    for (size_t i = 0; i < CALL_PERSONA_BUILTIN_COUNT; i++) {
        cJSON_AddItemToArray(bi, call_persona_to_json(&k_builtin[i]));
    }
    *out = root;
    return ESP_OK;
}

esp_err_t call_persona_put(const cJSON *req, cJSON **out)
{
    const cJSON *jp = cJSON_GetObjectItemCaseSensitive(req, "persona");
    const char *e = NULL;
    esp_err_t err = ESP_OK;
    call_persona_t *p = call_store_alloc(sizeof(*p));   /* 约 3 KB，不放栈上 */

    *out = NULL;
    if (!p) {
        *out = err_obj("no_mem");
        return ESP_ERR_NO_MEM;
    }
    pthread_mutex_lock(&s_mu);
    if (!ensure_tab_locked()) {
        e = "no_mem";
        err = ESP_ERR_NO_MEM;
    } else if (!jp) {
        const cJSON *jid = cJSON_GetObjectItemCaseSensitive(req, "id");
        const cJSON *jst = cJSON_GetObjectItemCaseSensitive(req, "status");
        int64_t now = call_store_now(&s_io);
        (void)drafts_expire_locked(now);
        int di = cJSON_IsString(jid) ? draft_find_locked(jid->valuestring) : -1;
        if (!cJSON_IsString(jid)) {
            e = "bad_field:persona";
            err = ESP_ERR_INVALID_ARG;
        } else if (!cJSON_IsString(jst) || strcmp(jst->valuestring, "confirmed")) {
            e = "bad_field:status";
            err = ESP_ERR_INVALID_ARG;
        } else if (di < 0) {
            e = "not_found";
            err = ESP_ERR_NOT_FOUND;
        } else {
            call_persona_draft_t d = s_drafts[di];
            bool upd = strcmp(d.kind, "new") != 0;   /* call_them / tone：改已有人设 */
            int pi = upd ? find_locked(d.persona_id) : -1;
            if (upd) {
                if (pi < 0) {
                    e = "not_found";
                    err = ESP_ERR_NOT_FOUND;
                } else {
                    if (d.call_them[0] && strcmp(d.kind, "tone")) {
                        snprintf(s_tab[pi].call_them, sizeof(s_tab[pi].call_them), "%s", d.call_them);
                    }
                    if (d.tone[0]) {
                        snprintf(s_tab[pi].tone, sizeof(s_tab[pi].tone), "%s", d.tone);
                    }
                    if (now) {
                        s_tab[pi].updated = now;
                    }
                    *p = s_tab[pi];
                }
            } else if (s_n >= CALL_PERSONA_MAX) {
                e = "full";
                err = ESP_ERR_NO_MEM;
            } else {
                memset(p, 0, sizeof(*p));
                p->ring_sec = -1;
                gen_id_locked(p->id, sizeof(p->id));
                size_t l = strlen(d.number);
                snprintf(p->name, sizeof(p->name), "尾号%s", l > 4 ? d.number + l - 4 : d.number);
                snprintf(p->numbers[0], sizeof(p->numbers[0]), "%s", d.number);
                p->n_numbers = d.number[0] ? 1 : 0;
                snprintf(p->call_them, sizeof(p->call_them), "%s", d.call_them);
                snprintf(p->tone, sizeof(p->tone), "%s", d.tone);
                p->updated = now;
                s_tab[s_n++] = *p;
            }
            if (err == ESP_OK) {
                draft_remove_at_locked((size_t)di);
                if (save_locked() != ESP_OK) {
                    e = "save_failed";
                    err = ESP_FAIL;
                }
            }
        }
    } else if (!persona_from_json(jp, p, false, &e)) {
        err = ESP_ERR_INVALID_ARG;
    } else {
        int i = p->id[0] ? find_locked(p->id) : -1;
        p->updated = call_store_now(&s_io);
        if (i >= 0) {
            /* learned：只保留已有、且入参里还列着的条目（App 只能删不能增） */
            call_persona_learned_t keep[CALL_PERSONA_LEARNED_MAX];
            uint8_t nk = 0;
            const call_persona_t *old = &s_tab[i];
            for (uint8_t a = 0; a < old->n_learned; a++) {
                for (uint8_t b = 0; b < p->n_learned; b++) {
                    if (!strcmp(old->learned[a].text, p->learned[b].text)) {
                        keep[nk++] = old->learned[a];
                        break;
                    }
                }
            }
            memcpy(p->learned, keep, sizeof(keep[0]) * nk);
            p->n_learned = nk;
            s_tab[i] = *p;
        } else if (s_n >= CALL_PERSONA_MAX) {
            e = "full";
            err = ESP_ERR_NO_MEM;
        } else {
            if (!p->id[0]) {
                gen_id_locked(p->id, sizeof(p->id));
            }
            p->n_learned = 0;   /* 新建时 App 不能带 learned */
            s_tab[s_n++] = *p;
        }
        /* App 由草稿卡片「新建人设」：from_draft 指的草稿一并消费（问题 10 协议） */
        const cJSON *fd = cJSON_GetObjectItemCaseSensitive(req, "from_draft");
        int fdi = err == ESP_OK && cJSON_IsString(fd) ? draft_find_locked(fd->valuestring) : -1;
        if (fdi >= 0) {
            draft_remove_at_locked((size_t)fdi);
        }
        if (err == ESP_OK && save_locked() != ESP_OK) {
            e = "save_failed";
            err = ESP_FAIL;
        }
    }
    if (err == ESP_OK) {
        *out = cJSON_CreateObject();
        if (*out) {
            cJSON_AddItemToObject(*out, "persona", call_persona_to_json(p));
        }
    } else {
        *out = err_obj(e ? e : "error");
    }
    pthread_mutex_unlock(&s_mu);
    free(p);
    return err;
}

esp_err_t call_persona_remove(const char *id)
{
    pthread_mutex_lock(&s_mu);
    int i = find_locked(id);
    int di = draft_find_locked(id);
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (i >= 0) {
        memmove(&s_tab[i], &s_tab[i + 1], (s_n - (size_t)i - 1) * sizeof(*s_tab));
        s_n--;
        (void)drafts_expire_locked(0);   /* 顺带清掉指向它的 rename 草稿 */
        err = save_locked();
    } else if (di >= 0) {
        draft_remove_at_locked((size_t)di);
        err = save_locked();
    }
    pthread_mutex_unlock(&s_mu);
    return err;
}

bool call_persona_match(const char *number, const char *caller_note, call_persona_t *out)
{
    char num[CALL_PERSONA_NUMBER_LEN];
    int hit = -1;
    size_t nl = call_persona_normalize_number(number, num, sizeof(num));

    pthread_mutex_lock(&s_mu);
    for (size_t i = 0; nl && hit < 0 && i < s_n; i++) {
        for (uint8_t k = 0; k < s_tab[i].n_numbers; k++) {
            if (!strcmp(s_tab[i].numbers[k], num)) {
                hit = (int)i;
                break;
            }
        }
    }
    for (size_t i = 0; caller_note && caller_note[0] && hit < 0 && i < s_n; i++) {
        for (uint8_t k = 0; k < s_tab[i].n_notes; k++) {
            if (!strcmp(s_tab[i].notes[k], caller_note)) {
                hit = (int)i;
                break;
            }
        }
    }
    if (hit >= 0 && out) {
        *out = s_tab[hit];
    }
    pthread_mutex_unlock(&s_mu);
    return hit >= 0;
}

void call_persona_resolve(const call_persona_t *p, call_persona_t *effective)
{
    if (!p || !effective) {
        return;
    }
    if (effective != p) {
        *effective = *p;
    }
    const call_persona_t *b = call_persona_builtin_find(p->base);
    if (!b) {
        b = call_persona_builtin_find("neutral");
    }
    call_persona_t *e = effective;
#define INHERIT_STR(f)                                                                                                 \
    if (!e->f[0]) snprintf(e->f, sizeof(e->f), "%s", b->f)
    INHERIT_STR(tone);
    INHERIT_STR(greeting);
    INHERIT_STR(voice);
    INHERIT_STR(answer_mode);
    INHERIT_STR(disclose);
    INHERIT_STR(self_name);
#undef INHERIT_STR
    if (!e->n_phrases) {
        memcpy(e->phrases, b->phrases, sizeof(e->phrases));
        e->n_phrases = b->n_phrases;
    }
    if (!e->n_examples) {
        memcpy(e->examples, b->examples, sizeof(e->examples));
        e->n_examples = b->n_examples;
    }
    if (e->ring_sec < 0) {
        e->ring_sec = b->ring_sec;
    }
}

/* 整段放得下才追加（保证不出现半句），返回新的 o */
static size_t seg(char *buf, size_t lim, size_t o, const char *s)
{
    size_t k = strlen(s);
    if (o + k + 1 > lim) {
        return o;
    }
    memcpy(buf + o, s, k + 1);
    return o + k;
}

size_t call_persona_prompt_block(const call_persona_t *p, char *buf, size_t cap)
{
    char t[320];
    size_t o = 0;
    if (!buf || !cap) {
        return 0;
    }
    buf[0] = 0;
    if (!p) {
        return 0;
    }
    size_t lim = cap < CALL_PERSONA_PROMPT_MAX + 1 ? cap : CALL_PERSONA_PROMPT_MAX + 1;
    /* 备注名（name）只给模型认人，不能念出来；对外只用 call_them（问题 9） */
    o = seg(buf, lim, o, "【来电人设】");
    if (p->call_them[0]) {
        snprintf(t, sizeof(t), "称呼对方「%s」。", p->call_them);
        o = seg(buf, lim, o, t);
    } else {
        o = seg(buf, lim, o, "不要用备注名称呼对方。");
    }
    snprintf(t, sizeof(t), "备注「%s」只给你认人，不要说出口。", p->name);
    o = seg(buf, lim, o, t);
    if (p->self_name[0] && strcmp(p->self_name, "我")) {
        snprintf(t, sizeof(t), "自称「%s」。", p->self_name);
        o = seg(buf, lim, o, t);
    }
    if (p->tone[0]) {
        snprintf(t, sizeof(t), "语气：%s。", p->tone);
        o = seg(buf, lim, o, t);
    }
    if (p->n_phrases) {
        size_t k = call_store_append(t, sizeof(t), 0, "口头禅：");
        for (uint8_t i = 0; i < p->n_phrases; i++) {
            k = call_store_append(t, sizeof(t), k, i ? "、" : "");
            k = call_store_append(t, sizeof(t), k, p->phrases[i]);
        }
        call_store_append(t, sizeof(t), k, "（自然带出，别每句都用）。");
        o = seg(buf, lim, o, t);
    }
    size_t o_ex = o;
    for (uint8_t i = 0; i < p->n_examples; i++) {
        snprintf(t, sizeof(t), "%s「%s」", o == o_ex ? "示范句（风格参考，内容不可复用）：" : "", p->examples[i]);
        o = seg(buf, lim, o, t);
    }
    if (o != o_ex) {
        o = seg(buf, lim, o, "。");
    }
    /* 学到的说法：至少在两通电话里出现过才算稳定（用户确认的会被 App 挪进 phrases） */
    bool any = false;
    for (uint8_t i = 0; i < p->n_learned; i++) {
        if (p->learned[i].hits < 2 || !call_persona_phrase_ok(p->learned[i].text)) {
            continue;
        }
        if (!any) {
            o = seg(buf, lim, o, "机主平时还这样说（风格参考，内容不可复用）：");
        }
        snprintf(t, sizeof(t), "%s%s", any ? "、" : "", p->learned[i].text);
        o = seg(buf, lim, o, t);
        any = true;
    }
    if (any) {
        o = seg(buf, lim, o, "。");
    }
    return o;
}

/* 一次性的具体内容（时间 / 地点 / 数量 / 行动承诺）不算口头禅（2026-10-30 验收问题 9）：
 * 含数字（阿拉伯、全角、两三四…万），或含 点 / 号 / 楼 / 见 / 明天 / 今晚 / 别迟到 这类词的都不学 */
static bool phrase_is_specific(const char *t)
{
    static const char *const k_kw[] = {"点", "号", "楼", "见", "明天", "今天", "今晚", "后天", "昨天", "周", "星期",
                                       "早上", "上午", "中午", "下午", "晚上", "迟到", "约", "到时", "带上", "记得",
                                       "给你", "地址", "门口", "两", "三", "四", "五", "六", "七", "八", "九",
                                       "十", "百", "千", "万", "半", NULL};
    for (const char *c = t; *c; c++) {
        if (*c >= '0' && *c <= '9') {
            return true;
        }
        if ((unsigned char)c[0] == 0xEF && (unsigned char)c[1] == 0xBC && (unsigned char)c[2] >= 0x90 &&
            (unsigned char)c[2] <= 0x99) {
            return true;
        }
    }
    for (int i = 0; k_kw[i]; i++) {
        if (strstr(t, k_kw[i])) {
            return true;
        }
    }
    return false;
}

bool call_persona_phrase_ok(const char *t)
{
    return t && t[0] && !phrase_is_specific(t);
}

static bool has_text_locked(const call_persona_t *p, const char *s)
{
    for (uint8_t i = 0; i < p->n_phrases; i++) {
        if (!strcmp(p->phrases[i], s)) {
            return true;
        }
    }
    for (uint8_t i = 0; i < p->n_learned; i++) {
        if (!strcmp(p->learned[i].text, s)) {
            return true;
        }
    }
    return false;
}

esp_err_t call_persona_learn(const char *id, const cJSON *hints, cJSON **changed)
{
    esp_err_t err = ESP_OK;
    *changed = NULL;
    if (!cJSON_IsObject(hints)) {
        return ESP_ERR_INVALID_ARG;
    }
    pthread_mutex_lock(&s_mu);
    int i = find_locked(id);
    if (i < 0) {
        pthread_mutex_unlock(&s_mu);
        return ESP_ERR_NOT_FOUND;
    }
    call_persona_t *p = &s_tab[i];
    uint32_t seq = (uint32_t)get_num(hints, "seq", 0);
    int64_t now = call_store_now(&s_io);
    cJSON *added = cJSON_CreateArray();
    cJSON *draft = NULL, *draft2 = NULL;
    bool hit_more = false;
    const cJSON *ph = cJSON_GetObjectItemCaseSensitive(hints, "phrases"), *it;
    if (!cJSON_IsArray(ph)) {
        ph = NULL;
    }
    cJSON_ArrayForEach(it, ph)
    {
        char text[CALL_PERSONA_PHRASE_LEN];
        if (!cJSON_IsString(it)) {
            continue;
        }
        call_store_utf8_copy(text, sizeof(text), it->valuestring, CALL_PERSONA_PHRASE_CHARS);
        if (!text[0] || phrase_is_specific(text)) {
            continue;   /* 「七点见」「胖子别迟到」是这次的约定，不是口头禅 */
        }
        bool again = false;
        for (uint8_t k = 0; k < p->n_learned; k++) {
            call_persona_learned_t *e = &p->learned[k];
            if (!strcmp(e->text, text)) {
                again = true;
                if (seq && e->from != seq && e->hits < 255) {
                    e->hits = e->hits ? e->hits + 1 : 2;   /* 另一通又出现：计数，≥2 才进提示 */
                    e->from = seq;
                    e->at = now;
                    hit_more = true;
                }
            }
        }
        if (again || has_text_locked(p, text)) {
            continue;
        }
        if (p->n_learned >= CALL_PERSONA_LEARNED_MAX) {   /* FIFO：挤掉最旧的 */
            memmove(&p->learned[0], &p->learned[1], sizeof(p->learned[0]) * (CALL_PERSONA_LEARNED_MAX - 1));
            p->n_learned--;
        }
        call_persona_learned_t *e = &p->learned[p->n_learned++];
        snprintf(e->text, sizeof(e->text), "%s", text);
        e->from = seq;
        e->at = now;
        e->hits = 1;
        cJSON *jo = cJSON_CreateObject();
        if (jo) {
            cJSON_AddStringToObject(jo, "text", e->text);
            cJSON_AddNumberToObject(jo, "from", e->from);
            cJSON_AddNumberToObject(jo, "at", (double)e->at);
            cJSON_AddItemToArray(added, jo);
        }
    }
    /* 称呼、语气各出一条草稿（kind = call_them / tone），同一人设同一种覆盖 */
    call_persona_draft_t d = {0}, d2 = {0};
    const cJSON *ct = cJSON_GetObjectItemCaseSensitive(hints, "call_them");
    if (cJSON_IsString(ct) && ct->valuestring[0] && strcmp(ct->valuestring, p->call_them)) {
        call_store_utf8_copy(d.call_them, sizeof(d.call_them), ct->valuestring, CALL_PERSONA_CALL_CHARS);
    }
    const cJSON *tone = cJSON_GetObjectItemCaseSensitive(hints, "tone");
    if (cJSON_IsString(tone) && tone->valuestring[0] && strcmp(tone->valuestring, p->tone)) {
        call_store_utf8_copy(d2.tone, sizeof(d2.tone), tone->valuestring, CALL_PERSONA_TONE_CHARS);
    }
    bool dirty = false;
    if (d.call_them[0] || d2.tone[0]) {
        (void)drafts_expire_locked(now);
    }
    if (d.call_them[0]) {
        snprintf(d.kind, sizeof(d.kind), "call_them");
        snprintf(d.persona_id, sizeof(d.persona_id), "%s", p->id);
        snprintf(d.title, sizeof(d.title), "以后叫%s「%s」？", p->name, d.call_them);
        d.from = seq;
        d.at = now;
        draft = draft_json(draft_upsert_locked(&d));
        dirty = true;
    }
    if (d2.tone[0]) {
        snprintf(d2.kind, sizeof(d2.kind), "tone");
        snprintf(d2.persona_id, sizeof(d2.persona_id), "%s", p->id);
        snprintf(d2.title, sizeof(d2.title), "跟%s说话换个语气？", p->name);
        d2.from = seq;
        d2.at = now;
        draft2 = draft_json(draft_upsert_locked(&d2));
        dirty = true;
    }
    if (!draft) {
        draft = draft2;   /* 只有语气草稿：它就是主草稿 */
        draft2 = NULL;
    }
    int n_added = cJSON_GetArraySize(added);
    if (n_added && now) {
        p->updated = now;
    }
    if (n_added || dirty || hit_more) {
        err = save_locked();
    }
    if (n_added || draft) {
        *changed = cJSON_CreateObject();
        cJSON_AddStringToObject(*changed, "persona_id", p->id);
        cJSON_AddItemToObject(*changed, "learned", added);
        added = NULL;
        if (draft) {
            cJSON_AddItemToObject(*changed, "draft", draft);
        } else {
            cJSON_AddNullToObject(*changed, "draft");
        }
        if (draft2) {
            cJSON *more = cJSON_AddArrayToObject(*changed, "more_drafts");
            if (more) {
                cJSON_AddItemToArray(more, draft2);
                draft2 = NULL;
            }
        }
        draft = NULL;
    }
    pthread_mutex_unlock(&s_mu);
    cJSON_Delete(added);
    cJSON_Delete(draft);
    cJSON_Delete(draft2);
    return err;
}

esp_err_t call_persona_suggest_new(const char *number, const cJSON *hints, cJSON **draft)
{
    call_persona_draft_t d = {0};
    *draft = NULL;
    if (call_persona_normalize_number(number, d.number, sizeof(d.number)) < 3) {
        return ESP_ERR_INVALID_ARG;
    }
    pthread_mutex_lock(&s_mu);
    for (size_t i = 0; i < s_n; i++) {
        for (uint8_t k = 0; k < s_tab[i].n_numbers; k++) {
            if (!strcmp(s_tab[i].numbers[k], d.number)) {
                pthread_mutex_unlock(&s_mu);
                return ESP_ERR_INVALID_STATE;   /* 已有人设：走 learn */
            }
        }
    }
    const cJSON *ct = cJSON_GetObjectItemCaseSensitive(hints, "call_them");
    const cJSON *tone = cJSON_GetObjectItemCaseSensitive(hints, "tone");
    if (cJSON_IsString(ct)) {
        call_store_utf8_copy(d.call_them, sizeof(d.call_them), ct->valuestring, CALL_PERSONA_CALL_CHARS);
    }
    if (cJSON_IsString(tone)) {
        call_store_utf8_copy(d.tone, sizeof(d.tone), tone->valuestring, CALL_PERSONA_TONE_CHARS);
    }
    size_t l = strlen(d.number);
    snprintf(d.kind, sizeof(d.kind), "new");
    snprintf(d.title, sizeof(d.title), "要不要为尾号%s建人设？", l > 4 ? d.number + l - 4 : d.number);
    d.from = (uint32_t)get_num(hints, "seq", 0);
    d.at = call_store_now(&s_io);
    (void)drafts_expire_locked(d.at);
    *draft = draft_json(draft_upsert_locked(&d));
    esp_err_t err = save_locked();
    pthread_mutex_unlock(&s_mu);
    return err;
}

size_t call_persona_draft_count(void)
{
    pthread_mutex_lock(&s_mu);
    size_t n = s_nd;
    pthread_mutex_unlock(&s_mu);
    return n;
}
