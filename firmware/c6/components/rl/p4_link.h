/* p4_link.h —— 对 P4 这一头的状态（纯 C，宿主可测）：现在能不能发、该不该叫醒、醒来后先发什么。
 *
 * 规矩（docs/01 第 4 节、pn_rl.h）：回过 SLEEP_ACK 之后一个字节都不许主动发，有急事拉 GPIO2 叫醒；
 * 只有 WAKE_ACK 或 HELLO 才算醒，别的消息不算（那可能是 P4 睡前发出、路上耽搁的）。
 *
 * 用法：发送任务反复调 p4_link_next()，它说干什么就干什么，说没事就等。 */
#pragma once
#include "park.h"
#include "pn_rl.h"

typedef struct {
    park_node_t n;          /* 必须是第一个成员 */
    uint8_t     msg[];      /* pn_rl 的一整条，n.bytes 是它的长度 */
} p4_msg_t;

typedef enum { P4_OFFLINE, P4_AWAKE, P4_LIGHT, P4_DEEP } p4_state_t;

typedef enum {
    P4_IDLE,        /* 没事可做 */
    P4_SEND,        /* 把 *out 发出去；没发成用 p4_link_unsent() 放回 */
    P4_CREDIT,      /* 发一条 E_CREDIT，内容在 *credit；没发成用 p4_link_uncredit() 加回 */
    P4_RESYNC,      /* 丢过现状类消息，请重报一遍；接着调 p4_link_resync() */
    P4_ACK_SLEEP,   /* 该发的都发完了，回 SLEEP_ACK（级别在 sleep_req），然后调 p4_link_slept() */
    P4_CALL,        /* 叫醒 P4 */
} p4_act_t;

typedef struct {
    p4_state_t st;
    uint8_t    sleep_req;           /* 收到了 SLEEP、还没回的级别 */
    bool       calling, syncing;
    bool       nudge;               /* 没有消息要发，但有人在等 P4 醒 */
    park_t     first;               /* BOOT 和重报，永远排在别的前面 */
    park_t     q;
    struct { uint16_t n, dropped; } credit[PN_RL_CONN_MAX];
    uint8_t    epoch, out_epoch;    /* 每次重报加一；正发到一半的那条靠它知道自己过期了没有 */
} p4_link_t;

void p4_link_init(p4_link_t *l, uint16_t max_n, uint32_t max_bytes, void (*drop)(park_node_t *));

/* 这类消息放不下时怎么处理 */
park_class_t p4_class_of(uint8_t type, const uint8_t *body);

bool p4_link_put(p4_link_t *l, p4_msg_t *m);        /* false = 没收 */
void p4_link_put_first(p4_link_t *l, p4_msg_t *m);  /* BOOT 和重报用 */
void p4_link_credit(p4_link_t *l, uint8_t conn, unsigned n, unsigned dropped);
void p4_link_nudge(p4_link_t *l);                   /* 有人在等 P4，睡着的话叫醒 */

bool p4_link_ready(p4_link_t *l);                   /* SDIO 通了；返回 true = C6 启动以来头一次 */
void p4_link_sleep(p4_link_t *l, uint8_t level);    /* 收到 SLEEP */
void p4_link_wake_ack(p4_link_t *l);                /* 收到 WAKE_ACK */
void p4_link_hello(p4_link_t *l);                   /* 收到 HELLO：P4 没有记忆，账目清零并重报 */
/* 把排着的现状类消息作废，等调用方用 put_first() 放进新的，放完调 p4_link_synced() */
void p4_link_resync(p4_link_t *l);
void p4_link_synced(p4_link_t *l);

p4_act_t p4_link_next(p4_link_t *l, p4_msg_t **out, pn_rl_credit_t *credit);
void p4_link_unsent(p4_link_t *l, p4_msg_t *m);
void p4_link_uncredit(p4_link_t *l, const pn_rl_credit_t *c);
bool p4_link_slept(p4_link_t *l);                   /* SLEEP_ACK 已经交出去；false = 这中间 P4 又醒了 */
void p4_link_call_failed(p4_link_t *l);             /* 没叫醒，下次 next() 再叫 */
