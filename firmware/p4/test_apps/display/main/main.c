/*
 * 屏、触摸、图形库的测试工程。
 * 上电先自己查一遍（不用人管，仿真器里也能跑），再把画面从串口倒出来，然后听串口命令，help 看列表。
 * 倒出来的画面用 tools/shot2png.py 转成图。
 */
#include "bsp.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "plat_display.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool wait_state(pn_screen_t want, int ms);
static int s_bad;
static void check(bool ok, const char *what)
{
    printf("[%s] %s  @%d ms\n", ok ? "过" : "不过", what, (int)plat_now_ms());
    s_bad += !ok;
}
static void sleep_ms(int ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }
static uint32_t frames(void) { plat_display_stats_t s; plat_display_stats(&s); return s.frames; }

static int on_post(void *u, const pn_ev_t *ev) { return PN_OK; }

#if CONFIG_DISP_TEST_EMU
#include "disp_priv.h"
#include "esp_lcd_panel_io.h"
#include "hal/mipi_dsi_host_ll.h"

/* Log actual writes at the IDF boundary only in the emulator build. */
esp_err_t __real_esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t, int, const void *, size_t);
esp_err_t __wrap_esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t io, int cmd, const void *data, size_t n)
{
    esp_err_t rc = __real_esp_lcd_panel_io_tx_param(io, cmd, data, n);
    printf("SD5207 t=%lld mode=%u rc=%d cmd=%02X", (long long)plat_now_ms(),
           (unsigned)MIPI_DSI_LL_GET_HOST(0)->vid_mode_cfg.vid_mode_type, rc, cmd);
    for (size_t i=0; i<n; ++i) printf(" %02X", ((const uint8_t *)data)[i]);
    puts("");
    return rc;
}

/* 仿真器里没有电池：这几个换掉（CMakeLists.txt 里的 --wrap）。屏电源的脚照样翻；上限按电量最高那一档 */
static int s_mw;
static bool s_batt_ok = true;
int __wrap_bsp_rail(bsp_rail_t r, bool on)
{
    if (on && !s_batt_ok) return PN_E_STATE;
    gpio_set_level(r == BSP_RAIL_DISP_1V8 ? BSP_P4_DISP_EN : BSP_P4_DISP_VCI_EN, on);
    return PN_OK;
}
void __wrap_bsp_load(bsp_load_t what, int v) { s_mw = v; }
void __wrap_bsp_caps_get(bl_caps_t *out) { *out = (bl_caps_t){ .screen_mw = 600, .bright_pct = 100, .screen_ok = s_batt_ok }; }

static void (*s_quiet)(void *u);
void __wrap_bsp_on_quiet(bsp_quiet_t what, void (*fn)(void *u), void *u) { s_quiet = fn; }

static void board_early(void)
{
    const gpio_config_t c = { .mode = GPIO_MODE_OUTPUT, .pin_bit_mask = BIT64(BSP_P4_DISP_EN) | BIT64(BSP_P4_DISP_VCI_EN)
                              | BIT64(BSP_P4_LCD_RESX) | BIT64(BSP_P4_TP_RST) | BIT64(BSP_P4_ELV_CTRL) };
    gpio_config(&c);
}
static void board_up(void) { gpio_install_isr_service(0); }

static esp_err_t start(void)
{
    puts("走假屏吗？两秒内输入 y；输入 l = 假屏，但开机时电太低");
    int c = EOF;
    for (int i = 0; i < 20 && c == EOF; i++) { sleep_ms(100); c = getchar(); }
    if (c != 'y' && c != 'l') return plat_display_init();
    s_batt_ok = c == 'y';

    static panel_profile_t p;
    p = panel_dxq325101;
    p.name = "假屏";
    /* Only timings and wire format are synthetic. Never put them in the board profile. */
    p.hsa = 20; p.hbp = 40; p.hfp = 40; p.vsa = 2; p.vbp = 10; p.vfp = 10;
    p.link_fmt = PANEL_FMT_RGB888;
    return plat_display_start(&p, false);
}

