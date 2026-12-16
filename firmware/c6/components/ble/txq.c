#include "txq.h"

#include <stddef.h>

bool txq_put(txq_t *q, txq_node_t *n, bool bulk)
{
    if (q->queued + q->inflight >= TXQ_SLOTS) {
        return false;
    }
    n->next = NULL;
    if (q->head[bulk] == NULL) {
        q->head[bulk] = n;
    } else {
        q->tail[bulk]->next = n;
    }
    q->tail[bulk] = n;
    q->queued++;
    return true;
}

txq_node_t *txq_peek(const txq_t *q)
{
    if (q->inflight >= TXQ_WINDOW) {
        return NULL;
    }
    return q->head[0] ? q->head[0] : q->head[1];
}

void txq_pop(txq_t *q, bool sent)
{
    const int c = q->head[0] ? 0 : 1;
    q->head[c] = q->head[c]->next;
    q->queued--;
    q->inflight += sent ? 1 : 0;
}

unsigned txq_done(txq_t *q, unsigned n)
{
    /* P4 重启清过账之后，旧帧的完成还会陆续到，不能多还 */
    const unsigned k = n < q->inflight ? n : q->inflight;
    q->inflight = (uint8_t)(q->inflight - k);
    return k;
}

unsigned txq_reset(txq_t *q, void (*drop)(txq_node_t *))
{
    const unsigned lost = q->queued + q->inflight;
    for (int c = 0; c < 2; c++) {
        while (q->head[c]) {
            txq_node_t *n = q->head[c];
            q->head[c] = n->next;
            drop(n);
        }
    }
    q->queued = 0;
    q->inflight = 0;
    return lost;
}
