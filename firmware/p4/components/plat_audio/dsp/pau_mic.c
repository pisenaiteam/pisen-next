#include "pau_mic.h"
#include "pn_port.h"
#include <math.h>
#include <string.h>

/* 目标音量、增益上限、爬升速度都待样机定。
 * 量级是这样来的：正常说话 1 m 处约 60 dB SPL，麦克风 −26 dBFS@94 dB SPL，收到约 −60 dBFS，
 * 要放大三四十分贝识别和人耳才好用。说一句只有几秒，增益要爬得快；听记要稳，爬得慢。 */
const pau_profile_t PAU_PROFILE[4] = {
    [PN_MIC_REC]    = { .target_db = -20, .max_gain_db = 40, .rise_db_s = 4,  .best = true },
    [PN_MIC_ASK]    = { .target_db = -18, .max_gain_db = 34, .rise_db_s = 12, .best = false },
    [PN_MIC_LISTEN] = { .target_db = -18, .max_gain_db = 34, .rise_db_s = 8,  .best = true },
};

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

void pau_mic_init(pau_mic_t *m)
{
    memset(m, 0, sizeof *m);
    m->pf = &PAU_PROFILE[PN_MIC_REC];
    m->gain_db = PAU_GAIN_START_DB;
    pau_mic_start(m);
}

void pau_mic_start(pau_mic_t *m)
{
    for (int i = 0; i < PAU_NMIC; i++) pau_hpf_init(&m->hp[i], PAU_FS, PAU_HPF_HZ);
    m->fresh = true;
    m->wn = 0;
    memset(m->wt, 0, sizeof m->wt);
    memset(m->acc, 0, sizeof m->acc);
    m->acc_n = 0;
    m->pick = m->lead = -1;
    m->lead_n = 0;
    m->g = pau_undb(m->gain_db);
    m->speech_db = m->pf->target_db - m->gain_db;
    m->mins_n = m->mins_i = m->cur_n = 0;
    m->active = false;
    pau_lim_init(&m->lim, 40 /* 2.5 ms */, PAU_FS, PAU_MIC_CEIL_DB, 60);
    memset(m->lv, 0, sizeof m->lv);
}

void pau_mic_uses(pau_mic_t *m, uint32_t mask)
{
    for (int u = PN_MIC_REC; u <= PN_MIC_LISTEN; u++)
        if (mask & (1u << u)) { m->pf = &PAU_PROFILE[u]; break; }
    m->gain_db = fminf(m->gain_db, m->pf->max_gain_db);
    if (!m->pf->best) m->pick = -1;
}

/* ---------- 坏麦 ---------- */

/* 一项毛病要连着出现 need 次才算，也要连着正常 need 次才撤销 */
static void vote(pau_mic_t *m, int i, uint8_t what, bool on, int need)
{
    uint8_t *c = &m->cnt[i][what == PAU_BAD_FLAT ? 0 : what == PAU_BAD_COPY ? 1 : 2];
    if (on) {
        if (*c < need) (*c)++;
        if (*c == need) m->bad[i] |= what;
    } else if (*c && --*c == 0) {
        m->bad[i] &= (uint8_t)~what;
    }
}

