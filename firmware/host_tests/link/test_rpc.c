/*
 * test_rpc.c —— 请求、重复请求、晚应答、推送确认（docs/02 第 3 节）。发件箱在 test_outbox.c。
 */
#include "lk.h"

/* ==================== 请求 ==================== */

static int g_runs; static int g_ret; static const char *g_field, *g_err; static char g_id[64]; static uint32_t g_tok[32]; static int g_ntok;
static int op_ret(pn_core_t *c, void *st, pn_rpc_t *r) { g_runs++; PN_COPY(g_id, pn_js(r->req, "id", "")); r->field = g_field; r->err = g_err; return g_ret; }
static int op_echo(pn_core_t *c, void *st, pn_rpc_t *r) { g_runs++; r->rsp = cJSON_CreateObject(); cJSON_AddNumberToObject(r->rsp, "n", g_runs); return PN_OK; }
static int op_later(pn_core_t *c, void *st, pn_rpc_t *r) { g_runs++; g_tok[g_ntok++ % 32] = r->token; return PN_RPC_LATER; }
static cJSON *num(const char *k, double v) { cJSON *o = cJSON_CreateObject(); cJSON_AddNumberToObject(o, k, v); return o; }
static fake_t *start(phone_t **p) { fake_t *f = lk_on(); *p = lk_in(f, 0, PN_LINE_BLE); g_runs = g_ntok = 0; g_ret = 0; g_field = g_err = NULL; return f; }
#define RAW(p, t) phone_text((p), PN_F_NEED_ACK, 0, (t), strlen(t))
static const char *said(phone_t *p, uint16_t seq) { const char *e; phone_answer(p, seq, NULL, &e); return e; }

PN_TEST(what_errors_look_like)
{
    phone_t *p; fake_t *f = start(&p);
    CHECK_STR(said(p, RAW(p, "{\"op\":\"locate\"")), "bad_json"); CHECK_STR(said(p, RAW(p, "[1]")), "bad_json"); CHECK_STR(said(p, RAW(p, "null")), "bad_json"); CHECK_STR(said(p, RAW(p, "{\"op\":\"locate\"}{}")), "bad_json");
    CHECK_STR(said(p, RAW(p, "{}")), "bad_field:op"); CHECK_STR(said(p, RAW(p, "{\"op\":5}")), "bad_field:op"); CHECK_STR(said(p, RAW(p, "{\"op\":\"LOCATE\"}")), "bad_op");
    PHONE_ERR(p, "locate", NULL, "not_supported");
    pn_rpc_on(f->c, PN_OP_LOCATE, op_ret, NULL);
    static const struct { int e; const char *w; } W[] = {
        { PN_E_ARG, "bad_field" }, { PN_E_NOTFOUND, "not_found" }, { PN_E_AGAIN, "busy" }, { PN_E_STATE, "busy" }, { PN_E_EXIST, "busy" }, { PN_E_NOSPACE, "no_space" }, { PN_E_UNSUPPORTED, "not_supported" },
        { PN_E_IO, "io" }, { PN_E_TOOBIG, "too_big" }, { PN_E_TIMEOUT, "timeout" }, { PN_E_CRC, "bad_hash" }, { PN_E_SIG, "bad_sig" }, { PN_E_CANCELLED, "cancelled" }, { PN_E_NOMEM, "internal" }, { PN_E_LINK, "internal" }, { 12345, "internal" },
    };
    for (size_t i = 0; i < PN_ARRAY_LEN(W); i++) { g_ret = W[i].e; PHONE_ERR(p, "locate", NULL, W[i].w); }
    g_ret = PN_E_ARG; g_field = "on"; PHONE_ERR(p, "locate", NULL, "bad_field:on"); g_ret = PN_E_STATE; g_err = PN_ERR_LOW_BATT; PHONE_ERR(p, "locate", NULL, "low_batt");
    g_ret = 0; g_err = g_field = NULL; PHONE_OK(p, "locate", NULL);
    const char *e; cJSON *d = phone_call(p, "locate", NULL, &e); CHECK(d == NULL);         /* 没有返回字段就不带 data */
    /* 手机说不用应答的：照办，不回话 */
    int n = g_runs, tx = f->n_tx; phone_text(p, 0, 0, "{\"op\":\"locate\",\"id\":\"x\"}", 24); CHECK_INT(g_runs, n + 1); CHECK_STR(g_id, "x"); CHECK_INT(f->n_tx, tx);
    lk_off(f);
}

