/*
 * pn_voice_q.h —— 攒着的语音包：一个会长大的环，和它存成文件的样子。
 *
 * 只碰传进来的这一份，工人线程也能用（同一份不许两边同时用）。
 * 环里和文件里的一包写法一样：2 字节长度（小端）+ Opus 内容。
 */
#pragma once
#include "pn_internal.h"

#define VQ_PKT_MAX  1275                                               /* 一帧 Opus 最多多少字节（RFC 6716 3.2.1） */
#define VQ_PKTS     (PN_LIM_VOICE_MAX_MS / PN_LIM_OPUS_FRAME_MS)       /* 最多攒 60 秒，再来就丢最旧的 */

typedef struct {
    uint8_t *buf; uint32_t cap;                                        /* cap 是 2 的幂，从 32 KB 起，不够就翻倍 */
    uint32_t tail, cur, head;                                          /* 最旧的、下一个要发的、写到哪。只增不减 */
    uint32_t n, left, lost;                                            /* 一共几包、没发的几包、没发就被挤掉的几包 */
    uint16_t cut;                                                      /* 下一个要发的那包，已经发到第几字节 */
} vq_t;

bool vq_put(const pn_port_t *p, vq_t *q, const uint8_t *d, uint16_t n);     /* 一点地方都没有时返回 false */
int  vq_peek(const vq_t *q, uint8_t out[VQ_PKT_MAX]);                       /* 下一个要发的，返回多长；没有返回 0 */
void vq_next(vq_t *q, bool keep);                                           /* 这一包发完了。keep：留着，断了要从头再发 */
void vq_rewind(vq_t *q);                                                    /* 从头再发 */
void vq_free(const pn_port_t *p, vq_t *q);
int  vq_save(const pn_port_t *p, const vq_t *q, const char *path);          /* [工人] 存到片内闪存 */
int  vq_load(const pn_port_t *p, vq_t *q, const char *path);                /* [工人] q 要先清零。内容不对返回 PN_E_CRC */
