/* 列表行、开关、滑条、进度条 */
#include "../pn_widgets.h"
#include <string.h>

/* ---------- 开关 64×38，钮 30 ---------- */

static void knob_x(void *o, int32_t v) { lv_obj_set_x(o, v); }

lv_obj_t *pn_switch(lv_obj_t *parent)
{
    lv_obj_t *o = pn_fill(parent, PN_C_SW_OFF, 19);
    lv_obj_set_size(o, DP(64), DP(38));
    lv_obj_t *k = pn_fill(o, PN_C_WHITE, 15);
    pn_at(k, 4, 4, 30, 30);
    return o;
}

void pn_switch_set(lv_obj_t *o, bool on)
{
    lv_obj_t *k = lv_obj_get_child(o, 0);
    int32_t to = DP(on ? 30 : 4);
    pn_bg(o, on ? PN_C_OK : PN_C_SW_OFF);
    if (lv_obj_get_style_x(k, 0) == to) return;
    lv_anim_delete(k, knob_x);
    if (!pn_motion() || !lv_obj_is_visible(o)) { lv_obj_set_x(k, to); return; }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, k);
    lv_anim_set_exec_cb(&a, knob_x);
    lv_anim_set_values(&a, lv_obj_get_style_x(k, 0), to);
    lv_anim_set_duration(&a, 160);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

/* ---------- 滑条：拖动时边拖边发（最快 10 次一秒，省得把核心的队列塞满），松手再补最后一次 ---------- */

typedef struct { int32_t id; uint32_t t; int sent; } slide_t;

static void slide_cb(lv_event_t *e)
{
    slide_t *s = lv_event_get_user_data(e);
    lv_obj_t *o = lv_event_get_target_obj(e);
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_DELETE) { lv_free(s); return; }
    int v = lv_slider_get_value(o);
    bool end = c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST;
    if (c != LV_EVENT_VALUE_CHANGED && !end) return;
    if (v == s->sent || (!end && lv_tick_elaps(s->t) < 100)) return;
    s->t = lv_tick_get();
    s->sent = v;
    pn_send(PN_IN_SET_VALUE, s->id, v, NULL);
}

