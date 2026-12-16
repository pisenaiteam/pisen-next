/*
 * pn_unframe.h —— 拆帧：一片一片的帧 → 完整的控制消息、语音包、文件块（docs/02 第 2 节）。
 * 和 App 那侧的 FrameParser 一条一条对得上，两边跑同一份样本 protocol/fixtures/frames.json。
 * 不用 pn_base 的 pn_reasm_push：它收「总长 0」的首片，一片坏了会数两次，和样本对不上。
 */
#pragma once
#include "../base/pn_base.h"
#include "pn_port.h"

#define PN_UF_STREAMS 4             /* 同时最多拼几路语音，再多就丢掉最久没动的那路 */

typedef struct { uint8_t *buf; uint16_t total, got, seq; uint8_t flags; } pn_uf_part_t;         /* buf 为空 = 没有在拼 */
typedef struct {
    const pn_port_t *port;
    uint16_t ctl_max, voice_max;    /* 一整条最多多少字节，声明得更长的不收 */
    uint32_t bad, lost;             /* 丢了东西的帧数；按序号跳变数出来的语音丢包 */
    pn_uf_part_t ctl;
    struct { pn_uf_part_t p; bool on, seen; uint8_t id; uint16_t last; uint32_t used; } v[PN_UF_STREAMS];
    uint32_t tick;
    uint8_t *done;                  /* 上一次给出去的那一条，下一次 push 时放掉 */
} pn_unframe_t;

/* 收一帧。1 = 凑齐一条：*h 是它的头（标志取自首片），*body、*n 到下一次调用前有效；0 = 还没完，或者丢掉了（看 bad） */
int  pn_unframe_push(pn_unframe_t *u, const uint8_t *frame, size_t len, pn_fhdr_t *h, const uint8_t **body, uint16_t *n);
void pn_unframe_voice_new(pn_unframe_t *u, uint8_t stream);      /* 流编号会循环使用：开始新的一段前，忘掉上一段的序号 */
void pn_unframe_reset(pn_unframe_t *u);                          /* 断线：丢掉拼了一半的，计数归零 */
