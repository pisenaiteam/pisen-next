/* 设置：默认值、存盘、两边都能改、安静和夜间、三页 */
#include "sys_test.h"
#include "pn_diag_gen.h"

#define SET(f) pn_set((f)->c)
#define CALL(f) pn_set_call((f)->c)

/* ==================== 默认值、读、存 ==================== */

PN_TEST(defaults_are_complete)
{
    fake_t *f = up(); const pn_m_settings_t *v = SET(f); const pn_m_call_cfg_t *k = CALL(f);
    CHECK_INT(v->rev, 1); CHECK_INT(v->bri, 80); CHECK_INT(v->vol, 60); CHECK_INT(v->call_vol, 70);
    CHECK(!v->dnd); CHECK(!v->night); CHECK_INT(v->night_from, 1320); CHECK_INT(v->night_to, 480);
    CHECK(!v->aod); CHECK(v->auto_off); CHECK_INT(v->off_home_s, 15); CHECK_INT(v->off_page_s, 30);           /* D18、D19 */
    CHECK(v->haptic); CHECK(!v->reduce); CHECK(!v->say_reply); CHECK(!v->cloud_ok); CHECK(v->rec_sync); CHECK(v->caption); CHECK(v->auto_clean);
    CHECK(v->push_join && v->push_ride && v->push_price && v->push_todo); CHECK_INT(v->join_before_min, 5); CHECK_STR(v->lang, "zh"); CHECK(v->wifi_on);
    CHECK_INT(k->rev, 1); CHECK(k->popup); CHECK(k->vibrate); CHECK_INT(k->answer_when, PNE_CALL_WHEN_NEVER);  /* D13：来电代接默认关 */
    CHECK_INT(k->answer_sec, 6); CHECK_INT(k->vip_sec, 25); CHECK(k->disclose); CHECK(k->missed_todo); CHECK(!k->keep_audio); CHECK(!k->handoff_ok); CHECK_INT(k->n_sms, 0); CHECK_STR(k->relay_no, "");
    bool ok = false; CHECK(traced(f, PN_T_BOOT_CFG, &ok, NULL, NULL)); CHECK(ok);
    CHECK(!fake_fs_has(f, PN_VOL_DATA, "st/set.json"));                                                         /* 没改过就不写 */
    fake_free(f);
}

PN_TEST(get_returns_every_field)
{
    fake_t *f = up(); const char *e; cJSON *r = fake_rpc(f, "settings_get", "", &e);
    CHECK_STR(e, "ok"); REQUIRE(r);
    pn_m_settings_t v; pn_m_call_cfg_t k;
    CHECK(pn_m_settings_dec(sub(r, "set"), &v) == NULL); CHECK(pn_m_call_cfg_dec(sub(r, "call"), &k) == NULL);
    CHECK_INT(v.has, SET(f)->has); CHECK_INT(v.has, PN_M_SETTINGS_HAS_WIFI_ON * 2 - 1);                         /* wifi_on 是最后一位：一位都不缺 */
    CHECK_INT(k.has, PN_M_CALL_CFG_HAS_RELAY_NO * 2 - 1);
    CHECK_INT(v.bri, 80); CHECK_INT(v.night_from, 1320); CHECK_STR(v.lang, "zh");
    cJSON_Delete(r);
    fake_free(f);
}

PN_TEST(phone_sets_and_it_is_saved)
{
    fake_t *f = up(); const char *e;
    ear_clear(f);
    cJSON *r = fake_rpc(f, "settings_set", "{\"set\":{\"bri\":35,\"dnd\":true},\"call\":{\"answer_when\":\"busy\",\"answer_sec\":10,\"sms\":[\"在开会，晚点回\"],\"relay_no\":\"+86 755-1234\"}}", &e);
    CHECK_STR(e, "ok"); CHECK_INT(num(r, "rev"), 2); cJSON_Delete(r);
    CHECK_INT(SET(f)->bri, 35); CHECK(SET(f)->dnd); CHECK_INT(CALL(f)->answer_when, PNE_CALL_WHEN_BUSY); CHECK_INT(CALL(f)->answer_sec, 10);
    CHECK_INT(CALL(f)->n_sms, 1); CHECK_STR(CALL(f)->sms[0], "在开会，晚点回"); CHECK_STR(CALL(f)->relay_no, "+86 755-1234");
    CHECK_INT(SET(f)->rev, 2); CHECK_INT(CALL(f)->rev, 2); CHECK_INT(SET(f)->vol, 60);                           /* 没发的不动 */
    CHECK_INT(heard(f, PN_BUS_SETTINGS), 1); CHECK_INT(heard_n(f, PN_BUS_SETTINGS), 0);                          /* 好几项：0 */
    fake_run(f, 2000);
    CHECK_INT(fake_push_n(f, "settings_chg"), 0);                                                               /* 手机自己改的不用推回去 */
    CHECK_HAS(file(f, "st/set.json"), "\"bri\":35");
    fake_reboot(f);
    CHECK_INT(SET(f)->bri, 35); CHECK(SET(f)->dnd); CHECK_INT(SET(f)->rev, 2); CHECK_INT(CALL(f)->answer_when, PNE_CALL_WHEN_BUSY); CHECK_STR(CALL(f)->sms[0], "在开会，晚点回"); CHECK_STR(CALL(f)->relay_no, "+86 755-1234");
    fake_free(f);
}

