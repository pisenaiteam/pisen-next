/*
 * test_phone.c —— 真的连接和配对，对面一台说真协议的假手机：手机那头到底收到什么。
 * 坏参数、断电、工作线程忙这些在各自的测试里，这里只看接不接得上。
 */
#include "sys_test.h"
#include "fake_phone.h"

#define PSK "Sup3rS3cret!"

static int leaks; static void (*real_log)(void *, pn_log_lv_t, const char *, const char *);
static void spy_log(void *x, pn_log_lv_t lv, const char *tag, const char *line) { leaks += strstr(line, PSK) || strstr(line, "家里"); real_log(x, lv, tag, line); }

static fake_t *on(phone_t **p)
{
    fake_t *f = fake_new(NULL);
    leaks = 0; real_log = f->port.log; f->port.log = spy_log;
    fake_boot(f, PN_BOOT_POWER_ON); fake_caps_all(f); batt(f, 80, false);
    *p = phone_new(f, 0, PN_LINE_BLE);
    return f;
}
static void off(fake_t *f) { CHECK_INT(leaks, 0); phone_free(f); fake_free(f); }
static const cJSON *last(phone_t *p, const char *type) { return phone_push(p, type, -1); }

PN_TEST(state_comes_first)
{
    phone_t *p; fake_t *f = on(&p); REQUIRE(phone_ready(p));
    REQUIRE(p->n_push > 0); CHECK_STR(pn_js(p->push[0].j, "type", ""), "state"); CHECK_INT(num(p->push[0].j, "batt"), 80); CHECK(pn_jb(p->push[0].j, "time_ok", false)); CHECK_INT(num(sub(p->push[0].j, "revs"), "set"), 1);
    int n = phone_push_n(p, "state"); batt(f, 79, false); batt(f, 78, false); phone_run(f, 2500); CHECK_INT(phone_push_n(p, "state"), n + 1); CHECK_INT(num(last(p, "state"), "batt"), 78);
    const char *e; cJSON *r = phone_call(p, "state_get", NULL, &e); CHECK_STR(e, "ok"); CHECK_INT(num(r, "batt"), 78); cJSON_Delete(r);
    phone_away(p); batt(f, 70, false); phone_run(f, 5000); phone_push_clear(p); REQUIRE(phone_ready(p)); CHECK_STR(pn_js(p->push[0].j, "type", ""), "state"); CHECK_INT(num(p->push[0].j, "batt"), 70);       /* 走开的时候变的，回来先看到 */
    off(f);
}

PN_TEST(settings_go_both_ways)
{
    phone_t *p; fake_t *f = on(&p); REQUIRE(phone_ready(p)); const char *e;
    PHONE_OK(p, "settings_set", "{\"set\":{\"bri\":33,\"dnd\":true}}"); CHECK_INT(pn_set(f->c)->bri, 33); phone_run(f, 1000); CHECK_INT(phone_push_n(p, "settings_chg"), 0);                  /* 它自己改的，不用再告诉它 */
    PHONE_ERR(p, "settings_set", "{\"set\":{\"bri\":101}}", "bad_field:bri"); CHECK_INT(pn_set(f->c)->bri, 33);
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_DND, 0, NULL); phone_run(f, 1000); CHECK_INT(phone_push_n(p, "settings_chg"), 1); const cJSON *s = sub(last(p, "settings_chg"), "set"); CHECK(!pn_jb(s, "dnd", true)); CHECK(sub(s, "bri") == NULL); int rev = num(s, "rev");
    phone_away(p); phone_run(f, 3000); fake_in(f, PN_IN_SET_TOGGLE, PN_SET_AOD, 0, NULL); phone_run(f, 3000); phone_push_clear(p); REQUIRE(phone_ready(p));
    CHECK(num(sub(phone_push(p, "state", 0), "revs"), "set") > rev);                                                          /* 不在的时候背夹上改过：版本号告诉它该来取 */
    cJSON *r = phone_call(p, "settings_get", NULL, &e); CHECK_STR(e, "ok"); CHECK(pn_jb(sub(r, "set"), "aod", false)); CHECK_INT(num(sub(r, "set"), "bri"), 33); cJSON_Delete(r);
    off(f);
}

