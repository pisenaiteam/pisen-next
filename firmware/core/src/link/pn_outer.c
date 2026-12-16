/* pn_outer.c —— TCP、USB 的外层。见 pn_outer.h。 */
#include "pn_outer.h"
#include "../base/pn_base.h"
#include <string.h>

#define SYNC 0x7E

bool pn_outer_chan_ok(uint8_t c)
{
    return (c >= PN_CH_DEV_INFO && c <= PN_CH_BIND_STATE) || (c >= PN_CH_CTL_RX && c <= PN_CH_BULK_TX) || c == PN_CH_LINK;
}

size_t pn_tcp_wrap(uint8_t *o, size_t cap, uint8_t chan, const void *f, size_t n)
{
    if (!pn_outer_chan_ok(chan) || n > PN_OUTER_MAX || cap < n + 3) return 0;
    o[0] = chan; o[1] = (uint8_t)n; o[2] = (uint8_t)(n >> 8);
    if (n) memcpy(o + 3, f, n);
    return n + 3;
}

size_t pn_usb_wrap(uint8_t *o, size_t cap, uint8_t chan, const void *f, size_t n)
{
    if (cap < 6 || !pn_tcp_wrap(o + 1, cap - 3, chan, f, n)) return 0;
    o[0] = SYNC;
    uint16_t crc = pn_crc16(o + 1, n + 3);
    o[n + 4] = (uint8_t)crc; o[n + 5] = (uint8_t)(crc >> 8);
    return n + 6;
}

/* 把没用掉的挪到最前面，再尽量多装。返回装了几个字节 */
static size_t take(pn_outer_t *o, const uint8_t *d, size_t n)
{
    if (o->r) { memmove(o->buf, o->buf + o->r, o->w - o->r); o->w -= o->r; o->r = 0; }
    size_t k = PN_MIN(n, PN_OUTER_BUF - o->w);
    memcpy(o->buf + o->w, d, k); o->w += k;
    return k;
}

int pn_tcp_feed(pn_outer_t *o, const uint8_t *d, size_t n, pn_outer_fn fn, void *u)
{
    while (n) {
        size_t k = take(o, d, n);
        d += k; n -= k;
        while (o->w - o->r >= 3) {
            const uint8_t *p = o->buf + o->r;
            size_t len = p[1] | (size_t)p[2] << 8;
            if (!pn_outer_chan_ok(p[0]) || len > PN_OUTER_MAX) { o->bad++; return PN_E_ARG; }
            if (o->w - o->r < 3 + len) break;
            o->r += 3 + len;
            fn(u, p[0], p + 3, len);
        }
    }
    return PN_OK;
}

static void drop(pn_outer_t *o) { o->r++; o->bad++; o->skipped++; }

static void scan(pn_outer_t *o, pn_outer_fn fn, void *u)
{
    for (;;) {
        while (o->r < o->w && o->buf[o->r] != SYNC) { o->r++; o->skipped++; }
        const uint8_t *p = o->buf + o->r; size_t have = o->w - o->r;
        if (have >= 2 && !pn_outer_chan_ok(p[1])) { drop(o); continue; }
        if (have < 4) return;
        size_t len = p[2] | (size_t)p[3] << 8;
        if (len > PN_OUTER_MAX) { drop(o); continue; }
        if (have < len + 6) return;
        if (pn_crc16(p + 1, len + 3) != (p[len + 4] | p[len + 5] << 8)) { drop(o); continue; }
        o->r += len + 6;
        fn(u, p[1], p + 4, len);
    }
}

void pn_usb_feed(pn_outer_t *o, const uint8_t *d, size_t n, pn_outer_fn fn, void *u)
{
    while (n) {
        size_t k = take(o, d, n);
        d += k; n -= k;
        scan(o, fn, u);
    }
}

void pn_usb_idle(pn_outer_t *o, pn_outer_fn fn, void *u)
{
    while (o->r < o->w) { drop(o); scan(o, fn, u); }
}