PN_TEST(one_field_carries_its_id)
{
    fake_t *f = up();
    ear_clear(f); RPC_OK(f, "settings_set", "{\"set\":{\"vol\":10}}"); CHECK_INT(heard_n(f, PN_BUS_SETTINGS), PN_SET_VOL);
    ear_clear(f); RPC_OK(f, "settings_set", "{\"set\":{\"night_from\":1380,\"night_to\":420}}"); CHECK_INT(heard(f, PN_BUS_SETTINGS), 1); CHECK_INT(heard_n(f, PN_BUS_SETTINGS), PN_SET_NIGHT);
    ear_clear(f); RPC_OK(f, "settings_set", "{\"call\":{\"vip_sec\":30}}"); CHECK_INT(heard_n(f, PN_BUS_SETTINGS), PN_SET_CALL_SEC);
    ear_clear(f); RPC_OK(f, "settings_set", "{\"set\":{\"vol\":10}}"); CHECK_INT(heard(f, PN_BUS_SETTINGS), 0); CHECK_INT(SET(f)->rev, 4);   /* 没变就不惊动谁，也不加版本 */
    fake_free(f);
}

PN_TEST(bad_values_change_nothing)
{
    fake_t *f = up();
    static const struct { const char *req, *err; } T[] = {
        { "{\"set\":{\"bri\":101}}", "bad_field:bri" }, { "{\"set\":{\"bri\":-1}}", "bad_field:bri" }, { "{\"set\":{\"bri\":\"亮\"}}", "bad_field:bri" },
        { "{\"set\":{\"vol\":60,\"night_from\":1440}}", "bad_field:night_from" }, { "{\"set\":{\"night_to\":70000}}", "bad_field:night_to" },
        { "{\"set\":{\"off_home_s\":4}}", "bad_field:off_home_s" }, { "{\"set\":{\"off_page_s\":601}}", "bad_field:off_page_s" }, { "{\"set\":{\"join_before_min\":61}}", "bad_field:join_before_min" },
        { "{\"set\":{\"lang\":\"en\"}}", "bad_field:lang" }, { "{\"set\":{\"dnd\":\"yes\"}}", "bad_field:dnd" },
        { "{\"call\":{\"answer_when\":2}}", "bad_field:answer_when" }, { "{\"call\":{\"answer_sec\":0}}", "bad_field:answer_sec" }, { "{\"call\":{\"vip_sec\":61}}", "bad_field:vip_sec" },
        { "{\"call\":{\"relay_no\":\"abc\"}}", "bad_field:relay_no" }, { "{\"call\":{\"sms\":[\"\"]}}", "bad_field:sms" },
        { "{\"set\":[1],\"call\":{}}", "bad_field:set" }, { "{\"set\":{},\"call\":7}", "bad_field:call" }, { "{}", "bad_field:set" }, { "{\"set\":null}", "bad_field:set" },
        { "{\"set\":{\"vol\":5},\"call\":{\"answer_sec\":99}}", "bad_field:answer_sec" },                         /* 有一项坏，好的那项也不改 */
    };
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) RPC_ERR(f, "settings_set", T[i].req, T[i].err);
    CHECK_INT(SET(f)->rev, 1); CHECK_INT(SET(f)->vol, 60); CHECK_INT(SET(f)->bri, 80); CHECK_INT(CALL(f)->answer_sec, 6);
    fake_run(f, 3000); CHECK(!fake_fs_has(f, PN_VOL_DATA, "st/set.json"));
    RPC_OK(f, "settings_set", "{\"set\":{\"bri\":0,\"off_home_s\":600,\"新来的\":1}}"); CHECK_INT(SET(f)->bri, 0); CHECK_INT(SET(f)->off_home_s, 600);   /* 到边可以；不认识的字段跳过 */
    RPC_OK(f, "settings_set", "{\"call\":{\"answer_when\":\"always\"}}"); CHECK_INT(CALL(f)->answer_when, PNE_CALL_WHEN_ALWAYS);
    RPC_ERR(f, "settings_set", "{\"call\":{\"answer_when\":\"以后才有的\",\"vibrate\":false}}", "bad_field:answer_when");
    CHECK_INT(CALL(f)->answer_when, PNE_CALL_WHEN_ALWAYS); CHECK(CALL(f)->vibrate);                                            /* 没有悄悄变成「不代接」，同一条里的别的项也没动 */
    RPC_OK(f, "settings_set", "{\"call\":{\"answer_when\":null,\"vibrate\":false}}"); CHECK_INT(CALL(f)->answer_when, PNE_CALL_WHEN_ALWAYS); CHECK(!CALL(f)->vibrate);      /* null = 没带 */
    fake_free(f);
}

