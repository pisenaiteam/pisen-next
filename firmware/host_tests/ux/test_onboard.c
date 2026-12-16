/* test_onboard.c —— 首次引导五步：走法、存盘、断电、清空。 */
#include "ux_t.h"

/* 假助理：满 500 ms 出「在听」，松开后由测试决定什么时候收掉 */
static bool ai_shows; static int n_ai;
void pn_ai_key(pn_core_t *c, pn_gesture_t g, uint32_t ms) { n_ai++; if (g == PN_G_AI_ARM && ai_shows) { pn_wake(c, "ai"); pn_ov_open(c, PN_OV_AI); } }

static const pn_core_cfg_t CFG = { .fw_p4 = "0.1.0", .fw_c6 = "", .fw_res = "0.1.0", .hw = "sim", .model = "PN1", .allow_local_issuer = true, .fake_mac = { 0x10, 0xbd, 0x4e, 0x1a, 0x07, 0xc2 } };
static const pn_onboard_vm_t *vm(fake_t *f) { return &fake_m(f)->onboard; }
static const pn_nav_vm_t *nav(fake_t *f) { return &fake_m(f)->nav; }
static void in(fake_t *f, pn_intent_type_t t, int32_t a) { fake_in(f, t, a, 0, NULL); }
static fake_t *fresh(void) { fake_t *f = fake_new(&CFG); f->sv.bound = false; f->sv.linked = false; fake_boot(f, PN_BOOT_POWER_ON); ready(f); n_ai = 0; ai_shows = true; return f; }
static void bound(fake_t *f) { f->sv.bound = f->sv.linked = true; bus(f, PN_BUS_BOUND, 0); }
/* 小文件第一行是版本和校验，第二行起才是内容（base/pn_store.c） */
static const char *saved(fake_t *f)
{
    static char s[128]; size_t n = 0; const uint8_t *d = fake_fs_get(f, PN_VOL_DATA, "st/ux.json", &n);
    PN_FMT(s, "%.*s", (int)n, d ? (const char *)d : "");
    char *nl = strchr(s, '\n');
    return nl ? nl + 1 : s;
}
static void put(fake_t *f, const char *json)
{
    char s[128]; size_t n = strlen(json);
    PN_FMT(s, "PN1 1 %08x %u\n%s", (unsigned)pn_crc32(0, json, n), (unsigned)n, json);
    fake_fs_put(f, PN_VOL_DATA, "st/ux.json", s, strlen(s));
}
static void say(fake_t *f, int64_t ms) { fake_press(f, PN_KEY_AI, ms); }
/* 走到第 step 步 */
static fake_t *at(int step)
{
    fake_t *f = fresh();
    if (step >= OB_PAIR) fake_press(f, PN_KEY_LEFT, 100);
    if (step >= OB_AI) { bound(f); pn_pair_done(f->c); fake_settle(f); }
    if (step >= OB_LEFT) in(f, PN_IN_SECONDARY, 0);
    if (step >= OB_READY) in(f, PN_IN_SECONDARY, 0);
    fake_run(f, 1000); hap_clear(f);
    return f;
}