PN_TEST(same_request_twice)
{
    phone_t *p; fake_t *f = start(&p); const char *e; cJSON *d;
    pn_rpc_on(f->c, PN_OP_LOCATE, op_echo, NULL);
    uint16_t a = phone_ask(p, "locate", "{\"on\":true}"); CHECK_INT(g_runs, 1); CHECK_INT(phone_answers(p, a), 1);
    phone_resend(p, a); phone_resend(p, a); CHECK_INT(g_runs, 1); CHECK_INT(phone_answers(p, a), 3);       /* 回的是旧应答，没有再办一遍 */
    CHECK(phone_answer(p, a, &d, &e)); CHECK_INT(pn_jn(d, "n", 0), 1); cJSON_Delete(d);
    /* 应答丢了，手机 3 秒后重问：一样只办一次 */
    p->lose_in = 1; PHONE_OK(p, "locate", "{\"on\":false}"); CHECK_INT(g_runs, 2);
    p->lose_out = 1; PHONE_OK(p, "locate", "{\"on\":false}"); CHECK_INT(g_runs, 3);        /* 请求丢了：重发的那次才办 */
    /* 同一个号、内容不同：是新的一条（手机那头重新数了） */
    phone_text(p, PN_F_NEED_ACK, a, "{\"op\":\"locate\"}", 15); CHECK_INT(g_runs, 4); CHECK(phone_answer(p, a, &d, &e)); CHECK_INT(pn_jn(d, "n", 0), 4); cJSON_Delete(d);
    /* 只记最近 32 条：第 33 条把最老的挤掉 */
    uint16_t first = phone_ask(p, "locate", NULL); int n = g_runs;
    for (int i = 0; i < 31; i++) phone_ask(p, "locate", NULL);
    CHECK_INT(g_runs, n + 31); phone_resend(p, first); CHECK_INT(g_runs, n + 31);
    phone_ask(p, "locate", NULL); phone_resend(p, first); CHECK_INT(g_runs, n + 33);
    /* 断线重连，手机从 1 重新数 */
    phone_away(p); REQUIRE(lk_enc(p)); CHECK_STR(phone_login(p), "ok"); n = g_runs; uint16_t s = phone_ask(p, "locate", NULL); CHECK(s < 10); CHECK_INT(g_runs, n + 1);
    /* 没断线，App 重新开场：一样从头记 */
    CHECK_STR(phone_login(p), "ok"); phone_text(p, PN_F_NEED_ACK, s, "{\"op\":\"locate\"}", 15); CHECK_INT(g_runs, n + 2);
    lk_off(f);
}

PN_TEST(answered_later)
{
    phone_t *p; fake_t *f = start(&p); const char *e; cJSON *d;
    pn_rpc_on(f->c, PN_OP_LOCATE, op_later, NULL);
    uint16_t a = phone_ask(p, "locate", NULL); CHECK_INT(g_runs, 1); CHECK_INT(phone_answers(p, a), 0);
    fake_run(f, 3000); phone_resend(p, a); fake_run(f, 3000); phone_resend(p, a); CHECK_INT(g_runs, 1); CHECK_INT(phone_answers(p, a), 0);       /* 还在办：不再办一遍，也不回错 */
    pn_rpc_finish(f->c, g_tok[0], PN_OK, num("v", 5)); CHECK_INT(phone_answers(p, a), 1); CHECK(phone_answer(p, a, &d, &e)); CHECK_STR(e, "ok"); CHECK_INT(pn_jn(d, "v", 0), 5); cJSON_Delete(d);
    phone_resend(p, a); CHECK_INT(phone_answers(p, a), 2); CHECK_INT(g_runs, 1);           /* 办完了再问，回旧的 */
    pn_rpc_finish(f->c, g_tok[0], PN_E_IO, num("v", 6)); CHECK_INT(phone_answers(p, a), 2);       /* 又 finish 一次：丢掉 */
    /* 满 10 秒替它回超时；之后才办完的丢掉 */
    a = phone_ask(p, "locate", NULL); fake_run(f, 9900); CHECK_INT(phone_answers(p, a), 0); fake_run(f, 200); CHECK_INT(phone_answers(p, a), 1); CHECK_STR(said(p, a), "timeout");
    pn_rpc_finish(f->c, g_tok[1], PN_OK, num("v", 7)); CHECK_INT(phone_answers(p, a), 1);
    /* 办的时候断了：连回来以后 finish 的是上一次连接的事 */
    a = phone_ask(p, "locate", NULL); phone_away(p); REQUIRE(lk_enc(p)); CHECK_STR(phone_login(p), "ok"); int tx = f->n_tx; pn_rpc_finish(f->c, g_tok[2], PN_OK, num("v", 8)); fake_run(f, 20000); CHECK_INT(f->n_tx, tx);
    pn_rpc_finish(f->c, 0, PN_OK, num("v", 9)); pn_rpc_finish(f->c, 999999, PN_OK, NULL); CHECK_INT(f->n_tx, tx);
    lk_off(f);
}

