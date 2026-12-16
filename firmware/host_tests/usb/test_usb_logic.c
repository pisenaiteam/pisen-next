/* 命令串口的拆包（和核心、模拟器共用的 pn_outer.c）、发送队列、插拔、录音盘状态、回传花样。 */
#include "pn_test.h"
#include "pn_base.h"
#include "usb_logic.h"

/* ---------- 收到的帧记下来 ---------- */

typedef struct { uint8_t chan; size_t n; uint8_t d[PN_OUTER_MAX]; } fr_t;
static fr_t *s_got; static int s_n, s_cap;

static void on_frame(void *u, uint8_t chan, const uint8_t *f, size_t n)
{
    if (s_n == s_cap) { s_cap = s_cap ? s_cap * 2 : 64; s_got = realloc(s_got, (size_t)s_cap * sizeof *s_got); }
    s_got[s_n].chan = chan; s_got[s_n].n = n;
    if (n) memcpy(s_got[s_n].d, f, n);
    s_n++;
}

static uint32_t s_seed;
static uint32_t rnd(uint32_t n) { s_seed = s_seed * 1103515245u + 12345u; return (s_seed >> 8) % n; }   /* 种子写死，失败能重现 */

static uint8_t s_in[PN_OUTER_BUF];
static pn_outer_t parser(void) { s_n = 0; return (pn_outer_t){ .buf = s_in }; }

/* 随机长短地一截一截喂 */
static void feed(pn_outer_t *o, const uint8_t *d, size_t n)
{
    for (size_t k; n; d += k, n -= k) {
        k = 1 + rnd(rnd(4) ? 40 : 3000);
        if (k > n) k = n;
        uint8_t *exact = malloc(k);             /* 单独一块，多读一个字节地址检查就报 */
        memcpy(exact, d, k);
        pn_usb_feed(o, exact, k, on_frame, NULL);
        free(exact);
    }
}

/* ---------- 协议包的样本 ---------- */

static cJSON *load(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    char *b = malloc((size_t)n + 1);
    n = (long)fread(b, 1, (size_t)n, f);
    b[n] = 0;
    fclose(f);
    cJSON *j = cJSON_Parse(b);
    free(b);
    return j;
}

static size_t unhex(const char *h, uint8_t *out) { size_t n = strlen(h) / 2; CHECK(pn_unhex(out, n, h)); return n; }

PN_TEST(fixtures)
{
    cJSON *j = load("protocol/fixtures/usb.json"), *c, *e;
    REQUIRE(j);
    static uint8_t a[8192], b[8192];
    int n = 0;
    cJSON_ArrayForEach(c, cJSON_GetObjectItem(j, "encode")) {
        size_t fn = unhex(pn_js(c, "frame", ""), a), hn = unhex(pn_js(c, "hex", ""), b);
        uint8_t o[8192];
        CHECK_INT(pn_usb_wrap(o, sizeof o, (uint8_t)pn_jn(c, "chan", 0), a, fn), hn);
        CHECK_MEM(o, b, hn);
        n++;
    }
    cJSON_ArrayForEach(c, cJSON_GetObjectItem(j, "decode")) {
        pn_outer_t o = parser();
        cJSON_ArrayForEach(e, cJSON_GetObjectItem(c, "steps")) {
            const char *rx = pn_js(e, "rx", NULL);
            if (rx) { size_t k = unhex(rx, a); feed(&o, a, k); } else pn_usb_idle(&o, on_frame, NULL);
        }
        cJSON *want = cJSON_GetObjectItem(c, "frames");
        CHECK_INT(s_n, cJSON_GetArraySize(want));
        for (int i = 0; i < s_n && i < cJSON_GetArraySize(want); i++) {
            e = cJSON_GetArrayItem(want, i);
            size_t k = unhex(pn_js(e, "hex", ""), b);
            CHECK_INT(s_got[i].chan, pn_jn(e, "chan", -1));
            CHECK_INT(s_got[i].n, k);
            if (s_got[i].n == k) CHECK_MEM(s_got[i].d, b, k);
        }
        CHECK_INT(o.bad, pn_jn(c, "bad", -1));
        n++;
    }
    CHECK(n > 10);
    cJSON_Delete(j);
}

