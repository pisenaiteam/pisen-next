/*
 * pn_base.h —— 核心内部的小工具。不依赖端口，可单独测试。
 */
#pragma once
#include "pn_types.h"
#include "cJSON.h"
#include <stdatomic.h>

/* ---------- 文字 ---------- */
/* 拷贝，最多 cap-1 字节，按 UTF-8 边界截断，不会留半个汉字。src 可为 NULL。 */
void   pn_copy(char *dst, const char *src, size_t cap);
#define PN_COPY(dst, src) pn_copy((dst), (src), sizeof(dst))
/* snprintf + 按 UTF-8 边界截断 */
void   pn_fmt(char *dst, size_t cap, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#define PN_FMT(dst, ...) pn_fmt((dst), sizeof(dst), __VA_ARGS__)
size_t pn_utf8_clip(const char *s, size_t n, size_t max);      /* n 字节里取不超过 max 的完整字符，返回字节数 */
int    pn_utf8_count(const char *s);                           /* 字数 */
bool   pn_utf8_valid(const char *s, size_t n);
bool   pn_id_ok(const char *s);                                /* 1–32 个字母、数字、- _ : . ；可安全当文件名 */

bool   pn_rec_dir(char out[PN_S_URL], const char *id);         /* 录音编号 → 目录，见 pn_internal.h */

/* ---------- 校验和十六进制 ---------- */
uint32_t pn_crc32(uint32_t crc, const void *buf, size_t n);    /* 和 zlib 的 crc32 一样，第一次传 0 */
uint16_t pn_crc16(const void *buf, size_t n);                  /* CCITT-FALSE：初值 0xFFFF，多项式 0x1021 */
void   pn_hex(char *dst, const void *buf, size_t n);           /* dst 至少 2n+1 */
bool   pn_unhex(void *dst, size_t n, const char *hex);         /* 长度必须正好 2n */
bool   pn_mem_eq(const void *a, const void *b, size_t n);      /* 耗时和内容无关 */

/* ---------- 时间。epoch 是 Unix 毫秒，tz_min 是和 UTC 差多少分钟 ---------- */
typedef struct { int year, mon, day, hour, min, sec, wday /* 0 = 周日 */; } pn_tm_t;
void    pn_tm(int64_t epoch_ms, int tz_min, pn_tm_t *t);
int64_t pn_tm_to_epoch(const pn_tm_t *t, int tz_min);
int32_t pn_day(int64_t epoch_ms, int tz_min);                  /* 当地第几天，跨天就变 */
int64_t pn_day_start(int64_t epoch_ms, int tz_min);            /* 当地这天 0 点 */
void pn_fmt_hm(char *dst, size_t cap, int64_t epoch_ms, int tz_min);                    /* 14:05 */
void pn_fmt_date(char *dst, size_t cap, int64_t epoch_ms, int tz_min);                  /* 周四 11月26日 */
void pn_fmt_when(char *dst, size_t cap, int64_t epoch_ms, int64_t now_ms, int tz_min);  /* 14:05 / 昨天 16:00 / 明天 10:00 / 周五 10:00 / 11月26日 */
void pn_fmt_clock(char *dst, size_t cap, uint32_t ms);                                  /* 04:09 / 1:02:03 */
void pn_fmt_span(char *dst, size_t cap, uint32_t minutes);                              /* 25 分钟 / 3 小时 / 31 小时 */
void pn_fmt_size(char *dst, size_t cap, uint64_t bytes);                                /* 820 KB / 12.3 MB / 1.2 GB */
const char *pn_wday_cn(int wday);                              /* 「周四」 */

/* ---------- 单写单读的包环：一头在别的线程放，一头在核心线程取，不用锁 ---------- */
typedef struct {
    uint8_t *buf; uint32_t cap;                /* cap 必须是 2 的幂 */
    atomic_uint_fast32_t head, tail;           /* 只增不减；head 写、tail 读 */
    atomic_uint_fast32_t dropped;
} pn_ring_t;
void pn_ring_init(pn_ring_t *r, void *buf, uint32_t cap);
bool pn_ring_put(pn_ring_t *r, uint32_t tag, const void *data, uint16_t n);             /* 满了返回 false 并计数 */
int  pn_ring_peek(pn_ring_t *r, uint32_t *tag, uint16_t *n);                            /* 1 有 0 空 */
int  pn_ring_get(pn_ring_t *r, uint32_t *tag, void *data, uint16_t cap);                /* 返回字节数，-1 空，-2 放不下（这包丢掉） */
uint32_t pn_ring_used(pn_ring_t *r);
void pn_ring_clear(pn_ring_t *r);                                                       /* 只许读的一方调 */

/* ---------- 分帧（docs/02-协议.md 第 2 节） ---------- */
#define PN_FRAME_HDR   8
#define PN_MAGIC_CTL   0x43
#define PN_MAGIC_VOICE 0x56
#define PN_MAGIC_FILE  0x46
#define PN_F_FIRST     0x01
#define PN_F_LAST      0x02
#define PN_F_RSP       0x04
#define PN_F_NEED_ACK  0x08
typedef struct { uint8_t magic, ver, flags, id; uint16_t seq, total; } pn_fhdr_t;       /* 文件帧：offset = seq | total << 16 */
void pn_fhdr_put(uint8_t out[8], const pn_fhdr_t *h);
bool pn_fhdr_get(const uint8_t *buf, size_t n, pn_fhdr_t *h);                           /* 魔数、版本不对返回 false */
/* 第 off 字节开始的一片。返回这一帧总长，*next 是下一片的起点；发完后 *next == total */
size_t pn_frame_cut(uint8_t *out, size_t max, uint8_t magic, uint8_t flags, uint8_t id, uint16_t seq,
                    const uint8_t *body, uint16_t total, uint16_t off, uint16_t *next);
/* 拼包。buf 由调用方给。返回 1 = 拼好一条（*out、*len、*h 有效），0 = 还没完，-1 = 坏帧（已丢） */
typedef struct { uint8_t *buf; uint16_t cap, want, got; uint8_t flags, id; uint16_t seq; bool busy; uint32_t bad; } pn_reasm_t;
int pn_reasm_push(pn_reasm_t *r, const uint8_t *frame, size_t n, pn_fhdr_t *h, const uint8_t **out, uint16_t *len);

/* ---------- JSON ---------- */
const char *pn_js(const cJSON *j, const char *k, const char *def);
double      pn_jn(const cJSON *j, const char *k, double def);
bool        pn_jb(const cJSON *j, const char *k, bool def);

/* ---------- 宏 ---------- */
#define PN_MIN(a, b) ((a) < (b) ? (a) : (b))
#define PN_MAX(a, b) ((a) > (b) ? (a) : (b))
#define PN_CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))
