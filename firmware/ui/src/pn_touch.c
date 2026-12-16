/*
 * pn_touch.c —— 触摸入口。包在触摸设备的读取函数外面，先于 LVGL 看到每一个点：
 * 手势在这里认，认出来就发意图，并让 LVGL 把这次按压作废（不会再变成点击）。
 */
#include "pn_ui_int.h"
#include "pn_gest.h"
#include <string.h>

#define TOUCH_EVERY 1000   /* 手指一直在动时，隔这么久重置一次熄屏计时 */
#define AFTER_DRAG  80     /* 拖完紧跟着的一下不算（调研 01 §2.8） */

static struct {
    lv_indev_t *indev;
    lv_indev_read_cb_t orig;
    pn_gest_t g;
    bool down, eaten;
    int32_t px0, py0;
    uint32_t t_touch, t_drag, t_guard, guard_ms;
} T;

static void eat(void)
{
    lv_indev_wait_release(T.indev);
    T.eaten = true;
}

void pn_touch_cancel(void) { if (T.indev && T.down && !T.eaten) eat(); }

void pn_touch_swapped(bool page)
{
    if (!T.down) return;
    if (page || T.g.st == PN_GS_OPEN) T.g.st = PN_GS_IDLE;
    pn_touch_cancel();
}

void pn_touch_guard(uint32_t ms) { T.t_guard = lv_tick_get(); T.guard_ms = ms; }

static void on_down(int x, int y, const lv_point_t *pt)
{
    const pn_sys_vm_t *s = pn_sys();
    const pn_nav_vm_t *n = pn_nav();
    const pn_view_t *pg = pn_live_page(), *ov = pn_live_overlay();
    T.down = true;
    T.eaten = false;
    T.px0 = pt->x;
    T.py0 = pt->y;
    T.g.st = PN_GS_IDLE;
    if (n->touch_lock) { T.eaten = true; return; }
    pn_send(PN_IN_TOUCH, 0, 0, NULL);
    T.t_touch = lv_tick_get();
    /* 熄着的时候碰一下只点亮，别顺手点中底下的东西 */
    if (s->screen == PN_SCR_OFF || s->screen == PN_SCR_AOD || n->page == PN_PG_AOD) { T.eaten = true; return; }
    if (lv_tick_elaps(T.t_drag) < AFTER_DRAG || lv_tick_elaps(T.t_guard) < T.guard_ms) { T.eaten = true; return; }

    lv_point_t p = *pt;
    lv_obj_t *hit = lv_indev_search_obj(lv_display_get_screen_active(lv_indev_get_display(T.indev)), &p);
    if (hit && lv_obj_check_type(hit, &lv_slider_class)) return;       /* 滑条：手势全让开 */
    uint16_t f = pg ? pg->def->flags : 0;
    bool cc = n->ov == PN_OV_CC;
    pn_gest_ctx_t c = {
        .tabs = (f & PN_VF_TABBAR) && !ov,
        .back = (f & PN_VF_BACK) || ov,
        .home = (f & PN_VF_HOME) && !cc,
        .cc_open = (f & PN_VF_CC) && !ov,
        .cc_close = cc,
        .drag = pg && pg->def->drag && !ov,
    };
    pn_gest_down(&T.g, &c, x, y);
}

static bool drag(pn_drag_ph_t ph, const lv_point_t *pt)
{
    pn_view_t *pg = pn_live_page();
    if (!pg || !pg->def->drag) return false;
    pn_drag_t d = { .ph = ph, .x0 = T.g.x0, .y0 = T.g.y0, .dy = T.g.dy, .px_dy = pt->y - T.py0 };
    pn_drag_rt_t r = pg->def->drag(pg, &d);
    if (ph == PN_DRAG_BEGIN) pn_gest_answer(&T.g, r == PN_DRAG_MINE, r == PN_DRAG_CC);
    return r == PN_DRAG_MINE;
}

static void on_move(int x, int y, const lv_point_t *pt)
{
    if (T.g.moved && lv_tick_elaps(T.t_touch) >= TOUCH_EVERY) { T.t_touch = lv_tick_get(); pn_send(PN_IN_TOUCH, 0, 0, NULL); }
    switch (pn_gest_move(&T.g, x, y, lv_indev_get_scroll_obj(T.indev) != NULL)) {
    case PN_GE_NONE:     return;
    case PN_GE_ASK:      if (drag(PN_DRAG_BEGIN, pt)) eat(); return;
    case PN_GE_DRAG:     drag(PN_DRAG_MOVE, pt); return;
    case PN_GE_BACK:     pn_send(PN_IN_BACK, 0, 0, NULL); break;
    case PN_GE_HOME:     pn_send(PN_IN_HOME, 0, 0, NULL); break;
    case PN_GE_TAB_PREV: pn_send(PN_IN_TAB, -1, 0, NULL); break;
    case PN_GE_TAB_NEXT: pn_send(PN_IN_TAB, 1, 0, NULL); break;
    case PN_GE_CC_OPEN:  pn_send(PN_IN_CC, 1, 0, NULL); break;
    case PN_GE_CC_CLOSE: pn_send(PN_IN_CC, 0, 0, NULL); break;
    case PN_GE_DRAG_END: return;
    }
    eat();
}

static void on_up(const lv_point_t *pt)
{
    bool drifted = T.g.moved && !T.eaten && !lv_indev_get_scroll_obj(T.indev);
    bool fired = T.g.st == PN_GS_DONE;
    if (pn_gest_up(&T.g) == PN_GE_DRAG_END) { drag(PN_DRAG_END, pt); fired = true; }
    if (drifted) lv_indev_wait_release(T.indev);      /* 手指滑开了又没滚动：LVGL 会当成点击，这里拦掉 */
    if (fired) T.t_drag = lv_tick_get();
    T.down = T.eaten = false;
}

static void read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    T.orig(indev, data);
    lv_point_t p = data->point;
    if (data->state == LV_INDEV_STATE_PRESSED) {
        if (!T.down) on_down(LP(p.x), LP(p.y), &p);
        else on_move(LP(p.x), LP(p.y), &p);
        if (T.eaten) data->state = LV_INDEV_STATE_RELEASED;
    } else if (T.down) {
        on_up(&p);
    }
}

static void on_indev_gone(lv_event_t *e) { (void)e; T.indev = NULL; }

/* 触摸设备可能比界面晚注册，所以每次更新都来看一眼 */
void pn_touch_attach(lv_display_t *disp)
{
    if (T.indev) return;
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) {
        if (lv_indev_get_type(i) != LV_INDEV_TYPE_POINTER || lv_indev_get_display(i) != disp) continue;
        lv_memzero(&T, sizeof T);
        T.indev = i;
        T.orig = lv_indev_get_read_cb(i);
        T.t_drag = T.t_guard = lv_tick_get() - 100000;
        lv_indev_set_read_cb(i, read_cb);
        lv_indev_set_scroll_limit(i, (uint8_t)DP(PN_G_SLOP));
        lv_indev_add_event_cb(i, on_indev_gone, LV_EVENT_DELETE, NULL);
        return;
    }
}

void pn_touch_detach(void)
{
    if (!T.indev) return;
    lv_indev_set_read_cb(T.indev, T.orig);
    lv_indev_remove_event_cb_with_user_data(T.indev, on_indev_gone, NULL);
    T.indev = NULL;
}
