/*
 * radio_wifi.c —— Wi-Fi：扫描、连、掉了退避重连；没有手机时从网络对时。
 *
 * esp_wifi_* 每调一次都要和 C6 走一个来回，最多堵几秒，所以全在 radio 任务里调。端口函数只记下要什么；
 * 系统事件也转成消息交给 radio 任务，状态只有它一个在改。
 *
 * 报给核心的状态：CONNECTING 正在连；FAILED 这次没连上，原因在 err 里，后台接着试，连上了会再报 UP；
 * 只有新填的密码连着 AUTH_TRIES 次都不对才不再试。记住哪几个网络、换哪个连是核心的事。
 */
#include "radio_priv.h"

#include <stdatomic.h>
#include <string.h>
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "radio_util.h"

#define TX_POWER_QDBM  74               /* 18.5 dBm，单位 0.25 dBm（调研 08 §3.17） */
#define SCAN_MAX       64               /* 一次最多拿多少条回来整理 */
#define SCAN_SHOW      16
#define START_MS       5000
#define SCAN_MS        15000
#define JOIN_MS        20000            /* 驱动自己会报失败，这是防它不报 */
#define IP_MS          15000
#define LEAVE_MS       3000
#define SETTLE_MS      200              /* P4 深睡醒来时 C6 可能还连着，刚开起来先等它说一声 */
#define AUTH_TRIES     3
#define SNTP_EVERY_S   (24 * 3600)

_Static_assert(WIFI_REASON_MIC_FAILURE == 14 && WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT == 15 && WIFI_REASON_AUTH_FAIL == 202 &&
               WIFI_REASON_HANDSHAKE_TIMEOUT == 204 && WIFI_REASON_NO_AP_FOUND == 201 && WIFI_REASON_ASSOC_TOOMANY == 5 &&
               WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY == 210 && WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD == 211 &&
               WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD == 212 && WIFI_REASON_ASSOC_FAIL == 203 && WIFI_REASON_BEACON_TIMEOUT == 200 &&
               WIFI_REASON_AUTH_EXPIRE == 2 && WIFI_REASON_TIMEOUT == 39, "radio_util.c 里的原因编号和 IDF 对不上了");

static const char *TAG = "radio.wifi";

typedef struct { uint32_t gen; bool on; char ssid[PN_S_ID], psk[65]; } target_t;

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static target_t s_want;                 /* s_mux */
static atomic_bool s_scan, s_synced;
static atomic_uint s_time_at;           /* 上次对时是开机后第几秒，0 = 没对过 */
static pn_ev_t s_said = { .type = PN_EV_WIFI };     /* 最后报给核心的 */
static uint32_t s_drops;

static enum { ST_IDLE, ST_JOINING, ST_JOINED, ST_UP, ST_LEAVING } s_st;     /* JOINED：连上了，还没拿到地址 */
static target_t t;                      /* 正在连的 */
static bool s_inited, s_started, s_ready, s_scanning, s_sntp, s_was_up, s_gave_up;
static int s_fails, s_auth_fails;
static int64_t s_by, s_retry_at, s_scan_by;         /* 最晚等到什么时候 */

/* ---------- 说 ---------- */

static void tell(pn_wifi_st_t st, const char *err)
{
    pn_ev_t ev = { .type = PN_EV_WIFI, .u.wifi.st = st };
    strlcpy(ev.u.wifi.err, err, sizeof(ev.u.wifi.err));
    if (st > PN_WIFI_IDLE) {
        strlcpy(ev.u.wifi.ssid, t.ssid, sizeof(ev.u.wifi.ssid));
    }
    if (st == s_said.u.wifi.st && !strcmp(err, s_said.u.wifi.err) && !strcmp(ev.u.wifi.ssid, s_said.u.wifi.ssid)) {
        return;
    }
    s_said = ev;
    radio_post(&ev);
}

static void tell_up(uint32_t ip)
{
    int rssi = 0;
    esp_wifi_sta_get_rssi(&rssi);
    pn_ev_t ev = { .type = PN_EV_WIFI, .u.wifi = { .st = PN_WIFI_UP, .rssi = (int8_t)rssi } };
    const esp_ip4_addr_t a = { ip };
    esp_ip4addr_ntoa(&a, ev.u.wifi.ip, sizeof(ev.u.wifi.ip));
    strlcpy(ev.u.wifi.ssid, t.ssid, sizeof(ev.u.wifi.ssid));
    s_said = ev;
    radio_post(&ev);
}

bool wifi_is_up(void) { return s_said.u.wifi.st == PN_WIFI_UP; }