/* ---------- 随机字节流 ---------- */

enum { FRAMES = 400 };
static const uint8_t CHANS[] = { PN_CH_DEV_INFO, PN_CH_BIND_STATE, PN_CH_CTL_RX, PN_CH_CTL_TX, PN_CH_BULK_RX, PN_CH_BULK_TX, PN_CH_LINK };
typedef struct { size_t at, n; uint8_t chan; size_t body; bool hurt; } span_t;

/* 一串帧，中间夹着垃圾。正文里故意多放同步头，长短从 0 到上限 */
static size_t stream(uint8_t *out, size_t cap, span_t *sp, bool junk)
{
    size_t w = 0;
    static uint8_t f[PN_OUTER_MAX];
    for (int i = 0; i < FRAMES; i++) {
        for (uint32_t k = junk ? rnd(30) : 0; k; k--) out[w++] = rnd(4) ? (uint8_t)rnd(256) : 0x7E;
        const size_t n = rnd(20) ? rnd(300) : rnd(2) ? PN_OUTER_MAX : 0;
        for (size_t k = 0; k < n; k++) f[k] = rnd(6) ? (uint8_t)rnd(256) : 0x7E;
        sp[i] = (span_t){ .at = w, .chan = CHANS[rnd(PN_ARRAY_LEN(CHANS))], .body = n };
        sp[i].n = pn_usb_wrap(out + w, cap - w, sp[i].chan, f, n);
        w += sp[i].n;
    }
    return w;
}

/* 没受伤的帧必须一帧不少、次序不变；受伤的不许冒出来 */
static void expect(const uint8_t *d, const span_t *sp)
{
    int k = 0;
    for (int i = 0; i < FRAMES; i++) {
        if (sp[i].hurt) continue;
        if (k >= s_n || s_got[k].chan != sp[i].chan || s_got[k].n != sp[i].body || memcmp(s_got[k].d, d + sp[i].at + 4, sp[i].body)) {
            PN_FAIL_("第 %d 帧不对（种子 %u）", i, s_seed);
            return;
        }
        k++;
    }
    CHECK_INT(s_n, k);
}

#define STREAM_CAP (FRAMES * (PN_OUTER_BUF + 32))

PN_TEST(random_slices_and_garbage)
{
    uint8_t *d = malloc(STREAM_CAP);
    span_t sp[FRAMES];
    for (uint32_t seed = 1; seed <= 30; seed++) {
        s_seed = seed;
        const size_t n = stream(d, STREAM_CAP, sp, seed > 5);
        pn_outer_t o = parser();
        feed(&o, d, n);
        pn_usb_idle(&o, on_frame, NULL);        /* 最后的垃圾可能像半帧，100 ms 没动静后才认输 */
        if (seed <= 5) { CHECK_INT(o.bad, 0); CHECK_INT(o.skipped, 0); }
        expect(d, sp);
    }
    free(d);
}

PN_TEST(starts_in_the_middle)
{
    uint8_t *d = malloc(STREAM_CAP);
    span_t sp[FRAMES];
    for (uint32_t seed = 100; seed < 130; seed++) {
        s_seed = seed;
        const size_t n = stream(d, STREAM_CAP, sp, false);
        const int first = (int)rnd(50);
        const size_t from = sp[first].at + 1 + rnd((uint32_t)sp[first].n - 1);  /* 从某一帧的中间开始收 */
        for (int i = 0; i <= first; i++) sp[i].hurt = true;
        pn_outer_t o = parser();
        feed(&o, d + from, n - from);
        pn_usb_idle(&o, on_frame, NULL);
        expect(d, sp);
    }
    free(d);
}

