/* 整机状态：每个字段、什么时候推、对时、第几次开机 */
#include "sys_test.h"
#include "pn_diag_gen.h"

static int n_state(fake_t *f) { return fake_push_n(f, "state"); }
static const cJSON *last(fake_t *f) { return fake_push(f, "state", -1); }

/* ==================== 内容 ==================== */

PN_TEST(every_field)
{
    fake_t *f = up(); pn_ev_t e = { .type = PN_EV_BATT }; const char *err;
    e.u.batt.pct = 12; e.u.batt.mv = 3610; e.u.batt.ext = false; e.u.batt.temp_c = 33; fake_ev(f, e);
    radio_boot(f, "1.2.3", true); ev_n(f, PN_EV_ANCS_STATE, PN_ANCS_READY);
    f->sv.rec_on = true; PN_COPY(f->sv.rec_id, "rc-1"); bus(f, PN_BUS_REC, 1);
    f->sv.fs.unsynced = 2; f->sv.cal_rev = 31; f->sv.todo_rev = 32; f->sv.badge_rev = 33;
    RPC_OK(f, "settings_set", "{\"set\":{\"bri\":1}}");
    fake_run(f, 61000);
    cJSON *r = fake_rpc(f, "state_get", "", &err); CHECK_STR(err, "ok"); REQUIRE(r);
    CHECK(sub(r, "type") == NULL);                                                                       /* 应答里不带推送的类型名 */
    CHECK_INT(num(r, "boot_id"), 1); CHECK_STR(pn_js(r, "boot_why", ""), "power_on"); CHECK_INT(num(r, "up_s"), (int)(pn_now(f->c) / 1000));
    CHECK_INT(num(r, "batt"), 12); CHECK_INT(num(r, "batt_mv"), 3610); CHECK(!pn_jb(r, "ext_power", true)); CHECK(pn_jb(r, "low", false)); CHECK_INT(num(r, "temp"), 33); CHECK(pn_jb(r, "screen", false));
    CHECK_STR(pn_js(sub(r, "net"), "st", ""), "off");                                                    /* 假平台默认没有 Wi-Fi 能力 */
    CHECK_STR(pn_js(sub(r, "fs"), "st", ""), "ok"); CHECK_INT(num(sub(r, "fs"), "unsynced"), 2); CHECK_INT(num(sub(r, "fs"), "free_min"), 1860);
    CHECK_STR(pn_js(sub(r, "fw"), "p4", ""), pn_cfg(f->c)->fw_p4); CHECK_STR(pn_js(sub(r, "fw"), "c6", ""), "1.2.3"); CHECK_STR(pn_js(sub(r, "fw"), "core", ""), pn_cfg(f->c)->fw_p4); CHECK(sub(sub(r, "fw"), "res") != NULL);
    CHECK_STR(pn_js(r, "rec", ""), "rc-1"); CHECK(pn_jb(r, "ancs", false)); CHECK(pn_jb(r, "time_ok", false)); CHECK_INT(num(r, "pending"), 0);
    const cJSON *v = sub(r, "revs"); CHECK_INT(num(v, "cal"), 31); CHECK_INT(num(v, "todo"), 32); CHECK_INT(num(v, "badge"), 33); CHECK_INT(num(v, "set"), 2); CHECK_INT(num(v, "call"), 2);
    cJSON_Delete(r);
    fake_free(f);
}

PN_TEST(unknowns_are_left_out)
{
    fake_t *f = fake_new(NULL); const char *err; f->epoch_ok = false; f->sv.screen = PN_SCR_AOD; fake_boot(f, PN_BOOT_WDT);
    cJSON *r = fake_rpc(f, "state_get", "", &err); REQUIRE(r);
    CHECK_STR(pn_js(r, "boot_why", ""), "wdt"); CHECK_INT(num(r, "batt"), 0); CHECK_INT(num(r, "batt_mv"), 0); CHECK(sub(r, "temp") == NULL); CHECK(sub(r, "rec") == NULL);
    CHECK(!pn_jb(r, "time_ok", true)); CHECK(!pn_jb(r, "screen", true)); CHECK(!pn_jb(r, "ancs", true)); CHECK(!pn_jb(r, "low", true));
    cJSON_Delete(r);
    fake_free(f);
}

/* ==================== 什么时候推 ==================== */

