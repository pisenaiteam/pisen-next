/*
 * 电话助手·场景（常备指令）存储实现，见 call_scene.h。
 * 纯 C + cJSON + pthread 互斥锁：设备与宿主同一份代码，文件读写经 call_store_io_t。
 */
#include "call_scene.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "call_addr.h"

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static call_store_io_t s_io;
static bool s_has_io;
static call_scene_t *s_tab;   /* PSRAM：CALL_SCENE_MAX 条 */
static size_t s_n;

/* ------------------------------------------------------------------ 意图 */

/* 外卖（delivery）与快递（express）分开存；固件意图只有「快递外卖」一类，匹配时两类都是候选（见 call_scene_match）。 */
static const char *const k_codes[] = {"delivery", "express", "sales", "work", "friend", "scam", "other"};
static const char *const k_labels[] = {"外卖", "快递", "推销", "工作", "亲友", "诈骗嫌疑", "其他"};
#define N_INTENTS (sizeof(k_codes) / sizeof(k_codes[0]))

const char *call_scene_intent_code(const char *intent)
{
    if (!intent || !intent[0]) {
        return NULL;
    }
    for (size_t i = 0; i < N_INTENTS; i++) {
        if (!strcmp(intent, k_codes[i]) || !strcmp(intent, k_labels[i])) {
            return k_codes[i];
        }
    }
    /* ca_dialog 的意图名 / 短名 */
    if (!strcmp(intent, "快递外卖")) return "delivery";
    if (!strcmp(intent, "诈骗")) return "scam";
    return NULL;
}

static bool is_parcel(const char *code)
{
    return code && (!strcmp(code, "delivery") || !strcmp(code, "express"));
}

static size_t intent_idx(const char *code)
{
    for (size_t i = 0; i < N_INTENTS; i++) {
        if (code && !strcmp(code, k_codes[i])) {
            return i;
        }
    }
    return N_INTENTS - 1;
}

const char *call_scene_intent_label(const char *code)
{
    return k_labels[intent_idx(code)];
}

/* 对方第一句更像快递还是外卖：返回 "express" / "delivery" / NULL（分不出） */
static const char *parcel_hint(const char *text)
{
    static const char *const k_express[] = {"快递", "顺丰", "丰巢", "驿站", "中通", "圆通", "韵达", "申通",
                                            "京东", "邮政", "包裹", "取件"};
    static const char *const k_food[] = {"外卖", "美团", "饿了么", "送餐", "骑手", "订餐", "餐到了"};
    unsigned e = 0, f = 0;
    for (size_t i = 0; text && i < sizeof(k_express) / sizeof(k_express[0]); i++) {
        e += strstr(text, k_express[i]) != NULL;
    }
    for (size_t i = 0; text && i < sizeof(k_food) / sizeof(k_food[0]); i++) {
        f += strstr(text, k_food[i]) != NULL;
    }
    return e > f ? "express" : f > e ? "delivery" : NULL;
}

/* ------------------------------------------------------------------ JSON ↔ 结构 */

static char s_errbuf[48];   /* 带字段名的错误码；只在持锁时写 */

static const char *seterr(const char *kind, const char *field)
{
    snprintf(s_errbuf, sizeof(s_errbuf), "%s:%s", kind, field);
    return s_errbuf;
}

/* 取字符串字段到定长缓冲：lenient=true 时超长截断，否则报 too_long。缺省返回 true（dst 不动）。 */
static bool get_str(const cJSON *o, const char *key, char *dst, size_t cap, size_t max_chars, bool lenient,
                    bool *present, const char **err)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (present) {
        *present = false;
    }
    if (!v || cJSON_IsNull(v)) {
        return true;
    }
    if (!cJSON_IsString(v)) {
        *err = seterr("bad_field", key);
        return false;
    }
    if (!lenient && call_store_utf8_len(v->valuestring) > max_chars) {
        *err = seterr("too_long", key);
        return false;
    }
    call_store_utf8_copy(dst, cap, v->valuestring, max_chars);
    if (present) {
        *present = true;
    }
    return true;
}

