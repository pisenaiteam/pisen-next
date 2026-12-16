/*
 * USB 测试工程。没有业务核心，主任务自己扮演它，只认几条操作，够把三样东西都试一遍：
 *   tools/pn_usb.py info                      设备信息
 *   tools/pn_usb.py diag usb.enum usb.echo    总线速率、10 MB 回传
 *   tools/pn_usb.py op usb_drive on=true      录音盘出现在电脑上，on=false 收回
 *   tools/pn_usb.py op flood n=300            连推 300 条大消息：看背压，也看电脑收得全不全
 *   tools/pn_usb.py op usb_info               事件各来过几次、丢过多少
 *   tools/pn_usb.py op sd_format              抹掉整张录音盘。仿真器里的卡是空白的，要先来一次
 * 插拔、连上、断开、盘用完都打在日志里，UART0 和 USB 日志口两边都有。没有板子时用 tools/emu.py 在仿真器里跑。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bsp.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "plat_jobs.h"
#include "plat_store.h"
#include "plat_usb.h"
#include "pn_base.h"
#include "pn_outer.h"

static const char *TAG = "t_usb";
static QueueHandle_t s_q;
static uint16_t s_id;

static int post(void *u, const pn_ev_t *ev) { return xQueueSend(s_q, ev, 0) == pdTRUE ? PN_OK : PN_E_AGAIN; }

static bool send_frame(uint8_t chan, const void *f, size_t n)
{
    int r;
    while ((r = plat_usb_send(chan, f, n)) == PN_E_AGAIN) vTaskDelay(1);
    return r == PN_OK;
}

static void say(uint8_t flags, uint16_t id, const char *json)
{
    static uint8_t f[PN_OUTER_MAX];
    const uint16_t total = (uint16_t)strlen(json);
    for (uint16_t off = 0, next = 0; off < total; off = next) {
        const size_t n = pn_frame_cut(f, sizeof f, PN_MAGIC_CTL, flags, 0, id, (const uint8_t *)json, total, off, &next);
        if (!send_frame(PN_CH_CTL_TX, f, n)) return;
    }
}

static uint16_t next_id(void) { if (!++s_id) ++s_id; return s_id; }
static void push(const char *json) { say(PN_F_NEED_ACK, next_id(), json); }

/* ---------- 操作 ---------- */

static struct { unsigned in, out, up, down, end; } s_ev;        /* 各种事件来过几次 */

static void format_work(void *a) { *(int *)a = plat_store_port()->format(NULL, PN_VOL_SD); }
static void format_done(void *a)
{
    char j[64];
    snprintf(j, sizeof j, "{\"type\":\"sd_format\",\"r\":%d}", *(int *)a);
    push(j);
}

static struct { bool want_enum, want_echo; uint32_t bytes, wrong, ms; int r; } s_diag;

static void echo_work(void *a)
{
    const int64_t t0 = plat_now_ms();
    s_diag.wrong = 0;
    s_diag.r = plat_usb_echo(s_diag.bytes, &s_diag.wrong);
    s_diag.ms = (uint32_t)(plat_now_ms() - t0);
}

static void diag_end(int pass, int fail, int skip)
{
    char j[160];
    snprintf(j, sizeof j, "{\"type\":\"diag_done\",\"run\":1,\"pass\":%d,\"fail\":%d,\"absent\":0,\"skip\":%d,\"human\":0,\"ms\":%u}", pass, fail, skip, (unsigned)s_diag.ms);
    push(j);
}

static void item(const char *id, const char *st, uint32_t val, uint32_t ms)
{
    char j[200];
    snprintf(j, sizeof j, "{\"type\":\"diag_item\",\"run\":1,\"i\":0,\"n\":2,\"item\":{\"id\":\"%s\",\"st\":\"%s\",\"val\":%u,\"ms\":%u}}", id, st, (unsigned)val, (unsigned)ms);
    say(0, next_id(), j);
}

