/*
 * main.c —— 无线的点亮和联调工程。扮演一个极小的核心，把 plat_radio 的端口挨个走一遍：
 * C6 报到 → 回显、温度、统计 → 睡前握手 → 扫描 → 连错的、连对的 → 网络对时 → 局域网收发 → 手机对时、闹钟
 * → 换时钟、交出去再拿回来、C6 死了再救回来 → 关 Wi-Fi。
 * 每一步打一行「[过]」或「[没过]」，最后打 RADIO-DONE。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "bsp.h"
#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "plat_store.h"
#include "t.h"

#ifndef T_EMU
#define T_EMU 0
#endif
#if T_EMU                               /* 仿真器没有电池和 ADC，开机判定会当成没电；Wi-Fi 是它自带的热点，名字和密码都是公开的默认值 */
#define SSID "myssid"
#define PSK  "mypassword"
#else
#define SSID CONFIG_RADIO_TEST_SSID
#define PSK  CONFIG_RADIO_TEST_PSK
#endif

int t_pass, t_fail;
uint32_t t_rooms;
static QueueHandle_t s_q;
static const pn_radio_port_t *R;
static int s_ram;                       /* 起无线之前片内还剩多少 */

static void ram(const char *when)
{
    printf("  %s，无线一共占片内 %d 字节\n", when, s_ram - (int)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

static int post(void *u, const pn_ev_t *ev) { return xQueueSend(s_q, ev, 0) == pdTRUE ? PN_OK : PN_E_AGAIN; }

static void show(const pn_ev_t *e)
{
    switch (e->type) {
    case PN_EV_RADIO_BOOT:  printf("  C6 报到：%s，晶振 %d，复位原因 %d，配对 %d 台\n", e->u.radio.fw, e->u.radio.xtal32k, e->u.radio.reset_reason, e->u.radio.bonds); break;
    case PN_EV_RADIO_LOST:  printf("  C6 没了\n"); break;
    case PN_EV_RADIO_STATS: printf("  C6：%d ℃，最少剩 %lu 字节，丢过 %lu 条通知\n", e->u.stats.temp_c, (unsigned long)e->u.stats.min_heap, (unsigned long)e->u.stats.tx_dropped); break;
    case PN_EV_CAP:         printf("  能力 %d：%d\n", e->u.cap.cap, e->u.cap.on); break;
    case PN_EV_WIFI:        printf("  Wi-Fi 状态 %d %s %s %d dBm\n", e->u.wifi.st, e->u.wifi.err, e->u.wifi.ip, e->u.wifi.rssi); break;
    case PN_EV_WIFI_SCAN:   printf("  扫到 %d 个\n", e->u.scan.n); break;
    case PN_EV_LINK_UP:     printf("  连接 %d 上来了，一帧 %u\n", e->u.link.conn, e->u.link.mtu); break;
    case PN_EV_LINK_DOWN:   printf("  连接 %d 断了\n", e->u.link.conn); break;
    case PN_EV_TIME:        printf("  时间变了：%lld\n", (long long)time(NULL)); break;
    case PN_EV_ALARM:       printf("  闹钟 %ld 到点\n", (long)e->u.n); break;
    default: break;
    }
}

static void echo(const pn_ev_t *e)
{
    int rc;
    while ((rc = R->send(NULL, e->u.rx.conn, 0, e->u.rx.data, e->u.rx.len)) == PN_E_AGAIN) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

bool t_wait(pn_ev_type_t want, uint32_t ms, pn_ev_t *out)
{
    for (const int64_t end = plat_now_ms() + ms;;) {
        pn_ev_t e;
        const int64_t left = end - plat_now_ms();
        if (left <= 0 || xQueueReceive(s_q, &e, pdMS_TO_TICKS(left)) != pdTRUE) {
            return false;
        }
        show(&e);
        if (e.type == PN_EV_RX) {
            echo(&e);
            free(e.u.rx.data);
        } else if (e.type == PN_EV_LINK_ROOM) {
            t_rooms++;
        }
        if (e.type == want) {
            if (out) {
                *out = e;
            }
            return true;
        }
        if (e.type == PN_EV_WIFI_SCAN) {
            free(e.u.scan.aps);
        }
    }
}

/* 等到 Wi-Fi 进了这个状态 */
static bool wifi_is(pn_wifi_st_t st, uint32_t ms, pn_ev_t *out)
{
    for (const int64_t end = plat_now_ms() + ms; plat_now_ms() < end;) {
        if (t_wait(PN_EV_WIFI, (uint32_t)(end - plat_now_ms()), out) && out->u.wifi.st == st) {
            return true;
        }
    }
    return false;
}

static void t_echo(int n, const char *where)
{
    uint8_t buf[480];
    pn_rl_diag_rsp_t r;
    int bad = 0;
    const int64_t t0 = plat_now_ms();
    for (int i = 0; i < n; i++) {
        esp_fill_random(buf, sizeof(buf));
        bad += plat_radio_diag(PN_RL_DIAG_ECHO, 0, buf, sizeof(buf), &r, 2000) != PN_OK;
    }
    OK(!bad, "%s：来回 %d 包，错 %d 包，平均 %lld 微秒", where, n, bad, (long long)(plat_now_ms() - t0) * 1000 / n);
}

static void t_link(void)
{
    pn_ev_t e;
    plat_radio_info_t i;
    plat_radio_info(&i);
    OK(t_wait(PN_EV_RADIO_BOOT, 30000, &e), "C6 报到（核心接上的时候它%s）", i.rl.up ? "早就到了" : "还没到");
    vTaskDelay(pdMS_TO_TICKS(50));
    plat_radio_info(&i);
    OK(i.rl.up && plat_cap_get(PN_CAP_WIFI), "对上话了：%s，%lu ms，%lu kHz", i.rl.fw, (unsigned long)i.boot_ms, (unsigned long)i.khz);
    ram("C6 报到以后");
    t_echo(200, "回显");

    pn_rl_diag_rsp_t r;
    const int rc = plat_radio_diag(PN_RL_DIAG_TEMP, 0, NULL, 0, &r, 2000);
    OK(!rc, "C6 的温度 %ld.%ld ℃（%s）", (long)r.val / 10, labs((long)r.val) % 10, r.ok ? "有" : "读不到");
    OK(!R->stats(NULL) && t_wait(PN_EV_RADIO_STATS, 3000, NULL), "C6 的统计");

    const int s = plat_radio_sleep(PN_SLEEP_LIGHT, 0, 1000);
    OK(!s, "睡前握手 %d", s);
    plat_radio_wake();
    t_echo(20, "睡前握手以后");
}

/* 等 C6 重新报到 */
static bool back(int rc, uint32_t ms, int64_t t0, const char *what)
{
    plat_radio_info_t i;
    const bool ok = !rc && t_wait(PN_EV_RADIO_LOST, ms, NULL) && t_wait(PN_EV_RADIO_BOOT, ms, NULL);
    plat_radio_info(&i);
    OK(ok, "%s，%lld ms 后重新报到；起过 %lu 次，没起来 %lu 次，复位 %lu 次", what, (long long)(plat_now_ms() - t0),
       (unsigned long)i.opens, (unsigned long)i.fails, (unsigned long)i.resets);
    return ok;
}

/* 两个核上各放一条和业务核心一样优先级的任务，看它们最长多久没轮到 */
static volatile int s_gap[2];
static void beat(void *arg)
{
    volatile int *gap = arg;
    for (int64_t last = plat_now_ms();;) {
        vTaskDelay(1);
        const int64_t now = plat_now_ms();
        if (now - last > *gap) {
            *gap = (int)(now - last);
        }
        last = now;
    }
}

/* 背着 plat_radio 复位 C6。真板上拉它的复位脚；仿真器里喊一声，由 emu.sh 从外面动手，软复位和掉电都试 */
static void kill_c6(int n)
{
#if T_EMU
    printf("EMU 复位 C6（%d）\n", n);
#else
    gpio_set_level(BSP_P4_C6_CHIP_PU, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(BSP_P4_C6_CHIP_PU, 1);
#endif
}

static void t_rebuild(void)
{
    plat_radio_info_t i0, i;
    plat_radio_info(&i0);
    int64_t t0 = plat_now_ms();
    back(plat_radio_clock(20000, false, 20000), 1000, t0, "换到 20 MHz");
    t_echo(50, "20 MHz 回显");

    t0 = plat_now_ms();
    const int rc = plat_radio_pause(5000);
    const int64_t took = plat_now_ms() - t0;
    plat_radio_info(&i);
    OK(!rc && i.paused && !i.rl.up, "交出 C6 %d，%lld ms", rc, (long long)took);
    plat_radio_resume();
    back(rc, 30000, t0, "交出去又拿回来");
    t0 = plat_now_ms();
    const int fast = plat_radio_clock(40000, false, 20000);
    plat_radio_info(&i);
    /* 仿真器里的 C6 不报「支持高速」，设成 40 MHz 也只跑 20 MHz，正好验这一条 */
    OK(fast == (T_EMU ? PN_E_UNSUPPORTED : PN_OK) && i.khz == (T_EMU ? 20000 : 40000), "设成 40 MHz 回了 %d，实际 %lu kHz", fast, (unsigned long)i.khz);
    back(0, 1000, t0, "换回 40 MHz");
    t_echo(50, "换回以后回显");
    plat_radio_info(&i);
    OK(i.fails == i0.fails && i.resets == i0.resets + 3 && !i.rl.gap && !i.rl.bad, "三次都是一遍就起来；断号 %lu，畸形 %lu",
       (unsigned long)i.rl.gap, (unsigned long)i.rl.bad);

    /* 说要重启却没重启：不复位是连不上的，这一次一定白等，要能拆干净，再靠复位救回来 */
    t0 = plat_now_ms();
    plat_radio_c6_restarting();
    back(0, 30000, t0, "C6 说要重启却没重启");
    plat_radio_info(&i);
    OK(i.fails == i0.fails + 1 && i.resets == i0.resets + 4 && !i.row, "白等一次，复位一次");
    t_echo(20, "救回来以后");

    i0 = i;
    t0 = plat_now_ms();
    kill_c6(1);
    plat_radio_c6_restarting();
    back(0, 30000, t0, "C6 换了固件自己重启");
    plat_radio_info(&i);
    OK(i.fails == i0.fails && i.resets == i0.resets, "没去复位它，一遍就连上");
    for (int k = 0; k < 2; k++) {
        xTaskCreatePinnedToCore(beat, "beat", 3072, (void *)&s_gap[k], PLAT_T_CORE_PRIO, NULL, k);
    }
    for (int k = 2; k < 5; k++) {       /* 多来几次：收的任务空转（radio_link.c）隔几次才出一回 */
        t0 = plat_now_ms();
        kill_c6(k);
        back(0, 60000, t0, "C6 死机重启");
    }
    t_echo(20, "救回来以后");
    t0 = plat_now_ms();
    kill_c6(5);
    back(0, 60000, t0, "C6 掉了一下电");
    t_echo(20, "救回来以后");
    OK(s_gap[0] < 50 && s_gap[1] < 50, "C6 死掉再救回来，别的任务没饿着：两个核上最长各等 %d、%d ms", s_gap[0], s_gap[1]);
}

/* 手机来对时；再订一个两秒后的闹钟 */
static void t_clock(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    const int64_t at = (int64_t)(tv.tv_sec >= PN_EPOCH_MIN ? tv.tv_sec : PN_EPOCH_MIN + 86400) * 1000;
    OK(!R->time_set(NULL, at), "手机对时");
    gettimeofday(&tv, NULL);
    const int64_t t0 = plat_now_ms();
    R->alarm(NULL, 1, tv.tv_sec * 1000LL + tv.tv_usec / 1000 + 2000);
    pn_ev_t e;
    const bool got = t_wait(PN_EV_ALARM, 5000, &e);
    OK(got && e.u.n == 1, "两秒的闹钟，%lld ms 响了", (long long)(plat_now_ms() - t0));
}

static void t_wifi(void)
{
    pn_ev_t e = { 0 };
    OK(!R->wifi_scan(NULL) && t_wait(PN_EV_WIFI_SCAN, 20000, &e) && e.u.scan.n, "扫描");
    for (int k = 0; k < e.u.scan.n; k++) {
        printf("  %4d dBm %s\n", e.u.scan.aps[k].rssi, e.u.scan.aps[k].lock ? "加密" : "开放");
    }
    free(e.u.scan.n ? e.u.scan.aps : NULL);

    OK(R->wifi_join(NULL, "x", "1234567", false) == PN_E_ARG, "太短的密码不收");
    R->wifi_join(NULL, "pn-no-such-ap", "12345678", false);
    OK(wifi_is(PN_WIFI_FAILED, 30000, &e), "连不存在的：%s", e.u.wifi.err);
    R->wifi_join(NULL, SSID, "wrong-password", false);
    OK(wifi_is(PN_WIFI_FAILED, 40000, &e), "密码填错：%s", e.u.wifi.err);
    R->wifi_join(NULL, SSID, PSK, false);
    OK(wifi_is(PN_WIFI_UP, 60000, &e), "连上了");
    OK(t_wait(PN_EV_TIME, 20000, NULL), "从网络对时");
    ram("Wi-Fi 连上以后");
}

static void t_wifi_back(void)
{
    pn_ev_t e;
    plat_radio_info_t i;
    plat_radio_info(&i);
    OK(i.wifi == PN_WIFI_UP || wifi_is(PN_WIFI_UP, 60000, &e), "重建以后自己连回 Wi-Fi");
    R->wifi_leave(NULL);
    OK(wifi_is(PN_WIFI_OFF, 10000, &e), "关 Wi-Fi");
    uint16_t port;
    OK(R->lan_listen(NULL, 5, &port) == PN_E_LINK, "没有 Wi-Fi 不开端口");
}

void app_main(void)
{
#if !T_EMU
    bsp_early_run();
#endif
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        e = nvs_flash_init();
    }
    ESP_ERROR_CHECK(e);
#if !T_EMU
    bsp_gate_start();
    bsp_gate_wait();
    ESP_ERROR_CHECK_WITHOUT_ABORT(bsp_init());
#endif
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_q = xQueueCreate(64, sizeof(pn_ev_t));
    ESP_ERROR_CHECK(plat_store_init());
    s_ram = (int)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    ESP_ERROR_CHECK(plat_radio_init());
    R = plat_radio_port();
    vTaskDelay(pdMS_TO_TICKS(2000));        /* 主工程里核心最后才接上，那时 C6 早报到了。照着晚一点接，看报到的消息丢没丢 */
    plat_set_post(post, NULL);

    t_link();
    if (SSID[0]) {
        t_wifi();
        t_lan();
    }
    t_clock();
    t_rebuild();
    if (SSID[0]) {
        t_wifi_back();
    }
    printf("RADIO-DONE 过 %d 没过 %d；片内剩 %u 字节，最少时 %u\n", t_pass, t_fail,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
}
