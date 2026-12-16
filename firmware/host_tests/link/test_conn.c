/*
 * test_conn.c —— 连接、拆帧、排队、流控、连接参数、小数据排队写。
 */
#include "lk.h"

/* ==================== 没加密时收什么 ==================== */

static int g_got[0x20]; static char g_txt[8192]; static size_t g_len;
static void on_chan(pn_core_t *c, void *st, uint8_t conn, const pn_fhdr_t *h, const char *t, size_t n) { g_got[(intptr_t)st]++; g_len = n; memcpy(g_txt, t, PN_MIN(n, sizeof g_txt - 1)); g_txt[PN_MIN(n, sizeof g_txt - 1)] = 0; }
static void listen(fake_t *f) { memset(g_got, 0, sizeof g_got); for (int i = 0; i < 2; i++) pn_conn_on(f->c, (uint8_t)(0x02 + i), on_chan, (void *)(intptr_t)(0x02 + i)); }

static void all_chans(uint8_t line)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, line); uint8_t fr[64]; uint16_t next;
    listen(f);
    size_t n = pn_frame_cut(fr, 64, PN_MAGIC_CTL, PN_F_NEED_ACK, 0, 9, (const uint8_t *)"{\"op\":\"state_get\"}", 18, 0, &next);
    phone_up(p);
    int tx = f->n_tx;
    phone_raw(p, PN_CH_SIGNED_CMD, fr, n); phone_raw(p, PN_CH_BIND_REQ, fr, n); phone_raw(p, PN_CH_CTL_RX, fr, n); phone_raw(p, PN_CH_BULK_RX, fr, n);
    CHECK_INT(g_got[2], 1); CHECK_INT(g_got[3], 0); CHECK_INT(f->n_tx, tx);              /* 只有签名命令收了，别的一声不吭 */
    CHECK_STR(g_txt, "{\"op\":\"state_get\"}");
    REQUIRE(lk_enc(p));
    phone_raw(p, PN_CH_BIND_REQ, fr, n); phone_raw(p, PN_CH_CTL_RX, fr, n);
    CHECK_INT(g_got[3], 1);
    const char *e; CHECK(phone_answer(p, 9, NULL, &e)); CHECK_STR(e, "no_session");       /* 加密了，还没开场 */
    CHECK_INT(pn_conn(f->c, 0)->bad, 0);
    lk_off(f);
}
PN_TEST(ble_before_encryption) { all_chans(PN_LINE_BLE); }
PN_TEST(tcp_before_encryption) { all_chans(PN_LINE_TCP); }

PN_TEST(encrypted_without_compare_is_dropped)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 1, PN_LINE_BLE);
    phone_up(p);
    fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ENC, .u.link = { .conn = 1, .encrypted = 1, .authenticated = 0 } });
    CHECK_INT(f->n_close, 1); CHECK_INT(f->last_close, 1); CHECK(!pn_conn(f->c, 1)->up);
    lk_off(f);
}

/* TCP、USB 上的「读」 */
PN_TEST(reads_on_tcp)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_TCP);
    phone_up(p);
    CHECK_STR(pn_js(phone_info(p), "st", ""), "wait");                                    /* 还没准备好 */
    CHECK_INT(pn_conn_cache(f->c, 0, PN_CH_DEV_INFO, "{\"v\":1,\"st\":\"bound\"}"), 0); CHECK_INT(pn_conn_cache(f->c, 0, PN_CH_BIND_STATE, "{\"st\":\"bound\",\"acct\":\"x\"}"), 0);
    CHECK_STR(pn_js(phone_info(p), "st", ""), "bound");
    CHECK(!phone_state(p));                                                               /* 有账号，没加密不给 */
    REQUIRE(lk_enc(p));
    CHECK_STR(pn_js(phone_state(p), "acct", ""), "x");
    char big[600]; memset(big, 'a', 599); big[599] = 0;
    CHECK_INT(pn_conn_cache(f->c, 0, PN_CH_DEV_INFO, big), PN_E_TOOBIG); CHECK_STR(pn_js(phone_info(p), "st", ""), "bound");
    phone_away(p); phone_up(p);
    CHECK_STR(pn_js(phone_info(p), "st", ""), "wait");                                    /* 断线作废：里面有上一次连接的挑战数 */
    CHECK_INT(pn_conn_cache(f->c, 1, PN_CH_DEV_INFO, "{}"), PN_E_LINK); CHECK_INT(pn_conn_cache(f->c, 9, PN_CH_DEV_INFO, "{}"), PN_E_LINK);
    lk_off(f);
}

