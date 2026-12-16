#include "pn_test.h"
#include "bl_off.h"

static int at(bl_end_t e, bl_do_t what)
{
    int n;
    const bl_step_t *s = bl_end_steps(e, &n);
    for (int i = 0; i < n; i++) {
        if (s[i].what == what) {
            return i;
        }
    }
    return -1;
}

PN_TEST(quiet_part_is_shared_and_ordered)
{
    static const bl_do_t order[] = { BL_DO_SCREEN, BL_DO_AUDIO, BL_DO_SD, BL_DO_SD_POWER, BL_DO_NVS };
    for (int e = 0; e < BL_END_COUNT; e++) {
        for (int i = 0; i < (int)PN_ARRAY_LEN(order); i++) {
            CHECK_INT(at((bl_end_t)e, order[i]), i);
        }
    }
}

PN_TEST(power_off)
{
    int n;
    const bl_step_t *s = bl_end_steps(BL_END_OFF, &n);
    CHECK_INT(s[at(BL_END_OFF, BL_DO_SD_POWER)].wait_ms, 150);
    CHECK_INT(at(BL_END_OFF, BL_DO_KILL), n - 1);              /* 拉高 GPIO8 之后什么都不做 */
    int fixed = 0;
    for (int i = 0; i < n; i++) {
        fixed += s[i].wait_ms;
    }
    CHECK(fixed + 120 /* 关屏 */ < BL_OFF_BUDGET_MS);
    CHECK(BL_OFF_HARD_MS + BL_KILL_WAIT_MS < 6000);            /* 赶在硬件强制断电之前 */
}

PN_TEST(only_power_off_pulls_kill)
{
    for (int e = 0; e < BL_END_COUNT; e++) {
        CHECK_INT(at((bl_end_t)e, BL_DO_KILL) >= 0, e == BL_END_OFF);
    }
}

PN_TEST(reboot_waits_for_ai_key)
{
    CHECK(at(BL_END_REBOOT, BL_DO_AI_KEY) >= 0);
    CHECK_INT(at(BL_END_REBOOT, BL_DO_RESTART), at(BL_END_REBOOT, BL_DO_AI_KEY) + 1);
}

PN_TEST(download_locks_pins_first)
{
    int n;
    bl_end_steps(BL_END_DOWNLOAD, &n);
    CHECK(at(BL_END_DOWNLOAD, BL_DO_LOCK_PINS) > at(BL_END_DOWNLOAD, BL_DO_NVS));
    CHECK_INT(at(BL_END_DOWNLOAD, BL_DO_FORCE_DL), n - 1);
    CHECK_INT(at(BL_END_DOWNLOAD, BL_DO_LOCK_PINS), n - 2);
}

PN_MAIN()
