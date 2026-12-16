/*
 * pau_uplink.h —— 把 10 ms 一块的声音凑成 60 ms 一包，编一次，分给几个出口。纯 C。
 *
 *   收音任务  pau_pack_push() ──► 包队列 ──► 编码任务  pau_fan_need() → 编码 → pau_fan_send()
 *
 * 两条保证：
 *   1. 每个出口收到的 t_ms 从 0 开始，每包正好 +60，永远不跳。丢了数据就补静音，不缩短时间轴——
 *      录音的时间要和「标记」「实际时长」对得上。
 *   2. 喇叭在说话时，「说一句」和「旁听」拿到的是一包现成的静音（半双工，调研 05 §4.9），
 *      「听记」照录。所以不管开几个用途都只编一份。
 */
#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include "pau_mic.h"
#include "pn_port.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PAU_PKT_MS   60            /* protocol.json 的 opus_frame_ms */
#define PAU_FRAME_N  (PAU_FS / 1000 * PAU_PKT_MS)
#define PAU_HOLD_ASK    (1u << PN_MIC_ASK)
#define PAU_HOLD_LISTEN (1u << PN_MIC_LISTEN)

typedef struct {
    uint32_t no;                   /* 第几包。开机后一直加，丢掉的包也占一个号 */
    uint8_t  held;                 /* 这 60 ms 里哪些用途被放音压着，PAU_HOLD_xxx */
    int16_t  pcm[PAU_FRAME_N];
} pau_frame_t;

/* 一个写一个读，不用锁 */
typedef struct {
    pau_frame_t *f;
    uint32_t     n;
    _Atomic uint32_t w, r;
} pau_fq_t;

void pau_fq_init(pau_fq_t *q, pau_frame_t *f, uint32_t n);
const pau_frame_t *pau_fq_peek(const pau_fq_t *q);   /* 空的返回 NULL */
void pau_fq_pop(pau_fq_t *q);

/* ---------- 收音任务这边 ---------- */
typedef struct {
    pau_fq_t *q;
    uint32_t  no;
    int       fill;
    uint8_t   held;
    bool      full;                /* 凑这一包时队列是满的，只数数不存 */
    uint32_t  dropped;             /* 队列满丢掉的包数 */
} pau_pack_t;

void pau_pack_init(pau_pack_t *p, pau_fq_t *q);
void pau_pack_start(pau_pack_t *p);                                      /* 开麦：扔掉上次没凑满的 */
bool pau_pack_push(pau_pack_t *p, const int16_t *blk, uint8_t held);     /* blk = NULL 补 10 ms 静音；凑满一包返回 true */

/* ---------- 编码任务这边。open、close、need、send 由平台用同一把锁包住，编码放在锁外 ---------- */
typedef struct {
    struct { pn_opus_sink_t sink; void *u; uint32_t base; bool started; } out[4];
    uint32_t next;
    bool     synced;
    uint8_t  sil[64];              /* 一包静音，开机时用编码器编好 */
    uint16_t sil_n;
} pau_fan_t;

int      pau_fan_open(pau_fan_t *f, pn_mic_use_t use, pn_opus_sink_t sink, void *u);
void     pau_fan_close(pau_fan_t *f, pn_mic_use_t use);
uint32_t pau_fan_mask(const pau_fan_t *f);
bool     pau_fan_need(const pau_fan_t *f, const pau_frame_t *fr);        /* 有没有人要真声音 */
void     pau_fan_send(pau_fan_t *f, const pau_frame_t *fr, const uint8_t *pkt, int n /* ≤ 0 = 没编或编坏了，发静音 */);

#ifdef __cplusplus
}
#endif