void wifi_now(plat_radio_info_t *out)
{
    out->wifi = s_said.u.wifi.st;
    out->wifi_rssi = s_said.u.wifi.rssi;
    out->wifi_drops = s_drops;
}

/* ---------- 从网络对时 ---------- */

static void on_sntp(struct timeval *tv) { s_synced = true; radio_kick(); }

static uint32_t up_s(void) { return (uint32_t)(plat_now_ms() / 1000) + 1; }
void wifi_time_set(void) { s_time_at = up_s(); radio_kick(); }

/* 手机一天内对过时就用手机的 */
static void sntp_step(bool up)
{
    if (atomic_exchange(&s_synced, false)) {
        s_time_at = up_s();
        pn_radio_rl_time(g_rl, 2);
        pn_ev_t ev = { .type = PN_EV_TIME };
        radio_post(&ev);
        ESP_LOGI(TAG, "从网络对好了时间");
    }
    const bool need = up && (!s_time_at || up_s() - s_time_at >= SNTP_EVERY_S);
    if (need == s_sntp) {
        return;
    }
    if (need) {
        esp_sntp_config_t c = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(2, ESP_SNTP_SERVER_LIST(CONFIG_PLAT_RADIO_NTP1, CONFIG_PLAT_RADIO_NTP2));
        c.wait_for_sync = false;
        c.sync_cb = on_sntp;
        if (esp_netif_sntp_init(&c) != ESP_OK) {
            return;
        }
    } else {
        esp_netif_sntp_deinit();
    }
    s_sntp = need;
}

/* ---------- 动作 ---------- */

static void forget(void *p, size_t n) { for (volatile uint8_t *v = p; n--;) *v++ = 0; }     /* 密码用完就抹，普通 memset 会被编译器省掉 */

static void leave(int64_t now)
{
    esp_wifi_disconnect();
    s_st = ST_LEAVING;
    s_by = now + LEAVE_MS;
}

static void failed(const char *why, bool auth, int64_t now)
{
    s_st = ST_IDLE;
    s_auth_fails = auth ? s_auth_fails + 1 : 0;
    s_gave_up = s_auth_fails >= AUTH_TRIES && !s_was_up;
    s_retry_at = now + ru_wifi_wait_ms(++s_fails);
    tell(PN_WIFI_FAILED, why);
}

static void join(int64_t now)
{
    wifi_config_t c = { .sta = { .scan_method = WIFI_ALL_CHANNEL_SCAN, .sort_method = WIFI_CONNECT_AP_BY_SIGNAL,
                                 .pmf_cfg.capable = true, .sae_pwe_h2e = WPA3_SAE_PWE_BOTH } };
    memcpy(c.sta.ssid, t.ssid, strnlen(t.ssid, sizeof(c.sta.ssid)));            /* 这两个字段都可以占满，不留结尾的 0 */
    memcpy(c.sta.password, t.psk, strnlen(t.psk, sizeof(c.sta.password)));
    esp_err_t e = esp_wifi_set_config(WIFI_IF_STA, &c);
    forget(&c, sizeof(c));
    if (e == ESP_OK) {
        e = esp_wifi_connect();
    }
    if (e == ESP_ERR_WIFI_CONN) {       /* C6 还连着上一个，先断开再来 */
        leave(now);
    } else if (e != ESP_OK) {
        ESP_LOGW(TAG, "连接没发出去：%s", esp_err_to_name(e));
        failed("连不上", false, now);
    } else {
        s_st = ST_JOINING;
        s_by = now + JOIN_MS;
        if (!s_fails) {                 /* 接着试的时候还显示上一次的原因，不来回闪 */
            tell(PN_WIFI_CONNECTING, "");
        }
    }
}

static void scan_end(bool ok)
{
    pn_ev_t ev = { .type = PN_EV_WIFI_SCAN };
    uint16_t n = 0;
    s_scanning = false;
    if (ok) {
        esp_wifi_scan_get_ap_num(&n);
    }
    n = n < SCAN_MAX ? n : SCAN_MAX;
    wifi_ap_record_t *rec = n ? plat_psram(n * sizeof(*rec)) : NULL;
    pn_ap_t *aps = rec ? plat_psram(n * sizeof(*aps)) : NULL;
    if (aps && esp_wifi_scan_get_ap_records(&n, rec) == ESP_OK) {
        for (int i = 0; i < n; i++) {
            memcpy(aps[i].ssid, rec[i].ssid, sizeof(aps[i].ssid) - 1);
            aps[i].rssi = rec[i].rssi;
            aps[i].lock = rec[i].authmode != WIFI_AUTH_OPEN;
        }
        ev.u.scan.n = (uint8_t)ru_aps_tidy(aps, n, SCAN_SHOW);
    }
    plat_free(rec);
    if (ev.u.scan.n) {
        ev.u.scan.aps = aps;
    }
    if (!radio_post(&ev) || !ev.u.scan.n) {
        plat_free(aps);
    }
}

