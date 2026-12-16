/* 电量、过热、关机和重启、让不让整机睡、找背夹 */
#include "sys_test.h"
#include "pn_diag_gen.h"

static int n_allow; static pn_sys_port_t SPY; static void (*real_allow)(void *, pn_sleep_t, int64_t);
static void spy_allow(void *ctx, pn_sleep_t lv, int64_t at) { n_allow++; real_allow(ctx, lv, at); }
/* 数一数平台被叫了几次 allow_sleep */
static fake_t *up_spy(bool clock)
{
    fake_t *f = fake_new(NULL);
    f->epoch_ok = clock;
    SPY = *f->port.sys; real_allow = SPY.allow_sleep; SPY.allow_sleep = spy_allow; f->port.sys = &SPY; n_allow = 0;
    fake_boot(f, PN_BOOT_POWER_ON);
    return f;
}
static void nudge(fake_t *f) { bus(f, PN_BUS_CARD, 0); }                       /* 随便来一件事，让它重看一遍 */
static void nothing(pn_core_t *c, void *arg) { }
static void hot(fake_t *f, bool on) { ev_n(f, PN_EV_THERMAL, on); }
static bool noticing(fake_t *f) { return pn_page(f->c) == PN_PG_NOTICE; }

/* ==================== 电量 ==================== */

PN_TEST(battery_is_passed_on)
{
    fake_t *f = up();
    CHECK_INT(pn_batt(f->c), -1); CHECK(!pn_batt_low(f->c)); CHECK(!pn_batt_crit(f->c)); CHECK(!pn_ext_power(f->c));      /* 还没测到不算没电 */
    ear_clear(f); batt(f, 50, false);
    CHECK_INT(pn_batt(f->c), 50); CHECK_INT(heard_n(f, PN_BUS_BATT), 50); CHECK_INT(f->batt_sent, 50); CHECK_INT(pn_batt_temp(f->c), 31); CHECK_INT(pn_batt_mv(f->c), 3750);
    ear_clear(f); batt(f, 50, false); CHECK_INT(heard(f, PN_BUS_BATT), 0);                                             /* 没变不吵人 */
    batt(f, 50, true); CHECK_INT(heard(f, PN_BUS_BATT), 1); CHECK(pn_ext_power(f->c));
    batt(f, 200, true); CHECK_INT(pn_batt(f->c), 100); CHECK_INT(f->batt_sent, 100);                                   /* 离谱的百分比 */
    fake_free(f);
}

PN_TEST(low_once_until_recovered)
{
    fake_t *f = up(); int e = f->sv.fx[PN_HAP_EDGE];
    batt(f, 16, false); CHECK(!pn_batt_low(f->c)); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e);
    screen(f, PN_SCR_OFF); batt(f, 15, false); CHECK(pn_batt_low(f->c)); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1); CHECK_INT(f->sv.screen, PN_SCR_ON); CHECK_INT(f->sv.n_notice, 0);
    static const int wobble[] = { 14, 15, 16, 17, 15, 17 };
    for (size_t i = 0; i < PN_ARRAY_LEN(wobble); i++) { batt(f, wobble[i], false); CHECK(pn_batt_low(f->c)); }
    CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1);                                                       /* 在线上来回跳，只提示一次 */
    batt(f, 18, false); CHECK(!pn_batt_low(f->c)); batt(f, 15, false); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 2);
    batt(f, 15, true); CHECK(!pn_batt_low(f->c));                                                                       /* 接上电源就不算低 */
    batt(f, 15, false); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 3);
    /* 勿扰时不振也不亮；配对、自检时振一下但不把屏点亮 */
    batt(f, 30, false); RPC_OK(f, "settings_set", "{\"set\":{\"dnd\":true}}"); screen(f, PN_SCR_OFF); batt(f, 15, false);
    CHECK(pn_batt_low(f->c)); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 3); CHECK_INT(f->sv.screen, PN_SCR_OFF);
    batt(f, 30, false); RPC_OK(f, "settings_set", "{\"set\":{\"dnd\":false}}"); f->sv.no_popup = true; batt(f, 15, false); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 4); CHECK_INT(f->sv.screen, PN_SCR_OFF);
    fake_free(f);
}

PN_TEST(critical_is_a_full_page)
{
    fake_t *f = up(); int e = f->sv.fx[PN_HAP_EDGE];
    batt(f, 40, false); batt(f, 5, false);                                                                              /* 从 40 直接掉到 5：只说要紧的那一句 */
    CHECK(pn_batt_low(f->c)); CHECK(pn_batt_crit(f->c)); CHECK(noticing(f)); CHECK_STR(f->sv.notice_title, "电量只剩 5% 了"); CHECK_HAS(f->sv.notice_body, "现在只能录音"); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1);
    batt(f, 4, false); batt(f, 7, false); CHECK(pn_batt_crit(f->c)); CHECK_INT(f->sv.n_notice, 1);
    batt(f, 8, false); CHECK(!pn_batt_crit(f->c)); CHECK(pn_batt_low(f->c)); CHECK(!noticing(f));                        /* 缓过来，提示自己收掉 */
    batt(f, 5, false); CHECK_INT(f->sv.n_notice, 2);
    pn_back(f->c); fake_settle(f); pn_go(f->c, PN_PG_AGENDA, NULL); fake_settle(f); batt(f, 60, false); CHECK_INT(pn_page(f->c), PN_PG_AGENDA);      /* 用户早关了，别把别人的页退掉 */
    fake_free(f);
}

PN_TEST(critical_waits_for_a_good_moment)
{
    fake_t *f = up();
    f->sv.rec_on = true; bus(f, PN_BUS_REC, 1); batt(f, 5, false); CHECK(pn_batt_crit(f->c)); CHECK_INT(f->sv.n_notice, 0);       /* 录音时不盖页 */
    batt(f, 4, false); CHECK_INT(f->sv.n_notice, 0);
    f->sv.rec_on = false; bus(f, PN_BUS_REC, 0); CHECK_INT(f->sv.n_notice, 1); CHECK_STR(f->sv.notice_title, "电量只剩 4% 了");      /* 录完补说，写现在的数 */
    batt(f, 50, false); f->sv.no_popup = true; batt(f, 5, false); CHECK_INT(f->sv.n_notice, 1);
    batt(f, 50, true); f->sv.no_popup = false; nudge(f); CHECK_INT(f->sv.n_notice, 1);                                  /* 已经充上了，不用再说 */
    fake_free(f);
}

/* 录着音的人最需要知道快没电了：不盖录音页，轻轻说一声（docs/06 PWR-01） */
PN_TEST(low_while_recording)
{
    fake_t *f = up(); const int e = f->sv.fx[PN_HAP_EDGE], k = f->sv.fx[PN_HAP_SOFT]; batt(f, 60, false);
    f->sv.rec_on = true; bus(f, PN_BUS_REC, 1); screen(f, PN_SCR_OFF);
    batt(f, 15, false); CHECK_INT(f->sv.fx[PN_HAP_SOFT], k + 1); CHECK_INT(f->sv.screen, PN_SCR_ON);
    screen(f, PN_SCR_OFF); batt(f, 9, false); batt(f, 6, false); CHECK_INT(f->sv.fx[PN_HAP_SOFT], k + 1); CHECK_INT(f->sv.screen, PN_SCR_OFF);
    batt(f, 5, false); CHECK_INT(f->sv.fx[PN_HAP_SOFT], k + 2); CHECK_INT(f->sv.screen, PN_SCR_ON);
    screen(f, PN_SCR_OFF); batt(f, 4, false); batt(f, 7, false); batt(f, 5, false); CHECK_INT(f->sv.fx[PN_HAP_SOFT], k + 2); CHECK_INT(f->sv.screen, PN_SCR_OFF);      /* 来回跳不重复 */
    CHECK_INT(f->sv.n_notice, 0); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e);
    f->sv.rec_on = false; bus(f, PN_BUS_REC, 0); CHECK_INT(f->sv.n_notice, 1); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1); nudge(f); CHECK_INT(f->sv.n_notice, 1);      /* 录完再出整屏的，只一次 */
    /* 勿扰时录音：只亮屏，不振 */
    batt(f, 60, false); RPC_OK(f, "settings_set", "{\"set\":{\"dnd\":true}}"); f->sv.rec_on = true; bus(f, PN_BUS_REC, 1); screen(f, PN_SCR_OFF);
    batt(f, 15, false); CHECK_INT(f->sv.screen, PN_SCR_ON); CHECK_INT(f->sv.fx[PN_HAP_SOFT], k + 2); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1);
    /* 给对方看那一页开着：振一下，不动屏 */
    RPC_OK(f, "settings_set", "{\"set\":{\"dnd\":false}}"); batt(f, 60, false); screen(f, PN_SCR_OFF); f->sv.no_popup = true; batt(f, 15, false); CHECK_INT(f->sv.fx[PN_HAP_SOFT], k + 3); CHECK_INT(f->sv.screen, PN_SCR_OFF);
    fake_free(f);
}

