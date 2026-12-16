/* pl_sleep.h —— 现在该不该睡、睡多深、定时器设多久（纯逻辑）。级别和条件出自 docs/01 §4.1 */
#pragma once
#include "pn_types.h"

#define PL_QUIET_MS        2000              /* 没人拦着以后再等这么久；自己定的，防止刚熄屏就来回睡醒 */
#define PL_DEEP_AFTER_MS   (30 * 60000)
#define PL_DEEP_PCT        15
#define PL_BATT_CHECK_MS   (60 * 60000)      /* 睡着时多久醒一次量电池；自己定的 */
#define PL_DEEP_BOOT_MS    1500              /* 深睡醒来等于重启，到能用要约 1.2 s（docs/01 的目标值），闹钟要早叫 */

/* 谁拦着 */
enum { PL_BUSY_SCREEN = 1, PL_BUSY_USB = 2, PL_BUSY_BOARD = 4, PL_BUSY_LINK = 8 };

typedef struct {
    pn_sleep_t allow;        /* 核心允许的最深一级 */
    bool     light_on, deep_on;
    uint32_t busy;           /* PL_BUSY_xxx */
    int64_t  quiet_ms;       /* 已经多久没人拦 */
    int64_t  dark_ms;        /* 已经熄屏多久，轻睡的时间也算 */
    bool     ext;            /* 插着电 */
    uint8_t  pct;
} pl_sleep_in_t;

pn_sleep_t pl_sleep_pick(const pl_sleep_in_t *in);
uint32_t   pl_sleep_timer_ms(const pl_sleep_in_t *in, pn_sleep_t level);
