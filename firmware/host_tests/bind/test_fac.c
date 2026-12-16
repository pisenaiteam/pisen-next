/*
 * test_fac.c —— 产线写号、锁定（docs/02 第 9 节，docs/06 的产线用例）：只有 USB 上能做，只能写一次，锁上就再也进不来。
 */
#include "bd.h"

#define KEY "00112233445566778899aabbccddeeff102132435465768798a9bacbdcedfe0f"
#define WRITE "{\"device_id\":\"PSN-00AB-CDEF\",\"sn\":\"SN2612160001\",\"hw\":\"V3-A\",\"secret\":\"" KEY "\"}"
static const pn_kv_id_t *id_of(fake_t *f) { return bd_kv(f, PN_KV_ID); }
static phone_t *usb(fake_t *f) { phone_t *u = phone_new(f, PN_CONN_USB, PN_LINE_USB); phone_up(u); phone_usb(u); return u; }

PN_TEST(write_then_lock)
{
    fake_t *f = bd_on(); phone_t *u = usb(f), *p = phone_new(f, 0, PN_LINE_BLE); const char *e; uint8_t chal[16]; CHECK(pn_usb_session(f->c));
    cJSON *r = phone_call(u, "fac_info", NULL, &e); CHECK_STR(e, "ok"); CHECK_STR(pn_js(r, "device_id", ""), "PSN-4E1A-07C2"); CHECK_STR(pn_js(r, "sn", "x"), ""); CHECK_STR(pn_js(r, "mac_c6", ""), "10:BD:4E:1A:07:C2"); CHECK(!pn_jb(r, "locked", true)); CHECK(cJSON_IsObject(cJSON_GetObjectItem(r, "fw"))); CHECK(!cJSON_HasObjectItem(r, "secret")); cJSON_Delete(r);
    CHECK(pn_unhex(chal, 16, pn_js(phone_info(u), "chal", ""))); r = phone_call(u, "fac_write", WRITE, &e); CHECK_STR(e, "ok"); CHECK_INT(id_of(f)->flags, PN_ID_WRITTEN); CHECK_STR(id_of(f)->device_id, "PSN-00AB-CDEF"); CHECK_STR(id_of(f)->sn, "SN2612160001"); CHECK_STR(id_of(f)->hw, "V3-A"); CHECK(hex_is(KEY, id_of(f)->secret, 32));
    CHECK(bd_mac(f, pn_js(r, "info_mac", ""), "info", chal, 16, NULL, 0)); cJSON_Delete(r);      /* 产线工具拿自己手里的密钥和刚读到的挑战数算一遍，对得上才算写进去了 */
    /* 当场就换成新的：读取内容、广播、配对页上的二维码 */
    const cJSON *j = phone_info(u); CHECK_STR(pn_js(j, "id", ""), "PSN-00AB-CDEF"); CHECK_STR(pn_js(j, "hw", ""), "V3-A"); CHECK(!cJSON_HasObjectItem(j, "dev")); CHECK(pn_unhex(chal, 16, pn_js(j, "chal", ""))); CHECK(bd_mac(f, pn_js(j, "auth", ""), "info", chal, 16, NULL, 0)); CHECK_STR(f->adv_name, "PISEN 00AB"); CHECK_STR(pg(f)->qr, "PSN-00AB-CDEF"); CHECK(!pn_ident(f->c)->dev);
    PHONE_ERR(u, "fac_write", WRITE, "denied"); CHECK_INT(f->n_shipped, 0);                       /* 只能写一次 */
    PHONE_OK(u, "fac_lock", NULL); CHECK_INT(f->n_shipped, 1); CHECK_INT(id_of(f)->flags, PN_ID_WRITTEN | PN_ID_LOCKED); CHECK(!pn_usb_session(f->c));
    /* 锁上以后：一条都不行，再声明一次产线会话也不行，重启、恢复出厂都解不开 */
    for (int round = 0; round < 3; round++) {
        phone_up(u); phone_usb(u); CHECK(!pn_usb_session(f->c)); int n = 0;
        for (int op = 0; op < PN_OP__N; op++) if (PN_OPS[op].stage == PN_STAGE_USB || PN_OPS[op].stage == PN_STAGE_BOUND_OR_USB) { PHONE_ERR(u, PN_OPS[op].name, NULL, "denied"); n++; }
        CHECK(n > 3); CHECK_STR(id_of(f)->device_id, "PSN-00AB-CDEF"); CHECK(hex_is(KEY, id_of(f)->secret, 32)); CHECK_INT(id_of(f)->flags, PN_ID_WRITTEN | PN_ID_LOCKED);
        if (!round) fake_reboot(f); else if (round == 1) { REQUIRE(phone_ready(p)); CHECK_INT(pn_wipe_start(f->c, PNE_ENDED_WHY_RESET), 0); phone_run(f, 10000); CHECK(!pn_bound(f->c)); }
    }
    CHECK_STR(pn_js(phone_info(u), "id", ""), "PSN-00AB-CDEF"); bd_off(f);
}

