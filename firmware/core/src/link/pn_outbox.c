/*
 * pn_outbox.c —— 发件箱：断线时留着、连上后补发的推送（docs/02 第 3 节）。
 *
 * keep 的推送不管连没连着都先进这里，一条一条发，手机确认了才拿走：顺序不会乱，断电也不会丢。
 * 存盘的是 st/outbox.json = {"it":[推送原文, …]}。手机按 op_id、id+rev 去重，所以断电后多发一遍没有关系。
 */
#include "pn_rpc_i.h"
#include <string.h>

#define PN_TAG "outbox"
#define DOC "outbox"
#define STATE_MS 3000           /* 会话开始后等 state 先推出去（docs/02 §4 的顺序）。迟迟没人推也不能一直等 */
#define RETRY_MS 500            /* 等确认的位子满了，隔多久再试 */

static void go(pn_core_t *c, pn_outbox_t *b);
static bool is_todo(const char *type) { return !strcmp(type, "todo_op") || !strcmp(type, "mtodo_add"); }

static void take(pn_core_t *c, pn_outbox_t *b, int i, int err)
{
    pn_boxit_t it = b->it[i];
    b->bytes -= it.n; b->n--;
    memmove(&b->it[i], &b->it[i + 1], (size_t)(b->n - i) * sizeof it);
    cJSON_free(it.txt);
    pn_store_dirty(c, DOC);
    if (it.cb) it.cb(c, it.arg, err);                            /* 里面可能又推一条，所以放最后 */
}

static void result(pn_core_t *c, void *arg, int err)
{
    pn_outbox_t *b = pn_rpc_box(c); int i = 0;
    b->busy = false;
    while (i < b->n && b->it[i].id != (uint32_t)(uintptr_t)arg) i++;
    if (i == b->n) return;                                       /* 等的时候清空了 */
    if (err == PN_E_TIMEOUT) b->stuck = true;
    else if (err != PN_E_LINK) { b->sent++; take(c, b, i, err); }       /* 手机说不行的也拿走：再发不会变好，还堵着后面的（docs/02 §3） */
    go(c, b);
}

static void again(pn_core_t *c, void *arg) { pn_outbox_t *b = arg; b->ready = true; go(c, b); }

static void go(pn_core_t *c, pn_outbox_t *b)
{
    int to = pn_sess_conn(c);
    if (!b->ready || b->busy || b->stuck || to < 0) return;
    if (!b->n) {
        if (!b->told) pn_trace(c, PN_T_SESS_OUTBOX, true, b->sent, 0);
        b->told = true;
        return;
    }
    b->busy = true;
    if (!pn_rpc_track(c, (uint8_t)to, b->it[0].txt, b->it[0].n, result, (void *)(uintptr_t)b->it[0].id)) return;
    b->busy = false;
    pn_timer_start(c, &b->t, RETRY_MS, again, b);
}

/* 腾一个位子：先丢最旧的、不是待办的。正在等确认的第一条不动 */
static bool evict(pn_core_t *c, pn_outbox_t *b, bool todo)
{
    int k = -1;
    for (int i = b->busy; i < b->n && k < 0; i++) if (!b->it[i].todo) k = i;
    if (k < 0 && todo && b->n > b->busy) k = b->busy;            /* 全是待办：留新的，丢最旧的 */
    if (k < 0) return false;
    PN_LOGW(c, "发件箱满了（%d 条 %u 字节），丢掉第 %d 条", b->n, (unsigned)b->bytes, k);
    take(c, b, k, PN_E_NOSPACE);
    return true;
}

int pn_box_put(pn_core_t *c, const char *type, const char *txt, size_t n, pn_push_cb_t cb, void *arg)
{
    pn_outbox_t *b = pn_rpc_box(c); bool todo = is_todo(type);
    if (!pn_bound(c) || pn_wiping(c)) return PN_E_LINK;          /* 没有主人，不知道该补发给谁 */
    while (b->n >= PN_BOX_MAX || b->bytes + n > PN_BOX_BYTES) if (!evict(c, b, todo)) return PN_E_NOSPACE;
    char *t = cJSON_malloc(n + 1);
    if (!t) return PN_E_NOMEM;
    memcpy(t, txt, n); t[n] = 0;
    b->it[b->n++] = (pn_boxit_t){ .id = ++b->next, .txt = t, .n = (uint16_t)n, .todo = todo, .cb = cb, .arg = arg };
    b->bytes += (uint32_t)n;
    pn_store_dirty(c, DOC);
    go(c, b);
    return PN_OK;
}

int pn_outbox_count(pn_core_t *c) { return pn_rpc_box(c)->n; }

void pn_box_session(pn_core_t *c, bool on)
{
    pn_outbox_t *b = pn_rpc_box(c);
    b->ready = b->stuck = b->told = false; b->sent = 0;
    if (on) pn_timer_start(c, &b->t, STATE_MS, again, b); else pn_timer_stop(c, &b->t);
}

void pn_box_open(pn_core_t *c)
{
    pn_outbox_t *b = pn_rpc_box(c);
    if (b->ready) return;
    pn_timer_stop(c, &b->t);
    again(c, b);
}

void pn_box_heard(pn_core_t *c) { pn_outbox_t *b = pn_rpc_box(c); if (b->stuck) { b->stuck = false; go(c, b); } }

void pn_box_wipe(pn_core_t *c)
{
    pn_outbox_t *b = pn_rpc_box(c);
    pn_timer_stop(c, &b->t);
    b->ready = false;
    while (b->n) {                                               /* 不走 take：清空时不许再写盘 */
        pn_boxit_t it = b->it[--b->n];
        cJSON_free(it.txt);
        if (it.cb) it.cb(c, it.arg, PN_E_CANCELLED);
    }
    b->bytes = 0;
}

static cJSON *enc(pn_core_t *c, void *st)
{
    (void)c;
    pn_outbox_t *b = st; cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "it");
    for (int i = 0; i < b->n; i++) cJSON_AddItemToArray(a, cJSON_CreateRaw(b->it[i].txt));
    return o;
}

void pn_box_init(pn_core_t *c)
{
    pn_outbox_t *b = pn_rpc_box(c);
    pn_store_bind(c, DOC, enc, b);
    cJSON *o = pn_store_read(c, DOC), *i;
    cJSON_ArrayForEach(i, cJSON_GetObjectItemCaseSensitive(o, "it")) {
        const char *type = pn_js(i, "type", NULL); char *t = type ? cJSON_PrintUnformatted(i) : NULL;
        size_t n = t ? strlen(t) : 0;
        if (!t || b->n >= PN_BOX_MAX || n > PN_LIM_CTL_MAX) { cJSON_free(t); continue; }
        b->it[b->n++] = (pn_boxit_t){ .id = ++b->next, .txt = t, .n = (uint16_t)n, .todo = is_todo(type) };
        b->bytes += (uint32_t)n;
    }
    cJSON_Delete(o);
    if (b->n) PN_LOGI(c, "上次有 %d 条没发出去，连上后补发", b->n);
}
