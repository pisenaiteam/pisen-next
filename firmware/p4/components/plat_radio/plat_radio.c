/* plat_radio.c —— 见 plat_radio.h。一个 radio 任务管链路起停、出错重来和 Wi-Fi；端口函数只记下要什么，马上返回 */
#include "radio_priv.h"

#include <stdatomic.h>
#include <string.h>
#include <sys/time.h>
#include "bsp.h"
#include "eh_host_event.h"
#include "eh_host_power_save.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "radio_util.h"

#define NVS_NS        "pn_radio"        /* 这块板子的 SDIO 能跑多快。不放 kv 里，恢复出厂时不该丢 */
#define NVS_KHZ       "khz"
#define KHZ_SLOW      20000
#define KHZ_FAST      40000
#define SLOW_AFTER    3                 /* 快时钟连着这么多次没起来，这次开机就用慢的 */
#define CAP_OFF_AFTER 3                 /* 连着这么多次没起来才说「没有无线」，偶尔重建一次界面不用闪 */
#define C6_RESTART_MS 3000              /* C6 说「我要重启了」到能连上：它自己先等 0.5 s（esp_hosted 的 OTA_ACTIVATE_RESTART_TIMEOUT），起来再 1 s，留一倍 */
#define ALARM_SLEEP   3                 /* 四个闹钟的最后一个留给睡前「到点叫醒」，不报给核心 */

static const char *TAG = "radio";

pn_radio_rl_t *g_rl;
static SemaphoreHandle_t s_rl_mx;       /* 翻译层的锁 */
static QueueHandle_t s_q;
static const plat_radio_line_t *s_usb;

static atomic_bool s_redo, s_pause, s_paused;
static atomic_bool s_restarting;        /* C6 正在自己重启 */
static atomic_bool s_ready;             /* 这一次链路上 C6 报到过 */
static atomic_uint s_khz_want, s_khz;
static uint32_t s_opens, s_fails, s_row, s_resets, s_boot_ms;

/* ---------- radio 任务的消息 ---------- */

void radio_msg(const radio_msg_t *m)
{
    if (xQueueSend(s_q, m, pdMS_TO_TICKS(1000)) != pdTRUE) {
        ESP_LOGE(TAG, "丢了一条消息 %u", m->id);
    }
}

void radio_kick(void)
{
    const radio_msg_t m = { .id = MSG_KICK };
    xQueueSend(s_q, &m, 0);             /* 满了也没关系：里面有东西，它就一定会醒 */
}

void radio_redo(const char *why)
{
    if (!atomic_exchange(&s_redo, true) && why) {
        ESP_LOGW(TAG, "%s，重建链路", why);
    }
    radio_kick();
}

bool radio_post(pn_ev_t *ev)
{
    ev->t_ms = plat_now_ms();
    int rc;
    while ((rc = plat_post(ev)) == PN_E_AGAIN) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return rc == PN_OK;
}

/* ---------- 翻译层要的回调。都在它的锁里调，不许阻塞 ---------- */

static int cb_post(void *u, const pn_ev_t *ev)
{
    if (ev->type == PN_EV_ALARM && ev->u.n == ALARM_SLEEP) {
        return PN_OK;
    }
    if (ev->type == PN_EV_RADIO_BOOT) {
        radio_kick();
    }
    const int rc = plat_post(ev);
    return rc == PN_E_STATE ? PN_E_AGAIN : rc;      /* 核心在 app_main 最后才接上，C6 报到和还连着的手机先替它留着 */
}

static int64_t cb_now(void *u) { return plat_now_ms(); }

static int64_t cb_epoch(void *u, bool *valid)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    *valid = tv.tv_sec >= PN_EPOCH_MIN;
    return tv.tv_sec * 1000LL + tv.tv_usec / 1000;
}

static void cb_epoch_set(void *u, int64_t ms)
{
    const struct timeval tv = { .tv_sec = ms / 1000, .tv_usec = (ms % 1000) * 1000 };
    settimeofday(&tv, NULL);
}