PN_TEST(low_waits_until_quiet_is_over)
{
    fake_t *f = up(); int e = f->sv.fx[PN_HAP_EDGE], k = f->sv.fx[PN_HAP_SOFT]; batt(f, 60, false);
    f->sv.call_on = f->sv.rec_on = true; bus(f, PN_BUS_CALL, 1); screen(f, PN_SCR_OFF); batt(f, 15, false); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e); CHECK_INT(f->sv.screen, PN_SCR_OFF);
    f->sv.call_on = f->sv.rec_on = false; bus(f, PN_BUS_CALL, 0); CHECK_INT(f->sv.fx[PN_HAP_EDGE], ++e); CHECK_INT(f->sv.screen, PN_SCR_ON);      /* 挂了再说 */
    batt(f, 60, false); RPC_OK(f, "settings_set", "{\"set\":{\"dnd\":true}}"); screen(f, PN_SCR_OFF); batt(f, 14, false); fake_run(f, 600000); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e);
    RPC_OK(f, "settings_set", "{\"set\":{\"dnd\":false}}"); CHECK_INT(f->sv.fx[PN_HAP_EDGE], ++e); CHECK_INT(f->sv.screen, PN_SCR_ON);
    char j[96]; const int m = (int)((f->epoch / 60000 + 480) % 1440); snprintf(j, sizeof j, "{\"set\":{\"night\":true,\"night_from\":%d,\"night_to\":%d}}", (m + 1430) % 1440, (m + 60) % 1440);
    batt(f, 60, false); RPC_OK(f, "settings_set", j); CHECK(pn_is_night(f->c)); screen(f, PN_SCR_OFF); batt(f, 15, false); fake_run(f, 50LL * 60000); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e); CHECK_INT(f->sv.screen, PN_SCR_OFF);
    f->sv.rec_on = true; bus(f, PN_BUS_REC, 1); CHECK_INT(f->sv.screen, PN_SCR_ON); CHECK_INT(f->sv.fx[PN_HAP_SOFT], k); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e);      /* 夜里开始录音：亮一下屏，不振 */
    f->sv.rec_on = false; bus(f, PN_BUS_REC, 0); batt(f, 60, false); screen(f, PN_SCR_OFF); batt(f, 15, false); CHECK_INT(f->sv.screen, PN_SCR_OFF); fake_run(f, 11LL * 60000); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1); CHECK_INT(f->sv.screen, PN_SCR_ON);      /* 天亮补上 */
    fake_free(f);
}

/* 电量低时一熄屏就深睡，醒来就是重启：每来一条消息都会走一遍。不许每次都再振一下、再亮一次屏 */
PN_TEST(reminded_once_across_restarts)
{
    fake_t *f = up(); batt(f, 60, false); batt(f, 15, false); fake_run(f, 2000); CHECK_HAS(file(f, "st/power.json"), "\"said\":1");
    for (int i = 0; i < 5; i++) {
        fake_reboot(f); CHECK(!pn_batt_low(f->c)); CHECK_INT(pn_batt(f->c), -1); screen(f, PN_SCR_OFF); const int e = f->sv.fx[PN_HAP_EDGE];
        batt(f, i == 2 ? 17 : 14, false); fake_run(f, 2000); CHECK(pn_batt_low(f->c)); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e); CHECK_INT(f->sv.screen, PN_SCR_OFF);      /* 回差也接着用：17% 不算缓过来 */
    }
    /* 睡着的时候掉到 5%：说一次整屏的，以后重启都不再说 */
    int n = f->sv.n_notice; batt(f, 5, false); CHECK_INT(f->sv.n_notice, n + 1); fake_run(f, 2000);
    for (int i = 0; i < 3; i++) { fake_reboot(f); n = f->sv.n_notice; screen(f, PN_SCR_OFF); batt(f, 5, false); CHECK(pn_batt_crit(f->c)); CHECK_INT(f->sv.n_notice, n); CHECK_INT(f->sv.screen, PN_SCR_OFF); fake_run(f, 2000); }
    batt(f, 18, false); CHECK(!pn_batt_low(f->c)); fake_run(f, 2000); CHECK_HAS(file(f, "st/power.json"), "\"said\":0"); fake_reboot(f);
    int e = f->sv.fx[PN_HAP_EDGE]; batt(f, 15, false); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1);                            /* 缓过来以后再低，照样提醒 */
    /* 录着音时只轻轻说过 5%，重启后整屏的那次还欠着 */
    batt(f, 60, false); f->sv.rec_on = true; batt(f, 5, false); fake_run(f, 2000); f->sv.rec_on = false; fake_reboot(f); n = f->sv.n_notice; nudge(f); CHECK_INT(f->sv.n_notice, n);      /* 还没测到电量，别写「只剩 -1%」 */
    batt(f, 5, false); CHECK_INT(f->sv.n_notice, n + 1); CHECK_STR(f->sv.notice_title, "电量只剩 5% 了");
    static const char *const JUNK[] = { "{\"said\":-3}", "{\"said\":900}", "{\"said\":\"x\"}", "[]", "" };
    for (size_t i = 0; i < PN_ARRAY_LEN(JUNK); i++) { doc(f, "st/power.json", JUNK[i]); fake_reboot(f); e = f->sv.fx[PN_HAP_EDGE]; batt(f, 15, false); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1); fake_run(f, 2000); }      /* 坏了当没提醒过 */
    fake_free(f);
}

PN_TEST(reminder_and_power_cuts)
{
    for (int how = FAKE_CUT_SYNCED; how <= FAKE_CUT_TORN; how++) {
        fake_t *f = up(); batt(f, 60, false); batt(f, 15, false); fake_run(f, 500); fake_power_cut(f, (fake_cut_t)how);                 /* 还没来得及写就断了：最多多说一次 */
        int e = f->sv.fx[PN_HAP_EDGE]; batt(f, 15, false); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1); fake_run(f, 2000);
        fake_power_cut(f, (fake_cut_t)how); batt(f, 15, false); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1);                                /* 写完了再断，不重复 */
        const int n = f->sv.n_notice; batt(f, 5, false); CHECK_INT(f->sv.n_notice, n + 1); fake_run(f, 500); fake_power_cut(f, (fake_cut_t)how);
        e = f->sv.fx[PN_HAP_EDGE]; batt(f, 5, false); CHECK_INT(f->sv.n_notice, n + 2); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1); CHECK_HAS(file(f, "st/power.json"), "\"said\":1"); fake_run(f, 2000); CHECK_HAS(file(f, "st/power.json"), "\"said\":7");      /* 上一次写好的还在，从那儿接着 */
        fake_free(f);
    }
}

