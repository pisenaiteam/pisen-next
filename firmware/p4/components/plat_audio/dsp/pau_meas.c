#include "pau_meas.h"
#include <math.h>
#include <string.h>

#define TWO_PI 6.2831853f
#define S16 (1.0f / 32768.0f)

const pau_mic_lim_t PAU_MIC_LIM = { .noise_dba = -85, .quiet = false, .spread_db = 6, .copy_lsb = PAU_COPY_LSB, .dc = 0.1f, .clip = 0.001f };
const pau_loop_lim_t PAU_LOOP_LIM = { .corr_min = 0.3f, .max_lag = 1600 };

static float mean(const int16_t *x, int stride, int n)
{
    int64_t s = 0;
    for (int i = 0; i < n; i++) s += x[i * stride];
    return (float)s / (float)n;
}

float pau_meas_dc(const int16_t *x, int stride, int n) { return mean(x, stride, n) * S16; }

float pau_meas_rms_db(const int16_t *x, int stride, int n)
{
    const float m = mean(x, stride, n);
    float e = 0;
    for (int i = 0; i < n; i++) { const float v = (x[i * stride] - m) * S16; e += v * v; }
    return pau_ms_db(e / (float)n);
}

float pau_meas_clip(const int16_t *x, int stride, int n)
{
    int c = 0;
    for (int i = 0; i < n; i++) c += x[i * stride] >= 32700 || x[i * stride] <= -32700;
    return (float)c / (float)n;
}

float pau_meas_diff_lsb(const int16_t *a, const int16_t *b, int stride, int n)
{
    const float m = mean(a, stride, n) - mean(b, stride, n);
    float e = 0;
    for (int i = 0; i < n; i++) { const float v = a[i * stride] - b[i * stride] - m; e += v * v; }
    return sqrtf(e / (float)n);
}

/* ---------- 频谱 ---------- */
#define NFFT 512

static void fft(float *re, float *im)
{
    for (int i = 1, j = 0; i < NFFT; i++) {
        int b = NFFT >> 1;
        for (; j & b; b >>= 1) j ^= b;
        j ^= b;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= NFFT; len <<= 1) {
        for (int k = 0; k < len / 2; k++) {
            const float a = -TWO_PI * (float)k / (float)len, c = cosf(a), s = sinf(a);
            for (int i = k; i < NFFT; i += len) {
                const int j = i + len / 2;
                const float tr = re[j] * c - im[j] * s, ti = re[j] * s + im[j] * c;
                re[j] = re[i] - tr; im[j] = im[i] - ti;
                re[i] += tr; im[i] += ti;
            }
        }
    }
}

/* A 计权的功率增益，IEC 61672-1 附录 E 的解析式，1 kHz 处为 1 */
static float a_weight(float f)
{
    const float f2 = f * f;
    const float r = (12194.0f * 12194.0f) * f2 * f2 /
        ((f2 + 20.6f * 20.6f) * sqrtf((f2 + 107.7f * 107.7f) * (f2 + 737.9f * 737.9f)) * (f2 + 12194.0f * 12194.0f));
    return r * r * 1.5849f;   /* +2.00 dB */
}

float pau_meas_dba(const int16_t *x, int stride, int n)
{
    float re[NFFT], im[NFFT], p = 0;
    const float m = mean(x, stride, n);
    int k = 0;
    for (int o = 0; o + NFFT <= n; o += NFFT / 2, k++) {
        for (int i = 0; i < NFFT; i++) {
            re[i] = (x[(o + i) * stride] - m) * S16 * (0.5f - 0.5f * cosf(TWO_PI * (float)i / NFFT));
            im[i] = 0;
        }
        fft(re, im);
        for (int b = 1; b < NFFT / 2; b++) p += 2 * (re[b] * re[b] + im[b] * im[b]) * a_weight((float)b * PAU_FS / NFFT);
    }
    /* 汉宁窗的能量是 3/8 */
    return k ? pau_ms_db(p / ((float)k * NFFT * (NFFT * 0.375f))) : PAU_DB_FLOOR;
}

/* 汉宁窗用旋转递推，不逐点调 cosf：扫一段频率时它要占九成时间。每步加一个小修正量，不是乘一个接近 1 的数，
 * 单精度转几万步也不走样。 */
