/*
 * plat_display.c —— 起动、上下电、屏任务、无屏模式、截图、统计。
 * 步骤表在 disp_plan.c，屏参数在 panel_dxq325101.c，触摸协议在 touch_cst3530.c。
 */
#include "bsp.h"
#include "disp_priv.h"
#include "disp_stats.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_interface.h"
#include "esp_lcd_panel_io_interface.h"
#include "esp_log.h"
#include "esp_lv_adapter.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include <stdatomic.h>
#include <string.h>

#if LV_COLOR_DEPTH != 16 || LV_DRAW_SW_DRAW_UNIT_CNT != 1
#error "sdkconfig：要 16 位色、一个绘制单元（PPA 加速只认一个）。见 docs/交接/plat_display.md"
#endif

#define W PLAT_DISPLAY_W
#define H PLAT_DISPLAY_H
#define FRAME_BYTES (W * H * 2)
#define DRAW_ROWS   50          /* 画图用的内部内存 = 768 × 50 × 2 = 76,800 字节；有屏时适配层自己也是这个数 */
#define BOOT_PCT    50          /* 核心第一次调 plat_display_screen() 之前用的亮度 */
#define FAC_NS      "pn_fac"    /* bsp 定的出厂命名空间：恢复出厂不擦 */
#define FAC_KEY     "disp_force"

static const char *TAG = "display";
static const panel_profile_t *s_p;
static lv_display_t *s_disp;
static lv_indev_t *s_indev;
static uint16_t *s_frame;               /* 无屏模式画到这里；有屏时为空 */
static bool s_known;                    /* 确认装着屏：触摸应答过，或产线写过标志 */
static bool s_low;                      /* 开机时电太低，屏电源没让开 */
static bool s_ui;                       /* 图形库正接在真屏上 */
static bool s_started;
static SemaphoreHandle_t s_op;          /* 上下电和 DSI 彩条不许同时做 */
static bool s_bars;                     /* DSI 彩条开着，图形库停着 */
static char s_why[160];
static dp_act_t s_bad;                  /* 上下电停在哪个动作 */

static TaskHandle_t s_task;
static _Atomic uint32_t s_want;         /* 模式 << 8 | 亮度，只留最后一次 */
static volatile pn_screen_t s_now;
static _Atomic bool s_quit;

static disp_stats_t s_st;
static uint32_t s_on_fail;
static uint16_t s_on_ms, s_off_ms;

/* 画面一直在动的时候，适配层的任务放开锁马上又拿回去（它自己的重画会把自己叫醒，60.5 Hz 的屏又总是赶不上 16 ms 一帧），
 * 别的任务几秒钟都轮不到，仿真器里量到过 2.6 秒。所以记下有谁在等，每一帧开始前让一次 */
static _Atomic int s_waiting;
static TaskHandle_t s_lvgl;

bool plat_display_lock(int32_t timeout_ms)
{
    atomic_fetch_add(&s_waiting, 1);
    bool ok = esp_lv_adapter_lock(timeout_ms) == ESP_OK;
    atomic_fetch_sub(&s_waiting, 1);
    return ok;
}
void plat_display_unlock(void) { esp_lv_adapter_unlock(); }

/* 在 REFR_START 里调：这时还没排版、没开始画，别人改界面等于在上一轮定时器里改的 */
static void let_others_in(void)
{
    if (!atomic_load(&s_waiting) || xTaskGetCurrentTaskHandle() != s_lvgl) return;
    esp_lv_adapter_unlock();
    for (int i = 0; i < 20 && atomic_load(&s_waiting); i++) vTaskDelay(1);
    esp_lv_adapter_lock(-1);
}

lv_display_t *plat_display_get(void) { return s_disp; }
pn_screen_t plat_display_now(void) { return s_now; }
const char *plat_display_why(void) { return s_why; }

static void cap(pn_cap_t c, bool on)
{
    if (plat_cap_get(c) != on) plat_cap(c, on);
}

