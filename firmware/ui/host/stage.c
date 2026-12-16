#include "stage.h"
#include <malloc/malloc.h>
#include <sanitizer/allocator_interface.h>
#include <string.h>

#define STRIP 50         /* 和 P4 一样按 50 行一条画，跨条的毛病才看得出来 */

uint16_t stage_fb[STAGE_W * STAGE_H];
static _Atomic uint32_t s_now;       /* 核心那条线程叫醒界面时也要看钟 */
static struct { int x, y; bool down; } s_ptr;

static uint32_t tick(void) { return s_now; }

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    const uint16_t *s = (const uint16_t *)px;
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++, s += w) memcpy(&stage_fb[y * STAGE_W + a->x1], s, (size_t)w * 2);
    lv_display_flush_ready(d);
}

static void read_ptr(lv_indev_t *i, lv_indev_data_t *d)
{
    (void)i;
    d->point.x = s_ptr.x * 8 / 5;
    d->point.y = s_ptr.y * 8 / 5;
    d->state = s_ptr.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

lv_display_t *stage_init(void)
{
    static uint16_t buf[STAGE_W * STRIP] __attribute__((aligned(64)));
    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(STAGE_W, STAGE_H);
    lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    lv_indev_t *in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(in, read_ptr);
    return d;
}

void stage_run(int ms) { for (int t = 0; t < ms; t += 4) { s_now += 4; lv_timer_handler(); } }
void stage_press(int x, int y) { s_ptr.x = x; s_ptr.y = y; s_ptr.down = true; stage_run(40); }
void stage_release(void) { s_ptr.down = false; stage_run(40); }
void stage_tap(int x, int y) { stage_press(x, y); stage_release(); }
void stage_move(int x, int y)
{
    int x0 = s_ptr.x, y0 = s_ptr.y;
    for (int i = 1; i <= 12; i++) { s_ptr.x = x0 + (x - x0) * i / 12; s_ptr.y = y0 + (y - y0) * i / 12; stage_run(10); }
}

size_t stage_heap(void)
{
#if __has_feature(address_sanitizer)      /* 地址检查版换过分配器，要问它自己 */
    return __sanitizer_get_current_allocated_bytes();
#else
    malloc_statistics_t st;
    malloc_zone_statistics(NULL, &st);
    return st.size_in_use;
#endif
}
