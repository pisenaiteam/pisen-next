/*
 * test_session.c —— hello、auth 的每一步，谁在什么时候能做什么（docs/02 第 4、9、12 节）。
 */
#include "lk.h"

/* 一步一步开场，每一步都能自己改坏。返回 auth 的 data */
static const char *hello(phone_t *p, int proto, const char *platform)
{
    const char *e; char t[200], h[33]; static char keep[64];
    pn_hex(h, p->n_app, 16); PN_FMT(t, "{\"n_app\":\"%s\",\"proto\":%d,\"app_ver\":\"1.0.0\",\"platform\":\"%s\",\"phone_name\":\"测试机\"}", h, proto, platform);
    cJSON *r = phone_call(p, "hello", t, &e); PN_COPY(keep, e);
    if (r) { pn_unhex(p->n_clip, 16, pn_js(r, "n_clip", "")); PN_COPY(p->why, pn_js(r, "st", "")); }
    cJSON_Delete(r);
    return keep;
}
static void auth_text(phone_t *p, bool bad, char t[100])
{
    uint8_t m[32]; char h[65];
    pn_sess_mac(&p->f->port, p->bind_key, "app", p->n_clip, p->n_app, p->bind_id, m); if (bad) m[31] ^= 1;
    pn_hex(h, m, 32); pn_fmt(t, 100, "{\"mac\":\"%s\"}", h);
}
static const char *auth(phone_t *p, bool bad, cJSON **data) { const char *e; char t[100]; auth_text(p, bad, t); cJSON *r = phone_call(p, "auth", t, &e); if (data) *data = r; else cJSON_Delete(r); return e; }

PN_TEST(step_by_step)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); cJSON *d; uint8_t first[16], want[32], got[32];
    fake_cap(f, PN_CAP_LAN, true); fake_cap(f, PN_CAP_SD, true);
    f->sv.cal_rev = 11; f->sv.todo_rev = 12; f->sv.badge_rev = 13; f->sv.set.rev = 14; f->sv.call.rev = 15;
    REQUIRE(lk_enc(p));
    PHONE_ERR(p, "state_get", NULL, "no_session"); PHONE_ERR(p, "bu_cun_zai", NULL, "no_session");      /* 没开场：连有没有这个操作都不说 */
    CHECK_STR(auth(p, false, NULL), "no_session");
    CHECK_STR(hello(p, 1, "ios"), "ok"); CHECK_STR(p->why, "bound"); memcpy(first, p->n_clip, 16);
    CHECK(!pn_linked(f->c)); CHECK_INT(pn_link_platform(f->c), 0);
    CHECK_INT(pn_sess_platform(f->c, 0), PNE_PLATFORM_IOS);                              /* 绑定时要知道是什么手机，那时还没 auth */
    PHONE_ERR(p, "state_get", NULL, "no_session");
    CHECK_STR(hello(p, 1, "android"), "ok"); CHECK(memcmp(first, p->n_clip, 16));         /* 每次都换新的随机数 */
    CHECK_STR(auth(p, false, &d), "ok");
    pn_sess_mac(&f->port, p->bind_key, "clip", p->n_app, p->n_clip, p->bind_id, want); CHECK(pn_unhex(got, 32, pn_js(d, "mac", ""))); CHECK_MEM(got, want, 32);
    CHECK_INT(pn_jn(d, "boot_id", 0), 7); CHECK(pn_jb(d, "time_ok", false));
    const cJSON *rev = cJSON_GetObjectItem(d, "revs"), *caps = cJSON_GetObjectItem(d, "caps"), *i; int n = 0;
    CHECK_INT(pn_jn(rev, "cal", 0), 11); CHECK_INT(pn_jn(rev, "todo", 0), 12); CHECK_INT(pn_jn(rev, "badge", 0), 13); CHECK_INT(pn_jn(rev, "set", 0), 14); CHECK_INT(pn_jn(rev, "call", 0), 15);
    cJSON_ArrayForEach(i, caps) n += !strcmp(i->valuestring, PN_CAP_NAMES[PN_CAP_LAN]) || !strcmp(i->valuestring, PN_CAP_NAMES[PN_CAP_SD]);
    CHECK_INT(n, 2); CHECK_INT(cJSON_GetArraySize(caps), __builtin_popcount(pn_caps(f->c)));
    cJSON_Delete(d);
    CHECK(pn_linked(f->c)); CHECK_INT(pn_link_platform(f->c), PNE_PLATFORM_ANDROID); CHECK_INT(bus_n(PN_BUS_SESSION, 1), 1);
    uint8_t a[16], b[16]; CHECK(pn_session_nonces(f->c, a, b)); CHECK_MEM(a, p->n_app, 16); CHECK_MEM(b, p->n_clip, 16);
    PHONE_ERR(p, "bu_cun_zai", NULL, "bad_op");
    /* 认出来以后再 auth 一次：还是成的，不算新会话 */
    CHECK_STR(auth(p, false, NULL), "ok"); CHECK_INT(bus_n(PN_BUS_SESSION, 1), 1);
    /* App 被系统杀掉又起来：连接没断，从 hello 重来。旧会话当场作废 */
    CHECK_STR(hello(p, 1, "ios"), "ok"); CHECK(!pn_linked(f->c)); CHECK_INT(bus_n(PN_BUS_SESSION, 0), 1); CHECK(!pn_session_nonces(f->c, a, b));
    PHONE_ERR(p, "state_get", NULL, "no_session");
    CHECK_STR(auth(p, false, NULL), "ok"); CHECK_INT(bus_n(PN_BUS_SESSION, 1), 2);
    f->epoch_ok = false; CHECK_STR(auth(p, false, &d), "ok"); CHECK(!pn_jb(d, "time_ok", true)); cJSON_Delete(d);      /* 没对过时：手机看到就会来对 */
    lk_off(f);
}

