/* P4 睡着时的闸门、积压、补发、重报 */
#include "pn_test.h"
#include "p4_link.h"

/* ---------------- 假的 P4 ---------------- */
static p4_link_t L;
static struct { uint8_t type, conn; uint32_t tag; } got[512];
static int ngot, calls, acks, resyncs, freed;
static uint8_t last_ack;
static bool asleep;         /* 回过 ACK、还没 WAKE_ACK：这时收到任何东西都算犯规 */
static int violations;

static void drop(park_node_t *n) { freed++; free(n); }

static p4_msg_t *mk(uint8_t type, uint8_t conn, uint32_t tag, size_t pad)
{
    uint8_t body[600] = { conn };
    int min = pn_rl_min_len(type);
    size_t len = (size_t)min + pad;
    if (type == PN_RL_E_ANCS_NOTIF) {
        const pn_rl_ancs_notif_t a = { .category = conn, .uid = tag };      /* 这一类把 conn 当类别用 */
        memcpy(body, &a, sizeof(a));
    } else if (pad >= 4) {
        memcpy(body + min, &tag, 4);
    }
    p4_msg_t *m = malloc(sizeof(*m) + 8 + len);
    m->n = (park_node_t){ 0 };
    m->n.bytes = (uint16_t)pn_rl_pack(m->msg, 8 + len, type, 1, 0, body, len, NULL, 0);
    m->n.cls = p4_class_of(type, body);
    return m;
}

static bool put(uint8_t type, uint8_t conn, uint32_t tag, bool wake)
{
    p4_msg_t *m = mk(type, conn, tag, type == PN_RL_E_RX ? 4 : 0);
    m->n.wake = wake;
    const bool ok = p4_link_put(&L, m);
    if (!ok) {
        free(m);
    }
    return ok;
}

static void record(uint8_t type, uint8_t conn, uint32_t tag)
{
    violations += asleep;
    got[ngot].type = type;
    got[ngot].conn = conn;
    got[ngot++].tag = tag;
}

static void run(void)
{
    p4_msg_t *m;
    pn_rl_credit_t c;
    for (;;) {
        switch (p4_link_next(&L, &m, &c)) {
        case P4_IDLE:
            return;
        case P4_SEND: {
            uint32_t tag = 0;
            const uint8_t type = m->msg[1];
            if (type == PN_RL_E_RX) memcpy(&tag, m->msg + 10, 4);
            if (type == PN_RL_E_ANCS_NOTIF) memcpy(&tag, m->msg + 12, 4);
            record(type, m->msg[8], tag);
            free(m);
            break;
        }
        case P4_CREDIT:
            record(PN_RL_E_CREDIT, c.conn, (uint32_t)c.n << 16 | c.dropped);
            break;
        case P4_RESYNC:
            resyncs++;
            p4_link_resync(&L);
            p4_link_synced(&L);
            break;
        case P4_ACK_SLEEP:
            acks++;
            last_ack = L.sleep_req;
            p4_link_slept(&L);
            asleep = true;
            break;
        case P4_CALL:
            calls++;
            break;
        }
    }
}

static void wake_ack(void) { asleep = false; p4_link_wake_ack(&L); run(); }

static void fresh(uint16_t max_n, uint32_t max_bytes)
{
    while (L.q.head) free(park_pop(&L.q));
    while (L.first.head) free(park_pop(&L.first));
    p4_link_init(&L, max_n, max_bytes, drop);
    ngot = calls = acks = resyncs = freed = violations = 0;
    asleep = false;
}

static void sleep_p4(uint8_t level) { p4_link_sleep(&L, level); run(); }

/* ---------------- 用例 ---------------- */

PN_TEST(nothing_goes_out_before_the_bus_is_up)
{
    fresh(64, 24000);
    put(PN_RL_E_NFC_FD, 1, 0, true);
    run();
    CHECK_INT(ngot, 0);
    CHECK_INT(calls, 0);            /* P4 还没起来过，谈不上叫醒 */
    CHECK(p4_link_ready(&L));       /* 头一次通，要报「我刚启动」 */
    run();
    CHECK_INT(ngot, 1);
    CHECK(!p4_link_ready(&L));      /* 再通是 P4 那边重来，不能再报 */
}

PN_TEST(awake_is_a_plain_fifo)
{
    fresh(64, 24000);
    p4_link_ready(&L);
    put(PN_RL_E_CONN, 0, 0, false);
    put(PN_RL_E_RX, 0, 11, true);
    put(PN_RL_E_RX, 0, 12, true);
    run();
    CHECK_INT(ngot, 3);
    CHECK_INT(got[0].type, PN_RL_E_CONN);
    CHECK_INT(got[1].tag, 11);
    CHECK_INT(got[2].tag, 12);
    CHECK_INT(calls, 0);
}

