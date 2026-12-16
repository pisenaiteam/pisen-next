/*
 * bl_off.h —— 收尾的步骤表（纯逻辑）：关机、重启、深睡、进下载模式共用前半段。
 * 次序和等待出自调研 08 §1.4（关机时间线）、§3.20（进下载模式要先锁住四只脚）。
 */
#pragma once
#include "pn_types.h"

typedef enum { BL_END_OFF = 0, BL_END_REBOOT, BL_END_DEEP, BL_END_DOWNLOAD, BL_END_COUNT } bl_end_t;

typedef enum {
    BL_DO_SCREEN = 0,    /* 关屏（显示组挂的钩子，约 120 ms） */
    BL_DO_AUDIO,         /* 停声音、关功放 */
    BL_DO_SD,            /* 停写、卸载、释放槽 */
    BL_DO_SD_POWER,      /* SD 六根线改成无上下拉输入，再断电。先断电会从数据线倒灌 */
    BL_DO_NVS,           /* 留一笔「是我自己要关的」 */
    BL_DO_KILL,          /* GPIO8 拉高，不返回。拉高以后撤不回来（Q6 栅极上的 1 µF 要 0.5 s 以上才放完） */
    BL_DO_AI_KEY,        /* 等侧边键松开：按着时 BOOT_N 是低的，这时复位会进 ROM 下载模式 */
    BL_DO_RESTART,
    BL_DO_LOCK_PINS,     /* GPIO6/8/10/11 输出低并锁住：ROM 下载模式会给它们开上拉 */
    BL_DO_FORCE_DL,      /* 置「强制下载」位，软件复位 */
    BL_DO_SLEEP,         /* 交回给睡眠那一段 */
} bl_do_t;

typedef struct { bl_do_t what; uint16_t wait_ms; } bl_step_t;    /* wait_ms：这一步做完再等多久 */

#define BL_OFF_BUDGET_MS    2000     /* 目标；手一直按着左键时 6 s 就被硬件断电了（调研 08 §3.1） */
#define BL_OFF_HARD_MS      4000     /* 到点不管做到哪一步，直接断电 */
#define BL_KILL_WAIT_MS     500      /* 正常 8–21 ms 就掉电；过了还活着 = 关机电路坏了，或 PWR_EN 被工装夹住 */
#define BL_SD_DRAIN_MS      150      /* 旧规则 SHUTDOWN_SD_WAIT_MS */
#define BL_AI_KEY_WAIT_MS   10000    /* 一直不松手就改成关机，别卡在半路 */

const bl_step_t *bl_end_steps(bl_end_t end, int *n);