PN_TEST(a_written_and_locked_one_binds)
{
    fake_t *f = bd_on(); phone_t *u = usb(f), *p = phone_new(f, 0, PN_LINE_BLE); PHONE_OK(u, "fac_write", WRITE); PHONE_OK(u, "fac_lock", NULL); REQUIRE(phone_ready(p)); CHECK_STR(pn_js(phone_info(p), "id", ""), "PSN-00AB-CDEF"); fake_reboot(f); REQUIRE(phone_ready(p)); CHECK_STR(phone_unbind(p), "OK"); bd_off(f);
}

PN_TEST(bad_fields)
{
    fake_t *f = bd_on(); phone_t *u = usb(f); pn_kv_id_t was = *id_of(f);
    static const struct { const char *j, *e; } T[] = {
        { "{}", "bad_field:device_id" }, { "{\"device_id\":\"PSN-00ab-cdef\",\"sn\":\"S\",\"hw\":\"V\",\"secret\":\"" KEY "\"}", "bad_field:device_id" }, { "{\"device_id\":\"PSN-00AB-CDEF0\",\"sn\":\"S\",\"hw\":\"V\",\"secret\":\"" KEY "\"}", "bad_field:device_id" }, { "{\"device_id\":\"\",\"sn\":\"S\",\"hw\":\"V\",\"secret\":\"" KEY "\"}", "bad_field:device_id" },
        { "{\"device_id\":\"PSN-00AB-CDEF\",\"sn\":\"\",\"hw\":\"V\",\"secret\":\"" KEY "\"}", "bad_field:sn" }, { "{\"device_id\":\"PSN-00AB-CDEF\",\"sn\":\"a b\",\"hw\":\"V\",\"secret\":\"" KEY "\"}", "bad_field:sn" }, { "{\"device_id\":\"PSN-00AB-CDEF\",\"sn\":\"S\",\"hw\":\"../x\",\"secret\":\"" KEY "\"}", "bad_field:hw" },
        { "{\"device_id\":\"PSN-00AB-CDEF\",\"sn\":\"S\",\"hw\":\"V\",\"secret\":\"00\"}", "bad_field:secret" }, { "{\"device_id\":\"PSN-00AB-CDEF\",\"sn\":\"S\",\"hw\":\"V\"}", "bad_field:secret" },
        { "{\"device_id\":\"PSN-00AB-CDEF\",\"sn\":\"S\",\"hw\":\"V\",\"secret\":\"0000000000000000000000000000000000000000000000000000000000000000\"}", "bad_field:secret" }, { "{\"device_id\":\"PSN-00AB-CDEF\",\"sn\":\"S\",\"hw\":\"V\",\"secret\":\"ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff\"}", "bad_field:secret" },
    };
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) PHONE_ERR(u, "fac_write", T[i].j, T[i].e);
    CHECK_MEM(id_of(f), &was, sizeof was); PHONE_ERR(u, "fac_lock", NULL, "not_found"); CHECK_INT(f->n_shipped, 0);       /* 没写号就锁，这台以后没办法再写：不许 */
    PHONE_OK(u, "fac_write", WRITE); bd_off(f);
}