PN_TEST(empty_shuts_down_after_three_seconds)
{
    fake_t *f = up(); bool ok = false; int32_t a = 0;
    fake_run(f, 1000); batt(f, 3, false);
    CHECK_STR(f->sv.notice_title, "电量太低，先接电源"); CHECK_INT(f->off, 0); CHECK_INT(f->sv.n_notice, 1);
    fake_run(f, 2900); CHECK_INT(heard(f, PN_BUS_POWER_OFF), 0);
    fake_run(f, 100); CHECK_INT(heard_n(f, PN_BUS_POWER_OFF), PN_OFF_LOWBATT);
    fake_run(f, 2000); CHECK_INT(f->off, 1); CHECK_INT(f->off_why, PN_OFF_LOWBATT);
    CHECK(traced(f, PN_T_OFF_ASK, NULL, &a, NULL)); CHECK_INT(a, 4); CHECK(traced(f, PN_T_SYS_LOWBATT, NULL, &a, NULL)); CHECK_INT(a, 3327);
    CHECK(traced(f, PN_T_OFF_SAVE, &ok, NULL, NULL)); CHECK(ok); CHECK(traced_at(f, PN_T_OFF_YES) < traced_at(f, PN_T_OFF_SAVE)); CHECK(traced_at(f, PN_T_OFF_SAVE) < traced_at(f, PN_T_OFF_CUT));
    fake_run(f, 20000); CHECK_INT(f->off, 1);
    fake_free(f);
}

PN_TEST(plugging_in_cancels_shutdown)
{
    fake_t *f = up();
    batt(f, 2, false); fake_run(f, 2000); CHECK(noticing(f)); batt(f, 2, true); CHECK(!noticing(f));
    fake_run(f, 20000); CHECK_INT(f->off, 0);
    batt(f, 2, false); fake_run(f, 1000); batt(f, 6, false); CHECK_STR(f->sv.notice_title, "电量只剩 6% 了"); CHECK(noticing(f)); fake_run(f, 10000); CHECK_INT(f->off, 0);      /* 回到 6%：不关机了，改说「只剩多少」 */
    batt(f, 2, false); fake_run(f, 1000); batt(f, 4, false); fake_run(f, 10000); CHECK_INT(f->off, 1);                   /* 抖回 4% 不算缓过来 */
    fake_free(f);
}

PN_TEST(board_without_battery)
{
    fake_t *f = up();
    batt(f, 0, true); fake_run(f, 60000); CHECK_INT(f->off, 0); CHECK_INT(f->sv.n_notice, 0); CHECK(!pn_batt_low(f->c));   /* 没装电池：0% 加外电 */
    fake_free(f);
}

/* ==================== 过热 ==================== */

PN_TEST(heat)
{
    fake_t *f = up(); int32_t a = 0, b = 0;
    batt(f, 60, false); ear_clear(f); hot(f, true);
    CHECK(pn_hot(f->c)); CHECK_STR(f->sv.notice_title, "有点热，先歇一会儿"); CHECK_HAS(f->sv.notice_body, "上网先停"); CHECK(traced(f, PN_T_SYS_HOT, NULL, &a, &b)); CHECK_INT(a, 310); CHECK_INT(b, 2);
    hot(f, true); CHECK_INT(f->sv.n_notice, 1);
    hot(f, false); CHECK(!pn_hot(f->c)); CHECK(!noticing(f)); fake_run(f, 20LL * 60000); CHECK_INT(f->off, 0);             /* 凉下来就当没事 */
    f->sv.rec_on = true; hot(f, true); CHECK_HAS(f->sv.notice_body, "录音会存好停下"); traced(f, PN_T_SYS_HOT, NULL, &a, &b); CHECK_INT(b, 3);
    fake_run(f, 10LL * 60000 - 1); CHECK_INT(heard(f, PN_BUS_POWER_OFF), 0); fake_run(f, 1); CHECK_INT(heard_n(f, PN_BUS_POWER_OFF), PN_OFF_THERMAL);
    fake_run(f, 3000); CHECK_INT(f->off, 1); CHECK_INT(f->off_why, PN_OFF_THERMAL); traced(f, PN_T_OFF_ASK, NULL, &a, NULL); CHECK_INT(a, 5);
    fake_free(f);
}

PN_TEST(does_not_close_other_peoples_notice)
{
    fake_t *f = up(); hot(f, true); pn_back(f->c); fake_settle(f); CHECK(!noticing(f));                                   /* 用户自己关掉了「有点热」 */
    pn_notice(f->c, &(pn_notice_t){ .title = "电脑正在使用", .body = "" }); fake_settle(f);
    hot(f, false); CHECK(noticing(f)); CHECK_STR(f->sv.notice_title, "电脑正在使用");                                      /* 凉下来时别把别人的提示收走 */
    fake_free(f);
}

PN_TEST(heat_notice_waits)
{
    fake_t *f = up();
    f->sv.no_popup = true; hot(f, true); CHECK_INT(f->sv.n_notice, 0); CHECK(pn_hot(f->c));                               /* 正在升级：不盖页，保护照做 */
    f->sv.no_popup = false; nudge(f); CHECK_INT(f->sv.n_notice, 1);
    fake_free(f);
}

/* ==================== 关机 ==================== */

PN_TEST(off_in_order)
{
    fake_t *f = up(); int32_t a = 0, b = -1; bool ok = false;
    fake_run(f, 1000); screen(f, PN_SCR_OFF); ear_clear(f);
    pn_power_off(f->c, PN_OFF_USER); fake_settle(f); CHECK_INT(heard(f, PN_BUS_POWER_OFF), 1); CHECK_INT(heard_n(f, PN_BUS_POWER_OFF), PN_OFF_USER); CHECK(pn_ending(f->c));
    CHECK(pn_page(f->c) != PN_PG_DOWN);
    fake_run(f, 100); CHECK_INT(pn_page(f->c), PN_PG_DOWN); CHECK_STR(pn_page_arg(f->c), ""); CHECK_INT(f->sv.screen, PN_SCR_ON); CHECK_INT(f->off, 0);      /* 画面要看得见 */
    fake_run(f, 1599); CHECK_INT(f->off, 0); fake_run(f, 101); CHECK_INT(f->off, 1);
    CHECK(traced(f, PN_T_OFF_SAVE, &ok, &a, &b)); CHECK(ok); CHECK_INT(a, 100); CHECK_INT(b, 0); CHECK(traced(f, PN_T_OFF_CUT, &ok, &a, NULL)); CHECK_INT(a, 1700);
    pn_power_off(f->c, PN_OFF_LOWBATT); pn_power_reboot(f->c, "x"); fake_run(f, 20000); CHECK_INT(f->off, 1); CHECK_INT(f->reboots, 0);                       /* 已经在关了，后来的都不算 */
    CHECK_INT(pn_next_due(f->c), INT64_MAX);
    fake_free(f);
}

PN_TEST(off_waits_for_everyone)
{
    fake_t *f = up(); int32_t a = 0; bool ok = false;
    fake_run(f, 1000); f->sv.rec_idle = false; f->lane[PN_LANE_DATA].hold = true; RPC_OK(f, "settings_set", "{\"set\":{\"bri\":33}}");
    pn_settling(f->c, "xfer", true); pn_settling(f->c, "xfer", true);
    pn_power_off(f->c, PN_OFF_USER);
    fake_run(f, 900); CHECK(pn_page(f->c) != PN_PG_DOWN); fake_run(f, 200); CHECK_INT(pn_page(f->c), PN_PG_DOWN);          /* 存得慢就先把画面摆出来 */
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 1000); CHECK_HAS(file(f, "st/set.json"), "\"bri\":33"); CHECK_INT(f->off, 0);      /* 没等 800 ms 的合并，马上写 */
    f->sv.rec_idle = true; fake_run(f, 1000); CHECK_INT(f->off, 0);
    pn_settling(f->c, "xfer", false); fake_run(f, 1000); CHECK_INT(f->off, 0);                                            /* 占了两次要放两次 */
    pn_settling(f->c, "xfer", false); fake_run(f, 200); CHECK_INT(fake_trace_n(f, PN_T_OFF_CUT), 1); CHECK_INT(f->off, 0); fake_run(f, 300); CHECK_INT(f->off, 1);      /* 存好了也要留一小会儿，让最后几条埋点写进去 */
    CHECK(traced(f, PN_T_OFF_SAVE, &ok, &a, NULL)); CHECK(ok); CHECK(a >= 4000 && a <= 4300); CHECK_INT(f->n_err, 0);
    fake_free(f);
}

