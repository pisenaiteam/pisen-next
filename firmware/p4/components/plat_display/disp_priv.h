/* disp_priv.h —— plat_display 内部各文件之间的接口 */
#pragma once
#include "disp_plan.h"
#include "esp_lcd_types.h"
#include "panel_profile.h"
#include "plat_display.h"

/* plat_display.c：plat_display_init() 用真屏的参数表和 NVS 标志调它。
 * 单独露出来，是为了 test_apps 在仿真器里用一份编的参数走一遍有屏的那条路。 */
esp_err_t plat_display_start(const panel_profile_t *p, bool force);

/* disp_power.c：电源开关、GPIO6 的脉冲、GPIO17 复位 */
esp_err_t disp_power_init(void);
bool disp_power_act(dp_act_t a);
void disp_wait_us(uint32_t us);

/* disp_link.c：DSI */
bool disp_link_on(const panel_profile_t *p);
void disp_link_off(bool keep_room);                 /* keep_room：占住帧缓冲的位置，等下次亮屏 */
bool disp_link_video(void);
bool disp_link_cmd(uint8_t cmd, const uint8_t *d, size_t n);
bool disp_link_seq(const panel_seq_t *s);
bool disp_link_bars(int kind);                      /* 0 竖条 1 横条 −1 关。图形库要先停住，见 plat_display.c 的 bars() */
esp_lcd_panel_handle_t disp_link_panel(void);
esp_lcd_panel_io_handle_t disp_link_io(void);
const uint16_t *disp_link_front(void);              /* 正在往屏上送的那一帧 */

/* disp_bright.c。调用方都持有图形库的锁 */
void disp_bright_want(uint8_t pct);
bool disp_bright_on(const panel_profile_t *p);      /* 屏刚初始化完 */
void disp_bright_off(void);
void disp_bright_frame(const uint16_t *fb);         /* 马上要切到这一帧 */
void disp_bright_lit(uint32_t lit);                 /* 同上，直接给点亮比例（千分比） */
void disp_bright_tick(void);                        /* 亮着时隔一会儿调一次：画面变暗了就放回亮度，电量档变了就跟着变 */

/* disp_touch.c：GPIO49–52 */
void disp_touch_init(const panel_profile_t *p);
bool disp_touch_release(void);                      /* 放开复位 */
bool disp_touch_on(void);                           /* 真 = 0x58 有应答 */
void disp_touch_off(void);
bool disp_touch_ok(void);
void disp_touch_read(lv_indev_t *indev, lv_indev_data_t *data);
void disp_touch_stats(plat_display_stats_t *out);

/* disp_pattern.c：调用方持有图形库的锁 */
void disp_pattern_set(plat_pattern_t kind, uint32_t rgb);
int disp_pattern_hits(void);
