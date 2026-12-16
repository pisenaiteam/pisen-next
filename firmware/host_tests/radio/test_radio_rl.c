/* pn_radio_rl 的全部路径。C6 由这里的几个小函数扮演：收到的消息存下来看，要说的话直接喂进去。 */
#include "pn_test.h"
#include "pn_radio_rl.h"

PN_MAIN()

#define EPOCH0 (PN_EPOCH_MIN * 1000 + 1000000)

typedef struct { uint8_t type; uint16_t seq, len; uint8_t b[PN_RL_MAX]; } msg_t;

static struct {
    pn_radio_rl_t *r;
    int64_t now, epoch;                       /* epoch = now 为 0 时的 Unix 毫秒 */
    bool epoch_ok, tx_full, post_full, no_mem;
    msg_t tx[128]; int n_tx;
    pn_ev_t ev[512]; int n_ev;
    uint16_t c6_seq;
    int n_dead, n_set, locked;
    uint8_t ack; pn_radio_rl_diag_t dg; uint8_t dg_data[64]; int n_dg;
    char log[200]; pn_log_lv_t lv; int n_log;
} T;

static int f_tx(void *u, const uint8_t *m, size_t n)
{
    CHECK_INT(T.locked, 1);
    if (T.tx_full) return PN_E_AGAIN;
    pn_rl_hdr_t h; const uint8_t *b;
    CHECK(pn_rl_parse(m, n, &h, &b));
    CHECK(h.type >= PN_RL_C_HELLO);
    CHECK(h.seq != 0);
    if (T.n_tx == 128) { T.n_tx = 0; }
    msg_t *t = &T.tx[T.n_tx++];
    t->type = h.type; t->seq = h.seq; t->len = h.len;
    memcpy(t->b, b, h.len);
    return PN_OK;
}
static int f_post(void *u, const pn_ev_t *e)
{
    CHECK_INT(T.locked, 1);
    if (T.post_full) return PN_E_AGAIN;
    if (T.n_ev == 512) return PN_E_STATE;     /* 乱码测试里用：投不进去就该它自己放掉 data */
    T.ev[T.n_ev++] = *e;
    return PN_OK;
}
static int64_t f_now(void *u) { return T.now; }
static int64_t f_epoch(void *u, bool *ok) { *ok = T.epoch_ok; return T.epoch_ok ? T.epoch + T.now : T.now; }
static void f_set(void *u, int64_t e) { T.epoch = e - T.now; T.epoch_ok = true; T.n_set++; }
static void f_dead(void *u) { T.n_dead++; }
static void f_ack(void *u, uint8_t lv) { T.ack = lv; }
static void f_diag(void *u, const pn_radio_rl_diag_t *d) { T.dg = *d; T.n_dg++; if (d->n <= sizeof(T.dg_data)) memcpy(T.dg_data, d->data, d->n); }
static void f_log(void *u, pn_log_lv_t lv, const char *m) { T.lv = lv; T.n_log++; snprintf(T.log, sizeof(T.log), "%s", m); }
static void *f_alloc(size_t n) { return T.no_mem ? NULL : malloc(n); }
static void f_lock(void *u) { CHECK_INT(T.locked, 0); T.locked++; }
static void f_unlock(void *u) { CHECK_INT(T.locked, 1); T.locked--; }

static void ev_free(void)
{
    for (int i = 0; i < T.n_ev; i++) {
        if (T.ev[i].type == PN_EV_RX) free(T.ev[i].u.rx.data);
        if (T.ev[i].type == PN_EV_ANCS_ATTR) free(T.ev[i].u.attr.data);
    }
    T.n_ev = 0;
}
static void clear(void) { ev_free(); T.n_tx = 0; }
static void make(void)
{
    memset(&T, 0, sizeof(T));
    T.now = 5000;
    const pn_radio_rl_cfg_t c = { &T, f_tx, f_post, f_now, f_epoch, f_set, f_dead, f_ack, f_diag, f_log, f_alloc, f_lock, f_unlock };
    T.r = pn_radio_rl_new(&c);
}
static void done(void) { ev_free(); pn_radio_rl_free(T.r); CHECK_INT(T.locked, 0); }
static void pass(int64_t ms) { const int64_t end = T.now + ms; while (T.now < end) { T.now += 100; pn_radio_rl_tick(T.r); } }

static int c6_raw(uint8_t type, uint16_t seq, uint16_t re, const void *a, size_t na, const void *b, size_t nb)
{
    uint8_t m[PN_RL_MAX + 1];
    const size_t n = pn_rl_pack(m + 1, PN_RL_MAX, type, seq, re, a, na, b, nb);
    CHECK(n > 0);
    return pn_radio_rl_input(T.r, m + 1, n);   /* 故意不对齐 */
}
static int c6_say(uint8_t type, uint16_t re, const void *a, size_t na, const void *b, size_t nb)
{
    T.c6_seq = T.c6_seq == 0xFFFF ? 1 : T.c6_seq + 1;
    return c6_raw(type, T.c6_seq, re, a, na, b, nb);
}
#define SAY(type, re, ...) c6_say(type, re, &(__VA_ARGS__), sizeof(__VA_ARGS__), NULL, 0)

static const msg_t *tx_last(uint8_t type) { for (int i = T.n_tx; i--;) if (T.tx[i].type == type) return &T.tx[i]; return NULL; }
static int tx_count(uint8_t type) { int n = 0; for (int i = 0; i < T.n_tx; i++) n += T.tx[i].type == type; return n; }
static const pn_ev_t *ev_last(pn_ev_type_t t) { for (int i = T.n_ev; i--;) if (T.ev[i].type == t) return &T.ev[i]; return NULL; }
static int ev_count(pn_ev_type_t t) { int n = 0; for (int i = 0; i < T.n_ev; i++) n += T.ev[i].type == t; return n; }
static pn_radio_rl_info_t info(void) { pn_radio_rl_info_t i; pn_radio_rl_info(T.r, &i); return i; }

static pn_rl_boot_t g_boot = { .proto = 1, .reset_reason = 1, .rtc_xtal32k = 1, .credits = 8, .bonds = 1, .addr = { 1, 2, 3, 4, 5, 6 }, .fw = "c6-1.0" };
static void answer_hello(void)
{
    const msg_t *h = tx_last(PN_RL_C_HELLO);
    REQUIRE(h != NULL);
    CHECK_INT(SAY(PN_RL_E_BOOT, h->seq, g_boot), PN_OK);
}
static void up(void) { make(); pn_radio_rl_up(T.r, PN_RL_WAKE_COLD, "p4-1.0"); answer_hello(); clear(); }
static void connect(uint8_t conn) { SAY(PN_RL_E_CONN, 0, (pn_rl_conn_t){ conn, 1, 247, 24 }); }

/* ---------- 握手 ---------- */
PN_TEST(hello_then_boot)
{
    make();
    pn_radio_rl_up(T.r, PN_RL_WAKE_DEEP, "p4-1.0");
    REQUIRE(T.n_tx == 1);
    pn_rl_hello_t h; memcpy(&h, T.tx[0].b, sizeof(h));
    CHECK_INT(T.tx[0].type, PN_RL_C_HELLO); CHECK_INT(h.proto, PN_RL_VER); CHECK_INT(h.wake, PN_RL_WAKE_DEEP); CHECK_STR(h.fw, "p4-1.0");
    CHECK(!info().up);
    CHECK_INT(pn_radio_rl_send(T.r, 0, PN_CH_CTL_TX, "x", 1), PN_E_LINK);

    connect(0);                                    /* 回 HELLO 之前说的不算 */
    CHECK_INT(T.n_ev, 0);
    answer_hello();
    const pn_ev_t *e = ev_last(PN_EV_RADIO_BOOT);
    REQUIRE(e != NULL);
    CHECK_STR(e->u.radio.fw, "c6-1.0"); CHECK_INT(e->u.radio.xtal32k, 1); CHECK_INT(e->u.radio.bonds, 1); CHECK_INT(e->u.radio.reset_reason, 1);
    CHECK_INT(e->t_ms, T.now);
    CHECK_INT(T.n_ev, 1);
    const pn_radio_rl_info_t i = info();
    CHECK(i.up); CHECK_INT(i.credits, 8); CHECK_INT(i.addr[5], 6); CHECK_STR(i.fw, "c6-1.0"); CHECK_INT(i.c6_resets, 0);
    done();
}