PN_TEST(bit_errors)
{
    uint8_t *d = malloc(STREAM_CAP);
    span_t sp[FRAMES];
    for (uint32_t seed = 200; seed < 240; seed++) {
        s_seed = seed;
        const size_t n = stream(d, STREAM_CAP, sp, true);
        for (int i = 0; i < FRAMES; i++) {
            if (rnd(4)) continue;
            sp[i].hurt = true;
            for (uint32_t k = 1 + rnd(2); k; k--) d[sp[i].at + rnd((uint32_t)sp[i].n)] ^= (uint8_t)(1u << rnd(8));
        }
        pn_outer_t o = parser();
        feed(&o, d, n);
        pn_usb_idle(&o, on_frame, NULL);
        /* 同一位翻两次等于没坏：那一帧会出来。照实改回来 */
        int k = 0;
        for (int i = 0; i < FRAMES; i++) {
            const uint8_t *p = d + sp[i].at;
            if (p[0] == 0x7E && p[1] == sp[i].chan && (p[2] | p[3] << 8) == (int)sp[i].body && pn_crc16(p + 1, sp[i].body + 3) == (p[sp[i].n - 2] | p[sp[i].n - 1] << 8)) { sp[i].hurt = false; k++; }
        }
        CHECK(k < FRAMES && o.bad > 0);
        expect(d, sp);
    }
    free(d);
}

/* ---------- 发送队列 ---------- */

PN_TEST(out_keeps_order_and_bytes)
{
    enum { CAP = 3 * PN_OUTER_BUF };
    uint8_t *buf = malloc(CAP), f[PN_OUTER_MAX];
    usb_out_t q = { .buf = buf, .cap = CAP };
    pn_outer_t o = parser();
    uint32_t sent = 0, told = 0, again = 0;
    s_seed = 7;
    for (int round = 0; round < 60000; round++) {
        if (rnd(3)) {
            const size_t n = 4 + rnd(rnd(8) ? 400 : PN_OUTER_MAX - 3);
            memset(f, (int)(sent & 0xFF), n);
            memcpy(f, &sent, 4);
            const bool fits = q.cap - (q.w - q.r) >= n + 6;
            const int r = usb_out_put(&q, PN_CH_CTL_TX, f, n);
            CHECK_INT(r, fits ? PN_OK : PN_E_AGAIN);
            if (r == PN_OK) sent++; else { again++; CHECK(q.want); }
        }
        const uint8_t *p;
        const size_t have = usb_out_peek(&q, &p);
        const size_t k = have ? rnd((uint32_t)PN_MIN(have, round >> 9 & 1 ? 60 : 1500) + 1) : 0;    /* 电脑一阵收得快、一阵收得慢 */
        pn_usb_feed(&o, p, k, on_frame, NULL);
        told += usb_out_eat(&q, k);
        while (s_n) {                           /* 对方收到的正好是我们放进去的，一条不少、次序不变 */
            static uint32_t want;
            uint32_t no;
            memcpy(&no, s_got[0].d, 4);
            CHECK_INT(no, want);
            want = no + 1;
            s_n--;
            memmove(s_got, s_got + 1, (size_t)s_n * sizeof *s_got);
        }
    }
    CHECK(sent > 1000 && again > 10 && told > 10);
    CHECK_INT(o.bad, 0);
    free(buf);
}

PN_TEST(out_back_pressure)
{
    uint8_t *buf = malloc(2 * PN_OUTER_BUF), f[PN_OUTER_MAX + 1] = { 0 };
    usb_out_t q = { .buf = buf, .cap = 2 * PN_OUTER_BUF };
    const uint8_t *p;
    CHECK_INT(usb_out_put(&q, PN_CH_CTL_TX, f, PN_OUTER_MAX + 1), PN_E_TOOBIG);
    CHECK_INT(usb_out_put(&q, 0x77, f, 1), PN_E_ARG);
    CHECK_INT(usb_out_room(&q), 2);
    CHECK_INT(usb_out_put(&q, PN_CH_CTL_TX, f, PN_OUTER_MAX), PN_OK);
    CHECK_INT(usb_out_room(&q), 1);
    CHECK(!q.want);
    CHECK_INT(usb_out_put(&q, PN_CH_CTL_TX, f, PN_OUTER_MAX), PN_OK);
    CHECK_INT(usb_out_room(&q), 0);             /* 问过一次、答了 0，腾出来就得通知 */
    CHECK(!usb_out_eat(&q, 100));
    CHECK(usb_out_eat(&q, PN_OUTER_BUF - 100)); /* 空出一半：通知一次 */
    CHECK(!usb_out_eat(&q, 10));                /* 不重复通知 */
    CHECK_INT(usb_out_put(&q, PN_CH_CTL_TX, f, PN_OUTER_MAX), PN_OK);
    CHECK_INT(usb_out_put(&q, PN_CH_CTL_TX, f, 100), PN_E_AGAIN);
    usb_out_clear(&q);
    CHECK_INT(usb_out_peek(&q, &p), 0);
    CHECK(!q.want);
    CHECK_INT(usb_out_put(&q, PN_CH_DEV_INFO, NULL, 0), PN_OK);                 /* 空帧也是一帧 */
    CHECK_INT(usb_out_peek(&q, &p), 6);
    free(buf);
}

