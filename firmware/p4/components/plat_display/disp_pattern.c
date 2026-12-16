/* disp_pattern.c —— 测试图。一个盖住全屏的对象，放在系统层，界面照常在底下跑 */
#include "disp_priv.h"
#include <string.h>

#define COLS 12                 /* 和触摸的感应节点一样多（调研 08 §3.6：12 × 16） */
#define ROWS 16
#define CW (PLAT_DISPLAY_W / COLS)
#define CH (PLAT_DISPLAY_H / ROWS)

static lv_obj_t *s_obj;
static bool s_grid;
static bool s_hit[COLS * ROWS];

static lv_area_t cell(int i)
{
    int x = i % COLS * CW, y = i / COLS * CH;
    return (lv_area_t){ x, y, x + CW - 1, y + CH - 1 };
}

static void grid_draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.border_width = 1;
    d.border_color = lv_color_hex(0x606060);
    for (int i = 0; i < COLS * ROWS; i++) {
        lv_area_t a = cell(i);
        d.bg_color = lv_color_hex(s_hit[i] ? 0x00A040 : 0);
        lv_draw_rect(l, &d, &a);
    }
}

/* 只认报上来的点，不在两点之间连线：连了就看不出哪一格真的没感应 */
static void grid_touch(lv_event_t *e)
{
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    int i = p.y / CH * COLS + p.x / CW;
    if (i < 0 || i >= COLS * ROWS || s_hit[i]) return;
    s_hit[i] = true;
    lv_area_t a = cell(i);
    lv_obj_invalidate_area(s_obj, &a);
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t rgb)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_style_bg_color(o, lv_color_hex(rgb), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

void disp_pattern_set(plat_pattern_t kind, uint32_t rgb)
{
    if (s_obj) lv_obj_delete(s_obj);
    s_obj = NULL;
    s_grid = kind == PLAT_PAT_GRID;
    if (kind == PLAT_PAT_NONE) return;
    s_obj = box(lv_display_get_layer_sys(plat_display_get()), 0, 0, PLAT_DISPLAY_W, PLAT_DISPLAY_H, kind == PLAT_PAT_FILL ? rgb : 0);
    if (kind == PLAT_PAT_GRAD) {
        static const uint32_t to[] = { 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFFFF };
        for (int i = 0; i < 4; i++) {
            lv_obj_t *o = box(s_obj, 0, i * PLAT_DISPLAY_H / 4, PLAT_DISPLAY_W, PLAT_DISPLAY_H / 4, 0);
            lv_obj_set_style_bg_grad_color(o, lv_color_hex(to[i]), 0);
            lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_HOR, 0);
        }
    } else if (s_grid) {
        memset(s_hit, 0, sizeof(s_hit));
        lv_obj_add_event_cb(s_obj, grid_draw, LV_EVENT_DRAW_MAIN, NULL);
        lv_obj_add_event_cb(s_obj, grid_touch, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(s_obj, grid_touch, LV_EVENT_PRESSING, NULL);
    }
}

int disp_pattern_hits(void)
{
    int n = 0;
    for (int i = 0; i < COLS * ROWS; i++) n += s_hit[i];
    return s_grid ? n : PN_E_STATE;
}