PN_TEST(whole_way)
{
    fake_t *f = fresh();
    CHECK(pn_onboarding(f->c)); CHECK_INT(nav(f)->page, PN_PG_ONBOARD); CHECK(!pn_can_popup(f->c));
    CHECK_INT(vm(f)->step, 0); CHECK_STR(vm(f)->title, "你好，我是 PISEN 助理"); CHECK_HAS(vm(f)->body, "手机"); CHECK_STR(vm(f)->btn, "开始绑定"); CHECK(!vm(f)->can_skip); CHECK(!vm(f)->learned);
    in(f, PN_IN_PRIMARY, 0);
    CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK_INT(nav(f)->trans, PN_TR_PUSH); CHECK_INT(pn_nav_step(f->c), OB_PAIR);
    bound(f); CHECK_INT(pn_page(f->c), PN_PG_PAIR);
    pn_pair_done(f->c); fake_settle(f);
    CHECK_INT(pn_page(f->c), PN_PG_ONBOARD); CHECK_INT(vm(f)->step, 2);
    CHECK_STR(vm(f)->title, "AI 键"); CHECK_STR(vm(f)->body, "按住 = 叫 AI，边按边说\n松开就发出去"); CHECK_STR(vm(f)->tip, "现在按住 AI 键，说一句话试试"); CHECK_STR(vm(f)->btn, ""); CHECK(vm(f)->can_skip);

    fake_key(f, PN_KEY_AI, true); fake_run(f, 1500);
    CHECK_INT(pn_ov(f->c), PN_OV_AI);
    fake_key(f, PN_KEY_AI, false); CHECK_INT(n_ai, 3);
    fake_run(f, 10000);
    CHECK(!vm(f)->learned); CHECK_INT(vm(f)->step, 2);  /* 结果还开着，先让他看完 */
    hap_clear(f);
    pn_ov_close(f->c); fake_settle(f);
    CHECK(vm(f)->learned); CHECK(!vm(f)->can_skip); CHECK_STR(vm(f)->tip, "学会了"); CHECK_STR(vm(f)->btn, "下一步"); CHECK_INT(f->hap[PN_HAP_DONE], 1);
    fake_run(f, 2100); CHECK_INT(vm(f)->step, 2);
    fake_run(f, 200); CHECK_INT(vm(f)->step, 3); CHECK(!vm(f)->learned);

    CHECK_STR(vm(f)->title, "左键 ✓"); CHECK_STR(vm(f)->body, "单按 = 确认（卡片上的白色按钮）\n按住到圆环转满 = 录音"); CHECK_HAS(vm(f)->tip, "只演示，不真开录");
    hap_clear(f);
    fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(f->hap[PN_HAP_EDGE], 1); CHECK_INT(vm(f)->step, 3);         /* 还没学会，短按走不掉 */
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 600);
    CHECK_INT(fake_m(f)->hold.kind, PN_HOLD_REC); CHECK_STR(fake_m(f)->hold.text, "继续按住 · 演示录音");
    fake_run(f, 600); CHECK_STR(fake_m(f)->hold.text, "松开 · 演示录音");
    fake_key(f, PN_KEY_LEFT, false);
    CHECK(vm(f)->learned); CHECK_INT(f->sv.n_rec_start, 0); CHECK_INT(f->hap[PN_HAP_DONE], 1);
    fake_press(f, PN_KEY_LEFT, 100);                    /* 学会以后按左键，不用等 */
    CHECK_INT(vm(f)->step, 4);
    CHECK_STR(vm(f)->title, "准备好了"); CHECK_HAS(vm(f)->body, "左键 ✓ 就办"); CHECK_STR(vm(f)->btn, "进入主页"); CHECK(!vm(f)->can_skip);
    fake_run(f, 5000); CHECK_INT(vm(f)->step, 4);
    fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK(!pn_onboarding(f->c)); CHECK_INT(pn_sheet(f->c), PN_SHEET_MIN); CHECK(pn_can_popup(f->c));
    fake_run(f, 400); CHECK_INT(pn_sheet(f->c), PN_SHEET_MID);
    fake_run(f, 1000); CHECK_STR(saved(f), "{\"done\":true,\"step\":4}");
    fake_free(f);
}

