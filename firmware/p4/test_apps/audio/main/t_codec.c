/* 编解码单独跑：速度、包长、各种帧长能不能解成 48 kHz、丢包补偿给多少点 */
#include <math.h>
#include <string.h>
#include "esp_opus_dec.h"
#include "esp_opus_enc.h"
#include "esp_timer.h"
#include "t.h"

void *t_enc_open(int frame_ms, int complexity)
{
    esp_opus_enc_config_t c = ESP_OPUS_ENC_CONFIG_DEFAULT();
    c.sample_rate = 16000;
    c.channel = 1;
    c.bitrate = 24000;
    c.frame_duration = frame_ms == 60 ? ESP_OPUS_ENC_FRAME_DURATION_60_MS : ESP_OPUS_ENC_FRAME_DURATION_20_MS;
    c.complexity = complexity;
    c.enable_vbr = true;
    void *h = NULL;
    return esp_opus_enc_open(&c, sizeof c, &h) == ESP_AUDIO_ERR_OK ? h : NULL;
}

int t_enc(void *enc, const int16_t *pcm, int n, uint8_t *out, int cap)
{
    esp_audio_enc_in_frame_t in = { .buffer = (uint8_t *)pcm, .len = (uint32_t)n * 2 };
    esp_audio_enc_out_frame_t of = { .buffer = out, .len = (uint32_t)cap };
    return esp_opus_enc_process(enc, &in, &of) == ESP_AUDIO_ERR_OK ? (int)of.encoded_bytes : -1;
}

void t_enc_close(void *enc) { esp_opus_enc_close(enc); }

void t_voice(int16_t *out, int n)
{
    for (int i = 0; i < n; i++) {
        const float syl = sinf(3.14159f * fmodf((float)i / 16000 * 3.4f, 1.0f));
        float v = 0;                                                    /* 相位先用整数折回一圈以内，大角度的 sinf 慢十几倍 */
        for (int k = 1; k <= 20; k++) v += sinf(6.2831853f / 16000 * (float)((int64_t)i * 140 * k % 16000) + 0.7f * k * k) / (1 + 0.15f * k);
        out[i] = (int16_t)(v * syl * 2200);
    }
}

void t_codec_bench(void)
{
    enum { N = 50 };
    int16_t *pcm = plat_psram(N * 960 * 2), *out = plat_psram(5760 * 2);
    uint8_t *pk = plat_psram(N * 400);
    static int16_t len[N];
    t_voice(pcm, N * 960);

    static const int CX[] = { 5, 3, 0 };                                /* 正式用的放最后，下面解的就是它编的包 */
    for (int k = 0; k < 3; k++) {
        void *e = t_enc_open(60, CX[k]);
        uint32_t max = 0, sum = 0, bytes = 0;
        for (int i = 0; i < N; i++) {
            const int64_t t0 = esp_timer_get_time();
            const int n = t_enc(e, pcm + i * 960, 960, pk + i * 400, 400);
            const uint32_t us = (uint32_t)(esp_timer_get_time() - t0);
            sum += us;
            if (us > max) max = us;
            len[i] = (int16_t)n;
            bytes += n > 0 ? (uint32_t)n : 0;
        }
        t_enc_close(e);
        T(bytes > 0, "编码 复杂度 %d：60 ms 一包平均 %lu us（占单核 %.2f%%），最长 %lu us，平均 %lu 字节", CX[k],
          (unsigned long)(sum / N), sum / N / 600.0, (unsigned long)max, (unsigned long)(bytes / N));
    }

    esp_opus_dec_cfg_t c = ESP_OPUS_DEC_CONFIG_DEFAULT();
    c.sample_rate = 48000;
    c.channel = 1;
    c.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_60_MS;
    void *d = NULL;
    T(esp_opus_dec_open(&c, sizeof c, &d) == ESP_AUDIO_ERR_OK, "解码器接受 48 kHz 输出");
    uint32_t sum = 0, max = 0;
    bool ok = true;
    int plc = 0;
    for (int i = 0; i < N; i++) {
        esp_audio_dec_in_raw_t in = { .buffer = pk + i * 400, .len = (uint32_t)len[i],
                                      .frame_recover = i == 20 ? ESP_AUDIO_DEC_RECOVERY_PLC : ESP_AUDIO_DEC_RECOVERY_NONE };
        esp_audio_dec_out_frame_t of = { .buffer = (uint8_t *)out, .len = 5760 * 2 };
        esp_audio_dec_info_t info;
        const int64_t t0 = esp_timer_get_time();
        const int r = esp_opus_dec_decode(d, &in, &of, &info);
        const uint32_t us = (uint32_t)(esp_timer_get_time() - t0);
        sum += us;
        if (us > max) max = us;
        if (i == 20) plc = r ? r : (int)of.decoded_size / 2;
        else ok &= r == ESP_AUDIO_ERR_OK && of.decoded_size == 2880 * 2;
    }
    T(ok, "解码成 48 kHz：60 ms 一包平均 %lu us（占单核 %.2f%%），最长 %lu us", (unsigned long)(sum / N), sum / N / 600.0, (unsigned long)max);
    T(plc == 2880, "丢包补偿给了 %d 点（要 2880）", plc);

    /* 云端也可能给 20 ms 一包的 */
    void *e = t_enc_open(20, 0);
    ok = true;
    int got = 0;
    for (int i = 0; i < 6; i++) {
        uint8_t p[400];
        const int n = t_enc(e, pcm + 20 * 960 + i * 320, 320, p, sizeof p);
        esp_audio_dec_in_raw_t in = { .buffer = p, .len = (uint32_t)n };
        esp_audio_dec_out_frame_t of = { .buffer = (uint8_t *)out, .len = 5760 * 2 };
        esp_audio_dec_info_t info;
        ok &= esp_opus_dec_decode(d, &in, &of, &info) == ESP_AUDIO_ERR_OK;
        got = (int)of.decoded_size / 2;
        ok &= got == 960;
    }
    T(ok, "同一个解码器收 20 ms 的包：给了 %d 点（要 960）", got);
    uint8_t junk[40];
    memset(junk, 0xFF, sizeof junk);
    esp_audio_dec_in_raw_t in = { .buffer = junk, .len = sizeof junk };
    esp_audio_dec_out_frame_t of = { .buffer = (uint8_t *)out, .len = 5760 * 2 };
    esp_audio_dec_info_t info;
    printf("坏包返回 %d\n", esp_opus_dec_decode(d, &in, &of, &info));
    t_enc_close(e);
    esp_opus_dec_close(d);
    plat_free(pcm);
    plat_free(out);
    plat_free(pk);
}