/* ---------- 有屏：把步骤表里的动作接到硬件 ---------- */
static bool ui_on(void)
{
    if (s_started) return s_ui = esp_lv_adapter_sleep_recover(s_disp, disp_link_panel(), disp_link_io()) == ESP_OK;
    esp_lv_adapter_display_config_t c =
        ESP_LV_ADAPTER_DISPLAY_MIPI_DEFAULT_CONFIG(disp_link_panel(), disp_link_io(), W, H, ESP_LV_ADAPTER_ROTATE_0);
    c.profile.enable_ppa_accel = true;
    s_disp = esp_lv_adapter_register_display(&c);
    return s_ui = s_disp != NULL;
}

/* kind 0 竖条 1 横条 −1 关。控制器自己出彩条时不再有帧完成中断，图形库画到一半会抱着锁永远等下去，
 * 所以先让它停下来（仿真器里真的卡死过） */
static int bars(int kind)
{
    if (kind < 0) {
        if (s_bars) disp_link_bars(-1), esp_lv_adapter_resume();
        s_bars = false;
        return PN_OK;
    }
    if (s_frame) return PN_E_UNSUPPORTED;
    if (!s_ui) return PN_E_STATE;
    if (!s_bars && esp_lv_adapter_pause(-1) != ESP_OK) return PN_E_STATE;
    s_bars = true;
    plat_display_lock(-1);
    disp_bright_lit(500);               /* 白黄青绿品红蓝黑八条，平均正好一半 */
    plat_display_unlock();
    if (disp_link_bars(kind)) return PN_OK;
    bars(-1);
    return PN_E_IO;
}

static bool ui_off(void)
{
    if (!s_ui) return true;
    bars(-1);
    if (!s_started) {                   /* 开机时半路没起来：注销，换无屏的 */
        esp_lv_adapter_unregister_display(s_disp);
        s_disp = NULL;
    } else if (esp_lv_adapter_sleep_prepare() != ESP_OK) return false;
    s_ui = false;
    return true;
}

static bool act(void *u, dp_act_t a)
{
    bool ok = true;
    if (s_quit && (a == DP_INIT || a == DP_SLPOUT || a == DP_DISPON ||
                   a == DP_VIDEO_ON || a == DP_ELV_ON)) return false;
    switch (a) {
    case DP_TP_RST_HI: ok = disp_touch_release(); break;
    case DP_TP_ON:
        ok = disp_touch_on() || s_known;                        /* 触摸坏了不耽误亮屏 */
        cap(PN_CAP_TOUCH, disp_touch_ok());
        break;
    case DP_TP_OFF:                                             /* 厂测、截图在别的任务里用着它们，拆要上锁 */
    case DP_DSI_OFF:
        plat_display_lock(-1);
        if (a == DP_TP_OFF) disp_touch_off();
        else if (s_ui) ok = false;                              /* 图形库还挂着，拆了会写野地址 */
        else disp_bright_off(), disp_link_off(s_known);
        plat_display_unlock();
        break;
    case DP_DSI_ON:   ok = disp_link_on(s_p); break;
    case DP_INIT:
        /* Restore the capped user setting before sleep-out and ELV enable. */
        ok = disp_link_seq(&s_p->init) && disp_bright_on(s_p);
        break;
    case DP_SLPOUT:   ok = disp_link_cmd(s_p->cmd_slpout, NULL, 0); break;
    case DP_SLPIN:    ok = disp_link_cmd(s_p->cmd_slpin, NULL, 0); break;
    case DP_DISPON:   ok = disp_link_cmd(s_p->cmd_dispon, NULL, 0); break;
    case DP_DISPOFF:  ok = disp_link_cmd(s_p->cmd_dispoff, NULL, 0); break;
    case DP_VIDEO_ON: ok = disp_link_video(); break;
    case DP_UI_ON:    ok = ui_on(); break;
    case DP_UI_OFF:   ok = ui_off(); break;
    default:          ok = disp_power_act(a); break;
    }
    if (!ok) {
        s_bad = a;
        ESP_LOGE(TAG, "动作 %d 失败（编号见 disp_plan.h）", a);
    }
    return ok;
}

static void wait_us(void *u, uint32_t us) { disp_wait_us(us); }
static const dp_ops_t s_ops = { act, wait_us, NULL };