/* 说得太短、叫了助理却没有弹层、点跳过 */
PN_TEST(ai_step_variants)
{
    fake_t *f = at(OB_AI);
    say(f, 300); fake_run(f, 10000); CHECK(!vm(f)->learned);
    ai_shows = false; say(f, 1000); fake_run(f, 10000); CHECK(!vm(f)->learned);        /* 不到 1.2 秒，助理也说太短了 */
    say(f, 1200); fake_run(f, 3900); CHECK(!vm(f)->learned);                           /* 正好 1.2 秒，助理就肯听了 */
    fake_run(f, 200); CHECK(vm(f)->learned);                                           /* 弹层一直没来，也不把人卡住 */
    fake_run(f, 2300); CHECK_INT(vm(f)->step, 3);
    fake_free(f);

    f = at(OB_AI);
    say(f, 1500); CHECK_INT(pn_ov(f->c), PN_OV_AI);
    fake_press(f, PN_KEY_RIGHT, 100);                   /* 右键收掉结果 = 看完了 */
    CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK(vm(f)->learned);
    in(f, PN_IN_PRIMARY, 0); CHECK_INT(vm(f)->step, 3);
    fake_run(f, 5000); CHECK_INT(vm(f)->step, 3);       /* 手动走了，自动的那一下不能再来 */
    fake_free(f);

    f = at(OB_AI);
    in(f, PN_IN_SECONDARY, 0); CHECK_INT(vm(f)->step, 3);
    in(f, PN_IN_SECONDARY, 0); CHECK_INT(vm(f)->step, 4);
    in(f, PN_IN_SECONDARY, 0); CHECK_INT(vm(f)->step, 4);                              /* 最后一步没有跳过 */
    fake_free(f);
}

/* 学会以后那两秒里再说一句、再按一次：照原来的时间走，不从头数 */
PN_TEST(learned_only_once)
{
    fake_t *f = at(OB_AI);
    say(f, 1500); pn_ov_close(f->c); fake_settle(f); CHECK(vm(f)->learned);
    hap_clear(f);
    fake_run(f, 300); say(f, 1500); pn_ov_close(f->c); fake_settle(f);
    CHECK_INT(f->hap[PN_HAP_DONE], 0);
    fake_run(f, 400); CHECK_INT(vm(f)->step, 3);
    fake_press(f, PN_KEY_LEFT, 1100); CHECK(vm(f)->learned);
    fake_run(f, 1000); fake_press(f, PN_KEY_LEFT, 1100); CHECK_INT(f->hap[PN_HAP_DONE], 1); CHECK_INT(vm(f)->step, 3);
    fake_run(f, 200); CHECK_INT(vm(f)->step, 4);
    fake_free(f);
}

/* 打上勾的那两秒里又开了弹层：不能翻页把它冲掉，收了以后再走 */
PN_TEST(waits_for_the_overlay)
{
    for (int i = 0; i < 2; i++) {
        fake_t *f = at(OB_AI);
        say(f, 1500); pn_ov_close(f->c); fake_settle(f); CHECK(vm(f)->learned);
        if (i) pn_confirm(f->c, &(pn_confirm_t){ .title = "关机？" }); else fake_key(f, PN_KEY_AI, true);
        fake_run(f, 9000);
        CHECK_INT(pn_ov(f->c), i ? PN_OV_CONFIRM : PN_OV_AI); CHECK_INT(vm(f)->step, OB_AI);
        if (i) fake_press(f, PN_KEY_RIGHT, 100); else { fake_key(f, PN_KEY_AI, false); pn_ov_close(f->c); fake_settle(f); }
        CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(f->hap[PN_HAP_DONE], 1);
        fake_run(f, 2200); CHECK_INT(vm(f)->step, OB_LEFT); CHECK(!vm(f)->learned);
        fake_free(f);
    }
}

/* 打上勾就关机：不再往下走，下次开机还是这一步 */
PN_TEST(stops_at_power_off)
{
    fake_t *f = at(OB_AI);
    say(f, 1500); pn_ov_close(f->c); fake_settle(f); CHECK(vm(f)->learned);
    bus(f, PN_BUS_POWER_OFF, 0); fake_run(f, 5000);
    CHECK_INT(vm(f)->step, OB_AI); CHECK_STR(saved(f), "{\"done\":false,\"step\":2}");
    fake_free(f);
}