/* 开不了也要给等着扫描结果的人一个回话 */
static void no_wifi(int64_t now)
{
    if (atomic_exchange(&s_scan, false)) {
        scan_end(false);
    }
    failed("Wi-Fi 打不开", false, now);
}

static void off(void)
{
    sntp_step(false);
    lan_stop();
    esp_wifi_stop();
    s_started = s_ready = s_scanning = false;
    s_st = ST_IDLE;
    tell(PN_WIFI_OFF, "");
}

static void on(int64_t now)
{
    esp_err_t e = ESP_OK;
    if (!s_inited) {
        /* 网络分流的「静态网卡」模式下这张网卡由 esp_hosted 建好了；别的模式归应用建 */
        if (!esp_netif_get_handle_from_ifkey("WIFI_STA_DEF")) {
            esp_netif_create_default_wifi_sta();
        }
        const wifi_init_config_t c = WIFI_INIT_CONFIG_DEFAULT();
        if ((e = esp_wifi_init(&c)) == ESP_OK && (e = esp_wifi_set_storage(WIFI_STORAGE_RAM)) == ESP_OK
            && (e = esp_wifi_set_mode(WIFI_MODE_STA)) == ESP_OK && (e = esp_wifi_set_country_code("CN", true)) == ESP_OK) {
            s_inited = true;
        }
    }
    if (e == ESP_OK) {
        e = esp_wifi_start();
    }
    s_started = e == ESP_OK;
    s_by = now + START_MS;
    if (!s_started) {
        ESP_LOGE(TAG, "Wi-Fi 打不开：%s", esp_err_to_name(e));
        no_wifi(now);
    }
}

/* ---------- radio 任务调 ---------- */

static void take_target(int64_t now)
{
    if (t.gen == s_want.gen) {
        return;
    }
    portENTER_CRITICAL(&s_mux);
    t = s_want;
    portEXIT_CRITICAL(&s_mux);
    s_fails = s_auth_fails = 0;
    s_was_up = s_gave_up = false;
    s_retry_at = 0;
    if (s_st == ST_JOINING || s_st == ST_JOINED || s_st == ST_UP) {
        leave(now);
    }
}

int64_t wifi_step(bool link, int64_t now)
{
    if (!link) {
        return RADIO_NEVER;
    }
    take_target(now);
    if (!t.on && !s_scan && !s_scanning) {
        if (s_started) {
            off();
        }
        return RADIO_NEVER;
    }
    if (!s_started) {
        if (now >= s_retry_at) {
            on(now);
        }
        return s_started ? s_by : s_retry_at;
    }
    if (!s_ready) {
        if (now >= s_by) {
            ESP_LOGE(TAG, "Wi-Fi 一直没起来");
            off();
            no_wifi(now);
            return s_retry_at;
        }
        return s_by;
    }
    if (s_scan && !s_scanning && (s_st == ST_IDLE || s_st == ST_UP)) {
        s_scan = false;
        s_scanning = true;
        s_scan_by = now + SCAN_MS;
        if (esp_wifi_scan_start(NULL, false) != ESP_OK) {
            scan_end(false);
        }
    }
    if (s_scanning) {                   /* 扫描时不发起连接 */
        if (now < s_scan_by) {
            return s_scan_by;
        }
        scan_end(false);
    }
    sntp_step(s_st == ST_UP);
    switch (s_st) {
    case ST_IDLE:
        if (!t.on || s_gave_up) {
            return RADIO_NEVER;
        }
        if (now >= s_retry_at) {
            join(now);
        }
        return s_st == ST_IDLE ? s_retry_at : s_by;
    case ST_JOINING:
    case ST_JOINED:
        if (now >= s_by) {
            failed(s_st == ST_JOINED ? "没拿到地址" : "连接超时", false, now);
            leave(now);
        }
        return s_by;
    case ST_LEAVING:
        if (now >= s_by) {
            s_st = ST_IDLE;
            return now;
        }
        return s_by;
    default:
        return now + 3600 * 1000;       /* 看看要不要再对一次时 */
    }
}