static bool panel_on(void)
{
    bool boot = !s_started;
    bl_caps_t c;                        /* 没装电池、只插着电的板子，bsp 要连采 2 秒才判得出来，在那之前不让点屏 */
    for (int i = 0; boot && i < 30 && (bsp_caps_get(&c), !c.screen_ok); i++) vTaskDelay(pdMS_TO_TICKS(100));
    bool rails = dp_run(&dp_rails_on, &s_ops, true);
    bool found = rails && (!boot || dp_run(&dp_probe, &s_ops, true));
    if (boot) {
        s_known = found;
        s_low = !rails;
        if (!rails) strlcpy(s_why, "开机时电量太低，没让点屏", sizeof(s_why));
        else if (!found) strlcpy(s_why, "触摸没有应答，当作没装屏", sizeof(s_why));
    }
    if (found && dp_run(&dp_panel_on, &s_ops, true)) return true;
    if (boot && found) snprintf(s_why, sizeof(s_why), "屏没起来，停在动作 %d", s_bad);
    if (boot) s_known = false;
    dp_run(&dp_abort, &s_ops, false);
    return false;
}

bool plat_display_wants_reboot(void)
{
    bl_caps_t c;
    bsp_caps_get(&c);
    return s_low && c.screen_ok;
}

static bool panel_off(void)
{
    if (dp_run(&dp_panel_off, &s_ops, true)) return true;
    if (s_ui) return false;             /* 第一步就没成，别的都没动，屏照旧亮着 */
    return dp_run(&dp_abort, &s_ops, false);
}

/* ---------- 无屏 ----------
 * 适配层要有屏对象才肯建显示，给它一个什么都不做的。真正落笔在 flush：把画好的几行拷进 s_frame。
 * 不用适配层的 custom_draw_bitmap 口子：这条路上它会先把 RGB565 的两个字节对调 */
static esp_err_t stub_draw(esp_lcd_panel_t *p, int x0, int y0, int x1, int y1, const void *d) { return ESP_OK; }
static esp_err_t stub_cbs(esp_lcd_panel_io_t *io, const esp_lcd_panel_io_callbacks_t *c, void *u) { return ESP_OK; }
static esp_lcd_panel_t s_stub_panel = { .draw_bitmap = stub_draw };
static esp_lcd_panel_io_t s_stub_io = { .register_event_callbacks = stub_cbs };

static void headless_flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    uint32_t stride = lv_display_get_buf_active(d)->header.stride;
    for (int y = a->y1; y <= a->y2; y++, px += stride) memcpy(&s_frame[y * W + a->x1], px, (size_t)lv_area_get_width(a) * 2);
    lv_display_flush_ready(d);
}

static bool headless_on(void)
{
    esp_lv_adapter_display_config_t c = {
        .panel = &s_stub_panel, .panel_io = &s_stub_io,
        .profile = { .interface = ESP_LV_ADAPTER_PANEL_IF_OTHER, .rotation = ESP_LV_ADAPTER_ROTATE_0, .hor_res = W, .ver_res = H,
                     .buffer_height = DRAW_ROWS, .enable_ppa_accel = true },
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
        .te_sync = ESP_LV_ADAPTER_TE_SYNC_DISABLED(),
    };
    s_frame = plat_psram(FRAME_BYTES);
    s_disp = s_frame ? esp_lv_adapter_register_display(&c) : NULL;
    if (s_disp) lv_display_set_flush_cb(s_disp, headless_flush);
    return s_disp != NULL;
}

/* ---------- 屏任务 ---------- */
static void apply(pn_screen_t mode, uint8_t pct)
{
    int64_t t0 = plat_now_ms();
    if (mode == PN_SCR_OFF) {
        if (s_now == PN_SCR_OFF) return;
        plat_display_lock(-1);          /* 按着的时候灭屏：这一下作废，松手之前都不理，免得亮起来补一次点击 */
        lv_indev_reset(s_indev, NULL);
        lv_indev_wait_release(s_indev);
        plat_display_unlock();
        if (s_frame) esp_lv_adapter_pause(-1);
        else if (!panel_off()) return;
        s_off_ms = (uint16_t)(plat_now_ms() - t0);
        s_now = mode;
        return;
    }
    plat_display_lock(-1);
    if (!s_frame) disp_bright_want(pct);            /* 灭着时只是记下，上电时会发 */
    plat_display_unlock();
    if (s_now == PN_SCR_OFF) {
        if (s_frame) esp_lv_adapter_resume();
        else {
            bool ok = panel_on();
            cap(PN_CAP_SCREEN, ok);
            if (!ok) { s_on_fail++; return; }       /* 等下一次要亮再试 */
        }
        s_on_ms = (uint16_t)(plat_now_ms() - t0);
    }
    if (!s_frame && (mode == PN_SCR_AOD) != (s_now == PN_SCR_AOD)) {
        plat_display_lock(-1);
        disp_link_seq(mode == PN_SCR_AOD ? &s_p->aod_on : &s_p->aod_off);
        plat_display_unlock();
    }
    s_now = mode;
}