/* ==================== 坏东西 ==================== */

PN_TEST(bad_frames)
{
    fake_t *f = lk_on(); phone_t *p = lk_in(f, 0, PN_LINE_BLE); uint8_t fr[300]; uint16_t next;
    char t[400]; memset(t, ' ', sizeof t); memcpy(t, "{\"op\":\"state_get\"}", 18);
    f->sv.n_trace = 0;
    phone_raw(p, PN_CH_CTL_RX, "xx", 2); CHECK_INT(pn_conn(f->c, 0)->bad, 1);
    phone_raw(p, PN_CH_CTL_RX, NULL, 0); CHECK_INT(pn_conn(f->c, 0)->bad, 2);
    size_t n = pn_frame_cut(fr, 200, PN_MAGIC_CTL, 0, 0, 5, (const uint8_t *)t, 400, 0, &next);
    phone_raw(p, PN_CH_CTL_RX, fr, n);                                                    /* 第一片，后面的丢了 */
    n = pn_frame_cut(fr, 200, PN_MAGIC_CTL, 0, 0, 5, (const uint8_t *)t, 400, 384, &next);
    phone_raw(p, PN_CH_CTL_RX, fr, n); CHECK_INT(pn_conn(f->c, 0)->bad, 3);
    n = pn_frame_cut(fr, 200, PN_MAGIC_VOICE, 0, 1, 5, (const uint8_t *)t, 20, 0, &next);
    phone_raw(p, PN_CH_CTL_RX, fr, n); CHECK_INT(pn_conn(f->c, 0)->bad, 4);               /* 声音不该出现在控制通道上 */
    n = pn_frame_cut(fr, 200, PN_MAGIC_CTL, 0, 0, 5, (const uint8_t *)t, 20, 0, &next);
    phone_raw(p, PN_CH_BULK_RX, fr, n); CHECK_INT(pn_conn(f->c, 0)->bad, 5);
    phone_raw(p, 0x77, fr, n); CHECK_INT(pn_conn(f->c, 0)->bad, 6);
    CHECK_INT(fake_trace_n(f, PN_T_LINK_BAD_FRAME), 3);                                   /* 第 1、2、4 次 */
    PHONE_ERR(p, "cal_sync", "{}", "not_supported");                                      /* 别的照常 */
    CHECK_INT(pn_conn(f->c, 0)->bad, 6);
    phone_away(p); phone_up(p); CHECK_INT(pn_conn(f->c, 0)->bad, 0);
    lk_off(f);
}

PN_TEST(json_shape)
{
    static const struct { const char *t; size_t n; bool ok; } T[] = {
        { "{}", 2, true }, { " {\"a\":1} \r\n", 11, true }, { "{}x", 3, false }, { "{} {}", 5, false }, { "", 0, false }, { "{\"a\":\"\0\"}", 9, false }, { "{\"a\":\"\xff\"}", 9, false },
        { "{\"a\":\"[[[[[[[[[[[[[[[[[[[[[\"}", 29, true }, { "{\"a\":\"\\\"[[[[[[[[[[[[[[[[[[[\"}", 29, true }, { "{\"a\"", 4, false },
    };
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) { char *d = malloc(T[i].n ? T[i].n : 1); memcpy(d, T[i].t, T[i].n); cJSON *o = pn_json_in(d, T[i].n); if ((o != NULL) != T[i].ok) PN_FAIL_("第 %zu 个：%s", i, T[i].t); pn_checks++; cJSON_Delete(o); free(d); }
    for (int deep = 15; deep <= 18; deep++) {
        char t[64]; for (int i = 0; i < deep; i++) { t[i] = '['; t[2 * deep - 1 - i] = ']'; }
        cJSON *o = pn_json_in(t, (size_t)deep * 2); CHECK_INT(o != NULL, deep <= PN_JSON_DEPTH); cJSON_Delete(o);
    }
    char *deep = malloc(8000); memset(deep, '[', 8000); CHECK(!pn_json_in(deep, 8000)); free(deep);      /* 8000 层，栈只有 16 KB */
}