/* 刚进主页那一下会自己展开；用户已经动了就不跟他抢 */
PN_TEST(opens_home_gently)
{
    for (int i = 0; i < 3; i++) {
        fake_t *f = at(OB_READY);
        fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(pn_sheet(f->c), PN_SHEET_MIN);
        if (i == 1) in(f, PN_IN_SHEET, PN_SHEET_MAX);
        if (i == 2) in(f, PN_IN_GO, PN_PG_SETTINGS);
        fake_run(f, 400);
        CHECK_INT(pn_sheet(f->c), i == 0 ? PN_SHEET_MID : i == 1 ? PN_SHEET_MAX : PN_SHEET_MIN);
        fake_free(f);
    }
}

PN_TEST(back_a_step)
{
    fake_t *f = fresh();
    fake_press(f, PN_KEY_RIGHT, 100); CHECK_INT(vm(f)->step, 0); CHECK_INT(f->hap[PN_HAP_EDGE], 1);
    in(f, PN_IN_SECONDARY, 0); CHECK_INT(pn_page(f->c), PN_PG_ONBOARD); CHECK_INT(vm(f)->step, 0);
    hap_clear(f);
    fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK_INT(f->hap[PN_HAP_TICK], 1); CHECK_INT(hap_n(f), 1);
    fake_press(f, PN_KEY_RIGHT, 100); CHECK_INT(pn_page(f->c), PN_PG_ONBOARD); CHECK_INT(vm(f)->step, 0);
    fake_free(f);
    f = at(OB_READY); hap_clear(f);
    in(f, PN_IN_BACK, 0); CHECK_INT(vm(f)->step, 3); CHECK_INT(nav(f)->trans, PN_TR_POP); CHECK_INT(f->hap[PN_HAP_TICK], 1); CHECK_INT(hap_n(f), 1);
    in(f, PN_IN_BACK, 0); CHECK_INT(vm(f)->step, 2);
    hap_clear(f); in(f, PN_IN_BACK, 0); CHECK_INT(vm(f)->step, 2); CHECK_INT(f->hap[PN_HAP_EDGE], 1);              /* 已经绑好了，不退回配对 */
    go(f, PN_PG_PAIR, NULL); pn_back(f->c); fake_settle(f); CHECK_INT(pn_page(f->c), PN_PG_ONBOARD); CHECK_INT(vm(f)->step, 2);     /* 换手机配对到一半退出来：接着原来那一步 */
    fake_free(f);
}

PN_TEST(stuck_inside)
{
    for (int step = 0; step < OB_STEPS; step++) {
        fake_t *f = at(step);
        pn_page_t p = pn_page(f->c);
        in(f, PN_IN_HOME, 0); in(f, PN_IN_GO, PN_PG_SETTINGS); in(f, PN_IN_TAB, 1); in(f, PN_IN_CC, 1);
        pn_home(f->c, PN_SHEET_MID); fake_settle(f);
        CHECK_INT(pn_page(f->c), p); CHECK_INT(pn_nav_step(f->c), step); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK(!pn_can_popup(f->c));
        if (step != OB_LEFT) {
            fake_press(f, PN_KEY_LEFT, 1500);
            CHECK_INT(f->sv.n_rec_start, 0); CHECK_INT(pn_nav_step(f->c), step); CHECK_INT(hap_n(f), 0);           /* 引导中不录音、不画圆环 */
        }
        n_ai = 0; fake_press(f, PN_KEY_AI, 800);
        CHECK_INT(n_ai, step == OB_AI ? 3 : 0);                                                                     /* 只有第 3 步教 AI 键 */
        pn_ov_close(f->c); dark(f);
        CHECK(!pn_scr_lit(f->c));
        fake_press(f, PN_KEY_LEFT, 1500); CHECK(pn_scr_lit(f->c)); CHECK_INT(pn_page(f->c), p); CHECK(!vm(f)->learned);      /* 熄着按：只是点亮，还在原来那一步 */
        fake_free(f);
    }
}

