/*
 * test_bind.c —— 我是谁、绑给谁了：设备身份、dev_info、bind_state、广播和配对窗口（docs/02 第 1.1、5.1、5.3、5.5 节）；密钥一个字都不外泄。
 */
#include "bd.h"

static const pn_kv_id_t *id_of(fake_t *f) { return bd_kv(f, PN_KV_ID); }
static bool zeros(const uint8_t *d, size_t n) { uint8_t v = 0; while (n--) v |= *d++; return !v; }

/* ==================== 身份 ==================== */

PN_TEST(a_board_nobody_wrote_a_number_into)
{
    fake_t *f = bd_on(); REQUIRE(id_of(f)); CHECK_STR(id_of(f)->device_id, "PSN-4E1A-07C2"); CHECK_INT(id_of(f)->flags, 0); CHECK(!zeros(id_of(f)->secret, 32)); CHECK(pn_ident(f->c)->dev); CHECK_STR(pn_ident(f->c)->device_id, "PSN-4E1A-07C2");
    pn_kv_id_t was = *id_of(f); fake_reboot(f); CHECK_MEM(id_of(f), &was, sizeof was); fake_power_cut(f, FAKE_CUT_TORN); CHECK_MEM(id_of(f), &was, sizeof was); CHECK(pn_ident(f->c)->dev); bd_off(f);
    f = fake_new(NULL); f->seed ^= 0x1234567; f->cfg.fake_mac[5] = 0xAB; bd_boot(f); CHECK_STR(id_of(f)->device_id, "PSN-4E1A-07AB"); CHECK(memcmp(id_of(f)->secret, was.secret, 32)); bd_off(f);       /* 每台的钥匙都不一样 */
    /* 平台忘了给蓝牙地址：也不能几块板子撞成同一个编号，而且开一次机换一个也不行 */
    char a[17]; f = fake_new(NULL); memset(f->cfg.fake_mac, 0, 6); bd_boot(f); PN_COPY(a, id_of(f)->device_id); CHECK(pn_dev_id_ok(a, NULL)); CHECK(strcmp(a, "PSN-0000-0000")); CHECK(f->n_err > 0); fake_reboot(f); CHECK_STR(pn_ident(f->c)->device_id, a); CHECK_STR(id_of(f)->device_id, a); bd_off(f);
}

static pn_kv_port_t g_kv; static const pn_kv_port_t *g_rkv; static int g_geterr;
static int bad_get(void *ctx, const char *k, void *b, size_t *n) { return g_geterr && !strcmp(k, PN_KV_ID) ? g_geterr : g_rkv->get(ctx, k, b, n); }
PN_TEST(identity_unreadable)
{
    fake_t *f = fake_new(NULL); g_rkv = f->port.kv; g_kv = *g_rkv; g_kv.get = bad_get; f->port.kv = &g_kv; g_geterr = 0; bd_boot(f); pn_kv_id_t was = *id_of(f);
    g_geterr = PN_E_IO; fake_reboot(f); CHECK_MEM(id_of(f), &was, sizeof was); CHECK(f->n_err > 0); CHECK(pn_dev_id_ok(pn_ident(f->c)->device_id, NULL));      /* 读失败不是没写过：绝不许拿新生成的把真的盖掉 */
    g_geterr = 0; fake_reboot(f); uint8_t m[32], w[32]; pn_dev_mac(f->c, "x", 1, m); pn_host_crypto.hmac(NULL, was.secret, 32, "x", 1, w); CHECK_MEM(m, w, 32);
    /* 存的东西不成样子：同样不盖 */
    for (int i = 0; i < f->n_kv; i++) if (!strcmp(f->kv[i].k, PN_KV_ID)) f->kv[i].d[0] = 9;
    fake_reboot(f); CHECK_INT(id_of(f)->ver, 9); CHECK(pn_dev_id_ok(pn_ident(f->c)->device_id, NULL)); bd_off(f);
}

