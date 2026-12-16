/* 合成信号。全部由固定种子生成，每次跑都一样。 */
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static uint32_t sig_seed = 1;
static inline double sig_uni(void)
{
    sig_seed = sig_seed * 1664525u + 1013904223u;
    return (double)(sig_seed >> 8) / 16777216.0;
}
static inline double sig_gauss(void)
{
    double s = -6;
    for (int i = 0; i < 12; i++) s += sig_uni();
    return s;
}

/* 像说话的声音，均方根约 1.0（响的时候）：基频带抖动的一串谐波，每秒三四个音节，每 3.2 s 停 0.7 s */
static inline double sig_speech(double t)
{
    const double ph = fmod(t, 3.2);
    if (ph > 2.5) return 0;
    const double syl = sin(M_PI * fmod(ph * 3.4, 1.0)), f0 = 140 + 18 * sin(2 * M_PI * 0.7 * t);
    double v = 0;
    for (int k = 1; k * f0 < 6500; k++) {
        const double f = k * f0;
        const double a = 1 / (1 + pow((f - 550) / 260, 2)) + 0.55 / (1 + pow((f - 1500) / 320, 2)) + 0.3 / (1 + pow((f - 2600) / 420, 2)) + 0.01;
        v += a * sin(2 * M_PI * (k * 140 * t - k * 18 / (2 * M_PI * 0.7) * cos(2 * M_PI * 0.7 * t)) + k * k * 0.7);
    }
    return v * syl * 0.75;
}

static inline int16_t sig_s16(double x)
{
    x = x * 32768.0;
    return (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : lrint(x));
}

/* 满幅正弦 = 0 dBFS 的口径下，某个 dBFS 对应的均方根 */
static inline double sig_rms(double dbfs) { return pow(10, dbfs / 20) / sqrt(2); }
static inline double sig_amp(double dbfs) { return pow(10, dbfs / 20); }
static inline double sig_db(double rms) { return 20 * log10(rms * sqrt(2) + 1e-12); }

static inline double sig_rms_of(const int16_t *x, int stride, int n)
{
    double s = 0;
    for (int i = 0; i < n; i++) { const double v = x[i * stride] / 32768.0; s += v * v; }
    return sqrt(s / n);
}

/* 某个频率的幅度（最小二乘，不加窗，n 取整周期时精确） */
static inline double sig_tone(const int16_t *x, int stride, int n, double hz, double fs)
{
    double c = 0, s = 0;
    for (int i = 0; i < n; i++) {
        c += x[i * stride] / 32768.0 * cos(2 * M_PI * hz * i / fs);
        s += x[i * stride] / 32768.0 * sin(2 * M_PI * hz * i / fs);
    }
    return 2 * sqrt(c * c + s * s) / n;
}
