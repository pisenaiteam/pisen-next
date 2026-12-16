/* t_lan.c —— 局域网直连：同一块板上开一个「手机」去连自己的端口。测的是收发和次序，速度不作数（没过空口） */
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "t.h"

#define BIG     16400                   /* 一条最多这么长 */
#define DOWN_N  40

static uint16_t s_port;
static SemaphoreHandle_t s_step, s_done;
static bool s_echo_ok, s_down_ok, s_closed;
static int64_t s_down_ms;

static bool put(int fd, const uint8_t *p, size_t n)
{
    while (n) {
        const int r = send(fd, p, n, 0);
        if (r <= 0) {
            return false;
        }
        p += r;
        n -= (size_t)r;
    }
    return true;
}

static bool get(int fd, uint8_t *p, size_t n)           /* lwIP 没做 MSG_WAITALL，自己凑齐 */
{
    while (n) {
        const int r = recv(fd, p, n, 0);
        if (r <= 0) {
            return false;
        }
        p += r;
        n -= (size_t)r;
    }
    return true;
}

static int dial(void)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    const struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(s_port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    const struct timeval tv = { .tv_sec = 15 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    if (connect(fd, (const struct sockaddr *)&a, sizeof(a))) {
        close(fd);
        return -1;
    }
    return fd;
}

static void phone(void *arg)
{
    static const uint16_t len[] = { 17, 29, 1000, 4096, 16399, BIG, BIG, 18 };
    uint8_t *tx = heap_caps_malloc(2 + BIG, MALLOC_CAP_SPIRAM), *rx = heap_caps_malloc(2 + BIG, MALLOC_CAP_SPIRAM);
    const int fd = dial();
    s_echo_ok = fd >= 0;
    for (size_t i = 0; i < sizeof(len) / sizeof(len[0]) && s_echo_ok; i++) {
        esp_fill_random(tx + 2, len[i]);
        tx[0] = (uint8_t)len[i];
        tx[1] = (uint8_t)(len[i] >> 8);
        s_echo_ok = put(fd, tx, 1) && (vTaskDelay(pdMS_TO_TICKS(i == 1 ? 700 : 0)), true)       /* 长度头拆成两半到 */
            && put(fd, tx + 1, len[i] + 1u) && get(fd, rx, len[i] + 2u) && !memcmp(tx, rx, len[i] + 2u);
    }
    xSemaphoreGive(s_done);

    xSemaphoreTake(s_step, portMAX_DELAY);              /* 下行：对方连着发 DOWN_N 条大的。先不读，让它发满 */
    vTaskDelay(pdMS_TO_TICKS(300));
    const int64_t t0 = plat_now_ms();
    s_down_ok = s_echo_ok;
    for (int i = 0; i < DOWN_N && s_down_ok; i++) {
        s_down_ok = get(fd, rx, 2 + BIG) && (rx[0] | rx[1] << 8) == BIG && rx[2] == i && rx[1 + BIG] == i;
    }
    s_down_ms = plat_now_ms() - t0;
    xSemaphoreGive(s_done);

    xSemaphoreTake(s_step, portMAX_DELAY);              /* 长度不像话，对方该断开 */
    const uint8_t junk[2] = { 3, 0 };
    s_closed = put(fd, junk, 2) && recv(fd, rx, 1, 0) == 0;
    close(fd);
    heap_caps_free(tx);
    heap_caps_free(rx);
    xSemaphoreGive(s_done);
    vTaskDelete(NULL);
}

/* 等「手机」做完一步，途中照常处理事件 */
static bool step_done(uint32_t ms)
{
    for (const int64_t end = plat_now_ms() + ms; plat_now_ms() < end;) {
        t_wait(PN_EV_BOOT, 20, NULL);                   /* 不会来的事件：只为把队列里的处理掉 */
        if (xSemaphoreTake(s_done, 0) == pdTRUE) {
            return true;
        }
    }
    return false;
}

void t_lan(void)
{
    const pn_radio_port_t *r = plat_radio_port();
    s_step = xSemaphoreCreateBinary();
    s_done = xSemaphoreCreateBinary();

    int64_t t0 = plat_now_ms();
    int rc = r->lan_listen(NULL, 20, &s_port);
    OK(!rc && s_port >= 49152 && s_port <= 61439, "开端口 %d，用了 %lld ms", rc, (long long)(plat_now_ms() - t0));
    OK(r->send(NULL, PN_CONN_LAN, 0, &rc, 4) == PN_E_LINK, "没人连的时候发不了");
    xTaskCreatePinnedToCore(phone, "phone", 6144, NULL, 5, NULL, 1);
    pn_ev_t e;
    OK(t_wait(PN_EV_LINK_UP, 5000, &e) && e.u.link.conn == PN_CONN_LAN && e.u.link.line == PN_LINE_LAN && e.u.link.mtu == BIG, "连上了");
    OK(step_done(20000) && s_echo_ok, "8 条大小不一的原样回来");

    uint8_t *buf = heap_caps_malloc(BIG + 1, MALLOC_CAP_SPIRAM);
    OK(r->send(NULL, PN_CONN_LAN, 0, buf, BIG + 1) == PN_E_TOOBIG, "太大的不收");
    const uint32_t rooms = t_rooms;
    int again = 0;
    xSemaphoreGive(s_step);
    for (int i = 0; i < DOWN_N;) {
        memset(buf, i, BIG);
        rc = r->send(NULL, PN_CONN_LAN, 0, buf, BIG);
        if (rc == PN_E_AGAIN) {
            again++;
            if (!t_wait(PN_EV_LINK_ROOM, 5000, NULL)) {
                break;
            }
        } else if (rc) {
            break;
        } else {
            i++;
        }
    }
    const bool done = step_done(20000);
    OK(done && s_down_ok && again && t_rooms > rooms, "连发 %d 条，满了 %d 次，每次都等到空位，%lld ms", DOWN_N, again, (long long)s_down_ms);
    heap_caps_free(buf);

    xSemaphoreGive(s_step);
    OK(t_wait(PN_EV_LINK_DOWN, 5000, &e) && e.u.link.conn == PN_CONN_LAN, "长度不对就断开");
    OK(step_done(5000) && s_closed, "对方也看到断开");
    OK(r->room(NULL, PN_CONN_LAN) == 0, "断了以后没有空位");

    r->lan_listen(NULL, 1, &s_port);                    /* 没人来，一秒后自己关 */
    vTaskDelay(pdMS_TO_TICKS(2200));
    int fd = dial();
    OK(fd < 0, "过了时限端口就关了");

    r->lan_listen(NULL, 10, &s_port);                   /* 核心主动关 */
    fd = dial();
    OK(fd >= 0 && t_wait(PN_EV_LINK_UP, 3000, NULL), "又开一次");
    t0 = plat_now_ms();
    r->close(NULL, PN_CONN_LAN);
    uint8_t b;
    OK(t_wait(PN_EV_LINK_DOWN, 3000, NULL) && recv(fd, &b, 1, 0) == 0, "核心要关就关，%lld ms", (long long)(plat_now_ms() - t0));
    close(fd);
}
