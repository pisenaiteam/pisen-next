/*
 * bsp_svc.c —— 板级服务任务：电池和外电采样、温度、把变化报上去、后台写 NFC。bsp_init() 也在这里。
 */
#include <limits.h>
#include "bsp_int.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "plat_common.h"
#include "sdkconfig.h"

#define KICK_EXT        BIT(0)
#define KICK_LOAD       BIT(1)
#define KICK_NFC        BIT(2)

#define EXT_SETTLE_MS   5           /* 外电脚的软件去抖，芯片自己还有 1.2 ms（调研 08 §3.2） */
#define SAMPLE_MS       5000        /* 亮着屏或插着电 */
#define SAMPLE_IDLE_MS  60000       /* 熄屏以后：谁都不许留短于 30 秒的周期活（docs/07 §3） */
#define REPORT_MS       60000
#define UNSENT_MS       1000        /* 核心还没起来，报不上去：过一会儿再报 */
#define PROBE_N         40          /* 插电后连采 2 秒，看有没有电池（调研 08 §3.2 自检表） */
#define PROBE_GAP_MS    50
#define THERMAL_BACK_C  10          /* 降回多少度才算不热了；自己定的 */
#define LISTENERS       4

static const char *TAG = "bsp.svc";
static TaskHandle_t s_task;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static bl_batt_t s_batt;            /* 只有服务任务写，别人经 s_mux 抄 */
static int s_mv, s_temp = INT_MIN;
static struct { void (*fn)(void *u, const bl_caps_t *c); void *u; } s_listen[LISTENERS];

static void kick(uint32_t bit)
{
    if (s_task) {
        xTaskNotify(s_task, bit, eSetBits);
    }
}

void bsp_svc_kick(void) { kick(KICK_EXT); }
void bsp_svc_kick_load(void) { kick(KICK_LOAD); }
void bsp_svc_kick_nfc(void) { kick(KICK_NFC); }

static void IRAM_ATTR on_ext(void *arg)
{
    BaseType_t woken = pdFALSE;
    xTaskNotifyFromISR(s_task, KICK_EXT, eSetBits, &woken);
    portYIELD_FROM_ISR(woken);
}

void bsp_batt_get(bsp_batt_t *out)
{
    portENTER_CRITICAL(&s_mux);
    const bl_batt_t b = s_batt;
    *out = (bsp_batt_t){
        .valid = b.have, .ext = b.ext, .absent = b.absent, .pct = b.absent ? 0 : b.pct,
        .mv = s_mv, .ocv_mv = b.ocv_mv, .tier = b.tier, .temp_c = s_temp,
    };
    portEXIT_CRITICAL(&s_mux);
}

void bsp_caps_get(bl_caps_t *out)
{
    bl_load_t l;
    bsp_load_get(&l);
    portENTER_CRITICAL(&s_mux);
    const bl_batt_t b = s_batt;
    portEXIT_CRITICAL(&s_mux);
    bl_batt_caps(&b, &l, out);
}

esp_err_t bsp_caps_listen(void (*fn)(void *u, const bl_caps_t *caps), void *u)
{
    esp_err_t e = ESP_ERR_NO_MEM;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < LISTENERS && e != ESP_OK; i++) {
        if (!s_listen[i].fn) {
            s_listen[i].u = u;
            s_listen[i].fn = fn;
            e = ESP_OK;
        }
    }
    portEXIT_CRITICAL(&s_mux);
    if (e == ESP_OK) {
        bl_caps_t c;
        bsp_caps_get(&c);
        fn(u, &c);
    }
    return e;
}

static bool ext_now(void) { return gpio_get_level(BSP_P4_CHG_PGOOD_N) == 0; }

/* 采一次电池，更新滤波和分档。返回 false = 这次的读数不作数 */
static bool sample(bool ext)
{
    const int pin = bsp_batt_pin_mv();
    bl_load_t l;
    bsp_load_get(&l);
    bl_batt_t b = s_batt;
    const bool used = bl_batt_update(&b, pin, &l, ext, plat_now_ms());
    portENTER_CRITICAL(&s_mux);
    s_batt = b;
    s_mv = pin >= 0 ? pin * BL_DIVIDER : s_mv;
    portEXIT_CRITICAL(&s_mux);
    return used;
}

static void set_absent(bool absent)
{
    portENTER_CRITICAL(&s_mux);
    s_batt.absent = absent;
    portEXIT_CRITICAL(&s_mux);
}

static void tell_caps(void)
{
    static bl_caps_t last;
    bl_caps_t c;
    bsp_caps_get(&c);
    if (c.screen_mw == last.screen_mw && c.bright_pct == last.bright_pct && c.vol_db == last.vol_db && c.cpu_mhz == last.cpu_mhz
        && c.screen_ok == last.screen_ok) {
        return;
    }
    last = c;
    for (int i = 0; i < LISTENERS; i++) {
        if (s_listen[i].fn) {
            s_listen[i].fn(s_listen[i].u, &c);
        }
    }
}