PN_TEST(clock_lost_in_a_power_cut)
{
    phone_t *p; fake_t *f = on(&p); REQUIRE(phone_ready(p)); CHECK_INT(phone_push_n(p, "time_req"), 0);                       /* 绑定时已经对好了 */
    f->epoch_ok = false; fake_power_cut(f, FAKE_CUT_SYNCED); f->epoch_ok = false; fake_caps_all(f); fake_run(f, 1000); CHECK_INT(pn_epoch(f->c), 0);
    phone_push_clear(p); REQUIRE(phone_ready(p)); CHECK(!pn_jb(phone_push(p, "state", 0), "time_ok", true)); phone_run(f, 3500); CHECK_INT(phone_push_n(p, "time_req"), 1);
    PHONE_OK(p, "time_set", "{\"epoch_ms\":1795000000000,\"tz_min\":480}"); phone_run(f, 2500); CHECK(pn_epoch(f->c) != 0); CHECK_INT(pn_tz(f->c), 480); CHECK(pn_jb(last(p, "state"), "time_ok", false));
    phone_run(f, 400000); CHECK_INT(phone_push_n(p, "time_req"), 1);
    off(f);
}

PN_TEST(wifi_password_stays_inside)
{
    phone_t *p; fake_t *f = on(&p); REQUIRE(phone_ready(p)); int n = f->n_wifi_scan; pn_ev_t v = { .type = PN_EV_WIFI_SCAN };
    PHONE_OK(p, "wifi_scan", NULL); CHECK_INT(f->n_wifi_scan, n + 1);
    v.u.scan.n = 1; v.u.scan.aps = calloc(1, sizeof(pn_ap_t)); PN_COPY(v.u.scan.aps[0].ssid, "家里"); v.u.scan.aps[0].rssi = -50; v.u.scan.aps[0].lock = true; fake_ev(f, v); phone_run(f, 100);
    const cJSON *a = cJSON_GetArrayItem(sub(last(p, "wifi_evt"), "scan"), 0); CHECK_STR(pn_js(a, "ssid", ""), "家里"); CHECK(pn_jb(a, "lock", false)); CHECK(!pn_jb(a, "saved", true));
    PHONE_OK(p, "wifi_set", "{\"ssid\":\"家里\",\"psk\":\"" PSK "\"}"); CHECK_STR(f->wifi_psk, PSK);
    v = (pn_ev_t){ .type = PN_EV_WIFI }; v.u.wifi.st = PN_WIFI_UP; v.u.wifi.rssi = -50; PN_COPY(v.u.wifi.ssid, "家里"); PN_COPY(v.u.wifi.ip, "192.168.1.8"); fake_ev(f, v); phone_run(f, 3000);
    CHECK_STR(pn_js(sub(last(p, "wifi_evt"), "net"), "st", ""), "up"); CHECK_STR(pn_js(sub(last(p, "state"), "net"), "ip", ""), "192.168.1.8");
    const char *e; cJSON *r = phone_call(p, "wifi_list", NULL, &e); CHECK_STR(e, "ok"); char *t = cJSON_PrintUnformatted(r); CHECK_HAS(t, "家里"); CHECK(!strstr(t, PSK)); cJSON_free(t); cJSON_Delete(r);
    for (int i = 0; i < p->n_push; i++) { t = cJSON_PrintUnformatted(p->push[i].j); CHECK(!strstr(t, PSK)); cJSON_free(t); }
    off(f);
}

PN_TEST(answer_arrives_before_the_lights_go_out)
{
    phone_t *p; fake_t *f = on(&p); REQUIRE(phone_ready(p)); int boot = num(phone_push(p, "state", 0), "boot_id");
    PHONE_OK(p, "locate", "{\"on\":true}"); CHECK_INT(f->last_hap, PN_HAP_RING); PHONE_OK(p, "locate", "{\"on\":false}");
    PHONE_OK(p, "power", "{\"do\":\"reboot\"}"); CHECK_INT(f->reboots, 0); int64_t t0 = f->now; while (!f->reboots && f->now - t0 < 12000) phone_run(f, 100); CHECK_INT(f->reboots, 1); CHECK(f->now - t0 < 3000);
    fake_reboot(f); fake_caps_all(f); phone_push_clear(p); int cmp = f->n_numcmp; REQUIRE(phone_ready(p)); CHECK_INT(f->n_numcmp, cmp); CHECK_INT(num(phone_push(p, "state", 0), "boot_id"), boot + 1);       /* 回来不用重新配对 */
    PHONE_OK(p, "power", "{\"do\":\"off\"}"); t0 = f->now; while (!f->off && f->now - t0 < 12000) phone_run(f, 100); CHECK_INT(f->off, 1); CHECK_INT(f->off_why, PN_OFF_USER);
    off(f);
}

PN_MAIN()
