/*
 * radio_link.c —— 和 C6 的 SDIO 链路：esp_hosted 3.1.0 的起停、自定义消息的收发。什么时候起、什么时候重来由 plat_radio.c 定。
 *
 * 发：翻译层排进 s_txq → 泵任务用异步请求交给 esp_hosted，最多 WINDOW 条没回应。
 * 收：esp_hosted 的收任务抄进 s_rxq → 泵任务喂给翻译层；核心满了就留着，过几毫秒原样再喂。
 * 每条都带着「第几代」：链路重建时加一，上一代没处理完的一律作废。
 */
#include "radio_priv.h"

#include <stdatomic.h>
#include <string.h>
#include "bsp.h"
#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "eh_host_core.h"
#include "eh_host_feat_rpc.h"
#include "eh_host_feat_rpc_ext_v2_types.h"
#include "eh_host_mcu_transport_state.h"
#include "eh_host_port_task.h"
#include "eh_host_power_save.h"
#include "eh_host_transport_config.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "gen_v2.h"
#include "plat_store.h"

/* 少设一项都不会报错，只会在坏的时候出大事，所以在这里拦（调研 07 §4.4、§4.5） */
#if CONFIG_ESP_HOSTED_HOST_TRANSPORT_RESTART_ON_FAILURE
#error "默认开着：SDIO 一出错 P4 就重启，录音会丢。sdkconfig.defaults 加 CONFIG_ESP_HOSTED_HOST_TRANSPORT_RESTART_ON_FAILURE=n"
#endif
#if CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN
#error "默认开着：app_main 之前就去碰 C6。sdkconfig.defaults 加 CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN=n"
#endif
#if CONFIG_ESP_HOSTED_HOST_FEAT_POWER_SAVE_AUTO_INIT
#error "默认开着：C6 一重启，GPIO7 的中断就让 P4 abort()。sdkconfig.defaults 加 CONFIG_ESP_HOSTED_HOST_FEAT_POWER_SAVE_AUTO_INIT=n"
#endif
#if CONFIG_ESP_HOSTED_HOST_FEAT_PEER_DATA_AUTO_INIT
#error "默认开着：每条消息都再抄一份投进系统事件队列，会把它挤满。sdkconfig.defaults 加 CONFIG_ESP_HOSTED_HOST_FEAT_PEER_DATA_AUTO_INIT=n"
#endif
#if !CONFIG_ESP_HOSTED_HOST_FEAT_PEER_DATA || !CONFIG_ESP_HOSTED_HOST_FEAT_POWER_SAVE || !CONFIG_ESP_HOSTED_HOST_FEAT_WIFI
#error "要打开 CONFIG_ESP_HOSTED_HOST_FEAT_PEER_DATA、_POWER_SAVE、_WIFI"
#endif
#if !CONFIG_ESP_HOSTED_HOST_CP_RESET_STRATEGY_ONLY_IF_NECESSARY
#error "什么时候复位 C6 由 plat_radio.c 定，esp_hosted 不要每次都复位：CONFIG_ESP_HOSTED_HOST_CP_RESET_STRATEGY_ONLY_IF_NECESSARY=y"
#endif

#define WINDOW         4
#define TXQ_LEN        64
#define RXQ_LEN        128
#define RSP_MS         3000
#define RX_WAIT_MS     200              /* 收的队列满了，最多堵 esp_hosted 的收任务这么久 */
#define RESET_LOW_MS   10
#define RESET_WAIT_MS  1000             /* 放开复位到 C6 的 SDIO 能应答，至少 1 s（调研 08 §3.16） */

static const char *TAG = "radio.link";

typedef struct { uint8_t *d; uint16_t n; uint16_t gen; } item_t;

static QueueHandle_t s_txq, s_rxq;
static TaskHandle_t s_pump;
static SemaphoreHandle_t s_gate;        /* 交给 esp_hosted 的那一下和拆链路互斥，不然会用到拆掉的东西 */
static bool s_open;                     /* s_gate */
static _Atomic uint16_t s_gen;
static atomic_int s_inflight;
static atomic_bool s_lost, s_hold;
static atomic_uint s_tx_lost, s_rx_lost, s_khz;

bool link_is_open(void) { return s_open; }
bool link_idle(void) { return !s_inflight && !uxQueueMessagesWaiting(s_txq); }
void link_hold(bool on) { s_hold = on; }
void link_lost(uint32_t *tx, uint32_t *rx) { *tx = s_tx_lost; *rx = s_rx_lost; }
uint32_t link_khz(void) { return s_khz; }

/* ---------- 发 ---------- */

/* 放的人都持着翻译层的锁，所以看过有空就一定放得进 */
int link_tx(void *u, const uint8_t *msg, size_t n)
{
    item_t it = { .n = (uint16_t)n, .gen = s_gen };
    if (!uxQueueSpacesAvailable(s_txq) || !(it.d = plat_psram(n))) {
        return PN_E_AGAIN;
    }
    memcpy(it.d, msg, n);
    xQueueSend(s_txq, &it, 0);
    xTaskNotifyGive(s_pump);
    return PN_OK;
}

