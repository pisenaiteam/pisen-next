/* 二维码、录音波形 */
#include "../pn_widgets.h"
#include "lvgl_private.h"
#include <string.h>

/* LVGL 9.6.0 的画布析构里多写了一个 &，把「指针的地址」当图片去清缓存，每删一个二维码就报一次 invalid magic。
 * 这里先把缓冲收掉，它看到空指针就直接返回 */
static void qr_delete(lv_event_t *e)
{
    lv_canvas_t *c = lv_event_get_target(e);
    lv_image_cache_drop(c->draw_buf);
    lv_draw_buf_destroy(c->draw_buf);
    c->draw_buf = NULL;
}

lv_obj_t *pn_qr(lv_obj_t *parent, int size, uint32_t dark, uint32_t light)
{
    lv_obj_t *o = lv_qrcode_create(parent);
    lv_obj_add_event_cb(o, qr_delete, LV_EVENT_DELETE, NULL);
    lv_qrcode_set_size(o, DP(size));
    lv_qrcode_set_dark_color(o, pn_c(dark));
    lv_qrcode_set_light_color(o, pn_c(light));
    return o;
}

/* 空串时藏起来；太长编不下时返回 false，也藏起来 */
bool pn_qr_set(lv_obj_t *o, const char *text)
{
    bool ok = text[0] && lv_qrcode_update(o, text, (uint32_t)strlen(text)) == LV_RESULT_OK;
    pn_show(o, ok);
    return ok;
}

typedef struct { uint8_t lv[PN_WAVE_N]; uint32_t color; } wave_t;

static void wave_event(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target_obj(e);
    wave_t *w = lv_obj_get_user_data(o);
    if (lv_event_get_code(e) == LV_EVENT_DELETE) { lv_free(w); return; }
    if (lv_event_get_code(e) != LV_EVENT_DRAW_MAIN) return;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    const int32_t W = lv_area_get_width(&a), H = lv_area_get_height(&a), bar = DP(7), mid = (a.y1 + a.y2) / 2;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = pn_c(w->color);
    d.bg_opa = lv_obj_get_style_opa_recursive(o, LV_PART_MAIN);
    d.radius = LV_RADIUS_CIRCLE;
    for (int i = 0; i < PN_WAVE_N; i++) {
        int32_t h = LV_MAX(H * w->lv[i] / 100, bar);      /* 没声音也留一颗圆点，看得出还在录 */
        lv_area_t r = { a.x1 + (W - bar) * i / (PN_WAVE_N - 1), mid - h / 2, 0, mid + h / 2 };
        r.x2 = r.x1 + bar - 1;
        lv_draw_rect(lv_event_get_layer(e), &d, &r);
    }
}

lv_obj_t *pn_wave(lv_obj_t *parent, int w, int h, uint32_t color)
{
    lv_obj_t *o = pn_box(parent);
    wave_t *s = lv_malloc_zeroed(sizeof *s);
    s->color = color;
    lv_obj_set_user_data(o, s);
    lv_obj_set_size(o, DP(w), DP(h));
    lv_obj_add_event_cb(o, wave_event, LV_EVENT_ALL, NULL);
    return o;
}

void pn_wave_set(lv_obj_t *o, const uint8_t lv[PN_WAVE_N])
{
    memcpy(((wave_t *)lv_obj_get_user_data(o))->lv, lv, PN_WAVE_N);
    lv_obj_invalidate(o);
}