static int64_t get_num(const cJSON *o, const char *key, int64_t dflt)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsNumber(v) && v->valuedouble >= 0 ? (int64_t)v->valuedouble : dflt;
}

/* 解析单条场景。base 不为 NULL 时以它为底（修改）。成功返回 true。 */
static bool scene_from_json(const cJSON *o, call_scene_t *s, bool lenient, const char **err)
{
    char tmp[CALL_SCENE_INSTR_LEN];
    bool present;

    if (!cJSON_IsObject(o)) {
        *err = "bad_field:scene";
        return false;
    }
    const cJSON *schema = cJSON_GetObjectItemCaseSensitive(o, "schema");
    if (schema && !(cJSON_IsString(schema) && !strcmp(schema->valuestring, CALL_SCENE_SCHEMA))) {
        *err = "bad_schema";
        return false;
    }
    memset(s, 0, sizeof(*s));
    tmp[0] = 0;
    if (!get_str(o, "id", tmp, sizeof(tmp), sizeof(tmp), true, &present, err)) {
        return false;
    }
    if (present && tmp[0]) {
        if (!call_store_id_ok(tmp, CALL_SCENE_ID_LEN)) {
            *err = "bad_field:id";
            return false;
        }
        snprintf(s->id, sizeof(s->id), "%s", tmp);
    }
    /* 意图（必填） */
    tmp[0] = 0;
    if (!get_str(o, "intent", tmp, sizeof(tmp), 16, true, NULL, err)) {
        return false;
    }
    const char *code = call_scene_intent_code(tmp);
    if (!code) {
        *err = "bad_field:intent";
        return false;
    }
    snprintf(s->intent, sizeof(s->intent), "%s", code);
    /* 指令（必填） */
    if (!get_str(o, "instruction", s->instruction, sizeof(s->instruction), CALL_SCENE_INSTR_CHARS, lenient, NULL,
                 err)) {
        return false;
    }
    if (!s->instruction[0]) {
        *err = "bad_field:instruction";
        return false;
    }
    if (!get_str(o, "name", s->name, sizeof(s->name), CALL_SCENE_NAME_CHARS, lenient, NULL, err) ||
        !get_str(o, "say_example", s->say_example, sizeof(s->say_example), CALL_SCENE_EXAMPLE_CHARS, lenient, NULL,
                 err)) {
        return false;
    }
    if (!get_str(o, "preference", s->preference, sizeof(s->preference), CALL_SCENE_INSTR_CHARS, lenient, NULL, err) ||
        !get_str(o, "address", s->address, sizeof(s->address), CALL_SCENE_INSTR_CHARS, lenient, NULL, err)) {
        return false;
    }
    if (!s->name[0]) {   /* App 新建可以不给名字：取指令开头 10 个字 */
        call_store_utf8_copy(s->name, sizeof(s->name), s->instruction, 10);
    }
    /* 关键词 */
    const cJSON *kw = cJSON_GetObjectItemCaseSensitive(o, "keywords");
    if (kw && !cJSON_IsNull(kw)) {
        if (!cJSON_IsArray(kw)) {
            *err = "bad_field:keywords";
            return false;
        }
        const cJSON *k;
        cJSON_ArrayForEach(k, kw)
        {
            if (!cJSON_IsString(k)) {
                *err = "bad_field:keywords";
                return false;
            }
            if (!k->valuestring[0]) {
                continue;
            }
            if (call_store_utf8_len(k->valuestring) > CALL_SCENE_KEYWORD_CHARS && !lenient) {
                *err = "too_long:keywords";
                return false;
            }
            if (s->n_keywords >= CALL_SCENE_KEYWORDS_MAX) {
                if (lenient) {
                    break;
                }
                *err = "too_long:keywords";
                return false;
            }
            bool dup = false;
            for (size_t i = 0; i < s->n_keywords; i++) {
                dup |= !strcmp(s->keywords[i], k->valuestring);
            }
            if (!dup) {
                call_store_utf8_copy(s->keywords[s->n_keywords++], CALL_SCENE_KEYWORD_LEN, k->valuestring,
                                     CALL_SCENE_KEYWORD_CHARS);
            }
        }
    }
    /* 状态 */
    tmp[0] = 0;
    if (!get_str(o, "status", tmp, sizeof(tmp), 16, true, &present, err)) {
        return false;
    }
    if (present && strcmp(tmp, "draft") && strcmp(tmp, "confirmed")) {
        *err = "bad_field:status";
        return false;
    }
    s->status = (present && !strcmp(tmp, "draft")) ? CALL_SCENE_DRAFT : CALL_SCENE_CONFIRMED;
    /* 来源 */
    const cJSON *src = cJSON_GetObjectItemCaseSensitive(o, "source");
    if (cJSON_IsObject(src)) {
        s->src_seq = (uint32_t)get_num(src, "seq", 0);
        s->learned_at = get_num(src, "learned_at", 0);
        tmp[0] = 0;
        if (!get_str(src, "by", tmp, sizeof(tmp), 16, true, NULL, err)) {
            return false;
        }
        if (tmp[0] && strcmp(tmp, "extract") && strcmp(tmp, "typed") && strcmp(tmp, "app")) {
            *err = "bad_field:source.by";
            return false;
        }
        snprintf(s->src_by, sizeof(s->src_by), "%s", tmp);
    } else if (src && !cJSON_IsNull(src)) {
        *err = "bad_field:source";
        return false;
    }
    s->uses = (uint32_t)get_num(o, "uses", 0);
    s->last_used = get_num(o, "last_used", 0);
    /* has_address：抽取 / App 给的判断，与设备规则取或（只能更保守，不能把含地址的标成不含） */
    const cJSON *ha = cJSON_GetObjectItemCaseSensitive(o, "has_address");
    if (ha && !cJSON_IsBool(ha) && !cJSON_IsNull(ha)) {
        *err = "bad_field:has_address";
        return false;
    }
    bool legacy = !s->preference[0] && !s->address[0];
    s->has_address = cJSON_IsTrue(ha) || s->address[0] ||
                     (legacy && (call_addr_has(s->instruction) || call_addr_has(s->say_example) || call_addr_has(s->name)));
    return true;
}

