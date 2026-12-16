/*
 * test_grant.c —— 手机写来的绑定命令（docs/02 第 5.2–5.4 节）：绑定、提交、换手机、换密钥、解绑，每个错误码都造一遍。
 * 清空本身在 test_wipe.c，屏上怎么走在 test_pair.c。
 */
#include "bd.h"

/* 数一数真的验了几次签：便宜的检查没过时，不许去烧 CPU */
static pn_crypto_port_t g_y; static int g_nv;
static int my_verify(void *ctx, const uint8_t pub[64], const uint8_t h[32], const uint8_t sig[64]) { g_nv++; return pn_host_crypto.p256_verify(ctx, pub, h, sig); }
static fake_t *on(void) { fake_t *f = fake_new(NULL); g_y = *f->port.crypto; g_y.p256_verify = my_verify; f->port.crypto = &g_y; g_nv = 0; return bd_boot(f); }

#define GIVE_UP 65000                   /* 比完数字一直不绑：一分钟后这一页放弃，才轮到下一台手机比数字 */
static const char *op(phone_t *p) { return pn_js(p->evt, "op", ""); }
static const char *bind_bad(phone_t *p) { pn_token_t t; phone_token(p, PN_TOK_BIND, &t); return phone_bind_with(p, &t, true); }
static const char *cmd(phone_t *p, uint8_t typ, bool bad) { pn_token_t t; phone_token(p, typ, &t); return phone_cmd_with(p, &t, bad); }
static const char *commit_id(phone_t *p, const uint8_t id[16]) { char h[33], j[64]; pn_hex(h, id, 16); PN_FMT(j, "{\"commit\":\"%s\"}", h); return phone_write(p, PN_CH_BIND_REQ, j); }

PN_TEST(bind_then_commit)
{
    fake_t *f = on(); phone_t *p = phone_new(f, 0, PN_LINE_BLE); uint8_t chal[16], c2[16]; phone_up(p);
    CHECK(pn_unhex(chal, 16, pn_js(phone_info(p), "chal", ""))); REQUIRE(phone_pair(p, true, 1));
    CHECK_STR(phone_bind(p), "OK"); CHECK_STR(op(p), "bind"); CHECK(hex_is(pn_js(p->evt, "bid", ""), p->bind_id, 16)); CHECK(bd_mac(f, pn_js(p->evt, "mac", ""), "bind", p->bind_id, 16, NULL, 0)); CHECK_INT(g_nv, 1);
    /* 存好了，还没提交：不算绑定 */
    CHECK(!pn_bound(f->c)); CHECK_INT(bus_n(PN_BUS_BOUND, 0), 0); REQUIRE(bd_rec(f)); CHECK_INT(bd_rec(f)->st, PN_BIND_PENDING); CHECK_INT(bd_rec(f)->kid, 255); CHECK_MEM(bd_rec(f)->key, p->bind_key, 32); CHECK_MEM(bd_rec(f)->pub, p->pub, 64); CHECK_STR(bd_rec(f)->acct, "138****6688"); CHECK_STR(bd_rec(f)->phone, "iPhone 15 Pro");
    const cJSON *i = phone_info(p); CHECK_STR(pn_js(i, "st", ""), "pending"); CHECK(hex_is(pn_js(i, "bid", ""), p->bind_id, 16)); CHECK(pn_unhex(c2, 16, pn_js(i, "chal", ""))); CHECK(memcmp(chal, c2, 16)); CHECK(bd_mac(f, pn_js(i, "auth", ""), "info", c2, 16, NULL, 0));
    CHECK_STR(pn_js(phone_state(p), "st", ""), "pending"); CHECK(!cJSON_HasObjectItem(phone_state(p), "acct")); CHECK_STR(phone_login(p), "not_bound");
    CHECK_STR(phone_commit(p), "OK"); CHECK_STR(op(p), "commit"); CHECK(hex_is(pn_js(p->evt, "bid", ""), p->bind_id, 16)); CHECK(!cJSON_HasObjectItem(p->evt, "mac"));
    CHECK(pn_bound(f->c)); CHECK_INT(bus_n(PN_BUS_BOUND, 0), 1); CHECK_INT(bd_rec(f)->st, PN_BIND_DONE); CHECK_ST(p, "bound"); CHECK_MEM(pn_ident(f->c)->bind_id, p->bind_id, 16);
    i = phone_state(p); CHECK_STR(pn_js(i, "st", ""), "bound"); CHECK_STR(pn_js(i, "acct", ""), "138****6688"); CHECK_STR(pn_js(i, "pn", ""), "iPhone 15 Pro"); CHECK(hex_is(pn_js(i, "bid", ""), p->bind_id, 16)); CHECK_INT(pn_jn(i, "bonds", -1), 1); CHECK_INT(pn_jn(i, "ancs", -1), 0);
    CHECK_STR(pn_js(p->note, "st", ""), "bound");                                          /* 变了会通知一声 */
    /* 没听到回话，再提交一次：照样 OK。编号对不上的不行 */
    CHECK_STR(phone_commit(p), "OK"); CHECK_INT(bus_n(PN_BUS_BOUND, 0), 1); CHECK_STR(commit_id(p, chal), "NOT_BOUND"); CHECK_STR(op(p), "commit"); CHECK(pn_bound(f->c));
    CHECK_STR(phone_login(p), "ok"); CHECK_STR(phone_bind(p), "BUSY_BOUND"); CHECK_INT(g_nv, 1); CHECK(pn_linked(f->c));
    fake_reboot(f); CHECK(pn_bound(f->c)); REQUIRE(phone_ready(p)); CHECK_INT(f->n_numcmp, 1);
    bd_off(f);
}

