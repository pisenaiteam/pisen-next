/*
 * plat_display.h —— P4 的屏、触摸、图形库接入。
 *
 * 屏参数没到齐（panel_dxq325101.c）、没装屏、或者屏起不来时走「无屏模式」：屏不上电、不发命令，
 * 图形库照常画进一块内存，界面、自检、截图都能用，只有 PN_CAP_SCREEN / PN_CAP_TOUCH 是假。
 *
 * 尺寸是真屏的 768×1024；逻辑 480×640 乘 1.6 由界面自己做（docs/01 D7）。
 */
#pragma once
#include "lvgl.h"
#include "plat_common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PLAT_DISPLAY_W 768
#define PLAT_DISPLAY_H 1024

/* 只调一次，在 nvs_flash_init() 和 bsp_init() 之后。会等：有屏约 300 ms 加初始化命令的时间；
 * 插着电而 bsp 还不让点屏时最多再等 3 秒。
 * 返回非 ESP_OK 只有一种情况：图形库起不来（内存不够）。没有屏不算失败。 */
esp_err_t plat_display_init(void);

/* 图形库任务之外的任何线程动界面前后都要用，不要直接用适配层的锁（那样会排不上队）。同一线程可以重复上锁。
 * timeout_ms < 0 一直等。画面在动时要等当前这一帧画完，最多约两帧（33 ms），所以核心线程里不要拿这把锁 */
bool plat_display_lock(int32_t timeout_ms);
void plat_display_unlock(void);
lv_display_t *plat_display_get(void);

/* pn_sys_port_t.screen 直接转到这里。马上返回，后一次盖掉前一次；真正的动作在屏任务里做。
 * 亮、暗：都是亮度 pct（0–100）；常显：同上，另发常显命令（有资料时）；灭：停刷新、屏断电、拆 DSI。 */
int plat_display_screen(pn_screen_t mode, uint8_t pct);
/* 实际做到哪一步了。回 PN_SCR_OFF 才说明屏和 DSI 都断电了、可以轻睡 */
pn_screen_t plat_display_now(void);
/* 没有屏的原因，给自检和日志看；有屏回空串 */
const char *plat_display_why(void);
/* 真 = 开机时电太低没让点屏，现在充够了：空闲时重启一次就有屏。
 * 中途换不上去：界面的对象都挂在无屏那块显示上 */
bool plat_display_wants_reboot(void);

/* ---------- 给自检、产线、远程看界面用。除了 plat_display_tap() 都会等：不许在图形库的回调里调，也不许拿着上面那把锁调 ---------- */

/* 当成手指点一下（终点等于起点）或划一下，物理像素，没有屏也行。任何线程都能调，马上返回；
 * ms 里从起点匀速移到终点，然后放开。灭着回 PN_E_STATE，上一下还没做完回 PN_E_AGAIN */
int plat_display_tap(uint16_t x, uint16_t y, uint16_t x2, uint16_t y2, uint16_t ms);

/* 截图：先拷一份再逐行交出来，回调里可以慢慢发。px 是小端 RGB565。回调返回假就停，回 PN_E_CANCELLED。
 * 有屏而屏灭着时没有画面，回 PN_E_STATE；无屏模式灭着时给的是灭之前的最后一帧 */
typedef bool (*plat_display_row_cb)(void *u, uint16_t y, const uint16_t *px, uint16_t n);
int plat_display_shot(plat_display_row_cb cb, void *u);

/* 测试图，盖在所有界面上面 */
typedef enum {
    PLAT_PAT_NONE = 0,      /* 撤掉 */
    PLAT_PAT_FILL,          /* 纯色 arg = 0xRRGGBB */
    PLAT_PAT_GRAD,          /* 红、绿、蓝、灰四条渐变 */
    PLAT_PAT_GRID,          /* 触摸网格 12×16，划过的格子变绿 */
    PLAT_PAT_BARS,          /* DSI 控制器自己出的彩条，不经过内存和图形库；期间界面不动。arg 0 竖条 1 横条。
                             * 没有屏回 PN_E_UNSUPPORTED，屏灭着回 PN_E_STATE */
} plat_pattern_t;
int plat_display_pattern(plat_pattern_t kind, uint32_t arg);
int plat_display_grid_hits(void);       /* 网格图里划到了几格（共 192），没开着网格图回 PN_E_STATE */

typedef struct {
    uint32_t chip;                      /* 应为 0xCACA220E */
    uint32_t fw, project;
    uint16_t res_x, res_y;
    uint8_t tx, rx;                     /* 应为 12、16 */
} plat_touch_info_t;
int plat_display_touch_info(plat_touch_info_t *out);            /* 没有触摸回 PN_E_UNSUPPORTED */
int plat_display_touch_raw(uint16_t *out, size_t n);            /* 厂测：互容原始值，n = tx × rx = 192。测的时候手要离开屏 */

typedef struct {
    uint32_t frames, slow;              /* 画了几帧；其中超过 33 ms 的 */
    uint16_t fps;                       /* 最近一秒 */
    uint16_t avg_ms, max_ms;
    uint32_t on_fail;                   /* 亮屏失败次数 */
    uint16_t on_ms, off_ms;             /* 最近一次亮屏、灭屏用了多久 */
    struct { uint32_t irq, frames, bad_sum, io_err, reinit, lost; } touch;
} plat_display_stats_t;
void plat_display_stats(plat_display_stats_t *out);

/* 产线用：屏是好的、触摸坏了的机器，写了这个标志就不靠触摸应答来判断装没装屏。存 NVS，下次开机生效 */
int plat_display_force(bool on);

#ifdef __cplusplus
}
#endif