/* 乱七八糟的帧在各种时候、各个通道上来：不能崩，内存不能越界，之后照样认得出自己的手机 */
PN_TEST(garbage_never_hurts)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_TCP), *u = phone_new(f, 3, PN_LINE_USB); uint64_t r = 88172645463325252ull; static uint8_t d[4200];
    static const uint8_t CH[] = { 0x01, 0x02, 0x03, 0x04, 0x05, 0x10, 0x11, 0x12, 0x13, 0xF0, 0x00, 0xFF };
    static const uint8_t MG[] = { PN_MAGIC_CTL, PN_MAGIC_VOICE, PN_MAGIC_FILE, 0 };
    for (int round = 0; round < 6; round++) {
        phone_t *w = round % 2 ? u : p;
        p->lose_in = u->lose_in = 0;
        phone_up(w);
        if (round == 2 || round == 4) { CHECK(lk_enc(w)); if (round == 4) CHECK_STR(phone_login(w), "ok"); }
        if (round == 3) phone_usb(u);
        for (int i = 0; i < 4000 && w->up; i++) {
            r ^= r << 13; r ^= r >> 7; r ^= r << 17;
            size_t n = r % 23 == 0 ? 4096 : (r >> 8) % 60;
            for (size_t k = 0; k < n; k++) { if (!(k % 8)) { r ^= r << 13; r ^= r >> 7; r ^= r << 17; } d[k] = (uint8_t)(r >> (8 * (k % 8))); }
            if (n >= 8 && r % 3) { d[0] = MG[(r >> 20) % 4]; d[1] = 1; d[2] &= 0x0F; if (r % 5) { d[6] = (uint8_t)(n - 8); d[7] = 0; } }
            uint8_t ch = CH[(r >> 32) % sizeof CH];
            p->lose_in = u->lose_in = 100;                                                /* 回什么不看，只看它别崩 */
            phone_raw(w, ch, d, n);
        }
        phone_away(w);
    }
    p->lose_in = u->lose_in = 0;
    p->bonded = false;
    CHECK(lk_enc(p)); CHECK_STR(phone_login(p), "ok"); PHONE_ERR(p, "cal_sync", "{}", "not_supported");
    lk_off(f);
}

/* ==================== 发：切片、排队、流控 ==================== */

static int g_sent[128], g_err[128], g_order[128], g_nsent;
static void on_sent(pn_core_t *c, void *arg, int err) { int i = (int)(intptr_t)arg; g_sent[i]++; g_err[i] = err; g_order[g_nsent++ % 128] = i; }
static void sent_clear(void) { memset(g_sent, 0, sizeof g_sent); memset(g_err, 0, sizeof g_err); g_nsent = 0; }
static char g_big[8300];
static const char *body(int i, size_t n) { memset(g_big, ' ', sizeof g_big); g_big[n] = 0; char t[40]; int k = snprintf(t, sizeof t, "{\"type\":\"t%d\"}", i); memcpy(g_big, t, (size_t)k); return g_big; }
static int out(fake_t *f, uint8_t conn, int i, size_t n) { return pn_conn_send(f->c, conn, PN_CH_CTL_TX, 0, 0, body(i, n), n, on_sent, (void *)(intptr_t)i); }

