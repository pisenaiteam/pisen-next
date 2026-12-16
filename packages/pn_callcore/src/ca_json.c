/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ca_json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ca_text.h"

/* a 指向 {：返回和它配对的 } 的位置，没闭合返回 NULL */
static const char *obj_end(const char *a)
{
    int depth = 0;
    bool ins = false;
    for (const char *q = a; *q; q++) {
        if (ins) {
            if (*q == '\\' && q[1]) {
                q++;
            } else if (*q == '"') {
                ins = false;
            }
        } else if (*q == '"') {
            ins = true;
        } else if (*q == '{') {
            depth++;
        } else if (*q == '}' && --depth == 0) {
            return q;
        }
    }
    return NULL;
}

static cJSON *first_strict(const char *text)
{
    const char *a = text ? strchr(text, '{') : NULL;
    const char *e = a ? obj_end(a) : NULL;
    return e ? cJSON_ParseWithLength(a, (size_t)(e - a + 1)) : NULL;
}

/* 模型偶尔给的非法 JSON（2026-10-30 仿真实测：字段之间用了全角逗号）：从第一个左括号起，字符串外的全角 ，：＂“”｛｝
 * 换成 ASCII，多出来的字节补空格；用 “ 开头的字符串遇到 ” 也算结束。返回新串，调用者 free */
static char *normalize(const char *text)
{
    const char *a = strchr(text, '{'), *b = strstr(text, "｛");
    const char *s = a && b ? (a < b ? a : b) : a ? a : b;
    size_t n = s ? strlen(s) : 0;
    char *o = s ? malloc(n + 1) : NULL;
    if (!o) {
        return NULL;
    }
    static const char *const fw[] = {"，", "：", "＂", "“", "”", "｛", "｝", NULL};
    static const char as[] = {',', ':', '"', '"', '"', '{', '}'};
    bool ins = false, curly = false;
    size_t k = 0;
    for (size_t i = 0; i < n;) {
        const char *p = s + i;
        if (ins) {
            if (*p == '\\' && p[1]) {
                o[k++] = s[i++];
            } else if (*p == '"') {
                ins = false;
            } else if (curly && !strncmp(p, "”", 3)) {
                memcpy(o + k, "\"  ", 3);
                k += 3;
                i += 3;
                ins = false;
                continue;
            }
            o[k++] = s[i++];
            continue;
        }
        int hit = -1;
        for (int f = 0; fw[f] && hit < 0; f++) {
            hit = !strncmp(p, fw[f], 3) ? f : -1;
        }
        if (hit >= 0) {
            o[k++] = ' ';   /* 补位空格放在引号前面：要留在字符串外 */
            o[k++] = ' ';
            o[k++] = as[hit];
            i += 3;
            if (as[hit] == '"') {
                ins = true;
                curly = hit >= 3;
            }
            continue;
        }
        if (*p == '"') {
            ins = true;
            curly = false;
        }
        o[k++] = s[i++];
    }
    o[k] = '\0';
    return o;
}

cJSON *ca_json_first(const char *text)
{
    cJSON *r = first_strict(text);
    if (r || !text) {
        return r;
    }
    char *nt = normalize(text);
    r = nt ? first_strict(nt) : NULL;
    free(nt);
    return r;
}

/* p 指向引号后的第一个字符：解转义抄到 out（NULL = 只跳过），返回收尾引号后面的位置；没收尾、放不下返回 NULL */
static const char *read_str(const char *p, char *out, size_t cap)
{
    size_t k = 0;
    while (*p && *p != '"') {
        char u[4];
        size_t n = 1;
        if (*p == '\\') {
            p++;
            if (*p == 'u') {
                unsigned v = 0, lo = 0;
                if (sscanf(p + 1, "%4x", &v) != 1 || strspn(p + 1, "0123456789abcdefABCDEF") < 4) {
                    return NULL;
                }
                p += 5;
                if (v >= 0xD800 && v < 0xDC00) {
                    if (strncmp(p, "\\u", 2) || strspn(p + 2, "0123456789abcdefABCDEF") < 4 ||
                        sscanf(p + 2, "%4x", &lo) != 1 || lo < 0xDC00 || lo > 0xDFFF) {
                        return NULL;
                    }
                    p += 6;
                    v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00);
                } else if (v >= 0xDC00 && v <= 0xDFFF) {
                    return NULL;
                }
                n = v < 0x80 ? 1 : v < 0x800 ? 2 : v < 0x10000 ? 3 : 4;
                if (n == 1) {
                    u[0] = v < 0x20 ? ' ' : (char)v;
                } else {
                    static const unsigned char lead[] = {0, 0, 0xC0, 0xE0, 0xF0};
                    for (size_t i = n - 1; i > 0; i--, v >>= 6) {
                        u[i] = (char)(0x80 | (v & 0x3F));
                    }
                    u[0] = (char)(lead[n] | v);
                }
            } else if (*p) {
                u[0] = strchr("nrtbf", *p) ? ' ' : *p;
                p++;
            } else {
                return NULL;
            }
        } else {
            u[0] = *p++;
        }
        if (out) {
            if (k + n >= cap) {
                return NULL;
            }
            memcpy(out + k, u, n);
            k += n;
        }
    }
    if (*p != '"') {
        return NULL;
    }
    if (out) {
        out[k] = '\0';
    }
    return p + 1;
}