PN_TEST(hello_no_answer)
{
    make();
    pn_radio_rl_up(T.r, PN_RL_WAKE_COLD, "p4");
    pass(PN_RRL_HELLO_MS * PN_RRL_HELLO_TRIES - 100);
    CHECK_INT(tx_count(PN_RL_C_HELLO), PN_RRL_HELLO_TRIES); CHECK_INT(T.n_dead, 0);
    pass(100);
    CHECK_INT(T.n_dead, 1); CHECK_INT(ev_count(PN_EV_RADIO_LOST), 1); CHECK_INT(info().lost, 1);
    CHECK_INT(ev_last(PN_EV_RADIO_LOST)->u.n, 0);                        /* 从来没听到过它 */
    pass(60000);
    CHECK_INT(T.n_dead, 1); CHECK_INT(T.n_tx, PN_RRL_HELLO_TRIES);

    pn_radio_rl_down(T.r); pn_radio_rl_up(T.r, PN_RL_WAKE_COLD, "p4");   /* 平台重建了一次，还是不回 */
    pass(PN_RRL_HELLO_MS * PN_RRL_HELLO_TRIES);
    CHECK_INT(T.n_dead, 2); CHECK_INT(ev_count(PN_EV_RADIO_LOST), 1);    /* 核心只要听到一次 */

    pn_radio_rl_up(T.r, PN_RL_WAKE_COLD, "p4"); answer_hello();
    CHECK_INT(ev_count(PN_EV_RADIO_BOOT), 1);
    pn_radio_rl_down(T.r); pn_radio_rl_down(T.r);
    CHECK_INT(ev_count(PN_EV_RADIO_LOST), 2);                            /* 好过之后再断，再说一次 */
    done();
}

PN_TEST(never_came_up_is_reported_once)
{
    make();
    pn_radio_rl_down(T.r); pn_radio_rl_down(T.r);
    CHECK_INT(T.n_ev, 1); CHECK_INT(ev_count(PN_EV_RADIO_LOST), 1); CHECK_INT(T.n_dead, 0);
    done();
}

PN_TEST(hello_late_answer_to_older_one)
{
    make();
    pn_radio_rl_up(T.r, PN_RL_WAKE_COLD, "p4");
    const uint16_t first = T.tx[0].seq;
    pass(PN_RRL_HELLO_MS);
    CHECK_INT(tx_count(PN_RL_C_HELLO), 2);
    SAY(PN_RL_E_BOOT, first, g_boot); connect(0);      /* 迟到的第一条回应，后面跟着一遍重报 */
    CHECK_INT(T.n_ev, 0);
    answer_hello(); connect(0);
    CHECK_INT(ev_count(PN_EV_RADIO_BOOT), 1); CHECK_INT(ev_count(PN_EV_LINK_UP), 1); CHECK_INT(ev_count(PN_EV_LINK_DOWN), 0);
    done();
}

PN_TEST(hello_waits_for_tx_queue)
{
    make();
    T.tx_full = true;
    pn_radio_rl_up(T.r, PN_RL_WAKE_COLD, "p4");
    pass(1000); CHECK_INT(T.n_tx, 0); CHECK_INT(T.n_dead, 0);
    T.tx_full = false;
    pass(100); CHECK_INT(T.n_tx, 1);
    answer_hello(); CHECK(info().up);
    done();
}

/* ---------- 连接 ---------- */
PN_TEST(connection_events)
{
    up();
    SAY(PN_RL_E_CONN, 0, (pn_rl_conn_t){ 1, 1, 23, 24 });
    const pn_ev_t *e = ev_last(PN_EV_LINK_UP);
    REQUIRE(e != NULL);
    CHECK_INT(e->u.link.conn, 1); CHECK_INT(e->u.link.line, PN_LINE_BLE); CHECK_INT(e->u.link.mtu, 20); CHECK_INT(e->u.link.bonded, 1);
    CHECK_INT(e->u.link.encrypted, 0); CHECK_INT(e->u.link.reason, 0);

    SAY(PN_RL_E_MTU, 0, (pn_rl_mtu_t){ 1, 247 }); CHECK_INT(ev_last(PN_EV_LINK_MTU)->u.link.mtu, 244);
    SAY(PN_RL_E_MTU, 0, (pn_rl_mtu_t){ 1, 517 }); CHECK_INT(ev_last(PN_EV_LINK_MTU)->u.link.mtu, 512);
    SAY(PN_RL_E_MTU, 0, (pn_rl_mtu_t){ 1, 0 });   CHECK_INT(ev_last(PN_EV_LINK_MTU)->u.link.mtu, 20);

    SAY(PN_RL_E_ENC, 0, (pn_rl_enc_t){ 1, 1, 1, 1, 16, -7 });
    e = ev_last(PN_EV_LINK_ENC);
    CHECK_INT(e->u.link.conn, 1); CHECK_INT(e->u.link.encrypted, 1); CHECK_INT(e->u.link.authenticated, 1); CHECK_INT(e->u.link.bonded, 1); CHECK_INT(e->u.link.reason, -7);
    SAY(PN_RL_E_SUB, 0, (pn_rl_sub_t){ 1, PN_CH_CTL_TX, 1 });
    e = ev_last(PN_EV_LINK_SUB); CHECK_INT(e->u.link.chan, PN_CH_CTL_TX); CHECK_INT(e->u.link.on, 1); CHECK_INT(e->u.link.conn, 1);
    SAY(PN_RL_E_NUMCMP, 0, (pn_rl_numcmp_t){ 1, 123456 });
    e = ev_last(PN_EV_NUMCMP); CHECK_INT(e->u.numcmp.conn, 1); CHECK_INT(e->u.numcmp.code, 123456);
    CHECK_INT(pn_radio_rl_numcmp(T.r, 1, true), PN_OK);
    CHECK_MEM(tx_last(PN_RL_C_NUMCMP)->b, "\x01\x01", 2);
    CHECK_INT(pn_radio_rl_profile(T.r, 1, PN_PROFILE_BULK), PN_OK); CHECK_MEM(tx_last(PN_RL_C_CONN_PROFILE)->b, "\x01\x02", 2);
    CHECK_INT(pn_radio_rl_close(T.r, 1), PN_OK); CHECK_MEM(tx_last(PN_RL_C_DISCONNECT)->b, "\x01", 1);

    SAY(PN_RL_E_DISC, 0, (pn_rl_disc_t){ 1, 0x13 });
    e = ev_last(PN_EV_LINK_DOWN); CHECK_INT(e->u.link.conn, 1); CHECK_INT(e->u.link.reason, 0x13);
    SAY(PN_RL_E_PAIR_END, 0, (pn_rl_pair_end_t){ 1, -5 });       /* 断线在前、结果在后，照样要告诉核心 */
    CHECK_INT(ev_last(PN_EV_PAIR_END)->u.link.reason, -5);
    CHECK_INT(pn_radio_rl_close(T.r, 1), PN_E_LINK); CHECK_INT(pn_radio_rl_numcmp(T.r, 1, true), PN_E_LINK); CHECK_INT(pn_radio_rl_profile(T.r, 1, PN_PROFILE_IDLE), PN_E_LINK);
    CHECK_INT(info().stray, 0); CHECK_INT(info().bad, 0);
    done();
}

