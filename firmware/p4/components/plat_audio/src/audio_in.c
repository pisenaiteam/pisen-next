/* 收音：I2S0 带硬件 PDM 转 PCM，四颗麦一次全收。只有 I2S0 有这个硬件（调研 08 §3.7），别和功放对调。 */
#include "audio_int.h"
#include <string.h>
#include "driver/gpio.h"
#include "driver/i2s_pdm.h"
#include "esp_attr.h"
#include "esp_check.h"

#define SLOTS        4
#define BOOT_BLKS    3          /* 开时钟后前 30 ms 不要：麦启动最长 20 ms（麦规 p2；调研 08 §3.7） */
#define RECORD       1u         /* 借用没人用的第 0 位（PN_MIC_OFF）：自检在录原始数据 */

/* DMA 里四个槽依次是哪颗麦。IDF 的槽位枚举是「线 0 右、线 0 左、线 1 右、线 1 左」（hal/i2s_types.h），
 * L/R 接 VDD 的是右：也就是 MK2、MK1、MK4、MK3。推出来的，没上板验过；
 * 自检 mic.map 敲一遍对不上就改这里。 */
static const uint8_t SLOT_MIC[SLOTS] = { 1, 0, 3, 2 };

static i2s_chan_handle_t s_rx;
static TaskHandle_t s_task;
static pau_mic_t  s_mic;
static pau_pack_t s_pack;
static int16_t    s_dma[PAU_BLK * SLOTS], s_raw[PAU_BLK * PAU_NMIC], s_out[PAU_BLK];

static _Atomic uint32_t s_uses, s_ovf, s_lost, s_us_max;
static _Atomic int  s_level = -96;
static _Atomic bool s_recording, s_run, s_fresh;

static struct { int16_t *to; int left; SemaphoreHandle_t done; } s_rec;

static bool IRAM_ATTR on_ovf(i2s_chan_handle_t h, i2s_event_data_t *e, void *u)
{
    atomic_fetch_add_explicit(&s_ovf, 1, memory_order_relaxed);
    return false;
}

static uint32_t wanted(void) { return atomic_load(&s_uses) | (atomic_load(&s_recording) ? RECORD : 0); }

static void read_blk(void)
{
    size_t got = 0;
    if (i2s_channel_read(s_rx, s_dma, sizeof s_dma, &got, 100) != ESP_OK) memset(s_dma, 0, sizeof s_dma);
}

static void one(uint32_t mask)
{
    read_blk();
    const int64_t t0 = esp_timer_get_time();
    const uint32_t lost = atomic_exchange(&s_ovf, 0);
    for (int t = 0; t < PAU_BLK; t++)
        for (int k = 0; k < SLOTS; k++) s_raw[t * PAU_NMIC + SLOT_MIC[k]] = s_dma[t * SLOTS + k];

    if (lost) atomic_fetch_add(&s_lost, lost);

    if ((mask & RECORD) && s_rec.left) {
        const int n = s_rec.left < PAU_BLK ? s_rec.left : PAU_BLK;
        memcpy(s_rec.to, s_raw, (size_t)n * PAU_NMIC * sizeof(int16_t));
        s_rec.to += n * PAU_NMIC;
        s_rec.left -= n;
        if (s_rec.left == 0) xSemaphoreGive(s_rec.done);
    }
    const uint32_t uses = mask & ~RECORD;
    if (!uses) return;

    const int since = aud_out_since_ms();
    const uint8_t held = (uint8_t)((since < 0 ? PAU_HOLD_ASK : 0) | (since < AUD_TAIL_MS ? PAU_HOLD_LISTEN : 0));
    bool ready = false;
    for (uint32_t i = 0; i < lost; i++) ready |= pau_pack_push(&s_pack, NULL, held);
    pau_mic_run(&s_mic, s_raw, s_out, since < AUD_TAIL_MS);
    ready |= pau_pack_push(&s_pack, s_out, held);
    if (ready) aud_codec_kick();
    atomic_store(&s_level, (uses & ~(uint32_t)held) ? pau_mic_level(&s_mic) : -96);

    const bool ok = pau_mic_usable(&s_mic) != 0;
    if (ok != plat_cap_get(PN_CAP_MIC)) plat_cap(PN_CAP_MIC, ok);
    const uint32_t us = (uint32_t)(esp_timer_get_time() - t0);
    if (us > atomic_load(&s_us_max)) atomic_store(&s_us_max, us);
}

static void in_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        uint32_t mask = wanted(), uses = 0;
        if (!mask) continue;
        atomic_store(&s_run, true);
        ESP_ERROR_CHECK_WITHOUT_ABORT(i2s_channel_enable(s_rx));
        for (int i = 0; i < BOOT_BLKS; i++) read_blk();
        atomic_store(&s_ovf, 0);
        pau_mic_start(&s_mic);
        pau_pack_start(&s_pack);
        atomic_store(&s_fresh, true);
        if (mask & RECORD) aud_out_stim_go();
        for (; mask; mask = wanted()) {
            if (mask != uses) pau_mic_uses(&s_mic, uses = mask);
            one(mask);
        }
        i2s_channel_disable(s_rx);                                      /* 时钟一停四颗麦就进待机，没有单独的电源开关 */
        atomic_store(&s_level, -96);
        atomic_store(&s_run, false);
    }
}

