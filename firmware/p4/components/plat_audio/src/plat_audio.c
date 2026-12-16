#include "audio_int.h"
#include <string.h>

#define PK_BYTES    32768       /* 收到还没解的包，约 11 s。AI 回复来得比放得快，多存一点好早点断开网络 */
#define PCM_MS      240         /* 解好没放的声音：要装得下最长的一包 120 ms，再留一倍 */

static pau_frame_t *s_frames;
static pau_fq_t  s_fq;
static pau_fan_t s_fan;
static SemaphoreHandle_t s_fan_mx, s_ready;
static TaskHandle_t s_task;
static uint8_t  *s_pkt, *s_in;
static int16_t  *s_pcm;
static aud_time_t s_enc, s_dec;
static bool s_codec_ok, s_in_ok, s_out_ok;
static _Atomic bool s_quiet;

static void fan_lock(void) { xSemaphoreTake(s_fan_mx, portMAX_DELAY); }
static void fan_unlock(void) { xSemaphoreGive(s_fan_mx); }

/* ---------- 编解码任务 ---------- */

void aud_codec_kick(void) { xTaskNotifyGive(s_task); }

static bool encode_one(void)
{
    const pau_frame_t *f = pau_fq_peek(&s_fq);
    if (!f) return false;
    if (aud_in_take_fresh()) aud_encode_reset();                        /* 新开的麦从干净的状态编起，第一个字才不发糊 */
    fan_lock();
    const bool need = pau_fan_need(&s_fan, f);
    fan_unlock();
    int n = 0;
    if (need) {
        const int64_t t0 = esp_timer_get_time();
        n = aud_encode(f->pcm, s_pkt);
        aud_time_add(&s_enc, t0);
    }
    fan_lock();
    pau_fan_send(&s_fan, f, s_pkt, n);
    fan_unlock();
    pau_fq_pop(&s_fq);
    return true;
}

static bool decode_one(void)
{
    static uint32_t last;
    uint32_t gen;
    aud_out_lock();
    const int n = pau_player_take(&aud_player, s_in, &gen);
    aud_out_unlock();
    if (n < 0) return false;
    if (gen != last) { last = gen; aud_decode_reset(); }
    const int64_t t0 = esp_timer_get_time();
    const int m = aud_decode(s_in, n, s_pcm);
    aud_time_add(&s_dec, t0);
    aud_out_lock();
    pau_player_put(&aud_player, gen, s_pcm, m);
    aud_out_unlock();
    return true;
}

static bool codec_start(void)
{
    if (aud_codec_open() != ESP_OK) return false;
    s_pkt = plat_internal((size_t)aud_pkt_cap());
    if (!s_pkt) return false;
    int n = 0;
    for (int i = 0; i < 3; i++) n = aud_encode(s_pcm, s_pkt);           /* s_pcm 现在全是 0。头一包带着起头的状态，取第三包 */
    if (n <= 0 || n > (int)sizeof s_fan.sil) return false;
    memcpy(s_fan.sil, s_pkt, (size_t)n);
    s_fan.sil_n = (uint16_t)n;
    return true;
}

static void codec_task(void *arg)
{
    s_codec_ok = codec_start();
    xSemaphoreGive(s_ready);
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        while (encode_one() || decode_one()) { }                        /* 收音先编：它晚了会丢，放音有 240 ms 存货 */
    }
}

/* ---------- 端口 ---------- */

static int mic_open(void *ctx, pn_mic_use_t use, pn_opus_sink_t sink, void *u)
{
    if (!s_in_ok) return PN_E_UNSUPPORTED;
    if (atomic_load(&s_quiet)) return PN_E_STATE;
    fan_lock();
    const int r = pau_fan_open(&s_fan, use, sink, u);
    aud_in_uses(pau_fan_mask(&s_fan));
    fan_unlock();
    return r;
}