PN_TEST(off_gives_up_after_eight_seconds)
{
    fake_t *f = up(); int32_t a = 0, b = 0; bool ok = true;
    fake_run(f, 1000); pn_settling(f->c, "上传", true); f->sv.rec_idle = false;
    pn_power_off(f->c, PN_OFF_USER); fake_run(f, 7900); CHECK_INT(f->off, 0); CHECK_INT(f->n_err, 0);
    fake_run(f, 2600); CHECK_INT(f->off, 0); fake_run(f, 400); CHECK_INT(f->off, 1); CHECK_INT(f->n_err, 2); CHECK_HAS(f->last_err, "录音还没收好");      /* 照样关，日志里写是谁 */
    CHECK(traced(f, PN_T_OFF_SAVE, &ok, &a, &b)); CHECK(!ok); CHECK_INT(a, PN_E_TIMEOUT); CHECK_INT(b, 2);
    fake_free(f);
    f = up(); fake_run(f, 1000); pn_settling(f->c, "上传", true); pn_power_off(f->c, PN_OFF_USER); fake_run(f, 8100); CHECK_INT(f->off, 0); CHECK_HAS(f->last_err, "上传 还没收尾");
    pn_settling(f->c, "上传", false); fake_run(f, 400); CHECK_INT(f->off, 1);                                              /* 超时以后又收好了，就不用再等 */
    fake_free(f);
}

PN_TEST(off_does_not_wait_for_a_slow_retry)
{
    fake_t *f = up(); fake_run(f, 1000); f->lane[PN_LANE_DATA].again = 3; RPC_OK(f, "settings_set", "{\"set\":{\"bri\":44}}");
    pn_power_off(f->c, PN_OFF_USER); fake_run(f, 600); CHECK_HAS(file(f, "st/set.json"), "\"bri\":44");                  /* 线程忙时小文件自己要 5 秒后才再试，关机等不起 */
    fake_run(f, 2000); CHECK_INT(f->off, 1); CHECK_INT(f->n_err, 0);
    fake_free(f);
}

PN_TEST(already_going_down)
{
    fake_t *f = up(); fake_run(f, 1000); pn_settling(f->c, "x", true); hot(f, true); batt(f, 2, false); fake_run(f, 500); RPC_OK(f, "power", "{\"do\":\"off\"}");
    int n = f->sv.n_notice; fake_run(f, 6000); CHECK_INT(fake_trace_n(f, PN_T_OFF_ASK), 1); CHECK_INT(fake_trace_n(f, PN_T_SYS_LOWBATT), 0); CHECK_INT(heard(f, PN_BUS_POWER_OFF), 1);      /* 没电那个倒计时不再另外叫一次 */
    hot(f, false); hot(f, true); batt(f, 50, false); batt(f, 1, false); CHECK_INT(f->sv.n_notice, n); CHECK_INT(pn_page(f->c), PN_PG_DOWN);                                     /* 也不盖住「正在关机」 */
    pn_settling(f->c, "x", false); fake_run(f, 1000); CHECK_INT(f->off, 1); CHECK_INT(f->off_why, PN_OFF_USER);
    fake_free(f);
}

PN_TEST(off_notice_is_resent_when_dropped)
{
    fake_t *f = up(); fake_run(f, 1000); ear_clear(f);
    for (int i = 0; i < 64; i++) pn_bus(f->c, PN_BUS_CARD, i, NULL);                                                     /* 内部通知塞满 */
    pn_power_off(f->c, PN_OFF_USER); fake_settle(f); CHECK_INT(heard(f, PN_BUS_POWER_OFF), 0);
    fake_run(f, 100); CHECK_INT(heard(f, PN_BUS_POWER_OFF), 1); fake_run(f, 3000); CHECK_INT(f->off, 1); CHECK_INT(heard(f, PN_BUS_POWER_OFF), 1);
    fake_free(f);
}

PN_TEST(reboot)
{
    fake_t *f = up(); fake_run(f, 1000);
    RPC_OK(f, "power", "{\"do\":\"reboot\"}"); fake_run(f, 200); CHECK_INT(pn_page(f->c), PN_PG_DOWN); CHECK_STR(pn_page_arg(f->c), "reboot");
    fake_run(f, 3000); CHECK_INT(f->reboots, 1); CHECK_STR(f->reboot_why, "phone"); CHECK_INT(f->off, 0); CHECK_INT(fake_trace_n(f, PN_T_OFF_CUT), 0);
    fake_free(f);
}

PN_TEST(power_op)
{
    fake_t *f = up(); fake_run(f, 1000);
    RPC_ERR(f, "power", "{}", "bad_field:do"); RPC_ERR(f, "power", "{\"do\":\"\"}", "bad_field:do"); RPC_ERR(f, "power", "{\"do\":\"dance\"}", "bad_field:do"); RPC_ERR(f, "power", "{\"do\":1}", "bad_field:do");
    f->sv.ota_on = true; RPC_ERR(f, "power", "{\"do\":\"off\"}", "busy"); RPC_ERR(f, "power", "{\"do\":\"reboot\"}", "busy"); f->sv.ota_on = false;        /* 升级写到一半 */
    f->sv.wiping = true; RPC_ERR(f, "power", "{\"do\":\"off\"}", "busy"); f->sv.wiping = false;
    CHECK(!pn_ending(f->c));
    int32_t a = 0; RPC_OK(f, "power", "{\"do\":\"off\"}"); CHECK(traced(f, PN_T_OFF_ASK, NULL, &a, NULL)); CHECK_INT(a, 3); RPC_OK(f, "power", "{\"do\":\"off\"}"); CHECK_INT(fake_trace_n(f, PN_T_OFF_ASK), 1);
    fake_run(f, 3000); CHECK_INT(f->off, 1); CHECK_INT(f->off_why, PN_OFF_USER);
    fake_free(f);
    /* 产线从 USB 叫关机：原因不一样，平台要按出货的样子关 */
    f = up(); fake_run(f, 1000); cJSON *q = cJSON_Parse("{\"do\":\"off\"}"); pn_rpc_t r = { .op = PN_OP_POWER, .conn = PN_CONN_USB, .req = q };
    CHECK_INT(f->sv.op[PN_OP_POWER].fn(f->c, f->sv.op[PN_OP_POWER].st, &r), PN_OK); fake_run(f, 3000); CHECK_INT(f->off_why, PN_OFF_FACTORY);
    cJSON_Delete(q); fake_free(f);
}

