/*
 * test_phone.c —— 假手机自己靠不靠得住：三种线路从头到尾、丢包重来、语音、两个方向传文件、局域网。
 * 别的目录拿它当手机用，它错了大家都错。背夹这头的文件服务是这里自己写的一份小的，真的在 xfer/。
 */
#include "fake_phone.h"
#include "spy.h"
#include "link/pn_link_i.h"

static fake_t *on(void) { spy_clear(); fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); return f; }
static void off(fake_t *f) { phone_free(f); fake_free(f); }

/* ==================== 三种线路 ==================== */

static void first_time(uint8_t line)
{
    fake_t *f = on(); phone_t *p = phone_new(f, 0, line);
    REQUIRE(phone_ready(p));
    CHECK(pn_bound(f->c)); CHECK(pn_linked(f->c)); CHECK(p->in);
    CHECK_STR(pn_js(phone_info(p), "st", ""), "bound"); CHECK_STR(pn_js(phone_state(p), "st", ""), "bound");
    CHECK_STR(pn_ident(f->c)->acct, "138****6688"); CHECK_STR(pn_ident(f->c)->phone, "iPhone 15 Pro");
    const char *e; cJSON *r = phone_call(p, "fac_info", NULL, &e);
    CHECK_STR(e, "denied"); cJSON_Delete(r);                         /* 手机会话碰不到产线操作 */
    phone_away(p); phone_run(f, 60000);
    CHECK(!pn_linked(f->c)); CHECK(pn_bound(f->c));
    int n = f->n_numcmp;
    REQUIRE(phone_ready(p));
    CHECK_INT(f->n_numcmp, n);                                       /* 拿旧配对回来，不用再比数字 */
    fake_power_cut(f, FAKE_CUT_TORN); phone_info(p); CHECK(!p->up); CHECK(!p->in); REQUIRE(phone_ready(p)); CHECK_INT(f->n_numcmp, n); CHECK(pn_linked(f->c));       /* 背夹断过电，也一样 */
    off(f);
}

PN_TEST(ble_first_time_and_back) { first_time(PN_LINE_BLE); }
PN_TEST(tcp_first_time_and_back) { first_time(PN_LINE_TCP); }

/* ==================== 请求和推送的旋钮 ==================== */

static int g_ran, g_cb, g_cb_err;
static int locate(pn_core_t *c, void *st, pn_rpc_t *r) { pn_q_locate_t q; PN_DEC(r, locate, &q); g_ran++; return PN_OK; }
static void got(pn_core_t *c, void *arg, int err) { g_cb++; g_cb_err = err; }
static void push(fake_t *f) { pn_p_reset_notify_t n = { .ended = { .why = 1 } }; pn_push(f->c, pn_p_reset_notify_enc(&n), PN_P_RESET_NOTIFY_FLAGS, got, NULL); fake_settle(f); }

PN_TEST(asks_again_like_the_app)
{
    fake_t *f = on(); phone_t *p = phone_new(f, 0, PN_LINE_BLE); REQUIRE(phone_ready(p)); pn_rpc_on(f->c, PN_OP_LOCATE, locate, NULL); g_ran = 0; int64_t t = f->now;
    PHONE_OK(p, "locate", "{\"on\":true}"); CHECK_INT(g_ran, 1); CHECK_INT(f->now, t);                                              /* 一来一回不花时间 */
    PHONE_ERR(p, "locate", "{}", "bad_field:on"); PHONE_ERR(p, "没有这个", NULL, "bad_op"); CHECK_INT(g_ran, 1);
    p->lose_in = 1; PHONE_OK(p, "locate", "{\"on\":true}"); CHECK_INT(g_ran, 2); CHECK_INT(p->n_lost, 1); CHECK_INT(f->now, t += 3000);       /* 应答丢了：3 秒后同一个号再问，背夹不重做 */
    p->lose_out = 2; PHONE_OK(p, "locate", "{\"on\":true}"); CHECK_INT(g_ran, 3); CHECK_INT(f->now, t += 6000);
    p->lose_out = 3; PHONE_ERR(p, "locate", "{\"on\":true}", "no_reply"); CHECK_INT(g_ran, 3); CHECK_INT(f->now, t += 9000);
    uint16_t s = phone_ask(p, "locate", "{\"on\":false}"); const char *e; cJSON *d; CHECK(phone_answer(p, s, &d, &e)); CHECK_STR(e, "ok"); cJSON_Delete(d); phone_resend(p, s); CHECK_INT(phone_answers(p, s), 2); CHECK_INT(g_ran, 4);
    phone_away(p); PHONE_ERR(p, "locate", "{\"on\":true}", "no_reply"); CHECK_INT(phone_ask(p, "locate", NULL), 0); off(f);       /* 没连着：马上就知道 */
}

