#include "pau_dsp.h"
#include <math.h>
#include <string.h>

float pau_db(float amp) { return amp > 1e-6f ? 20.0f * log10f(amp) : PAU_DB_FLOOR; }
float pau_undb(float db) { return powf(10.0f, db * 0.05f); }
float pau_ms_db(float ms) { return ms > 5e-13f ? 10.0f * log10f(2.0f * ms) : PAU_DB_FLOOR; }

void pau_hpf_init(pau_biquad_t *q, float fs, float fc)
{
    const float w = 6.2831853f * fc / fs, c = cosf(w), al = sinf(w) * 0.70710678f;
    const float a0 = 1.0f + al;
    q->b0 = (1.0f + c) * 0.5f / a0;
    q->b1 = -2.0f * q->b0;          /* 由 b0 推出来，三项相加才严格等于 0 */
    q->b2 = q->b0;
    q->a1 = -2.0f * c / a0;
    q->a2 = (1.0f - al) / a0;
    q->z1 = q->z2 = 0;
}

void pau_hpf_prime(pau_biquad_t *q, float dc)
{
    q->z1 = -q->b0 * dc;
    q->z2 = q->b2 * dc;
}

void pau_lim_init(pau_lim_t *l, int sub, float fs, float ceil_db, float release_db_s)
{
    memset(l, 0, sizeof *l);
    l->sub = sub;
    l->ceil = pau_undb(ceil_db);
    l->rel = pau_undb(release_db_s * (float)sub / fs);
    l->g = 1.0f;
}

/* 手里留一小段，新来一小段时同时知道两段的峰值。增益在一小段里走直线，
 * 起点和终点都不超过这一段允许的增益，所以中间也不会超。 */
void pau_lim_run(pau_lim_t *l, float *x, int n)
{
    for (; n >= l->sub; n -= l->sub, x += l->sub) {
        float pk = 0;
        for (int i = 0; i < l->sub; i++) pk = fmaxf(pk, fabsf(x[i]));
        float g1 = fminf(1.0f, l->g * l->rel);
        const float top = fmaxf(pk, l->pk);
        if (top * g1 > l->ceil) g1 = l->ceil / top;
        float g = l->g;
        const float dg = (g1 - g) / (float)l->sub;
        for (int i = 0; i < l->sub; i++) {
            const float y = l->hold[i];
            l->hold[i] = x[i];
            g += dg;
            x[i] = y * g;
        }
        l->g = g1;
        l->pk = pk;
    }
}