/* ==================== 在背夹上改 ==================== */

PN_TEST(device_change_is_pushed_once)
{
    fake_t *f = up();
    ear_clear(f);
    for (int i = 10; i <= 100; i += 10) { fake_in(f, PN_IN_SET_VALUE, PN_SET_BRI, i, NULL); fake_run(f, 30); }   /* 拖滑条 */
    CHECK_INT(SET(f)->bri, 100); CHECK_INT(heard_n(f, PN_BUS_SETTINGS), PN_SET_BRI); CHECK_INT(fake_push_n(f, "settings_chg"), 0);
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_DND, 0, NULL); CHECK(SET(f)->dnd);
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_CALL_VIBRATE, 0, NULL); CHECK(!CALL(f)->vibrate);
    fake_run(f, 400);
    CHECK_INT(fake_push_n(f, "settings_chg"), 1);
    const cJSON *p = fake_push(f, "settings_chg", 0), *s = sub(p, "set"), *k = sub(p, "call");
    CHECK_INT(num(s, "bri"), 100); CHECK(pn_jb(s, "dnd", false)); CHECK(!pn_jb(k, "vibrate", true)); CHECK(sub(s, "vol") == NULL); CHECK(sub(k, "popup") == NULL);   /* 只带变了的 */
    CHECK_INT(num(s, "rev"), SET(f)->rev); CHECK_INT(num(k, "rev"), SET(f)->rev); CHECK_INT(SET(f)->rev, 1 + 10 + 2);
    CHECK_INT(f->sv.push[f->sv.n_push - 1].flags, PN_P_SETTINGS_CHG_FLAGS);
    fake_run(f, 5000); CHECK_INT(fake_push_n(f, "settings_chg"), 1);
    CHECK_HAS(file(f, "st/set.json"), "\"own\":{");
    fake_free(f);
}

PN_TEST(device_values_are_clamped)
{
    fake_t *f = up();
    fake_in(f, PN_IN_SET_VALUE, PN_SET_BRI, 900, NULL); CHECK_INT(SET(f)->bri, 100);
    fake_in(f, PN_IN_SET_VALUE, PN_SET_BRI, -900, NULL); CHECK_INT(SET(f)->bri, 0);
    fake_in(f, PN_IN_SET_VALUE, PN_SET_CALL_SEC, 0, NULL); CHECK_INT(CALL(f)->answer_sec, 1);
    uint32_t r = SET(f)->rev;
    fake_in(f, PN_IN_SET_VALUE, 99, 1, NULL); fake_in(f, PN_IN_SET_TOGGLE, 0, 0, NULL); fake_in(f, PN_IN_SET_TOGGLE, -3, 0, NULL);   /* 没有这一项 */
    CHECK_INT(SET(f)->rev, r);
    pn_m_settings_t p = { .has = PN_M_SETTINGS_HAS_LANG | PN_M_SETTINGS_HAS_OFF_HOME_S, .off_home_s = 2, .lang = "xx" };
    pn_set_change(f->c, &p, NULL); fake_settle(f); CHECK_STR(SET(f)->lang, "zh"); CHECK_INT(SET(f)->off_home_s, 5);
    fake_free(f);
}

PN_TEST(steps_on_screen)
{
    fake_t *f = up();
    static const int want[] = { 100, 30, 60, 100 };                                                              /* 从 60 起点：换到下一档 */
    for (int i = 0; i < 4; i++) { fake_in(f, PN_IN_SET_TOGGLE, PN_SET_VOL, 0, NULL); CHECK_INT(SET(f)->vol, want[i]); }
    static const int sec[] = { 10, 3, 6 };
    for (int i = 0; i < 3; i++) { fake_in(f, PN_IN_SET_TOGGLE, PN_SET_CALL_SEC, 0, NULL); CHECK_INT(CALL(f)->answer_sec, sec[i]); }
    for (int i = 1; i <= PNE_CALL_WHEN__N; i++) { fake_in(f, PN_IN_SET_TOGGLE, PN_SET_CALL_WHEN, 0, NULL); CHECK_INT(CALL(f)->answer_when, (PNE_CALL_WHEN_NEVER + i) % PNE_CALL_WHEN__N); }
    fake_free(f);
}

PN_TEST(cloud_needs_a_yes)
{
    fake_t *f = up();
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_CLOUD_OK, 0, NULL);
    CHECK(f->sv.confirm_on); CHECK_HAS(f->sv.confirm_body, "传给转文字和写纪要的服务"); CHECK(!SET(f)->cloud_ok);
    fake_answer(f, false); CHECK(!SET(f)->cloud_ok);
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_CLOUD_OK, 0, NULL); fake_answer(f, true); CHECK(SET(f)->cloud_ok);
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_CLOUD_OK, 0, NULL); CHECK(!f->sv.confirm_on); CHECK(!SET(f)->cloud_ok);   /* 收回不用问 */
    fake_run(f, 1000); CHECK(!pn_jb(sub(fake_push(f, "settings_chg", -1), "set"), "cloud_ok", true));
    fake_free(f);
}

