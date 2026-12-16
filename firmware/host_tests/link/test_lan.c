/*
 * test_lan.c —— 局域网直连（docs/02 第 8 节）。加解密的逐字节样本在 test_fixtures.c，这里看什么时候开、什么时候关、放行什么。
 */
#include "lk.h"

#define TTL "{\"ttl_s\":30}"
static pn_radio_port_t g_radio; static int g_listen; static int my_listen(void *ctx, uint16_t ttl, uint16_t *port) { fake_t *f = ctx; if (g_listen) return g_listen; f->lan_on = true; f->lan_ttl = ttl; *port = 47001; return PN_OK; }
static fake_t *start(phone_t **p)
{
    g_nbus = 0; g_listen = 0; fake_t *f = fake_new(NULL); g_radio = *f->port.radio; g_radio.lan_listen = my_listen; f->port.radio = &g_radio; fake_boot(f, PN_BOOT_POWER_ON);
    fake_cap(f, PN_CAP_LAN, true); f->sv.net.st = PNE_WIFI_ST_UP; PN_COPY(f->sv.net.ip, "192.168.1.8");
    *p = lk_in(f, 0, PN_LINE_BLE);
    return f;
}
static uint16_t g_seq; static int voice(fake_t *f) { uint8_t fr[40]; uint16_t nx; size_t n = pn_frame_cut(fr, 40, PN_MAGIC_VOICE, 0, 1, g_seq, (const uint8_t *)"abc", 3, 0, &nx); int r = pn_bulk_send(f->c, fr, n); g_seq += !r; return r; }
static int trace_last(fake_t *f, uint16_t code, int32_t *a) { for (int i = f->sv.n_trace; i--; ) if (f->sv.trace[i].code == code) { *a = f->sv.trace[i].a; return f->sv.trace[i].ok; } return -1; }

PN_TEST(only_when_it_can)
{
    phone_t *p; fake_t *f = start(&p);
    fake_cap(f, PN_CAP_LAN, false); PHONE_ERR(p, "lan_open", TTL, "not_supported"); fake_cap(f, PN_CAP_LAN, true);
    f->sv.net.st = PNE_WIFI_ST_CONNECTING; PHONE_ERR(p, "lan_open", TTL, "not_supported"); f->sv.net.st = PNE_WIFI_ST_UP; f->sv.net.ip[0] = 0; PHONE_ERR(p, "lan_open", TTL, "not_supported"); PN_COPY(f->sv.net.ip, "10.0.0.2");
    g_listen = PN_E_UNSUPPORTED; PHONE_ERR(p, "lan_open", TTL, "not_supported"); g_listen = PN_E_LINK; PHONE_ERR(p, "lan_open", TTL, "not_supported"); g_listen = PN_E_IO; PHONE_ERR(p, "lan_open", TTL, "io"); g_listen = 0;
    PHONE_ERR(p, "lan_open", "{\"ttl_s\":\"a\"}", "bad_field:ttl_s"); PHONE_ERR(p, "lan_open", NULL, "bad_field:ttl_s");
    CHECK(!f->lan_on); CHECK_INT(f->sv.n_no_sleep, 0);
    const char *e; cJSON *d = phone_call(p, "lan_open", "{\"ttl_s\":60}", &e); CHECK_STR(e, "ok"); CHECK_STR(pn_js(d, "ip", ""), "10.0.0.2"); CHECK_INT(pn_jn(d, "port", 0), 47001); CHECK_INT(strlen(pn_js(d, "sid", "")), 32); CHECK_INT(f->lan_ttl, 60); cJSON_Delete(d);
    CHECK_INT(f->sv.n_no_sleep, 1); CHECK(!pn_lan_up(f->c));
    PHONE_OK(p, "lan_open", "{\"ttl_s\":60000}"); CHECK_INT(f->lan_ttl, 300); PHONE_OK(p, "lan_open", "{\"ttl_s\":0}"); CHECK_INT(f->lan_ttl, 30); CHECK_INT(f->sv.n_no_sleep, 1);       /* 反复开：只算一次不许睡 */
    fake_run(f, 30100); CHECK(!f->lan_on); CHECK_INT(f->sv.n_no_sleep, 0);                 /* 没人来连 */
    lk_off(f);
}