/* 有变化、或过了一分钟，就报一次电量。返回 false = 没报上去 */
static bool report_batt(void)
{
    static pn_ev_t last;
    static int64_t last_ms = -REPORT_MS;
    bsp_batt_t b;
    bsp_batt_get(&b);
    const int64_t now = plat_now_ms();
    if (!b.valid || (now - last_ms < REPORT_MS && last.u.batt.pct == b.pct && last.u.batt.ext == b.ext)) {
        return true;
    }
    pn_ev_t ev = { .type = PN_EV_BATT, .t_ms = now };
    ev.u.batt.pct = b.pct;
    ev.u.batt.mv = (uint16_t)b.mv;
    ev.u.batt.ext = b.ext;
    ev.u.batt.temp_c = (int8_t)(b.temp_c == INT_MIN ? 0 : b.temp_c);
    if (plat_post(&ev) != PN_OK) {
        return false;
    }
    last = ev;
    last_ms = now;
    return true;
}

static bool report_thermal(void)
{
    static bool hot;
    const bool now = s_temp >= CONFIG_BSP_HOT_C || (hot && s_temp > CONFIG_BSP_HOT_C - THERMAL_BACK_C);
    if (now == hot) {
        return true;
    }
    ESP_LOGW(TAG, "片内 %d ℃，%s", s_temp, now ? "过热" : "不热了");
    if (plat_post_n(PN_EV_THERMAL, now) != PN_OK) {
        return false;
    }
    hot = now;
    return true;
}

static void svc_task(void *arg)
{
    int probe = ext_now() ? PROBE_N : 0, lo = INT_MAX, hi = 0;
    uint32_t next = 0;
    for (;;) {
        uint32_t bits = 0;
        xTaskNotifyWait(0, UINT32_MAX, &bits, pdMS_TO_TICKS(next));
        if (bits & KICK_EXT) {
            vTaskDelay(pdMS_TO_TICKS(EXT_SETTLE_MS));
        }
        const bool ext = ext_now();
        if (bits & KICK_LOAD) {
            bl_batt_load_step(&s_batt, plat_now_ms());
        }
        if (ext != s_batt.ext) {
            probe = ext ? PROBE_N : 0;
            lo = INT_MAX;
            hi = 0;
            set_absent(false);
        }
        const bool used = sample(ext);
        int temp;
        if (bsp_temp_c(&temp)) {
            s_temp = temp;
        }
        if (probe) {
            lo = s_mv < lo ? s_mv : lo;
            hi = s_mv > hi ? s_mv : hi;
            if (--probe == 0 && hi - lo >= BL_ABSENT_SPAN_MV) {
                ESP_LOGW(TAG, "没装电池：2 秒里电压从 %d 跳到 %d mV", lo, hi);
                set_absent(true);
            }
        }
        tell_caps();
        const uint32_t nfc = bsp_nfc_run();
        const bool sent = probe || (report_batt() && report_thermal());

        bl_load_t l;
        bsp_load_get(&l);
        next = l.screen_mw || ext ? SAMPLE_MS : SAMPLE_IDLE_MS;
        if (probe) {
            next = PROBE_GAP_MS;
        } else if (!sent) {
            next = UNSENT_MS;
        } else if (!used) {
            next = BL_SETTLE_MS;
        }
        if (nfc && nfc < next) {
            next = nfc;
        }
    }
}

esp_err_t bsp_svc_start(void)
{
    const bsp_boot_t *b = bsp_boot();
    const bl_load_t none = { 0 };
    s_batt.cold = b->cold;
    /* 用最早那次读数起步：那时候负载最小，最接近开路电压 */
    (void)bl_batt_update(&s_batt, b->bat_mv / BL_DIVIDER, &none, b->ext, plat_now_ms());
    s_mv = b->bat_mv;
    if (xTaskCreatePinnedToCore(svc_task, "bsp", PLAT_T_BSP_STACK, NULL, PLAT_T_BSP_PRIO, &s_task, PLAT_T_BSP_CORE) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    const gpio_config_t c = { .pin_bit_mask = BIT64(BSP_P4_CHG_PGOOD_N), .mode = GPIO_MODE_INPUT, .intr_type = GPIO_INTR_ANYEDGE };
    esp_err_t e = gpio_config(&c);
    return e == ESP_OK ? gpio_isr_handler_add(BSP_P4_CHG_PGOOD_N, on_ext, NULL) : e;
}

static esp_err_t first_bad(esp_err_t all, esp_err_t e, const char *what)
{
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "%s 没起来：%s", what, esp_err_to_name(e));
    }
    return all == ESP_OK ? e : all;
}

esp_err_t bsp_init(void)
{
    const esp_err_t isr = gpio_install_isr_service(0);      /* 别的组件可能已经装过 */
    esp_err_t all = first_bad(ESP_OK, isr == ESP_ERR_INVALID_STATE ? ESP_OK : isr, "GPIO 中断");
    all = first_bad(all, bsp_keys_start(), "按键");
    all = first_bad(all, bsp_fx_start(), "灯和马达");
    const bool nfc = bsp_nfc_start() == ESP_OK;             /* 没装不算故障，只报能力位 */
    all = first_bad(all, bsp_svc_start(), "板级服务");
    plat_cap(PN_CAP_NFC, nfc);
    return all;
}
