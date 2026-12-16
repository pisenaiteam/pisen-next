/*
 * pn_kvq.c —— 小数据（P4 = NVS）排队写。
 * 绑定信息、清空进度这些写丢一次就会出大事：线程忙时留着，过会儿再派；先后也不能乱。
 */
#include "pn_link_i.h"
#include <string.h>

#define PN_TAG "kv"
#define RETRY_MS 200

typedef struct pn_kvw { struct pn_kvw *next; pn_core_t *c; const pn_port_t *p; pn_kv_fn fn; void *arg; int err; size_t n; char key[16]; uint8_t d[]; } kvw_t;

static void go(pn_core_t *c, void *arg);

static void work(void *arg)
{
    kvw_t *w = arg; const pn_kv_port_t *kv = w->p->kv;
    w->err = w->n ? kv->set(w->p->ctx, w->key, w->d, w->n) : kv->del(w->p->ctx, w->key);
    if (!w->n && w->err == PN_E_NOTFOUND) w->err = PN_OK;
}

static void done(void *arg)
{
    kvw_t *w = arg; pn_core_t *c = w->c; pn_kvq_t *q = pn_conn_kvq(c);
    q->busy = false;
    q->head = w->next;
    if (!q->head) q->tail = NULL;
    if (w->err) PN_LOGE(c, "%s 没写进去：%s", w->key, pn_err_name(w->err));
    if (w->fn) w->fn(c, w->arg, w->err);
    memset(w->d, 0, w->n);
    pn_del(c, w);
    if (q->head) { go(c, NULL); return; }
    q->held = false;
    pn_settling(c, "kv", false);
}

static void go(pn_core_t *c, void *arg)
{
    pn_kvq_t *q = pn_conn_kvq(c);
    if (q->busy || !q->head) return;
    q->busy = pn_job(c, PN_LANE_DATA, work, done, q->head) == PN_OK;
    if (!q->busy) pn_timer_start(c, &q->t, RETRY_MS, go, NULL);
}

int pn_kv_put(pn_core_t *c, const char *key, const void *buf, size_t n, pn_kv_fn fn, void *arg)
{
    pn_kvq_t *q = pn_conn_kvq(c);
    kvw_t *w = pn_new(c, sizeof *w + n);
    if (!w) return PN_E_NOMEM;
    w->c = c; w->p = pn_port(c); w->fn = fn; w->arg = arg; w->n = n;
    PN_COPY(w->key, key);
    if (n) memcpy(w->d, buf, n);
    if (!q->held) { q->held = true; pn_settling(c, "kv", true); }
    if (q->tail) q->tail->next = w; else q->head = w;
    q->tail = w;
    go(c, NULL);
    return PN_OK;
}
