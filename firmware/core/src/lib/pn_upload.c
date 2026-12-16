/*
 * pn_upload.c —— 用背夹自己的 Wi-Fi，把一段录音直接 PUT 到手机给的地址（upload_ticket）。手机可以锁屏。
 *
 *   - 地址只放内存，用完马上清零；不进日志、不进埋点、不写盘。
 *   - 先把整段读进内存再发，发的时候不占录音盘：录音盘线程不等网络，正在录的不受影响。
 *   - 传成了不等于手机有了：只推 upload_done，要等手机自己 rec_ack，这段声音才算能清。
 *   - 一次只传一段。失败不自己重试：地址可能已经用过了，由手机重新给一张。
 */
#define PN_TAG "upload"
#include "pn_reclib_i.h"
#include <string.h>
#include <stdio.h>

#define UP_MAX     8                                   /* 最多排几张 */
#define UP_HTTP_MS 20000                               /* 这么久一点进展都没有就放弃。待样机定 */
#define UP_AGAIN_MS 500                                /* 录音盘、网络线程忙时多久再试 */

typedef struct { char id[PN_S_ID]; uint16_t seg; int64_t expire; char url[1025], ctype[PN_S_NAME]; } ticket_t;
struct upload { reclib_t *l; ticket_t q[UP_MAX]; int n; bool busy; pn_timer_t t; };
typedef struct { struct upload *u; uint32_t gen; ticket_t k; char dir[PN_S_URL]; uint16_t want; uint8_t *buf; uint32_t n; int r /* 读盘、联网的结果 */, http /* 对方回的状态码 */; bool ran; } job_t;

static void up_next(struct upload *u);
static void up_fire(pn_core_t *c, void *a) { (void)c; up_next(a); }

static void shift(struct upload *u)
{
    u->n--;
    memmove(&u->q[0], &u->q[1], (size_t)u->n * sizeof u->q[0]);
    memset(&u->q[u->n], 0, sizeof u->q[0]);
    if (!u->n) pn_no_sleep(u->l->c, "upload", false);
}

static void tell(struct upload *u, const char *id, uint16_t seg, bool ok, int code)
{
    pn_p_upload_done_t d = { .seg = seg, .ok = ok, .code = code }; PN_COPY(d.id, id);
    PN_LOGI(u->l->c, "%s 第 %u 段直传%s（%d）", id, seg, ok ? "好了" : "没成", code);
    pn_push(u->l->c, pn_p_upload_done_enc(&d), PN_P_UPLOAD_DONE_FLAGS, NULL, NULL);
}

static void job_del(job_t *j) { pn_core_t *c = j->u->l->c; pn_del(c, j->buf); memset(&j->k, 0, sizeof j->k); pn_del(c, j); }
static void finish(void *v)
{
    job_t *j = v; struct upload *u = j->u;
    u->busy = false;
    if (j->gen == u->l->gen && u->n) { tell(u, j->k.id, j->k.seg, !j->r && j->http >= 200 && j->http <= 299, j->r ? j->r : j->http); shift(u); }
    job_del(j);
    up_next(u);
}

/* 读一段，顺便和段表里的 CRC 对一遍：坏的别传上去 */
static void read_work(void *v)
{
    job_t *j = v; const pn_port_t *p = pn_port(j->u->l->c); lib_segs_t *t = p->alloc(p->ctx, sizeof *t);
    j->ran = true;
    j->r = t ? w_read_segs(p, j->dir, j->want, false, t) : PN_E_NOMEM;
    if (!j->r) j->r = w_read_seg(p, j->dir, j->k.seg, &j->buf, &j->n);
    if (!j->r && (j->k.seg > t->n || t->s[j->k.seg - 1].bytes != j->n || t->s[j->k.seg - 1].crc32 != pn_crc32(0, j->buf, j->n))) j->r = PN_E_CRC;
    p->free(p->ctx, t);
}
static void put_work(void *v)
{
    job_t *j = v; const pn_port_t *p = pn_port(j->u->l->c); char h[PN_S_NAME + 20] = ""; pn_http_rsp_t a = { 0 };
    if (j->k.ctype[0]) snprintf(h, sizeof h, "Content-Type: %s\n", j->k.ctype);             /* 没说就不带：有的地址签名时没把它算进去，带了会被拒 */
    pn_http_req_t q = { .method = "PUT", .url = j->k.url, .headers = h[0] ? h : NULL, .body = j->buf, .body_len = j->n, .timeout_ms = UP_HTTP_MS };
    j->r = p->http(p->ctx, &q, &a);
    j->http = a.status;
    p->free(p->ctx, a.body);
}
static void read_done(void *v)
{
    job_t *j = v; struct upload *u = j->u; pn_core_t *c = u->l->c;
    if (j->ran && j->r) fsm_fault(c, j->r, FS_OP_READ);
    if (j->gen != u->l->gen || j->r) { finish(j); return; }
    int r = pn_job(c, PN_LANE_NET, put_work, finish, j);
    if (!r) return;
    u->busy = false; job_del(j);                       /* 没排上：过会儿从头来，占着内存等不划算 */
    pn_timer_start(c, &u->t, UP_AGAIN_MS, up_fire, u);
}