cJSON *call_scene_to_json(const call_scene_t *s)
{
    cJSON *o = cJSON_CreateObject();
    if (!o || !s) {
        return o;
    }
    cJSON_AddStringToObject(o, "schema", CALL_SCENE_SCHEMA);
    cJSON_AddStringToObject(o, "id", s->id);
    cJSON_AddStringToObject(o, "name", s->name);
    cJSON_AddStringToObject(o, "intent", s->intent);
    cJSON *kw = cJSON_AddArrayToObject(o, "keywords");
    for (size_t i = 0; kw && i < s->n_keywords; i++) {
        cJSON_AddItemToArray(kw, cJSON_CreateString(s->keywords[i]));
    }
    cJSON_AddStringToObject(o, "instruction", s->instruction);
    cJSON_AddStringToObject(o, "say_example", s->say_example);
    cJSON *src = cJSON_AddObjectToObject(o, "source");
    if (src) {
        cJSON_AddNumberToObject(src, "seq", s->src_seq);
        cJSON_AddNumberToObject(src, "learned_at", (double)s->learned_at);
        cJSON_AddStringToObject(src, "by", s->src_by[0] ? s->src_by : "app");
    }
    cJSON_AddStringToObject(o, "status", s->status == CALL_SCENE_CONFIRMED ? "confirmed" : "draft");
    cJSON_AddNumberToObject(o, "uses", s->uses);
    cJSON_AddNumberToObject(o, "last_used", (double)s->last_used);
    cJSON_AddBoolToObject(o, "has_address", s->has_address);
    cJSON_AddStringToObject(o, "preference", s->preference);
    cJSON_AddStringToObject(o, "address", s->address);
    return o;
}

/* ------------------------------------------------------------------ 表操作（持锁） */

static int find_locked(const char *id)
{
    for (size_t i = 0; id && i < s_n; i++) {
        if (!strcmp(s_tab[i].id, id)) {
            return (int)i;
        }
    }
    return -1;
}

