/*
 * 熄屏常显：黑底上只有一行大字和一行小字。数字出自调研 01 §1.4.17、r01/geo/aod*.txt，居中基线从 300 移到 320。
 * 原型里的点会呼吸，这里画成不动的：常显一挂几个小时，为一个点每 16 毫秒醒来重画一次不值得。
 */
#include "../pn_ui_int.h"

typedef struct { lv_obj_t *box, *dot, *big, *sub; } aod_t;

static void create(pn_view_t *v)
{
    aod_t *s = v->st;
    s->box = pn_box(v->root);
    pn_at(s->box, 0, 0, PN_W, PN_H);
    s->dot = pn_fill(s->box, PN_C_A, 0);
    lv_obj_set_style_radius(s->dot, LV_RADIUS_CIRCLE, 0);
    s->big = pn_label(s->box, PN_T_NUM_124, PN_C_AOD);
    s->sub = pn_label(s->box, PN_T_BODY, PN_C_AOD);
    lv_obj_set_style_text_align(s->sub, LV_TEXT_ALIGN_CENTER, 0);
}

static void update(pn_view_t *v, uint32_t why)
{
    if (!(why & PN_WHY_VM)) return;
    aod_t *s = v->st;
    const pn_aod_vm_t *m = v->vm;
    bool timer = m->style == 1 || m->style == 3, quiet = m->style == 2;
    pn_type_t t = timer ? PN_T_NUM_100 : PN_T_NUM_124;
    lv_obj_set_style_text_font(s->big, pn_font(t), 0);
    lv_obj_set_style_text_letter_space(s->big, timer ? 0 : -DP(124) * 2 / 100, 0);
    pn_color(s->big, timer ? PN_C_AOD_REC : PN_C_AOD);
    pn_set(s->big, m->big);
    pn_set_w(s->sub, m->sub, DP(PN_W - 2 * PN_MARGIN), 1);
    /* 计时时红点和数字一起居中：点 16 + 空 16 */
    pn_show(s->dot, timer || quiet);
    if (timer) {
        int32_t w = pn_text_w(t, m->big) + DP(32), x = (DP(PN_W) - w) / 2;
        lv_obj_set_size(s->dot, DP(16), DP(16));
        lv_obj_set_pos(s->dot, x, DP(320 - 8 - 20));
        pn_bg(s->dot, m->style == 3 ? PN_C_OK : PN_C_A);
        lv_obj_set_style_translate_x(s->big, 0, 0);
        lv_obj_set_pos(s->big, x + DP(32), DP(300) - pn_type_lh(t) / 2);
    } else {
        pn_mid(s->big, PN_W / 2, quiet ? 320 - 34 : 320 - 21, 0);
        if (quiet) {
            lv_obj_set_size(s->dot, DP(21), DP(21));
            lv_obj_set_pos(s->dot, DP(PN_W / 2) - DP(21) / 2, DP(402));
            pn_bg(s->dot, PN_C_AOD_DOT);
        }
    }
    pn_mid(s->sub, PN_MARGIN, 383, -1);
    pn_show(s->sub, !quiet && m->sub[0]);
    lv_obj_set_pos(s->box, DP(m->dx), DP(m->dy));          /* 防烧屏：核心每分钟换一次位移 */
}

const pn_view_def_t pn_pg_aod = { .name = "aod", .flags = 0, .st_size = sizeof(aod_t), .vm_off = offsetof(pn_model_t, aod),
    .vm_size = sizeof(pn_aod_vm_t), .create = create, .update = update };