PN_TEST(things_that_are_not_a_token)
{
    fake_t *f = on(); phone_t *p = bd_enc(f, 0, PN_LINE_BLE); pn_token_t t; char j[2000], s[PHONE_SIGNED_MAX]; uint8_t b[PN_TOK_MAX];
    static const char *const T[] = { "{}", "[]", "{", "null", "{\"t\":5,\"s\":6,\"k\":7}", "{\"t\":\"\",\"s\":\"\",\"k\":\"\"}", "{\"t\":\"504e31\",\"s\":\"00\",\"k\":\"zz\"}", "{\"t\":\"zz\"}" };
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) { CHECK_STR(phone_write(p, PN_CH_BIND_REQ, T[i]), "SIG_BAD"); CHECK_STR(op(p), "bind"); }
    phone_token(p, PN_TOK_BIND, &t); PN_COPY(t.device_id, "PSN-4E1A-07C3"); CHECK_STR(phone_bind_with(p, &t, false), "SIG_BAD");                 /* 别的背夹的令牌 */
    phone_token(p, PN_TOK_BIND, &t); memset(t.bind_id, 0, 16); CHECK_STR(phone_bind_with(p, &t, false), "SIG_BAD");
    phone_token(p, PN_TOK_UNBIND, &t); CHECK_STR(phone_bind_with(p, &t, false), "SIG_BAD"); phone_token(p, PN_TOK_SWAP, &t); CHECK_STR(phone_bind_with(p, &t, false), "SIG_BAD");       /* 类型不对 */
    phone_token(p, PN_TOK_BIND, &t); phone_sign(p, b, phone_token_bytes(p, &t, b), false, s);
    PN_FMT(j, "{%s}", s); CHECK_STR(phone_write(p, PN_CH_BIND_REQ, j), "SIG_BAD"); PN_FMT(j, "{%s,\"k\":\"0011\"}", s); CHECK_STR(phone_write(p, PN_CH_BIND_REQ, j), "SIG_BAD");       /* 没带会话密钥，或者短了 */
    CHECK_INT(g_nv, 0);
    /* 字都对，只是没有钥匙可验：也算验签不过 */
    char k[65]; memset(k, 'a', 64); k[64] = 0; PN_FMT(j, "{%s,\"k\":\"%s\",\"pn\":\"x\"}", s, k); CHECK_STR(phone_write(p, PN_CH_BIND_REQ, j), "SIG_BAD");       /* 255 没带公钥 */
    phone_token(p, PN_TOK_BIND, &t); t.kid = 1; CHECK_STR(phone_bind_with(p, &t, false), "SIG_BAD");                                              /* 固件里没编云端公钥 */
    CHECK_INT(g_nv, 0); CHECK(!bd_rec(f)); CHECK_ST(p, "unbound"); f->now += 60000; fake_settle(f);
    phone_token(p, PN_TOK_BIND, &t); t.kid = 3; CHECK_STR(phone_bind_with(p, &t, false), "SIG_BAD"); CHECK_INT(g_nv, 0);                                                              /* 升级公钥不能拿来绑 */
    /* 提交、第二步，没绑定时都没意义 */
    CHECK_STR(commit_id(p, t.bind_id), "NOT_BOUND"); CHECK_STR(op(p), "commit"); CHECK_STR(phone_write(p, PN_CH_BIND_REQ, "{\"commit\":\"zz\"}"), "NOT_BOUND"); PN_FMT(j, "{\"k\":\"%s\",\"nb\":\"%.32s\"}", k, k); CHECK_STR(phone_write(p, PN_CH_BIND_REQ, j), "NOT_BOUND");
    CHECK_STR(cmd(p, PN_TOK_UNBIND, false), "NOT_BOUND"); CHECK_STR(op(p), "unbind"); CHECK_STR(cmd(p, PN_TOK_SWAP, false), "NOT_BOUND"); CHECK_STR(op(p), "swap"); CHECK_STR(cmd(p, PN_TOK_REKEY, false), "NOT_BOUND"); CHECK_STR(op(p), "rekey");
    CHECK_STR(phone_write(p, PN_CH_SIGNED_CMD, "{}"), "NOT_BOUND"); CHECK_STR(op(p), "unbind");
    CHECK_STR(phone_bind(p), "SIG_BAD"); CHECK_INT(g_nv, 0); phone_run(f, 60100); CHECK_STR(phone_bind(p), "OK"); bd_off(f);       /* 上面正好连着三次，所以先歇 60 秒 */
}

/* 查的顺序就是 docs/02 §5.4 的顺序：前一条没过，轮不到后一条 */
PN_TEST(which_reason_comes_first)
{
    fake_t *f = on(); phone_t *p = bd_enc(f, 0, PN_LINE_BLE); pn_token_t t, old;
    phone_token(p, PN_TOK_BIND, &old); CHECK_STR(phone_bind_with(p, &old, false), "OK"); CHECK_STR(phone_unbind(p), "OK");
    f->sv.batt = 9; CHECK_STR(phone_bind_with(p, &old, true), "LOW_BATT"); f->sv.batt = 10; CHECK_STR(phone_bind_with(p, &old, true), "TOKEN_REPLAY"); f->sv.batt = 3; f->sv.ext_power = true; CHECK_STR(phone_bind_with(p, &old, true), "TOKEN_REPLAY");
    f->sv.batt = -1; f->sv.ext_power = false; CHECK_STR(phone_bind_with(p, &old, true), "TOKEN_REPLAY"); f->sv.batt = 82;       /* 电量还没读到：不当成没电 */
    phone_token(p, PN_TOK_BIND, &t); phone_run(f, 301000); CHECK_STR(phone_bind_with(p, &t, true), "TOKEN_EXPIRED"); CHECK_INT(g_nv, 2);       /* 只有一开始绑、解各验了一次 */
    uint8_t was[16]; memcpy(was, t.chal, 16); phone_token(p, PN_TOK_BIND, &t); CHECK(memcmp(was, t.chal, 16));                                 /* 过期时顺手换了新的挑战数，手机重读就能接着来 */
    CHECK_STR(phone_bind_with(p, &t, false), "OK"); CHECK_STR(phone_commit(p), "OK"); f->sv.batt = 3; CHECK_STR(phone_bind_with(p, &old, true), "BUSY_BOUND");
    bd_off(f);
}

