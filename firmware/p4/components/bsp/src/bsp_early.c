/*
 * bsp_early.c —— 上电最早的引脚动作和开机长按判定。
 *
 * 次序照调研 08 §2.1 的 12 步：每一步都先置电平、再切方向。firmware/tools/check_fw.py 会核这个文件里的次序。
 * 上电到这里之间全靠板上的上下拉兜着：GPIO8 有 470 kΩ 下拉不会关机，GPIO24 有 1 MΩ 上拉 SD 不上电。
 */
#include "bsp_int.h"
#include "bl_boot.h"
#include "bl_keys.h"
#include "esp_log.h"
#include "esp_private/esp_gpio_reserve.h"
#include "esp_rtc_time.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "sdkconfig.h"

static const char *TAG = "bsp.early";
static bsp_boot_t s_boot;

/* gpio_config() 会给输出脚记一笔「有人用」：后面真正的主人（LEDC、I2S）来配时报冲突，
 * 关机、深睡前这里再配一遍也报。这里只是把脚摆好，前后都把记号撤掉 */
static void config(const gpio_config_t *c)
{
    esp_gpio_revoke(c->pin_bit_mask);
    gpio_config(c);
    esp_gpio_revoke(c->pin_bit_mask);
}

void bsp_pin_out(int gpio, int level)
{
    gpio_set_level(gpio, level);
    config(&(gpio_config_t){ .pin_bit_mask = BIT64(gpio), .mode = GPIO_MODE_OUTPUT });
}

void bsp_pins_in(uint64_t mask, gpio_pullup_t up, gpio_pulldown_t down)
{
    config(&(gpio_config_t){ .pin_bit_mask = mask, .mode = GPIO_MODE_INPUT, .pull_up_en = up, .pull_down_en = down });
}

static void each(uint64_t mask, void (*fn)(int gpio))
{
    for (; mask; mask &= mask - 1) {
        fn(__builtin_ctzll(mask));
    }
}

static void low(int gpio) { bsp_pin_out(gpio, 0); }
static void high(int gpio) { bsp_pin_out(gpio, 1); }
static void unlock(int gpio) { gpio_hold_dis(gpio); }

void bsp_pins_safe(void)
{
    each(BIT64(BSP_P4_ELV_CTRL) | BIT64(BSP_P4_MOTOR_EN) | BIT64(BSP_P4_DISP_EN) | BIT64(BSP_P4_DISP_VCI_EN)
         | BIT64(BSP_P4_LCD_RESX) | BIT64(BSP_P4_TP_RST) | BIT64(BSP_P4_AMP_SD) | BIT64(BSP_P4_PDM_CLK), low);
    each(BIT64(BSP_P4_LED_R_N) | BIT64(BSP_P4_LED_L_N) | BIT64(BSP_P4_LED_REC_N), high);
}

static pn_boot_why_t boot_why(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON:    return PN_BOOT_POWER_ON;
    case ESP_RST_DEEPSLEEP:  return PN_BOOT_WAKE_DEEP;
    case ESP_RST_PANIC:
    case ESP_RST_CPU_LOCKUP: return PN_BOOT_PANIC;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:        return PN_BOOT_WDT;
    case ESP_RST_BROWNOUT:
    case ESP_RST_PWR_GLITCH: return PN_BOOT_BROWNOUT;
    default:                 return PN_BOOT_SOFT;      /* 不认识的原因也算在跑着的时候复位：宁可不判长按，别把人家正用的机器关了 */
    }
}

