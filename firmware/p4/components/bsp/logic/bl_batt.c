#include "bl_batt.h"

typedef struct { int mv; int pct; } pt_t;

/* 开路电压 → 百分比。两头有出处，中间没有：253450 的电芯规格书和放电曲线没查到，先按直线走，
 * 样机恒流放一遍电以后往中间加点就行（按电压从低到高） */
static const pt_t k_curve[] = {
    { 2700, 0 },                    /* 放电截止（旧工程 pinmap.json battery.cells.253450.cutoff_v） */
    { BL_EMPTY_MV, 3 },
    { BL_FULL_MV, 100 },
};

static const struct { uint16_t min_mv, screen_mw, screen_tx_mw; int8_t vol_lit_db, vol_dark_db; uint16_t cpu_mhz; } k_tier[] = {
    [BL_T1]    = { 3700,        600, 300, -6,          0,  0 },
    [BL_T2]    = { 3600,        500, 200, -6,          0,  0 },
    [BL_T3]    = { 3500,        300, 100, -9,          -3, 200 },
    [BL_T4]    = { BL_EMPTY_MV, 100, 0,   BL_VOL_MUTE, -6, 200 },
    [BL_EMPTY] = { 0,           100, 0,   BL_VOL_MUTE, -6, 200 },
};

#define VOL_DIM_SCREEN_MW   150     /* 屏不超过它时，音量可以放到 −3 dB（FW-AMP-VOL） */
#define VOL_DIM_DB          (-3)
#define SCREEN_FULL_MW      1382    /* 全白最亮，任何时候都不许（调研 08 §3.2 转述的 FW-SCR-PWR-CAP） */

int bl_batt_load_ma(const bl_load_t *l)
{
    /* 中间档估数，出处：旧工程《功耗预算》第四节——录音 49、播放 71、补传 181 mA；屏按 85% 效率、3.7 V 折算 */
    return 49 + l->screen_mw * 1000 / (850 * 37 / 10) + (l->spk ? 71 - 49 : 0) + (l->wifi_tx ? 181 - 49 : 0);
}

void bl_batt_load_step(bl_batt_t *b, int64_t now_ms)
{
    if (now_ms >= b->settle_ms) {           /* 已经在等就不往后推：画面一直在变的时候，不然永远等不到 */
        b->settle_ms = now_ms + BL_SETTLE_MS;
    }
}

static int lerp(int x, int x0, int y0, int x1, int y1)
{
    return y0 + (x - x0) * (y1 - y0) / (x1 - x0);
}

uint8_t bl_batt_pct(int ocv_mv, bool cold)
{
    if (cold) {
        /* 冷的时候关机线上移，百分比跟着走，不然会在「还有 18%」时突然关机 */
        ocv_mv = lerp(ocv_mv, BL_EMPTY_MV + BL_COLD_SHIFT_MV, BL_EMPTY_MV, BL_FULL_MV, BL_FULL_MV);
    }
    const size_t n = PN_ARRAY_LEN(k_curve);
    if (ocv_mv <= k_curve[0].mv) {
        return 0;
    }
    for (size_t i = 1; i < n; i++) {
        if (ocv_mv < k_curve[i].mv) {
            return (uint8_t)lerp(ocv_mv, k_curve[i - 1].mv, k_curve[i - 1].pct, k_curve[i].mv, k_curve[i].pct);
        }
    }
    return 100;
}

static bl_tier_t tier_of(int ocv_mv, bool cold)
{
    const int shift = cold ? BL_COLD_SHIFT_MV : 0;
    for (int t = BL_T1; t < BL_EMPTY; t++) {
        if (ocv_mv >= k_tier[t].min_mv + shift) {
            return (bl_tier_t)t;
        }
    }
    return BL_EMPTY;
}