PN_TEST(five_minutes)
{
    fake_t *f = on(); phone_t *p = bd_enc(f, 0, PN_LINE_BLE); pn_token_t t; phone_token(p, PN_TOK_BIND, &t); phone_run(f, 299000); CHECK_STR(phone_bind_with(p, &t, false), "OK");
    /* 手机的钟怎么偏都不影响：5 分钟从背夹给出挑战数时算 */
    p->skew_ms = -86400000; phone_token(p, PN_TOK_BIND, &t); CHECK_STR(phone_bind_with(p, &t, false), "OK"); CHECK(f->epoch < 1795673100000LL + 400000);
    bd_off(f);
}

PN_TEST(a_token_works_once)
{
    fake_t *f = on(); phone_t *p = bd_enc(f, 0, PN_LINE_BLE); phone_run(f, GIVE_UP); phone_t *q = bd_enc(f, 1, PN_LINE_BLE); pn_token_t t; phone_token(p, PN_TOK_BIND, &t);
    pn_token_t other = t; memcpy(q->pub, p->pub, 64); memcpy(q->priv, p->priv, 32); CHECK_STR(phone_bind_with(q, &other, false), "TOKEN_REPLAY");       /* 给 0 号连接的挑战数，拿到 1 号上用 */
    CHECK_STR(phone_bind_with(p, &t, false), "OK"); CHECK_STR(phone_commit(p), "OK"); CHECK_STR(phone_unbind(p), "OK"); phone_run(f, 10000); CHECK(!pn_bound(f->c));
    p->bonded = false; phone_up(p); REQUIRE(phone_pair(p, true, 1)); CHECK_STR(phone_bind_with(p, &t, false), "TOKEN_REPLAY"); CHECK(!bd_rec(f));       /* 录下来，解绑以后原样再发 */
    bd_off(f);
}

PN_TEST(three_bad_signatures)
{
    fake_t *f = on(); phone_t *p = bd_enc(f, 0, PN_LINE_BLE);
    CHECK_STR(bind_bad(p), "SIG_BAD"); CHECK_STR(bind_bad(p), "SIG_BAD"); CHECK_STR(phone_bind(p), "OK"); CHECK_STR(bind_bad(p), "SIG_BAD"); CHECK_STR(bind_bad(p), "SIG_BAD"); CHECK_STR(phone_bind(p), "OK");       /* 中间对过一次就从头数 */
    for (int i = 0; i < 3; i++) CHECK_STR(bind_bad(p), "SIG_BAD");
    int n = g_nv; CHECK_STR(phone_bind(p), "SIG_BAD"); phone_run(f, 59000); CHECK_STR(phone_bind(p), "SIG_BAD"); CHECK_INT(g_nv, n);       /* 这 60 秒里连验都不验 */
    phone_away(p); phone_up(p); phone_resume(p); CHECK_STR(phone_bind(p), "SIG_BAD");                                                      /* 断开重连也躲不掉 */
    phone_run(f, 1100); CHECK_STR(phone_bind(p), "OK"); CHECK_INT(bd_rec(f)->st, PN_BIND_PENDING); bd_off(f);
}

PN_TEST(who_signed_it)
{
    pn_core_cfg_t g; fake_t *f = on(); g = f->cfg; phone_t *p = bd_owner(f, 0, PN_LINE_BLE); pn_token_t t; phone_token(p, PN_TOK_UNBIND, &t); t.kid = 1; CHECK_STR(phone_cmd_with(p, &t, false), "SIG_BAD"); CHECK(pn_bound(f->c)); uint8_t priv[32], pub[64]; memcpy(priv, p->priv, 32); memcpy(pub, p->pub, 64); bd_off(f);
    for (uint8_t kid = 1; kid <= 2; kid++) {                                                /* 云端签的 */
        f = fake_new(&g); memcpy(f->cfg.cloud_pub[kid - 1], pub, 64); f->cfg.allow_local_issuer = false; bd_boot(f); p = bd_enc(f, 0, PN_LINE_BLE); memcpy(p->priv, priv, 32); memcpy(p->pub, pub, 64);
        CHECK(!cJSON_HasObjectItem(phone_info(p), "li")); CHECK_STR(phone_bind(p), "SIG_BAD");       /* 这版不允许手机自己签 */
        phone_token(p, PN_TOK_BIND, &t); t.kid = (uint8_t)(3 - kid); CHECK_STR(phone_bind_with(p, &t, false), "SIG_BAD"); t.kid = kid; CHECK_STR(phone_bind_with(p, &t, false), "OK"); CHECK_STR(phone_commit(p), "OK"); CHECK_INT(bd_rec(f)->kid, kid); CHECK_STR(phone_login(p), "ok");
        /* 命令必须和绑定时是同一家签的：允许本机签发的开发版上，拿着配对的手机也不能自己签一条解绑 */
        fake_cap(f, PN_CAP_LOCAL_ISSUER, true); phone_token(p, PN_TOK_UNBIND, &t); CHECK_STR(phone_cmd_with(p, &t, false), "SIG_BAD"); t.kid = (uint8_t)(3 - kid); CHECK_STR(phone_cmd_with(p, &t, false), "SIG_BAD"); t.kid = kid; CHECK_STR(phone_cmd_with(p, &t, false), "OK"); phone_run(f, 10000); CHECK(!pn_bound(f->c));
        bd_off(f);
    }
    /* 编译开着，可是这台没有这项能力：不认，dev_info 里也不写 li */
    f = on(); fake_cap(f, PN_CAP_LOCAL_ISSUER, false); p = bd_enc(f, 0, PN_LINE_BLE); CHECK(!cJSON_HasObjectItem(phone_info(p), "li")); CHECK_STR(phone_bind(p), "SIG_BAD"); fake_cap(f, PN_CAP_LOCAL_ISSUER, true); CHECK_INT(pn_jn(phone_info(p), "li", 0), 1); CHECK_STR(phone_bind(p), "OK"); bd_off(f);
}