/* ELV 脉冲从 GPIO6 实际发出来是什么样。仿真器用 --rmt-loopback 0:4 把发送通道 0 接到接收通道 4；没接就跳过 */
#include "driver/rmt_rx.h"
static volatile size_t s_rx_n;
static bool rx_done(rmt_channel_handle_t ch, const rmt_rx_done_event_data_t *e, void *u) { s_rx_n = e->num_symbols; return false; }

static void check_elv(void)
{
    static rmt_symbol_word_t sym[48];
    rmt_channel_handle_t rx;
    const rmt_rx_channel_config_t c = { .gpio_num = BSP_P4_NC_P4_GPIO4, .clk_src = RMT_CLK_SRC_DEFAULT, .resolution_hz = 1000000, .mem_block_symbols = 48 };
    const rmt_rx_event_callbacks_t cbs = { .on_recv_done = rx_done };
    const rmt_receive_config_t r = { .signal_range_min_ns = 1000, .signal_range_max_ns = 2000000 };
    plat_display_screen(PN_SCR_OFF, 0);
    if (!plat_cap_get(PN_CAP_SCREEN) || !wait_state(PN_SCR_OFF, 3000) || rmt_new_rx_channel(&c, &rx) != ESP_OK) return;
    rmt_rx_register_event_callbacks(rx, &cbs, NULL);
    rmt_enable(rx);
    rmt_receive(rx, sym, sizeof(sym), &r);
    plat_display_screen(PN_SCR_ON, 60);
    wait_state(PN_SCR_ON, 3000);
    sleep_ms(50);
    int rise = 1, lo_min = 99999, lo_max = 0, hi_min = 99999, hi_max = 0;      /* 从第一个上升沿开始收，它自己不算在收到的高电平里 */
    for (size_t i = 0; i < s_rx_n; i++) {
        printf("%s%u:%u,%u:%u", i ? " " : "ELV 收到：", sym[i].level0, sym[i].duration0, sym[i].level1, sym[i].duration1);
        int hi = sym[i].duration0, lo = sym[i].duration1;
        if (i && hi && lo) { if (hi < hi_min) hi_min = hi; if (hi > hi_max) hi_max = hi; }
        if (lo) { rise++; if (lo < lo_min) lo_min = lo; if (lo > lo_max) lo_max = lo; }
    }
    printf("\n");
    if (s_rx_n) {
        printf("上升沿 %d（含开头那个），低 %d–%d µs，高 %d–%d µs\n", rise, lo_min, lo_max, hi_min, hi_max);
        check(rise == 28 && lo_min >= 2 && lo_max <= 25 && hi_min >= 2 && hi_max <= 25 && sym[0].duration0 >= 400, "GPIO6 上真的是 27 个沿");
    } else puts("没接回环，跳过 ELV 波形");
    rmt_disable(rx);
    rmt_del_channel(rx);
}

/* 屏功率上限：全白时必须自己压下来，变黑以后要能放回去 */
static void check_power(void)
{
    if (!s_batt_ok) {
        bool early = plat_display_wants_reboot();
        s_batt_ok = true;
        check(!early && plat_display_wants_reboot(), "充够电才说要重启");
    } else check(!plat_display_wants_reboot(), "不是因为电低就不要重启");
    if (!plat_cap_get(PN_CAP_SCREEN)) return;
    check_elv();
    plat_display_screen(PN_SCR_ON, 100);
    plat_display_pattern(PLAT_PAT_FILL, 0xFFFFFF);
    sleep_ms(1000);
    printf("全白、要 100%%：估 %d mW\n", s_mw);
    check(s_mw > 560 && s_mw <= 601, "全白时压到 600 mW 以内");
    plat_display_pattern(PLAT_PAT_FILL, 0x000000);
    sleep_ms(1000);
    printf("全黑：估 %d mW\n", s_mw);
    check(s_mw == 1, "变黑后重新算");
    plat_display_pattern(PLAT_PAT_NONE, 0);
    plat_display_screen(PN_SCR_OFF, 0);
    sleep_ms(1000);
    check(s_mw == 0, "灭屏报 0");
    plat_display_screen(PN_SCR_ON, 60);
    sleep_ms(1000);
}

