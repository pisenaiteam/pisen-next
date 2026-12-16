/* test_screen.c —— 亮、暗、常显、灭；亮度；状态栏；常显页；控制中心。 */
#include "ux_t.h"

static pn_screen_t heard[256]; static int n_heard, n_scan;
static void hear(pn_core_t *c, void *st, const pn_bus_t *b) { if (b->id == PN_BUS_SCREEN && n_heard < 256) heard[n_heard++] = (pn_screen_t)b->n; }
static bool net_in(pn_core_t *c, void *st, const pn_intent_t *in) { n_scan += in->type == PN_IN_WIFI_SCAN; return in->type == PN_IN_WIFI_SCAN; }
const pn_module_t pn_mod_trace = { .name = "ear", .on_bus = hear };
const pn_module_t pn_mod_net = { .name = "net(假)", .on_intent = net_in };

static const pn_sys_vm_t *sys(fake_t *f) { return &fake_m(f)->sys; }
static const pn_aod_vm_t *aod(fake_t *f) { return &fake_m(f)->aod; }
static const pn_cc_vm_t *cc(fake_t *f) { return &fake_m(f)->cc; }
static const pn_nav_vm_t *nav(fake_t *f) { return &fake_m(f)->nav; }
static void in(fake_t *f, pn_intent_type_t t, int32_t a) { fake_in(f, t, a, 0, NULL); }
static void touch(fake_t *f) { in(f, PN_IN_TOUCH, 0); }
static void wake(fake_t *f) { pn_wake(f->c, "t"); fake_settle(f); }
static void set(fake_t *f) { bus(f, PN_BUS_SETTINGS, 0); }
static fake_t *start(void) { fake_t *f = up(); touch(f); hap_clear(f); n_heard = n_scan = 0; return f; }
/* 现在的样子：核心说的、屏真正收到的、状态栏里写的，三处要一样 */
static void at(fake_t *f, pn_screen_t m, int pct)
{
    CHECK_INT(pn_screen(f->c), m); CHECK_INT(f->screen, m); CHECK_INT(f->bri, pct); CHECK_INT(sys(f)->screen, m);
}

/* ==================== 什么时候熄 ==================== */

PN_TEST(goes_dark_by_itself)
{
    fake_t *f = start();
    at(f, PN_SCR_ON, 70);
    fake_run(f, 14999); at(f, PN_SCR_ON, 70);
    fake_run(f, 1); at(f, PN_SCR_AOD, 8);               /* 主页 15 秒 */
    CHECK_INT(nav(f)->page, PN_PG_AOD); CHECK_INT(n_heard, 1); CHECK_INT(heard[0], PN_SCR_AOD);
    touch(f); at(f, PN_SCR_ON, 70); CHECK_INT(nav(f)->page, PN_PG_HOME); CHECK_INT(n_heard, 2); CHECK_INT(heard[1], PN_SCR_ON);
    fake_run(f, 10000); go(f, PN_PG_SETTINGS, NULL);    /* 换了一页，从头数 */
    fake_run(f, 29999); at(f, PN_SCR_ON, 70);
    fake_run(f, 1); at(f, PN_SCR_AOD, 8);               /* 别的页 30 秒 */
    f->sv.set.aod = false; touch(f); hap_clear(f);
    ov(f, PN_OV_CARD);
    fake_run(f, 29999); at(f, PN_SCR_ON, 70); CHECK_INT(pn_ov(f->c), PN_OV_CARD);
    fake_run(f, 1); at(f, PN_SCR_OFF, 0);               /* 弹层在读，按别的页算；不要常显就全黑 */
    CHECK_INT(nav(f)->page, PN_PG_HOME); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    fake_free(f);
}

PN_TEST(any_move_starts_over)
{
    fake_t *f = start();
    fake_run(f, 14000); touch(f); fake_run(f, 14000); CHECK(pn_scr_lit(f->c));
    fake_press(f, PN_KEY_RIGHT, 100); fake_run(f, 14999); CHECK(pn_scr_lit(f->c)); fake_run(f, 1); CHECK(!pn_scr_lit(f->c));
    touch(f);
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 40000); CHECK(pn_scr_lit(f->c));       /* 手指还按着，不熄 */
    fake_key(f, PN_KEY_LEFT, false);
    fake_run(f, 14999); CHECK(pn_scr_lit(f->c)); fake_run(f, 1); CHECK(!pn_scr_lit(f->c));
    fake_free(f);
}

