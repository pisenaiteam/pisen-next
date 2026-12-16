/*
 * bl_keys.h —— 三颗键的去抖（纯逻辑）。
 * 用法：有边沿中断就把任务叫醒，每 ≤ 5 ms 喂一次 bl_keys_step()，直到 bl_keys_settled() 为真再去睡。
 */
#pragma once
#include "pn_types.h"

#define BL_KEY_SAMPLE_MS    5      /* 采样周期上限；旧规则 FW-KEY-DEBOUNCE */
#define BL_KEY_STABLE_MS    20     /* 连续一致这么久才算数；同上。按键规格书没给弹跳时间 */
#define BL_KEY_ARM_MS       50     /* 开机后这颗键要先松开这么久才开始认，免得开机那一下被当成按键（FW-KEY-BOOT-RELEASE） */

typedef struct {
    bool    down;                  /* 已经确认的状态 */
    bool    cand;                  /* 正在确认的状态；和 down 相等 = 没有待定的变化 */
    bool    mute;                  /* 刚开机，还没见它松开过：不出事件。一颗键卡死不连累另外两颗 */
    int64_t since_ms;
} bl_deb_t;

typedef struct { bl_deb_t k[PN_KEY_COUNT]; } bl_keys_t;
typedef struct { pn_key_t key; bool down; int64_t t_ms; } bl_key_ev_t;

void bl_keys_init(bl_keys_t *s);

/* down_mask 第 n 位 = 第 n 颗键此刻是低电平。返回出了几条事件；t_ms 是变化开始的那一刻，不是确认完的时刻 */
int  bl_keys_step(bl_keys_t *s, uint8_t down_mask, int64_t now_ms, bl_key_ev_t out[PN_KEY_COUNT]);

/* 没有正在确认的变化，可以停采样等下一次边沿 */
bool bl_keys_settled(const bl_keys_t *s, uint8_t down_mask);

bool bl_keys_down(const bl_keys_t *s, pn_key_t k);