/* ---------- 插拔 ---------- */

typedef struct { int64_t t; bool fresh, mounted, asleep; usb_plug_ev_t want; } plug_t;
static void plugs(const char *name, const plug_t *s, int n)
{
    usb_plug_t p = { 0 };
    for (int i = 0; i < n; i++) {
        const usb_plug_ev_t ev = usb_plug_step(&p, s[i].t, s[i].fresh, s[i].mounted, s[i].asleep);
        if (ev != s[i].want) PN_FAIL_("%s 第 %d 步（%lld ms）= %d，应为 %d", name, i, (long long)s[i].t, ev, s[i].want);
        pn_checks++;
    }
}
#define PLUGS(name, ...) do { static const plug_t s_[] = { __VA_ARGS__ }; plugs(name, s_, (int)PN_ARRAY_LEN(s_)); } while (0)

PN_TEST(plugging)
{
    enum { M = 1, Z = 1 };
    PLUGS("插电脑再拔", { 0, 0, 0, 0, USB_PLUG_SAME }, { 500, 1, M, 0, USB_PLUG_IN }, { 600, 0, M, 0, USB_PLUG_SAME },
          { 9000, 0, M, Z, USB_PLUG_SAME }, { 10900, 0, M, Z, USB_PLUG_SAME }, { 11000, 0, M, Z, USB_PLUG_OUT }, { 99000, 0, M, Z, USB_PLUG_SAME });
    PLUGS("充电头：从来不枚举", { 0, 0, 0, 0, USB_PLUG_SAME }, { 5000, 0, 0, 0, USB_PLUG_SAME }, { 60000, 0, 0, 0, USB_PLUG_SAME });
    PLUGS("电脑睡着又醒，没再枚举", { 0, 1, M, 0, USB_PLUG_IN }, { 1000, 0, M, Z, USB_PLUG_SAME }, { 3000, 0, M, Z, USB_PLUG_OUT },
          { 60000, 0, M, 0, USB_PLUG_SAME }, { 60100, 0, M, 0, USB_PLUG_IN });
    PLUGS("总线静了一下就回来：不算", { 0, 1, M, 0, USB_PLUG_IN }, { 1000, 0, M, Z, USB_PLUG_SAME }, { 2900, 0, M, 0, USB_PLUG_SAME }, { 2950, 0, M, Z, USB_PLUG_SAME }, { 4900, 0, M, Z, USB_PLUG_SAME });
    PLUGS("拔掉后插充电头，接触时乱跳", { 0, 1, M, 0, USB_PLUG_IN }, { 1000, 0, M, Z, USB_PLUG_SAME }, { 3000, 0, M, Z, USB_PLUG_OUT },
          { 8000, 0, M, 0, USB_PLUG_SAME }, { 8003, 0, M, Z, USB_PLUG_SAME }, { 8200, 0, M, Z, USB_PLUG_SAME });
    PLUGS("两秒内换到另一台电脑", { 0, 1, M, 0, USB_PLUG_IN }, { 1000, 0, M, Z, USB_PLUG_SAME }, { 2000, 1, M, 0, USB_PLUG_SWAP }, { 2100, 0, M, 0, USB_PLUG_SAME });
    PLUGS("电脑复位了口，中间看到了没配置", { 0, 1, M, 0, USB_PLUG_IN }, { 1000, 0, 0, 0, USB_PLUG_OUT }, { 1300, 1, M, 0, USB_PLUG_IN });
    PLUGS("拔掉很久后再插", { 0, 1, M, 0, USB_PLUG_IN }, { 1000, 0, M, Z, USB_PLUG_SAME }, { 3000, 0, M, Z, USB_PLUG_OUT }, { 90000, 1, M, 0, USB_PLUG_IN });
    PLUGS("刚配置好就让我们睡", { 0, 1, M, Z, USB_PLUG_IN }, { 1900, 0, M, Z, USB_PLUG_SAME }, { 2000, 0, M, Z, USB_PLUG_OUT });
}