PN_TEST(connection_unknown)
{
    up();
    SAY(PN_RL_E_DISC, 0, (pn_rl_disc_t){ 0, 1 }); SAY(PN_RL_E_MTU, 0, (pn_rl_mtu_t){ 0, 100 }); SAY(PN_RL_E_CREDIT, 0, (pn_rl_credit_t){ 1, 1, 0 });
    SAY(PN_RL_E_CONN, 0, (pn_rl_conn_t){ 2, 0, 100, 24 }); SAY(PN_RL_E_SUB, 0, (pn_rl_sub_t){ 0xFF, 1, 1 });
    c6_say(PN_RL_E_RX, 0, &(pn_rl_data_t){ 0, PN_CH_CTL_RX }, 2, "abc", 3);
    CHECK_INT(T.n_ev, 0); CHECK_INT(info().stray, 6);
    done();
}

PN_TEST(connection_replaced_without_disc)
{
    up(); connect(0); clear();
    for (int i = 0; i < 8; i++) CHECK_INT(pn_radio_rl_send(T.r, 0, PN_CH_CTL_TX, "x", 1), PN_OK);
    connect(0);                                    /* 中间那条 DISC 丢了 */
    REQUIRE(T.n_ev == 2);
    CHECK_INT(T.ev[0].type, PN_EV_LINK_DOWN); CHECK_INT(T.ev[1].type, PN_EV_LINK_UP);
    CHECK_INT(pn_radio_rl_room(T.r, 0), 8);
    done();
}

PN_TEST(rx_is_copied)
{
    up(); connect(0);
    char s[] = "hello";
    c6_say(PN_RL_E_RX, 0, &(pn_rl_data_t){ 0, PN_CH_CTL_RX }, sizeof(pn_rl_data_t), s, 5);
    memset(s, 0, sizeof(s));
    const pn_ev_t *e = ev_last(PN_EV_RX);
    REQUIRE(e != NULL);
    CHECK_INT(e->u.rx.conn, 0); CHECK_INT(e->u.rx.chan, PN_CH_CTL_RX); CHECK_INT(e->u.rx.len, 5); CHECK_MEM(e->u.rx.data, "hello", 5);
    const int n = T.n_ev;
    CHECK_INT(SAY(PN_RL_E_RX, 0, (pn_rl_data_t){ 0, PN_CH_CTL_RX }), PN_E_ARG);   /* 空帧 */
    CHECK_INT(T.n_ev, n);
    done();
}

/* ---------- 格数 ---------- */
PN_TEST(credits_limit_and_refill)
{
    up(); connect(0); connect(1); clear();
    for (int i = 0; i < 8; i++) { CHECK_INT(pn_radio_rl_room(T.r, 0), 8 - i); CHECK_INT(pn_radio_rl_send(T.r, 0, PN_CH_CTL_TX, "abcd", 4), PN_OK); }
    CHECK_INT(pn_radio_rl_send(T.r, 0, PN_CH_CTL_TX, "x", 1), PN_E_AGAIN);
    CHECK_INT(pn_radio_rl_room(T.r, 0), 0);
    CHECK_INT(tx_count(PN_RL_C_TX), 8);
    CHECK_MEM(T.tx[0].b, "\x00\x11" "abcd", 6); CHECK_INT(T.tx[0].len, 6);
    CHECK_INT(pn_radio_rl_room(T.r, 1), 8);                                   /* 另一条不受影响 */
    CHECK_INT(pn_radio_rl_send(T.r, 1, PN_CH_CTL_TX, "y", 1), PN_OK);

    SAY(PN_RL_E_CREDIT, 0, (pn_rl_credit_t){ 0, 1, 0 });
    CHECK_INT(ev_count(PN_EV_LINK_ROOM), 0);                                  /* 才空一格，先攒着 */
    SAY(PN_RL_E_CREDIT, 0, (pn_rl_credit_t){ 0, 1, 1 });
    CHECK_INT(ev_count(PN_EV_LINK_ROOM), 1); CHECK_INT(ev_last(PN_EV_LINK_ROOM)->u.link.conn, 0);
    CHECK_INT(pn_radio_rl_room(T.r, 0), 2); CHECK_INT(info().tx_dropped, 1);
    SAY(PN_RL_E_CREDIT, 0, (pn_rl_credit_t){ 0, 4, 0 });
    CHECK_INT(ev_count(PN_EV_LINK_ROOM), 1);                                  /* 没人等，不说 */
    SAY(PN_RL_E_CREDIT, 0, (pn_rl_credit_t){ 0, 500, 0 });
    CHECK_INT(pn_radio_rl_room(T.r, 0), 8);                                   /* 多还的不算 */
    done();
}

PN_TEST(credits_frame_too_big)
{
    up(); connect(0);
    uint8_t b[600] = { 0 };
    CHECK_INT(pn_radio_rl_send(T.r, 0, PN_CH_BULK_TX, b, 244), PN_OK);
    CHECK_INT(pn_radio_rl_send(T.r, 0, PN_CH_BULK_TX, b, 245), PN_E_TOOBIG);
    CHECK_INT(pn_radio_rl_room(T.r, 0), 7);
    CHECK_INT(pn_radio_rl_send(T.r, PN_CONN_LAN, 0, b, 10), PN_E_LINK); CHECK_INT(pn_radio_rl_room(T.r, PN_CONN_LAN), 0);
    done();
}

PN_TEST(credits_tx_queue_full)
{
    up(); connect(0); clear();
    T.tx_full = true;
    CHECK_INT(pn_radio_rl_send(T.r, 0, PN_CH_CTL_TX, "x", 1), PN_E_AGAIN);
    CHECK_INT(pn_radio_rl_room(T.r, 0), 8);                                   /* 没发出去，不占格 */
    T.tx_full = false;
    pass(100);
    CHECK_INT(ev_count(PN_EV_LINK_ROOM), 1);                                  /* 没有 CREDIT 会来，靠 tick 叫醒 */
    CHECK_INT(pn_radio_rl_send(T.r, 0, PN_CH_CTL_TX, "x", 1), PN_OK);
    done();
}

PN_TEST(credits_lost_credit)
{
    up(); connect(0); clear();
    for (int i = 0; i < 8; i++) pn_radio_rl_send(T.r, 0, PN_CH_CTL_TX, "x", 1);
    CHECK_INT(pn_radio_rl_room(T.r, 0), 0);
    for (int i = 0; i < 9; i++) { pass(1000); SAY(PN_RL_E_NFC_FD, 0, (uint8_t){ 0 }); }
    CHECK_INT(pn_radio_rl_room(T.r, 0), 0); CHECK_INT(info().stuck, 0);
    pass(1000);
    CHECK_INT(pn_radio_rl_room(T.r, 0), 8); CHECK_INT(info().stuck, 1); CHECK_INT(ev_count(PN_EV_LINK_ROOM), 1); CHECK_INT(T.n_dead, 0);
    done();
}

