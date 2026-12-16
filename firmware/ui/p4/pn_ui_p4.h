/*
 * pn_ui_p4.h —— P4 上的字库：把 assets 分区里的四个字体文件变成图形库能打开的「F:」盘。
 */
#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 图形库起来以后、pn_ui_create() 之前调一次，拿着图形库的锁。返回值就是 pn_ui_cfg_t.font_dir。
 * 会把整包读一遍核对校验和（字库只有一份，升级到一半断电就是坏的）。分区是空的、坏的，返回 NULL；
 * 这时照样调 pn_ui_create(NULL 目录)，屏上会留一句英文说明 */
const char *pn_ui_fonts_mount(void);

/* 升级字库之前调：整包抄进 PSRAM（2.4 MB），之后分区随便擦写，界面照常用旧字库，重启才换成新的。
 * 要读 2.4 MB 闪存，放后台线程里调，不用拿锁。返回假 = PSRAM 不够，这次别升级字库 */
bool pn_ui_fonts_pin(void);

#ifdef __cplusplus
}
#endif