PN_TEST(records_that_make_no_sense)
{
    fake_t *f = bd_on(); pn_kv_bind_t b = { .ver = PN_KV_VER, .st = 7 }; pn_kv_ended_t e = { .ver = PN_KV_VER, .why = 9, .ctr = { 5 } }; g_rkv = f->port.kv;
    memset(b.acct, 'a', sizeof b.acct); memset(b.phone, 'b', sizeof b.phone); g_rkv->set(f, PN_KV_BIND, &b, sizeof b); g_rkv->set(f, PN_KV_ENDED, &e, sizeof e); fake_reboot(f); CHECK(!pn_bound(f->c)); CHECK_INT(pn_bind_ctr(f->c), 5); CHECK_STR(pn_ident(f->c)->acct, "");
    b.st = PN_BIND_DONE; memset(b.bind_id, 1, 16); g_rkv->set(f, PN_KV_BIND, &b, sizeof b); fake_reboot(f); CHECK(pn_bound(f->c)); CHECK_INT(strlen(pn_ident(f->c)->acct), PN_S_SHORT - 1); CHECK_INT(strlen(pn_ident(f->c)->phone), PN_S_NAME - 1);       /* 没有结尾的 0 也不越界 */
    g_rkv->set(f, PN_KV_BIND, &b, 20); g_rkv->set(f, PN_KV_ENDED, &e, 3); fake_reboot(f); CHECK(!pn_bound(f->c)); CHECK_INT(pn_bind_ctr(f->c), 0); bd_off(f);
}

/* ==================== 读取内容 ==================== */

PN_TEST(dev_info)
{
    fake_t *f = bd_on(); phone_t *p = phone_new(f, 0, PN_LINE_BLE), *q = phone_new(f, 1, PN_LINE_TCP), *u = phone_new(f, 3, PN_LINE_USB); uint8_t c[3][16]; phone_up(p); phone_up(q); phone_up(u); phone_t *all[] = { p, q, u };
    for (int i = 0; i < 3; i++) {
        const cJSON *j = phone_info(all[i]); REQUIRE(j); CHECK_INT(pn_jn(j, "v", 0), 1); CHECK_STR(pn_js(j, "id", ""), "PSN-4E1A-07C2"); CHECK_STR(pn_js(j, "model", ""), "PN1"); CHECK_STR(pn_js(j, "hw", ""), "sim"); CHECK_STR(pn_js(j, "fw", ""), "0.1.0"); CHECK_INT(pn_jn(j, "proto", 0), 1); CHECK_STR(pn_js(j, "st", ""), "unbound"); CHECK_INT(pn_jn(j, "li", 0), 1); CHECK_INT(pn_jn(j, "dev", 0), 1);
        CHECK(pn_unhex(c[i], 16, pn_js(j, "chal", ""))); CHECK(bd_mac(f, pn_js(j, "auth", ""), "info", c[i], 16, NULL, 0)); CHECK(!cJSON_HasObjectItem(j, "bid")); CHECK(!cJSON_HasObjectItem(j, "ended"));
    }
    CHECK(memcmp(c[0], c[1], 16)); CHECK(memcmp(c[1], c[2], 16)); uint8_t again[16];        /* 每条连接一个挑战数，重连又是新的 */
    pn_unhex(again, 16, pn_js(phone_info(p), "chal", "")); CHECK_MEM(again, c[0], 16); phone_away(p); phone_up(p); pn_unhex(again, 16, pn_js(phone_info(p), "chal", "")); CHECK(memcmp(again, c[0], 16)); bd_off(f);
}

/* 最长的时候：待提交的编号、上一次的结束证明都在，版本号和硬件号也最长。C6 最多代答 512 字节 */
PN_TEST(dev_info_at_its_longest)
{
    fake_t *f = fake_new(NULL); f->cfg.fw_p4 = "99.99.99-rc.99.abcdefgh"; f->cfg.hw = "V3-ENGINEERING-1"; f->cfg.model = "PISEN-NEXT"; bd_boot(f); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); pn_kv_ended_t e = { .ver = 1, .why = 2, .ctr = { 255, 255, 255, 255 } }; memset(e.bind_id, 0xAB, 16);
    CHECK_STR(phone_unbind(p), "OK"); phone_run(f, 10000); f->port.kv->set(f, PN_KV_ENDED, &e, sizeof e); fake_reboot(f); phone_up(p); REQUIRE(phone_pair(p, true, 1)); CHECK_STR(phone_bind(p), "OK");
    const cJSON *j = phone_info(p); CHECK_STR(pn_js(j, "st", ""), "pending"); CHECK(strlen(f->cache[0][0]) < 512); const cJSON *n = cJSON_GetObjectItem(j, "ended"); CHECK_STR(pn_js(n, "why", ""), "reset"); CHECK_INT(pn_jn(n, "ctr", 0), 4294967295LL); CHECK(hex_is(pn_js(n, "bid", ""), e.bind_id, 16));
    uint8_t tail[5] = { 2, 255, 255, 255, 255 }; CHECK(bd_mac(f, pn_js(n, "mac", ""), "ended", e.bind_id, 16, tail, 5)); CHECK(hex_is(pn_js(j, "bid", ""), p->bind_id, 16)); bd_off(f);
}

