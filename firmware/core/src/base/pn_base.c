#include "pn_base.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ==================== 文字 ==================== */

size_t pn_utf8_clip(const char *s, size_t n, size_t max)
{
    if (n <= max) return n;
    size_t k = max;
    while (k > 0 && ((unsigned char)s[k] & 0xC0) == 0x80) k--;
    return k;
}

void pn_copy(char *dst, const char *src, size_t cap)
{
    if (!cap) return;
    if (!src) { dst[0] = 0; return; }
    size_t n = pn_utf8_clip(src, strlen(src), cap - 1);
    memmove(dst, src, n);
    dst[n] = 0;
}

void pn_fmt(char *dst, size_t cap, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(dst, cap, fmt, ap);
    va_end(ap);
    if (n < 0) { if (cap) dst[0] = 0; return; }
    if ((size_t)n < cap) return;
    /* 被截断了：末尾可能是半个汉字，退到字符边界 */
    size_t e = cap - 1, i = e;
    while (i > 0 && ((unsigned char)dst[i - 1] & 0xC0) == 0x80) i--;
    if (i > 0) {
        unsigned char h = (unsigned char)dst[i - 1];
        size_t need = h < 0x80 ? 1 : (h & 0xE0) == 0xC0 ? 2 : (h & 0xF0) == 0xE0 ? 3 : 4;
        if (i - 1 + need > e) e = i - 1;
    }
    dst[e] = 0;
}

int pn_utf8_count(const char *s)
{
    int n = 0;
    for (; s && *s; s++) if (((unsigned char)*s & 0xC0) != 0x80) n++;
    return n;
}

bool pn_utf8_valid(const char *s, size_t n)
{
    const unsigned char *p = (const unsigned char *)s, *e = p + n;
    while (p < e) {
        unsigned char h = *p;
        int k = h < 0x80 ? 0 : (h >= 0xC2 && h <= 0xDF) ? 1 : (h & 0xF0) == 0xE0 ? 2 : (h >= 0xF0 && h <= 0xF4) ? 3 : -1;
        if (k < 0 || p + k >= e + (k == 0)) return false;
        for (int i = 1; i <= k; i++) if ((p[i] & 0xC0) != 0x80) return false;
        if (h == 0xE0 && p[1] < 0xA0) return false;
        if (h == 0xED && p[1] > 0x9F) return false;        /* 代理区 */
        if (h == 0xF0 && p[1] < 0x90) return false;
        if (h == 0xF4 && p[1] > 0x8F) return false;
        p += k + 1;
    }
    return true;
}

bool pn_id_ok(const char *s)
{
    if (!s || !*s || *s == '.') return false;
    size_t n = 0;
    for (; s[n]; n++) {
        char ch = s[n];
        bool ok = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '-' || ch == '_' || ch == ':' || ch == '.';
        if (!ok || n >= 32) return false;
    }
    return true;
}

bool pn_rec_dir(char out[PN_S_URL], const char *id)
{
    if (!pn_id_ok(id) || id[0] != 'r' || strpbrk(id, ":.") || strlen(id) < 4) return false;
    if (!strncmp(id, "r0-", 3)) { pn_fmt(out, PN_S_URL, "rec/000000/%s", id); return true; }
    for (int i = 1; i <= 6; i++) if (id[i] < '0' || id[i] > '9') return false;
    if (id[7] != '-') return false;
    pn_fmt(out, PN_S_URL, "rec/20%.4s/%s", id + 1, id);
    return true;
}

/* ==================== 校验和十六进制 ==================== */

uint32_t pn_crc32(uint32_t crc, const void *buf, size_t n)
{
    static const uint32_t t[16] = {
        0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
        0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C,
    };
    const uint8_t *p = buf;
    crc = ~crc;
    while (n--) {
        crc = t[(crc ^ *p) & 15] ^ (crc >> 4);
        crc = t[(crc ^ (*p++ >> 4)) & 15] ^ (crc >> 4);
    }
    return ~crc;
}

uint16_t pn_crc16(const void *buf, size_t n)
{
    const uint8_t *p = buf;
    uint16_t c = 0xFFFF;
    while (n--) {
        c ^= (uint16_t)(*p++ << 8);
        for (int i = 0; i < 8; i++) c = (uint16_t)(c & 0x8000 ? (c << 1) ^ 0x1021 : c << 1);
    }
    return c;
}