bool ca_json_say(const char *text, char *out, size_t cap)
{
    bool ok = false;
    if (!cap) {
        return false;
    }
    out[0] = '\0';
    char *nt = text ? normalize(text) : NULL;
    const char *e = nt ? obj_end(nt) : NULL;
    int depth = 0;
    for (const char *p = nt; e && p < e;) {
        if (*p == '"') {
            char key[8];
            const char *q = read_str(p + 1, key, sizeof(key));
            const char *after = q ? q : read_str(p + 1, NULL, 0);
            if (!after) {
                break;
            }
            if (q && depth == 1 && !strcmp(key, "say")) {
                q += strspn(q, " \t\r\n");
                if (*q == ':') {
                    q++;
                    q += strspn(q, " \t\r\n");
                    ok = *q == '"' && read_str(q + 1, out, cap) && !ca_blank(out);
                    break;
                }
            }
            p = after;
            continue;
        }
        depth += *p == '{' ? 1 : *p == '}' ? -1 : 0;
        p++;
    }
    free(nt);
    if (!ok) {
        out[0] = '\0';
    }
    return ok;
}

void ca_json_str(const cJSON *o, const char *key, char *dst, size_t cap)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (cJSON_IsString(v)) {
        ca_copy(dst, cap, v->valuestring);
    } else if (cJSON_IsNumber(v)) {
        snprintf(dst, cap, "%g", v->valuedouble);
    } else {
        dst[0] = '\0';
    }
}

const char *ca_json_ptr(const cJSON *o, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) && ca_nz(v->valuestring) ? v->valuestring : NULL;
}

bool ca_json_bool(const cJSON *o, const char *key, bool dflt)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsBool(v) ? cJSON_IsTrue(v) : dflt;
}

double ca_json_num(const cJSON *o, const char *key, double dflt)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsNumber(v) && fabs(v->valuedouble) <= 9007199254740992.0 ? v->valuedouble : dflt;
}

bool ca_json_int_in(const cJSON *v, int lo, int hi)
{
    return cJSON_IsNumber(v) && v->valuedouble >= lo && v->valuedouble <= hi && v->valuedouble == (int)v->valuedouble;
}

int ca_json_strs(const cJSON *o, const char *key, char *dst, size_t each, int max)
{
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(o, key), *it;
    int n = 0;
    if (!cJSON_IsArray(arr)) {
        return 0;
    }
    cJSON_ArrayForEach(it, arr)
    {
        if (n < max && cJSON_IsString(it)) {
            char *to = dst + (size_t)n * each;
            ca_copy(to, each, it->valuestring);
            n += !ca_blank(to);
        }
    }
    return n;
}

bool ca_json_text(const cJSON *o, const char *key, const char *name, char *dst, size_t cap, int max_chars, bool lenient, ca_err_t *err)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!v || cJSON_IsNull(v)) {
        return true;
    }
    int n = cJSON_IsString(v) ? ca_u8_count(v->valuestring) : -1;
    if (!cJSON_IsString(v) || (n < 0 && !lenient)) {
        return ca_fail(err, "bad_field", name);
    }
    if (!lenient && (n > max_chars || strlen(v->valuestring) >= cap)) {
        return ca_fail(err, "too_long", name);
    }
    ca_copy_n(dst, cap, v->valuestring, (size_t)max_chars);
    return true;
}

bool ca_json_tag(const cJSON *o, const char *key, const char *name, char *dst, size_t cap, const char *const *set, ca_err_t *err)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!v || cJSON_IsNull(v)) {
        return true;
    }
    bool ok = cJSON_IsString(v) && !v->valuestring[0];
    for (int i = 0; cJSON_IsString(v) && set[i] && !ok; i++) {
        ok = !strcmp(v->valuestring, set[i]);
    }
    if (!ok) {
        return ca_fail(err, "bad_field", name);
    }
    ca_copy(dst, cap, v->valuestring);
    return true;
}

bool ca_json_list(const cJSON *o, const char *key, const char *name, char *dst, size_t each, int max, int max_chars, bool lenient, int *n,
                  ca_err_t *err)
{
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(o, key), *it;
    *n = 0;
    if (!arr || cJSON_IsNull(arr)) {
        return true;
    }
    if (!cJSON_IsArray(arr)) {
        return ca_fail(err, "bad_field", name);
    }
    cJSON_ArrayForEach(it, arr)
    {
        char *to = dst + (size_t)*n * each;
        int len = cJSON_IsString(it) ? ca_u8_count(it->valuestring) : -1;
        if (!cJSON_IsString(it) || (len < 0 && !lenient)) {
            return ca_fail(err, "bad_field", name);
        }
        if (ca_blank(it->valuestring)) {
            continue;
        }
        if (*n >= max || (!lenient && (len > max_chars || strlen(it->valuestring) >= each))) {
            if (lenient) {
                break;
            }
            return ca_fail(err, "too_long", name);
        }
        ca_copy_n(to, each, it->valuestring, (size_t)max_chars);
        bool skip = ca_blank(to);   /* 坏字节去掉以后可能什么都不剩 */
        for (int i = 0; i < *n && !skip; i++) {
            skip = !strcmp(dst + (size_t)i * each, to);
        }
        *n += !skip;
    }
    return true;
}

cJSON *ca_json_arr(const char *v, size_t each, int n)
{
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; a && i < n; i++) {
        cJSON_AddItemToArray(a, cJSON_CreateString(v + (size_t)i * each));
    }
    return a;
}
