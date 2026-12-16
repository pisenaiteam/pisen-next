#include "pau_spk.h"
#include <math.h>
#include <string.h>

#define TWO_PI 6.2831853f

/* 音量 → 分贝。待样机定：小喇叭手持时能用的范围只有 30 dB 左右，再轻就听不见了 */
float pau_volume_db(uint8_t pct)
{
    static const struct { uint8_t p; int8_t db; } K[] = { { 1, -32 }, { 20, -22 }, { 50, -11 }, { 100, 0 } };
    if (pct == 0) return PAU_DB_FLOOR;
    if (pct >= 100) return 0;
    int i = 1;
    while (pct > K[i].p) i++;
    return K[i - 1].db + (float)(K[i].db - K[i - 1].db) * (float)(pct - K[i - 1].p) / (float)(K[i].p - K[i - 1].p);
}

void pau_spk_init(pau_spk_t *s)
{
    memset(s, 0, sizeof *s);
    pau_hpf_init(&s->hp, PAU_SPK_FS, PAU_SPK_HPF_HZ);
    pau_lim_init(&s->lim, 96 /* 2 ms */, PAU_SPK_FS, PAU_SPK_CEIL_DB, 100);
    s->ceil_db = PAU_SPK_CEIL_DB;
    s->gp = 1;
}

void pau_spk_volume(pau_spk_t *s, uint8_t pct)
{
    s->vol_to = pct ? pau_undb(pau_volume_db(pct) + PAU_SPK_BOOST_DB) : 0;
}

void pau_spk_ceil(pau_spk_t *s, float db)
{
    s->ceil_db = db > 0 ? 0 : db;
    s->lim.ceil = pau_undb(s->ceil_db);
}

/* ---------- 提示音 ---------- */

bool pau_spk_tone(pau_spk_t *s, uint16_t hz, uint16_t ms)
{
    if (s->tone_n == PAU_TONE_Q) return false;
    s->tone[s->tone_n].hz = hz;
    s->tone[s->tone_n++].ms = ms;
    return true;
}

void pau_spk_tone_clear(pau_spk_t *s) { s->tone_n = 0; s->tone_i = 0; }
bool pau_spk_toning(const pau_spk_t *s) { return s->tone_n > 0; }

float pau_stim_at(const pau_stim_t *s, int i, int fs)
{
    const int n = (int)((int64_t)s->ms * fs / 1000), edge = fs / 200;
    if (i < 0 || i >= n || !s->f0) return 0;
    float ph;                                                           /* 转了多少圈，只留小数：大角度的 sinf 慢十几倍 */
    if (!s->f1 || s->f1 == s->f0) {
        ph = (float)((int64_t)i * s->f0 % fs) / (float)fs;               /* 用整数取余，放多久相位都准 */
    } else {
        const float T = (float)n / (float)fs, L = logf((float)s->f1 / s->f0);
        ph = s->f0 * T / L * (expf(L * (float)i / (float)n) - 1.0f);
        ph -= floorf(ph);
    }
    float a = pau_undb(s->dbfs);
    const int e = i < n - 1 - i ? i : n - 1 - i;
    if (e < edge) a *= (float)e / (float)edge;
    return a * sinf(TWO_PI * ph);
}

static void add_tones(pau_spk_t *s)
{
    for (int t = 0; t < PAU_SPK_BLK && s->tone_n; t++) {
        const pau_stim_t st = { .f0 = s->tone[0].hz, .ms = s->tone[0].ms, .dbfs = PAU_TONE_DB };
        s->x[t] += pau_stim_at(&st, (int)s->tone_i, PAU_SPK_FS);
        if (++s->tone_i >= (uint32_t)st.ms * (PAU_SPK_FS / 1000)) {
            s->tone_i = 0;
            s->tone_n--;
            memmove(&s->tone[0], &s->tone[1], s->tone_n * sizeof s->tone[0]);
        }
    }
}

/* ---------- 一块 ---------- */

void pau_spk_run(pau_spk_t *s, const int16_t *in, int16_t *out)
{
    for (int t = 0; t < PAU_SPK_BLK; t++) s->x[t] = pau_biquad(&s->hp, in[t] * (1.0f / 32768.0f));
    add_tones(s);

    const float dv = (s->vol_to - s->vol) / PAU_SPK_BLK;       /* 音量 10 ms 走到位，拖滑条不会「哧啦」响 */
    float v = s->vol, ms = 0;
    for (int t = 0; t < PAU_SPK_BLK; t++) { v += dv; s->x[t] *= v; ms += s->x[t] * s->x[t]; }
    s->vol = s->vol_to;

    /* 按限幅之前的能量算，会略微高估，偏安全 */
    s->ms += (ms / PAU_SPK_BLK - s->ms) * ((float)PAU_SPK_BLK / PAU_SPK_FS);
    const float top = PAU_SPK_AVG_W / PAU_SPK_FS_W, gp = s->ms > top ? sqrtf(top / s->ms) : 1.0f;
    const float dg = (gp - s->gp) / PAU_SPK_BLK;
    float g = s->gp;
    for (int t = 0; t < PAU_SPK_BLK; t++) { g += dg; s->x[t] *= g; }
    s->gp = gp;

    pau_lim_run(&s->lim, s->x, PAU_SPK_BLK);
    for (int t = 0; t < PAU_SPK_BLK; t++) out[2 * t] = out[2 * t + 1] = pau_s16(s->x[t]);
}

void pau_spk_stim(const pau_spk_t *s, const pau_stim_t *st, int i, int16_t *out)
{
    /* 超过上限就整体调小，不削顶：削出来的谐波会被自检当成喇叭失真 */
    const float g = st->dbfs > s->ceil_db ? pau_undb(s->ceil_db - st->dbfs) : 1.0f;
    for (int t = 0; t < PAU_SPK_BLK; t++) {
        out[2 * t] = pau_s16(g * pau_stim_at(st, i + t, PAU_SPK_FS));
        out[2 * t + 1] = st->left_only ? 0 : out[2 * t];
    }
}