static void disp_task(void *arg)
{
    for (;;) {
        /* 有屏亮着时每 200 ms 醒一次，重算亮度上限 */
        ulTaskNotifyTake(pdTRUE, !s_frame && s_now != PN_SCR_OFF ? pdMS_TO_TICKS(200) : portMAX_DELAY);
        xSemaphoreTake(s_op, portMAX_DELAY);
        uint32_t w = s_quit ? ((uint32_t)PN_SCR_OFF << 8) : atomic_load(&s_want);
        apply((pn_screen_t)(w >> 8), (uint8_t)w);
        if (!s_frame && s_now != PN_SCR_OFF) {
            plat_display_lock(-1);
            disp_bright_tick();
            plat_display_unlock();
        }
        xSemaphoreGive(s_op);
    }
}

int plat_display_screen(pn_screen_t mode, uint8_t pct)
{
    if (!s_task || s_quit) return PN_E_STATE;
    if ((unsigned)mode > PN_SCR_ON) return PN_E_ARG;
    atomic_store(&s_want, (uint32_t)mode << 8 | pct);
    xTaskNotifyGive(s_task);
    return PN_OK;
}

/* 关机、重启、深睡之前。从这里起不再接受亮屏 */
static void on_quiet(void *u)
{
    s_quit = true;
    atomic_store(&s_want, (uint32_t)PN_SCR_OFF << 8);
    xTaskNotifyGive(s_task);
    /* s_now is still OFF while waking. Wait for the in-flight plan and
     * serialize shutdown with it, including its abort path. */
    if (xSemaphoreTake(s_op, pdMS_TO_TICKS(2000)) == pdTRUE) {
        apply(PN_SCR_OFF, 0);
        xSemaphoreGive(s_op);
    } else ESP_LOGE(TAG, "等待屏幕任务退出超时");
}

/* ---------- 统计：从排版算起，到这一帧交出去为止 ---------- */
static void on_refr(lv_event_t *e)
{
    static uint32_t t0;
    static bool drew;
    uint32_t now = (uint32_t)plat_now_ms();
    switch (lv_event_get_code(e)) {
    case LV_EVENT_REFR_START:   let_others_in(); t0 = (uint32_t)plat_now_ms(); drew = false; break;
    case LV_EVENT_RENDER_START: drew = true; break;
    default:                    if (drew) disp_stats_frame(&s_st, t0, now); break;
    }
}

void plat_display_stats(plat_display_stats_t *out)
{
    *out = (plat_display_stats_t){
        .frames = s_st.frames, .slow = s_st.slow, .fps = disp_stats_fps(&s_st, (uint32_t)plat_now_ms()),
        .avg_ms = (uint16_t)(s_st.frames ? s_st.sum_ms / s_st.frames : 0), .max_ms = (uint16_t)s_st.max_ms,
        .on_fail = s_on_fail, .on_ms = s_on_ms, .off_ms = s_off_ms,
    };
    disp_touch_stats(out);
}

