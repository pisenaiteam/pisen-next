#include "bl_off.h"

#define QUIET \
    { BL_DO_SCREEN, 0 }, { BL_DO_AUDIO, 0 }, { BL_DO_SD, 0 }, { BL_DO_SD_POWER, BL_SD_DRAIN_MS }, { BL_DO_NVS, 0 }

const bl_step_t *bl_end_steps(bl_end_t end, int *n)
{
    static const bl_step_t off[] = { QUIET, { BL_DO_KILL, 0 } };
    static const bl_step_t reboot[] = { QUIET, { BL_DO_AI_KEY, 0 }, { BL_DO_RESTART, 0 } };
    static const bl_step_t deep[] = { QUIET, { BL_DO_SLEEP, 0 } };
    static const bl_step_t dl[] = { QUIET, { BL_DO_LOCK_PINS, 0 }, { BL_DO_FORCE_DL, 0 } };
    static const struct { const bl_step_t *s; int n; } t[BL_END_COUNT] = {
        [BL_END_OFF]      = { off, PN_ARRAY_LEN(off) },
        [BL_END_REBOOT]   = { reboot, PN_ARRAY_LEN(reboot) },
        [BL_END_DEEP]     = { deep, PN_ARRAY_LEN(deep) },
        [BL_END_DOWNLOAD] = { dl, PN_ARRAY_LEN(dl) },
    };
    *n = t[end].n;
    return t[end].s;
}
