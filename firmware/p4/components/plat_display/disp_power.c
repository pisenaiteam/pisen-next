/*
 * disp_power.c —— 屏的电源开关、复位脚、ELV 脉冲。顺序和等待在 disp_plan.c。
 * 这些脚由 bsp_early_run() 一上电就放回低电平；1.8 V 和 3.0 V 的开关归 bsp 管，电池太低时它会拒绝。
 * 都不许调 gpio_reset_pin()：它会打开 45 kΩ 上拉，屏电源会被误打开（调研 08 §2.3）。
 */
#include "bsp.h"
#include "disp_priv.h"
#include "driver/gpio.h"
#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"
#include "esp_check.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "disp_power";
static rmt_channel_handle_t s_rmt;
static rmt_encoder_handle_t s_enc;

esp_err_t disp_power_init(void)
{
    /* 通道一直留着：删掉它会关掉 GPIO6 的输出，屏高压跟着断 */
    rmt_tx_channel_config_t c = {
        .gpio_num = BSP_P4_ELV_CTRL, .clk_src = RMT_CLK_SRC_DEFAULT, .resolution_hz = 1000000,
        .mem_block_symbols = SOC_RMT_MEM_WORDS_PER_CHANNEL, .trans_queue_depth = 1,
    };
    ESP_RETURN_ON_ERROR(rmt_new_tx_channel(&c, &s_rmt), TAG, "rmt");
    rmt_copy_encoder_config_t e = {};
    return rmt_new_copy_encoder(&e, &s_enc);
}

/* 发完以后脚停在 level。启用着的 RMT 通道占着「CPU 不许降频」的锁，所以发完就停用，电平不受影响 */
static bool elv_send(const uint32_t *sym, size_t n, int level)
{
    rmt_transmit_config_t t = { .flags.eot_level = level };
    if (rmt_enable(s_rmt) != ESP_OK) return false;
    bool ok = rmt_transmit(s_rmt, s_enc, sym, n * sizeof(*sym), &t) == ESP_OK && rmt_tx_wait_all_done(s_rmt, 50) == ESP_OK;
    rmt_disable(s_rmt);
    return ok;
}

bool disp_power_act(dp_act_t a)
{
    static uint32_t on[DP_ELV_ON_SYMS];
    switch (a) {
    case DP_V18_ON:  return bsp_rail(BSP_RAIL_DISP_1V8, true) == PN_OK;
    case DP_V18_OFF: return bsp_rail(BSP_RAIL_DISP_1V8, false) == PN_OK;
    case DP_V30_ON:  return bsp_rail(BSP_RAIL_DISP_3V0, true) == PN_OK;
    case DP_V30_OFF: return bsp_rail(BSP_RAIL_DISP_3V0, false) == PN_OK;
    case DP_RESX_HI: return gpio_set_level(BSP_P4_LCD_RESX, 1) == ESP_OK;
    case DP_RESX_LO: return gpio_set_level(BSP_P4_LCD_RESX, 0) == ESP_OK;
    case DP_ELV_ON:  dp_elv_on_syms(on); return elv_send(on, DP_ELV_ON_SYMS, 1);
    case DP_ELV_OFF: return elv_send(&dp_elv_off_sym, 1, 0);
    default: return false;
    }
}

void disp_wait_us(uint32_t us)
{
    int64_t end = esp_timer_get_time() + us, left;
    while ((left = end - esp_timer_get_time()) > 0) {
        TickType_t t = pdMS_TO_TICKS(left / 1000);
        if (left > 2000 && t) vTaskDelay(t);
        else esp_rom_delay_us((uint32_t)left);
    }
}
