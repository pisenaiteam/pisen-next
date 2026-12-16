/*
 * 电话助手：机主插话 / 模式切换的时序（纯状态函数，不依赖 ESP-IDF，宿主可测：test_host/test_ca_turn.c）。
 * 架构文档 2026-10-30 §4.1：
 *   - auto：对方说完 AI 自答；机主打字到达时——THINK（等模型）取消本轮改走改写、SPEAK 排队说完再念、
 *     LISTEN 立即念、CAPTURE（对方正说着）等当前 VAD 段结束，最多 1.5 s 就打断；
 *   - typed：对方说完不自答，给候选等机主；6 s 没输入念一次 hold，typed_wait_s 到了退回自答一次；
 *   - listen：AI 不开口只转写，机主打字仍可让设备替说一句。
 *   - 改写：云端忙等 ≤3 s，回复 ≤6 s，超时 / 失败原文念（机主的话不能丢）。
 * call_agent.c 每次收到消息和每 10 ms 调这里，按返回的动作去做；这里只记时刻和标志。
 *
 * 2026-10-30 验收第 1 轮修订（协议 v0.2）：
 *   - 机主消息改为有界队列（CA_MSGQ_MAX 条），每条独立保存 msg_id / call_seq / 原文 / raw / 状态，
 *     原文按 200 个 UTF-8 字符分配（4 字节 × 200 + 1，emoji 也放得下），不截断；超长、队满明确拒绝；
 *   - 结束语（AFTER_END / AFTER_OWNER）念完时队列里还有已受理的机主消息：先念完再挂断 / 转接（end_hold）；
 *   - typed 回退截止时刻放进原子变量：call_typing（httpd 任务）可随时续期 10 s，总共不超过对方说完后 30 s。
 */
#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include "ca_dialog.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CA_TURN_CAPTURE_WAIT_MS 1500   /* 对方正在说：最多等这么久就打断 */
#define CA_TURN_BUSY_WAIT_MS    3000   /* 改写时云端忙：最多等这么久 */
#define CA_TURN_REWRITE_MS      6000   /* 改写请求发出后最多等这么久 */

#define CA_SAY_MAX_CHARS        200    /* call_say 原文上限（UTF-8 字符） */
#define CA_SAY_IN_MAX           (CA_SAY_MAX_CHARS * 4 + 1)   /* 原文缓冲：每字最多 4 字节 */
#define CA_MSGQ_MAX             4      /* 机主消息队列（已受理、还没开始念的） */
#define CA_TYPING_EXTEND_MS     10000  /* call_typing：回退截止至少延到现在 + 10 s */
#define CA_TYPING_CAP_MS        30000  /* 续期后的截止最多到对方说完 + 30 s */

/* 机主消息状态（call_text owner 帧的 status） */
typedef enum {
    CA_MSG_QUEUED = 0,  /* 已受理，排队 */
    CA_MSG_REWRITING,   /* 改写请求在路上 */
    CA_MSG_SPEAKING,    /* 已交给 TTS */
    CA_MSG_SPOKEN,      /* 播放排空 */
    CA_MSG_FAILED,      /* TTS 也失败了（改写失败会原文念，不算失败） */
    CA_MSG_CANCELLED,   /* 通话结束时还没念 */
} ca_msg_status_t;

typedef struct {
    uint32_t id;           /* msg_id（call_say 返回给 App 的） */
    uint32_t call_seq;     /* 受理时的通话编号 */
    bool raw;
    ca_msg_status_t st;
    char *text;            /* 原文，CA_SAY_IN_MAX 字节，缓冲由调用方 ca_turn_attach 给（设备上在 PSRAM） */
} ca_msg_t;

/* call_agent 的状态映射成这几类 */
typedef enum { CT_IDLE = 0, CT_SPEAK, CT_LISTEN, CT_CAPTURE, CT_THINK, CT_OTHER } ct_st_t;

typedef enum {
    CT_NONE = 0,
    CT_OWNER_NOW,      /* 现在处理机主这句：raw 原文念，否则发改写（THINK 时调用方先作废本轮自答） */
    CT_OWNER_RETRY,    /* 改写因云端忙没发出去：再试一次发请求 */
    CT_OWNER_RAW,      /* 改写超时 / 失败 / 忙太久：原文念，rewritten = null */
    CT_HOLD,           /* typed：念一次「稍等」 */
    CT_FALLBACK,       /* typed：等太久，本轮退回 AI 自答 */
} ct_act_t;