PN_TEST(messages_are_cut_to_the_line)
{
    static const uint16_t MTU[] = { 20, 23, 182, 244, 509 };
    for (size_t m = 0; m < PN_ARRAY_LEN(MTU); m++) {
        fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); p->max = MTU[m];
        REQUIRE(lk_enc(p));
        static const size_t N[] = { 13, 240, 241, 4096, PN_LIM_CTL_MAX };
        for (size_t i = 0; i < PN_ARRAY_LEN(N); i++) {
            sent_clear(); CHECK_INT(out(f, 0, (int)i, N[i]), 0); CHECK_INT(g_sent[i], 1); CHECK_INT(g_err[i], 0);
            char t[8]; PN_FMT(t, "t%zu", i); CHECK_INT(phone_push_n(p, t), 1);             /* 假手机会查每一帧不超长、拼起来是合法的 JSON */
        }
        CHECK_INT(out(f, 0, 0, PN_LIM_CTL_MAX + 1), PN_E_TOOBIG); CHECK_INT(pn_conn_send(f->c, 0, PN_CH_CTL_TX, 0, 0, "", 0, NULL, NULL), PN_E_TOOBIG);
        lk_off(f);
    }
}

PN_TEST(mtu_grows_later)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); p->max = 0;             /* 还没协商：C6 报 0 */
    fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_UP, .u.link = { .conn = 0, .line = PN_LINE_BLE } });
    CHECK_INT(pn_conn(f->c, 0)->max, PN_FRAME_BLE_MIN);
    fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_MTU, .u.link = { .conn = 0, .mtu = 244 } }); CHECK_INT(pn_conn(f->c, 0)->max, 244);
    fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_MTU, .u.link = { .conn = 0, .mtu = 3 } }); CHECK_INT(pn_conn(f->c, 0)->max, PN_FRAME_BLE_MIN);
    fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_MTU, .u.link = { .conn = 0, .mtu = 65535 } }); CHECK_INT(pn_conn(f->c, 0)->max, PN_FRAME_OUTER);
    fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_MTU, .u.link = { .conn = 1, .mtu = 100 } }); CHECK(!pn_conn(f->c, 1)->up);       /* 没连着的 */
    /* 一条发到一半 MTU 变了：前后片大小不同，照样拼得起来 */
    p->up = true; p->enc = true; p->max = 4096; f->room = 1;
    sent_clear(); CHECK_INT(out(f, 0, 1, 8000), 0); CHECK_INT(g_sent[1], 0);
    fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_MTU, .u.link = { .conn = 0, .mtu = 60 } });
    f->room = 100000; fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ROOM, .u.link = { .conn = 0 } });
    CHECK_INT(g_sent[1], 1); CHECK_INT(phone_push_n(p, "t1"), 1);
    p->up = false;
    lk_off(f);
}

static int g_room[2], g_roomseq[8], g_nroom; static bool g_again; static uint16_t g_vseq;
/* 一包声音，序号一直往上走：序号重复的包手机会当坏的 */
static int voice(pn_core_t *c) { uint8_t fr[40]; uint16_t nx; size_t n = pn_frame_cut(fr, 40, PN_MAGIC_VOICE, 0, 1, g_vseq, (const uint8_t *)"abc", 3, 0, &nx); int r = pn_bulk_send(c, fr, n); g_vseq += !r; return r; }
static void room0(pn_core_t *c, void *arg) { int i = (int)(intptr_t)arg; g_room[i]++; if (g_nroom < 8) g_roomseq[g_nroom++] = i; if (g_again && !i) voice(c); }

