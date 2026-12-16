/* 背夹自己的 Wi-Fi：连哪个、连不上怎么办、密码不外泄、断了怎么办、网络页 */
#include "sys_test.h"
#include "pn_diag_gen.h"
#include "radio_util.h"
#include "sys/pn_net_i.h"

#define PSK  "hunter2-secret"
#define PSK2 "correct-horse"

static const pn_m_net_t *NET(fake_t *f) { return pn_net(f->c); }
static int evts(fake_t *f) { return fake_push_n(f, "wifi_evt"); }
static const cJSON *evt(fake_t *f, int i) { return fake_push(f, "wifi_evt", i); }
static const char *evt_net(fake_t *f, int i, const char *k) { return pn_js(sub(evt(f, i), "net"), k, ""); }

/* 平台报了一条 Wi-Fi 状态 */
static void wifi(fake_t *f, pn_wifi_st_t st, const char *ssid, const char *err)
{
    pn_ev_t e = { .type = PN_EV_WIFI }; e.u.wifi.st = st;
    PN_COPY(e.u.wifi.ssid, ssid); PN_COPY(e.u.wifi.err, err);
    if (st == PN_WIFI_UP) { e.u.wifi.rssi = -52; PN_COPY(e.u.wifi.ip, "192.168.1.23"); }
    fake_ev(f, e);
}
static void connected(fake_t *f, const char *ssid) { wifi(f, PN_WIFI_UP, ssid, ""); }

typedef struct { const char *ssid; int rssi; bool lock; } near_t;
static void scanned(fake_t *f, const near_t *a, int n)
{
    pn_ev_t e = { .type = PN_EV_WIFI_SCAN }; e.u.scan.n = (uint8_t)n; e.u.scan.aps = n ? calloc((size_t)n, sizeof(pn_ap_t)) : NULL;
    for (int i = 0; i < n; i++) { PN_COPY(e.u.scan.aps[i].ssid, a[i].ssid); e.u.scan.aps[i].rssi = (int8_t)a[i].rssi; e.u.scan.aps[i].lock = a[i].lock; }
    fake_ev(f, e);
}

static fake_t *on_air(void) { fake_t *f = up(); fake_run(f, 1000); fake_cap(f, PN_CAP_WIFI, true); return f; }
static void put(fake_t *f, const char *ssid, const char *psk) { char j[160]; snprintf(j, sizeof j, "{\"ssid\":\"%s\",\"psk\":\"%s\"}", ssid, psk); RPC_OK(f, "wifi_set", j); }
/* 存好并且连上过一次 */
static void put_good(fake_t *f, const char *ssid, const char *psk) { put(f, ssid, psk); connected(f, ssid); fake_run(f, 100); }
static pn_net_st_t *N(fake_t *f) { return pn_net_st(f->c); }
static const uint8_t *kv_wifi(fake_t *f, size_t *n) { for (int i = 0; i < f->n_kv; i++) if (!strcmp(f->kv[i].k, "wifi")) { *n = f->kv[i].n; return f->kv[i].d; } *n = 0; return NULL; }
static bool bytes_has(const uint8_t *d, size_t n, const char *t) { size_t k = strlen(t); for (size_t i = 0; d && i + k <= n; i++) if (!memcmp(d + i, t, k)) return true; return false; }

/* ==================== 正常走一遍 ==================== */

PN_TEST(nothing_saved_stays_quiet)
{
    fake_t *f = up(); CHECK_INT(NET(f)->st, PNE_WIFI_ST_OFF);
    fake_cap(f, PN_CAP_WIFI, true); CHECK_INT(NET(f)->st, PNE_WIFI_ST_IDLE); CHECK_INT(f->n_wifi_join, 0); CHECK_INT(f->n_wifi_scan, 0);
    fake_run(f, 3600000); screen(f, PN_SCR_OFF); screen(f, PN_SCR_ON); CHECK_INT(f->n_wifi_join, 0); CHECK_INT(f->n_wifi_scan, 0);          /* 没存过网络就不开无线 */
    fake_cap(f, PN_CAP_WIFI, false); CHECK_INT(NET(f)->st, PNE_WIFI_ST_OFF);
    fake_free(f);
}

PN_TEST(phone_gives_a_network)
{
    fake_t *f = on_air(); bool ok = false; int32_t a = 0;
    ear_clear(f); fake_push_clear(f);
    RPC_OK(f, "wifi_set", "{\"ssid\":\"家里 2.4G\",\"psk\":\"" PSK "\"}");
    CHECK_INT(f->n_wifi_join, 1); CHECK_STR(f->wifi_ssid, "家里 2.4G"); CHECK_STR(f->wifi_psk, PSK); CHECK(!f->wifi_hidden);
    CHECK_INT(evts(f), 1); CHECK_STR(evt_net(f, 0, "st"), "connecting"); CHECK_STR(evt_net(f, 0, "ssid"), "家里 2.4G"); CHECK_INT(heard_n(f, PN_BUS_WIFI), PN_WIFI_CONNECTING);
    wifi(f, PN_WIFI_CONNECTING, "家里 2.4G", ""); CHECK_INT(evts(f), 1);                                                                   /* 说过了不重复 */
    connected(f, "家里 2.4G");
    CHECK_INT(evts(f), 2); CHECK_STR(evt_net(f, 1, "st"), "up"); CHECK_STR(evt_net(f, 1, "ip"), "192.168.1.23"); CHECK_INT(num(sub(evt(f, 1), "net"), "rssi"), -52); CHECK_INT(heard_n(f, PN_BUS_WIFI), PN_WIFI_UP);
    CHECK_INT(NET(f)->st, PNE_WIFI_ST_UP); CHECK_STR(NET(f)->ip, "192.168.1.23");
    CHECK(traced(f, PN_T_WIFI_SAVE, &ok, &a, NULL)); CHECK(ok); CHECK_INT(a, 1); CHECK(traced(f, PN_T_WIFI_JOIN, &ok, &a, NULL)); CHECK(ok); CHECK_INT(a, -52); CHECK(traced(f, PN_T_WIFI_IP, &ok, NULL, NULL)); CHECK(ok);
    fake_run(f, 2000); CHECK_STR(pn_js(sub(fake_push(f, "state", -1), "net"), "ssid", ""), "家里 2.4G");
    const int64_t long_ago = f->now; fake_run(f, 3600000); CHECK(f->now > long_ago); CHECK_INT(f->n_wifi_join, 1); CHECK_INT(NET(f)->st, PNE_WIFI_ST_UP);
    fake_reboot(f); CHECK_INT(NET(f)->st, PNE_WIFI_ST_OFF); fake_cap(f, PN_CAP_WIFI, true); CHECK_INT(f->n_wifi_join, 2); CHECK_STR(f->wifi_psk, PSK);      /* 重启后自己连 */
    fake_free(f);
}

PN_TEST(list_shows_saved)
{
    fake_t *f = on_air(); const char *e; put_good(f, "a", PSK); RPC_OK(f, "wifi_set", "{\"ssid\":\"b\",\"psk\":\"\",\"hidden\":true}"); CHECK(f->wifi_hidden); connected(f, "b");
    static const near_t A[] = { { "a", -70, true } }; RPC_OK(f, "wifi_scan", ""); scanned(f, A, 1);
    cJSON *r = fake_rpc(f, "wifi_list", "", &e); CHECK_STR(e, "ok"); const cJSON *l = sub(r, "saved"); CHECK_INT(cJSON_GetArraySize(l), 2);
    const cJSON *b = cJSON_GetArrayItem(l, 0), *a = cJSON_GetArrayItem(l, 1);                                                              /* 最近用过的在前 */
    CHECK_STR(pn_js(b, "ssid", ""), "b"); CHECK(pn_jb(b, "up", false)); CHECK(!pn_jb(b, "lock", true)); CHECK(sub(b, "rssi") == NULL); CHECK_STR(pn_js(a, "ssid", ""), "a"); CHECK(!pn_jb(a, "up", true)); CHECK(pn_jb(a, "lock", false)); CHECK_INT(num(a, "rssi"), -70);
    CHECK_STR(pn_js(sub(r, "net"), "st", ""), "up"); cJSON_Delete(r);
    fake_free(f);
}

/* ==================== 密码不外泄 ==================== */