typedef struct {
    ca_mode_t mode;
    int typed_wait_ms;
    /* 机主消息队列：q[(q_head + i) % CA_MSGQ_MAX]，i = 0 是队首（正在处理 / 等时机的那句） */
    ca_msg_t q[CA_MSGQ_MAX];
    uint8_t q_head, q_n;
    int end_hold;          /* 结束语念完时队列非空：暂存的后续动作（CA_AFTER_*），队列念完再执行 */
    /* 队首这句的处理进度 */
    bool pending;          /* 队列非空 */
    bool raw;
    bool in_flight;        /* 已轮到它：改写请求在路上 / 在等云端空闲 */
    bool req_sent;         /* 改写请求已被接受 */
    int64_t since_ms;      /* 到达时刻 */
    int64_t cut_at_ms;     /* CAPTURE 时最多等到 */
    int64_t busy_since_ms; /* 第一次因云端忙没发出去的时刻（0 = 没忙过） */
    int64_t sent_ms;
    int64_t retry_at_ms;   /* 云端忙时下次重试的时刻（每 200 ms 一次） */
    /* typed 等机主 */
    bool waiting;
    bool hold_done;
    int64_t peer_done_ms;
    _Atomic int64_t deadline_ms;   /* 回退截止时刻（0 = 不在等）；call_typing 在别的任务里续期 */
    _Atomic int64_t cap_ms;        /* 续期上限 */
    int fallbacks;         /* 本通退回自答次数 */
} ca_turn_t;

/* 结束语之后的动作（与 call_agent 的 after_t 同值） */
#define CA_AFTER_LISTEN 0
#define CA_AFTER_END    1
#define CA_AFTER_OWNER  2

/* ---- 第 2 轮 N1：受理与挂断的串行决策（调用方用同一把锁包住 accept / release / end_decision） ----
 * reserved = 已受理、还没出队的条数：业务队列（ca_turn.q）+ 已预占还在任务消息队列里没搬进来的；
 * closing = 已决定挂断 / 转接（或通话在结束）：之后 call_say 一律 call_ending。 */
typedef struct {
    int reserved;
    bool closing;
} ca_gate_t;
/* 受理一条：0 = 可以（reserved+1），-1 = 队满，-2 = 正在挂断 / 转接 */
int ca_gate_accept(ca_gate_t *g);
void ca_gate_release(ca_gate_t *g, int n);
/* 一句话念完排空时决定后续：after 是挂断 / 转接且还有已受理的（reserved > 0，不论是否已进业务队列）→ 暂存进
 * t->end_hold、返回 CA_AFTER_LISTEN；真要挂断 / 转接就同时置 closing（此后不再受理）。 */
int ca_gate_end_decision(ca_gate_t *g, ca_turn_t *t, int after);

/* ---- 第 2 轮 N2：一句 TTS 的结果判定（第 3 轮加 done_lost：完成通知丢失 / 超时 → "tts_done_lost"） ----
 * 成功 = 合成正常结束（done_err 0）+ 收到的样本数等于合成报告的总数（done_samples 为 0 时不比）+ 没有块被丢 +
 * 全部写进上行缓冲（没有少写）。返回 NULL = 成功；否则原因："tts"（一段都没有）/ "tts_partial"（首包后失败、
 * 样本对不上、块丢失）/ "ul_overflow"（上行缓冲少写）。 */
const char *ca_turn_tts_verdict(bool got_chunk, int done_err, uint32_t rx_samples, uint32_t done_samples,
                                bool chunk_dropped, bool short_write, bool done_lost);

/* 第 3 轮 N11：合成完成通知（DONE）丢了的兜底——还在 streaming 且距上一块（没有块则距请求）超过
 * CA_TTS_DONE_TIMEOUT_MS 就该收尾：streaming 置假，这句判 failed（reason=tts_done_lost），后续排队句照常继续 */
#define CA_TTS_DONE_TIMEOUT_MS 8000
bool ca_turn_tts_overdue(bool streaming, int64_t last_ms, int64_t now);

/* 原文缓冲（CA_MSGQ_MAX 个，各 CA_SAY_IN_MAX 字节）；ca_turn_reset 会清掉，每次 reset 之后重新 attach */
void ca_turn_attach(ca_turn_t *t, char *bufs[CA_MSGQ_MAX]);
const char *ca_turn_msg_status_name(ca_msg_status_t st);   /* queued / rewriting / speaking / spoken / failed / cancelled */
/* call_say 入口的校验：0 = 可以，-1 = 空，-2 = 超过 200 字符（too_long），-3 = 不是合法 UTF-8 */
int ca_turn_check_text(const char *text);

