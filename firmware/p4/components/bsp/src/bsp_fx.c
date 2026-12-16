/*
 * bsp_fx.c —— 三颗灯和马达。节奏在 bl_fx.c 里算，这里用 esp_timer 按它说的时刻改占空比。
 * 不占任务：灯和马达的起停要准，不能排在 NFC 写、电池采样后面。
 */
#include "bsp_int.h"
#include "bl_fx.h"
#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "plat_common.h"
#include "sdkconfig.h"

#define DUTY_BITS       LEDC_TIMER_10_BIT
#define DUTY_FULL       1024
#define LED_HZ          5000        /* 调研 08 §3.14：1 kHz 以上 */
#define MOTOR_HZ        24000       /* 同 §3.13：20–30 kHz，避开能听见的频段 */
#define MOTOR_WAIT_MS   5           /* SD 正在写，马达等多久再看一次 */
#define MOTOR_WAIT_MAX  500         /* 等这么久还在写就不等了 */
#define CH_MOTOR        PN_LED_COUNT
#define CH_COUNT        (PN_LED_COUNT + 1)

static const char *TAG = "bsp.fx";
static esp_timer_handle_t s_timer[CH_COUNT];
static StaticSemaphore_t s_lock_mem;
static SemaphoreHandle_t s_lock;
static bl_led_t s_led[PN_LED_COUNT];
static bl_hap_t s_hap;
static bool s_motor_on;
static uint32_t s_motor_waited;

static void duty(int ch, uint32_t d)
{
    ledc_set_duty(LEDC_LOW_SPEED_MODE, (ledc_channel_t)ch, d);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, (ledc_channel_t)ch);
}

static void again(int ch, uint32_t ms)
{
    (void)esp_timer_stop(s_timer[ch]);
    if (ms) {
        (void)esp_timer_start_once(s_timer[ch], ms * 1000ULL);
    }
}

static void run_led(int i)
{
    uint32_t left;
    duty(i, bl_led_poll(&s_led[i], plat_now_ms(), &left) * DUTY_FULL / 255);
    again(i, left);
}

static void run_motor(void)
{
    uint32_t left;
    const bool on = bl_hap_poll(&s_hap, plat_now_ms(), &left);
    if (on && !s_motor_on && !bsp_motor_busy(true)) {
        if (s_motor_waited < MOTOR_WAIT_MAX) {
            s_motor_waited += MOTOR_WAIT_MS;
            s_hap.start_ms += MOTOR_WAIT_MS;            /* 整个波形往后挪，别把这一下吃掉 */
            again(CH_MOTOR, MOTOR_WAIT_MS);
            return;
        }
    }
    s_motor_waited = 0;
    if (on != s_motor_on) {
        s_motor_on = on;
        duty(CH_MOTOR, on ? DUTY_FULL * CONFIG_BSP_MOTOR_DUTY_PCT / 100 : 0);
        if (!on) {
            (void)bsp_motor_busy(false);
        }
    }
    again(CH_MOTOR, left);
}

static void on_timer(void *arg)
{
    const int ch = (int)(intptr_t)arg;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (ch == CH_MOTOR) {
        run_motor();
    } else {
        run_led(ch);
    }
    xSemaphoreGive(s_lock);
}

int bsp_led(pn_led_t led, pn_led_mode_t mode)
{
    if ((unsigned)led >= PN_LED_COUNT || (unsigned)mode > PN_LED_PULSE) {
        return PN_E_ARG;
    }
    if (!s_lock) {
        return PN_E_STATE;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bl_led_set(&s_led[led], mode, plat_now_ms());
    run_led(led);
    xSemaphoreGive(s_lock);
    return PN_OK;
}

int bsp_haptic(pn_haptic_t h)
{
    if ((unsigned)h >= PN_HAP_COUNT) {
        return PN_E_ARG;
    }
    if (!s_lock) {
        return PN_E_STATE;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bl_hap_play(&s_hap, h, plat_now_ms());
    run_motor();
    xSemaphoreGive(s_lock);
    return PN_OK;
}

bool bsp_fx_active(void)
{
    if (!s_lock) {
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool on = s_motor_on || s_hap.ring || s_hap.cur != PN_HAP_NONE;
    for (int i = 0; i < PN_LED_COUNT; i++) {
        on |= s_led[i].mode != PN_LED_OFF || s_led[i].pulse_ms != 0;
    }
    xSemaphoreGive(s_lock);
    return on;
}

esp_err_t bsp_fx_start(void)
{
    static const uint8_t k_pin[CH_COUNT] = {
        [PN_LED_LEFT] = BSP_P4_LED_L_N, [PN_LED_RIGHT] = BSP_P4_LED_R_N, [PN_LED_REC] = BSP_P4_LED_REC_N,
        [CH_MOTOR] = BSP_P4_MOTOR_EN,
    };
    for (int t = 0; t < 2; t++) {
        const ledc_timer_config_t c = {
            .speed_mode = LEDC_LOW_SPEED_MODE, .timer_num = (ledc_timer_t)t, .duty_resolution = DUTY_BITS,
            .freq_hz = t ? MOTOR_HZ : LED_HZ,
            .clk_cfg = LEDC_USE_XTAL_CLK,               /* 主频降下来时占空比不变；所有 LEDC 定时器必须同一个时钟源 */
        };
        ESP_RETURN_ON_ERROR(ledc_timer_config(&c), TAG, "定时器");
    }
    for (int i = 0; i < CH_COUNT; i++) {
        const ledc_channel_config_t c = {
            .gpio_num = k_pin[i], .speed_mode = LEDC_LOW_SPEED_MODE, .channel = (ledc_channel_t)i,
            .timer_sel = i == CH_MOTOR ? LEDC_TIMER_1 : LEDC_TIMER_0, .duty = 0,
            .flags.output_invert = i != CH_MOTOR,       /* 灯是低 = 亮 */
        };
        ESP_RETURN_ON_ERROR(ledc_channel_config(&c), TAG, "通道");
        const esp_timer_create_args_t a = { .callback = on_timer, .arg = (void *)(intptr_t)i, .name = "fx" };
        ESP_RETURN_ON_ERROR(esp_timer_create(&a, &s_timer[i]), TAG, "esp_timer");
    }
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_mem);
    return ESP_OK;
}