static int leaks; static void (*real_log)(void *, pn_log_lv_t, const char *, const char *);
static void spy_log(void *ctx, pn_log_lv_t lv, const char *tag, const char *line) { if (strstr(line, PSK) || strstr(line, PSK2) || strstr(line, "家里")) leaks++; real_log(ctx, lv, tag, line); }
static bool in_json(const cJSON *j) { char *t = cJSON_PrintUnformatted(j); bool y = t && (strstr(t, PSK) || strstr(t, PSK2) || strstr(t, "psk\":\"")); cJSON_free(t); return y; }

PN_TEST(password_goes_nowhere_else)
{
    fake_t *f = fake_new(NULL); leaks = 0; real_log = f->port.log; f->port.log = spy_log; fake_boot(f, PN_BOOT_POWER_ON); fake_run(f, 1000); fake_cap(f, PN_CAP_WIFI, true); const char *e;
    put(f, "家里", PSK); wifi(f, PN_WIFI_FAILED, "家里", "密码不对"); fake_run(f, 15000); put(f, "家里", PSK2); connected(f, "家里"); put(f, "别处", PSK); f->kv_fail = 1; put(f, "别处", PSK2); fake_run(f, 5000);
    static const pn_page_t P[] = { PN_PG_WIFI, PN_PG_SETTINGS, PN_PG_ABOUT }; for (size_t i = 0; i < PN_ARRAY_LEN(P); i++) { fake_in(f, PN_IN_GO, P[i], 0, NULL); cJSON *d = fake_dump(f); CHECK(!in_json(d)); cJSON_Delete(d); }
    cJSON *r = fake_rpc(f, "wifi_list", "", &e); CHECK(!in_json(r)); cJSON_Delete(r); r = fake_rpc(f, "state_get", "", &e); CHECK(!in_json(r)); cJSON_Delete(r);
    for (int i = 0; i < f->sv.n_push; i++) CHECK(!in_json(f->sv.push[i].body));
    CHECK_INT(leaks, 0);
    size_t n; const uint8_t *k = kv_wifi(f, &n); CHECK(bytes_has(k, n, PSK2)); CHECK(!bytes_has(k, n, PSK));                                /* 只在小数据里，旧密码也没留着 */
    CHECK(strstr(file(f, "st/set.json"), PSK2) == NULL); CHECK(strstr(file(f, "st/state.json"), PSK2) == NULL);
    fake_free(f);
}

/* ==================== 手机填错 ==================== */

PN_TEST(bad_requests)
{
    fake_t *f = on_air();
    static const struct { const char *q, *e; } T[] = {
        { "{}", "bad_field:ssid" }, { "{\"ssid\":\"\"}", "bad_field:ssid" }, { "{\"ssid\":5}", "bad_field:ssid" }, { "{\"ssid\":\"123456789012345678901234567890123\"}", "bad_field:ssid" },      /* 33 字节 */
        { "{\"ssid\":\"a\\u0007b\"}", "bad_field:ssid" }, { "{\"ssid\":\"a\",\"psk\":\"1234567\"}", "bad_field:psk" }, { "{\"ssid\":\"a\",\"psk\":\"密码密码密码\"}", "bad_field:psk" }, { "{\"ssid\":\"a\",\"psk\":7}", "bad_field:psk" },
        { "{\"ssid\":\"a\",\"psk\":\"zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz\"}", "bad_field:psk" },                        /* 64 位但不是十六进制 */
        { "{\"ssid\":\"a\",\"psk\":\"00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff0\"}", "bad_field:psk" }, { "{\"ssid\":\"a\",\"hidden\":\"no\"}", "bad_field:hidden" },
    };
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) RPC_ERR(f, "wifi_set", T[i].q, T[i].e);
    RPC_ERR(f, "wifi_del", "{}", "bad_field:ssid"); RPC_ERR(f, "wifi_del", "{\"ssid\":\"\"}", "bad_field:ssid"); RPC_ERR(f, "wifi_del", "{\"ssid\":\"没存过\"}", "not_found");
    fake_run(f, 5000); size_t n; CHECK(!kv_wifi(f, &n)); CHECK_INT(f->n_wifi_join, 0); CHECK_INT(N(f)->n, 0);
    RPC_OK(f, "wifi_set", "{\"ssid\":\"12345678901234567890123456789012\",\"psk\":\"00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff\"}");      /* 32 字节、64 位密钥，都到头 */
    CHECK_INT((int)strlen(f->wifi_ssid), 32); CHECK_INT((int)strlen(f->wifi_psk), 64); fake_run(f, 100); fake_reboot(f); fake_cap(f, PN_CAP_WIFI, true); CHECK_INT((int)strlen(f->wifi_psk), 64);
    static const near_t A[] = { { "要密码的", -50, true }, { "店里", -50, false } }; RPC_OK(f, "wifi_scan", ""); scanned(f, A, 2);
    RPC_ERR(f, "wifi_set", "{\"ssid\":\"要密码的\"}", "bad_field:psk"); RPC_OK(f, "wifi_set", "{\"ssid\":\"店里\"}"); CHECK_STR(f->wifi_psk, "");
    f->sv.wiping = true; RPC_ERR(f, "wifi_set", "{\"ssid\":\"a\",\"psk\":\"12345678\"}", "busy"); f->sv.wiping = false;
    fake_free(f);
}

PN_TEST(wrong_password_is_not_retried_forever)
{
    fake_t *f = on_air(); bool ok = true; int32_t a = 0; fake_push_clear(f);
    put(f, "咖啡馆", PSK); wifi(f, PN_WIFI_FAILED, "咖啡馆", "密码不对");
    CHECK_STR(evt_net(f, -1, "st"), "connecting"); CHECK_STR(evt_net(f, -1, "err"), "psk");                                                 /* 马上让手机看到原因 */
    fake_run(f, 9999); CHECK_INT(NET(f)->st, PNE_WIFI_ST_CONNECTING); fake_run(f, 1);                                                      /* 平台还会自己再试两次，等它 */
    CHECK_INT(NET(f)->st, PNE_WIFI_ST_FAILED); CHECK_STR(evt_net(f, -1, "st"), "failed"); CHECK_STR(evt_net(f, -1, "err"), "psk"); CHECK_STR(evt_net(f, -1, "ssid"), "咖啡馆");
    CHECK(traced(f, PN_T_WIFI_JOIN, &ok, &a, NULL)); CHECK(!ok); CHECK_INT(a, PN_TW_WIFI_PSK);
    int n = f->n_wifi_join; fake_run(f, 3LL * 3600000); screen(f, PN_SCR_OFF); screen(f, PN_SCR_ON); CHECK_INT(f->n_wifi_join, n); CHECK_INT(NET(f)->st, PNE_WIFI_ST_FAILED);      /* 不拿错的密码反复去撞 */
    fake_reboot(f); fake_cap(f, PN_CAP_WIFI, true); CHECK_INT(f->n_wifi_join, n);                                                          /* 重启后也记得 */
    put(f, "咖啡馆", PSK2); CHECK_INT(f->n_wifi_join, n + 1); CHECK_STR(f->wifi_psk, PSK2); wifi(f, PN_WIFI_FAILED, "咖啡馆", "没找到这个网络"); fake_run(f, 10000); fake_run(f, 120000); CHECK_INT(f->n_wifi_join, n + 2);      /* 重新填过的就不再当成错的 */
    connected(f, "咖啡馆"); CHECK_INT(NET(f)->st, PNE_WIFI_ST_UP); CHECK(sub(sub(evt(f, -1), "net"), "err") == NULL);
    fake_free(f);
}

PN_TEST(good_password_survives_bad_signal)
{
    fake_t *f = on_air(); put_good(f, "家里", PSK); fake_reboot(f); fake_cap(f, PN_CAP_WIFI, true); int n = f->n_wifi_join;
    wifi(f, PN_WIFI_FAILED, "家里", "密码不对"); fake_run(f, 10000); CHECK_INT(NET(f)->st, PNE_WIFI_ST_FAILED);                              /* 信号差时握手超时也报这个 */
    fake_run(f, 120000); CHECK_INT(f->n_wifi_join, n + 1);                                                                                 /* 以前连上过，歇一会儿接着试 */
    put(f, "家里", PSK2); wifi(f, PN_WIFI_FAILED, "家里", "密码不对"); fake_run(f, 10000); n = f->n_wifi_join; fake_run(f, 3600000); CHECK_INT(f->n_wifi_join, n);      /* 换了新密码就不能再靠老的功劳 */
    fake_free(f);
}

/* ==================== 好几个网络 ==================== */