/* ==================== 两边都改过 ==================== */

PN_TEST(both_sides_changed)
{
    fake_t *f = up();
    link(f, false);
    fake_in(f, PN_IN_SET_VALUE, PN_SET_BRI, 20, NULL);                                                           /* 背夹：第 2 版改亮度 */
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_DND, 0, NULL);                                                           /* 第 3 版开勿扰 */
    fake_run(f, 2000); CHECK_INT(SET(f)->rev, 3); CHECK_INT(fake_push_n(f, "settings_chg"), 0);
    link(f, true);
    const char *e; cJSON *r = fake_rpc(f, "settings_set", "{\"set\":{\"rev\":2,\"bri\":90,\"dnd\":false,\"vol\":15}}", &e);      /* 手机见过第 2 版，没见过第 3 版 */
    CHECK_STR(e, "ok"); CHECK_INT(num(r, "rev"), 4); cJSON_Delete(r);
    CHECK_INT(SET(f)->bri, 90);                                                                                  /* 亮度手机知道背夹改过，听手机的 */
    CHECK(SET(f)->dnd);                                                                                          /* 勿扰背夹改得更晚，留着 */
    CHECK_INT(SET(f)->vol, 15);                                                                                  /* 别的照样听手机的，不跟着丢 */
    fake_run(f, 500);
    const cJSON *p = sub(fake_push(f, "settings_chg", 0), "set"); REQUIRE(p);
    CHECK(pn_jb(p, "dnd", false)); CHECK(sub(p, "bri") == NULL); CHECK_INT(num(p, "rev"), 4);                     /* 推回去让手机改过来 */
    RPC_OK(f, "settings_set", "{\"set\":{\"rev\":4,\"dnd\":false}}"); CHECK(!SET(f)->dnd);                        /* 见过了再改就听它的 */
    RPC_OK(f, "settings_set", "{\"set\":{\"rev\":2,\"dnd\":true}}"); CHECK(SET(f)->dnd);                          /* 已经被手机盖掉的旧改动，不再拿来压它 */
    fake_run(f, 2000); CHECK_HAS(file(f, "st/set.json"), "\"own\":{}");
    fake_free(f);
}

PN_TEST(phone_is_ahead)
{
    fake_t *f = up(); const char *e;
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_DND, 0, NULL);
    cJSON *r = fake_rpc(f, "settings_set", "{\"set\":{\"rev\":40,\"dnd\":false}}", &e); CHECK_INT(num(r, "rev"), 40); cJSON_Delete(r);
    CHECK_INT(SET(f)->rev, 40); CHECK(!SET(f)->dnd);
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_DND, 0, NULL); CHECK_INT(SET(f)->rev, 41);
    r = fake_rpc(f, "settings_set", "{\"set\":{\"rev\":4294967295,\"bri\":11}}", &e); CHECK_INT(num(r, "rev"), 42); cJSON_Delete(r);      /* 离谱的版本号当作没带 */
    CHECK_INT(SET(f)->bri, 11);
    /* 「谁改得晚」重启后还记得 */
    fake_run(f, 1000); fake_in(f, PN_IN_SET_VALUE, PN_SET_VOL, 33, NULL); fake_run(f, 1000); fake_reboot(f);
    RPC_OK(f, "settings_set", "{\"set\":{\"rev\":42,\"vol\":77}}"); CHECK_INT(SET(f)->vol, 33);
    fake_free(f);
}

/* ==================== 存盘出事 ==================== */

PN_TEST(power_cut_keeps_last_saved)
{
    for (int how = FAKE_CUT_SYNCED; how <= FAKE_CUT_TORN; how++) {
        fake_t *f = up();
        RPC_OK(f, "settings_set", "{\"set\":{\"bri\":44}}"); fake_run(f, 2000);                                  /* 写好了 */
        RPC_OK(f, "settings_set", "{\"set\":{\"bri\":55}}");                                                     /* 还没来得及写 */
        fake_power_cut(f, (fake_cut_t)how);
        CHECK_INT(SET(f)->bri, 44); CHECK_INT(SET(f)->rev, 2);
        RPC_OK(f, "settings_set", "{\"set\":{\"bri\":55}}"); fake_run(f, 800);
        f->lane[PN_LANE_DATA].hold = false; fake_power_cut(f, (fake_cut_t)how); CHECK_INT(SET(f)->bri, 55);
        fake_free(f);
    }
}

