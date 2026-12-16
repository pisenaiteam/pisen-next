/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 谁打来的 → 先响本人多久、AI 用什么口气、能说多少。只查本地的名单，不问模型。
 * 档位只看号码（和手机电话本给的名字），对方在电话里自称是谁不算数；号码拿不到按陌生处理。
 */
#pragma once
#include <stdbool.h>

#include "call_book.h"

/* 来电设置：字段名和取值同协议的 call_cfg，宿主开始一通时把背夹和手机共用的那份原样给进来 */
typedef enum { CALL_WHEN_NEVER = 0, CALL_WHEN_BUSY, CALL_WHEN_ALWAYS } call_when_t;
typedef struct {
    call_when_t when;        /* 什么时候可以交给 AI */
    int answer_sec;          /* 陌生来电先响几秒，别的档位按它推 */
    int vip_sec;             /* 重要的人先响几秒，0 = 永远不自动交给 AI */
    bool disclose;           /* 第一句说明自己是 AI */
    bool keep_audio;         /* 留录音；开了第一句一定会告知 */
    bool missed_todo;        /* 没接到的来电自动进待办 */
    char relay_no[CALL_NUMBER_LEN];   /* 自己的云端号码：从它打来的是转回来的 */
} call_cfg_t;
/* 没给的、不对的用默认值（和背夹固件一样） */
void call_cfg_parse(const cJSON *o, call_cfg_t *c);

typedef enum {
    CALL_TIER_STRANGER = 0,   /* 陌生、隐藏号码：什么都不透露 */
    CALL_TIER_SERVICE,        /* 送东西的：常备指令可以说 */
    CALL_TIER_KNOWN,          /* 熟人：可以说他在忙、几点有空 */
    CALL_TIER_VIP,            /* 重要的人：本人先响，AI 不抢 */
    CALL_TIER_BLOCK,          /* 拉黑、判过诈骗：不接 */
} call_tier_t;

typedef enum { CALL_OWNER_FREE = 0, CALL_OWNER_BUSY, CALL_OWNER_DND } call_owner_t;

typedef struct {
    call_tier_t tier;
    int wait_ms;              /* 先响本人多久再交给 AI；-1 = 不交 */
    bool from_number;         /* 从号码到的那一刻算起（服务档：没有号码就认不出是他） */
    bool transfer;            /* 急事能不能当场请本人接。勿扰不能 */
    int repeat;               /* 3 分钟内第几次打来 */
    const char *persona;      /* 没给这人专门设人设时用哪个模板 */
} call_route_t;

const char *call_tier_name(call_tier_t t);   /* stranger service known vip block */
call_owner_t call_owner_parse(const char *s);

/* 电话本里的名字像什么关系：family / work / service，看不出返回 NULL */
const char *call_name_relation(const char *name);

/* contact = name 是手机电话本给的。persona = 匹配到的人设，可 NULL。now = epoch 秒 */
call_route_t call_route(const call_book_t *b, const call_cfg_t *c, const char *number, const char *name, bool contact, const call_persona_t *persona,
                        call_owner_t owner, int64_t now);