PN_TEST(auto_off_switch)
{
    fake_t *f = start();
    f->sv.set.auto_off = false; set(f);
    fake_run(f, 3600000); CHECK(pn_scr_lit(f->c));      /* 用户自己点亮的，就一直亮着 */
    dark(f); wake(f);
    fake_run(f, 14999); CHECK(pn_scr_lit(f->c));
    fake_run(f, 1); CHECK(!pn_scr_lit(f->c));           /* 自己亮起来的照样熄，不然一张卡能亮一夜 */
    wake(f); fake_run(f, 5000); touch(f);
    fake_run(f, 3600000); CHECK(pn_scr_lit(f->c));      /* 他动了一下，就是他在看了 */
    dark(f); wake(f); fake_run(f, 15000); CHECK(!pn_scr_lit(f->c));
    touch(f); fake_run(f, 3600000); CHECK(pn_scr_lit(f->c));            /* 上一回是它自己亮的，这一回是他点亮的 */
    f->sv.set.auto_off = true; set(f);
    fake_run(f, 100); CHECK(!pn_scr_lit(f->c));         /* 手机上改了也马上算数：早就过了时限 */
    fake_free(f);
}

PN_TEST(business_light_uses_home_time)
{
    fake_t *f = start();
    go(f, PN_PG_SETTINGS, NULL); dark(f);
    wake(f); CHECK_INT(pn_page(f->c), PN_PG_SETTINGS);
    fake_run(f, 10000); wake(f);                        /* 再叫一次从头数 */
    fake_run(f, 14999); CHECK(pn_scr_lit(f->c)); fake_run(f, 1); CHECK(!pn_scr_lit(f->c));
    fake_free(f);
}

PN_TEST(silly_times)
{
    fake_t *f = start();
    f->sv.set.off_home_s = 0; f->sv.set.off_page_s = 65535; set(f); touch(f);
    fake_run(f, 4999); CHECK(pn_scr_lit(f->c)); fake_run(f, 1); CHECK(!pn_scr_lit(f->c));
    touch(f); go(f, PN_PG_SETTINGS, NULL);
    fake_run(f, 65534999); CHECK(pn_scr_lit(f->c)); fake_run(f, 1); CHECK(!pn_scr_lit(f->c));
    fake_free(f);
}

PN_TEST(keep_on)
{
    fake_t *f = start();
    pn_keep_on(f->c, "badge", true); pn_keep_on(f->c, "badge", true); pn_keep_on(f->c, "showcard-very-long-name", true);
    fake_run(f, 600000); CHECK(pn_scr_lit(f->c));
    pn_sleep_now(f->c); fake_settle(f); CHECK(pn_scr_lit(f->c));
    pn_keep_on(f->c, "badge", false); pn_keep_on(f->c, "nobody", false);
    fake_run(f, 600000); CHECK(pn_scr_lit(f->c));       /* 还有一个人要 */
    pn_keep_on(f->c, "showcard-very-long-name", false);
    fake_run(f, 14999); CHECK(pn_scr_lit(f->c)); fake_run(f, 1); CHECK(!pn_scr_lit(f->c));      /* 放手以后从头数 */
    pn_keep_on(f->c, "badge", true); fake_settle(f); CHECK(!pn_scr_lit(f->c));                  /* 只管不熄，不管点亮 */
    wake(f); fake_run(f, 600000); CHECK(pn_scr_lit(f->c));
    pn_keep_on(f->c, "badge", false); dark(f); CHECK(!pn_scr_lit(f->c));
    char who[8];
    for (int i = 0; i < 12; i++) { PN_FMT(who, "w%d", i); pn_keep_on(f->c, who, true); }
    CHECK_INT(f->n_err, 0); pn_keep_on(f->c, "w12", true); CHECK_INT(f->n_err, 1); f->n_err = 0;
    for (int i = 12; i >= 0; i--) { PN_FMT(who, "w%d", i); pn_keep_on(f->c, who, false); }
    wake(f); fake_run(f, 15000); CHECK(!pn_scr_lit(f->c));
    fake_free(f);
}

PN_TEST(sleep_now)
{
    fake_t *f = start();
    pn_sleep_now(f->c); fake_settle(f); at(f, PN_SCR_AOD, 8); CHECK_INT(n_heard, 1);
    pn_sleep_now(f->c); fake_settle(f); CHECK_INT(n_heard, 1);
    pn_activity(f->c); fake_settle(f); at(f, PN_SCR_AOD, 8);             /* 熄着的时候「动了一下」不算点亮 */
    wake(f); wake(f); at(f, PN_SCR_ON, 70); CHECK_INT(n_heard, 2);
    fake_free(f);
}

/* ==================== 录音、通话 ==================== */

PN_TEST(rec_page_dims)
{
    fake_t *f = start();
    f->sv.set.aod = false;
    rec(f, true); go(f, PN_PG_REC, NULL); touch(f);
    fake_run(f, 29999); at(f, PN_SCR_ON, 70);
    fake_run(f, 1); at(f, PN_SCR_DIM, 10); CHECK_INT(nav(f)->page, PN_PG_REC);          /* 桌上这块屏降到最暗，不黑 */
    fake_run(f, 3600000); at(f, PN_SCR_DIM, 10);
    hap_clear(f);
    fake_key(f, PN_KEY_LEFT, true); at(f, PN_SCR_ON, 70);                               /* 手指一按就亮回来，不等松手 */
    fake_run(f, 100); fake_key(f, PN_KEY_LEFT, false); CHECK_INT(f->sv.n_marks, 1);     /* 看得见就不算熄屏：这一下照常办事 */
    fake_run(f, 30000); at(f, PN_SCR_DIM, 10);
    touch(f); at(f, PN_SCR_ON, 70); CHECK_INT(pn_page(f->c), PN_PG_REC);
    fake_run(f, 30000); wake(f); at(f, PN_SCR_ON, 70); CHECK_INT(pn_page(f->c), PN_PG_REC);
    fake_run(f, 30000); at(f, PN_SCR_DIM, 10);
    rec(f, false); at(f, PN_SCR_ON, 70);                /* 录完了：亮回来给人看结果 */
    fake_run(f, 30000); at(f, PN_SCR_OFF, 0);           /* 然后照常熄 */
    fake_free(f);
}