PN_TEST(strongest_first_then_the_next)
{
    fake_t *f = on_air(); put_good(f, "家里", PSK); put_good(f, "公司", PSK2); put_good(f, "手机热点", "87654321"); fake_reboot(f);
    int j = f->n_wifi_join, s = f->n_wifi_scan; fake_push_clear(f);
    fake_cap(f, PN_CAP_WIFI, true); CHECK_INT(f->n_wifi_scan, s + 1); CHECK_INT(f->n_wifi_join, j); CHECK_INT(NET(f)->st, PNE_WIFI_ST_CONNECTING);
    static const near_t A[] = { { "家里", -80, true }, { "隔壁", -30, true }, { "公司", -55, true } };
    scanned(f, A, 3); CHECK_INT(f->n_wifi_join, j + 1); CHECK_STR(f->wifi_ssid, "公司"); CHECK_STR(f->wifi_psk, PSK2); CHECK_INT(evts(f) > 0 && sub(evt(f, -1), "scan") != NULL, 0);      /* 自己扫的不用告诉手机 */
    fake_run(f, 24999); CHECK_STR(f->wifi_ssid, "公司"); fake_run(f, 1); CHECK_STR(f->wifi_ssid, "家里"); CHECK_STR(f->wifi_psk, PSK);             /* 25 秒没连上换下一个 */
    const cJSON *p = evt(f, -2); CHECK_STR(pn_js(sub(p, "net"), "st", ""), "failed"); CHECK_STR(pn_js(sub(p, "net"), "ssid", ""), "公司"); CHECK_STR(pn_js(sub(p, "net"), "err", ""), "连接超时");
    wifi(f, PN_WIFI_FAILED, "家里", "没找到这个网络"); fake_run(f, 10000); CHECK_INT(f->n_wifi_join, j + 2);                                  /* 手机热点不在附近，不白试 */
    CHECK_INT(NET(f)->st, PNE_WIFI_ST_FAILED); CHECK_STR(NET(f)->err, "nofound");
    wifi(f, PN_WIFI_UP, "家里", ""); CHECK_INT(NET(f)->st, PNE_WIFI_ST_FAILED);                                                            /* 已经放弃它了，迟到的不算 */
    fake_free(f);
}

PN_TEST(hidden_network_is_tried_blind)
{
    fake_t *f = on_air(); put_good(f, "a", PSK); RPC_OK(f, "wifi_set", "{\"ssid\":\"看不见\",\"psk\":\"12345678\",\"hidden\":true}"); connected(f, "看不见"); fake_run(f, 100); fake_reboot(f);
    int j = f->n_wifi_join; fake_cap(f, PN_CAP_WIFI, true); scanned(f, NULL, 0); CHECK_INT(f->n_wifi_join, j + 1); CHECK_STR(f->wifi_ssid, "看不见"); CHECK(f->wifi_hidden);      /* 扫不到也要试 */
    fake_free(f);
}

PN_TEST(none_nearby)
{
    fake_t *f = on_air(); put_good(f, "a", PSK); put_good(f, "b", PSK); fake_reboot(f); fake_run(f, 500); fake_cap(f, PN_CAP_WIFI, true); int j = f->n_wifi_join, s = f->n_wifi_scan;
    static const near_t A[] = { { "隔壁", -30, true } }; scanned(f, A, 1);
    CHECK_INT(f->n_wifi_join, j); CHECK_INT(NET(f)->st, PNE_WIFI_ST_IDLE); CHECK_STR(NET(f)->err, "nofound"); CHECK_STR(NET(f)->ssid, "");      /* 没去连，不能说「没连成」 */
    fake_in(f, PN_IN_GO, PN_PG_WIFI, 0, NULL); CHECK_STR(fake_m(f)->list.rows[0].sub, "附近没有存过的网络"); fake_in(f, PN_IN_GO, PN_PG_HOME, 0, NULL);
    fake_run(f, 3600000); CHECK(f->n_wifi_scan > s + 2);                                                                                   /* 隔一阵再看看 */
    fake_free(f);
}

PN_TEST(scan_fails_then_tries_by_recency)
{
    fake_t *f = on_air(); put_good(f, "老的", PSK); put_good(f, "新的", PSK2); fake_reboot(f); fake_cap(f, PN_CAP_WIFI, true);
    fake_run(f, 25000); CHECK_STR(f->wifi_ssid, "新的"); wifi(f, PN_WIFI_FAILED, "新的", "信号太弱"); CHECK_STR(NET(f)->err, "信号太弱"); fake_run(f, 10000); CHECK_STR(f->wifi_ssid, "老的");
    connected(f, "老的"); fake_run(f, 100); fake_reboot(f); fake_cap(f, PN_CAP_WIFI, true); fake_run(f, 25000); CHECK_STR(f->wifi_ssid, "老的");      /* 连上过的挪到最前 */
    fake_free(f);
}

PN_TEST(rests_longer_each_time)
{
    fake_t *f = on_air(); put_good(f, "a", PSK); fake_reboot(f); fake_cap(f, PN_CAP_WIFI, true); screen(f, PN_SCR_OFF);
    int64_t last = f->now; int n = f->n_wifi_join; static const int want[] = { 60, 120, 240, 480, 600, 600 };
    for (size_t i = 0; i < PN_ARRAY_LEN(want); i++) {
        wifi(f, PN_WIFI_FAILED, "a", "没找到这个网络"); fake_run(f, 10000); CHECK_INT(NET(f)->st, PNE_WIFI_ST_FAILED); last = f->now;
        while (f->n_wifi_join == n && f->now - last < 1200000) fake_run(f, 1000);
        n = f->n_wifi_join; int rest = (int)((f->now - last) / 1000); if (rest < want[i] || rest > want[i] + 60) PN_FAIL_("第 %d 次歇了 %d 秒，应为 %d 到 %d", (int)i + 1, rest, want[i], want[i] + 60);      /* 借每分钟的 TICK，最多晚一分钟 */
    }
    wifi(f, PN_WIFI_FAILED, "a", "没找到这个网络"); fake_run(f, 10000); fake_run(f, 30000); screen(f, PN_SCR_ON); CHECK_INT(f->n_wifi_join, n);      /* 刚歇半分钟，亮屏不试 */
    screen(f, PN_SCR_OFF); fake_run(f, 31000); screen(f, PN_SCR_ON); CHECK_INT(f->n_wifi_join, n + 1);                                        /* 过了一分钟，亮屏就试 */
    wifi(f, PN_WIFI_FAILED, "a", "没找到这个网络"); fake_run(f, 10000); CHECK_INT(N(f)->rest_ms, 60000);                                         /* 重新从一分钟数 */
    fake_free(f);
}

PN_TEST(no_timer_while_resting)
{
    fake_t *f = on_air(); put_good(f, "a", PSK); link(f, false); fake_reboot(f); fake_cap(f, PN_CAP_WIFI, true); wifi(f, PN_WIFI_FAILED, "a", "没找到这个网络"); fake_run(f, 13000);
    CHECK_INT(NET(f)->st, PNE_WIFI_ST_FAILED); CHECK_INT(pn_next_due(f->c), INT64_MAX);                                                    /* 睡着的整机不为它醒 */
    fake_free(f);
}

PN_TEST(only_five_are_kept)
{
    fake_t *f = on_air(); char s[8]; const char *e;
    for (int i = 1; i <= 6; i++) { snprintf(s, sizeof s, "n%d", i); put_good(f, s, PSK); }
    cJSON *r = fake_rpc(f, "wifi_list", "", &e); const cJSON *l = sub(r, "saved"); CHECK_INT(cJSON_GetArraySize(l), 5); CHECK_STR(pn_js(cJSON_GetArrayItem(l, 0), "ssid", ""), "n6"); CHECK_STR(pn_js(cJSON_GetArrayItem(l, 4), "ssid", ""), "n2"); cJSON_Delete(r);      /* 挤掉最久没用的 n1 */
    put(f, "n3", PSK2); CHECK_INT(N(f)->n, 5); CHECK_STR(N(f)->sv[0].ssid, "n3");                                                          /* 改密码不占新位置 */
    RPC_OK(f, "wifi_set", "{\"ssid\":\"n3\"}"); CHECK_STR(f->wifi_psk, PSK2);                                                              /* 没带密码 = 用存着的 */
    fake_run(f, 100); fake_reboot(f); CHECK_INT(N(f)->n, 5);
    fake_free(f);
}

