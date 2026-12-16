/* bsp 内部各文件之间用的东西，不对外 */
#pragma once
#include "bsp.h"
#include "driver/gpio.h"

#define BSP_NVS_NS  "pn_fac"        /* 出厂项。恢复出厂也不擦 */

/* 深睡时要锁住的脚（调研 09 §3.2 的表）。锁能跨过复位，所以启动时要先配成一样的状态再逐只解开 */
#define BSP_LOCK_MASK ((BSP_P4_SPARE_MASK & 0xFFFFULL) | BIT64(BSP_P4_ELV_CTRL) | BIT64(BSP_P4_PWR_KILL) \
    | BIT64(BSP_P4_MOTOR_EN) | BIT64(BSP_P4_DISP_EN) | BIT64(BSP_P4_DISP_VCI_EN) | BIT64(BSP_P4_AMP_SD) \
    | BIT64(BSP_P4_PDM_CLK) | BIT64(BSP_P4_SD_PWR_EN_N) \
    | BIT64(BSP_P4_I2S_DOUT) | BIT64(BSP_P4_I2S_BCLK) | BIT64(BSP_P4_I2S_WS))

#define BSP_SD_MASK (BIT64(BSP_P4_SD_D0) | BIT64(BSP_P4_SD_D1) | BIT64(BSP_P4_SD_D2) | BIT64(BSP_P4_SD_D3) \
    | BIT64(BSP_P4_SD_CLK) | BIT64(BSP_P4_SD_CMD))

void bsp_pin_out(int gpio, int level);                  /* 先置电平再切成推挽输出，不出毛刺 */
void bsp_pins_in(uint64_t mask, gpio_pullup_t up, gpio_pulldown_t down);
void bsp_pins_safe(void);                               /* 会动作的脚全部回到「断」 */

bool bsp_gate_passed(void);

/* 拉高 GPIO8。整个固件只有这一处。不返回 */
void bsp_kill(void) __attribute__((noreturn));
void bsp_off_load_last(bsp_boot_t *b);                  /* 填 last_end、kill_failed */

esp_err_t bsp_power_start(void);
esp_err_t bsp_temp_start(void);
int  bsp_batt_pin_mv(void);                             /* GPIO16 上的毫伏，失败返回 -1 */
void bsp_load_get(bl_load_t *out);
bool bsp_motor_busy(bool on);                           /* 马达要转：SD 正在写就返回 false */

esp_err_t bsp_keys_start(void);
void      bsp_keys_kick(void);                          /* 重新采一遍：轻睡时的边沿没有中断 */
esp_err_t bsp_fx_start(void);
bool      bsp_fx_active(void);                          /* 有灯亮着或马达在转：时钟一停它们就僵在那里 */
esp_err_t bsp_nfc_start(void);
bool      bsp_nfc_pending(void);
uint32_t  bsp_nfc_run(void);                            /* 做一次排队的写；返回多少毫秒后再来，0 = 没事了 */
esp_err_t bsp_svc_start(void);
void bsp_svc_kick(void);                                /* 重新采一遍电池和外电 */
void bsp_svc_kick_load(void);
void bsp_svc_kick_nfc(void);