PN_TEST(phone_comes_first)
{
    fake_t *f = fresh();
    go(f, PN_PG_PAIR, NULL);                            /* 还没按「开始绑定」，手机已经找过来了 */
    CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK_INT(pn_nav_step(f->c), OB_PAIR);
    bound(f); pn_pair_done(f->c); fake_settle(f);
    CHECK_INT(pn_page(f->c), PN_PG_ONBOARD); CHECK_INT(vm(f)->step, 2);
    fake_free(f);
}

/* 每一步断一次电，两种断法，再上电都接得上 */
PN_TEST(power_cut_each_step)
{
    for (int step = 0; step < OB_STEPS; step++) for (int how = 0; how < 2; how++) {
        fake_t *f = at(step);
        fake_run(f, 2000);
        fake_power_cut(f, how ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); ready(f);
        CHECK(pn_onboarding(f->c)); CHECK_INT(pn_nav_step(f->c), step);
        CHECK_INT(pn_page(f->c), step == OB_PAIR ? PN_PG_PAIR : PN_PG_ONBOARD);
        if (step == OB_READY) {
            fake_press(f, PN_KEY_LEFT, 100); fake_run(f, 2000);
            fake_power_cut(f, how ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); ready(f);
            CHECK(!pn_onboarding(f->c)); CHECK_INT(pn_page(f->c), PN_PG_HOME);
        }
        fake_free(f);
    }
}

/* 绑好了还没点「下一步」就断电：接着教按键，不再问配对 */
PN_TEST(cut_after_bound)
{
    fake_t *f = at(OB_PAIR);
    bound(f); fake_run(f, 2000);
    fake_power_cut(f, FAKE_CUT_SYNCED); ready(f);
    CHECK_INT(pn_page(f->c), PN_PG_ONBOARD); CHECK_INT(vm(f)->step, 2);
    fake_free(f);
    f = at(OB_LEFT);                                    /* 反过来：教到一半，绑定没了 */
    fake_run(f, 2000); f->sv.bound = false;
    fake_reboot(f); ready(f);
    CHECK_INT(pn_page(f->c), PN_PG_ONBOARD); CHECK_INT(vm(f)->step, 0);
    fake_free(f);
}

PN_TEST(files_we_might_find)
{
    static const struct { const char *json; bool bound; int step; } T[] = {
        { NULL, false, 0 }, { NULL, true, -1 },                     /* 没有文件：没绑是新机，绑着是老用户 */
        { "{\"done\":tr", true, -1 }, { "{\"done\":tr", false, 0 }, /* 坏了也一样 */
        { "[]", true, 2 }, { "{}", false, 0 },
        { "{\"done\":false,\"step\":99}", true, 4 }, { "{\"done\":false,\"step\":-3}", true, 2 }, { "{\"done\":false,\"step\":1e300}", false, 0 },
        { "{\"done\":false,\"step\":\"x\"}", true, 2 }, { "{\"done\":true}", false, -1 }, { "{\"done\":false,\"step\":1}", false, 1 },
    };
    for (int i = 0; i < (int)PN_ARRAY_LEN(T); i++) {
        fake_t *f = fake_new(&CFG);
        f->sv.bound = T[i].bound;
        if (T[i].json) put(f, T[i].json);
        fake_boot(f, PN_BOOT_POWER_ON); ready(f);
        CHECK_INT(pn_nav_step(f->c), T[i].step);
        CHECK_INT(pn_page(f->c), T[i].step == OB_PAIR ? PN_PG_PAIR : T[i].step >= 0 ? PN_PG_ONBOARD : T[i].bound ? PN_PG_HOME : PN_PG_PAIR);
        fake_free(f);
    }
    for (int b = 0; b < 2; b++) {                                   /* 校验对不上的整个不要 */
        fake_t *f = fake_new(&CFG);
        f->sv.bound = b;
        fake_fs_put(f, PN_VOL_DATA, "st/ux.json", "PN1 1 00000000 23\n{\"done\":false,\"step\":3}", 41);
        fake_boot(f, PN_BOOT_POWER_ON); ready(f);
        CHECK_INT(pn_nav_step(f->c), b ? -1 : 0);
        fake_free(f);
    }
}