PN_TEST(first_push_then_merge)
{
    fake_t *f = up();
    fake_run(f, 5000); fake_push_clear(f);
    link(f, false); batt(f, 50, false); fake_run(f, 5000); CHECK_INT(n_state(f), 0);                      /* 没连着不推 */
    link(f, true); CHECK_INT(n_state(f), 1); CHECK_INT(num(last(f), "batt"), 50);                         /* 刚连上马上推一次 */
    CHECK_INT(f->sv.push[f->sv.n_push - 1].flags, PN_P_STATE_FLAGS);
    fake_run(f, 5000); int n = n_state(f);
    batt(f, 49, false); f->sv.rec_on = true; bus(f, PN_BUS_REC, 1); bus(f, PN_BUS_FS, 0); batt(f, 48, false); bus(f, PN_BUS_AGENDA, 0);
    fake_run(f, 1999); CHECK_INT(n_state(f), n);
    fake_run(f, 1); CHECK_INT(n_state(f), n + 1); CHECK_INT(num(last(f), "batt"), 48); CHECK(sub(last(f), "rec") != NULL);      /* 两秒内的合成一次，内容是最新的 */
    fake_run(f, 30000); CHECK_INT(n_state(f), n + 1);                                                    /* 没变化就不推 */
    ev_n(f, PN_EV_ANCS_STATE, PN_ANCS_READY); ev_n(f, PN_EV_ANCS_STATE, PN_ANCS_READY); fake_run(f, 3000); CHECK_INT(n_state(f), n + 2); CHECK(pn_jb(last(f), "ancs", false));
    fake_free(f);
}

PN_TEST(screen_counts_only_on_and_off)
{
    fake_t *f = up(); fake_run(f, 5000); link(f, true); fake_run(f, 5000); int n = n_state(f);
    screen(f, PN_SCR_DIM); screen(f, PN_SCR_ON); fake_run(f, 3000); CHECK_INT(n_state(f), n);
    screen(f, PN_SCR_OFF); fake_run(f, 3000); CHECK_INT(n_state(f), n + 1); CHECK(!pn_jb(last(f), "screen", true));
    screen(f, PN_SCR_AOD); fake_run(f, 3000); CHECK_INT(n_state(f), n + 1);                               /* 常显不算亮 */
    screen(f, PN_SCR_ON); fake_run(f, 3000); CHECK_INT(n_state(f), n + 2);
    fake_free(f);
}

PN_TEST(beat_every_ten_minutes_without_a_timer)
{
    fake_t *f = up(); fake_run(f, 5000); link(f, true); fake_run(f, 5000); int n = n_state(f);
    CHECK_INT(pn_next_due(f->c), INT64_MAX);                                                             /* 没排定时器：睡着的整机不会为它醒 */
    fake_run(f, 8LL * 60000); CHECK_INT(n_state(f), n);
    fake_run(f, 3LL * 60000); CHECK_INT(n_state(f), n + 1);
    fake_run(f, 60LL * 60000); CHECK_INT(n_state(f), n + 7);
    link(f, false); fake_run(f, 30LL * 60000); CHECK_INT(n_state(f), n + 7);
    fake_free(f);
}

/* ==================== 对时 ==================== */

PN_TEST(time_set_checks_range)
{
    fake_t *f = up(); const int64_t was = pn_epoch(f->c);
    RPC_ERR(f, "time_set", "{\"epoch_ms\":1000,\"tz_min\":480}", "bad_field:epoch_ms"); RPC_ERR(f, "time_set", "{\"epoch_ms\":-5,\"tz_min\":480}", "bad_field:epoch_ms");
    RPC_ERR(f, "time_set", "{\"epoch_ms\":4102444800001,\"tz_min\":480}", "bad_field:epoch_ms"); RPC_ERR(f, "time_set", "{\"epoch_ms\":1e300,\"tz_min\":480}", "bad_field:epoch_ms");
    RPC_ERR(f, "time_set", "{\"tz_min\":480}", "bad_field:epoch_ms"); RPC_ERR(f, "time_set", "{\"epoch_ms\":\"now\",\"tz_min\":480}", "bad_field:epoch_ms");
    RPC_ERR(f, "time_set", "{\"epoch_ms\":1795000000000,\"tz_min\":841}", "bad_field:tz_min"); RPC_ERR(f, "time_set", "{\"epoch_ms\":1795000000000,\"tz_min\":-721}", "bad_field:tz_min"); RPC_ERR(f, "time_set", "{\"epoch_ms\":1795000000000}", "bad_field:tz_min");
    CHECK_INT(pn_epoch(f->c), was); CHECK_INT(pn_tz(f->c), 480);
    fake_free(f);
}

