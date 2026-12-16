/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 电话助理的全部配置：设置、常备指令、人设、名单、热词。放在手机 App 和云端，背夹上没有。
 *   {"schema":"pisen.call/1","settings":{…},"scenes":[…],"personas":[…],"persona_drafts":[…],"people":[…],"hotwords":[…]}
 * 这里只管内存里的一份：校验、默认值、增删改；存盘是宿主的事（先在副本上改、存成功了再换上，见 Dart 的 CallBook）。
 * 设置的默认值和校验由旧固件 call_companion/src/call_settings_codec.c（2026-10-30）搬来，2026-12 改过：加了接听、告知、
 * 名单和热词。
 */
#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "cJSON.h"
#include "ca_text.h"
#include "call_persona.h"
#include "call_scene.h"

#define CALL_BOOK_SCHEMA  "pisen.call/1"
#define CALL_PEOPLE_MAX   500
#define CALL_HOTWORD_MAX  200
#define CALL_HOTWORD_LEN  32              /* ≤10 字 */
#define CALL_REPEAT_S     180             /* 挂断后 3 分钟内又打来算连着打 */

/* 怎么跟对方说话。来电弹屏、几秒后交给 AI 这些是协议的 call_cfg，背夹和手机已经共用一份，这里不再存：
 * 开始一通时由宿主带进来，见 call_route.h */
typedef struct {
    char mode[8];            /* auto typed listen */
    int typed_wait_s;        /* 打字模式等机主多久，5–60 */
    bool polish;             /* 打的字先让模型顺成口语再念；关 = 一字不改 */
    char sales_mode[8];      /* probe 先听听是什么 / block 一句谢绝 */
    int sales_max_turns;     /* 推销最多聊几轮，1–12 */
    char interests[384];     /* 关心的产品，≤120 字 */
    char persona[24];        /* 没专门设人设的来电都用这个，空 = 按来电的是谁挑内置模板 */
    char voice[32];          /* 默认音色，空 = 宿主的默认 */
    char opener[128];        /* 默认第一句，≤40 字，空 = 内置 */
    bool learn_my_calls;     /* 从机主说的话里学口头禅、常备指令 */
    bool tell_address;       /* 常备指令里的地址能不能告诉对方：开了也要等他说清自己是谁；默认关（docs/03 T29） */
    char owner_call[32];     /* 跟对方提到机主时怎么叫：「林工」，空 = 「他」 */
    char owner_name[32];     /* 机主全名，AI 不说出口 */
    char secrets[8][128];    /* 别的不许说出口的原文（住址、证件号），≤40 字 */
    int n_secrets;
} call_settings_t;

/* 只改给出的字段，有一项不对就整体不改 */
bool call_settings_patch(call_settings_t *s, const cJSON *patch, ca_err_t *err);

/* 一个号码，或电话本里的一个名字（iPhone 的来电通知对存过的人只给名字，不给号码） */
typedef struct {
    char number[CALL_NUMBER_LEN];
    char name[40];
    char note[64];           /* 备注，≤20 字：只给 AI 认人，不说出口 */
    char tier[8];            /* 本人指定：vip known service block；空 = 按来往记录猜 */
    int deliveries, scams;   /* 这个号码有几通是送东西的、几通按诈骗收的尾 */
    int calls;
    int streak;              /* 3 分钟内连着第几次 */
    int64_t last;            /* 上一通挂断的时间 */
} call_person_t;

typedef struct {
    atomic_int refs;
    call_settings_t set;
    call_scenes_t scenes;
    call_personas_t personas;
    call_person_t *people;
    int n_people;
    char (*hotwords)[CALL_HOTWORD_LEN];
    int n_hotwords;
    int dropped;             /* 上次读入时有几条坏的没要 */
} call_book_t;

/* json = NULL：全新的一份（带四条默认常备指令）。整份读不出来返回 NULL（bad_json / bad_schema），不会悄悄当成空的。
 * now = epoch 秒，用来清过期草稿，0 = 不知道 */
call_book_t *call_book_new(const char *json, int64_t now, ca_err_t *err);
/* 多拿一份引用：通话进行中会一直拿着开始时的那份 */
call_book_t *call_book_keep(call_book_t *b);
/* 放掉一份引用，最后一份放掉时释放。Dart 的终结器可能在别的线程上调 */
void call_book_free(call_book_t *b);
/* 存盘用的全文，调用者 free；内存不够返回 NULL */
char *call_book_json(const call_book_t *b);
/* 一个操作 {"op":"scene_put",…}，返回 {"ok":true,…} 或 {"ok":false,"error":"…"}：
 *   settings_set{settings}
 *   scene_put{scene} 或 {id,status}   scene_draft{scene}   scene_remove{id}   scene_used{id}
 *   persona_put{persona,from_draft?} 或 {id:草稿,status:"confirmed"}   persona_remove{id}
 *   persona_learn{id,hints}   persona_suggest{number,hints}
 *   person_put{person}   person_remove{number 或 name}   call_done{number,name,intent,risk}   hotwords_set{hotwords}
 * 有通话正拿着这一份时回 busy：先复制一份再改 */
cJSON *call_book_op(call_book_t *b, const cJSON *op, int64_t now);

/* 先按号码，再按名字。name 只许传手机电话本给的，对方自称的不算 */
const call_person_t *call_book_person(const call_book_t *b, const char *number, const char *name);
