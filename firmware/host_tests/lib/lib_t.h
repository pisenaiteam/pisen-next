/* lib/ 的测试共用：造一场录音、读写录音盘上的文件、常用的检查 */
#pragma once
#include "fake.h"
#include "lib/pn_reclib_i.h"
#include "lib/pn_fsman_i.h"

#define T0 1795673100LL                                /* 假平台的默认时间：2026-11-26 14:05 +08:00，秒 */

static inline uint32_t t_ogg_crc(const uint8_t *d, size_t n)
{
    uint32_t c = 0;
    for (size_t i = 0; i < n; i++) { c ^= (uint32_t)d[i] << 24; for (int k = 0; k < 8; k++) c = c & 0x80000000u ? c << 1 ^ 0x04C11DB7u : c << 1; }
    return c;
}
typedef struct { uint8_t *d; size_t n, cap; uint32_t seq; } t_buf_t;
static inline void t_put(t_buf_t *b, const void *d, size_t n) { if (b->n + n > b->cap) { b->cap = (b->n + n) * 2; b->d = realloc(b->d, b->cap); } memcpy(b->d + b->n, d, n); b->n += n; }
static inline void t_page(t_buf_t *b, uint8_t flags, uint64_t gran, const uint8_t *lace, int n_lace, const uint8_t *body, size_t n)
{
    uint8_t h[27] = { 'O', 'g', 'g', 'S', 0, flags }; size_t at = b->n;
    for (int i = 0; i < 8; i++) h[6 + i] = (uint8_t)(gran >> (8 * i));
    memcpy(h + 14, "PSN1", 4); for (int i = 0; i < 4; i++) h[18 + i] = (uint8_t)(b->seq >> (8 * i));
    b->seq++; h[26] = (uint8_t)n_lace;
    t_put(b, h, 27); t_put(b, lace, (size_t)n_lace); t_put(b, body, n);
    uint32_t c = t_ogg_crc(b->d + at, b->n - at); for (int i = 0; i < 4; i++) b->d[at + 22 + (size_t)i] = (uint8_t)(c >> (8 * i));
}
/* 第 k 包：TOC 0x58 = 60 ms 一帧，后面带上段号和包号，用来核对放出来的是哪一包 */
static inline int t_pkt(uint8_t out[64], int seg, int k) { memset(out, 0xA5, 64); out[0] = 0x58; out[1] = (uint8_t)seg; out[2] = (uint8_t)k; out[3] = (uint8_t)(k >> 8); return 40 + k % 20; }
/* 一段 Ogg Opus：n 包，一页 16 包 */
static inline uint8_t *t_seg(int seg, int n, size_t *len)
{
    t_buf_t b = { 0 }; uint8_t lace[255], body[16 * 64], p[64], one; int k = 0;
    one = 19; t_page(&b, 2, 0, &one, 1, (const uint8_t *)"OpusHead\1\1\x38\1\x80\x3e\0\0\0\0\0", 19);
    one = 20; t_page(&b, 0, 0, &one, 1, (const uint8_t *)"OpusTags\4\0\0\0test\0\0\0\0", 20);
    while (k < n) { int c = 0; size_t m = 0; while (c < 16 && k < n) { int z = t_pkt(p, seg, k++); memcpy(body + m, p, (size_t)z); m += (size_t)z; lace[c++] = (uint8_t)z; } t_page(&b, k == n ? 4 : 0, (uint64_t)k * 960, lace, c, body, m); }
    *len = b.n;
    return b.d;
}

/* 和 pn_safe_write 一样的文件头 */
static inline void t_safe_put(fake_t *f, const char *path, const char *txt, int seq)
{
    size_t n = strlen(txt); char *b = malloc(n + 64); int h = snprintf(b, 64, "PN1 %d %08x %u\n", seq, (unsigned)pn_crc32(0, txt, n), (unsigned)n);
    memcpy(b + h, txt, n); fake_fs_put(f, PN_VOL_SD, path, b, (size_t)h + n); free(b);
}
static inline char *t_safe_get(fake_t *f, pn_vol_t v, const char *path)          /* 只要正文。用完 free */
{
    size_t n; const uint8_t *d = fake_fs_get(f, v, path, &n); const uint8_t *e = d ? memchr(d, '\n', n) : NULL;
    if (!e) return NULL;
    size_t k = n - (size_t)(e + 1 - d); char *s = malloc(k + 1); memcpy(s, e + 1, k); s[k] = 0;
    return s;
}
static inline void t_line(t_buf_t *b, cJSON *o) { char *t = cJSON_PrintUnformatted(o), h[12]; snprintf(h, sizeof h, "#%08x\n", (unsigned)pn_crc32(0, t, strlen(t))); t_put(b, t, strlen(t)); t_put(b, h, strlen(h)); cJSON_free(t); cJSON_Delete(o); }