static void cb_dead(void *u) { radio_redo(NULL); }

static SemaphoreHandle_t s_slept;
static void cb_sleep_ack(void *u, uint8_t level) { xSemaphoreGive(s_slept); }

static void cb_log(void *u, pn_log_lv_t lv, const char *msg)
{
    static const esp_log_level_t map[] = { ESP_LOG_ERROR, ESP_LOG_WARN, ESP_LOG_INFO, ESP_LOG_DEBUG };
    ESP_LOG_LEVEL(map[lv], "radio.rl", "%s", msg);
}

static void cb_lock(void *u)   { xSemaphoreTake(s_rl_mx, portMAX_DELAY); }
static void cb_unlock(void *u) { xSemaphoreGive(s_rl_mx); }

/* ---------- 自检 ---------- */

typedef struct { uint16_t seq; bool same; pn_rl_diag_rsp_t rsp; } diag_t;
static SemaphoreHandle_t s_diag_mx;     /* 一次一个 */
static QueueHandle_t s_diag_q;
static const void *s_echo;              /* 翻译层的锁护着 */
static size_t s_echo_n;

static void cb_diag(void *u, const pn_radio_rl_diag_t *d)
{
    const diag_t m = {
        .seq = d->seq,
        .same = d->n == s_echo_n && (!d->n || (s_echo && !memcmp(d->data, s_echo, d->n))),
        .rsp = { .what = d->what, .ok = d->ok, .val = d->val, .val2 = d->val2 },
    };
    xQueueSend(s_diag_q, &m, 0);
}

static void echo_set(const void *p, size_t n)
{
    cb_lock(NULL);
    s_echo = p;
    s_echo_n = n;
    cb_unlock(NULL);
}

int plat_radio_diag(uint8_t what, int32_t arg, const void *data, size_t n, pn_rl_diag_rsp_t *rsp, uint32_t timeout_ms)
{
    xSemaphoreTake(s_diag_mx, portMAX_DELAY);
    xQueueReset(s_diag_q);
    echo_set(data, n);
    uint16_t seq = 0;
    int rc = pn_radio_rl_diag(g_rl, what, arg, data, n, &seq);
    for (const int64_t end = plat_now_ms() + timeout_ms; !rc;) {
        const int64_t left = end - plat_now_ms();
        diag_t m;
        if (left <= 0 || xQueueReceive(s_diag_q, &m, pdMS_TO_TICKS(left)) != pdTRUE) {
            rc = PN_E_TIMEOUT;
        } else if (m.seq == seq) {      /* 上一个超时的回应可能这时候才到 */
            *rsp = m.rsp;
            rc = what == PN_RL_DIAG_ECHO && !m.same ? PN_E_CRC : PN_OK;
            break;
        }
    }
    echo_set(NULL, 0);
    xSemaphoreGive(s_diag_mx);
    return rc;
}

/* ---------- radio 任务：链路起来、断了重来，中间夹着 Wi-Fi ---------- */

static void caps(bool on)
{
    static int last = -1;
    if (last == on) {
        return;
    }
    last = on;
    plat_cap(PN_CAP_WIFI, on);
    plat_cap(PN_CAP_LAN, on);
    plat_cap(PN_CAP_ANCS, on);
}

/* 又一次没起来。返回什么时候再试 */
static int64_t link_failed(void)
{
    const int n = (int)++s_row;
    s_fails++;
    if (n == SLOW_AFTER && s_khz_want > KHZ_SLOW) {
        ESP_LOGW(TAG, "%u kHz 连着 %d 次没起来，这次开机改用 %d kHz", (unsigned)s_khz_want, n, KHZ_SLOW);
        s_khz_want = KHZ_SLOW;
    }
    if (n == CAP_OFF_AFTER) {
        ESP_LOGE(TAG, "C6 一直没起来");
        caps(false);
    }
    return plat_now_ms() + ru_link_wait_ms(n);
}