PN_TEST(dim_sleeps_on_request)
{
    fake_t *f = start();
    rec(f, true); go(f, PN_PG_REC, NULL); fake_run(f, 30000); at(f, PN_SCR_DIM, 10);
    go(f, PN_PG_SETTINGS, NULL); at(f, PN_SCR_ON, 70);
    fake_run(f, 30000); at(f, PN_SCR_AOD, 8);           /* 不在录音页就照常熄，换成录音的常显 */
    CHECK_INT(aod(f)->style, 1);
    touch(f); pn_back(f->c); go(f, PN_PG_REC, NULL); fake_run(f, 30000); at(f, PN_SCR_DIM, 10);
    pn_sleep_now(f->c); fake_settle(f); at(f, PN_SCR_AOD, 8);
    fake_free(f);
}

/* 红点和计时是给旁人看的告知：关了「熄屏常显」也得亮着，正熄着时开始录、停了录，都要马上换过来 */
PN_TEST(rec_always_shows)
{
    fake_t *f = start();
    f->sv.set.aod = false;
    rec(f, true); dark(f); at(f, PN_SCR_AOD, 8); CHECK_INT(nav(f)->page, PN_PG_AOD);
    set(f); at(f, PN_SCR_AOD, 8);                       /* 录着的时候改设置，关不掉 */
    rec(f, false); at(f, PN_SCR_OFF, 0); CHECK_INT(nav(f)->page, PN_PG_HOME);
    rec(f, true); at(f, PN_SCR_AOD, 8); CHECK_INT(aod(f)->style, 1);
    f->sv.set.aod = true; set(f); rec(f, false); at(f, PN_SCR_AOD, 8); CHECK_INT(aod(f)->style, 0);
    f->sv.set.aod = false; set(f); at(f, PN_SCR_OFF, 0);                                /* 熄着时改「熄屏常显」，马上换 */
    f->sv.set.aod = true; set(f); at(f, PN_SCR_AOD, 8);
    fake_free(f);
}

PN_TEST(clocks_tick_every_second)
{
    fake_t *f = start();
    f->sv.rec_ms = 3722400; rec(f, true);
    CHECK(sys(f)->recording); CHECK_STR(sys(f)->rec_clock, "1:02:02");
    f->sv.rec_ms = 3723100; fake_run(f, 699); CHECK_STR(sys(f)->rec_clock, "1:02:02"); fake_run(f, 1); CHECK_STR(sys(f)->rec_clock, "1:02:03");     /* 跳秒以后 0.1 秒 */
    dark(f); CHECK_STR(aod(f)->big, "1:02:03"); CHECK_STR(aod(f)->sub, "录音中 · 单按左键标记");
    f->sv.rec_ms = 3724100; fake_run(f, 1000); CHECK_STR(aod(f)->big, "1:02:04"); CHECK_STR(sys(f)->rec_clock, "1:02:04");
    f->sv.rec_ms = 0; rec(f, false); CHECK_STR(sys(f)->rec_clock, ""); CHECK(!sys(f)->recording);

    touch(f);
    f->sv.call_on = true; pn_touch_sys(f->c); fake_settle(f); CHECK_STR(sys(f)->call_clock, "00:00");       /* 电话来了，通知还在路上 */
    fake_run(f, 5000);
    call(f, true); CHECK(sys(f)->in_call); CHECK_STR(sys(f)->call_clock, "00:00");
    fake_run(f, 5100); CHECK_STR(sys(f)->call_clock, "00:05");
    bus(f, PN_BUS_CALL, 1);                             /* 中途又说一遍「有通话」，不从头数 */
    fake_run(f, 1000); CHECK_STR(sys(f)->call_clock, "00:06");
    dark(f); CHECK_INT(aod(f)->style, 3); CHECK_STR(aod(f)->sub, "通话中");
    fake_run(f, 60000); CHECK_STR(aod(f)->big, "01:06");
    call(f, false); CHECK_STR(sys(f)->call_clock, ""); CHECK(!sys(f)->in_call); CHECK_INT(aod(f)->style, 0);
    call(f, true); CHECK_STR(sys(f)->call_clock, "00:00");                              /* 下一通从头数 */
    f->sv.set.aod = false; dark(f); fake_run(f, 3000); touch(f); CHECK_STR(sys(f)->call_clock, "00:03");
    fake_run(f, 1100); CHECK_STR(sys(f)->call_clock, "00:04"); fake_run(f, 1000); CHECK_STR(sys(f)->call_clock, "00:05");      /* 全黑时不走秒，亮回来接着走 */
    fake_free(f);
}