PN_TEST(broken_file_falls_back)
{
    fake_t *f = up(); bool ok = true; int32_t a = 0;
    fake_fs_put(f, PN_VOL_DATA, "st/set.json", "{\"set\":{\"bri\":4", 15); fake_reboot(f);
    CHECK_INT(SET(f)->bri, 80); CHECK_INT(SET(f)->rev, 1); CHECK(traced(f, PN_T_BOOT_CFG, &ok, &a, NULL)); CHECK(!ok); CHECK_INT(a, PN_E_CRC);
    /* 只坏几项：坏的用默认，好的留着 */
    const char *t = "{\"v\":1,\"set\":{\"rev\":9,\"bri\":44,\"vol\":999,\"dnd\":\"x\",\"night_from\":5000,\"lang\":\"??\"},\"call\":{\"answer_sec\":8,\"answer_when\":\"maybe\",\"sms\":[1]},\"own\":{\"bri\":7,\"vol\":99}}";
    doc(f, "st/set.json", t); fake_reboot(f);
    CHECK(traced(f, PN_T_BOOT_CFG, &ok, &a, NULL)); CHECK(!ok);
    CHECK_INT(SET(f)->rev, 9); CHECK_INT(SET(f)->bri, 44); CHECK_INT(SET(f)->vol, 60); CHECK(!SET(f)->dnd); CHECK_INT(SET(f)->night_from, 1320); CHECK_STR(SET(f)->lang, "zh");
    CHECK_INT(CALL(f)->answer_sec, 8); CHECK_INT(CALL(f)->answer_when, PNE_CALL_WHEN_NEVER); CHECK_INT(CALL(f)->n_sms, 0);
    RPC_OK(f, "settings_set", "{\"set\":{\"rev\":6,\"bri\":5,\"vol\":33}}"); CHECK_INT(SET(f)->bri, 44); CHECK_INT(SET(f)->vol, 33);      /* 亮度是背夹第 7 版改的，手机只见过第 6 版；音量写的「第 99 版」是胡话，不认 */
    /* 形状全不对也不许崩 */
    static const char *const JUNK[] = { "[]", "7", "{}", "{\"set\":[],\"call\":\"\"}", "{\"set\":{\"rev\":-5},\"call\":{},\"own\":3}", "" };
    for (size_t i = 0; i < PN_ARRAY_LEN(JUNK); i++) { doc(f, "st/set.json", JUNK[i]); fake_reboot(f); CHECK_INT(SET(f)->bri, 80); CHECK_INT(SET(f)->rev, 1); CHECK_INT(CALL(f)->answer_sec, 6); }
    RPC_OK(f, "settings_set", "{\"set\":{\"bri\":12}}"); fake_run(f, 2000); fake_reboot(f); CHECK_INT(SET(f)->bri, 12);       /* 之后照常能存 */
    fake_free(f);
}

PN_TEST(busy_or_stuck_writer)
{
    fake_t *f = up();
    f->lane[PN_LANE_DATA].again = 3;
    RPC_OK(f, "settings_set", "{\"set\":{\"bri\":21}}"); fake_run(f, 20000); CHECK_HAS(file(f, "st/set.json"), "\"bri\":21");
    f->lane[PN_LANE_DATA].hold = true;
    RPC_OK(f, "settings_set", "{\"set\":{\"bri\":22}}"); fake_run(f, 10000); CHECK_INT(SET(f)->bri, 22); CHECK_HAS(file(f, "st/set.json"), "\"bri\":21"); CHECK(!pn_store_idle(f->c));
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 1000); CHECK_HAS(file(f, "st/set.json"), "\"bri\":22"); CHECK(pn_store_idle(f->c));
    fake_free(f);
}

/* ==================== 安静、夜间 ==================== */

PN_TEST(night_crosses_midnight)
{
    fake_t *f = up(); pn_core_t *c = f->c;
    RPC_OK(f, "settings_set", "{\"set\":{\"night\":true}}");                                                     /* 22:00–08:00 */
    static const struct { int h, m; bool night; } T[] = { { 21, 59, 0 }, { 22, 0, 1 }, { 23, 59, 1 }, { 0, 0, 1 }, { 7, 59, 1 }, { 8, 0, 0 }, { 14, 0, 0 } };
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) { fake_time(f, 2026, 11, 26, T[i].h, T[i].m); CHECK_INT(pn_is_night(c), T[i].night); CHECK_INT(pn_quiet(c), T[i].night); }
    RPC_OK(f, "settings_set", "{\"set\":{\"night_from\":780,\"night_to\":840}}");                                /* 13:00–14:00，不跨零点 */
    static const struct { int h, m; bool night; } U[] = { { 12, 59, 0 }, { 13, 0, 1 }, { 13, 59, 1 }, { 14, 0, 0 } };
    for (size_t i = 0; i < PN_ARRAY_LEN(U); i++) { fake_time(f, 2026, 11, 26, U[i].h, U[i].m); CHECK_INT(pn_is_night(c), U[i].night); }
    RPC_OK(f, "settings_set", "{\"set\":{\"night_from\":600,\"night_to\":600}}"); CHECK(!pn_is_night(c));          /* 起止一样 = 没有夜间，不是一整天 */
    fake_free(f);
}