static bool c6_up(void)
{
    pn_radio_rl_info_t i;
    pn_radio_rl_info(g_rl, &i);
    return i.up;
}

static void radio_task(void *arg)
{
    const esp_reset_reason_t why = esp_reset_reason();
    uint8_t wake = why == ESP_RST_DEEPSLEEP ? PN_RL_WAKE_DEEP : why == ESP_RST_POWERON ? PN_RL_WAKE_COLD : PN_RL_WAKE_SOFT;
    /* 起链路之前要不要先复位 C6。它的 SDIO 收发计数一直累计，esp_hosted 这边每次都从 0 数起（eh_host_bus_sdio.c 的
     * bus_init_internal；Linux 版会去对齐，这版不会），说过话再重连就对不上，一包也收不到。
     * 所以只有它刚上电、深睡前自己卸过 SDIO、或者刚自己重启过，才能直接连。手机的蓝牙会断，可重建以后会话本来也得重来。 */
    bool reset = wake == PN_RL_WAKE_SOFT;
    bool dead = false;                  /* 驱动起不来，再试也没用 */
    int64_t retry_at = 0, opened_at = 0, due = 0;
    for (;;) {
        radio_msg_t m;
        const int64_t wait = due - plat_now_ms();
        if (xQueueReceive(s_q, &m, due == RADIO_NEVER ? portMAX_DELAY : wait > 0 ? pdMS_TO_TICKS(wait < 60000 ? wait : 60000) : 0) == pdTRUE) {
            wifi_msg(&m, plat_now_ms());
        }

        if (!s_ready && link_is_open() && c6_up()) {
            s_boot_ms = (uint32_t)(plat_now_ms() - opened_at);
            ESP_LOGI(TAG, "C6 报到，%u kHz，用了 %u ms", (unsigned)link_khz(), (unsigned)s_boot_ms);
            s_ready = true;
            s_row = 0;
            wake = PN_RL_WAKE_SOFT;
            caps(true);
        }

        const bool redo = atomic_exchange(&s_redo, false), restarting = atomic_exchange(&s_restarting, false);
        if (link_is_open() && (redo || restarting || s_pause || s_khz_want != s_khz)) {
            s_ready = false;
            wifi_link_down();
            link_close();
            retry_at = redo && !restarting && !s_pause ? link_failed() : 0;
        }
        if (restarting) {
            reset = false;
            retry_at = plat_now_ms() + C6_RESTART_MS;
        }
        s_paused = s_pause;
        if (s_paused || dead) {
            retry_at = s_row = 0;       /* 拿回来以后从头数、马上就试：C6 可能刚被烧好，不接着等上一次失败的那几十秒 */
            reset = true;
            due = RADIO_NEVER;
            continue;
        }
        if (!link_is_open()) {
            if (plat_now_ms() < retry_at) {
                due = retry_at;
                continue;
            }
            if (reset) {
                s_resets++;
                link_reset_c6();
            } else if (wake == PN_RL_WAKE_DEEP && !(bsp_boot()->wake_pins & BIT(BSP_P4_C6_WAKE_HOST))) {
                bsp_c6_wake();          /* 不是它叫醒 P4 的，它还睡着，SDIO 也卸了，不叫就一直连不上（调研 07 §4.5 坑一） */
            }
            reset = true;
            s_khz = s_khz_want;
            s_opens++;
            opened_at = plat_now_ms();
            const int rc = link_open(s_khz, wake);
            if (rc) {
                dead = rc == PN_E_INTERNAL;
                retry_at = link_failed();
                due = plat_now_ms();
                if (dead) {
                    caps(false);
                }
                continue;
            }
        }
        due = wifi_step(s_ready, plat_now_ms());
    }
}

static void on_hosted(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == EH_HOST_EVENT_TRANSPORT_FAILURE && link_is_open()) {
        radio_redo("SDIO 传输出错");
    }
}

/* ---------- 给自检、升级、睡眠用的 ---------- */