/* ---------- 起动 ---------- */
esp_err_t plat_display_start(const panel_profile_t *p, bool force)
{
    s_p = p;
    s_known = force;
    s_op = xSemaphoreCreateMutex();
    if (!s_op) return ESP_ERR_NO_MEM;
    esp_lv_adapter_config_t c = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    c.task_stack_size = PLAT_T_LVGL_STACK;
    c.task_priority = PLAT_T_LVGL_PRIO;
    c.task_core_id = PLAT_T_LVGL_CORE;
    ESP_RETURN_ON_ERROR(esp_lv_adapter_init(&c), TAG, "图形库");

    disp_bright_want(BOOT_PCT);
    disp_touch_init(p);

    char miss[128];
    bool have = false;
    if (panel_missing(p, miss, sizeof(miss))) snprintf(s_why, sizeof(s_why), "屏资料不全，缺：%s", miss);
    else if (disp_power_init() != ESP_OK) strlcpy(s_why, "没有空闲的 RMT 通道", sizeof(s_why));
    else have = panel_on();

    if (!have) {
        ESP_LOGW(TAG, "无屏模式：%s", s_why);
        if (!headless_on()) return ESP_ERR_NO_MEM;
    }
    plat_cap(PN_CAP_SCREEN, have);
    plat_cap(PN_CAP_TOUCH, have && disp_touch_ok());

    s_indev = lv_indev_create();        /* 没有屏也要：plat_display_tap() 从这里进去 */
    lv_indev_set_type(s_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(s_indev, disp_touch_read);
    lv_indev_set_display(s_indev, s_disp);
    lv_display_add_event_cb(s_disp, on_refr, LV_EVENT_REFR_START, NULL);
    lv_display_add_event_cb(s_disp, on_refr, LV_EVENT_RENDER_START, NULL);
    lv_display_add_event_cb(s_disp, on_refr, LV_EVENT_REFR_READY, NULL);
    s_now = PN_SCR_ON;
    atomic_store(&s_want, (uint32_t)PN_SCR_ON << 8 | BOOT_PCT);
    ESP_RETURN_ON_ERROR(esp_lv_adapter_start(), TAG, "图形库任务");
    s_lvgl = xTaskGetHandle("lvgl");
    s_started = true;
    if (xTaskCreatePinnedToCore(disp_task, "disp", PLAT_T_DISP_STACK, NULL, PLAT_T_DISP_PRIO, &s_task, PLAT_T_DISP_CORE) != pdPASS)
        return ESP_ERR_NO_MEM;
    bsp_on_quiet(BSP_QUIET_SCREEN, on_quiet, NULL);
    return ESP_OK;
}

esp_err_t plat_display_init(void)
{
    nvs_handle_t h;
    uint8_t force = 0;
    if (nvs_open(FAC_NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, FAC_KEY, &force);
        nvs_close(h);
    }
    return plat_display_start(&panel_dxq325101, force);
}

int plat_display_force(bool on)
{
    nvs_handle_t h;
    if (nvs_open(FAC_NS, NVS_READWRITE, &h) != ESP_OK) return PN_E_IO;
    bool ok = nvs_set_u8(h, FAC_KEY, on) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok ? PN_OK : PN_E_IO;
}

/* ---------- 截图、测试图 ---------- */
int plat_display_shot(plat_display_row_cb cb, void *u)
{
    uint16_t *copy = heap_caps_malloc(FRAME_BYTES, MALLOC_CAP_SPIRAM);
    if (!copy) return PN_E_NOMEM;
    int r = PN_E_STATE;
    if (s_started && plat_display_lock(-1)) {
        const uint16_t *src = s_frame ? s_frame : disp_link_front();
        if (src) {
            memcpy(copy, src, FRAME_BYTES);
            r = PN_OK;
        }
        plat_display_unlock();
    }
    for (uint16_t y = 0; y < H && r == PN_OK; y++)
        if (!cb(u, y, copy + y * W, W)) r = PN_E_CANCELLED;
    heap_caps_free(copy);
    return r;
}

int plat_display_pattern(plat_pattern_t kind, uint32_t arg)
{
    if ((unsigned)kind > PLAT_PAT_BARS) return PN_E_ARG;
    if (!s_started) return PN_E_STATE;
    bool b = kind == PLAT_PAT_BARS;
    xSemaphoreTake(s_op, portMAX_DELAY);
    int r = bars(b ? (int)(arg & 1) : -1);
    plat_display_lock(-1);
    disp_pattern_set(b ? PLAT_PAT_NONE : kind, arg);
    lv_obj_invalidate(lv_display_get_screen_active(s_disp));    /* 彩条撤掉以后要重画一帧，亮度才会按真实画面重算 */
    plat_display_unlock();
    xSemaphoreGive(s_op);
    return r;
}

int plat_display_grid_hits(void)
{
    if (!s_started || !plat_display_lock(-1)) return PN_E_STATE;
    int n = disp_pattern_hits();
    plat_display_unlock();
    return n;
}