PN_TEST(hello_bad_fields)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); REQUIRE(lk_enc(p));
    PHONE_ERR(p, "hello", NULL, "bad_field:n_app"); PHONE_ERR(p, "hello", "{\"n_app\":\"00\",\"proto\":1,\"app_ver\":\"1\",\"platform\":\"ios\",\"phone_name\":\"x\"}", "bad_field:n_app");
    PHONE_ERR(p, "hello", "{\"n_app\":\"00112233445566778899aabbccddeeff\",\"proto\":\"1\",\"app_ver\":\"1\",\"platform\":\"ios\",\"phone_name\":\"x\"}", "bad_field:proto");
    CHECK_STR(hello(p, 1, "ios"), "ok"); PHONE_ERR(p, "auth", NULL, "bad_field:mac"); PHONE_ERR(p, "auth", "{\"mac\":\"zz\"}", "bad_field:mac");
    CHECK_STR(auth(p, false, NULL), "ok");                                                /* 写错字段不算认不出来 */
    lk_off(f);
}

PN_TEST(three_strikes)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); REQUIRE(lk_enc(p));
    f->sv.n_trace = 0;
    CHECK_STR(hello(p, 1, "ios"), "ok"); CHECK_STR(auth(p, true, NULL), "bad_sig"); CHECK_STR(auth(p, true, NULL), "bad_sig"); CHECK_STR(auth(p, false, NULL), "ok");      /* 对了一次，前面的不算 */
    CHECK_STR(auth(p, true, NULL), "bad_sig"); CHECK_STR(auth(p, true, NULL), "bad_sig"); CHECK_INT(fake_trace_n(f, PN_T_LINK_AUTH_FAIL), 0); CHECK_INT(f->n_close, 0);
    CHECK_STR(hello(p, 1, "ios"), "ok");                                                  /* 重新 hello 也躲不掉：还是同一条连接 */
    CHECK_STR(auth(p, true, NULL), "bad_sig"); CHECK_INT(fake_trace_n(f, PN_T_LINK_AUTH_FAIL), 1);
    CHECK_INT(f->n_close, 0); fake_run(f, 300); CHECK_INT(f->n_close, 1); CHECK(!pn_conn(f->c, 0)->up);       /* 先把 bad_sig 发出去，再断 */
    CHECK(lk_enc(p)); CHECK_STR(phone_login(p), "ok");
    lk_off(f);
}

