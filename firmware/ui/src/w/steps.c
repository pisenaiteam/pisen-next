/* 步骤条、状态条 */
#include "../pn_widgets.h"

void pn_steps_make(pn_steps_t *s, lv_obj_t *parent)
{
    s->box = pn_box(parent);
    /* 先建连线再建圈，圈才压得住线头 */
    for (int i = 0; i < PN_MAX_STEPS; i++) s->s[i].line = pn_fill(s->box, PN_C_LN, 0);
    for (int i = 0; i < PN_MAX_STEPS; i++) {
        lv_obj_t *r = pn_box(s->box);
        lv_obj_set_size(r, DP(26), DP(26));
        lv_obj_set_style_radius(r, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(r, DP(2), 0);
        s->s[i].ring = r;
        s->s[i].mark = pn_icon(r, PN_IC_CHECK, 16, PN_C_BLACK);
        lv_obj_center(s->s[i].mark);
        s->s[i].spin = NULL;
        s->s[i].label = pn_label(s->box, PN_T_CAP, PN_C_T2);
        lv_obj_set_style_text_align(s->s[i].label, LV_TEXT_ALIGN_CENTER, 0);
    }
}

int pn_steps_set(pn_steps_t *s, const pn_steps_vm_t *vm, int x, int y, int w)
{
    const int n = LV_MIN(vm->n, PN_MAX_STEPS), H = 26 + 6 + 25;
    pn_show(s->box, n > 0);
    if (!n) return 0;
    pn_at(s->box, x, y, w, H);
    const int32_t col = DP(w) / n;
    for (int i = 0; i < PN_MAX_STEPS; i++) {
        bool on = i < n;
        pn_show(s->s[i].ring, on);
        pn_show(s->s[i].label, on);
        pn_show(s->s[i].line, on && i > 0);
        uint8_t st = on ? vm->s[i].st : PN_STEP_TODO;
        if (s->s[i].spin && st != PN_STEP_NOW) { lv_obj_delete(s->s[i].spin); s->s[i].spin = NULL; }
        if (!on) continue;
        lv_obj_t *r = s->s[i].ring;
        int32_t rx = col * i + (col - DP(26)) / 2;
        lv_obj_set_pos(r, rx, 0);
        bool done = st == PN_STEP_DONE, warn = st == PN_STEP_WARN, now = st == PN_STEP_NOW;
        lv_obj_set_style_bg_opa(r, done ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        pn_bg(r, PN_C_T1);
        lv_obj_set_style_border_color(r, pn_c(done ? PN_C_T1 : warn ? PN_C_AMB : PN_C_STEP), 0);
        lv_obj_set_style_border_opa(r, now ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
        pn_show(s->s[i].mark, done || warn);
        pn_icon_set(s->s[i].mark, warn ? PN_IC_CLOSE : PN_IC_CHECK);
        pn_color(s->s[i].mark, warn ? PN_C_AMB : PN_C_BLACK);
        if (now && !s->s[i].spin) s->s[i].spin = pn_spinner(s->box, 26, 2, PN_C_OR);
        if (s->s[i].spin) lv_obj_set_pos(s->s[i].spin, rx, 0);
        if (i) {
            /* 前一步做完，通到这一步的线就亮 */
            uint8_t prev = vm->s[i - 1].st;
            pn_bg(s->s[i].line, prev == PN_STEP_DONE ? PN_C_T1 : PN_C_LN);
            lv_obj_set_pos(s->s[i].line, rx - col + DP(26) + DP(4), DP(12));
            lv_obj_set_size(s->s[i].line, col - DP(26) - DP(8), DP(2));
        }
        lv_obj_t *l = s->s[i].label;
        bool bold = now || warn;
        lv_obj_set_style_text_font(l, pn_font(bold ? PN_T_CAP_B : PN_T_CAP), 0);
        pn_color(l, now ? PN_C_T1 : warn ? PN_C_AMB : done ? PN_C_T2 : PN_C_T3);
        pn_set_w(l, vm->s[i].label, col, 1);
        lv_obj_set_pos(l, col * i, DP(26 + 6));
    }
    return H;
}

void pn_status_make(pn_status_t *s, lv_obj_t *parent, int x, int y, int w)
{
    s->box = pn_fill(parent, PN_C_OK_BG, 16);
    pn_at(s->box, x, y, w, 48);
    s->dot = pn_dot(s->box, 10, PN_C_OK, true);
    s->head = pn_label(s->box, PN_T_BODY_B, PN_C_T1);
    s->text = pn_label(s->box, PN_T_BODY, PN_C_T1);
    s->chev = pn_icon(s->box, PN_IC_CHEV, 20, PN_C_T3);
}

/* 点、粗体、细字、箭头整体居中；放不下时先截细字，粗体是要紧的那半句 */
void pn_status_set(pn_status_t *s, uint8_t tone, const char *head, const char *text)
{
    bool warn = tone == PN_TONE_WARN || tone == PN_TONE_DANGER;
    pn_bg(s->box, warn ? PN_C_AMB_BG : PN_C_OK_BG);
    pn_bg(s->dot, warn ? PN_C_AMB : PN_C_OK);
    const int32_t W = lv_obj_get_style_width(s->box, 0), pad = DP(16), fixed = DP(10 + 10 + 6 + 5);   /* 箭头图标 20，笔画只占中间 5 */
    char t[PN_S_HEAD + 8] = "";
    if (text[0]) lv_snprintf(t, sizeof t, "%s%s", head[0] ? " · " : "", text);
    int32_t room = W - 2 * pad - fixed;
    pn_set_fit(s->head, head, room, 1);
    int32_t hw = head[0] ? lv_obj_get_style_width(s->head, 0) : 0;
    pn_show(s->text, t[0] && room - hw > DP(40));
    pn_set_fit(s->text, t, LV_MAX(room - hw, DP(40)), 1);
    int32_t tw = lv_obj_is_hidden(s->text) ? 0 : lv_obj_get_style_width(s->text, 0);
    int32_t x = (W - fixed - hw - tw) / 2, cy = DP(24);
    lv_obj_set_pos(s->dot, x, cy - DP(5));
    x += DP(20);
    lv_obj_set_pos(s->head, x, cy - pn_type_lh(PN_T_BODY_B) / 2);
    lv_obj_set_pos(s->text, x + hw, cy - pn_type_lh(PN_T_BODY) / 2);
    lv_obj_set_pos(s->chev, x + hw + tw + DP(6 - 7.5), cy - DP(10));
}
