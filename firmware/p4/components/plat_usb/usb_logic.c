#include "usb_logic.h"
#include <string.h>

/* ---------- 发送队列 ---------- */

int usb_out_put(usb_out_t *o, uint8_t chan, const void *frame, size_t n)
{
    if (n > PN_OUTER_MAX) return PN_E_TOOBIG;
    if (!pn_outer_chan_ok(chan)) return PN_E_ARG;
    const size_t used = o->w - o->r, need = n + (PN_OUTER_BUF - PN_OUTER_MAX);
    if (o->cap - used < need) { o->want = true; return PN_E_AGAIN; }
    if (o->cap - o->w < need) { memmove(o->buf, o->buf + o->r, used); o->r = 0; o->w = used; }
    o->w += pn_usb_wrap(o->buf + o->w, o->cap - o->w, chan, frame, n);
    return PN_OK;
}

int usb_out_room(usb_out_t *o)
{
    const int k = (int)((o->cap - (o->w - o->r)) / PN_OUTER_BUF);
    if (!k) o->want = true;
    return k;
}

size_t usb_out_peek(const usb_out_t *o, const uint8_t **p) { *p = o->buf + o->r; return o->w - o->r; }

bool usb_out_eat(usb_out_t *o, size_t n)
{
    o->r += n;
    if (o->r == o->w) o->r = o->w = 0;
    if (!o->want || o->w - o->r > o->cap / 2) return false;
    o->want = false;
    return true;
}

void usb_out_clear(usb_out_t *o) { o->r = o->w = 0; o->want = false; }

/* ---------- 插拔 ---------- */

usb_plug_ev_t usb_plug_step(usb_plug_t *p, int64_t now, bool fresh, bool mounted, bool asleep)
{
    if (fresh || asleep != p->asleep) { p->asleep = asleep; p->since = now; }
    const bool was = p->on, held = was || fresh;
    const int64_t dt = now - p->since;
    p->on = mounted && (asleep ? held && dt < USB_GONE_MS : held || dt >= USB_SETTLE_MS);
    if (p->on != was) return p->on ? USB_PLUG_IN : USB_PLUG_OUT;
    return fresh && was ? USB_PLUG_SWAP : USB_PLUG_SAME;
}

/* ---------- 录音盘 ---------- */

void usb_disk_put(usb_disk_t *d, uint32_t sectors, int64_t now) { *d = (usb_disk_t){ .sectors = sectors, .fresh = true, .used_at = now }; }
void usb_disk_pull(usb_disk_t *d) { d->sectors = 0; }

usb_disk_st_t usb_disk_poll(usb_disk_t *d)
{
    if (!d->sectors) return USB_DISK_NONE;
    if (!d->fresh) return USB_DISK_OK;
    d->fresh = false;
    return USB_DISK_CHANGED;
}

bool usb_disk_read_ok(usb_disk_t *d, uint32_t lba, uint32_t n, int64_t now)
{
    if (!d->sectors || d->fresh || lba >= d->sectors || n > d->sectors - lba) return false;
    d->used_at = now;
    return true;
}

bool usb_disk_idle(const usb_disk_t *d, int64_t now) { return d->sectors && now - d->used_at >= USB_DISK_IDLE_MS; }

/* ---------- 回传测试 ---------- */

uint32_t usb_echo_check(const uint8_t *buf, size_t n, uint32_t at)
{
    uint32_t i = at % USB_ECHO_BLOCK, bad = 0;
    for (size_t k = 0; k < n; k++) {
        bad += buf[k] != (uint8_t)(i * 7 + (i >> 5));
        if (++i == USB_ECHO_BLOCK) i = 0;
    }
    return bad;
}