static void check_quiet(void)
{
    int64_t t = plat_now_ms();
    s_quiet(NULL);
    printf("关机前灭屏用了 %d ms\n", (int)(plat_now_ms() - t));
    check(plat_display_now() == PN_SCR_OFF && plat_display_screen(PN_SCR_ON, 60) == PN_E_STATE, "关机前灭得掉，之后不接受亮屏");
}
#else
static void board_early(void) { bsp_early_run(); }
static void board_up(void)
{
    bsp_gate_start();
    bsp_gate_wait();
    bsp_init();
}
static esp_err_t start(void) { return plat_display_init(); }
static void check_power(void) { }
static void check_quiet(void) { }
#endif

/* ---------- 画面：位置和颜色是自检要查的，别随便改 ---------- */
#define BG 0x102030
static lv_obj_t *s_bar, *s_note;
static int s_clicks;

static void on_click(lv_event_t *e) { s_clicks++; }

static void bar_anim(void *o, int32_t v) { lv_bar_set_value(o, v, LV_ANIM_OFF); }

static void build_ui(void)
{
    lv_obj_t *scr = lv_display_get_screen_active(plat_display_get());
    lv_obj_set_style_bg_color(scr, lv_color_hex(BG), 0);
    lv_obj_set_style_text_color(scr, lv_color_white(), 0);

    lv_obj_t *box = lv_obj_create(scr);         /* 纯红方块：x 100–299，y 200–299 */
    lv_obj_remove_style_all(box);
    lv_obj_set_pos(box, 100, 200);
    lv_obj_set_size(box, 200, 100);
    lv_obj_set_style_bg_color(box, lv_color_hex(0xFF0000), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);

    lv_obj_t *t = lv_label_create(scr);
    lv_obj_set_style_text_font(t, &lv_font_montserrat_48, 0);
    lv_label_set_text(t, "PISEN Next V3");
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 80);

    s_note = lv_label_create(scr);
    lv_obj_set_style_text_font(s_note, &lv_font_montserrat_28, 0);
    lv_label_set_text(s_note, "768 x 1024  RGB565");
    lv_obj_align(s_note, LV_ALIGN_TOP_MID, 0, 340);

    s_bar = lv_bar_create(scr);
    lv_obj_set_size(s_bar, 600, 40);
    lv_obj_align(s_bar, LV_ALIGN_TOP_MID, 0, 420);

    lv_obj_t *arc = lv_arc_create(scr);
    lv_obj_set_size(arc, 300, 300);
    lv_arc_set_value(arc, 70);
    lv_obj_align(arc, LV_ALIGN_TOP_MID, 0, 520);

    lv_obj_t *card = lv_button_create(scr);
    lv_obj_set_size(card, 400, 100);
    lv_obj_align(card, LV_ALIGN_BOTTOM_MID, 0, -40);      /* x 184–583，y 884–983 */
    lv_obj_add_event_cb(card, on_click, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ct = lv_label_create(card);
    lv_obj_set_style_text_font(ct, &lv_font_montserrat_28, 0);
    lv_label_set_text(ct, "OK");
    lv_obj_center(ct);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_bar);
    lv_anim_set_exec_cb(&a, bar_anim);
    lv_anim_set_values(&a, 0, 100);
    lv_anim_set_duration(&a, 1500);
    lv_anim_set_reverse_duration(&a, 1500);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

/* ---------- 从截图里取几个点 ---------- */
typedef struct { uint16_t x, y, got; } dot_t;
typedef struct { dot_t *d; int n; } dots_t;
static bool dots_cb(void *u, uint16_t y, const uint16_t *px, uint16_t n)
{
    dots_t *s = u;
    for (int i = 0; i < s->n; i++) if (s->d[i].y == y) s->d[i].got = px[s->d[i].x];
    return true;
}
static int dots(dot_t *d, int n) { dots_t s = { d, n }; return plat_display_shot(dots_cb, &s); }