PN_TEST(forgetting)
{
    fake_t *f = on_air(); put_good(f, "a", PSK); put_good(f, "b", PSK2); int j = f->n_wifi_join, l = f->n_wifi_leave;
    RPC_OK(f, "wifi_del", "{\"ssid\":\"a\"}"); CHECK_INT(NET(f)->st, PNE_WIFI_ST_UP); CHECK_INT(f->n_wifi_leave, l); put_good(f, "a", PSK);      /* 忘掉没在用的，不影响眼前 */
    RPC_OK(f, "wifi_del", "{\"ssid\":\"a\"}"); CHECK(f->n_wifi_leave > l); CHECK(f->n_wifi_join > j + 1); CHECK_STR(f->wifi_ssid, "b"); CHECK_INT(NET(f)->st, PNE_WIFI_ST_CONNECTING);      /* 忘掉正连着的：断开，换别的 */
    RPC_OK(f, "wifi_del", "{\"ssid\":\"b\"}"); CHECK_INT(NET(f)->st, PNE_WIFI_ST_IDLE); CHECK_INT(N(f)->n, 0); fake_run(f, 100); size_t n; const uint8_t *k = kv_wifi(f, &n); CHECK(!bytes_has(k, n, PSK)); CHECK(!bytes_has(k, n, PSK2));
    CHECK(!bytes_has((const uint8_t *)N(f), sizeof(pn_net_st_t), PSK)); CHECK(!bytes_has((const uint8_t *)N(f), sizeof(pn_net_st_t), PSK2));      /* 内存里也不留 */
    j = f->n_wifi_join; fake_reboot(f); fake_cap(f, PN_CAP_WIFI, true); fake_run(f, 3600000); CHECK_INT(f->n_wifi_join, j);
    put(f, "c", PSK); wifi(f, PN_WIFI_FAILED, "c", "密码不对"); fake_run(f, 10000); RPC_OK(f, "wifi_del", "{\"ssid\":\"c\"}"); CHECK_INT(NET(f)->st, PNE_WIFI_ST_IDLE); CHECK_STR(NET(f)->err, "");      /* 没连上的那个忘掉了，错误也不用再挂着 */
    fake_free(f);
}

PN_TEST(old_password_is_washed)
{
    fake_t *f = on_air(); put(f, "a", "abcdefgh-the-long-tail"); put(f, "a", "12345678"); CHECK(!bytes_has((const uint8_t *)N(f), sizeof(pn_net_st_t), "long-tail")); CHECK_STR(f->wifi_psk, "12345678");
    fake_free(f);
}

PN_TEST(forgetting_another_while_trying)
{
    fake_t *f = on_air(); put_good(f, "a", PSK); put_good(f, "b", PSK); put_good(f, "c", PSK); fake_reboot(f); fake_run(f, 500); fake_cap(f, PN_CAP_WIFI, true);
    static const near_t A[] = { { "a", -50, true }, { "b", -60, true }, { "c", -70, true } }; scanned(f, A, 3); CHECK_STR(f->wifi_ssid, "a"); int j = f->n_wifi_join;
    RPC_OK(f, "wifi_del", "{\"ssid\":\"c\"}"); CHECK_INT(f->n_wifi_join, j); wifi(f, PN_WIFI_FAILED, "a", "路由器拒绝"); fake_run(f, 10000); CHECK_INT(f->n_wifi_join, j + 1); CHECK_STR(f->wifi_ssid, "b");      /* 试过的还记得，轮到下一个 */
    fake_run(f, 25000); CHECK_INT(f->n_wifi_join, j + 1); CHECK_INT(NET(f)->st, PNE_WIFI_ST_FAILED);
    fake_free(f);
}

/* ==================== 断了 ==================== */

PN_TEST(dropped_and_back)
{
    fake_t *f = on_air(); put_good(f, "a", PSK); fake_push_clear(f); bool ok = true; int32_t a = 0; int j = f->n_wifi_join;
    wifi(f, PN_WIFI_CONNECTING, "a", ""); CHECK_INT(NET(f)->st, PNE_WIFI_ST_CONNECTING); CHECK_STR(NET(f)->err, "lost"); CHECK_STR(NET(f)->ip, ""); CHECK(traced(f, PN_T_WIFI_JOIN, &ok, &a, NULL)); CHECK(!ok); CHECK_INT(a, PN_TW_WIFI_LOST);
    fake_run(f, 30000); CHECK_INT(f->n_wifi_join, j); connected(f, "a"); CHECK_INT(NET(f)->st, PNE_WIFI_ST_UP); CHECK_STR(NET(f)->err, ""); traced(f, PN_T_WIFI_JOIN, &ok, NULL, NULL); CHECK(ok);      /* 平台自己接上了 */
    fake_run(f, 120000); CHECK_INT(NET(f)->st, PNE_WIFI_ST_UP);
    /* 换了地址要告诉别人：局域网直连靠它 */
    ear_clear(f); pn_ev_t e = { .type = PN_EV_WIFI }; e.u.wifi.st = PN_WIFI_UP; e.u.wifi.rssi = -60; PN_COPY(e.u.wifi.ssid, "a"); PN_COPY(e.u.wifi.ip, "192.168.1.99"); fake_ev(f, e); CHECK_INT(heard(f, PN_BUS_WIFI), 1); CHECK_STR(evt_net(f, -1, "ip"), "192.168.1.99");
    ear_clear(f); e.u.wifi.rssi = -61; fake_ev(f, e); CHECK_INT(heard(f, PN_BUS_WIFI), 0); CHECK_INT(NET(f)->rssi, -61);                       /* 只是信号晃了一下，不吵人 */
    fake_free(f);
}

PN_TEST(dropped_for_good_looks_elsewhere)
{
    fake_t *f = on_air(); put_good(f, "公司", PSK); put_good(f, "家里", PSK2); int t = fake_trace_n(f, PN_T_WIFI_JOIN); wifi(f, PN_WIFI_CONNECTING, "家里", ""); int s = f->n_wifi_scan, l = f->n_wifi_leave; CHECK_INT(fake_trace_n(f, PN_T_WIFI_JOIN), t + 1);
    wifi(f, PN_WIFI_FAILED, "家里", "没找到这个网络"); fake_run(f, 59999); CHECK_INT(f->n_wifi_scan, s); fake_run(f, 1); CHECK_INT(f->n_wifi_scan, s + 1); CHECK(f->n_wifi_leave > l);      /* 先让平台别再连老的 */
    CHECK_INT(fake_trace_n(f, PN_T_WIFI_JOIN), t + 1);                                                                                     /* 断一次只记一次 */
    static const near_t A[] = { { "公司", -60, true } }; scanned(f, A, 1); CHECK_STR(f->wifi_ssid, "公司"); connected(f, "公司"); CHECK_INT(NET(f)->st, PNE_WIFI_ST_UP);
    fake_free(f);
}

PN_TEST(walked_away_from_all_of_them)
{
    fake_t *f = on_air(); put_good(f, "公司", PSK); put_good(f, "家里", PSK2); wifi(f, PN_WIFI_CONNECTING, "家里", ""); fake_run(f, 60000); fake_push_clear(f);
    static const near_t A[] = { { "别人家", -60, true } }; scanned(f, A, 1);
    CHECK_INT(NET(f)->st, PNE_WIFI_ST_IDLE); CHECK_STR(NET(f)->ssid, ""); CHECK_STR(NET(f)->err, "nofound"); CHECK_STR(evt_net(f, -1, "st"), "idle");      /* 说「附近没有」，不再说「家里没连上」 */
    fake_free(f);
}

static int refuse(void *ctx, const char *ssid, const char *psk, bool hidden) { return PN_E_INTERNAL; }
PN_TEST(platform_refuses_to_join)
{
    fake_t *f = on_air(); static pn_radio_port_t R; R = *f->port.radio; R.wifi_join = refuse; put_good(f, "a", PSK);
    f->port.radio = &R; fake_reboot(f); fake_cap(f, PN_CAP_WIFI, true); CHECK_INT(NET(f)->st, PNE_WIFI_ST_FAILED); CHECK_STR(NET(f)->ssid, "a"); CHECK_STR(NET(f)->err, "c6"); fake_run(f, 13000); CHECK_INT(pn_next_due(f->c), INT64_MAX);
    fake_free(f);
}