PN_TEST(cannot_save)
{
    fake_t *f = on(); phone_t *p = bd_enc(f, 0, PN_LINE_BLE); f->kv_fail = 1; CHECK_STR(phone_bind(p), "STORE_FAIL"); CHECK(!bd_rec(f)); CHECK_ST(p, "unbound"); CHECK_STR(phone_bind(p), "OK");
    f->kv_fail = 1; CHECK_STR(phone_commit(p), "STORE_FAIL"); CHECK(!pn_bound(f->c)); CHECK_INT(bd_rec(f)->st, PN_BIND_PENDING); CHECK_ST(p, "pending"); CHECK_STR(phone_commit(p), "OK"); CHECK_STR(phone_login(p), "ok");
    uint8_t was[16]; memcpy(was, p->bind_id, 16); CHECK_STR(cmd(p, PN_TOK_REKEY, false), "OK"); CHECK(pn_linked(f->c)); f->kv_fail = 1; CHECK_STR(phone_rekey(p), "STORE_FAIL"); CHECK_MEM(bd_rec(f)->bind_id, was, 16); CHECK(pn_linked(f->c)); CHECK_STR(phone_login(p), "ok");       /* 没写进去：旧钥匙照用 */
    f->kv_fail = 1; CHECK_STR(phone_unbind(p), "STORE_FAIL"); CHECK(pn_bound(f->c)); CHECK(!pn_wiping(f->c)); CHECK_ST(p, "bound"); CHECK_STR(phone_login(p), "ok"); CHECK_STR(phone_unbind(p), "OK");
    bd_off(f);
}

/* 线程忙、卡住；办到一半断了 */
PN_TEST(workers_busy)
{
    fake_t *f = on(); phone_t *p = bd_enc(f, 0, PN_LINE_BLE); f->lane[PN_LANE_CPU].again = 3; f->lane[PN_LANE_DATA].again = 3; CHECK_STR(phone_bind(p), "OK"); f->lane[PN_LANE_DATA].again = 2; CHECK_STR(phone_commit(p), "OK"); CHECK_STR(phone_unbind(p), "OK"); phone_run(f, 10000); CHECK(!pn_bound(f->c));
    for (int l = 0; l < 2; l++) for (int what = 0; what < 3; what++) {
        int lane = l ? PN_LANE_DATA : PN_LANE_CPU; phone_up(p); if (!phone_resume(p)) REQUIRE(phone_pair(p, true, 1));
        int n = p->n_evt; f->lane[lane].hold = true; CHECK_STR(phone_bind(p), ""); CHECK_STR(phone_write(p, PN_CH_BIND_REQ, "{}"), ""); CHECK_INT(p->n_evt, n);       /* 上一条没办完，后面的不理 */
        if (what == 1) phone_away(p);
        if (what == 2) { pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_settle(f); }
        f->lane[lane].hold = false; phone_run(f, what == 2 ? 10000 : 10);
        if (what == 0) { CHECK_INT(p->n_evt, n + 1); CHECK_STR(pn_js(p->evt, "code", ""), "OK"); CHECK_ST(p, "pending"); CHECK(pn_unhex(p->bind_id, 16, pn_js(p->evt, "bid", ""))); CHECK_STR(cmd(p, PN_TOK_UNBIND, false), "OK"); }
        if (what == 1) { CHECK_INT(p->n_evt, n); CHECK(!pn_bound(f->c)); phone_up(p); CHECK_ST(p, lane == PN_LANE_CPU ? "unbound" : "pending"); if (lane == PN_LANE_DATA) { CHECK(pn_unhex(p->bind_id, 16, pn_js(phone_info(p), "bid", ""))); REQUIRE(phone_resume(p)); CHECK_STR(phone_commit(p), "OK"); CHECK(pn_bound(f->c)); CHECK_STR(phone_unbind(p), "OK"); phone_run(f, 10000); } }      /* 记录已经写下去了：手机回来看见 pending，补一条提交就行 */
        if (what == 2) { CHECK_INT(p->n_evt, n + 1); CHECK_STR(pn_js(p->evt, "code", ""), "BUSY_BOUND"); CHECK(!bd_rec(f)); CHECK(!pn_wiping(f->c)); p->bonded = false; }
        CHECK(!bd_rec(f)); CHECK(!pn_bound(f->c));
    }
    CHECK_INT(f->sv.n_settling, 0); bd_off(f);
}

/* ==================== 待提交 ==================== */

static fake_t *half(phone_t **p) { fake_t *f = on(); *p = bd_enc(f, 0, PN_LINE_BLE); CHECK_STR(phone_bind(*p), "OK"); return f; }
static void back(phone_t *p, bool ok) { phone_up(p); CHECK_ST(p, ok ? "pending" : "unbound"); if (ok) { REQUIRE(phone_resume(p)); CHECK_STR(phone_commit(p), "OK"); CHECK(pn_bound(p->f->c)); } else { CHECK(!bd_rec(p->f)); REQUIRE(phone_resume(p)); CHECK_STR(phone_commit(p), "NOT_BOUND"); CHECK_STR(phone_bind(p), "OK"); CHECK_STR(phone_commit(p), "OK"); } }

