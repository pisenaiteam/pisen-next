/*
 * test_ux.c —— 和真的导航、确认、按键、屏合在一起走：我这边以为的「弹出来、收掉、按一下」，在真的那头是不是这么回事。
 */
#include "sys_test.h"
#include "ux/pn_ux_i.h"
#include "pn_diag_gen.h"

static fake_t *home(void) { fake_t *f = up(); fake_caps_all(f); batt(f, 80, false); fake_run(f, 3000); CHECK_INT(pn_page(f->c), PN_PG_HOME); return f; }
static void both(fake_t *f, int ms) { fake_key(f, PN_KEY_LEFT, true); fake_key(f, PN_KEY_RIGHT, true); fake_run(f, ms); fake_key(f, PN_KEY_LEFT, false); fake_key(f, PN_KEY_RIGHT, false); }
static void dark(fake_t *f) { pn_sleep_now(f->c); fake_settle(f); CHECK(!pn_scr_lit(f->c)); }
/* 界面怎么点一行（firmware/ui/src/w/row.c）：开关发 SET_TOGGLE，正的去那一页，负的直接发那条意图，都带着行名 */
static void tap(fake_t *f, const char *id)
{
    const pn_row_vm_t *r = row(f, id); REQUIRE(r);
    if (r->kind == PN_ROW_SWITCH) fake_in(f, PN_IN_SET_TOGGLE, r->arg, 0, id); else if (r->arg > 0) fake_in(f, PN_IN_GO, r->arg, 0, id); else if (r->arg < 0) fake_in(f, (pn_intent_type_t)-r->arg, 0, 0, id);
}

PN_TEST(two_keys_then_yes)
{
    fake_t *f = home(); int32_t who = 0;
    both(f, 2100); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM); CHECK_STR(fake_m(f)->confirm.title, "要关机吗？"); CHECK_STR(fake_m(f)->confirm.yes.label, "关机"); CHECK(traced(f, PN_T_OFF_ASK, NULL, &who, NULL)); CHECK_INT(who, 1);
    fake_press(f, PN_KEY_RIGHT, 100); CHECK_INT(pn_ov(f->c), PN_OV_NONE); fake_run(f, 3000); CHECK_INT(f->off, 0);             /* 右键：算了 */
    dark(f); both(f, 2300); CHECK(pn_scr_lit(f->c)); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM);                                    /* 黑着屏也能按出来 */
    fake_run(f, 1200); fake_press(f, PN_KEY_LEFT, 100); CHECK(pn_ending(f->c)); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    fake_run(f, 400); CHECK_INT(pn_page(f->c), PN_PG_DOWN); CHECK_STR(pn_page_arg(f->c), ""); CHECK_INT(f->off, 0); fake_run(f, 3000); CHECK_INT(f->off, 1); CHECK_INT(pn_screen(f->c), PN_SCR_ON);
    fake_free(f);
}

PN_TEST(phone_reboots_it_in_the_dark)
{
    fake_t *f = home(); dark(f); RPC_OK(f, "power", "{\"do\":\"reboot\"}"); fake_run(f, 500);
    CHECK_INT(pn_page(f->c), PN_PG_DOWN); CHECK_STR(pn_page_arg(f->c), "reboot"); CHECK_INT(pn_screen(f->c), PN_SCR_ON); fake_run(f, 3000); CHECK_INT(f->reboots, 1);
    fake_free(f);
}

PN_TEST(walk_through_the_settings)
{
    fake_t *f = home(); int32_t who = 0;
    fake_in(f, PN_IN_GO, PN_PG_SETTINGS, 0, NULL); tap(f, "dnd"); CHECK(row(f, "dnd")->on); CHECK(fake_m(f)->sys.dnd); tap(f, "bri"); CHECK_INT(pn_page(f->c), PN_PG_SETTINGS);
    tap(f, "power"); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM); CHECK(traced(f, PN_T_OFF_ASK, NULL, &who, NULL)); CHECK_INT(who, 2); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(pn_page(f->c), PN_PG_SETTINGS); CHECK(!pn_ending(f->c));
    tap(f, "about"); CHECK_INT(pn_page(f->c), PN_PG_ABOUT); for (int i = 0; i < 5; i++) { tap(f, "version"); fake_run(f, 200); } CHECK_INT(pn_page(f->c), PN_PG_DIAG);
    fake_press(f, PN_KEY_RIGHT, 100); CHECK_INT(pn_page(f->c), PN_PG_ABOUT); fake_press(f, PN_KEY_RIGHT, 100); CHECK_INT(pn_page(f->c), PN_PG_SETTINGS); CHECK(row(f, "dnd") != NULL);      /* 退回来还是那一页的行 */
    fake_free(f);
}

PN_TEST(reset_needs_the_full_five_seconds)
{
    fake_t *f = home(); fake_in(f, PN_IN_GO, PN_PG_ACCOUNT, 0, NULL); tap(f, "reset"); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM); CHECK(fake_m(f)->confirm.hold);
    fake_press(f, PN_KEY_LEFT, 100); fake_press(f, PN_KEY_RIGHT, 3000); CHECK_INT(f->sv.n_wipe, 0); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM); CHECK_INT(fake_m(f)->confirm.hold_permille, 0);
    fake_press(f, PN_KEY_RIGHT, 5300); CHECK_INT(f->sv.n_wipe, 1); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    fake_free(f);
}

