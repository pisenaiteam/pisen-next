#include "pn_test.h"
#include "bl_ndef.h"

#define CAP (BL_NFC_MAX_BLKS * BL_NFC_BLK)

PN_TEST(https_url_bytes)
{
    uint8_t b[CAP];
    CHECK_INT(bl_ndef_build("https://a.cn/x", b), 1);
    static const uint8_t want[16] = { 0x03, 11, 0xD1, 0x01, 7, 'U', 0x04, 'a', '.', 'c', 'n', '/', 'x', 0xFE, 0, 0 };
    CHECK_MEM(b, want, 16);
}

PN_TEST(prefixes)
{
    static const struct { const char *u; uint8_t code; const char *rest; } t[] = {
        { "https://www.pisen.com", 0x02, "pisen.com" }, { "http://www.a.cn", 0x01, "a.cn" },
        { "http://a.cn", 0x03, "a.cn" },                { "weixin://x", 0x00, "weixin://x" },
    };
    for (size_t i = 0; i < PN_ARRAY_LEN(t); i++) {
        uint8_t b[CAP];
        CHECK(bl_ndef_build(t[i].u, b) > 0);
        CHECK_INT(b[6], t[i].code);
        CHECK_MEM(b + 7, t[i].rest, strlen(t[i].rest));
        CHECK_INT(b[4], 1 + strlen(t[i].rest));
        CHECK_INT(b[1], 4 + b[4]);
        CHECK_INT(b[7 + strlen(t[i].rest)], 0xFE);
    }
}

PN_TEST(empty_clears)
{
    uint8_t b[CAP];
    CHECK_INT(bl_ndef_build("", b), 1);
    static const uint8_t want[16] = { 0x03, 0x00, 0xFE };
    CHECK_MEM(b, want, 16);
}

PN_TEST(longest_and_too_long)
{
    char u[400];
    uint8_t b[CAP];
    memset(u, 'a', sizeof u);
    u[PN_S_URL - 1] = 0;                               /* 核心给的最长 */
    const int n = bl_ndef_build(u, b);
    CHECK_INT(n, 9);
    CHECK(n <= BL_NFC_MAX_BLKS);
    CHECK_INT(b[7 + PN_S_URL - 1], 0xFE);
    u[PN_S_URL - 1] = 'a';
    u[PN_S_URL] = 0;
    CHECK_INT(bl_ndef_build(u, b), PN_E_TOOBIG);
    memcpy(u, "https://", 8);                          /* 前缀省下来的 8 个字节能用上 */
    u[PN_S_URL + 7] = 0;
    CHECK(bl_ndef_build(u, b) > 0);
}

PN_TEST(block0)
{
    uint8_t out[16];
    const uint8_t fresh[16] = { 0x04, 1, 2, 3, 4, 5, 6, 0, 0x44, 0, 0, 0, 0, 0, 0, 0 };
    CHECK(bl_ndef_block0(fresh, out));
    CHECK_INT(out[0], 0xAA);                           /* 绝不能把读回来的 04h 写回去 */
    CHECK_INT(out[10], 0);
    CHECK_INT(out[11], 0);
    static const uint8_t cc[4] = { 0xE1, 0x10, 0x6D, 0x0F };
    CHECK_MEM(out + 12, cc, 4);
    uint8_t done[16];
    memcpy(done, fresh, 16);
    memcpy(done + 12, cc, 4);
    CHECK(!bl_ndef_block0(done, out));                 /* 序列号部分不参加比较 */
    done[10] = 1;
    CHECK(bl_ndef_block0(done, out));                  /* 锁位被置过：写 0 解开 */
}

/* 照计划写一遍；每写一步都检查第一块：要么是旧的、要么是空的、要么全部写完了 */
static void apply(const char *from, const char *to, int want_writes)
{
    uint8_t cur[CAP], want[CAP];
    bl_ndef_build(from, cur);
    const int n = bl_ndef_build(to, want);
    uint8_t old1[16];
    memcpy(old1, cur, 16);
    bl_nfc_wr_t w[BL_NFC_MAX_WRITES];
    const int k = bl_ndef_plan(cur, want, n, w);
    CHECK_INT(k, want_writes);
    for (int i = 0; i < k; i++) {
        CHECK(w[i].blk >= BL_NFC_USER_BLK && w[i].blk < BL_NFC_USER_BLK + n);
        memcpy(cur + (w[i].blk - BL_NFC_USER_BLK) * 16, w[i].data, 16);
        if (i < k - 1) {
            CHECK(cur[0] == 0x03 && cur[1] == 0x00);
        }
    }
    CHECK_MEM(cur, want, (size_t)n * 16);
}

PN_TEST(plan)
{
    apply("https://a.cn/1234567890123456789", "https://a.cn/1234567890123456789", 0);     /* 没变不写 */
    apply("", "https://a.cn/x", 1);
    apply("", "https://a.cn/1234567890123456789", 3);          /* 两块：清空、后一块、第一块 */
    apply("https://a.cn/1234567890123456789", "", 1);          /* 清掉只动第一块 */
    apply("https://a.cn/1234567890123456789", "https://a.cn/1234567890123456780", 1);
    char a[PN_S_URL], b[PN_S_URL];
    memset(a, 'a', sizeof a);
    memset(b, 'b', sizeof b);
    a[PN_S_URL - 1] = b[PN_S_URL - 1] = 0;
    apply(a, b, BL_NFC_MAX_WRITES);
}

PN_TEST(only_last_block_differs)
{
    /* 只差后面一块：一次写完，不用先清空 */
    uint8_t cur[CAP], want[CAP];
    bl_ndef_build("https://a.cn/123456789012", cur);
    const int n = bl_ndef_build("https://a.cn/123456789013", want);
    bl_nfc_wr_t w[BL_NFC_MAX_WRITES];
    CHECK_INT(n, 2);
    CHECK_INT(bl_ndef_plan(cur, want, n, w), 1);
    CHECK_INT(w[0].blk, 2);
}

PN_MAIN()
