/* relay —— 假 P4：不懂业务，把 C6 发来的 pn_rl 消息原样从 UART1 送给电脑，反过来也一样。
 * 只在 esp-emu 里跑（它把 UART1 接到一个 TCP 口），电脑那头是 ../emu_test.py。
 * UART1 上的格式：u8 种类 ‖ u16 长度 ‖ 内容。两头都有的：M = pn_rl 消息。
 * 电脑 → 这里：W = 连 Wi-Fi（"名字\0密码\0"），并在 ECHO_PORT 上收什么回什么；w = 把 Wi-Fi 关了再开；
 *   D = C6 要重启了，先拆链路；R = 它起来了，重新接上；O = 给 C6 写一截新固件，空的 = 写完了，切过去，它半秒后自己重启，所以这里接着拆链路。
 * 这里 → 电脑：U = 链路通了；I = 连网进展；A = D、O 办得怎么样（i32）；E = C6 那边没收下。
 *
 * 一定要赶在 C6 重启之前拆（plat_radio 的 plat_radio_c6_restarting() 也是这么做的）：仿真器里 C6 重启以后才收到
 * 「关链路」的话，后面那个「开」就再也传不过去。 */
#include <string.h>
#include <sys/param.h>

#include "driver/uart.h"
#include "eh_host_core.h"
#include "eh_host_feat_peer_data.h"
#include "eh_host_feat_rpc.h"
#include "eh_host_feat_rpc_ext_v2_types.h"
#include "esp_hosted_ota.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "gen_v2.h"
#include "lwip/sockets.h"
#include "nvs_flash.h"

#include "pn_rl.h"

#define PORT UART_NUM_1
#define ECHO_PORT 8000
#define OTA_CHUNK 1400      /* 一次最多 1488（esp_hosted 的 EH_HOST_CP_OTA_CHUNK_MAX） */

static SemaphoreHandle_t s_lock;

static void to_pc(char kind, const void *data, size_t n)
{
    const uint8_t head[3] = { (uint8_t)kind, (uint8_t)n, (uint8_t)(n >> 8) };
    xSemaphoreTake(s_lock, portMAX_DELAY);
    uart_write_bytes(PORT, head, sizeof(head));
    uart_write_bytes(PORT, data, n);
    xSemaphoreGive(s_lock);
}

/* 和真的 P4（plat_radio 的 radio_link.c）一样直接挂在 RPC 上收。eh_host_peer_data_register() 那条路要再过一道
 * 系统事件队列，满了不声不响地丢 */
static void from_c6(const void *cmd, void *ctx)
{
    const eh_rpc_peer_data_blob_t *m = &((const eh_rpc_ctrl_cmd_t *)cmd)->u.e_peer_data;
    if (m->custom_msg_id == PN_RL_MSG_ID) {
        to_pc('M', m->data, m->len);
    }
}

static void take(void *p, size_t n)
{
    for (uint8_t *at = p; n > 0;) {
        const int got = uart_read_bytes(PORT, at, n, portMAX_DELAY);
        at += got;
        n -= (size_t)got;
    }
}

static void on_net(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    char text[48];
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        snprintf(text, sizeof(text), "ip " IPSTR, IP2STR(&e->ip_info.ip));
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        snprintf(text, sizeof(text), "wifi down %d", ((const wifi_event_sta_disconnected_t *)data)->reason);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        snprintf(text, sizeof(text), "wifi up");
    } else {
        return;
    }
    to_pc('I', text, strlen(text));
}

static void echo_task(void *arg)
{
    const struct sockaddr_in at = { .sin_family = AF_INET, .sin_port = htons(ECHO_PORT), .sin_addr.s_addr = htonl(INADDR_ANY) };
    const int s = socket(AF_INET, SOCK_STREAM, 0);
    assert(s >= 0 && bind(s, (const struct sockaddr *)&at, sizeof(at)) == 0 && listen(s, 2) == 0);
    for (;;) {
        char buf[256];
        const int c = accept(s, NULL, NULL);
        for (int n; (n = recv(c, buf, sizeof(buf), 0)) > 0;) {
            send(c, buf, n, 0);
        }
        close(c);
    }
}

static void join(const char *ssid)
{
    wifi_config_t c = { 0 };
    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    strlcpy((char *)c.sta.ssid, ssid, sizeof(c.sta.ssid));
    strlcpy((char *)c.sta.password, ssid + strlen(ssid) + 1, sizeof(c.sta.password));
    esp_netif_create_default_wifi_sta();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_net, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_net, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &c));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_connect());
    xTaskCreate(echo_task, "echo", 4096, NULL, 5, NULL);
}

static void upgrade(const uint8_t *p, size_t n)
{
    static bool s_open;
    esp_err_t e = s_open ? ESP_OK : esp_hosted_cp_ota_begin();
    s_open = n > 0;
    for (size_t at = 0; e == ESP_OK && at < n; at += OTA_CHUNK) {
        e = esp_hosted_cp_ota_write(p + at, MIN(n - at, OTA_CHUNK));
    }
    if (e == ESP_OK && n == 0) {
        e = esp_hosted_cp_ota_end();
        if (e == ESP_OK) {
            e = esp_hosted_cp_ota_activate();
        }
        eh_host_deinit();
    }
    to_pc('A', &e, sizeof(e));
}

static void link_up(void)
{
    ESP_ERROR_CHECK(eh_host_init(NULL));
    eh_host_feat_rpc_register_event(RPC_ID__Event_CustomRpc, from_c6, NULL);
    ESP_ERROR_CHECK(eh_host_connect_to_slave());
    to_pc('U', "", 0);
}

void app_main(void)
{
    static uint8_t buf[PN_RL_MAX + 1];
    s_lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_netif_init());
    const uart_config_t cfg = { .baud_rate = 3000000, .data_bits = UART_DATA_8_BITS, .stop_bits = UART_STOP_BITS_1 };
    ESP_ERROR_CHECK(uart_param_config(PORT, &cfg));
    ESP_ERROR_CHECK(uart_driver_install(PORT, 16384, 16384, 0, NULL, 0));
    link_up();
    for (;;) {
        uint8_t head[3];
        take(head, sizeof(head));
        const size_t n = head[1] | head[2] << 8;
        take(buf, n);
        buf[n] = 0;
        switch (head[0]) {
        case 'M':
            if (eh_host_peer_data_send(PN_RL_MSG_ID, buf, n) != ESP_OK) {
                to_pc('E', buf, n);
            }
            break;
        case 'W':
            join((const char *)buf);
            break;
        case 'w':
            ESP_ERROR_CHECK(esp_wifi_stop());
            ESP_ERROR_CHECK(esp_wifi_start());
            ESP_ERROR_CHECK(esp_wifi_connect());
            break;
        case 'D': {
            const esp_err_t e = eh_host_deinit();
            to_pc('A', &e, sizeof(e));
            break;
        }
        case 'R':
            link_up();
            break;
        case 'O':
            upgrade(buf, n);
            break;
        default:
            break;
        }
    }
}
