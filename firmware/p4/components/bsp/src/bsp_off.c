/*
 * bsp_off.c —— 关机、重启、进深睡前的收尾、进 ROM 下载。次序在 bl_off.c 的步骤表里，这里只管每一步怎么做。
 */
#include <stdlib.h>
#include "bsp_int.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "soc/lp_system_reg.h"
#include "soc/soc.h"

static const char *TAG = "bsp.off";
static struct { void (*fn)(void *u); void *u; } s_quiet[BSP_QUIET_COUNT];

void bsp_on_quiet(bsp_quiet_t what, void (*fn)(void *u), void *u)
{
    s_quiet[what].u = u;
    s_quiet[what].fn = fn;
}

static void quiet(bsp_quiet_t what)
{
    if (s_quiet[what].fn) {
        s_quiet[what].fn(s_quiet[what].u);
    }
}

static void note(const char *key, uint8_t v)
{
    nvs_handle_t h;
    if (nvs_open(BSP_NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_set_u8(h, key, v);
        (void)nvs_commit(h);
        nvs_close(h);
    }
}

/* 读过就清：下次没写到，就知道是意外断的 */
static uint8_t take(const char *key)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open(BSP_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        (void)nvs_get_u8(h, key, &v);
        nvs_close(h);
    }
    if (v) {
        note(key, 0);
    }
    return v;
}

void bsp_off_load_last(bsp_boot_t *b)
{
    b->last_end = (int)take("end") - 1;
    b->kill_failed = take("kill_fail") != 0;
}

/* 断不了电：关机电路坏了，或工装夹着 PWR_EN。GPIO8 保持拉高，别的都停掉，左键灯闪着提示按住左键 7.5 s 强断 */
static void __attribute__((noreturn)) kill_failed(void)
{
    ESP_LOGE(TAG, "拉高 GPIO8 后 %d ms 还没断电", BL_KILL_WAIT_MS);
    note("kill_fail", 1);
    bsp_pin_out(BSP_P4_LED_L_N, 0);
    for (int off = 0;; off = !off) {
        gpio_set_level(BSP_P4_LED_L_N, off);
        vTaskDelay(pdMS_TO_TICKS(250));
    }
}

void bsp_kill(void)
{
    gpio_set_level(BSP_P4_PWR_KILL, 1);
    gpio_hold_dis(BSP_P4_PWR_KILL);         /* 脚锁好了却没睡成、改成关机时，它还锁在低 */
    static bool s_tried;
    while (s_tried) {                       /* 正常走完和到点强断都会进来，闪灯的只留先到的那个 */
        vTaskDelay(portMAX_DELAY);
    }
    s_tried = true;
    vTaskDelay(pdMS_TO_TICKS(BL_KILL_WAIT_MS));
    kill_failed();
}

static void on_deadline(void *arg)
{
    bsp_kill();                     /* 哪个收尾动作卡住了，不等了 */
}

static void do_step(bl_do_t what, bl_end_t end)
{
    switch (what) {
    case BL_DO_SCREEN:
        quiet(BSP_QUIET_SCREEN);
        bsp_load(BSP_LOAD_SCREEN, 0);
        break;
    case BL_DO_AUDIO:
        quiet(BSP_QUIET_AUDIO);
        bsp_haptic(PN_HAP_NONE);
        for (int i = 0; i < PN_LED_COUNT; i++) {
            bsp_led((pn_led_t)i, PN_LED_OFF);
        }
        break;
    case BL_DO_SD:
        quiet(BSP_QUIET_SD);
        break;
    case BL_DO_SD_POWER:                /* 正常时 plat_store 已经断过了；这里兜住没卸载就要关机的情况 */
        bsp_pins_in(BSP_SD_MASK, 0, 0); /* 先放开六根线，不然会从数据线倒灌给断了电的卡 */
        gpio_set_level(BSP_P4_SD_PWR_EN_N, 1);
        break;
    case BL_DO_NVS:
        note("end", (uint8_t)(end + 1));
        break;
    case BL_DO_KILL:
        bsp_kill();
    case BL_DO_AI_KEY:
        for (int ms = 0; gpio_get_level(BSP_P4_KEY_AI_N) == 0; ms += 20) {
            if (ms >= BL_AI_KEY_WAIT_MS) {
                ESP_LOGW(TAG, "侧边键一直按着，重启会掉进下载模式，改成关机");
                bsp_kill();
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        break;
    case BL_DO_RESTART:
        esp_restart();
    case BL_DO_LOCK_PINS:
        /* ROM 一进下载模式就给 GPIO6–11 开内部上拉：GPIO8 会让整机断电，另外三只会打开屏高压、马达、屏 1.8 V。
         * 锁能跨过软件复位（调研 08 §3.20 第 3 条，反汇编得出，没上板） */
        bsp_pins_safe();
        bsp_pin_out(BSP_P4_PWR_KILL, 0);
        gpio_hold_en(BSP_P4_ELV_CTRL);
        gpio_hold_en(BSP_P4_PWR_KILL);
        gpio_hold_en(BSP_P4_MOTOR_EN);
        gpio_hold_en(BSP_P4_DISP_EN);
        break;
    case BL_DO_FORCE_DL:
        REG_SET_BIT(LP_SYSTEM_REG_SYS_CTRL_REG, LP_SYSTEM_REG_FORCE_DOWNLOAD_BOOT);
        esp_restart();
    case BL_DO_SLEEP:
        break;
    }
}

static void run(bl_end_t end)
{
    int n;
    const bl_step_t *s = bl_end_steps(end, &n);
    for (int i = 0; i < n; i++) {
        do_step(s[i].what, end);
        if (s[i].wait_ms) {
            vTaskDelay(pdMS_TO_TICKS(s[i].wait_ms));
        }
    }
}

void bsp_power_off(pn_off_why_t why)
{
    ESP_LOGI(TAG, "关机，原因 %d", (int)why);
    esp_timer_handle_t t;
    const esp_timer_create_args_t a = { .callback = on_deadline, .name = "off" };
    if (esp_timer_create(&a, &t) == ESP_OK) {
        (void)esp_timer_start_once(t, BL_OFF_HARD_MS * 1000);
    }
    run(BL_END_OFF);
    abort();                        /* 到不了：最后一步不返回 */
}

void bsp_reboot(const char *why)
{
    ESP_LOGI(TAG, "重启：%s", why ? why : "没说原因");
    run(BL_END_REBOOT);
    abort();
}

void bsp_download_mode(void)
{
    ESP_LOGW(TAG, "进 ROM 下载模式。烧完又停在下载模式的话，按住左键 7.5 s 断一次电");
    run(BL_END_DOWNLOAD);
    abort();
}

void bsp_quiet_for_deep_sleep(void)
{
    run(BL_END_DEEP);
}
