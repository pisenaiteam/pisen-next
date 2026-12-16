/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 通话结束后：一次请求抽出要点、待办、推销报告、常备指令草稿、人设线索；再按规则决定哪些待办留下。
 * 由旧固件 call_agent/src/ca_dialog.c 的抽取部分拆出，2026-12 改过：加了要点和待办两节。原来的待办是写死的一行「回电」，
 * 推销和诈骗也写。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "ca_dialog.h"

#define CA_EXTRACT_IN_MAX     4096   /* 转写最多送这么多字节，超过取首尾 */
#define CA_EXTRACT_MAX_TOKENS 900
#define CA_LINES_N            3
#define CA_LINE_MAX           121    /* 40 字；协议 call_summary 每行上限 240 字节 */
#define CA_TODOS_N            3

typedef enum {
    CA_TODO_URGENT = 0,   /* urgent_callback 急着要回电 */
    CA_TODO_DECIDE,       /* decide 等机主拿主意 */
    CA_TODO_CALLBACK,     /* callback 一般回电 */
    CA_TODO_DO,           /* do 机主要去办 */
    CA_TODO_INFORM,       /* inform 知道就行 */
    CA_TODO_KINDS,
} ca_todo_kind_t;

typedef struct {
    ca_todo_kind_t kind;
    char title[64];
    char detail[121];
    char who[48];
    char number[33];
    int64_t due;          /* epoch 秒，0 = 没说 */
    bool auto_add;        /* 不用本人点头就进待办：紧急回电、没接到的来电 */
} ca_todo_t;

typedef struct {
    bool present;
    char product[96], price[96], terms[96], pros[160], cons[160];
    int fit;              /* 0–5 */
    char verdict[16];     /* 推荐 / 可考虑 / 不需要 */
    char one_line[128];
} ca_report_t;

typedef struct {
    bool present;
    char name[48];
    ca_intent_t intent;
    char keywords[4][24];
    int n_keywords;
    char instruction[200];
    char say_example[128];
    char preference[200];   /* 可以对任何同类来电说的部分 */
    char address[200];      /* 地址、地标、楼层、门牌 */
    bool has_address;
} ca_scene_draft_t;

typedef struct {
    bool present;
    char call_them[32];
    char phrases[4][32];
    int n_phrases;
    char tone[64];
} ca_persona_hints_t;

typedef struct {
    char lines[CA_LINES_N][CA_LINE_MAX];
    int n_lines;
    ca_todo_t todos[CA_TODOS_N];
    int n_todos;
    ca_report_t report;
    ca_scene_draft_t scene;
    ca_persona_hints_t persona;
} ca_extract_t;

/* 系统提示（调用者 free）。scenes = 已有常备指令的名字，顿号隔开；空的传 NULL */
char *ca_extract_prompt(const char *intent, const char *scenes, const char *persona_name, const char *interests, const char *now_text);
/* 用户消息：转写，太长取开头三分之一和结尾三分之二（结尾常有机主的指令和道别） */
char *ca_extract_input(const char *transcript);
/* 缺节、null、字段类型不对都容错；整个不是 JSON 返回 false。heard = 转写全文，用来去掉模型编出来的号码 */
bool ca_extract_parse(const char *json, const char *heard, int tz_min, ca_extract_t *x);
cJSON *ca_report_json(const ca_report_t *r);

const char *ca_todo_kind_name(ca_todo_kind_t k);

typedef struct {
    ca_intent_t intent;
    bool risk;              /* 按诈骗嫌疑收的尾 */
    bool kin_money;         /* 自称家人要钱 */
    bool trusted;           /* 名单里的号码 */
    bool owner_answered;    /* 机主自己接过这通 */
    bool transfer_failed;   /* 说了去请他接，没接上 */
    bool missed;            /* 没人接、没转成、拒接了 */
    bool spoke;             /* 对方说过话 */
    const char *who;        /* 称呼，没有就用号码或「来电」 */
    const char *number;
    int64_t now;
} ca_todo_in_t;
/* 规则：推销、诈骗、机主已接 → 没有；没接上 → 一条紧急回电；模型没调成（x = NULL）→ 一条回电；到期只收未来 7 天 */
int ca_todo_rules(const ca_todo_in_t *in, const ca_extract_t *x, ca_todo_t out[CA_TODOS_N]);

typedef struct {
    const char *who;
    const char *topic;      /* 事由；没有就给对方最后一句 */
    const char *answer;     /* 我方最后给的答复 */
    const char *risk_why;
    const char *outcome;    /* 未接通 / 已拒接 / …，没有就 NULL */
} ca_sum_in_t;
/* 模型还没回、或者没调成时的要点 */
int ca_summary_lines(const ca_sum_in_t *in, char out[CA_LINES_N][CA_LINE_MAX]);