PN_TEST(events_about_other_networks_are_ignored)
{
    fake_t *f = on_air(); put_good(f, "a", PSK); put(f, "b", PSK2);
    wifi(f, PN_WIFI_FAILED, "a", "密码不对"); CHECK_INT(NET(f)->st, PNE_WIFI_ST_CONNECTING); CHECK_STR(NET(f)->err, ""); connected(f, "a"); CHECK_INT(NET(f)->st, PNE_WIFI_ST_CONNECTING); CHECK_STR(NET(f)->ssid, "b");
    wifi(f, PN_WIFI_OFF, "", ""); CHECK_INT(NET(f)->st, PNE_WIFI_ST_CONNECTING); connected(f, "b"); CHECK_STR(NET(f)->ssid, "b");
    fake_free(f);
}

PN_TEST(radio_chip_gone)
{
    fake_t *f = on_air(); put_good(f, "a", PSK); bool ok = true; int32_t a = 0; int j = f->n_wifi_join; const char *e;
    cJSON *r = fake_rpc(f, "wifi_scan", "", &e); int op = num(r, "op_id"); cJSON_Delete(r); fake_push_clear(f);
    ev_n(f, PN_EV_RADIO_LOST, 0); CHECK_INT(NET(f)->st, PNE_WIFI_ST_OFF); CHECK(traced(f, PN_T_WIFI_JOIN, &ok, &a, NULL)); CHECK(!ok); CHECK_INT(a, PN_TW_WIFI_C6);
    const cJSON *d = fake_push(f, "op_done", 0); CHECK_INT(num(d, "op_id"), op); CHECK(!pn_jb(d, "ok", true));                                 /* 手机不能一直等着 */
    RPC_ERR(f, "wifi_scan", "", "not_supported"); fake_run(f, 600000); CHECK_INT(f->n_wifi_join, j);
    radio_boot(f, "1.0", true); CHECK_INT(f->n_wifi_join, j + 1); connected(f, "a"); CHECK_INT(NET(f)->st, PNE_WIFI_ST_UP);
    int l = f->n_wifi_leave; radio_boot(f, "1.0", true); CHECK_INT(f->n_wifi_join, j + 1); CHECK_INT(f->n_wifi_leave, l); CHECK_INT(NET(f)->st, PNE_WIFI_ST_UP);      /* 只是平台重新对了一遍状态，没断就别动它 */
    fake_free(f);
}

/* ==================== 扫 ==================== */

PN_TEST(scan_for_the_phone)
{
    fake_t *f = on_air(); put_good(f, "家里", PSK); fake_push_clear(f); const char *e;
    cJSON *r = fake_rpc(f, "wifi_scan", "", &e); CHECK_STR(e, "ok"); int op = num(r, "op_id"); CHECK(op > 0); cJSON_Delete(r); int s = f->n_wifi_scan;
    r = fake_rpc(f, "wifi_scan", "", &e); CHECK_INT(num(r, "op_id"), op); CHECK_INT(f->n_wifi_scan, s); cJSON_Delete(r);                        /* 正在扫，合成一次 */
    static const near_t A[] = { { "弱", -88, true }, { "家里", -70, true }, { "家里", -50, true }, { "", -20, false }, { "\xff\xfe", -20, true }, { "两\n行", -20, true }, { "\x7f", -20, true }, { "开着的", -60, false }, { "家里", -80, true } };
    scanned(f, A, 9); const cJSON *l = sub(evt(f, -1), "scan"); CHECK_INT(cJSON_GetArraySize(l), 3);                                           /* 同名只留最强的；没名字、乱码、带换行的不要 */
    const cJSON *a = cJSON_GetArrayItem(l, 0), *b = cJSON_GetArrayItem(l, 1), *c = cJSON_GetArrayItem(l, 2);
    CHECK_STR(pn_js(a, "ssid", ""), "家里"); CHECK_INT(num(a, "rssi"), -50); CHECK(pn_jb(a, "saved", false)); CHECK(pn_jb(a, "up", false)); CHECK(pn_jb(a, "lock", false)); CHECK_STR(pn_js(b, "ssid", ""), "开着的"); CHECK(!pn_jb(b, "lock", true)); CHECK(!pn_jb(b, "saved", true)); CHECK_STR(pn_js(c, "ssid", ""), "弱");
    const cJSON *d = fake_push(f, "op_done", 0); CHECK_INT(num(d, "op_id"), op); CHECK(pn_jb(d, "ok", false)); CHECK_STR(pn_js(d, "op", ""), "wifi_scan"); CHECK_INT(NET(f)->st, PNE_WIFI_ST_UP);
    near_t many[40]; char name[40][8]; for (int i = 0; i < 40; i++) { snprintf(name[i], 8, "w%d", i); many[i] = (near_t){ name[i], -90 + i, true }; }
    RPC_OK(f, "wifi_scan", ""); scanned(f, many, 40); l = sub(evt(f, -1), "scan"); CHECK_INT(cJSON_GetArraySize(l), PN_MAX_SCAN); CHECK_STR(pn_js(cJSON_GetArrayItem(l, 0), "ssid", ""), "w39"); CHECK_STR(pn_js(cJSON_GetArrayItem(l, PN_MAX_SCAN - 1), "ssid", ""), "w24");      /* 留最强的那些 */
    fake_free(f);
}

PN_TEST(scan_that_never_comes_back)
{
    fake_t *f = on_air(); fake_push_clear(f); RPC_OK(f, "wifi_scan", ""); fake_run(f, 24999); CHECK_INT(fake_push_n(f, "op_done"), 0); fake_run(f, 1);
    const cJSON *d = fake_push(f, "op_done", 0); CHECK(!pn_jb(d, "ok", true)); CHECK_STR(pn_js(d, "err", ""), "timeout"); CHECK_INT(evts(f), 0);
    static const near_t A[] = { { "晚到的", -50, true } }; int l = f->n_wifi_leave; scanned(f, A, 1); CHECK_INT(fake_push_n(f, "op_done"), 1); CHECK_INT(evts(f), 0); CHECK_INT(f->n_wifi_leave, l + 1); RPC_OK(f, "wifi_scan", ""); scanned(f, A, 1); CHECK_INT(fake_push_n(f, "op_done"), 2);
    fake_free(f);
}

PN_TEST(when_scanning_is_not_allowed)
{
    fake_t *f = up(); RPC_ERR(f, "wifi_scan", "", "not_supported"); fake_cap(f, PN_CAP_WIFI, true);
    batt(f, 4, false); RPC_ERR(f, "wifi_scan", "", "low_batt"); batt(f, 4, true); ev_n(f, PN_EV_THERMAL, 1); RPC_ERR(f, "wifi_scan", "", "busy"); ev_n(f, PN_EV_THERMAL, 0);
    RPC_OK(f, "settings_set", "{\"set\":{\"wifi_on\":false}}"); int l = f->n_wifi_leave; RPC_OK(f, "wifi_scan", ""); static const near_t A[] = { { "a", -50, true } }; scanned(f, A, 1); CHECK(f->n_wifi_leave > l); CHECK_INT(NET(f)->st, PNE_WIFI_ST_OFF);      /* 开关关着也能帮手机看一眼，看完关掉 */
    fake_free(f);
}

/* ==================== 该停的时候停 ==================== */

PN_TEST(switch_battery_heat)
{
    fake_t *f = on_air(); put_good(f, "a", PSK); int j = f->n_wifi_join, l = f->n_wifi_leave;
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_WIFI_ON, 0, NULL); CHECK_INT(NET(f)->st, PNE_WIFI_ST_OFF); CHECK_INT(f->n_wifi_leave, l + 1); connected(f, "a"); CHECK_INT(NET(f)->st, PNE_WIFI_ST_OFF);
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_WIFI_ON, 0, NULL); CHECK_INT(f->n_wifi_join, j + 1); connected(f, "a"); CHECK_INT(NET(f)->st, PNE_WIFI_ST_UP);
    batt(f, 5, false); CHECK_INT(NET(f)->st, PNE_WIFI_ST_OFF); batt(f, 7, false); CHECK_INT(NET(f)->st, PNE_WIFI_ST_OFF); batt(f, 7, true); CHECK_INT(NET(f)->st, PNE_WIFI_ST_CONNECTING); connected(f, "a");
    ev_n(f, PN_EV_THERMAL, 1); CHECK_INT(NET(f)->st, PNE_WIFI_ST_OFF); ev_n(f, PN_EV_THERMAL, 0); CHECK_INT(NET(f)->st, PNE_WIFI_ST_CONNECTING);
    /* 关着的时候手机让连一个：顺手打开，并且告诉手机开关变了 */
    RPC_OK(f, "settings_set", "{\"set\":{\"wifi_on\":false}}"); fake_push_clear(f); put(f, "b", PSK2); CHECK(pn_set(f->c)->wifi_on); CHECK_STR(f->wifi_ssid, "b"); fake_run(f, 500); CHECK(pn_jb(sub(fake_push(f, "settings_chg", 0), "set"), "wifi_on", false));
    /* 没电时只存着，充上电再连 */
    batt(f, 4, false); j = f->n_wifi_join; put(f, "c", PSK); CHECK_INT(f->n_wifi_join, j); batt(f, 30, true); static const near_t A[] = { { "c", -50, true } }; scanned(f, A, 1); CHECK_STR(f->wifi_ssid, "c");
    fake_free(f);
}