bool bl_batt_update(bl_batt_t *b, int pin_mv, const bl_load_t *l, bool ext, int64_t now_ms)
{
    if (b->have && ext != b->ext) {
        b->taper_ms = 0;
        bl_batt_load_step(b, now_ms);
    }
    b->ext = ext;
    if (b->have && now_ms < b->settle_ms) {
        return false;
    }
    const int vbat = pin_mv * BL_DIVIDER;
    if (vbat < BL_RUN_MIN_MV) {
        return true;                /* 读数不可信：不许当成没电。马上再采也一样，所以不算「不作数」 */
    }
    const int64_t dt = b->have ? now_ms - b->t_ms : 0;
    int ocv;
    if (ext) {
        /* 充电把端电压抬高了一个「电流 × 内阻」；到恒压段以后电流慢慢变小，抬高的部分也慢慢没了。
         * 充电芯片的状态脚没接主控，只能这样估，所以不许报「已充满」 */
        b->taper_ms = vbat >= BL_FULL_MV ? b->taper_ms + dt : 0;
        const int64_t left = b->taper_ms < BL_TAPER_MS ? BL_TAPER_MS - b->taper_ms : 0;
        ocv = vbat - (int)(BL_CHG_MA * BL_RI_MOHM / 1000 * left / BL_TAPER_MS);
    } else {
        ocv = vbat + bl_batt_load_ma(l) * BL_RI_MOHM / 1000;
    }
    /* 按微伏滤波：按毫伏算的话最后几毫伏会被整除吃掉，充满时停在 99% */
    b->ocv_uv = b->have ? b->ocv_uv + (ocv * 1000LL - b->ocv_uv) * dt / (BL_FILTER_MS + dt) : ocv * 1000LL;
    b->ocv_mv = (int)((b->ocv_uv + 500) / 1000);
    b->t_ms = now_ms;

    const uint8_t pct = bl_batt_pct(b->ocv_mv, b->cold);
    const bl_tier_t tier = tier_of(b->ocv_mv, b->cold);
    if (!b->have) {
        b->have = true;
        b->pct = pct;
        b->tier = tier;
        return true;
    }
    /* 百分比只往一个方向走：用电池只降，插着电只升 */
    if (ext ? pct > b->pct : pct < b->pct) {
        b->pct = pct;
    }
    if (tier > b->tier) {
        b->tier = tier;
        b->up_ms = 0;
    } else if (tier_of(b->ocv_mv - BL_HYST_MV, b->cold) >= b->tier) {
        b->up_ms = 0;
    } else if (b->up_ms == 0) {
        b->up_ms = now_ms;
    } else if (now_ms - b->up_ms >= BL_UP_STABLE_MS) {
        b->tier = tier_of(b->ocv_mv - BL_HYST_MV, b->cold);
        b->up_ms = 0;
    }
    return true;
}

void bl_batt_caps(const bl_batt_t *b, const bl_load_t *l, bl_caps_t *out)
{
    const bl_tier_t t = b->have ? b->tier : BL_T4;
    *out = (bl_caps_t){
        .screen_mw = l->wifi_tx ? k_tier[t].screen_tx_mw : k_tier[t].screen_mw,
        .bright_pct = 100,
        .cpu_mhz = k_tier[t].cpu_mhz,
        .screen_ok = b->absent || !b->have || b->ocv_mv >= BL_SCREEN_MIN_MV,    /* 电压读不出来不能就此黑屏，按最低档给 */
    };
    if (l->screen_mw == 0) {
        out->vol_db = k_tier[t].vol_dark_db;
    } else if (l->screen_mw <= VOL_DIM_SCREEN_MW && k_tier[t].vol_lit_db != BL_VOL_MUTE) {
        out->vol_db = VOL_DIM_DB;
    } else {
        out->vol_db = k_tier[t].vol_lit_db;
    }
    if (b->ext && (b->absent || b->ocv_mv < BL_USB_STEP_MV)) {
        out->bright_pct = 20;
        out->screen_mw = l->wifi_tx ? 0 : SCREEN_FULL_MW * 20 / 100;
        out->vol_db = l->screen_mw ? BL_VOL_MUTE : k_tier[BL_T4].vol_dark_db;
    }
}