static void health(pau_mic_t *m, bool freeze)
{
    const float n = PAU_BLK * PAU_HEALTH_BLKS;
    float db[PAU_NMIC];
    for (int i = 0; i < PAU_NMIC; i++) {
        vote(m, i, PAU_BAD_FLAT, m->lo[i] == m->hi[i], PAU_FLAT_N);
        db[i] = pau_ms_db(m->we[i] / n);
    }
    for (int p = 0; p < PAU_NMIC / 2; p++) {
        const float rms = 32768.0f * sqrtf(fmaxf(m->we[2 * p], m->we[2 * p + 1]) / n);
        const float d = 32768.0f * sqrtf(m->wd[p] / n);
        if (rms >= PAU_COPY_MIN_LSB)      /* 分不清是哪一颗坏：两路数据一样，留前一颗就行 */
            vote(m, 2 * p + 1, PAU_BAD_COPY, d <= fmaxf(PAU_COPY_LSB, PAU_COPY_RATIO * rms), PAU_COPY_N);
    }
    if (freeze) return;                   /* 喇叭离四颗麦远近不同，放音时的差别不算数 */
    for (int i = 0; i < PAU_NMIC; i++) {
        if (m->bad[i] & ~PAU_BAD_ODD) continue;
        float o[PAU_NMIC];
        int k = 0;
        for (int j = 0; j < PAU_NMIC; j++) {
            if (j == i || m->bad[j]) continue;
            int at = k++;
            for (; at && o[at - 1] > db[j]; at--) o[at] = o[at - 1];
            o[at] = db[j];
        }
        if (k < 2) continue;              /* 只剩一颗可比时分不出谁坏 */
        const float mid = (o[(k - 1) / 2] + o[k / 2]) * 0.5f;
        if (fmaxf(mid, db[i]) < PAU_ODD_FLOOR_DB) continue;
        vote(m, i, PAU_BAD_ODD, fabsf(db[i] - mid) > PAU_ODD_DB, PAU_ODD_N);
    }
}

uint8_t pau_mic_usable(const pau_mic_t *m)
{
    uint8_t u = 0;
    for (int i = 0; i < PAU_NMIC; i++) if (!m->bad[i]) u |= (uint8_t)(1u << i);
    return u;
}

/* ---------- 选麦。e = 这一块每颗的能量 ---------- */
static void pick(pau_mic_t *m, const float *e, uint8_t usable)
{
    if (m->pick >= 0 && !(usable & (1u << m->pick))) { m->pick = -1; m->lead_n = 0; }
    if (!m->active) return;               /* 安静时比的是麦克风自己的底噪，不能当依据 */
    for (int i = 0; i < PAU_NMIC; i++) m->acc[i] += e[i];
    if (++m->acc_n < (m->pick < 0 ? PAU_PICK_FIRST_BLKS : PAU_PICK_BLKS)) return;
    int b = -1;
    for (int i = 0; i < PAU_NMIC; i++)
        if ((usable & (1u << i)) && (b < 0 || m->acc[i] > m->acc[b])) b = i;
    if (m->pick < 0) {
        m->pick = (int8_t)b;
    } else if (b != m->pick && m->acc[b] > PAU_PICK_RATIO * m->acc[m->pick]) {
        m->lead_n = m->lead == b ? m->lead_n + 1 : 1;
        m->lead = (int8_t)b;
        if (m->lead_n >= PAU_PICK_TIMES) { m->pick = (int8_t)b; m->lead_n = 0; }
    } else {
        m->lead_n = 0;
    }
    memset(m->acc, 0, sizeof m->acc);
    m->acc_n = 0;
}

/* ---------- 自动增益：只在有人说话时动，安静时停住，不会把底噪越拉越响 ---------- */
static void agc(pau_mic_t *m, float ms, bool freeze)
{
    m->active = false;
    if (freeze) return;
    const float lv = pau_ms_db(ms);
    m->cur_min = m->cur_n ? fminf(m->cur_min, lv) : lv;
    float nf = m->cur_min;
    for (int i = 0; i < m->mins_n; i++) nf = fminf(nf, m->mins[i]);
    if (++m->cur_n == PAU_HEALTH_BLKS) {
        m->mins[m->mins_i] = m->cur_min;
        m->mins_i = (m->mins_i + 1) % PAU_FLOOR_N;
        if (m->mins_n < PAU_FLOOR_N) m->mins_n++;
        m->cur_n = 0;
    }
    m->active = lv > nf + PAU_VOICE_DB;
    if (!m->active) return;
    /* 变响跟得快，变轻跟得慢：一句话里的轻音节、突然响起的风扇声，都不该马上把增益拉上去 */
    m->speech_db += (lv - m->speech_db) * (lv > m->speech_db ? 0.25f : m->pf->rise_db_s * (1.0f / 1200));
    const float want = clampf(m->pf->target_db - m->speech_db, PAU_GAIN_MIN_DB, m->pf->max_gain_db);
    m->gain_db += clampf(want - m->gain_db, -PAU_GAIN_FALL_DB_S * 0.01f, m->pf->rise_db_s * 0.01f);
}

