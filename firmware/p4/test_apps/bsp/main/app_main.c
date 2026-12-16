/*
 * 首板点亮：把 bsp 管的外设一样一样点过去。屏、声音、录音盘各有自己的测试工程。
 * 接线：USB-C 插电脑开串口，或者 TP103（发）、TP104（收）接 115200 的串口线。
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "plat_common.h"
#include "t.h"

/* bsp 往核心投的事件，这里没有核心，直接打出来 */
static int on_event(void *u, const pn_ev_t *e)
{
    static const char *const key[PN_KEY_COUNT] = { [PN_KEY_LEFT] = "左键", [PN_KEY_RIGHT] = "右键", [PN_KEY_AI] = "AI 键" };
    switch (e->type) {
    case PN_EV_KEY:
        out("  事件：%s%s，%lld ms\n", key[e->u.key.key], e->u.key.down ? "按下" : "松开", (long long)e->t_ms);
        break;
    case PN_EV_BATT:
        out("  事件：电量 %d%%，%d mV，%d ℃%s\n", e->u.batt.pct, e->u.batt.mv, e->u.batt.temp_c, e->u.batt.ext ? "，插着电" : "");
        break;
    case PN_EV_THERMAL:
        out("  事件：%s\n", e->u.n ? "过热" : "不热了");
        break;
    default:
        break;
    }
    return PN_OK;
}

void app_main(void)
{
    bsp_early_run();
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_flash_init());
    bsp_gate_start();
    bsp_gate_wait();
    io_start();
    plat_set_post(on_event, NULL);
    ESP_ERROR_CHECK_WITHOUT_ABORT(bsp_init());
    boot_show();
    menu_show();
    for (;;) {
        const int c = in_key(200);
        if (io_opened()) {
            boot_show();
            menu_show();
        }
        if (c > ' ') {
            menu_run((char)c);
            out("> ");
        }
    }
}