/* ---------- 重发 ---------- */
static void set_everything(void)
{
    const uint8_t tail[2] = { 0x4E, 0x1A };
    CHECK_INT(pn_radio_rl_adv(T.r, PN_ADV_PAIR, 1, tail, "PISEN 4E1A", 180), PN_OK);      /* 故意倒着设 */
    CHECK_INT(pn_radio_rl_pair_window(T.r, true, PN_RL_CONN_ANY, 60), PN_OK);
    CHECK_INT(pn_radio_rl_ancs_enable(T.r, true), PN_OK);
    CHECK_INT(pn_radio_rl_batt(T.r, 77), PN_OK);
    CHECK_INT(pn_radio_rl_cache(T.r, 1, PN_CH_DEV_INFO, "{b}", 3), PN_OK);
    CHECK_INT(pn_radio_rl_cache(T.r, PN_RL_CONN_ANY, PN_CH_BIND_STATE, "{\"a\":1}", 7), PN_OK);
    CHECK_INT(pn_radio_rl_alarm(T.r, 3, EPOCH0 + 60000), PN_OK);
    CHECK_INT(pn_radio_rl_alarm(T.r, 0, EPOCH0 + 90000), PN_OK);
}
static const uint8_t k_order[] = { PN_RL_C_TIME_SET, PN_RL_C_ALARM_SET, PN_RL_C_ALARM_SET, PN_RL_C_CACHE, PN_RL_C_CACHE,
                                   PN_RL_C_BATT, PN_RL_C_ANCS_ENABLE, PN_RL_C_PAIR_WINDOW, PN_RL_C_ADV };

PN_TEST(state_before_link_is_kept)
{
    make();
    T.epoch = EPOCH0; T.epoch_ok = true;
    set_everything();
    CHECK_INT(pn_radio_rl_bond_clear(T.r, PN_RL_CONN_ANY), PN_OK); CHECK_INT(pn_radio_rl_addr_rotate(T.r), PN_OK); CHECK_INT(pn_radio_rl_time(T.r, 1), PN_OK);
    CHECK_INT(pn_radio_rl_bond_clear(T.r, 0), PN_E_LINK); CHECK_INT(pn_radio_rl_pair_window(T.r, true, 0, 60), PN_E_LINK);
    CHECK_INT(pn_radio_rl_ancs_get(T.r, 1, 2, 3), PN_E_LINK); CHECK_INT(pn_radio_rl_ancs_act(T.r, 1, true), PN_E_LINK); CHECK_INT(pn_radio_rl_stats(T.r), PN_E_LINK);
    CHECK_INT(pn_radio_rl_sleep(T.r, 1), PN_E_LINK); CHECK_INT(pn_radio_rl_wake(T.r), PN_E_LINK);
    uint16_t seq; CHECK_INT(pn_radio_rl_diag(T.r, PN_RL_DIAG_ECHO, 0, NULL, 0, &seq), PN_E_LINK);
    CHECK_INT(T.n_tx, 0);

    pn_radio_rl_up(T.r, PN_RL_WAKE_COLD, "p4");
    T.n_tx = 0; T.now += 1400;                                                /* 等 BOOT 的时候，窗口在走 */
    SAY(PN_RL_E_BOOT, 1, g_boot);
    REQUIRE(T.n_tx == 2 + (int)sizeof(k_order));
    CHECK_INT(T.tx[0].type, PN_RL_C_BOND_CLEAR); CHECK_INT(T.tx[0].b[0], 0xFF); CHECK_INT(T.tx[1].type, PN_RL_C_ADDR_ROTATE);
    for (int i = 0; i < (int)sizeof(k_order); i++) CHECK_INT(T.tx[2 + i].type, k_order[i]);
    pn_rl_time_t t; memcpy(&t, T.tx[2].b, sizeof(t)); CHECK_INT(t.epoch_ms, EPOCH0 + T.now); CHECK_INT(t.src, 1); CHECK_INT(t.valid, 1);
    pn_rl_alarm_t a; memcpy(&a, T.tx[3].b, sizeof(a)); CHECK_INT(a.id, 0); CHECK_INT(a.at_ms, EPOCH0 + 90000);
    CHECK_MEM(T.tx[5].b, "\xFF\x05{\"a\":1}", 9); CHECK_MEM(T.tx[6].b, "\x01\x01{b}", 5);
    CHECK_INT(T.tx[7].b[0], 77); CHECK_INT(T.tx[8].b[0], 1);
    pn_rl_pair_window_t p; memcpy(&p, T.tx[9].b, sizeof(p)); CHECK_INT(p.on, 1); CHECK_INT(p.conn, 0xFF); CHECK_INT(p.seconds, 59);
    pn_rl_adv_t v; memcpy(&v, T.tx[10].b, sizeof(v));
    CHECK_INT(v.mode, PN_RL_ADV_PAIR); CHECK_INT(v.flags, 1); CHECK_INT(v.tail[0], 0x4E); CHECK_INT(v.tail[1], 0x1A); CHECK_STR(v.name, "PISEN 4E1A"); CHECK_INT(v.seconds, 179);
    CHECK_INT(T.n_set, 0);                                                    /* 手机刚给的时间比 C6 的准 */
    done();
}

PN_TEST(c6_reset_restores_state)
{
    up();
    T.epoch = EPOCH0; T.epoch_ok = true;
    connect(0); connect(1);
    set_everything();
    CHECK_INT(T.n_tx, 8);                                                     /* 链路好着，设一条发一条 */
    pn_radio_rl_cache(T.r, 0, PN_CH_DEV_INFO, "{a}", 3);
    pn_radio_rl_bond_clear(T.r, 0); pn_radio_rl_addr_rotate(T.r);
    SAY(PN_RL_E_ALARM, 0, (uint8_t){ 3 }); CHECK_INT(ev_last(PN_EV_ALARM)->u.n, 3);
    pn_radio_rl_send(T.r, 0, PN_CH_CTL_TX, "x", 1);
    clear();

    T.c6_seq = 0;
    pn_rl_boot_t b = g_boot; b.reset_reason = 4; b.rtc_xtal32k = 1;
    SAY(PN_RL_E_BOOT, 0, b);                                                  /* C6 自己重启了 */
    CHECK_INT(T.n_ev, 2); CHECK_INT(ev_count(PN_EV_LINK_DOWN), 2); CHECK_INT(info().c6_resets, 1); CHECK(!info().up);
    CHECK_INT(T.n_tx, 1); CHECK_INT(T.tx[0].type, PN_RL_C_HELLO);
    CHECK_INT(pn_radio_rl_send(T.r, 0, PN_CH_CTL_TX, "x", 1), PN_E_LINK);
    T.n_tx = 0;
    SAY(PN_RL_E_BOOT, T.n_tx ? 0 : 0, b);                                     /* 又重启一次：再握手 */
    CHECK_INT(T.n_tx, 1);
    const uint16_t re = T.tx[0].seq;
    T.n_tx = 0;
    SAY(PN_RL_E_BOOT, re, b);
    CHECK_INT(ev_count(PN_EV_RADIO_BOOT), 1); CHECK_INT(ev_last(PN_EV_RADIO_BOOT)->u.radio.reset_reason, 4);
    /* C6 没有时间 → 推本机的；响过的闹钟、给某条连接放的内容、已经做完的清配对和换地址都不再发 */
    const uint8_t want[] = { PN_RL_C_TIME_SET, PN_RL_C_ALARM_SET, PN_RL_C_CACHE, PN_RL_C_BATT, PN_RL_C_ANCS_ENABLE, PN_RL_C_PAIR_WINDOW, PN_RL_C_ADV };
    REQUIRE(T.n_tx == (int)sizeof(want));
    for (int i = 0; i < (int)sizeof(want); i++) CHECK_INT(T.tx[i].type, want[i]);
    CHECK_INT(T.tx[1].b[0], 0); CHECK_INT(T.tx[2].b[0], 0xFF); CHECK_INT(T.tx[2].b[1], PN_CH_BIND_STATE);
    T.n_tx = 0; pass(1000); CHECK_INT(T.n_tx, 0);                             /* 只发一遍 */
    connect(0); CHECK_INT(pn_radio_rl_room(T.r, 0), 8);
    done();
}