void ca_turn_reset(ca_turn_t *t, ca_mode_t mode, int typed_wait_s);
/* 模式来源优先级：本通 call_mode > 人设 answer.mode > 默认设置（空串 / NULL / 不认识的跳过） */
ca_mode_t ca_turn_resolve_mode(const char *call_mode, const char *persona_mode, const char *default_mode);
void ca_turn_set_mode(ca_turn_t *t, ca_mode_t mode);

/* 机主一条消息入队（text 整句复制进缓冲，不截断）。返回 CT_OWNER_NOW（成了队首且现在就处理）或 CT_NONE（排队，
 * 之后由 tick 给出 CT_OWNER_NOW）。*err：0 = 已受理，-1 = 队满（queue_full），-2 = 超长 / 非法（不入队）。 */
ct_act_t ca_turn_enqueue(ca_turn_t *t, ct_st_t st, const char *text, bool raw, uint32_t id, uint32_t call_seq,
                         int64_t now, int *err);
/* 旧接口（宿主测试用）：没有文字、id = 0 的一条 */
ct_act_t ca_turn_owner_say(ca_turn_t *t, ct_st_t st, bool raw, int64_t now);
/* 队首（没有返回 NULL）、队列长度 */
ca_msg_t *ca_turn_head(ca_turn_t *t);
int ca_turn_queued(const ca_turn_t *t);
/* 通话结束：把队里所有消息的 id 写进 ids（≤max 条），清空队列，返回条数（调用方逐条推 cancelled） */
int ca_turn_drain(ca_turn_t *t, uint32_t *ids, int max);
/* 一句话（AI / 机主）念完、排空时调用：after 是这句之后的动作。队列里还有机主消息且 after 是挂断 / 转接时，
 * 暂存 after、返回 CA_AFTER_LISTEN（先回到 LISTEN 念机主的话）；否则原样返回 after。 */
int ca_turn_drain_end(ca_turn_t *t, int after);
/* 队首交给 TTS 之后（ca_turn_owner_done 之后）调用：这一句之后的动作——队列空了且有暂存的挂断 / 转接就返回它 */
int ca_turn_owner_after(ca_turn_t *t);
/* 改写请求：被接受 / 云端忙没发出去 / 结果到了（成功失败都算结束） */
void ca_turn_rewrite_sent(ca_turn_t *t, int64_t now);
void ca_turn_rewrite_busy(ca_turn_t *t, int64_t now);
/* 队首这句处理完（已交给 TTS / 失败）：出队，下一句（若有）成为队首，等 tick 给时机 */
void ca_turn_owner_done(ca_turn_t *t);

/* 对方一句说完（FINAL 到了）：返回 true = AI 现在自答；false = 不自答（typed 等机主 / listen 旁听 / 机主那句优先） */
bool ca_turn_peer_done(ca_turn_t *t, int64_t now);
/* typed：机主点了候选或打了字（owner_say 里已自动调用） / 本通结束 */
void ca_turn_stop_wait(ca_turn_t *t);
/* call_typing：typed 等机主期间续期回退截止（至少到 now + 10 s，不超过对方说完 + 30 s）。可在任意任务调用。
 * 返回续期后的剩余毫秒；不在等机主返回 0。 */
int64_t ca_turn_typing(ca_turn_t *t, int64_t now);
/* 回退截止的剩余毫秒（不在等返回 -1）。可在任意任务调用。 */
int64_t ca_turn_typed_remaining(ca_turn_t *t, int64_t now);

/* 每个 tick：st = 当前状态 */
ct_act_t ca_turn_tick(ca_turn_t *t, ct_st_t st, int64_t now);

/* 旁听：一段话里下行（对方）与上行（机主）能量和 → 1 = 机主、0 = 对方、-1 = 分不清（两路相差不到 1.5 倍或都很小） */
int ca_turn_label_speaker(uint64_t e_peer, uint64_t e_owner);

/* LISTEN 里 12 s 冷场「您还在听吗」是否该跳过（typed 在等机主、listen 旁听时跳过） */
bool ca_turn_quiet(const ca_turn_t *t);

#ifdef __cplusplus
}
#endif
