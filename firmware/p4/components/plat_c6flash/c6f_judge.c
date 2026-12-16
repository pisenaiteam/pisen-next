#include "c6f_judge.h"

c6f_do_t c6f_judge(const c6f_facts_t *f, c6f_why_t *why)
{
    const bool checked = f->img != C6F_EARLY;
    *why = f->up                                  ? C6F_UP
         : f->fails < C6F_FAILS_MIN               ? C6F_EARLY
         : f->busy                                ? C6F_BUSY
         : !f->ext && f->pct < C6F_PCT_MIN        ? C6F_POWER
         : checked && f->img                      ? f->img
         : checked && f->used >= C6F_USED_MAX     ? C6F_USED
         : checked && f->rom == C6F_NO            ? C6F_NO_ROM
         : C6F_OK;
    return *why ? C6F_DO_STOP : !checked ? C6F_DO_CHECK_IMG : f->rom == C6F_UNKNOWN ? C6F_DO_ASK_ROM : C6F_DO_BURN;
}
