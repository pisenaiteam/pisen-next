#include "rl.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "eh_cp_core.h"
#include "eh_cp_event.h"
#include "eh_cp_feat_peer_data.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nimble/nimble_npl.h"
#include "nimble/nimble_port.h"

#include "p4_link.h"
#include "power.h"

/* P4 睡着时最多攒多少。非来电通知一条 16 字节，64 条够一晚上；字节数给 App 的写入和通知正文留的。
 * 没有依据，按内存宽裕程度取，待实机调。 */
#define PARK_MSGS    64
#define PARK_BYTES   (24 * 1024)
/* 除 C_TX 以外，同时排着队等处理的命令数 */
#define CMD_BACKLOG  48
/* 一帧通知最长 = 特征值上限 512（蓝牙核心规范 卷 3 部分 F 3.2.9） */
#define SLOT_BODY    (sizeof(pn_rl_data_t) + 512)
#define RETRY_MS     50

static const char *TAG = "rl";

static rl_handler_t      s_h;
static p4_link_t         s_l;
static SemaphoreHandle_t s_lock;
static TaskHandle_t      s_task;
static QueueHandle_t     s_cmds, s_slots;
static uint8_t          *s_pool;
static size_t            s_pool_len;
static struct ble_npl_event s_ev_cmd, s_ev_ready, s_ev_lost;
static volatile bool     s_started;

static void lock(void)   { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }
static void kick(void)   { xTaskNotifyGive(s_task); }
static void post(struct ble_npl_event *ev) { ble_npl_eventq_put(nimble_port_get_dflt_eventq(), ev); }

static void drop(park_node_t *n) { free(n); }

/* ---------------- 收 ---------------- */

static rl_in_t *take_buffer(const pn_rl_hdr_t *h)
{
    rl_in_t *m = NULL;
    if (h->type != PN_RL_C_TX) {
        return malloc(sizeof(*m) + h->len);
    }
    if (h->len <= SLOT_BODY) {
        xQueueReceive(s_slots, &m, 0);
    }
    return m;
}

void rl_free(rl_in_t *m)
{
    if ((uint8_t *)m >= s_pool && (uint8_t *)m < s_pool + s_pool_len) {
        xQueueSend(s_slots, &m, 0);
    } else {
        free(m);
    }
}

/* 在 esp_hosted 的收发任务里跑，只许拷贝和入队 */
static void from_p4(uint32_t id, const uint8_t *buf, size_t len, void *ctx)
{
    pn_rl_hdr_t h;
    const uint8_t *body;
    if (!pn_rl_parse(buf, len, &h, &body)) {
        ESP_LOGW(TAG, "收到一条看不懂的消息，%u 字节", (unsigned)len);
        return;
    }
    switch (h.type) {
    case PN_RL_C_SLEEP:
        lock();
        p4_link_sleep(&s_l, body[0]);
        unlock();
        kick();
        return;
    case PN_RL_C_WAKE_ACK:
    case PN_RL_C_HELLO:
        lock();
        if (h.type == PN_RL_C_HELLO) {
            p4_link_hello(&s_l);
        } else {
            p4_link_wake_ack(&s_l);
        }
        power_p4_awake();
        unlock();
        kick();
        if (h.type == PN_RL_C_WAKE_ACK) {
            return;
        }
        break;
    default:
        break;
    }

    rl_in_t *m = take_buffer(&h);
    if (m != NULL) {
        m->h = h;
        memcpy(m->body, body, h.len);
        if (xQueueSend(s_cmds, &m, 0) == pdTRUE) {
            post(&s_ev_cmd);
            return;
        }
        rl_free(m);
    }
    ESP_LOGE(TAG, "%s 没收下", pn_rl_name(h.type));
    if (h.type == PN_RL_C_TX && body[0] < PN_RL_CONN_MAX) {
        rl_credit(body[0], 1, 1);
    }
}