static float tone_at(const int16_t *x, int stride, int n, float m, float hz)
{
    const float w = TWO_PI * hz / PAU_FS, c = 2 * cosf(w);
    const float d = TWO_PI / (float)n, h = sinf(d / 2), al = 2 * h * h, be = sinf(d);
    float wc = cosf(d / 2), ws = h, s1 = 0, s2 = 0;
    for (int i = 0; i < n; i++) {
        const float s = (x[i * stride] - m) * (1.0f - wc) + c * s1 - s2;
        s2 = s1;
        s1 = s;
        const float t = wc - (al * wc + be * ws);
        ws -= al * ws - be * wc;
        wc = t;
    }
    return pau_db(2.0f * S16 / (float)n * sqrtf(fmaxf(0, s1 * s1 + s2 * s2 - c * s1 * s2)));
}

float pau_meas_tone_db(const int16_t *x, int stride, int n, float hz) { return tone_at(x, stride, n, mean(x, stride, n), hz); }

float pau_meas_peak(const int16_t *x, int stride, int n, float f0, float f1, float step, float *at_hz)
{
    const float m = mean(x, stride, n);
    float best = PAU_DB_FLOOR;
    for (float f = f0; f <= f1; f += step) {
        const float d = tone_at(x, stride, n, m, f);
        if (d > best) { best = d; if (at_hz) *at_hz = f; }
    }
    return best;
}

/* ---------- 相关 ---------- */

/* 三点抛物线求峰顶，精度到零点几个采样点 */
static float refine(float l, float c, float r)
{
    const float d = l - 2 * c + r;
    return d < 0 ? 0.5f * (l - r) / d : 0;
}

/* 拿 a[0…n) 去和 b[k…k+n) 比，k 从 0 到 hi，返回最像的那个位置的相关系数。
 * b 这边的和与平方和随 k 滑动更新（整数，不累积误差），里层只剩一次乘加。 */
static float search(const int16_t *a, int sa, const int16_t *b, int sb, int n, int hi, float *lag)
{
    const int ma = (int)lrintf(mean(a, sa, n)), mb = (int)lrintf(mean(b, sb, n + hi));
    int64_t su = 0, uu = 0, sv = 0, vv = 0;
    for (int i = 0; i < n; i++) {
        const int u = a[i * sa] - ma, v = b[i * sb] - mb;
        su += u; uu += (int64_t)u * u;
        sv += v; vv += (int64_t)v * v;
    }
    const float ea = (float)uu - (float)su * (float)su / (float)n;
    float best = -2, prev = 0, l = 0, r = 0;
    int at = 0;
    bool want_r = false;
    for (int k = 0; k <= hi; k++) {
        float uv = 0;
        const int16_t *pa = a, *pb = b + k * sb;
        for (int i = 0; i < n; i++, pa += sa, pb += sb) uv += (float)(*pa - ma) * (float)(*pb - mb);
        const float eb = (float)vv - (float)sv * (float)sv / (float)n;
        const float c = ea > 0 && eb > 0 ? (uv - (float)su * (float)sv / (float)n) / sqrtf(ea * eb) : 0;
        if (want_r) { r = c; want_r = false; }
        if (c > best) { best = c; at = k; l = prev; want_r = true; }
        prev = c;
        if (k < hi) {
            const int out = b[k * sb] - mb, in = b[(k + n) * sb] - mb;
            sv += in - out;
            vv += (int64_t)in * in - (int64_t)out * out;
        }
    }
    if (lag) *lag = (float)at + (at > 0 && at < hi ? refine(l, best, r) : 0);
    return best;
}

float pau_meas_corr(const int16_t *a, const int16_t *b, int stride, int n, int max_lag, float *lag)
{
    float l = 0;
    const float c = search(a + max_lag * stride, stride, b, stride, n - 2 * max_lag, 2 * max_lag, &l);
    if (lag) *lag = l - (float)max_lag;
    return c;
}

static float energy(const int16_t *a, float m, int sa, int n)
{
    float e = 0;
    for (int i = 0; i < n; i++) e += (a[i * sa] - m) * (a[i * sa] - m);
    return e;
}