/* ---------- 录音盘 ---------- */

PN_TEST(disk)
{
    usb_disk_t d = { 0 };
    CHECK_INT(usb_disk_poll(&d), USB_DISK_NONE);
    CHECK(!usb_disk_read_ok(&d, 0, 1, 0));
    CHECK(!usb_disk_idle(&d, 1 << 30));
    usb_disk_put(&d, 1000, 5000);
    CHECK(!usb_disk_read_ok(&d, 0, 1, 5000));   /* 没告诉它「换过了」之前不给读，免得它拿旧盘的分区来读新盘 */
    CHECK_INT(usb_disk_poll(&d), USB_DISK_CHANGED);
    CHECK_INT(usb_disk_poll(&d), USB_DISK_OK);
    CHECK(usb_disk_read_ok(&d, 0, 16, 6000));
    CHECK(usb_disk_read_ok(&d, 999, 1, 6000));
    CHECK(!usb_disk_read_ok(&d, 999, 2, 6000));
    CHECK(!usb_disk_read_ok(&d, 1000, 1, 6000));
    CHECK(!usb_disk_read_ok(&d, 0xFFFFFFFFu, 16, 6000));
    CHECK(!usb_disk_idle(&d, 6000 + USB_DISK_IDLE_MS - 1));
    usb_disk_poll(&d);                          /* 电脑一直在问「好了没」，不算在用 */
    CHECK(usb_disk_idle(&d, 6000 + USB_DISK_IDLE_MS));
    usb_disk_pull(&d);
    CHECK_INT(usb_disk_poll(&d), USB_DISK_NONE);
    CHECK(!usb_disk_idle(&d, 1LL << 40));
    usb_disk_put(&d, 500, 0);                   /* 第二次借：又要重新说一遍「换过了」 */
    CHECK_INT(usb_disk_poll(&d), USB_DISK_CHANGED);
}

/* ---------- 回传花样 ---------- */

PN_TEST(echo_pattern)
{
    enum { N = 3 * USB_ECHO_BLOCK };
    static uint8_t b[N];
    for (uint32_t i = 0; i < N; i++) { const uint32_t k = i % USB_ECHO_BLOCK; b[i] = (uint8_t)(k * 7 + (k >> 5)); }
    CHECK_INT(usb_echo_check(b, N, 0), 0);
    for (size_t at = 0, n = 1; at < N; at += n, n = (n * 31 + 7) % 900 + 1) CHECK_INT(usb_echo_check(b + at, PN_MIN(n, N - at), (uint32_t)at), 0);
    b[5000] ^= 0x10;
    CHECK_INT(usb_echo_check(b, N, 0), 1);
    b[5000] ^= 0x10;
    static const size_t LOST[] = { 1, 64, 512, 1024, 2048, 4096 };              /* 丢一段，后面的全对不上 */
    for (size_t i = 0; i < PN_ARRAY_LEN(LOST); i++) CHECK(usb_echo_check(b + LOST[i], N - LOST[i], 0) > (N - LOST[i]) / 2);
    static const uint8_t HEAD[8] = { 0, 7, 14, 21, 28, 35, 42, 49 };            /* test_pn_usb.py 里对的是同一组数 */
    CHECK_MEM(b, HEAD, 8);
    CHECK_INT(b[4092], 0x63);
}

PN_MAIN()