static int op_now(pn_core_t *c, void *st, pn_rpc_t *r) { pn_rpc_finish(c, r->token, g_ret, num("v", 1)); return PN_RPC_LATER; }
PN_TEST(finished_before_it_returned)
{
    phone_t *p; fake_t *f = start(&p); const char *e;
    pn_rpc_on(f->c, PN_OP_LOCATE, op_now, NULL);
    for (int i = 0; i < 40; i++) { cJSON *d = phone_call(p, "locate", NULL, &e); CHECK_STR(e, "ok"); CHECK_INT(pn_jn(d, "v", 0), 1); cJSON_Delete(d); }       /* 40 次：位子有还回来 */
    g_ret = PN_E_IO; PHONE_ERR(p, "locate", NULL, "io");
    lk_off(f);
}

PN_TEST(too_many_at_once)
{
    phone_t *p; fake_t *f = start(&p); uint16_t s[17];
    pn_rpc_on(f->c, PN_OP_LOCATE, op_later, NULL);
    for (int i = 0; i < 17; i++) s[i] = phone_ask(p, "locate", NULL);
    CHECK_INT(g_runs, 16); CHECK_STR(said(p, s[16]), "busy"); CHECK_INT(phone_answers(p, s[0]), 0);
    for (int i = 0; i < 16; i++) pn_rpc_finish(f->c, g_tok[i], i % 2 ? PN_OK : PN_E_NOTFOUND, NULL);
    for (int i = 0; i < 16; i++) CHECK_STR(said(p, s[i]), i % 2 ? "ok" : "not_found");
    s[0] = phone_ask(p, "locate", NULL); CHECK_INT(g_runs, 17); pn_rpc_finish(f->c, g_tok[16], PN_OK, NULL); CHECK_STR(said(p, s[0]), "ok");
    lk_off(f);
}

static int g_size; static int op_big(pn_core_t *c, void *st, pn_rpc_t *r) { char *t = malloc((size_t)g_size + 1); memset(t, 'a', (size_t)g_size); t[g_size] = 0; r->rsp = cJSON_CreateObject(); cJSON_AddStringToObject(r->rsp, "t", t); free(t); return PN_OK; }
PN_TEST(answer_too_long)
{
    phone_t *p; fake_t *f = start(&p); const char *e; const int wrap = (int)strlen("{\"ok\":true,\"data\":{\"t\":\"\"}}");
    pn_rpc_on(f->c, PN_OP_LOCATE, op_big, NULL);
    g_size = PN_LIM_CTL_MAX - wrap; cJSON *d = phone_call(p, "locate", NULL, &e); CHECK_STR(e, "ok"); CHECK_INT(strlen(pn_js(d, "t", "")), g_size); cJSON_Delete(d);
    g_size++; PHONE_ERR(p, "locate", NULL, "too_big"); g_size = 60000; PHONE_ERR(p, "locate", NULL, "too_big");       /* 不截断，也不是不回 */
    lk_off(f);
}

/* 应答排不下：丢掉，手机重问时回旧的 */
PN_TEST(answer_does_not_fit_the_queue)
{
    phone_t *p; fake_t *f = start(&p);
    pn_rpc_on(f->c, PN_OP_LOCATE, op_big, NULL); g_size = 8000; f->room = 0; uint16_t s[10];
    for (int i = 0; i < 10; i++) s[i] = phone_ask(p, "locate", NULL);
    f->room = 1000000; fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ROOM, .u.link = { .conn = 0 } });
    CHECK_INT(phone_answers(p, s[0]), 1); CHECK_INT(phone_answers(p, s[9]), 0); phone_resend(p, s[9]); CHECK_INT(phone_answers(p, s[9]), 1); CHECK_STR(said(p, s[9]), "ok");
    lk_off(f);
}

