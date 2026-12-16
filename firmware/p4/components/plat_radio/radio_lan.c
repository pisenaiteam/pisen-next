/*
 * radio_lan.c —— 局域网直连（docs/02 §8）：开一个端口，只等一个连接，按「u16 长度 + 后面的字节」收发。
 * 加解密、钥匙、第一条对不对都在核心，这里看不懂内容。
 *
 * 每次 listen 是一场，收一个任务、发一个任务。收的任务是主人：套接字和内存只由它关、由它放；
 * 别人要停只立 stop 旗，它最多 SLICE_MS 就看见。
 */
#include "radio_priv.h"

#include <errno.h>
#include <stdatomic.h>
#include <string.h>
#include "bsp.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#define PORT_LO     49152               /* 网络分流时归 P4 的端口段，别的端口 C6 会自己收走（调研 07 §4.5 坑五） */
#define PORT_HI     61439
#define REC_MAX     (16384 + 16)        /* 明文 ≤ 16 KiB，加 16 字节标签 */
#define REC_MIN     (1 + 16)
#define TXQ_LEN     8
#define CHUNK       4096                /* 一次交给协议栈多少。小一点，写卡那边不用等太久 */
#define SLICE_MS    500
#define FIRST_MS    10000               /* 连上了却不说话，这么久就断开：端口只接一个人，不能让人占着 */
#define STALL_MS    30000               /* 对方这么久一个字节都收不进就当断了。协议栈自己要重传好几分钟才放弃 */

static const char *TAG = "radio.lan";

typedef struct { uint8_t *d; size_t n; } rec_t;         /* d = 长度头 + 密文 + 标签；NULL = 收工 */

typedef struct {
    int           ls, cs;
    uint16_t      ttl_s;
    bool          up;                   /* s_mx */
    atomic_bool   stop, want;           /* want：核心在等空位 */
    QueueHandle_t txq;
    SemaphoreHandle_t tx_end;
} lan_t;

static SemaphoreHandle_t s_mx;          /* 护着 s_cur 和它的 up */
static SemaphoreHandle_t s_turn;        /* 上一场的「断开」投出去了，下一场才许投「连上」 */
static lan_t *s_cur;

static void tell(pn_ev_type_t type)
{
    pn_ev_t ev = { .type = type, .u.link = { .conn = PN_CONN_LAN, .line = PN_LINE_LAN, .mtu = REC_MAX } };
    radio_post(&ev);
}

/* ---------- 发 ---------- */

static bool send_all(lan_t *s, const uint8_t *p, size_t n)
{
    int64_t moved = plat_now_ms();
    while (n) {
        if (s->stop || plat_now_ms() - moved > STALL_MS) {
            return false;
        }
        fd_set w;
        FD_ZERO(&w);
        FD_SET(s->cs, &w);
        struct timeval tv = { .tv_usec = SLICE_MS * 1000 };
        if (select(s->cs + 1, NULL, &w, NULL, &tv) <= 0) {
            continue;
        }
        /* 和写卡错开。等可写在外面等，里面只把一小块交给协议栈，网络再慢也挡不住录音落盘 */
        const bool mine = bsp_burst_begin(BSP_BURST_WIFI, 50);
        const int r = send(s->cs, p, n < CHUNK ? n : CHUNK, MSG_DONTWAIT);
        const int err = errno;
        if (mine) {
            bsp_burst_end(BSP_BURST_WIFI);
        }
        if (r > 0) {
            p += r;
            n -= (size_t)r;
            moved = plat_now_ms();
        } else if (err != EAGAIN && err != EWOULDBLOCK) {
            return false;
        }
    }
    return true;
}

static void tx_task(void *arg)
{
    lan_t *s = arg;
    rec_t r;
    bool load = false;
    for (;;) {
        if (xQueueReceive(s->txq, &r, load ? pdMS_TO_TICKS(SLICE_MS) : portMAX_DELAY) != pdTRUE) {
            bsp_load(BSP_LOAD_WIFI_TX, 0);
            load = false;
            continue;
        }
        if (!r.d) {
            break;
        }
        if (s->want && uxQueueSpacesAvailable(s->txq) >= TXQ_LEN / 2 && atomic_exchange(&s->want, false)) {
            tell(PN_EV_LINK_ROOM);
        }
        if (!load) {
            bsp_load(BSP_LOAD_WIFI_TX, 1);
            load = true;
        }
        if (!s->stop && !send_all(s, r.d, r.n)) {
            s->stop = true;
        }
        plat_free(r.d);
    }
    if (load) {
        bsp_load(BSP_LOAD_WIFI_TX, 0);
    }
    xSemaphoreGive(s->tx_end);
    vTaskDelete(NULL);
}