PN_TEST(quiet_is_told_only_on_change)
{
    fake_t *f = up();
    RPC_OK(f, "settings_set", "{\"set\":{\"night\":true}}");
    fake_time(f, 2026, 11, 26, 21, 59); ear_clear(f);
    fake_run(f, 59000); CHECK_INT(heard(f, PN_BUS_QUIET), 0);
    fake_run(f, 1000); CHECK_INT(heard(f, PN_BUS_QUIET), 1); CHECK_INT(heard_n(f, PN_BUS_QUIET), 1);              /* 22:00 整点那一刻 */
    f->sv.rec_on = true; bus(f, PN_BUS_REC, 1); f->sv.call_on = true; bus(f, PN_BUS_CALL, 1); fake_in(f, PN_IN_SET_TOGGLE, PN_SET_DND, 0, NULL);
    CHECK_INT(heard(f, PN_BUS_QUIET), 1);                                                                        /* 已经安静了，再多几个理由不用再说 */
    fake_run(f, 10LL * 3600000); CHECK(!pn_is_night(f->c)); CHECK(pn_quiet(f->c)); CHECK_INT(heard(f, PN_BUS_QUIET), 1);   /* 早上了，但还在录音 */
    f->sv.rec_on = false; bus(f, PN_BUS_REC, 0); f->sv.call_on = false; bus(f, PN_BUS_CALL, 0); CHECK(pn_quiet(f->c)); CHECK_INT(heard(f, PN_BUS_QUIET), 1);
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_DND, 0, NULL); CHECK(!pn_quiet(f->c)); CHECK_INT(heard(f, PN_BUS_QUIET), 2); CHECK_INT(heard_n(f, PN_BUS_QUIET), 0);
    fake_free(f);
}

PN_TEST(night_without_clock_and_clock_jumps)
{
    fake_t *f = up();
    RPC_OK(f, "settings_set", "{\"set\":{\"night\":true}}");
    f->epoch_ok = false; bus(f, PN_BUS_TIME_SET, 0); CHECK(!pn_is_night(f->c)); CHECK(!pn_quiet(f->c));           /* 不知道几点就不当夜里 */
    CHECK_INT(pn_next_due(f->c) == INT64_MAX || pn_next_due(f->c) - f->now > 1, 1);
    ear_clear(f); fake_time(f, 2026, 11, 26, 23, 30); CHECK(pn_quiet(f->c)); CHECK_INT(heard_n(f, PN_BUS_QUIET), 1);
    fake_time(f, 2026, 11, 26, 15, 0); CHECK(!pn_quiet(f->c)); CHECK_INT(heard_n(f, PN_BUS_QUIET), 0);            /* 往回跳 */
    ear_clear(f); fake_run(f, 7LL * 3600000 - 1000); CHECK_INT(heard(f, PN_BUS_QUIET), 0); fake_run(f, 1000); CHECK_INT(heard_n(f, PN_BUS_QUIET), 1);      /* 重新按新钟点排 */
    pn_tz_set(f->c, 0); bus(f, PN_BUS_TIME_SET, 0); CHECK(!pn_quiet(f->c));                                       /* 换了时区：伦敦才下午两点 */
    fake_free(f);
}

/* ==================== 三页 ==================== */

PN_TEST(settings_page)
{
    fake_t *f = up(); const pn_list_vm_t *l = &fake_m(f)->list;
    fake_in(f, PN_IN_GO, PN_PG_SETTINGS, 0, NULL);
    CHECK_STR(l->title, "设置"); CHECK(l->n <= PN_LIST_MAX); CHECK_INT(l->n, 30);
    CHECK_INT(row(f, "bri")->pct, 80); CHECK_STR(row_value(f, "bri"), "80%"); CHECK_INT(row(f, "bri")->kind, PN_ROW_SLIDER);
    CHECK_INT(row(f, "dnd")->kind, PN_ROW_SWITCH); CHECK(!row(f, "dnd")->on); CHECK_INT(row_arg(f, "dnd"), PN_SET_DND);
    CHECK_STR(row_sub(f, "night"), "22:00 到 08:00 不提醒"); CHECK_STR(row_sub(f, "auto_off"), "主页 15 秒，其他页 30 秒"); CHECK_STR(row_sub(f, "push_join"), "开始前 5 分钟叫你");
    CHECK_STR(row_sub(f, "caption"), "要先同意录音上云"); CHECK_STR(row_value(f, "storage"), "还能录 31 小时"); CHECK_STR(row_value(f, "about"), "0.1.0"); CHECK_STR(row_value(f, "call_set"), "会弹出来");
    rows_fit(f); CHECK_INT(row_arg(f, "account"), PN_PG_ACCOUNT); CHECK_INT(row_arg(f, "wifi"), PN_PG_WIFI); CHECK_INT(row_arg(f, "storage"), PN_PG_STORAGE); CHECK_INT(row_arg(f, "call_set"), PN_PG_CALL_SET); CHECK_INT(row_arg(f, "power"), -PN_IN_POWER_ASK);
    uint32_t rev = l->rev;
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_DND, 0, NULL); CHECK(row(f, "dnd")->on); CHECK(l->rev > rev);             /* 改了马上重画 */
    RPC_OK(f, "settings_set", "{\"set\":{\"night_from\":1385,\"join_before_min\":0,\"auto_off\":false,\"wifi_on\":false},\"call\":{\"popup\":false}}");
    CHECK_STR(row_sub(f, "night"), "23:05 到 08:00 不提醒"); CHECK_STR(row_sub(f, "push_join"), "到点叫你"); CHECK_STR(row_sub(f, "auto_off"), "关着会比较费电"); CHECK_STR(row_value(f, "wifi"), "已关"); CHECK_STR(row_value(f, "call_set"), "不弹出来"); rows_fit(f);
    RPC_OK(f, "settings_set", "{\"set\":{\"off_home_s\":600,\"off_page_s\":600,\"auto_off\":true,\"cloud_ok\":true,\"join_before_min\":30}}"); rows_fit(f);             /* 数字最长的时候 */
    f->sv.fs.st = PNE_FS_STATE_USB; bus(f, PN_BUS_FS, 0); CHECK_STR(row_value(f, "storage"), "电脑在用");
    f->sv.fs.st = PNE_FS_STATE_FAULT; bus(f, PN_BUS_FS, 0); CHECK_STR(row_value(f, "storage"), "用不了");
    ev_n(f, PN_EV_ANCS_STATE, PN_ANCS_READY); CHECK_STR(row_sub(f, "account"), "账号、蓝牙、通知共享都绑好了"); rows_fit(f); ev_n(f, PN_EV_ANCS_STATE, PN_ANCS_DENIED); CHECK_STR(row_sub(f, "account"), "已绑定 · 通知没开");
    for (int i = 0; i < l->n; i++) for (int j = 0; j < i; j++) if (!strcmp(l->rows[i].id, l->rows[j].id)) PN_FAIL_("两行的编号一样：%s", l->rows[i].id);
    fake_free(f);
}

