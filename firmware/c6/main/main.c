/* main.c —— C6 的启动次序，和 P4 命令的分发。
 * 除了收发 SDIO 和互相叫醒，业务代码全在 NimBLE 主机任务里跑，各模块之间不用加锁。 */
#include <string.h>

#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs_flash.h"

#include "ancs.h"
#include "ble.h"
#include "diag.h"
#include "nfc_fd.h"
#include "power.h"
#include "rl.h"
#include "timekeep.h"

static const char *TAG = "main";

static void nvs_start(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGE(TAG, "NVS 打不开（%s），清空重来，配对会丢", esp_err_to_name(e));
        ESP_ERROR_CHECK(nvs_flash_erase());
        e = nvs_flash_init();
    }
    ESP_ERROR_CHECK(e);
}

/* re = 回应哪条 HELLO；0 = 刚启动 */
static void report_boot(uint16_t re)
{
    pn_rl_time_t t;
    timekeep_get(&t);
    pn_rl_boot_t b = {
        .proto = PN_RL_VER,
        .reset_reason = (uint8_t)esp_reset_reason(),
        .rtc_xtal32k = timekeep_xtal_ok(),
        .time_valid = t.valid,
        .epoch_ms = t.epoch_ms,
        .up_ms = (uint32_t)(esp_timer_get_time() / 1000),
    };
    strlcpy(b.fw, esp_app_get_description()->version, sizeof(b.fw));
    ble_fill_boot(&b);
    rl_put(PN_RL_E_BOOT, &b, sizeof(b), .first = true, .re = re);
}

static void on_ready(void) { report_boot(0); }

static void on_hello(uint16_t seq)
{
    static bool s_confirmed;
    report_boot(seq);
    ble_p4_restarted();
    ble_report(false);
    ancs_report();
    rl_synced();
    if (!s_confirmed) {
        s_confirmed = true;
        esp_ota_mark_app_valid_cancel_rollback();       /* 能和 P4 说话，以后就还能再升级，这版算数 */
    }
}

static void on_lost(void)
{
    ble_report(true);
    ancs_report();
    rl_synced();
}

static void on_cmd(rl_in_t *m)
{
    const uint16_t seq = m->h.seq;
    const void *p = m->body;                            /* 结构体都是按字节紧排的，直接套上去读没有对齐问题 */
    switch (m->h.type) {
    case PN_RL_C_HELLO:
        on_hello(seq);
        break;
    case PN_RL_C_TX:
        ble_tx(m);                                      /* 这块内存由它接着管 */
        return;
    case PN_RL_C_CACHE: {
        const pn_rl_data_t *d = p;
        ble_cache(d->conn, d->chan, m->body + sizeof(*d), m->h.len - sizeof(*d));
        break;
    }
    case PN_RL_C_ADV:
        ble_adv(p);
        break;
    case PN_RL_C_PAIR_WINDOW:
        ble_pair_window(p);
        break;
    case PN_RL_C_NUMCMP: {
        const pn_rl_numcmp_rsp_t *r = p;
        ble_numcmp(r->conn, r->ok);
        break;
    }
    case PN_RL_C_SECURITY:
        ble_security(m->body[0]);
        break;
    case PN_RL_C_DISCONNECT:
        ble_disconnect(m->body[0]);
        break;
    case PN_RL_C_BOND_CLEAR:
        ble_bond_clear(m->body[0]);
        break;
    case PN_RL_C_ADDR_ROTATE:
        ble_addr_rotate();
        break;
    case PN_RL_C_CONN_PROFILE: {
        const pn_rl_conn_profile_t *c = p;
        ble_profile(c->conn, c->profile);
        break;
    }
    case PN_RL_C_TIME_SET:
        timekeep_set(p);
        break;
    case PN_RL_C_TIME_GET: {
        pn_rl_time_t t;
        timekeep_get(&t);
        rl_put(PN_RL_E_TIME, &t, sizeof(t), .re = seq);
        break;
    }
    case PN_RL_C_ALARM_SET: {
        const pn_rl_alarm_t *a = p;
        timekeep_alarm(a->id, a->at_ms);
        break;
    }
    case PN_RL_C_ANCS_ENABLE:
        ancs_enable(m->body[0]);
        break;
    case PN_RL_C_ANCS_GET:
        ancs_get(p, seq);
        break;
    case PN_RL_C_ANCS_ACT:
        ancs_act(p, seq);
        break;
    case PN_RL_C_BATT:
        ble_battery(m->body[0]);
        break;
    case PN_RL_C_STATS_GET:
        diag_stats(seq);
        break;
    case PN_RL_C_DIAG: {
        const pn_rl_diag_req_t *q = p;
        diag_run(q, m->body + sizeof(*q), m->h.len - sizeof(*q), seq);
        break;
    }
    default:
        rl_log(RL_LOG_W, "不归 C6 管的消息 0x%02x", m->h.type);
        break;
    }
    rl_free(m);
}

void app_main(void)
{
    static const rl_handler_t k_handler = { .cmd = on_cmd, .ready = on_ready, .lost = on_lost };
    nvs_start();
    ESP_ERROR_CHECK(esp_event_loop_create_default());   /* esp_hosted 也会建，它把这个函数改成了可以重复调 */
    power_init();
    ble_init();
    timekeep_init();
    nfc_fd_init();
    ancs_init();
    rl_start(&k_handler, PN_RL_CONN_MAX * BLE_CREDITS);
    ble_run();
    ESP_LOGI(TAG, "%s 起来了，慢钟%s", esp_app_get_description()->version, timekeep_xtal_ok() ? "用晶振" : "退回内部，时间不准");
}
