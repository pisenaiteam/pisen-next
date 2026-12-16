/*
 * panel_profile.h —— 屏参数表的结构，和「还缺什么」的判断。纯 C，宿主测试也编。
 * 这块屏的数在 panel_dxq325101.c，只有那一个文件要改。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t cmd;
    uint8_t n;                      /* 参数字节数 */
    uint16_t wait_ms;               /* 发完等多久 */
    const uint8_t *data;
} panel_cmd_t;

/* cmds 为空 = 没有资料；cmds 非空而 n = 0 = 屏厂书面确认过不用发 */
typedef struct { const panel_cmd_t *cmds; uint16_t n; } panel_seq_t;

typedef enum { PANEL_FMT_UNKNOWN = 0, PANEL_FMT_RGB565, PANEL_FMT_RGB888 } panel_fmt_t;

typedef struct {
    const char *name;

    /* 链路和时序。数字 0 = 没有资料 */
    uint16_t hres, vres;
    uint8_t lanes;
    uint16_t lane_mbps;             /* 每条数据线 */
    bool nonburst_sync_pulses;      /* SSD_MODE(0,1) */
    uint16_t hsa, hbp, hfp;         /* 单位：像素 */
    uint16_t vsa, vbp, vfp;         /* 单位：行 */
    uint16_t refresh_dhz;           /* 0.1 Hz。像素时钟由它和时序算出来，不另外填 */
    panel_fmt_t link_fmt;           /* DSI 线上的格式。帧缓冲固定 RGB565（docs/01 D6） */

    /* 命令 */
    panel_seq_t init;               /* 退出睡眠之前发的全部命令，不补发未经确认的 3Ah */
    uint8_t cmd_slpout, cmd_slpin, cmd_dispon, cmd_dispoff;
    uint8_t cmd_bright;
    uint8_t bright_bytes;           /* 1 或 2（两字节时高位在前） */
    uint16_t bright_max;
    panel_seq_t aod_on, aod_off;    /* 没有资料时常显只降亮度，不算缺项 */

    /* 触摸的方向也要等资料，或者上板滑四角定 */
    struct {
        bool swap_xy, mirror_x, mirror_y;
        bool res_crossed;           /* 芯片报的 res_x 是 y 方向的量程 */
        bool int_rising;            /* 中断看上升沿 */
    } touch;
} panel_profile_t;

extern const panel_profile_t panel_dxq325101;

/* 缺几项；buf 里写出名字，用顿号隔开。0 = 可以上电 */
int panel_missing(const panel_profile_t *p, char *buf, size_t n);
static inline bool panel_ready(const panel_profile_t *p) { return panel_missing(p, NULL, 0) == 0; }

uint32_t panel_pclk_khz(const panel_profile_t *p);
uint32_t panel_lane_min_mbps(const panel_profile_t *p);     /* 装得下这个像素时钟最少要多少 */
/* 百分比 → 亮度命令的参数。返回字节数 */
uint8_t panel_bright(const panel_profile_t *p, uint8_t pct, uint8_t out[2]);
