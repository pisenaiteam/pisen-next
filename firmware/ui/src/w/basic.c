/* 盒子、图标、点击变意图、进场动画 */
#include "../pn_widgets.h"
#include <string.h>

static lv_style_t s_press_dark, s_press_light;
static bool s_styles;

static void styles(void)
{
    if (s_styles) return;
    s_styles = true;
    /* 按下时整块（连字）往白或往黑偏一点：深底变亮、浅底变暗 */
    lv_style_init(&s_press_dark);
    lv_style_set_recolor(&s_press_dark, lv_color_white());
    lv_style_set_recolor_opa(&s_press_dark, 30);
    lv_style_init(&s_press_light);
    lv_style_set_recolor(&s_press_light, lv_color_black());
    lv_style_set_recolor_opa(&s_press_light, 50);
}

lv_obj_t *pn_box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_clickable(o, false);
    lv_obj_set_click_focusable(o, false);
    return o;
}

lv_obj_t *pn_fill(lv_obj_t *parent, uint32_t color, int r)
{
    lv_obj_t *o = pn_box(parent);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, pn_c(color), 0);
    if (r) lv_obj_set_style_radius(o, DP(r), 0);
    return o;
}

void pn_at(lv_obj_t *o, int x, int y, int w, int h)
{
    lv_obj_set_pos(o, DP(x), DP(y));
    lv_obj_set_size(o, DP(w), DP(h));
}

void pn_pos(lv_obj_t *o, int x, int y) { lv_obj_set_pos(o, DP(x), DP(y)); }

void pn_show(lv_obj_t *o, bool on)
{
    if (on == lv_obj_is_hidden(o)) lv_obj_set_hidden(o, !on);
}

void pn_bg(lv_obj_t *o, uint32_t color)
{
    if (!lv_color_eq(lv_obj_get_style_bg_color(o, 0), pn_c(color))) lv_obj_set_style_bg_color(o, pn_c(color), 0);
}

void pn_mid(lv_obj_t *label, int x, int cy, int align)
{
    lv_obj_set_pos(label, DP(x), DP(cy) - lv_font_get_line_height(lv_obj_get_style_text_font(label, 0)) / 2);
    if (align >= 0) lv_obj_set_style_translate_x(label, lv_pct(align ? -100 : -50), 0);
}

/* ---------- 图标 ---------- */

void pn_icon_set(lv_obj_t *o, uint8_t ic)
{
    char s[5] = "";
    if (ic && ic < PN_IC_COUNT) {
        uint32_t c = PN_ICON_CP(ic);
        s[0] = (char)(0xE0 | c >> 12); s[1] = (char)(0x80 | (c >> 6 & 0x3F)); s[2] = (char)(0x80 | (c & 0x3F));
    }
    if (strcmp(lv_label_get_text(o), s)) lv_label_set_text(o, s);
}

lv_obj_t *pn_icon(lv_obj_t *parent, uint8_t ic, int size, uint32_t color)
{
    lv_obj_t *o = lv_label_create(parent);
    lv_label_set_long_mode(o, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_font(o, pn_icon_font(size), 0);
    lv_obj_set_style_text_color(o, pn_c(color), 0);
    lv_label_set_text(o, "");
    lv_obj_set_size(o, DP(size), DP(size));
    pn_icon_set(o, ic);
    return o;
}

/* ---------- 点击 → 意图 ---------- */

static void tap_cb(lv_event_t *e)
{
    const pn_intent_t *in = lv_event_get_user_data(e);
    pn_send(in->type, in->a, in->b, in->s);
}

static void tap_free(lv_event_t *e) { lv_free(lv_event_get_user_data(e)); }

static pn_intent_t *tap_of(lv_obj_t *o)
{
    for (uint32_t i = 0; i < lv_obj_get_event_count(o); i++) {
        lv_event_dsc_t *d = lv_obj_get_event_dsc(o, i);
        if (lv_event_dsc_get_cb(d) == tap_cb) return lv_event_dsc_get_user_data(d);
    }
    return NULL;
}

void pn_on_tap(lv_obj_t *o, pn_intent_type_t type, int32_t a, const char *s)
{
    pn_intent_t *in = tap_of(o);
    if (!in) {
        in = lv_malloc(sizeof *in);
        lv_obj_add_event_cb(o, tap_cb, LV_EVENT_CLICKED, in);
        lv_obj_add_event_cb(o, tap_free, LV_EVENT_DELETE, in);
        styles();
        bool light = lv_color_brightness(lv_obj_get_style_bg_color(o, 0)) > 128 && lv_obj_get_style_bg_opa(o, 0) > 128;
        lv_obj_add_style(o, light ? &s_press_light : &s_press_dark, LV_STATE_PRESSED);
    }
    lv_memzero(in, sizeof *in);
    in->type = type;
    in->a = a;
    if (s) lv_strlcpy(in->s, s, sizeof in->s);
    lv_obj_set_clickable(o, true);
}

void pn_off_tap(lv_obj_t *o) { lv_obj_set_clickable(o, false); }

/* ---------- 进场 ---------- */

void pn_anim_bezier(lv_anim_t *a, float x1, float y1, float x2, float y2)
{
    lv_anim_set_path_cb(a, lv_anim_path_custom_bezier3);
    lv_anim_set_bezier3_param(a, (int16_t)(x1 * 1024), (int16_t)(y1 * 1024), (int16_t)(x2 * 1024), (int16_t)(y2 * 1024));
}

/* 一个动画同时管位移和透明度，省得两条各走各的 */
static void enter_exec(lv_anim_t *a, int32_t v)
{
    intptr_t k = (intptr_t)lv_anim_get_user_data(a);
    int dx = (int16_t)(k >> 16), dy = (int16_t)(k & 0xFFFF);
    lv_obj_t *o = a->var;
    if (dx) lv_obj_set_style_translate_x(o, dx * (1000 - v) / 1000, 0);
    if (dy) lv_obj_set_style_translate_y(o, dy * (1000 - v) / 1000, 0);
    /* 走到八成（约 1/4 的时间）就全不透明：剩下那段只差一两成，看不出来，却要一直按半透明混合着画 */
    lv_obj_set_style_opa(o, (lv_opa_t)LV_MIN(v * 255 / 800, 255), 0);
}

static void enter_done(lv_anim_t *a) { enter_exec(a, 1000); }

void pn_enter(lv_obj_t *o, int dx, int dy, uint32_t ms, uint32_t delay)
{
    if (!pn_motion()) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_user_data(&a, (void *)(intptr_t)((uint32_t)DP(dx) << 16 | ((uint32_t)DP(dy) & 0xFFFF)));
    lv_anim_set_custom_exec_cb(&a, enter_exec);
    lv_anim_set_completed_cb(&a, enter_done);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_delay(&a, delay);
    pn_anim_bezier(&a, .2f, .8f, .2f, 1.f);
    lv_anim_start(&a);
}
