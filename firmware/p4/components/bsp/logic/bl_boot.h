/*
 * bl_boot.h —— 开机判定的纯逻辑（不碰 IDF，宿主测试直接编）。
 *
 * V3 按一下左键主轨就自己保持住，够不够久由固件判；不够就自己关机
 * （开关机电路设计.md L80，调研 08 §3.1）。
 */
#pragma once
#include "pn_types.h"
#include "pn_event.h"

/* 开机手势：按住左键满 2.2 s（docs/01 D14）。换手势只改这两个数。
 * 改成两颗键一起按时，还要补「两颗先后差 ≤ 500 ms」那条（调研 08 §3.1），现在没做。 */
#define BL_HOLD_MASK        (1u << PN_KEY_LEFT)
#define BL_HOLD_US          2200000
#define BL_RELEASE_US       20000      /* 连续松开多久算真松手；和按键去抖同一个数 */

/* 低于它又没插电就不开机、直接断电。旧规则 FW-BOOT-BAT：3.45 V 以下约剩 3%，
 * 起机浪涌在 3.45 V 才有余量。冷机再加 BL_COLD_SHIFT_MV（FW-COLD）。按旧板算的，V3 没重算 */
#define BL_BOOT_MIN_MV      3450

typedef enum { BL_GATE_WAIT = 0, BL_GATE_PASS, BL_GATE_OFF } bl_gate_t;
typedef struct { int64_t up_since_us; } bl_gate_ctx_t;   /* 0 = 现在没松开 */

/* 要不要判：只有主轨真的从没电到有电才判；没写过「已出厂」的板子不判（首板、烧录后、自动化测试没人按键） */
bool bl_gate_needed(pn_boot_why_t why, bool shipped);

/* 每 ≤ 5 ms 喂一次。down_mask 第 n 位 = 第 n 颗键按着；since_power_us 从芯片上电起算 */
bl_gate_t bl_gate_step(bl_gate_ctx_t *g, uint32_t down_mask, int64_t since_power_us);

/* 电量太低、直接断电。bat_mv 低于 BL_RUN_MIN_MV = 没读对，不许因此关机。
 * 只认「刚上电」和「深睡醒来」：别的复位之前负载可能很重，分压点 100 nF（τ ≈ 67 ms）还没跟上来，读数偏低 */
bool bl_lowbat_stop(pn_boot_why_t why, bool ext, int bat_mv, bool cold);