const bsp_boot_t *bsp_early_run(void)
{
    /* 1. GPIO24–27 复位后归 USB，其中 GPIO25 带着 USB 上拉。gpio_config() 会把它们从 USB 手里拿回来 */
    bsp_pins_in(BIT64(BSP_P4_SD_PWR_EN_N) | BIT64(BSP_P4_NFC_SCL) | BIT64(BSP_P4_NFC_SDA) | BIT64(BSP_P4_LED_R_N), 0, 0);
    /* 2. SD 断电 */
    high(BSP_P4_SD_PWR_EN_N);
    /* 3. 关机脚：高 = 关机 */
    low(BSP_P4_PWR_KILL);
    /* 4. 空脚 */
    each(BSP_P4_SPARE_MASK, low);
    /* 5. 屏电源、屏和触摸复位、功放、马达、麦克风时钟、三颗灯 */
    bsp_pins_safe();
    bsp_pins_in(BIT64(BSP_P4_I2S_DOUT) | BIT64(BSP_P4_I2S_BCLK) | BIT64(BSP_P4_I2S_WS), 0, 0);
    /*    深睡前、或固件自己进 ROM 下载前锁过的脚，到这里才解开。GPIO8 不解开就再也关不了机；
     *    放到配好之前解会有一下毛刺 */
    each(BSP_LOCK_MASK, unlock);
    /* 6. 启动方式那只脚：复位后内部上拉没了，板上又没有有效的外部上拉 */
    bsp_pins_in(BIT64(BSP_P4_BOOT_N), 1, 0);
    /* 7. 三颗键、C6 唤醒线、外电检测：外面都有上下拉，里面的要关掉（GPIO2 复位后默认带着） */
    bsp_pins_in(BIT64(BSP_P4_KEY_L_N) | BIT64(BSP_P4_KEY_R_N) | BIT64(BSP_P4_KEY_AI_N) | BIT64(BSP_P4_C6_WAKE_HOST)
                | BIT64(BSP_P4_CHG_PGOOD_N), 0, 0);
    /* 8. C6 复位时这条串口线没人驱动；调试串口的收也一样。后者归控制台用，只动上拉，别改它的功能 */
    bsp_pins_in(BIT64(BSP_P4_C6_U0TXD), 1, 0);
    gpio_pullup_en(BSP_P4_U0RXD);

    /* 9. 趁屏和无线都没开，读一次温度、外电、电池 */
    s_boot.why = boot_why();
    s_boot.wake_pins = (uint32_t)esp_sleep_get_gpio_wakeup_status();
    s_boot.temp_c = 25;
    if (bsp_temp_start() == ESP_OK) {
        (void)bsp_temp_c(&s_boot.temp_c);
    }
    s_boot.cold = s_boot.temp_c < BL_COLD_C;
    s_boot.ext = gpio_get_level(BSP_P4_CHG_PGOOD_N) == 0;
    if (bsp_power_start() == ESP_OK) {
        const int mv = bsp_batt_read_mv();
        s_boot.bat_mv = mv > 0 ? mv : 0;
    }
    /* 10. 电量太低：直接断电 */
    if (bl_lowbat_stop(s_boot.why, s_boot.ext, s_boot.bat_mv, s_boot.cold)) {
        bsp_kill();
    }
    /* 11、12 在 bsp_gate_start() / bsp_gate_wait()：要先有 NVS */
    return &s_boot;
}

const bsp_boot_t *bsp_boot(void) { return &s_boot; }

/* ---------- 开机长按判定 ---------- */

static esp_timer_handle_t s_tick;
static StaticSemaphore_t s_done_mem;
static SemaphoreHandle_t s_done;
static bl_gate_ctx_t s_gate;
static volatile bool s_passed;

bool bsp_gate_passed(void) { return s_passed; }

static void pass(void)
{
    s_passed = true;
    xSemaphoreGive(s_done);
}

/* 上电到现在多久。RTC 计时从上电就走；esp_timer 从程序起来才走，晚零点几秒。
 * 取大的那个：RTC 那路万一不走，也只是要多按一会儿，不会永远卡在这里 */
static int64_t since_power_us(void)
{
    const int64_t rtc = (int64_t)esp_rtc_get_time_us(), app = esp_timer_get_time();
    return rtc > app ? rtc : app;
}

static void gate_tick(void *arg)
{
    switch (bl_gate_step(&s_gate, bsp_keys_raw(), since_power_us())) {
    case BL_GATE_PASS:
        esp_timer_stop(s_tick);
        pass();
        break;
    case BL_GATE_OFF:
        bsp_kill();                 /* 没按够：误碰。这时屏没亮、卡没上电，直接断 */
    default:
        break;
    }
}

bool bsp_shipped(void)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open(BSP_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        (void)nvs_get_u8(h, "shipped", &v);
        nvs_close(h);
    }
    return v != 0;
}

esp_err_t bsp_set_shipped(bool on)
{
    nvs_handle_t h;
    esp_err_t e = nvs_open(BSP_NVS_NS, NVS_READWRITE, &h);
    if (e == ESP_OK) {
        e = nvs_set_u8(h, "shipped", on);
        if (e == ESP_OK) {
            e = nvs_commit(h);
        }
        nvs_close(h);
    }
    return e;
}

void bsp_gate_start(void)
{
    s_done = xSemaphoreCreateBinaryStatic(&s_done_mem);
    bsp_off_load_last(&s_boot);
#if CONFIG_BSP_NO_GATE
    const bool need = false;
#else
    const bool need = bl_gate_needed(s_boot.why, bsp_shipped());
#endif
    const esp_timer_create_args_t a = { .callback = gate_tick, .name = "gate" };
    if (!need || esp_timer_create(&a, &s_tick) != ESP_OK) {
        pass();
        return;
    }
    ESP_LOGI(TAG, "等长按满 %d ms", BL_HOLD_US / 1000);
    ESP_ERROR_CHECK(esp_timer_start_periodic(s_tick, BL_KEY_SAMPLE_MS * 1000));
}

void bsp_gate_wait(void)
{
    xSemaphoreTake(s_done, portMAX_DELAY);
    if (s_tick) {
        esp_timer_delete(s_tick);
        s_tick = NULL;
    }
}
