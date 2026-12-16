/* plat_usb.c —— 起 TinyUSB；服务任务：看插拔、命令串口的收发。别的几摊在 usb_*.c。 */
#include "plat_usb.h"
#include <stdatomic.h>
#include <string.h>
#include "usb_int.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "usb";

#define OUT_SIZE (32 * 1024)    /* 发送队列，PSRAM。和模拟器（firmware/sim/src/usb.c）一样大，放得下 7 帧最大的 */
#define POLL_MS  100            /* 接着电脑时隔这么久看一眼：半帧超时（docs/02 第 1 节）、拔线、录音盘空闲都靠它 */

static struct {
    TaskHandle_t task;
    esp_pm_lock_handle_t pm;    /* 接着电脑就不降频，反正有外电：灭屏后核一闲下来就降到 40 MHz，传东西时每来一包都得先升回去 */
    usb_plug_t plug;
    atomic_bool on, up;         /* 接着电脑；命令串口有人开着。别的任务只看，只有服务任务改 */
    bool hushed;                /* 核心断开过，等对方再开口 */
    pn_outer_t in; int64_t in_at;
    SemaphoreHandle_t mtx;      /* 管 out */
    usb_out_t out;
} s;

void usb_kick(uint32_t bits) { if (s.task) xTaskNotify(s.task, bits, eSetBits); }

/* 一定送到。队列满了（PN_E_AGAIN）是核心在忙；PN_E_STATE 是核心还没起来：插着电脑开机时，枚举比核心快。
 * 丢一个「接上了」就再也不会问用户要不要借盘，丢一个「断开」核心就一直以为有人在 */
static void post(const pn_ev_t *ev)
{
    for (int r; (r = plat_post(ev)) == PN_E_AGAIN || r == PN_E_STATE;) vTaskDelay(pdMS_TO_TICKS(2));
}

static void post_line(pn_ev_type_t type)
{
    post(&(pn_ev_t){ .type = type, .t_ms = plat_now_ms(), .u.link = { .conn = PN_CONN_USB, .line = PN_LINE_USB, .mtu = PN_OUTER_MAX } });
}

static void post_n(pn_ev_type_t type, int32_t n) { post(&(pn_ev_t){ .type = type, .t_ms = plat_now_ms(), .u.n = n }); }

/* ---------- 命令串口 ---------- */

static void on_frame(void *u, uint8_t chan, const uint8_t *f, size_t n)
{
    pn_ev_t ev = { .type = PN_EV_RX, .t_ms = plat_now_ms(), .u.rx = { .conn = PN_CONN_USB, .chan = chan, .len = n } };
    if (n) {
        if (!(ev.u.rx.data = plat_psram(n))) { ESP_LOGE(TAG, "没有内存，丢了一帧"); return; }
        memcpy(ev.u.rx.data, f, n);
    }
    post(&ev);
}

static void pump(void)
{
    const uint8_t *p;
    bool room = false;
    xSemaphoreTake(s.mtx, portMAX_DELAY);
    for (size_t n, k; (n = usb_out_peek(&s.out, &p)) && (k = tud_cdc_n_write(USB_CMD, p, n));) room |= usb_out_eat(&s.out, k);
    xSemaphoreGive(s.mtx);
    tud_cdc_n_write_flush(USB_CMD);
    if (room) post_line(PN_EV_LINK_ROOM);
}

static void receive(void)
{
    static uint8_t b[1024];
    for (uint32_t n; (n = tud_cdc_n_read(USB_CMD, b, sizeof b)); pump()) {
        s.in_at = plat_now_ms();
        pn_usb_feed(&s.in, b, n, on_frame, NULL);
    }
    if (plat_now_ms() - s.in_at >= PN_OUTER_IDLE_MS) pn_usb_idle(&s.in, on_frame, NULL);
}

static void line_set(bool up)
{
    xSemaphoreTake(s.mtx, portMAX_DELAY);
    usb_out_clear(&s.out);
    atomic_store(&s.up, up);
    xSemaphoreGive(s.mtx);
    s.in.r = s.in.w = 0;
    if (!up) tud_cdc_n_write_clear(USB_CMD);
    ESP_LOGI(TAG, "命令串口%s", up ? "打开了" : "关上了");
    post_line(up ? PN_EV_LINK_UP : PN_EV_LINK_DOWN);
}

static void line(uint32_t bits)
{
    const bool open = s.on && (tud_cdc_n_get_line_state(USB_CMD) & 1);          /* DTR：程序打开串口时系统会拉起来 */
    if (s.up && (!open || (bits & (USB_B_HUNGUP | USB_B_CLOSE)))) {
        receive();              /* 说完最后一句就关口的，那一句也要收。不然它会留到下一个人打开时，被当成他说的 */
        line_set(false);
    }
    if (bits & USB_B_CLOSE) s.hushed = true;
    if (!open || (bits & USB_B_HUNGUP)) s.hushed = false;
    if (!s.up && open && (!s.hushed || tud_cdc_n_available(USB_CMD))) { s.hushed = false; line_set(true); }
    if (s.up) { receive(); pump(); }
}

