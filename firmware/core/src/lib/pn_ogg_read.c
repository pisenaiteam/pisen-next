/*
 * pn_ogg_read.c —— 从一段 Ogg Opus 里一包一包地取声音。段是背夹自己封的（pn_ogg.c），只读需要的那部分规范：
 * 一个流、包可以跨页。读到坏页就停，前面的照样算数（断电恢复出来的段尾巴常常是坏的）。
 * 样本：protocol/fixtures/ogg.json。
 */
#include "pn_lib_i.h"
#include <string.h>

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* Ogg 的 CRC：多项式 0x04C11DB7，不反射，初值 0。校验字段自己当 0 算 */
static uint32_t ogg_crc(const uint8_t *d, uint32_t n)
{
    static uint32_t T[16]; uint32_t c = 0;
    if (!T[1]) for (uint32_t i = 0; i < 16; i++) { uint32_t r = i << 28; for (int k = 0; k < 4; k++) r = r & 0x80000000u ? r << 1 ^ 0x04C11DB7u : r << 1; T[i] = r; }
    for (uint32_t i = 0; i < n; i++) { uint8_t b = i >= 22 && i < 26 ? 0 : d[i]; c = c << 4 ^ T[(c >> 28 ^ b >> 4) & 15]; c = c << 4 ^ T[(c >> 28 ^ (b & 15)) & 15]; }
    return c;
}

void ogg_open(ogg_rd_t *o, const void *d, uint32_t n) { memset(o, 0, sizeof *o); o->d = d; o->n = n; }

/* 翻到下一页。返回 false = 没有了或者坏了 */
static bool page(ogg_rd_t *o)
{
    uint32_t left = o->n - o->at, body = 0;
    if (o->bad || left < 27) return false;
    const uint8_t *p = o->d + o->at;
    if (memcmp(p, "OggS", 4) || p[4] || left < 27u + p[26]) { o->bad = true; return false; }
    for (int i = 0; i < p[26]; i++) body += p[27 + i];
    uint32_t all = 27u + p[26] + body;
    if (left < all || ogg_crc(p, all) != rd32(p + 22) || (o->begun && rd32(p + 14) != o->serial)) { o->bad = true; return false; }
    o->serial = rd32(p + 14); o->begun = true;
    o->lace = p + 27; o->seg_n = p[26]; o->seg_i = 0; o->body = o->at + 27u + p[26]; o->at += all;
    return true;
}

int ogg_next(ogg_rd_t *o, uint8_t *buf, uint32_t cap)
{
    for (;;) {
        uint32_t n = 0; bool full = false, big = false;
        while (!full) {
            if (o->seg_i >= o->seg_n) { if (!page(o)) return 0; continue; }     /* 包没完就到头了：扔掉半包 */
            uint8_t k = o->lace[o->seg_i++];
            if (n + k > cap) big = true; else memcpy(buf + n, o->d + o->body, k);
            o->body += k; n += k; full = k < 255;
        }
        if (!n || big || (n >= 8 && (!memcmp(buf, "OpusHead", 8) || !memcmp(buf, "OpusTags", 8)))) continue;
        return (int)n;
    }
}

uint32_t ogg_pkt_ms(const uint8_t *p, int n)
{
    static const uint8_t SILK[] = { 10, 20, 40, 60 };
    if (n < 1) return 0;
    int cfg = p[0] >> 3, code = p[0] & 3, frames = code == 0 ? 1 : code < 3 ? 2 : n > 1 ? p[1] & 63 : 0;
    if (cfg < 12) return (uint32_t)(SILK[cfg & 3] * frames);                    /* RFC 6716 表 2：0–11 SILK，12–15 混合，16–31 CELT */
    if (cfg < 16) return (uint32_t)((cfg & 1 ? 20 : 10) * frames);
    uint32_t us = 2500u << (cfg & 3);
    return us * (uint32_t)frames / 1000;
}