static size_t drafts_locked(void)
{
    size_t d = 0;
    for (size_t i = 0; i < s_n; i++) {
        d += s_tab[i].status == CALL_SCENE_DRAFT;
    }
    return d;
}

static void remove_at_locked(size_t i)
{
    memmove(&s_tab[i], &s_tab[i + 1], (s_n - i - 1) * sizeof(*s_tab));
    s_n--;
}

static void gen_id_locked(char *out, size_t cap)
{
    unsigned max = 0;
    for (size_t i = 0; i < s_n; i++) {
        if (s_tab[i].id[0] == 's') {
            char *end = NULL;
            unsigned long v = strtoul(s_tab[i].id + 1, &end, 10);
            if (end && !*end && v > max) {
                max = (unsigned)v;
            }
        }
    }
    snprintf(out, cap, "s%u", max + 1);
}

/* 草稿过期：返回删掉的条数。未对时（now=0）不清理；还没记时间的草稿从现在开始计时。 */
static size_t expire_locked(int64_t now)
{
    size_t removed = 0;
    if (!now) {
        return 0;
    }
    for (size_t i = 0; i < s_n;) {
        call_scene_t *s = &s_tab[i];
        if (s->status == CALL_SCENE_DRAFT) {
            if (!s->learned_at) {
                s->learned_at = now;
            } else if (now - s->learned_at > CALL_SCENE_DRAFT_TTL_S) {
                remove_at_locked(i);
                removed++;
                continue;
            }
        }
        i++;
    }
    return removed;
}

static int oldest_draft_locked(void)
{
    int best = -1;
    for (size_t i = 0; i < s_n; i++) {
        if (s_tab[i].status == CALL_SCENE_DRAFT && (best < 0 || s_tab[i].learned_at < s_tab[best].learned_at)) {
            best = (int)i;
        }
    }
    return best;
}

static esp_err_t save_locked(void)
{
    if (!s_has_io || !s_io.write) {
        return ESP_OK;   /* 没注入写回调：只在内存里 */
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *arr = root ? cJSON_AddArrayToObject(root, "scenes") : NULL;
    if (!arr) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }
    cJSON_AddStringToObject(root, "schema", CALL_SCENE_SCHEMA);
    for (size_t i = 0; i < s_n; i++) {
        cJSON *o = call_scene_to_json(&s_tab[i]);
        cJSON_DeleteItemFromObjectCaseSensitive(o, "schema");   /* 文件里只在顶层写一次 */
        cJSON_AddItemToArray(arr, o);
    }
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!text) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = s_io.write(s_io.ctx, CALL_SCENE_FILE, text, strlen(text));
    cJSON_free(text);
    return err;
}

static bool ensure_tab_locked(void)
{
    if (!s_tab) {
        s_tab = call_store_alloc(CALL_SCENE_MAX * sizeof(*s_tab));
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

static cJSON *scene_obj(const call_scene_t *s, bool dup)
{
    cJSON *o = cJSON_CreateObject();
    if (o) {
        cJSON_AddItemToObject(o, "scene", call_scene_to_json(s));
        if (dup) {
            cJSON_AddBoolToObject(o, "dup", true);
        }
    }
    return o;
}

/* ------------------------------------------------------------------ 对外 */

esp_err_t call_scene_init(const call_store_io_t *io)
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
    char *buf = NULL;
    size_t len = 0;
    if (s_has_io && s_io.read && s_io.read(s_io.ctx, CALL_SCENE_FILE, &buf, &len) == ESP_OK && buf) {
        cJSON *root = cJSON_ParseWithLength(buf, len);
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "scenes");
        const cJSON *it;
        if (!cJSON_IsArray(arr)) {
            err = ESP_ERR_INVALID_RESPONSE;   /* 文件坏了：按空表起，下次写入覆盖 */
        }
        cJSON_ArrayForEach(it, arr)
        {
            const char *e = NULL;
            if (s_n >= CALL_SCENE_MAX) {
                break;
            }
            call_scene_t *s = &s_tab[s_n];
            if (scene_from_json(it, s, true, &e) && s->id[0] && find_locked(s->id) < 0) {
                s_n++;
            }
        }
        cJSON_Delete(root);
    }
    free(buf);
    if (expire_locked(call_store_now(&s_io))) {
        (void)save_locked();
    }
    pthread_mutex_unlock(&s_mu);
    return err;
}