PN_TEST(ten_minutes_to_commit)
{
    phone_t *p; fake_t *f = half(&p); phone_run(f, 599000); CHECK_ST(p, "pending"); CHECK_STR(phone_commit(p), "OK"); bd_off(f);
    f = half(&p); phone_run(f, 601000); CHECK_ST(p, "unbound"); CHECK(!bd_rec(f)); CHECK_STR(phone_commit(p), "NOT_BOUND"); CHECK(!cJSON_HasObjectItem(phone_info(p), "bid")); CHECK_STR(phone_bind(p), "TOKEN_EXPIRED"); CHECK_STR(phone_bind(p), "OK"); bd_off(f);       /* 挑战数也放太久了：重读一次就好 */
    /* 又来一张合法的：重新计 10 分钟，上一张作废 */
    f = half(&p); uint8_t old[16]; memcpy(old, p->bind_id, 16); phone_run(f, 599000); CHECK_STR(phone_bind(p), "TOKEN_EXPIRED"); CHECK_ST(p, "pending"); CHECK_STR(phone_bind(p), "OK"); CHECK_STR(commit_id(p, old), "NOT_BOUND"); phone_run(f, 599000); CHECK_STR(phone_commit(p), "OK"); bd_off(f);
    /* 中间断了、钟被拨来拨去：从存好那一刻数，不看钟 */
    f = half(&p); phone_away(p); phone_run(f, 300000); fake_time(f, 2027, 3, 1, 8, 0); phone_run(f, 100000); fake_time(f, 2026, 1, 1, 8, 0); phone_run(f, 100000); back(p, true); bd_off(f);
}

PN_TEST(power_cut_before_commit)
{
    phone_t *p; fake_t *f = half(&p); phone_run(f, 300000); fake_power_cut(f, FAKE_CUT_TORN); CHECK(!pn_bound(f->c)); phone_run(f, 290000); back(p, true); bd_off(f);       /* 前后加起来不到 10 分钟 */
    f = half(&p); phone_run(f, 300000); fake_power_cut(f, FAKE_CUT_SYNCED); phone_run(f, 301000); back(p, false); bd_off(f);
    f = half(&p); f->epoch += 660000; fake_power_cut(f, FAKE_CUT_SYNCED); back(p, false); bd_off(f);                                                                       /* 关着机过了 11 分钟（docs/06 BIND-08） */
    /* 开机时没有钟：等一小会儿；手机来对时了就接着算，一直没有就当过期 */
    f = half(&p); f->epoch_ok = false; fake_power_cut(f, FAKE_CUT_SYNCED); phone_run(f, 3000); CHECK(bd_rec(f)); phone_up(p); CHECK_ST(p, "unbound"); phone_away(p); f->epoch_ok = true; pn_bus(f->c, PN_BUS_TIME_SET, 0, NULL); fake_settle(f); back(p, true); bd_off(f);
    f = half(&p); f->epoch_ok = false; fake_power_cut(f, FAKE_CUT_SYNCED); phone_run(f, 5100); back(p, false); bd_off(f);
    f = half(&p); f->epoch -= 86400000; fake_power_cut(f, FAKE_CUT_SYNCED); back(p, false); bd_off(f);                                                                     /* 钟退回到存之前：算不清 */
    f = half(&p); f->epoch -= 30000; fake_power_cut(f, FAKE_CUT_SYNCED); back(p, true); bd_off(f);                                                                         /* 只慢半分钟：两块钟本来就有误差 */
    /* 存的时候就没有钟：用令牌上的时间 */
    f = on(); f->epoch_ok = false; p = bd_enc(f, 0, PN_LINE_BLE); CHECK_STR(phone_bind(p), "OK"); CHECK(f->epoch_ok); CHECK(pn_le_get(bd_rec(f)->at, 8) > 1795673000); fake_power_cut(f, FAKE_CUT_SYNCED); back(p, true); bd_off(f);
    /* 刚提交，回话没到手机，断电：开机就是绑好的；手机再提交一次照样 OK（docs/06 BIND-08 第三次） */
    f = half(&p); CHECK_STR(phone_commit(p), "OK"); p->bound = false; fake_power_cut(f, FAKE_CUT_TORN); CHECK(pn_bound(f->c)); phone_up(p); CHECK_ST(p, "bound"); REQUIRE(phone_resume(p)); CHECK_STR(phone_commit(p), "OK"); CHECK_STR(phone_login(p), "ok"); bd_off(f);
}