PN_TEST(asking_before_off)
{
    fake_t *f = up(); int32_t a = 0; fake_run(f, 1000); screen(f, PN_SCR_OFF);
    fake_in(f, PN_IN_POWER_ASK, 0, 0, NULL); CHECK_STR(f->sv.confirm_title, "要关机吗？"); CHECK_STR(f->sv.confirm_body, "录音、待办和消息都还在。"); CHECK_STR(f->sv.confirm_yes, "关机"); CHECK_HAS(f->sv.confirm.hint, "按住左键"); CHECK_INT(f->sv.screen, PN_SCR_ON);
    CHECK(traced(f, PN_T_OFF_ASK, NULL, &a, NULL)); CHECK_INT(a, 1);
    fake_answer(f, false); CHECK_INT(fake_trace_n(f, PN_T_OFF_NO), 1); fake_run(f, 10000); CHECK_INT(f->off, 0);
    f->sv.rec_on = true; fake_in(f, PN_IN_POWER_ASK, 0, 0, "power"); CHECK_HAS(f->sv.confirm_body, "先把这一场存好"); traced(f, PN_T_OFF_ASK, NULL, &a, NULL); CHECK_INT(a, 2);
    pn_ov_open(f->c, PN_OV_CONFIRM); int n = fake_trace_n(f, PN_T_OFF_ASK); fake_in(f, PN_IN_POWER_ASK, 0, 0, NULL); CHECK_INT(fake_trace_n(f, PN_T_OFF_ASK), n);      /* 正开着，不重来 */
    pn_ov_close(f->c); f->sv.confirm_on = false; fake_in(f, PN_IN_POWER_ASK, 0, 0, NULL); CHECK(f->sv.confirm_on); CHECK_INT(fake_trace_n(f, PN_T_OFF_ASK), n + 1);    /* 被别人关掉、没回过话，也能再问 */
    fake_answer(f, true); fake_run(f, 3000); CHECK_INT(f->off, 1); CHECK_INT(fake_trace_n(f, PN_T_OFF_YES), 1);
    fake_in(f, PN_IN_POWER_ASK, 0, 0, NULL); CHECK(!f->sv.confirm_on);                                                    /* 已经在关 */
    fake_free(f);
}

PN_TEST(other_ways_to_go_down)
{
    fake_t *f = up(); fake_run(f, 1000);
    f->sv.ota_on = true; fake_in(f, PN_IN_POWER_ASK, 0, 0, NULL); CHECK(!f->sv.confirm_on); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); fake_in(f, PN_IN_POWER_OFF, 0, 0, NULL); CHECK(!pn_ending(f->c)); f->sv.ota_on = false;
    fake_in(f, PN_IN_REBOOT, 0, 0, NULL); CHECK_STR(f->sv.confirm_title, "要重启吗？"); fake_answer(f, false); CHECK(!pn_ending(f->c)); CHECK_INT(fake_trace_n(f, PN_T_OFF_ASK), 0);
    fake_in(f, PN_IN_REBOOT, 0, 0, NULL); fake_answer(f, true); fake_run(f, 3000); CHECK_INT(f->reboots, 1); CHECK_STR(f->reboot_why, "user");
    fake_free(f);
    f = up(); fake_run(f, 1000); fake_in(f, PN_IN_POWER_OFF, 0, 0, NULL); fake_run(f, 3000); CHECK_INT(f->off, 1); fake_free(f);
}

/* ==================== 找背夹 ==================== */

PN_TEST(locate_until_time_is_up)
{
    fake_t *f = up(); fake_run(f, 1000);
    RPC_OK(f, "locate", "{\"on\":true}");
    CHECK_INT(f->last_hap, PN_HAP_RING); CHECK_INT(f->sv.led[PN_LED_LEFT], PN_LED_BLINK); CHECK_INT(f->sv.led[PN_LED_RIGHT], PN_LED_BLINK); CHECK_STR(f->sv.notice_title, "我在这儿"); CHECK(noticing(f));
    fake_run(f, 20000); RPC_OK(f, "locate", "{\"on\":true}"); CHECK_INT(f->hap[PN_HAP_RING], 1); CHECK_INT(f->sv.n_notice, 1);      /* 再点一次：接着响，重新数 */
    fake_run(f, 29999); CHECK_INT(f->last_hap, PN_HAP_RING); fake_run(f, 1);
    CHECK_INT(f->last_hap, PN_HAP_NONE); CHECK_INT(f->sv.led[PN_LED_LEFT], PN_LED_OFF); CHECK_INT(f->sv.led[PN_LED_RIGHT], PN_LED_OFF); CHECK(!noticing(f));
    RPC_OK(f, "locate", "{\"on\":false}"); CHECK_INT(f->hap[PN_HAP_NONE], 1);                                             /* 本来就没响 */
    RPC_ERR(f, "locate", "{}", "bad_field:on"); RPC_ERR(f, "locate", "{\"on\":\"yes\"}", "bad_field:on");
    fake_free(f);
}

PN_TEST(locate_stops_on_anything)
{
    fake_t *f = up(); fake_run(f, 1000);
    for (int k = 0; k < PN_KEY_COUNT; k++) {
        RPC_OK(f, "locate", "{\"on\":true}"); fake_key(f, (pn_key_t)k, true); CHECK_INT(f->last_hap, PN_HAP_NONE); CHECK(noticing(f));      /* 提示页留着吃掉这一下 */
        fake_key(f, (pn_key_t)k, false); fake_run(f, 1000); CHECK(!noticing(f));
    }
    RPC_OK(f, "locate", "{\"on\":true}"); fake_in(f, PN_IN_TOUCH, 0, 0, NULL); CHECK_INT(f->last_hap, PN_HAP_NONE); fake_run(f, 1000); CHECK(!noticing(f));
    RPC_OK(f, "locate", "{\"on\":true}"); RPC_OK(f, "locate", "{\"on\":false}"); CHECK_INT(f->last_hap, PN_HAP_NONE); CHECK(!noticing(f));
    RPC_OK(f, "locate", "{\"on\":true}"); int n = f->hap[PN_HAP_NONE]; f->sv.call_on = true; bus(f, PN_BUS_CALL, 1);
    CHECK_INT(f->hap[PN_HAP_NONE], n); CHECK_INT(f->sv.led[PN_LED_LEFT], PN_LED_OFF); CHECK(!noticing(f));                 /* 来电：马达归来电，别把它停了 */
    RPC_ERR(f, "locate", "{\"on\":true}", "in_call"); f->sv.call_on = false;
    RPC_OK(f, "locate", "{\"on\":true}"); wipe(f); CHECK_INT(f->last_hap, PN_HAP_NONE); CHECK(!noticing(f)); f->sv.wiping = false;
    RPC_OK(f, "locate", "{\"on\":true}"); pn_power_off(f->c, PN_OFF_USER); CHECK_INT(f->last_hap, PN_HAP_NONE); RPC_ERR(f, "locate", "{\"on\":true}", "busy");
    fake_free(f);
}

PN_TEST(locate_does_not_cover_recording)
{
    fake_t *f = up(); fake_run(f, 1000); f->sv.rec_on = true; screen(f, PN_SCR_OFF);
    RPC_OK(f, "locate", "{\"on\":true}"); CHECK_INT(f->last_hap, PN_HAP_RING); CHECK(!noticing(f)); CHECK_INT(f->sv.screen, PN_SCR_ON); fake_run(f, 30000); CHECK_INT(f->last_hap, PN_HAP_NONE);
    fake_free(f);
}

PN_TEST(locate_hundred_times)
{
    fake_t *f = up(); fake_run(f, 5000); int deep = f->sv.n_nav;
    for (int i = 0; i < 100; i++) { RPC_OK(f, "locate", "{\"on\":true}"); fake_run(f, 50); if (i % 2) { fake_key(f, PN_KEY_LEFT, true); fake_key(f, PN_KEY_LEFT, false); fake_run(f, 1000); } else RPC_OK(f, "locate", "{\"on\":false}"); }
    CHECK_INT(f->hap[PN_HAP_RING], 100); CHECK_INT(f->hap[PN_HAP_NONE], 100); CHECK_INT(f->sv.n_nav, deep); CHECK(!noticing(f));
    fake_run(f, 5000); CHECK_INT(pn_next_due(f->c), INT64_MAX);
    fake_free(f);
}

/* ==================== 让不让睡 ==================== */

PN_TEST(no_capability_no_sleep)
{
    fake_t *f = up_spy(true); screen(f, PN_SCR_OFF); fake_run(f, 3LL * 3600000); CHECK_INT(n_allow, 0); CHECK_INT(f->sleep, PN_SLEEP_NONE); CHECK_INT(fake_trace_n(f, PN_T_SLEEP_ASK), 0);
    fake_free(f);
}

