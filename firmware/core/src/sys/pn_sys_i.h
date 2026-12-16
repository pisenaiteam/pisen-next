/*
 * pn_sys_i.h —— sys/ 里几个文件之间互相要看的。别的目录不许包含。
 */
#pragma once
#include "../pn_internal.h"

/* ---------- 电量门限（百分比）。出处：docs/03 O02、调研 01 §8.7。「回差」防止电量在门限上下跳时反复提醒，待样机定 ---------- */
#define PN_BATT_LOW        15      /* 提醒一次，state.low 变真 */
#define PN_BATT_CRIT       5       /* 只保录音 */
#define PN_BATT_DEAD       3       /* 存好后关机 */
#define PN_BATT_BACK       3       /* 回差：往上多回这么多才算缓过来 */

/* ---------- pn_power.c ---------- */
bool pn_hot(pn_core_t *c);                 /* 太热，还没凉下来 */
int  pn_batt_mv(pn_core_t *c);             /* 0 = 没测到 */
int  pn_batt_temp(pn_core_t *c);           /* ℃；0 = 不知道（平台就是这么报的） */
bool pn_ending(pn_core_t *c);              /* 已经在关机或重启，别再开新的事 */

/* ---------- pn_state.c ---------- */
uint8_t pn_ancs_now(pn_core_t *c);         /* pn_ancs_st_t */

/* ---------- pn_settings_page.c ---------- */
void pn_settings_fill(pn_core_t *c, pn_list_vm_t *l, pn_page_t page);

/* 往列表里加一行，返回它接着填。满了返回最后一行（不会越界，只是少一行） */
pn_row_vm_t *pn_row_add(pn_row_vm_t *rows, uint8_t *n, int cap, uint8_t kind, uint8_t icon, const char *id, int arg, const char *title);
