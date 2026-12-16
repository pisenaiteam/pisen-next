#include "diag.h"

#include "driver/gpio.h"
#include "driver/temperature_sensor.h"
#include "esp_system.h"
#include "host/ble_hs.h"
#include "soc/rtc.h"

#include "ble.h"
#include "bsp_pins_c6_gen.h"
#include "rl.h"

#define SCAN_MAX_S   60
/* 校准电路的超时门限是「周期数 × 4096」，只有 25 位（rtc.h、timer_group_reg.h），所以最多数 8191 个周期。
 * 8000 个周期约 0.24 秒，用 40 MHz 主晶振数，一格约 0.1 ppm；结果里含主晶振自己的误差。 */
#define RTC_CYCLES   8000

static struct { uint16_t re; int32_t n, best; } s_scan;

static void reply(uint16_t re, uint8_t what, bool ok, int32_t val, int32_t val2)
{
    const pn_rl_diag_rsp_t r = { .what = what, .ok = ok, .val = val, .val2 = val2 };
    rl_put(PN_RL_E_DIAG, &r, sizeof(r), .re = re);
}

static bool read_temp(float *t)
{
    temperature_sensor_handle_t h;
    const temperature_sensor_config_t cfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    if (temperature_sensor_install(&cfg, &h) != ESP_OK) {
        return false;
    }
    const bool ok = temperature_sensor_enable(h) == ESP_OK && temperature_sensor_get_celsius(h, t) == ESP_OK;
    temperature_sensor_disable(h);
    temperature_sensor_uninstall(h);
    return ok;
}

static int on_scan(struct ble_gap_event *ev, void *arg)
{
    if (ev->type == BLE_GAP_EVENT_DISC) {
        s_scan.n++;
        if (ev->disc.rssi > s_scan.best) {
            s_scan.best = ev->disc.rssi;
        }
    } else if (ev->type == BLE_GAP_EVENT_DISC_COMPLETE) {
        reply(s_scan.re, PN_RL_DIAG_BLE_SCAN, true, s_scan.n, s_scan.best);
    }
    return 0;
}

static bool scan(int32_t seconds, uint16_t re)
{
    /* 重复的由控制器去掉，它记的地址有限，人多的地方会多数几个。用来判断天线好坏够了 */
    const struct ble_gap_disc_params p = { .passive = 1, .filter_duplicates = 1 };
    s_scan.re = re;
    s_scan.n = 0;
    s_scan.best = -127;
    return seconds > 0 && seconds <= SCAN_MAX_S &&
           ble_gap_disc(BLE_OWN_ADDR_RANDOM, seconds * 1000, &p, on_scan, NULL) == 0;
}

void diag_run(const pn_rl_diag_req_t *q, const uint8_t *data, size_t n, uint16_t re)
{
    switch (q->what) {
    case PN_RL_DIAG_ECHO: {
        const pn_rl_diag_rsp_t r = { .what = q->what, .ok = 1, .val = (int32_t)n };
        rl_put(PN_RL_E_DIAG, &r, sizeof(r), .re = re, .data = data, .data_len = n);
        break;
    }
    case PN_RL_DIAG_WAKE_PIN:           /* P4 测完要自己设回 0 */
        gpio_set_level(BSP_C6_C6_WAKE_HOST, q->arg != 0);
        reply(re, q->what, true, q->arg != 0, 0);
        break;
    case PN_RL_DIAG_NFC_FD:
        reply(re, q->what, true, gpio_get_level(BSP_C6_NFC_FD_N), 0);
        break;
    case PN_RL_DIAG_BOOT_PIN:
        reply(re, q->what, true, gpio_get_level(BSP_C6_C6_BOOT_WAKE), 0);
        break;
    case PN_RL_DIAG_RTC32K: {
        /* 偏差超过 0.05% 时 rtc_clk_cal() 直接返回 0，和没起振一样算坏 */
        const uint32_t period = rtc_clk_cal(CLK_CAL_32K_XTAL, RTC_CYCLES);
        reply(re, q->what, period != 0, period ? (int32_t)((100000000ULL << RTC_CLK_CAL_FRACT) / period) : 0, 0);
        break;
    }
    case PN_RL_DIAG_TEMP: {
        float t = 0;
        const bool ok = read_temp(&t);
        reply(re, q->what, ok, (int32_t)(t * 10), 0);
        break;
    }
    case PN_RL_DIAG_BLE_SCAN:           /* 扫完了在 on_scan() 里回 */
        if (!scan(q->arg, re)) {
            reply(re, q->what, false, 0, 0);
        }
        break;
    default:
        reply(re, q->what, false, 0, 0);
        break;
    }
}

void diag_stats(uint16_t re)
{
    float t = 0;
    read_temp(&t);
    pn_rl_stats_t s = {
        .free_heap = esp_get_free_heap_size(),
        .min_heap = esp_get_minimum_free_heap_size(),
        .temp_c = (int8_t)t,
    };
    ble_fill_stats(&s);
    rl_fill_stats(&s);
    rl_put(PN_RL_E_STATS, &s, sizeof(s), .re = re);
}
