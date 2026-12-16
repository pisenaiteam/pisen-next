/* usb_log.c —— 日志串口：把每一行日志抄一份给电脑；自检时借它做 10 MB 回传。 */
#include "usb_int.h"
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define LINE    256             /* 在打日志那个任务的栈上。最小的栈只有 3 KB（按键），再长的行宁可截断 */
#define WAIT_MS  1000           /* 回传时这么久一个字节都没动，就算断了 */

static vprintf_like_t s_uart;   /* 原来的去处 */
static atomic_bool s_echo;      /* 回传期间日志让路 */
static atomic_uint s_lost, s_lost_all;
static SemaphoreHandle_t s_wake;

static bool put(const char *b, size_t n)
{
    if (tud_cdc_n_write_available(USB_LOG) < n) return false;
    tud_cdc_n_write(USB_LOG, b, n);
    tud_cdc_n_write_flush(USB_LOG);
    return true;
}

static int tee(const char *fmt, va_list ap)
{
    va_list cp;
    va_copy(cp, ap);
    const int r = s_uart(fmt, ap);
    if (!atomic_load(&s_echo) && tud_cdc_n_connected(USB_LOG)) {
        char b[LINE];
        int n = vsnprintf(b, sizeof b - 1, fmt, cp);
        if (n > (int)sizeof b - 2) { n = (int)sizeof b - 2; b[n - 1] = '\n'; }
        if (n > 0 && b[n - 1] == '\n') { b[n - 1] = '\r'; b[n++] = '\n'; }      /* 直接用终端软件看的时候不会变成楼梯 */
        const unsigned lost = atomic_load(&s_lost);
        char m[48];
        if (lost && put(m, (size_t)snprintf(m, sizeof m, "[来不及发，丢了 %u 字节]\r\n", lost))) atomic_fetch_sub(&s_lost, lost);
        if (n > 0 && !put(b, (size_t)n)) { atomic_fetch_add(&s_lost, (unsigned)n); atomic_fetch_add(&s_lost_all, (unsigned)n); }
    }
    va_end(cp);
    return r;
}

void usb_log_init(void)
{
    s_wake = xSemaphoreCreateBinary();
    s_uart = esp_log_set_vprintf(tee);
}

void usb_log_event(void)
{
    if (atomic_load(&s_echo)) xSemaphoreGive(s_wake);
    else tud_cdc_n_read_flush(USB_LOG);         /* 平时没人要听它说什么。不读掉的话，往里写的程序会一直卡住 */
}

void usb_log_info(plat_usb_info_t *o) { o->log_lost = atomic_load(&s_lost_all); }

/* ---------- 回传 ----------
 * 背夹：\r\n@ECHO <字节数>\r\n
 * 电脑：<字节数> 个字节，花样见 usb_logic.h；边发边收
 * 背夹：边核对边原样发回
 * 电脑：收齐（或者 1 秒没动静）后发 8 个十六进制数字加换行 = 它那边数出来错的和丢的 */

static bool step(void) { return xSemaphoreTake(s_wake, pdMS_TO_TICKS(WAIT_MS)) == pdTRUE; }

static int echo(uint8_t *b, size_t cap, uint32_t bytes, uint32_t *wrong)
{
    char m[32];
    uint32_t got = 0, bad = 0;
    tud_cdc_n_read_flush(USB_LOG);
    const size_t head = (size_t)snprintf(m, sizeof m, "\r\n@ECHO %u\r\n", (unsigned)bytes);
    while (!put(m, head)) if (!step()) return PN_E_TIMEOUT;         /* 前面的日志还没被读走 */
    for (size_t have = 0, off = 0; got < bytes || off < have;) {
        if (off == have) {
            off = 0;
            have = tud_cdc_n_read(USB_LOG, b, TU_MIN(cap, bytes - got));
            bad += usb_echo_check(b, have, got);
            got += have;
        }
        const uint32_t k = off < have ? tud_cdc_n_write(USB_LOG, b + off, have - off) : 0;
        off += k;
        if (!k && !step()) break;               /* 读不到，或者写不进 */
    }
    if (!got) return PN_E_TIMEOUT;
    tud_cdc_n_write_flush(USB_LOG);
    size_t n = 0;
    while (n < 9) {
        const uint32_t k = tud_cdc_n_read(USB_LOG, m + n, 9 - n);
        n += k;
        if (!k && !step()) return PN_E_TIMEOUT;
    }
    m[8] = 0;
    *wrong = bad + (bytes - got) + (uint32_t)strtoul(m, NULL, 16);
    return PN_OK;
}

int plat_usb_echo(uint32_t bytes, uint32_t *wrong)
{
    enum { CHUNK = 2048 };
    if (!s_wake || !tud_cdc_n_connected(USB_LOG)) return PN_E_LINK;
    uint8_t *b = plat_internal(CHUNK);
    if (!b) return PN_E_NOMEM;
    atomic_store(&s_echo, true);
    const int r = echo(b, CHUNK, bytes, wrong);
    atomic_store(&s_echo, false);
    plat_free(b);
    return r;
}
