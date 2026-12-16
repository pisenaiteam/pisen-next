/*
 * 主页：时间 + 一张三档面板（收起 / 平时 / 展开）。几何和透明度全部由面板上沿 st 一个数推出来（place()），
 * 拖动和吸附只改 st，所以整个过程是同一个画面在动。版式数字出自调研 01 §1.4.4 和 r01/geo/home_*.txt。
 *
 * 对话历史平时被面板裁掉、根本看不见，所以等到要往上拉了才建：30 条一次建完要现取几百个字形。
 */
#include "../pn_ui_int.h"
#include "../pn_sheet.h"
#include <string.h>

#define CHUNK   10                       /* 一次建几条对话 */
#define CHUNKS  (PN_MAX_TALK / CHUNK)
#define GROUP   20                       /* 收起档「日期 + 时间 + 胶囊」这一组在 640 高里重新居中，比原型低 20 */

typedef struct {
    /* 上半屏 */
    lv_obj_t *time, *chip, *chip_t, *rec;
    lv_obj_t *date, *date_t, *batt, *fill, *nub, *pct;
    pn_status_t row;
    /* 面板 */
    lv_obj_t *feed, *col, *veil, *grab, *head, *head_a, *head_b, *pill, *pill_dot, *pill_t, *pill_ic, *hint, *hint_t, *hint_ic;
    /* 眼前这一件 */
    lv_obj_t *now, *info, *info_t, *card, *say, *meta, *meta_t, *me, *me_t, *me_bars, *ai;
    pn_chips_t chips;
    pn_btns_t btns;
    int32_t say_h, now_h0;               /* now_h0：没算条件那一排时的高度 */
    bool has_row, has_card, has_chips, has_hint;
    char card_id[PN_S_ID];
    /* 对话历史：分块，0 是最新的一块 */
    lv_obj_t *hist[CHUNKS];
    int32_t hist_h[CHUNKS], hist_sum;
    int built, n_talk;
    uint32_t hash;
    /* 档位 */
    uint8_t sheet;
    bool rest;                           /* 停在某一档上（没在拖、没在吸附） */
    int32_t st, st0, mid, off;           /* off：展开档里往上翻了多少，收回去时跟着归零 */
} home_t;

static const pn_home_vm_t *VM(pn_view_t *v) { return v->vm; }

static void opa(lv_obj_t *o, int permille)
{
    lv_opa_t a = (lv_opa_t)(LV_CLAMP(0, permille, 1000) * 255 / 1000);
    if (lv_obj_get_style_opa(o, 0) != a) lv_obj_set_style_opa(o, a, 0);
    pn_show(o, a > 2);
}

/* ================= 摆位置 ================= */

static int32_t feed_bottom(int q) { return DP(PN_H) - PN_SHEET_BOT + DP(76) * q / 1000; }

/* 展开档才有的那一排条件，跟着 q 长出来 */
static int32_t chips_h(const home_t *h, int q) { return h->has_chips ? LV_MIN(DP(54), DP(320) * q / 1000) : 0; }

static int32_t place_now(home_t *h, int q)
{
    int32_t ch = chips_h(h, q), y = h->now_h0;
    if (h->has_card) {
        int32_t by = DP(12) + h->say_h + ch + DP(12);
        opa(h->chips.row, h->has_chips ? q : 0);
        lv_obj_set_y(h->chips.row, DP(12) + h->say_h + DP(10));
        lv_obj_set_y(h->btns.yes, by);
        lv_obj_set_y(h->btns.no, by);
        lv_obj_set_height(h->card, by + DP(60 + 14));
        y += ch;
    }
    if (h->has_hint) y += DP(66) * q / 1000;      /* 给底下那枚「按住 AI 键」让位 */
    lv_obj_set_height(h->now, y);
    return y;
}

static void place_time(home_t *h, int p, int q)
{
    /* 停在收起档时换成 124 的字直接画，清楚又不用缩放；拖动中才用缩放过渡 */
    bool big = h->rest && p == 1000;
    int base = h->has_row ? 78 : 96, top = h->has_row ? 42 : 58, ty = (h->has_row ? 142 : 126) + GROUP;
    pn_type_t t = big ? PN_T_NUM_124 : h->has_row ? PN_T_NUM_78 : PN_T_NUM_96;
    lv_obj_set_style_text_font(h->time, pn_font(t), 0);
    lv_obj_set_style_text_letter_space(h->time, -DP(big ? 124 : base) * 3 / 100, 0);
    int32_t scale = big ? 256 : 256 + (124 * 256 / base - 256) * p / 1000;
    lv_obj_set_style_transform_scale(h->time, scale, 0);
    lv_obj_set_height(h->time, pn_type_lh(t));
    lv_obj_set_y(h->time, DP(top) + (DP(ty) * p - DP(170) * q) / 1000);
    opa(h->time, 1000 - 14 * q / 10);
}