/* ---------- 收 ---------- */

static bool recv_all(lan_t *s, uint8_t *p, size_t n, int64_t end)
{
    while (n) {
        if (s->stop || plat_now_ms() > end) {
            return false;
        }
        const int r = recv(s->cs, p, n, 0);
        if (r > 0) {
            p += r;
            n -= (size_t)r;
        } else if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
            return false;
        }
    }
    return true;
}

static bool recv_one(lan_t *s, int64_t end)
{
    uint8_t h[2];
    if (!recv_all(s, h, sizeof(h), end)) {
        return false;
    }
    const size_t n = h[0] | (size_t)h[1] << 8;
    if (n < REC_MIN || n > REC_MAX) {
        ESP_LOGW(TAG, "记录长度不对：%u", (unsigned)n);
        return false;
    }
    uint8_t *d;
    while (!(d = plat_psram(n))) {
        if (s->stop) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (recv_all(s, d, n, end)) {
        pn_ev_t ev = { .type = PN_EV_RX, .u.rx = { .conn = PN_CONN_LAN, .len = (uint16_t)n, .data = d } };
        if (radio_post(&ev)) {          /* 核心满了就停在这里不再读，对方自然慢下来 */
            return true;
        }
    }
    plat_free(d);
    return false;
}

static void set_up(lan_t *s, bool up)
{
    xSemaphoreTake(s_mx, portMAX_DELAY);
    s->up = up && s_cur == s;
    if (!up && s_cur == s) {
        s_cur = NULL;
    }
    xSemaphoreGive(s_mx);
}

static void serve(lan_t *s)
{
    const int on = 1, idle = 10, every = 5, tries = 3;
    const struct timeval tv = { .tv_usec = SLICE_MS * 1000 };
    setsockopt(s->cs, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(s->cs, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));
    setsockopt(s->cs, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
    setsockopt(s->cs, IPPROTO_TCP, TCP_KEEPINTVL, &every, sizeof(every));
    setsockopt(s->cs, IPPROTO_TCP, TCP_KEEPCNT, &tries, sizeof(tries));
    setsockopt(s->cs, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));

    if (xTaskCreatePinnedToCore(tx_task, "lan_tx", PLAT_T_LAN_STACK, s, PLAT_T_LAN_PRIO, NULL, PLAT_T_LAN_CORE) != pdPASS) {
        ESP_LOGE(TAG, "内存不够，不接这个连接");
        return;
    }
    xSemaphoreTake(s_turn, portMAX_DELAY);
    set_up(s, true);
    tell(PN_EV_LINK_UP);
    for (int64_t end = plat_now_ms() + FIRST_MS; recv_one(s, end); end = RADIO_NEVER) {
    }
    set_up(s, false);                   /* 这以后没人再往 txq 里放 */
    s->stop = true;
    const rec_t last = { 0 };
    xQueueSend(s->txq, &last, portMAX_DELAY);
    xSemaphoreTake(s->tx_end, portMAX_DELAY);
    tell(PN_EV_LINK_DOWN);
    xSemaphoreGive(s_turn);
}

static void end(lan_t *s)
{
    set_up(s, false);
    if (s->cs >= 0) {
        closesocket(s->cs);
    }
    if (s->ls >= 0) {
        closesocket(s->ls);
    }
    if (s->txq) {
        vQueueDelete(s->txq);
    }
    if (s->tx_end) {
        vSemaphoreDelete(s->tx_end);
    }
    plat_free(s);
}

static void rx_task(void *arg)
{
    lan_t *s = arg;
    const int64_t until = plat_now_ms() + s->ttl_s * 1000LL;
    while (s->cs < 0 && !s->stop && plat_now_ms() < until) {
        s->cs = accept(s->ls, NULL, NULL);          /* 监听的那个也设了 SO_RCVTIMEO，没人来就半秒返回一次 */
    }
    closesocket(s->ls);
    s->ls = -1;
    if (s->cs >= 0) {
        serve(s);
    }
    end(s);
    vTaskDelete(NULL);
}

/* ---------- 端口 ---------- */

static int open_port(uint16_t *port)
{
    const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) {
        return -1;
    }
    for (int i = 0; i < 8; i++) {
        *port = (uint16_t)(PORT_LO + esp_random() % (PORT_HI - PORT_LO + 1));
        const struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(*port), .sin_addr.s_addr = htonl(INADDR_ANY) };
        const struct timeval tv = { .tv_usec = SLICE_MS * 1000 };
        if (!bind(fd, (const struct sockaddr *)&a, sizeof(a)) && !setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) && !listen(fd, 1)) {
            return fd;
        }
    }
    closesocket(fd);
    return -1;
}

