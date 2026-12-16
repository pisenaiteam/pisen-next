/*
 * disp_plan.h —— 屏和触摸的上电、下电步骤表，以及 ELV_CTRL 的脉冲波形。
 * 纯 C：顺序和间隔由宿主测试核对，真正动引脚的在 disp_power.c / disp_link.c。
 * 数字出处：调研 08 §3.4（屏规 p12、TPS65632 规 p6、p9–11）、§3.6（触摸）。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    DP_V18_ON = 0, DP_V18_OFF,      /* GPIO11：屏 VDDI、触摸 IO */
    DP_V30_ON, DP_V30_OFF,          /* GPIO14：屏 VCI、触摸 AVDD */
    DP_TP_RST_HI,                   /* GPIO52 放开触摸复位 */
    DP_TP_ON,                       /* 建 I2C、开中断上拉、认芯片、进正常模式。已经开着就什么都不做 */
    DP_TP_OFF,                      /* 复位拉低，I2C 和中断脚都不再带上拉 */
    DP_DSI_ON,                      /* 片内 LDO 通道 3 → 总线进 LP-11 → 申请帧缓冲，还不出视频 */
    DP_DSI_OFF,                     /* 全部拆掉，数据线不再带电 */
    DP_RESX_HI, DP_RESX_LO,         /* GPIO17 屏复位。屏自己跟着开关 AVDD */
    DP_INIT,                        /* 屏参数表里的初始化命令 */
    DP_SLPOUT, DP_SLPIN, DP_DISPON, DP_DISPOFF,
    DP_VIDEO_ON,                    /* DSI 开始送画面 */
    DP_UI_ON, DP_UI_OFF,            /* 图形库接上、放开这块屏 */
    DP_ELV_ON, DP_ELV_OFF,          /* GPIO6：发 27 个脉冲、拉低 */
    DP_ACT_COUNT
} dp_act_t;

typedef struct { dp_act_t act; uint32_t wait_us; } dp_step_t;       /* wait_us：做完这一步至少等多久 */
typedef struct { const dp_step_t *step; uint8_t n; } dp_plan_t;

extern const dp_plan_t dp_rails_on;     /* 两路电源。后面接 dp_probe 或 dp_panel_on */
extern const dp_plan_t dp_probe;        /* 只开触摸，看有没有装屏。只在开机时用 */
extern const dp_plan_t dp_panel_on;
extern const dp_plan_t dp_panel_off;
extern const dp_plan_t dp_abort;        /* 任何一步失败，或者没装屏：从任何状态回到全关 */

typedef struct {
    bool (*act)(void *u, dp_act_t a);   /* 假 = 失败 */
    void (*wait_us)(void *u, uint32_t us);
    void *u;
} dp_ops_t;
/* 有一步失败就停下来返回假，由调用方接着跑 dp_abort。strict = 假时不管成败一直做完（dp_abort 用） */
bool dp_run(const dp_plan_t *p, const dp_ops_t *ops, bool strict);

/* 一个 RMT 符号：电平 0、时长 0、电平 1、时长 1。时长单位 1 µs */
#define DP_SYM(l0, d0, l1, d1) \
    ((uint32_t)(((uint32_t)(d0) & 0x7FFFu) | (((uint32_t)(l0) & 1u) << 15) | (((uint32_t)(d1) & 0x7FFFu) << 16) | (((uint32_t)(l1) & 1u) << 31)))
#define DP_ELV_EDGES    27              /* 27 个上升沿 = ELVSS −2.8 V（TPS65632 规 p10 表 1） */
#define DP_ELV_ON_SYMS  (DP_ELV_EDGES + 2)
extern const uint32_t dp_elv_off_sym;   /* 低 300 µs，规格要 ≥ 200 µs（规 p11 §8.3.5） */
void dp_elv_on_syms(uint32_t out[DP_ELV_ON_SYMS]);
