/* 基础工具：文字、校验、时间、环、分帧 */
#include "fake.h"
#include <pthread.h>

PN_TEST(copy_never_cuts_a_char)
{
    char d[8];
    PN_COPY(d, "中文字");  CHECK_STR(d, "中文");               /* 7 字节放得下两个字 */
    PN_COPY(d, "ab中文");  CHECK_STR(d, "ab中");
    PN_COPY(d, NULL);      CHECK_STR(d, "");
    PN_COPY(d, "1234567"); CHECK_STR(d, "1234567");
    char e[5];
    PN_FMT(e, "%s", "a😀b"); CHECK_STR(e, "a");                 /* 表情 4 字节，剩 3 字节放不下 */
    char g[6];
    PN_FMT(g, "%s", "a😀b"); CHECK_STR(g, "a😀");
    PN_FMT(d, "%d 分钟", 5); CHECK_STR(d, "5 分");
    CHECK_INT(pn_utf8_count("a中😀"), 3);
}

PN_TEST(utf8_valid)
{
    CHECK(pn_utf8_valid("a中😀", 8));
    CHECK(pn_utf8_valid("", 0));
    CHECK(!pn_utf8_valid("\xE4\xB8", 2));                        /* 半个字 */
    CHECK(!pn_utf8_valid("\xC0\x80", 2));                        /* 过长编码 */
    CHECK(!pn_utf8_valid("\xED\xA0\x80", 3));                    /* 代理区 */
    CHECK(!pn_utf8_valid("\x80", 1));
    CHECK(!pn_utf8_valid("\xF5\x80\x80\x80", 4));
}

PN_TEST(id_is_safe_as_file_name)
{
    CHECK(pn_id_ok("rc-20261126-1405"));
    CHECK(pn_id_ok("a.b_c:d"));
    CHECK(!pn_id_ok("")); CHECK(!pn_id_ok(NULL)); CHECK(!pn_id_ok("../etc")); CHECK(!pn_id_ok("a/b")); CHECK(!pn_id_ok("中文"));
    CHECK(pn_id_ok("12345678901234567890123456789012"));
    CHECK(!pn_id_ok("123456789012345678901234567890123"));
}

PN_TEST(checksums)
{
    CHECK_INT(pn_crc32(0, "123456789", 9), 0xCBF43926);
    CHECK_INT(pn_crc32(pn_crc32(0, "1234", 4), "56789", 5), 0xCBF43926);
    CHECK_INT(pn_crc16("123456789", 9), 0x29B1);
    char h[9]; pn_hex(h, "\x00\xff\x1a\x2b", 4); CHECK_STR(h, "00ff1a2b");
    uint8_t b[4]; CHECK(pn_unhex(b, 4, "00FF1a2b")); CHECK_MEM(b, "\x00\xff\x1a\x2b", 4);
    CHECK(!pn_unhex(b, 4, "00ff1a2")); CHECK(!pn_unhex(b, 4, "00ff1a2bcc")); CHECK(!pn_unhex(b, 4, "00ff1a2g")); CHECK(!pn_unhex(b, 4, NULL));
    CHECK(pn_mem_eq("abc", "abc", 3)); CHECK(!pn_mem_eq("abc", "abd", 3));
}

PN_TEST(calendar_math)
{
    pn_tm_t t;
    pn_tm(1795673100000LL, 480, &t);                             /* 2026-11-26 14:05 +08:00，周四 */
    CHECK_INT(t.year, 2026); CHECK_INT(t.mon, 11); CHECK_INT(t.day, 26); CHECK_INT(t.hour, 14); CHECK_INT(t.min, 5); CHECK_INT(t.wday, 4);
    CHECK_INT(pn_tm_to_epoch(&t, 480), 1795673100000LL);
    /* 2000–2100 每隔 11 天 7 小时来回换算一次 */
    for (int64_t e = 946684800000LL; e < 4102444800000LL; e += 11LL * 86400000 + 7LL * 3600000) {
        pn_tm(e, -330, &t);
        if (pn_tm_to_epoch(&t, -330) != e) { CHECK_INT(pn_tm_to_epoch(&t, -330), e); break; }
    }
    t = (pn_tm_t){ .year = 2028, .mon = 2, .day = 29 };
    int64_t e = pn_tm_to_epoch(&t, 480);
    pn_tm(e + 86400000, 480, &t); CHECK_INT(t.mon, 3); CHECK_INT(t.day, 1);
    CHECK_INT(pn_day(e, 480), pn_day(e + 86399999, 480)); CHECK_INT(pn_day(e + 86400000, 480), pn_day(e, 480) + 1);
    CHECK_INT(pn_day_start(e + 5000000, 480), e);
}

