/* 界面测试共用：起一份真界面，把它发出来的意图记下来 */
#pragma once
#include "pn_test.h"
#include "stage.h"
#include "pn_ui_int.h"

#define FONTS "firmware/ui/fonts"

static lv_display_t *s_disp;
static pn_ui_t *ui;
static pn_model_t M;
static pn_intent_t got[64];
static int n_got, n_touch, n_flush;

static void on_intent(void *u, const pn_intent_t *in)
{
    if (in->type == PN_IN_TOUCH) n_touch++;
    else if (n_got < 64) got[n_got++] = *in;
}
static void on_flush(lv_event_t *e) { n_flush++; }

/* 交给界面的是一份临时的，用完马上释放：界面要是偷偷留了指针，地址检查会报 */
static inline void push(void)
{
    static uint32_t rev;
    stage_bump(&M, ++rev);
    pn_model_t *t = malloc(sizeof *t);
    memcpy(t, &M, sizeof *t);
    pn_ui_update(ui, t);
    free(t);
}

static inline void fresh(void) { n_got = n_touch = 0; }

/* 换页或换弹层，等它停稳 */
static inline void go(pn_page_t page, pn_overlay_t ov)
{
    static uint32_t seq;
    M.nav.page = page;
    M.nav.ov = ov;
    M.nav.page_seq = M.nav.ov_seq = ++seq;
    push();
    stage_run(1000);
    fresh();
}

static inline void begin(void)
{
    if (!s_disp) {
        setvbuf(stdout, NULL, _IONBF, 0);                  /* 第一次 printf 会占一块缓冲，混进漏没漏的账里 */
        s_disp = stage_init();
        lv_display_add_event_cb(s_disp, on_flush, LV_EVENT_FLUSH_START, NULL);
    }
    stage_model(&M);
    ui = pn_ui_create(&(pn_ui_cfg_t){ .disp = s_disp, .intent = on_intent, .font_dir = FONTS });
    if (!ui) { printf("界面起不来：要在源码根目录跑，字体在 %s\n", FONTS); exit(1); }
}

/* 拆掉以后堆要回到上一例拆完时的样子，多出来的就是漏的。第一次不比：LVGL 有些东西头一回用才建 */
static inline void end(void)
{
    static size_t was;
    static int n;
    stage_release();
    pn_ui_destroy(ui);
    ui = NULL;
    size_t now = stage_heap();
    if (n++ > 1) CHECK_INT(now, was);
    was = now;
}

static inline void swipe(int x0, int y0, int x1, int y1)
{
    stage_press(x0, y0);
    stage_move(x1, y1);
    stage_release();
    stage_run(300);
}

static inline void tap_obj(lv_obj_t *o)
{
    lv_area_t a;
    lv_obj_update_layout(o);
    lv_obj_get_coords(o, &a);
    stage_tap(LP((a.x1 + a.x2) / 2), LP((a.y1 + a.y2) / 2));
    stage_run(200);
}

/* 从上次 fresh 以来恰好发了这一条（不算「有触摸」） */
#define ONLY(t, a_) do { CHECK_INT(n_got, 1); CHECK_INT(got[0].type, t); CHECK_INT(got[0].a, a_); fresh(); } while (0)
#define NOTHING()   do { CHECK_INT(n_got, 0); fresh(); } while (0)
