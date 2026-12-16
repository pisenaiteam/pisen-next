#include "pn_test.h"
#include "bl_batt.h"

static const bl_load_t IDLE = { 0 };

/* 让滤波稳下来：同一个电池端电压连喂 ms 毫秒，每 5 秒一次 */
static int64_t settle(bl_batt_t *b, int vbat, const bl_load_t *l, bool ext, int64_t t, int ms)
{
    const int64_t end = t + ms;
    for (; t < end; t += 5000) {
        bl_batt_update(b, vbat / BL_DIVIDER, l, ext, t);
    }
    return t;
}

PN_TEST(ocv_adds_load_drop)
{
    bl_batt_t b = { 0 };
    CHECK(bl_batt_update(&b, 1200, &IDLE, false, 1000));
    CHECK_INT(b.ocv_mv, 3600 + 17);                    /* 49 mA × 350 mΩ */
    const bl_load_t lit = { .screen_mw = 600 };
    CHECK_INT(bl_batt_load_ma(&lit), 49 + 190);        /* 600 / 0.85 / 3.7 = 190.8 */
    const bl_load_t all = { .screen_mw = 600, .wifi_tx = true, .spk = true };
    CHECK_INT(bl_batt_load_ma(&all), 49 + 190 + 132 + 22);
}

PN_TEST(pct_curve)
{
    CHECK_INT(bl_batt_pct(4200, false), 100);
    CHECK_INT(bl_batt_pct(4160, false), 100);
    CHECK_INT(bl_batt_pct(3450, false), 3);
    CHECK_INT(bl_batt_pct(2700, false), 0);
    CHECK_INT(bl_batt_pct(0, false), 0);
    CHECK_INT(bl_batt_pct(3550, true), 3);             /* 冷的时候关机线高 100 mV，百分比跟着 */
    CHECK_INT(bl_batt_pct(4160, true), 100);
    int prev = 0;
    for (int mv = 2600; mv < 4300; mv++) {
        const int p = bl_batt_pct(mv, false), c = bl_batt_pct(mv, true);
        CHECK(p >= prev && p <= 100 && c <= p);
        prev = p;
    }
}

PN_TEST(pct_only_moves_one_way)
{
    bl_batt_t b = { 0 };
    int64_t t = settle(&b, 3900, &IDLE, false, 1000, 120000);
    const int p0 = b.pct;
    t = settle(&b, 3960, &IDLE, false, t, 120000);     /* 负载轻了电压回升：不许往上跳 */
    CHECK_INT(b.pct, p0);
    t = settle(&b, 3800, &IDLE, false, t, 120000);
    CHECK(b.pct < p0);
    const int p1 = b.pct;
    t = settle(&b, 3800 + 17 + 61, &IDLE, true, t, 120000);   /* 插电：端电压抬高了，其实没变 */
    CHECK(b.pct - p1 <= 1);
    t = settle(&b, 4000, &IDLE, true, t, 120000);
    CHECK(b.pct > p1);
    const int p2 = b.pct;
    settle(&b, 3900, &IDLE, true, t, 120000);
    CHECK_INT(b.pct, p2);
}

PN_TEST(reaches_full_only_after_taper)
{
    bl_batt_t b = { 0 };
    int64_t t = settle(&b, 4200, &IDLE, true, 1000, 300000);
    CHECK(b.pct < 100);                                /* 刚到恒压，还没满 */
    settle(&b, 4200, &IDLE, true, t, BL_TAPER_MS + 60000);
    CHECK_INT(b.pct, 100);
    bl_batt_t low = { 0 };                             /* 充满电压在下限的那种板子也要能到 */
    settle(&low, 4161, &IDLE, true, 1000, BL_TAPER_MS + 600000);
    CHECK_INT(low.pct, 100);
}

PN_TEST(tier_drops_at_once_and_rises_late)
{
    bl_batt_t b = { 0 };
    int64_t t = settle(&b, 3700 - 17 + 3, &IDLE, false, 1000, 60000);
    CHECK_INT(b.tier, BL_T1);
    t = settle(&b, 3650, &IDLE, false, t, 60000);
    CHECK_INT(b.tier, BL_T2);
    t = settle(&b, 3700, &IDLE, false, t, 120000);     /* 3717：过了线但没过回差 */
    CHECK_INT(b.tier, BL_T2);
    const int64_t t0 = t;
    while (b.tier == BL_T2 && t < t0 + 200000) {
        bl_batt_update(&b, 3780 / 3, &IDLE, false, t);
        t += 1000;
    }
    CHECK_INT(b.tier, BL_T1);
    CHECK(t - t0 >= BL_UP_STABLE_MS);
    settle(&b, 3300, &IDLE, false, t, 120000);
    CHECK_INT(b.tier, BL_EMPTY);
}

PN_TEST(cold_shifts_every_tier)
{
    bl_batt_t w = { 0 }, c = { .cold = true };
    bl_batt_update(&w, 3640 / 3, &IDLE, false, 1000);
    bl_batt_update(&c, 3640 / 3, &IDLE, false, 1000);
    CHECK_INT(w.tier, BL_T2);
    CHECK_INT(c.tier, BL_T3);
}

PN_TEST(readings_after_load_step_are_dropped)
{
    bl_batt_t b = { 0 };
    bl_batt_update(&b, 1200, &IDLE, false, 1000);
    const int v = b.ocv_mv;
    bl_batt_load_step(&b, 2000);
    CHECK(!bl_batt_update(&b, 1000, &IDLE, false, 2499));
    CHECK_INT(b.ocv_mv, v);
    CHECK(bl_batt_update(&b, 1200, &IDLE, false, 2500));
    CHECK(!bl_batt_update(&b, 1300, &IDLE, true, 3000));       /* 插电那一刻也一样 */
    CHECK(b.ext);                                              /* 但「插着电」立刻生效 */
    CHECK(bl_batt_update(&b, 1300, &IDLE, true, 3500));
}

