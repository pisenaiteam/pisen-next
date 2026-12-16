/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ca_text.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int ca_u8(const char *p, uint32_t *cp)
{
    unsigned char c = (unsigned char)*p;
    if (c < 0x80) {
        *cp = c;
        return c ? 1 : 0;
    }
    int n = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    *cp = 0;
    if (!n) {
        return 1;
    }
    uint32_t v = c & (0x7Fu >> n);
    for (int i = 1; i < n; i++) {
        if (((unsigned char)p[i] & 0xC0) != 0x80) {
            return 1;
        }
        v = (v << 6) | ((unsigned char)p[i] & 0x3F);
    }
    static const uint32_t lo[] = {0, 0, 0x80, 0x800, 0x10000};
    if (v < lo[n] || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) {
        return 1;   /* 超长编码、代理区：也当坏字节 */
    }
    *cp = v;
    return n;
}

int ca_u8_count(const char *s)
{
    int n = 0;
    while (s && *s) {
        uint32_t cp;
        s += ca_u8(s, &cp);
        if (!cp) {
            return -1;
        }
        n++;
    }
    return n;
}

size_t ca_copy_n(char *dst, size_t cap, const char *src, size_t max_chars)
{
    size_t o = 0, n = 0;
    if (!cap) {
        return 0;
    }
    while (src && *src && n < max_chars) {
        uint32_t cp;
        int k = ca_u8(src, &cp);
        if (!cp) {
            src += k;
            continue;
        }
        if (o + (size_t)k + 1 > cap) {
            break;
        }
        memcpy(dst + o, src, (size_t)k);
        o += (size_t)k;
        src += k;
        n++;
    }
    dst[o] = '\0';
    return o;
}

size_t ca_copy(char *dst, size_t cap, const char *src) { return ca_copy_n(dst, cap, src, (size_t)-1); }

char *ca_dup(const char *s, size_t max_chars)
{
    size_t cap = s ? strlen(s) + 1 : 1;
    char *d = malloc(cap);
    if (d) {
        ca_copy_n(d, cap, s, max_chars);
    }
    return d;
}

bool ca_cat(char *o, size_t cap, size_t *len, const char *s)
{
    if (*len >= cap) {
        return false;
    }
    size_t n = strlen(s);
    size_t w = ca_copy(o + *len, cap - *len, s);
    bool all = *len + n < cap;
    *len += w;
    return all;
}

static const char *const k_terms[] = {"。", "！", "？", "；", "!", "?", ";", "\n", NULL};
static const char *const k_commas[] = {"，", "、", ",", "：", "…", NULL};

/* s 开头是不是 set 里的一个；返回下标，没有 -1 */
static int starts_one(const char *s, const char *const *set)
{
    for (int k = 0; set[k]; k++) {
        if (!strncmp(s, set[k], strlen(set[k]))) {
            return k;
        }
    }
    return -1;
}

size_t ca_seg(const char *p, size_t *tl, bool *q)
{
    for (size_t i = 0; p[i]; i++) {
        int k = starts_one(p + i, k_terms);
        if (k >= 0) {
            *tl = strlen(k_terms[k]);
            *q = k == 2 || k == 5;
            return i;
        }
    }
    *tl = 0;
    *q = false;
    return strlen(p);
}

size_t ca_clause(const char *p, const char *e, size_t *tl)
{
    for (const char *c = p; c < e; c++) {
        int k = starts_one(c, k_commas);
        if (k >= 0 && c + strlen(k_commas[k]) <= e) {
            *tl = strlen(k_commas[k]);
            return (size_t)(c - p);
        }
    }
    *tl = 0;
    return (size_t)(e - p);
}

bool ca_ends_with(const char *s, size_t n, const char *suf)
{
    size_t m = strlen(suf);
    return n >= m && !memcmp(s + n - m, suf, m);
}

const char *const ca_marks[] = {"，", "、", "；", "。", "？", "！", ",", ";", ".", "?", "!", "~", NULL};

bool ca_ends_mark(const char *s, size_t n)
{
    for (int i = 0; ca_marks[i]; i++) {
        if (ca_ends_with(s, n, ca_marks[i])) {
            return true;
        }
    }
    return false;
}

bool ca_ends_particle(const char *s, size_t n)
{
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) {
        n--;
    }
    return ca_ends_with(s, n, "吗") || ca_ends_with(s, n, "呢") || ca_ends_with(s, n, "么");
}

bool ca_blank(const char *s)
{
    static const char *const skip[] = {"，", "。", "！", "？", "；", "、", "：", "…", "～", ",", ".", "!", "?",
                                       ";", ":", "~", " ", "\t", "\r", "\n", "　", NULL};
    while (s && *s) {
        int k = starts_one(s, skip);
        if (k < 0) {
            return false;
        }
        s += strlen(skip[k]);
    }
    return true;
}

