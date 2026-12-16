/*
 * stage.h —— 电脑上跑界面用的台子：假显示器、假手指、假时钟。截图工具和宿主测试共用。
 * 时间是自己拨的，一步 4 毫秒，所以每次跑出来都一样，也不用真等动画。手指坐标是逻辑像素。
 */
#pragma once
#include "pn_ui.h"

#define STAGE_W 768
#define STAGE_H 1024
extern uint16_t stage_fb[STAGE_W * STAGE_H];   /* 现在屏上的样子 */

lv_display_t *stage_init(void);                /* lv_init、建显示器和触摸设备。只调一次 */
void stage_run(int ms);                        /* 让界面跑这么久 */
void stage_press(int x, int y);
void stage_move(int x, int y);                 /* 从现在的位置匀速走过去，用 120 毫秒 */
void stage_release(void);
void stage_tap(int x, int y);
size_t stage_heap(void);                       /* 现在一共占着多少堆 */

/* 一份像样的默认数据：14:05、82% 电、连着手机、停在主页 */
void stage_model(pn_model_t *m);
/* 把所有 rev 拨成同一个新值，等于告诉界面「全变了」 */
void stage_bump(pn_model_t *m, uint32_t rev);
