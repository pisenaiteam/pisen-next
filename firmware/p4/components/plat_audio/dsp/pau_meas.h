/*
 * pau_meas.h —— 自检用的测量。输入是四颗麦的原始数据（16 kHz，按 MK1 MK2 MK3 MK4 交错），
 * 由 plat_audio_diag_capture() 录好；这里只算数和下结论，纯 C。
 *
 * 上下限全部是参数。有出处的写出处，没有的标「待样机定」，量到的原始值一定一起报出去。
 * 算一次要几十到几百毫秒，别在核心线程里直接调。
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "pau_mic.h"
#include "pau_spk.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------- 单项测量。x 指向第一点，stride = 隔几个取一个（四路交错就是 4） ---------- */
float pau_meas_dc(const int16_t *x, int stride, int n);                           /* 占满幅的比例，−1…1 */
float pau_meas_rms_db(const int16_t *x, int stride, int n);                       /* 去掉直流后，dBFS */
float pau_meas_dba(const int16_t *x, int stride, int n);                          /* A 计权，dBFS(A)。要约 5 KB 栈，n ≥ 512 */
float pau_meas_clip(const int16_t *x, int stride, int n);                         /* 顶到头的样本占多少，0…1 */
float pau_meas_diff_lsb(const int16_t *a, const int16_t *b, int stride, int n);   /* 两路相减（各自去直流）的均方根 */
float pau_meas_tone_db(const int16_t *x, int stride, int n, float hz);            /* 某个频率的幅度，dBFS */
/* 在 f0…f1 里找最高的一根。马达自检（167–283 Hz，调研 08 §3.13）也能用。
 * step 最大取 16000 / n：这时最多低估 1.4 dB，再大单音会从两步中间漏过去。想扫得快就缩短 n */
float pau_meas_peak(const int16_t *x, int stride, int n, float f0, float f1, float step, float *at_hz);
/* 归一化互相关：在 −max_lag…max_lag 里找最像的位置。返回 −1…1；*lag = b 比 a 晚多少点（带小数） */
float pau_meas_corr(const int16_t *a, const int16_t *b, int stride, int n, int max_lag, float *lag);

/* 哪颗麦收到的那一下最响（0–3），用来「敲 MK1 旁边，看是不是 MK1 最响」。margin = 比第二名响多少 dB */
int   pau_meas_loudest(const int16_t *raw4, int n, float *margin_db);

/* ---------- 四颗麦 ---------- */
typedef enum { PAU_M_OK = 0, PAU_M_DEAD /* 没数据 */, PAU_M_COPY /* 和同线另一颗一样：两颗里有一颗没工作 */,
               PAU_M_NOISY, PAU_M_CLIP, PAU_M_DC, PAU_M_SPREAD /* 和别的麦差太多 */ } pau_mic_verdict_t;

typedef struct {
    float noise_dba;      /* 安静环境 A 计权上限，默认 −85（调研 08 §3.7） */
    bool  quiet;          /* 操作员确认环境安静时才判上一条 */
    float spread_db;      /* 四路音量最多差多少，默认 6（同上） */
    float copy_lsb;       /* 同线两路相减低于它 = 有一颗没工作，默认 0.5（理由见 pau_mic.h） */
    float dc;             /* 直流最多占满幅多少，默认 0.1。待样机定 */
    float clip;           /* 削顶样本最多占多少，默认 0.001。待样机定 */
} pau_mic_lim_t;
extern const pau_mic_lim_t PAU_MIC_LIM;

typedef struct { float dc, rms_db, dba, clip; pau_mic_verdict_t st; } pau_mic_rep_t;
typedef struct {
    pau_mic_rep_t mic[PAU_NMIC];
    float diff_lsb[2];    /* MK1−MK2、MK3−MK4 */
    float corr[2];        /* 同上两对的相关性 */
    float spread_db;
    bool  ok;
} pau_mics_rep_t;

void pau_meas_mics(const int16_t *raw4, int n, const pau_mic_lim_t *lim, pau_mics_rep_t *r);

/* ---------- 喇叭到麦的回路：放扫频，同时录音，拿录到的和放出去的比 ---------- */
typedef struct {
    float corr_min;       /* 每颗麦至少要这么像才算听见，默认 0.3。待样机定 */
    int   max_lag;        /* 最多找多晚，16 kHz 的点数，默认 1600（100 ms）：输出缓冲 40 ms，两头各差不到一块 10 ms，余下是量的 */
} pau_loop_lim_t;
extern const pau_loop_lim_t PAU_LOOP_LIM;

typedef struct {
    float corr[PAU_NMIC], lag_ms[PAU_NMIC];
    uint8_t heard;        /* 听见的麦，位 0 = MK1。0 = 喇叭没装、没响，或功放没开 */
} pau_loop_rep_t;

/* raw4 从激励开始那一刻录起，长度至少 = 激励时长 + max_lag。ref 是草稿，长度 = 激励的 16 kHz 点数 */
void pau_meas_loop(const int16_t *raw4, int n, const pau_stim_t *stim, const pau_loop_lim_t *lim,
                   int16_t *ref, pau_loop_rep_t *r);

#ifdef __cplusplus
}
#endif