static void on_cmd(struct ble_npl_event *ev)
{
    rl_in_t *m;
    while (xQueueReceive(s_cmds, &m, 0) == pdTRUE) {
        s_h.cmd(m);
    }
}

static void on_ready(struct ble_npl_event *ev) { s_h.ready(); }
static void on_lost(struct ble_npl_event *ev)  { s_h.lost(); }

/* 这个事件之前往 P4 发的东西会被 esp_hosted 悄悄丢掉还报成功（eh_cp_core.c 的 process_tx_pkt） */
static void on_hosted(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    lock();
    const bool first = p4_link_ready(&s_l);
    unlock();
    if (first) {
        post(&s_ev_ready);      /* 之后再通是 P4 那边重来，它会发 HELLO；这时说「我刚启动」会让它白对一遍 */
    }
}

/* ---------------- 发 ---------------- */

bool rl_put_(uint8_t type, const void *body, size_t len, const rl_opt_t *o)
{
    const size_t total = sizeof(pn_rl_hdr_t) + len + o->data_len;
    p4_msg_t *m = malloc(sizeof(*m) + total);
    if (m == NULL) {
        ESP_LOGE(TAG, "没内存，丢了一条 %s", pn_rl_name(type));
        return false;
    }
    m->n = (park_node_t){ .bytes = (uint16_t)total, .cls = p4_class_of(type, body), .wake = o->wake };
    if (pn_rl_pack(m->msg, total, type, 0, o->re, body, len, o->data, o->data_len) == 0) {
        ESP_LOGE(TAG, "%s 打包不成，%u 字节", pn_rl_name(type), (unsigned)total);
        free(m);
        return false;
    }
    bool ok = true;
    lock();
    if (o->first) {
        p4_link_put_first(&s_l, m);
    } else {
        ok = p4_link_put(&s_l, m);
    }
    unlock();
    if (!ok) {
        free(m);
    }
    kick();
    return ok;
}

void rl_credit(uint8_t conn, unsigned n, unsigned dropped)
{
    lock();
    p4_link_credit(&s_l, conn, n, dropped);
    unlock();
    kick();
}

void rl_nudge(void)
{
    lock();
    p4_link_nudge(&s_l);
    unlock();
    kick();
}

void rl_synced(void)
{
    lock();
    p4_link_synced(&s_l);
    unlock();
    kick();
}

void rl_fill_stats(pn_rl_stats_t *s)
{
    lock();
    s->parked = s_l.q.n;
    unlock();
}

void rl_log(uint8_t level, const char *fmt, ...)
{
    char text[120];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    ESP_LOG_LEVEL_LOCAL((esp_log_level_t)(level + 1), TAG, "%s", text);     /* ESP_LOG_ERROR 是 1 */
    rl_put(PN_RL_E_LOG, &level, 1, .data = text, .data_len = n < (int)sizeof(text) ? (size_t)n : sizeof(text) - 1);
}

/* 序号在真正交出去时才编：排队时被丢掉的不占号，P4 看到断号就一定是路上丢的 */
static bool transmit(uint8_t *msg, size_t len)
{
    static uint16_t s_seq;
    const uint16_t seq = s_seq == UINT16_MAX ? 1 : s_seq + 1;
    memcpy(msg + offsetof(pn_rl_hdr_t, seq), &seq, sizeof(seq));
    if (eh_cp_feat_peer_data_send(PN_RL_MSG_ID, msg, len) != ESP_OK) {
        return false;
    }
    s_seq = seq;
    return true;
}

static bool transmit_small(uint8_t type, const void *body, size_t len)
{
    uint8_t msg[sizeof(pn_rl_hdr_t) + 8];
    const size_t n = pn_rl_pack(msg, sizeof(msg), type, 0, 0, body, len, NULL, 0);
    return transmit(msg, n);
}

