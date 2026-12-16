/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 模型一轮回复 {"say","action","intent","confidence","caller_mood","next","notes":{…},"risk"} 的解析，
 * 和它记进对话历史的样子。由旧固件 call_agent/src/call_agent.c 的 parse_reply 等拆出，2026-12 改过：
 * 历史里改记真正念出去的话（原来记模型原话，被改过的句子下一轮会对不上）。
 */
#pragma once
#include <stdbool.h>

#include "ca_dialog.h"

typedef struct {
    char say[1024];
    ca_act_t act;
    char intent[32];
    float confidence;       /* 没给 = -1 */
    char mood[24];
    char next[64];
    bool risk;
    char caller[64], purpose[192], urgency[24], category[32];
    char sales[CA_SALES_N][96];
} ca_model_t;

typedef enum {
    CA_REPLY_OK = 0,
    CA_REPLY_BLANK,         /* 只有空白：DeepSeek 的 JSON 模式偶尔这样，按没听清处理 */
    CA_REPLY_BAD,           /* 解析不出来。绝不把原文念出去，里面可能是整段 JSON 或解释 */
} ca_reply_st_t;
ca_reply_st_t ca_reply_parse(const char *text, ca_model_t *m);
/* m 里的内容要一直留着 */
ca_reply_t ca_reply_view(const ca_model_t *m);

/* 历史里助手这一侧必须也是 JSON：写成纯文字，下一轮 JSON 模式就回空白。raw = 模型原文（可 NULL），say 和 action 换成实际的。
 * 调用者 free */
char *ca_reply_history(const char *raw, const char *said, ca_act_t act);
char *ca_owner_history(const char *said);
