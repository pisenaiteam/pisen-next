/* 还没画的页面先用它占位：黑底中间一行名字。画的时候把整个文件换掉。 */
#pragma once
#include "pn_ui_int.h"

#define PN_STUB(sym, title, fl, ...) \
    static void sym##_create(pn_view_t *v) { lv_obj_t *l = pn_label(v->root, PN_T_T2_B, PN_C_T3); pn_set(l, title); pn_mid(l, PN_W / 2, PN_H / 2, 0); } \
    static void sym##_update(pn_view_t *v, uint32_t why) { (void)v; (void)why; } \
    const pn_view_def_t sym = { #sym, (fl), 0, __VA_ARGS__, sym##_create, sym##_update, NULL, NULL }
