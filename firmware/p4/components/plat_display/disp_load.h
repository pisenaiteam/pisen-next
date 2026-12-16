/*
 * disp_load.h —— 屏耗电估算和该压到多少亮度。纯 C。
 *
 * 规则：屏功率按帧估（平均点亮比例 × 亮度），超过当前档的上限就整体压亮度，全白最亮任何时候都不许
 * （旧规则 FW-SCR-PWR-CAP，V3 仍成立：调研 08 §5、调研 09 的规则表第 40 条）。
 * 不压会怎样：电池供电时屏高亮叠上无线和喇叭，主轨会掉，整机直接关机（调研 08 §1.5）。
 * 比例关系是估的，样机量过再改。
 */
#pragma once
#include <stdint.h>

#define DISP_FULL_MW 1382               /* 全白最亮，典型值（屏规 p8） */

/* 整帧的平均点亮比例，千分之几。每 8 列、16 行取一点；光强按码值的平方算（伽马 2.2 的近似） */
static inline uint32_t disp_lit(const uint16_t *fb, int w, int h)
{
    uint64_t sum = 0;
    uint32_t n = 0;
    for (int y = 8; y < h; y += 16)
        for (int x = 4; x < w; x += 8, n++) {
            uint32_t p = fb[y * w + x], r = (p >> 11) * 2, g = (p >> 5) & 63, b = (p & 31) * 2;
            sum += r * r + g * g + b * b;
        }
    return (uint32_t)(sum * 1000 / ((uint64_t)n * (62 * 62 + 63 * 63 + 62 * 62)));
}

static inline uint32_t disp_mw(uint32_t lit, uint32_t pct) { return DISP_FULL_MW * lit * pct / 100000; }

/* 想要 want，上限 cap_mw，最多能给多少。真要亮就至少给 1 */
static inline uint8_t disp_cap_pct(uint32_t lit, uint32_t cap_mw, uint8_t want)
{
    uint32_t full = DISP_FULL_MW * lit / 1000;
    if (full * want <= cap_mw * 100) return want;
    uint32_t p = cap_mw * 100 / full;
    return p ? (uint8_t)p : 1;
}
