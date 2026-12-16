/*
 * pn_ui.h —— 界面对外的全部接口。
 *
 * 除了 pn_ui_update，都要在拿着 LVGL 锁的时候调。LVGL 本身全局只有一份，所以界面也只能有一份：
 * 没 destroy 就再 create 会返回 NULL。
 */
#pragma once
#include "lvgl.h"
#include "pn_model.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pn_ui pn_ui_t;

typedef struct {
    lv_display_t *disp;                              /* 768×1024 */
    void (*intent)(void *u, const pn_intent_t *in);  /* 在 LVGL 任务里调，里面只许投队列 */
    void *u;
    const char *font_dir;                            /* 放 reg.otf、bold.otf、num.otf、icon.ttf 的目录；P4 上是 "F:" */
    bool low_mem;                                    /* 省内存：主页对话只建最近 10 条，不用生僻字后备 */
} pn_ui_cfg_t;

/* 字体打不开时返回 NULL，屏上留一句英文说明（font_dir 可以是 NULL，就是 P4 上没烧字库、字库坏了的情况）。
 * 没有界面，机器照样要能录音、能连手机升级，所以下面几个函数都认 NULL，什么也不做 */
pn_ui_t *pn_ui_create(const pn_ui_cfg_t *cfg);

/* 核心线程调，多频繁都行，**不用拿 LVGL 锁**（拿着也没事，只是白等）。这里只比对版本号、抄一份当前页的数据；
 * 改控件在 LVGL 任务下一轮 lv_timer_handler 里做。不留指向模型的指针 */
void pn_ui_update(pn_ui_t *ui, const pn_model_t *m);

/* 拆之前先让核心别再调 pn_ui_update */
void pn_ui_destroy(pn_ui_t *ui);

/* 生僻字后备字体（GBK 全集，放录音盘上）。path = NULL 摘掉。
 * 把录音盘交给电脑、格式化之前必须先摘：FreeType 一直开着这个文件。返回 false = 打不开，界面照常用 */
bool pn_ui_set_extra_font(pn_ui_t *ui, const char *path);

#ifdef __cplusplus
}
#endif
