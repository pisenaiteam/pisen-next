/*
 * disp_touch.c —— 触摸的 I2C、中断、复位脚，和图形库的输入口。协议在 touch_cst3530.c。
 *
 * 触摸的电和上拉都来自屏的 1.8 V：屏一断电这条 I2C 恒为低，往这几只脚上送电等于往断电的屏里灌。
 * 所以灭屏时总线整条拆掉，三只脚都不带上拉（调研 08 §3.6、屏规 p28）。
 */
#include "bsp.h"
#include "disp_priv.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "touch_cst3530.h"
#include <stdatomic.h>
#include <string.h>

#define PIN_SDA BSP_P4_TP_SDA
#define PIN_SCL BSP_P4_TP_SCL
#define PIN_INT BSP_P4_TP_INT
#define PIN_RST BSP_P4_TP_RST
#define I2C_HZ  400000                  /* viewesmart 驱动用 400k，waveshare 用 100k（调研 08 §3.6） */
#define TAP_LATE_MS 500                 /* 假手指交代下来这么久图形库还没来取（灭屏了、彩条开着），就不要了 */
#define I2C_MS  30                      /* 最长的一次（384 字节原始值）约 9 ms */

static const char *TAG = "disp_touch";
static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static cst_t s_t;
static bool s_on, s_int_rising;
static volatile uint32_t s_irq_n;
static uint32_t s_irq_seen;

static bool io_tx(void *u, const uint8_t *d, size_t n) { return i2c_master_transmit(s_dev, d, n, I2C_MS) == ESP_OK; }
static bool io_rx(void *u, uint8_t *d, size_t n) { return i2c_master_receive(s_dev, d, n, I2C_MS) == ESP_OK; }
static void io_rst(void *u, bool high) { gpio_set_level(PIN_RST, high); }
static void io_delay(void *u, uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms) + 1); }
static void IRAM_ATTR on_irq(void *u) { s_irq_n++; }

static void pins_float(void)
{
    gpio_config_t c = { .pin_bit_mask = BIT64(PIN_SDA) | BIT64(PIN_SCL) | BIT64(PIN_INT), .mode = GPIO_MODE_INPUT };
    gpio_config(&c);
}

void disp_touch_init(const panel_profile_t *p)
{
    pins_float();                       /* 复位脚由 bsp_early_run() 放在低电平 */
    s_int_rising = p->touch.int_rising;
    s_t = (cst_t){
        .io = { io_tx, io_rx, io_rst, io_delay, NULL },
        .map = { .out_w = p->hres, .out_h = p->vres, .swap_xy = p->touch.swap_xy, .mirror_x = p->touch.mirror_x,
                 .mirror_y = p->touch.mirror_y, .res_crossed = p->touch.res_crossed },
    };
}

bool disp_touch_release(void) { return gpio_set_level(PIN_RST, 1) == ESP_OK; }

bool disp_touch_on(void)
{
    if (s_on) return true;
    i2c_master_bus_config_t b = { .i2c_port = -1, .sda_io_num = PIN_SDA, .scl_io_num = PIN_SCL,
                                  .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7 };
    i2c_device_config_t d = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = CST_ADDR, .scl_speed_hz = I2C_HZ };
    if (i2c_new_master_bus(&b, &s_bus) != ESP_OK) { s_bus = NULL; ESP_LOGE(TAG, "没有空闲的 I2C 控制器"); return false; }
    if (i2c_master_probe(s_bus, CST_ADDR, I2C_MS) != ESP_OK || i2c_master_bus_add_device(s_bus, &d, &s_dev) != ESP_OK) {
        i2c_del_master_bus(s_bus);
        s_bus = NULL;
        pins_float();
        ESP_LOGW(TAG, "触摸 0x%02X 没有应答", CST_ADDR);
        return false;
    }
    gpio_config_t c = { .pin_bit_mask = BIT64(PIN_INT), .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE,   /* 板上没有上拉 */
                        .intr_type = s_int_rising ? GPIO_INTR_POSEDGE : GPIO_INTR_NEGEDGE };
    gpio_config(&c);
    if (gpio_isr_handler_add(PIN_INT, on_irq, NULL) != ESP_OK) ESP_LOGE(TAG, "GPIO 中断服务没装，要先调 bsp_init()");
    s_on = true;
    if (cst_start(&s_t, plat_now_ms()))
        ESP_LOGI(TAG, "芯片 %08lX 固件 %08lX 量程 %u×%u 节点 %u×%u", (unsigned long)s_t.info.chip, (unsigned long)s_t.info.fw,
                 s_t.info.res_x, s_t.info.res_y, s_t.info.tx, s_t.info.rx);
    else ESP_LOGW(TAG, "0x58 有应答，但不认得芯片信息");
    return true;
}