PN_TEST(answers_pushes_as_told)
{
    fake_t *f = on(); phone_t *p = phone_new(f, 0, PN_LINE_BLE); REQUIRE(phone_ready(p)); phone_push_clear(p); g_cb = 0; push(f); CHECK_INT(g_cb, 1); CHECK_INT(g_cb_err, 0); CHECK_INT(phone_push_n(p, "reset_notify"), 1); CHECK(phone_push_at(p, "reset_notify", -1)->acked); CHECK(phone_push(p, "没有", 0) == NULL); CHECK(phone_push(p, "reset_notify", 1) == NULL);
    p->ack_ms = 800; push(f); phone_run(f, 700); CHECK_INT(g_cb, 1); phone_run(f, 150); CHECK_INT(g_cb, 2); CHECK_INT(g_cb_err, 0); p->ack_ms = 0;
    p->ack = false; push(f); phone_run(f, 3100); CHECK_INT(phone_push_at(p, "reset_notify", 2)->again, 1); phone_ack(p, "reset_notify", 2, true); CHECK_INT(g_cb, 3); CHECK_INT(g_cb_err, 0);       /* 又来了一次，还是同一条 */
    push(f); phone_ack(p, "reset_notify", 3, false); CHECK_INT(g_cb, 4); CHECK_INT(g_cb_err, PN_E_STATE); push(f); phone_run(f, 9500); CHECK_INT(g_cb, 5); CHECK_INT(g_cb_err, PN_E_TIMEOUT); CHECK_INT(phone_push_at(p, "reset_notify", 4)->again, 2);
    p->ack = true; p->lose_in = 1; push(f); CHECK_INT(phone_push_n(p, "reset_notify"), 5); phone_run(f, 3100); CHECK_INT(phone_push_n(p, "reset_notify"), 6); CHECK_INT(g_cb, 6); CHECK_INT(g_cb_err, 0); off(f);
}

/* ==================== 语音 ==================== */

static struct { int n; uint16_t seq, len; uint8_t id, d[2000]; } g_v;
static void voice_rx(pn_core_t *c, void *arg, const pn_fhdr_t *h, const uint8_t *b, uint16_t n) { g_v.n++; g_v.seq = h->seq; g_v.id = h->id; g_v.len = n; if (n <= sizeof g_v.d) memcpy(g_v.d, b, n); }

PN_TEST(voice_both_ways)
{
    fake_t *f = on(); phone_t *p = phone_new(f, 0, PN_LINE_BLE); REQUIRE(phone_ready(p)); pn_bulk_on(f->c, PN_MAGIC_VOICE, voice_rx, NULL, NULL); memset(&g_v, 0, sizeof g_v); uint8_t d[1500], fr[300]; for (int i = 0; i < 1500; i++) d[i] = (uint8_t)(i * 7);
    phone_voice(p, 3, 40, d, 90); CHECK_INT(g_v.n, 1); CHECK_INT(g_v.id, 3); CHECK_INT(g_v.seq, 40); CHECK_MEM(g_v.d, d, 90); phone_voice(p, 3, 41, d, 1500); CHECK_INT(g_v.n, 2); CHECK_INT(g_v.len, 1500); CHECK_MEM(g_v.d, d, 1500);       /* 一包装不进一帧：切开发，那头拼回来 */
    uint16_t next; size_t k = pn_frame_cut(fr, pn_bulk_max(f->c), PN_MAGIC_VOICE, 0, 9, 77, d, 120, 0, &next); CHECK_INT(pn_bulk_send(f->c, fr, k), 0); fake_settle(f); REQUIRE(p->n_bulk == 1); CHECK_INT(p->bulk[0].magic, PN_MAGIC_VOICE); CHECK_INT(p->bulk[0].id, 9); CHECK_INT(p->bulk[0].at, 77); CHECK_INT(p->bulk[0].conn, 0); CHECK_MEM(p->bulk[0].d, d, 120); phone_bulk_clear(p); CHECK_INT(p->n_bulk, 0); off(f);
}

