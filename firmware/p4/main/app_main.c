/*
 * app_main.c —— P4 的启动次序。平台组件和业务核心由主程装进来，各自该插在哪一步写在那一步上。
 * 次序不能换：早期引脚要最先；开机判定没过之前不许开屏、开无线、给录音盘上电。
 */
#include "bsp.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "plat_sys.h"
#include "esp_event.h"
#include "plat_audio.h"
#include "plat_display.h"
#include "plat_radio.h"
#include "plat_c6flash.h"
#include "plat_usb.h"
#include "plat_kv.h"
#include "plat_crypto.h"
#include "plat_store.h"
#include "plat_jobs.h"
#include "plat_http.h"
#include "plat_ota.h"

void pn_runtime_start(void);
static void on_caps(void *u, const bl_caps_t *caps) { plat_audio_set_ceiling(caps->vol_db); }
static void speaker(bool on) { bsp_load(BSP_LOAD_SPK, on); }
static const plat_link_sleep_t link_ops = {plat_radio_sleep, plat_radio_wake, plat_radio_deep_enter};
static const plat_radio_line_t usb_ops = {plat_usb_send, plat_usb_room, plat_usb_close};

static const char *TAG = "main";

static void nvs_start(void)
{
    esp_err_t e = nvs_flash_init();
    /* Keep the manufacturing record intact if the partition needs repair. */
    ESP_ERROR_CHECK_WITHOUT_ABORT(e);
}

static void hello(const bsp_boot_t *b)
{
    const esp_app_desc_t *d = esp_app_get_description();
    esp_chip_info_t c;
    esp_chip_info(&c);
    ESP_LOGI(TAG, "%s %s，P4 v%d.%d，启动原因 %d，上次结束 %d", d->project_name, d->version, c.revision / 100, c.revision % 100,
             b->why, b->last_end);
    ESP_LOGI(TAG, "电池 %d mV%s，%d ℃", b->bat_mv, b->ext ? "，插着电" : "", b->temp_c);
}

void app_main(void)
{
    /* 1. 会动作的脚全部回到「断」；读温度、外电、电池；电太低就在这里断电 */
    const bsp_boot_t *b = bsp_early_run();

    /* 2. 深睡中每小时醒来量一次电池的，到这里又睡回去 */
    plat_sys_early();

    /* 3. NVS：开机判定要看有没有出过厂 */
    nvs_start();

    /* 4. 开始判长按。关机后第一次上电、又出过厂的才判 */
    bsp_gate_start();

    /* 5. 等长按的这两秒做不费电的：键值、加密、片内闪存、工作线程、HTTP、升级。
     *    不许碰屏、C6、录音盘电源、喇叭、马达 */

    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_kv_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_crypto_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_store_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_jobs_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_http_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_ota_init());

    /* 6. 没按够的在这里断电 */
    bsp_gate_wait();

    /* 7. 键、灯、马达、电池、NFC */
    ESP_ERROR_CHECK_WITHOUT_ABORT(bsp_init());

    /* 8. 屏、声音、C6 链路、USB：各自 init，谁坏了都不拦着后面。然后把屏、USB、C6 链路登记给 plat_sys。
     *    第 5、8 步的接线代码在 docs/交接/bsp.md 第 1 节，原样编过、在仿真器里和真的 C6 固件跑过 */

    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_display_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_audio_init());

    plat_audio_on_speaker(speaker);
    bsp_caps_listen(on_caps, NULL);
    bsp_on_quiet(BSP_QUIET_AUDIO, plat_audio_quiet, NULL);
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_event_loop_create_default());
    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_radio_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_c6flash_init());
    plat_sys_bind_screen(plat_display_screen, plat_display_now);
    plat_sys_bind_link(&link_ops);
    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_usb_init());
    plat_radio_set_usb(&usb_ops);
    plat_sys_bind_usb(plat_usb_drive, plat_usb_attached);
    /* 9. 整机端口、主频、睡眠 */
    ESP_ERROR_CHECK_WITHOUT_ABORT(plat_sys_init());

    /* 10. 业务核心：拼 pn_port_t，起核心任务。先直接投 PN_EV_BOOT，再 plat_set_post()：C6 报到的事件早就攒着了，
     *     一接上就来，而开机事件必须是第一条。最后把 plat_cap_get() 的每一项补投一遍 PN_EV_CAP，前面报的都没送到。
     *     深睡是按键叫醒的（b->wake_pins 里有三颗键的脚），还要补一次 PN_IN_TOUCH，不然按了键屏不亮 */

    hello(b);
    pn_runtime_start();
}