static void up_next(struct upload *u)
{
    reclib_t *l = u->l; pn_core_t *c = l->c;
    while (u->n && !u->busy && !l->off) {
        ticket_t *k = &u->q[0]; int64_t now = pn_epoch(c) / 1000; lib_rec_t *e = lib_find_e(l, k->id); int r = PN_OK;
        if (now && k->expire <= now) r = PN_E_TIMEOUT;                                       /* 排队时过期了 */
        else if (!e || e->del || !lib_has_audio(e)) r = PN_E_NOTFOUND;
        job_t *j = r ? NULL : pn_new(c, sizeof *j);
        if (j) {
            j->u = u; j->gen = l->gen; j->k = *k; j->r = PN_E_IO; j->want = e->r.segs;
            r = lib_path(j->dir, e) ? pn_sd_job(c, read_work, read_done, j) : PN_E_NOTFOUND;
            if (!r) { u->busy = true; return; }
            job_del(j);
        } else if (!r) r = PN_E_NOMEM;
        if (r == PN_E_AGAIN || r == PN_E_NOMEM) { pn_timer_start(c, &u->t, UP_AGAIN_MS, up_fire, u); return; }
        tell(u, k->id, k->seg, false, r); shift(u);
    }
}

static bool clean(const char *s) { for (; *s; s++) if ((uint8_t)*s <= ' ' || *s == 0x7F) return false; return true; }
static int op_ticket(pn_core_t *c, void *st, pn_rpc_t *r)
{
    reclib_t *l = st; struct upload *u = l->up; pn_q_upload_ticket_t *q = &l->q.tk; int i, x = PN_OK;
    const char *f = pn_q_upload_ticket_dec(r->req, q);
    if (!f && (strncmp(q->url, "https://", 8) || !q->url[8] || !clean(q->url))) f = "url";  /* 录音是隐私，不加密的地址不传 */
    if (!f) for (const char *s = q->ctype; *s; s++) if ((uint8_t)*s < ' ' || *s == 0x7F) f = "ctype";          /* 换行能夹带别的请求头 */
    lib_rec_t *e = f ? NULL : lib_find_e(l, q->id); int64_t now = pn_epoch(c) / 1000;
    if (f) { r->field = f; x = PN_E_ARG; }
    else if (!pn_set(c)->cloud_ok) { r->err = PN_ERR_DENIED; x = PN_E_STATE; }                                  /* 没同意录音上云 */
    else if (pn_batt_crit(c)) { r->err = PN_ERR_LOW_BATT; x = PN_E_STATE; }                                     /* 剩下的电只留给录音 */
    else if (!e || e->del || !lib_on_sd(e)) x = PN_E_NOTFOUND;
    else if (q->seg < 1 || q->seg > e->r.segs) { r->field = "seg"; x = PN_E_ARG; }
    else if (!lib_has_audio(e)) x = PN_E_NOTFOUND;
    else if (now && q->expire <= now) { r->err = PN_ERR_EXPIRED; x = PN_E_STATE; }
    else if (pn_net(c)->st != PNE_WIFI_ST_UP) x = PN_E_STATE;
    else if (fsm_why(c)) { r->err = fsm_wire(c); x = PN_E_STATE; }
    else {
        for (i = u->busy ? 1 : 0; i < u->n && (strcmp(u->q[i].id, q->id) || u->q[i].seg != q->seg); i++) { }    /* 同一段又给了一张：换成新的 */
        if (i >= UP_MAX) x = PN_E_AGAIN;
        else {
            ticket_t *k = &u->q[i];
            if (i == u->n && !u->n++) pn_no_sleep(c, "upload", true);
            PN_COPY(k->id, q->id); k->seg = q->seg; k->expire = q->expire; PN_COPY(k->url, q->url); PN_COPY(k->ctype, q->ctype);
        }
    }
    memset(q, 0, sizeof *q);
    if (!x) up_next(u);
    return x;
}

void up_init(reclib_t *l)
{
    if (!(l->up = pn_new(l->c, sizeof *l->up))) return;
    l->up->l = l;
    pn_rpc_on(l->c, PN_OP_UPLOAD_TICKET, op_ticket, l);
}
/* 还没开始的都不要了。正在传的那张停不下来，回来时 gen 对不上就丢掉 */
static void drop(struct upload *u, int keep) { while (u->n > keep) { u->n--; memset(&u->q[u->n], 0, sizeof u->q[0]); if (!u->n) pn_no_sleep(u->l->c, "upload", false); } }
void up_on_bus(reclib_t *l, const pn_bus_t *b)
{
    struct upload *u = l->up;
    if (!u) return;
    if (b->id == PN_BUS_POWER_OFF) { pn_timer_stop(l->c, &u->t); drop(u, 0); }
    if ((b->id == PN_BUS_SETTINGS && !pn_set(l->c)->cloud_ok) || (b->id == PN_BUS_BATT && pn_batt_crit(l->c))) while (u->n > (u->busy ? 1 : 0)) { tell(u, u->q[u->n - 1].id, u->q[u->n - 1].seg, false, PN_E_CANCELLED); drop(u, u->n - 1); }
    if (b->id == PN_BUS_FS) up_next(u);
}
void up_wipe(reclib_t *l) { if (l->up) { pn_timer_stop(l->c, &l->up->t); drop(l->up, 0); } }