/* 手机 A 存好了没提交就走开；B 来绑，绑得上；A 那半次作废（docs/06 BIND-23） */
PN_TEST(two_phones)
{
    phone_t *a; fake_t *f = half(&a); phone_away(a); phone_t *b = bd_enc(f, 1, PN_LINE_BLE); CHECK_STR(phone_bind(b), "OK"); CHECK_STR(phone_commit(b), "OK"); CHECK_STR(phone_login(b), "ok"); CHECK_MEM(bd_rec(f)->bind_id, b->bind_id, 16);
    phone_up(a); CHECK_ST(a, "bound"); CHECK(!hex_is(pn_js(phone_info(a), "bid", ""), a->bind_id, 16)); CHECK(!phone_resume(a)); CHECK(!phone_pair(a, true, -1)); CHECK_STR(a->why, "refused"); CHECK(pn_linked(f->c)); bd_off(f);
    /* A 还连着：提交时发现已经换成 B 的了。B 绑好，A 被请走 */
    f = half(&a); phone_run(f, GIVE_UP); b = bd_enc(f, 1, PN_LINE_BLE); CHECK_STR(phone_bind(b), "OK"); CHECK_STR(phone_commit(a), "NOT_BOUND"); CHECK(a->up); CHECK_STR(phone_commit(b), "OK"); phone_info(a); CHECK(!a->up); CHECK(!a->bonded); CHECK_INT(f->bond_keep[(f->n_bond_clear - 1) % 16], 1); CHECK_STR(phone_login(b), "ok"); bd_off(f);
    /* 两张令牌一起在验：先到的先存，后到的盖掉它；两份记录不会串 */
    f = on(); a = bd_enc(f, 0, PN_LINE_BLE); phone_run(f, GIVE_UP); b = bd_enc(f, 1, PN_LINE_BLE); f->lane[PN_LANE_CPU].hold = true; pn_token_t ta, tb; phone_token(a, PN_TOK_BIND, &ta); phone_token(b, PN_TOK_BIND, &tb); CHECK_STR(phone_bind_with(a, &ta, false), ""); CHECK_STR(phone_bind_with(b, &tb, false), "");
    f->lane[PN_LANE_CPU].hold = false; f->lane[PN_LANE_DATA].hold = true; phone_run(f, 500); CHECK_INT(a->n_evt + b->n_evt, 0); f->lane[PN_LANE_DATA].hold = false; phone_run(f, 500); CHECK_STR(pn_js(a->evt, "code", ""), "OK"); CHECK_STR(pn_js(b->evt, "code", ""), "OK"); CHECK_MEM(bd_rec(f)->bind_id, tb.bind_id, 16);
    CHECK_STR(commit_id(a, ta.bind_id), "NOT_BOUND"); CHECK_STR(commit_id(b, tb.bind_id), "OK"); bd_off(f);
    /* B 还在验，A 先提交了：B 的这张没用了 */
    f = half(&a); phone_run(f, GIVE_UP); b = bd_enc(f, 1, PN_LINE_BLE); f->lane[PN_LANE_CPU].hold = true; phone_token(b, PN_TOK_BIND, &tb); CHECK_STR(phone_bind_with(b, &tb, false), ""); CHECK_STR(phone_commit(a), "OK"); f->lane[PN_LANE_CPU].hold = false; phone_run(f, 500); CHECK_INT(b->n_evt, 0); phone_info(b); CHECK(!b->up); CHECK_MEM(bd_rec(f)->bind_id, a->bind_id, 16); CHECK_STR(phone_login(a), "ok"); bd_off(f);
}

/* ==================== 换手机、换密钥 ==================== */

PN_TEST(swap_phone)
{
    fake_t *f = on(); phone_t *a = bd_owner(f, 0, PN_LINE_BLE), *b = phone_new(f, 1, PN_LINE_BLE); PN_COPY(b->name, "小米 15"); b->platform = PNE_PLATFORM_ANDROID; uint8_t old[16], key[32]; memcpy(old, a->bind_id, 16); memcpy(key, bd_rec(f)->key, 32);
    phone_up(b); CHECK_ST(b, "bound"); CHECK(!phone_pair(b, true, -1)); CHECK(!f->pair_open); CHECK_INT(pn_ov(f->c), PN_OV_REJECT); fake_gesture(f, PN_G_RIGHT, 0);       /* 没开窗口：比数字的机会都没有 */
    CHECK_STR(phone_swap(b, a), "OK"); CHECK_STR(op(b), "swap"); CHECK(hex_is(pn_js(b->evt, "bid", ""), b->bind_id, 16)); CHECK(bd_mac(f, pn_js(b->evt, "mac", ""), "bind", b->bind_id, 16, NULL, 0));
    CHECK(memcmp(old, bd_rec(f)->bind_id, 16)); CHECK(memcmp(key, bd_rec(f)->key, 32)); CHECK_MEM(bd_rec(f)->pub, a->pub, 64); CHECK_STR(pn_ident(f->c)->phone, "小米 15"); CHECK_STR(pn_ident(f->c)->acct, "138****6688"); CHECK(!f->pair_open);
    phone_info(a); CHECK(!a->up); CHECK(!a->bonded); CHECK(!pn_linked(f->c)); CHECK_STR(phone_login(b), "ok"); CHECK_STR(phone_commit(b), "OK");       /* 不用再提交；提交了也不算错 */
    phone_run(f, 30000); phone_up(a); CHECK(!hex_is(pn_js(phone_info(a), "bid", ""), old, 16)); CHECK(!phone_resume(a)); CHECK(pn_linked(f->c)); CHECK_INT(f->n_bond_clear, 2);
    fake_reboot(f); CHECK_MEM(pn_ident(f->c)->bind_id, b->bind_id, 16); REQUIRE(phone_ready(b)); bd_off(f);
}