static void place(home_t *h, int32_t st)
{
    int p, q;
    h->st = st;
    pn_sheet_pq(st, h->mid, &p, &q);
    place_time(h, p, q);
    lv_obj_set_y(h->date, DP(8) + DP(126 + GROUP) * p / 1000);
    opa(h->date, 2 * p - 1000);
    lv_obj_set_y(h->row.box, DP(134) + (DP(190) * p - DP(170) * q) / 1000);
    opa(h->row.box, h->has_row ? 1000 - 14 * q / 10 - 16 * p / 10 : 0);
    opa(h->chip, pn_sys()->chip[0] ? 1000 - 14 * q / 10 - 2 * p : 0);
    opa(h->rec, pn_sys()->recording ? 1000 - 2 * q : 0);

    int32_t now_h = place_now(h, q), y = st + DP(22) + DP(44) * q / 1000, fh = LV_MAX(feed_bottom(q) - y, DP(2)), col = h->hist_sum + now_h;
    lv_obj_set_y(h->now, h->hist_sum);
    lv_obj_set_height(h->col, col);
    lv_obj_set_y(h->feed, y);
    lv_obj_set_height(h->feed, fh);
    opa(h->now, 1000 - 16 * p / 10);
    if (h->rest && h->sheet == PN_SHEET_MAX) {
        lv_obj_set_y(h->col, LV_MAX(0, fh - col));
    } else {
        lv_obj_set_y(h->col, fh - col + h->off * q / 1000);
    }
    lv_obj_set_y(h->veil, y);
    pn_show(h->veil, q > 0);

    lv_obj_set_y(h->grab, st + DP(6));
    opa(h->grab, 1000 - q - p);
    lv_obj_set_y(h->head, st + DP(6));
    opa(h->head, 2 * q - 1000);
    lv_obj_set_y(h->pill, st + DP(16) - DP(104 + GROUP) * p / 1000);
    opa(h->pill, 2 * p - 1000);
    opa(h->hint, h->has_hint ? q : 0);
    pn_tabbar_shift(q);
}

/* ================= 对话历史 ================= */

static uint32_t talk_hash(const pn_home_vm_t *m)
{
    uint32_t x = 2166136261u;
    for (int i = 0; i < m->n_talk; i++) {
        const pn_talk_vm_t *t = &m->talk[i];
        const char *s[] = { t->id, t->at, t->head, t->text, t->link };
        for (int k = 0; k < (int)PN_ARRAY_LEN(s); k++) for (const char *c = s[k]; ; c++) { x = (x ^ (uint8_t)*c) * 16777619u; if (!*c) break; }
        x = (x ^ (uint32_t)(t->undone * 2 + t->who)) * 16777619u;
    }
    return x ^ (uint32_t)m->has_card;
}

static int32_t sep(lv_obj_t *p, const char *s, int32_t y)
{
    lv_obj_t *l = pn_label(p, PN_T_CAP, PN_C_T3);
    pn_set(l, s);
    pn_mid(l, PN_W / 2 - PN_MARGIN, 0, 0);
    lv_obj_set_y(l, y + DP(8));
    return y + DP(8) + pn_type_lh(PN_T_CAP) + DP(10);
}