PN_TEST(busy_screen_does_not_starve_the_reading)
{
    bl_batt_t b = { 0 };
    bl_batt_update(&b, 1200, &IDLE, false, 1000);
    int used = 0;
    for (int64_t t = 2000; t < 12000; t += 100) {      /* 负载每 100 ms 跳一次 */
        used += bl_batt_update(&b, 1200, &IDLE, false, t);
        bl_batt_load_step(&b, t);
    }
    CHECK(used >= 15);
}

static bl_caps_t caps_with(int vbat, bool ext, bool absent, bl_load_t l)
{
    bl_batt_t b = { .absent = absent };
    bl_caps_t c;
    bl_batt_update(&b, vbat / 3, &IDLE, ext, 1000);
    bl_batt_caps(&b, &l, &c);
    return c;
}

static bl_caps_t caps(int vbat, bool ext, bool absent, int screen_mw)
{
    return caps_with(vbat, ext, absent, (bl_load_t){ .screen_mw = (uint16_t)screen_mw });
}

static int lit_while_sending(int vbat, bool ext, bool absent)
{
    return caps_with(vbat, ext, absent, (bl_load_t){ .screen_mw = 100, .wifi_tx = true }).screen_mw;
}

PN_TEST(broken_divider_is_not_an_empty_battery)
{
    bl_batt_t b = { 0 };
    CHECK(bl_batt_update(&b, -1, &IDLE, true, 1000));          /* ADC 读不出来 */
    CHECK(bl_batt_update(&b, 12, &IDLE, true, 2000));          /* 分压断了：脚上只剩十几毫伏 */
    CHECK(!b.have);
    CHECK(b.ext);                                              /* 有没有外电照样知道 */
    bl_batt_update(&b, 1300, &IDLE, false, 10000);
    CHECK(b.have);
    const uint8_t pct = b.pct;
    for (int t = 20000; t < 120000; t += 5000) {               /* 用着用着断了：停在上次的数，不会报没电 */
        bl_batt_update(&b, 12, &IDLE, false, t);
    }
    CHECK_INT(b.pct, pct);
    CHECK(b.tier == BL_T1);
}

PN_TEST(caps_follow_tier)
{
    bl_caps_t c = caps(3900, false, false, 400);
    CHECK_INT(c.screen_mw, 600);
    CHECK_INT(c.vol_db, -6);
    CHECK_INT(c.cpu_mhz, 0);
    CHECK_INT(c.bright_pct, 100);
    CHECK(c.screen_ok);
    c = caps(3630, false, false, 400);
    CHECK_INT(c.screen_mw, 500);
    c = caps(3540, false, false, 400);
    CHECK_INT(c.screen_mw, 300);
    CHECK_INT(c.vol_db, -9);
    CHECK_INT(c.cpu_mhz, 200);
    CHECK_INT(caps(3540, false, false, 150).vol_db, -3);       /* 屏暗 */
    CHECK_INT(caps(3540, false, false, 0).vol_db, -3);         /* 屏灭 */
    CHECK_INT(caps(3900, false, false, 0).vol_db, 0);
    c = caps(3470, false, false, 80);
    CHECK_INT(c.screen_mw, 100);
    CHECK_INT(c.vol_db, BL_VOL_MUTE);                          /* 屏再暗也不许出声 */
    CHECK_INT(caps(3470, false, false, 0).vol_db, -6);
}

PN_TEST(screen_gives_way_while_sending)
{
    CHECK_INT(lit_while_sending(3900, false, false), 300);
    CHECK_INT(lit_while_sending(3630, false, false), 200);
    CHECK_INT(lit_while_sending(3540, false, false), 100);
    CHECK_INT(lit_while_sending(3470, false, false), 0);
    CHECK_INT(lit_while_sending(3900, true, false), 300);
    CHECK_INT(lit_while_sending(3400, true, false), 0);        /* 只有 USB 那 450 mA：屏和发射不许同时 */
    CHECK_INT(lit_while_sending(4100, true, true), 0);
}

PN_TEST(caps_on_usb_with_weak_or_no_battery)
{
    bl_caps_t c = caps(3400, true, false, 100);
    CHECK_INT(c.bright_pct, 20);
    CHECK(c.screen_ok);
    CHECK(!caps(3300, true, false, 0).screen_ok);              /* 3300 − 61 < 3300 */
    c = caps(4100, true, true, 100);                           /* 没装电池：读数没有意义 */
    CHECK_INT(c.bright_pct, 20);
    CHECK(c.screen_ok);
    CHECK(caps(0, true, true, 0).screen_ok);
    c = caps(3900, true, false, 100);
    CHECK_INT(c.bright_pct, 100);
    const bl_batt_t none = { 0 };
    bl_batt_caps(&none, &IDLE, &c);                            /* 电压读不出来：按最低档，但屏要能亮 */
    CHECK_INT(c.screen_mw, 100);
    CHECK_INT(c.vol_db, -6);
    CHECK(c.screen_ok);
}

PN_TEST(full_white_never_allowed)
{
    for (int mv = 3000; mv <= 4250; mv += 10) {
        for (int ext = 0; ext < 2; ext++) {
            CHECK(caps(mv, ext, false, 100).screen_mw <= 600);
        }
    }
}

PN_MAIN()
