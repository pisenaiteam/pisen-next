/* 乐鑫 esp_audio_codec 2.7.0 的 Opus。编码约要 40 KB 栈，所以编、解都只在编解码任务里调。 */
#include "audio_int.h"
#include "esp_opus_dec.h"
#include "esp_opus_enc.h"

static void *s_enc, *s_dec;
static int s_cap;

esp_err_t aud_codec_open(void)
{
    esp_opus_enc_config_t ec = ESP_OPUS_ENC_CONFIG_DEFAULT();
    ec.sample_rate = PAU_FS;
    ec.channel = 1;
    ec.bitrate = 24000;                                         /* 听记约 24 kbps；docs/02 §2 */
    ec.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_60_MS;
    ec.application_mode = ESP_OPUS_ENC_APPLICATION_VOIP;
    ec.complexity = 0;                                          /* P4 上编一包要多久没有公开数字，先取最低，样机上量过再往上调 */
    ec.enable_vbr = true;
    int in = 0;
    if (esp_opus_enc_open(&ec, sizeof ec, &s_enc) != ESP_AUDIO_ERR_OK
        || esp_opus_enc_get_frame_size(s_enc, &in, &s_cap) != ESP_AUDIO_ERR_OK
        || in != PAU_FRAME_N * (int)sizeof(int16_t)) {
        ESP_LOGE(AUD_TAG, "Opus 编码器起不来（一帧 %d 字节）", in);
        return ESP_FAIL;
    }
    esp_opus_dec_cfg_t dc = ESP_OPUS_DEC_CONFIG_DEFAULT();
    dc.sample_rate = PAU_OUT_FS;                                /* 16 kHz 的码流直接解成功放要的 48 kHz */
    dc.channel = 1;
    dc.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_60_MS;
    if (esp_opus_dec_open(&dc, sizeof dc, &s_dec) != ESP_AUDIO_ERR_OK) {
        ESP_LOGE(AUD_TAG, "Opus 解码器起不来");
        return ESP_FAIL;
    }
    return ESP_OK;
}

int aud_pkt_cap(void) { return s_cap; }

int aud_encode(const int16_t *pcm, uint8_t *out)
{
    esp_audio_enc_in_frame_t in = { .buffer = (uint8_t *)pcm, .len = PAU_FRAME_N * sizeof *pcm };
    esp_audio_enc_out_frame_t of = { .buffer = out, .len = (uint32_t)s_cap };
    return esp_opus_enc_process(s_enc, &in, &of) == ESP_AUDIO_ERR_OK ? (int)of.encoded_bytes : -1;
}

void aud_encode_reset(void) { esp_opus_enc_reset(s_enc); }

int aud_decode(const uint8_t *pkt, int n, int16_t *out)
{
    esp_audio_dec_in_raw_t in = { .buffer = (uint8_t *)pkt, .len = (uint32_t)n,
                                  .frame_recover = n ? ESP_AUDIO_DEC_RECOVERY_NONE : ESP_AUDIO_DEC_RECOVERY_PLC };
    esp_audio_dec_out_frame_t of = { .buffer = (uint8_t *)out, .len = PAU_DEC_MAX * sizeof *out };
    esp_audio_dec_info_t info;
    if (esp_opus_dec_decode(s_dec, &in, &of, &info) != ESP_AUDIO_ERR_OK) return -1;
    return (int)(of.decoded_size / sizeof *out);
}

void aud_decode_reset(void) { esp_opus_dec_reset(s_dec); }