void wifi_msg(const radio_msg_t *m, int64_t now)
{
    if (!s_started || (!s_ready && m->id != MSG_STA_START)) {
        return;                         /* 关掉之前留下的 */
    }
    switch ((radio_msg_id_t)m->id) {
    case MSG_STA_START:
        s_ready = true;
        esp_wifi_set_max_tx_power(TX_POWER_QDBM);
        esp_wifi_set_ps(WIFI_PS_MIN_MODEM);         /* C6 同时跑蓝牙，不许不省电 */
        s_retry_at = now + SETTLE_MS;
        if (!t.on) {
            tell(PN_WIFI_IDLE, "");
        }
        break;
    case MSG_SCAN_DONE:
        if (s_scanning) {
            scan_end(m->v == 0);
        }
        break;
    case MSG_JOINED:
        if (!t.on || s_st == ST_LEAVING || strcmp(m->ssid, t.ssid)) {
            leave(now);                 /* 深睡以前连的那个，或者刚改了主意 */
        } else if (s_st != ST_UP) {
            s_st = ST_JOINED;
            s_by = now + IP_MS;
        }
        break;
    case MSG_GONE:
        if (s_st == ST_IDLE || s_st == ST_LEAVING) {
            s_st = ST_IDLE;
        } else if (s_st == ST_UP) {
            ESP_LOGW(TAG, "Wi-Fi 掉线，原因 %d", m->v);
            s_drops++;
            s_st = ST_IDLE;
            s_retry_at = now + ru_wifi_wait_ms(1);
            tell(PN_WIFI_CONNECTING, "");
        } else {
            bool auth;
            const char *why = ru_wifi_why(m->v, &auth);
            ESP_LOGW(TAG, "Wi-Fi 没连上，原因 %d，第 %d 次", m->v, s_fails + 1);
            failed(why, auth, now);
        }
        break;
    case MSG_IP:
        if (t.on && s_st != ST_LEAVING) {
            s_st = ST_UP;
            s_was_up = true;
            s_fails = s_auth_fails = 0;
            tell_up(m->ip);
        }
        break;
    case MSG_IP_LOST:
        if (s_st == ST_UP) {
            s_st = ST_JOINED;
            s_by = now + IP_MS;
            tell(PN_WIFI_CONNECTING, "");
        }
        break;
    default:
        break;
    }
}

void wifi_link_down(void)
{
    if (s_started) {
        sntp_step(false);
        lan_stop();
        if (s_scanning) {
            scan_end(false);
        }
        if (s_st == ST_UP) {
            s_drops++;
        }
        if (t.on && !s_gave_up) {
            tell(PN_WIFI_CONNECTING, "");
        }
    }
    s_inited = s_started = s_ready = false;
    s_st = ST_IDLE;
    s_retry_at = 0;
}

/* ---------- 别的任务调 ---------- */

int wifi_want(const char *ssid, const char *psk)
{
    if (ssid && !ru_join_ok(ssid, psk ? psk : "")) {
        return PN_E_ARG;
    }
    portENTER_CRITICAL(&s_mux);
    forget(s_want.psk, sizeof(s_want.psk));
    strlcpy(s_want.ssid, ssid ? ssid : "", sizeof(s_want.ssid));
    strlcpy(s_want.psk, ssid && psk ? psk : "", sizeof(s_want.psk));
    s_want.on = ssid != NULL;
    s_want.gen++;
    portEXIT_CRITICAL(&s_mux);
    radio_kick();
    return PN_OK;
}

void wifi_scan(void)
{
    s_scan = true;
    radio_kick();
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    radio_msg_t m = { 0 };
    if (base == IP_EVENT) {
        m.id = id == IP_EVENT_STA_GOT_IP ? MSG_IP : MSG_IP_LOST;
        m.ip = m.id == MSG_IP ? ((ip_event_got_ip_t *)data)->ip_info.ip.addr : 0;
    } else if (id == WIFI_EVENT_STA_START) {
        m.id = MSG_STA_START;
    } else if (id == WIFI_EVENT_SCAN_DONE) {
        m.id = MSG_SCAN_DONE;
        m.v = (int16_t)((wifi_event_sta_scan_done_t *)data)->status;
    } else if (id == WIFI_EVENT_STA_CONNECTED) {
        const wifi_event_sta_connected_t *e = data;
        m.id = MSG_JOINED;
        memcpy(m.ssid, e->ssid, e->ssid_len < sizeof(m.ssid) ? e->ssid_len : sizeof(m.ssid) - 1);
    } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
        m.id = MSG_GONE;
        m.v = ((wifi_event_sta_disconnected_t *)data)->reason;
    } else {
        return;
    }
    radio_msg(&m);
}

esp_err_t wifi_init(void)
{
    esp_log_level_set("eh_wifi", ESP_LOG_WARN);      /* 它在 INFO 里打 Wi-Fi 名字 */
    esp_err_t e = esp_netif_init();
    e = e ? e : esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    e = e ? e : esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    return e ? e : esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, on_event, NULL);
}
