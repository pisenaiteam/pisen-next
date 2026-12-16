/* ANCS：通知解析、命令拼装、分片应答、命令排队 */
#include "pn_test.h"
#include "ancs_proto.h"

#define UID 0x11223344u

PN_TEST(notification_source)
{
    const uint8_t raw[8] = { 0, 0x18, 1, 1, 0x44, 0x33, 0x22, 0x11 };
    pn_rl_ancs_notif_t n;
    REQUIRE(ancs_parse_notif(raw, 8, &n));
    CHECK_INT(n.event, 0);
    CHECK_INT(n.flags, 0x18);
    CHECK_INT(n.category, 1);
    CHECK_INT(n.count, 1);
    CHECK(n.uid == UID);
    CHECK(!ancs_parse_notif(raw, 7, &n));
    const uint8_t bad[8] = { 3 };
    CHECK(!ancs_parse_notif(bad, 8, &n));
}

PN_TEST(get_attributes_command)
{
    uint8_t out[ANCS_GET_MAX];
    /* 要 0、1、2、3、6、7（docs/调研/05 §4.8） */
    const size_t n = ancs_build_get(out, UID, 0xCF, 128);
    const uint8_t want[] = { 0, 0x44, 0x33, 0x22, 0x11, 0, 1, 128, 0, 2, 128, 0, 3, 128, 0, 6, 7 };
    REQUIRE(n == sizeof(want));
    CHECK_MEM(out, want, n);
    /* 最多的情况不越界，长度封顶；8 号以后的位忽略 */
    CHECK_INT(ancs_build_get(out, UID, 0xFFFF, 9999), ANCS_GET_MAX);
    CHECK_INT(out[7] | out[8] << 8, ANCS_MAX_LEN);
}

PN_TEST(action_command)
{
    uint8_t out[6];
    const uint8_t want[6] = { 2, 0x44, 0x33, 0x22, 0x11, 1 };
    CHECK_INT(ancs_build_action(out, UID, 1), 6);
    CHECK_MEM(out, want, 6);
}

/* 一条完整的应答：应用号、标题、正文（空）、负动作名 */
static const uint8_t k_rsp[] = {
    0, 0x44, 0x33, 0x22, 0x11,
    0, 7, 0, 'c', 'o', 'm', '.', 'a', 'p', 'p',
    1, 6, 0, 0xE5, 0xBC, 0xA0, 0xE4, 0xB8, 0x89,        /* 张三 */
    3, 0, 0,
    7, 6, 0, 0xE6, 0x8B, 0x92, 0xE6, 0x8E, 0xA5,
};
#define K_MASK 0x8B

PN_TEST(response_in_any_fragmentation)
{
    for (size_t step = 1; step <= sizeof(k_rsp); step++) {
        uint8_t out[128];
        ancs_asm_t a;
        ancs_asm_begin(&a, UID, K_MASK, out, sizeof(out));
        ancs_feed_t r = ANCS_MORE;
        for (size_t off = 0; off < sizeof(k_rsp); off += step) {
            CHECK_INT(r, ANCS_MORE);
            const size_t n = sizeof(k_rsp) - off < step ? sizeof(k_rsp) - off : step;
            r = ancs_asm_feed(&a, k_rsp + off, n);
        }
        CHECK_INT(r, ANCS_DONE);
        CHECK_INT(a.n, 4);
        REQUIRE(a.len == sizeof(k_rsp) - 5);
        CHECK_MEM(out, k_rsp + 5, a.len);               /* 输出格式和空口一样，去掉开头 5 字节 */
    }
}

PN_TEST(random_fragmentation_of_long_text)
{
    static uint8_t rsp[5 + 3 * (3 + 512)];
    size_t n = 0;
    const uint8_t head[5] = { 0, 0x44, 0x33, 0x22, 0x11 };
    memcpy(rsp, head, 5);
    n = 5;
    for (uint8_t id = 1; id <= 3; id++) {
        rsp[n++] = id; rsp[n++] = 0; rsp[n++] = 2;
        for (int i = 0; i < 512; i++) rsp[n++] = (uint8_t)('a' + (i + id) % 26);
    }
    srand(3);
    for (int round = 0; round < 200; round++) {
        static uint8_t out[2048];
        ancs_asm_t a;
        ancs_asm_begin(&a, UID, 0x0E, out, sizeof(out));
        ancs_feed_t r = ANCS_MORE;
        for (size_t off = 0; off < n;) {
            size_t k = 1 + (size_t)rand() % 300;
            if (k > n - off) k = n - off;
            r = ancs_asm_feed(&a, rsp + off, k);
            off += k;
        }
        CHECK_INT(r, ANCS_DONE);
        REQUIRE(a.len == n - 5);
        CHECK_MEM(out, rsp + 5, a.len);
    }
}

