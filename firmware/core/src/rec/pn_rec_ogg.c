/* pn_rec_ogg.c —— 见 pn_rec_ogg.h。 */
#include "pn_rec_ogg.h"
#include <string.h>

#define HDR      27                    /* 页头固定部分 */
#define SEGS_MAX 255
#define F_CONT   1
#define F_BOS    2
#define F_EOS    4

static void le32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

uint32_t pn_rec_ogg_crc(uint32_t crc, const void *buf, size_t n)
{
    static const uint32_t t[16] = {    /* 多项式 0x04C11DB7，一次走 4 位：表小，3 KB 一页也只要几十微秒 */
        0x00000000, 0x04C11DB7, 0x09823B6E, 0x0D4326D9, 0x130476DC, 0x17C56B6B, 0x1A864DB2, 0x1E475005,
        0x2608EDB8, 0x22C9F00F, 0x2F8AD6D6, 0x2B4BCB61, 0x350C9B64, 0x31CD86D3, 0x3C8EA00A, 0x384FBDBD,
    };
    const uint8_t *p = buf;
    while (n--) {
        crc = crc << 4 ^ t[(crc >> 28 ^ *p >> 4) & 15];
        crc = crc << 4 ^ t[(crc >> 28 ^ *p++) & 15];
    }
    return crc;
}

/* 填页头、算校验。分段表和正文已经放好 */
static void seal_page(uint8_t *d, uint8_t flags, uint64_t granule, uint32_t serial, uint32_t seq, uint32_t segs, uint32_t len)
{
    memcpy(d, "OggS", 4);
    d[4] = 0;
    d[5] = flags;
    le32(d + 6, (uint32_t)granule); le32(d + 10, (uint32_t)(granule >> 32));
    le32(d + 14, serial);
    le32(d + 18, seq);
    le32(d + 22, 0);                   /* 算的时候这里必须是 0 */
    d[26] = (uint8_t)segs;
    le32(d + 22, pn_rec_ogg_crc(0, d, HDR + segs + len));
}

void pn_rec_ogg_begin(pn_rec_ogg_t *o, uint32_t serial, int frame_ms, int per_page, void *body, uint32_t cap)
{
    memset(o, 0, sizeof *o);
    o->serial = serial;
    o->granule = PN_REC_OGG_PRE_SKIP;
    o->spp = (uint32_t)frame_ms * 48;
    o->per_page = per_page < 1 ? 1 : per_page > PN_REC_OGG_PAGE_PKTS ? PN_REC_OGG_PAGE_PKTS : per_page;
    o->body = body; o->cap = cap;
}

size_t pn_rec_ogg_head(pn_rec_ogg_t *o, const char *vendor, uint8_t out[PN_REC_OGG_HEAD_MAX])
{
    uint8_t *b = out + HDR + 1;
    memcpy(b, "OpusHead", 8);
    b[8] = 1;                          /* 版本 */
    b[9] = 1;                          /* 单声道 */
    b[10] = PN_REC_OGG_PRE_SKIP & 0xFF; b[11] = PN_REC_OGG_PRE_SKIP >> 8;
    le32(b + 12, PN_REC_OGG_RATE);
    b[16] = b[17] = 0;                 /* 不加增益 */
    b[18] = 0;                         /* 声道映射 0：单声道或立体声 */
    out[HDR] = 19;
    seal_page(out, F_BOS, 0, o->serial, o->seq++, 1, 19);
    size_t at = HDR + 1 + 19;

    size_t v = strlen(vendor);
    if (v > 64) v = 64;
    uint8_t *d = out + at;
    b = d + HDR + 1;
    memcpy(b, "OpusTags", 8);
    le32(b + 8, (uint32_t)v);
    memcpy(b + 12, vendor, v);
    le32(b + 12 + v, 0);               /* 没有别的标签：标题这些不写进声音文件 */
    d[HDR] = (uint8_t)(16 + v);
    seal_page(d, 0, 0, o->serial, o->seq++, 1, (uint32_t)(16 + v));
    return at + HDR + 1 + 16 + v;
}

bool pn_rec_ogg_fits(const pn_rec_ogg_t *o, size_t n)
{
    return !n || (o->n < o->per_page && o->segs + n / 255 + 1 <= SEGS_MAX && o->len + n <= o->cap);
}