static void echo_done(void *a)
{
    const bool ok = s_diag.r == PN_OK && !s_diag.wrong, skip = s_diag.r == PN_E_LINK || s_diag.r == PN_E_TIMEOUT;
    item("usb.echo", ok ? "pass" : skip ? "skip" : "fail", s_diag.wrong, s_diag.ms);
    ESP_LOGI(TAG, "回传 %u 字节：返回 %d，错 %u，%u ms", (unsigned)s_diag.bytes, s_diag.r, (unsigned)s_diag.wrong, (unsigned)s_diag.ms);
    const int e = s_diag.want_enum && plat_usb_speed() == 480;
    diag_end(e + ok, (s_diag.want_enum && !e) + (!ok && !skip), skip);
}

static void on_op(uint16_t id, const cJSON *j)
{
    const char *op = pn_js(j, "op", "");
    char a[256] = "{\"ok\":true,\"data\":{}}";
    if (!strcmp(op, "fac_info")) {
        snprintf(a, sizeof a, "{\"ok\":true,\"data\":{\"device_id\":\"\",\"sn\":\"\",\"hw\":\"usb-test\",\"mac_c6\":\"\",\"locked\":false,\"fw\":\"%s\"}}", esp_app_get_description()->version);
    } else if (!strcmp(op, "usb_drive")) {
        const int r = plat_usb_drive(pn_jb(j, "on", false));
        if (r) snprintf(a, sizeof a, "{\"ok\":false,\"error\":\"state:%d\"}", r);
    } else if (!strcmp(op, "usb_info")) {
        plat_usb_info_t i;
        plat_usb_info(&i);
        snprintf(a, sizeof a, "{\"ok\":true,\"data\":{\"in\":%u,\"out\":%u,\"up\":%u,\"down\":%u,\"end\":%u,\"rx_bad\":%u,\"log_lost\":%u,\"disk_kb\":%u,\"disk_err\":%u}}",
                 s_ev.in, s_ev.out, s_ev.up, s_ev.down, s_ev.end, (unsigned)i.rx_bad, (unsigned)i.log_lost, (unsigned)i.disk_kb, (unsigned)i.disk_err);
    } else if (!strcmp(op, "sd_format")) {
        static int r;
        plat_jobs_submit(NULL, PN_LANE_SD, format_work, format_done, &r);
    } else if (!strcmp(op, "diag_start")) {
        s_diag.want_enum = s_diag.want_echo = !cJSON_GetObjectItem(j, "ids");
        const cJSON *e;
        cJSON_ArrayForEach(e, cJSON_GetObjectItem(j, "ids")) {
            if (cJSON_IsString(e)) { s_diag.want_enum |= !strcmp(e->valuestring, "usb.enum"); s_diag.want_echo |= !strcmp(e->valuestring, "usb.echo"); }
        }
        s_diag.bytes = 10 * 1024 * 1024; s_diag.ms = 0;
        snprintf(a, sizeof a, "{\"ok\":true,\"data\":{\"run\":1,\"n\":%d}}", s_diag.want_enum + s_diag.want_echo);
        say(PN_F_RSP, id, a);
        if (s_diag.want_enum) item("usb.enum", plat_usb_speed() == 480 ? "pass" : "fail", (uint32_t)plat_usb_speed(), 0);
        if (s_diag.want_echo) plat_jobs_submit(NULL, PN_LANE_DIAG, echo_work, echo_done, NULL);
        else diag_end(s_diag.want_enum && plat_usb_speed() == 480, s_diag.want_enum && plat_usb_speed() != 480, 0);
        return;
    } else if (!strcmp(op, "flood")) {
        say(PN_F_RSP, id, a);
        enum { BODY = 7900 };
        char *b = plat_psram(BODY + 64);
        const int64_t t0 = plat_now_ms();
        const int n = (int)pn_jn(j, "n", 100);
        for (int i = 0; b && i < n; i++) {
            const int k = snprintf(b, 64, "{\"type\":\"flood\",\"i\":%d,\"n\":%d,\"pad\":\"", i, n);
            memset(b + k, 'a' + i % 26, BODY - k);
            strcpy(b + BODY, "\"}");
            say(0, next_id(), b);
        }
        plat_free(b);
        ESP_LOGI(TAG, "推完 %d 条，%lld ms", n, (long long)(plat_now_ms() - t0));
        return;
    } else if (strcmp(op, "diag_stop")) {
        snprintf(a, sizeof a, "{\"ok\":false,\"error\":\"bad_op\"}");
    }
    say(PN_F_RSP, id, a);
}