/* ---------- 倒画面：每行是若干「重复次数减一、RGB565」的十六进制，和上一行一样就写 = ---------- */
typedef struct { uint16_t last[PLAT_DISPLAY_W]; uint32_t crc; char out[PLAT_DISPLAY_W * 6 + 1]; } dump_t;
static bool dump_cb(void *u, uint16_t y, const uint16_t *px, uint16_t n)
{
    dump_t *d = u;
    d->crc = esp_rom_crc32_le(d->crc, (const uint8_t *)px, n * 2);
    if (y && !memcmp(d->last, px, sizeof(d->last))) return puts("=") >= 0;
    memcpy(d->last, px, sizeof(d->last));
    char *o = d->out;
    for (int i = 0, k; i < n; i += k) {
        for (k = 1; i + k < n && k < 256 && px[i + k] == px[i]; k++) { }
        o += sprintf(o, "%02X%04X", k - 1, px[i]);
    }
    return puts(d->out) >= 0;
}
static void dump(void)
{
    dump_t *d = plat_psram(sizeof(*d));
    if (!d) return;
    printf("SHOT %d %d\n", PLAT_DISPLAY_W, PLAT_DISPLAY_H);
    int r = plat_display_shot(dump_cb, d);
    printf("SHOT END %d %08lX\n", r, (unsigned long)d->crc);
    plat_free(d);
}

static void stat(void)
{
    plat_display_stats_t s;
    plat_display_stats(&s);
    printf("画 %lu 帧，慢 %lu，%u 帧每秒，平均 %u ms，最长 %u ms；亮屏 %u ms，灭屏 %u ms，亮屏失败 %lu\n",
           (unsigned long)s.frames, (unsigned long)s.slow, s.fps, s.avg_ms, s.max_ms, s.on_ms, s.off_ms, (unsigned long)s.on_fail);
    printf("触摸：中断 %lu，帧 %lu，校验错 %lu，总线错 %lu，重来 %lu，补抬起 %lu\n", (unsigned long)s.touch.irq,
           (unsigned long)s.touch.frames, (unsigned long)s.touch.bad_sum, (unsigned long)s.touch.io_err,
           (unsigned long)s.touch.reinit, (unsigned long)s.touch.lost);
    printf("内部内存剩 %u，最大一块 %u；PSRAM 剩 %u\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    printf("栈最少剩：图形库 %u / %d，屏任务 %u / %d\n", uxTaskGetStackHighWaterMark(xTaskGetHandle("lvgl")), PLAT_T_LVGL_STACK,
           uxTaskGetStackHighWaterMark(xTaskGetHandle("disp")), PLAT_T_DISP_STACK);
}

static bool wait_state(pn_screen_t want, int ms)
{
    for (; ms > 0 && plat_display_now() != want; ms -= 10) sleep_ms(10);
    return plat_display_now() == want;
}