/* ==================== 推送 ==================== */

static int g_cb[64], g_cbn[64]; static void on_cb(pn_core_t *c, void *arg, int err) { int i = (int)(intptr_t)arg; g_cb[i] = err; g_cbn[i]++; }
static void cb_clear(void) { memset(g_cb, 0x7F, sizeof g_cb); memset(g_cbn, 0, sizeof g_cbn); }
#define ID(i) ((void *)(intptr_t)(i))

PN_TEST(push_and_ack)
{
    phone_t *p; fake_t *f = start(&p); cb_clear();
    CHECK_INT(lk_push(f, "rec_evt", PN_PUSH_ACK, on_cb, ID(1)), 0); CHECK_INT(g_cbn[1], 0); fake_settle(f); CHECK_INT(g_cbn[1], 1); CHECK_INT(g_cb[1], 0);
    p->ack = false; f->sv.n_trace = 0;
    CHECK_INT(lk_push(f, "rec_evt", PN_PUSH_ACK, on_cb, ID(2)), 0); fake_run(f, 2900); CHECK_INT(phone_push_at(p, "rec_evt", 1)->again, 0);
    fake_run(f, 200); CHECK_INT(phone_push_at(p, "rec_evt", 1)->again, 1); fake_run(f, 3000); CHECK_INT(phone_push_at(p, "rec_evt", 1)->again, 2); CHECK_INT(g_cbn[2], 0);       /* 同一个号，3 秒一次，再发两次 */
    fake_run(f, 2800); CHECK_INT(g_cbn[2], 0); fake_run(f, 200); CHECK_INT(g_cbn[2], 1); CHECK_INT(g_cb[2], PN_E_TIMEOUT); fake_run(f, 20000); CHECK_INT(phone_push_at(p, "rec_evt", 1)->again, 2); CHECK_INT(phone_push_n(p, "rec_evt"), 2);
    phone_ack(p, "rec_evt", 1, true); CHECK_INT(g_cbn[2], 1);                              /* 太迟了：已经当没送到 */
    CHECK_INT(lk_push(f, "rec_evt", PN_PUSH_ACK, on_cb, ID(3)), 0); fake_run(f, 4000); phone_ack(p, "rec_evt", 2, true); CHECK_INT(g_cb[3], 0); CHECK_INT(g_cbn[3], 1); phone_ack(p, "rec_evt", 2, true); CHECK_INT(g_cbn[3], 1);      /* 重发过的会应答两次 */
    CHECK_INT(lk_push(f, "rec_evt", PN_PUSH_ACK, on_cb, ID(4)), 0); phone_ack(p, "rec_evt", 3, false); CHECK_INT(g_cb[4], PN_E_STATE); CHECK_INT(g_cbn[4], 1);        /* 手机说不行 */
    CHECK_INT(lk_push(f, "rec_evt", PN_PUSH_ACK, on_cb, ID(5)), 0); phone_away(p); CHECK_INT(g_cb[5], PN_E_LINK); CHECK_INT(g_cbn[5], 1);
    CHECK_INT(lk_push(f, "rec_evt", PN_PUSH_ACK, on_cb, ID(6)), PN_E_LINK); CHECK_INT(lk_push(f, "poke", 0, on_cb, ID(6)), PN_E_LINK); fake_run(f, 20000); CHECK_INT(g_cbn[6], 0);      /* 马上说没连着，就不再另外叫 */
    lk_off(f);
}