PN_TEST(time_set_tells_everyone)
{
    fake_t *f = up(); int32_t a = 0, b = 0;
    fake_run(f, 500);
    const int64_t was = pn_epoch(f->c);
    char j[96]; snprintf(j, sizeof j, "{\"epoch_ms\":%lld,\"tz_min\":540}", (long long)(was + 2500));
    ear_clear(f); RPC_OK(f, "time_set", j);
    CHECK_INT(pn_epoch(f->c), was + 2500); CHECK_INT(pn_tz(f->c), 540); CHECK(heard(f, PN_BUS_TIME_SET) >= 1);
    CHECK(traced(f, PN_T_TIME_SET, NULL, &a, &b)); CHECK_INT(a, 2500); CHECK_INT(b, 0);
    fake_run(f, 90000); snprintf(j, sizeof j, "{\"epoch_ms\":%lld,\"tz_min\":540}", (long long)(pn_epoch(f->c) - 86400000LL * 40)); RPC_OK(f, "time_set", j);      /* 往回调四十天 */
    traced(f, PN_T_TIME_SET, NULL, &a, &b); CHECK_INT(a, INT32_MIN); CHECK_INT(b, 90);                    /* 埋点只有 32 位，别绕回正数 */
    CHECK(pn_epoch(f->c) < was);
    fake_run(f, 2000); fake_reboot(f); CHECK_INT(pn_tz(f->c), 540);                                       /* 重启后还按这个时区显示 */
    doc(f, "st/state.json", "{\"tz\":99999}"); fake_reboot(f); CHECK_INT(pn_tz(f->c), 480);               /* 存的不像话：用默认 */
    doc(f, "st/state.json", "[3]"); fake_reboot(f); CHECK_INT(pn_tz(f->c), 480);
    fake_free(f);
}

PN_TEST(asks_for_time_a_few_times)
{
    fake_t *f = fake_new(NULL); f->epoch_ok = false; f->sv.linked = false; fake_boot(f, PN_BOOT_POWER_ON); int32_t a = 0;
    radio_boot(f, "1.0.0", false); CHECK(traced(f, PN_T_TIME_LOST, NULL, &a, NULL)); CHECK_INT(a, 1);
    fake_run(f, 60000); CHECK_INT(fake_push_n(f, "time_req"), 0);
    link(f, true); fake_run(f, 2999); CHECK_INT(fake_push_n(f, "time_req"), 0);                           /* 手机连上后本来就会先对时，等它一会儿 */
    fake_run(f, 1); CHECK_INT(fake_push_n(f, "time_req"), 1); CHECK_STR(pn_js(fake_push(f, "time_req", 0), "why", ""), "power");
    fake_run(f, 30000); CHECK_INT(fake_push_n(f, "time_req"), 2); fake_run(f, 300000); CHECK_INT(fake_push_n(f, "time_req"), 3);
    fake_run(f, 3LL * 3600000); CHECK_INT(fake_push_n(f, "time_req"), 3);                                 /* 够次数就算了 */
    link(f, false); link(f, true); fake_run(f, 3000); CHECK_INT(fake_push_n(f, "time_req"), 4);           /* 重新连上再问，次数重新数 */
    fake_run(f, 30000); CHECK_INT(fake_push_n(f, "time_req"), 5);
    RPC_OK(f, "time_set", "{\"epoch_ms\":1795674300000,\"tz_min\":480}"); CHECK(pn_epoch(f->c) != 0); fake_run(f, 3600000); CHECK_INT(fake_push_n(f, "time_req"), 5);
    CHECK(pn_jb(last(f), "time_ok", false));
    fake_free(f);
}

PN_TEST(no_asking_when_phone_is_quick)
{
    fake_t *f = fake_new(NULL); f->epoch_ok = false; f->sv.linked = false; fake_boot(f, PN_BOOT_POWER_ON);
    link(f, true); fake_run(f, 800); RPC_OK(f, "time_set", "{\"epoch_ms\":1795674300000,\"tz_min\":480}"); fake_run(f, 600000); CHECK_INT(fake_push_n(f, "time_req"), 0);
    fake_free(f);
}

PN_TEST(radio_restart)
{
    fake_t *f = up(); int32_t a = 0, b = 0;
    fake_run(f, 400); radio_boot(f, "1.0.0", false); CHECK(traced(f, PN_T_BOOT_C6, NULL, &a, &b)); CHECK_INT(a, 400); CHECK_INT(b, 0);
    CHECK_INT(fake_trace_n(f, PN_T_TIME_LOST), 0);                                                       /* P4 这边还有钟，会补给它，不算丢 */
    f->epoch_ok = false; radio_boot(f, "1.0.1", false); traced(f, PN_T_BOOT_C6, NULL, NULL, &b); CHECK_INT(b, 1);
    CHECK(traced(f, PN_T_TIME_LOST, NULL, &a, NULL)); CHECK_INT(a, 2); CHECK_STR(pn_fw(f->c)->c6, "1.0.1");
    fake_run(f, 3000); CHECK_STR(pn_js(fake_push(f, "time_req", 0), "why", ""), "radio");
    pn_ev_t e = { .type = PN_EV_RADIO_BOOT }; memset(e.u.radio.fw, 'x', sizeof e.u.radio.fw); e.u.radio.time_valid = true; fake_ev(f, e); CHECK(strlen(pn_fw(f->c)->c6) < sizeof pn_fw(f->c)->c6);      /* 没收尾的版本号 */
    fake_free(f);
}

