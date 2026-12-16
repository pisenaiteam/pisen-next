/* plat_sys.c —— pn_sys_port_t，外加按电量和亮灭屏定主频 */
#include "plat_sys.h"
#include "bsp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "sdkconfig.h"
#include "sys_sleep.h"

static const char *TAG = "sys";
static int (*s_scr_set)(pn_screen_t mode, uint8_t pct);
static pn_screen_t (*s_scr_now)(void);
static int (*s_usb_drive)(bool on);
static int (*s_usb_attached)(void);
static bool s_dark;

void plat_sys_bind_screen(int (*set)(pn_screen_t mode, uint8_t pct), pn_screen_t (*now)(void))
{
    s_scr_set = set;
    s_scr_now = now;
}

void plat_sys_bind_usb(int (*drive)(bool on), int (*attached)(void))
{
    s_usb_drive = drive;
    s_usb_attached = attached;
}

void plat_sys_bind_link(const plat_link_sleep_t *ops) { sys_sleep_link(ops); }

pn_screen_t sys_screen_now(void) { return s_scr_now ? s_scr_now() : PN_SCR_OFF; }
bool sys_usb_attached(void) { return s_usb_attached && s_usb_attached() > 0; }

/* 亮屏时固定主频，界面不抖；熄屏后空闲时降下来。电量低时两档都降，见 bl_batt.c */
static void set_clock(void)
{
    bl_caps_t c;
    bsp_caps_get(&c);
    const int max = c.cpu_mhz ? c.cpu_mhz : CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ;
    const esp_pm_config_t pm = { .max_freq_mhz = max, .min_freq_mhz = s_dark && CONFIG_PN_DARK_MHZ < max ? CONFIG_PN_DARK_MHZ : max };
    const esp_err_t e = esp_pm_configure(&pm);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "主频没改成：%s", esp_err_to_name(e));
    }
}

static void on_caps(void *u, const bl_caps_t *c)
{
    static uint16_t last;
    if (c->cpu_mhz != last) {
        last = c->cpu_mhz;
        set_clock();
    }
}

static int p_screen(void *ctx, pn_screen_t mode, uint8_t pct)
{
    if (s_dark != (mode == PN_SCR_OFF)) {
        s_dark = mode == PN_SCR_OFF;
        set_clock();
    }
    return s_scr_set ? s_scr_set(mode, pct) : PN_E_UNSUPPORTED;
}

static int  p_haptic(void *ctx, pn_haptic_t h) { return bsp_haptic(h); }
static int  p_led(void *ctx, pn_led_t led, pn_led_mode_t mode) { return bsp_led(led, mode); }
static bool p_key_down(void *ctx, pn_key_t k) { return bsp_key_down(k); }
static void p_shutdown(void *ctx, pn_off_why_t why) { bsp_power_off(why); }
static void p_reboot(void *ctx, const char *why) { bsp_reboot(why); }
static void p_allow_sleep(void *ctx, pn_sleep_t level, int64_t wake_at_ms) { sys_sleep_allow(level, wake_at_ms); }
static int  p_nfc_url(void *ctx, const char *url) { return bsp_nfc_url(url); }
static int  p_usb_drive(void *ctx, bool on) { return s_usb_drive ? s_usb_drive(on) : PN_E_UNSUPPORTED; }
static int  p_usb_attached(void *ctx) { return sys_usb_attached(); }
static int  p_shipped(void *ctx) { return bsp_set_shipped(true) == ESP_OK ? PN_OK : PN_E_IO; }
static uint32_t p_free_mem(void *ctx, bool internal)
{
    /* 片内只数能做 DMA 的：先用完的是它。另外三十几 KB 低功耗内存算进来，会在已经分不出来时还显示很宽裕 */
    return heap_caps_get_free_size(internal ? MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT : MALLOC_CAP_SPIRAM);
}

const pn_sys_port_t *plat_sys_port(void)
{
    static const pn_sys_port_t port = {
        .screen = p_screen, .haptic = p_haptic, .led = p_led, .key_down = p_key_down,
        .shutdown = p_shutdown, .reboot = p_reboot, .allow_sleep = p_allow_sleep, .nfc_url = p_nfc_url,
        .usb_drive = p_usb_drive, .usb_attached = p_usb_attached, .free_mem = p_free_mem,
        .shipped = p_shipped,
    };
    return &port;
}

esp_err_t plat_sys_init(void)
{
    set_clock();
    const esp_err_t e = bsp_caps_listen(on_caps, NULL);
    const esp_err_t s = sys_sleep_start();
    return e != ESP_OK ? e : s;
}