static int32_t talk_item(lv_obj_t *p, const pn_talk_vm_t *t, int32_t y)
{
    const int W = PN_W - 2 * PN_MARGIN, MAXT = 380 - 32;
    if (t->at[0]) y = sep(p, t->at, y);
    if (t->who == 2) {                                   /* 系统小字：居中一枚小胶囊 */
        lv_obj_t *b = pn_fill(p, PN_C_C1, 18), *l = pn_label(b, PN_T_CAP, PN_C_T2);
        pn_pos(pn_icon(b, PN_IC_CHECK, 18, PN_C_OK), 14, 9);
        pn_set_fit(l, t->text, DP(W - 60), 1);
        pn_mid(l, 38, 18, -1);
        int32_t w = lv_obj_get_style_width(l, 0) + DP(52);
        lv_obj_set_size(b, w, DP(36));
        lv_obj_set_pos(b, (DP(W) - w) / 2, y);
        return y + DP(36 + 10);
    }
    bool me = t->who == 1;
    lv_obj_t *b = pn_bubble(p, me ? PN_BUB_ME : PN_BUB_AI);
    int32_t h = DP(12), w = 0;
    uint32_t fg = me ? PN_C_LIGHT_T : t->undone ? PN_C_T3 : PN_C_T1;
    const char *first = t->head[0] ? t->head : t->text, *rest = t->head[0] && !t->undone ? t->text : "";
    for (int i = 0; i < 2; i++) {
        const char *s = i ? rest : first;
        if (!s[0]) continue;
        lv_obj_t *l = pn_label(b, me || (!i && t->head[0]) ? PN_T_MSG_B : PN_T_MSG, fg);
        if (t->undone) lv_obj_set_style_text_decor(l, LV_TEXT_DECOR_STRIKETHROUGH, 0);
        int n = pn_set_fit(l, s, DP(MAXT), 6);
        lv_obj_set_pos(l, DP(16), h);
        h += pn_label_h(l, n);
        w = n > 1 ? DP(MAXT) : LV_MAX(w, lv_obj_get_style_width(l, 0));      /* 折过行的就占满，和原型一样 */
    }
    if (t->undone) {
        lv_obj_t *l = pn_label(b, PN_T_CAP, PN_C_T3);
        pn_set(l, "已撤回");
        lv_obj_set_pos(l, DP(16), h + DP(4));
        h += DP(4) + pn_type_lh(PN_T_CAP);
        w = LV_MAX(w, pn_text_w(PN_T_CAP, "已撤回"));
    } else if (t->link[0]) {
        lv_obj_t *k = pn_fill(b, PN_C_C3, 14), *l = pn_label(k, PN_T_SUB_B, PN_C_T1);
        pn_set_fit(l, t->link, DP(MAXT - 56), 1);
        pn_mid(l, 14, 24, -1);
        w = LV_MAX(w, lv_obj_get_style_width(l, 0) + DP(14 + 8 + 22 + 8));
        lv_obj_set_pos(k, DP(16), h + DP(10));
        lv_obj_set_size(k, w, DP(48));
        lv_obj_set_pos(pn_icon(k, PN_IC_CHEV, 22, PN_C_T2), w - DP(22 + 8), DP(13));
        lv_obj_set_ext_click_area(k, DP(6));
        pn_on_tap(k, PN_IN_LINK, 0, t->id);
        h += DP(58);
    }
    h += DP(14);
    w += DP(32);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, me ? DP(W) - w : 0, y);
    return y + h + DP(10);
}

/* 往上多建一块。返回新长出来的高度 */
static int32_t grow(pn_view_t *v)
{
    home_t *h = v->st;
    const pn_home_vm_t *m = VM(v);
    int max = pn_low_mem() ? 1 : CHUNKS, to = m->n_talk - h->built * CHUNK, from = LV_MAX(0, to - CHUNK);
    if (h->built >= max || to <= 0) return 0;
    lv_obj_t *b = h->hist[h->built] = pn_box(h->col);
    int32_t y = from == 0 || h->built == max - 1 ? DP(8) : 0;
    for (int i = from; i < to; i++) y = talk_item(b, &m->talk[i], y);
    if (h->built == 0 && m->has_card) y = sep(b, "现在", y);
    if (h->built == 0) y += DP(2);                       /* 和「眼前这一件」隔 12 */
    lv_obj_set_x(b, DP(PN_MARGIN));
    lv_obj_set_size(b, DP(PN_W - 2 * PN_MARGIN), y);
    h->hist_h[h->built++] = y;
    h->hist_sum += y;
    int32_t top = 0;
    for (int i = h->built - 1; i >= 0; i--) { lv_obj_set_y(h->hist[i], top); top += h->hist_h[i]; }
    return y;
}

static void drop_hist(home_t *h)
{
    for (int i = 0; i < h->built; i++) lv_obj_delete(h->hist[i]);
    h->built = 0;
    h->hist_sum = 0;
}

