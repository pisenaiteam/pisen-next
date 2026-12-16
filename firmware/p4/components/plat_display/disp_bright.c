/*
 * disp_bright.c —— 亮度命令和屏功率上限。规则和出处在 disp_load.h，上限由 bsp 按电量给。
 *
 * 变亮的那一帧，在切过去之前就先把亮度压下来；画面变暗后，由屏任务隔一会儿再放回去，免得一闪一闪。
 * 调用方都持有图形库的锁：DSI 命令通道自己没有锁，两个任务同时发会乱。上电那一步不用：图形库停着。
 */
#include "bsp.h"
#include "disp_load.h"
#include "disp_priv.h"

static const panel_profile_t *s_p;
static bool s_on;
static uint8_t s_want, s_sent;
static uint32_t s_lit;                  /* 现在这一帧的点亮比例 */
static uint32_t s_hold;                 /* 算亮度用的：跟着变大，等 tick 才跟着变小 */

static bool update(void)
{
    if (!s_on) return true;
    bl_caps_t c;
    bsp_caps_get(&c);
    uint8_t pct = disp_cap_pct(s_hold, c.screen_mw, s_want < c.bright_pct ? s_want : c.bright_pct);
    if (pct != s_sent) {
        uint8_t b[2];
        size_t n = panel_bright(s_p, pct, b);
        if (!disp_link_cmd(s_p->cmd_bright, b, n)) return false;
        s_sent = pct;
    }
    bsp_load(BSP_LOAD_SCREEN, (int)disp_mw(s_hold, pct) + 1);   /* 0 的意思是灭着 */
    return true;
}

void disp_bright_want(uint8_t pct) { s_want = pct; update(); }
void disp_bright_tick(void) { s_hold = s_lit; update(); }

void disp_bright_lit(uint32_t lit)
{
    s_lit = lit;
    if (s_lit > s_hold) { s_hold = s_lit; update(); }
}
void disp_bright_frame(const uint16_t *fb) { disp_bright_lit(disp_lit(fb, s_p->hres, s_p->vres)); }

bool disp_bright_on(const panel_profile_t *p)
{
    s_p = p;
    s_on = true;
    s_sent = 0xFF;                      /* 屏刚上电，一定要发一次 */
    s_lit = s_hold = 0;
    return update();
}

void disp_bright_off(void)
{
    if (s_on) bsp_load(BSP_LOAD_SCREEN, 0);
    s_on = false;
}