static int mic_close(void *ctx, pn_mic_use_t use)
{
    if (!s_in_ok) return PN_E_UNSUPPORTED;
    if (use < PN_MIC_REC || use > PN_MIC_LISTEN) return PN_E_ARG;
    fan_lock();
    pau_fan_close(&s_fan, use);
    aud_in_uses(pau_fan_mask(&s_fan));
    fan_unlock();
    return PN_OK;
}

static int mic_level(void *ctx) { return aud_in_level(); }

static int play_open(void *ctx, uint8_t id)
{
    if (!s_out_ok) return PN_E_UNSUPPORTED;
    if (atomic_load(&s_quiet)) return PN_E_STATE;
    aud_out_lock();
    pau_player_open(&aud_player, id);
    aud_out_unlock();
    aud_out_kick();
    return PN_OK;
}

static int play_feed(void *ctx, uint8_t id, const uint8_t *pkt, uint16_t n)
{
    if (!s_out_ok) return PN_E_UNSUPPORTED;
    aud_out_lock();
    const int r = pau_player_feed(&aud_player, id, pkt, n);
    aud_out_unlock();
    if (r == PN_OK) aud_codec_kick();
    return r;
}

static int play_eof(void *ctx, uint8_t id)
{
    if (!s_out_ok) return PN_E_UNSUPPORTED;
    aud_out_lock();
    const int r = pau_player_eof(&aud_player, id);
    aud_out_unlock();
    return r;
}

static int play_stop(void *ctx)
{
    if (!s_out_ok) return PN_E_UNSUPPORTED;
    aud_out_lock();
    pau_player_stop(&aud_player);
    aud_out_unlock();
    return PN_OK;
}

static int play_buffered_ms(void *ctx)
{
    if (!s_out_ok) return 0;
    aud_out_lock();
    const int ms = pau_player_buffered_ms(&aud_player);
    aud_out_unlock();
    return ms;
}

static int volume(void *ctx, uint8_t pct)
{
    if (!s_out_ok) return PN_E_UNSUPPORTED;
    aud_out_lock();
    pau_spk_volume(&aud_spk, pct);
    aud_out_unlock();
    return PN_OK;
}

static int tone(void *ctx, uint16_t hz, uint16_t ms)
{
    if (!s_out_ok) return PN_E_UNSUPPORTED;
    if (atomic_load(&s_quiet)) return PN_E_STATE;
    aud_out_lock();
    const bool ok = pau_spk_tone(&aud_spk, hz, ms);
    aud_out_unlock();
    aud_out_kick();
    return ok ? PN_OK : PN_E_AGAIN;
}

const pn_audio_port_t *plat_audio_port(void)
{
    static const pn_audio_port_t P = {
        .mic_open = mic_open, .mic_close = mic_close, .mic_level = mic_level,
        .play_open = play_open, .play_feed = play_feed, .play_eof = play_eof, .play_stop = play_stop,
        .play_buffered_ms = play_buffered_ms, .volume = volume, .tone = tone,
    };
    return &P;
}

/* ---------- 其余接口 ---------- */

int plat_audio_mic_held(pn_mic_use_t use)
{
    if (!s_out_ok || (use != PN_MIC_ASK && use != PN_MIC_LISTEN)) return 0;
    const int tail = use == PN_MIC_LISTEN ? AUD_TAIL_MS : 0;
    aud_out_lock();
    const bool on = pau_player_speaking(&aud_player);
    const int ms = pau_player_buffered_ms(&aud_player);
    aud_out_unlock();
    if (on) return ms + AUD_OUT_DMA_MS + tail;
    const int since = aud_out_since_ms();
    return since < tail ? tail - since : 0;
}

void plat_audio_set_ceiling(int db)
{
    aud_out_lock();
    pau_spk_ceil(&aud_spk, (float)db);
    aud_out_unlock();
}

void plat_audio_on_speaker(void (*fn)(bool on)) { aud_out_on_speaker(fn); }