void pn_hex(char *dst, const void *buf, size_t n)
{
    static const char d[] = "0123456789abcdef";
    const uint8_t *p = buf;
    for (size_t i = 0; i < n; i++) { dst[2 * i] = d[p[i] >> 4]; dst[2 * i + 1] = d[p[i] & 15]; }
    dst[2 * n] = 0;
}

static int nib(char ch)
{
    return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
}

bool pn_unhex(void *dst, size_t n, const char *hex)
{
    if (!hex || strlen(hex) != 2 * n) return false;
    uint8_t *o = dst;
    for (size_t i = 0; i < n; i++) {
        int a = nib(hex[2 * i]), b = nib(hex[2 * i + 1]);
        if (a < 0 || b < 0) return false;
        o[i] = (uint8_t)(a << 4 | b);
    }
    return true;
}

bool pn_mem_eq(const void *a, const void *b, size_t n)
{
    const volatile uint8_t *x = a, *y = b;
    uint8_t d = 0;
    while (n--) d |= (uint8_t)(*x++ ^ *y++);
    return d == 0;
}

/* ==================== 时间 ==================== */

static int64_t fdiv(int64_t a, int64_t b) { int64_t q = a / b; return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q; }

/* 公历日期和天数互换，算法见 howardhinnant.github.io/date_algorithms.html */
static int64_t days_of(int y, int m, int d)
{
    y -= m <= 2;
    int64_t era = fdiv(y, 400);
    int yoe = (int)(y - era * 400), doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void pn_tm(int64_t epoch_ms, int tz_min, pn_tm_t *t)
{
    int64_t s = fdiv(epoch_ms, 1000) + (int64_t)tz_min * 60, day = fdiv(s, 86400);
    int sod = (int)(s - day * 86400);
    t->hour = sod / 3600; t->min = sod / 60 % 60; t->sec = sod % 60;
    t->wday = (int)(((day % 7) + 11) % 7);               /* 1970-01-01 是周四 */
    int64_t z = day + 719468, era = fdiv(z, 146097);
    int doe = (int)(z - era * 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    t->day = doy - (153 * mp + 2) / 5 + 1;
    t->mon = mp < 10 ? mp + 3 : mp - 9;
    t->year = (int)(yoe + era * 400) + (t->mon <= 2);
}

int64_t pn_tm_to_epoch(const pn_tm_t *t, int tz_min)
{
    return ((days_of(t->year, t->mon, t->day) * 86400 + t->hour * 3600 + t->min * 60 + t->sec) - (int64_t)tz_min * 60) * 1000;
}

int32_t pn_day(int64_t epoch_ms, int tz_min) { return (int32_t)fdiv(fdiv(epoch_ms, 1000) + (int64_t)tz_min * 60, 86400); }
int64_t pn_day_start(int64_t epoch_ms, int tz_min) { return ((int64_t)pn_day(epoch_ms, tz_min) * 86400 - (int64_t)tz_min * 60) * 1000; }

const char *pn_wday_cn(int w)
{
    static const char *const n[7] = { "周日", "周一", "周二", "周三", "周四", "周五", "周六" };
    return n[((w % 7) + 7) % 7];
}

void pn_fmt_hm(char *dst, size_t cap, int64_t e, int tz)
{
    pn_tm_t t; pn_tm(e, tz, &t);
    pn_fmt(dst, cap, "%02d:%02d", t.hour, t.min);
}

void pn_fmt_date(char *dst, size_t cap, int64_t e, int tz)
{
    pn_tm_t t; pn_tm(e, tz, &t);
    pn_fmt(dst, cap, "%s %d月%d日", pn_wday_cn(t.wday), t.mon, t.day);
}

void pn_fmt_when(char *dst, size_t cap, int64_t e, int64_t now, int tz)
{
    pn_tm_t t; pn_tm(e, tz, &t);
    int d = pn_day(e, tz) - pn_day(now, tz);
    if (d == 0) pn_fmt(dst, cap, "%02d:%02d", t.hour, t.min);
    else if (d == -1) pn_fmt(dst, cap, "昨天 %02d:%02d", t.hour, t.min);
    else if (d == 1) pn_fmt(dst, cap, "明天 %02d:%02d", t.hour, t.min);
    else if (d > 1 && d < 7) pn_fmt(dst, cap, "%s %02d:%02d", pn_wday_cn(t.wday), t.hour, t.min);
    else pn_fmt(dst, cap, "%d月%d日", t.mon, t.day);
}

void pn_fmt_clock(char *dst, size_t cap, uint32_t ms)
{
    uint32_t s = ms / 1000;
    if (s >= 3600) pn_fmt(dst, cap, "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    else pn_fmt(dst, cap, "%02u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}

void pn_fmt_span(char *dst, size_t cap, uint32_t min)
{
    if (min < 60) pn_fmt(dst, cap, "%u 分钟", (unsigned)min);
    else if (min < 600 && min % 60 >= 15) pn_fmt(dst, cap, "%u 小时 %u 分", (unsigned)(min / 60), (unsigned)(min % 60));
    else pn_fmt(dst, cap, "%u 小时", (unsigned)(min / 60));
}

void pn_fmt_size(char *dst, size_t cap, uint64_t b)
{
    if (b < 1000u * 1000u) pn_fmt(dst, cap, "%u KB", (unsigned)((b + 999) / 1000));
    else if (b < 1000u * 1000u * 1000u) pn_fmt(dst, cap, "%u.%u MB", (unsigned)(b / 1000000), (unsigned)(b / 100000 % 10));
    else pn_fmt(dst, cap, "%u.%u GB", (unsigned)(b / 1000000000), (unsigned)(b / 100000000 % 10));
}

/* ==================== 包环 ==================== */
/* 每包：u32 tag、u16 长度、数据，补齐到 4 字节。跨尾部时分两段拷。 */

void pn_ring_init(pn_ring_t *r, void *buf, uint32_t cap)
{
    memset(r, 0, sizeof *r);
    r->buf = buf; r->cap = cap;
}

static void rput(pn_ring_t *r, uint32_t at, const void *src, uint32_t n)
{
    uint32_t o = at & (r->cap - 1), a = r->cap - o;
    if (a > n) a = n;
    memcpy(r->buf + o, src, a);
    memcpy(r->buf, (const uint8_t *)src + a, n - a);
}

static void rget(pn_ring_t *r, uint32_t at, void *dst, uint32_t n)
{
    uint32_t o = at & (r->cap - 1), a = r->cap - o;
    if (a > n) a = n;
    memcpy(dst, r->buf + o, a);
    memcpy((uint8_t *)dst + a, r->buf, n - a);
}

static uint32_t rsize(uint16_t n) { return (6u + n + 3u) & ~3u; }

bool pn_ring_put(pn_ring_t *r, uint32_t tag, const void *data, uint16_t n)
{
    uint32_t h = (uint32_t)atomic_load_explicit(&r->head, memory_order_relaxed);
    uint32_t t = (uint32_t)atomic_load_explicit(&r->tail, memory_order_acquire);
    uint32_t need = rsize(n);
    if (r->cap - (h - t) < need) { atomic_fetch_add(&r->dropped, 1); return false; }
    rput(r, h, &tag, 4);
    rput(r, h + 4, &n, 2);
    rput(r, h + 6, data, n);
    atomic_store_explicit(&r->head, (uint32_t)(h + need), memory_order_release);
    return true;
}

int pn_ring_peek(pn_ring_t *r, uint32_t *tag, uint16_t *n)
{
    uint32_t t = (uint32_t)atomic_load_explicit(&r->tail, memory_order_relaxed);
    if ((uint32_t)atomic_load_explicit(&r->head, memory_order_acquire) == t) return 0;
    uint32_t g; uint16_t k;
    rget(r, t, &g, 4); rget(r, t + 4, &k, 2);
    if (tag) *tag = g;
    if (n) *n = k;
    return 1;
}

int pn_ring_get(pn_ring_t *r, uint32_t *tag, void *data, uint16_t cap)
{
    uint16_t n;
    if (!pn_ring_peek(r, tag, &n)) return -1;
    uint32_t t = (uint32_t)atomic_load_explicit(&r->tail, memory_order_relaxed);
    if (n <= cap) rget(r, t + 6, data, n);
    atomic_store_explicit(&r->tail, (uint32_t)(t + rsize(n)), memory_order_release);
    return n <= cap ? n : -2;
}

uint32_t pn_ring_used(pn_ring_t *r) { return (uint32_t)atomic_load(&r->head) - (uint32_t)atomic_load(&r->tail); }
void pn_ring_clear(pn_ring_t *r) { atomic_store_explicit(&r->tail, atomic_load_explicit(&r->head, memory_order_acquire), memory_order_release); }

/* ==================== 分帧 ==================== */

void pn_fhdr_put(uint8_t o[8], const pn_fhdr_t *h)
{
    o[0] = h->magic; o[1] = 1; o[2] = h->flags; o[3] = h->id;
    o[4] = (uint8_t)h->seq; o[5] = (uint8_t)(h->seq >> 8);
    o[6] = (uint8_t)h->total; o[7] = (uint8_t)(h->total >> 8);
}

bool pn_fhdr_get(const uint8_t *b, size_t n, pn_fhdr_t *h)
{
    if (n < PN_FRAME_HDR || b[1] != 1) return false;
    if (b[0] != PN_MAGIC_CTL && b[0] != PN_MAGIC_VOICE && b[0] != PN_MAGIC_FILE) return false;
    h->magic = b[0]; h->ver = b[1]; h->flags = b[2]; h->id = b[3];
    h->seq = (uint16_t)(b[4] | b[5] << 8);
    h->total = (uint16_t)(b[6] | b[7] << 8);
    return true;
}

size_t pn_frame_cut(uint8_t *out, size_t max, uint8_t magic, uint8_t flags, uint8_t id, uint16_t seq,
                    const uint8_t *body, uint16_t total, uint16_t off, uint16_t *next)
{
    if (max <= PN_FRAME_HDR || off > total) return 0;
    size_t n = PN_MIN((size_t)(total - off), max - PN_FRAME_HDR);
    uint8_t f = (uint8_t)(flags & ~(PN_F_FIRST | PN_F_LAST));
    if (off == 0) f |= PN_F_FIRST;
    if (off + n == total) f |= PN_F_LAST;
    pn_fhdr_t h = { .magic = magic, .flags = f, .id = id, .seq = seq, .total = total };
    pn_fhdr_put(out, &h);
    memcpy(out + PN_FRAME_HDR, body + off, n);
    *next = (uint16_t)(off + n);
    return PN_FRAME_HDR + n;
}

int pn_reasm_push(pn_reasm_t *r, const uint8_t *f, size_t n, pn_fhdr_t *h, const uint8_t **out, uint16_t *len)
{
    if (!pn_fhdr_get(f, n, h)) goto bad;
    size_t body = n - PN_FRAME_HDR;
    if (h->flags & PN_F_FIRST) {
        if (r->busy) r->bad++;                       /* 上一条没收完就来了新的：丢上一条 */
        r->busy = false;
        if (h->total > r->cap) goto bad;
        r->busy = true; r->got = 0; r->want = h->total; r->flags = h->flags; r->id = h->id; r->seq = h->seq;
    } else if (!r->busy || h->seq != r->seq || h->id != r->id || h->total != r->want) goto bad;
    if ((size_t)r->got + body > r->want) goto bad;
    memcpy(r->buf + r->got, f + PN_FRAME_HDR, body);
    r->got = (uint16_t)(r->got + body);
    if (!(h->flags & PN_F_LAST)) return 0;
    if (r->got != r->want) goto bad;
    r->busy = false;
    h->flags = (uint8_t)(r->flags | PN_F_LAST);
    *out = r->buf; *len = r->got;
    return 1;
bad:
    r->busy = false; r->bad++;
    return -1;
}

/* ==================== JSON ==================== */

const char *pn_js(const cJSON *j, const char *k, const char *def)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, k);
    return cJSON_IsString(v) ? v->valuestring : def;
}
double pn_jn(const cJSON *j, const char *k, double def)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, k);
    return cJSON_IsNumber(v) ? v->valuedouble : def;
}
bool pn_jb(const cJSON *j, const char *k, bool def)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, k);
    return cJSON_IsBool(v) ? cJSON_IsTrue(v) : def;
}