PN_TEST(swap_window)
{
    fake_t *f = on(); phone_t *a = bd_owner(f, 0, PN_LINE_BLE), *b = phone_new(f, 1, PN_LINE_BLE); memcpy(b->priv, a->priv, 32); memcpy(b->pub, a->pub, 64); memcpy(b->bind_id, a->bind_id, 16); pn_token_t t; char j[300], h[33], k[65]; memset(k, '5', 64); k[64] = 0;
    phone_up(b); phone_token(b, PN_TOK_SWAP, &t); CHECK_STR(phone_cmd_with(b, &t, false), "OK"); CHECK_STR(op(b), "swap"); CHECK(!cJSON_HasObjectItem(b->evt, "mac")); CHECK(f->pair_open); CHECK_INT(f->pair_conn, 1); CHECK(pn_linked(f->c));
    CHECK_STR(phone_cmd_with(b, &t, false), "TOKEN_REPLAY"); REQUIRE(phone_pair(b, true, 1));       /* 同一条命令不能用两次 */
    phone_token(b, PN_TOK_SWAP, &t); pn_hex(h, t.new_id, 16); PN_FMT(j, "{\"k\":\"%s\",\"nb\":\"%s\",\"pn\":\"B\"}", k, h); CHECK_STR(phone_write(b, PN_CH_BIND_REQ, j), "TOKEN_EXPIRED"); CHECK_STR(op(b), "swap");       /* 编号不是命令里那个 */
    CHECK_STR(phone_write(a, PN_CH_BIND_REQ, j), "TOKEN_EXPIRED");                                  /* 窗口是开给 1 号的 */
    CHECK_STR(phone_cmd_with(b, &t, false), "OK"); phone_run(f, 60100); CHECK_STR(phone_write(b, PN_CH_BIND_REQ, j), "TOKEN_EXPIRED"); CHECK(pn_linked(f->c)); CHECK_MEM(bd_rec(f)->bind_id, a->bind_id, 16);       /* 过了 60 秒 */
    phone_token(b, PN_TOK_SWAP, &t); phone_run(f, 301000); CHECK_STR(phone_cmd_with(b, &t, false), "TOKEN_EXPIRED"); phone_token(b, PN_TOK_SWAP, &t); memset(t.new_id, 0, 16); CHECK_STR(phone_cmd_with(b, &t, false), "SIG_BAD"); CHECK_STR(op(b), "swap");
    phone_token(b, PN_TOK_SWAP, &t); t.bind_id[3] ^= 1; CHECK_STR(phone_cmd_with(b, &t, false), "NOT_BOUND"); phone_token(b, PN_TOK_SWAP, &t); PN_COPY(t.device_id, "PSN-0000-0000"); CHECK_STR(phone_cmd_with(b, &t, false), "SIG_BAD");
    /* 窗口开着，人走了：换一个人连上来也是 1 号，不能接着用 */
    phone_token(b, PN_TOK_SWAP, &t); CHECK_STR(phone_cmd_with(b, &t, false), "OK"); phone_away(b); phone_up(b); CHECK(!pn_swap_open(f->c, &pn_bind_s(f->c)->cn[1])); phone_away(b);
    CHECK_STR(phone_unbind(a), "OK"); phone_run(f, 10000); bd_off(f);
}

PN_TEST(new_key_for_the_same_phone)
{
    fake_t *f = on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); uint8_t id[16], key[32]; memcpy(id, p->bind_id, 16); memcpy(key, p->bind_key, 32); int done = f->sv.n_pair_done, wake = f->sv.n_wake;
    CHECK_STR(phone_rekey(p), "OK"); CHECK_STR(op(p), "rekey"); CHECK(memcmp(id, p->bind_id, 16)); CHECK_MEM(bd_rec(f)->key, p->bind_key, 32); CHECK(!pn_linked(f->c)); CHECK(p->up); CHECK(p->bonded);       /* 蓝牙不用断，旧会话作废 */
    PHONE_ERR(p, "locate", NULL, "no_session"); CHECK_STR(phone_login(p), "ok"); CHECK_INT(f->sv.n_pair_done, done); CHECK_INT(f->sv.n_wake, wake); CHECK_INT(pn_page(f->c), PN_PG_HOME);       /* 悄悄换的，屏上不提 */
    memcpy(p->bind_key, key, 32); CHECK_STR(phone_login(p), "bad_sig"); bd_off(f);
}

/* ==================== 解绑命令 ==================== */

PN_TEST(unbind_command)
{
    phone_t *p; fake_t *f = half(&p); pn_token_t t; phone_token(p, PN_TOK_UNBIND, &t); CHECK_STR(phone_cmd_with(p, &t, false), "OK"); CHECK_STR(op(p), "unbind"); uint8_t bc[32]; memcpy(bc, t.bind_id, 16); memcpy(bc + 16, t.cmd_id, 16); CHECK(bd_mac(f, pn_js(p->evt, "mac", ""), "unbind", bc, 32, NULL, 0));
    CHECK(!bd_rec(f)); CHECK(!pn_wiping(f->c)); CHECK_ST(p, "unbound"); CHECK(!cJSON_HasObjectItem(phone_info(p), "ended"));       /* 还没绑成的，忘掉就行，不用清空 */
    CHECK_STR(phone_bind(p), "OK"); CHECK_STR(cmd(p, PN_TOK_SWAP, false), "NOT_BOUND"); CHECK_STR(phone_commit(p), "OK"); CHECK_STR(phone_login(p), "ok");
    CHECK_STR(phone_cmd_with(p, &t, false), "NOT_BOUND"); CHECK(pn_bound(f->c));                     /* 上一次绑定留下的解绑命令，对这一次没用 */
    f->sv.batt = 2; phone_token(p, PN_TOK_UNBIND, &t); CHECK_STR(phone_cmd_with(p, &t, false), "OK"); memcpy(bc, t.bind_id, 16); memcpy(bc + 16, t.cmd_id, 16); CHECK(hex_is(pn_js(p->evt, "bid", ""), t.bind_id, 16)); CHECK(bd_mac(f, pn_js(p->evt, "mac", ""), "unbind", bc, 32, NULL, 0)); CHECK(pn_wiping(f->c)); CHECK(!pn_bound(f->c));       /* 没电也能解绑 */
    CHECK_STR(cmd(p, PN_TOK_UNBIND, false), "NOT_BOUND"); CHECK_STR(phone_bind(p), "BUSY_BOUND"); phone_run(f, 10000); CHECK(!pn_wiping(f->c)); CHECK(!bd_rec(f)); bd_off(f);
}