size_t ca_at(const char *p, const char *e, const char *const *kw)
{
    /* 取最长的：「银行卡号」不要只认成「卡号」 */
    size_t best = 0;
    for (int i = 0; p < e && kw[i]; i++) {
        size_t l = kw[i][0] == *p ? strlen(kw[i]) : 0;
        if (l > best && l <= (size_t)(e - p) && !memcmp(p, kw[i], l)) {
            best = l;
        }
    }
    return best;
}

const char *ca_find(const char *a, const char *e, const char *const *kw, size_t *len)
{
    for (const char *p = a; p < e; p++) {
        size_t l = ((unsigned char)*p & 0xC0) == 0x80 ? 0 : ca_at(p, e, kw);   /* 字的中间不会是开头 */
        if (l) {
            if (len) {
                *len = l;
            }
            return p;
        }
    }
    return NULL;
}

int ca_count_sub(const char *text, const char *sub)
{
    int n = 0;
    size_t l = strlen(sub);
    for (const char *p = text; l && (p = strstr(p, sub)) != NULL; p += l) {
        n++;
    }
    return n;
}

const char *ca_mem(const char *a, const char *e, const char *needle, size_t n)
{
    for (; n && n <= (size_t)(e - a); a++) {
        if (!memcmp(a, needle, n)) {
            return a;
        }
    }
    return NULL;
}

bool ca_cp_word(uint32_t cp)
{
    return (cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') ||
           (cp >= 0xFF10 && cp <= 0xFF19) || (cp >= 0xFF21 && cp <= 0xFF3A) || (cp >= 0xFF41 && cp <= 0xFF5A) ||
           (cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x20000 && cp <= 0x2FA1F);
}

bool ca_id_ok(const char *id, size_t cap)
{
    size_t n = 0;
    if (!ca_nz(id)) {
        return false;
    }
    for (; id[n]; n++) {
        char c = id[n];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return n < cap;
}

bool ca_fail(ca_err_t *e, const char *kind, const char *field)
{
    if (e) {
        snprintf(e->code, sizeof(e->code), "%s%s%s", kind, field ? ":" : "", field ? field : "");
    }
    return false;
}

void ca_sb_addn(ca_sb_t *b, const char *s, size_t n)
{
    if (b->oom) {
        return;
    }
    if (b->n + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 256;
        while (cap < b->n + n + 1) {
            cap *= 2;
        }
        char *p = realloc(b->p, cap);
        if (!p) {
            b->oom = true;
            return;
        }
        b->p = p;
        b->cap = cap;
    }
    if (n) {
        memcpy(b->p + b->n, s, n);
    }
    b->n += n;
    b->p[b->n] = '\0';
}

void ca_sb_add(ca_sb_t *b, const char *s) { ca_sb_addn(b, s, s ? strlen(s) : 0); }

void ca_sb_fmt(ca_sb_t *b, const char *fmt, ...)
{
    va_list ap, again;
    va_start(ap, fmt);
    va_copy(again, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    char *t = n < 0 ? NULL : malloc((size_t)n + 1);
    if (t) {
        vsnprintf(t, (size_t)n + 1, fmt, again);
        ca_sb_addn(b, t, (size_t)n);
    } else {
        b->oom = true;
    }
    va_end(again);
    free(t);
}

char *ca_sb_take(ca_sb_t *b)
{
    ca_sb_addn(b, "", 0);   /* 什么都没加过时也给出一个空串 */
    char *p = b->p;
    if (b->oom) {
        free(p);
        p = NULL;
    }
    *b = (ca_sb_t){0};
    return p;
}

char *ca_tpl_fill(const char *tpl, const ca_kv_t *kv)
{
    ca_sb_t b = {0};
    const char *from = tpl, *p = tpl;
    for (; *p; p++) {
        const ca_kv_t *hit = NULL;
        size_t l = 0;
        for (const ca_kv_t *i = kv; *p == '{' && i->key && !hit; i++) {
            l = strlen(i->key);
            hit = !strncmp(p + 1, i->key, l) && p[1 + l] == '}' ? i : NULL;
        }
        if (hit) {
            ca_sb_addn(&b, from, (size_t)(p - from));
            ca_sb_add(&b, hit->val);
            p += l + 1;
            from = p + 1;
        }
    }
    ca_sb_addn(&b, from, (size_t)(p - from));
    return ca_sb_take(&b);
}

void *ca_room(void *v, int n, size_t each) { return n % 8 ? v : realloc(v, (size_t)(n + 8) * each); }