PN_TEST(bind_state_and_its_notices)
{
    fake_t *f = bd_on(); phone_t *p = bd_enc(f, 0, PN_LINE_BLE), *q = phone_new(f, 1, PN_LINE_BLE); phone_up(q); const cJSON *j = phone_state(p); CHECK_STR(pn_js(j, "st", ""), "unbound"); CHECK_INT(pn_jn(j, "bonds", -1), 1); CHECK_INT(pn_jn(j, "ancs", -1), 0); CHECK(!cJSON_HasObjectItem(j, "bid"));
    int n = p->n_note; fake_ev(f, (pn_ev_t){ .type = PN_EV_ANCS_STATE, .u.n = PN_ANCS_READY }); CHECK_INT(p->n_note, n + 1); CHECK_INT(pn_jn(p->note, "ancs", 0), 1); CHECK_INT(pn_jn(phone_state(p), "ancs", 0), 1); CHECK_INT(q->n_note, 0);       /* 没加密的那条不通知 */
    fake_ev(f, (pn_ev_t){ .type = PN_EV_ANCS_STATE, .u.n = PN_ANCS_READY }); CHECK_INT(p->n_note, n + 1); pn_bind_refresh_info(f->c); fake_settle(f); CHECK_INT(p->n_note, n + 1);       /* 没变就不说 */
    fake_ev(f, (pn_ev_t){ .type = PN_EV_ANCS_STATE, .u.n = PN_ANCS_LOST }); CHECK_INT(pn_jn(phone_state(p), "ancs", 0), 1); fake_ev(f, (pn_ev_t){ .type = PN_EV_ANCS_STATE, .u.n = PN_ANCS_DENIED }); CHECK_INT(pn_jn(phone_state(p), "ancs", 9), 0); CHECK_INT(p->n_note, n + 2);
    /* TCP 上照样能读：长度 0 的帧 */
    phone_run(f, 65000); phone_away(q); phone_t *t = phone_new(f, 1, PN_LINE_TCP); phone_up(t); CHECK(!phone_state(t)); REQUIRE(phone_pair(t, true, 1)); CHECK_STR(pn_js(phone_state(t), "st", ""), "unbound"); CHECK_INT(pn_jn(phone_state(t), "bonds", 0), 2); bd_off(f);
}

/* C6 说现在换不了读取内容：过一会儿再换，不能让手机一直读到旧的 */
static pn_radio_port_t g_radio; static int g_again, g_ncache;
static int slow_cache(void *ctx, uint8_t conn, uint8_t chan, const void *b, size_t n) { fake_t *f = ctx; g_ncache++; if (g_again > 0) { g_again--; return PN_E_AGAIN; } bool st = chan == PN_CH_BIND_STATE; memcpy(f->cache[conn][st], b, n); f->cache[conn][st][n] = 0; return PN_OK; }
PN_TEST(radio_too_busy_to_take_the_text)
{
    fake_t *f = fake_new(NULL); g_radio = *f->port.radio; g_radio.cache = slow_cache; f->port.radio = &g_radio; g_again = 0; bd_boot(f); g_again = 5; phone_t *p = phone_new(f, 0, PN_LINE_BLE); phone_up(p); CHECK(!phone_info(p)); phone_run(f, 1000); CHECK_INT(g_again, 0); CHECK_ST(p, "unbound"); CHECK(f->cache[0][1][0] == '{');
    REQUIRE(phone_pair(p, true, 1)); g_again = 4; CHECK_STR(phone_bind(p), "OK"); phone_run(f, 1000); CHECK_ST(p, "pending"); CHECK_STR(phone_commit(p), "OK");
    int n = g_ncache; phone_run(f, 60000); CHECK_INT(g_ncache, n); g_again = 1000000; pn_bind_refresh_info(f->c); phone_run(f, 1000); CHECK(g_ncache - n < 40); g_again = 0; phone_run(f, 200); n = g_ncache; phone_run(f, 60000); CHECK_INT(g_ncache, n); CHECK_ST(p, "bound"); bd_off(f);       /* 换好了就不再动 */
}

