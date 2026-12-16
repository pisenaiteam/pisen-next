/* bsp_keys.c —— 三颗键：边沿中断叫醒任务，任务每 5 ms 采一次直到稳定，再回去等下一次边沿。 */
#include "bsp_int.h"
#include "bl_keys.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "plat_common.h"

static const char *TAG = "bsp.keys";
static const uint8_t k_pin[PN_KEY_COUNT] = {
    [PN_KEY_LEFT] = BSP_P4_KEY_L_N, [PN_KEY_RIGHT] = BSP_P4_KEY_R_N, [PN_KEY_AI] = BSP_P4_KEY_AI_N,
};
static TaskHandle_t s_task;
static bl_keys_t s_keys;

uint8_t bsp_keys_raw(void)
{
    uint8_t m = 0;
    for (int i = 0; i < PN_KEY_COUNT; i++) {
        m |= (uint8_t)((gpio_get_level(k_pin[i]) == 0) << i);
    }
    return m;
}

bool bsp_key_down(pn_key_t k) { return bl_keys_down(&s_keys, k); }

void bsp_keys_kick(void)
{
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

static void IRAM_ATTR on_edge(void *arg)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_task, &woken);
    portYIELD_FROM_ISR(woken);
}

static void post(const bl_key_ev_t *k)
{
    pn_ev_t ev = { .type = PN_EV_KEY, .t_ms = k->t_ms };
    ev.u.key.key = k->key;
    ev.u.key.down = k->down;
    /* 队列满了就等一等再投：丢一次「松开」，核心会以为键一直按着。时刻已经记在事件里，晚一点到不影响长短按 */
    for (int i = 0; i < 40 && plat_post(&ev) == PN_E_AGAIN; i++) {
        vTaskDelay(pdMS_TO_TICKS(BL_KEY_SAMPLE_MS));
    }
}

static void keys_task(void *arg)
{
    for (;;) {
        uint8_t m;
        do {
            bl_key_ev_t ev[PN_KEY_COUNT];
            m = bsp_keys_raw();
            const int n = bl_keys_step(&s_keys, m, plat_now_ms(), ev);
            for (int i = 0; i < n; i++) {
                post(&ev[i]);
            }
            vTaskDelay(pdMS_TO_TICKS(BL_KEY_SAMPLE_MS));
        } while (!bl_keys_settled(&s_keys, m));
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

esp_err_t bsp_keys_start(void)
{
    bl_keys_init(&s_keys);
    const gpio_config_t c = {
        .pin_bit_mask = BIT64(BSP_P4_KEY_L_N) | BIT64(BSP_P4_KEY_R_N) | BIT64(BSP_P4_KEY_AI_N),
        .mode = GPIO_MODE_INPUT, .intr_type = GPIO_INTR_ANYEDGE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&c), TAG, "配脚");
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(keys_task, "keys", PLAT_T_KEYS_STACK, NULL, PLAT_T_KEYS_PRIO, &s_task,
                                                PLAT_T_KEYS_CORE) == pdPASS, ESP_ERR_NO_MEM, TAG, "建任务");
    for (int i = 0; i < PN_KEY_COUNT; i++) {
        ESP_RETURN_ON_ERROR(gpio_isr_handler_add(k_pin[i], on_edge, NULL), TAG, "挂中断");
    }
    return ESP_OK;
}
