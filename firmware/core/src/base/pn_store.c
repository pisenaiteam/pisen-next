/*
 * pn_store.c —— 小文件（待办、日程、设置…）的合并写盘。
 * 模块改了数据只管 pn_store_dirty；这里 800 ms 内合成一次，在 DATA 线程里写。
 */
#include "../pn_internal.h"
#include <string.h>

#define PN_TAG "store"
#define MAX_DOCS 24
#define DELAY_MS 800
#define RETRY_MS 5000

typedef struct { const char *name; pn_store_enc_fn enc; void *st; pn_timer_t t; bool dirty, busy; uint8_t fails; } doc_t;
typedef struct { pn_core_t *c; doc_t docs[MAX_DOCS]; int n; uint32_t gen; bool wiping; } store_t;
typedef struct { pn_core_t *c; store_t *s; int i; uint32_t gen; char *txt; int r; } job_t;

static store_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_store); }
static void arm(pn_core_t *c, doc_t *d, uint32_t ms);

static void path_of(char out[PN_S_URL], const char *name) { pn_fmt(out, PN_S_URL, "st/%s.json", name); }

static void work(void *arg)
{
    job_t *j = arg; char p[PN_S_URL];
    const pn_port_t *port = pn_port(j->c);
    path_of(p, j->s->docs[j->i].name);
    port->fs->mkdirs(port->ctx, PN_VOL_DATA, "st");             /* 第一次开机和清空之后都没有这个目录 */
    j->r = pn_safe_write(port, PN_VOL_DATA, p, j->txt, strlen(j->txt));
}

static void done(void *arg)
{
    job_t *j = arg; pn_core_t *c = j->c; doc_t *d = &j->s->docs[j->i];
    cJSON_free(j->txt);
    d->busy = false;
    if (j->gen == j->s->gen) {
        if (j->r) {
            if (d->fails < 255) d->fails++;
            PN_LOGE(c, "%s 没写进去（第 %d 次）：%s", d->name, d->fails, pn_err_name(j->r));
            d->dirty = true;
            arm(c, d, RETRY_MS);
        } else {
            d->fails = 0;
            if (d->dirty) arm(c, d, DELAY_MS);
        }
    }
    pn_del(c, j);
}

static void flush_doc(pn_core_t *c, void *arg)
{
    store_t *s = S(c); doc_t *d = arg;
    if (d->busy || !d->dirty || s->wiping) return;             /* 正在写：写完 done 里会再排 */
    cJSON *o = d->enc(c, d->st);
    char *txt = o ? cJSON_PrintUnformatted(o) : NULL;
    cJSON_Delete(o);
    job_t *j = txt ? pn_new(c, sizeof *j) : NULL;
    if (!j) { cJSON_free(txt); arm(c, d, RETRY_MS); return; }
    j->c = c; j->s = s; j->i = (int)(d - s->docs); j->gen = s->gen; j->txt = txt;
    d->dirty = false; d->busy = true;
    if (pn_job(c, PN_LANE_DATA, work, done, j)) {
        cJSON_free(txt); pn_del(c, j);
        d->busy = false; d->dirty = true;
        arm(c, d, RETRY_MS);
    }
}

static void arm(pn_core_t *c, doc_t *d, uint32_t ms) { if (!d->t.on) pn_timer_start(c, &d->t, ms, flush_doc, d); }

cJSON *pn_store_read(pn_core_t *c, const char *name)
{
    char p[PN_S_URL], *b; size_t n;
    path_of(p, name);
    int r = pn_safe_read(pn_port(c), PN_VOL_DATA, p, &b, &n);
    if (r) { if (r != PN_E_NOTFOUND) PN_LOGE(c, "%s 读不出来：%s", name, pn_err_name(r)); return NULL; }
    cJSON *o = cJSON_ParseWithLength(b, n);
    pn_del(c, b);
    if (!o) PN_LOGE(c, "%s 不是合法的 JSON", name);
    return o;
}

void pn_store_bind(pn_core_t *c, const char *name, pn_store_enc_fn enc, void *st)
{
    store_t *s = S(c);
    if (s->n >= MAX_DOCS) { PN_LOGE(c, "小文件登记满了：%s", name); return; }
    doc_t *d = &s->docs[s->n++];
    d->name = name; d->enc = enc; d->st = st;
}

void pn_store_dirty(pn_core_t *c, const char *name)
{
    store_t *s = S(c);
    for (int i = 0; i < s->n; i++) if (!strcmp(s->docs[i].name, name)) {
        s->docs[i].dirty = true;
        if (!s->docs[i].busy && !s->wiping) arm(c, &s->docs[i], DELAY_MS);
        return;
    }
    PN_LOGE(c, "没登记过的小文件：%s", name);
}

void pn_store_flush(pn_core_t *c)
{
    store_t *s = S(c);
    for (int i = 0; i < s->n; i++) { pn_timer_stop(c, &s->docs[i].t); flush_doc(c, &s->docs[i]); }
}

bool pn_store_idle(pn_core_t *c)
{
    store_t *s = S(c);
    if (s->wiping) return false;
    for (int i = 0; i < s->n; i++) if (s->docs[i].dirty || s->docs[i].busy) return false;
    return true;
}

static void wipe_work(void *arg) { job_t *j = arg; j->r = pn_port(j->c)->fs->rmtree(pn_port(j->c)->ctx, PN_VOL_DATA, "st"); if (j->r == PN_E_NOTFOUND) j->r = 0; }
static void wipe_done(void *arg)
{
    job_t *j = arg; pn_core_t *c = j->c;
    if (j->r) PN_LOGE(c, "小文件没删干净：%s", pn_err_name(j->r));
    j->s->wiping = false;
    for (int i = 0; i < j->s->n; i++) if (j->s->docs[i].dirty) arm(c, &j->s->docs[i], DELAY_MS);
    pn_del(c, j);
}

void pn_store_wipe(pn_core_t *c)
{
    store_t *s = S(c);
    s->gen++; s->wiping = true;                                /* 正在写的那份写完也会被后面这件活删掉：同一条线程按顺序做 */
    for (int i = 0; i < s->n; i++) { pn_timer_stop(c, &s->docs[i].t); s->docs[i].dirty = false; s->docs[i].fails = 0; }
    job_t *j = pn_new(c, sizeof *j);
    if (!j) { s->wiping = false; return; }
    j->c = c; j->s = s;
    if (pn_job(c, PN_LANE_DATA, wipe_work, wipe_done, j)) { pn_del(c, j); s->wiping = false; }
}

static int init(pn_core_t *c, void *st) { ((store_t *)st)->c = c; return PN_OK; }
static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b) { (void)st; if (b->id == PN_BUS_POWER_OFF) pn_store_flush(c); }

const pn_module_t pn_mod_store = { .name = "store", .state_size = sizeof(store_t), .init = init, .on_bus = on_bus };