/* ==================== 文件 ==================== */

#define BIG 150000
typedef enum { FINE, STOP_HALFWAY, SKIP_ONE, WRONG_CRC, REFUSE_HALFWAY, SILENT } trouble_t;
static struct { uint8_t d[BIG], in[BIG]; uint32_t off, acked, from, crc, sum, got; uint8_t id; bool on; int aborts; uint32_t most; trouble_t t; } g_s;

static void pump(pn_core_t *c, void *arg)
{
    uint8_t fr[PN_FRAME_LAN]; size_t max = pn_bulk_max(c);
    while (g_s.on && g_s.off < BIG && g_s.off - g_s.acked < PN_LIM_XFER_WINDOW) {
        uint16_t n = (uint16_t)PN_MIN(PN_MIN(max - PN_FRAME_HDR, BIG - g_s.off), PN_LIM_XFER_WINDOW - (g_s.off - g_s.acked));
        if (g_s.t == STOP_HALFWAY && g_s.off > 60000) return;
        if (g_s.t == SKIP_ONE && g_s.off > 60000) { g_s.off += n; g_s.t = FINE; continue; }
        pn_fhdr_t h = { PN_MAGIC_FILE, 1, g_s.off + n == BIG ? PN_F_LAST : 0, g_s.id, (uint16_t)g_s.off, (uint16_t)(g_s.off >> 16) };
        pn_fhdr_put(fr, &h); memcpy(fr + PN_FRAME_HDR, g_s.d + g_s.off, n);
        if (pn_bulk_send(c, fr, PN_FRAME_HDR + n)) return;
        g_s.crc = pn_crc32(g_s.crc, g_s.d + g_s.off, n); g_s.off += n;
    }
}
static int file_open(pn_core_t *c, void *st, pn_rpc_t *r)
{
    pn_q_file_open_t q; PN_DEC(r, file_open, &q);
    if (strcmp(q.file, "seg_0001")) return PN_E_NOTFOUND;
    g_s.off = g_s.acked = g_s.from = q.off; g_s.crc = 0; g_s.on = true; g_s.id++;
    pn_r_file_open_t o = { .has = PN_R_FILE_OPEN_HAS_CRC32, .xfer = g_s.id, .size = BIG, .crc32 = pn_crc32(0, g_s.d, BIG) ^ (g_s.t == WRONG_CRC) };
    r->rsp = pn_r_file_open_enc(&o); pump(c, NULL);                                                                                 /* 头几帧和应答挤在一起出去 */
    return PN_OK;
}
static int xfer_ack(pn_core_t *c, void *st, pn_rpc_t *r)
{
    pn_q_xfer_ack_t q; PN_DEC(r, xfer_ack, &q); CHECK_INT(q.xfer, g_s.id); CHECK(q.off > g_s.acked && q.off <= g_s.off); CHECK_INT(q.crc32, pn_crc32(0, g_s.d + g_s.from, q.off - g_s.from));
    g_s.most = PN_MAX(g_s.most, g_s.off - g_s.acked); g_s.acked = q.off; pump(c, NULL); return PN_OK;
}
static int xfer_abort(pn_core_t *c, void *st, pn_rpc_t *r) { pn_q_xfer_abort_t q; PN_DEC(r, xfer_abort, &q); CHECK_INT(q.xfer, g_s.id); g_s.on = false; g_s.aborts++; return PN_OK; }
static void file_rx(pn_core_t *c, void *arg, const pn_fhdr_t *h, const uint8_t *b, uint16_t n)
{
    uint32_t at = h->seq | (uint32_t)h->total << 16; CHECK_INT(h->id, 200); CHECK_INT(at, g_s.got); if (at != g_s.got || at + n > BIG) return;
    memcpy(g_s.in + at, b, n); g_s.got += n; g_s.sum = pn_crc32(g_s.sum, b, n);
    if (g_s.t == REFUSE_HALFWAY && g_s.got > 60000) { pn_p_xfer_end_t e = { .has = PN_P_XFER_END_HAS_ERR, .xfer = 200, .err = "no_space" }; pn_push(c, pn_p_xfer_end_enc(&e), PN_P_XFER_END_FLAGS, NULL, NULL); g_s.t = SILENT; }
    if (g_s.t == SILENT || (!(h->flags & PN_F_LAST) && g_s.got - g_s.acked < PN_LIM_XFER_WINDOW / 2)) return;
    g_s.acked = g_s.got; pn_p_xfer_ack_t a = { .has = PN_P_XFER_ACK_HAS_CRC32, .xfer = 200, .off = g_s.got, .crc32 = g_s.sum }; pn_push(c, pn_p_xfer_ack_enc(&a), PN_P_XFER_ACK_FLAGS, NULL, NULL);
}
static phone_t *serve(fake_t *f, uint8_t line)
{
    memset(&g_s, 0, sizeof g_s); uint32_t r = 1; for (int i = 0; i < BIG; i++) { r = r * 1664525u + 1013904223u; g_s.d[i] = (uint8_t)(r >> 24); }
    phone_t *p = phone_new(f, 0, line); if (!phone_ready(p)) return NULL;
    pn_rpc_on(f->c, PN_OP_FILE_OPEN, file_open, NULL); pn_rpc_on(f->c, PN_OP_XFER_ACK, xfer_ack, NULL); pn_rpc_on(f->c, PN_OP_XFER_ABORT, xfer_abort, NULL); pn_bulk_on(f->c, PN_MAGIC_FILE, file_rx, pump, NULL); phone_push_clear(p);
    return p;
}
static void lan(fake_t *f, phone_t *p) { f->sv.net.st = PNE_WIFI_ST_UP; PN_COPY(f->sv.net.ip, "192.168.1.8"); fake_cap(f, PN_CAP_LAN, true); CHECK_STR(phone_lan(p), "ok"); p->via_lan = true; }
#define SEG "{\"src\":\"rec\",\"id\":\"20261126_1405\",\"file\":\"seg_0001\"}"