PN_TEST(control_goes_before_bulk)
{
    fake_t *f = lk_on(); phone_t *p = lk_in(f, 0, PN_LINE_BLE); uint8_t fr[245] = { 0 }; memset(g_room, 0, sizeof g_room); g_nroom = 0; g_again = false; g_vseq = 0;
    pn_bulk_on(f->c, PN_MAGIC_FILE, NULL, room0, (void *)1); pn_bulk_on(f->c, PN_MAGIC_VOICE, NULL, room0, (void *)0);
    CHECK_INT(pn_bulk_max(f->c), 244);
    CHECK_INT(voice(f->c), 0); CHECK_INT(p->n_bulk, 1); CHECK_INT(p->bulk[0].n, 3);
    f->room = 1;
    sent_clear(); CHECK_INT(out(f, 0, 1, 1000), 0);                                       /* 5 帧，只放得下 1 帧 */
    CHECK_INT(voice(f->c), PN_E_AGAIN);                                     /* 排着控制消息，大数据让一让 */
    CHECK_INT(g_room[0] + g_room[1], 0);
    f->room = 2; fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ROOM, .u.link = { .conn = 0 } });
    CHECK_INT(g_sent[1], 0); CHECK_INT(g_room[0] + g_room[1], 0);                         /* 控制的还没发完，不叫 */
    f->room = 100; fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ROOM, .u.link = { .conn = 0 } });
    CHECK_INT(g_sent[1], 1); CHECK_INT(phone_push_n(p, "t1"), 1);
    CHECK_INT(g_room[0], 1); CHECK_INT(g_room[1], 1); CHECK_INT(g_roomseq[0], 0); CHECK_INT(g_roomseq[1], 1);      /* 语音先来 */
    fake_run(f, 1000); CHECK_INT(g_room[0], 1);                                           /* 没人等就不再叫 */
    /* 线路自己没满、只是被控制消息挡了一下：不会有 ROOM，也得叫 */
    f->room = 0; CHECK_INT(out(f, 0, 2, 13), 0); CHECK_INT(voice(f->c), PN_E_AGAIN);
    f->room = 100; CHECK_INT(out(f, 0, 3, 13), 0); fake_settle(f);
    CHECK_INT(g_sent[2], 1); CHECK_INT(g_sent[3], 1); CHECK_INT(g_room[0], 2);
    /* 回调里又没放下：下一次 ROOM 还会叫 */
    g_again = true; f->room = 0; CHECK_INT(voice(f->c), PN_E_AGAIN); fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ROOM, .u.link = { .conn = 0 } });
    CHECK_INT(g_room[0], 3); int got = p->n_bulk; f->room = 5; fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ROOM, .u.link = { .conn = 0 } }); CHECK_INT(g_room[0], 4); CHECK_INT(p->n_bulk, got + 1);
    CHECK_INT(pn_bulk_send(f->c, fr, 245), PN_E_TOOBIG);
    /* 等的时候断了：告诉它一声，它好换条路或者收手 */
    f->room = 0; g_again = false; CHECK_INT(voice(f->c), PN_E_AGAIN); f->room = 100; int was = g_room[1];
    phone_away(p); CHECK_INT(g_room[1], was + 1); CHECK_INT(voice(f->c), PN_E_LINK); CHECK_INT(pn_bulk_max(f->c), PN_FRAME_BLE_MIN);
    lk_off(f);
}

PN_TEST(queue_has_a_limit)
{
    fake_t *f = lk_on(); phone_t *p = lk_in(f, 0, PN_LINE_BLE); int ok = 0;
    f->room = 0; sent_clear();
    for (int i = 0; i < 60; i++) { int r = out(f, 0, i, 200); CHECK_INT(r, i < PN_TX_MSGS ? 0 : PN_E_AGAIN); ok += !r; }
    CHECK_INT(g_nsent, 0);
    f->room = 1000000; fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ROOM, .u.link = { .conn = 0 } });
    CHECK_INT(g_nsent, ok);
    for (int i = 0; i < ok; i++) { char t[8]; PN_FMT(t, "t%d", i); CHECK_INT(g_order[i], i); CHECK_STR(pn_js(p->push[p->n_push - ok + i].j, "type", ""), t); }       /* 先来先走，一条不少 */
    f->room = 0; sent_clear();
    for (int i = 0; i < 9; i++) CHECK_INT(out(f, 0, i, 8000), i < 8 ? 0 : PN_E_AGAIN);     /* 总字节也有上限：一共 64 KB */
    phone_away(p);
    for (int i = 0; i < 8; i++) { CHECK_INT(g_sent[i], 1); CHECK_INT(g_err[i], PN_E_LINK); }       /* 没发完就断了：每条说一次，只说一次 */
    CHECK_INT(g_sent[8], 0); CHECK_INT(out(f, 0, 1, 20), PN_E_LINK); CHECK_INT(out(f, 7, 1, 20), PN_E_LINK);
    f->room = 1000000; phone_push_clear(p);
    CHECK(lk_enc(p)); CHECK_STR(phone_login(p), "ok"); CHECK_INT(phone_push_n(p, "t0"), 0);       /* 上次剩下的不会冒出来 */
    lk_off(f);
}

