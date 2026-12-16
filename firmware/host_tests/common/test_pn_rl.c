/* pn_rl 编解码：每种类型的最短长度、截断、版本不对、超长、定长头加变长数据 */
#include "pn_test.h"
#include "pn_rl.h"

/* 长度按 pn_rl.h 的字段一个一个手算，不用 sizeof：结构体被人改了大小，这里就会报出来 */
static const struct { uint8_t type; int min; const char *name; } k[] = {
    { 0x01, 1 + 1 + 1 + 1 + 8 + 4 + 2 + 1 + 6 + 24, "E_BOOT" },
    { 0x02, 1 + 1 + 2 + 2, "E_CONN" },
    { 0x03, 1 + 1, "E_DISC" },
    { 0x04, 1 + 2, "E_MTU" },
    { 0x05, 1 + 1 + 1 + 1 + 1 + 2, "E_ENC" },
    { 0x06, 1 + 4, "E_NUMCMP" },
    { 0x07, 1 + 1 + 1, "E_SUB" },
    { 0x08, 1 + 1, "E_RX" },
    { 0x09, 1 + 2 + 2, "E_CREDIT" },
    { 0x0A, 2, "E_REJECT" },
    { 0x0B, 1 + 2, "E_PAIR_END" },
    { 0x10, 1, "E_NFC_FD" },
    { 0x11, 8 + 1 + 1, "E_TIME" },
    { 0x12, 1, "E_ALARM" },
    { 0x20, 1, "E_ANCS_STATE" },
    { 0x21, 1 + 1 + 1 + 1 + 4, "E_ANCS_NOTIF" },
    { 0x22, 4 + 1 + 1, "E_ANCS_ATTR" },
    { 0x23, 4 + 1 + 2, "E_ANCS_RESULT" },
    { 0x30, 1, "E_SLEEP_ACK" },
    { 0x31, 4 * 7 + 1 + 1 + 2, "E_STATS" },
    { 0x32, 1, "E_LOG" },
    { 0x33, 1 + 1 + 4 + 4, "E_DIAG" },
    { 0x80, 1 + 1 + 24, "C_HELLO" },
    { 0x81, 1 + 1, "C_TX" },
    { 0x82, 1 + 1, "C_CACHE" },
    { 0x83, 1 + 1 + 2 + 2 + 12, "C_ADV" },
    { 0x84, 1 + 1 + 2, "C_PAIR_WINDOW" },
    { 0x85, 1 + 1, "C_NUMCMP" },
    { 0x86, 1, "C_SECURITY" },
    { 0x87, 1, "C_DISCONNECT" },
    { 0x88, 1, "C_BOND_CLEAR" },
    { 0x89, 0, "C_ADDR_ROTATE" },
    { 0x8A, 1 + 1, "C_CONN_PROFILE" },
    { 0x90, 8 + 1 + 1, "C_TIME_SET" },
    { 0x91, 0, "C_TIME_GET" },
    { 0x92, 1 + 8, "C_ALARM_SET" },
    { 0xA0, 1, "C_ANCS_ENABLE" },
    { 0xA1, 4 + 2 + 2, "C_ANCS_GET" },
    { 0xA2, 4 + 1, "C_ANCS_ACT" },
    { 0xB0, 1, "C_SLEEP" },
    { 0xB1, 0, "C_WAKE_ACK" },
    { 0xB2, 1, "C_BATT" },
    { 0xB3, 0, "C_STATS_GET" },
    { 0xB4, 1 + 4, "C_DIAG" },
};
#define N_TYPES ((int)(sizeof(k) / sizeof(k[0])))

static uint8_t s_body[PN_RL_MAX + 16];

static void fill(void)
{
    for (size_t i = 0; i < sizeof(s_body); i++) {
        s_body[i] = (uint8_t)(i * 7 + 3);
    }
}

PN_TEST(min_len_and_name_of_every_type)
{
    int known = 0;
    for (int t = 0; t < 256; t++) {
        int want = -1;
        const char *name = "?";
        for (int i = 0; i < N_TYPES; i++) {
            if (k[i].type == t) {
                want = k[i].min;
                name = k[i].name;
                known++;
            }
        }
        CHECK_INT(pn_rl_min_len((uint8_t)t), want);
        CHECK_STR(pn_rl_name((uint8_t)t), name);
    }
    CHECK_INT(known, N_TYPES);
}