PN_TEST(expired_windows_are_not_resent)
{
    up();
    const uint8_t tail[2] = { 0, 0 };
    connect(0);
    pn_radio_rl_adv(T.r, PN_ADV_PAIR, 1, tail, "PISEN 0000", 180);
    pn_radio_rl_pair_window(T.r, true, 0, 60);
    CHECK_INT(tx_count(PN_RL_C_PAIR_WINDOW), 1);
    pn_radio_rl_batt(T.r, 50);
    T.now += 10000; clear();
    pn_radio_rl_down(T.r); pn_radio_rl_up(T.r, PN_RL_WAKE_COLD, "p4"); answer_hello();
    CHECK_INT(tx_count(PN_RL_C_PAIR_WINDOW), 0);                              /* 只给连接 0 开的，跟着它作废 */
    CHECK_INT(tx_count(PN_RL_C_ADV), 1);
    pn_rl_adv_t v; memcpy(&v, tx_last(PN_RL_C_ADV)->b, sizeof(v)); CHECK_INT(v.seconds, 170);
    T.now += 171000; clear();
    pn_radio_rl_up(T.r, PN_RL_WAKE_COLD, "p4"); answer_hello();
    CHECK_INT(tx_count(PN_RL_C_ADV), 0); CHECK_INT(tx_count(PN_RL_C_BATT), 1);
    pn_radio_rl_adv(T.r, PN_ADV_SLOW, 0, tail, "PISEN 0000", 0);              /* 不限时的一直算数 */
    T.now += 9999000; clear();
    pn_radio_rl_up(T.r, PN_RL_WAKE_COLD, "p4"); answer_hello();
    CHECK_INT(tx_count(PN_RL_C_ADV), 1);
    memcpy(&v, tx_last(PN_RL_C_ADV)->b, sizeof(v)); CHECK_INT(v.seconds, 0); CHECK_INT(v.mode, PN_RL_ADV_SLOW);
    done();
}

PN_TEST(resync_without_c6_reset)
{
    up(); connect(0); clear();
    pn_radio_rl_down(T.r);
    CHECK_INT(ev_count(PN_EV_LINK_DOWN), 1); CHECK_INT(ev_count(PN_EV_RADIO_LOST), 1);
    pn_radio_rl_up(T.r, PN_RL_WAKE_SOFT, "p4"); answer_hello();
    connect(0);                                                               /* C6 没停过，手机还在 */
    SAY(PN_RL_E_ENC, 0, (pn_rl_enc_t){ 0, 1, 1, 1, 16, 0 });
    CHECK_INT(ev_count(PN_EV_LINK_UP), 1); CHECK_INT(ev_last(PN_EV_LINK_ENC)->u.link.encrypted, 1); CHECK_INT(info().c6_resets, 0);
    done();
}

PN_TEST(flush_resumes_when_queue_drains)
{
    up(); connect(0); clear();
    T.tx_full = true;
    set_everything();
    CHECK_INT(pn_radio_rl_stats(T.r), PN_E_AGAIN);
    T.tx_full = false;
    CHECK_INT(pn_radio_rl_send(T.r, 0, PN_CH_CTL_TX, "x", 1), PN_OK);         /* 欠着的先走，这一帧排在后面 */
    CHECK_INT(T.n_tx, 9); CHECK_INT(T.tx[8].type, PN_RL_C_TX); CHECK_INT(T.tx[7].type, PN_RL_C_ADV);
    T.tx_full = true; pn_radio_rl_batt(T.r, 10); pn_radio_rl_batt(T.r, 9); T.tx_full = false; T.n_tx = 0;
    pass(100);
    CHECK_INT(T.n_tx, 1); CHECK_INT(T.tx[0].b[0], 9);                         /* 只送最新的 */
    pn_radio_rl_alarm(T.r, 2, 0); CHECK_INT(T.n_tx, 2);
    CHECK_INT(pn_radio_rl_alarm(T.r, 4, 1), PN_E_ARG);
    CHECK_INT(pn_radio_rl_cache(T.r, 2, PN_CH_DEV_INFO, "x", 1), PN_E_ARG); CHECK_INT(pn_radio_rl_cache(T.r, 0, PN_CH_CTL_TX, "x", 1), PN_E_ARG);
    uint8_t big[513] = { 0 };
    CHECK_INT(pn_radio_rl_cache(T.r, 0, PN_CH_DEV_INFO, big, 512), PN_OK); CHECK_INT(pn_radio_rl_cache(T.r, 0, PN_CH_DEV_INFO, big, 513), PN_E_TOOBIG);
    done();
}

/* ---------- 失联 ---------- */
PN_TEST(idle_probe_and_lost)
{
    up(); connect(0); clear();
    pass(PN_RRL_IDLE_MS - 100); CHECK_INT(T.n_tx, 0);
    pass(100); CHECK_INT(tx_count(PN_RL_C_TIME_GET), 1);
    SAY(PN_RL_E_TIME, T.tx[0].seq, (pn_rl_time_t){ 0, 0, 0 });
    pass(PN_RRL_IDLE_MS - 100); CHECK_INT(T.n_tx, 1);                         /* 回了就重新计时 */
    pass(100); CHECK_INT(T.n_tx, 2);
    pass(PN_RRL_PROBE_MS); CHECK_INT(T.n_tx, 3); CHECK_INT(T.n_dead, 0);
    SAY(PN_RL_E_NFC_FD, 0, (uint8_t){ 1 });                                   /* 说什么都算活着 */
    CHECK_INT(ev_last(PN_EV_NFC_FIELD)->u.n, 1);
    pass(PN_RRL_IDLE_MS); CHECK_INT(T.n_tx, 4);
    clear();
    pass(PN_RRL_PROBE_MS * PN_RRL_PROBE_TRIES - 100); CHECK_INT(T.n_dead, 0);
    pass(100);
    CHECK_INT(T.n_dead, 1);
    REQUIRE(T.n_ev == 2);
    CHECK_INT(T.ev[0].type, PN_EV_LINK_DOWN); CHECK_INT(T.ev[1].type, PN_EV_RADIO_LOST);
    CHECK_INT(T.ev[1].u.n, PN_RRL_IDLE_MS + PN_RRL_PROBE_MS * PN_RRL_PROBE_TRIES);       /* 多久没听到它了 */
    CHECK_INT(pn_radio_rl_send(T.r, 0, PN_CH_CTL_TX, "x", 1), PN_E_LINK);
    SAY(PN_RL_E_BOOT, 0, g_boot); CHECK_INT(T.n_tx, 1);                       /* 链路还没重建好，先不理 */
    done();
}

PN_TEST(hold_and_sleep_stop_probing)
{
    up();
    pn_radio_rl_hold(T.r, true); pass(120000); CHECK_INT(T.n_tx, 0); CHECK_INT(T.n_dead, 0);
    pn_radio_rl_hold(T.r, false); pass(PN_RRL_IDLE_MS - 100); CHECK_INT(T.n_tx, 0);
    pass(100); CHECK_INT(T.n_tx, 1); SAY(PN_RL_E_TIME, T.tx[0].seq, (pn_rl_time_t){ 0, 0, 0 }); clear();

    CHECK_INT(pn_radio_rl_sleep(T.r, PN_RL_SLEEP_LIGHT), PN_OK); CHECK_INT(T.tx[0].type, PN_RL_C_SLEEP); CHECK_INT(T.tx[0].b[0], 1);
    SAY(PN_RL_E_SLEEP_ACK, T.tx[0].seq, (uint8_t){ 1 }); CHECK_INT(T.ack, 1);
    pass(3600000); CHECK_INT(T.n_tx, 1); CHECK_INT(T.n_dead, 0);
    T.tx_full = true; CHECK_INT(pn_radio_rl_wake(T.r), PN_E_AGAIN); T.tx_full = false;
    CHECK_INT(pn_radio_rl_wake(T.r), PN_OK); CHECK_INT(T.tx[1].type, PN_RL_C_WAKE_ACK); CHECK_INT(T.tx[1].len, 0);
    pass(PN_RRL_IDLE_MS - 100); CHECK_INT(T.n_tx, 2);
    pass(100); CHECK_INT(T.n_tx, 3); CHECK_INT(T.tx[2].type, PN_RL_C_TIME_GET);
    done();

    make(); pn_radio_rl_hold(T.r, true); pn_radio_rl_up(T.r, PN_RL_WAKE_COLD, "p4");
    pass(60000); CHECK_INT(T.n_tx, 1); CHECK_INT(T.n_dead, 0);
    pn_radio_rl_hold(T.r, false); pass(PN_RRL_HELLO_MS); CHECK_INT(T.n_tx, 2);
    done();
}

