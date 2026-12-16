/*
 * pn_text.h —— 文字排版。LVGL 自带的换行把全角标点当普通字，「，」「。」会跑到行首，
 * 所以多行文字一律先在这里断好行再交给标签，标签自己不换行。
 */
#pragma once
#include "pn_font.h"

/* ---------- 断行（纯计算，可以单独测） ---------- */
typedef int (*pn_adv_fn)(void *u, uint32_t cp, uint32_t next);
typedef struct { int lines, width; bool cut; } pn_layout_t;

/* 把 s 断成最多 max_lines 行，行间插 '\n'，放不下的末尾加「…」。
 * 规矩：闭合标点不到行首，开口标点不留行尾，英文单词、数字串、时刻、金额不拆。
 * s 可以是被截断过的：末尾半个汉字会丢掉。 */
pn_layout_t pn_text_layout(const char *s, int max_w, int max_lines, pn_adv_fn adv, void *u, char *out, size_t cap);

/* ---------- 标签 ---------- */
lv_obj_t *pn_label(lv_obj_t *parent, pn_type_t t, uint32_t color);

void pn_set(lv_obj_t *label, const char *s);                             /* 一行，不限宽 */
int  pn_set_w(lv_obj_t *label, const char *s, int32_t w, int max_lines); /* 定宽，超出加省略号；返回行数，标签高 = 行数 × 行高 */
int  pn_set_fit(lv_obj_t *label, const char *s, int32_t max_w, int max_lines); /* 同上，但标签收到实际宽度 */
void pn_color(lv_obj_t *label, uint32_t color);

int32_t pn_text_w(pn_type_t t, const char *s);                           /* 一行有多宽，物理像素 */
int32_t pn_label_h(lv_obj_t *label, int lines);
