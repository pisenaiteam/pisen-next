/* Ogg Opus 封装：和 protocol/fixtures/ogg.json 逐字节对。App 用同一份样本拆。 */
#include "pn_test.h"
#include "pn_rec_ogg.h"
#include "cJSON.h"

static cJSON *fix(void)
{
    static cJSON *j;
    if (j) return j;
    FILE *f = fopen("protocol/fixtures/ogg.json", "rb");
    if (!f) { printf("找不到 protocol/fixtures/ogg.json\n"); exit(2); }
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
    char *b = malloc((size_t)n + 1); b[fread(b, 1, (size_t)n, f)] = 0; fclose(f);
    j = cJSON_Parse(b); free(b);
    return j;
}
static double num(const cJSON *j, const char *k) { return cJSON_GetNumberValue(cJSON_GetObjectItem(j, k)); }
static const char *str(const cJSON *j, const char *k) { return cJSON_GetStringValue(cJSON_GetObjectItem(j, k)); }
static size_t unhex(const char *s, uint8_t *out)
{
    size_t n = strlen(s) / 2;
    for (size_t i = 0; i < n; i++) { unsigned v = 0; sscanf(s + 2 * i, "%2x", &v); out[i] = (uint8_t)v; }
    return n;
}

static uint8_t body[PN_REC_OGG_PAGE_PKTS * PN_REC_OGG_PKT_MAX];

/* 一串包封成整个文件。和录音模块里的用法一样：放不下才把上一页定稿，最后一页带结束标志 */
typedef struct { pn_rec_ogg_t o; uint8_t d[200000]; size_t n; } wr_t;
static void w_open(wr_t *w, uint32_t serial, int ms, int per, const char *vendor) { w->n = 0; pn_rec_ogg_begin(&w->o, serial, ms, per, body, sizeof body); w->n = pn_rec_ogg_head(&w->o, vendor, w->d); }
static void w_page(wr_t *w, int n, bool eos)
{
    size_t want = pn_rec_ogg_page_size(&w->o, n), got = pn_rec_ogg_page(&w->o, n, eos, w->d + w->n);
    CHECK_INT(got, want);
    w->n += got;
}
static void w_put(wr_t *w, const uint8_t *p, size_t n) { if (!pn_rec_ogg_fits(&w->o, n)) w_page(w, w->o.n, false); pn_rec_ogg_add(&w->o, p, n); }

PN_TEST(crc)
{
    cJSON *c; static uint8_t b[4096];
    cJSON_ArrayForEach(c, cJSON_GetObjectItem(fix(), "crc")) { size_t n = unhex(str(c, "hex"), b); CHECK_INT(pn_rec_ogg_crc(0, b, n), num(c, "crc")); }
    /* 分两次算和一次算一样 */
    for (int i = 0; i < 64; i++) b[i] = (uint8_t)(i * 37);
    CHECK_INT(pn_rec_ogg_crc(pn_rec_ogg_crc(0, b, 20), b + 20, 44), pn_rec_ogg_crc(0, b, 64));
}

PN_TEST(constants)
{
    CHECK_INT(num(fix(), "pre_skip"), PN_REC_OGG_PRE_SKIP);
    CHECK_INT(num(fix(), "input_rate"), PN_REC_OGG_RATE);
    CHECK_INT(num(fix(), "channels"), 1);
}

/* 封：每个样本都要和 App 那边封出来的一个字节不差 */
PN_TEST(same_bytes)
{
    static wr_t w; static uint8_t want[200000];
    const uint32_t serial = (uint32_t)num(fix(), "serial");
    cJSON *c; int k = 0;
    cJSON_ArrayForEach(c, cJSON_GetObjectItem(fix(), "cases")) {
        const int ms = (int)num(c, "frame_ms");
        w_open(&w, serial, ms, (int)num(c, "packets_per_page"), str(c, "vendor"));
        cJSON *p; int real = 0;
        cJSON_ArrayForEach(p, cJSON_GetObjectItem(c, "packets")) { uint8_t b[2048]; size_t n = unhex(cJSON_GetStringValue(p), b); w_put(&w, b, n); real += n > 0; }
        w_page(&w, w.o.n, true);
        size_t n = unhex(str(c, "ogg"), want);
        CHECK_INT(w.n, n);
        if (w.n == n) CHECK_MEM(w.d, want, n);
        CHECK_INT(w.o.granule, num(c, "granule"));
        /* 拆 */
        pn_rec_ogg_scan_t s; pn_rec_ogg_scan(want, n, serial, ms, &s);
        CHECK(s.eos); CHECK_INT(s.good, n); CHECK_INT(s.pkts, real);
        k++;
    }
    CHECK_INT(k, 6);
}

/* 坏的文件：好的部分认到哪、补上结束标志以后是不是一个完整的文件 */
PN_TEST(broken)
{
    static uint8_t d[200000];
    const uint32_t serial = (uint32_t)num(fix(), "serial");
    cJSON *c; int k = 0;
    cJSON_ArrayForEach(c, cJSON_GetObjectItem(fix(), "broken")) {
        size_t n = unhex(str(c, "ogg"), d);
        pn_rec_ogg_scan_t s; pn_rec_ogg_scan(d, n, serial, 60, &s);
        CHECK_INT(s.pkts, num(c, "n_packets"));
        CHECK(!s.eos);
        if (s.pkts) {
            CHECK_INT(PN_REC_OGG_PRE_SKIP + s.pkts * 2880, num(c, "granule"));
            pn_rec_ogg_set_eos(d + s.last);
            pn_rec_ogg_scan_t t; pn_rec_ogg_scan(d, s.good, serial, 60, &t);
            CHECK(t.eos); CHECK_INT(t.good, s.good); CHECK_INT(t.pkts, s.pkts);
        } else CHECK_INT(s.good, 0);
        k++;
    }
    CHECK_INT(k, 3);
}

