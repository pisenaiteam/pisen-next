/* 每一页都可能出现的东西：菜单栏、录音条、按住圆环、撤销条、弹层卡 */
#include "../pn_ui_int.h"
#include <string.h>

/* ---------- 菜单栏 ---------- */

const pn_page_t PN_TABS[4] = { PN_PG_INBOX, PN_PG_HOME, PN_PG_AGENDA, PN_PG_RECORDS };
static const uint8_t TAB_IC[4] = { PN_IC_MSG, PN_IC_HOME, PN_IC_CHECK, PN_IC_DOC };
static const char *const TAB_TX[4] = { "消息", "主页", "我的", "记录" };

void pn_tabbar_make(pn_tabbar_t *t, lv_obj_t *parent)
{
    t->fade = pn_box(parent);
    pn_at(t->fade, 0, PN_H - 120, PN_W, 120);
    lv_obj_set_style_bg_color(t->fade, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_color(t->fade, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_dir(t->fade, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(t->fade, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_main_opa(t->fade, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_grad_opa(t->fade, LV_OPA_COVER, 0);

    t->box = pn_fill(parent, PN_C_C2, 31);
    /* 整条吃掉触摸：点在两格中间不会漏到下面的列表行上 */
    lv_obj_set_clickable(t->box, true);
    lv_obj_set_y(t->box, DP(PN_H - PN_TABBAR_B - PN_TABBAR_H));
    for (int i = 0; i < 4; i++) {
        lv_obj_t *c = pn_fill(t->box, PN_C_C2, 26);
        t->ic[i] = pn_icon(c, TAB_IC[i], 23, PN_C_T2);
        t->text[i] = pn_label(c, PN_T_CAP_B, PN_C_T1);
        pn_set(t->text[i], TAB_TX[i]);
        pn_on_tap(c, PN_IN_TAB, 100 + (int32_t)PN_TABS[i], NULL);
    }
    t->badge = pn_fill(t->box, PN_C_A, 12);
    t->num = pn_label(t->badge, PN_T_CAP_B, PN_C_WHITE);
    lv_obj_center(t->num);
    t->sel = -1;
}

void pn_tabbar_set(pn_tabbar_t *t, pn_page_t page, int badge, bool fade)
{
    int sel = -1;
    for (int i = 0; i < 4; i++) if (PN_TABS[i] == page) sel = i;
    pn_show(t->fade, fade);
    if (sel != t->sel) {
        t->sel = sel;
        int32_t x = DP(5);
        for (int i = 0; i < 4; i++) {
            lv_obj_t *c = lv_obj_get_parent(t->ic[i]);
            bool on = i == sel;
            /* 没选中的格子只有图标；选中的多一个名字 */
            int32_t w = on ? DP(17 + 23 + 8 + 17) + pn_text_w(PN_T_CAP_B, TAB_TX[i]) : DP(60);
            lv_obj_set_pos(c, x, DP(5));
            lv_obj_set_size(c, w, DP(52));
            pn_bg(c, on ? PN_C_TAB_ON : PN_C_C2);
            pn_color(t->ic[i], on ? PN_C_T1 : PN_C_T2);
            lv_obj_set_pos(t->ic[i], on ? DP(17) : (w - DP(23)) / 2, DP(52 - 23) / 2);
            pn_show(t->text[i], on);
            pn_mid(t->text[i], 17 + 23 + 8, 26, -1);
            x += w + DP(2);
        }
        int32_t w = x - DP(2) + DP(5);
        lv_obj_set_size(t->box, w, DP(PN_TABBAR_H));
        lv_obj_set_x(t->box, (DP(PN_W) - w) / 2);
    }
    /* 角标只挂在没选中的「消息」上 */
    bool show = badge > 0 && sel != 0;
    pn_show(t->badge, show);
    if (show) {
        char s[4];
        lv_snprintf(s, sizeof s, badge > 99 ? "99" : "%d", badge);
        pn_set(t->num, s);
        lv_obj_set_size(t->badge, LV_MAX(DP(24), pn_text_w(PN_T_CAP_B, s) + DP(12)), DP(24));
        pn_pos(t->badge, 5 + 30 + 3, 5 + 4);
    }
}

/* ---------- 录音条、通话条 ---------- */

void pn_banner_make(pn_banner_t *b, lv_obj_t *parent)
{
    b->box = pn_fill(parent, PN_C_REC_BG, 21);
    b->dot = pn_dot(b->box, 12, PN_C_A, true);
    b->icon = pn_icon(b->box, PN_IC_PHONE, 20, PN_C_OK);
    b->text = pn_label(b->box, PN_T_CAP_B, PN_C_A);
    pn_mid(b->text, 38, 21, -1);
    pn_pos(b->dot, 16, 15);
    pn_pos(b->icon, 13, 11);
    pn_show(b->box, false);
}

void pn_banner_set(pn_banner_t *b, const pn_sys_vm_t *s, bool show)
{
    show = show && (s->recording || s->in_call);
    bool call = s->in_call;                    /* 两件事同时在：先给电话，录音在底下照常走 */
    pn_show(b->box, show);
    if (!show) return;
    char t[40];
    lv_snprintf(t, sizeof t, "%s %s", call ? "通话中" : "录音中", call ? s->call_clock : s->rec_clock);
    pn_set(b->text, t);
    pn_color(b->text, call ? PN_C_OK : PN_C_A);
    pn_bg(b->box, call ? PN_C_OK_BG : PN_C_REC_BG);
    pn_show(b->dot, !call);
    pn_show(b->icon, call);
    int32_t w = pn_text_w(PN_T_CAP_B, t) + DP(38 + 18);
    lv_obj_set_size(b->box, w, DP(42));
    lv_obj_set_pos(b->box, (DP(PN_W) - w) / 2, DP(12));
    lv_obj_set_ext_click_area(b->box, DP(9));
    pn_on_tap(b->box, PN_IN_GO, call ? PN_PG_CALL : PN_PG_REC, NULL);
}

/* ---------- 按住圆环 ---------- */

void pn_holdfx_make(pn_holdfx_t *h, lv_obj_t *parent)
{
    h->box = pn_box(parent);
    pn_at(h->box, 0, PN_H - 300, PN_W, 300);
    lv_obj_set_style_bg_color(h->box, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_color(h->box, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_dir(h->box, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(h->box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_main_opa(h->box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_grad_opa(h->box, 240, 0);
    lv_obj_set_style_bg_grad_stop(h->box, 140, 0);    /* 底下 45% 都是最黑的 */
    h->arc = pn_arc(h->box, 96, 11, PN_C_A, PN_C_HOLD_BG);
    pn_pos(h->arc, 30, 300 - 34 - 96);
    h->text = pn_label(h->box, PN_T_BODY_B, PN_C_T1);
    h->sub = pn_label(h->box, PN_T_CAP, PN_C_T2);
    pn_show(h->box, false);
}

void pn_holdfx_set(pn_holdfx_t *h, const pn_hold_vm_t *vm)
{
    bool on = vm->kind != PN_HOLD_NONE;
    if (on && lv_obj_is_hidden(h->box)) pn_enter(h->box, 0, 0, 200, 0);
    pn_show(h->box, on);
    if (!on) return;
    bool grey = vm->kind == PN_HOLD_CANCEL || vm->kind == PN_HOLD_BLOCKED;
    uint32_t c = grey ? PN_C_HOLD_CAN : vm->kind == PN_HOLD_RESET ? PN_C_HOLD_PW : PN_C_A;
    if (h->kind != vm->kind) {
        h->kind = vm->kind;
        lv_obj_set_style_arc_color(h->arc, pn_c(c), LV_PART_INDICATOR);
        pn_color(h->text, grey ? PN_C_T2 : PN_C_T1);
    }
    pn_arc_set(h->arc, vm->permille);
    pn_set_w(h->text, vm->text, DP(PN_W - 142 - PN_MARGIN), 1);
    pn_set_w(h->sub, vm->sub, DP(PN_W - 142 - PN_MARGIN), 1);
    pn_show(h->sub, vm->sub[0] != 0);
    int cy = 300 - 34 - 48;
    pn_mid(h->text, 142, vm->sub[0] ? cy - 12 : cy, -1);
    pn_mid(h->sub, 142, cy + 17, -1);
}

/* ---------- 撤销条 ---------- */

void pn_undo_make(pn_undo_t *u, lv_obj_t *parent, int y)
{
    u->box = pn_fill(parent, PN_C_C2, 26);
    pn_at(u->box, PN_LIST_X, y, PN_ROW_W, 52);
    u->text = pn_label(u->box, PN_T_CAP, PN_C_T2);
    u->btn = pn_label(u->box, PN_T_SUB_B, PN_C_T1);
    pn_set(u->btn, "撤销");
    pn_mid(u->btn, PN_ROW_W - 20, 25, 1);
    u->line = pn_line_timer(u->box, PN_ROW_W - 52, PN_C_T3);
    pn_pos(u->line, 26, 47);
    pn_on_tap(u->box, PN_IN_UNDO, 0, NULL);
    pn_show(u->box, false);
}

void pn_undo_set(pn_undo_t *u, const char *text, int permille)
{
    bool on = text[0] != 0;
    if (on && lv_obj_is_hidden(u->box)) pn_enter(u->box, 0, 14, PN_MS_FADE, 0);
    pn_show(u->box, on);
    if (!on) return;
    pn_set_w(u->text, text, DP(PN_ROW_W - 20 - 20 - 40 - 12), 1);
    pn_mid(u->text, 20, 25, -1);
    pn_line_timer_set(u->line, permille);
}

/* ---------- 弹层卡 ---------- */

lv_obj_t *pn_ovcard(lv_obj_t *root, int inset, int r)
{
    lv_obj_t *c = pn_fill(root, PN_C_C2, r);
    lv_obj_set_x(c, DP(inset));
    lv_obj_set_width(c, DP(PN_W - 2 * inset));
    lv_obj_set_clickable(c, true);     /* 点在卡的空白处别漏到遮罩上，那等于关掉 */
    /* 弹层卡顶上有一条小横杠，底部面板没有（原型 v4.css:530） */
    if (inset == PN_CARD_INSET) pn_at(pn_fill(c, PN_C_CK, 2), (PN_W - 2 * inset - 36) / 2, 9, 36, 4);
    return c;
}

void pn_ovcard_fit(lv_obj_t *card, int inset, int h)
{
    lv_obj_set_height(card, DP(h));
    lv_obj_set_y(card, DP(PN_H - inset - h));
}