PN_TEST(everything_that_keeps_it_awake)
{
    fake_t *f = up_spy(true); fake_cap(f, PN_CAP_SLEEP_LIGHT, true); CHECK_INT(f->sleep, PN_SLEEP_NONE);
    static const pn_screen_t lit[] = { PN_SCR_ON, PN_SCR_DIM, PN_SCR_AOD };
    for (size_t i = 0; i < PN_ARRAY_LEN(lit); i++) { screen(f, lit[i]); CHECK_INT(f->sleep, PN_SLEEP_NONE); }             /* 常显时屏要一直刷，也不睡 */
    screen(f, PN_SCR_OFF); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);
    struct { const char *name; bool *flag; int bit; } B[] = { { "录音", &f->sv.rec_on, 2 }, { "来电", &f->sv.call_on, 4 }, { "说话", &f->sv.ai_busy, 8 }, { "放音", &f->sv.playing, 16 }, { "传文件", &f->sv.xfer_busy, 32 },
        { "升级", &f->sv.ota_on, 64 }, { "自检", &f->sv.diag_on, 128 }, { "产线", &f->sv.usb, 256 }, { "清空", &f->sv.wiping, 1024 } };
    for (size_t i = 0; i < PN_ARRAY_LEN(B); i++) {
        int32_t a = 0; int n = fake_trace_n(f, PN_T_SLEEP_HOLD); *B[i].flag = true; nudge(f); if (f->sleep != PN_SLEEP_NONE) PN_FAIL_("%s 没拦住", B[i].name);
        fake_run(f, 59000); CHECK_INT(fake_trace_n(f, PN_T_SLEEP_HOLD), n);                                                 /* 一分钟以内是正常干活，不记 */
        fake_run(f, 2000); CHECK_INT(fake_trace_n(f, PN_T_SLEEP_HOLD), n + 1); CHECK(traced(f, PN_T_SLEEP_HOLD, NULL, &a, NULL)); CHECK_INT(a, B[i].bit);
        fake_run(f, 300000); CHECK_INT(fake_trace_n(f, PN_T_SLEEP_HOLD), n + 1);                                             /* 一直拦着也只记一次 */
        *B[i].flag = false; nudge(f); if (f->sleep != PN_SLEEP_LIGHT) PN_FAIL_("%s 完了还拦着", B[i].name);
    }
    f->sv.rec_idle = false; nudge(f); CHECK_INT(f->sleep, PN_SLEEP_NONE); f->sv.rec_idle = true; nudge(f); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);      /* 停了但文件还没收好 */
    ev_n(f, PN_EV_USB, 1); CHECK_INT(f->sleep, PN_SLEEP_NONE); ev_n(f, PN_EV_USB, 0); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);
    pn_settling(f->c, "x", true); nudge(f); CHECK_INT(f->sleep, PN_SLEEP_NONE); pn_settling(f->c, "x", false); nudge(f); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);
    pn_no_sleep(f->c, "a", true); CHECK_INT(f->sleep, PN_SLEEP_NONE); pn_no_sleep(f->c, "b", true); pn_no_sleep(f->c, "a", true); pn_no_sleep(f->c, "a", false); pn_no_sleep(f->c, "b", false);
    CHECK_INT(f->sleep, PN_SLEEP_NONE); pn_no_sleep(f->c, "a", false); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);                /* 按名字计数；马上生效，不用等下一件事 */
    RPC_OK(f, "locate", "{\"on\":true}"); screen(f, PN_SCR_OFF); CHECK_INT(f->sleep, PN_SLEEP_NONE); RPC_OK(f, "locate", "{\"on\":false}"); fake_run(f, 10); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);
    pn_power_off(f->c, PN_OFF_USER); CHECK_INT(f->sleep, PN_SLEEP_NONE);
    fake_free(f);
}

PN_TEST(usb_plugged_at_boot)
{
    fake_t *f = fake_new(NULL); f->usb_attached = true; fake_boot(f, PN_BOOT_POWER_ON); fake_cap(f, PN_CAP_SLEEP_LIGHT, true); screen(f, PN_SCR_OFF); CHECK_INT(f->sleep, PN_SLEEP_NONE);
    ev_n(f, PN_EV_USB, 0); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);
    fake_free(f);
}

PN_TEST(deep_after_half_an_hour)
{
    fake_t *f = up_spy(true); fake_cap(f, PN_CAP_SLEEP_LIGHT, true); fake_cap(f, PN_CAP_SLEEP_DEEP, true); batt(f, 60, false);
    link(f, false); screen(f, PN_SCR_OFF); const int64_t dark = f->epoch;
    CHECK_INT(f->sleep, PN_SLEEP_LIGHT); CHECK_INT(f->wake_at, dark + 30LL * 60000);                                       /* 半小时后要醒来换成深睡 */
    fake_run(f, 30LL * 60000 - 1); CHECK_INT(f->sleep, PN_SLEEP_LIGHT); fake_run(f, 1); CHECK_INT(f->sleep, PN_SLEEP_DEEP); CHECK_INT(f->wake_at, 0);
    screen(f, PN_SCR_ON); CHECK_INT(f->sleep, PN_SLEEP_NONE); screen(f, PN_SCR_OFF); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);      /* 亮过屏，重新数 */
    batt(f, 15, false); screen(f, PN_SCR_OFF); CHECK_INT(f->sleep, PN_SLEEP_LIGHT); fake_run(f, 2000); CHECK_INT(f->sleep, PN_SLEEP_DEEP);      /* 电少了直接深睡，只等「提醒过」写进闪存 */
    batt(f, 15, true); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);
    fake_free(f);
}

PN_TEST(measures_the_battery_before_going_deep_again)
{
    fake_t *f = up_spy(true); fake_cap(f, PN_CAP_SLEEP_LIGHT, true); fake_cap(f, PN_CAP_SLEEP_DEEP, true); batt(f, 14, false); link(f, false); screen(f, PN_SCR_OFF); fake_run(f, 2000); CHECK_INT(f->sleep, PN_SLEEP_DEEP);
    for (int i = 0; i < 3; i++) {
        fake_reboot(f); fake_cap(f, PN_CAP_SLEEP_LIGHT, true); fake_cap(f, PN_CAP_SLEEP_DEEP, true); screen(f, PN_SCR_OFF); fake_run(f, 5000); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);
        batt(f, 13 - i, false); CHECK_INT(f->sleep, PN_SLEEP_DEEP);
    }
    fake_free(f);
}

PN_TEST(deep_needs_a_reason_and_quiet_files)
{
    fake_t *f = up_spy(true); fake_cap(f, PN_CAP_SLEEP_DEEP, true); batt(f, 60, false); link(f, false); screen(f, PN_SCR_OFF);
    CHECK_INT(f->sleep, PN_SLEEP_NONE);                                                                                   /* 没有浅睡能力：先不睡 */
    fake_run(f, 30LL * 60000); CHECK_INT(f->sleep, PN_SLEEP_DEEP);
    f->lane[PN_LANE_DATA].hold = true; RPC_OK(f, "settings_set", "{\"set\":{\"vol\":9}}"); fake_run(f, 10000); CHECK_INT(f->sleep, PN_SLEEP_NONE);     /* 还有没写完的 */
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 1000); CHECK_INT(f->sleep, PN_SLEEP_DEEP);                             /* 写完没人吭声，也要自己看到 */
    /* 十分钟内有事：深睡醒来等于重启，不划算 */
    fake_cap(f, PN_CAP_SLEEP_LIGHT, true);
    f->sv.n_ev = 1; f->sv.ev[0].start = f->epoch / 1000 + 9 * 60 + 5 * 60; f->sv.ev[0].end = f->sv.ev[0].start + 3600; bus(f, PN_BUS_AGENDA, 0);
    CHECK_INT(f->sleep, PN_SLEEP_LIGHT); CHECK_INT(f->wake_at, (f->sv.ev[0].start - 5 * 60) * 1000);
    fake_free(f);
}