typedef struct { const char *id; int segs, pk; int64_t start; const char *title; uint8_t state; bool no_meta, no_index; int marks; } t_rec_t;
static inline void t_dir(const char *id, char d[PN_S_URL]) { pn_rec_dir(d, id); }
/* 在录音盘上放一场录好的：和 rec 写出来的一样（docs/07 §8）。返回填好的记录 */
static inline pn_m_rec_t t_rec(fake_t *f, const t_rec_t *o, const char *dir)
{
    char d[PN_S_URL], p[PN_S_URL]; pn_m_rec_t r; t_buf_t ix = { 0 }, mk = { 0 }; int pk = o->pk ? o->pk : 100; uint32_t t = 0;
    if (dir) PN_COPY(d, dir); else t_dir(o->id, d);
    memset(&r, 0, sizeof r); PN_COPY(r.id, o->id); r.kind = PNE_REC_KIND_MEETING; PN_COPY(r.title, o->title ? o->title : "周会"); r.start = o->start ? o->start : T0 - 3600; r.clock = true;
    r.state = o->state ? o->state : PNE_REC_STATE_SAVED; r.end = PNE_REC_END_USER; r.audio = PNE_AUDIO_WHERE_CLIP; r.rev = 1;
    r.has = PN_M_REC_HAS_END | PN_M_REC_HAS_SEGS | PN_M_REC_HAS_BYTES | PN_M_REC_HAS_MARKS | PN_M_REC_HAS_NOTES | PN_M_REC_HAS_AUDIO | PN_M_REC_HAS_REV;
    for (int i = 1; i <= o->segs; i++) {
        size_t n; uint8_t *b = t_seg(i, pk, &n); PN_FMT(p, "%s/seg_%04d.opus", d, i); fake_fs_put(f, PN_VOL_SD, p, b, n);
        pn_m_segment_t s = { .n = (uint16_t)i, .t0_ms = t, .dur_ms = (uint32_t)pk * 60, .bytes = (uint32_t)n, .crc32 = pn_crc32(0, b, n) };
        t_line(&ix, pn_m_segment_enc(&s)); free(b); t += s.dur_ms; r.bytes += s.bytes;
    }
    r.segs = (uint16_t)o->segs; r.dur_ms = t; r.marks = (uint16_t)o->marks;
    for (int i = 0; i < o->marks; i++) { pn_m_mark_t m = { .ms = (uint32_t)(i + 1) * 1000, .kind = PNE_MARK_KIND_MARK }; t_line(&mk, pn_m_mark_enc(&m)); }
    if (ix.n && !o->no_index) { PN_FMT(p, "%s/index.jsonl", d); fake_fs_put(f, PN_VOL_SD, p, ix.d, ix.n); }
    if (mk.n) { PN_FMT(p, "%s/marks.jsonl", d); fake_fs_put(f, PN_VOL_SD, p, mk.d, mk.n); }
    if (!o->no_meta) { cJSON *j = pn_m_rec_enc(&r); char *s = cJSON_PrintUnformatted(j); PN_FMT(p, "%s/meta.a.json", d); t_safe_put(f, p, s, 1); cJSON_free(s); cJSON_Delete(j); }
    free(ix.d); free(mk.d);
    return r;
}
/* 像盘坏了一块那样，悄悄少一个文件 */
static inline void t_del(fake_t *f, const char *path) { bool on = f->mounted[PN_VOL_SD]; pn_lane_t was = f->cur_lane; f->cur_lane = PN_LANE_SD; f->mounted[PN_VOL_SD] = true; CHECK_INT(f->port.fs->unlink_(f, PN_VOL_SD, path), 0); f->mounted[PN_VOL_SD] = on; f->cur_lane = was; }
static inline uint32_t t_seg_crc(fake_t *f, const char *id, int seg) { char p[PN_S_URL], d[PN_S_URL]; size_t n; t_dir(id, d); PN_FMT(p, "%s/seg_%04d.opus", d, seg); const uint8_t *b = fake_fs_get(f, PN_VOL_SD, p, &n); return b ? pn_crc32(0, b, n) : 0; }

/* 有盘、开好机、扫完盘。fs：换成自己包了一层的文件接口，要在开机前换（核心开机时把整张接口表抄走） */
static inline fake_t *t_boot_fs(const pn_fs_port_t *fs) { fake_t *f = fake_new(NULL); if (fs) f->port.fs = fs; fake_boot(f, PN_BOOT_POWER_ON); fake_cap(f, PN_CAP_SD, true); fake_run(f, 3000); return f; }
static inline fake_t *t_boot(void) { return t_boot_fs(NULL); }
/* 录一场：走 pn_lib_put / pn_lib_seg，和 rec 一样 */
static inline pn_m_rec_t t_add(fake_t *f, const t_rec_t *o) { pn_m_rec_t r = t_rec(f, o, NULL); pn_lib_put(f->c, &r); fake_run(f, 2000); return r; }
static inline int t_fs_n(fake_t *f, const char *dir) { return fake_fs_has(f, PN_VOL_SD, dir) ? fake_fs_count(f, PN_VOL_SD, dir) : 0; }
static inline cJSON *t_get(fake_t *f, const char *op, const char *json) { const char *e; cJSON *r = fake_rpc(f, op, json, &e); CHECK_STR(e, "ok"); return r; }
static inline const cJSON *t_at(const cJSON *j, const char *k) { return cJSON_GetObjectItemCaseSensitive(j, k); }
static inline int t_len(const cJSON *j, const char *k) { return cJSON_GetArraySize(t_at(j, k)); }
static inline const cJSON *t_i(const cJSON *j, const char *k, int i) { return cJSON_GetArrayItem(t_at(j, k), i); }
