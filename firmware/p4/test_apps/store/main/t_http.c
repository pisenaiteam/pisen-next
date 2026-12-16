/* HTTP。板上没有网口，这一项只在仿真器里跑（idf.py -DT_NET=1，见 tools/emu.sh）。对面是 tools/http_peer.py */
#include "t.h"
#include <stdlib.h>
#include "bsp.h"
#include "esp_eth.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "plat_crypto.h"
#include "plat_http.h"
#include "plat_store.h"

#define A "http://10.0.2.1:18080"
#define B "http://10.0.2.1:18081"       /* 同一台机器换个端口，也算换了主机 */
#define S "https://10.0.2.1:18443"
#define X "https://10.0.2.1:18444"      /* 证书不是名单里的机构签的 */
#define UP "_t/up.bin"
enum { UP_SIZE = 300000 };

static EventGroupHandle_t s_up;
static void on_ip(void *u, esp_event_base_t b, int32_t id, void *d) { xEventGroupSetBits(s_up, 1); }

bool t_net_up(void)
{
    s_up = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, on_ip, NULL));
    const esp_netif_config_t nc = ESP_NETIF_DEFAULT_ETH();
    const eth_mac_config_t mc = ETH_MAC_DEFAULT_CONFIG();
    const eth_esp32_emac_config_t ec = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    const eth_phy_config_t pc = ETH_PHY_DEFAULT_CONFIG();
    const esp_eth_config_t c = ETH_DEFAULT_CONFIG(esp_eth_mac_new_esp32(&ec, &mc), esp_eth_phy_new_generic(&pc));
    esp_eth_handle_t h;
    ESP_ERROR_CHECK(esp_eth_driver_install(&c, &h));
    ESP_ERROR_CHECK(esp_netif_attach(esp_netif_new(&nc), esp_eth_new_netif_glue(h)));
    ESP_ERROR_CHECK(esp_eth_start(h));
    return xEventGroupWaitBits(s_up, 1, false, true, pdMS_TO_TICKS(20000)) & 1;
}

typedef enum { NONE, MEM, FILE_, GONE } body_t;
static const struct { const char *what, *method, *url; body_t body; int r, st; const char *has; } C[] = {
    { "带长度", "GET", A "/json", NONE, PN_OK, 200, "{\"ok\":true}" },
    { "分块", "GET", A "/chunked", NONE, PN_OK, 200, "one-two-three" },
    { "没写长度", "GET", A "/nolen", NONE, PN_OK, 200, "until-close" },
    { "没有正文", "GET", A "/204", NONE, PN_OK, 204, NULL },
    { "只要头", "HEAD", A "/json", NONE, PN_OK, 200, NULL },
    { "404 也算收到应答", "GET", A "/none", NONE, PN_OK, 404, "nope" },
    { "内存里的正文", "POST", A "/echo", MEM, PN_OK, 200, "\"len\": 5, " },
    { "文件当正文", "PUT", A "/echo", FILE_, PN_OK, 200, "\"len\": 300000, " },
    { "空的 POST", "POST", A "/echo", NONE, PN_OK, 200, "\"method\": \"POST\", \"len\": 0, " },
    { "302：POST 变 GET", "POST", A "/to?code=302&to=/echo", MEM, PN_OK, 200, "\"method\": \"GET\", \"len\": 0, " },
    { "307：文件重发一遍", "PUT", A "/to?code=307&to=/echo", FILE_, PN_OK, 200, "\"method\": \"PUT\", \"len\": 300000, " },
    { "没换主机，带着鉴权头", "GET", A "/to?code=302&to=/echo", NONE, PN_OK, 200, "\"auth\": \"Bearer t0\", \"key\": \"k0\", \"type\": \"audio/ogg\", \"ua\": \"PISEN-Next\"" },
    { "换了主机，鉴权头不带", "GET", A "/to?code=302&to=" B "/echo", NONE, PN_OK, 200, "\"auth\": null, \"key\": null, \"type\": \"audio/ogg\"" },
    { "转圈", "GET", A "/loop", NONE, PN_E_LINK, 0, NULL },
    { "不理人", "GET", A "/slow", NONE, PN_E_TIMEOUT, 0, NULL },
    { "没人听", "GET", "http://10.0.2.1:18089/", NONE, PN_E_LINK, 0, NULL },
    { "正好 256 KB", "GET", A "/big?n=262144", NONE, PN_OK, 200, "xxx" },
    { "多一个字节", "GET", A "/big?n=262145", NONE, PN_E_TOOBIG, 0, NULL },
    { "分块的太长", "GET", A "/bigchunk", NONE, PN_E_TOOBIG, 0, NULL },
    { "半路断了", "GET", A "/cut", NONE, PN_E_LINK, 0, NULL },
    { "没传完就被拒绝", "PUT", A "/early403", FILE_, PN_OK, 403, "signature" },
    { "https", "POST", S "/echo", MEM, PN_OK, 200, "\"len\": 5, " },
    { "https 传文件", "PUT", S "/echo", FILE_, PN_OK, 200, "\"len\": 300000, " },
    { "https 不许跳到 http", "GET", S "/to?code=302&to=" A "/json", NONE, PN_E_LINK, 0, NULL },
    { "证书不认识", "GET", X "/json", NONE, PN_E_LINK, 0, NULL },
    { "文件不在", "PUT", A "/echo", GONE, PN_E_NOTFOUND, 0, NULL },
    { "方法不认识", "BREW", A "/echo", NONE, PN_E_ARG, 0, NULL },
    { "网址不像样", "GET", "nothing", NONE, PN_E_ARG, 0, NULL },
};