PN_TEST(wakes_for_the_next_thing)
{
    fake_t *f = up_spy(true); fake_cap(f, PN_CAP_SLEEP_LIGHT, true); screen(f, PN_SCR_OFF); fake_run(f, 2000); CHECK_INT(f->wake_at, 0);      /* 没有要等的事：推完状态那一下马上就看到了 */
    const int64_t t = f->epoch / 1000 + 3600;
    f->sv.n_ev = 2; f->sv.ev[0].start = t + 7200; f->sv.ev[0].end = t + 9000; f->sv.ev[1].start = t; f->sv.ev[1].end = t + 1800; bus(f, PN_BUS_AGENDA, 0); fake_run(f, 2000);
    CHECK_INT(f->wake_at, (t - 300) * 1000);                                                                              /* 最近那场，提前五分钟 */
    link(f, false); fake_run(f, 3600000 - 290000); nudge(f); CHECK_INT(f->wake_at, t * 1000);                                             /* 提前那次已经过了，等开始那一刻 */
    RPC_OK(f, "settings_set", "{\"set\":{\"push_join\":false}}"); fake_run(f, 3000); CHECK_INT(f->wake_at, 0);              /* 关了开会提醒就不为它醒 */
    RPC_OK(f, "settings_set", "{\"set\":{\"night\":true}}"); fake_run(f, 3000);
    char w[32]; pn_fmt_when(w, sizeof w, f->wake_at, f->epoch, 480); CHECK_STR(w, "22:00");                                          /* 各模块自己排的定时器也算：夜间安静的起点 */
    fake_free(f);
}

PN_TEST(timers_set_behind_its_back)
{
    fake_t *f = up_spy(true); static pn_timer_t t; memset(&t, 0, sizeof t); fake_cap(f, PN_CAP_SLEEP_LIGHT, true); screen(f, PN_SCR_OFF); CHECK_INT(f->sleep, PN_SLEEP_LIGHT); CHECK_INT(f->wake_at, 0);
    pn_timer_start(f->c, &t, 600000, nothing, NULL); const int64_t at = f->epoch + 600000;                         /* 活做完后才排的定时器，没有任何通知 */
    fake_run(f, 1000); CHECK_INT(f->wake_at, at);                                                                         /* 一秒内会被看到，比平台「安静两秒才睡」早 */
    fake_run(f, 599000); CHECK_INT(f->wake_at, 0);                                                                        /* 到点办完事，不能还拿着过去的时刻 */
    fake_free(f);
}

PN_TEST(without_clock)
{
    fake_t *f = up_spy(false); static pn_timer_t t; memset(&t, 0, sizeof t); fake_cap(f, PN_CAP_SLEEP_LIGHT, true); fake_cap(f, PN_CAP_SLEEP_DEEP, true); link(f, false); batt(f, 10, false); screen(f, PN_SCR_OFF); fake_run(f, 2000);
    CHECK_INT(f->sleep, PN_SLEEP_LIGHT); CHECK_INT(f->wake_at, 0);                                                        /* 说不出几点醒，最多浅睡：平台自己每小时会醒 */
    fake_run(f, 2LL * 3600000); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);
    pn_timer_start(f->c, &t, 1800000, nothing, NULL); nudge(f); CHECK_INT(f->sleep, PN_SLEEP_NONE);                 /* 一小时内有定时的事，睡了会误 */
    pn_timer_stop(f->c, &t); nudge(f); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);
    f->epoch_ok = true; bus(f, PN_BUS_TIME_SET, 0); fake_run(f, 3000); CHECK_INT(f->sleep, PN_SLEEP_DEEP);                   /* 对上时了，电又少 */
    fake_free(f);
}

PN_TEST(tells_platform_only_on_change)
{
    fake_t *f = up_spy(true); link(f, false); fake_cap(f, PN_CAP_SLEEP_LIGHT, true); CHECK_INT(n_allow, 0); screen(f, PN_SCR_OFF); fake_run(f, 5000); CHECK_INT(n_allow, 1);
    for (int i = 0; i < 100; i++) nudge(f);
    fake_run(f, 3600000); CHECK_INT(n_allow, 1);
    for (int i = 0; i < 100; i++) { screen(f, PN_SCR_ON); screen(f, PN_SCR_OFF); }
    CHECK_INT(n_allow, 201); CHECK_INT(f->sleep, PN_SLEEP_LIGHT); CHECK_INT(fake_trace_n(f, PN_T_SLEEP_ASK), 101); CHECK_INT(fake_trace_n(f, PN_T_SLEEP_HOLD), 100);      /* 一百件小事不多记；每次熄屏有头有尾各一条 */
    fake_free(f);
}

/* ---------- 睡眠的埋点。手机的诊断看见有头没尾，就会说「没能睡着」「无线部分没反应」 ---------- */

static bool radio_mute; static pn_radio_port_t RP; static int (*real_stats)(void *);
static int maybe_stats(void *ctx) { return radio_mute ? PN_OK : real_stats(ctx); }
static fake_t *up_radio(pn_boot_why_t why, bool dark)
{
    fake_t *f = fake_new(NULL); RP = *f->port.radio; real_stats = RP.stats; RP.stats = maybe_stats; f->port.radio = &RP; radio_mute = false;
    if (dark) f->sv.screen = PN_SCR_OFF;
    fake_boot(f, why); fake_cap(f, PN_CAP_SLEEP_LIGHT, true);
    return f;
}
static void slept(fake_t *f, int ms) { f->now += ms; f->epoch += ms; ev_n(f, PN_EV_WAKE, PN_SLEEP_LIGHT); }
/* 六步各记了几条，写成「打算 拦着 睡着 醒了 无线 能用」 */
static const char *naps(fake_t *f)
{
    static char t[64]; static const uint16_t A[] = { PN_T_SLEEP_ASK, PN_T_SLEEP_HOLD, PN_T_SLEEP_IN, PN_T_SLEEP_WAKE, PN_T_SLEEP_C6, PN_T_SLEEP_READY };
    size_t n = 0; for (size_t i = 0; i < PN_ARRAY_LEN(A); i++) n += (size_t)snprintf(t + n, sizeof t - n, "%s%d", i ? " " : "", fake_trace_n(f, A[i]));
    return t;
}

PN_TEST(sleep_is_traced_once_per_dark)
{
    fake_t *f = up_radio(PN_BOOT_POWER_ON, false); int32_t a = -1, b = -1; bool ok = false;
    screen(f, PN_SCR_OFF); fake_run(f, 605000); CHECK_STR(naps(f), "1 0 0 0 0 0");
    slept(f, 120000); CHECK_STR(naps(f), "1 0 1 1 1 1");
    traced(f, PN_T_SLEEP_WAKE, NULL, &a, &b); CHECK_INT(a, 0); CHECK(b >= 120 && b <= 180);                              /* 从最后一次看的时候算起，不是从开机算起 */
    CHECK(traced(f, PN_T_SLEEP_C6, &ok, &a, NULL)); CHECK(ok); CHECK_INT(a, 0);
    for (int i = 0; i < 100; i++) { fake_run(f, 2000); slept(f, 10000); } CHECK_STR(naps(f), "1 0 1 1 1 1");               /* 每条蓝牙消息都会叫醒它，次次都记就停不下来了 */
    screen(f, PN_SCR_ON); CHECK_STR(naps(f), "1 0 1 1 1 1");                                                             /* 睡成过，亮屏不用再说什么 */
    screen(f, PN_SCR_OFF); fake_run(f, 2000); slept(f, 10000); CHECK_STR(naps(f), "2 0 2 2 2 2");
    fake_free(f);
}

