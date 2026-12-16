/* 放音：I2S1 标准格式 → MAX98357A。
 *
 * 开关机次序（功放规 p5、p16；调研 08 §3.8）：
 *   开：先让时钟和全 0 数据跑起来 → 拉高 AMP_SD → 过 7.5 ms 以上才有声音
 *   关：数据先渐降到 0 → 拉低 AMP_SD → 等 1 ms → 停时钟
 * 时钟在跑的时候 WS 绝不能先停，那会在喇叭上压出直流。BCLK 和 WS 由 i2s_channel_disable() 同时停，
 * 而且那时功放已经关了。 */
#include "audio_int.h"
#include <limits.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_rom_sys.h"

#define IDLE_BLKS   ((AUD_OUT_DMA_MS + AUD_TAIL_MS) / 10 + 1)           /* 最后一点声音响完再过 200 ms 才关功放（调研 05 §4.9） */
#define QUIET_BLKS  (AUD_OUT_DMA_N + 3)                                 /* 关机前、自检激励放完后：只要把缓冲冲干净 */

pau_player_t aud_player;
pau_spk_t    aud_spk;

static SemaphoreHandle_t s_mx;
static i2s_chan_handle_t s_tx;
static TaskHandle_t s_task;
static int16_t s_mono[PAU_OUT_BLK], s_lr[PAU_OUT_BLK * 2];

static _Atomic bool s_run, s_quiet, s_stim_on, s_stim_go, s_stim_ready;
static _Atomic uint32_t s_end;                  /* 喇叭里的话大约什么时候响完（ms）；0 = 没在说，也过了尾巴 */
static _Atomic uint32_t s_late, s_us_max;
static pau_stim_t s_stim;
static void (*_Atomic s_on_spk)(bool on);

void aud_out_lock(void) { xSemaphoreTake(s_mx, portMAX_DELAY); }
void aud_out_unlock(void) { xSemaphoreGive(s_mx); }

static bool IRAM_ATTR on_ovf(i2s_chan_handle_t h, i2s_event_data_t *e, void *u)
{
    atomic_fetch_add_explicit(&s_late, 1, memory_order_relaxed);
    return false;
}

static void amp(bool on)
{
    gpio_set_level(BSP_P4_AMP_SD, on);
    void (*fn)(bool) = atomic_load(&s_on_spk);
    if (fn) fn(on);
}

static void post(pn_ev_t *ev, bool *pend)
{
    for (;;) {
        if (*pend) {
            if (plat_post(ev) == PN_E_AGAIN) return;                    /* 核心的队列满了，下一块再来 */
            *pend = false;
        }
        aud_out_lock();
        *pend = pau_player_event(&aud_player, &ev->u.play.id, &ev->u.play.st);
        aud_out_unlock();
        if (!*pend) return;
        ev->type = PN_EV_PLAY;
        ev->t_ms = plat_now_ms();
    }
}

/* 一块 10 ms。返回还有没有活 */
static bool one(int *stim_i)
{
    static pn_ev_t ev;
    static bool pend;
    const int64_t t0 = esp_timer_get_time();
    bool busy;
    aud_out_lock();
    if (atomic_load(&s_stim_on)) {
        busy = true;
        if (atomic_load(&s_stim_go)) {
            pau_spk_stim(&aud_spk, &s_stim, *stim_i, s_lr);
            *stim_i += PAU_SPK_BLK;
        } else {
            memset(s_lr, 0, sizeof s_lr);
        }
    } else {
        const bool was = pau_player_speaking(&aud_player);              /* 取完最后一块它就算说完了，可那一块还没响 */
        pau_player_pull(&aud_player, s_mono, PAU_OUT_BLK);
        pau_spk_run(&aud_spk, s_mono, s_lr);
        if (was || pau_player_speaking(&aud_player)) atomic_store(&s_end, (uint32_t)plat_now_ms() + AUD_OUT_DMA_MS);
        busy = pau_player_busy(&aud_player) || pau_spk_toning(&aud_spk);
    }
    aud_out_unlock();
    post(&ev, &pend);
    if (busy) aud_codec_kick();                                         /* 缓冲腾出了 10 ms，可以再解一包 */
    const uint32_t us = (uint32_t)(esp_timer_get_time() - t0);
    if (us > atomic_load(&s_us_max)) atomic_store(&s_us_max, us);
    size_t put;
    i2s_channel_write(s_tx, s_lr, sizeof s_lr, &put, 100);
    return busy || pend;
}

