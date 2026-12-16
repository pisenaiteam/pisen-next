/* 气泡。LVGL 一个矩形四个角只能同一个半径，尖的那个角单独画。
 * 不能「大圆角 + 小补丁」叠着画：淡入淡出时重叠的地方会透出一块深色方角，所以按区域裁开画三次，互不重叠 */
#include "../pn_widgets.h"

static bool cross(lv_area_t *r, const lv_area_t *a, const lv_area_t *b)
{
    r->x1 = LV_MAX(a->x1, b->x1); r->y1 = LV_MAX(a->y1, b->y1);
    r->x2 = LV_MIN(a->x2, b->x2); r->y2 = LV_MIN(a->y2, b->y2);
    return r->x1 <= r->x2 && r->y1 <= r->y2;
}

static void draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    pn_bubble_kind_t kind = (pn_bubble_kind_t)(uintptr_t)lv_event_get_user_data(e);
    const int32_t R = DP(PN_R_BUBBLE);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    const lv_color32_t tint = lv_obj_get_style_recolor_recursive(o, LV_PART_MAIN);     /* 按下时的变色 */
    d.bg_color = lv_color_mix(lv_color_make(tint.red, tint.green, tint.blue), lv_obj_get_style_bg_color(o, LV_PART_MAIN), tint.alpha);
    d.bg_opa = lv_obj_get_style_opa_recursive(o, LV_PART_MAIN);

    /* 尖角所在的 R×R 方块，和剩下的「上（或下）一整条」「同一条里的另一边」 */
    bool bottom = kind != PN_BUB_SUG, right = kind == PN_BUB_ME;
    lv_area_t q = a, band = a, rest = a;
    if (bottom) { q.y1 = a.y2 - R + 1; band.y2 = q.y1 - 1; rest.y1 = q.y1; }
    else { q.y2 = a.y1 + R - 1; band.y1 = q.y2 + 1; rest.y2 = q.y2; }
    if (right) { q.x1 = a.x2 - R + 1; rest.x2 = q.x1 - 1; }
    else { q.x2 = a.x1 + R - 1; rest.x1 = q.x2 + 1; }

    const lv_area_t clip = layer->_clip_area;
    const lv_area_t *part[3] = { &band, &rest, &q };
    for (int i = 0; i < 3; i++) {
        if (!cross(&layer->_clip_area, &clip, part[i])) continue;
        d.radius = i == 2 ? DP(PN_R_BUBBLE_S) : R;
        lv_draw_rect(layer, &d, &a);
    }
    layer->_clip_area = clip;
}

lv_obj_t *pn_bubble(lv_obj_t *parent, pn_bubble_kind_t kind)
{
    lv_obj_t *o = pn_box(parent);
    lv_obj_set_style_bg_color(o, pn_c(kind == PN_BUB_AI ? PN_C_C2 : PN_C_LIGHT), 0);
    lv_obj_add_event_cb(o, draw, LV_EVENT_DRAW_MAIN, (void *)(uintptr_t)kind);
    return o;
}
