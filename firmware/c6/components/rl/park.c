#include "park.h"

#include <stddef.h>

void park_init(park_t *q, uint16_t max_n, uint32_t max_bytes, void (*drop)(park_node_t *))
{
    *q = (park_t){ .max_n = max_n, .max_bytes = max_bytes, .drop = drop };
}

static void account(park_t *q, const park_node_t *n, int sign)
{
    q->n = (uint16_t)(q->n + sign);
    q->bytes = sign > 0 ? q->bytes + n->bytes : q->bytes - n->bytes;
    q->wakes = (uint16_t)(q->wakes + (n->wake ? sign : 0));
}

static void unlink_drop(park_t *q, park_node_t *prev, park_node_t *n)
{
    if (prev) {
        prev->next = n->next;
    } else {
        q->head = n->next;
    }
    if (q->tail == n) {
        q->tail = prev;
    }
    account(q, n, -1);
    q->drop(n);
}

static bool drop_oldest_notif(park_t *q)
{
    park_node_t *prev = NULL;
    for (park_node_t *n = q->head; n; prev = n, n = n->next) {
        if (n->cls == PARK_NOTIF) {
            unlink_drop(q, prev, n);
            q->dropped++;
            return true;
        }
    }
    return false;
}

bool park_put(park_t *q, park_node_t *n)
{
    while (q->n >= q->max_n || q->bytes + n->bytes > q->max_bytes) {
        if (drop_oldest_notif(q)) {
            continue;
        }
        if (n->cls < PARK_KEEP) {
            q->dropped++;
            return false;
        }
        /* 一定要收的也有个头：堆到两倍，说明 P4 早就没反应了，只留最近的 */
        if (q->n < 2 * q->max_n) {
            break;
        }
        q->lost_state |= q->head->cls == PARK_STATE;
        unlink_drop(q, NULL, q->head);
        q->dropped++;
    }
    n->next = NULL;
    if (q->tail) {
        q->tail->next = n;
    } else {
        q->head = n;
    }
    q->tail = n;
    account(q, n, 1);
    return true;
}

park_node_t *park_pop(park_t *q)
{
    park_node_t *n = q->head;
    if (n) {
        q->head = n->next;
        if (q->head == NULL) {
            q->tail = NULL;
        }
        account(q, n, -1);
    }
    return n;
}

void park_unpop(park_t *q, park_node_t *n)
{
    n->next = q->head;
    q->head = n;
    if (q->tail == NULL) {
        q->tail = n;
    }
    account(q, n, 1);
}

void park_purge(park_t *q, bool (*stale)(const park_node_t *n, void *ctx), void *ctx)
{
    park_node_t *prev = NULL;
    for (park_node_t *n = q->head; n;) {
        park_node_t *next = n->next;
        if (stale(n, ctx)) {
            unlink_drop(q, prev, n);
        } else {
            prev = n;
        }
        n = next;
    }
}
