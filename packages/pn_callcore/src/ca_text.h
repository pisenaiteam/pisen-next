/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 文字小工具（纯逻辑）：UTF-8 截断、分句、关键词。输入可以是坏的 UTF-8，任何函数都不越界、不切半个字。
 * 由旧固件 call_agent/src/ca_dialog.c、call_store/src/call_store_util.c 拆出，2026-12 改过。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 解一个码点，返回占的字节数；坏字节、截断的序列按 1 字节、码点 0 处理 */
int ca_u8(const char *p, uint32_t *cp);
/* 码点数；不是合法 UTF-8 返回 -1 */
int ca_u8_count(const char *s);

/* 最多 max_chars 个字、不超过 cap-1 字节，按字边界截断；坏字节跳过不抄。返回写入字节数 */
size_t ca_copy_n(char *dst, size_t cap, const char *src, size_t max_chars);
size_t ca_copy(char *dst, size_t cap, const char *src);
/* 堆上的一份，同样只留合法的字；s = NULL 当空串。调用者 free */
char *ca_dup(const char *s, size_t max_chars);
/* 往 o[*len..] 追加；放不下就按字边界截断并返回 false */
bool ca_cat(char *o, size_t cap, size_t *len, const char *s);

static inline bool ca_nz(const char *s) { return s && s[0]; }

/* 从 p 起的一个分句（。！？；换行，中英文都认）：返回正文长度，*tl = 结尾标点字节数（0 = 到串尾），*q = 是问号 */
size_t ca_seg(const char *p, size_t *tl, bool *q);
/* 从 p 起、到 e 为止的一个小句（再按逗号、顿号拆），返回正文长度，*tl = 分隔符字节数 */
size_t ca_clause(const char *p, const char *e, size_t *tl);
bool ca_ends_with(const char *s, size_t n, const char *suf);
/* 标点，中英文都有，NULL 结尾；以标点收尾 */
extern const char *const ca_marks[];
bool ca_ends_mark(const char *s, size_t n);
/* 去掉结尾空白后以 吗 / 呢 / 么 收尾 */
bool ca_ends_particle(const char *s, size_t n);
/* 只有标点和空白（空串也算） */
bool ca_blank(const char *s);

/* p 这个位置上是不是某个关键词：返回最长那个的字节数，不是返回 0 */
size_t ca_at(const char *p, const char *e, const char *const *kw);
/* [a, e) 里最早出现的关键词位置，*len（可 NULL）给它的长度；没有返回 NULL */
const char *ca_find(const char *a, const char *e, const char *const *kw, size_t *len);
static inline bool ca_has(const char *a, const char *e, const char *const *kw) { return ca_find(a, e, kw, NULL) != NULL; }
int ca_count_sub(const char *text, const char *sub);
/* [a, e) 里找一段字节（needle 不必以 0 结尾） */
const char *ca_mem(const char *a, const char *e, const char *needle, size_t n);

/* 汉字、字母数字（含全角） */
bool ca_cp_word(uint32_t cp);

/* JSON 用：id 只许 1..cap-1 个 [A-Za-z0-9_-] */
bool ca_id_ok(const char *id, size_t cap);

/* 出错原因：函数返回 false 时写这里，"bad_field:<名>" 这种 */
typedef struct {
    char code[48];
} ca_err_t;
bool ca_fail(ca_err_t *e, const char *kind, const char *field);   /* 恒返回 false */

/* 会自己变长的字符串，拼提示词和 JSON 用；零初始化即可用。内存不够时置 oom，后面的追加都忽略 */
typedef struct {
    char *p;
    size_t n, cap;
    bool oom;
} ca_sb_t;
void ca_sb_addn(ca_sb_t *b, const char *s, size_t n);
void ca_sb_add(ca_sb_t *b, const char *s);   /* NULL 当空串 */
void ca_sb_fmt(ca_sb_t *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/* 拿走内容（调用者 free）并清空；中途内存不够返回 NULL */
char *ca_sb_take(ca_sb_t *b);

/* 模板里的 {键} 换成值；值里再出现的花括号不会被当成键（对方说的话里带「{scenes}」也没用）。以 key = NULL 收尾 */
typedef struct {
    const char *key, *val;
} ca_kv_t;
char *ca_tpl_fill(const char *tpl, const ca_kv_t *kv);

/* 表加长：放第 n 个（从 0 数）之前调用，返回新地址，内存不够返回 NULL、原表不动。容量总是 8 的倍数 */
void *ca_room(void *v, int n, size_t each);
