/* txq.h —— 一条连接的发送格和在途账（纯 C，宿主可测）。
 *
 * P4 每发一帧占一格，帧在空口上发完（或丢掉）才还格，所以 P4 手里的格数就是 C6 真正还能收的数量。
 * 控制类的帧先走，大数据后走；同一类里保持先后。 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* 每条连接的格数，E_BOOT 报给 P4 的就是它。两条连接共占约 16 KB 静态内存。
 * 没有实测依据，待实机按吞吐调。 */
#define TXQ_SLOTS   16
/* 同时交给协议栈的帧数。每帧约占两块协议栈公共缓冲（CONFIG_BT_NIMBLE_MSYS_2_BLOCK_COUNT），
 * 全占光的话配对和读请求就回不了话。没有实测依据，待实机按吞吐调。 */
#define TXQ_WINDOW  6

typedef struct txq_node { struct txq_node *next; } txq_node_t;

typedef struct {
    txq_node_t *head[2], *tail[2];      /* 0 控制类，1 大数据 */
    uint8_t     queued, inflight;
} txq_t;

bool txq_put(txq_t *q, txq_node_t *n, bool bulk);   /* 没格了返回 false */
txq_node_t *txq_peek(const txq_t *q);               /* 下一条该发的；在途满了或没有就返回 NULL */
void txq_pop(txq_t *q, bool sent);                  /* 取走 peek 到的那条；sent = 已经交给协议栈 */
unsigned txq_done(txq_t *q, unsigned n);            /* 空口发完了 n 帧，返回真正还出来几格 */
/* 断线或 P4 重启：把排队的交给 drop，返回一共丢了几帧（排队的加在途的） */
unsigned txq_reset(txq_t *q, void (*drop)(txq_node_t *));
