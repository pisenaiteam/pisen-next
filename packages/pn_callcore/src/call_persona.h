/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 来电人设：对某个来电人怎么说话。
 *   {"id":"p1","name":"老张","match":{"numbers":["13800001234"],"notes":["张建强"]},
 *    "relation":"friend|family|work|service|stranger","base":"friend","call_them":"张胖","self_name":"我",
 *    "tone":"随意，爱开玩笑","phrases":["得嘞"],"examples":["哈哈行，晚上七点体育馆见。"],"greeting":"喂，{caller}？",
 *    "voice":"Cherry","answer":{"mode":"auto|typed|listen","ring_sec":3},"disclose":"status|none",
 *    "learned":[{"text":"哈哈行","call_id":"…","at":1761800000,"hits":2}],"updated":1761900000}
 * 六个内置模板（warm friend work brisk neutral calm）只读，空字段从 base 指的模板继承。
 * learned 是通话后自动学的，界面只能删不能加。
 * 由旧固件 call_persona/src/call_persona.c（2026-10-30）搬来，2026-12 改过：去掉全局表、锁、写盘和音色名单（归合成服务），
 * learned 的来源从纪要序号改成通话号。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "ca_text.h"
#include "call_scene.h"   /* CALL_DRAFT_TTL_S */

#define CALL_PERSONA_MAX         64
#define CALL_PERSONA_DRAFT_MAX   8
#define CALL_PERSONA_LEARNED_MAX 10
#define CALL_PERSONA_BLOCK_MAX   600   /* 提示词里一段最多这么多字节 */
#define CALL_NUMBER_LEN          24    /* 归一化后的号码 */

typedef struct {
    char text[40];
    char call_id[33];        /* 最近一次出现在哪通 */
    int64_t at;
    int hits;                /* 在几通里出现过，≥2 才算口头禅、才进提示词 */
} call_learned_t;

typedef struct {
    char id[24];
    char name[40];           /* ≤12 字，只给自己人看，不念出来 */
    char numbers[4][CALL_NUMBER_LEN];
    int n_numbers;
    char notes[4][40];       /* 电话本里的名字，≤12 字 */
    int n_notes;
    char relation[12];
    char base[12];
    char call_them[32];      /* ≤10 字 */
    char self_name[32];
    char tone[128];          /* ≤40 字 */
    char phrases[8][40];     /* ≤12 字 */
    int n_phrases;
    char examples[4][128];   /* ≤40 字 */
    int n_examples;
    char greeting[96];       /* ≤30 字，可以带 {caller} */
    char voice[32];          /* 合成音色名，只查格式 */
    char mode[8];            /* 空 = 跟默认设置 */
    int ring_sec;            /* 先响几秒，-1 = 没设 */
    char disclose[8];        /* status 可以说他在忙；none 什么都不说 */
    call_learned_t learned[CALL_PERSONA_LEARNED_MAX];
    int n_learned;
    int64_t updated;
} call_persona_t;

/* 学到的改动，等机主点头：call_them / tone 改已有人设，new 给没见过的号码建一条 */
typedef struct {
    char id[24];
    char kind[12];
    char persona_id[24];
    char number[CALL_NUMBER_LEN];
    char call_them[32];
    char tone[128];
    char call_id[33];
    int64_t created;
} call_persona_draft_t;

typedef struct {
    call_persona_t *v;
    int n;
    call_persona_draft_t drafts[CALL_PERSONA_DRAFT_MAX];
    int n_drafts;
} call_personas_t;

/* 去掉 +86 / 0086 / 86 前缀和空格、横线、括号，返回长度 */
size_t call_number(const char *in, char *out, size_t cap);

int call_persona_builtin_count(void);
const call_persona_t *call_persona_builtin(int i);
const call_persona_t *call_persona_builtin_find(const char *id);

bool call_persona_parse(const cJSON *o, call_persona_t *p, bool lenient, ca_err_t *err);
cJSON *call_persona_json(const call_persona_t *p);
bool call_persona_draft_parse(const cJSON *o, call_persona_draft_t *d);
cJSON *call_persona_draft_json(const call_persona_draft_t *d);

int call_persona_find(const call_personas_t *t, const char *id);
/* 整条存。改已有的：learned 只留还列着的旧条目；新建：learned 清空。from_draft（可 NULL）指的草稿一并删掉 */
const call_persona_t *call_persona_put(call_personas_t *t, call_persona_t *p, const char *from_draft, int64_t now, ca_err_t *err);
/* 采用一条草稿 */
const call_persona_t *call_persona_accept(call_personas_t *t, const char *draft_id, int64_t now, ca_err_t *err);
/* 删人设，或者忽略一条草稿 */
bool call_persona_remove(call_personas_t *t, const char *id);
/* 先按号码，再按电话本名字 */
const call_persona_t *call_persona_match(const call_personas_t *t, const char *number, const char *note);
/* 清掉过期的、指向已删人设的草稿 */
int call_persona_expire(call_personas_t *t, int64_t now);

/* 通话后学习。hints = {"call_them","phrases":[],"tone","call_id"}：口头禅进 learned，称呼和语气只出草稿。返回有没有变 */
bool call_persona_learn(call_personas_t *t, const char *id, const cJSON *hints, int64_t now, ca_err_t *err);
/* 没有人设的号码：出一条 new 草稿。已有人设报 exists */
bool call_persona_suggest(call_personas_t *t, const char *number, const cJSON *hints, int64_t now, ca_err_t *err);
/* 具体的时间、地点、数量、约定不算口头禅 */
bool call_persona_phrase_ok(const char *text);

/* 空字段从模板补齐；out 可以就是 p */
void call_persona_resolve(const call_persona_t *p, call_persona_t *out);
/* 提示词里的一段，整句整句地放，放不下的整句不要；返回字节数 */
size_t call_persona_block(const call_persona_t *p, char *buf, size_t cap);