void plat_radio_info(plat_radio_info_t *out)
{
    memset(out, 0, sizeof(*out));
    pn_radio_rl_info(g_rl, &out->rl);
    out->paused = s_paused;
    out->khz = link_khz();
    out->opens = s_opens;
    out->fails = s_fails;
    out->row = s_row;
    out->resets = s_resets;
    out->boot_ms = s_boot_ms;
    link_lost(&out->tx_lost, &out->rx_lost);
    wifi_now(out);
}

int plat_radio_clock(uint32_t khz, bool keep, uint32_t timeout_ms)
{
    if (khz != KHZ_SLOW && khz != KHZ_FAST) {
        return PN_E_ARG;
    }
    s_khz_want = khz;
    radio_kick();
    for (const int64_t end = plat_now_ms() + timeout_ms; !(s_ready && s_khz == khz);) {
        if (plat_now_ms() > end) {
            return PN_E_TIMEOUT;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (link_khz() < khz) {
        return PN_E_UNSUPPORTED;
    }
    if (keep) {
        nvs_handle_t h;
        esp_err_t e = nvs_open(NVS_NS, NVS_READWRITE, &h);
        if (e == ESP_OK) {
            e = nvs_set_u32(h, NVS_KHZ, khz);
            e = e ? e : nvs_commit(h);
            nvs_close(h);
        }
        return e == ESP_OK ? PN_OK : PN_E_IO;
    }
    return PN_OK;
}

void plat_radio_hold(bool on)
{
    link_hold(on);
    pn_radio_rl_hold(g_rl, on);
}

int plat_radio_pause(uint32_t timeout_ms)
{
    s_pause = true;
    radio_kick();
    for (const int64_t end = plat_now_ms() + timeout_ms; !s_paused;) {
        if (plat_now_ms() > end) {
            return PN_E_TIMEOUT;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return PN_OK;
}

void plat_radio_resume(void)
{
    s_pause = false;
    radio_kick();
}

void plat_radio_c6_restarting(void)
{
    s_restarting = true;
    radio_kick();
}

int plat_radio_sleep(pn_sleep_t level, int64_t wake_at_ms, uint32_t timeout_ms)
{
    pn_radio_rl_alarm(g_rl, ALARM_SLEEP, wake_at_ms);
    xSemaphoreTake(s_slept, 0);
    const int rc = pn_radio_rl_sleep(g_rl, level == PN_SLEEP_DEEP ? PN_RL_SLEEP_DEEP : PN_RL_SLEEP_LIGHT);
    if (rc) {
        return rc;
    }
    if (xSemaphoreTake(s_slept, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
        /* 请求的回应和 SLEEP_ACK 各走各的，回应可能还在路上。带着它睡下去，醒来会被当成超时 */
        for (int i = 0; i < 20; i++) {
            if (link_idle()) {
                return PN_OK;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
    plat_radio_wake();
    return PN_E_TIMEOUT;
}

void plat_radio_wake(void)
{
    for (int i = 0; i < 40; i++) {
        if (pn_radio_rl_wake(g_rl) != PN_E_AGAIN) {
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    radio_redo("叫醒 C6 的消息发不出去");      /* 它以为 P4 还睡着，什么都不会再说，只能重来 */
}

void plat_radio_deep_enter(void)
{
    /* 到这里才装它的 GPIO7 中断：平时装着，C6 一重启就会把 P4 带倒（调研 07 §4.5 坑二） */
    const int e = eh_host_power_save_init();
    if (!e) {
        eh_host_power_save_start(EH_HOST_POWER_SAVE_TYPE_DEEP_SLEEP);
    }
    ESP_LOGE(TAG, "没进得了深睡 %d", e);
}

/* ---------- 端口 ---------- */

PN_RADIO_RL_THUNKS(g_rl)

static int p_send(void *ctx, uint8_t conn, uint8_t chan, const void *buf, size_t n)
{
    switch (conn) {
    case PN_CONN_LAN: return lan_send(buf, n);
    case PN_CONN_USB: return s_usb ? s_usb->send(chan, buf, n) : PN_E_LINK;
    default:          return pn_radio_rl_send(g_rl, conn, chan, buf, n);
    }
}

static int p_room(void *ctx, uint8_t conn)
{
    switch (conn) {
    case PN_CONN_LAN: return lan_room();
    case PN_CONN_USB: return s_usb ? s_usb->room() : 0;
    default:          return pn_radio_rl_room(g_rl, conn);
    }
}

static int p_close(void *ctx, uint8_t conn)
{
    switch (conn) {
    case PN_CONN_LAN: return lan_stop();
    case PN_CONN_USB: return s_usb ? s_usb->close() : PN_E_LINK;
    default:          return pn_radio_rl_close(g_rl, conn);
    }
}

static int p_bond_clear(void *ctx, uint8_t keep) { return pn_radio_rl_bond_clear(g_rl, keep); }

static int p_time_set(void *ctx, int64_t ms)
{
    cb_epoch_set(NULL, ms);
    wifi_time_set();
    return pn_radio_rl_time(g_rl, 1);
}

static int p_wifi_scan(void *ctx) { wifi_scan(); return PN_OK; }
static int p_wifi_join(void *ctx, const char *ssid, const char *psk, bool hidden) { return wifi_want(ssid, psk); }  /* 驱动指名找网络时本来就会点名问，隐藏的也能找到 */
static int p_wifi_leave(void *ctx) { return wifi_want(NULL, NULL); }
static int p_lan_listen(void *ctx, uint16_t ttl_s, uint16_t *port) { return lan_listen(ttl_s, port); }
static int p_lan_stop(void *ctx) { return lan_stop(); }

const pn_radio_port_t *plat_radio_port(void)
{
    static const pn_radio_port_t p = {
        PN_RADIO_RL_PORT_FNS,
        .send = p_send, .room = p_room, .close = p_close, .bond_clear = p_bond_clear, .time_set = p_time_set,
        .wifi_scan = p_wifi_scan, .wifi_join = p_wifi_join, .wifi_leave = p_wifi_leave, .lan_listen = p_lan_listen, .lan_stop = p_lan_stop,
    };
    return &p;
}

void plat_radio_set_usb(const plat_radio_line_t *ops) { s_usb = ops; }

esp_err_t plat_radio_init(void)
{
    static const pn_radio_rl_cfg_t cfg = {
        .tx = link_tx, .post = cb_post, .now_ms = cb_now, .epoch_ms = cb_epoch, .epoch_set = cb_epoch_set, .dead = cb_dead,
        .sleep_ack = cb_sleep_ack, .diag = cb_diag, .log = cb_log, .alloc = plat_psram, .lock = cb_lock, .unlock = cb_unlock,
    };
    s_q = xQueueCreate(16, sizeof(radio_msg_t));
    s_rl_mx = xSemaphoreCreateMutex();
    s_slept = xSemaphoreCreateBinary();
    s_diag_mx = xSemaphoreCreateMutex();
    s_diag_q = xQueueCreate(2, sizeof(diag_t));
    g_rl = pn_radio_rl_new(&cfg);
    if (!s_q || !s_rl_mx || !s_slept || !s_diag_mx || !s_diag_q || !g_rl) {
        return ESP_ERR_NO_MEM;
    }
    nvs_handle_t h;
    uint32_t khz = CONFIG_ESP_HOSTED_HOST_SDIO_CLK_KHZ;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, NVS_KHZ, &khz);
        nvs_close(h);
    }
    s_khz_want = khz;

    esp_err_t e = esp_event_handler_register(EH_HOST_EVENT, ESP_EVENT_ANY_ID, on_hosted, NULL);
    e = e ? e : link_init();
    e = e ? e : lan_init();
    e = e ? e : wifi_init();
    if (e) {
        return e;
    }
    return xTaskCreatePinnedToCore(radio_task, "radio", PLAT_T_RADIO_STACK, NULL, PLAT_T_RADIO_PRIO, NULL, PLAT_T_RADIO_CORE)
        == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
