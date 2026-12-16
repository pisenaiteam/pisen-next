/* pn_unframe.c —— 拆帧。见 pn_unframe.h。 */
#include "pn_unframe.h"
#include <string.h>

static void drop(pn_unframe_t *u, pn_uf_part_t *p)
{
    if (p->buf) u->port->free(u->port->ctx, p->buf);
    memset(p, 0, sizeof *p);
}

/* 同一条消息的片按顺序到。1 = 凑齐了。一帧不管弄丢了几样东西，bad 只加一 */
static int join(pn_unframe_t *u, pn_uf_part_t *p, pn_fhdr_t *h, const uint8_t *b, size_t n, size_t max, const uint8_t **out)
{
    bool lost = false;
    if (h->flags & PN_F_FIRST) {
        lost = p->buf != NULL;                                  /* 上一条没收完就来了新的 */
        drop(u, p);
        if (h->total && h->total <= max) {
            if ((h->flags & PN_F_LAST) && n == h->total) { u->bad += lost; *out = b; return 1; }      /* 最常见：一帧就装完，不用抄 */
            p->buf = u->port->alloc(u->port->ctx, h->total);
            p->total = h->total; p->seq = h->seq; p->flags = h->flags;
        }
    }
    if (!p->buf || p->seq != h->seq || p->total != h->total || p->got + n > p->total) { drop(u, p); u->bad++; return 0; }
    memcpy(p->buf + p->got, b, n);
    p->got = (uint16_t)(p->got + n);
    if (!(h->flags & PN_F_LAST)) { u->bad += lost; return 0; }
    if (p->got != p->total) { drop(u, p); u->bad++; return 0; }
    u->bad += lost;
    h->flags = (uint8_t)(p->flags | PN_F_LAST);
    *out = u->done = p->buf;
    memset(p, 0, sizeof *p);
    return 1;
}

static int find(pn_unframe_t *u, uint8_t id)
{
    int k = 0;
    for (int i = 0; i < PN_UF_STREAMS; i++) {
        if (u->v[i].on && u->v[i].id == id) return i;
        if (!u->v[i].on ? u->v[k].on : u->v[k].on && u->v[i].used < u->v[k].used) k = i;
    }
    drop(u, &u->v[k].p);
    memset(&u->v[k], 0, sizeof u->v[k]);
    u->v[k].on = true; u->v[k].id = id;
    return k;
}

int pn_unframe_push(pn_unframe_t *u, const uint8_t *f, size_t len, pn_fhdr_t *h, const uint8_t **body, uint16_t *n)
{
    if (u->done) { u->port->free(u->port->ctx, u->done); u->done = NULL; }
    if (!pn_fhdr_get(f, len, h)) { u->bad++; return 0; }
    const uint8_t *b = f + PN_FRAME_HDR; size_t k = len - PN_FRAME_HDR;
    if (h->magic == PN_MAGIC_FILE) { *body = b; *n = (uint16_t)k; return 1; }                         /* 文件块每帧自己带偏移，不用拼 */
    if (h->magic == PN_MAGIC_CTL) { *n = h->total; return join(u, &u->ctl, h, b, k, u->ctl_max, body); }
    int i = find(u, h->id);
    u->v[i].used = ++u->tick;
    if (!join(u, &u->v[i].p, h, b, k, u->voice_max, body)) return 0;
    *n = h->total;
    uint16_t d = (uint16_t)(h->seq - u->v[i].last);
    if (u->v[i].seen) {
        if (d == 0 || d >= 0x8000) { u->bad++; return 0; }                                            /* 重复的、迟到的 */
        u->lost += d - 1u;
    }
    u->v[i].seen = true; u->v[i].last = h->seq;
    return 1;
}

void pn_unframe_voice_new(pn_unframe_t *u, uint8_t id)
{
    for (int i = 0; i < PN_UF_STREAMS; i++) if (u->v[i].on && u->v[i].id == id) { drop(u, &u->v[i].p); memset(&u->v[i], 0, sizeof u->v[i]); }
}

void pn_unframe_reset(pn_unframe_t *u)
{
    drop(u, &u->ctl);
    for (int i = 0; i < PN_UF_STREAMS; i++) { drop(u, &u->v[i].p); memset(&u->v[i], 0, sizeof u->v[i]); }
    if (u->done) { u->port->free(u->port->ctx, u->done); u->done = NULL; }
    u->bad = u->lost = 0;
}
