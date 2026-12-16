/*
 * bsp_sleep.c —— 轻睡、深睡时脚怎么摆、谁能叫醒。什么时候睡、和 C6 怎么说好，在 plat_sys。
 * 深睡每只脚的处理照调研 09 §3.2 的表。都没上板验过，所以睡眠的两个编译开关默认关着。
 */
#include "bsp_int.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define C6_WAKE_MS      20          /* 调研 08 §3.16 */

static const struct { uint8_t pin; bool high; } k_wake[] = {
    { BSP_P4_KEY_L_N, false }, { BSP_P4_KEY_R_N, false }, { BSP_P4_KEY_AI_N, false }, { BSP_P4_C6_WAKE_HOST, true },
};
#define WAKE_N          (sizeof k_wake / sizeof k_wake[0])

/* IDF 默认在轻睡时把所有脚切成悬空（ESP_SLEEP_GPIO_RESET_WORKAROUND）。这些要保持原样：
 * SD 电源一悬空就断电，文件系统还以为卡在；C6 的 SDIO 时钟悬空会多出毛刺 */
#define KEEP_MASK (BSP_LOCK_MASK | BIT64(BSP_P4_LCD_RESX) | BIT64(BSP_P4_TP_RST) \
    | BIT64(BSP_P4_SDIO_CLK) | BIT64(BSP_P4_SDIO_CMD) | BIT64(BSP_P4_SDIO_D0) | BIT64(BSP_P4_SDIO_D1) \
    | BIT64(BSP_P4_SDIO_D2) | BIT64(BSP_P4_SDIO_D3))

static bool c6_calling(void) { return gpio_get_level(BSP_P4_C6_WAKE_HOST) == 1; }

bool bsp_can_sleep(void)
{
    return bsp_keys_raw() == 0 && !c6_calling() && !bsp_fx_active() && !bsp_nfc_pending();
}

/* 唤醒只能用电平触发。中断要先关掉：电平一到它会不停地进，任务就再也轮不到了 */
static void arm(int pin, bool high)
{
    gpio_intr_disable(pin);
    gpio_wakeup_enable(pin, high ? GPIO_INTR_HIGH_LEVEL : GPIO_INTR_LOW_LEVEL);
}

static void disarm(int pin, bool edge)
{
    gpio_wakeup_disable(pin);
    gpio_set_intr_type(pin, edge ? GPIO_INTR_ANYEDGE : GPIO_INTR_DISABLE);      /* 上面那句把类型改成了电平 */
    if (edge) {
        gpio_intr_enable(pin);
    }
}

void bsp_light_sleep_arm(void)
{
    for (uint64_t m = KEEP_MASK; m; m &= m - 1) {
        gpio_sleep_sel_dis(__builtin_ctzll(m));
    }
    for (size_t i = 0; i < WAKE_N; i++) {
        arm(k_wake[i].pin, k_wake[i].high);
    }
    arm(BSP_P4_CHG_PGOOD_N, gpio_get_level(BSP_P4_CHG_PGOOD_N) == 0);           /* 现在插着就等拔，没插就等插 */
    esp_sleep_enable_gpio_wakeup();
}

bool bsp_light_sleep_done(void)
{
    const bool by_c6 = c6_calling();
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);
    for (size_t i = 0; i < WAKE_N; i++) {
        disarm(k_wake[i].pin, k_wake[i].pin != BSP_P4_C6_WAKE_HOST);
    }
    disarm(BSP_P4_CHG_PGOOD_N, true);
    bsp_keys_kick();
    bsp_svc_kick();
    return by_c6;
}

void bsp_c6_wake(void)
{
    gpio_set_level(BSP_P4_C6_BOOT_WAKE, 1);         /* 先放开再切成开漏输出，中间不会多出一下低电平 */
    gpio_set_direction(BSP_P4_C6_BOOT_WAKE, GPIO_MODE_OUTPUT_OD);
    gpio_set_level(BSP_P4_C6_BOOT_WAKE, 0);
    vTaskDelay(pdMS_TO_TICKS(C6_WAKE_MS));
    gpio_set_level(BSP_P4_C6_BOOT_WAKE, 1);
}

void bsp_deep_sleep_arm(void)
{
    bsp_pins_safe();
    for (uint64_t m = BSP_P4_SPARE_MASK; m; m &= m - 1) {
        bsp_pin_out(__builtin_ctzll(m), 0);
    }
    bsp_pin_out(BSP_P4_PWR_KILL, 0);
    bsp_pin_out(BSP_P4_SD_PWR_EN_N, 1);
    bsp_pins_in(BIT64(BSP_P4_I2S_DOUT) | BIT64(BSP_P4_I2S_BCLK) | BIT64(BSP_P4_I2S_WS), 0, 1);
    bsp_pins_in(BIT64(BSP_P4_TP_SDA) | BIT64(BSP_P4_TP_SCL) | BIT64(BSP_P4_TP_INT), 0, 0);
    for (uint64_t m = BSP_LOCK_MASK; m; m &= m - 1) {
        gpio_hold_en(__builtin_ctzll(m));
    }
    /* GPIO15（C6 复位）和 GPIO34（C6 启动绑带）保持高阻、绝不锁：锁成低 C6 就停了，或者醒来掉进下载模式 */

    for (size_t i = 0; i < WAKE_N; i++) {
        esp_sleep_enable_gpio_wakeup_on_hp_periph_powerdown(BIT64(k_wake[i].pin),
            k_wake[i].high ? ESP_GPIO_WAKEUP_GPIO_HIGH : ESP_GPIO_WAKEUP_GPIO_LOW);
    }
    esp_sleep_enable_gpio_wakeup_on_hp_periph_powerdown(BIT64(BSP_P4_CHG_PGOOD_N),
        gpio_get_level(BSP_P4_CHG_PGOOD_N) == 0 ? ESP_GPIO_WAKEUP_GPIO_HIGH : ESP_GPIO_WAKEUP_GPIO_LOW);
}