/* ---------- 对时 ---------- */
PN_TEST(time_follows_c6)
{
    make();
    pn_radio_rl_up(T.r, PN_RL_WAKE_DEEP, "p4");
    pn_rl_boot_t b = g_boot; b.time_valid = 1; b.epoch_ms = EPOCH0;
    SAY(PN_RL_E_BOOT, 1, b);
    CHECK_INT(T.n_set, 1); CHECK_INT(T.epoch + T.now, EPOCH0); CHECK_INT(ev_count(PN_EV_TIME), 1); CHECK_INT(tx_count(PN_RL_C_TIME_SET), 0);
    SAY(PN_RL_E_TIME, 0, (pn_rl_time_t){ EPOCH0 + PN_RRL_SLACK_MS, 1, 3 }); SAY(PN_RL_E_TIME, 0, (pn_rl_time_t){ EPOCH0 - PN_RRL_SLACK_MS, 1, 3 });
    CHECK_INT(T.n_set, 1);
    SAY(PN_RL_E_TIME, 0, (pn_rl_time_t){ EPOCH0 + PN_RRL_SLACK_MS + 1, 1, 3 });
    CHECK_INT(T.n_set, 2); CHECK_INT(ev_count(PN_EV_TIME), 2); CHECK_INT(T.epoch + T.now, EPOCH0 + PN_RRL_SLACK_MS + 1);
    SAY(PN_RL_E_TIME, 0, (pn_rl_time_t){ 12345, 1, 3 });                      /* 1970 年：当没有，推本机的 */
    CHECK_INT(T.n_set, 2); CHECK_INT(tx_count(PN_RL_C_TIME_SET), 1); CHECK_INT(tx_last(PN_RL_C_TIME_SET)->b[9], 3);
    done();
}

PN_TEST(time_pushes_ours)
{
    up();
    T.epoch = EPOCH0; T.epoch_ok = true;
    pn_radio_rl_time(T.r, 2);
    pn_rl_time_t t; memcpy(&t, tx_last(PN_RL_C_TIME_SET)->b, sizeof(t)); CHECK_INT(t.epoch_ms, EPOCH0 + T.now); CHECK_INT(t.src, 2);
    T.n_tx = 0; T.tx_full = true; pn_radio_rl_time(T.r, 1); T.tx_full = false;
    SAY(PN_RL_E_TIME, 0, (pn_rl_time_t){ EPOCH0 + 999999, 1, 3 });            /* 旧时间；新的还在路上 */
    CHECK_INT(T.n_set, 0);
    pass(100); CHECK_INT(tx_count(PN_RL_C_TIME_SET), 1);
    done();

    make();                                                                   /* C6 晶振没起振：它的钟一分钟能差几秒，不跟 */
    T.epoch = EPOCH0; T.epoch_ok = true;
    pn_radio_rl_up(T.r, PN_RL_WAKE_COLD, "p4");
    pn_rl_boot_t b = g_boot; b.time_valid = 1; b.rtc_xtal32k = 0; b.epoch_ms = EPOCH0 + 9000;
    SAY(PN_RL_E_BOOT, 1, b);
    CHECK_INT(T.n_set, 0); CHECK_INT(tx_count(PN_RL_C_TIME_SET), 1); CHECK_INT(ev_last(PN_EV_RADIO_BOOT)->u.radio.xtal32k, 0);
    done();

    up(); pn_radio_rl_time(T.r, 1); CHECK_INT(T.n_tx, 0); pass(1000); CHECK_INT(T.n_tx, 0);   /* 本机也没有时间，没什么可说的 */
    done();
}

/* ---------- 核心忙不过来 ---------- */
PN_TEST(core_queue_full_keeps_order)
{
    up(); connect(0); clear();
    T.post_full = true;
    uint8_t i = 0;
    const uint16_t s0 = (uint16_t)(T.c6_seq + 1);
    while (c6_raw(PN_RL_E_RX, (uint16_t)(s0 + i), 0, &(pn_rl_data_t){ 0, PN_CH_BULK_RX }, 2, &i, 1) == PN_OK) i++;
    CHECK(i >= 8); CHECK(i < 24);
    const uint32_t rx = info().rx;
    CHECK_INT(c6_raw(PN_RL_E_RX, (uint16_t)(s0 + i), 0, &(pn_rl_data_t){ 0, PN_CH_BULK_RX }, 2, &i, 1), PN_E_AGAIN);
    CHECK_INT(info().rx, rx);                                                 /* 没收下的不计数，原样再喂就行 */
    pn_radio_rl_down(T.r);                                                    /* 满着的时候断线也不丢事件 */
    T.post_full = false;
    pn_radio_rl_tick(T.r);
    REQUIRE(T.n_ev == i + 2);
    for (int k = 0; k < i; k++) { CHECK_INT(T.ev[k].type, PN_EV_RX); CHECK_INT(T.ev[k].u.rx.data[0], k); }
    CHECK_INT(T.ev[i].type, PN_EV_LINK_DOWN); CHECK_INT(T.ev[i + 1].type, PN_EV_RADIO_LOST);
    done();

    up(); connect(0); clear(); T.post_full = true;                            /* 带着没投出去的数据销毁，不漏内存（地址检查看） */
    c6_say(PN_RL_E_RX, 0, &(pn_rl_data_t){ 0, PN_CH_BULK_RX }, 2, "abc", 3);
    done();
}

PN_TEST(no_memory_is_retried)
{
    up(); connect(0); clear();
    T.no_mem = true;
    CHECK_INT(c6_raw(PN_RL_E_RX, (uint16_t)(T.c6_seq + 1), 0, &(pn_rl_data_t){ 0, PN_CH_CTL_RX }, 2, "abc", 3), PN_E_AGAIN); CHECK_INT(T.n_ev, 0);
    T.no_mem = false;
    CHECK_INT(c6_raw(PN_RL_E_RX, (uint16_t)(T.c6_seq + 1), 0, &(pn_rl_data_t){ 0, PN_CH_CTL_RX }, 2, "abc", 3), PN_OK); CHECK_INT(T.n_ev, 1);
    const pn_radio_rl_cfg_t c = { .alloc = f_alloc };
    T.no_mem = true; CHECK(pn_radio_rl_new(&c) == NULL); T.no_mem = false;
    done();
}

