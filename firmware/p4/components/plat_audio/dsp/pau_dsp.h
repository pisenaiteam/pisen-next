/*
 * pau_dsp.h —— 声音处理的小零件：高通、限幅、分贝换算。
 * dsp/ 里全是纯 C，不包含 IDF 头文件，宿主测试直接编。信号用 float，满幅 = ±1.0。
 *
 * 分贝口径：
 *   幅度   1.0 = 0 dBFS
 *   音量   按「满幅正弦 = 0 dBFS」，也就是均方 0.5 = 0 dBFS。麦克风规格书用的就是这个口径
 *          （麦规 p3 注 3），这样 −26 dBFS@94 dB SPL 能直接对上。
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PAU_DB_FLOOR (-120.0f)

float pau_db(float amp);              /* 幅度 → dBFS */
float pau_undb(float db);
float pau_ms_db(float mean_square);   /* 均方 → dBFS（音量口径） */

static inline int16_t pau_s16(float x)
{
    x *= 32768.0f;
    if (x >= 32767.0f) return 32767;
    if (x <= -32768.0f) return -32768;
    return (int16_t)(x + (x < 0 ? -0.5f : 0.5f));
}

/* ---------- 二阶高通（巴特沃斯）。直流增益严格为 0，所以不用另做去直流 ---------- */
typedef struct { float b0, b1, b2, a1, a2, z1, z2; } pau_biquad_t;

void pau_hpf_init(pau_biquad_t *q, float fs, float fc);
void pau_hpf_prime(pau_biquad_t *q, float dc);   /* 当作输入一直是 dc，免得开头「咚」一声 */

static inline float pau_biquad(pau_biquad_t *q, float x)
{
    const float y = q->b0 * x + q->z1;
    q->z1 = q->b1 * x - q->a1 * y + q->z2;
    q->z2 = q->b2 * x - q->a2 * y;
    return y;
}

/* ---------- 限幅：提前看一小段，保证输出绝不超过上限。延时 = 一小段 ---------- */
#define PAU_LIM_SUB_MAX 96

typedef struct {
    int   sub;                      /* 一小段多少点 */
    float ceil;                     /* 上限，线性 */
    float rel;                      /* 每小段增益最多放大多少倍（回升速度） */
    float g;                        /* 上一小段末尾的增益 */
    float pk;                       /* 手里这一小段的峰值 */
    float hold[PAU_LIM_SUB_MAX];
} pau_lim_t;

void pau_lim_init(pau_lim_t *l, int sub, float fs, float ceil_db, float release_db_s);
void pau_lim_run(pau_lim_t *l, float *x, int n /* sub 的整数倍 */);

#ifdef __cplusplus
}
#endif
