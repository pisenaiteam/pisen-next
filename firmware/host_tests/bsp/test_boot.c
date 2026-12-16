#include "pn_test.h"
#include "bl_boot.h"
#include "bl_batt.h"

#define L (1u << PN_KEY_LEFT)
#define R (1u << PN_KEY_RIGHT)

/* 从 t0 毫秒起每 5 ms 采一次，按住到 up_ms 松开（-1 = 一直按着）。返回结果，*at = 出结果的时刻 */
static bl_gate_t run(int t0, int up_ms, uint32_t mask, int *at)
{
    bl_gate_ctx_t g = { 0 };
    for (int t = t0; t < 10000; t += 5) {
        const uint32_t m = up_ms < 0 || t < up_ms ? mask : 0;
        const bl_gate_t r = bl_gate_step(&g, m, (int64_t)t * 1000);
        if (r != BL_GATE_WAIT) {
            *at = t;
            return r;
        }
    }
    *at = -1;
    return BL_GATE_WAIT;
}

PN_TEST(hold_2200_passes)
{
    int at;
    CHECK_INT(run(300, -1, L, &at), BL_GATE_PASS);
    CHECK_INT(at, 2200);                       /* 从上电起算，不是从程序起来起算 */
    CHECK_INT(run(300, 2205, L, &at), BL_GATE_PASS);
}

PN_TEST(release_before_2200_is_off)
{
    int at;
    CHECK_INT(run(300, 2200, L, &at), BL_GATE_OFF);
    CHECK_INT(at, 2220);
    CHECK_INT(run(300, 900, L, &at), BL_GATE_OFF);
    CHECK_INT(at, 920);
}

PN_TEST(never_pressed_is_off)
{
    int at;
    CHECK_INT(run(300, 0, L, &at), BL_GATE_OFF);
    CHECK_INT(at, 320);
    CHECK_INT(run(300, -1, R, &at), BL_GATE_OFF);       /* 按错键 */
    CHECK_INT(run(300, -1, L | R, &at), BL_GATE_PASS);  /* 多按一颗不影响 */
}

PN_TEST(short_bounce_does_not_kill)
{
    bl_gate_ctx_t g = { 0 };
    CHECK_INT(bl_gate_step(&g, L, 1000000), BL_GATE_WAIT);
    CHECK_INT(bl_gate_step(&g, 0, 1005000), BL_GATE_WAIT);
    CHECK_INT(bl_gate_step(&g, 0, 1024999), BL_GATE_WAIT);
    CHECK_INT(bl_gate_step(&g, L, 1024999), BL_GATE_WAIT);
    CHECK_INT(bl_gate_step(&g, 0, 1030000), BL_GATE_WAIT);     /* 重新起算 */
    CHECK_INT(bl_gate_step(&g, 0, 1049999), BL_GATE_WAIT);
    CHECK_INT(bl_gate_step(&g, 0, 1050000), BL_GATE_OFF);
    g = (bl_gate_ctx_t){ 0 };
    CHECK_INT(bl_gate_step(&g, L, 2199999), BL_GATE_WAIT);
    CHECK_INT(bl_gate_step(&g, L, 2200000), BL_GATE_PASS);
}

PN_TEST(only_power_on_needs_gate)
{
    for (int w = PN_BOOT_POWER_ON; w <= PN_BOOT_OTA; w++) {
        CHECK_INT(bl_gate_needed((pn_boot_why_t)w, true), w == PN_BOOT_POWER_ON);
        CHECK(!bl_gate_needed((pn_boot_why_t)w, false));       /* 没出厂的板子不判 */
    }
}

PN_TEST(low_battery_stop)
{
    CHECK(bl_lowbat_stop(PN_BOOT_POWER_ON, false, 3449, false));
    CHECK(!bl_lowbat_stop(PN_BOOT_POWER_ON, false, 3450, false));
    CHECK(bl_lowbat_stop(PN_BOOT_WAKE_DEEP, false, 3449, false));
    CHECK(bl_lowbat_stop(PN_BOOT_POWER_ON, false, 3549, true));     /* 冷机线高 100 mV */
    CHECK(!bl_lowbat_stop(PN_BOOT_POWER_ON, false, 3550, true));
    CHECK(!bl_lowbat_stop(PN_BOOT_POWER_ON, true, 3000, false));    /* 插着电 */
    CHECK(!bl_lowbat_stop(PN_BOOT_POWER_ON, false, 0, false));      /* 没读出来、分压断了都不算低 */
    CHECK(!bl_lowbat_stop(PN_BOOT_POWER_ON, false, 1999, false));
    CHECK(bl_lowbat_stop(PN_BOOT_POWER_ON, false, 2000, false));
    CHECK(!bl_lowbat_stop(PN_BOOT_PANIC, false, 3000, false));      /* 刚才负载重，读数不可信 */
    CHECK(!bl_lowbat_stop(PN_BOOT_BROWNOUT, false, 3000, false));
}

PN_MAIN()
