/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 机主打字：候选句、改写成口语、改写校验；对方转写的去回声和去叠词。
 * 由旧固件 call_agent/src/ca_dialog.c 拆出，2026-12 改过：改写校验重写。原来按「字差不多、数字没变、否定词没少」放行，
 * 「不要送到公司，送到家里」被改成「不要送到家里，送到公司」也算过；现在只许加寒暄语气词，字和次序必须和原文一样。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "ca_dialog.h"

#define CA_TYPED_CHARS   200    /* 机主一次最多打这么多字 */
#define CA_SAY_MAX       1024   /* 一句要念的话的缓冲：200 个字 + 语气词放得下 */
#define CA_SUGGEST_N     3
#define CA_SUGGEST_MAX   96     /* 一条候选 ≤ 24 字，也是协议 call_options 的字段长 */
#define CA_SUGGEST_CHARS 24

/* 系统提示（调用者 free）；用户消息是机主打的字，包一层「只改写这一句」，不然短句会被模型当成在跟它说话 */
char *ca_rewrite_prompt(const ca_dialog_t *d, const ca_known_t *k);
char *ca_rewrite_user_msg(const char *typed);
/* 解析 {"say":"…"}；解析不出、空白、放不下都返回 false，调用者念原文 */
bool ca_rewrite_parse(const char *json, char *say, size_t cap);
/* 改写只加了寒暄和语气词、没动机主的字和次序才返回 true；拿不准一律 false，调用者念原文 */
bool ca_rewrite_ok(const char *typed, const char *said);

char *ca_suggest_prompt(const ca_dialog_t *d, const ca_known_t *k);
/* {"suggest":[…],"hold":"…"} → 候选条数（0–3，去空去重）；hold 没给时填默认 */
int ca_suggest_parse(const char *json, char options[CA_SUGGEST_N][CA_SUGGEST_MAX], char *hold, size_t hold_cap);
const char *ca_default_hold(void);

/* 对方这句是不是我方念出去的话被对方手机收回来的回声（对方开免提、旁边外放时转写里会混进我方原话）。
 * tail = 正在念或者刚念完：像个六成就算。过了一会儿才来的多半是在复述着确认，几乎一字不差才算 */
bool ca_is_echo(const char *heard, const char *said, bool tail);
/* 去叠词：紧挨着重复的一段（≥ 3 字、不全是数字）只留一遍，句尾的半截重复删掉。返回写入长度 */
size_t ca_collapse_repeats(const char *in, char *out, size_t cap);