PN_TEST(time_text)
{
    const int64_t now = 1795673100000LL; char s[64]; const int64_t H = 3600000, D = 86400000;
    pn_fmt_hm(s, sizeof s, now, 480); CHECK_STR(s, "14:05");
    pn_fmt_date(s, sizeof s, now, 480); CHECK_STR(s, "周四 11月26日");
    pn_fmt_when(s, sizeof s, now + H, now, 480); CHECK_STR(s, "15:05");
    pn_fmt_when(s, sizeof s, now - D + 2 * H, now, 480); CHECK_STR(s, "昨天 16:05");
    pn_fmt_when(s, sizeof s, now + D, now, 480); CHECK_STR(s, "明天 14:05");
    pn_fmt_when(s, sizeof s, now + 4 * D, now, 480); CHECK_STR(s, "周一 14:05");
    pn_fmt_when(s, sizeof s, now + 9 * D, now, 480); CHECK_STR(s, "12月5日");
    pn_fmt_when(s, sizeof s, now - 3 * D, now, 480); CHECK_STR(s, "11月23日");
    pn_fmt_clock(s, sizeof s, 249000); CHECK_STR(s, "04:09");
    pn_fmt_clock(s, sizeof s, 3723000); CHECK_STR(s, "1:02:03");
    pn_fmt_span(s, sizeof s, 25); CHECK_STR(s, "25 分钟");
    pn_fmt_span(s, sizeof s, 180); CHECK_STR(s, "3 小时");
    pn_fmt_span(s, sizeof s, 200); CHECK_STR(s, "3 小时 20 分");
    pn_fmt_span(s, sizeof s, 1860); CHECK_STR(s, "31 小时");
    pn_fmt_size(s, sizeof s, 820000); CHECK_STR(s, "820 KB");
    pn_fmt_size(s, sizeof s, 12345678); CHECK_STR(s, "12.3 MB");
    pn_fmt_size(s, sizeof s, 1234567890); CHECK_STR(s, "1.2 GB");
}

static pn_ring_t R; static uint8_t RB[4096];
static void *producer(void *u)
{
    uint8_t p[256];
    for (uint32_t i = 0; i < 200000; i++) {
        uint16_t n = (uint16_t)(1 + i % 250);
        memset(p, (int)(i & 255), n);
        while (!pn_ring_put(&R, i, p, n)) { }
    }
    return NULL;
}
PN_TEST(ring_two_threads)
{
    pn_ring_init(&R, RB, sizeof RB);
    pthread_t t; pthread_create(&t, NULL, producer, NULL);
    uint8_t p[256]; uint32_t tag, bad = 0;
    for (uint32_t i = 0; i < 200000;) {
        int n = pn_ring_get(&R, &tag, p, sizeof p);
        if (n < 0) continue;
        if (tag != i || n != (int)(1 + i % 250) || p[0] != (i & 255) || p[n - 1] != (i & 255)) bad++;
        i++;
    }
    pthread_join(t, NULL);
    CHECK_INT(bad, 0); CHECK_INT(pn_ring_used(&R), 0);
}
PN_TEST(ring_full_and_small_buffer)
{
    uint8_t b[64], p[40] = { 0 }; pn_ring_t r; uint32_t tag; uint16_t n;
    pn_ring_init(&r, b, 64);
    CHECK(pn_ring_put(&r, 1, p, 40)); CHECK(!pn_ring_put(&r, 2, p, 40)); CHECK_INT(atomic_load(&r.dropped), 1);
    CHECK_INT(pn_ring_peek(&r, &tag, &n), 1); CHECK_INT(n, 40);
    CHECK_INT(pn_ring_get(&r, &tag, p, 10), -2); CHECK_INT(pn_ring_get(&r, &tag, p, 10), -1);
    CHECK(pn_ring_put(&r, 3, "x", 1)); pn_ring_clear(&r); CHECK_INT(pn_ring_peek(&r, &tag, &n), 0);
}

