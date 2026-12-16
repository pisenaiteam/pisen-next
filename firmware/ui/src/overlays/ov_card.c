/* 推送卡：眉标 → 标题 → 正文 → 三个时刻 → 条件 → 两颗钮 → 键位提示。版式出自调研 01 §1.4.19、r01/geo/push_*.txt */
#include "../pn_ui_int.h"

#define X 22          /* 卡内左边距：卡在 x = 12，内容落在 34 */
#define W 412

typedef struct {
    lv_obj_t *card, *icon, *kicker, *more, *title, *body, *hint;
    struct { lv_obj_t *t, *label, *line; } tl[3];
    pn_chips_t chips;
    pn_btns_t btns;
} card_t;

static void create(pn_view_t *v)
{
    card_t *s = v->st;
    s->card = pn_ovcard(v->root, PN_CARD_INSET, PN_R_OV);
    s->kicker = pn_label(s->card, PN_T_CAP_B, PN_C_T2);
    s->more = pn_label(s->card, PN_T_CAP, PN_C_T3);
    s->title = pn_label(s->card, PN_T_T3_B, PN_C_T1);
    s->body = pn_label(s->card, PN_T_SUB_P, PN_C_T2);
    for (int i = 0; i < 3; i++) {
        s->tl[i].t = pn_label(s->card, PN_T_SUB, PN_C_T1);
        s->tl[i].label = pn_label(s->card, PN_T_CAP, PN_C_T3);
        s->tl[i].line = pn_fill(s->card, PN_C_C3, 1);
    }
    pn_chips_make(&s->chips, s->card, PN_CHIP_OV, 40);
    pn_btns_make(&s->btns, s->card, PN_BTN_MAIN, PN_BTN_OV, PN_T_SUB_B);
    pn_on_tap(s->btns.yes, PN_IN_PRIMARY, 0, NULL);
    pn_on_tap(s->btns.no, PN_IN_SECONDARY, 0, NULL);
    s->hint = pn_label(s->card, PN_T_CAP, PN_C_T3);
    lv_obj_set_style_text_align(s->hint, LV_TEXT_ALIGN_RIGHT, 0);
}

/* 时刻：三列各自靠左，列和列之间用等长的线撑开（原型 .psh-tl 的弹性排版） */
static int timeline(card_t *s, const pn_card_vm_t *m, int y)
{
    const int n = LV_MIN(m->n_tl, 3);
    int32_t w[3], sum = 0, x = DP(X);
    for (int i = 0; i < 3; i++) {
        bool on = i < n;
        pn_show(s->tl[i].t, on);
        pn_show(s->tl[i].label, on);
        pn_show(s->tl[i].line, on && i + 1 < n);
        if (!on) continue;
        pn_set(s->tl[i].t, m->tl[i].t);
        pn_set_fit(s->tl[i].label, m->tl[i].label, DP(W / n - 24), 1);
        w[i] = LV_MAX(pn_text_w(PN_T_SUB, m->tl[i].t), lv_obj_get_style_width(s->tl[i].label, 0));
        sum += w[i];
    }
    const int32_t line = n > 1 ? (DP(W) - sum - DP(20) * (n - 1)) / (n - 1) : 0;
    for (int i = 0; i < n; i++) {
        pn_mid(s->tl[i].t, 0, y + 13, -1);
        pn_mid(s->tl[i].label, 0, y + 38, -1);
        lv_obj_set_x(s->tl[i].t, x);
        lv_obj_set_x(s->tl[i].label, x);
        x += w[i] + DP(10);
        lv_obj_set_pos(s->tl[i].line, x, DP(y + 25));
        lv_obj_set_size(s->tl[i].line, line, DP(2));
        x += line + DP(10);
    }
    return n ? 51 : 0;
}

static void update(pn_view_t *v, uint32_t why)
{
    if (!(why & PN_WHY_VM)) return;
    card_t *s = v->st;
    const pn_card_vm_t *m = v->vm;
    int y = 24;
    pn_set(s->more, m->more);
    int32_t mw = m->more[0] ? pn_text_w(PN_T_CAP, m->more) + DP(12) : 0;
    pn_color(s->kicker, pn_tone(m->tone ? m->tone : PN_TONE_T2));
    pn_set_fit(s->kicker, m->kicker, DP(W) - mw, 1);
    pn_mid(s->kicker, X, y + 12, -1);
    /* 「还有 2 件」跟在眉标后面，不贴右边（r01/geo/push_ding.txt：146,235） */
    pn_mid(s->more, X, y + 12, -1);
    lv_obj_set_x(s->more, DP(X + 12) + lv_obj_get_style_width(s->kicker, 0));
    y += 30;
    y += LP(pn_label_h(s->title, pn_set_w(s->title, m->title, DP(W), 2)) + DP(1));
    lv_obj_set_pos(s->title, DP(X), DP(24 + 30));
    y += 7;
    lv_obj_set_pos(s->body, DP(X), DP(y));
    y += LP(pn_label_h(s->body, pn_set_w(s->body, m->body, DP(W), 3)) + DP(1)) + 14;
    int h = timeline(s, m, y);
    if (h) y += h + 14;
    h = pn_chips_set(&s->chips, m->chips, m->n_chips, X, y, W);
    if (h) y += h + 14;
    h = pn_btns_set(&s->btns, &m->yes, &m->no, X, y, W, PN_BTN_H, 28, 12);
    if (h) y += h;
    pn_show(s->hint, m->hint[0] != 0);
    if (m->hint[0]) {
        y += 10;
        /* 字从 13 提到 18 以后最长的那句比内容区宽一点，左边借 6，离屏边还有 28 */
        pn_set_w(s->hint, m->hint, DP(W + 6), 1);
        lv_obj_set_pos(s->hint, DP(X - 6), DP(y));
        y += 25;
    }
    pn_ovcard_fit(s->card, PN_CARD_INSET, y + 16);
}

const pn_view_def_t pn_ov_card = { .name = "card", .flags = 0, .st_size = sizeof(card_t), .vm_off = offsetof(pn_model_t, card),
    .vm_size = sizeof(pn_card_vm_t), .create = create, .update = update };