PN_TEST(battery_runs_down)
{
    fake_t *f = home(); fake_in(f, PN_IN_GO, PN_PG_ACCOUNT, 0, NULL);
    batt(f, 15, false); CHECK_STR(fake_m(f)->sys.chip, "电量 15%"); CHECK_INT(pn_page(f->c), PN_PG_ACCOUNT);                                        /* 15%：只在角上说 */
    batt(f, 5, false); CHECK_INT(pn_page(f->c), PN_PG_NOTICE); CHECK_STR(fake_m(f)->notice.title, "电量只剩 5% 了"); fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(pn_page(f->c), PN_PG_ACCOUNT);
    batt(f, 50, false); batt(f, 5, false); CHECK_INT(pn_page(f->c), PN_PG_NOTICE); batt(f, 6, true); CHECK_INT(pn_page(f->c), PN_PG_ACCOUNT);        /* 接上电源，它自己收掉，回到原来那页 */
    batt(f, 50, false); dark(f); batt(f, 3, false); CHECK(pn_scr_lit(f->c)); CHECK_STR(fake_m(f)->notice.title, "电量太低，先接电源"); fake_run(f, 1000); batt(f, 3, true); fake_run(f, 5000); CHECK_INT(f->off, 0); CHECK(pn_page(f->c) != PN_PG_NOTICE);
    batt(f, 3, false); fake_run(f, 7000); CHECK_INT(f->off, 1); CHECK_INT(f->off_why, PN_OFF_LOWBATT);
    fake_free(f);
}

PN_TEST(anything_stops_the_ringing)
{
    fake_t *f = home(); fake_in(f, PN_IN_GO, PN_PG_ACCOUNT, 0, NULL);
    for (int i = 0; i < 4; i++) {
        RPC_OK(f, "locate", "{\"on\":true}"); CHECK_INT(pn_page(f->c), PN_PG_NOTICE); CHECK_INT(f->led[PN_LED_LEFT], PN_LED_BLINK);
        if (i < 3) fake_press(f, (pn_key_t)i, 100); else fake_in(f, PN_IN_TOUCH, 0, 0, NULL);
        CHECK_INT(f->led[PN_LED_LEFT], PN_LED_OFF); CHECK_INT(f->led[PN_LED_RIGHT], PN_LED_OFF); fake_run(f, 1500); CHECK_INT(pn_page(f->c), PN_PG_ACCOUNT);      /* 这一下没有落到底下那页上 */
    }
    fake_free(f);
}

PN_TEST(sleeps_only_in_the_dark)
{
    fake_t *f = home(); CHECK_INT(f->sleep, PN_SLEEP_NONE);
    RPC_OK(f, "settings_set", "{\"set\":{\"aod\":true}}"); fake_run(f, 40000); CHECK_INT(pn_screen(f->c), PN_SCR_AOD); CHECK_INT(f->sleep, PN_SLEEP_NONE);      /* 常显时 P4 照跑，docs/01 §4.1 的 S1 */
    RPC_OK(f, "settings_set", "{\"set\":{\"aod\":false}}"); CHECK_INT(pn_screen(f->c), PN_SCR_OFF); fake_run(f, 3000); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);
    fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(f->sleep, PN_SLEEP_NONE); fake_run(f, 31 * 60000); CHECK_INT(f->sleep, PN_SLEEP_DEEP);
    fake_free(f);
}

PN_TEST(wifi_in_the_control_centre)
{
    fake_t *f = home(); RPC_OK(f, "wifi_set", "{\"ssid\":\"家里\",\"psk\":\"12345678\"}"); pn_ev_t e = { .type = PN_EV_WIFI }; e.u.wifi.st = PN_WIFI_UP; PN_COPY(e.u.wifi.ssid, "家里"); PN_COPY(e.u.wifi.ip, "192.168.1.5"); fake_ev(f, e); CHECK(fake_m(f)->sys.wifi_up);
    const pn_cc_vm_t *cc = &fake_m(f)->cc; int s = f->n_wifi_scan;
    fake_in(f, PN_IN_CC, 1, 0, NULL); CHECK_STR(cc->wifi, "家里"); fake_in(f, PN_IN_CC_SUB, PN_CC_WIFI, 0, NULL); CHECK_INT(f->n_wifi_scan, s + 1); CHECK_INT(cc->n, 2); CHECK_STR(cc->rows[0].sub, "已连接"); CHECK_STR(cc->rows[1].title, "家里");
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_WIFI_ON, 0, NULL); CHECK_STR(cc->wifi, "已关"); CHECK_INT(cc->n, 1); CHECK(!fake_m(f)->sys.wifi_up);
    int ed = f->hap[PN_HAP_EDGE]; fake_in(f, PN_IN_CC_SUB, PN_CC_MAIN, 0, NULL); fake_in(f, PN_IN_CC_SUB, PN_CC_WIFI, 0, NULL); CHECK_INT(f->hap[PN_HAP_EDGE], ed);                /* 关着时翻到这一面，不振 */
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_WIFI_ON, 0, NULL); fake_in(f, PN_IN_WIFI_JOIN, 0, 0, "隔壁"); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM); CHECK_STR(fake_m(f)->confirm.title, "要在手机上填密码"); fake_press(f, PN_KEY_RIGHT, 100); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    fake_free(f);
}

PN_TEST(hundred_times)
{
    fake_t *f = home();
    for (int i = 0; i < 100; i++) { batt(f, 5, false); batt(f, 50, true); ev_n(f, PN_EV_THERMAL, 1); ev_n(f, PN_EV_THERMAL, 0); RPC_OK(f, "locate", "{\"on\":true}"); RPC_OK(f, "locate", "{\"on\":false}"); both(f, 2100); fake_run(f, 50); fake_press(f, PN_KEY_RIGHT, 60); }
    CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK(pn_settled(f->c)); CHECK(!pn_ending(f->c)); CHECK_INT(f->led[PN_LED_LEFT], PN_LED_OFF); fake_run(f, 60000); CHECK_INT(f->sleep, PN_SLEEP_LIGHT);      /* 没有谁占着不放，照样能睡 */
    fake_free(f);
}

PN_MAIN()
