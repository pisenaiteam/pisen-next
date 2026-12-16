#include "power.h"

#include "driver/gpio.h"
#include "eh_cp.h"
#include "eh_cp_feat_host_ps_apis.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_private/wifi.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "bsp_pins_c6_gen.h"

#define PIN_WAKE_HOST   BSP_C6_C6_WAKE_HOST
#define PIN_BOOT_WAKE   BSP_C6_C6_BOOT_WAKE

/* 这三个数没有实测依据，待实机调 */
#define ACK_DRAIN_MS    200     /* 回过 SLEEP_ACK 再等这么久才许轻睡，让 P4 来得及把它读走 */
#define P4_WAKING_MS    3000    /* P4 正在醒（它拉过 GPIO9，或者是我们叫的），最多醒着等它这么久说 WAKE_ACK */
#define CALL_RETRY_MS   10000   /* 深睡的 P4 没叫醒，隔多久再叫 */
#define CALL_TIMEOUT_MS 5000    /* 一次叫醒最多等多久；esp_hosted 自己封顶 8 秒 */

#define WHY_BOOT_PIN    1u
#define WHY_CALL        2u

static const char *TAG = "power";
static TaskHandle_t s_task;
static esp_pm_lock_handle_t s_no_sleep;
static esp_timer_handle_t s_timer;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static bool s_held;
static volatile bool s_asleep, s_calling;       /* P4 睡着了；正要叫醒深睡的 P4 */
static void (*s_failed_cb)(void);
static eh_cp_traffic_cb_t s_wifi_to_host;

/* ---------------- 引脚 ---------------- */

/* 放在构造函数里：要赶在 esp_hosted 的任务之前，且 C6_WAKE_HOST 越早定成低越好 */
static __attribute__((constructor)) void pins_early(void)
{
    gpio_set_level(PIN_WAKE_HOST, 0);
    const gpio_config_t wake = { .pin_bit_mask = 1ULL << PIN_WAKE_HOST, .mode = GPIO_MODE_OUTPUT };
    gpio_config(&wake);

    /* 空脚悬空会漏电：关上拉（GPIO13 连 USB 上拉一起关），再输出低 */
    for (int pin = 0; pin < GPIO_NUM_MAX; pin++) {
        if (BSP_C6_SPARE_MASK & (1ULL << pin)) {
            gpio_set_level(pin, 0);
        }
    }
    const gpio_config_t spare = { .pin_bit_mask = BSP_C6_SPARE_MASK, .mode = GPIO_MODE_OUTPUT };
    gpio_config(&spare);
}

/* ---------------- 轻睡许可 ---------------- */

static void hold(bool on)
{
    portENTER_CRITICAL(&s_mux);
    if (on != s_held) {         /* 电源锁是计数的，多占一次就再也睡不了 */
        s_held = on;
        if (on) {
            esp_pm_lock_acquire(s_no_sleep);
        } else {
            esp_pm_lock_release(s_no_sleep);
        }
    }
    portEXIT_CRITICAL(&s_mux);
}

static void on_timer(void *arg)
{
    if (s_asleep) {
        hold(false);
    }
}

static void hold_for(unsigned ms)
{
    hold(true);
    esp_timer_stop(s_timer);
    esp_timer_start_once(s_timer, (uint64_t)ms * 1000);
}

void power_p4_awake(void)
{
    s_asleep = false;
    s_calling = false;
    gpio_set_level(PIN_WAKE_HOST, 0);
    hold(true);
}

void power_p4_asleep(bool deep)
{
    s_asleep = true;
    if (deep) {
        esp_timer_stop(s_timer);        /* 之前留着没到点的不算数，要等 esp_hosted 把 SDIO 拆完，见 on_bus_down() */
    } else {
        hold_for(ACK_DRAIN_MS);
    }
}

/* esp_hosted 的回调：P4 深睡，总线拆好了 / 总线正在装回来（每次唤醒可能来两次） */
static void on_bus_down(void)
{
    if (s_calling) {
        xTaskNotify(s_task, WHY_CALL, eSetBits);
    } else {
        hold(false);
    }
}

static void on_bus_up(void)
{
    hold(true);
}

/* ---------------- 互相叫醒 ---------------- */

void power_call_p4(bool deep)
{
    hold(true);
    /* 深睡时也先拉高：如果 P4 回完 ACK 还没真睡下去，它会看到这根线是高的 */
    gpio_set_level(PIN_WAKE_HOST, 1);
    if (deep) {
        s_calling = true;
        xTaskNotify(s_task, WHY_CALL, eSetBits);
    } else {
        /* 它被这根线叫醒后直接发 WAKE_ACK，不会再拉 GPIO9，我们睡过去就收不到了。线一直保持高 */
        hold_for(P4_WAKING_MS);
    }
}

static void on_boot_pin(void *arg)
{
    BaseType_t woken = pdFALSE;
    gpio_intr_disable(PIN_BOOT_WAKE);       /* 电平触发，等线回高再开 */
    xTaskNotifyFromISR(s_task, WHY_BOOT_PIN, eSetBits, &woken);
    portYIELD_FROM_ISR(woken);
}