PN_TEST(big_data_takes_the_lan)
{
    phone_t *p; fake_t *f = start(&p); int32_t a; g_seq = 0;
    CHECK_INT(pn_bulk_max(f->c), 244); CHECK_INT(voice(f), 0); CHECK_INT(p->bulk[0].conn, 0);
    CHECK_STR(phone_lan(p), "ok"); CHECK(pn_lan_up(f->c)); CHECK_INT(pn_bulk_max(f->c), PN_FRAME_LAN); CHECK_INT(trace_last(f, PN_T_LAN_AUTH, &a), 1);
    for (int i = 0; i < 20; i++) CHECK_INT(voice(f), 0);
    CHECK_INT(p->n_bulk, 21); CHECK_INT(p->bulk[20].conn, PN_CONN_LAN); CHECK_INT(p->bulk[20].at, 20);
    /* 推送照旧走蓝牙；从局域网来的请求从局域网回 */
    CHECK_INT(lk_push(f, "rec_evt", PN_PUSH_ACK, NULL, NULL), 0); CHECK_INT(phone_push_n(p, "rec_evt"), 1); CHECK_INT(f->tx[f->n_tx - 1].conn, 0);
    p->via_lan = true; PHONE_ERR(p, "rec_list", "{}", "not_supported"); CHECK_INT(f->tx[f->n_tx - 1].conn, PN_CONN_LAN);
    static const char *const NO[] = { "lan_open", "fac_info", "fac_shot" }; for (int i = 0; i < 3; i++) PHONE_ERR(p, NO[i], NULL, "denied");
    PHONE_ERR(p, "hello", "{\"n_app\":\"00112233445566778899aabbccddeeff\",\"proto\":1,\"app_ver\":\"1\",\"platform\":\"ios\"}", "denied"); PHONE_ERR(p, "bu_cun_zai", NULL, "bad_op"); CHECK(pn_linked(f->c));
    int bad = (int)pn_conn(f->c, 2)->bad, tx = f->n_tx; uint8_t fr[8] = { 0 }; p->via_lan = true;
    phone_raw(p, PN_CH_BULK_RX, fr, 8); CHECK_INT(pn_conn(f->c, 2)->bad, bad + 1); CHECK_INT(f->n_tx, tx);
    /* 断了：换回蓝牙，等着发的人会被叫一声 */
    phone_lan_down(p); CHECK(!pn_lan_up(f->c)); CHECK(!f->lan_on); CHECK_INT(pn_bulk_max(f->c), 244); CHECK_INT(voice(f), 0); CHECK_INT(p->bulk[21].conn, 0); CHECK_INT(trace_last(f, PN_T_LAN_CLOSE, &a), 1); CHECK_INT(f->sv.n_no_sleep, 0);
    f->sv.xfer_busy = true; CHECK_STR(phone_lan(p), "ok"); phone_lan_down(p); CHECK_INT(trace_last(f, PN_T_LAN_CLOSE, &a), 0);       /* 传到一半断的算没成 */
    lk_off(f);
}

static int g_room; static void on_room(pn_core_t *c, void *arg) { g_room++; }
PN_TEST(route_change_wakes_the_sender)
{
    phone_t *p; fake_t *f = start(&p); pn_bulk_on(f->c, PN_MAGIC_FILE, NULL, on_room, NULL); g_room = 0; g_seq = 0;
    CHECK_STR(phone_lan(p), "ok"); CHECK_INT(g_room, 1); phone_lan_down(p); CHECK_INT(g_room, 2);
    lk_off(f);
}