/* 截下来的旧 auth 再发一遍：随机数换过了，没有用 */
PN_TEST(old_auth_cannot_be_replayed)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); char old[100]; REQUIRE(lk_enc(p));
    CHECK_STR(hello(p, 1, "ios"), "ok"); auth_text(p, false, old); PHONE_OK(p, "auth", old);
    phone_away(p); REQUIRE(lk_enc(p)); CHECK_STR(hello(p, 1, "ios"), "ok"); PHONE_ERR(p, "auth", old, "bad_sig");
    /* 背夹的证明也不能拿回来当手机的用 */
    uint8_t m[32]; char h[65], t[100]; pn_sess_mac(&f->port, p->bind_key, "clip", p->n_app, p->n_clip, p->bind_id, m); pn_hex(h, m, 32); PN_FMT(t, "{\"mac\":\"%s\"}", h); PHONE_ERR(p, "auth", t, "bad_sig");
    CHECK(!pn_linked(f->c));
    lk_off(f);
}

PN_TEST(not_bound_yet)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); uint8_t id[16]; memcpy(id, f->sv.ident.bind_id, 16); REQUIRE(lk_enc(p));
    f->sv.bound = false; CHECK_STR(hello(p, 1, "ios"), "ok"); CHECK_STR(p->why, "pending"); CHECK_STR(auth(p, false, NULL), "not_bound");      /* 有编号没提交 */
    memset(f->sv.ident.bind_id, 0, 16); CHECK_STR(hello(p, 1, "ios"), "ok"); CHECK_STR(p->why, "unbound"); CHECK_STR(auth(p, false, NULL), "not_bound");
    memcpy(f->sv.ident.bind_id, id, 16); f->sv.bound = true; f->sv.wiping = true; CHECK_STR(hello(p, 1, "ios"), "ok"); CHECK_STR(p->why, "unbinding"); CHECK_STR(auth(p, false, NULL), "not_bound");
    f->sv.wiping = false; CHECK_STR(auth(p, false, NULL), "ok"); CHECK_INT(f->n_close, 0);
    lk_off(f);
}

/* 版本对不上：只让它升级 */
PN_TEST(protocol_too_old_or_new)
{
    for (int v = 0; v <= 2; v += 2) {
        fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); REQUIRE(lk_enc(p));
        CHECK_STR(hello(p, v, "ios"), "ok"); CHECK_STR(auth(p, false, NULL), "denied"); CHECK(!pn_linked(f->c));
        PHONE_ERR(p, "state_get", NULL, "not_supported"); PHONE_ERR(p, "ota_end", "{}", "not_supported");       /* 放行了，只是这里没有人接 */
        PHONE_ERR(p, "rec_list", "{}", "denied"); PHONE_ERR(p, "settings_get", NULL, "denied"); PHONE_ERR(p, "lan_open", NULL, "denied"); PHONE_ERR(p, "bu_cun_zai", NULL, "bad_op");
        CHECK_INT(lk_push(f, "ota_evt", 0, NULL, NULL), 0); CHECK_INT(phone_push_n(p, "ota_evt"), 1); CHECK_INT(lk_push(f, "state", 0, NULL, NULL), PN_E_LINK);       /* 升级的进度给它，别的不给 */
        uint8_t fr[20] = { PN_MAGIC_FILE, 1, 0, 7 }; CHECK_INT(pn_bulk_send(f->c, fr, 20), 0); CHECK_INT(p->n_bulk, 1);
        CHECK_STR(hello(p, 1, "ios"), "ok"); CHECK_STR(auth(p, false, NULL), "ok");          /* 升完级换成对的版本 */
        lk_off(f);
    }
}