/* ---------- 序号 ---------- */
PN_TEST(sequence_numbers)
{
    up(); connect(0); clear();
    c6_raw(PN_RL_E_NFC_FD, 5000, 0, "\1", 1, NULL, 0);                                  /* 断号：这条照收，然后重新对一遍 */
    CHECK_INT(info().gap, 1); CHECK_INT(ev_count(PN_EV_NFC_FIELD), 1); CHECK_INT(ev_count(PN_EV_LINK_DOWN), 1);
    CHECK_INT(tx_count(PN_RL_C_HELLO), 1); CHECK(!info().up); CHECK_INT(ev_count(PN_EV_RADIO_LOST), 0);
    c6_raw(PN_RL_E_NFC_FD, 4998, 0, "\1", 1, NULL, 0);                                  /* 正在对，再断号只记一笔 */
    CHECK_INT(info().gap, 2); CHECK_INT(tx_count(PN_RL_C_HELLO), 1); CHECK_INT(ev_count(PN_EV_NFC_FIELD), 1);
    T.c6_seq = 0xFFFE; answer_hello(); connect(0);                                      /* 0xFFFF 之后是 1，不算断 */
    CHECK_INT(T.c6_seq, 1); CHECK_INT(info().gap, 2); CHECK(info().up); CHECK_INT(ev_count(PN_EV_LINK_UP), 1); CHECK_INT(info().c6_resets, 0);

    clear(); pn_radio_rl_resync(T.r); pn_radio_rl_resync(T.r);                          /* 平台说发丢过 */
    CHECK_INT(tx_count(PN_RL_C_HELLO), 1); CHECK_INT(ev_count(PN_EV_LINK_DOWN), 1);
    answer_hello(); clear();
    pn_radio_rl_down(T.r); pn_radio_rl_resync(T.r); CHECK_INT(T.n_tx, 0);               /* 没通就没什么可对的 */
    pn_radio_rl_up(T.r, PN_RL_WAKE_COLD, "p4"); answer_hello();
    uint16_t last = 0;
    for (int i = 0; i < 66000; i++) {
        T.n_tx = 0; CHECK_INT(pn_radio_rl_stats(T.r), PN_OK);
        const uint16_t s = T.tx[0].seq;
        if (i && s != (last == 0xFFFF ? 1 : last + 1)) { CHECK_INT(s, last + 1); break; }
        last = s;
    }
    done();
}

/* ---------- 其余消息 ---------- */
PN_TEST(ancs)
{
    up();
    SAY(PN_RL_E_ANCS_STATE, 0, (uint8_t){ PN_RL_ANCS_READY }); CHECK_INT(ev_last(PN_EV_ANCS_STATE)->u.n, PN_ANCS_READY);
    SAY(PN_RL_E_ANCS_NOTIF, 0, (pn_rl_ancs_notif_t){ 0, 0x18, 1, 2, 0xAABBCCDD });
    const pn_ev_t *e = ev_last(PN_EV_ANCS_NOTIF);
    CHECK_INT(e->u.ancs.flags, 0x18); CHECK_INT(e->u.ancs.category, 1); CHECK_INT(e->u.ancs.count, 2); CHECK_INT(e->u.ancs.uid, 0xAABBCCDD);
    const uint8_t tlv[] = { 0, 3, 0, 'a', 'b', 'c', 1, 0, 0 };
    c6_say(PN_RL_E_ANCS_ATTR, 0, &(pn_rl_ancs_attr_t){ 7, 1, 2 }, sizeof(pn_rl_ancs_attr_t), tlv, sizeof(tlv));
    e = ev_last(PN_EV_ANCS_ATTR);
    REQUIRE(e != NULL);
    CHECK_INT(e->u.attr.uid, 7); CHECK_INT(e->u.attr.last, 1); CHECK_INT(e->u.attr.n, 2); CHECK_INT(e->u.attr.len, sizeof(tlv)); CHECK_MEM(e->u.attr.data, tlv, sizeof(tlv));
    SAY(PN_RL_E_ANCS_ATTR, 0, (pn_rl_ancs_attr_t){ 8, 1, 0 }); CHECK_INT(ev_last(PN_EV_ANCS_ATTR)->u.attr.uid, 8);   /* 一个属性都没有也行 */
    SAY(PN_RL_E_ANCS_RESULT, 0, (pn_rl_ancs_result_t){ 7, 1, 0xA3 });
    e = ev_last(PN_EV_ANCS_RESULT); CHECK_INT(e->u.ancs_rsp.positive, 0); CHECK_INT(e->u.ancs_rsp.err, 0xA3); CHECK_INT(e->u.ancs_rsp.uid, 7);
    CHECK_INT(pn_radio_rl_ancs_get(T.r, 7, 0x2A, 300), PN_OK);
    pn_rl_ancs_get_t g; memcpy(&g, tx_last(PN_RL_C_ANCS_GET)->b, sizeof(g)); CHECK_INT(g.uid, 7); CHECK_INT(g.mask, 0x2A); CHECK_INT(g.max_len, 300);
    CHECK_INT(pn_radio_rl_ancs_act(T.r, 7, true), PN_OK); CHECK_INT(tx_last(PN_RL_C_ANCS_ACT)->b[4], 0);
    CHECK_INT(pn_radio_rl_ancs_act(T.r, 7, false), PN_OK); CHECK_INT(tx_last(PN_RL_C_ANCS_ACT)->b[4], 1);
    done();
}

PN_TEST(diag_stats_log_reject)
{
    up();
    uint16_t seq = 0;
    CHECK_INT(pn_radio_rl_diag(T.r, PN_RL_DIAG_ECHO, -3, "ping", 4, &seq), PN_OK);
    const msg_t *m = tx_last(PN_RL_C_DIAG); CHECK_INT(m->seq, seq); CHECK_INT(m->b[0], PN_RL_DIAG_ECHO); CHECK_MEM(m->b + 1, "\xFD\xFF\xFF\xFF" "ping", 8);
    c6_say(PN_RL_E_DIAG, seq, &(pn_rl_diag_rsp_t){ PN_RL_DIAG_ECHO, 1, 4, -9 }, sizeof(pn_rl_diag_rsp_t), "ping", 4);
    CHECK_INT(T.n_dg, 1); CHECK_INT(T.dg.seq, seq); CHECK_INT(T.dg.ok, 1); CHECK_INT(T.dg.val, 4); CHECK_INT(T.dg.val2, -9); CHECK_INT(T.dg.n, 4); CHECK_MEM(T.dg_data, "ping", 4);
    static uint8_t big[PN_RL_MAX]; CHECK_INT(pn_radio_rl_diag(T.r, PN_RL_DIAG_ECHO, 0, big, sizeof(big), &seq), PN_E_ARG);

    CHECK_INT(pn_radio_rl_stats(T.r), PN_OK); CHECK_INT(tx_count(PN_RL_C_STATS_GET), 1);
    SAY(PN_RL_E_STATS, 0, (pn_rl_stats_t){ .min_heap = 1234, .tx_dropped = 5, .temp_c = -3, .rssi = -61, .parked = 6 });
    const pn_ev_t *e = ev_last(PN_EV_RADIO_STATS);
    CHECK_INT(e->u.stats.rssi, -61); CHECK_INT(e->u.stats.temp_c, -3); CHECK_INT(e->u.stats.min_heap, 1234); CHECK_INT(e->u.stats.tx_dropped, 5); CHECK_INT(e->u.stats.parked, 6);

    c6_say(PN_RL_E_LOG, 0, "\1", 1, "heap low", 8); CHECK_STR(T.log, "C6：heap low"); CHECK_INT(T.lv, PN_LOG_W);
    c6_say(PN_RL_E_LOG, 0, "\x09", 1, big, 3000); CHECK_INT(T.lv, PN_LOG_D);

    SAY(PN_RL_E_REJECT, 0, (pn_rl_reject_t){ 3 }); CHECK_INT(ev_last(PN_EV_REJECTED)->u.n, 3);
    SAY(PN_RL_E_REJECT, 0, (pn_rl_reject_t){ 5 }); CHECK_INT(ev_last(PN_EV_REJECTED)->u.n, 5);
    SAY(PN_RL_E_BOOT, 0, g_boot); answer_hello();
    SAY(PN_RL_E_REJECT, 0, (pn_rl_reject_t){ 1 }); CHECK_INT(ev_last(PN_EV_REJECTED)->u.n, 6);        /* C6 重启后接着数 */
    done();
}

