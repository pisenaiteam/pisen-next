/*
 * bsp_power.c —— 电池电压和片内温度的读取、用电登记、几路电源的开关、大电流错开。
 * 判断（分档、限幅）在 bl_batt.c；什么时候采样、什么时候报，在 bsp_svc.c。
 */
#include <stdlib.h>
#include "bsp_int.h"
#include "driver/temperature_sensor.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_check.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "plat_common.h"

#define ADC_SAMPLES     16          /* 平均次数是自己定的；手册只要求 ≤ 100 kSPS（调研 08 §3.2） */
#define ADC_GAP_US      200

static const char *TAG = "bsp.power";

/* ---------- ADC、温度 ---------- */

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;
static adc_channel_t s_chan;
static StaticSemaphore_t s_adc_mem;
static SemaphoreHandle_t s_adc_lock;        /* 服务任务和自检会同时来读 */
static temperature_sensor_handle_t s_tsens;

esp_err_t bsp_power_start(void)
{
    adc_unit_t unit;
    ESP_RETURN_ON_ERROR(adc_oneshot_io_to_channel(BSP_P4_BAT_ADC, &unit, &s_chan), TAG, "通道");
    const adc_oneshot_unit_init_cfg_t u = { .unit_id = unit };
    ESP_RETURN_ON_ERROR(adc_oneshot_new_unit(&u, &s_adc), TAG, "单元");
    /* 量程约 0–1.9 V。充满时脚上是 1.40 V，更小的衰减档会饱和（调研 08 §3.2） */
    const adc_oneshot_chan_cfg_t c = { .atten = ADC_ATTEN_DB_6, .bitwidth = ADC_BITWIDTH_DEFAULT };
    ESP_RETURN_ON_ERROR(adc_oneshot_config_channel(s_adc, s_chan, &c), TAG, "配通道");
    const adc_cali_curve_fitting_config_t k = {
        .unit_id = unit, .chan = s_chan, .atten = ADC_ATTEN_DB_6, .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_RETURN_ON_ERROR(adc_cali_create_scheme_curve_fitting(&k, &s_cali), TAG, "校准");
    s_adc_lock = xSemaphoreCreateMutexStatic(&s_adc_mem);
    return ESP_OK;
}

int bsp_batt_pin_mv(void)
{
    if (!s_adc_lock) {
        return -1;
    }
    int sum = 0, n = 0;
    xSemaphoreTake(s_adc_lock, portMAX_DELAY);
    for (int i = 0; i < ADC_SAMPLES; i++) {
        int raw, mv;
        if (adc_oneshot_read(s_adc, s_chan, &raw) == ESP_OK && adc_cali_raw_to_voltage(s_cali, raw, &mv) == ESP_OK) {
            sum += mv;
            n++;
        }
        esp_rom_delay_us(ADC_GAP_US);
    }
    xSemaphoreGive(s_adc_lock);
    return n ? sum / n : -1;
}

int bsp_batt_read_mv(void)
{
    const int pin = bsp_batt_pin_mv();
    return pin < 0 ? PN_E_IO : pin * BL_DIVIDER;
}

esp_err_t bsp_temp_start(void)
{
    const temperature_sensor_config_t c = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);   /* 起始量程，驱动会自己换挡 */
    ESP_RETURN_ON_ERROR(temperature_sensor_install(&c, &s_tsens), TAG, "温度");
    return temperature_sensor_enable(s_tsens);
}

bool bsp_temp_c(int *out)
{
    float t;
    if (!s_tsens || temperature_sensor_get_celsius(s_tsens, &t) != ESP_OK) {
        return false;
    }
    *out = (int)t;
    return true;
}

/* ---------- 用电登记、大电流错开 ---------- */

#define SCREEN_STEP_MW  50          /* 约 16 mA，再小的变化对读数和限幅都没影响 */
#define BUSY_SD         BIT(0)
#define BUSY_WIFI       BIT(1)
#define BUSY_MOTOR      BIT(2)
#define BUSY_SD_WANT    BIT(3)      /* SD 在排队：上传先让一让，录音丢不起 */

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static bl_load_t s_load;
static int s_told_mw;               /* 上次让服务任务重算时，屏是多少 */
static uint32_t s_busy;

void bsp_load(bsp_load_t what, int v)
{
    bool step = false;
    portENTER_CRITICAL(&s_mux);
    switch (what) {
    case BSP_LOAD_SCREEN:
        s_load.screen_mw = (uint16_t)v;
        step = abs(v - s_told_mw) >= SCREEN_STEP_MW || (v == 0) != (s_told_mw == 0);
        if (step) {
            s_told_mw = v;
        }
        break;
    case BSP_LOAD_WIFI_TX:
        step = s_load.wifi_tx != (v != 0);
        s_load.wifi_tx = v != 0;
        break;
    case BSP_LOAD_SPK:
        step = s_load.spk != (v != 0);
        s_load.spk = v != 0;
        break;
    }
    portEXIT_CRITICAL(&s_mux);
    if (step) {
        bsp_svc_kick_load();
    }
}

void bsp_load_get(bl_load_t *out)
{
    portENTER_CRITICAL(&s_mux);
    *out = s_load;
    portEXIT_CRITICAL(&s_mux);
}

static bool try_busy(uint32_t me, uint32_t clash, uint32_t want)
{
    portENTER_CRITICAL(&s_mux);
    const bool ok = (s_busy & clash) == 0;
    if (ok) {
        s_busy = (s_busy | me) & ~want;
    } else {
        s_busy |= want;
    }
    portEXIT_CRITICAL(&s_mux);
    return ok;
}

static void clear_busy(uint32_t bits)
{
    portENTER_CRITICAL(&s_mux);
    s_busy &= ~bits;
    portEXIT_CRITICAL(&s_mux);
}

bool bsp_burst_begin(bsp_burst_t who, uint32_t wait_ms)
{
    const int64_t end = plat_now_ms() + wait_ms;
    const bool sd = who == BSP_BURST_SD;
    while (!try_busy(sd ? BUSY_SD : BUSY_WIFI, sd ? BUSY_WIFI | BUSY_MOTOR : BUSY_SD | BUSY_SD_WANT, sd ? BUSY_SD_WANT : 0)) {
        if (plat_now_ms() >= end) {
            if (sd) {
                clear_busy(BUSY_SD_WANT);
            }
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    return true;
}

void bsp_burst_end(bsp_burst_t who)
{
    clear_busy(who == BSP_BURST_SD ? BUSY_SD : BUSY_WIFI);
}

bool bsp_motor_busy(bool on)
{
    if (!on) {
        clear_busy(BUSY_MOTOR);
        return true;
    }
    return try_busy(BUSY_MOTOR, BUSY_SD, 0);
}

/* ---------- 电源开关 ---------- */

int bsp_rail(bsp_rail_t r, bool on)
{
    bl_caps_t caps;
    bsp_caps_get(&caps);
    if (on && (!bsp_gate_passed() || !caps.screen_ok)) {
        return PN_E_STATE;
    }
    switch (r) {
    case BSP_RAIL_DISP_1V8:
        if (!on) {                          /* 断电以后这两只脚还是高的话，会往屏和触摸里灌电流 */
            gpio_set_level(BSP_P4_LCD_RESX, 0);
            gpio_set_level(BSP_P4_TP_RST, 0);
        }
        gpio_set_level(BSP_P4_DISP_EN, on);
        break;
    case BSP_RAIL_DISP_3V0:
        gpio_set_level(BSP_P4_DISP_VCI_EN, on);
        break;
    }
    return PN_OK;
}
