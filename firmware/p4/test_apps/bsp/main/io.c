#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "t.h"
#include "tinyusb.h"
#include "tinyusb_cdc_acm.h"
#include "tinyusb_default_config.h"

#define CDC             TINYUSB_CDC_ACM_0
#define STUCK_MS        200         /* 电脑那头开着口却不收，等这么久就不等了 */

static volatile bool s_opened;

static void cdc_write(const char *s, size_t n, uint32_t wait_ms)
{
    while (n && tud_cdc_n_connected(CDC)) {
        const size_t k = tinyusb_cdcacm_write_queue(CDC, (const uint8_t *)s, n);
        (void)tinyusb_cdcacm_write_flush(CDC, 0);
        s += k;
        n -= k;
        if (!k) {
            if (wait_ms < 5) {
                return;
            }
            wait_ms -= 5;
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
}

static void cdc_text(const char *s, uint32_t wait_ms)
{
    while (*s) {
        const size_t n = strcspn(s, "\n");
        cdc_write(s, n, wait_ms);
        s += n;
        if (*s) {
            cdc_write("\r\n", 2, wait_ms);      /* 终端软件要回车加换行 */
            s++;
        }
    }
}

void out(const char *fmt, ...)
{
    char line[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    fputs(line, stdout);
    fflush(stdout);
    cdc_text(line, STUCK_MS);
}

/* 日志也抄一份给 USB。可能在 USB 自己的任务里调到，绝不能等 */
static int log_both(const char *fmt, va_list ap)
{
    char line[256];
    va_list copy;
    va_copy(copy, ap);
    vsnprintf(line, sizeof line, fmt, copy);
    va_end(copy);
    cdc_text(line, 0);
    return vprintf(fmt, ap);
}

static void on_line(int itf, cdcacm_event_t *e)
{
    s_opened |= e->line_state_changed_data.dtr;
}

bool io_opened(void)
{
    const bool v = s_opened;
    s_opened = false;
    return v;
}

int in_key(uint32_t wait_ms)
{
    for (;;) {
        uint8_t c;
        size_t n = 0;
        if ((tinyusb_cdcacm_read(CDC, &c, 1, &n) == ESP_OK && n) || uart_read_bytes(UART_NUM_0, &c, 1, 0) == 1) {
            return c;
        }
        if (wait_ms < 10) {
            return -1;
        }
        wait_ms -= 10;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void io_start(void)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(uart_driver_install(UART_NUM_0, 256, 0, 0, NULL, 0));
    const tinyusb_config_t u = TINYUSB_DEFAULT_CONFIG();
    const tinyusb_config_cdcacm_t c = { .cdc_port = CDC, .callback_line_state_changed = on_line };
    ESP_ERROR_CHECK_WITHOUT_ABORT(tinyusb_driver_install(&u));
    ESP_ERROR_CHECK_WITHOUT_ABORT(tinyusb_cdcacm_init(&c));
    esp_log_set_vprintf(log_both);
}
