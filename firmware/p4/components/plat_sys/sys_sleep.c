/* sys_sleep.c —— 睡眠：够闲了就和 C6 说好，轻睡或深睡；醒来恢复。判断在 pl_sleep.c，脚在 bsp_sleep.c */
#include "sys_sleep.h"
#include "bsp.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pl_sleep.h"
#include "sdkconfig.h"

#if CONFIG_PN_SLEEP_LIGHT
#define LIGHT_ON        true
#else
#define LIGHT_ON        false
#endif
#if CONFIG_PN_SLEEP_DEEP
#define DEEP_ON         true
#else
#define DEEP_ON         false
#endif

#define POLL_MS         500
#define REQ_MS          1000        /* 等 C6 答应最多多久 */
#define BACKOFF_MS      10000       /* C6 没答应，过这么久再问 */
#define SAY_MS          60000       /* 一直有人拦着，多久说一次是谁 */

static const char *TAG = "sys.sleep";
static TaskHandle_t s_task;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static pn_sleep_t s_allow;
static int64_t s_wake_at;
static const plat_link_sleep_t *s_link;

void sys_sleep_allow(pn_sleep_t level, int64_t wake_at_ms)
{
    portENTER_CRITICAL(&s_mux);
    s_allow = level;
    s_wake_at = wake_at_ms;
    portEXIT_CRITICAL(&s_mux);
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

void sys_sleep_link(const plat_link_sleep_t *ops) { s_link = ops; }

static uint32_t busy_now(void)
{
    return (sys_screen_now() != PN_SCR_OFF ? PL_BUSY_SCREEN : 0) | (sys_usb_attached() ? PL_BUSY_USB : 0)
         | (bsp_can_sleep() ? 0 : PL_BUSY_BOARD) | (s_link ? 0 : PL_BUSY_LINK);
}

/* 这件事从什么时候起一直成立；0 = 现在不成立 */
static int64_t since(bool yes, int64_t t, int64_t now)
{
    if (!yes) {
        return 0;
    }
    return t ? t : now;
}

/* C6 答应过要睡，它自己多半也睡着了 */
static void link_back(bool by_c6)
{
    if (!by_c6) {
        bsp_c6_wake();
    }
    s_link->woke();
}

static void light(uint32_t timer_ms)
{
    const int64_t t0 = plat_now_ms();
    esp_sleep_enable_timer_wakeup(timer_ms * 1000ULL);
    bsp_light_sleep_arm();
    const esp_err_t e = esp_light_sleep_start();
    const bool by_c6 = bsp_light_sleep_done();
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
    link_back(by_c6);
    ESP_LOGI(TAG, "轻睡 %lld ms，%s", plat_now_ms() - t0, e == ESP_OK ? (by_c6 ? "C6 叫醒" : "自己醒") : esp_err_to_name(e));
    plat_post_n(PN_EV_WAKE, PN_SLEEP_LIGHT);
}

static void __attribute__((noreturn)) deep(void)
{
    ESP_LOGI(TAG, "进深睡");
    bsp_quiet_for_deep_sleep();
    esp_sleep_enable_timer_wakeup(PL_BATT_CHECK_MS * 1000ULL);
    bsp_deep_sleep_arm();
    s_link->deep_enter();
    bsp_reboot("没睡成");            /* 外设都停了，脚也锁了，只能重来 */
}

static void sleep_task(void *arg)
{
    int64_t dark = 0, quiet = 0, hold_off = 0, said = 0;
    for (;;) {
        portENTER_CRITICAL(&s_mux);
        pl_sleep_in_t in = { .allow = s_allow, .light_on = LIGHT_ON, .deep_on = DEEP_ON };
        const int64_t wake_at = s_wake_at;
        portEXIT_CRITICAL(&s_mux);
        const int64_t now = plat_now_ms();
        if (in.allow == PN_SLEEP_NONE) {
            dark = quiet = 0;
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        bsp_batt_t b;
        bsp_batt_get(&b);
        in.busy = busy_now();
        in.ext = b.ext;
        in.pct = b.valid ? b.pct : 100;             /* 电池读不出来，不当成没电 */
        dark = since(!(in.busy & PL_BUSY_SCREEN), dark, now);
        quiet = since(!in.busy, quiet, now);
        in.dark_ms = dark ? now - dark : 0;
        in.quiet_ms = quiet ? now - quiet : 0;
        if (in.busy && now - said >= SAY_MS) {
            said = now;
            ESP_LOGI(TAG, "核心允许睡，但有人拦着：%#lx（1 屏 2 USB 4 键灯马达 NFC 8 没有 C6 链路）", (unsigned long)in.busy);
        }
        const pn_sleep_t level = now < hold_off ? PN_SLEEP_NONE : pl_sleep_pick(&in);
        if (level == PN_SLEEP_NONE) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(POLL_MS));
            continue;
        }
        const int64_t at = wake_at && level == PN_SLEEP_DEEP ? wake_at - PL_DEEP_BOOT_MS : wake_at;
        const int e = s_link->sleep_req(level, at, REQ_MS);
        if (e != PN_OK) {
            ESP_LOGW(TAG, "C6 没答应睡：%d", e);
            hold_off = plat_now_ms() + BACKOFF_MS;
            continue;
        }
        if (busy_now() || s_allow < level) {        /* 等 C6 的这一会儿有人按了键，或核心又有事了 */
            link_back(false);
            continue;
        }
        if (level == PN_SLEEP_DEEP) {
            deep();
        }
        light(pl_sleep_timer_ms(&in, level));
        quiet = 0;
    }
}

esp_err_t sys_sleep_start(void)
{
    plat_cap(PN_CAP_SLEEP_LIGHT, LIGHT_ON);
    plat_cap(PN_CAP_SLEEP_DEEP, DEEP_ON);
    if (!LIGHT_ON && !DEEP_ON) {
        return ESP_OK;
    }
    return xTaskCreatePinnedToCore(sleep_task, "sleep", PLAT_T_SLEEP_STACK, NULL, PLAT_T_SLEEP_PRIO, &s_task, PLAT_T_SLEEP_CORE)
        == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void plat_sys_early(void)
{
#if CONFIG_PN_SLEEP_DEEP
    const bsp_boot_t *b = bsp_boot();
    if (b->why == PN_BOOT_WAKE_DEEP && b->wake_pins == 0) {
        /* 定时器叫醒的，只为量一次电池：没电的话 bsp_early_run() 已经断电了。C6 一直以为 P4 睡着，不用告诉它 */
        esp_sleep_enable_timer_wakeup(PL_BATT_CHECK_MS * 1000ULL);
        bsp_deep_sleep_arm();
        esp_deep_sleep_start();
    }
#endif
}