/* ==================== 广播、配对窗口 ==================== */

enum { PAIRING = 1, BOUND = 2, ENDED = 4, WEAK = 8 };
PN_TEST(advertising_before_binding)
{
    fake_t *f = fake_new(NULL); spy_clear(); fake_boot(f, PN_BOOT_POWER_ON); CHECK_INT(f->adv, PN_ADV_PAIR); CHECK_INT(f->adv_flags, PAIRING); CHECK_STR(f->adv_name, "PISEN 4E1A"); CHECK_INT(f->adv_tail[0], 0x4E); CHECK_INT(f->adv_tail[1], 0x1A); CHECK(f->pair_open); CHECK_INT(f->pair_conn, 0xFF);
    /* 180 秒一轮。屏亮着就接着开，没人看就收起来，再亮屏又开 */
    fake_run(f, 179000); CHECK_INT(f->adv, PN_ADV_PAIR); fake_run(f, 2000); CHECK_INT(f->adv, PN_ADV_PAIR); CHECK(f->pair_open); f->sv.screen = PN_SCR_OFF; pn_bus(f->c, PN_BUS_SCREEN, PN_SCR_OFF, NULL); fake_run(f, 177000); CHECK_INT(f->adv, PN_ADV_PAIR); fake_run(f, 3000); CHECK_INT(f->adv, PN_ADV_OFF); CHECK_INT(f->adv_flags, 0); CHECK(!f->pair_open);
    fake_run(f, 600000); CHECK(!f->pair_open); f->sv.screen = PN_SCR_ON; pn_bus(f->c, PN_BUS_SCREEN, PN_SCR_ON, NULL); fake_settle(f); CHECK_INT(f->adv, PN_ADV_PAIR); CHECK(f->pair_open);
    /* 电量低于 10% 又没接电源：标出来 */
    f->sv.batt = 9; pn_bus(f->c, PN_BUS_BATT, 9, NULL); fake_settle(f); CHECK_INT(f->adv_flags, PAIRING | WEAK); f->sv.ext_power = true; pn_bus(f->c, PN_BUS_BATT, 9, NULL); fake_settle(f); CHECK_INT(f->adv_flags, PAIRING); bd_off(f);
    /* 深睡醒来接着睡的那种，不开窗口 */
    f = fake_new(NULL); f->sv.screen = PN_SCR_OFF; fake_boot(f, PN_BOOT_WAKE_DEEP); CHECK_INT(f->adv, PN_ADV_OFF); CHECK(!f->pair_open); bd_off(f);
}

PN_TEST(advertising_after_binding)
{
    fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); CHECK_INT(f->adv, PN_ADV_SLOW); CHECK_INT(f->adv_flags, BOUND); CHECK(!f->pair_open);
    f->sv.n_trace = 0; phone_away(p); CHECK_INT(f->adv, PN_ADV_FAST); CHECK_INT(fake_trace_n(f, PN_T_RELINK_ADV), 1); fake_run(f, 29000); CHECK_INT(f->adv, PN_ADV_FAST); fake_run(f, 3600000); REQUIRE(phone_ready(p)); CHECK_INT(f->adv, PN_ADV_SLOW);
    fake_reboot(f); CHECK_INT(f->adv, PN_ADV_FAST); CHECK_INT(f->adv_flags, BOUND); CHECK(!f->pair_open); fake_run(f, 600000); CHECK(!f->pair_open);
    /* 不是主人的手机来来去去，不算断开 */
    phone_t *x = phone_new(f, 1, PN_LINE_BLE); REQUIRE(phone_ready(p)); phone_up(x); phone_away(x); CHECK_INT(f->adv, PN_ADV_SLOW); bd_off(f);
}

