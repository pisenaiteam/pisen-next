/* 会动的小零件：转圈、呼吸点、在听的竖条、在想的三个点、声波环、倒计时线。
 * 「减少动态效果」打开时只画静止的样子 */
#include "../pn_widgets.h"
#include <math.h>

/* 一直在动的东西：看不见就自己停，下次画到它再接着动。
 * 不然页面里藏着一个转圈，LVGL 就每 16 毫秒醒一次，什么也不画 */
typedef struct { lv_anim_exec_xcb_t exec; int32_t to; uint32_t ms; } loop_t;

static bool stopped(lv_obj_t *o, lv_anim_exec_xcb_t exec)
{
    if (pn_motion() && lv_obj_is_visible(o)) return false;
    lv_anim_delete(o, exec);
    return true;
}

static void drawn(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target_obj(e);
    const loop_t *k = lv_event_get_user_data(e);
    if (!pn_motion() || lv_anim_get(o, k->exec)) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, k->exec);
    lv_anim_set_values(&a, 0, k->to);
    lv_anim_set_duration(&a, k->ms);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_early_apply(&a, false);          /* 这一帧正画着，不许现在就去改它 */
    lv_anim_start(&a);
}

static void loop(lv_obj_t *o, const loop_t *k) { lv_obj_add_event_cb(o, drawn, LV_EVENT_DRAW_MAIN_BEGIN, (void *)k); }

/* ---------- 圆环进度、转圈 ---------- */