/* 在 esp_hosted 的收任务或定时器任务里。resp_event_status 不是 0 = C6 收到了但没人接 */
static void on_rsp(void *resp, void *ctx, int status)
{
    const bool ok = !status && resp && !((eh_rpc_ctrl_cmd_t *)resp)->resp_event_status;
    if (resp) {
        eh_rpc_ctrl_cmd_free(resp);
    }
    if ((uintptr_t)ctx != s_gen) {
        return;
    }
    if (!ok) {
        s_tx_lost++;
        s_lost = true;
    }
    s_inflight--;
    xTaskNotifyGive(s_pump);
}

static void submit(item_t *it)
{
    bool ok = true;
    xSemaphoreTake(s_gate, portMAX_DELAY);
    if (s_open && it->gen == s_gen) {
        /* 没就绪时 eh_host_feat_rpc_request() 会堵 5 秒，还不放 req，所以先问一声 */
        eh_rpc_ctrl_cmd_t *req = NULL;
        ok = eh_host_feat_rpc_is_running() && eh_host_mcu_transport_state_is_tx_ready() && (req = eh_rpc_ctrl_cmd_alloc());
        if (ok) {
            req->msg_id = RPC_ID__Req_CustomRpc;
            req->rpc_rsp_cb = on_rsp;
            req->rpc_rsp_cb_ctx = (void *)(uintptr_t)it->gen;
            req->rsp_timeout_ms = RSP_MS;
            req->u.peer_data.custom_msg_id = PN_RL_MSG_ID;
            req->u.peer_data.data = it->d;
            req->u.peer_data.len = it->n;
            it->d = NULL;                       /* 连同 req 归它，成不成都由它放 */
            s_inflight++;
            ok = eh_host_feat_rpc_request(RPC_ID__Req_CustomRpc, req, 0, NULL) == 0;
            if (!ok) {
                s_inflight--;
            }
        }
    }
    xSemaphoreGive(s_gate);
    plat_free(it->d);
    if (!ok) {
        s_tx_lost++;
        radio_redo("消息交不出去");
    }
}

/* ---------- 收 ---------- */

static void on_custom(const void *cmd, void *ctx)
{
    const eh_rpc_peer_data_blob_t *m = &((const eh_rpc_ctrl_cmd_t *)cmd)->u.e_peer_data;
    if (m->custom_msg_id != PN_RL_MSG_ID || !m->len || m->len > PN_RL_MAX) {
        return;
    }
    item_t it = { plat_psram(m->len), (uint16_t)m->len, s_gen };
    if (it.d) {
        memcpy(it.d, m->data, it.n);
        if (xQueueSend(s_rxq, &it, pdMS_TO_TICKS(RX_WAIT_MS)) == pdTRUE) {
            xTaskNotifyGive(s_pump);
            return;
        }
        plat_free(it.d);
    }
    s_rx_lost++;                                /* 翻译层会从断号看出来 */
}

static void pump_task(void *arg)
{
    item_t in = { 0 }, out;                     /* in：正在喂的那条 */
    int64_t tick_at = 0;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(in.d ? 5 : 100));
        while (in.d || xQueueReceive(s_rxq, &in, 0) == pdTRUE) {
            if (in.gen == s_gen && pn_radio_rl_input(g_rl, in.d, in.n) == PN_E_AGAIN) {
                break;
            }
            plat_free(in.d);
            in.d = NULL;
        }
        if (!s_hold && atomic_exchange(&s_lost, false)) {
            pn_radio_rl_resync(g_rl);
        }
        while (s_inflight < WINDOW && xQueueReceive(s_txq, &out, 0) == pdTRUE) {
            submit(&out);
        }
        const int64_t now = plat_now_ms();
        if (now >= tick_at) {
            tick_at = now + 100;
            pn_radio_rl_tick(g_rl);
        }
    }
}

/* ---------- 起停 ---------- */

/* esp_hosted 3.1.0 的毛病：发送任务一上来先等 C6 的 INIT，等的时候不看是不是要收摊（eh_host_bus_sdio.c 的 sdio_write_task）。
 * C6 没说话，eh_host_deinit() 就一直等它退出，还占着 SDMMC 的锁。那个等待在组件里改不到，
 * 好在任务是经 eh_host_port_task_create() 建的，链接时换成下面这个（CMakeLists.txt），在它前面先替它等。 */
static atomic_bool s_abort;
static eh_host_port_task_fn_t s_sdio_write;