static int g_again_n; static void send_more(pn_core_t *c, void *arg, int err) { if (g_again_n-- > 0) pn_conn_send(c, 0, PN_CH_CTL_TX, 0, 0, "{\"type\":\"more\"}", 15, send_more, NULL); }
PN_TEST(sent_callback_may_send)
{
    fake_t *f = lk_on(); phone_t *p = lk_in(f, 0, PN_LINE_BLE);
    g_again_n = 20; send_more(f->c, NULL, 0); CHECK_INT(phone_push_n(p, "more"), 20);
    g_again_n = 3; f->room = 0; send_more(f->c, NULL, 0); phone_away(p); CHECK_INT(phone_push_n(p, "more"), 20);      /* 断线的回调里再发：发不出去，也不会转圈 */
    lk_off(f);
}

/* ==================== 连接参数 ==================== */

PN_TEST(profiles)
{
    fake_t *f = lk_on(); phone_t *p = lk_in(f, 0, PN_LINE_BLE);
    CHECK_INT(f->profile[0], PN_PROFILE_NORMAL);
    fake_run(f, 9000); CHECK_INT(f->profile[0], PN_PROFILE_NORMAL); fake_run(f, 2000); CHECK_INT(f->profile[0], PN_PROFILE_IDLE);
    lk_push(f, "poke", 0, NULL, NULL); CHECK_INT(f->profile[0], PN_PROFILE_NORMAL);
    pn_link_fast(f->c, "文件", true); pn_link_fast(f->c, "语音", true); pn_link_fast(f->c, "语音", true); CHECK_INT(f->profile[0], PN_PROFILE_BULK);
    fake_run(f, 60000); CHECK_INT(f->profile[0], PN_PROFILE_BULK);                         /* 有人要快档就一直快 */
    pn_link_fast(f->c, "语音", false); CHECK_INT(f->profile[0], PN_PROFILE_BULK);          /* 同一个名字只算一次，另一个还在要 */
    pn_link_fast(f->c, "没登记过", false); CHECK_INT(f->profile[0], PN_PROFILE_BULK);
    pn_link_fast(f->c, "文件", false); CHECK_INT(f->profile[0], PN_PROFILE_IDLE);
    /* 没通过校验的连接不给快档 */
    phone_t *q = lk_phone(f, 1, PN_LINE_BLE); phone_up(q); pn_link_fast(f->c, "文件", true); CHECK_INT(f->profile[1], PN_PROFILE_NORMAL); CHECK_INT(f->profile[0], PN_PROFILE_BULK);
    pn_link_fast(f->c, "文件", false);
    for (int i = 0; i < 100; i++) { pn_link_fast(f->c, "文件", true); pn_link_fast(f->c, "文件", false); }
    fake_run(f, 20000); CHECK_INT(f->profile[0], PN_PROFILE_IDLE); CHECK_INT(f->profile[1], PN_PROFILE_IDLE);
    phone_away(p); phone_up(p); CHECK_INT(f->profile[0], PN_PROFILE_NORMAL);
    lk_off(f);
}

/* ==================== 断开 ==================== */

static int g_close_r[8], g_close_n; static int slow_close(void *ctx, uint8_t conn) { (void)ctx; (void)conn; int r = g_close_r[PN_MIN(g_close_n, 7)]; g_close_n++; return r; }
static pn_radio_port_t g_radio;
static fake_t *lk_on_radio(void) { g_nbus = 0; fake_t *f = fake_new(NULL); g_radio = *f->port.radio; f->port.radio = &g_radio; return f; }