int pau_meas_loudest(const int16_t *raw4, int n, float *margin_db)
{
    float top[PAU_NMIC] = { 0 };
    for (int i = 0; i < PAU_NMIC; i++) {
        const float m = mean(raw4 + i, PAU_NMIC, n);
        for (int o = 0; o + PAU_BLK <= n; o += PAU_BLK)
            top[i] = fmaxf(top[i], energy(raw4 + o * PAU_NMIC + i, m, PAU_NMIC, PAU_BLK));
    }
    int b = 0;
    for (int i = 1; i < PAU_NMIC; i++) if (top[i] > top[b]) b = i;
    float next = 0;
    for (int i = 0; i < PAU_NMIC; i++) if (i != b) next = fmaxf(next, top[i]);
    if (margin_db) *margin_db = next > 0 ? 10 * log10f(top[b] / next) : 0;
    return b;
}

/* ---------- 结论 ---------- */

void pau_meas_mics(const int16_t *raw4, int n, const pau_mic_lim_t *lim, pau_mics_rep_t *r)
{
    memset(r, 0, sizeof *r);
    float lo = 200, hi = -200;
    for (int i = 0; i < PAU_NMIC; i++) {
        const int16_t *x = raw4 + i;
        pau_mic_rep_t *m = &r->mic[i];
        m->dc = pau_meas_dc(x, PAU_NMIC, n);
        m->rms_db = pau_meas_rms_db(x, PAU_NMIC, n);
        m->dba = pau_meas_dba(x, PAU_NMIC, n);
        m->clip = pau_meas_clip(x, PAU_NMIC, n);
        m->st = m->rms_db <= PAU_DB_FLOOR ? PAU_M_DEAD
              : m->clip > lim->clip ? PAU_M_CLIP
              : fabsf(m->dc) > lim->dc ? PAU_M_DC
              : lim->quiet && m->dba > lim->noise_dba ? PAU_M_NOISY : PAU_M_OK;
        if (m->st != PAU_M_DEAD) { lo = fminf(lo, m->rms_db); hi = fmaxf(hi, m->rms_db); }
    }
    for (int p = 0; p < 2; p++) {
        const int16_t *a = raw4 + 2 * p, *b = a + 1;
        pau_mic_rep_t *ma = &r->mic[2 * p], *mb = ma + 1;
        r->diff_lsb[p] = pau_meas_diff_lsb(a, b, PAU_NMIC, n);
        r->corr[p] = pau_meas_corr(a, b, PAU_NMIC, n, 4, NULL);
        if (ma->st == PAU_M_OK && mb->st == PAU_M_OK && r->diff_lsb[p] <= lim->copy_lsb) ma->st = mb->st = PAU_M_COPY;
    }
    r->spread_db = hi > lo ? hi - lo : 0;
    if (r->spread_db > lim->spread_db) {
        /* 和另外三颗的平均差得最多的那颗担责 */
        float sum = 0, worst = -1;
        int far = 0;
        for (int i = 0; i < PAU_NMIC; i++) sum += r->mic[i].rms_db;
        for (int i = 0; i < PAU_NMIC; i++) {
            const float d = fabsf(r->mic[i].rms_db - (sum - r->mic[i].rms_db) / (PAU_NMIC - 1));
            if (d > worst) { worst = d; far = i; }
        }
        if (r->mic[far].st == PAU_M_OK) r->mic[far].st = PAU_M_SPREAD;
    }
    r->ok = true;
    for (int i = 0; i < PAU_NMIC; i++) r->ok = r->ok && r->mic[i].st == PAU_M_OK;
}

void pau_meas_loop(const int16_t *raw4, int n, const pau_stim_t *stim, const pau_loop_lim_t *lim,
                   int16_t *ref, pau_loop_rep_t *r)
{
    const int m = stim->ms * (PAU_FS / 1000);
    for (int i = 0; i < m; i++) ref[i] = pau_s16(pau_stim_at(stim, i, PAU_FS));
    r->heard = 0;
    for (int i = 0; i < PAU_NMIC; i++) {
        float lag = 0;
        const int hi = n - m < lim->max_lag ? n - m : lim->max_lag;
        r->corr[i] = search(ref, 1, raw4 + i, PAU_NMIC, m, hi, &lag);
        r->lag_ms[i] = lag * 1000.0f / PAU_FS;
        if (r->corr[i] >= lim->corr_min) r->heard |= (uint8_t)(1u << i);
    }
}
