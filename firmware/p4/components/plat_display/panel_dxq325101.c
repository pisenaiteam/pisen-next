/* DXQ325101, V3 768x1024. User reference: docs/资料/SD5207/yinchuan325.c
 * SD5207_VISIONOX_325_CMD_20260622_V00, lines 122-168. The NT35521
 * header is a template. The first SSD_SEND argument is not a payload byte.
 * Do not enable the panel until the video timings and link format are known.
 */
#include "panel_profile.h"

static const panel_cmd_t init[] = {
    {0xF0, 3, 0, (const uint8_t[]){0xA5, 0x0F, 0xF0}},
    {0x6A, 1, 0, (const uint8_t[]){0x11}},
    {0x51, 2, 0, (const uint8_t[]){0x03, 0xFF}},
    {0x35, 1, 0, (const uint8_t[]){0x00}},
    {0x53, 1, 0, (const uint8_t[]){0x20}},
};

const panel_profile_t panel_dxq325101 = {
    .name = "DXQ325101",

    .hres = 768, .vres = 1024,
    .lanes = 2,                         /* V3 网表（v3_pins.json buses.dsi） */
    .lane_mbps = 850,                   /* SSD_LANE(2, 850) */
    .nonburst_sync_pulses = true,       /* SSD_MODE(0, 1) */
    .hsa = 0, .hbp = 0, .hfp = 0,       /* 没查到。屏规 p9–10 只写「详见 SD5207 规格书」 */
    .vsa = 0, .vbp = 0, .vfp = 0,       /* 没查到 */
    .refresh_dhz = 605,                 /* 屏规 p8：Video Mode 60.5 Hz */
    .link_fmt = PANEL_FMT_UNKNOWN,      /* 没查到 */

    .init = { init, sizeof(init) / sizeof(init[0]) },
    .cmd_slpout = 0x11, .cmd_slpin = 0x10, .cmd_dispon = 0x29, .cmd_dispoff = 0x28,   /* 屏规 p12 */
    .cmd_bright = 0x51,                 /* 屏规 p13 */
    .bright_bytes = 2,
    .bright_max = 0x03FF,               /* 项目参考值，作为软件上限 */
    .aod_on = { NULL, 0 }, .aod_off = { NULL, 0 },      /* 没查到 */

    /* 量程交叉、下降沿取自两份公开的 CST3530 驱动；方向没有资料，上板滑四角定（调研 08 §3.6） */
    .touch = { .swap_xy = false, .mirror_x = false, .mirror_y = false, .res_crossed = true, .int_rising = false },
};