static void wake_task(void *arg)
{
    bool failed = false;                    /* 深睡的 P4 没叫醒，等隔够了再告诉 rl */
    for (;;) {
        uint32_t why = 0;
        xTaskNotifyWait(0, UINT32_MAX, &why, failed ? pdMS_TO_TICKS(CALL_RETRY_MS) : portMAX_DELAY);
        if (why == 0) {
            failed = false;
            s_failed_cb();
            continue;
        }
        if (eh_cp_feat_host_ps_is_host_power_saving()) {
            /* 返回 1 才是成功，头文件里写反了（esp_hosted 3.1.0 eh_cp_feat_host_ps_internal.c） */
            if (eh_cp_feat_host_ps_wakeup_host(CALL_TIMEOUT_MS) != 1) {
                ESP_LOGW(TAG, "P4 没叫醒");
                hold(false);
                if (s_calling) {
                    s_calling = false;
                    failed = true;
                }
            }
        } else if (why & WHY_BOOT_PIN) {
            hold_for(P4_WAKING_MS);
        }
        if (why & WHY_BOOT_PIN) {
            while (gpio_get_level(PIN_BOOT_WAKE) == 0) {
                vTaskDelay(pdMS_TO_TICKS(5));
            }
            gpio_intr_enable(PIN_BOOT_WAKE);
        }
    }
}

/* ---------------- Wi-Fi ---------------- */

/* P4 睡着时，空口收到的包不往 SDIO 塞：esp_hosted 只认深睡，轻睡时没人读，队列满了会把 Wi-Fi 任务卡住。
 *
 * 这一道要插在网络分流的下面，只挡给 P4 的那一路——C6 自己还要应答 ARP、续租地址。分流初始化时会把当时的
 * 「发给主机」函数记下来，之后再换就晚了，所以用链接器的 --wrap 在 esp_hosted 第一次登记它的时候接上。 */
esp_err_t __real_eh_cp_set_traffic_tx_cb(eh_if_type_t if_type, eh_cp_traffic_cb_t cb);

static esp_err_t wifi_to_host(void *buf, uint16_t len, void *eb)
{
    if (!s_asleep) {
        return s_wifi_to_host(buf, len, eb);
    }
    if (eb) {
        esp_wifi_internal_free_rx_buffer(eb);
    } else {
        free(buf);
    }
    return ESP_OK;
}

esp_err_t __wrap_eh_cp_set_traffic_tx_cb(eh_if_type_t if_type, eh_cp_traffic_cb_t cb)
{
    if (if_type == ESP_STA_IF && s_wifi_to_host == NULL) {
        s_wifi_to_host = cb;
        cb = wifi_to_host;
    }
    return __real_eh_cp_set_traffic_tx_cb(if_type, cb);
}

/* 发射不超过 18.5 dBm、不用 11b（docs/调研/08 §3.16，09 的 FW-WIFI-TX），免得 SYS 过载，所以没设上要报出来。
 *
 * 11b 只能在 init 之后、start 之前关（esp_wifi.h；用 esp_wifi_set_protocol() 去掉它会报参数不对）。
 * 这两步都是 esp_hosted 替 P4 做的，中间没有地方插，只好包住 start。 */
esp_err_t __real_esp_wifi_start(void);

esp_err_t __wrap_esp_wifi_start(void)
{
    int8_t power;
    /* P4 睡醒后会对着开着的射频再 start 一次，那时都还有效，再设反而报错 */
    const bool off = esp_wifi_get_max_tx_power(&power) == ESP_ERR_WIFI_NOT_STARTED;
    if (off) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_config_11b_rate(WIFI_IF_STA, true));
    }
    const esp_err_t e = __real_esp_wifi_start();
    if (off && e == ESP_OK) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_max_tx_power(74));       /* 单位 0.25 dBm */
    }
    return e;
}

/* ---------------- 启动 ---------------- */

void power_on_call_failed(void (*cb)(void))
{
    s_failed_cb = cb;
}

void power_init(void)
{
    ESP_ERROR_CHECK(esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "p4_awake", &s_no_sleep));
    hold(true);
    const esp_timer_create_args_t t = { .callback = on_timer, .name = "p4_drain" };
    ESP_ERROR_CHECK(esp_timer_create(&t, &s_timer));
    ESP_ERROR_CHECK(xTaskCreate(wake_task, "wake", 3072, NULL, 20, &s_task) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);

    /* IDF 默认在轻睡时把所有脚切成悬空，叫醒线必须保持电平。它是在构造函数之后才这么设的
     * （sleep_gpio.c 的 esp_sleep_startup_init），所以不能和 pins_early() 放在一起 */
    ESP_ERROR_CHECK(gpio_sleep_sel_dis(PIN_WAKE_HOST));

    const gpio_config_t io = { .pin_bit_mask = 1ULL << PIN_BOOT_WAKE, .mode = GPIO_MODE_INPUT };
    ESP_ERROR_CHECK(gpio_config(&io));
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_BOOT_WAKE, on_boot_pin, NULL));
    ESP_ERROR_CHECK(gpio_wakeup_enable(PIN_BOOT_WAKE, GPIO_INTR_LOW_LEVEL));
    ESP_ERROR_CHECK(esp_sleep_enable_gpio_wakeup());
    ESP_ERROR_CHECK(gpio_intr_enable(PIN_BOOT_WAKE));

    const esp_pm_config_t pm = { .max_freq_mhz = 160, .min_freq_mhz = 40, .light_sleep_enable = true };
    ESP_ERROR_CHECK(esp_pm_configure(&pm));

    esp_log_level_set("ehcp_nw_split", ESP_LOG_ERROR);      /* P4 深睡时它每丢一个包就打一行 */
    const host_power_save_callbacks_t cbs = {
        .host_power_save_on_ready_cb = on_bus_down,
        .host_power_save_off_prepare_cb = on_bus_up,
    };
    ESP_ERROR_CHECK(eh_cp_feat_host_ps_set_callbacks(&cbs));
}
