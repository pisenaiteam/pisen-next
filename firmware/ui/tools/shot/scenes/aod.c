/* 熄屏常显四种（调研 01 §1.4.17，r01/geo/aod*.txt） */
#include "scene.h"

static void aod(pn_model_t *m, uint8_t st, const char *big, const char *sub)
{
    page(m, PN_PG_AOD);
    m->sys.screen = PN_SCR_AOD;
    m->aod.style = st;
    SET(m->aod.big, big);
    SET(m->aod.sub, sub);
}
static void normal(pn_model_t *m) { aod(m, 0, "14:08", "14:30 产品评审"); }
static void rec(pn_model_t *m) { aod(m, 1, "00:01", "录音中 · 单按左键标记"); }
static void rec_h(pn_model_t *m) { aod(m, 1, "1:02:03", "录音中 · 单按左键标记"); }
static void night(pn_model_t *m) { aod(m, 2, "14:08", ""); }
static void call(pn_model_t *m) { aod(m, 3, "02:41", "王敏 · 通话中"); }
static void moved(pn_model_t *m) { normal(m); m->aod.dx = -8; m->aod.dy = 12; }

PN_SCENES({ "aod", normal, NULL }, { "aod_rec", rec, NULL }, { "aod_rec_hour", rec_h, NULL }, { "aod_night", night, NULL },
          { "aod_call", call, NULL }, { "aod_shift", moved, NULL })