/* 录音的时长是按收到的包推算的，忽前忽后几十毫秒：照样一秒跳一下，不漏、不倒着走 */
PN_TEST(clock_takes_jitter)
{
    fake_t *f = start();
    rec(f, true);
    uint32_t r = 7; int last = 0;
    for (uint32_t t = 10; t <= 120000; t += 10) {
        r = r * 1103515245 + 12345;
        uint32_t ms = t - PN_MIN(t, r >> 16 & 63);
        f->sv.rec_ms = PN_MAX(f->sv.rec_ms, ms);
        fake_run(f, 10);
        const char *k = sys(f)->rec_clock;
        int s = atoi(k) * 60 + atoi(k + 3);
        CHECK(s == last || s == last + 1);
        last = s;
    }
    CHECK(last >= 119);
    fake_free(f);
}

/* 录着音他自己接了电话：录音先停着，时长不走。不能绕着同一个数空转，常显上也别再说「录音中」 */
PN_TEST(rec_waits_for_his_call)
{
    fake_t *f = start();
    f->sv.rec_ms = 5099; rec(f, true); call(f, true); bus(f, PN_BUS_CALL_TALK, 1); dark(f);
    CHECK_INT(aod(f)->style, 1); CHECK_STR(aod(f)->big, "00:05"); CHECK_STR(aod(f)->sub, "正在通话，先停着，挂了接着录");
    uint32_t rev = fake_m(f)->rev;
    fake_run(f, 600000);
    CHECK(fake_m(f)->rev - rev <= 620); CHECK_STR(aod(f)->big, "00:05");
    bus(f, PN_BUS_CALL, 1); CHECK_STR(aod(f)->sub, "正在通话，先停着，挂了接着录");                 /* 又说一遍「有通话」，不算换了一通 */
    bus(f, PN_BUS_CALL_TALK, 0); CHECK_STR(aod(f)->sub, "录音中 · 单按左键标记");
    bus(f, PN_BUS_CALL_TALK, 1); call(f, false); CHECK_STR(aod(f)->sub, "录音中 · 单按左键标记");      /* 挂了而「放下」那一句没来 */
    f->sv.rec_ms = 6150; fake_run(f, 1000); CHECK_STR(aod(f)->big, "00:06");
    rec(f, false);
    fake_free(f);
}

/* ==================== 熄着的时候要能睡 ==================== */

PN_TEST(nothing_ticks_in_the_dark)
{
    for (int a = 0; a < 2; a++) {
        fake_t *f = start();
        f->sv.set.aod = a;
        dark(f);
        CHECK(can_sleep(f));
        uint32_t rev = fake_m(f)->rev;
        fake_run(f, 600000);
        CHECK(fake_m(f)->rev - rev <= 11);              /* 十分钟里最多每分钟画一次 */
        CHECK(can_sleep(f));
        rec(f, true); CHECK(!can_sleep(f));             /* 录音、通话时常显要走秒，例外 */
        rec(f, false); CHECK(can_sleep(f));
        fake_free(f);
    }
    fake_t *f = start();
    f->sv.set.aod = false; dark(f);
    call(f, true); CHECK(can_sleep(f));                 /* 全黑的时候电话在走也没人看，不用每秒醒 */
    fake_free(f);
}

/* ==================== 亮度 ==================== */

PN_TEST(brightness)
{
    fake_t *f = start();
    f->sv.set.bri = 100; set(f); at(f, PN_SCR_ON, 100); CHECK_INT(sys(f)->bri, 100);
    f->sv.set.bri = 0; set(f); at(f, PN_SCR_ON, 5);     /* 再低就找不到地方调回来了 */
    CHECK_INT(sys(f)->bri, 0);
    f->sv.set.bri = 50; f->sv.night = true; bus(f, PN_BUS_QUIET, 1); at(f, PN_SCR_ON, 20); CHECK(sys(f)->night); CHECK_INT(sys(f)->bri, 50);
    f->sv.set.bri = 10; set(f); at(f, PN_SCR_ON, 5);
    f->sv.set.bri = 50; f->sv.night = false; bus(f, PN_BUS_QUIET, 0); at(f, PN_SCR_ON, 50);
    rec(f, true);
    f->sv.night = true;                                 /* 录着音进了夜间：本来就安静着，没有通知，靠每分钟看一眼 */
    pn_keep_on(f->c, "t", true); fake_run(f, 61000); at(f, PN_SCR_ON, 20); pn_keep_on(f->c, "t", false);
    f->sv.set.bri = 80; set(f); dark(f); at(f, PN_SCR_AOD, 8);              /* 常显不跟着亮度走 */
    fake_free(f);
}

