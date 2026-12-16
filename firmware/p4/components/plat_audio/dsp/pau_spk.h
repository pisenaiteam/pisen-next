/*
 * pau_spk.h —— 送进喇叭之前的最后一段：高通 → 音量 → 平均功率限制 → 峰值限制 → 左右声道各写一份。
 * 48 kHz，每次 10 ms。提示音和自检用的激励也在这里生成。纯 C。
 *
 * 硬件事实（调研 08 §3.8、§1.5）：
 *   满幅正弦 = 1.80 Vrms = 8 Ω 上 0.40 W；喇叭额定 0.5 W，共振 850 Hz ±20%，再往下几乎不出声只白白晃动。
 *   功放固定取左右平均，两个声道必须写一样的，只写一个会小 6 dB。
 *   电池带不动「屏高亮 + Wi-Fi 最大功率 + 满音量」同时来，所以峰值上限要能由整机电源管理随时改。
 */
#pragma once
#include "pau_dsp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PAU_SPK_FS         48000
#define PAU_SPK_BLK        480
#define PAU_SPK_HPF_HZ     400.0f  /* 共振的一半。待样机定 */
#define PAU_SPK_BOOST_DB   6.0f    /* 音量 100 时先放大再限幅，人声听起来更响。待样机定 */
#define PAU_SPK_CEIL_DB    (-6.0f) /* 没人来设时的峰值上限：按「屏亮着」算（旧规则 FW-AMP-VOL） */
#define PAU_SPK_AVG_W      0.30f   /* 1 s 平均功率上限。额定 0.5 W，阻抗可能低 15%，再留余量。待样机定 */
#define PAU_SPK_FS_W       0.81f   /* 均方 = 1.0 时的功率：(1.80·√2)² / 8 */
#define PAU_TONE_DB        (-9)    /* 提示音的幅度，还要再过音量 */
#define PAU_TONE_Q         8

/* 自检激励：单频（f1 = 0）或对数扫频。不过音量，只受峰值上限管（超了整体调小） */
typedef struct {
    uint16_t f0, f1;
    uint16_t ms;
    int8_t   dbfs;
    bool     left_only;            /* 只写左声道：应当小 6 dB，用来验证功放在「左右平均」档 */
} pau_stim_t;

float pau_stim_at(const pau_stim_t *s, int i, int fs);   /* 第 i 点；已含 5 ms 淡入淡出；超出时长返回 0 */

typedef struct {
    pau_biquad_t hp;
    float vol, vol_to;             /* 线性 */
    float ms, gp;                  /* 1 s 平均的均方；平均功率限制的增益 */
    pau_lim_t lim;
    float ceil_db;
    struct { uint16_t hz, ms; } tone[PAU_TONE_Q];
    uint8_t  tone_n;
    uint32_t tone_i;               /* 正在放的这一声放到第几点 */
    float    x[PAU_SPK_BLK];
} pau_spk_t;

float pau_volume_db(uint8_t pct);                        /* 0 返回 PAU_DB_FLOOR（静音） */

void pau_spk_init(pau_spk_t *s);
void pau_spk_volume(pau_spk_t *s, uint8_t pct);
void pau_spk_ceil(pau_spk_t *s, float db);               /* 峰值上限，≤ 0 */
bool pau_spk_tone(pau_spk_t *s, uint16_t hz, uint16_t ms);   /* hz = 0 是停顿。排满返回 false */
void pau_spk_tone_clear(pau_spk_t *s);
bool pau_spk_toning(const pau_spk_t *s);
/* in 是单声道 480 点；out 是左右交错 960 点 */
void pau_spk_run(pau_spk_t *s, const int16_t *in, int16_t *out);
/* 自检：从激励的第 i 点起填一块，不过音量和高通 */
void pau_spk_stim(const pau_spk_t *s, const pau_stim_t *st, int i, int16_t *out);

#ifdef __cplusplus
}
#endif