/* 没起来和断了是两回事，手机上的诊断给的话不一样 */
PN_TEST(radio_lost)
{
    fake_t *f = up(); int32_t a = 0, b = 0; bool ok = true;
    ev_n(f, PN_EV_RADIO_LOST, 0); CHECK(traced(f, PN_T_BOOT_C6, &ok, &a, NULL)); CHECK(!ok); CHECK_INT(a, PN_E_TIMEOUT); CHECK_INT(fake_trace_n(f, PN_T_C6_LOST), 0);
    radio_boot(f, "1.0.0", true); CHECK(traced(f, PN_T_BOOT_C6, &ok, NULL, &b)); CHECK(ok); CHECK_INT(b, 0);                                   /* 后来又起来了，要补一条成功的 */
    ev_n(f, PN_EV_RADIO_LOST, 11000); CHECK(traced(f, PN_T_C6_LOST, NULL, &a, &b)); CHECK_INT(a, 1); CHECK_INT(b, 11000); CHECK_INT(fake_trace_n(f, PN_T_BOOT_C6), 2);
    radio_boot(f, "1.0.0", true); ev_n(f, PN_EV_RADIO_LOST, 40); traced(f, PN_T_C6_LOST, NULL, &a, &b); CHECK_INT(a, 2); CHECK_INT(b, 40);      /* 升级时平台自己重建，照记，靠毫秒数分 */
    fake_free(f);
}

/* ==================== 第几次开机 ==================== */

PN_TEST(boot_id_goes_up)
{
    fake_t *f = up(); int32_t a = -1, b = -1;
    CHECK_INT(pn_boot_id(f->c), 1); CHECK_INT(pn_boot_id(f->c), 1);
    CHECK(traced(f, PN_T_BOOT_START, NULL, &a, &b)); CHECK_INT(a, PN_BOOT_POWER_ON); CHECK_INT(b, 1);
    fake_reboot(f); CHECK_INT(pn_boot_id(f->c), 2);
    fake_power_cut(f, FAKE_CUT_SYNCED); CHECK_INT(pn_boot_id(f->c), 3);
    uint32_t n = UINT32_MAX; f->port.kv->set(&f->port, PN_KV_BOOT_N, &n, sizeof n); fake_reboot(f); CHECK_INT(pn_boot_id(f->c), 1);              /* 到头了从 1 来，0 留给「没有」 */
    f->port.kv->set(&f->port, PN_KV_BOOT_N, "x", 1); fake_reboot(f); CHECK_INT(pn_boot_id(f->c), 1);                                          /* 长度不对 */
    fake_free(f);
}

PN_TEST(boot_id_when_it_cannot_be_saved)
{
    fake_t *f = fake_new(NULL); f->kv_fail = 1; fake_boot(f, PN_BOOT_POWER_ON);
    CHECK_INT(pn_boot_id(f->c), 1); CHECK_HAS(f->last_err, "开机序号没存住");
    fake_free(f);
}

/* ==================== 清空 ==================== */

PN_TEST(wipe_stops_pushing)
{
    fake_t *f = up(); ev_n(f, PN_EV_ANCS_STATE, PN_ANCS_READY); batt(f, 40, false); fake_run(f, 100);
    fake_push_clear(f); wipe(f);
    batt(f, 39, false); fake_run(f, 20LL * 60000); CHECK_INT(n_state(f), 0); CHECK_INT(fake_push_n(f, "time_req"), 0);
    f->sv.wiping = false; const char *e; cJSON *r = fake_rpc(f, "state_get", "", &e); CHECK(!pn_jb(r, "ancs", true)); CHECK_INT(num(r, "batt"), 39); cJSON_Delete(r);
    fake_free(f);
}

PN_TEST(hundred_reconnects)
{
    fake_t *f = up(); fake_run(f, 3000); fake_push_clear(f);
    for (int i = 0; i < 100; i++) { link(f, false); link(f, true); fake_push_clear(f); fake_run(f, 100); }
    fake_run(f, 5000); CHECK_INT(n_state(f), 0); CHECK_INT(pn_next_due(f->c), INT64_MAX);
    fake_free(f);
}

PN_MAIN()