static int n_call, fails; static const pn_sys_port_t *real; static pn_sys_port_t mine;
static int count_screen(void *ctx, pn_screen_t m, uint8_t pct) { n_call++; if (fails) { fails--; return PN_E_IO; } return real->screen(ctx, m, pct); }
static fake_t *wired(void)
{
    fake_t *f = fake_new(NULL);
    real = f->port.sys; mine = *real; mine.screen = count_screen; f->port.sys = &mine;
    n_call = fails = 0;
    fake_boot(f, PN_BOOT_POWER_ON); fake_run(f, 3000);
    return f;
}

/* 板上还没有屏：照样亮、照样熄、照样算画面，只是不去叫它；屏一来就补上 */
PN_TEST(without_a_screen)
{
    fake_t *f = wired();
    touch(f);
    CHECK_INT(pn_screen(f->c), PN_SCR_ON); CHECK_INT(sys(f)->screen, PN_SCR_ON); CHECK_INT(sys(f)->caps, 0);
    fake_run(f, 15000); CHECK_INT(pn_screen(f->c), PN_SCR_AOD); CHECK_INT(nav(f)->page, PN_PG_AOD); CHECK_STR(aod(f)->big, "14:05");
    touch(f); go(f, PN_PG_SETTINGS, NULL); CHECK_INT(nav(f)->page, PN_PG_SETTINGS);
    CHECK_INT(n_call, 0); CHECK_INT(f->screen, PN_SCR_OFF);
    fake_cap(f, PN_CAP_SCREEN, true); at(f, PN_SCR_ON, 70); CHECK_INT(n_call, 1); CHECK_INT(sys(f)->caps, 1 << PN_CAP_SCREEN);
    touch(f); go(f, PN_PG_ABOUT, NULL); set(f); CHECK_INT(n_call, 1);       /* 没变就不重复叫 */
    fake_cap(f, PN_CAP_SCREEN, false); fake_cap(f, PN_CAP_SCREEN, true); CHECK_INT(n_call, 2); n_call = 1;         /* 屏重新上过电：要叫的一样也得再叫一遍 */
    fake_cap(f, PN_CAP_SCREEN, false); f->screen = PN_SCR_OFF; dark(f); CHECK_INT(n_call, 1);
    fake_cap(f, PN_CAP_SCREEN, true); at(f, PN_SCR_AOD, 8); CHECK_INT(n_call, 2);
    fake_free(f);
}

PN_TEST(screen_refuses)
{
    fake_t *f = wired();
    fake_cap(f, PN_CAP_SCREEN, true); touch(f);
    fails = 1; dark(f);
    CHECK_INT(pn_screen(f->c), PN_SCR_AOD); CHECK_INT(f->screen, PN_SCR_ON); CHECK_INT(f->n_err, 1);
    fake_run(f, 61000); at(f, PN_SCR_AOD, 8);           /* 下一分钟再试一次 */
    f->n_err = 0;
    fake_free(f);
}

/* ==================== 状态栏 ==================== */

PN_TEST(status_bar)
{
    fake_t *f = start();
    f->sv.linked = true; f->sv.n_card = 3; f->sv.set.vol = 35; f->sv.set.reduce = true; f->sv.set.dnd = true; f->sv.net.st = PNE_WIFI_ST_UP;
    set(f);
    const pn_sys_vm_t *v = sys(f);
    CHECK_STR(v->clock, "14:05"); CHECK_STR(v->date, "周四 11月26日"); CHECK_INT(v->batt, 82);
    CHECK(!v->ext_power); CHECK(!v->low_batt); CHECK(v->linked); CHECK(v->bound); CHECK(v->wifi_up); CHECK(v->dnd); CHECK(!v->night); CHECK(v->reduce_motion);
    CHECK(!v->recording); CHECK_STR(v->rec_clock, ""); CHECK(!v->in_call); CHECK_STR(v->call_clock, "");
    CHECK_INT(v->bri, 70); CHECK_INT(v->vol, 35); CHECK_STR(v->chip, ""); CHECK_INT(v->inbox_n, 3); CHECK_INT(v->caps, (1 << PN_CAP_COUNT) - 1);
    f->sv.n_card = 250; bus(f, PN_BUS_CARD, 0); CHECK_INT(v->inbox_n, 99); f->sv.n_card = 0; bus(f, PN_BUS_CARD, 0); CHECK_INT(v->inbox_n, 0);
    f->sv.net.st = PNE_WIFI_ST_CONNECTING; bus(f, PN_BUS_WIFI, PNE_WIFI_ST_CONNECTING); CHECK(!v->wifi_up);
    uint32_t rev = fake_m(f)->rev;
    fake_run(f, 57000); CHECK_STR(v->clock, "14:06"); CHECK(fake_m(f)->rev != rev);
    fake_free(f);
}

