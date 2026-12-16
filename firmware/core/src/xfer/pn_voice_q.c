/*
 * pn_voice_q.c —— 见 pn_voice_q.h。
 *
 * 文件（片内闪存 ai/N.opus）：「PNV1」、每包多少毫秒（1 字节）、0（1 字节）、包数（2 字节小端），后面一包挨一包。
 * 整份的长度和 CRC-32 在 pn_safe_write 加的头里，读的时候它先验过，这里只查一包一包拆得开。
 */
#include "pn_voice_q.h"
#include <string.h>

#define CAP_MIN  32768u                                                /* 说一句一般三五秒、十几 KB */
#define CAP_MAX  262144u                                               /* 60 秒 24 kbps 约 182 KB */
#define HEAD     8
static const char MAGIC[4] = { 'P', 'N', 'V', '1' };

static void put_at(vq_t *q, uint32_t at, const uint8_t *d, uint32_t n)
{
    const uint32_t i = at % q->cap, a = PN_MIN(n, q->cap - i);
    memcpy(q->buf + i, d, a);
    memcpy(q->buf, d + a, n - a);
}
static void get_at(const vq_t *q, uint32_t at, uint8_t *d, uint32_t n)
{
    const uint32_t i = at % q->cap, a = PN_MIN(n, q->cap - i);
    memcpy(d, q->buf + i, a);
    memcpy(d + a, q->buf, n - a);
}
static uint16_t len_at(const vq_t *q, uint32_t at) { uint8_t b[2]; get_at(q, at, b, 2); return (uint16_t)(b[0] | b[1] << 8); }

static bool grow(const pn_port_t *p, vq_t *q)
{
    vq_t b = *q;
    b.cap = q->cap ? q->cap * 2 : CAP_MIN;
    if (b.cap > CAP_MAX || !(b.buf = p->alloc(p->ctx, b.cap))) return false;
    for (uint32_t at = q->tail, k; at != q->head; at += k) {
        k = PN_MIN(q->head - at, q->cap - at % q->cap);
        put_at(&b, at, q->buf + at % q->cap, k);
    }
    if (q->buf) p->free(p->ctx, q->buf);
    *q = b;
    return true;
}

/* 丢最旧的一包 */
static void shed(vq_t *q)
{
    const uint32_t k = 2u + len_at(q, q->tail);
    if (q->cur == q->tail) { q->cur += k; q->left--; q->lost++; q->cut = 0; }
    q->tail += k; q->n--;
}

bool vq_put(const pn_port_t *p, vq_t *q, const uint8_t *d, uint16_t n)
{
    if (!n || n > VQ_PKT_MAX) return false;
    if (q->n >= VQ_PKTS) shed(q);
    while (q->head - q->tail + 2 + n > q->cap) if (!grow(p, q)) { if (!q->n) return false; shed(q); }
    const uint8_t h[2] = { (uint8_t)n, (uint8_t)(n >> 8) };
    put_at(q, q->head, h, 2);
    put_at(q, q->head + 2, d, n);
    q->head += 2u + n; q->n++; q->left++;
    return true;
}

int vq_peek(const vq_t *q, uint8_t out[VQ_PKT_MAX])
{
    if (!q->left) return 0;
    const uint16_t n = len_at(q, q->cur);
    get_at(q, q->cur + 2, out, n);
    return n;
}

void vq_next(vq_t *q, bool keep)
{
    q->cur += 2u + len_at(q, q->cur);
    q->left--; q->cut = 0;
    if (!keep) { q->tail = q->cur; q->n = q->left; }
}

void vq_rewind(vq_t *q) { q->cur = q->tail; q->left = q->n; q->cut = 0; }
void vq_free(const pn_port_t *p, vq_t *q) { if (q->buf) p->free(p->ctx, q->buf); memset(q, 0, sizeof *q); }

int vq_save(const pn_port_t *p, const vq_t *q, const char *path)
{
    const uint32_t n = q->head - q->tail;
    uint8_t *b = p->alloc(p->ctx, HEAD + n);
    if (!b) return PN_E_NOMEM;
    memcpy(b, MAGIC, 4);
    b[4] = PN_LIM_OPUS_FRAME_MS; b[5] = 0; b[6] = (uint8_t)q->n; b[7] = (uint8_t)(q->n >> 8);
    get_at(q, q->tail, b + HEAD, n);
    int r = pn_safe_write(p, PN_VOL_DATA, path, b, HEAD + n);
    p->free(p->ctx, b);
    return r;
}

int vq_load(const pn_port_t *p, vq_t *q, const char *path)
{
    char *t = NULL; size_t n = 0;
    int r = pn_safe_read(p, PN_VOL_DATA, path, &t, &n);
    if (r) return r;
    const uint8_t *b = (const uint8_t *)t;
    if (n < HEAD || memcmp(b, MAGIC, 4) || b[4] != PN_LIM_OPUS_FRAME_MS) r = PN_E_CRC;
    for (size_t at = HEAD; !r && at < n; ) {
        const size_t k = n - at < 2 ? 0 : (size_t)(b[at] | b[at + 1] << 8);
        if (!k || k > VQ_PKT_MAX || k > n - at - 2) r = PN_E_CRC;
        else if (!vq_put(p, q, b + at + 2, (uint16_t)k)) r = PN_E_NOMEM;
        at += 2 + k;
    }
    if (!r && (!q->n || q->lost || q->n != (uint32_t)(b[6] | b[7] << 8))) r = PN_E_CRC;
    p->free(p->ctx, t);
    return r;
}
