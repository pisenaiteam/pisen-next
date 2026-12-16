/*
 * disp_link.c —— MIPI DSI：片内 LDO、总线、命令通道、视频屏对象的建立和拆除。
 *
 * 只有确认装了屏才许进来：IDF 6.1 的 esp_lcd_new_dsi_bus() 在 PHY 没电时永远不返回，
 * 读屏寄存器没有超时，写命令永远返回成功（调研 08 §3.5）。所以这里先申请 LDO，也从不读屏。
 */
#include "disp_priv.h"
#include "esp_heap_caps.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_interface.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_ldo_regulator.h"
#include "hal/mipi_dsi_host_ll.h"
#include "esp_log.h"
#include "esp_lv_adapter.h"

static const char *TAG = "disp_link";
static esp_ldo_channel_handle_t s_ldo;
static esp_lcd_dsi_bus_handle_t s_bus;
static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_panel_handle_t s_panel;
static const void *s_front;
static esp_err_t (*s_draw)(esp_lcd_panel_t *, int, int, int, int, const void *);

/* 灭屏时帧缓冲跟着屏对象一起被释放。马上用同样大小的块占住原地，
 * 不然别的模块把这几块大的切碎了，下次就亮不起来 */
#define FB_MAX 3
static void *s_hold[FB_MAX];
static uint8_t s_fb_n;
static size_t s_fb_size;

static void hold(bool on)
{
    for (int i = 0; i < s_fb_n; i++) {
        if (!on) { heap_caps_free(s_hold[i]); s_hold[i] = NULL; }
        else if (!s_hold[i]) s_hold[i] = heap_caps_malloc(s_fb_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT | MALLOC_CAP_DMA);   /* 和驱动申请帧缓冲用的属性一样，才会落回原地 */
    }
}

/* 整帧切换都经过 draw_bitmap：切过去之前按这一帧的内容压亮度，再记下正在显示的是哪一块，给截图用。
 * 在图形库任务里、持有它的锁时被调；适配层已经把这一帧写回内存并作废了缓存，可以直接读 */
static esp_err_t draw(esp_lcd_panel_t *p, int x0, int y0, int x1, int y1, const void *px)
{
    disp_bright_frame(px);
    s_front = px;
    return s_draw(p, x0, y0, x1, y1, px);
}

bool disp_link_on(const panel_profile_t *p)
{
    esp_ldo_channel_config_t ldo = { .chan_id = 3, .voltage_mv = 2500 };        /* V3 网表：2V5_DPHY 接片内 LDO 通道 3 */
    esp_lcd_dsi_bus_config_t bus = { .bus_id = 0, .num_data_lanes = p->lanes, .lane_bit_rate_mbps = p->lane_mbps };
    esp_lcd_dbi_io_config_t io = { .virtual_channel = 0, .lcd_cmd_bits = 8, .lcd_param_bits = 8 };
    s_fb_n = esp_lv_adapter_get_required_frame_buffer_count(ESP_LV_ADAPTER_TEAR_AVOID_MODE_DEFAULT_MIPI_DSI, ESP_LV_ADAPTER_ROTATE_0);
    s_fb_size = (size_t)p->hres * p->vres * 2;
    esp_lcd_dpi_panel_config_t dpi = {
        .virtual_channel = 0, .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
        .dpi_clock_freq_mhz = (float)panel_pclk_khz(p) / 1000.0f,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .out_color_format = p->link_fmt == PANEL_FMT_RGB565 ? LCD_COLOR_FMT_RGB565 : LCD_COLOR_FMT_RGB888,
        .num_fbs = s_fb_n,
        .video_timing = {
            .h_size = p->hres, .v_size = p->vres,
            .hsync_pulse_width = p->hsa, .hsync_back_porch = p->hbp, .hsync_front_porch = p->hfp,
            .vsync_pulse_width = p->vsa, .vsync_back_porch = p->vbp, .vsync_front_porch = p->vfp,
        },
    };
    esp_err_t e = s_fb_n <= FB_MAX ? ESP_OK : ESP_ERR_INVALID_SIZE;
    if (e == ESP_OK) e = esp_ldo_acquire_channel(&ldo, &s_ldo);
    if (e == ESP_OK) e = esp_lcd_new_dsi_bus(&bus, &s_bus);
    if (e == ESP_OK) e = esp_lcd_new_panel_io_dbi(s_bus, &io, &s_io);
    if (e == ESP_OK) { hold(false); e = esp_lcd_new_panel_dpi(s_bus, &dpi, &s_panel); }
    if (e != ESP_OK) { ESP_LOGE(TAG, "DSI 没起来：%s", esp_err_to_name(e)); return false; }
    /* IDF 6.1 esp_lcd_new_panel_dpi defaults to burst. Configure host 0
     * after DPI setup and before the first video transfer. */
    if (p->nonburst_sync_pulses) {
        mipi_dsi_host_ll_dpi_set_video_burst_type(MIPI_DSI_LL_GET_HOST(0),
            MIPI_DSI_LL_VIDEO_NON_BURST_WITH_SYNC_PULSES);
    }
    s_draw = s_panel->draw_bitmap;
    s_panel->draw_bitmap = draw;
    return true;
}

void disp_link_off(bool keep_room)
{
    if (s_panel) { esp_lcd_panel_del(s_panel); s_panel = NULL; }
    if (s_io) { esp_lcd_panel_io_del(s_io); s_io = NULL; }
    if (s_bus) { esp_lcd_del_dsi_bus(s_bus); s_bus = NULL; }
    if (s_ldo) { esp_ldo_release_channel(s_ldo); s_ldo = NULL; }
    s_front = NULL;
    hold(keep_room);
}

bool disp_link_video(void) { return esp_lcd_panel_init(s_panel) == ESP_OK; }
bool disp_link_cmd(uint8_t cmd, const uint8_t *d, size_t n) { return s_io && esp_lcd_panel_io_tx_param(s_io, cmd, d, n) == ESP_OK; }

bool disp_link_seq(const panel_seq_t *s)
{
    for (uint16_t i = 0; i < s->n; i++) {
        if (!disp_link_cmd(s->cmds[i].cmd, s->cmds[i].data, s->cmds[i].n)) return false;
        if (s->cmds[i].wait_ms) disp_wait_us(s->cmds[i].wait_ms * 1000u);
    }
    return true;
}

bool disp_link_bars(int kind)
{
    return s_panel && esp_lcd_dpi_panel_set_pattern(s_panel, kind < 0 ? MIPI_DSI_PATTERN_NONE
                          : kind ? MIPI_DSI_PATTERN_BAR_HORIZONTAL : MIPI_DSI_PATTERN_BAR_VERTICAL) == ESP_OK;
}

esp_lcd_panel_handle_t disp_link_panel(void) { return s_panel; }
esp_lcd_panel_io_handle_t disp_link_io(void) { return s_io; }

const uint16_t *disp_link_front(void)
{
    if (s_panel && !s_front) {          /* 还没画过第一帧：驱动先送的是 0 号 */
        void *fb = NULL;
        esp_lcd_dpi_panel_get_frame_buffer(s_panel, 1, &fb);
        return fb;
    }
    return s_front;
}