PN_TEST(every_type_round_trip_at_min_len)
{
    fill();
    for (int i = 0; i < N_TYPES; i++) {
        uint8_t buf[128];
        const size_t min = (size_t)k[i].min;
        const size_t n = pn_rl_pack(buf, sizeof(buf), k[i].type, (uint16_t)(i + 1), 0x1234,
                                    min ? s_body : NULL, min, NULL, 0);
        CHECK_INT(n, 8 + min);
        pn_rl_hdr_t h;
        const uint8_t *body = NULL;
        REQUIRE(pn_rl_parse(buf, n, &h, &body));
        CHECK_INT(h.ver, 1);
        CHECK_INT(h.type, k[i].type);
        CHECK_INT(h.seq, i + 1);
        CHECK_INT(h.re, 0x1234);
        CHECK_INT(h.len, min);
        CHECK(body == buf + 8);
        CHECK_MEM(body, s_body, min);
    }
}

PN_TEST(every_type_one_byte_short_is_refused)
{
    fill();
    for (int i = 0; i < N_TYPES; i++) {
        if (k[i].min == 0) {
            continue;
        }
        uint8_t buf[128];
        const size_t shorter = (size_t)k[i].min - 1;
        CHECK_INT(pn_rl_pack(buf, sizeof(buf), k[i].type, 1, 0, s_body, shorter, NULL, 0), 0);
        /* 绕过 pack 手工拼一条短的，parse 也要拦住 */
        const pn_rl_hdr_t h = { PN_RL_VER, k[i].type, 1, 0, (uint16_t)shorter };
        memcpy(buf, &h, 8);
        memcpy(buf + 8, s_body, shorter);
        pn_rl_hdr_t out;
        const uint8_t *body;
        CHECK(!pn_rl_parse(buf, 8 + shorter, &out, &body));
    }
}

PN_TEST(truncated_on_the_wire)
{
    const pn_rl_conn_t c = { 1, 1, 247, 24 };
    uint8_t buf[64];
    const size_t n = pn_rl_pack(buf, sizeof(buf), PN_RL_E_CONN, 9, 0, &c, sizeof(c), NULL, 0);
    CHECK_INT(n, 14);
    pn_rl_hdr_t h;
    const uint8_t *body;
    for (size_t cut = 0; cut < n; cut++) {
        CHECK(!pn_rl_parse(buf, cut, &h, &body));
    }
    /* 比头里说的长也不收：说明两边对不上 */
    CHECK(!pn_rl_parse(buf, n + 1, &h, &body));
    CHECK(pn_rl_parse(buf, n, &h, &body));
    CHECK(!pn_rl_parse(NULL, n, &h, &body));
}

PN_TEST(wrong_version_or_type)
{
    uint8_t buf[16];
    const uint8_t lvl = PN_RL_SLEEP_LIGHT;
    const size_t n = pn_rl_pack(buf, sizeof(buf), PN_RL_C_SLEEP, 1, 0, &lvl, 1, NULL, 0);
    pn_rl_hdr_t h;
    const uint8_t *body;
    CHECK(pn_rl_parse(buf, n, &h, &body));
    buf[0] = PN_RL_VER + 1;
    CHECK(!pn_rl_parse(buf, n, &h, &body));
    buf[0] = 0;
    CHECK(!pn_rl_parse(buf, n, &h, &body));
    buf[0] = PN_RL_VER;
    buf[1] = 0x7F;
    CHECK(!pn_rl_parse(buf, n, &h, &body));
    CHECK_INT(pn_rl_pack(buf, sizeof(buf), 0x7F, 1, 0, &lvl, 1, NULL, 0), 0);
}

PN_TEST(fixed_head_plus_variable_data)
{
    fill();
    static uint8_t buf[PN_RL_MAX];
    const pn_rl_data_t d = { 1, 0x11 };
    static const size_t lens[] = { 0, 1, 2, 20, 244, 495, 512, 4000 };
    for (size_t i = 0; i < sizeof(lens) / sizeof(lens[0]); i++) {
        const size_t n = pn_rl_pack(buf, sizeof(buf), PN_RL_C_TX, 5, 0, &d, sizeof(d), s_body, lens[i]);
        CHECK_INT(n, 8 + 2 + lens[i]);
        pn_rl_hdr_t h;
        const uint8_t *body;
        REQUIRE(pn_rl_parse(buf, n, &h, &body));
        CHECK_INT(h.len, 2 + lens[i]);
        CHECK_INT(((const pn_rl_data_t *)body)->conn, 1);
        CHECK_INT(((const pn_rl_data_t *)body)->chan, 0x11);
        CHECK_MEM(body + 2, s_body, lens[i]);
    }
}

