/* 按钮、一排两颗、条件胶囊 */
#include "../pn_widgets.h"

static const struct { uint32_t bg, fg; } K[] = {
    [PN_BTN_MAIN]       = { PN_C_T1, PN_C_BLACK },
    [PN_BTN_SUB]        = { PN_C_C2, PN_C_T1 },
    [PN_BTN_OV]         = { PN_C_C3, PN_C_T1 },
    [PN_BTN_LIGHT_MAIN] = { PN_C_LIGHT_T, PN_C_WHITE },
    [PN_BTN_LIGHT_SUB]  = { PN_C_LIGHT_2, PN_C_LIGHT_T },
};

/* 按钮里固定两个孩子：0 图标（没有就藏着）、1 字。用弹性排版居中 */
lv_obj_t *pn_btn(lv_obj_t *parent, pn_btn_kind_t kind, pn_type_t type)
{
    lv_obj_t *b = pn_fill(parent, K[kind].bg, 0);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, DP(10), 0);
    lv_obj_t *ic = pn_icon(b, 0, 21, K[kind].fg);
    lv_obj_set_hidden(ic, true);
    pn_label(b, type, K[kind].fg);
    lv_obj_set_user_data(b, (void *)(uintptr_t)K[kind].fg);
    return b;
}

void pn_btn_set(lv_obj_t *b, const pn_btn_vm_t *vm, uint8_t icon)
{
    lv_obj_t *ic = lv_obj_get_child(b, 0), *l = lv_obj_get_child(b, 1);
    uint32_t fg = vm->danger ? PN_C_DANGER : (uint32_t)(uintptr_t)lv_obj_get_user_data(b);
    pn_set(l, vm->label);
    pn_color(l, fg);
    pn_color(ic, fg);
    pn_icon_set(ic, icon);
    pn_show(ic, icon != 0);
    lv_obj_set_style_opa(b, vm->on ? LV_OPA_COVER : 102, 0);
    lv_obj_set_clickable(b, vm->on);
}

static int32_t btn_content(lv_obj_t *b)
{
    lv_obj_t *ic = lv_obj_get_child(b, 0), *l = lv_obj_get_child(b, 1);
    lv_point_t sz;
    lv_text_get_size(&sz, lv_label_get_text(l), lv_obj_get_style_text_font(l, 0), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return sz.x + (lv_obj_is_hidden(ic) ? 0 : DP(31));
}

int pn_btn_w(lv_obj_t *b) { return LP(btn_content(b) + 1); }

void pn_btns_make(pn_btns_t *b, lv_obj_t *parent, pn_btn_kind_t yes, pn_btn_kind_t no, pn_type_t type)
{
    b->yes = pn_btn(parent, yes, type);
    b->no = pn_btn(parent, no, type);
}

int pn_btns_set(pn_btns_t *b, const pn_btn_vm_t *yes, const pn_btn_vm_t *no, int x, int y, int w, int h, int pad, int gap)
{
    bool hy = yes && yes->label[0], hn = no && no->label[0];
    pn_show(b->yes, hy);
    pn_show(b->no, hn);
    int32_t W = DP(w), nw = 0;
    if (hn) {
        pn_btn_set(b->no, no, 0);
        nw = hy ? LV_MIN(btn_content(b->no) + 2 * DP(pad), W * 3 / 5) : W;      /* 次钮再长也给主钮留四成 */
        lv_obj_set_pos(b->no, DP(x) + W - nw, DP(y));
        lv_obj_set_size(b->no, nw, DP(h));
    }
    if (hy) {
        pn_btn_set(b->yes, yes, 0);
        lv_obj_set_pos(b->yes, DP(x), DP(y));
        lv_obj_set_size(b->yes, W - (hn ? nw + DP(gap) : 0), DP(h));
    }
    return hy || hn ? h : 0;
}

/* ---------- 条件胶囊 ---------- */

static const struct { uint32_t bg, fg, sbg, sfg; uint8_t pad, gap; } CK[] = {
    [PN_CHIP_OV]    = { PN_C_C3, PN_C_T1, PN_C_T1, PN_C_BLACK, 14, 8 },
    [PN_CHIP_LIGHT] = { PN_C_LIGHT_2, PN_C_LIGHT_T, PN_C_LIGHT_T, PN_C_WHITE, 14, 6 },
    [PN_CHIP_PAGE]  = { PN_C_C1, PN_C_T2, PN_C_T1, PN_C_BLACK, 16, 8 },
};

void pn_chips_make(pn_chips_t *c, lv_obj_t *parent, pn_chip_kind_t kind, int h)
{
    lv_memzero(c, sizeof *c);
    c->kind = (uint8_t)kind;
    c->h = h;
    c->intent = PN_IN_CHIP;
    c->row = pn_box(parent);
    lv_obj_set_scrollable(c->row, true);
    lv_obj_set_clickable(c->row, true);
    lv_obj_set_scroll_dir(c->row, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(c->row, LV_SCROLLBAR_MODE_OFF);
    /* 胶囊比 60 矮，手指落点上下各放宽一点 */
    lv_obj_set_ext_click_area(c->row, DP(PN_TOUCH_MIN - h) / 2);
}

int pn_chips_set(pn_chips_t *c, const pn_chip_vm_t *vm, int n, int x, int y, int w)
{
    if (n > (int)PN_ARRAY_LEN(c->c)) n = PN_ARRAY_LEN(c->c);
    pn_show(c->row, n > 0);
    if (n <= 0) return 0;
    pn_at(c->row, x, y, w, c->h);
    int32_t cx = 0;
    for (int i = 0; i < (int)PN_ARRAY_LEN(c->c); i++) {
        if (i >= n) { if (c->c[i]) pn_show(c->c[i], false); continue; }
        if (!c->c[i]) {
            c->c[i] = pn_fill(c->row, CK[c->kind].bg, 0);
            lv_obj_set_style_radius(c->c[i], LV_RADIUS_CIRCLE, 0);
            lv_obj_center(pn_label(c->c[i], PN_T_SUB, CK[c->kind].fg));
            lv_obj_set_ext_click_area(c->c[i], DP(PN_TOUCH_MIN - c->h) / 2);
        }
        lv_obj_t *l = lv_obj_get_child(c->c[i], 0);
        lv_obj_set_style_text_font(l, pn_font(vm[i].sel ? PN_T_SUB_B : PN_T_SUB), 0);
        pn_set(l, vm[i].label);
        pn_color(l, vm[i].sel ? CK[c->kind].sfg : CK[c->kind].fg);
        pn_bg(c->c[i], vm[i].sel ? CK[c->kind].sbg : CK[c->kind].bg);
        pn_on_tap(c->c[i], c->intent, i, NULL);
        pn_show(c->c[i], true);
        int32_t cw = pn_text_w(vm[i].sel ? PN_T_SUB_B : PN_T_SUB, vm[i].label) + 2 * DP(CK[c->kind].pad);
        lv_obj_set_pos(c->c[i], cx, 0);
        lv_obj_set_size(c->c[i], cw, DP(c->h));
        cx += cw + DP(CK[c->kind].gap);
    }
    return c->h;
}