static void self_check(void)
{
    printf("屏：%s\n", plat_cap_get(PN_CAP_SCREEN) ? "有" : plat_display_why());
    plat_display_lock(-1);
    build_ui();
    void *m = lv_malloc(32);
    check(esp_ptr_external_ram(m), "图形库的内存在 PSRAM");
    lv_free(m);
    plat_display_unlock();

    for (int i = 0; i < 100 && frames() < 20; i++) sleep_ms(100);
    check(frames() >= 20, "画得出连续的帧");
    int worst = 0;
    for (int i = 0; i < 20; i++) {
        int64_t t = plat_now_ms();
        plat_display_lock(-1);
        int ms = (int)(plat_now_ms() - t);
        plat_display_unlock();
        if (ms > worst) worst = ms;
        sleep_ms(7);
    }
    printf("画面一直在动时，拿图形库的锁最久等 %d ms\n", worst);
    check(worst <= 50, "别的任务轮得到锁");
    dot_t a[] = { { 5, 5 }, { 100, 200 }, { 299, 299 }, { 99, 250 }, { 300, 250 }, { 200, 199 }, { 200, 300 } };
    check(dots(a, 7) == PN_OK && a[0].got == 0x1106, "背景色对（字节序没反）");
    check(a[1].got == 0xF800 && a[2].got == 0xF800, "红方块两个角在里面");
    check(a[3].got == 0x1106 && a[4].got == 0x1106 && a[5].got == 0x1106 && a[6].got == 0x1106, "红方块四边外一个点是背景（没错行错列）");
    check(plat_display_tap(384, 934, 384, 934, 50) == PN_OK && plat_display_tap(0, 0, 0, 0, 0) == PN_E_AGAIN, "假手指一次一下");
    sleep_ms(300);
    check(s_clicks == 1, "点得到按钮");

    plat_display_pattern(PLAT_PAT_FILL, 0x00FF00);
    sleep_ms(1000);
    dot_t b[] = { { 0, 0 }, { 767, 0 }, { 0, 1023 }, { 767, 1023 } };
    check(dots(b, 4) == PN_OK && b[0].got == 0x07E0 && b[1].got == 0x07E0 && b[2].got == 0x07E0 && b[3].got == 0x07E0, "纯色铺满四角");
    plat_display_pattern(PLAT_PAT_GRAD, 0);
    sleep_ms(1000);
    dot_t g[] = { { 0, 128 }, { 384, 128 }, { 767, 128 }, { 767, 384 }, { 767, 640 }, { 767, 900 } };
    check(dots(g, 6) == PN_OK && g[0].got < 0x1000 && g[1].got >> 11 >= 14 && g[1].got >> 11 <= 17 && g[2].got >> 11 >= 30
              && (g[3].got >> 5 & 63) >= 61 && (g[4].got & 31) >= 30 && g[5].got == 0xFFFF, "四条渐变的两头和中点");
    plat_display_pattern(PLAT_PAT_GRID, 0);
    sleep_ms(1000);
    dot_t c[] = { { 96, 96 }, { 64, 96 }, { 767, 1023 } };
    check(dots(c, 3) == PN_OK && c[0].got == 0 && c[1].got == 0x630C && c[2].got == 0x630C, "触摸网格");
    check(plat_display_grid_hits() == 0, "没人摸，一格都没亮");
    plat_display_tap(0, 32, 767, 32, 600);
    sleep_ms(900);
    check(plat_display_grid_hits() == 12, "横着划一行，正好亮 12 格");
    check(plat_display_pattern(PLAT_PAT_BARS, 0) == (plat_cap_get(PN_CAP_SCREEN) ? PN_OK : PN_E_UNSUPPORTED), "彩条：有屏才有");
    sleep_ms(300);
    plat_display_pattern(PLAT_PAT_NONE, 0);
    check(plat_display_grid_hits() == PN_E_STATE, "撤掉测试图");

    plat_display_screen(PN_SCR_OFF, 0);
    check(wait_state(PN_SCR_OFF, 3000), "灭得掉");
    uint32_t f = frames();
    plat_display_lock(-1);
    lv_label_set_text(s_note, "after wake");
    lv_obj_set_style_bg_color(lv_display_get_screen_active(plat_display_get()), lv_color_hex(0x402010), 0);
    plat_display_unlock();
    sleep_ms(1000);
    check(frames() == f, "灭着的时候一帧都不画，界面照样能改");
    plat_display_screen(PN_SCR_AOD, 5);
    check(wait_state(PN_SCR_AOD, 3000), "直接进常显");
    plat_display_screen(PN_SCR_ON, 80);
    check(wait_state(PN_SCR_ON, 3000), "回到亮");
    for (int i = 0; i < 50 && frames() < f + 5; i++) sleep_ms(100);
    dot_t d[] = { { 5, 5 } };
    check(dots(d, 1) == PN_OK && d[0].got == 0x4102, "灭着时改的内容亮屏后画出来了");
    for (int i = 0; i < 20; i++) plat_display_screen(i & 1 ? PN_SCR_ON : PN_SCR_OFF, 60);     /* 连着乱按 */
    sleep_ms(800);
    check(plat_display_now() == PN_SCR_ON, "连续开关，最后一次算数");
    plat_display_tap(384, 934, 384, 934, 1500);
    sleep_ms(100);
    plat_display_screen(PN_SCR_OFF, 0);
    check(wait_state(PN_SCR_OFF, 3000) && plat_display_tap(384, 934, 384, 934, 50) == PN_E_STATE, "灭着不让点");
    plat_display_screen(PN_SCR_ON, 60);
    wait_state(PN_SCR_ON, 3000);
    sleep_ms(1700);
    check(s_clicks == 1, "按着的时候灭屏，亮起来不补点击");
    plat_display_tap(384, 934, 384, 934, 50);
    sleep_ms(300);
    check(s_clicks == 2, "亮起来以后照常能点");
    check_power();
    sleep_ms(1500);
    stat();
}