PN_TEST(account_page)
{
    fake_t *f = up();
    fake_in(f, PN_IN_GO, PN_PG_ACCOUNT, 0, NULL);
    CHECK_STR(row_value(f, "acct"), "138****6688"); CHECK_STR(row_value(f, "phone"), "连着"); CHECK_STR(row_sub(f, "phone"), "iPhone 15 Pro · 加密配对"); CHECK_STR(row_value(f, "device"), "PSN-4E1A-07C2");
    CHECK_STR(row_value(f, "ancs"), "没连上"); ev_n(f, PN_EV_ANCS_STATE, PN_ANCS_READY); CHECK_STR(row_value(f, "ancs"), "允许");
    ev_n(f, PN_EV_ANCS_STATE, PN_ANCS_DENIED); CHECK_STR(row_value(f, "ancs"), "没开"); CHECK_INT(row(f, "ancs")->tone, PN_TONE_WARN); CHECK_STR(row_sub(f, "ancs"), "在蓝牙设置里打开共享系统通知"); rows_fit(f);
    CHECK_HAS(row_sub(f, "unbind"), "在手机 App 里解"); CHECK_INT(row_arg(f, "unbind"), 0); CHECK_INT(row_arg(f, "reset"), -PN_IN_RESET_ASK);
    f->sv.platform = PNE_PLATFORM_ANDROID; bus(f, PN_BUS_SESSION, 1); CHECK(row(f, "ancs") == NULL);               /* 安卓没有这回事 */
    link(f, false); CHECK_STR(row_value(f, "phone"), "没连上"); CHECK(row(f, "ancs") == NULL);
    f->sv.bound = false; bus(f, PN_BUS_BOUND, 0); CHECK_STR(row_value(f, "acct"), "没绑定"); CHECK_STR(row_value(f, "phone"), "没配对"); CHECK_STR(row_sub(f, "phone"), ""); CHECK(row(f, "unbind") == NULL); CHECK(row(f, "reset") != NULL);
    CHECK_HAS(fake_m(f)->list.sub, "还没绑定"); rows_fit(f);
    fake_free(f);
}

PN_TEST(about_page_and_hidden_door)
{
    fake_t *f = up(); radio_boot(f, "0.1.7", true); batt(f, 64, false);
    fake_in(f, PN_IN_GO, PN_PG_ABOUT, 0, NULL);
    CHECK_STR(row_value(f, "version"), "0.1.0"); CHECK_INT(row_arg(f, "version"), -PN_IN_VERSION_TAP); CHECK_STR(row_value(f, "fw_c6"), "0.1.7"); CHECK_STR(row_value(f, "model"), "PN1 · sim"); CHECK_STR(row_value(f, "batt"), "64%"); CHECK_STR(row_sub(f, "batt"), "在用电池");
    CHECK_STR(row_value(f, "time"), "周四 11月26日"); CHECK_HAS(row_sub(f, "privacy"), "录音只在背夹和你的手机里"); rows_fit(f);
    CHECK(fake_m(f)->list.n < 12); CHECK(row(f, "dnd") == NULL);                                                  /* 上一页的行没留下来 */
    for (int i = 0; i < 4; i++) { fake_in(f, PN_IN_VERSION_TAP, 0, 0, NULL); fake_run(f, 300); }
    fake_run(f, 2000); fake_in(f, PN_IN_VERSION_TAP, 0, 0, NULL); CHECK_INT(pn_page(f->c), PN_PG_ABOUT);           /* 隔太久，重新数 */
    for (int i = 0; i < 4; i++) { CHECK_INT(pn_page(f->c), PN_PG_ABOUT); fake_run(f, 300); fake_in(f, PN_IN_VERSION_TAP, 0, 0, NULL); }
    CHECK_INT(pn_page(f->c), PN_PG_DIAG);
    f->epoch_ok = false; fake_in(f, PN_IN_BACK, 0, 0, NULL); CHECK_STR(row_value(f, "time"), "还没对时"); rows_fit(f);
    fake_free(f);
}