PN_TEST(malformed_responses)
{
    uint8_t out[128];
    ancs_asm_t a;
    uint8_t r[sizeof(k_rsp)];

    memcpy(r, k_rsp, sizeof(r)); r[1] ^= 1;             /* 别的通知的应答 */
    ancs_asm_begin(&a, UID, K_MASK, out, sizeof(out));
    CHECK_INT(ancs_asm_feed(&a, r, sizeof(r)), ANCS_BAD);

    memcpy(r, k_rsp, sizeof(r)); r[0] = 1;              /* 不是取属性的应答 */
    ancs_asm_begin(&a, UID, K_MASK, out, sizeof(out));
    CHECK_INT(ancs_asm_feed(&a, r, sizeof(r)), ANCS_BAD);

    ancs_asm_begin(&a, UID, 0x03, out, sizeof(out));    /* 来了没要的属性：前两个收完就算完 */
    CHECK_INT(ancs_asm_feed(&a, k_rsp, sizeof(k_rsp)), ANCS_DONE);
    CHECK_INT(a.n, 2);

    ancs_asm_begin(&a, UID, 0x0A, out, sizeof(out));    /* 第一个就不是要的 */
    CHECK_INT(ancs_asm_feed(&a, k_rsp, sizeof(k_rsp)), ANCS_BAD);

    const uint8_t twice[] = { 0, 0x44, 0x33, 0x22, 0x11, 1, 1, 0, 'x', 1, 1, 0, 'y' };
    ancs_asm_begin(&a, UID, 0x06, out, sizeof(out));
    CHECK_INT(ancs_asm_feed(&a, twice, sizeof(twice)), ANCS_BAD);

    ancs_asm_begin(&a, UID, K_MASK, out, sizeof(out));  /* 半截：一直等，不越界 */
    CHECK_INT(ancs_asm_feed(&a, k_rsp, 4), ANCS_MORE);
    CHECK_INT(ancs_asm_feed(&a, k_rsp, 0), ANCS_MORE);
}

PN_TEST(oversized_text_is_cut_at_a_character)
{
    uint8_t rsp[5 + 3 + 30] = { 0, 0x44, 0x33, 0x22, 0x11, 1, 30, 0 };
    for (int i = 0; i < 10; i++) {
        memcpy(rsp + 8 + i * 3, "\xE4\xB8\x89", 3);
    }
    for (size_t step = 1; step <= sizeof(rsp); step++) {
        uint8_t out[3 + 10];                            /* 只放得下三个字加一个字节 */
        ancs_asm_t a;
        ancs_asm_begin(&a, UID, 0x02, out, sizeof(out));
        ancs_feed_t r = ANCS_MORE;
        for (size_t off = 0; off < sizeof(rsp); off += step) {
            r = ancs_asm_feed(&a, rsp + off, sizeof(rsp) - off < step ? sizeof(rsp) - off : step);
        }
        CHECK_INT(r, ANCS_DONE);
        CHECK_INT(out[1] | out[2] << 8, 9);
        CHECK_INT(a.len, 12);
    }
}

PN_TEST(no_room_for_the_next_attribute)
{
    const uint8_t rsp[] = { 0, 0x44, 0x33, 0x22, 0x11, 1, 4, 0, 'a', 'b', 'c', 'd', 2, 1, 0, 'e' };
    uint8_t out[8];
    ancs_asm_t a;
    ancs_asm_begin(&a, UID, 0x06, out, sizeof(out));
    CHECK_INT(ancs_asm_feed(&a, rsp, sizeof(rsp)), ANCS_BAD);
    CHECK_INT(a.n, 1);                                  /* 已经收好的还在，调用方可以照发 */
    CHECK_INT(a.len, 7);
}

static ancs_cmd_t get(uint32_t uid) { return (ancs_cmd_t){ .act = false, .uid = uid, .mask = 1, .max_len = 10 }; }
static ancs_cmd_t act(uint32_t uid) { return (ancs_cmd_t){ .act = true, .uid = uid }; }

PN_TEST(actions_jump_ahead_of_reads)
{
    ancs_q_t q = { 0 };
    ancs_cmd_t out, ev;
    ancs_cmd_t c;
    c = get(1); CHECK_INT(ancs_q_put(&q, &c, &ev), 0);
    c = get(2); CHECK_INT(ancs_q_put(&q, &c, &ev), 0);
    c = act(3); CHECK_INT(ancs_q_put(&q, &c, &ev), 0);
    c = act(4); CHECK_INT(ancs_q_put(&q, &c, &ev), 0);
    static const uint32_t want[] = { 3, 4, 1, 2 };
    for (int i = 0; i < 4; i++) {
        REQUIRE(ancs_q_take(&q, &out));
        CHECK_INT(out.uid, want[i]);
    }
    CHECK(!ancs_q_take(&q, &out));
}

PN_TEST(full_queue_evicts_the_oldest_read)
{
    ancs_q_t q = { 0 };
    ancs_cmd_t ev, out;
    ancs_cmd_t c = act(100);
    ancs_q_put(&q, &c, &ev);
    for (uint32_t i = 1; i < ANCS_Q; i++) {
        c = get(i);
        CHECK_INT(ancs_q_put(&q, &c, &ev), 0);
    }
    c = act(200);
    CHECK_INT(ancs_q_put(&q, &c, &ev), 1);
    CHECK_INT(ev.uid, 1);
    c = get(300);
    CHECK_INT(ancs_q_put(&q, &c, &ev), 1);
    CHECK_INT(ev.uid, 2);
    CHECK_INT(q.n, ANCS_Q);
    ancs_q_take(&q, &out);
    CHECK_INT(out.uid, 100);
    ancs_q_take(&q, &out);
    CHECK_INT(out.uid, 200);
    /* 全是动作：放不下就明说 */
    q.n = 0;
    for (uint32_t i = 0; i < ANCS_Q; i++) {
        c = act(i);
        CHECK_INT(ancs_q_put(&q, &c, &ev), 0);
    }
    CHECK_INT(ancs_q_put(&q, &c, &ev), -1);
    CHECK_INT(q.n, ANCS_Q);
}

PN_MAIN()