/* 手机换了一条连接：会话跟着搬，旧的那条断开。没认出来的连接碰不到正在用的会话 */
PN_TEST(one_session_at_a_time)
{
    fake_t *f = lk_on(); phone_t *p = lk_in(f, 0, PN_LINE_BLE), *q = lk_phone(f, 1, PN_LINE_BLE);
    REQUIRE(lk_enc(q)); PHONE_ERR(q, "state_get", NULL, "no_session"); CHECK_STR(hello(q, 1, "ios"), "ok"); CHECK_STR(auth(q, true, NULL), "bad_sig");
    CHECK_INT(pn_sess_conn(f->c), 0); PHONE_ERR(p, "state_get", NULL, "not_supported");
    CHECK_INT(lk_push(f, "poke", 0, NULL, NULL), 0); CHECK_INT(phone_push_n(p, "poke"), 1); CHECK_INT(phone_push_n(q, "poke"), 0);
    CHECK_STR(auth(q, false, NULL), "ok"); CHECK_INT(pn_sess_conn(f->c), 1); CHECK_INT(f->last_close, 0); CHECK(!pn_conn(f->c, 0)->up); CHECK(pn_conn(f->c, 1)->up);
    CHECK(pn_linked(f->c)); CHECK_INT(bus_n(PN_BUS_SESSION, 0), 1); CHECK_INT(bus_n(PN_BUS_SESSION, 1), 2); CHECK(bus_at(PN_BUS_SESSION, 1) > bus_at(PN_BUS_SESSION, 0));      /* 先断后连，别人才不会搞反 */
    pn_link_kick(f->c, "测试"); fake_settle(f); CHECK(!pn_linked(f->c)); pn_link_kick(f->c, "没连着"); CHECK_INT(f->n_close, 2);
    lk_off(f);
}

/* ==================== 产线会话 ==================== */

PN_TEST(factory_session)
{
    fake_t *f = lk_on(); phone_t *u = phone_new(f, 3, PN_LINE_USB); phone_up(u);
    PHONE_ERR(u, "fac_info", NULL, "denied");
    phone_usb(u); CHECK(!pn_usb_session(f->c)); PHONE_ERR(u, "fac_info", NULL, "denied"); CHECK_INT(bus_n(PN_BUS_USB_SESSION, 1), 0);      /* bind 没说没锁定，就当锁着 */
    pn_conn_usb_ok(f->c, true); phone_usb(u); CHECK(pn_usb_session(f->c)); CHECK_INT(bus_n(PN_BUS_USB_SESSION, 1), 1);
    PHONE_ERR(u, "fac_info", NULL, "not_supported"); PHONE_ERR(u, "bu_cun_zai", NULL, "bad_op"); PHONE_ERR(u, "rec_list", "{}", "denied"); PHONE_ERR(u, "hello", NULL, "denied");
    CHECK(!pn_linked(f->c));                                                              /* 产线会话不是手机会话 */
    phone_usb(u); CHECK_INT(bus_n(PN_BUS_USB_SESSION, 1), 1);                             /* 工具重开，再说一次：不算新的 */
    phone_t *p = lk_in(f, 0, PN_LINE_BLE); CHECK(pn_usb_session(f->c)); CHECK(pn_linked(f->c));
    /* 一条推送两边都要的：手机那边要确认，USB 只是抄送 */
    CHECK_INT(lk_push(f, "diag_done", PN_PUSH_ACK, NULL, NULL), 0); CHECK_INT(phone_push_n(p, "diag_done"), 1); CHECK_INT(phone_push_n(u, "diag_done"), 1); CHECK(phone_push_at(p, "diag_done", 0)->need_ack); CHECK(!phone_push_at(u, "diag_done", 0)->need_ack);
    CHECK_INT(lk_push(f, "rec_evt", PN_PUSH_ACK, NULL, NULL), 0); CHECK_INT(phone_push_n(u, "rec_evt"), 0);
    phone_away(p); CHECK_INT(lk_push(f, "diag_done", PN_PUSH_ACK, NULL, NULL), 0); CHECK_INT(phone_push_n(u, "diag_done"), 2); CHECK(phone_push_at(u, "diag_done", 1)->need_ack);      /* 只有它在，就由它确认 */
    CHECK_INT(lk_push(f, "state", 0, NULL, NULL), PN_E_LINK);
    pn_conn_usb_ok(f->c, false); fake_settle(f); CHECK(!pn_usb_session(f->c)); CHECK_INT(bus_n(PN_BUS_USB_SESSION, 0), 1); PHONE_ERR(u, "fac_info", NULL, "denied");      /* 锁定了 */
    pn_conn_usb_ok(f->c, true); phone_usb(u); CHECK(pn_usb_session(f->c)); phone_away(u); CHECK(!pn_usb_session(f->c));
    lk_off(f);
}