void call_scene_deinit(void)
{
    pthread_mutex_lock(&s_mu);
    free(s_tab);
    s_tab = NULL;
    s_n = 0;
    s_has_io = false;
    pthread_mutex_unlock(&s_mu);
}

size_t call_scene_count(size_t *drafts)
{
    pthread_mutex_lock(&s_mu);
    size_t n = s_n;
    if (drafts) {
        *drafts = drafts_locked();
    }
    pthread_mutex_unlock(&s_mu);
    return n;
}

/* 排序键：已采用在前；同组新的在前（last_used，没有就 learned_at） */
static int cmp_order(const void *a, const void *b)
{
    const call_scene_t *x = *(const call_scene_t *const *)a, *y = *(const call_scene_t *const *)b;
    if (x->status != y->status) {
        return x->status == CALL_SCENE_CONFIRMED ? -1 : 1;
    }
    int64_t tx = x->last_used ? x->last_used : x->learned_at, ty = y->last_used ? y->last_used : y->learned_at;
    return tx > ty ? -1 : tx < ty ? 1 : strcmp(x->id, y->id);
}

esp_err_t call_scene_list(cJSON **out)
{
    *out = NULL;
    pthread_mutex_lock(&s_mu);
    if (expire_locked(call_store_now(&s_io))) {
        (void)save_locked();
    }
    const call_scene_t *ord[CALL_SCENE_MAX];
    for (size_t i = 0; i < s_n; i++) {
        ord[i] = &s_tab[i];
    }
    qsort(ord, s_n, sizeof(ord[0]), cmp_order);
    cJSON *root = cJSON_CreateObject();
    cJSON *arr = root ? cJSON_AddArrayToObject(root, "scenes") : NULL;
    for (size_t i = 0; arr && i < s_n; i++) {
        cJSON_AddItemToArray(arr, call_scene_to_json(ord[i]));
    }
    pthread_mutex_unlock(&s_mu);
    if (!arr) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }
    *out = root;
    return ESP_OK;
}