static void on_scroll(lv_event_t *e)
{
    pn_view_t *v = lv_event_get_user_data(e);
    home_t *h = v->st;
    if (!h->rest || h->sheet != PN_SHEET_MAX || lv_obj_get_scroll_y(h->feed) > DP(300)) return;
    int32_t dh = grow(v);
    if (!dh) return;
    place(h, h->st);
    lv_obj_update_layout(h->feed);
    lv_obj_scroll_by(h->feed, 0, -dh, LV_ANIM_OFF);      /* 上面多了一截，眼前的内容不许跳 */
}

/* ================= 换档 ================= */

static void to_bottom(home_t *h)
{
    lv_obj_update_layout(h->feed);
    lv_obj_scroll_to_y(h->feed, LV_MAX(0, lv_obj_get_style_height(h->col, 0) - lv_obj_get_style_height(h->feed, 0)), LV_ANIM_OFF);
}

/* 停稳：展开档把整段对话交给 LVGL 滚，别的档不许滚 */
static void settle(home_t *h)
{
    h->rest = true;
    h->off = 0;
    place(h, h->sheet == PN_SHEET_MAX ? 0 : h->sheet == PN_SHEET_MIN ? PN_SHEET_ST_MIN : h->mid);
    lv_obj_set_scrollable(h->feed, h->sheet == PN_SHEET_MAX);
    if (h->sheet == PN_SHEET_MAX) to_bottom(h);
}

/* 离开停稳的状态：把滚动位置换算成 off，从这一刻起画面由 place() 一个人管 */
static void unrest(pn_view_t *v)
{
    home_t *h = v->st;
    if (!h->rest) return;
    if (h->sheet == PN_SHEET_MAX) {
        lv_obj_stop_scroll_anim(h->feed);
        int32_t y = lv_obj_get_scroll_y(h->feed);
        h->off = LV_MAX(0, lv_obj_get_style_height(h->col, 0) - lv_obj_get_style_height(h->feed, 0) - y);
        lv_obj_scroll_to_y(h->feed, 0, LV_ANIM_OFF);
        lv_obj_set_scrollable(h->feed, false);
    }
    h->rest = false;
    if (!h->built) grow(v);
}

static void snap_exec(void *o, int32_t st) { place(((pn_view_t *)lv_obj_get_user_data(o))->st, st); }
static void snap_done(lv_anim_t *a) { settle(((pn_view_t *)lv_obj_get_user_data(a->var))->st); }

static void snap(pn_view_t *v, pn_sheet_t to)
{
    home_t *h = v->st;
    lv_anim_delete(v->root, snap_exec);
    unrest(v);
    h->sheet = (uint8_t)to;
    if (!pn_motion()) { settle(h); return; }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, v->root);
    lv_anim_set_exec_cb(&a, snap_exec);
    lv_anim_set_values(&a, h->st, to == PN_SHEET_MAX ? 0 : to == PN_SHEET_MIN ? PN_SHEET_ST_MIN : h->mid);
    lv_anim_set_duration(&a, PN_MS_SNAP);
    lv_anim_set_completed_cb(&a, snap_done);
    pn_anim_bezier(&a, .2f, .85f, .25f, 1.f);
    lv_anim_start(&a);
}

static pn_drag_rt_t home_drag(pn_view_t *v, const pn_drag_t *d)
{
    home_t *h = v->st;
    if (d->ph == PN_DRAG_BEGIN) {
        if (h->sheet == PN_SHEET_MAX) {
            if (d->y0 >= 70) return PN_DRAG_NO;                       /* 里面是对话，交给滚动 */
        } else {
            if (d->y0 < 70 || d->y0 > PN_H - PN_TABBAR_B - PN_TABBAR_H) return PN_DRAG_NO;
            if (d->dy > 0 && d->y0 < LP(h->st)) return PN_DRAG_CC;    /* 从面板上面的时间区往下拉 = 控制中心 */
        }
        lv_anim_delete(v->root, snap_exec);
        unrest(v);
        h->st0 = h->st - d->px_dy;                                    /* 已经走掉的 10 像素不补，免得跳一下 */
        return PN_DRAG_MINE;
    }
    if (d->ph == PN_DRAG_MOVE) { place(h, pn_sheet_follow(h->st0, d->px_dy)); return PN_DRAG_MINE; }
    pn_sheet_t from = h->sheet, to = pn_sheet_target(from, d->dy);
    snap(v, to);
    if (to != from) pn_send(PN_IN_SHEET, to, 0, NULL);
    return PN_DRAG_MINE;
}

/* ================= 填内容 ================= */