/* USB 上也能当手机用：配过对、开过场，就和蓝牙一样 */
PN_TEST(phone_over_usb)
{
    fake_t *f = lk_on(); phone_t *u = lk_in(f, 3, PN_LINE_USB); CHECK(pn_linked(f->c)); CHECK_INT(pn_sess_conn(f->c), 3);
    PHONE_ERR(u, "rec_list", "{}", "not_supported"); PHONE_ERR(u, "fac_info", NULL, "denied");
    phone_away(u); CHECK(!pn_linked(f->c)); CHECK(u->bonded); phone_up(u); CHECK(phone_resume(u)); CHECK_STR(phone_login(u), "ok");
    lk_off(f);
}

/* 传输编号是谁要的，后面的进度、文件就发给谁 */
static int begin_9(pn_core_t *c, void *st, pn_rpc_t *r) { r->rsp = cJSON_CreateObject(); cJSON_AddNumberToObject(r->rsp, "xfer", (double)(intptr_t)st); return PN_OK; }
PN_TEST(transfers_go_back_to_who_asked)
{
    fake_t *f = lk_on(); phone_t *p = lk_in(f, 0, PN_LINE_BLE), *u = phone_new(f, 3, PN_LINE_USB); phone_up(u); pn_conn_usb_ok(f->c, true); phone_usb(u);
    pn_rpc_on(f->c, PN_OP_FAC_SHOT, begin_9, (void *)9); pn_rpc_on(f->c, PN_OP_REC_GET, begin_9, (void *)10);
    PHONE_OK(u, "fac_shot", NULL); PHONE_OK(p, "rec_get", "{\"id\":\"r1\"}");
    uint8_t fr[20] = { PN_MAGIC_FILE, 1, 0, 9 }; CHECK_INT(pn_bulk_send(f->c, fr, 20), 0); CHECK_INT(u->n_bulk, 1); CHECK_INT(p->n_bulk, 0);
    fr[3] = 10; CHECK_INT(pn_bulk_send(f->c, fr, 20), 0); CHECK_INT(u->n_bulk, 1); CHECK_INT(p->n_bulk, 1);
    cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "type", "xfer_end"); cJSON_AddNumberToObject(o, "xfer", 9); CHECK_INT(pn_push(f->c, o, 0, NULL, NULL), 0);
    CHECK_INT(phone_push_n(u, "xfer_end"), 1); CHECK_INT(phone_push_n(p, "xfer_end"), 0);
    pn_rpc_on(f->c, PN_OP_PLAY_BEGIN, begin_9, (void *)9); PHONE_OK(p, "play_begin", "{\"play_id\":9,\"kind\":\"ai\"}");        /* 放音的编号是另一回事，不许把 9 号改成手机的 */
    fr[3] = 9; CHECK_INT(pn_bulk_send(f->c, fr, 20), 0); CHECK_INT(u->n_bulk, 2);
    PHONE_OK(p, "rec_get", "{\"id\":\"r1\"}");
    phone_away(u); CHECK_INT(pn_bulk_send(f->c, fr, 20), 0); CHECK_INT(p->n_bulk, 2);      /* 工具走了，编号以后会被手机用到 */
    /* 死机转储：USB 上靠 file_open 取 */
    phone_up(u); phone_usb(u); PHONE_ERR(u, "file_open", "{\"src\":\"crash\"}", "not_supported"); PHONE_ERR(u, "file_open", "{\"src\":\"rec\",\"id\":\"a\"}", "denied"); PHONE_ERR(u, "xfer_ack", "{\"xfer\":9,\"off\":0}", "not_supported"); PHONE_ERR(u, "xfer_abort", "{\"xfer\":9}", "not_supported");
    lk_off(f);
}