PN_TEST(sleep_is_acked_only_after_the_queue_is_empty)
{
    fresh(64, 24000);
    p4_link_ready(&L);
    put(PN_RL_E_RX, 0, 1, true);
    p4_link_sleep(&L, PN_RL_SLEEP_LIGHT);
    p4_link_credit(&L, 0, 2, 0);
    run();
    CHECK_INT(ngot, 2);
    CHECK_INT(acks, 1);
    CHECK_INT(last_ack, PN_RL_SLEEP_LIGHT);
    CHECK_INT(L.st, P4_LIGHT);
    CHECK_INT(violations, 0);
}

PN_TEST(quiet_things_wait_urgent_things_call)
{
    fresh(64, 24000);
    p4_link_ready(&L);
    sleep_p4(PN_RL_SLEEP_LIGHT);
    put(PN_RL_E_ANCS_NOTIF, 4, 100, false);
    put(PN_RL_E_STATS, 0, 0, false);
    p4_link_credit(&L, 1, 3, 0);
    run();
    CHECK_INT(calls, 0);
    CHECK_INT(ngot, 0);
    put(PN_RL_E_ANCS_NOTIF, 1, 101, true);      /* 来电 */
    run();
    CHECK_INT(calls, 1);
    put(PN_RL_E_RX, 0, 7, true);
    run();
    CHECK_INT(calls, 1);                        /* 已经在叫了，不重复叫 */
    CHECK_INT(ngot, 0);
    wake_ack();
    CHECK_INT(violations, 0);
    REQUIRE(ngot == 5);
    CHECK_INT(got[0].type, PN_RL_E_CREDIT);
    CHECK_INT(got[1].tag, 100);                 /* 其余按原来的先后 */
    CHECK_INT(got[2].type, PN_RL_E_STATS);
    CHECK_INT(got[3].tag, 101);
    CHECK_INT(got[4].tag, 7);
}

PN_TEST(only_wake_ack_or_hello_count_as_awake)
{
    fresh(64, 24000);
    p4_link_ready(&L);
    sleep_p4(PN_RL_SLEEP_DEEP);
    CHECK_INT(L.st, P4_DEEP);
    put(PN_RL_E_ALARM, 2, 0, true);
    run();
    CHECK_INT(calls, 1);
    p4_link_ready(&L);                          /* 深睡醒来 SDIO 先通，P4 的程序还没起来 */
    run();
    CHECK_INT(ngot, 0);
    asleep = false;
    p4_link_hello(&L);
    p4_link_synced(&L);
    run();
    CHECK_INT(ngot, 1);
}

PN_TEST(failed_call_is_retried)
{
    fresh(64, 24000);
    p4_link_ready(&L);
    sleep_p4(PN_RL_SLEEP_DEEP);
    put(PN_RL_E_ALARM, 0, 0, true);
    run();
    run();
    CHECK_INT(calls, 1);
    p4_link_call_failed(&L);
    run();
    CHECK_INT(calls, 2);
}

PN_TEST(nudge_wakes_without_a_message)
{
    fresh(64, 24000);
    p4_link_ready(&L);
    p4_link_nudge(&L);
    run();
    CHECK_INT(calls, 0);                        /* 醒着时没意义 */
    sleep_p4(PN_RL_SLEEP_LIGHT);
    run();
    CHECK_INT(calls, 0);
    p4_link_nudge(&L);
    run();
    CHECK_INT(calls, 1);
    wake_ack();
    sleep_p4(PN_RL_SLEEP_LIGHT);
    CHECK_INT(calls, 1);                        /* 醒过一次就算办完 */
}

PN_TEST(sleep_sent_twice_is_acked_twice)
{
    fresh(64, 24000);
    p4_link_ready(&L);
    sleep_p4(PN_RL_SLEEP_LIGHT);
    sleep_p4(PN_RL_SLEEP_LIGHT);
    CHECK_INT(acks, 2);
    CHECK_INT(L.st, P4_LIGHT);
}

PN_TEST(send_failure_keeps_the_order)
{
    fresh(64, 24000);
    p4_link_ready(&L);
    put(PN_RL_E_RX, 0, 1, true);
    put(PN_RL_E_RX, 0, 2, true);
    p4_msg_t *m;
    pn_rl_credit_t c;
    for (int i = 0; i < 3; i++) {
        CHECK_INT(p4_link_next(&L, &m, &c), P4_SEND);
        p4_link_unsent(&L, m);
    }
    p4_link_credit(&L, 0, 2, 1);
    run();
    REQUIRE(ngot == 3);
    CHECK_INT(got[0].tag, 1);
    CHECK_INT(got[1].tag, 2u << 16 | 1);
    CHECK_INT(got[2].tag, 2);
}