static void tx_task(void *arg)
{
    for (;;) {
        p4_msg_t *m = NULL;
        pn_rl_credit_t credit;
        lock();
        const p4_act_t act = p4_link_next(&s_l, &m, &credit);
        const uint8_t level = s_l.sleep_req;
        if (act == P4_CALL) {
            power_call_p4(s_l.st == P4_DEEP);       /* 和状态在同一把锁里，免得 P4 刚醒又把线拉高 */
        } else if (act == P4_RESYNC) {
            p4_link_resync(&s_l);
        }
        unlock();

        bool sent = true;
        switch (act) {
        case P4_IDLE:
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            break;
        case P4_SEND:
            sent = transmit(m->msg, m->n.bytes);
            if (sent) {
                free(m);
            } else {
                lock();
                p4_link_unsent(&s_l, m);
                unlock();
            }
            break;
        case P4_CREDIT:
            sent = transmit_small(PN_RL_E_CREDIT, &credit, sizeof(credit));
            if (!sent) {
                lock();
                p4_link_uncredit(&s_l, &credit);
                unlock();
            }
            break;
        case P4_ACK_SLEEP:
            sent = transmit_small(PN_RL_E_SLEEP_ACK, &level, 1);
            if (sent) {
                lock();
                if (p4_link_slept(&s_l)) {
                    power_p4_asleep(s_l.st == P4_DEEP);
                }
                unlock();
            }
            break;
        case P4_RESYNC:
            post(&s_ev_lost);
            break;
        case P4_CALL:
            break;
        }
        if (!sent) {
            vTaskDelay(pdMS_TO_TICKS(RETRY_MS));    /* P4 没在收，或 SDIO 队列满了 */
        }
    }
}

static void call_failed(void)
{
    lock();
    p4_link_call_failed(&s_l);
    unlock();
    kick();
}

void rl_start(const rl_handler_t *h, size_t tx_slots)
{
    s_h = *h;
    s_lock = xSemaphoreCreateMutex();
    s_cmds = xQueueCreate(tx_slots + CMD_BACKLOG, sizeof(rl_in_t *));
    s_slots = xQueueCreate(tx_slots, sizeof(rl_in_t *));
    const size_t one = (sizeof(rl_in_t) + SLOT_BODY + 3) & ~(size_t)3;
    s_pool_len = one * tx_slots;
    s_pool = malloc(s_pool_len);
    assert(s_lock && s_cmds && s_slots && s_pool);
    for (size_t i = 0; i < tx_slots; i++) {
        rl_in_t *m = (rl_in_t *)(s_pool + i * one);
        xQueueSend(s_slots, &m, 0);
    }
    p4_link_init(&s_l, PARK_MSGS, PARK_BYTES, drop);
    ble_npl_event_init(&s_ev_cmd, on_cmd, NULL);
    ble_npl_event_init(&s_ev_ready, on_ready, NULL);
    ble_npl_event_init(&s_ev_lost, on_lost, NULL);
    ESP_ERROR_CHECK(xTaskCreate(tx_task, "rl_tx", 3072, NULL, 15, &s_task) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    power_on_call_failed(call_failed);
    s_started = true;
}

/* esp_hosted 在 app_main 之前就自己开工了，而且要等所有「扩展」都初始化完，才告诉 P4「我起来了」
 * （eh_cp_core.c 的 host_reset_task）。所以把自己登记成最后一个扩展，在里面等 rl_start()：
 * 晚登记几十毫秒，P4 的头几条命令就没人接，「通了」的事件也会错过。 */
static esp_err_t join_hosted(void)
{
    while (!s_started) {
        vTaskDelay(1);
    }
    ESP_ERROR_CHECK(esp_event_handler_register(EH_CP_EVENT, EH_CP_EVT_PRIVATE_RPC_READY, on_hosted, NULL));
    ESP_ERROR_CHECK(eh_cp_feat_peer_data_register_callback(PN_RL_MSG_ID, from_p4, NULL));
    return ESP_OK;
}
EH_CP_FEAT_REGISTER(join_hosted, NULL, "pn_rl", tskNO_AFFINITY, 300);