esp_err_t call_scene_put(const cJSON *req, cJSON **out)
{
    const cJSON *jscene = cJSON_GetObjectItemCaseSensitive(req, "scene");
    const char *e = NULL;
    esp_err_t err = ESP_OK;
    call_scene_t s;

    *out = NULL;
    pthread_mutex_lock(&s_mu);
    if (!ensure_tab_locked()) {
        pthread_mutex_unlock(&s_mu);
        *out = err_obj("no_mem");
        return ESP_ERR_NO_MEM;
    }
    int64_t now = call_store_now(&s_io);
    (void)expire_locked(now);
    if (!jscene) {
        /* {"id","status"}：只改状态（采用草稿） */
        const cJSON *jid = cJSON_GetObjectItemCaseSensitive(req, "id");
        const cJSON *jst = cJSON_GetObjectItemCaseSensitive(req, "status");
        int i = cJSON_IsString(jid) ? find_locked(jid->valuestring) : -1;
        if (!cJSON_IsString(jid) || !cJSON_IsString(jst) ||
            (strcmp(jst->valuestring, "confirmed") && strcmp(jst->valuestring, "draft"))) {
            e = cJSON_IsString(jid) ? "bad_field:status" : "bad_field:scene";
            err = ESP_ERR_INVALID_ARG;
        } else if (i < 0) {
            e = "not_found";
            err = ESP_ERR_NOT_FOUND;
        } else {
            call_scene_status_t st = !strcmp(jst->valuestring, "draft") ? CALL_SCENE_DRAFT : CALL_SCENE_CONFIRMED;
            if (st == CALL_SCENE_DRAFT && s_tab[i].status != CALL_SCENE_DRAFT &&
                drafts_locked() >= CALL_SCENE_DRAFT_MAX) {
                e = "drafts_full";
                err = ESP_ERR_NO_MEM;
            } else {
                if (st == CALL_SCENE_DRAFT && s_tab[i].status != CALL_SCENE_DRAFT) {
                    s_tab[i].learned_at = now;   /* 退回草稿：重新计 7 天 */
                }
                s_tab[i].status = st;
                s = s_tab[i];
            }
        }
    } else if (!scene_from_json(jscene, &s, false, &e)) {
        err = ESP_ERR_INVALID_ARG;
    } else {
        int i = s.id[0] ? find_locked(s.id) : -1;
        if (i >= 0) {
            /* 整条修改：使用统计与来源时间由设备维护 */
            s.uses = s_tab[i].uses;
            s.last_used = s_tab[i].last_used;
            if (!s.learned_at) {
                s.learned_at = s_tab[i].learned_at;
            }
            if (!s.src_by[0]) {
                snprintf(s.src_by, sizeof(s.src_by), "%s", s_tab[i].src_by);
            }
            if (s.status == CALL_SCENE_DRAFT && s_tab[i].status != CALL_SCENE_DRAFT &&
                drafts_locked() >= CALL_SCENE_DRAFT_MAX) {
                e = "drafts_full";
                err = ESP_ERR_NO_MEM;
            } else {
                s_tab[i] = s;
            }
        } else if (s_n >= CALL_SCENE_MAX) {
            e = "full";
            err = ESP_ERR_NO_MEM;
        } else if (s.status == CALL_SCENE_DRAFT && drafts_locked() >= CALL_SCENE_DRAFT_MAX) {
            e = "drafts_full";
            err = ESP_ERR_NO_MEM;
        } else {
            if (!s.id[0]) {
                gen_id_locked(s.id, sizeof(s.id));
            }
            s.uses = 0;
            s.last_used = 0;
            if (!s.src_by[0]) {
                snprintf(s.src_by, sizeof(s.src_by), "app");
            }
            if (!s.learned_at) {
                s.learned_at = now;
            }
            s_tab[s_n++] = s;
        }
    }
    if (err == ESP_OK && save_locked() != ESP_OK) {
        e = "save_failed";
        err = ESP_FAIL;
    }
    *out = err == ESP_OK ? scene_obj(&s, false) : err_obj(e ? e : "error");
    pthread_mutex_unlock(&s_mu);
    return err;
}

esp_err_t call_scene_remove(const char *id)
{
    pthread_mutex_lock(&s_mu);
    int i = find_locked(id);
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (i >= 0) {
        remove_at_locked((size_t)i);
        err = save_locked();
    }
    pthread_mutex_unlock(&s_mu);
    return err;
}

static unsigned keyword_hits(const call_scene_t *s, const char *text)
{
    unsigned n = 0;
    for (size_t i = 0; text && i < s->n_keywords; i++) {
        n += strstr(text, s->keywords[i]) != NULL;
    }
    return n;
}

bool call_scene_match(const char *intent, const char *first_utterance, call_scene_t *out)
{
    const char *code = call_scene_intent_code(intent);
    const char *hint = NULL;
    int best = -1;
    unsigned best_score = 0;

    if (!code) {
        return false;
    }
    if (is_parcel(code)) {
        hint = parcel_hint(first_utterance);   /* 外卖 / 快递两类都候选，第一句的说法定先后 */
    }
    pthread_mutex_lock(&s_mu);
    for (size_t i = 0; i < s_n; i++) {
        const call_scene_t *s = &s_tab[i];
        if (s->status != CALL_SCENE_CONFIRMED) {
            continue;   /* 草稿不生效，采用后才参与匹配 */
        }
        if (is_parcel(code) ? !is_parcel(s->intent) : strcmp(s->intent, code)) {
            continue;
        }
        /* 先比类别是否对得上第一句（快递 / 外卖），再比关键词命中数，最后比 last_used */
        unsigned score = (hint && !strcmp(hint, s->intent) ? 1000u : 0u) + keyword_hits(s, first_utterance);
        if (best < 0 || score > best_score || (score == best_score && s->last_used > s_tab[best].last_used)) {
            best = (int)i;
            best_score = score;
        }
    }
    if (best >= 0 && out) {
        *out = s_tab[best];
    }
    pthread_mutex_unlock(&s_mu);
    return best >= 0;
}