static void sdio_write_gate(void *arg)
{
    while (!eh_host_mcu_transport_state_is_tx_ready()) {
        if (s_abort) {
            return;                             /* 等它退出的那一方就走得下去了 */
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    s_sdio_write(arg);
}

eh_host_port_err_t __real_eh_host_port_task_create(const eh_host_port_task_create_cfg_t *cfg, eh_host_port_task_t **out);
eh_host_port_err_t __wrap_eh_host_port_task_create(const eh_host_port_task_create_cfg_t *cfg, eh_host_port_task_t **out)
{
    eh_host_port_task_create_cfg_t c = *cfg;
    if (c.name && !strcmp(c.name, "sdio_write")) {
        s_sdio_write = c.fn;
        c.fn = sdio_write_gate;
    }
    return __real_eh_host_port_task_create(&c, out);
}

/* 收的任务也有一处：中断线一直有效、读写寄存器又都成功时，它一刻不停地转，占满一个核。它的优先级（22）比录音还高，
 * 拆链路要用的任务也轮不到，满 5 秒看门狗就让 P4 重启。仿真里 C6 死机时隔几次就有一次，真板上会不会，看有没有下面那句警告。
 * 连着 8 次一问就有，歇一两毫秒。正常收数据基本碰不上：Wi-Fi 比 SDIO 慢得多，读完一包总要等下一包。 */
int __real_eh_host_port_sdio_wait_slave_intr(void *sdio, uint32_t ticks);
int __wrap_eh_host_port_sdio_wait_slave_intr(void *sdio, uint32_t ticks)
{
    static int busy;
    const int64_t t0 = esp_timer_get_time();
    const int rc = __real_eh_host_port_sdio_wait_slave_intr(sdio, ticks);
    if (esp_timer_get_time() - t0 > 50) {       /* 微秒。真的等了 */
        busy = 0;
    } else if (++busy % 8 == 0) {
        vTaskDelay(2);
        if (busy == 2000) {                     /* 半秒到一秒 */
            ESP_LOGW(TAG, "C6 的中断线一直没松开");
        }
    }
    return rc;
}

/* 初始化和拆除槽 1 时，存储那边不能同时动槽 0（plat_store.h） */
static void hosted_deinit(void)
{
    s_abort = true;
    plat_sdmmc_lock();
    eh_host_deinit();
    plat_sdmmc_unlock();
}

int link_open(uint32_t khz, uint8_t wake)
{
    struct eh_host_sdio_config c = eh_host_get_default_sdio_config();
    c.clock_freq_khz = khz;
    if (eh_host_sdio_set_config(&c) != EH_HOST_TRANSPORT_RC_OK) {
        ESP_LOGE(TAG, "SDIO 配置没设进去");
        return PN_E_INTERNAL;
    }
    s_abort = false;
    plat_sdmmc_lock();
    const int e = eh_host_init(NULL);
    plat_sdmmc_unlock();
    if (e) {
        ESP_LOGE(TAG, "esp_hosted 初始化失败 %d", e);       /* 它自己说这是终态，再调也一样 */
        return PN_E_INTERNAL;
    }
    eh_host_feat_rpc_register_event(RPC_ID__Event_CustomRpc, on_custom, NULL);
    if (eh_host_connect_to_slave()) {
        ESP_LOGW(TAG, "C6 的 SDIO 没应答（%u kHz）", (unsigned)khz);
        hosted_deinit();
        return PN_E_LINK;
    }
    int real = 0;
    sdmmc_host_get_real_freq(c.slot, &real);
    s_khz = (unsigned)real;
    if (wake == PN_RL_WAKE_DEEP) {
        eh_host_power_save_stop();              /* 「只在必要时复位」这种策略下它不会自己告诉 C6 主机醒了（调研 07 §4.5 坑四） */
    }
    xSemaphoreTake(s_gate, portMAX_DELAY);
    s_inflight = 0;
    s_lost = false;
    s_open = true;
    xSemaphoreGive(s_gate);
    pn_radio_rl_up(g_rl, wake, esp_app_get_description()->version);
    return PN_OK;
}

void link_close(void)
{
    xSemaphoreTake(s_gate, portMAX_DELAY);
    s_open = false;
    s_gen++;
    xSemaphoreGive(s_gate);
    pn_radio_rl_down(g_rl);
    hosted_deinit();
}

/* GPIO34 这时必须松着（高），否则 C6 会进下载模式。两只脚平时都只有 radio 任务在动 */
void link_reset_c6(void)
{
    const gpio_config_t c = { .pin_bit_mask = BIT64(BSP_P4_C6_CHIP_PU), .mode = GPIO_MODE_OUTPUT };
    gpio_set_level(BSP_P4_C6_CHIP_PU, 1);       /* 先接着外面的上拉出高，再拉低：仿真器只认有下降沿的复位 */
    gpio_config(&c);
    gpio_set_level(BSP_P4_C6_CHIP_PU, 0);
    vTaskDelay(pdMS_TO_TICKS(RESET_LOW_MS));
    gpio_set_level(BSP_P4_C6_CHIP_PU, 1);
    vTaskDelay(pdMS_TO_TICKS(RESET_WAIT_MS));
}

esp_err_t link_init(void)
{
    s_txq = xQueueCreate(TXQ_LEN, sizeof(item_t));
    s_rxq = xQueueCreate(RXQ_LEN, sizeof(item_t));
    s_gate = xSemaphoreCreateMutex();
    if (!s_txq || !s_rxq || !s_gate) {
        return ESP_ERR_NO_MEM;
    }
    return xTaskCreatePinnedToCore(pump_task, "pump", PLAT_T_PUMP_STACK, NULL, PLAT_T_PUMP_PRIO, &s_pump, PLAT_T_PUMP_CORE)
        == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