/* ==================== 每个操作在每种处境下该不该放行 ==================== */

/* 期望值照文档另写一遍，不去看 pn_sess_gate 怎么算的 */
enum { W_PLAIN, W_ENC, W_HELLO, W_IN, W_OLD, W_USB, W_FACTORY, W_USB_IN, W_N };
static const char *want(int w, int op)
{
    const char *n = PN_OPS[op].name; pn_stage_t g = PN_OPS[op].stage; bool enc = w != W_PLAIN && w != W_USB && w != W_FACTORY;
    if (g == PN_STAGE_OPEN) return enc ? NULL : "denied";                                 /* hello、auth 要先加密 */
    switch (w) {
    case W_PLAIN: case W_ENC: case W_HELLO: return "no_session";
    case W_IN: case W_USB_IN: return g == PN_STAGE_USB ? "denied" : NULL;
    case W_OLD: return !strncmp(n, "ota_", 4) || !strcmp(n, "state_get") ? NULL : "denied";
    case W_USB: return g == PN_STAGE_SESSION ? "no_session" : "denied";
    default: return g != PN_STAGE_SESSION || !strcmp(n, "xfer_ack") || !strcmp(n, "xfer_abort") ? NULL : "denied";
    }
}
PN_TEST(who_may_do_what)
{
    static const char *const NAME[] = { "蓝牙没加密", "加密了没开场", "只说了 hello", "手机会话", "版本对不上", "USB 什么都没说", "产线会话", "USB 上的手机" }; int n = 0;
    for (int w = 0; w < W_N; w++) {
        bool usb = w == W_USB || w == W_FACTORY || w == W_USB_IN; uint8_t conn = usb ? 3 : 0;
        fake_t *f = lk_on(); phone_t *p = lk_phone(f, conn, usb ? PN_LINE_USB : PN_LINE_BLE); pn_conn_usb_ok(f->c, true); phone_up(p);
        if (w != W_PLAIN && w != W_USB && w != W_FACTORY) CHECK(lk_enc(p));
        if (w == W_HELLO) CHECK_STR(hello(p, 1, "ios"), "ok");
        if (w == W_OLD) CHECK_STR(hello(p, 99, "ios"), "ok");
        if (w == W_IN || w == W_USB_IN) CHECK_STR(phone_login(p), "ok");
        if (w == W_FACTORY) phone_usb(p);
        for (int op = 0; op < PN_OP__N; op++) {
            const char *g = pn_sess_gate(f->c, conn, op, NULL), *x = want(w, op); n++;
            if ((g == NULL) != (x == NULL) || (g && strcmp(g, x))) PN_FAIL_("%s 做 %s：%s，应为 %s", NAME[w], PN_OPS[op].name, g ? g : "放行", x ? x : "放行");
        }
        const char *g = pn_sess_gate(f->c, conn, -1, NULL); bool talk = w == W_IN || w == W_OLD || w == W_FACTORY || w == W_USB_IN; CHECK_INT(g == NULL, talk);
        lk_off(f);
    }
    pn_checks += n; CHECK_INT(n, W_N * PN_OP__N);
}

/* 绑定换了（换手机、清空）：会话作废，要重新开场 */
PN_TEST(void_means_hello_again)
{
    fake_t *f = lk_on(); phone_t *p = lk_in(f, 0, PN_LINE_BLE);
    pn_sess_void(f->c, "换了钥匙"); fake_settle(f); CHECK(!pn_linked(f->c)); CHECK(pn_conn(f->c, 0)->up);
    PHONE_ERR(p, "state_get", NULL, "no_session"); CHECK_STR(auth(p, false, NULL), "no_session"); CHECK_STR(phone_login(p), "ok");
    lk_off(f);
}

PN_MAIN()