esp_err_t aud_in_init(pau_fq_t *q)
{
    pau_mic_init(&s_mic);
    pau_pack_init(&s_pack, q);
    s_rec.done = xSemaphoreCreateBinary();

    /* 数据脚不许有上下拉，否则麦拉不动（麦规 p4 注 2）。不许用 gpio_reset_pin()，它会打开上拉 */
    const gpio_config_t io = { .pin_bit_mask = BIT64(BSP_P4_PDM_DATA0) | BIT64(BSP_P4_PDM_DATA1), .mode = GPIO_MODE_INPUT };
    ESP_RETURN_ON_ERROR(gpio_config(&io), AUD_TAG, "麦数据脚");

    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_desc_num = AUD_IN_DMA_N;
    cc.dma_frame_num = PAU_BLK * SLOTS / 2;                             /* 驱动按两槽算一帧，四槽就要写两倍 */
    ESP_RETURN_ON_ERROR(i2s_new_channel(&cc, NULL, &s_rx), AUD_TAG, "I2S0");

    i2s_pdm_rx_config_t pdm = {
        .clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(PAU_FS),
        .slot_cfg = I2S_PDM_RX_SLOT_PCM_FMT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = { .clk = BSP_P4_PDM_CLK, .dins = { BSP_P4_PDM_DATA0, BSP_P4_PDM_DATA1, GPIO_NUM_NC, GPIO_NUM_NC } },
    };
    /* 128 倍 = 2.048 MHz。默认的 64 倍只有 1.024 MHz，落在麦两个工作区中间，规格书不保证能用（调研 08 §3.7） */
    pdm.clk_cfg.dn_sample_mode = I2S_PDM_DSR_16S;
    pdm.slot_cfg.slot_mask = I2S_PDM_RX_LINE0_SLOT_RIGHT | I2S_PDM_RX_LINE0_SLOT_LEFT
                           | I2S_PDM_RX_LINE1_SLOT_RIGHT | I2S_PDM_RX_LINE1_SLOT_LEFT;
    pdm.slot_cfg.hp_en = false;                                         /* 高通在 pau_mic 里做，自检也要看到真实的直流 */
    ESP_RETURN_ON_ERROR(i2s_channel_init_pdm_rx_mode(s_rx, &pdm), AUD_TAG, "PDM");

    const i2s_event_callbacks_t cb = { .on_recv_q_ovf = on_ovf };
    ESP_RETURN_ON_ERROR(i2s_channel_register_event_callback(s_rx, &cb, NULL), AUD_TAG, "I2S0 回调");

    i2s_chan_info_t info;
    ESP_RETURN_ON_ERROR(i2s_channel_get_info(s_rx, &info), AUD_TAG, "I2S0 信息");
    if (info.bclk_hz != PAU_FS * 128 || info.total_dma_buf_size != AUD_IN_DMA_N * sizeof s_dma) {
        ESP_LOGE(AUD_TAG, "麦时钟 %u Hz、缓冲 %u 字节，不对", (unsigned)info.bclk_hz, (unsigned)info.total_dma_buf_size);
        return ESP_ERR_INVALID_STATE;
    }
    return xTaskCreatePinnedToCore(in_task, "aud_in", PLAT_T_AUDIO_IN_STACK, NULL, PLAT_T_AUDIO_IN_PRIO, &s_task, PLAT_T_AUDIO_IN_CORE)
           == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void aud_in_uses(uint32_t mask)
{
    atomic_store(&s_uses, mask);
    if (mask) xTaskNotifyGive(s_task);
}

bool aud_in_take_fresh(void) { return atomic_exchange(&s_fresh, false); }
int  aud_in_level(void) { return atomic_load(&s_level); }
bool aud_in_idle(void) { return !atomic_load(&s_run); }

bool aud_in_record(int16_t *raw4, int n, uint32_t wait_ms)
{
    s_rec.to = raw4;
    s_rec.left = n;
    xSemaphoreTake(s_rec.done, 0);
    atomic_store(&s_recording, true);
    xTaskNotifyGive(s_task);
    const bool ok = xSemaphoreTake(s_rec.done, pdMS_TO_TICKS(wait_ms)) == pdTRUE;
    atomic_store(&s_recording, false);
    while (!aud_in_idle() && !wanted()) vTaskDelay(1);                  /* 等它放手，raw4 才能还给调用方 */
    return ok;
}

void aud_in_stats(plat_audio_stats_t *s)
{
    s->in_lost = atomic_load(&s_lost);
    s->pkt_dropped = s_pack.dropped;
    s->in_us_max = atomic_load(&s_us_max);
    s->mic_ok = pau_mic_usable(&s_mic);
    s->mic_pick = s_mic.pick;
    s->gain_db = (int8_t)s_mic.gain_db;
}