PN_TEST(keeps_awake_only_while_busy)
{
    fake_t *f = on_air(); fake_cap(f, PN_CAP_SLEEP_LIGHT, true); screen(f, PN_SCR_OFF); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);
    put(f, "a", PSK); CHECK_INT(f->sleep, PN_SLEEP_NONE); connected(f, "a"); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);                               /* 连上以后交给 C6，可以睡 */
    RPC_OK(f, "wifi_scan", ""); CHECK_INT(f->sleep, PN_SLEEP_NONE); scanned(f, NULL, 0); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);
    wifi(f, PN_WIFI_CONNECTING, "a", ""); CHECK_INT(f->sleep, PN_SLEEP_NONE); fake_in(f, PN_IN_SET_TOGGLE, PN_SET_WIFI_ON, 0, NULL); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_WIFI_ON, 0, NULL); CHECK_INT(f->sleep, PN_SLEEP_NONE); wipe(f); f->sv.wiping = false; fake_run(f, 2000); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);      /* 连到一半被清空，也不能一直占着 */
    fake_free(f);
}

PN_TEST(a_hundred_switches)
{
    fake_t *f = on_air(); put_good(f, "a", PSK); link(f, false); int j = f->n_wifi_join;
    for (int i = 0; i < 100; i++) { fake_in(f, PN_IN_SET_TOGGLE, PN_SET_WIFI_ON, 0, NULL); fake_in(f, PN_IN_SET_TOGGLE, PN_SET_WIFI_ON, 0, NULL); if (i % 3 == 0) connected(f, "a"); if (i % 7 == 0) fake_run(f, 3000); }
    CHECK_INT(f->n_wifi_join, j + 100); connected(f, "a"); fake_run(f, 5000); CHECK_INT(NET(f)->st, PNE_WIFI_ST_UP); CHECK_INT(pn_next_due(f->c), INT64_MAX); CHECK_INT(N(f)->n, 1); CHECK(pn_settled(f->c));
    fake_free(f);
}

/* ==================== 存 ==================== */

PN_TEST(saved_data_is_damaged)
{
    fake_t *f = on_air(); put_good(f, "aa", PSK); put_good(f, "bb", PSK2); size_t n; const uint8_t *k = kv_wifi(f, &n); uint8_t ok[512]; memcpy(ok, k, n);
    /* 从每一个位置截断、改每一个长度字节，都不许崩、不许越界（有地址检查），认得出来的留下 */
    for (size_t cut = 0; cut <= n; cut++) { f->port.kv->set(&f->port, "wifi", ok, cut); fake_reboot(f); if (cut == n) CHECK_INT(N(f)->n, 2); else CHECK(N(f)->n < 2 || cut == n); }
    for (size_t i = 0; i < n; i++) { uint8_t b[512]; memcpy(b, ok, n); b[i] ^= 0xFF; f->port.kv->set(&f->port, "wifi", b, n); fake_reboot(f); CHECK(N(f)->n <= PN_MAX_WIFI); fake_cap(f, PN_CAP_WIFI, true); fake_run(f, 100); }
    static const uint8_t BAD[] = { 1, 2, 4, 1, 0, 'a', 4, 2, 8, 0xFF, 0xFE, '1', '2', '3', '4', '5', '6', '7', '8' }; f->port.kv->set(&f->port, "wifi", BAD, sizeof BAD); fake_reboot(f); CHECK_INT(N(f)->n, 1); CHECK_STR(N(f)->sv[0].ssid, "a");      /* 名字是乱码的不要，前面好的留着 */
    memset(ok, 0xFF, sizeof ok); f->port.kv->set(&f->port, "wifi", ok, sizeof ok); fake_reboot(f); CHECK_INT(N(f)->n, 0);
    fake_cap(f, PN_CAP_WIFI, true); put_good(f, "cc", PSK); fake_reboot(f); CHECK_INT(N(f)->n, 1);                                             /* 坏了以后照样能重新存 */
    fake_free(f);
}

PN_TEST(writer_busy_stuck_failing)
{
    fake_t *f = on_air(); bool ok = true; size_t n;
    f->kv_fail = 1; put(f, "a", PSK); CHECK(traced(f, PN_T_WIFI_SAVE, &ok, NULL, NULL)); CHECK(!ok); CHECK_HAS(f->last_err, "网络没存住"); fake_run(f, 1000); traced(f, PN_T_WIFI_SAVE, &ok, NULL, NULL); CHECK(ok); CHECK(bytes_has(kv_wifi(f, &n), n, "a"));
    f->lane[PN_LANE_DATA].again = 2; put(f, "b", PSK2); fake_run(f, 5000); const uint8_t *k = kv_wifi(f, &n); CHECK(bytes_has(k, n, PSK2));
    f->lane[PN_LANE_DATA].hold = true; put(f, "c", "ccccccccc"); put(f, "d", "ddddddddd"); fake_run(f, 10000); k = kv_wifi(f, &n); CHECK(!bytes_has(k, n, "ccccccccc"));
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 100); k = kv_wifi(f, &n); CHECK(bytes_has(k, n, "ccccccccc")); CHECK(bytes_has(k, n, "ddddddddd")); CHECK_INT(fake_trace_n(f, PN_T_WIFI_SAVE), 5);      /* 写的时候又改过，接着写一遍 */
    fake_free(f);
}

PN_TEST(power_cuts)
{
    for (int how = FAKE_CUT_SYNCED; how <= FAKE_CUT_TORN; how++) {
        fake_t *f = on_air(); put_good(f, "a", PSK); f->lane[PN_LANE_DATA].hold = true; put(f, "b", PSK2); fake_power_cut(f, (fake_cut_t)how);
        CHECK_INT(N(f)->n, 1); CHECK_STR(N(f)->sv[0].ssid, "a"); fake_cap(f, PN_CAP_WIFI, true); CHECK_STR(f->wifi_psk, PSK);
        fake_free(f);
    }
}

PN_TEST(shutdown_saves_first)
{
    fake_t *f = on_air(); f->lane[PN_LANE_DATA].hold = true; put(f, "a", PSK); pn_power_off(f->c, PN_OFF_USER); fake_run(f, 3000); CHECK_INT(f->off, 0); CHECK_INT(NET(f)->st, PNE_WIFI_ST_OFF);
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 3000); CHECK_INT(f->off, 1); size_t n; const uint8_t *k = kv_wifi(f, &n); CHECK(bytes_has(k, n, PSK)); CHECK_INT(f->n_err, 0);
    fake_free(f);
}

PN_TEST(wipe_leaves_nothing)
{
    fake_t *f = on_air(); put_good(f, "a", PSK); f->lane[PN_LANE_DATA].hold = true; put(f, "b", PSK2); CHECK(pn_settled(f->c));
    wipe(f); CHECK(!pn_settled(f->c)); CHECK_INT(NET(f)->st, PNE_WIFI_ST_OFF); CHECK_STR(NET(f)->ssid, ""); CHECK(!bytes_has((const uint8_t *)N(f), sizeof(pn_net_st_t), PSK)); CHECK(!bytes_has((const uint8_t *)N(f), sizeof(pn_net_st_t), PSK2));
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 100); CHECK(pn_settled(f->c));                                                             /* 在写的那份落了地，才许清小数据 */
    f->n_kv = 0; fake_run(f, 600000); size_t n; CHECK(!kv_wifi(f, &n)); CHECK_INT(f->n_err, 0);                                               /* 清完不会再写回去 */
    f->sv.wiping = false; fake_run(f, 60000); CHECK_INT(NET(f)->st, PNE_WIFI_ST_IDLE);                                                         /* 没重启也能接着用 */
    put(f, "c", PSK); fake_run(f, 100); CHECK(bytes_has(kv_wifi(f, &n), n, "c"));
    fake_free(f);
}

