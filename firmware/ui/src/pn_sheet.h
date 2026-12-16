/*
 * pn_sheet.h —— 主页三档面板的算术（调研 01 §1.4.4、§2.8，原型 v4.js:193-223、engine.js:336-378）。
 * st 是面板上沿（物理像素）：0 = 展开，mid = 平时（看内容多高），PN_SHEET_ST_MIN = 收起。
 */
#pragma once
#include "pn_theme.h"

#define PN_SHEET_ST_MIN DP(484)    /* 原型 444，屏高了 40 */
#define PN_SHEET_BOT    DP(92)     /* 平时面板底边离屏底：菜单栏上面 */

int32_t pn_sheet_mid(int32_t now_h);                         /* 按眼前这一件的高度算平时档的上沿 */
void pn_sheet_pq(int32_t st, int32_t mid, int *p, int *q);   /* 收起进度、展开进度，千分比 */
int32_t pn_sheet_follow(int32_t st0, int32_t dy);            /* 跟手，拖出界按 0.3 阻尼 */
pn_sheet_t pn_sheet_target(pn_sheet_t from, int dy);         /* 松手吸到哪一档。dy 逻辑像素 */