/* 平台说满了：封好的那条留着原样再发。重新封会用掉同一个计数，那是加密里最不能犯的错 */
PN_TEST(full_line_keeps_the_counter_in_step)
{
    phone_t *p; fake_t *f = start(&p); g_seq = 0; CHECK_STR(phone_lan(p), "ok"); int got = p->n_bulk;
    f->room = 0; CHECK_INT(voice(f), 0);                                                   /* 这条收下了，压在手里 */
    CHECK_INT(voice(f), PN_E_AGAIN); CHECK_INT(voice(f), PN_E_AGAIN); CHECK_INT(p->n_bulk, got);
    f->room = 1; fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ROOM, .u.link = { .conn = 2 } }); CHECK_INT(p->n_bulk, got + 1);
    for (int i = 0; i < 50; i++) { f->room = i % 3; voice(f); if (i % 4 == 0) { f->room += 2; fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ROOM, .u.link = { .conn = 2 } }); } }
    f->room = 1000; fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ROOM, .u.link = { .conn = 2 } }); CHECK_INT(p->n_bulk, got + g_seq); CHECK(pn_lan_up(f->c));       /* 假手机按顺序解密，错一个数就解不开 */
    lk_off(f);
}

PN_TEST(records_that_do_not_fit)
{
    phone_t *p; fake_t *f = start(&p); uint8_t rec[64], k[32] = { 1 }; int32_t a;
    /* 钥匙不对：一条就断 */
    PHONE_OK(p, "lan_open", TTL); fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_UP, .u.link = { .conn = 2, .line = PN_LINE_LAN } }); int n = pn_lan_seal(&f->port, k, 0, (const uint8_t *)"\xF0{\"lc\":\"lan\"}", 13, rec);
    pn_ev_t e = { .type = PN_EV_RX, .u.rx = { .conn = 2, .len = (uint16_t)n, .data = malloc(64) } }; memcpy(e.u.rx.data, rec, (size_t)n); fake_ev(f, e); CHECK(!f->lan_on); CHECK_INT(trace_last(f, PN_T_LAN_AUTH, &a), 0); CHECK(pn_linked(f->c));
    /* 通了以后来一条对不上的：断，不往下传 */
    CHECK_STR(phone_lan(p), "ok"); e.u.rx.data = malloc(64); memcpy(e.u.rx.data, rec, (size_t)n); fake_ev(f, e); CHECK(!pn_lan_up(f->c)); CHECK(!pn_conn(f->c, 2)->up); CHECK(pn_linked(f->c));
    /* 收摊以后才到的 */
    e.u.rx.data = malloc(64); memcpy(e.u.rx.data, rec, (size_t)n); fake_ev(f, e); e.u.rx.data = malloc(1); e.u.rx.len = 0; fake_ev(f, e); CHECK(!pn_lan_up(f->c));
    lk_off(f);
}

PN_TEST(nobody_says_the_first_line)
{
    phone_t *p; fake_t *f = start(&p);
    PHONE_OK(p, "lan_open", "{\"ttl_s\":300}"); fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_UP, .u.link = { .conn = 2, .line = PN_LINE_LAN } }); CHECK(!pn_lan_up(f->c)); CHECK(!pn_conn(f->c, 2)->up);
    fake_run(f, 9900); CHECK(f->lan_on); fake_run(f, 200); CHECK(!f->lan_on); CHECK_INT(f->sv.n_no_sleep, 0);
    lk_off(f);
}

PN_TEST(idle_then_gone)
{
    phone_t *p; fake_t *f = start(&p); int32_t a; g_seq = 0; CHECK_STR(phone_lan(p), "ok"); fake_run(f, 100000); voice(f); fake_run(f, 100000); CHECK(pn_lan_up(f->c)); fake_run(f, 21000); CHECK(!pn_lan_up(f->c)); CHECK_INT(trace_last(f, PN_T_LAN_CLOSE, &a), 0); CHECK(pn_linked(f->c));
    lk_off(f);
}