static void run(char *s)
{
    char *arg = strpbrk(s, " \r\n");
    if (arg) *arg++ = 0; else arg = "";
    int v = atoi(arg);
#define IS(n) (!strcmp(s, n))
    if (IS("on")) plat_display_screen(PN_SCR_ON, v ? v : 80);
    else if (IS("dim")) plat_display_screen(PN_SCR_DIM, v ? v : 20);
    else if (IS("aod")) plat_display_screen(PN_SCR_AOD, v ? v : 5);
    else if (IS("off")) plat_display_screen(PN_SCR_OFF, 0);
    else if (IS("fill")) plat_display_pattern(PLAT_PAT_FILL, strtoul(arg, NULL, 16));
    else if (IS("grad")) plat_display_pattern(PLAT_PAT_GRAD, 0);
    else if (IS("grid")) plat_display_pattern(PLAT_PAT_GRID, 0);
    else if (IS("hits")) printf("%d / 192\n", plat_display_grid_hits());
    else if (IS("bars")) printf("%d\n", plat_display_pattern(PLAT_PAT_BARS, v));
    else if (IS("none")) plat_display_pattern(PLAT_PAT_NONE, 0);
    else if (IS("shot")) dump();
    else if (IS("stat")) stat();
    else if (IS("force")) printf("%d，重启生效\n", plat_display_force(v));
    else if (IS("tap")) {
        int p[5] = { 0, 0, -1, -1, 50 };
        sscanf(arg, "%d %d %d %d %d", p, p + 1, p + 2, p + 3, p + 4);
        printf("%d\n", plat_display_tap(p[0], p[1], p[2] < 0 ? p[0] : p[2], p[3] < 0 ? p[1] : p[3], p[4]));
    } else if (IS("touch")) {
        plat_touch_info_t t;
        int r = plat_display_touch_info(&t);
        if (r) printf("没有触摸 %d\n", r);
        else printf("芯片 %08lX 固件 %08lX 项目 %08lX 量程 %u×%u 节点 %u×%u\n", (unsigned long)t.chip, (unsigned long)t.fw,
                    (unsigned long)t.project, t.res_x, t.res_y, t.tx, t.rx);
    } else if (IS("raw")) {
        static uint16_t raw[192];
        int r = plat_display_touch_raw(raw, 192);
        printf("%d\n", r);
        for (int i = 0; i < 192 && !r; i++) printf("%5u%s", raw[i], i % 16 == 15 ? "\n" : " ");
    } else if (*s) puts("on|dim|aod [亮度] off / fill RRGGBB grad grid hits bars 0|1 none / shot stat touch raw tap x y [x2 y2 毫秒] force 0|1");
}

void app_main(void)
{
    board_early();
    if (nvs_flash_init() != ESP_OK) puts("NVS 打不开");
    plat_set_post(on_post, NULL);
    board_up();
    size_t in0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), ps0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    int64_t t0 = plat_now_ms();
    check(start() == ESP_OK, "起动");
    printf("起动 %d ms，用掉内部内存 %d 字节、PSRAM %d 字节\n", (int)(plat_now_ms() - t0),
           (int)(in0 - heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)), (int)(ps0 - heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
    self_check();
    dump();
    check_quiet();
    printf("自检完：%d 项不过\nCHECK END\n", s_bad);

    uart_driver_install(CONFIG_ESP_CONSOLE_UART_NUM, 512, 0, 0, NULL, 0);
    uart_vfs_dev_use_driver(CONFIG_ESP_CONSOLE_UART_NUM);
    uart_vfs_dev_port_set_rx_line_endings(CONFIG_ESP_CONSOLE_UART_NUM, ESP_LINE_ENDINGS_CR);
    puts("可以敲命令了，help 看列表");
    for (char line[64]; fgets(line, sizeof(line), stdin);) run(line);
}