static bool wait_idle(int ms)
{
    for (; ms > 0 && !(aud_in_idle() && aud_out_idle()); ms -= 5) vTaskDelay(pdMS_TO_TICKS(5));
    return aud_in_idle() && aud_out_idle();
}

void plat_audio_quiet(void *unused)
{
    atomic_store(&s_quiet, true);
    fan_lock();
    for (int u = PN_MIC_REC; u <= PN_MIC_LISTEN; u++) pau_fan_close(&s_fan, (pn_mic_use_t)u);
    aud_in_uses(0);
    fan_unlock();
    aud_out_quiet();
    if (!wait_idle(200)) ESP_LOGW(AUD_TAG, "声音没能按时收掉");
}

void plat_audio_stats(plat_audio_stats_t *out)
{
    memset(out, 0, sizeof *out);
    aud_in_stats(out);
    aud_out_stats(out);
    out->enc_n = s_enc.n;
    out->enc_us_max = s_enc.max;
    out->enc_us_avg = s_enc.n ? (uint32_t)(s_enc.sum / s_enc.n) : 0;
    out->dec_n = s_dec.n;
    out->dec_us_max = s_dec.max;
    out->dec_us_avg = s_dec.n ? (uint32_t)(s_dec.sum / s_dec.n) : 0;
}

int plat_audio_diag_capture(const pau_stim_t *stim, uint32_t ms, int16_t *raw4)
{
    if (!s_in_ok || (stim && !s_out_ok)) return PN_E_UNSUPPORTED;
    if (stim) {
        aud_out_lock();
        const bool loud = stim->dbfs > aud_spk.ceil_db;
        aud_out_unlock();
        if (loud) return PN_E_STATE;
    }
    if (!wait_idle(300)) return PN_E_AGAIN;                             /* 上一声的功放收尾要 250 ms，等它一下 */
    bool ok = !stim || aud_out_stim(stim);
    if (ok) ok = aud_in_record(raw4, (int)ms * (PAU_FS / 1000), ms + 500);
    if (stim) aud_out_stim(NULL);
    return ok ? PN_OK : PN_E_TIMEOUT;
}

esp_err_t plat_audio_init(void)
{
    s_fan_mx = xSemaphoreCreateMutex();
    s_ready = xSemaphoreCreateBinary();
    const esp_err_t in = aud_in_init(&s_fq), out = aud_out_init();      /* 锁在这里建，所以编解码起不来也要先调 */

    uint8_t *pk = plat_psram(PK_BYTES);
    int16_t *pcm = plat_psram(PCM_MS * PAU_OUT_MS * sizeof *pcm);
    s_frames = plat_psram(AUD_FRAMES * sizeof *s_frames);
    s_pcm = plat_psram(PAU_DEC_MAX * sizeof *s_pcm);
    s_in = plat_psram(PAU_PKT_IN_MAX);
    if (pk && pcm && s_frames && s_pcm && s_in) {
        pau_fq_init(&s_fq, s_frames, AUD_FRAMES);
        pau_player_init(&aud_player, pk, PK_BYTES, pcm, PCM_MS * PAU_OUT_MS);
        if (xTaskCreatePinnedToCoreWithCaps(codec_task, "aud_opus", PLAT_T_OPUS_STACK, NULL, PLAT_T_OPUS_PRIO, &s_task,
                                            PLAT_T_OPUS_CORE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
            xSemaphoreTake(s_ready, portMAX_DELAY);
        }
    }
    s_in_ok = s_codec_ok && in == ESP_OK;
    s_out_ok = s_codec_ok && out == ESP_OK;
    plat_cap(PN_CAP_MIC, s_in_ok);
    plat_cap(PN_CAP_SPK, s_out_ok);
    ESP_LOGI(AUD_TAG, "麦 %s，喇叭 %s，编解码 %s", s_in_ok ? "好" : "不可用", s_out_ok ? "好" : "不可用", s_codec_ok ? "好" : "起不来");
    return ESP_OK;
}
