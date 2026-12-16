#include "pl_sleep.h"

/* 插着电不进深睡：不缺这点电，醒来却要等一次重启 */
static bool deep_ok(const pl_sleep_in_t *in) { return in->deep_on && in->allow >= PN_SLEEP_DEEP && !in->ext; }

pn_sleep_t pl_sleep_pick(const pl_sleep_in_t *in)
{
    if (in->busy || in->quiet_ms < PL_QUIET_MS) {
        return PN_SLEEP_NONE;
    }
    if (deep_ok(in) && (in->dark_ms >= PL_DEEP_AFTER_MS || in->pct <= PL_DEEP_PCT)) {
        return PN_SLEEP_DEEP;
    }
    return in->light_on && in->allow >= PN_SLEEP_LIGHT ? PN_SLEEP_LIGHT : PN_SLEEP_NONE;
}

uint32_t pl_sleep_timer_ms(const pl_sleep_in_t *in, pn_sleep_t level)
{
    if (level == PN_SLEEP_LIGHT && deep_ok(in) && in->dark_ms < PL_DEEP_AFTER_MS) {
        return (uint32_t)(PL_DEEP_AFTER_MS - in->dark_ms);      /* 到点醒来改成深睡 */
    }
    return PL_BATT_CHECK_MS;
}
