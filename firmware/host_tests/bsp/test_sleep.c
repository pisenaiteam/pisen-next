#include "pn_test.h"
#include "pl_sleep.h"

static const pl_sleep_in_t IDLE = {
    .allow = PN_SLEEP_DEEP, .light_on = true, .deep_on = true, .quiet_ms = PL_QUIET_MS, .dark_ms = 60000, .pct = 80,
};

PN_TEST(idle_goes_light_first)
{
    CHECK_INT(pl_sleep_pick(&IDLE), PN_SLEEP_LIGHT);
}

PN_TEST(anyone_busy_or_just_quiet_stays_awake)
{
    pl_sleep_in_t in = IDLE;
    in.quiet_ms = PL_QUIET_MS - 1;
    CHECK_INT(pl_sleep_pick(&in), PN_SLEEP_NONE);
    for (uint32_t b = PL_BUSY_SCREEN; b <= PL_BUSY_LINK; b <<= 1) {
        in = IDLE;
        in.busy = b;
        in.dark_ms = PL_DEEP_AFTER_MS;
        CHECK_INT(pl_sleep_pick(&in), PN_SLEEP_NONE);
    }
}

PN_TEST(core_permission_is_a_ceiling)
{
    pl_sleep_in_t in = IDLE;
    in.dark_ms = PL_DEEP_AFTER_MS;
    in.allow = PN_SLEEP_NONE;
    CHECK_INT(pl_sleep_pick(&in), PN_SLEEP_NONE);
    in.allow = PN_SLEEP_LIGHT;
    CHECK_INT(pl_sleep_pick(&in), PN_SLEEP_LIGHT);
    in.allow = PN_SLEEP_DEEP;
    CHECK_INT(pl_sleep_pick(&in), PN_SLEEP_DEEP);
}

PN_TEST(deep_after_half_an_hour_or_low_battery)
{
    pl_sleep_in_t in = IDLE;
    in.dark_ms = PL_DEEP_AFTER_MS - 1;
    CHECK_INT(pl_sleep_pick(&in), PN_SLEEP_LIGHT);
    in.dark_ms = PL_DEEP_AFTER_MS;
    CHECK_INT(pl_sleep_pick(&in), PN_SLEEP_DEEP);
    in = IDLE;
    in.pct = PL_DEEP_PCT;
    CHECK_INT(pl_sleep_pick(&in), PN_SLEEP_DEEP);
    in.ext = true;                              /* 插着电：醒来要等重启，不划算 */
    CHECK_INT(pl_sleep_pick(&in), PN_SLEEP_LIGHT);
}

PN_TEST(switches_off_means_never)
{
    pl_sleep_in_t in = IDLE;
    in.dark_ms = PL_DEEP_AFTER_MS;
    in.light_on = in.deep_on = false;
    CHECK_INT(pl_sleep_pick(&in), PN_SLEEP_NONE);
    in.light_on = true;
    CHECK_INT(pl_sleep_pick(&in), PN_SLEEP_LIGHT);
    in.light_on = false;
    in.deep_on = true;
    CHECK_INT(pl_sleep_pick(&in), PN_SLEEP_DEEP);
}

PN_TEST(light_sleep_wakes_in_time_to_go_deep)
{
    pl_sleep_in_t in = IDLE;
    CHECK_INT(pl_sleep_timer_ms(&in, PN_SLEEP_LIGHT), PL_DEEP_AFTER_MS - 60000);
    in.ext = true;
    CHECK_INT(pl_sleep_timer_ms(&in, PN_SLEEP_LIGHT), PL_BATT_CHECK_MS);
    in = IDLE;
    in.allow = PN_SLEEP_LIGHT;
    CHECK_INT(pl_sleep_timer_ms(&in, PN_SLEEP_LIGHT), PL_BATT_CHECK_MS);
    CHECK_INT(pl_sleep_timer_ms(&IDLE, PN_SLEEP_DEEP), PL_BATT_CHECK_MS);
}

PN_MAIN()