PN_TEST(only_over_usb)
{
    fake_t *f = bd_on(); phone_t *u = phone_new(f, PN_CONN_USB, PN_LINE_USB), *p = bd_owner(f, 0, PN_LINE_BLE); phone_up(u); PHONE_ERR(u, "fac_info", NULL, "denied"); phone_usb(u); PHONE_OK(u, "fac_info", NULL);       /* 先声明，才算产线会话 */
    PHONE_ERR(p, "fac_info", NULL, "denied"); PHONE_ERR(p, "fac_write", WRITE, "denied"); PHONE_ERR(p, "fac_lock", NULL, "denied"); CHECK(pn_linked(f->c));
    PHONE_ERR(u, "fac_write", WRITE, "busy"); CHECK_STR(id_of(f)->device_id, "PSN-4E1A-07C2"); CHECK_STR(phone_unbind(p), "OK"); PHONE_ERR(u, "fac_write", WRITE, "busy");       /* 绑着的、正在清的不许换号 */
    phone_run(f, 10000); phone_up(u); phone_usb(u); p->bonded = false; phone_up(p); REQUIRE(phone_pair(p, true, 1)); CHECK_STR(phone_bind(p), "OK"); PHONE_ERR(u, "fac_write", WRITE, "busy"); bd_off(f);
}

PN_TEST(storage_trouble)
{
    fake_t *f = bd_on(); phone_t *u = usb(f); pn_kv_id_t was = *id_of(f); f->kv_fail = 1; PHONE_ERR(u, "fac_write", WRITE, "io"); CHECK_MEM(id_of(f), &was, sizeof was); CHECK_STR(pn_ident(f->c)->device_id, "PSN-4E1A-07C2"); PHONE_OK(u, "fac_write", WRITE);
    f->shipped_fail = true; PHONE_ERR(u, "fac_lock", NULL, "io"); CHECK_INT(id_of(f)->flags, PN_ID_WRITTEN); CHECK(pn_usb_session(f->c)); f->shipped_fail = false; f->kv_fail = 1; PHONE_ERR(u, "fac_lock", NULL, "io"); CHECK_INT(id_of(f)->flags, PN_ID_WRITTEN); CHECK(pn_usb_session(f->c)); PHONE_OK(u, "fac_lock", NULL); CHECK_INT(f->n_shipped, 2); bd_off(f);       /* 哪一步没成都能再来一次 */
    /* 正在写：再来一条回忙；线拔了，照样写完 */
    f = bd_on(); u = usb(f); f->lane[PN_LANE_DATA].hold = true; uint16_t a = phone_ask(u, "fac_write", WRITE); PHONE_ERR(u, "fac_write", WRITE, "busy"); PHONE_ERR(u, "fac_lock", NULL, "not_found"); CHECK_INT(phone_answers(u, a), 0); phone_away(u); f->lane[PN_LANE_DATA].hold = false; fake_run(f, 1000); CHECK_STR(pn_ident(f->c)->device_id, "PSN-00AB-CDEF"); phone_up(u); phone_usb(u); PHONE_ERR(u, "fac_write", WRITE, "denied"); PHONE_OK(u, "fac_lock", NULL); bd_off(f);
    f = bd_on(); u = usb(f); f->lane[PN_LANE_DATA].again = 3; PHONE_OK(u, "fac_write", WRITE); f->lane[PN_LANE_DATA].again = 3; PHONE_OK(u, "fac_lock", NULL); bd_off(f);
    /* 写到一半断电：要么全是旧的，要么全是新的 */
    f = bd_on(); u = usb(f); f->lane[PN_LANE_DATA].hold = true; phone_ask(u, "fac_write", WRITE); fake_power_cut(f, FAKE_CUT_TORN); CHECK_STR(pn_ident(f->c)->device_id, "PSN-4E1A-07C2"); CHECK_INT(id_of(f)->flags, 0); phone_up(u); phone_usb(u); PHONE_OK(u, "fac_write", WRITE); fake_power_cut(f, FAKE_CUT_TORN); CHECK_STR(pn_ident(f->c)->device_id, "PSN-00AB-CDEF"); bd_off(f);
}

PN_MAIN()