static void sha_hex(const void *p, size_t n, char out[65])
{
    uint8_t h[32];
    plat_crypto_port()->sha256(NULL, p, n, h);
    for (int i = 0; i < 32; i++) sprintf(out + 2 * i, "%02x", h[i]);
}

void t_http(void *u)
{
    const pn_fs_port_t *fs = plat_store_port();
    int r = fs->mount(NULL, PN_VOL_SD);
    if (r == PN_E_CRC) r = fs->format(NULL, PN_VOL_SD);
    T_EQ(r, PN_OK);
    uint8_t *up = plat_psram(UP_SIZE);
    char want[65], mem[65];
    t_fill(up, UP_SIZE, 0, 60);
    sha_hex(up, UP_SIZE, want); sha_hex("hello", 5, mem);
    T_EQ(fs->mkdirs(NULL, PN_VOL_SD, "_t"), PN_OK);
    pn_file_t *f = fs->open(NULL, PN_VOL_SD, UP, PN_O_WRITE);
    T_EQ(fs->write(NULL, f, up, UP_SIZE), PN_OK); T_EQ(fs->close(NULL, f), PN_OK);
    plat_free(up);

    size_t ram0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    for (size_t i = 0; i < PN_ARRAY_LEN(C); i++) {
        const pn_http_req_t q = {
            .method = C[i].method, .url = C[i].url, .headers = "Authorization: Bearer t0\nX-Api-Key:k0\r\nContent-Type: audio/ogg\n",
            .body = C[i].body == MEM ? "hello" : NULL, .body_len = C[i].body == MEM ? 5 : 0,
            .vol = PN_VOL_SD, .path = C[i].body == FILE_ ? UP : C[i].body == GONE ? "_t/none" : NULL, .timeout_ms = 2000,
        };
        pn_http_rsp_t p;
        int f0 = t_fails;
        int64_t t0 = plat_now_ms();
        r = plat_http_do(NULL, &q, &p);
        T_EQ(r, C[i].r);
        if (C[i].r == PN_OK) T_EQ(p.status, C[i].st); else T(!p.body && !p.len);
        if (C[i].has) {
            T(p.body && strstr(p.body, C[i].has));
            if (strstr(C[i].has, "\"len\": 300000")) T(p.body && strstr(p.body, want));       /* 服务器算的哈希和我们的一样 */
            if (strstr(C[i].has, "\"len\": 5,")) T(p.body && strstr(p.body, mem));
        }
        if (strstr(C[i].url, "n=262144")) T_EQ(p.len, 262144);
        printf("   %s：%s，%lld ms\n", C[i].what, t_fails == f0 ? "过" : "没过", (long long)(plat_now_ms() - t0));
        if (t_fails != f0 && p.body) printf("   收到：%.300s\n", p.body);
        free(p.body);
    }
    vTaskDelay(pdMS_TO_TICKS(200));
    size_t ram1 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    printf("   内部内存：跑之前 %u，跑完 %u，最低到过 %u；栈剩 %u\n", (unsigned)ram0, (unsigned)ram1, (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), (unsigned)uxTaskGetStackHighWaterMark(NULL));
    T(bsp_burst_begin(BSP_BURST_SD, 0)); bsp_burst_end(BSP_BURST_SD);   /* 传完、传断了，都把无线那一份让出来了 */
    T_EQ(fs->rmtree(NULL, PN_VOL_SD, "_t"), PN_OK);
    T_EQ(fs->unmount(NULL, PN_VOL_SD), PN_OK);                          /* 上传用的文件都关了 */
}