PN_TEST(close_when_the_radio_is_busy)
{
    fake_t *f = lk_on_radio(); g_radio.close = slow_close; fake_boot(f, PN_BOOT_POWER_ON); phone_t *p = lk_in(f, 0, PN_LINE_BLE);
    memset(g_close_r, 0, sizeof g_close_r); g_close_r[0] = g_close_r[1] = PN_E_AGAIN; g_close_n = 0;
    pn_conn_close(f->c, 0, "测试"); pn_conn_close(f->c, 0, "测试"); CHECK_INT(g_close_n, 1);
    CHECK(pn_conn(f->c, 0)->up);                                                          /* 平台还没说断 */
    CHECK_INT(out(f, 0, 1, 20), PN_E_LINK); int tx = f->n_tx; uint16_t s = phone_ask(p, "state_get", NULL); CHECK_INT(phone_answers(p, s), 0); CHECK_INT(f->n_tx, tx);       /* 已经叫它断了：来的不理，也不再发 */
    fake_run(f, 1000); CHECK_INT(g_close_n, 3);
    phone_away(p); CHECK(!pn_conn(f->c, 0)->up);
    /* 平台说没有这条连接：自己当它断了，不然位子一直占着 */
    REQUIRE(lk_enc(p)); g_close_n = 0; g_close_r[0] = PN_E_LINK; pn_conn_close(f->c, 0, "测试"); fake_settle(f); CHECK(!pn_conn(f->c, 0)->up);
    pn_conn_close(f->c, 0, "没连着"); pn_conn_close(f->c, 200, "没有这个编号"); CHECK_INT(g_close_n, 1);
    lk_off(f);
}

static int g_cmp_n; static int slow_cmp(void *ctx, uint8_t conn, bool ok) { fake_t *f = ctx; if (g_cmp_n++ < 2) return PN_E_AGAIN; f->numcmp_conn = conn; f->numcmp_ok = ok; f->n_numcmp++; return PN_OK; }
PN_TEST(compare_result_is_not_lost)
{
    fake_t *f = lk_on_radio(); g_radio.numcmp = slow_cmp; g_cmp_n = 0; fake_boot(f, PN_BOOT_POWER_ON); phone_t *p = lk_phone(f, 1, PN_LINE_BLE);
    phone_up(p); pn_conn_numcmp(f->c, 1, true); CHECK_INT(f->n_numcmp, 0); fake_run(f, 1000); CHECK_INT(f->n_numcmp, 1); CHECK(f->numcmp_ok); CHECK_INT(f->numcmp_conn, 1);
    g_cmp_n = 0; pn_conn_numcmp(f->c, 1, false); phone_away(p); fake_run(f, 1000); CHECK_INT(f->n_numcmp, 1);      /* 断了就算了 */
    pn_conn_numcmp(f->c, 0, true); pn_conn_numcmp(f->c, 99, true); fake_run(f, 1000); CHECK_INT(f->n_numcmp, 1);
    lk_off(f);
}

/* 平台报重了、报漏了 */
PN_TEST(link_events_out_of_step)
{
    fake_t *f = lk_on(); phone_t *p = lk_in(f, 0, PN_LINE_BLE); uint32_t g = pn_conn(f->c, 0)->gen;
    fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_DOWN, .u.link = { .conn = 0 } }); fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_DOWN, .u.link = { .conn = 0 } });
    CHECK_INT(bus_n(PN_BUS_SESSION, 0), 1); CHECK(!pn_linked(f->c));
    CHECK(lk_enc(p)); CHECK_STR(phone_login(p), "ok"); CHECK_INT(pn_conn(f->c, 0)->gen, g + 1);
    p->up = false;                                                                        /* 断开那条漏报了，直接又来一条「连上」 */
    fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_UP, .u.link = { .conn = 0, .line = PN_LINE_BLE, .mtu = 244 } });
    CHECK(!pn_linked(f->c)); CHECK(!pn_conn(f->c, 0)->enc); CHECK_INT(bus_n(PN_BUS_SESSION, 0), 2);
    fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_UP, .u.link = { .conn = 77, .line = PN_LINE_BLE } }); fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ENC, .u.link = { .conn = 77, .encrypted = 1, .authenticated = 1 } });
    fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_DOWN, .u.link = { .conn = 77 } }); fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ROOM, .u.link = { .conn = 77 } });
    CHECK(!pn_conn(f->c, 77)->up); CHECK(pn_conn(f->c, 77) != NULL);
    lk_off(f);
}

