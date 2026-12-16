#include "p4_link.h"

#include <string.h>

static uint8_t type_of(const park_node_t *n)
{
    return ((const p4_msg_t *)n)->msg[offsetof(pn_rl_hdr_t, type)];
}

static uint8_t conn_of(const park_node_t *n)
{
    return ((const p4_msg_t *)n)->msg[sizeof(pn_rl_hdr_t)];
}

void p4_link_init(p4_link_t *l, uint16_t max_n, uint32_t max_bytes, void (*drop)(park_node_t *))
{
    memset(l, 0, sizeof(*l));
    park_init(&l->first, max_n, max_bytes, drop);
    park_init(&l->q, max_n, max_bytes, drop);
}

park_class_t p4_class_of(uint8_t type, const uint8_t *body)
{
    switch (type) {
    case PN_RL_E_RX:
        return PARK_DATA;
    case PN_RL_E_ANCS_NOTIF:
        return ((const pn_rl_ancs_notif_t *)body)->category == 1 ? PARK_KEEP : PARK_NOTIF;
    case PN_RL_E_ANCS_ATTR:
    case PN_RL_E_STATS:
    case PN_RL_E_LOG:
    case PN_RL_E_REJECT:            /* 报的是累计数，丢一条不要紧 */
        return PARK_NOTIF;
    case PN_RL_E_BOOT:
    case PN_RL_E_CONN:
    case PN_RL_E_DISC:
    case PN_RL_E_MTU:
    case PN_RL_E_ENC:
    case PN_RL_E_SUB:
    case PN_RL_E_NUMCMP:
    case PN_RL_E_PAIR_END:
    case PN_RL_E_ANCS_STATE:
        return PARK_STATE;
    default:
        return PARK_KEEP;
    }
}

bool p4_link_put(p4_link_t *l, p4_msg_t *m)
{
    if (l->syncing && m->n.cls == PARK_STATE) {
        l->q.drop(&m->n);           /* 马上要重报的现状里已经有它了 */
        return true;
    }
    return park_put(&l->q, &m->n);
}

void p4_link_put_first(p4_link_t *l, p4_msg_t *m)
{
    park_put(&l->first, &m->n);
}

void p4_link_credit(p4_link_t *l, uint8_t conn, unsigned n, unsigned dropped)
{
    l->credit[conn].n = (uint16_t)(l->credit[conn].n + n);
    l->credit[conn].dropped = (uint16_t)(l->credit[conn].dropped + dropped);
}

void p4_link_nudge(p4_link_t *l)
{
    if (l->st == P4_LIGHT || l->st == P4_DEEP) {
        l->nudge = true;
    }
}

void p4_link_wake_ack(p4_link_t *l)
{
    l->st = P4_AWAKE;
    l->sleep_req = PN_RL_SLEEP_NONE;
    l->calling = false;
    l->nudge = false;
}

bool p4_link_ready(p4_link_t *l)
{
    /* 睡着时 SDIO 重新通了不算醒：P4 起来后会自己发 HELLO */
    if (l->st != P4_OFFLINE) {
        return false;
    }
    p4_link_wake_ack(l);
    return true;
}

void p4_link_sleep(p4_link_t *l, uint8_t level)
{
    /* 已经回过一次又收到，是 P4 没等到上一条 ACK 在重发，照样再回 */
    l->sleep_req = level;
}

/* 现状类的全部作废。App 写进来的数据，如果写它的那台手机已经断开，也作废：
 * 连接编号可能已经给了另一台手机，补发过去会张冠李戴。 */
typedef struct { const park_node_t *last_disc[PN_RL_CONN_MAX]; } purge_ctx_t;

static bool stale(const park_node_t *n, void *arg)
{
    purge_ctx_t *c = arg;
    const uint8_t type = type_of(n);
    if (type == PN_RL_E_DISC && c->last_disc[conn_of(n)] == n) {
        c->last_disc[conn_of(n)] = NULL;
    }
    return n->cls == PARK_STATE || (type == PN_RL_E_RX && c->last_disc[conn_of(n)] != NULL);
}

static void find_disc(const park_t *q, purge_ctx_t *c)
{
    for (const park_node_t *n = q->head; n; n = n->next) {
        if (type_of(n) == PN_RL_E_DISC) {
            c->last_disc[conn_of(n)] = n;
        }
    }
}

void p4_link_resync(p4_link_t *l)
{
    purge_ctx_t c = { 0 };
    find_disc(&l->first, &c);
    find_disc(&l->q, &c);
    park_purge(&l->first, stale, &c);
    park_purge(&l->q, stale, &c);
    l->q.lost_state = false;
    l->syncing = true;
    l->epoch++;
}

void p4_link_hello(p4_link_t *l)
{
    p4_link_wake_ack(l);
    memset(l->credit, 0, sizeof(l->credit));
    p4_link_resync(l);
}

void p4_link_synced(p4_link_t *l)
{
    l->syncing = false;
}

p4_act_t p4_link_next(p4_link_t *l, p4_msg_t **out, pn_rl_credit_t *credit)
{
    if (l->st == P4_OFFLINE) {
        return P4_IDLE;
    }
    if (l->st != P4_AWAKE) {
        if (l->sleep_req != PN_RL_SLEEP_NONE) {
            return P4_ACK_SLEEP;
        }
        if (!l->calling && (l->nudge || l->q.wakes > 0)) {
            l->calling = true;
            return P4_CALL;
        }
        return P4_IDLE;
    }
    l->out_epoch = l->epoch;
    *out = (p4_msg_t *)park_pop(&l->first);
    if (*out) {
        return P4_SEND;
    }
    if (l->syncing) {
        return P4_IDLE;
    }
    if (l->q.lost_state) {
        return P4_RESYNC;
    }
    /* 还格排在断线消息前面：P4 先知道丢了几帧，再把这条连接清掉 */
    for (uint8_t i = 0; i < PN_RL_CONN_MAX; i++) {
        if (l->credit[i].n > 0) {
            *credit = (pn_rl_credit_t){ .conn = i, .n = l->credit[i].n, .dropped = l->credit[i].dropped };
            l->credit[i].n = 0;
            l->credit[i].dropped = 0;
            return P4_CREDIT;
        }
    }
    *out = (p4_msg_t *)park_pop(&l->q);
    if (*out) {
        return P4_SEND;
    }
    return l->sleep_req != PN_RL_SLEEP_NONE ? P4_ACK_SLEEP : P4_IDLE;
}

void p4_link_unsent(p4_link_t *l, p4_msg_t *m)
{
    if (l->out_epoch == l->epoch) {
        park_unpop(&l->first, &m->n);   /* 放进优先的那条，保证还是它先发 */
    } else if (m->n.cls == PARK_KEEP) {
        park_unpop(&l->q, &m->n);
    } else {
        l->q.drop(&m->n);               /* 发到一半 P4 重启了，旧的现状和数据都作废 */
    }
}

void p4_link_uncredit(p4_link_t *l, const pn_rl_credit_t *c)
{
    if (l->out_epoch == l->epoch) {
        p4_link_credit(l, c->conn, c->n, c->dropped);
    }
}

bool p4_link_slept(p4_link_t *l)
{
    if (l->sleep_req == PN_RL_SLEEP_NONE) {
        return false;
    }
    l->st = l->sleep_req == PN_RL_SLEEP_DEEP ? P4_DEEP : P4_LIGHT;
    l->sleep_req = PN_RL_SLEEP_NONE;
    l->calling = false;
    return true;
}

void p4_link_call_failed(p4_link_t *l)
{
    l->calling = false;
}