PN_TEST(fetches_a_file)
{
    for (int how = 0; how < 3; how++) {                                                     /* 蓝牙、模拟器的 TCP、局域网 */
        fake_t *f = on(); phone_t *p = serve(f, how == 1 ? PN_LINE_TCP : PN_LINE_BLE); REQUIRE(p); if (how == 2) lan(f, p);
        size_t n; const char *e; uint8_t *d = phone_fetch(p, SEG, &n, &e); CHECK_STR(e, "ok"); CHECK_INT(n, BIG); REQUIRE(d); CHECK_MEM(d, g_s.d, BIG); free(d); CHECK_INT(g_s.acked, BIG); CHECK_INT(g_s.most, PN_LIM_XFER_WINDOW); CHECK_INT(p->n_bulk, 0); CHECK_INT(g_s.aborts, 0);       /* 窗口用满了，也没超 */
        d = phone_fetch(p, "{\"src\":\"rec\",\"id\":\"x\",\"file\":\"seg_0001\",\"off\":100001}", &n, &e); CHECK_STR(e, "ok"); REQUIRE(d); CHECK_INT(n, BIG); CHECK_MEM(d + 100001, g_s.d + 100001, BIG - 100001); CHECK_INT(d[100000], 0); free(d);       /* 续传 */
        CHECK(!phone_fetch(p, "{\"src\":\"rec\",\"id\":\"x\",\"file\":\"seg_0002\"}", &n, &e)); CHECK_STR(e, "not_found"); off(f);
    }
}