int lan_listen(uint16_t ttl_s, uint16_t *port)
{
    if (!wifi_is_up()) {
        return PN_E_LINK;
    }
    lan_stop();
    lan_t *s = plat_internal(sizeof(*s));
    if (!s) {
        return PN_E_NOMEM;
    }
    s->cs = -1;
    s->ttl_s = ttl_s;
    s->txq = xQueueCreate(TXQ_LEN + 1, sizeof(rec_t));          /* 多一格给收工那条 */
    s->tx_end = xSemaphoreCreateBinary();
    s->ls = open_port(port);
    xSemaphoreTake(s_mx, portMAX_DELAY);
    s_cur = s;
    xSemaphoreGive(s_mx);
    if (s->ls < 0 || !s->txq || !s->tx_end
        || xTaskCreatePinnedToCore(rx_task, "lan_rx", PLAT_T_LAN_STACK, s, PLAT_T_LAN_PRIO, NULL, PLAT_T_LAN_CORE) != pdPASS) {
        end(s);
        return PN_E_NOMEM;
    }
    return PN_OK;
}

int lan_stop(void)
{
    xSemaphoreTake(s_mx, portMAX_DELAY);
    if (s_cur) {
        s_cur->stop = true;
        s_cur->up = false;
        s_cur = NULL;
    }
    xSemaphoreGive(s_mx);
    return PN_OK;
}

/* 先立 want 再看一眼：反过来的话，两步之间队列刚好发空，就再也没人叫核心了 */
static int room(lan_t *s)
{
    int n = (int)uxQueueSpacesAvailable(s->txq) - 1;
    if (n <= 0) {
        s->want = true;
        n = (int)uxQueueSpacesAvailable(s->txq) - 1;
    }
    return n > 0 ? n : 0;
}

static int send_(const void *buf, size_t n)
{
    lan_t *s = s_cur;
    if (!s || !s->up) {
        return PN_E_LINK;
    }
    if (n > REC_MAX) {
        return PN_E_TOOBIG;
    }
    if (!room(s)) {
        return PN_E_AGAIN;
    }
    rec_t r = { plat_psram(n + 2), n + 2 };
    if (!r.d) {
        return PN_E_NOMEM;
    }
    r.d[0] = (uint8_t)n;
    r.d[1] = (uint8_t)(n >> 8);
    memcpy(r.d + 2, buf, n);
    xQueueSend(s->txq, &r, 0);
    return PN_OK;
}

int lan_send(const void *buf, size_t n)
{
    xSemaphoreTake(s_mx, portMAX_DELAY);
    const int rc = send_(buf, n);
    xSemaphoreGive(s_mx);
    return rc;
}

int lan_room(void)
{
    xSemaphoreTake(s_mx, portMAX_DELAY);
    const int n = s_cur && s_cur->up ? room(s_cur) : 0;
    xSemaphoreGive(s_mx);
    return n;
}

esp_err_t lan_init(void)
{
    s_mx = xSemaphoreCreateMutex();
    s_turn = xSemaphoreCreateMutex();
    return s_mx && s_turn ? ESP_OK : ESP_ERR_NO_MEM;
}