PN_TEST(corner_chip)
{
    static const struct { bool bound, linked, ext; int batt; const char *chip; bool low; uint8_t shown; } T[] = {
        { true, true, false, 82, "", false, 82 }, { true, false, false, 82, "未连手机", false, 82 }, { false, false, false, 82, "", false, 82 },
        { true, true, false, 16, "", false, 16 }, { true, true, false, 15, "电量 15%", true, 15 }, { true, false, false, 12, "电量 12%", true, 12 },
        { true, false, true, 12, "未连手机", false, 12 }, { true, true, true, 3, "", false, 3 }, { false, false, false, 0, "电量 0%", true, 0 },
        { true, true, false, -1, "", false, 0 }, { true, true, false, 140, "", false, 100 },
    };
    fake_t *f = start();
    for (int i = 0; i < (int)PN_ARRAY_LEN(T); i++) {
        f->sv.bound = T[i].bound; f->sv.linked = T[i].linked; f->sv.ext_power = T[i].ext; f->sv.batt = T[i].batt;
        bus(f, PN_BUS_BATT, T[i].batt);
        CHECK_STR(sys(f)->chip, T[i].chip); CHECK_INT(sys(f)->low_batt, T[i].low); CHECK_INT(sys(f)->batt, T[i].shown); CHECK_INT(sys(f)->ext_power, T[i].ext);
    }
    fake_free(f);
}

PN_TEST(clock_is_not_trusted)
{
    fake_t *f = start();
    f->epoch_ok = false; bus(f, PN_BUS_TIME_SET, 0);
    CHECK_STR(sys(f)->clock, "--:--"); CHECK_STR(sys(f)->date, "");
    f->sv.n_ev = 1; PN_COPY(f->sv.ev[0].title, "产品评审"); f->sv.ev[0].start = f->epoch + 3600000;
    dark(f); CHECK_STR(aod(f)->big, "--:--"); CHECK_STR(aod(f)->sub, "");   /* 不知道几点，就不说「下一场」 */
    fake_run(f, 120000); CHECK_STR(aod(f)->big, "--:--"); CHECK(aod(f)->dx || aod(f)->dy);
    fake_time(f, 2026, 11, 26, 9, 30); CHECK_STR(aod(f)->big, "09:30"); CHECK_STR(sys(f)->clock, "09:30");
    fake_time(f, 2026, 11, 25, 23, 59); CHECK_STR(aod(f)->big, "23:59"); CHECK_STR(sys(f)->date, "周三 11月25日");      /* 往回跳 */
    fake_run(f, 60000); CHECK_STR(aod(f)->big, "00:00"); CHECK_STR(sys(f)->date, "周四 11月26日");
    touch(f); fake_run(f, 10000); fake_time(f, 2020, 1, 1, 0, 0);
    CHECK(pn_scr_lit(f->c)); fake_run(f, 5000); CHECK(!pn_scr_lit(f->c));   /* 钟怎么跳，熄屏还是 15 秒 */
    fake_free(f);
}

PN_TEST(phone_comes_and_goes)
{
    fake_t *f = start();
    f->sv.linked = true; PN_COPY(f->sv.ident.phone, "小林的手机"); bus(f, PN_BUS_SESSION, 1);
    in(f, PN_IN_CC, 1);
    CHECK_STR(sys(f)->chip, ""); CHECK_STR(cc(f)->phone, "小林的手机"); CHECK_STR(cc(f)->phone_sub, "已连接");
    f->sv.linked = false; uint32_t rev = cc(f)->rev; bus(f, PN_BUS_SESSION, 0);
    CHECK_STR(sys(f)->chip, "未连手机"); CHECK(!sys(f)->linked); CHECK_STR(cc(f)->phone_sub, "没连上 · 靠近手机后会自动重连"); CHECK(cc(f)->rev != rev);
    f->sv.linked = true; bus(f, PN_BUS_SESSION, 1);
    CHECK_STR(sys(f)->chip, ""); CHECK(sys(f)->linked); CHECK_STR(cc(f)->phone_sub, "已连接");
    f->sv.ident.phone[0] = 0; bus(f, PN_BUS_SESSION, 1); CHECK_STR(cc(f)->phone, "手机");
    fake_free(f);
}

/* ==================== 常显 ==================== */

