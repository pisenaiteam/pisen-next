#include "bl_boot.h"
#include "bl_batt.h"

bool bl_gate_needed(pn_boot_why_t why, bool shipped)
{
    return why == PN_BOOT_POWER_ON && shipped;
}

bl_gate_t bl_gate_step(bl_gate_ctx_t *g, uint32_t down_mask, int64_t since_power_us)
{
    if ((down_mask & BL_HOLD_MASK) == BL_HOLD_MASK) {
        g->up_since_us = 0;
        return since_power_us >= BL_HOLD_US ? BL_GATE_PASS : BL_GATE_WAIT;
    }
    if (g->up_since_us == 0) {
        g->up_since_us = since_power_us;
    }
    return since_power_us - g->up_since_us >= BL_RELEASE_US ? BL_GATE_OFF : BL_GATE_WAIT;
}

bool bl_lowbat_stop(pn_boot_why_t why, bool ext, int bat_mv, bool cold)
{
    if (ext || bat_mv < BL_RUN_MIN_MV || (why != PN_BOOT_POWER_ON && why != PN_BOOT_WAKE_DEEP)) {
        return false;
    }
    return bat_mv < BL_BOOT_MIN_MV + (cold ? BL_COLD_SHIFT_MV : 0);
}