PN_TEST(push_lost_on_the_way)
{
    phone_t *p; fake_t *f = start(&p); cb_clear();
    p->lose_in = 1; CHECK_INT(lk_push(f, "rec_evt", PN_PUSH_ACK, on_cb, ID(1)), 0); CHECK_INT(phone_push_n(p, "rec_evt"), 0); fake_run(f, 3100); CHECK_INT(phone_push_n(p, "rec_evt"), 1); CHECK_INT(g_cb[1], 0);       /* 推送丢了 */
    p->lose_out = 1; CHECK_INT(lk_push(f, "rec_evt", PN_PUSH_ACK, on_cb, ID(2)), 0); fake_run(f, 3100); CHECK_INT(phone_push_n(p, "rec_evt"), 2); CHECK_INT(phone_push_at(p, "rec_evt", 1)->again, 1); CHECK_INT(g_cb[2], 0);      /* 确认丢了：手机认得是同一条 */
    p->ack_ms = 800; CHECK_INT(lk_push(f, "rec_evt", PN_PUSH_ACK, on_cb, ID(3)), 0); phone_run(f, 700); CHECK_INT(g_cbn[3], 0); phone_run(f, 200); CHECK_INT(g_cbn[3], 1); CHECK_INT(phone_push_at(p, "rec_evt", 2)->again, 0);
    lk_off(f);
}

PN_TEST(push_without_ack)
{
    phone_t *p; fake_t *f = start(&p); cb_clear();
    CHECK_INT(lk_push(f, "poke", 0, on_cb, ID(1)), 0); CHECK_INT(g_cbn[1], 0); fake_settle(f); CHECK_INT(g_cbn[1], 1); CHECK_INT(g_cb[1], 0);       /* 发出去就算，也不会在 pn_push 里面就叫 */
    CHECK(!phone_push_at(p, "poke", 0)->need_ack);
    f->room = 0; CHECK_INT(lk_push(f, "poke", 0, on_cb, ID(2)), 0); fake_run(f, 30000); CHECK_INT(g_cbn[2], 0); f->room = 100; fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ROOM, .u.link = { .conn = 0 } }); CHECK_INT(g_cbn[2], 1); CHECK_INT(phone_push_n(p, "poke"), 2);
    /* 线路堵着的时候不算手机没应答：排了 30 秒才交出去，3 秒从那时算 */
    f->room = 0; CHECK_INT(lk_push(f, "rec_evt", PN_PUSH_ACK, on_cb, ID(3)), 0); fake_run(f, 30000); CHECK_INT(g_cbn[3], 0); f->room = 100; fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ROOM, .u.link = { .conn = 0 } }); CHECK_INT(g_cbn[3], 1); CHECK_INT(g_cb[3], 0); CHECK_INT(phone_push_at(p, "rec_evt", 0)->again, 0);
    char *big = malloc(9001); memset(big, 'a', 9000); big[9000] = 0; cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "type", "poke"); cJSON_AddStringToObject(o, "t", big); free(big); CHECK_INT(pn_push(f->c, o, 0, NULL, NULL), PN_E_TOOBIG);
    CHECK_INT(pn_push(f->c, NULL, 0, NULL, NULL), PN_E_NOMEM); CHECK_INT(pn_push(f->c, cJSON_CreateObject(), 0, NULL, NULL), PN_E_NOMEM);
    lk_off(f);
}

static void push_again(pn_core_t *c, void *arg, int err) { int i = (int)(intptr_t)arg; g_cbn[i]++; if (i < 40) { cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "type", "rec_evt"); pn_push(c, o, PN_PUSH_ACK, push_again, ID(i + 1)); } }
PN_TEST(many_pushes)
{
    phone_t *p; fake_t *f = start(&p); cb_clear();
    p->ack = false; for (int i = 0; i < 20; i++) CHECK_INT(lk_push(f, "rec_evt", PN_PUSH_ACK, on_cb, ID(i)), i < 16 ? 0 : PN_E_AGAIN);       /* 同时最多等 16 条 */
    for (int i = 15; i >= 0; i--) phone_ack(p, "rec_evt", i, true);                        /* 倒着回也认得清是哪一条 */
    for (int i = 0; i < 16; i++) { CHECK_INT(g_cbn[i], 1); CHECK_INT(g_cb[i], 0); }
    p->ack = true; cb_clear(); cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "type", "rec_evt"); pn_push(f->c, o, PN_PUSH_ACK, push_again, ID(1)); fake_settle(f); CHECK_INT(g_cbn[40], 1);       /* 在回调里接着推 */
    lk_off(f);
}