PN_TEST(failed_write_from_before_the_wipe)
{
    fake_t *f = on_air(); f->lane[PN_LANE_DATA].hold = true; put(f, "旧的", PSK); wipe(f); f->kv_fail = 1; f->lane[PN_LANE_DATA].hold = false; fake_run(f, 10000);
    size_t n; CHECK(!kv_wifi(f, &n)); CHECK_INT(f->n_err, 0); CHECK(pn_settled(f->c));                                                         /* 清空以前的那份没写成：正好，别再写一遍 */
    fake_free(f);
}

PN_TEST(new_network_right_after_wipe)
{
    fake_t *f = on_air(); f->lane[PN_LANE_DATA].hold = true; put(f, "旧的", PSK); wipe(f); f->sv.wiping = false; put(f, "新的", PSK2);
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 100); size_t n; const uint8_t *k = kv_wifi(f, &n); CHECK(bytes_has(k, n, "新的")); CHECK(!bytes_has(k, n, "旧的"));      /* 旧的写盘回来，不能把新的吞掉 */
    fake_free(f);
}

/* ==================== 平台的说法 ==================== */

PN_TEST(every_reason_the_platform_gives)
{
    for (int r = 0; r < 256; r++) {
        bool auth; const char *w = ru_wifi_why(r, &auth); if (r > 40 && r < 200) continue;
        fake_t *f = on_air(); put(f, "a", PSK); wifi(f, PN_WIFI_FAILED, "a", w); const char *want = auth ? "psk" : r == 201 ? "nofound" : w;
        if (strcmp(NET(f)->err, want)) PN_FAIL_("原因 %d「%s」认成了「%s」", r, w, NET(f)->err);
        pn_row_vm_t v[2]; CHECK_INT(pn_net_rows(f->c, v, 2), 2); CHECK_STR(v[1].value, "正在连"); row_fits(&v[1]);                 /* 还在试：右边写着「正在连」，下面最窄 */
        fake_run(f, 10000); CHECK_INT(!!(N(f)->sv[0].flags & PN_NET_BAD), auth); pn_net_rows(f->c, v, 2); row_fits(&v[1]);
        fake_free(f);
    }
    /* 明明要密码却没给：平台说的是「加密方式不支持」 */
    fake_t *f = on_air(); bool auth; RPC_OK(f, "wifi_set", "{\"ssid\":\"a\"}"); wifi(f, PN_WIFI_FAILED, "a", ru_wifi_why(211, &auth)); CHECK_STR(NET(f)->err, "psk"); fake_free(f);
}

PN_TEST(reasons_written_in_platform_source)
{
    FILE *fp = fopen("firmware/p4/components/plat_radio/radio_wifi.c", "r"); REQUIRE(fp); static char t[65536]; size_t n = fread(t, 1, sizeof t - 1, fp); t[n] = 0; fclose(fp);
    CHECK(strstr(t, "\"没拿到地址\"") != NULL); CHECK(strstr(t, "\"Wi-Fi 打不开\"") != NULL); CHECK(strstr(t, "\"连接超时\"") != NULL);               /* 平台换了说法，这里要跟着改 */
    fake_t *f = on_air(); bool ok = true; int32_t a = 0; put(f, "a", PSK); wifi(f, PN_WIFI_FAILED, "a", "没拿到地址"); CHECK_STR(NET(f)->err, "no_ip"); fake_run(f, 10000); CHECK(traced(f, PN_T_WIFI_IP, &ok, &a, NULL)); CHECK(!ok); CHECK_INT(a, PN_TW_WIFI_NO_IP);
    put(f, "a", PSK); wifi(f, PN_WIFI_FAILED, "a", "Wi-Fi 打不开"); CHECK_STR(NET(f)->err, "c6");
    fake_free(f);
}

/* ==================== 画面 ==================== */

PN_TEST(network_page)
{
    fake_t *f = on_air(); put_good(f, "家里", PSK); put_good(f, "公司", PSK2); put(f, "坏的", "wrongpass"); wifi(f, PN_WIFI_FAILED, "坏的", "密码不对"); fake_run(f, 10000); CHECK_STR(f->wifi_ssid, "公司"); connected(f, "公司"); int s = f->n_wifi_scan;
    fake_in(f, PN_IN_GO, PN_PG_WIFI, 0, NULL); const pn_list_vm_t *l = &fake_m(f)->list;
    CHECK_STR(l->title, "网络"); CHECK_INT(f->n_wifi_scan, s + 1); CHECK(l->busy); CHECK_STR(l->main.label, "正在找…"); CHECK(!l->main.on); CHECK_HAS(l->foot, "密码不会显示");        /* 打开就找一遍 */
    static const near_t A[] = { { "公司", -50, true }, { "家里", -80, true }, { "隔壁", -60, true }, { "店里", -65, false } }; scanned(f, A, 4);
    CHECK(!l->busy); CHECK_STR(l->main.label, "再找一遍"); CHECK(l->main.on); CHECK_INT(l->n, 6);
    CHECK_STR(l->rows[0].id, "wifi_on"); CHECK_INT(l->rows[0].kind, PN_ROW_SWITCH); CHECK(l->rows[0].on); CHECK_INT(l->rows[0].arg, PN_SET_WIFI_ON); CHECK_STR(l->rows[0].sub, "已连接");
    CHECK_STR(l->rows[1].title, "公司"); CHECK(l->rows[1].on); CHECK_STR(l->rows[1].value, "已连接"); CHECK_STR(l->rows[1].sub, "信号强"); CHECK_INT(l->rows[1].arg, 0);      /* 正在用的排第一 */
    CHECK_STR(row_sub(f, "家里"), "存过 · 在附近"); CHECK_STR(row_sub(f, "坏的"), "密码不对，在手机 App 里重填"); CHECK_STR(row_sub(f, "隔壁"), "要密码，在手机 App 里填"); CHECK_STR(row_sub(f, "店里"), "没有密码，在手机 App 里添加"); rows_fit(f);
    s = f->n_wifi_scan; CHECK(fake_gesture(f, PN_G_LEFT, 0)); CHECK_INT(f->n_wifi_scan, s + 1); scanned(f, A, 4);                                /* 左键 = 再找一遍 */
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_WIFI_ON, 0, NULL); CHECK_INT(l->n, 1); CHECK_STR(l->rows[0].sub, "关着"); CHECK(!l->main.on); CHECK(!fake_gesture(f, PN_G_LEFT, 0)); fake_in(f, PN_IN_SET_TOGGLE, PN_SET_WIFI_ON, 0, NULL);
    batt(f, 4, false); fake_in(f, PN_IN_GO, PN_PG_WIFI, 0, NULL); CHECK_STR(l->rows[0].sub, "电量太低，先停了"); batt(f, 50, true); ev_n(f, PN_EV_THERMAL, 1); fake_in(f, PN_IN_GO, PN_PG_WIFI, 0, NULL); CHECK_STR(l->rows[0].sub, "有点热，先停了"); ev_n(f, PN_EV_THERMAL, 0);
    ev_n(f, PN_EV_RADIO_LOST, 0); fake_in(f, PN_IN_GO, PN_PG_WIFI, 0, NULL); CHECK_INT(l->n, 1); CHECK_STR(l->rows[0].title, "Wi-Fi 现在用不了"); CHECK(!l->main.on); rows_fit(f);
    fake_free(f);
}

PN_TEST(rows_after_failing)
{
    fake_t *f = on_air(); static const near_t A[] = { { "a", -50, true }, { "b", -60, true } }; put_good(f, "a", PSK); put_good(f, "b", PSK); fake_reboot(f); fake_run(f, 500); fake_cap(f, PN_CAP_WIFI, true); scanned(f, A, 2); fake_run(f, 25000);
    wifi(f, PN_WIFI_FAILED, "b", "没找到这个网络"); fake_run(f, 10000); CHECK_INT(NET(f)->st, PNE_WIFI_ST_FAILED); pn_row_vm_t r[4];
    CHECK_INT(pn_net_rows(f->c, r, 4), 3); CHECK_STR(r[0].sub, "没连上"); CHECK_STR(r[1].title, "b"); CHECK_STR(r[1].sub, "附近找不到它"); CHECK_STR(r[2].title, "a"); CHECK_STR(r[2].sub, "存过 · 在附近");      /* 原因只写在刚试的那个下面 */
    fake_free(f);
    f = on_air(); put(f, "x", PSK); wifi(f, PN_WIFI_FAILED, "x", "密码不对"); fake_run(f, 10000); put(f, "y", PSK); wifi(f, PN_WIFI_FAILED, "y", "密码不对"); fake_run(f, 10000);
    RPC_OK(f, "wifi_del", "{\"ssid\":\"y\"}"); CHECK_INT(pn_net_rows(f->c, r, 4), 2); CHECK_STR(r[0].sub, "没连上"); CHECK_STR(r[1].sub, "密码不对，在手机 App 里重填");
    fake_free(f);
}