PN_TEST(usb_needs_no_hello_from_the_platform)
{
    fake_t *f = lk_on(); phone_t *u = phone_new(f, 3, PN_LINE_USB);
    u->up = true;                                                                         /* 平台没报「连上」，字节先到了 */
    phone_raw(u, PN_CH_DEV_INFO, NULL, 0); CHECK(pn_conn(f->c, 3)->up); CHECK_INT(pn_conn(f->c, 3)->line, PN_LINE_USB); CHECK_INT(pn_conn(f->c, 3)->max, PN_FRAME_OUTER);
    CHECK_INT(f->n_tx, 1); CHECK_HAS((const char *)f->tx[0].d, "wait");
    fake_ev(f, (pn_ev_t){ .type = PN_EV_USB, .u.n = 1 }); CHECK(pn_conn(f->c, 3)->up);
    fake_ev(f, (pn_ev_t){ .type = PN_EV_USB, .u.n = 0 }); CHECK(!pn_conn(f->c, 3)->up);     /* 线拔了 */
    lk_off(f);
}

PN_TEST(hundred_times)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE);
    for (int i = 0; i < 100; i++) { REQUIRE(lk_enc(p)); if (i % 3) CHECK_STR(phone_login(p), "ok"); if (i % 5 == 0) { f->room = 1; out(f, 0, 1, 4000); f->room = 1000000; } phone_away(p); }
    CHECK(!pn_linked(f->c)); CHECK_INT(bus_n(PN_BUS_SESSION, 1), bus_n(PN_BUS_SESSION, 0)); CHECK_INT(f->sv.n_settling, 0); CHECK_INT(pn_next_due(f->c) == INT64_MAX, 1);      /* 没有一个定时器留着 */
    lk_off(f);
}

/* ==================== 小数据排队写 ==================== */

static int g_kv[8], g_kvn; static void kv_done(pn_core_t *c, void *arg, int err) { if (g_kvn < 8) g_kv[g_kvn++] = (int)(intptr_t)arg * 100 + (err ? -err : 0); }
PN_TEST(kv_queue)
{
    fake_t *f = lk_on(); uint8_t b[4] = { 1, 2, 3, 4 }, o[4]; size_t n = 4; g_kvn = 0;
    f->lane[PN_LANE_DATA].again = 3;                                                      /* 线程忙了三次 */
    CHECK_INT(pn_kv_put(f->c, "k1", b, 4, kv_done, (void *)1), 0); b[0] = 9; CHECK_INT(pn_kv_put(f->c, "k1", b, 4, kv_done, (void *)2), 0); CHECK_INT(pn_kv_put(f->c, "k2", NULL, 0, kv_done, (void *)3), 0);
    CHECK_INT(f->sv.n_settling, 1);                                                       /* 没写完，关机、清空得等 */
    fake_run(f, 2000);
    CHECK_INT(g_kvn, 3); CHECK_INT(g_kv[0], 100); CHECK_INT(g_kv[1], 200); CHECK_INT(g_kv[2], 300);      /* 按先后；删一个本来没有的也算成功 */
    CHECK_INT(f->port.kv->get(f, "k1", o, &n), 0); CHECK_INT(o[0], 9); CHECK_INT(f->sv.n_settling, 0);
    f->kv_fail = 1; g_kvn = 0; pn_kv_put(f->c, "k1", b, 4, kv_done, (void *)1); pn_kv_put(f->c, "k2", b, 4, kv_done, (void *)2); fake_settle(f);
    CHECK_INT(g_kv[0], 100 + (PN_E_IO < 0 ? -PN_E_IO : PN_E_IO)); CHECK_INT(g_kv[1], 200); CHECK_INT(f->sv.n_settling, 0);      /* 一条没写成，不耽误后面的 */
    f->lane[PN_LANE_DATA].hold = true; g_kvn = 0; b[0] = 7; pn_kv_put(f->c, "k1", b, 4, kv_done, (void *)1); fake_run(f, 60000); CHECK_INT(g_kvn, 0); CHECK_INT(f->sv.n_settling, 1);
    f->lane[PN_LANE_DATA].hold = false; fake_settle(f); CHECK_INT(g_kvn, 1); n = 4; f->port.kv->get(f, "k1", o, &n); CHECK_INT(o[0], 7);
    lk_off(f);
}

PN_MAIN()