void pn_rec_ogg_add(pn_rec_ogg_t *o, const void *pkt, size_t n)
{
    if (!n || !pn_rec_ogg_fits(o, n)) return;
    memcpy(o->body + o->len, pkt, n);
    o->lens[o->n++] = (uint16_t)n;
    o->len += (uint32_t)n;
    o->segs += (uint32_t)(n / 255 + 1);
}

size_t pn_rec_ogg_page_size(const pn_rec_ogg_t *o, int n)
{
    size_t s = HDR;
    for (int i = 0; i < n && i < o->n; i++) s += (size_t)o->lens[i] + o->lens[i] / 255u + 1;
    return s;
}

size_t pn_rec_ogg_page(pn_rec_ogg_t *o, int n, bool eos, uint8_t *out)
{
    if (n > o->n) n = o->n;
    uint32_t segs = 0, len = 0;
    for (int i = 0; i < n; i++) {
        uint32_t k = o->lens[i];
        len += k;
        for (; k >= 255; k -= 255) out[HDR + segs++] = 255;
        out[HDR + segs++] = (uint8_t)k;        /* 正好是 255 的倍数时补一个 0，不然拆的一方以为没说完 */
    }
    memcpy(out + HDR + segs, o->body, len);
    o->granule += (uint64_t)n * o->spp;
    seal_page(out, eos ? F_EOS : 0, o->granule, o->serial, o->seq++, segs, len);
    o->n -= n; o->segs -= segs; o->len -= len;
    if (o->n) {
        memmove(o->body, o->body + len, o->len);
        memmove(o->lens, o->lens + n, (size_t)o->n * sizeof o->lens[0]);
    }
    return HDR + segs + len;
}

int pn_rec_ogg_parse(const uint8_t *d, size_t n, pn_rec_ogg_pg_t *p)
{
    static const uint8_t zero[4] = { 0 };
    if (n < HDR) return 0;
    if (memcmp(d, "OggS", 4) || d[4]) return -1;
    const uint32_t segs = d[26];
    if (n < HDR + segs) return 0;
    memset(p, 0, sizeof *p);
    p->hlen = HDR + segs;
    for (uint32_t i = 0; i < segs; i++) { p->blen += d[HDR + i]; if (d[HDR + i] < 255) p->pkts++; }
    p->open = segs && d[HDR + segs - 1] == 255;
    if (n < p->hlen + p->blen) return 0;
    uint32_t c = pn_rec_ogg_crc(0, d, 22);
    c = pn_rec_ogg_crc(c, zero, 4);
    c = pn_rec_ogg_crc(c, d + 26, p->hlen + p->blen - 26);
    if (c != rd32(d + 22)) return -1;
    p->flags = d[5];
    p->granule = rd32(d + 6) | (uint64_t)rd32(d + 10) << 32;
    p->serial = rd32(d + 14);
    p->seq = rd32(d + 18);
    return 1;
}

void pn_rec_ogg_scan(const uint8_t *d, size_t n, uint32_t serial, int frame_ms, pn_rec_ogg_scan_t *s)
{
    static const char *const magic[2] = { "OpusHead", "OpusTags" };
    const uint64_t spp = (uint64_t)frame_ms * 48;
    pn_rec_ogg_pg_t p;
    uint32_t at = 0;
    memset(s, 0, sizeof *s);
    for (uint32_t seq = 0; pn_rec_ogg_parse(d + at, n - at, &p) == 1; seq++) {
        if (p.serial != serial || p.seq != seq || p.open || (p.flags & F_CONT) || !!(p.flags & F_BOS) != !seq) break;
        if (seq < 2) {
            if (p.blen < 16 || memcmp(d + at + p.hlen, magic[seq], 8)) break;
        } else {
            if (!p.pkts || p.granule != PN_REC_OGG_PRE_SKIP + (s->pkts + (uint64_t)p.pkts) * spp) break;
            s->pkts += (uint32_t)p.pkts;
            s->last = at;
            s->good = at + p.hlen + p.blen;
        }
        at += p.hlen + p.blen;
        if (p.flags & F_EOS) { s->eos = s->pkts > 0; break; }
    }
}

void pn_rec_ogg_set_eos(uint8_t *page)
{
    uint32_t segs = page[26], len = 0;
    for (uint32_t i = 0; i < segs; i++) len += page[HDR + i];
    page[5] |= F_EOS;
    le32(page + 22, 0);
    le32(page + 22, pn_rec_ogg_crc(0, page, HDR + segs + len));
}