/* 快的满 30 秒，C6 自己降到慢的（pn_rl.h），这边不用掐表；可是之后因为电量变了重发时，不能又把它说成快的 */
PN_TEST(fast_then_slow)
{
    fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); phone_away(p); CHECK_INT(f->adv, PN_ADV_FAST); fake_run(f, 10000); f->sv.batt = 5; pn_bus(f->c, PN_BUS_BATT, 5, NULL); fake_settle(f); CHECK_INT(f->adv, PN_ADV_FAST); CHECK_INT(f->adv_flags, BOUND | WEAK);
    fake_run(f, 21000); f->sv.batt = 50; pn_bus(f->c, PN_BUS_BATT, 50, NULL); fake_settle(f); CHECK_INT(f->adv, PN_ADV_SLOW); CHECK_INT(f->adv_flags, BOUND); bd_off(f);
}

PN_TEST(radio_restarted)
{
    /* 没绑定却有配对记录：上次比完数字就断电了（docs/06 BIND-08 第一次）。清掉，换个地址，手机会当成新设备重来 */
    fake_t *f = bd_on(); pn_ev_t e = { .type = PN_EV_RADIO_BOOT, .u.radio = { .bonds = 1 } }; fake_ev(f, e); CHECK_INT(f->n_bond_clear, 1); CHECK_INT(f->bond_keep[0], 0xFF); CHECK_INT(f->n_addr_rotate, 1); CHECK_INT(f->adv, PN_ADV_PAIR);
    phone_t *p = bd_enc(f, 0, PN_LINE_BLE); CHECK_STR(phone_bind(p), "OK"); phone_away(p); fake_ev(f, e); CHECK_INT(f->n_bond_clear, 1); REQUIRE(phone_ready(p)); CHECK_INT(f->n_numcmp, 1);                                    /* 待提交的不清：手机还要回来补一条 */
    phone_away(p); int n = f->n_bond_clear; fake_ev(f, e); CHECK_INT(f->n_bond_clear, n); CHECK_INT(pn_bind_s(f->c)->bonds, 1); f->adv = PN_ADV_OFF; fake_ev(f, e); CHECK(f->adv != PN_ADV_OFF); bd_off(f);       /* C6 自己重启过：广播要重新说一遍 */
}

/* 记录写好了，可是手机刚好断了：新手机下次认过主人，再清别人的配对 */
PN_TEST(tidy_bonds_later)
{
    fake_t *f = bd_on(); phone_t *a = bd_owner(f, 0, PN_LINE_BLE), *b = phone_new(f, 1, PN_LINE_BLE); pn_token_t t; memcpy(b->priv, a->priv, 32); memcpy(b->pub, a->pub, 64); memcpy(b->bind_id, a->bind_id, 16); phone_up(b); phone_token(b, PN_TOK_SWAP, &t); CHECK_STR(phone_cmd_with(b, &t, false), "OK"); REQUIRE(phone_pair(b, true, 1)); CHECK_INT(pn_bind_s(f->c)->bonds, 2); CHECK_STR(phone_login(a), "ok");       /* 换到一半，旧手机还在用：不许把新手机的配对清掉 */
    int n = f->n_bond_clear; char j[300], h[33], k[65]; memset(k, '7', 64); k[64] = 0; pn_hex(h, t.new_id, 16); PN_FMT(j, "{\"k\":\"%s\",\"nb\":\"%s\",\"pn\":\"B\"}", k, h);
    f->lane[PN_LANE_DATA].hold = true; CHECK_STR(phone_write(b, PN_CH_BIND_REQ, j), ""); phone_away(b); f->lane[PN_LANE_DATA].hold = false; phone_run(f, 100); CHECK_INT(f->n_bond_clear, n); CHECK_MEM(bd_rec(f)->bind_id, t.new_id, 16); CHECK(pn_bound(f->c)); CHECK(!pn_linked(f->c));
    phone_up(b); REQUIRE(phone_resume(b)); pn_unhex(b->bind_id, 16, h); pn_unhex(b->bind_key, 32, k); CHECK_STR(phone_login(b), "ok"); CHECK_INT(f->n_bond_clear, n + 1); CHECK_INT(f->bond_keep[n % 16], 1); CHECK_INT(pn_bind_s(f->c)->bonds, 1); bd_off(f);
}