/* 提前定稿（快断电时）：手上留一包，保证末页不空；包的顺序、内容、时长都不变 */
PN_TEST(early_page)
{
    static wr_t w;
    w_open(&w, 7, 60, 17, "PISEN Next");
    for (int i = 0; i < 100; i++) {
        uint8_t p[300]; size_t n = 60 + (size_t)(i * 29) % 240; memset(p, i, n);
        w_put(&w, p, n);
        if (i % 7 == 3 && w.o.n > 1) w_page(&w, w.o.n - 1, false);
        CHECK(w.o.n >= 1);
    }
    w_page(&w, w.o.n, true);
    pn_rec_ogg_scan_t s; pn_rec_ogg_scan(w.d, w.n, 7, 60, &s);
    CHECK(s.eos); CHECK_INT(s.pkts, 100); CHECK_INT(s.good, w.n);
    /* 逐包看内容 */
    int i = 0; size_t at = 0; pn_rec_ogg_pg_t g; int pages = 0;
    while (pn_rec_ogg_parse(w.d + at, w.n - at, &g) == 1) {
        if (pages++ >= 2) {
            const uint8_t *q = w.d + at + g.hlen; size_t k = 0;
            for (uint32_t j = 0; j < g.hlen - 27; j++) {
                k += w.d[at + 27 + j];
                if (w.d[at + 27 + j] == 255) continue;
                CHECK_INT(k, 60 + (i * 29) % 240); CHECK_INT(q[0], i); CHECK_INT(q[k - 1], i);
                q += k; k = 0; i++;
            }
        }
        at += g.hlen + g.blen;
    }
    CHECK_INT(i, 100); CHECK_INT(at, w.n);
}

/* 一页的分段表最多 255 个：全是最大的包时提前换页，不会写坏 */
PN_TEST(big_packets)
{
    static wr_t w; static uint8_t p[PN_REC_OGG_PKT_MAX];
    memset(p, 0x5A, sizeof p);
    w_open(&w, 9, 60, 60, "PISEN Next");
    for (int i = 0; i < 100; i++) w_put(&w, p, sizeof p);
    w_page(&w, w.o.n, true);
    pn_rec_ogg_scan_t s; pn_rec_ogg_scan(w.d, w.n, 9, 60, &s);
    CHECK(s.eos); CHECK_INT(s.pkts, 100); CHECK_INT(s.good, w.n);
}

/* 在每一个字节处截断、改坏每一页：认出来的只能是前面完好的部分，不许越界（地址检查开着） */
PN_TEST(cut_anywhere)
{
    static wr_t w; static uint8_t d[200000];
    w_open(&w, 0x1234, 60, 17, "PISEN Next");
    for (int i = 0; i < 60; i++) { uint8_t p[8]; memset(p, i, 8); w_put(&w, p, 8); }
    w_page(&w, w.o.n, true);
    for (size_t n = 0; n <= w.n; n++) {
        uint8_t *x = malloc(n ? n : 1); memcpy(x, w.d, n);      /* 正好这么大，多读一个字节就报 */
        pn_rec_ogg_scan_t s; pn_rec_ogg_scan(x, n, 0x1234, 60, &s);
        CHECK(s.good <= n); CHECK(s.eos == (n == w.n)); CHECK_INT(s.pkts % 17, n == w.n ? 60 % 17 : 0);
        free(x);
    }
    for (size_t i = 0; i < w.n; i++) {
        memcpy(d, w.d, w.n); d[i] ^= 0x10;
        pn_rec_ogg_scan_t s; pn_rec_ogg_scan(d, w.n, 0x1234, 60, &s);
        CHECK(!s.eos); CHECK(s.good <= i);
    }
}

/* 断电后文件尾巴上可能是别的录音留下的好页：流编号、页序号、样点位置，有一样对不上就不要 */
PN_TEST(stale_pages)
{
    static wr_t a, b; static uint8_t d[400000];
    uint8_t p[50]; memset(p, 1, sizeof p);
    w_open(&a, 100, 60, 17, "PISEN Next"); for (int i = 0; i < 40; i++) w_put(&a, p, 50); w_page(&a, 6, false);
    w_open(&b, 200, 60, 17, "PISEN Next"); for (int i = 0; i < 70; i++) w_put(&b, p, 50); w_page(&b, b.o.n, true);
    memcpy(d, a.d, a.n); memcpy(d + a.n, b.d, b.n);
    pn_rec_ogg_scan_t s; pn_rec_ogg_scan(d, a.n + b.n, 100, 60, &s);
    CHECK_INT(s.pkts, 40); CHECK_INT(s.good, a.n); CHECK(!s.eos);
    pn_rec_ogg_scan(d, a.n, 101, 60, &s);                       /* 不是我的流 */
    CHECK_INT(s.pkts, 0);
    /* 同一个流里重复出现的一页（写了一半又从头写过） */
    memcpy(d + a.n, a.d + s.last, 100);
    size_t last = 0; { pn_rec_ogg_scan(d, a.n, 100, 60, &s); last = s.last; }
    memcpy(d + a.n, a.d + last, a.n - last);
    pn_rec_ogg_scan(d, a.n + (a.n - last), 100, 60, &s);
    CHECK_INT(s.pkts, 40); CHECK_INT(s.good, a.n);
}

PN_MAIN()