static void fill_top(home_t *h)
{
    const pn_sys_vm_t *s = pn_sys();
    pn_set(h->time, s->clock);
    pn_set(h->date_t, s->date);
    char t[8];
    lv_snprintf(t, sizeof t, "%d%%", s->batt);
    pn_set(h->pct, t);
    uint32_t c = s->low_batt ? PN_C_AMB : s->ext_power ? PN_C_OK : PN_C_T2;
    lv_obj_set_style_border_color(h->batt, pn_c(c), 0);
    pn_bg(h->fill, c);
    pn_bg(h->nub, c);
    pn_color(h->pct, s->low_batt ? PN_C_AMB : PN_C_T2);
    lv_obj_set_width(h->fill, LV_MAX(DP(22) * s->batt / 100, 2));
    /* 日期 + 18 + 电池 30 + 12 + 百分比，整组居中 */
    int32_t dw = pn_text_w(PN_T_BODY_B, s->date), pw = pn_text_w(PN_T_BODY_B, t), w = dw + DP(18 + 30 + 12) + pw, x = (DP(PN_W) - w) / 2;
    lv_obj_set_x(h->date_t, x);
    lv_obj_set_x(h->batt, x + dw + DP(18));
    lv_obj_set_x(h->nub, x + dw + DP(18 + 30 + 2));
    lv_obj_set_x(h->pct, x + dw + DP(18 + 30 + 12));
    if (s->chip[0]) {
        pn_set(h->chip_t, s->chip);
        int32_t cw = pn_text_w(PN_T_CAP_B, s->chip) + DP(20);
        lv_obj_set_size(h->chip, cw, DP(28));
        lv_obj_set_pos(h->chip, DP(PN_W - PN_MARGIN) - cw, DP(20));
    }
}

static void fill_now(pn_view_t *v)
{
    home_t *h = v->st;
    const pn_home_vm_t *m = VM(v);
    int32_t y = 0, bh;
    h->has_card = m->has_card;
    h->has_chips = m->has_card && m->n_chips > 0;
    h->has_hint = !m->has_card;

    pn_show(h->info, m->info[0] != 0);
    if (m->info[0]) {
        int n = pn_set_fit(h->info_t, m->info, DP(348 - 32), 3);
        bh = DP(12 + 14) + pn_label_h(h->info_t, n);
        lv_obj_set_size(h->info, n > 1 ? DP(348) : lv_obj_get_style_width(h->info_t, 0) + DP(32), bh);
        /* 「18:20 该出发了，点这里叫车」：没有建议卡但带着卡号，点气泡直接打开那张卡 */
        if (!m->has_card && m->card_id[0]) pn_on_tap(h->info, PN_IN_CARD_OPEN, 0, m->card_id);
        else pn_on_tap(h->info, PN_IN_SHEET, PN_SHEET_MAX, NULL);
        y = bh;
    }
    pn_show(h->card, m->has_card);
    if (m->has_card) {
        y += DP(8);
        h->say_h = pn_label_h(h->say, pn_set_w(h->say, m->say, DP(392), 2));
        pn_chips_set(&h->chips, m->chips, m->n_chips, 16, 0, 392);
        pn_btns_set(&h->btns, &m->yes, &m->no, 16, 0, 392, 60, 22, 8);
        lv_obj_set_y(h->card, y);
        y += DP(12 + 12 + 60 + 14) + h->say_h;
        if (h->card_id[0] && strcmp(h->card_id, m->card_id)) pn_touch_cancel();   /* 手指底下换了一件事，这一下不算 */
    }
    lv_strlcpy(h->card_id, m->has_card ? m->card_id : "", sizeof h->card_id);
    bool meta = !m->has_card && m->meta[0];
    pn_show(h->meta, meta);
    if (meta) {
        pn_set_fit(h->meta_t, m->meta, DP(PN_W - PN_MARGIN - 86 - 26), 1);
        int32_t w = lv_obj_get_style_width(h->meta_t, 0);
        lv_obj_set_pos(h->meta, DP(86), y + DP(8));
        lv_obj_set_size(h->meta, w + DP(24), DP(34));
        lv_obj_set_x(lv_obj_get_child(h->meta, 1), w + DP(2));
        y += DP(8 + 34);
    }
    /* 在对话里说话：我的一句接在最下面 */
    pn_show(h->me, m->voice != 0);
    pn_show(h->ai, m->voice == 2);
    if (m->voice) {
        bool bars = m->voice == 1, wait = !m->heard[0];          /* wait：还没听出字来，矮一点、字小一号 */
        pn_show(h->me_bars, bars);
        lv_obj_set_style_text_font(h->me_t, pn_font(wait ? PN_T_BODY_B : PN_T_MSG_B), 0);
        int x0 = bars ? 16 + 45 + 13 : 16, n = pn_set_fit(h->me_t, wait ? "在听…" : m->heard, DP(380 - 16 - x0), 4);
        bh = wait ? DP(52) : DP(26) + pn_label_h(h->me_t, n);
        lv_obj_set_pos(h->me_t, DP(x0), wait ? (bh - pn_type_lh(PN_T_BODY_B)) / 2 : DP(12));
        int32_t w = lv_obj_get_style_width(h->me_t, 0) + DP(x0 + 16);
        lv_obj_set_size(h->me, w, bh);
        lv_obj_set_pos(h->me, DP(PN_W - PN_MARGIN) - w, y += y ? DP(12) : 0);
        lv_obj_set_y(h->me_bars, (bh - DP(24)) / 2);
        y += bh;
        if (!bars) { lv_obj_set_y(h->ai, y += DP(12)); y += DP(48); }
    }
    h->now_h0 = y;
    h->mid = pn_sheet_mid(y);

    pn_set(h->hint_t, m->voice == 1 ? "在听 · 松开 AI 键发送" : m->voice == 2 ? "助理在想…" : "按住 AI 键，接着说");
    pn_color(h->hint_t, m->voice ? PN_C_A : PN_C_T2);
    pn_color(h->hint_ic, m->voice ? PN_C_A : PN_C_T1);
    pn_bg(h->hint, m->voice ? 0x290F09 : PN_C_C2);       /* a 16% 叠在黑上 */
    int32_t tw = pn_text_w(PN_T_SUB_B, lv_label_get_text(h->hint_t)), hw = tw + DP(20 + 10 + 24 + 16);
    lv_obj_set_size(h->hint, hw, DP(52));
    lv_obj_set_pos(h->hint, DP(PN_W - PN_MARGIN) - hw, DP(PN_H - 22 - 52));
    lv_obj_set_x(h->hint_ic, DP(20 + 10) + tw);
}