esp_err_t call_scene_mark_used(const char *id)
{
    pthread_mutex_lock(&s_mu);
    int i = find_locked(id);
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (i >= 0) {
        s_tab[i].uses++;
        int64_t now = call_store_now(&s_io);
        if (now) {
            s_tab[i].last_used = now;
        }
        err = save_locked();
    }
    pthread_mutex_unlock(&s_mu);
    return err;
}

static int cmp_index(const void *a, const void *b)
{
    const call_scene_t *x = *(const call_scene_t *const *)a, *y = *(const call_scene_t *const *)b;
    if (x->uses != y->uses) {
        return x->uses > y->uses ? -1 : 1;
    }
    return x->last_used > y->last_used ? -1 : x->last_used < y->last_used ? 1 : strcmp(x->id, y->id);
}

size_t call_scene_index_line(char *buf, size_t cap)
{
    const call_scene_t *ord[CALL_SCENE_MAX];
    size_t n = 0, o = 0;

    if (!buf || !cap) {
        return 0;
    }
    buf[0] = 0;
    pthread_mutex_lock(&s_mu);
    for (size_t i = 0; i < s_n; i++) {
        if (s_tab[i].status == CALL_SCENE_CONFIRMED) {
            ord[n++] = &s_tab[i];
        }
    }
    qsort(ord, n, sizeof(ord[0]), cmp_index);
    for (size_t i = 0; i < n && i < CALL_SCENE_INDEX_ITEMS; i++) {
        char item[CALL_SCENE_NAME_LEN + 48], cut[CALL_SCENE_INDEX_CHARS * 4 + 1], name[CALL_SCENE_NAME_LEN];
        /* 索引在意图确认前注入：名字里认出地址就只给意图 */
        snprintf(name, sizeof(name), "%s", call_addr_has(ord[i]->name) ? "" : ord[i]->name);
        if (name[0]) {
            snprintf(item, sizeof(item), "%s（%s）", call_scene_intent_label(ord[i]->intent), name);
        } else {
            snprintf(item, sizeof(item), "%s", call_scene_intent_label(ord[i]->intent));
        }
        call_store_utf8_copy(cut, sizeof(cut), item, CALL_SCENE_INDEX_CHARS);
        o = call_store_append(buf, cap, o, i ? "；" : "已有常备指令：");
        o = call_store_append(buf, cap, o, cut);
    }
    pthread_mutex_unlock(&s_mu);
    return o;
}

static bool ends_with_punct(const char *s)
{
    static const char *const k_p[] = {"。", "！", "？", ".", "!", "?", "；"};
    size_t l = strlen(s);
    for (size_t i = 0; i < sizeof(k_p) / sizeof(k_p[0]); i++) {
        size_t k = strlen(k_p[i]);
        if (l >= k && !strcmp(s + l - k, k_p[i])) {
            return true;
        }
    }
    return false;
}

size_t call_scene_prompt_block(const call_scene_t *s, char *buf, size_t cap)
{
    return call_scene_prompt_block_ex(s, true, buf, cap);
}