PN_TEST(aod_next_event)
{
    fake_t *f = start();
    dark(f); CHECK_INT(aod(f)->style, 0); CHECK_STR(aod(f)->big, "14:05"); CHECK_STR(aod(f)->sub, "");
    f->sv.n_ev = 1; PN_COPY(f->sv.ev[0].title, "产品评审"); f->sv.ev[0].start = f->epoch + 25 * 60000; bus(f, PN_BUS_AGENDA, 0);
    CHECK_STR(aod(f)->sub, "14:30 产品评审");
    f->sv.ev[0].start = f->epoch + 20 * 3600000LL; bus(f, PN_BUS_AGENDA, 0); CHECK_STR(aod(f)->sub, "明天 10:05 产品评审");
    f->sv.ev[0].start = f->epoch + 25 * 3600000LL; bus(f, PN_BUS_AGENDA, 0); CHECK_STR(aod(f)->sub, "");                  /* 太远的不说 */
    f->sv.ev[0].start = f->epoch + 2 * 60000;
    memset(f->sv.ev[0].title, 0, sizeof f->sv.ev[0].title); while (strlen(f->sv.ev[0].title) + 4 < sizeof f->sv.ev[0].title) strcat(f->sv.ev[0].title, "长");
    bus(f, PN_BUS_AGENDA, 0);
    CHECK_HAS(aod(f)->sub, "14:07 长长"); CHECK(pn_utf8_valid(aod(f)->sub, strlen(aod(f)->sub)));
    fake_run(f, 180000); CHECK_STR(aod(f)->big, "14:08"); CHECK_STR(aod(f)->sub, "");                                     /* 已经开始了，就不是下一场 */
    fake_free(f);
}

PN_TEST(aod_quiet_shows_only_time)
{
    fake_t *f = start();
    f->sv.n_ev = 1; PN_COPY(f->sv.ev[0].title, "产品评审"); f->sv.ev[0].start = f->epoch + 25 * 60000;
    f->sv.set.dnd = true; set(f); dark(f);
    CHECK_INT(aod(f)->style, 2); CHECK_STR(aod(f)->big, "14:05"); CHECK_STR(aod(f)->sub, "");
    f->sv.set.dnd = false; set(f); CHECK_INT(aod(f)->style, 0); CHECK_STR(aod(f)->sub, "14:30 产品评审");
    f->sv.night = true; bus(f, PN_BUS_QUIET, 1); CHECK_INT(aod(f)->style, 2); CHECK_STR(aod(f)->sub, "");
    rec(f, true); CHECK_INT(aod(f)->style, 1);          /* 夜里录音，红点照样亮 */
    fake_free(f);
}

PN_TEST(aod_moves_every_minute)
{
    fake_t *f = start();
    dark(f);
    int seen[9][9] = { { 0 } }, spots = 0;
    for (int i = 0; i < 18; i++) {
        int x = aod(f)->dx, y = aod(f)->dy;
        CHECK(x >= -4 && x <= 4 && y >= -4 && y <= 4);
        if (!seen[x + 4][y + 4]++) spots++;
        fake_run(f, 60000);
        CHECK(aod(f)->dx != x || aod(f)->dy != y);      /* 每分钟都要真的挪开 */
    }
    CHECK_INT(spots, 9);
    for (int i = 0; i < 1000; i++) bus(f, PN_BUS_TICK_MIN, 0);              /* 数到头要绕回来 */
    CHECK(aod(f)->dx >= -4 && aod(f)->dx <= 4);
    fake_free(f);
}

/* ==================== 控制中心 ==================== */