void disp_touch_off(void)
{
    if (s_on) {
        gpio_isr_handler_remove(PIN_INT);
        i2c_master_bus_rm_device(s_dev);
        i2c_del_master_bus(s_bus);
        s_bus = NULL;
        s_on = s_t.down = false;
    }
    pins_float();
    gpio_set_level(PIN_RST, 0);
}

bool disp_touch_ok(void) { return s_on && s_t.ok; }

/* ---------- 假手指。谁都能交代，图形库任务来取 ---------- */
static _Atomic int s_tap_st;            /* 0 空 1 正在填 2 等着取 3 按着 */
static struct { int x, y, dx, dy, ms; int64_t t0; } s_tap;

int plat_display_tap(uint16_t x, uint16_t y, uint16_t x2, uint16_t y2, uint16_t ms)
{
    if (x >= PLAT_DISPLAY_W || x2 >= PLAT_DISPLAY_W || y >= PLAT_DISPLAY_H || y2 >= PLAT_DISPLAY_H) return PN_E_ARG;
    if (plat_display_now() == PN_SCR_OFF) return PN_E_STATE;
    int idle = 0;
    if (!atomic_compare_exchange_strong(&s_tap_st, &idle, 1)) return PN_E_AGAIN;
    s_tap.x = x; s_tap.dx = x2 - x;
    s_tap.y = y; s_tap.dy = y2 - y;
    s_tap.ms = ms ? ms : 1;
    s_tap.t0 = plat_now_ms();
    atomic_store(&s_tap_st, 2);
    return PN_OK;
}

static bool tap_read(lv_point_t *p)
{
    int st = atomic_load(&s_tap_st), t = (int)(plat_now_ms() - s_tap.t0);
    if (st < 2) return false;
    if (st == 2 && t <= TAP_LATE_MS) {  /* 从第一次取到才开始计时，保证至少按下一次 */
        s_tap.t0 += t;
        t = 0;
        atomic_store(&s_tap_st, 3);
    } else if (st == 2 || t >= s_tap.ms) {
        atomic_store(&s_tap_st, 0);
        return false;
    }
    p->x = s_tap.x + s_tap.dx * t / s_tap.ms;
    p->y = s_tap.y + s_tap.dy * t / s_tap.ms;
    return true;
}

void disp_touch_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    if (s_on) {
        uint32_t n = s_irq_n;
        bool was = s_t.ok;
        cst_poll(&s_t, n != s_irq_seen, plat_now_ms());
        s_irq_seen = n;
        if (s_t.ok != was) plat_cap(PN_CAP_TOUCH, s_t.ok);
    }
    data->point.x = s_t.x;
    data->point.y = s_t.y;
    data->state = s_t.down || tap_read(&data->point) ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

void disp_touch_stats(plat_display_stats_t *out)
{
    out->touch.irq = s_irq_n;
    out->touch.frames = s_t.n.frames;
    out->touch.bad_sum = s_t.n.bad_sum;
    out->touch.io_err = s_t.n.io_err;
    out->touch.reinit = s_t.n.reinit;
    out->touch.lost = s_t.n.lost;
}

int plat_display_touch_info(plat_touch_info_t *out)
{
    if (!disp_touch_ok()) return PN_E_UNSUPPORTED;
    *out = (plat_touch_info_t){ s_t.info.chip, s_t.info.fw, s_t.info.project, s_t.info.res_x, s_t.info.res_y, s_t.info.tx, s_t.info.rx };
    return PN_OK;
}

static bool wait_irq(void *u, uint32_t ms)
{
    uint32_t n = s_irq_n;
    for (int64_t end = plat_now_ms() + ms; plat_now_ms() < end; vTaskDelay(1))
        if (s_irq_n != n) return true;
    return false;
}

int plat_display_touch_raw(uint16_t *out, size_t n)
{
    if (!plat_display_lock(-1)) return PN_E_STATE;      /* 上着锁图形库就不会来读触点，灭屏也轮不到拆总线 */
    int r = !disp_touch_ok() ? PN_E_UNSUPPORTED
          : n != (size_t)s_t.info.tx * s_t.info.rx ? PN_E_ARG
          : cst_raw(&s_t, (uint8_t *)out, n * 2, wait_irq) ? PN_OK : PN_E_IO;
    plat_display_unlock();
    return r;
}
