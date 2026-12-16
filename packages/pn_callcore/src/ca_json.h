/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 模型回复的 JSON 容错，和取字段的小函数。
 * 由旧固件 call_agent/src/ca_dialog.c 拆出，2026-12 改过：对象没闭合一律算失败（原来只找有没有右括号，
 * 「{"say":"放门口","meta":{"x":1}」这种截断会漏过去）。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "cJSON.h"
#include "ca_text.h"

/* 第一个完整的 JSON 对象（模型偶尔前后带字）：先严格解析，不行再把字符串外的全角标点换成半角重试。调用者 cJSON_Delete */
cJSON *ca_json_first(const char *text);
/* 对象本身是闭合的、只是别处写错了：只抽最外层 "say" 的字符串值。没闭合、空白、放不下都返回 false */
bool ca_json_say(const char *text, char *out, size_t cap);

/* 取字段：字符串照抄（按字截断），数字转成文字，别的类型写空串 */
void ca_json_str(const cJSON *o, const char *key, char *dst, size_t cap);
/* 指到字符串字段的值；不是字符串或空串返回 NULL */
const char *ca_json_ptr(const cJSON *o, const char *key);
bool ca_json_bool(const cJSON *o, const char *key, bool dflt);
/* 超出 ±2^53 的当没给：存盘的内容可能坏了，直接转成整数是未定义行为 */
double ca_json_num(const cJSON *o, const char *key, double dflt);
/* 整数且在 [lo, hi] 里 */
bool ca_json_int_in(const cJSON *v, int lo, int hi);
/* 字符串数组 → 定长二维数组，空白项跳过，返回条数 */
int ca_json_strs(const cJSON *o, const char *key, char *dst, size_t each, int max);

/* 下面三个校验用户写的、存盘的字段：缺省和 null 算没给（不动 dst、返回 true），类型不对报 bad_field:<name>，
 * 超长报 too_long:<name>；lenient（读存盘、读模型给的）时超长改为按字截断 */
bool ca_json_text(const cJSON *o, const char *key, const char *name, char *dst, size_t cap, int max_chars, bool lenient, ca_err_t *err);
/* 空串或 set 里的一个 */
bool ca_json_tag(const cJSON *o, const char *key, const char *name, char *dst, size_t cap, const char *const *set, ca_err_t *err);
/* 字符串数组，空串和重复的跳过；*n 收条数 */
bool ca_json_list(const cJSON *o, const char *key, const char *name, char *dst, size_t each, int max, int max_chars, bool lenient, int *n,
                  ca_err_t *err);
cJSON *ca_json_arr(const char *v, size_t each, int n);