static void on_rx(const pn_ev_t *ev)
{
    static uint8_t buf[8192];
    static pn_reasm_t re = { .buf = buf, .cap = sizeof buf };
    const uint8_t *d = ev->u.rx.data; const size_t n = ev->u.rx.len;
    if (ev->u.rx.chan == PN_CH_DEV_INFO && !n) {
        static const char J[] = "{\"v\":1,\"name\":\"USB 测试\",\"st\":\"test\"}";
        send_frame(PN_CH_DEV_INFO, J, sizeof J - 1);
    } else if (ev->u.rx.chan == PN_CH_LINK) {
        ESP_LOGI(TAG, "电脑说：%.*s", (int)n, (const char *)d);
    } else if (ev->u.rx.chan == PN_CH_CTL_RX) {
        pn_fhdr_t h; const uint8_t *body; uint16_t len;
        if (pn_reasm_push(&re, d, n, &h, &body, &len) != 1 || (h.flags & PN_F_RSP)) return;
        cJSON *j = cJSON_ParseWithLength((const char *)body, len);
        on_op(h.seq, j);
        cJSON_Delete(j);
    }
}

/* ---------- 主任务扮演核心 ---------- */

void app_main(void)
{
#if !T_EMU                                 /* 仿真器里没有电池，它会当成没电，直接关机 */
    (void)bsp_early_run();
    bsp_gate_start();
    bsp_gate_wait();
    ESP_ERROR_CHECK_WITHOUT_ABORT(bsp_init());
#endif
    /* 一闲下来就降到 40 MHz，和正式固件熄屏时一样（plat_sys.c 的 set_clock）：熄着屏插线最难，这里一直按它来 */
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_pm_configure(&(esp_pm_config_t){ .max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, .min_freq_mhz = 40 }));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_flash_init());
    s_q = xQueueCreate(64, sizeof(pn_ev_t));
    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_jobs_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_store_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_usb_init());
    vTaskDelay(pdMS_TO_TICKS(1000));    /* 正式固件里核心比 USB 晚起来。插着电脑开机时，枚举在这一秒里就完成了，事件不能丢 */
    plat_set_post(post, NULL);
    ESP_LOGI(TAG, "USB-TEST-READY");

    for (pn_ev_t ev;;) {
        if (xQueueReceive(s_q, &ev, pdMS_TO_TICKS(5000)) != pdTRUE) {
            plat_usb_info_t i;
            plat_usb_info(&i);
            ESP_LOGI(TAG, "接着电脑 %d（%d Mbps），坏帧 %u，日志丢 %u，读盘 %u KB 错 %u", plat_usb_attached(), plat_usb_speed(),
                     (unsigned)i.rx_bad, (unsigned)i.log_lost, (unsigned)i.disk_kb, (unsigned)i.disk_err);
            continue;
        }
        switch (ev.type) {
        case PN_EV_JOB_DONE: if (ev.u.job.done) ev.u.job.done(ev.u.job.arg); break;
        case PN_EV_USB:
            ESP_LOGI(TAG, "事件：%s", ev.u.n ? "接上电脑" : "电脑走了");
            if (ev.u.n) s_ev.in++; else { s_ev.out++; plat_usb_drive(false); }
            break;
        case PN_EV_USB_DRIVE_END: ESP_LOGI(TAG, "事件：录音盘用完了"); s_ev.end++; plat_usb_drive(false); break;
        case PN_EV_LINK_UP: ESP_LOGI(TAG, "事件：命令串口连上"); s_ev.up++; push("{\"type\":\"usb_test\"}"); break;     /* 仿真器自带的「电脑」要先听见一句才肯往里送 */
        case PN_EV_LINK_DOWN: ESP_LOGI(TAG, "事件：命令串口断开"); s_ev.down++; break;
        case PN_EV_RX: on_rx(&ev); plat_free(ev.u.rx.data); break;
        default: break;
        }
    }
}