/* 存盘的线程忙着、卡住：进度晚一点写，不能丢 */
PN_TEST(store_is_slow)
{
    fake_t *f = at(OB_AI);
    f->lane[PN_LANE_DATA].again = 2;
    in(f, PN_IN_SECONDARY, 0);
    fake_run(f, 30000);
    CHECK_STR(saved(f), "{\"done\":false,\"step\":3}");
    f->lane[PN_LANE_DATA].hold = true;
    in(f, PN_IN_TOUCH, 0); in(f, PN_IN_SECONDARY, 0); CHECK_INT(pn_nav_step(f->c), 4);
    fake_run(f, 2000); in(f, PN_IN_PRIMARY, 0); CHECK(!pn_onboarding(f->c));
    fake_run(f, 2000);
    CHECK_STR(saved(f), "{\"done\":false,\"step\":3}");  /* 卡着，还没写进去 */
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 10000);
    CHECK_STR(saved(f), "{\"done\":true,\"step\":4}");
    fake_free(f);
}

PN_TEST(wipe_in_the_middle)
{
    fake_t *f = at(OB_LEFT);
    fake_press(f, PN_KEY_LEFT, 1500); CHECK(vm(f)->learned);
    f->sv.wiping = true; bus(f, PN_BUS_WIPE, 0);
    CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK_INT(pn_nav_step(f->c), OB_PAIR);
    fake_fs_rm_all(f, PN_VOL_DATA);                     /* 清空会删掉全部小文件 */
    fake_run(f, 5000);
    CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK(!fake_fs_has(f, PN_VOL_DATA, "st/ux.json"));        /* 自动下一步、存盘都不许再来 */
    f->sv.wiping = f->sv.bound = false;
    fake_press(f, PN_KEY_RIGHT, 100); CHECK_INT(vm(f)->step, 0); CHECK(!vm(f)->learned); CHECK_STR(vm(f)->btn, "开始绑定");      /* 上一个人学会的不算数 */
    fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(pn_page(f->c), PN_PG_PAIR);
    bound(f); pn_pair_done(f->c); fake_settle(f); CHECK_INT(vm(f)->step, 2);
    fake_free(f);
}

/* 用了很久以后恢复出厂：这次直接配对，不重教；重新绑好以后把「教过了」补存上 */
PN_TEST(wipe_after_done)
{
    fake_t *f = at(OB_READY);
    fake_press(f, PN_KEY_LEFT, 100); fake_run(f, 2000);
    f->sv.wiping = true; bus(f, PN_BUS_WIPE, 0); fake_fs_rm_all(f, PN_VOL_DATA); fake_run(f, 2000);
    f->sv.wiping = f->sv.bound = false;
    CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK(!pn_onboarding(f->c)); CHECK(!fake_fs_has(f, PN_VOL_DATA, "st/ux.json"));
    bound(f); fake_run(f, 2000);
    CHECK_STR(saved(f), "{\"done\":true,\"step\":1}");
    pn_pair_done(f->c); fake_settle(f); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(pn_sheet(f->c), PN_SHEET_MID);
    fake_power_cut(f, FAKE_CUT_SYNCED); ready(f);
    CHECK(!pn_onboarding(f->c)); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    fake_free(f);
}

PN_TEST(demo_mode_skips)
{
    fake_t *f = fake_new(NULL);                         /* cfg.skip_onboard */
    fake_boot(f, PN_BOOT_POWER_ON); ready(f);
    CHECK(!pn_onboarding(f->c)); CHECK_INT(pn_nav_step(f->c), -1); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    fake_free(f);
}

PN_MAIN()