/* 消息号 1–65535 循环，跳过 0。手机只记最近 32 个号：一条迟迟没确认的还可能重发，新号不许把它挤出去 */
PN_TEST(sequence_numbers)
{
    phone_t *p; fake_t *f = start(&p); int zero = 0; uint16_t last = 0; bool wrapped = false;
    for (int i = 0; i < 66000; i++) {
        lk_push(f, "rec_evt", PN_PUSH_ACK, NULL, NULL); fake_settle(f);
        for (int k = 0; k < p->n_push; k++) { uint16_t s = p->push[k].seq; zero += !s; if (s < last) wrapped = true; last = s; }
        phone_push_clear(p);
        for (int k = 0; k < f->n_tx; k++) free(f->tx[k].d);
        f->n_tx = 0;
    }
    CHECK_INT(zero, 0); CHECK(wrapped);
    p->ack = false; int ok = 0; CHECK_INT(lk_push(f, "rec_evt", PN_PUSH_ACK, NULL, NULL), 0);       /* 这一条一直不确认 */
    for (int i = 0; i < 60; i++) { int r = lk_push(f, "rec_mark", PN_PUSH_ACK, NULL, NULL); ok += !r; if (!r) { CHECK_INT(phone_push_n(p, "rec_mark"), i + 1); phone_ack(p, "rec_mark", -1, true); } }
    CHECK(ok >= 25); CHECK(ok < 32);
    fake_run(f, 3100); CHECK_INT(phone_push_at(p, "rec_evt", 0)->again, 1); CHECK_INT(phone_push_n(p, "rec_evt"), 1);       /* 重发的手机还认得 */
    lk_off(f);
}

PN_TEST(op_done)
{
    phone_t *p; fake_t *f = start(&p); uint32_t a = pn_op_new(f->c), b = pn_op_new(f->c); CHECK(a && b && a != b); CHECK(a < 0x80000000u);
    pn_op_done(f->c, a, PN_OP_WIFI_SCAN, PN_OK, NULL); pn_op_done(f->c, b, PN_OP_USB_DRIVE, PN_E_IO, "录音盘还有文件没关好");
    const cJSON *d = phone_push(p, "op_done", 0); CHECK_INT(pn_jn(d, "op_id", 0), a); CHECK_STR(pn_js(d, "op", ""), "wifi_scan"); CHECK(pn_jb(d, "ok", false)); CHECK(!cJSON_HasObjectItem(d, "err")); CHECK(!cJSON_HasObjectItem(d, "text"));
    d = phone_push(p, "op_done", 1); CHECK_INT(pn_jn(d, "op_id", 0), b); CHECK(!pn_jb(d, "ok", true)); CHECK_STR(pn_js(d, "err", ""), "io"); CHECK_STR(pn_js(d, "text", ""), "录音盘还有文件没关好"); CHECK(phone_push_at(p, "op_done", 1)->need_ack);
    phone_away(p); pn_op_done(f->c, a, PN_OP_WIFI_SCAN, PN_OK, NULL); CHECK_INT(phone_push_n(p, "op_done"), 2);      /* 手机不在：记一行日志就算了 */
    uint32_t x = pn_op_new(f->c); fake_reboot(f); uint32_t y = pn_op_new(f->c); CHECK(y > x + 1000 || y + 1000 < x);       /* 重启以后不从 1 数：App 不会把旧结果当成新的 */
    lk_off(f);
}

/* 清空：旧应答、等确认的都不留；手机重问得到的不能是上一个人的东西 */
PN_TEST(wipe_forgets_answers)
{
    phone_t *p; fake_t *f = start(&p); cb_clear(); pn_rpc_on(f->c, PN_OP_LOCATE, op_echo, NULL); pn_rpc_on(f->c, PN_OP_REC_LIST, op_later, NULL);
    uint16_t a = phone_ask(p, "locate", NULL), b = phone_ask(p, "rec_list", "{}"); p->ack = false; lk_push(f, "rec_evt", PN_PUSH_ACK, on_cb, ID(1)); int n = g_runs;
    pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); CHECK_INT(g_cbn[1], 1); CHECK(g_cb[1] != 0); CHECK(pn_next_due(f->c) > f->now + 8000);
    phone_resend(p, a); CHECK_INT(g_runs, n + 1); pn_rpc_finish(f->c, g_tok[0], PN_OK, num("v", 1)); CHECK_INT(phone_answers(p, b), 0); fake_run(f, 30000); CHECK_INT(phone_answers(p, b), 0);
    lk_off(f);
}

PN_MAIN()