lv_obj_t *pn_slider(lv_obj_t *parent, int w)
{
    lv_obj_t *o = lv_slider_create(parent);
    slide_t *s = lv_malloc_zeroed(sizeof *s);
    lv_obj_set_user_data(o, s);
    lv_obj_set_size(o, DP(w), DP(8));
    lv_obj_set_ext_click_area(o, DP(26));
    lv_slider_set_range(o, 0, 100);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(o, pn_c(PN_C_C3), LV_PART_MAIN);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(o, pn_c(PN_C_T1), LV_PART_INDICATOR);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_bg_color(o, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_pad_all(o, DP(10), LV_PART_KNOB);
    lv_obj_set_scroll_chain(o, false);
    lv_obj_add_event_cb(o, slide_cb, LV_EVENT_ALL, s);
    return o;
}

void pn_slider_set(lv_obj_t *o, int pct, int32_t set_id)
{
    slide_t *s = lv_obj_get_user_data(o);
    s->id = set_id;
    if (lv_slider_is_dragged(o)) return;     /* 手还按着，别被回传的旧值拽回去 */
    s->sent = pct;
    lv_slider_set_value(o, pct, LV_ANIM_OFF);
}

/* ---------- 进度条 ---------- */

lv_obj_t *pn_progress(lv_obj_t *parent, int w, int h, uint32_t color, uint32_t track)
{
    lv_obj_t *o = pn_fill(parent, track, 0);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(o, DP(w), DP(h));
    lv_obj_t *f = pn_fill(o, color, 0);
    lv_obj_set_style_radius(f, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(f, 0, DP(h));
    return o;
}

void pn_progress_set(lv_obj_t *o, int permille)
{
    int32_t w = lv_obj_get_style_width(o, 0) * LV_CLAMP(0, permille, 1000) / 1000;
    lv_obj_set_width(lv_obj_get_child(o, 0), w);
}

/* ---------- 列表行 ---------- */

typedef struct { lv_obj_t *badge, *bt, *icon, *title, *sub, *value, *chev, *sw, *slide, *bar; } row_t;

static void row_free(lv_event_t *e) { lv_free(lv_event_get_user_data(e)); }

lv_obj_t *pn_row(lv_obj_t *parent)
{
    lv_obj_t *o = pn_fill(parent, PN_C_C1, PN_R_ROW);
    row_t *r = lv_malloc_zeroed(sizeof *r);
    lv_obj_set_user_data(o, r);
    lv_obj_add_event_cb(o, row_free, LV_EVENT_DELETE, r);
    r->title = pn_label(o, PN_T_BODY_B, PN_C_T1);
    r->sub = pn_label(o, PN_T_CAP, PN_C_T2);
    return o;
}

int pn_row_h(const pn_row_vm_t *vm) { return vm->kind == PN_ROW_HEADER ? 44 : vm->kind == PN_ROW_SLIDER ? 96 : PN_ROW_H; }

/* 图标块里的字按来源上色（原型 screen.css:140） */
static uint32_t badge_color(const char *b)
{
    return !strcmp(b, "通") ? 0x9CC8FF : !strcmp(b, "记") ? 0xFFD27A : !strcmp(b, "聊") ? 0x7FE0A0 : PN_C_A;
}

void pn_row_set(lv_obj_t *o, const pn_row_vm_t *vm, pn_intent_type_t tap)
{
    row_t *r = lv_obj_get_user_data(o);
    bool head = vm->kind == PN_ROW_HEADER, slide = vm->kind == PN_ROW_SLIDER, sw = vm->kind == PN_ROW_SWITCH;
    bool nav = vm->kind == PN_ROW_NAV, badge = vm->badge[0] != 0, icon = !badge && vm->icon != PN_IC_NONE;
    int h = pn_row_h(vm);
    lv_obj_set_size(o, DP(PN_ROW_W), DP(h));
    lv_obj_set_style_bg_opa(o, head ? LV_OPA_TRANSP : LV_OPA_COVER, 0);

    if (badge && !r->badge) {
        r->badge = pn_fill(o, PN_C_A, 11);
        lv_obj_set_size(r->badge, DP(36), DP(36));
        r->bt = pn_label(r->badge, PN_T_CAP_B, PN_C_BLACK);
        lv_obj_center(r->bt);
    }
    if (r->badge) {
        pn_show(r->badge, badge);
        if (badge) { pn_bg(r->badge, badge_color(vm->badge)); pn_set(r->bt, vm->badge); lv_obj_set_pos(r->badge, DP(18), DP(h - 36) / 2); }
    }
    if (icon && !r->icon) r->icon = pn_icon(o, 0, 26, PN_C_T1);
    if (r->icon) {
        pn_show(r->icon, icon);
        if (icon) { pn_icon_set(r->icon, vm->icon); lv_obj_set_pos(r->icon, DP(22), slide ? DP(16) : DP(h - 26) / 2); }
    }

    /* 右边：开关、值、箭头 */
    int right = PN_ROW_W - 18;                       /* 文字能用到的右边界 */
    if (sw && !r->sw) r->sw = pn_switch(o);
    if (r->sw) {
        pn_show(r->sw, sw);
        if (sw) { lv_obj_set_pos(r->sw, DP(PN_ROW_W - 18 - 64), DP(h - 38) / 2); pn_switch_set(r->sw, vm->on); right -= 64 + 14; }
    }
    if (nav && !r->chev) r->chev = pn_icon(o, PN_IC_CHEV, 22, PN_C_T3);
    if (r->chev) {
        pn_show(r->chev, nav);
        if (nav) { lv_obj_set_pos(r->chev, DP(PN_ROW_W - 12 - 22), DP(h - 22) / 2); right = PN_ROW_W - 12 - 22 - 6; }
    }
    int top_cy = slide ? 29 : h / 2;
    bool val = vm->value[0] != 0;
    if (val && !r->value) r->value = pn_label(o, PN_T_SUB, PN_C_T2);
    if (r->value) {
        pn_show(r->value, val);
        if (val) {
            /* 值最多占一半，名字和值都长的时候先保名字 */
            pn_set_fit(r->value, vm->value, DP(PN_ROW_W / 2), 1);
            pn_mid(r->value, right, top_cy, 1);
            right -= LP(lv_obj_get_style_width(r->value, 0)) + 14;
        }
    }

    int x = head ? 2 : badge || icon ? 68 : 18;
    bool sub = vm->sub[0] != 0 && !slide && !head;
    lv_obj_set_style_text_font(r->title, pn_font(head ? PN_T_CAP_B : PN_T_BODY_B), 0);
    pn_color(r->title, head ? PN_C_T2 : PN_C_T1);
    pn_set_w(r->title, vm->title, DP(right - x), 1);
    pn_mid(r->title, x, head ? 28 : slide ? 29 : sub ? h / 2 - 13 : h / 2, -1);
    pn_show(r->sub, sub);
    if (sub) {
        pn_color(r->sub, pn_tone(vm->tone ? vm->tone : PN_TONE_T2));
        pn_set_w(r->sub, vm->sub, DP(right - x), 1);
        pn_mid(r->sub, x, h / 2 + 15, -1);
    }

    if (slide && !r->slide) r->slide = pn_slider(o, 10);
    if (r->slide) {
        pn_show(r->slide, slide);
        if (slide) { pn_pos(r->slide, 32, 66); lv_obj_set_width(r->slide, DP(PN_ROW_W - 64)); pn_slider_set(r->slide, vm->pct, vm->arg); }
    }
    /* 不是滑条但带百分比 = 这一行有事在进行，底下压一条细进度 */
    bool bar = !slide && vm->pct > 0 && vm->pct < 100;
    if (bar && !r->bar) { r->bar = pn_progress(o, 10, 4, PN_C_T1, PN_C_LN); }
    if (r->bar) {
        pn_show(r->bar, bar);
        if (bar) { pn_pos(r->bar, x, h - 9); lv_obj_set_width(r->bar, DP(PN_ROW_W - 18 - x)); pn_progress_set(r->bar, vm->pct * 10); }
    }

    /* arg 的意思见 pn_model.h：正的去那一页，负的直接发那条意图，0 是这一页自己的 */
    if (!sw && (head || slide || vm->kind == PN_ROW_PLAIN || (!vm->arg && tap == PN_IN_NONE))) pn_off_tap(o);
    else if (sw || vm->arg > 0) pn_on_tap(o, sw ? PN_IN_SET_TOGGLE : PN_IN_GO, vm->arg, vm->id);
    else pn_on_tap(o, vm->arg ? (pn_intent_type_t)-vm->arg : tap, 0, vm->id);
}
