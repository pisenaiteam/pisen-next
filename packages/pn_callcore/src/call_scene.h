/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 常备指令：机主给某类来电留的话，例如「外卖放门口，不用敲门」。
 *   {"id":"s3","name":"外卖放门口","intent":"delivery","keywords":["外卖"],"instruction":"……全文，给机主看……",
 *    "preference":"放门口，不用敲门","address":"进门右转上4楼","say_example":"……",
 *    "source":{"call_id":"…","learned_at":1761800000,"by":"extract|typed|app"},
 *    "status":"draft|confirmed|off","uses":3,"last_used":1761900000}
 * draft = 通话里学到的，等机主点头；off = 机主关掉的，留着不用。intent 不给就从名字和关键词里猜。
 * preference 对任何同类来电都能说；address 要本人开了 tell_address、对方又说清了自己是谁才给（见 call_scene_block）。
 * 由旧固件 call_scene/src/call_scene.c（2026-10-30）搬来，2026-12 改过：去掉全局表、锁和写盘；preference 里有地址就整句
 * 挪到 address（原来原样进提示词，没弄清对方是谁就漏出去）；索引行只给 preference，不给名字。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "ca_text.h"

#define CALL_SCENE_MAX         32
#define CALL_SCENE_DRAFT_MAX   8
#define CALL_DRAFT_TTL_S       (7 * 24 * 3600)   /* 草稿 7 天没采用就删 */
#define CALL_SCENE_INDEX_ITEMS 6
#define CALL_SCENE_INDEX_CHARS 30

typedef enum { CALL_SCENE_ON = 0, CALL_SCENE_OFF, CALL_SCENE_DRAFT } call_scene_st_t;

typedef struct {
    char id[16];
    char name[64];            /* ≤20 字，空的取指令开头 10 个字 */
    char intent[12];          /* delivery express sales work friend scam other */
    char keywords[8][32];     /* 每个 ≤10 字 */
    int n_keywords;
    char instruction[384];    /* ≤120 字，必填 */
    char preference[384];
    char address[800];        /* 装得下「原地址，原偏好」拼起来 */
    char say_example[192];    /* ≤60 字 */
    char call_id[33];         /* 学自哪通 */
    char by[8];               /* extract typed app */
    int64_t learned_at;       /* 草稿过期按它算 */
    call_scene_st_t st;
    uint32_t uses;
    int64_t last_used;
} call_scene_t;

typedef struct {
    call_scene_t *v;
    int n;
} call_scenes_t;

/* 意图：英文代码或中文名（含 ca_dialog 的「快递外卖」）→ 英文代码，不认识返回 NULL；代码 → 中文名 */
const char *call_scene_code(const char *intent);
const char *call_scene_label(const char *code);
bool call_scene_is_parcel(const char *code);
/* 这段话更像快递还是外卖：express / delivery，分不出返回 NULL */
const char *call_scene_parcel_hint(const char *text);

bool call_scene_parse(const cJSON *o, call_scene_t *s, bool lenient, ca_err_t *err);
cJSON *call_scene_json(const call_scene_t *s);

int call_scene_find(const call_scenes_t *t, const char *id);
/* 新建（id 空或没见过）或整条改（使用统计保留）。返回表里那条，失败返回 NULL：full / drafts_full / no_mem */
const call_scene_t *call_scene_put(call_scenes_t *t, call_scene_t *s, int64_t now, ca_err_t *err);
/* 采用草稿、退回草稿、开关 */
const call_scene_t *call_scene_set_st(call_scenes_t *t, const char *id, call_scene_st_t st, int64_t now, ca_err_t *err);
/* "confirmed" "off" "draft"，不认识返回 -1 */
int call_scene_st_parse(const char *s);
bool call_scene_remove(call_scenes_t *t, const char *id);
/* 通话后学到的：同意图同名、或指令一样的不重复建（*dup）；草稿满了挤掉最旧的 */
const call_scene_t *call_scene_add_draft(call_scenes_t *t, call_scene_t *s, int64_t now, bool *dup, ca_err_t *err);
bool call_scene_used(call_scenes_t *t, const char *id, int64_t now);
/* 清掉过期草稿，返回条数。now = 0（不知道时间）不清 */
int call_scene_expire(call_scenes_t *t, int64_t now);
/* 在用的在前，草稿在最后，同组里新的在前 */
void call_scene_sort(call_scenes_t *t);

/* 按意图找一条在用的。外卖、快递互为候选，heard = 对方说过的话（可 NULL），更像哪类哪类优先；再比关键词命中数、最近用过。
 * 归在「其他」里的要关键词对得上，推销和诈骗不拿它应付 */
const call_scene_t *call_scene_match(const call_scenes_t *t, const char *intent, const char *heard);
/* 快递外卖的来电报没报出平台名或单号。报了才给地址 */
bool call_scene_peer_named(const char *heard);

/* 意图没确认时的一行：「已有常备指令：外卖（放门口，不用敲门）；快递（别放丰巢）」，没有就空串 */
void call_scene_index(const call_scenes_t *t, char *buf, size_t cap);
/* 提示词里的一段。with_address = false：地址不给，名字和示范句里看得出地址的也不给；没有能给的返回 0 */
size_t call_scene_block(const call_scene_t *s, bool with_address, char *buf, size_t cap);