/* 没加密也能写签名命令：不许拿它一直烧 CPU */
PN_TEST(forged_commands)
{
    fake_t *f = on(); phone_t *a = bd_owner(f, 0, PN_LINE_BLE), *x = phone_new(f, 1, PN_LINE_BLE); memcpy(x->bind_id, a->bind_id, 16); phone_up(x); g_nv = 0;       /* 绑定编号是明文，谁都读得到 */
    CHECK_STR(cmd(x, PN_TOK_UNBIND, false), "SIG_BAD"); CHECK_STR(cmd(x, PN_TOK_SWAP, false), "SIG_BAD"); CHECK(x->up); CHECK_STR(cmd(x, PN_TOK_REKEY, false), "SIG_BAD"); CHECK_STR(phone_write(x, PN_CH_SIGNED_CMD, "{}"), ""); CHECK(!x->up); CHECK_INT(g_nv, 3); CHECK_INT(f->last_close, 1);       /* 三次不对就请走；走之前再写的不理 */
    CHECK(pn_bound(f->c)); CHECK(pn_linked(f->c)); CHECK_STR(phone_write(x, PN_CH_SIGNED_CMD, "{}"), ""); phone_up(x); CHECK_STR(phone_write(x, PN_CH_SIGNED_CMD, "{\"t\":\"00\"}"), "SIG_BAD"); CHECK_INT(g_nv, 3); CHECK(a->up); bd_off(f);
}

PN_TEST(clock_from_the_token)
{
    fake_t *f = on(); f->epoch_ok = false; phone_t *p = bd_enc(f, 0, PN_LINE_BLE); CHECK_INT(pn_epoch(f->c), 0); int64_t phone_clock = f->epoch; CHECK_STR(phone_bind(p), "OK"); CHECK(pn_epoch(f->c) > 0); CHECK(phone_clock - pn_epoch(f->c) < 1000); CHECK_INT(bus_n(PN_BUS_TIME_SET, 0), 1);
    p->skew_ms = -3600000; CHECK_STR(phone_bind(p), "OK"); CHECK_INT(bus_n(PN_BUS_TIME_SET, 0), 1); p->skew_ms = 7200000; CHECK_STR(phone_bind(p), "OK"); CHECK_INT(bus_n(PN_BUS_TIME_SET, 0), 2); CHECK(f->epoch > phone_clock + 7100000);       /* 只往前对，不往回拨 */
    bd_off(f);
}

PN_TEST(power_off_in_the_middle)
{
    fake_t *f = on(); phone_t *p = bd_enc(f, 0, PN_LINE_BLE); f->lane[PN_LANE_CPU].hold = true; CHECK_STR(phone_bind(p), ""); pn_bus(f->c, PN_BUS_POWER_OFF, 0, NULL); fake_settle(f); f->lane[PN_LANE_CPU].hold = false; phone_run(f, 1000); CHECK_INT(p->n_evt, 0); CHECK(!bd_rec(f)); CHECK_STR(phone_bind(p), ""); CHECK_INT(f->adv, PN_ADV_OFF); CHECK(!f->pair_open); CHECK_QUIET(f); bd_off(f);
}

/* 手机名会上屏，也会进日程、录音的来源：去掉换行和控制符，太长按字截断 */
PN_TEST(odd_phone_names)
{
    fake_t *f = on(); phone_t *p = bd_enc(f, 0, PN_LINE_BLE); PN_COPY(p->name, "小明的\\n\\u0007手机\\t"); CHECK_STR(phone_bind(p), "OK"); CHECK_STR(bd_rec(f)->phone, "小明的手机");
    memset(p->name, 0, sizeof p->name); for (int i = 0; i + 3 < PN_S_NAME; i += 3) memcpy(p->name + i, "名", 3); CHECK_STR(phone_bind(p), "OK"); CHECK_INT(strlen(bd_rec(f)->phone) % 3, 0); CHECK(strlen(bd_rec(f)->phone) > PN_S_NAME - 5);
    p->name[0] = 0; CHECK_STR(phone_bind(p), "OK"); CHECK_STR(bd_rec(f)->phone, ""); bd_off(f);
}

/* 绑了解、解了绑，一百次：记录不多不少，没有东西还占着，内存也都还回来了 */
static int64_t g_live; static void *(*g_alloc)(void *, size_t); static void (*g_free)(void *, void *);
static void *cnt_alloc(void *ctx, size_t n) { void *p = g_alloc(ctx, n); g_live += p != NULL; return p; }
static void cnt_free(void *ctx, void *p) { g_live -= p != NULL; g_free(ctx, p); }
PN_TEST(a_hundred_times)
{
    fake_t *f = fake_new(NULL); g_alloc = f->port.alloc; g_free = f->port.free; f->port.alloc = cnt_alloc; f->port.free = cnt_free; bd_boot(f); phone_t *p = phone_new(f, 0, PN_LINE_BLE); int64_t live = 0; int kv = 0;
    for (int i = 0; i < 100; i++) {
        REQUIRE(phone_ready(p)); CHECK(pn_bound(f->c)); CHECK_STR(phone_unbind(p), "OK"); phone_run(f, 10000); CHECK(!pn_bound(f->c)); CHECK(!pn_wiping(f->c)); CHECK_INT(pn_bind_ctr(f->c), i + 1); CHECK_QUIET(f);
        if (i == 2) { live = g_live; kv = f->n_kv; }
        for (int k = 0; k < f->n_tx; k++) free(f->tx[k].d);
        f->n_tx = 0; phone_push_clear(p);
    }
    CHECK_INT(g_live, live); CHECK_INT(f->n_kv, kv); CHECK_INT(fake_fs_count(f, PN_VOL_DATA, ""), 0); CHECK_INT(f->open_files, 0); bd_off(f); CHECK_INT(g_live, 0);
}

PN_MAIN()