/* 蓝牙断了，正在传的传完：30 秒内只收确认，别的不收 */
PN_TEST(bluetooth_lost_while_copying)
{
    phone_t *p; fake_t *f = start(&p); g_seq = 0; CHECK_STR(phone_lan(p), "ok"); p->via_lan = true;
    phone_ble_away(p); CHECK(!pn_linked(f->c)); CHECK(pn_lan_grace(f->c)); CHECK_INT(voice(f), 0); CHECK_INT(p->bulk[p->n_bulk - 1].conn, 2);
    CHECK_STR(pn_sess_gate(f->c, 2, PN_OP_REC_LIST, NULL), "no_session"); CHECK_STR(pn_sess_gate(f->c, 2, PN_OP_LAN_OPEN, NULL), "denied"); CHECK_STR(pn_sess_gate(f->c, 2, -1, NULL), "no_session");
    CHECK(!pn_sess_gate(f->c, 2, PN_OP_XFER_ACK, NULL)); CHECK(!pn_sess_gate(f->c, 2, PN_OP_XFER_ABORT, NULL)); CHECK(!pn_sess_gate(f->c, 2, PN_OP_REC_ACK, NULL));
    CHECK_INT(lk_push(f, "xfer_end", 0, NULL, NULL), 0); CHECK_INT(f->tx[f->n_tx - 1].conn, 2); CHECK_INT(lk_push(f, "state", 0, NULL, NULL), PN_E_LINK);
    fake_run(f, 29000); CHECK(pn_lan_up(f->c)); fake_run(f, 1100); CHECK(!pn_lan_up(f->c)); CHECK_INT(voice(f), PN_E_LINK);
    /* 30 秒内回来了：接着用，不再倒数 */
    phone_away(p); REQUIRE(lk_enc(p)); CHECK_STR(phone_login(p), "ok"); CHECK_STR(phone_lan(p), "ok"); phone_ble_away(p); fake_run(f, 20000);
    REQUIRE(lk_enc(p)); CHECK(pn_lan_grace(f->c)); CHECK_STR(phone_login(p), "ok"); CHECK(!pn_lan_grace(f->c)); fake_run(f, 20000); CHECK(pn_lan_up(f->c));
    lk_off(f);
}

PN_TEST(closed_when_it_must)
{
    phone_t *p; fake_t *f = start(&p); CHECK_STR(phone_lan(p), "ok"); pn_bus(f->c, PN_BUS_WIFI, PN_WIFI_UP, NULL); fake_settle(f); CHECK(pn_lan_up(f->c)); pn_bus(f->c, PN_BUS_WIFI, PN_WIFI_IDLE, NULL); fake_settle(f); CHECK(!f->lan_on); phone_lan_down(p);
    CHECK_STR(phone_lan(p), "ok"); pn_sess_void(f->c, "换了钥匙"); CHECK(!f->lan_on); fake_settle(f); phone_lan_down(p); CHECK_STR(phone_login(p), "ok");       /* 钥匙换了，用旧钥匙开的不能留 */
    CHECK_STR(phone_lan(p), "ok"); pn_conn_close(f->c, 2, "测试"); CHECK(!f->lan_on); phone_lan_down(p);
    CHECK_STR(phone_lan(p), "ok"); pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); CHECK(!f->lan_on); phone_lan_down(p);
    PHONE_OK(p, "lan_open", TTL); phone_away(p); CHECK(!f->lan_on);                       /* 还没人连上来，会话就没了 */
    REQUIRE(lk_enc(p)); CHECK_STR(phone_login(p), "ok"); CHECK_STR(phone_lan(p), "ok"); pn_bus(f->c, PN_BUS_POWER_OFF, 0, NULL); fake_settle(f); CHECK(!f->lan_on); CHECK_INT(f->sv.n_no_sleep, 0);
    lk_off(f);
}

PN_TEST(again_and_again)
{
    phone_t *p; fake_t *f = start(&p); g_seq = 0;
    for (int i = 0; i < 100; i++) { CHECK_STR(phone_lan(p), "ok"); if (i % 2) CHECK_INT(voice(f), 0); if (i % 3) phone_lan_down(p); }       /* 有三分之一没断就又开一条：旧的作废 */
    phone_lan_down(p); CHECK_INT(f->sv.n_no_sleep, 0); CHECK(!f->lan_on); CHECK_INT(p->n_bulk, g_seq); CHECK_INT(p->bad, 0);
    lk_off(f);
}

PN_MAIN()