PN_TEST(says_why_a_fetch_failed)
{
    static const struct { trouble_t t; const char *e; } T[] = { { STOP_HALFWAY, "stalled" }, { SKIP_ONE, "gap" }, { WRONG_CRC, "bad_hash" } };
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) {
        fake_t *f = on(); phone_t *p = serve(f, PN_LINE_BLE); REQUIRE(p); size_t n; const char *e; g_s.t = T[i].t; CHECK(!phone_fetch(p, SEG, &n, &e)); CHECK_STR(e, T[i].e); CHECK_INT(n, 0); CHECK_INT(g_s.aborts, 1); CHECK(!g_s.on);
        g_s.t = FINE; phone_bulk_clear(p); uint8_t *d = phone_fetch(p, SEG, &n, &e); CHECK_STR(e, "ok"); REQUIRE(d); CHECK_MEM(d, g_s.d, BIG); free(d); off(f);       /* 重新打开就好 */
    }
    fake_t *f = on(); phone_t *p = serve(f, PN_LINE_BLE); REQUIRE(p); size_t n; const char *e; f->room = 300; CHECK(!phone_fetch(p, SEG, &n, &e)); CHECK_STR(e, "stalled"); f->room = 1000000;       /* 发了三百帧，空中堵死了 */ phone_away(p); CHECK(!phone_fetch(p, SEG, &n, &e)); CHECK_STR(e, "no_reply"); off(f);
}

PN_TEST(sends_a_file)
{
    for (int how = 0; how < 2; how++) {
        fake_t *f = on(); phone_t *p = serve(f, PN_LINE_BLE); REQUIRE(p); if (how) lan(f, p);
        CHECK_STR(phone_send_file(p, 200, 0, g_s.d, BIG), "ok"); CHECK_INT(g_s.got, BIG); CHECK_MEM(g_s.in, g_s.d, BIG); CHECK_INT(pn_jn(phone_push(p, "xfer_ack", -1), "crc32", 0), pn_crc32(0, g_s.d, BIG));
        g_s.got = g_s.acked = 90000; g_s.sum = 0; CHECK_STR(phone_send_file(p, 200, 90000, g_s.d, BIG), "ok"); CHECK_INT(g_s.got, BIG);
        g_s.got = g_s.acked = g_s.sum = 0; g_s.t = REFUSE_HALFWAY; CHECK_STR(phone_send_file(p, 200, 0, g_s.d, BIG), "no_space"); CHECK(g_s.got < 80000); g_s.got = g_s.acked = 0; g_s.t = SILENT; CHECK_STR(phone_send_file(p, 200, 0, g_s.d, BIG), "no_reply"); CHECK_INT(g_s.got, PN_LIM_XFER_WINDOW); off(f);       /* 没人确认就停在窗口上 */
    }
}

/* ==================== 局域网 ==================== */

PN_TEST(lan_then_bluetooth_lost)
{
    fake_t *f = on(); phone_t *p = serve(f, PN_LINE_BLE); REQUIRE(p); pn_rpc_on(f->c, PN_OP_LOCATE, locate, NULL); g_ran = 0; lan(f, p); CHECK(p->lan); PHONE_OK(p, "locate", "{\"on\":true}"); p->via_lan = false; PHONE_OK(p, "locate", "{\"on\":true}"); CHECK_INT(g_ran, 2);
    g_s.t = STOP_HALFWAY; size_t n; const char *e; uint16_t s = phone_ask(p, "file_open", SEG); CHECK_INT(phone_answers(p, s), 1); CHECK(p->n_bulk > 3); for (int i = 0; i < p->n_bulk; i++) CHECK_INT(p->bulk[i].conn, PN_CONN_LAN);        /* 局域网通着，大数据就走它 */
    phone_lan_down(p); phone_bulk_clear(p); CHECK(!p->lan); CHECK(p->in); g_s.t = FINE; uint8_t *d = phone_fetch(p, SEG, &n, &e); CHECK_STR(e, "ok"); free(d); CHECK_STR(phone_lan(p), "ok"); phone_away(p); CHECK(!p->lan); CHECK(!p->up); off(f);
}

PN_MAIN()