PN_TEST(sleep_trace_when_it_never_slept)
{
    fake_t *f = up_radio(PN_BOOT_POWER_ON, false); int32_t a = 0;
    screen(f, PN_SCR_OFF); fake_run(f, 1000); screen(f, PN_SCR_ON); CHECK_STR(naps(f), "1 1 0 0 0 0"); traced(f, PN_T_SLEEP_HOLD, NULL, &a, NULL); CHECK_INT(a, 1);
    slept(f, 1000); CHECK_STR(naps(f), "1 1 0 0 0 0");                                                                   /* 键先到、醒来的消息后到：这一遍已经收尾了 */
    screen(f, PN_SCR_OFF); f->sv.ai_busy = true; nudge(f); fake_run(f, 5000); f->sv.ai_busy = false; nudge(f); CHECK_STR(naps(f), "2 1 0 0 0 0");      /* 中间干几秒活，不另起一遍 */
    f->sv.ai_busy = true; nudge(f); fake_run(f, 61000); CHECK_STR(naps(f), "3 2 0 0 0 0"); f->sv.ai_busy = false; nudge(f); CHECK_STR(naps(f), "4 2 0 0 0 0");      /* 拦久了：记下是谁，放手以后重新来一遍 */
    pn_power_off(f->c, PN_OFF_USER); CHECK_STR(naps(f), "4 3 0 0 0 0"); traced(f, PN_T_SLEEP_HOLD, NULL, &a, NULL); CHECK(a & 4096);
    fake_free(f);
}

PN_TEST(sleep_trace_when_the_radio_is_silent)
{
    fake_t *f = up_radio(PN_BOOT_POWER_ON, false); int32_t a = 0; bool ok = true; fake_cap(f, PN_CAP_SLEEP_DEEP, true); batt(f, 60, false); link(f, false);
    screen(f, PN_SCR_OFF); fake_run(f, 2000); radio_mute = true; slept(f, 10000); fake_run(f, 11000); CHECK_STR(naps(f), "1 0 1 1 0 0");
    ev_n(f, PN_EV_RADIO_LOST, 11000); CHECK_STR(naps(f), "1 0 1 1 1 0"); traced(f, PN_T_SLEEP_C6, &ok, &a, NULL); CHECK(!ok); CHECK_INT(a, PN_E_TIMEOUT);
    f->sv.ai_busy = true; nudge(f); fake_run(f, 61000); f->sv.ai_busy = false; nudge(f);
    fake_run(f, 1800000); CHECK_INT(f->sleep, PN_SLEEP_DEEP); CHECK_STR(naps(f), "1 0 1 1 1 0");                              /* 这一遍还没有结果，不开新的，免得把它盖掉 */
    radio_boot(f, "1.0", true); traced(f, PN_T_SLEEP_C6, &ok, &a, NULL); CHECK(ok); CHECK(a >= 1811000); CHECK_STR(naps(f), "2 0 1 1 2 1");      /* 后来通了补一条成功的，然后才记「打算深睡」 */
    CHECK(traced_at(f, PN_T_SLEEP_READY) > 0); traced(f, PN_T_SLEEP_ASK, NULL, &a, NULL); CHECK_INT(a, PN_SLEEP_DEEP);
    ev_n(f, PN_EV_RADIO_LOST, 11000); CHECK_STR(naps(f), "2 0 1 1 2 1");                                                  /* 已经说上过话，再断是另一回事 */
    fake_free(f);
    f = up_radio(PN_BOOT_POWER_ON, false); screen(f, PN_SCR_OFF); fake_run(f, 2000); slept(f, 10000); CHECK_STR(naps(f), "1 0 1 1 1 1");
    radio_mute = true; fake_run(f, 2000); slept(f, 10000); CHECK_STR(naps(f), "1 0 1 1 1 1");
    ev_n(f, PN_EV_RADIO_LOST, 11000); CHECK_STR(naps(f), "1 0 1 1 2 1"); traced(f, PN_T_SLEEP_C6, &ok, NULL, NULL); CHECK(!ok);      /* 后面几回醒来顺利的不记，出了事要记 */
    radio_boot(f, "1.0", true); CHECK_STR(naps(f), "1 0 1 1 3 2"); traced(f, PN_T_SLEEP_C6, &ok, NULL, NULL); CHECK(ok);
    fake_free(f);
}

PN_TEST(sleep_trace_across_deep_sleep)
{
    fake_t *f = up_radio(PN_BOOT_WAKE_DEEP, true); int32_t a = -1, b = -1;
    CHECK_STR(naps(f), "0 0 1 1 0 0"); traced(f, PN_T_SLEEP_WAKE, NULL, &a, &b); CHECK_INT(a, 0); CHECK_INT(b, 0);           /* 深睡醒来就是重启；「打算睡」是上一次开机记的 */
    fake_run(f, 600); radio_boot(f, "1.0", true); CHECK_STR(naps(f), "1 0 1 1 1 1"); traced(f, PN_T_SLEEP_READY, NULL, &a, NULL); CHECK_INT(a, 600);
    CHECK(traced_at(f, PN_T_SLEEP_ASK) > traced_at(f, PN_T_SLEEP_READY));                                                  /* 上一遍先收尾，才开新的 */
    fake_free(f);
    f = up_radio(PN_BOOT_POWER_ON, false); fake_run(f, 600); radio_boot(f, "1.0", true); CHECK_STR(naps(f), "0 0 0 0 0 0");       /* 普通开机和睡觉无关 */
    fake_free(f);
}

PN_TEST(sleep_trace_goes_deeper_once)
{
    fake_t *f = up_radio(PN_BOOT_POWER_ON, false); static pn_timer_t t; memset(&t, 0, sizeof t); int32_t a = 0; fake_cap(f, PN_CAP_SLEEP_DEEP, true); batt(f, 60, false); link(f, false);
    screen(f, PN_SCR_OFF); fake_run(f, 1800000); CHECK_INT(f->sleep, PN_SLEEP_DEEP); CHECK_STR(naps(f), "2 0 0 0 0 0"); traced(f, PN_T_SLEEP_ASK, NULL, &a, NULL); CHECK_INT(a, PN_SLEEP_DEEP);
    for (int i = 0; i < 20; i++) { pn_timer_start(f->c, &t, 60000, nothing, NULL); nudge(f); CHECK_INT(f->sleep, PN_SLEEP_LIGHT); fake_run(f, 62000); CHECK_INT(f->sleep, PN_SLEEP_DEEP); }
    CHECK_STR(naps(f), "2 0 0 0 0 0");                                                                                   /* 快到点时退回浅睡、过后又深睡，来回不记 */
    fake_free(f);
}

/* ==================== 计数 ==================== */

PN_TEST(holds_by_name)
{
    fake_t *f = up(); char n[8];
    CHECK(pn_settled(f->c)); pn_settling(f->c, "没占过", false); CHECK_INT(f->n_err, 1); CHECK_HAS(f->last_err, "没占过 没占着就放"); CHECK(pn_settled(f->c));      /* 多放一次不能变成负数 */
    for (int i = 0; i < 20; i++) { snprintf(n, sizeof n, "w%d", i); pn_settling(f->c, n, true); } CHECK_INT(f->n_err, 1 + 8);                                        /* 名字只记得下 12 个，但一个都不会漏数 */
    for (int i = 0; i < 19; i++) { snprintf(n, sizeof n, "w%d", i); pn_settling(f->c, n, false); CHECK(!pn_settled(f->c)); } pn_settling(f->c, "w19", false); CHECK(pn_settled(f->c));
    for (int i = 0; i < 100; i++) { pn_settling(f->c, "a", true); pn_settling(f->c, "a", false); } CHECK(pn_settled(f->c)); CHECK_INT(f->n_err, 9);
    fake_free(f);
}

PN_MAIN()
