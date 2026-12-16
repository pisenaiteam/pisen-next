/* plat_audio 内部各文件之间用的东西，不对外 */
#pragma once
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "bsp_pins_gen.h"
#include "pau_mic.h"
#include "pau_player.h"
#include "pau_spk.h"
#include "pau_uplink.h"
#include "plat_audio.h"

#define AUD_TAG "audio"

#define AUD_IN_DMA_N    8       /* × 10 ms。收音任务最多能晚这么久 */
#define AUD_OUT_DMA_N   4       /* × 10 ms。也就是声音从送出到响的延时 */
#define AUD_OUT_DMA_MS  (AUD_OUT_DMA_N * 10)
#define AUD_TAIL_MS     200     /* 放完再等这么久才开始听（调研 05 §4.9） */
#define AUD_FRAMES      16      /* 等着编码的包：近 1 s，编码任务被挤开也不丢 */

typedef struct { uint32_t n, max; uint64_t sum; } aud_time_t;
static inline void aud_time_add(aud_time_t *t, int64_t from_us)
{
    const uint32_t d = (uint32_t)(esp_timer_get_time() - from_us);
    t->n++;
    t->sum += d;
    if (d > t->max) t->max = d;
}

/* ---------- 编解码（plat_audio.c 里的任务） ---------- */
void aud_codec_kick(void);

esp_err_t aud_codec_open(void);
int  aud_pkt_cap(void);                                                 /* 编码输出缓冲要多大 */
int  aud_encode(const int16_t *pcm, uint8_t *out);                      /* 960 点进；返回字节数，≤ 0 = 失败 */
void aud_encode_reset(void);
int  aud_decode(const uint8_t *pkt, int n, int16_t *out);               /* n = 0 补丢包；返回点数，≤ 0 = 解不开 */
void aud_decode_reset(void);

/* ---------- 收音 ---------- */
esp_err_t aud_in_init(pau_fq_t *q);
void aud_in_uses(uint32_t mask);                                        /* 1 << pn_mic_use_t；0 = 停麦 */
bool aud_in_take_fresh(void);                                           /* 刚重新开过麦（读一次就清掉） */
int  aud_in_level(void);
bool aud_in_idle(void);
bool aud_in_record(int16_t *raw4, int n, uint32_t wait_ms);             /* 录 n 个时刻的原始数据，录完返回 true */
void aud_in_stats(plat_audio_stats_t *s);

/* ---------- 放音。下面两个对象所有任务都碰，先拿锁 ---------- */
extern pau_player_t aud_player;
extern pau_spk_t    aud_spk;
void aud_out_lock(void);
void aud_out_unlock(void);

esp_err_t aud_out_init(void);
void aud_out_kick(void);
bool aud_out_idle(void);
int  aud_out_since_ms(void);                                            /* 喇叭里的话停了多久；负 = 还在说；很大 = 没说过 */
void aud_out_quiet(void);
void aud_out_on_speaker(void (*fn)(bool on));
bool aud_out_stim(const pau_stim_t *st);                                /* 备好激励，等功放稳定；NULL = 收掉 */
void aud_out_stim_go(void);                                             /* 从下一块开始放 */
void aud_out_stats(plat_audio_stats_t *s);