PN_TEST(frames_round_trip)
{
    uint8_t body[3000], fr[512], rb[8192]; const uint8_t *out; uint16_t len, off, next;
    for (int i = 0; i < 3000; i++) body[i] = (uint8_t)(i * 7);
    size_t mtus[] = { 9, 20, 182, 244, 509, 512 };
    for (size_t k = 0; k < PN_ARRAY_LEN(mtus); k++) for (uint16_t total = 0; total <= 3000; total = (uint16_t)(total ? total * 3 - 1 : 1)) {
        pn_reasm_t r = { .buf = rb, .cap = sizeof rb }; pn_fhdr_t h; int got = 0;
        off = 0;
        do {
            size_t n = pn_frame_cut(fr, mtus[k], PN_MAGIC_CTL, PN_F_NEED_ACK, 3, 77, body, total, off, &next);
            CHECK(n >= 8 && n <= mtus[k]);
            got = pn_reasm_push(&r, fr, n, &h, &out, &len);
            off = next;
        } while (off < total);
        REQUIRE(got == 1); CHECK_INT(len, total); CHECK_MEM(out, body, total); CHECK_INT(h.seq, 77); CHECK_INT(h.id, 3); CHECK(h.flags & PN_F_NEED_ACK); CHECK_INT(r.bad, 0);
    }
}
PN_TEST(frames_bad_input)
{
    uint8_t rb[64], a[40], b[40]; const uint8_t *out; uint16_t len, next; pn_fhdr_t h;
    pn_reasm_t r = { .buf = rb, .cap = sizeof rb };
    const uint8_t body[60] = "0123456789012345678901234567890123456789";
    size_t na = pn_frame_cut(a, 28, PN_MAGIC_CTL, 0, 0, 1, body, 50, 0, &next);
    size_t nb = pn_frame_cut(b, 28, PN_MAGIC_CTL, 0, 0, 1, body, 50, next, &next);
    CHECK_INT(pn_reasm_push(&r, b, nb, &h, &out, &len), -1);                       /* 缺首片 */
    CHECK_INT(pn_reasm_push(&r, a, na, &h, &out, &len), 0);
    CHECK_INT(pn_reasm_push(&r, a, na, &h, &out, &len), 0); CHECK_INT(r.bad, 2);   /* 没收完又来首片：丢上一条，从新的开始 */
    b[4] = 9; CHECK_INT(pn_reasm_push(&r, b, nb, &h, &out, &len), -1);             /* 消息号不同 */
    CHECK_INT(pn_reasm_push(&r, (const uint8_t *)"\x43\x01", 2, &h, &out, &len), -1);
    CHECK_INT(pn_reasm_push(&r, (const uint8_t *)"\x43\x02\x03\0\0\0\0\0", 8, &h, &out, &len), -1);   /* 版本不对 */
    CHECK_INT(pn_reasm_push(&r, (const uint8_t *)"\x43\x01\x01\0\x01\0\xff\xff", 8, &h, &out, &len), -1);  /* 声明的长度比缓冲大 */
    uint8_t big[70]; memset(big, 0, sizeof big); memcpy(big, "\x43\x01\x01\0\x01\0\x0a\0", 8);
    CHECK_INT(pn_reasm_push(&r, big, 30, &h, &out, &len), -1);                     /* 内容比声明的多 */
    /* 随机垃圾不能崩 */
    uint32_t x = 1;
    for (int i = 0; i < 20000; i++) { uint8_t g[64]; for (int k = 0; k < 64; k++) { x = x * 1103515245 + 12345; g[k] = (uint8_t)(x >> 16); } g[0] = 0x43; g[1] = 1; g[6] &= 63; g[7] = 0; pn_reasm_push(&r, g, x % 64, &h, &out, &len); }
}

PN_TEST(enum_order_matches_protocol)
{
    for (int i = 0; i < PN_CAP_COUNT; i++) CHECK(PN_CAP_NAMES[i] && *PN_CAP_NAMES[i]);
    CHECK_STR(PN_CAP_NAMES[PN_CAP_SD], "sd"); CHECK_STR(PN_CAP_NAMES[PN_CAP_MIC], "mic"); CHECK_STR(PN_CAP_NAMES[PN_CAP_ANCS], "ancs");
    CHECK_STR(PN_CAP_NAMES[PN_CAP_USB_DRIVE], "usb_drive"); CHECK_STR(PN_CAP_NAMES[PN_CAP_LOCAL_ISSUER], "local_issuer");
    CHECK_INT(PN_LAYER_HW, PNE_LAYER_HARDWARE); CHECK_INT(PN_LAYER_FW, PNE_LAYER_FIRMWARE); CHECK_INT(PN_LAYER_USER, PNE_LAYER_USER); CHECK_INT(PN_LAYER_CLOUD, PNE_LAYER_CLOUD);
    CHECK_INT(PN_RK_CALL, PNE_REC_KIND_CALL); CHECK_INT(PN_PLAY_FAILED, PNE_PLAY_ST_FAILED); CHECK_INT(PN_WIFI_FAILED, PNE_WIFI_ST_FAILED); CHECK_INT(PN_BOOT_OTA, PNE_BOOT_WHY_OTA);
}
PN_MAIN()