int plat_usb_send(uint8_t chan, const void *buf, size_t n)
{
    if (!atomic_load(&s.up)) return PN_E_LINK;
    xSemaphoreTake(s.mtx, portMAX_DELAY);
    const int r = usb_out_put(&s.out, chan, buf, n);
    xSemaphoreGive(s.mtx);
    if (r == PN_OK) usb_kick(USB_B_POKE);
    return r;
}

int plat_usb_room(void)
{
    if (!atomic_load(&s.up)) return 0;
    xSemaphoreTake(s.mtx, portMAX_DELAY);
    const int k = usb_out_room(&s.out);
    xSemaphoreGive(s.mtx);
    return k;
}

int plat_usb_close(void) { usb_kick(USB_B_CLOSE); return PN_OK; }

/* ---------- 插拔 ---------- */

static void attach(bool on)
{
    atomic_store(&s.on, on);
    if (on) esp_pm_lock_acquire(s.pm); else { usb_disk_gone(); esp_pm_lock_release(s.pm); }
    ESP_LOGI(TAG, "%s", on ? "接上电脑了" : "电脑走了");
    post_n(PN_EV_USB, on);
}

static void plug(bool fresh)
{
    const usb_plug_ev_t ev = usb_plug_step(&s.plug, plat_now_ms(), fresh, tud_mounted(), tud_suspended());
    if (ev == USB_PLUG_OUT || ev == USB_PLUG_SWAP) {
        if (s.up) line_set(false);
        attach(false);
    }
    if (ev == USB_PLUG_IN || ev == USB_PLUG_SWAP) attach(true);
}

static void service(void *arg)
{
    for (;;) {
        uint32_t bits = 0;
        /* 拔线以后 TinyUSB 仍然以为配置着，只是总线睡了，这时不用再看 */
        xTaskNotifyWait(0, UINT32_MAX, &bits, s.on || (tud_mounted() && !tud_suspended()) ? pdMS_TO_TICKS(POLL_MS) : portMAX_DELAY);
        plug(bits & USB_B_FRESH);
        line(bits);
        usb_disk_tick();
        if (bits & USB_B_EJECT) post_n(PN_EV_USB_DRIVE_END, 0);
    }
}

int plat_usb_attached(void) { return atomic_load(&s.on); }
int plat_usb_speed(void) { return !atomic_load(&s.on) ? 0 : tud_speed_get() == TUSB_SPEED_HIGH ? 480 : 12; }

void plat_usb_info(plat_usb_info_t *o)
{
    *o = (plat_usb_info_t){ .rx_bad = s.in.bad };
    usb_log_info(o);
    usb_disk_info(o);
}

/* ---------- TinyUSB 的回调，都在它自己的任务里 ---------- */

static void on_bus(tinyusb_event_t *ev, void *arg) { usb_kick(ev->id == TINYUSB_EVENT_ATTACHED ? USB_B_FRESH : USB_B_POKE); }

void tud_cdc_rx_cb(uint8_t itf) { if (itf == USB_CMD) usb_kick(USB_B_POKE); else usb_log_event(); }
void tud_cdc_tx_complete_cb(uint8_t itf) { if (itf == USB_CMD) usb_kick(USB_B_POKE); else usb_log_event(); }
void tud_cdc_line_state_cb(uint8_t itf, bool dtr, bool rts) { if (itf == USB_CMD) usb_kick(dtr ? USB_B_POKE : USB_B_HUNGUP); }

esp_err_t plat_usb_init(void)
{
    s.mtx = xSemaphoreCreateMutex();
    s.out.buf = plat_psram(OUT_SIZE);
    s.out.cap = OUT_SIZE;
    s.in.buf = plat_psram(PN_OUTER_BUF);
    usb_disk_init();
    if (!s.mtx || !s.out.buf || !s.in.buf) return ESP_ERR_NO_MEM;
    esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "usb", &s.pm);
    if (xTaskCreatePinnedToCore(service, "usb_svc", PLAT_T_USBSVC_STACK, NULL, PLAT_T_USBSVC_PRIO, &s.task, PLAT_T_USBSVC_CORE) != pdPASS) return ESP_ERR_NO_MEM;
    usb_log_init();

    const tinyusb_config_t c = {
        .port = TINYUSB_PORT_HIGH_SPEED_0,
        .task = { .size = PLAT_T_USB_STACK, .priority = PLAT_T_USB_PRIO, .xCoreID = PLAT_T_USB_CORE },
        .descriptor = *usb_desc(),
        .event_cb = on_bus,
    };
    const esp_err_t e = tinyusb_driver_install(&c);
    if (e != ESP_OK) { ESP_LOGE(TAG, "USB 起不来：%s", esp_err_to_name(e)); return e; }
    usb_kick(USB_B_POKE);       /* 装好之前发生的事没有回调，补看一眼 */
    plat_cap(PN_CAP_USB_DRIVE, true);
    return ESP_OK;
}
