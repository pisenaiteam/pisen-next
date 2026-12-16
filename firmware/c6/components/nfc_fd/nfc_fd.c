#include "nfc_fd.h"

#include "driver/gpio.h"
#include "esp_err.h"
#include "nimble/nimble_npl.h"
#include "nimble/nimble_port.h"

#include "bsp_pins_c6_gen.h"
#include "rl.h"

#define PIN          BSP_C6_NFC_FD_N
/* 这两个数沿用旧骨架，没有依据，样机上要用真手机碰 50 次以上重定（docs/调研/09 §4.5） */
#define DEBOUNCE_MS  5
#define STUCK_MS     5000       /* 一直低这么久就当它走了，免得手机压在上面时 P4 睡不下去 */

static struct ble_npl_event s_edge;
static struct ble_npl_callout s_settle, s_stuck;
static uint8_t s_reported;

static void report(uint8_t near)
{
    if (near != s_reported) {
        s_reported = near;
        rl_put(PN_RL_E_NFC_FD, &near, 1, .wake = near);
    }
}

static void on_isr(void *arg)
{
    gpio_intr_disable(PIN);
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_edge);
}

static void on_edge(struct ble_npl_event *ev)
{
    ble_npl_callout_reset(&s_settle, ble_npl_time_ms_to_ticks32(DEBOUNCE_MS));
}

/* 电平触发，所以总是等「和现在相反」的那个电平：轻睡里也能被它叫醒，又不会一直醒着 */
static void on_settle(struct ble_npl_event *ev)
{
    const bool near = gpio_get_level(PIN) == 0;
    report(near);
    if (near) {
        ble_npl_callout_reset(&s_stuck, ble_npl_time_ms_to_ticks32(STUCK_MS));
    } else {
        ble_npl_callout_stop(&s_stuck);
    }
    gpio_wakeup_enable(PIN, near ? GPIO_INTR_HIGH_LEVEL : GPIO_INTR_LOW_LEVEL);
    gpio_intr_enable(PIN);
}

static void on_stuck(struct ble_npl_event *ev) { report(0); }

void nfc_fd_init(void)
{
    struct ble_npl_eventq *q = nimble_port_get_dflt_eventq();
    ble_npl_event_init(&s_edge, on_edge, NULL);
    ble_npl_callout_init(&s_settle, q, on_settle, NULL);
    ble_npl_callout_init(&s_stuck, q, on_stuck, NULL);
    const gpio_config_t io = { .pin_bit_mask = 1ULL << PIN, .mode = GPIO_MODE_INPUT };   /* 外部有 10 kΩ 上拉 */
    ESP_ERROR_CHECK(gpio_config(&io));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN, on_isr, NULL));
    ble_npl_callout_reset(&s_settle, ble_npl_time_ms_to_ticks32(DEBOUNCE_MS));
}