/* ---------- 坏数据 ---------- */
PN_TEST(malformed_is_dropped)
{
    up(); connect(0); clear();
    uint8_t m[64];
    const size_t n = pn_rl_pack(m, sizeof(m), PN_RL_E_ENC, 9, 0, &(pn_rl_enc_t){ 0, 1, 1, 1, 16, 0 }, sizeof(pn_rl_enc_t), NULL, 0);
    uint32_t bad = info().bad;
    for (size_t k = 0; k < n; k++) CHECK_INT(pn_radio_rl_input(T.r, m, k), PN_E_ARG);                  /* 截断 */
    CHECK_INT(pn_radio_rl_input(T.r, m, n + 1), PN_E_ARG);
    m[0] = 2; CHECK_INT(pn_radio_rl_input(T.r, m, n), PN_E_ARG); m[0] = PN_RL_VER;                     /* 版本不对 */
    m[1] = 0x7E; CHECK_INT(pn_radio_rl_input(T.r, m, n), PN_E_ARG);                                    /* 没这种消息 */
    CHECK_INT(info().bad, bad + n + 3);
    bad = info().bad;
    CHECK_INT(c6_raw(PN_RL_C_TIME_GET, 10, 0, NULL, 0, NULL, 0), PN_E_ARG);                            /* 方向反了 */
    CHECK_INT(SAY(PN_RL_E_ALARM, 0, (uint8_t){ 4 }), PN_E_ARG);
    const pn_rl_ancs_attr_t a = { 7, 1, 2 };
    CHECK_INT(c6_say(PN_RL_E_ANCS_ATTR, 0, &a, sizeof(a), "\0\3\0abc", 6), PN_E_ARG);                  /* 说有两个，只给一个 */
    CHECK_INT(c6_say(PN_RL_E_ANCS_ATTR, 0, &a, sizeof(a), "\0\3\0abc\1\xFF\xFFz", 10), PN_E_ARG);      /* 长度越界 */
    CHECK_INT(c6_say(PN_RL_E_ANCS_ATTR, 0, &a, sizeof(a), "\0\0\0\1\0\0\2", 7), PN_E_ARG);             /* 后面多一截 */
    CHECK_INT(info().bad, bad + 5); CHECK_INT(T.n_ev, 0);
    CHECK(info().up);
    done();
}

static uint32_t rnd(void) { static uint32_t x = 2463534242u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }

/* 随机消息、随机调用、随机故障一起上。看的是：不越界、不漏内存、待投队列不溢出、事件总是先 UP 后 DOWN */
PN_TEST(fuzz)
{
    make();
    pn_radio_rl_up(T.r, PN_RL_WAKE_COLD, "p4");
    bool linked[2] = { false, false };
    for (int i = 0; i < 200000; i++) {
        uint8_t m[700]; size_t n;
        const uint32_t a = rnd();
        T.tx_full = (a >> 8) % 16 == 0; T.post_full = (a >> 12) % 8 == 0; T.no_mem = (a >> 16) % 64 == 0;
        switch (a % 8) {
        case 0: n = rnd() % sizeof(m); for (size_t k = 0; k < n; k++) m[k] = (uint8_t)rnd(); pn_radio_rl_input(T.r, m, n); break;
        case 1: case 2: case 3: {
            const uint8_t type = (uint8_t)(rnd() % 0x34);
            const int min = pn_rl_min_len(type);
            if (min < 0) break;
            uint8_t b[400]; const size_t l = (size_t)min + (rnd() % 3 ? 0 : rnd() % 300);
            for (size_t k = 0; k < l; k++) b[k] = (uint8_t)(rnd() % 5 ? rnd() % 3 : rnd());
            const msg_t *h = tx_last(PN_RL_C_HELLO);
            const uint16_t next = T.c6_seq == 0xFFFF ? 1 : T.c6_seq + 1;
            const uint16_t seq = rnd() % 64 ? next : (uint16_t)rnd();
            n = pn_rl_pack(m, sizeof(m), type, seq, h && rnd() % 2 ? h->seq : 0, b, l, NULL, 0);
            if (pn_radio_rl_input(T.r, m, n) != PN_E_AGAIN) T.c6_seq = seq;
            break;
        }
        case 4: { uint8_t b[600] = { 0 }; pn_radio_rl_send(T.r, rnd() % 3, PN_CH_CTL_TX, b, rnd() % 600); pn_radio_rl_room(T.r, rnd() % 3); break; }
        case 5: T.now += rnd() % 400; pn_radio_rl_tick(T.r); break;
        case 6:
            switch (rnd() % 8) {
            case 0: pn_radio_rl_cache(T.r, rnd() % 2 ? 0xFF : rnd() % 3, PN_CH_DEV_INFO, m, 100); break;
            case 1: pn_radio_rl_pair_window(T.r, rnd() % 2, rnd() % 2 ? 0xFF : rnd() % 3, rnd() % 5); break;
            case 2: pn_radio_rl_adv(T.r, rnd() % 4, 0, (uint8_t[2]){ 1, 2 }, "PISEN 4E1A and too long", rnd() % 5); break;
            case 3: pn_radio_rl_bond_clear(T.r, rnd() % 3); break;
            case 4: pn_radio_rl_alarm(T.r, rnd() % 5, rnd() % 2 ? EPOCH0 : 0); break;
            case 5: pn_radio_rl_time(T.r, 1); break;
            case 6: pn_radio_rl_sleep(T.r, 1); break;
            default: pn_radio_rl_wake(T.r); break;
            }
            break;
        default: if (rnd() % 50 == 0) { pn_radio_rl_down(T.r); } else if (rnd() % 20 == 0) pn_radio_rl_up(T.r, 0, "p4"); break;
        }
        if (T.n_ev > 300) {
            for (int k = 0; k < T.n_ev; k++) {
                const pn_ev_t *e = &T.ev[k];
                if (e->type == PN_EV_LINK_UP) { CHECK(!linked[e->u.link.conn]); linked[e->u.link.conn] = true; }
                if (e->type == PN_EV_LINK_DOWN) { CHECK(linked[e->u.link.conn]); linked[e->u.link.conn] = false; }
                if (e->type == PN_EV_RX) { CHECK(linked[e->u.rx.conn]); CHECK(e->u.rx.data != NULL); }
            }
            clear();
        }
    }
    CHECK(info().rx > 10000); CHECK(info().bad > 10000); CHECK(info().boots > 100);
    done();
}

/* ---------- 端口表 ---------- */
PN_RADIO_RL_THUNKS((pn_radio_rl_t *)ctx)
PN_TEST(port_table)
{
    static const pn_radio_port_t P = { PN_RADIO_RL_PORT_FNS };
    up(); connect(0); clear();
    void *c = T.r;
    CHECK_INT(P.cache(c, 0, PN_CH_DEV_INFO, "x", 1), PN_OK); CHECK_INT(P.profile(c, 0, PN_PROFILE_BULK), PN_OK);
    CHECK_INT(P.adv(c, PN_ADV_FAST, 0, (uint8_t[2]){ 1, 2 }, "PISEN", 0), PN_OK); CHECK_INT(P.pair_window(c, false, 0xFF, 0), PN_OK);
    CHECK_INT(P.numcmp(c, 0, false), PN_OK); CHECK_INT(P.addr_rotate(c), PN_OK); CHECK_INT(P.ancs_enable(c, false), PN_OK);
    CHECK_INT(P.ancs_get(c, 1, 1, 1), PN_OK); CHECK_INT(P.ancs_act(c, 1, true), PN_OK); CHECK_INT(P.alarm(c, 1, EPOCH0), PN_OK);
    CHECK_INT(P.batt(c, 5), PN_OK); CHECK_INT(P.stats(c), PN_OK);
    CHECK_INT(T.n_tx, 12);
    done();
}
