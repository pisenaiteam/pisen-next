/*
 * pn_font.h —— 字体。四个文件（常规、粗、细数字、图标）各开一次，任意字号现画。
 * 一条后备链保证不出方框：粗 → 常规 → 图标 → 生僻字（可选）→ 兜底。
 * 兜底：表情和变体符号不占位，别的缺字画「〓」。生僻字那一套里的字一律占一整格。
 */
#pragma once
#include "pn_theme.h"

typedef enum { PN_FACE_REG = 0, PN_FACE_BOLD, PN_FACE_NUM, PN_FACE_ICON, PN_FACE_COUNT } pn_face_t;

bool pn_font_init(const char *dir);
void pn_font_deinit(void);
bool pn_font_set_extra(const char *path);   /* NULL = 摘掉 */

const lv_font_t *pn_font(pn_type_t t);      /* 按字样取 */
const lv_font_t *pn_icon_font(int size_lp); /* 图标：行高 = 字号，正好一个方块 */
int32_t pn_type_lh(pn_type_t t);            /* 行高，物理像素 */

/* 图标编号 → 图标字体里的码位 */
#define PN_ICON_CP(ic) (0xE000u + (uint32_t)(ic))
