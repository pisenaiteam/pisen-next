/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 机主插话和换模式的时序（只记时刻和标志，动作由会话去做）：
 *   - auto：对方说完 AI 就答；机主打字到达时，等模型的取消、正在说的说完再念、对方正说着的最多等 1.5 秒；
 *   - typed：对方说完不自答，给候选等机主；6 秒没动静念一次「稍等」，等够了退回自答一次；
 *   - listen：AI 不开口只转写，机主打字仍可让设备替说一句。
 * 由旧固件 call_agent/src/ca_turn.c（2026-10-30）搬来，2026-12 改过：一通电话一个句柄、单线程用，
 * 去掉原子变量、跨任务的受理计数、合成结果判定和旁听分人（这些归宿主），也去掉「改写请求发不出去就重试」
 * （那是旧固件只有一个云端通道造成的，现在请求由宿主各自去发）。
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ca_dialog.h"
#include "ca_rewrite.h"

#define CA_TURN_CAPTURE_WAIT_MS 1500    /* 对方正在说：最多等这么久就插话 */
#define CA_TURN_REWRITE_MS      6000    /* 改写请求发出后最多等这么久 */
#define CA_TYPED_HOLD_MS        6000    /* 对方说完多久没输入就念「稍等」 */
#define CA_TYPED_WAIT_S         15      /* 等多久退回自答，可设 5–60 */
#define CA_TYPING_EXTEND_MS     10000   /* 正在打字：至少延到现在 + 10 秒 */
#define CA_TYPING_CAP_MS        30000   /* 续到对方说完 + 30 秒为止 */
#define CA_MSGQ_MAX             4       /* 机主消息最多排几条 */

typedef enum {
    CA_MSG_QUEUED = 0,  /* 已受理，排队 */
    CA_MSG_REWRITING,   /* 改写请求在路上 */
    CA_MSG_SPEAKING,    /* 已交给合成 */
    CA_MSG_SPOKEN,      /* 念完 */
    CA_MSG_FAILED,      /* 没念出去 */
    CA_MSG_CANCELLED,   /* 通话结束时还没念 */
} ca_msg_status_t;

typedef struct {
    uint32_t id;
    bool raw;                           /* 不改写，原文念 */
    char text[CA_TYPED_CHARS * 4 + 1];  /* 整句保存不截断：截掉的可能正是末尾的「不要敲门」 */
} ca_msg_t;

/* 会话现在在干什么 */
typedef enum { CT_LISTEN = 0, CT_SPEAK, CT_CAPTURE, CT_THINK, CT_OTHER } ct_st_t;

typedef enum {
    CT_NONE = 0,
    CT_OWNER_NOW,      /* 现在处理机主这句：raw 原文念，否则发改写（在等模型时先作废本轮自答） */
    CT_OWNER_RAW,      /* 改写超时：原文念 */
    CT_HOLD,           /* 念一次「稍等」 */
    CT_FALLBACK,       /* 等太久，本轮退回 AI 自答 */
} ct_act_t;

/* 一句话说完之后的动作 */
typedef enum { CA_AFTER_LISTEN = 0, CA_AFTER_END, CA_AFTER_OWNER } ca_after_t;

typedef struct {
    ca_mode_t mode;
    int typed_wait_ms;
    ca_msg_t q[CA_MSGQ_MAX];   /* q[(head + i) % MAX]，i = 0 是正在处理的那句 */
    int head, n;
    ca_after_t end_hold;       /* 结束语念完时队列非空：先念完机主的话再做这个 */
    bool in_flight;            /* 队首已轮到 */
    bool req_sent;
    int64_t cut_at_ms;
    int64_t sent_ms;
    bool waiting;              /* typed：在等机主 */
    bool hold_done;
    int64_t peer_done_ms;
    int64_t deadline_ms;       /* 退回自答的时刻，0 = 不在等 */
    int64_t cap_ms;
    int fallbacks;
} ca_turn_t;

const char *ca_turn_msg_status_name(ca_msg_status_t st);
/* 0 = 可以，-1 = 空，-2 = 超过 200 字，-3 = 不是合法 UTF-8 */
int ca_turn_check_text(const char *text);

void ca_turn_reset(ca_turn_t *t, ca_mode_t mode, int typed_wait_s);
/* 本通指定 > 人设 > 默认设置（空串、NULL、不认识的跳过） */
ca_mode_t ca_turn_resolve_mode(const char *call_mode, const char *persona_mode, const char *default_mode);
void ca_turn_set_mode(ca_turn_t *t, ca_mode_t mode);

/* 机主一条消息入队。*err：0 = 已受理，-1 = 队满，-2 = 空、超长、非法 */
ct_act_t ca_turn_enqueue(ca_turn_t *t, ct_st_t st, const char *text, bool raw, uint32_t id, int64_t now, int *err);
const ca_msg_t *ca_turn_head(const ca_turn_t *t);
void ca_turn_rewrite_sent(ca_turn_t *t, int64_t now);
/* 轮到了却正说着别的：放回队首，说完再来 */
void ca_turn_put_back(ca_turn_t *t);
/* 队首处理完（已交给合成）：出队，下一句等 tick 给时机 */
void ca_turn_owner_done(ca_turn_t *t);
/* 通话结束：队里剩下的 id 写进 ids，清空，返回条数 */
int ca_turn_drain(ca_turn_t *t, uint32_t ids[CA_MSGQ_MAX]);

/* 一句话念完：after 是挂断 / 转接而队里还有机主的话 → 先记下，返回「继续听」 */
ca_after_t ca_turn_drain_end(ca_turn_t *t, ca_after_t after);
/* 机主那句交给合成之后：队列空了就把记下的动作接到这句后面 */
ca_after_t ca_turn_owner_after(ca_turn_t *t);

/* 对方一句说完：true = AI 现在答；false = 等机主 / 旁听 / 机主那句优先 */
bool ca_turn_peer_done(ca_turn_t *t, int64_t now);
void ca_turn_stop_wait(ca_turn_t *t);
/* 机主正在打字：续期，返回剩余毫秒（不在等返回 0） */
int64_t ca_turn_typing(ca_turn_t *t, int64_t now);

ct_act_t ca_turn_tick(ca_turn_t *t, ct_st_t st, int64_t now);
/* 下一次 tick 可能有动作的时刻，没有返回 INT64_MAX */
int64_t ca_turn_next(const ca_turn_t *t, ct_st_t st);
/* 断网这段不算数：所有时刻往后挪 ms */
void ca_turn_shift(ca_turn_t *t, int64_t ms);
/* 冷场时不该催「您还在听吗」 */
bool ca_turn_quiet(const ca_turn_t *t);