PN_TEST(full_drops_the_oldest_non_call_first)
{
    fresh(4, 24000);
    p4_link_ready(&L);
    sleep_p4(PN_RL_SLEEP_LIGHT);
    put(PN_RL_E_ANCS_NOTIF, 1, 1, true);        /* 来电：留着 */
    put(PN_RL_E_ANCS_NOTIF, 4, 2, false);
    put(PN_RL_E_ANCS_NOTIF, 6, 3, false);
    put(PN_RL_E_RX, 0, 4, true);
    CHECK(put(PN_RL_E_ANCS_NOTIF, 4, 5, false));        /* 挤掉 2 */
    CHECK(put(PN_RL_E_ANCS_NOTIF, 1, 6, true));         /* 挤掉 3 */
    CHECK(put(PN_RL_E_RX, 0, 7, true));                 /* 挤掉 5 */
    CHECK(!put(PN_RL_E_RX, 0, 8, true));                /* 没有能丢的了：不收，让 App 重试 */
    CHECK(!put(PN_RL_E_ANCS_NOTIF, 4, 9, false));
    CHECK(put(PN_RL_E_ANCS_NOTIF, 1, 10, true));        /* 来电照收 */
    CHECK_INT(L.q.dropped, 5);
    wake_ack();
    static const uint32_t want[] = { 1, 4, 6, 7, 10 };
    REQUIRE(ngot == 5);
    for (int i = 0; i < 5; i++) {
        CHECK_INT(got[i].tag, want[i]);
    }
    CHECK_INT(L.q.bytes, 0);
    CHECK_INT(L.q.n, 0);
    CHECK_INT(L.q.wakes, 0);
}

PN_TEST(byte_limit_counts_too)
{
    fresh(64, 100);
    p4_link_ready(&L);
    sleep_p4(PN_RL_SLEEP_LIGHT);
    int in = 0;
    while (put(PN_RL_E_RX, 0, (uint32_t)in, true)) {
        in++;
    }
    CHECK_INT(in, 100 / 14);                    /* 一条 8 + 2 + 4 字节 */
}

PN_TEST(state_overflow_means_full_resync)
{
    fresh(4, 24000);
    p4_link_ready(&L);
    sleep_p4(PN_RL_SLEEP_LIGHT);
    for (int i = 0; i < 100; i++) {
        CHECK(put(i & 1 ? PN_RL_E_DISC : PN_RL_E_CONN, 1, 0, false));
    }
    CHECK_INT(L.q.n, 8);                        /* 有顶 */
    CHECK_INT(calls, 0);
    wake_ack();
    CHECK_INT(resyncs, 1);
    CHECK_INT(ngot, 0);                         /* 残缺的现状不发，由重报代替 */
}

PN_TEST(hello_purges_old_state_and_orphaned_data)
{
    fresh(64, 24000);
    p4_link_ready(&L);
    sleep_p4(PN_RL_SLEEP_DEEP);
    put(PN_RL_E_RX, 0, 1, true);                /* 0 号手机写的，随后它断了 */
    put(PN_RL_E_RX, 1, 2, true);
    put(PN_RL_E_ANCS_NOTIF, 4, 3, false);
    put(PN_RL_E_DISC, 0, 0, true);
    put(PN_RL_E_CONN, 0, 0, false);             /* 另一台手机占了 0 号 */
    put(PN_RL_E_RX, 0, 4, true);
    p4_link_credit(&L, 0, 9, 9);
    asleep = false;
    p4_link_hello(&L);
    put(PN_RL_E_MTU, 0, 0, false);              /* 重报之前又来的现状：重报里有，不重复发 */
    put(PN_RL_E_RX, 0, 5, true);
    run();
    CHECK_INT(ngot, 0);                         /* 重报没放完之前，别的都不许抢先 */
    p4_link_put_first(&L, mk(PN_RL_E_BOOT, 1, 0, 0));
    p4_link_put_first(&L, mk(PN_RL_E_CONN, 0, 0, 0));
    run();
    CHECK_INT(ngot, 2);
    p4_link_put_first(&L, mk(PN_RL_E_ANCS_STATE, 2, 0, 0));
    p4_link_synced(&L);
    run();
    REQUIRE(ngot == 7);
    CHECK_INT(got[0].type, PN_RL_E_BOOT);
    CHECK_INT(got[1].type, PN_RL_E_CONN);
    CHECK_INT(got[2].type, PN_RL_E_ANCS_STATE);
    CHECK_INT(got[3].tag, 2);
    CHECK_INT(got[4].tag, 3);
    CHECK_INT(got[5].tag, 4);
    CHECK_INT(got[6].tag, 5);
}

