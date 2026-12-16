#include "timekeep.h"

#include <sys/time.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "nimble/nimble_npl.h"
#include "nimble/nimble_port.h"
#include "soc/rtc.h"

#include "alarm_tab.h"
#include "rl.h"

/* 上电后系统时间从 1970 年走起，早于 2025-01-01 就是没对过时。软复位后 IDF 会接着走，不用再存一份。 */
#define EPOCH_SANE_MS 1735689600000LL

static const char *TAG = "time";
static alarm_tab_t s_tab;
static esp_timer_handle_t s_timer;
static struct ble_npl_event s_ev;

static int64_t now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

static void service(void)
{
    const int64_t now = now_ms();
    for (int id; (id = alarm_take_due(&s_tab, now)) >= 0;) {
        const uint8_t body = (uint8_t)id;
        rl_put(PN_RL_E_ALARM, &body, 1, .wake = true);
    }
    esp_timer_stop(s_timer);
    const int64_t next = alarm_next(&s_tab);
    if (next != 0 && now >= EPOCH_SANE_MS) {
        /* 多等 1 ms：毫秒是截断出来的，刚好到点时可能还差一点 */
        esp_timer_start_once(s_timer, (uint64_t)(next - now + 1) * 1000);
    }
}

static void on_ev(struct ble_npl_event *ev) { service(); }
static void on_timer(void *arg) { ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_ev); }

bool timekeep_xtal_ok(void)
{
    return rtc_clk_slow_src_get() == SOC_RTC_SLOW_CLK_SRC_XTAL32K;
}

void timekeep_init(void)
{
    ble_npl_event_init(&s_ev, on_ev, NULL);
    const esp_timer_create_args_t t = { .callback = on_timer, .name = "alarm" };
    ESP_ERROR_CHECK(esp_timer_create(&t, &s_timer));
    if (!timekeep_xtal_ok()) {
        ESP_LOGE(TAG, "32.768 kHz 晶振没起振，时间不准");
    }
}

void timekeep_set(const pn_rl_time_t *t)
{
    if (t->epoch_ms < EPOCH_SANE_MS) {
        return;
    }
    const struct timeval tv = { .tv_sec = t->epoch_ms / 1000, .tv_usec = (t->epoch_ms % 1000) * 1000 };
    settimeofday(&tv, NULL);
    service();
}

void timekeep_get(pn_rl_time_t *out)
{
    const int64_t now = now_ms();
    const bool ok = now >= EPOCH_SANE_MS;
    *out = (pn_rl_time_t){ .epoch_ms = ok ? now : 0, .valid = ok, .src = ok ? 3 : 0 };
}

void timekeep_alarm(uint8_t id, int64_t at_ms)
{
    if (!alarm_set(&s_tab, id, at_ms)) {
        ESP_LOGW(TAG, "没有 %u 号闹钟", id);
    }
    service();
}