static void fill_sheet(pn_view_t *v)
{
    home_t *h = v->st;
    const pn_home_vm_t *m = VM(v);
    h->has_row = m->has_status;
    if (m->has_status) pn_status_set(&h->row, m->status_tone, m->status_head, m->status_text);

    /* 页头「助理 · 连着你的手机」：分隔点前面一直是灰的，后面按状态上色 */
    const char *cut = strstr(m->chat_head, " · ");
    char a[PN_S_HEAD] = "";
    if (cut) lv_strlcpy(a, m->chat_head, (size_t)(cut - m->chat_head) + 4);      /* 到「·」为止 */
    pn_set(h->head_a, a);
    pn_set(h->head_b, cut ? cut + 3 : m->chat_head);                              /* 空格归后半句：行尾的空格不算宽度 */
    pn_color(h->head_b, m->chat_tone == PN_TONE_T1 ? PN_C_T2 : pn_tone(m->chat_tone));
    int32_t aw = pn_text_w(PN_T_CAP, a), x = (DP(PN_W) - aw - pn_text_w(PN_T_CAP, lv_label_get_text(h->head_b))) / 2;
    lv_obj_set_x(h->head_a, x);
    lv_obj_set_x(h->head_b, x + aw);

    /* 收起档的胶囊：有单时带状态点，点它开叫车卡；别的时候点它回到平时档 */
    int tx = m->has_status ? 34 : 20;
    pn_set_fit(h->pill_t, m->pill, DP(360 - tx - 8 - 22 - 14), 1);
    pn_color(h->pill_t, m->has_status ? PN_C_T1 : PN_C_T2);
    pn_mid(h->pill_t, tx, 24, -1);
    pn_show(h->pill_dot, m->has_status);
    bool warn = m->status_tone == PN_TONE_WARN || m->status_tone == PN_TONE_DANGER;
    pn_bg(h->pill_dot, warn ? PN_C_AMB : PN_C_OK);
    int32_t w = lv_obj_get_style_width(h->pill_t, 0);
    lv_obj_set_x(h->pill_ic, DP(tx + 8) + w);
    lv_obj_set_size(h->pill, w + DP(tx + 8 + 22 + 14), DP(48));
    lv_obj_set_x(h->pill, (DP(PN_W) - w - DP(tx + 8 + 22 + 14)) / 2);
    if (m->has_status) pn_on_tap(h->pill, PN_IN_RIDE_OPEN, 0, NULL);
    else pn_on_tap(h->pill, PN_IN_SHEET, PN_SHEET_MID, NULL);
}