PN_TEST(control_centre)
{
    fake_t *f = start();
    f->sv.badge_ready = true; f->sv.linked = true; f->sv.net.st = PNE_WIFI_ST_UP; PN_COPY(f->sv.net.ssid, "PISEN-Office");
    in(f, PN_IN_CC, 1);
    CHECK_INT(pn_ov(f->c), PN_OV_CC); CHECK_INT(cc(f)->sub, PN_CC_MAIN); CHECK_STR(cc(f)->wifi, "PISEN-Office"); CHECK(cc(f)->badge_ready); CHECK_INT(cc(f)->n, 0);
    in(f, PN_IN_CC_SUB, PN_CC_WIFI);
    CHECK_INT(cc(f)->sub, PN_CC_WIFI); CHECK_INT(cc(f)->n, 1); CHECK_STR(cc(f)->rows[0].title, "PISEN-Office"); CHECK_INT(n_scan, 1);
    hap_clear(f);
    fake_press(f, PN_KEY_RIGHT, 100); CHECK_INT(cc(f)->sub, PN_CC_MAIN); CHECK_INT(pn_ov(f->c), PN_OV_CC); CHECK_INT(f->hap[PN_HAP_TICK], 1);     /* 子页先退回主面板 */
    fake_press(f, PN_KEY_RIGHT, 100); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    in(f, PN_IN_CC, 1); in(f, PN_IN_CC_SUB, PN_CC_PHONE); CHECK_INT(cc(f)->sub, PN_CC_PHONE); CHECK_INT(n_scan, 1); CHECK_INT(cc(f)->n, 0);
    in(f, PN_IN_CC_SUB, 3); in(f, PN_IN_CC_SUB, -1); CHECK_INT(cc(f)->sub, PN_CC_PHONE);
    in(f, PN_IN_OV_CLOSE, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE);           /* 点旁边整个收掉 */
    in(f, PN_IN_CC, 1); CHECK_INT(cc(f)->sub, PN_CC_MAIN);                  /* 下次打开还是从主面板起 */
    in(f, PN_IN_CC, 1); CHECK_INT(pn_ov(f->c), PN_OV_CC);
    in(f, PN_IN_CC, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE); in(f, PN_IN_CC, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    in(f, PN_IN_CC_SUB, PN_CC_WIFI); CHECK_INT(n_scan, 1);                  /* 没开着就不理 */
    hap_clear(f); in(f, PN_IN_CC, 1); fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(f->hap[PN_HAP_EDGE], 1); CHECK_INT(pn_ov(f->c), PN_OV_CC);
    fake_free(f);
}

PN_TEST(control_centre_wifi_words)
{
    static const struct { uint8_t st; const char *say; } T[] = {
        { PNE_WIFI_ST_OFF, "已关" }, { PNE_WIFI_ST_IDLE, "没连上" }, { PNE_WIFI_ST_CONNECTING, "正在连" }, { PNE_WIFI_ST_UP, "PISEN-Office" }, { PNE_WIFI_ST_FAILED, "没连上" },
    };
    fake_t *f = start();
    PN_COPY(f->sv.net.ssid, "PISEN-Office");
    in(f, PN_IN_CC, 1);
    for (int i = 0; i < (int)PN_ARRAY_LEN(T); i++) { f->sv.net.st = T[i].st; bus(f, PN_BUS_WIFI, T[i].st); CHECK_STR(cc(f)->wifi, T[i].say); CHECK_INT(sys(f)->wifi_up, T[i].st == PNE_WIFI_ST_UP); }
    f->sv.net.st = PNE_WIFI_ST__N; bus(f, PN_BUS_WIFI, 0); CHECK_STR(cc(f)->wifi, "");
    fake_free(f);
}

PN_TEST(control_centre_stays_shut)
{
    fake_t *f = start();
    ov(f, PN_OV_CARD); in(f, PN_IN_CC, 1); CHECK_INT(pn_ov(f->c), PN_OV_CARD); in(f, PN_IN_CC, 0); CHECK_INT(pn_ov(f->c), PN_OV_CARD);
    in(f, PN_IN_CC_SUB, PN_CC_WIFI); CHECK_INT(n_scan, 0); pn_ov_close(f->c);
    dark(f); in(f, PN_IN_CC, 1); CHECK(pn_scr_lit(f->c)); CHECK_INT(pn_ov(f->c), PN_OV_NONE);       /* 熄着时头一下只点亮 */
    f->sv.diag_on = true; in(f, PN_IN_CC, 1); CHECK_INT(pn_ov(f->c), PN_OV_NONE); f->sv.diag_on = false;
    f->sv.bound = false; in(f, PN_IN_CC, 1); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    fake_free(f);
}

/* ==================== 清空、反复 ==================== */

PN_TEST(wipe_forgets)
{
    fake_t *f = start();
    f->sv.linked = true; PN_COPY(f->sv.ident.phone, "老张的手机"); f->sv.net.st = PNE_WIFI_ST_UP; PN_COPY(f->sv.net.ssid, "ZhangJia-5G");
    f->sv.n_ev = 1; PN_COPY(f->sv.ev[0].title, "体检复查"); f->sv.ev[0].start = f->epoch + 25 * 60000;
    in(f, PN_IN_CC, 1); in(f, PN_IN_CC_SUB, PN_CC_WIFI); in(f, PN_IN_CC, 0); dark(f); touch(f);
    const pn_model_t *m = fake_m(f);
    CHECK(memmem(m, sizeof *m, "老张", 6)); CHECK(memmem(m, sizeof *m, "ZhangJia", 8)); CHECK(memmem(m, sizeof *m, "体检", 6));
    f->sv.wiping = true; f->sv.n_ev = 0; f->sv.ident.phone[0] = 0; memset(&f->sv.net, 0, sizeof f->sv.net); f->sv.linked = false;
    uint32_t rev = cc(f)->rev;
    bus(f, PN_BUS_WIPE, 0);
    CHECK(!memmem(m, sizeof *m, "老张", 6)); CHECK(!memmem(m, sizeof *m, "ZhangJia", 8)); CHECK(!memmem(m, sizeof *m, "体检", 6));
    CHECK(cc(f)->rev >= rev);                           /* 界面靠它看出变了，不能往回走 */
    fake_free(f);
}

PN_TEST(hundred_times)
{
    fake_t *f = start();
    for (int i = 0; i < 100; i++) {
        pn_keep_on(f->c, "a", true); pn_keep_on(f->c, "b", i % 2); in(f, PN_IN_CC, 1); in(f, PN_IN_CC_SUB, i % 4);
        rec(f, true); call(f, i % 3 == 0); fake_run(f, 700);
        pn_keep_on(f->c, "b", false); pn_keep_on(f->c, "a", false); rec(f, false); call(f, false);
        dark(f); CHECK(!pn_scr_lit(f->c)); CHECK(can_sleep(f));
        if (i % 2) touch(f); else wake(f);
        CHECK_INT(pn_ov(f->c), PN_OV_NONE); at(f, PN_SCR_ON, 70);
    }
    fake_run(f, 15000); at(f, PN_SCR_AOD, 8); CHECK(can_sleep(f));
    fake_free(f);
}

PN_MAIN()