PN_TEST(tapping_rows)
{
    fake_t *f = on_air(); put_good(f, "家里", PSK); put_good(f, "公司", PSK2); fake_in(f, PN_IN_GO, PN_PG_WIFI, 0, NULL); static const near_t A[] = { { "隔壁", -60, true } }; scanned(f, A, 1); int j = f->n_wifi_join;
    fake_in(f, PN_IN_WIFI_JOIN, 0, 0, "家里"); CHECK_INT(f->n_wifi_join, j + 1); CHECK_STR(f->wifi_ssid, "家里"); connected(f, "家里");                        /* 存过的：点了就连 */
    fake_in(f, PN_IN_WIFI_JOIN, 0, 0, "隔壁"); CHECK_INT(f->n_wifi_join, j + 1); CHECK_STR(f->sv.confirm_title, "要在手机上填密码"); CHECK_HAS(f->sv.confirm_body, "「隔壁」还没存过"); CHECK_STR(f->sv.confirm_yes, "在手机上打开");
    fake_answer(f, true); CHECK_INT(f->sv.n_act, 1); CHECK_INT(f->sv.act[0].run, PNE_RUN_OPEN_PHONE); CHECK_STR(f->sv.act_arg[0], "wifi:隔壁");                  /* 没存过的：手机弹出输密码 */
    link(f, false); fake_in(f, PN_IN_WIFI_JOIN, 0, 0, "隔壁"); CHECK_HAS(f->sv.confirm_body, "先连上手机"); CHECK_STR(f->sv.confirm_yes, "知道了"); fake_answer(f, true); CHECK_INT(f->sv.n_act, 1); link(f, true);
    fake_in(f, PN_IN_WIFI_JOIN, 0, 0, "家里"); CHECK_STR(f->sv.confirm_title, "忘掉「家里」？"); fake_answer(f, false); CHECK_INT(N(f)->n, 2); CHECK_INT(NET(f)->st, PNE_WIFI_ST_UP);       /* 正连着的再点：问要不要忘掉 */
    fake_in(f, PN_IN_WIFI_FORGET, 0, 0, "家里"); fake_answer(f, true); CHECK_INT(N(f)->n, 1); CHECK_STR(f->wifi_ssid, "公司");
    fake_in(f, PN_IN_WIFI_FORGET, 0, 0, "没有的"); CHECK(!f->sv.confirm_on); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); fake_in(f, PN_IN_WIFI_JOIN, 0, 0, ""); CHECK(!f->sv.confirm_on);
    fake_free(f);
}

PN_TEST(question_outlives_the_network)
{
    fake_t *f = on_air(); put_good(f, "a", PSK); fake_in(f, PN_IN_WIFI_FORGET, 0, 0, "a"); RPC_OK(f, "wifi_del", "{\"ssid\":\"a\"}"); fake_answer(f, true); CHECK_INT(N(f)->n, 0);      /* 弹着框的时候手机先删了 */
    put_good(f, "b", PSK); fake_in(f, PN_IN_WIFI_FORGET, 0, 0, "b"); wipe(f); fake_answer(f, true); CHECK_INT(N(f)->n, 0);
    fake_free(f);
}

PN_TEST(opening_the_page_helps)
{
    fake_t *f = on_air(); put_good(f, "a", PSK); put_good(f, "b", PSK); fake_reboot(f); fake_cap(f, PN_CAP_WIFI, true); scanned(f, NULL, 0); int s = f->n_wifi_scan, j = f->n_wifi_join; CHECK_INT(NET(f)->st, PNE_WIFI_ST_IDLE);
    fake_run(f, 31000); fake_in(f, PN_IN_GO, PN_PG_WIFI, 0, NULL); CHECK_INT(f->n_wifi_scan, s + 1); static const near_t A[] = { { "a", -60, true } }; scanned(f, A, 1); CHECK_INT(f->n_wifi_join, j + 1); CHECK_STR(f->wifi_ssid, "a");      /* 不用等一分钟 */
    wifi(f, PN_WIFI_FAILED, "a", "路由器拒绝"); CHECK_STR(row_sub(f, "a"), "路由器拒绝"); fake_run(f, 10000); CHECK_STR(row_sub(f, "a"), "路由器拒绝"); CHECK_STR(fake_m(f)->list.rows[0].sub, "没连上");
    s = f->n_wifi_scan; j = f->n_wifi_join; fake_in(f, PN_IN_GO, PN_PG_SETTINGS, 0, NULL); fake_in(f, PN_IN_GO, PN_PG_WIFI, 0, NULL); CHECK_INT(f->n_wifi_scan, s); CHECK_INT(f->n_wifi_join, j + 1);      /* 刚扫过：不重扫，直接再试 */
    connected(f, "a"); fake_run(f, 31000); fake_in(f, PN_IN_GO, PN_PG_SETTINGS, 0, NULL); fake_in(f, PN_IN_GO, PN_PG_WIFI, 0, NULL); CHECK_INT(f->n_wifi_scan, s + 1);                                /* 连着的时候打开，列表也要是新的 */
    fake_free(f);
}

PN_TEST(control_centre_uses_the_same_rows)
{
    fake_t *f = on_air(); for (int i = 0; i < 5; i++) { char s[4] = { 'a', (char)('0' + i), 0, 0 }; put_good(f, s, PSK); } pn_row_vm_t r[8]; int s = f->n_wifi_scan;
    CHECK_INT(pn_net_rows(f->c, r, 8), 6); fake_settle(f); CHECK_INT(f->n_wifi_scan, s + 1); static const near_t A[] = { { "x", -40, true }, { "y", -41, true }, { "z", -42, true } }; scanned(f, A, 3);       /* 打开控制中心也顺便找一遍 */
    CHECK_INT(pn_net_rows(f->c, r, 8), 8); CHECK_STR(r[1].id, "a4"); CHECK_STR(r[6].id, "x"); CHECK_STR(r[7].id, "y"); fake_settle(f); CHECK_INT(f->n_wifi_scan, s + 1); CHECK_INT(pn_net_rows(f->c, r, 1), 1); CHECK_INT(pn_net_rows(f->c, r, 0), 0);
    CHECK_INT(pn_net_rows(f->c, r, 3), 3); CHECK_STR(r[1].id, "a4"); CHECK_STR(r[2].id, "a3");                                              /* 地方不够就少放几行，不盖掉前面的 */
    fake_run(f, 60000); pn_net_rows(f->c, r, 8); fake_settle(f); CHECK_INT(f->n_wifi_scan, s + 2); scanned(f, A, 3);
    /* 翻到那一面时 ux 还会自己发一次「扫」。开关关着时既不扫也不振，人只是看一眼；开着但扫不了（电量太低、太热）才振一下 */
    int fx = f->sv.fx[PN_HAP_EDGE]; RPC_OK(f, "settings_set", "{\"set\":{\"wifi_on\":false}}"); fake_in(f, PN_IN_WIFI_SCAN, 0, 0, NULL); CHECK_INT(f->n_wifi_scan, s + 2); CHECK_INT(f->sv.fx[PN_HAP_EDGE], fx);
    RPC_OK(f, "settings_set", "{\"set\":{\"wifi_on\":true}}"); fake_in(f, PN_IN_WIFI_SCAN, 0, 0, NULL); CHECK_INT(f->n_wifi_scan, s + 3); CHECK_INT(f->sv.fx[PN_HAP_EDGE], fx); scanned(f, A, 3);
    batt(f, 4, false); fx = f->sv.fx[PN_HAP_EDGE]; fake_in(f, PN_IN_WIFI_SCAN, 0, 0, NULL); CHECK_INT(f->n_wifi_scan, s + 3); CHECK_INT(f->sv.fx[PN_HAP_EDGE], fx + 1);
    fake_free(f);
}

PN_MAIN()