/* ---------- 一块 ---------- */
void pau_mic_run(pau_mic_t *m, const int16_t *raw, int16_t *out, bool freeze)
{
    float e[PAU_NMIC];

    if (m->wn == 0) {
        memset(m->we, 0, sizeof m->we);
        memset(m->wd, 0, sizeof m->wd);
        for (int i = 0; i < PAU_NMIC; i++) m->lo[i] = m->hi[i] = raw[i];
    }
    for (int i = 0; i < PAU_NMIC; i++) {
        if (m->fresh) {
            float dc = 0;
            for (int t = 0; t < PAU_BLK; t++) dc += raw[t * PAU_NMIC + i];
            pau_hpf_prime(&m->hp[i], dc / (PAU_BLK * 32768.0f));
        }
        e[i] = 0;
        for (int t = 0; t < PAU_BLK; t++) {
            const int16_t s = raw[t * PAU_NMIC + i];
            if (s < m->lo[i]) m->lo[i] = s;
            if (s > m->hi[i]) m->hi[i] = s;
            const float v = pau_biquad(&m->hp[i], s * (1.0f / 32768.0f));
            m->x[i][t] = v;
            e[i] += v * v;
        }
        m->we[i] += e[i];
    }
    for (int p = 0; p < PAU_NMIC / 2; p++)
        for (int t = 0; t < PAU_BLK; t++) {
            const float d = m->x[2 * p][t] - m->x[2 * p + 1][t];
            m->wd[p] += d * d;
        }
    if (++m->wn == PAU_HEALTH_BLKS) { health(m, freeze); m->wn = 0; }

    /* 合路。换麦、剔除坏麦都是改目标权重，权重在 20 ms 里走过去，听不出切换 */
    const uint8_t ok = pau_mic_usable(m);
    if (m->pf->best && !freeze) pick(m, e, ok);
    const bool one = m->pf->best && m->pick >= 0 && (ok & (1u << m->pick));
    const float share = ok ? 1.0f / (float)__builtin_popcount(ok) : 0;
    memset(m->y, 0, sizeof m->y);
    for (int i = 0; i < PAU_NMIC; i++) {
        const float to = one ? (i == m->pick) : (ok & (1u << i)) ? share : 0;
        const float from = m->fresh ? to : m->wt[i];
        const float end = from + clampf(to - from, -0.5f, 0.5f);
        m->wt[i] = end;
        if (from == 0 && end == 0) continue;
        const float d = (end - from) / PAU_BLK;
        float w = from;
        for (int t = 0; t < PAU_BLK; t++) { w += d; m->y[t] += w * m->x[i][t]; }
    }
    m->fresh = false;

    float ms = 0;
    for (int t = 0; t < PAU_BLK; t++) ms += m->y[t] * m->y[t];
    agc(m, ms / PAU_BLK, freeze);
    const float g1 = pau_undb(m->gain_db), dg = (g1 - m->g) / PAU_BLK;
    for (int t = 0; t < PAU_BLK; t++) { m->g += dg; m->y[t] *= m->g; }
    m->g = g1;
    pau_lim_run(&m->lim, m->y, PAU_BLK);

    ms = 0;
    for (int t = 0; t < PAU_BLK; t++) { out[t] = pau_s16(m->y[t]); ms += m->y[t] * m->y[t]; }
    m->lv[m->lv_i] = ms / PAU_BLK;
    m->lv_i = (m->lv_i + 1) % 10;
}

int pau_mic_level(const pau_mic_t *m)
{
    float ms = 0;
    for (int i = 0; i < 10; i++) ms += m->lv[i];
    const float db = pau_ms_db(ms / 10);
    return db < -96 ? -96 : (int)lroundf(db);
}