/* 绑着、刚开机：主人的手机又来写一次绑定，被拒绝就行，屏上不许冒出「没绑上」 */
PN_TEST(refusal_right_after_boot_stays_quiet)
{
    fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); fake_reboot(f); phone_up(p); REQUIRE(phone_resume(p)); int edge = f->sv.fx[PN_HAP_EDGE]; CHECK_STR(phone_bind(p), "BUSY_BOUND"); CHECK_INT(pn_bind_s(f->c)->pair.st, PN_PAIR_UNBOUND); CHECK_INT(f->sv.fx[PN_HAP_EDGE], edge); CHECK_QUIET(f); bd_off(f);
}

/* ==================== 密钥不外泄 ==================== */

static char g_log[1 << 20]; static size_t g_nlog;
static void my_log(void *ctx, pn_log_lv_t lv, const char *tag, const char *msg) { size_t n = strlen(msg); if (g_nlog + n + 2 < sizeof g_log) { memcpy(g_log + g_nlog, msg, n); g_nlog += n; g_log[g_nlog++] = '\n'; g_log[g_nlog] = 0; } }
static bool in(const void *hay, size_t hn, const void *s, size_t n) { for (size_t i = 0; i + n <= hn; i++) if (!memcmp((const uint8_t *)hay + i, s, n)) return true; return false; }
static void nowhere(fake_t *f, const char *what, const void *raw, size_t n)
{
    char h[129]; pn_hex(h, raw, n); char *d = pn_core_dump(f->c);
    if (in(g_log, g_nlog, h, n * 2) || in(g_log, g_nlog, raw, n)) PN_FAIL_("日志里有%s", what);
    if (strstr(d, h)) PN_FAIL_("画面里有%s", what);
    for (int i = 0; i < f->n_tx; i++) if (in(f->tx[i].d, f->tx[i].n, h, n * 2) || in(f->tx[i].d, f->tx[i].n, raw, n)) { PN_FAIL_("发出去的第 %d 帧（通道 %02x）里有%s", i, f->tx[i].chan, what); break; }
    for (int i = 0; i < 4; i++) for (int k = 0; k < 2; k++) if (strstr(f->cache[i][k], h)) PN_FAIL_("读取内容里有%s", what);
    pn_checks++; free(d);
}
PN_TEST(secrets_stay_inside)
{
    fake_t *f = fake_new(NULL); f->port.log = my_log; g_nlog = 0; bd_boot(f); phone_t *u = phone_new(f, 3, PN_LINE_USB), *p = phone_new(f, 0, PN_LINE_BLE), *q = phone_new(f, 1, PN_LINE_BLE); uint8_t dev[2][32]; memcpy(dev[0], id_of(f)->secret, 32);
    phone_up(u); phone_usb(u); PHONE_OK(u, "fac_write", "{\"device_id\":\"PSN-00AB-CDEF\",\"sn\":\"SN1\",\"hw\":\"V3\",\"secret\":\"a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babbbcbdbebfc0\"}"); memcpy(dev[1], id_of(f)->secret, 32); CHECK_INT(dev[1][0], 0xA1); PHONE_OK(u, "fac_info", NULL);
    REQUIRE(phone_ready(p)); uint8_t k1[32], k2[32], k3[32]; memcpy(k1, p->bind_key, 32); CHECK_STR(phone_rekey(p), "OK"); memcpy(k2, p->bind_key, 32); CHECK_STR(phone_login(p), "ok"); CHECK_STR(phone_swap(q, p), "OK"); memcpy(k3, q->bind_key, 32); CHECK_STR(phone_login(q), "ok"); phone_bind(q); pn_bind_refresh_info(f->c); fake_settle(f);
    fake_reboot(f); REQUIRE(phone_ready(q)); CHECK_STR(phone_unbind(q), "OK"); phone_run(f, 10000); CHECK(!pn_wiping(f->c));
    nowhere(f, "产线写的设备密钥", dev[1], 32); nowhere(f, "开发板的设备密钥", dev[0], 32); nowhere(f, "会话密钥", k1, 32); nowhere(f, "换过的会话密钥", k2, 32); nowhere(f, "新手机的会话密钥", k3, 32);
    CHECK(g_nlog > 100); CHECK(!strstr(g_log, "138****")); CHECK(!strstr(g_log, "iPhone 15"));       /* 账号和手机名也不进日志 */
    bd_off(f);
}

PN_MAIN()
