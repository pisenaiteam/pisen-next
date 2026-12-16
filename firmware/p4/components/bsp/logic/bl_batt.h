/*
 * bl_batt.h —— 电池：换算、开路电压、分档、百分比、供电限幅（纯逻辑）。
 *
 * 分档、限幅、内阻全部来自旧板的功耗计算（旧规则 FW-BAT-TIER、FW-AMP-VOL、FW-BAT-OCV、FW-COLD、
 * FW-USB-ONLY-BOOT，原文在旧工程 pinmap.json；调研 08 §1.5、§3.2 转述）。V3 换了电源芯片，没有重算，
 * 只能当起点，样机上要重定。只有 253450 这一颗电芯的表：253040 这块板充不了（充电电流按 253450 定死）。
 */
#pragma once
#include "pn_types.h"

#define BL_DIVIDER          3        /* 分压 2 MΩ / 1 MΩ（调研 08 §3.2）；误差 ±36 mV */
#define BL_SETTLE_MS        500      /* 大负载变化后这么久内的读数不要（分压点 100 nF，τ ≈ 67 ms；同上） */
#define BL_FILTER_MS        10000
#define BL_HYST_MV          30
#define BL_UP_STABLE_MS     30000    /* 降档立即，升档要稳定这么久 */
#define BL_RI_MOHM          350
#define BL_CHG_MA           175      /* 充电电流标称（R201 5.1 kΩ，调研 08 §3.2） */
#define BL_COLD_C           10
#define BL_COLD_SHIFT_MV    100
#define BL_EMPTY_MV         3450     /* 关机线，约剩 3%（FW-BOOT-BAT） */
#define BL_RUN_MIN_MV       2000     /* 主电源 TPS63020 起机最低 1.5–2.0 V（规 p6）：读出来比它还低是分压断了，不是电池低 */
#define BL_FULL_MV          4160     /* 充满电压的下限（BQ2407x 规 p13：4.16/4.20/4.23 V），偏低的板子也要能到 100% */
#define BL_USB_STEP_MV      3500     /* 插着电但电池低于它：屏和发射不许同时，亮度 ≤ 20%（FW-USB-ONLY-BOOT） */
#define BL_SCREEN_MIN_MV    3300     /* 低于它点屏，屏电源可能起不来（FW-LOWBAT-SCREEN） */
#define BL_TAPER_MS         3600000  /* 到恒压后多久算充满。没查到，待样机定 */
#define BL_ABSENT_SPAN_MV   300      /* 没装电池时充电芯片反复探测，读数来回跳这么多（估的，调研 08 §3.2） */
#define BL_VOL_MUTE         (-128)

typedef enum { BL_T1 = 0, BL_T2, BL_T3, BL_T4, BL_EMPTY } bl_tier_t;

/* 谁在用电。各组件自己报；估开路电压、定限幅都要用 */
typedef struct {
    uint16_t screen_mw;       /* 屏模组现在大约多少毫瓦；0 = 灭 */
    bool     wifi_tx, spk;
} bl_load_t;

typedef struct {
    uint16_t screen_mw;       /* 屏模组上限（按帧估：平均点亮比例 × 亮度），超了整体压亮度。正在上传时给的就是更低的那一档，
                                 0 = 这会儿屏该灭 */
    uint8_t  bright_pct;      /* 亮度上限 */
    int8_t   vol_db;          /* 喇叭音量上限；BL_VOL_MUTE = 不出声 */
    uint16_t cpu_mhz;         /* P4 主频上限；0 = 不限 */
    bool     screen_ok;       /* 现在能不能点屏 */
} bl_caps_t;

typedef struct {
    bool      have;
    bool      cold;           /* 片内温度只有刚开机时才接近板温，所以只在开机判一次 */
    bool      absent;         /* 没装电池 */
    bool      ext;
    int       ocv_mv;         /* 滤波后的开路电压 */
    int64_t   ocv_uv;         /* 滤波器里的值 */
    uint8_t   pct;
    bl_tier_t tier;
    int64_t   t_ms;           /* 上次采样 */
    int64_t   up_ms;          /* 从什么时候起够升档了；0 = 不够 */
    int64_t   settle_ms;      /* 这之前的读数不要 */
    int64_t   taper_ms;       /* 在恒压段已经待了多久 */
} bl_batt_t;

int       bl_batt_load_ma(const bl_load_t *l);                          /* 电池侧大约多少毫安 */
void      bl_batt_load_step(bl_batt_t *b, int64_t now_ms);              /* 大负载刚起停 */
/* 喂一次脚电压（毫伏，已过片内校准）。返回 true = 这次读数用上了 */
bool      bl_batt_update(bl_batt_t *b, int pin_mv, const bl_load_t *l, bool ext, int64_t now_ms);
uint8_t   bl_batt_pct(int ocv_mv, bool cold);
void      bl_batt_caps(const bl_batt_t *b, const bl_load_t *l, bl_caps_t *out);