/* ================= 建 ================= */

static void create(pn_view_t *v)
{
    home_t *h = v->st;
    lv_obj_t *r = v->root;
    lv_obj_set_user_data(r, v);

    h->time = pn_label(r, PN_T_NUM_96, PN_C_T1);
    lv_obj_set_width(h->time, DP(PN_W));
    lv_obj_set_style_text_align(h->time, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_transform_pivot_x(h->time, lv_pct(50), 0);

    h->date = pn_box(r);
    pn_at(h->date, 0, 8, PN_W, 29);
    h->date_t = pn_label(h->date, PN_T_BODY_B, PN_C_T2);
    h->batt = pn_box(h->date);
    lv_obj_set_size(h->batt, DP(30), DP(15));
    lv_obj_set_y(h->batt, DP(7));
    lv_obj_set_style_radius(h->batt, DP(5), 0);
    lv_obj_set_style_border_width(h->batt, DP(2), 0);
    h->fill = pn_fill(h->batt, PN_C_T2, 2);
    lv_obj_set_size(h->fill, DP(22), DP(7));
    lv_obj_set_pos(h->fill, DP(2), DP(2));
    h->nub = pn_fill(h->date, PN_C_T2, 1);
    lv_obj_set_size(h->nub, DP(3), DP(5));
    lv_obj_set_y(h->nub, DP(12));
    h->pct = pn_label(h->date, PN_T_BODY_B, PN_C_T2);

    h->chip = pn_fill(r, PN_C_CHIP_AMB, 14);
    h->chip_t = pn_label(h->chip, PN_T_CAP_B, PN_C_AMB);
    lv_obj_center(h->chip_t);
    pn_status_make(&h->row, r, PN_MARGIN, 134, PN_W - 2 * PN_MARGIN);
    lv_obj_set_ext_click_area(h->row.box, DP(6));
    pn_on_tap(h->row.box, PN_IN_RIDE_OPEN, 0, NULL);

    h->feed = pn_box(r);
    lv_obj_set_width(h->feed, DP(PN_W));
    lv_obj_set_clickable(h->feed, true);
    lv_obj_set_scroll_dir(h->feed, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(h->feed, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(h->feed, on_scroll, LV_EVENT_SCROLL, v);
    h->col = pn_box(h->feed);
    lv_obj_set_width(h->col, DP(PN_W));

    h->now = pn_box(h->col);
    lv_obj_set_width(h->now, DP(PN_W));
    h->info = pn_bubble(h->now, PN_BUB_AI);
    lv_obj_set_x(h->info, DP(PN_MARGIN));
    h->info_t = pn_label(h->info, PN_T_MSG, PN_C_T1);
    pn_pos(h->info_t, 16, 12);
    h->card = pn_bubble(h->now, PN_BUB_SUG);
    lv_obj_set_x(h->card, DP(PN_MARGIN));
    lv_obj_set_width(h->card, DP(PN_W - 2 * PN_MARGIN));
    h->say = pn_label(h->card, PN_T_MSG_B, PN_C_LIGHT_T);
    pn_pos(h->say, 16, 12);
    pn_chips_make(&h->chips, h->card, PN_CHIP_LIGHT, 44);
    pn_btns_make(&h->btns, h->card, PN_BTN_LIGHT_MAIN, PN_BTN_LIGHT_SUB, PN_T_BODY_B);
    pn_on_tap(h->btns.yes, PN_IN_PRIMARY, 0, NULL);
    pn_on_tap(h->btns.no, PN_IN_SECONDARY, 0, NULL);
    h->meta = pn_box(h->now);
    h->meta_t = pn_label(h->meta, PN_T_CAP, PN_C_T3);
    pn_mid(h->meta_t, 0, 17, -1);
    pn_pos(pn_icon(h->meta, PN_IC_CHEV, 20, PN_C_T3), 0, 7);
    lv_obj_set_ext_click_area(h->meta, DP(13));
    pn_on_tap(h->meta, PN_IN_SHEET, PN_SHEET_MAX, NULL);
    h->me = pn_bubble(h->now, PN_BUB_ME);
    h->me_bars = pn_bars(h->me, 5, 5, 24, 5, PN_C_LIGHT_T);
    lv_obj_set_x(h->me_bars, DP(16));
    h->me_t = pn_label(h->me, PN_T_MSG_B, PN_C_LIGHT_T);
    h->ai = pn_bubble(h->now, PN_BUB_AI);
    pn_at(h->ai, PN_MARGIN, 0, 71, 48);
    pn_pos(pn_think(h->ai, PN_C_T2), 16, 20);

    /* 对话滚上去时在顶上淡出：盖一条黑到透明的渐变，比给整块内容加遮罩便宜 */
    h->veil = pn_box(r);
    pn_at(h->veil, 0, 0, PN_W, 26);
    lv_obj_set_style_bg_color(h->veil, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_color(h->veil, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_dir(h->veil, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(h->veil, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_main_opa(h->veil, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_opa(h->veil, LV_OPA_TRANSP, 0);

    h->grab = pn_fill(r, PN_C_C3, 3);
    pn_at(h->grab, (PN_W - 44) / 2, 0, 44, 5);
    h->head = pn_box(r);
    pn_at(h->head, 0, 0, PN_W, 60);
    pn_at(pn_fill(h->head, PN_C_C3, 3), (PN_W - 44) / 2, 0, 44, 5);
    h->head_a = pn_label(h->head, PN_T_CAP, PN_C_T3);
    h->head_b = pn_label(h->head, PN_T_CAP, PN_C_T2);
    pn_mid(h->head_a, 0, 29, -1);
    pn_mid(h->head_b, 0, 29, -1);
    pn_on_tap(h->head, PN_IN_SHEET, PN_SHEET_MID, NULL);

    h->pill = pn_fill(r, PN_C_C1, 24);
    h->pill_dot = pn_dot(h->pill, 10, PN_C_OK, false);
    pn_pos(h->pill_dot, 16, 19);
    h->pill_t = pn_label(h->pill, PN_T_SUB, PN_C_T2);
    h->pill_ic = pn_icon(h->pill, PN_IC_CHEV_UP, 22, PN_C_T3);
    lv_obj_set_y(h->pill_ic, DP(13));
    lv_obj_set_ext_click_area(h->pill, DP(6));

    h->hint = pn_fill(r, PN_C_C2, 26);
    h->hint_t = pn_label(h->hint, PN_T_SUB_B, PN_C_T2);
    pn_mid(h->hint_t, 20, 26, -1);
    h->hint_ic = pn_icon(h->hint, PN_IC_MIC, 24, PN_C_T1);
    lv_obj_set_y(h->hint_ic, DP(14));

    /* 录音红点：看得见的只有 12，可点的放大到 60 */
    h->rec = pn_box(r);
    pn_at(h->rec, PN_W / 2 - 24, 8, 48, 32);
    pn_pos(pn_dot(h->rec, 12, PN_C_A, true), 18, 10);
    lv_obj_set_ext_click_area(h->rec, DP(14));
    pn_on_tap(h->rec, PN_IN_GO, PN_PG_REC, NULL);
}

static void update(pn_view_t *v, uint32_t why)
{
    home_t *h = v->st;
    const pn_home_vm_t *m = VM(v);
    if (why & PN_WHY_SYS) fill_top(h);
    if (why & PN_WHY_VM) {
        fill_sheet(v);
        fill_now(v);
        uint32_t x = talk_hash(m);
        if (h->built && x != h->hash) {
            drop_hist(h);
            grow(v);
        }
        h->hash = x;
    }
    if (why & PN_WHY_FIRST) {
        h->sheet = m->sheet;
        if (m->sheet == PN_SHEET_MAX) grow(v);
        settle(h);
    } else if ((why & PN_WHY_VM) && m->sheet != h->sheet) {
        snap(v, m->sheet);
    } else if (h->rest) {
        /* 内容变了，这一档的高度可能也变了。展开档里正往上翻着就留在原地 */
        bool up = h->rest && h->sheet == PN_SHEET_MAX && !(why & PN_WHY_VM);
        if (!up) settle(h);
        else place(h, h->st);
    }
}

const pn_view_def_t pn_pg_home = {
    .name = "home", .flags = PN_VF_TABBAR | PN_VF_CC, .st_size = sizeof(home_t), .vm_off = offsetof(pn_model_t, home),
    .vm_size = sizeof(pn_home_vm_t), .create = create, .update = update, .drag = home_drag,
};