PN_TEST(second_hello_replaces_an_unfinished_one)
{
    fresh(64, 24000);
    p4_link_ready(&L);
    p4_link_hello(&L);
    p4_link_put_first(&L, mk(PN_RL_E_BOOT, 1, 0, 0));
    p4_link_put_first(&L, mk(PN_RL_E_CONN, 0, 0, 0));
    p4_link_synced(&L);
    p4_link_hello(&L);                          /* P4 又重启了 */
    p4_link_put_first(&L, mk(PN_RL_E_BOOT, 1, 0, 0));
    p4_link_synced(&L);
    run();
    CHECK_INT(ngot, 1);
    CHECK_INT(got[0].type, PN_RL_E_BOOT);
}

PN_TEST(p4_restarts_while_a_message_is_half_sent)
{
    fresh(64, 24000);
    p4_link_ready(&L);
    put(PN_RL_E_RX, 0, 1, true);
    p4_link_credit(&L, 0, 2, 0);
    p4_msg_t *m;
    pn_rl_credit_t c;
    CHECK_INT(p4_link_next(&L, &m, &c), P4_CREDIT);
    p4_link_hello(&L);
    p4_link_uncredit(&L, &c);                   /* 旧账不能加给重启后的 P4 */
    p4_link_synced(&L);
    CHECK_INT(p4_link_next(&L, &m, &c), P4_SEND);
    p4_link_hello(&L);
    p4_link_unsent(&L, m);                      /* 旧数据作废 */
    p4_link_synced(&L);
    run();
    CHECK_INT(ngot, 0);
    put(PN_RL_E_ALARM, 3, 0, true);
    CHECK_INT(p4_link_next(&L, &m, &c), P4_SEND);
    p4_link_hello(&L);
    p4_link_put_first(&L, mk(PN_RL_E_BOOT, 1, 0, 0));
    p4_link_synced(&L);
    p4_link_unsent(&L, m);                      /* 闹钟不能丢，但要排在 BOOT 后面 */
    run();
    REQUIRE(ngot == 2);
    CHECK_INT(got[0].type, PN_RL_E_BOOT);
    CHECK_INT(got[1].type, PN_RL_E_ALARM);
}

PN_TEST(p4_changes_its_mind_while_the_ack_is_on_its_way)
{
    fresh(64, 24000);
    p4_link_ready(&L);
    p4_link_sleep(&L, PN_RL_SLEEP_LIGHT);
    p4_msg_t *m;
    pn_rl_credit_t c;
    CHECK_INT(p4_link_next(&L, &m, &c), P4_ACK_SLEEP);
    p4_link_wake_ack(&L);
    CHECK(!p4_link_slept(&L));
    CHECK_INT(L.st, P4_AWAKE);
}

PN_TEST(long_night_of_random_traffic)
{
    fresh(32, 4000);
    p4_link_ready(&L);
    srand(7);
    for (int i = 0; i < 20000; i++) {
        switch (rand() % 10) {
        case 0: sleep_p4(rand() % 2 ? PN_RL_SLEEP_LIGHT : PN_RL_SLEEP_DEEP); break;
        case 1: wake_ack(); break;
        case 2: asleep = false; p4_link_hello(&L); p4_link_put_first(&L, mk(PN_RL_E_BOOT, 1, 0, 0)); p4_link_synced(&L); break;
        case 3: put(PN_RL_E_DISC, (uint8_t)(rand() % 2), 0, true); break;
        case 4: put(PN_RL_E_CONN, (uint8_t)(rand() % 2), 0, false); break;
        case 5: p4_link_credit(&L, (uint8_t)(rand() % 2), 1, 0); break;
        case 6: put(PN_RL_E_ANCS_NOTIF, 1, 1, true); break;
        default: put(rand() % 2 ? PN_RL_E_RX : PN_RL_E_ANCS_NOTIF, (uint8_t)(rand() % 2), 1, rand() % 2); break;
        }
        run();
        ngot = 0;
        if (L.q.n > 64 || L.q.wakes > L.q.n) {
            CHECK(!"积压失控");
            break;
        }
    }
    CHECK_INT(violations, 0);
    fresh(1, 1);
}

PN_MAIN()