PN_TEST(size_limits)
{
    fill();
    static uint8_t buf[PN_RL_MAX + 8];
    const pn_rl_data_t d = { 0, 0x13 };
    const size_t most = PN_RL_MAX - 8 - 2;
    const size_t n = pn_rl_pack(buf, sizeof(buf), PN_RL_E_RX, 1, 0, &d, 2, s_body, most);
    CHECK_INT(n, PN_RL_MAX);
    pn_rl_hdr_t h;
    const uint8_t *body;
    CHECK(pn_rl_parse(buf, n, &h, &body));
    CHECK_INT(pn_rl_pack(buf, sizeof(buf), PN_RL_E_RX, 1, 0, &d, 2, s_body, most + 1), 0);
    /* 收到一条超长的：头和实际长度一致也不收 */
    const pn_rl_hdr_t big = { PN_RL_VER, PN_RL_E_RX, 1, 0, PN_RL_MAX - 8 + 1 };
    memcpy(buf, &big, 8);
    CHECK(!pn_rl_parse(buf, PN_RL_MAX + 1, &h, &body));
    /* 输出放不下 */
    CHECK_INT(pn_rl_pack(buf, 8 + 2 + 9, PN_RL_E_RX, 1, 0, &d, 2, s_body, 10), 0);
    CHECK_INT(pn_rl_pack(buf, 8 + 2 + 10, PN_RL_E_RX, 1, 0, &d, 2, s_body, 10), 20);
    /* 两个长度相加会回绕的情况 */
    CHECK_INT(pn_rl_pack(buf, sizeof(buf), PN_RL_E_RX, 1, 0, &d, 2, s_body, SIZE_MAX - 1), 0);
    CHECK_INT(pn_rl_pack(buf, sizeof(buf), PN_RL_E_RX, 1, 0, s_body, SIZE_MAX, s_body, 2), 0);
}

PN_TEST(bad_arguments)
{
    uint8_t buf[32];
    const uint8_t one = 1;
    CHECK_INT(pn_rl_pack(NULL, 32, PN_RL_C_SLEEP, 1, 0, &one, 1, NULL, 0), 0);
    CHECK_INT(pn_rl_pack(buf, sizeof(buf), PN_RL_C_SLEEP, 1, 0, NULL, 1, NULL, 0), 0);
    CHECK_INT(pn_rl_pack(buf, sizeof(buf), PN_RL_C_SLEEP, 1, 0, &one, 1, NULL, 1), 0);
    CHECK_INT(pn_rl_pack(buf, 7, PN_RL_C_WAKE_ACK, 1, 0, NULL, 0, NULL, 0), 0);
    CHECK_INT(pn_rl_pack(buf, 8, PN_RL_C_WAKE_ACK, 1, 0, NULL, 0, NULL, 0), 8);
}

PN_TEST(longer_body_than_min_is_accepted)
{
    /* 以后在结构体末尾加字段时，老固件仍能读前面的部分 */
    uint8_t buf[64];
    uint8_t conn[sizeof(pn_rl_conn_t) + 4] = { 1, 0, 23, 0, 24, 0, 9, 9, 9, 9 };
    const size_t n = pn_rl_pack(buf, sizeof(buf), PN_RL_E_CONN, 1, 0, conn, sizeof(conn), NULL, 0);
    pn_rl_hdr_t h;
    const uint8_t *body;
    REQUIRE(pn_rl_parse(buf, n, &h, &body));
    CHECK_INT(h.len, sizeof(conn));
}

PN_TEST(little_endian_on_the_wire)
{
    uint8_t buf[32];
    const pn_rl_numcmp_t c = { 0, 123456 };
    CHECK_INT(pn_rl_pack(buf, sizeof(buf), PN_RL_E_NUMCMP, 0x0102, 0x0304, &c, sizeof(c), NULL, 0), 13);
    const uint8_t want[13] = { 1, 6, 0x02, 0x01, 0x04, 0x03, 5, 0, 0, 0x40, 0xE2, 0x01, 0x00 };
    CHECK_MEM(buf, want, 13);
}

PN_TEST(parse_from_unaligned_buffer)
{
    uint8_t raw[40];
    const pn_rl_time_t t = { 1765843200123LL, 1, 2 };
    for (size_t off = 0; off < 4; off++) {
        const size_t n = pn_rl_pack(raw + off, 32, PN_RL_E_TIME, 1, 0, &t, sizeof(t), NULL, 0);
        pn_rl_hdr_t h;
        const uint8_t *body;
        REQUIRE(pn_rl_parse(raw + off, n, &h, &body));
        pn_rl_time_t got;
        memcpy(&got, body, sizeof(got));
        CHECK(got.epoch_ms == t.epoch_ms);
        CHECK_INT(got.src, 2);
    }
}

PN_MAIN()