size_t call_scene_prompt_block_ex(const call_scene_t *s, bool with_address, char *buf, size_t cap)
{
    size_t o = 0;
    if (!buf || !cap) {
        return 0;
    }
    buf[0] = 0;
    if (!s) {
        return 0;
    }
    char name[CALL_SCENE_NAME_LEN], ins[CALL_SCENE_INSTR_LEN * 2 + 16], ex[CALL_SCENE_EXAMPLE_LEN];
    bool legacy = !s->preference[0] && !s->address[0];
    if (legacy) {
        if (!with_address && s->has_address) {
            return 0;   /* 旧数据没拆字段：含地址的猜测阶段一律不注入 */
        }
        snprintf(ins, sizeof(ins), "%s", s->instruction);
    } else if (with_address && s->has_address && s->address[0]) {
        snprintf(ins, sizeof(ins), "%s%s地址：%s", s->preference, s->preference[0] ? "；" : "", s->address);
    } else if (s->preference[0]) {
        snprintf(ins, sizeof(ins), "%s", s->preference);
    } else {
        return 0;   /* 只有地址、意图还没确认 */
    }
    /* 名字 / 示例句在猜测阶段认出地址就不带（只判断，不剥） */
    bool guess = !with_address;
    snprintf(name, sizeof(name), "%s", guess && call_addr_has(s->name) ? "" : s->name);
    snprintf(ex, sizeof(ex), "%s", guess && s->has_address && call_addr_has(s->say_example) ? "" : s->say_example);
    const char *label = call_scene_intent_label(s->intent);
    o = call_store_append(buf, cap, o, "【常备指令·");
    o = call_store_append(buf, cap, o, name[0] ? name : label);
    o = call_store_append(buf, cap, o, "】");
    o = call_store_append(buf, cap, o, ins);
    if (!ends_with_punct(ins)) {
        o = call_store_append(buf, cap, o, "。");
    }
    if (ex[0]) {
        o = call_store_append(buf, cap, o, "可以这样说：「");
        o = call_store_append(buf, cap, o, ex);
        o = call_store_append(buf, cap, o, "」。");
    }
    o = call_store_append(buf, cap, o, "对方是");
    o = call_store_append(buf, cap, o, label);
    o = call_store_append(buf, cap, o, "时直接按此答复并道别，");
    o = call_store_append(buf, cap, o,
                          is_parcel(s->intent) ? "不要再问放哪。" : "不要再重复追问这件事。");
    return o;
}

esp_err_t call_scene_add_draft(const cJSON *draft, cJSON **out)
{
    const char *e = NULL;
    call_scene_t s;
    esp_err_t err = ESP_OK;
    bool dup = false;

    *out = NULL;
    pthread_mutex_lock(&s_mu);
    if (!scene_from_json(draft, &s, true, &e)) {
        *out = err_obj(e);
        pthread_mutex_unlock(&s_mu);
        return ESP_ERR_INVALID_ARG;
    }
    if (!ensure_tab_locked()) {
        pthread_mutex_unlock(&s_mu);
        *out = err_obj("no_mem");
        return ESP_ERR_NO_MEM;
    }
    int64_t now = call_store_now(&s_io);
    (void)expire_locked(now);
    s.status = CALL_SCENE_DRAFT;
    s.uses = 0;
    s.last_used = 0;
    if (!s.src_by[0]) {
        snprintf(s.src_by, sizeof(s.src_by), "extract");
    }
    if (!s.learned_at || now) {
        s.learned_at = now;
    }
    for (size_t i = 0; i < s_n; i++) {
        const call_scene_t *x = &s_tab[i];
        if (!strcmp(x->intent, s.intent) && (!strcmp(x->name, s.name) || !strcmp(x->instruction, s.instruction))) {
            s = *x;
            dup = true;
            break;
        }
    }
    if (!dup) {
        if (drafts_locked() >= CALL_SCENE_DRAFT_MAX || s_n >= CALL_SCENE_MAX) {
            int od = oldest_draft_locked();
            if (od >= 0) {
                remove_at_locked((size_t)od);
            }
        }
        if (s_n >= CALL_SCENE_MAX) {
            e = "full";
            err = ESP_ERR_NO_MEM;
        } else {
            if (!s.id[0] || find_locked(s.id) >= 0) {
                gen_id_locked(s.id, sizeof(s.id));
            }
            s_tab[s_n++] = s;
            if (save_locked() != ESP_OK) {
                e = "save_failed";
                err = ESP_FAIL;
            }
        }
    }
    *out = err == ESP_OK ? scene_obj(&s, dup) : err_obj(e);
    pthread_mutex_unlock(&s_mu);
    return err;
}