lv_obj_t *pn_arc(lv_obj_t *parent, int size, int width, uint32_t color, uint32_t track)
{
    lv_obj_t *o = lv_arc_create(parent);
    lv_obj_set_size(o, DP(size), DP(size));
    lv_obj_set_clickable(o, false);
    lv_arc_set_rotation(o, 270);
    lv_arc_set_bg_angles(o, 0, 360);
    lv_arc_set_range(o, 0, 1000);
    lv_arc_set_value(o, 0);
    lv_obj_set_style_arc_width(o, DP(width), LV_PART_MAIN);
    lv_obj_set_style_arc_color(o, pn_c(track), LV_PART_MAIN);
    lv_obj_set_style_arc_width(o, DP(width), LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(o, pn_c(color), LV_PART_INDICATOR);
    return o;
}

void pn_arc_set(lv_obj_t *o, int permille) { lv_arc_set_value(o, LV_CLAMP(0, permille, 1000)); }

static void spin(void *o, int32_t v) { if (!stopped(o, spin)) lv_arc_set_rotation(o, v); }
static const loop_t SPIN = { spin, 360, PN_MS_SPIN };

lv_obj_t *pn_spinner(lv_obj_t *parent, int size, int border, uint32_t color)
{
    lv_obj_t *o = pn_arc(parent, size, border, color, PN_C_BG);
    lv_obj_set_style_arc_opa(o, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_arc_set_value(o, 750);
    loop(o, &SPIN);
    return o;
}

/* ---------- 呼吸点 ---------- */

static void breath(void *o, int32_t v)
{
    int k = stopped(o, breath) ? 0 : v < 500 ? v : 1000 - v;    /* 0 → 500 → 0；停下来时是全亮的 */
    lv_obj_set_style_opa(o, (lv_opa_t)(255 - 166 * k / 500), 0);  /* 1 ↔ 0.35 */
}

static const loop_t BREATH = { breath, 1000, PN_MS_BREATH };

lv_obj_t *pn_dot(lv_obj_t *parent, int size, uint32_t color, bool br)
{
    lv_obj_t *o = pn_fill(parent, color, 0);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(o, DP(size), DP(size));
    if (br) loop(o, &BREATH);
    return o;
}

/* ---------- 竖条和三个点：一个对象自己画，每帧只脏这一小块 ---------- */

typedef struct { uint8_t n, w, gap, h; uint8_t level; int16_t phase; uint32_t color; } bars_t;

static void phase(void *o, int32_t v)
{
    if (stopped(o, phase)) return;
    ((bars_t *)lv_obj_get_user_data(o))->phase = (int16_t)v;
    lv_obj_invalidate(o);
}
static const loop_t WAVE = { phase, 1000, PN_MS_WAVE }, THINK = { phase, 1000, 1200 }, RINGS = { phase, 1000, PN_MS_BREATH };

static void blob(lv_layer_t *layer, lv_obj_t *o, uint32_t color, lv_opa_t opa, const lv_area_t *a)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = pn_c(color);
    d.bg_opa = (lv_opa_t)(lv_obj_get_style_opa_recursive(o, LV_PART_MAIN) * opa / 255);
    d.radius = LV_RADIUS_CIRCLE;
    lv_draw_rect(layer, &d, a);
}

static void bars_event(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target_obj(e);
    bars_t *b = lv_obj_get_user_data(o);
    if (lv_event_get_code(e) == LV_EVENT_DELETE) { lv_free(b); return; }
    if (lv_event_get_code(e) != LV_EVENT_DRAW_MAIN) return;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    int32_t mid = (a.y1 + a.y2) / 2;
    for (int i = 0; i < b->n; i++) {
        /* 各条错开 0.12 个周期（原型 v4.css:235），高度在 0.36–1 之间来回 */
        float t = sinf((b->phase / 1000.f - .12f * (float)i) * 6.2832f) * .5f + .5f;
        float k = (.36f + .64f * t) * (.25f + .75f * b->level / 100.f);
        int32_t h = LV_MAX((int32_t)(DP(b->h) * k), DP(b->w));
        lv_area_t r = { a.x1 + i * DP(b->w + b->gap), mid - h / 2, 0, mid + h / 2 };
        r.x2 = r.x1 + DP(b->w) - 1;
        blob(lv_event_get_layer(e), o, b->color, LV_OPA_COVER, &r);
    }
}

lv_obj_t *pn_bars(lv_obj_t *parent, int n, int w, int h, int gap, uint32_t color)
{
    lv_obj_t *o = pn_box(parent);
    bars_t *b = lv_malloc_zeroed(sizeof *b);
    *b = (bars_t){ .n = (uint8_t)n, .w = (uint8_t)w, .gap = (uint8_t)gap, .h = (uint8_t)h, .level = 100, .phase = 250, .color = color };
    lv_obj_set_user_data(o, b);
    lv_obj_set_size(o, DP(n * (w + gap) - gap), DP(h));
    lv_obj_add_event_cb(o, bars_event, LV_EVENT_ALL, NULL);
    loop(o, &WAVE);
    return o;
}

void pn_bars_level(lv_obj_t *o, int level) { ((bars_t *)lv_obj_get_user_data(o))->level = (uint8_t)LV_CLAMP(0, level, 100); lv_obj_invalidate(o); }

static void think_event(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target_obj(e);
    bars_t *b = lv_obj_get_user_data(o);
    if (lv_event_get_code(e) == LV_EVENT_DELETE) { lv_free(b); return; }
    if (lv_event_get_code(e) != LV_EVENT_DRAW_MAIN) return;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    for (int i = 0; i < 3; i++) {
        float t = sinf((b->phase / 1000.f - .167f * (float)i) * 6.2832f) * .5f + .5f;
        lv_area_t r = { a.x1 + i * DP(15), a.y1, 0, a.y2 };
        r.x2 = r.x1 + DP(9) - 1;
        blob(lv_event_get_layer(e), o, b->color, (lv_opa_t)(255 * (.3f + .7f * t)), &r);
    }
}

lv_obj_t *pn_think(lv_obj_t *parent, uint32_t color)
{
    lv_obj_t *o = pn_box(parent);
    bars_t *b = lv_malloc_zeroed(sizeof *b);
    b->color = color;
    b->phase = 250;
    lv_obj_set_user_data(o, b);
    lv_obj_set_size(o, DP(39), DP(9));
    lv_obj_add_event_cb(o, think_event, LV_EVENT_ALL, NULL);
    loop(o, &THINK);
    return o;
}

/* ---------- 声波环 ---------- */

static void rings_event(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target_obj(e);
    bars_t *b = lv_obj_get_user_data(o);
    if (lv_event_get_code(e) == LV_EVENT_DELETE) { lv_free(b); return; }
    if (lv_event_get_code(e) != LV_EVENT_DRAW_MAIN) return;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.color = pn_c(b->color);
    d.width = DP(2.5);
    d.center.x = (a.x1 + a.x2) / 2;
    d.center.y = (a.y1 + a.y2) / 2;
    d.start_angle = 0;
    d.end_angle = 360;
    lv_opa_t base = lv_obj_get_style_opa_recursive(o, LV_PART_MAIN);
    for (int i = 0; i < 4; i++) {
        int t = (b->phase + i * 250) % 1000;                 /* 四圈各差四分之一 */
        d.radius = (uint16_t)(lv_area_get_width(&a) / 2 * (304 + 696 * t / 1000) / 1000);   /* 0.35 → 1.15 倍 */
        d.opa = (lv_opa_t)(base * (230 * (1000 - t) / 1000) / 255);
        lv_draw_arc(lv_event_get_layer(e), &d);
    }
}

/* size 是原始直径；画到 1.15 倍，所以对象本身按 1.15 倍开 */
lv_obj_t *pn_rings(lv_obj_t *parent, int cx, int cy, int size, uint32_t color)
{
    lv_obj_t *o = pn_box(parent);
    bars_t *b = lv_malloc_zeroed(sizeof *b);
    b->color = color;
    b->phase = 120;
    int32_t full = DP(size) * 23 / 20;
    lv_obj_set_user_data(o, b);
    lv_obj_set_size(o, full, full);
    lv_obj_set_pos(o, DP(cx) - full / 2, DP(cy) - full / 2);
    lv_obj_add_event_cb(o, rings_event, LV_EVENT_ALL, NULL);
    loop(o, &RINGS);
    return o;
}

/* ---------- 倒计时线 ---------- */

lv_obj_t *pn_line_timer(lv_obj_t *parent, int w, uint32_t color)
{
    lv_obj_t *o = pn_progress(parent, w, 3, color, PN_C_BG);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    return o;
}

void pn_line_timer_set(lv_obj_t *o, int permille)
{
    pn_show(o, permille > 0);
    pn_progress_set(o, permille);
}