static void out_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        aud_out_lock();
        const bool busy = pau_player_busy(&aud_player) || pau_spk_toning(&aud_spk) || atomic_load(&s_stim_on);
        aud_out_unlock();
        if (!busy || atomic_load(&s_quiet)) continue;

        atomic_store(&s_run, true);
        size_t n;
        memset(s_lr, 0, sizeof s_lr);
        for (int i = 0; i < AUD_OUT_DMA_N; i++) i2s_channel_preload_data(s_tx, s_lr, sizeof s_lr, &n);
        ESP_ERROR_CHECK_WITHOUT_ABORT(i2s_channel_enable(s_tx));
        esp_rom_delay_us(100);                                          /* 时钟先转起来（上百个 BCLK），功放看到稳定的时钟才开 */
        amp(true);                                                      /* 预装的 40 ms 全 0 正好盖过功放的启动时间 */
        int stim_i = 0;
        for (int idle = 0, blk = 0;; blk++) {
            if (blk == 2) atomic_store(&s_stim_ready, true);
            const bool quiet = atomic_load(&s_quiet);
            idle = one(&stim_i) && !quiet ? 0 : idle + 1;
            if (idle >= (quiet || stim_i ? QUIET_BLKS : IDLE_BLKS)) break;
        }
        amp(false);
        vTaskDelay(pdMS_TO_TICKS(2));                                   /* 至少过 1 ms 再停时钟 */
        i2s_channel_disable(s_tx);
        atomic_store(&s_stim_ready, false);
        atomic_store(&s_end, 0);
        atomic_store(&s_run, false);
    }
}

esp_err_t aud_out_init(void)
{
    s_mx = xSemaphoreCreateMutex();
    pau_spk_init(&aud_spk);
    pau_spk_volume(&aud_spk, 60);                                       /* 核心把设置读出来之前先用它 */

    gpio_set_level(BSP_P4_AMP_SD, 0);                                   /* 先定电平再切成输出，不出毛刺 */
    const gpio_config_t io = { .pin_bit_mask = BIT64(BSP_P4_AMP_SD), .mode = GPIO_MODE_OUTPUT };
    ESP_RETURN_ON_ERROR(gpio_config(&io), AUD_TAG, "功放脚");

    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    cc.dma_desc_num = AUD_OUT_DMA_N;
    cc.dma_frame_num = PAU_OUT_BLK;
    cc.auto_clear_after_cb = true;                                      /* 万一来不及，放的是静音，不是上一块重复 */
    ESP_RETURN_ON_ERROR(i2s_new_channel(&cc, &s_tx, NULL), AUD_TAG, "I2S1");
    const i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(PAU_OUT_FS),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = { .mclk = GPIO_NUM_NC, .bclk = BSP_P4_I2S_BCLK, .ws = BSP_P4_I2S_WS, .dout = BSP_P4_I2S_DOUT, .din = GPIO_NUM_NC },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &sc), AUD_TAG, "I2S1 格式");
    const i2s_event_callbacks_t cb = { .on_send_q_ovf = on_ovf };
    ESP_RETURN_ON_ERROR(i2s_channel_register_event_callback(s_tx, &cb, NULL), AUD_TAG, "I2S1 回调");

    return xTaskCreatePinnedToCore(out_task, "aud_out", PLAT_T_AUDIO_OUT_STACK, NULL, PLAT_T_AUDIO_OUT_PRIO, &s_task, PLAT_T_AUDIO_OUT_CORE)
           == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void aud_out_kick(void) { xTaskNotifyGive(s_task); }
bool aud_out_idle(void) { return !atomic_load(&s_run); }

int aud_out_since_ms(void)
{
    const uint32_t end = atomic_load(&s_end);
    return end ? (int32_t)((uint32_t)plat_now_ms() - end) : INT_MAX;
}

void aud_out_quiet(void)
{
    aud_out_lock();
    pau_spk_volume(&aud_spk, 0);                                        /* 10 ms 内收到 0 */
    aud_out_unlock();
    atomic_store(&s_quiet, true);
}

void aud_out_on_speaker(void (*fn)(bool on)) { atomic_store(&s_on_spk, fn); }

bool aud_out_stim(const pau_stim_t *st)
{
    if (!st) { atomic_store(&s_stim_on, false); return true; }
    s_stim = *st;
    atomic_store(&s_stim_go, false);
    atomic_store(&s_stim_on, true);
    aud_out_kick();
    for (int i = 0; i < 50 && !atomic_load(&s_stim_ready); i++) vTaskDelay(pdMS_TO_TICKS(5));
    return atomic_load(&s_stim_ready);
}

void aud_out_stim_go(void) { atomic_store(&s_stim_go, true); }

void aud_out_stats(plat_audio_stats_t *s)
{
    aud_out_lock();
    s->play_starved = aud_player.starves;
    s->play_lost = aud_player.lost;
    s->play_bad = aud_player.bad;
    aud_out_unlock();
    s->out_late = atomic_load(&s_late);
    s->out_us_max = atomic_load(&s_us_max);
}