/* ==================== 恢复出厂、清空 ==================== */

PN_TEST(reset_asks_first)
{
    fake_t *f = up();
    f->sv.fs.unsynced = 3;
    fake_in(f, PN_IN_RESET_ASK, 0, 0, NULL);
    CHECK(f->sv.confirm_on); CHECK(f->sv.confirm.hold); CHECK_STR(f->sv.confirm.hold_text, "按住右键 5 秒恢复出厂"); CHECK_HAS(f->sv.confirm_body, "还有 3 场录音没传到手机"); CHECK_HAS(f->sv.confirm_body, "先在手机 App 里解绑");
    fake_answer(f, false); CHECK_INT(f->sv.n_wipe, 0);
    f->sv.fs.unsynced = 0; fake_in(f, PN_IN_RESET_ASK, 0, 0, NULL); CHECK(strstr(f->sv.confirm_body, "没传到手机") == NULL);
    fake_answer(f, true); CHECK_INT(f->sv.n_wipe, 1);
    f->sv.ota_on = true; fake_in(f, PN_IN_RESET_ASK, 0, 0, NULL); CHECK(!f->sv.confirm_on); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);       /* 升级写到一半 */
    fake_free(f);
}

PN_TEST(wipe_forgets_everything)
{
    fake_t *f = up();
    RPC_OK(f, "settings_set", "{\"set\":{\"bri\":12,\"dnd\":true,\"night\":true},\"call\":{\"sms\":[\"我是张三\"],\"relay_no\":\"13800138000\"}}");
    fake_run(f, 2000); fake_in(f, PN_IN_SET_VALUE, PN_SET_VOL, 5, NULL);                                          /* 留一份没写完、没推完的 */
    fake_push_clear(f); ear_clear(f);
    wipe(f); pn_store_wipe(f->c); fake_settle(f);
    CHECK_INT(SET(f)->bri, 80); CHECK(!SET(f)->dnd); CHECK_INT(SET(f)->vol, 60); CHECK_INT(SET(f)->rev, 1); CHECK_INT(CALL(f)->n_sms, 0); CHECK_STR(CALL(f)->sms[0], ""); CHECK_STR(CALL(f)->relay_no, "");
    CHECK_INT(heard(f, PN_BUS_SETTINGS), 1); CHECK_INT(heard_n(f, PN_BUS_QUIET), 0);                              /* 亮度、勿扰跟着回去 */
    fake_in(f, PN_IN_SET_TOGGLE, PN_SET_DND, 0, NULL); RPC_ERR(f, "settings_set", "{\"set\":{\"bri\":1}}", "busy"); CHECK(!SET(f)->dnd);   /* 正在清，改不了 */
    fake_run(f, 20000); CHECK(!fake_fs_has(f, PN_VOL_DATA, "st/set.json")); CHECK_INT(fake_push_n(f, "settings_chg"), 0);
    f->sv.wiping = false; RPC_OK(f, "settings_set", "{\"set\":{\"rev\":1,\"vol\":33}}"); CHECK_INT(SET(f)->vol, 33);      /* 上一个人在背夹上改过什么，不能压住新手机 */
    fake_free(f);
}

PN_TEST(hundred_times)
{
    fake_t *f = up();
    for (int i = 0; i < 100; i++) {
        fake_in(f, PN_IN_SET_TOGGLE, PN_SET_DND, 0, NULL); fake_in(f, PN_IN_SET_TOGGLE, PN_SET_NIGHT, 0, NULL);
        if (i % 10 == 0) { fake_run(f, 900); fake_push_clear(f); link(f, i % 20 == 0); }
    }
    CHECK(!SET(f)->dnd); CHECK(!SET(f)->night); CHECK_INT(SET(f)->rev, 201); CHECK(!pn_quiet(f->c));
    link(f, true); fake_run(f, 10000);
    CHECK_INT(pn_next_due(f->c), INT64_MAX);                                                                     /* 一个定时器都没剩 */
    CHECK(pn_store_idle(f->c)); fake_reboot(f); CHECK_INT(SET(f)->rev, 201);
    fake_free(f);
}

PN_MAIN()
