#include "pn_test.h"
#include "pau_meas.h"
#include "sig.h"

#define N 32000
static int16_t R[N * 4];
static int16_t X[N];

static void sine(double hz, double dbfs, double dc)
{
    for (int i = 0; i < N; i++) X[i] = sig_s16(dc + sig_amp(dbfs) * sin(2 * M_PI * hz * i / 16000));
}

PN_TEST(basic_numbers)
{
    sine(1000, -26, 0.05);                        /* 94 dB SPL 时的标称输出（08 §3.7） */
    CHECK(fabsf(pau_meas_dc(X, 1, N) - 0.05f) < 1e-4f);
    CHECK(fabsf(pau_meas_rms_db(X, 1, N) + 26) < 0.02f);
    CHECK(fabsf(pau_meas_tone_db(X, 1, N, 1000) + 26) < 0.02f);
    CHECK(pau_meas_tone_db(X, 1, N, 1500) < -90);
    CHECK(pau_meas_clip(X, 1, N) == 0);
    sine(1000, 6, 0);
    CHECK(pau_meas_clip(X, 1, N) > 0.5f);
    memset(X, 0, sizeof X);
    CHECK(pau_meas_rms_db(X, 1, N) == PAU_DB_FLOOR);
}

/* 和 IEC 61672-1 表 2 的 A 计权标准值比 */
PN_TEST(a_weighting)
{
    static const struct { double f, a; } K[] = { { 100, -19.1 }, { 200, -10.9 }, { 500, -3.2 }, { 1000, 0 }, { 2000, 1.2 }, { 4000, 1.0 }, { 6300, -0.1 } };
    for (size_t k = 0; k < sizeof K / sizeof K[0]; k++) {
        sine(K[k].f, -30, 0);
        const double got = pau_meas_dba(X, 1, N) + 30;
        if (fabs(got - K[k].a) > 0.5) printf("  %g Hz：%.2f dB，标准 %.1f\n", K[k].f, got, K[k].a);
        CHECK(fabs(got - K[k].a) <= 0.5);         /* 100 Hz 处谱线间隔 31 Hz，误差主要来自这里 */
    }
}

PN_TEST(quiet_mic_noise_reads_right)
{
    /* 白噪声总音量 −88 dBFS。0–8 kHz 白噪声的 A 计权比不计权低 1 dB 左右 */
    for (int i = 0; i < N; i++) X[i] = sig_s16(sig_gauss() * sig_rms(-88));
    const float flat = pau_meas_rms_db(X, 1, N), a = pau_meas_dba(X, 1, N);
    printf("  底噪：不计权 %.1f，A 计权 %.1f dBFS\n", flat, a);
    CHECK(fabsf(flat + 88) < 1.5f);               /* 含 16 位取整噪声 */
    CHECK(a < flat + 0.5f && a > flat - 2.0f);
}

PN_TEST(finds_motor_peak)
{
    for (int i = 0; i < N; i++) X[i] = sig_s16(sig_amp(-45) * sin(2 * M_PI * 231 * i / 16000) + sig_gauss() * sig_rms(-60));
    float hz = 0;
    const float db = pau_meas_peak(X, 1, N, 167, 283, 1, &hz);
    CHECK(fabsf(hz - 231) <= 1);
    CHECK(fabsf(db + 45) < 0.3f);
}

PN_TEST(correlation_and_fractional_delay)
{
    static double w[N + 64];
    for (int i = 0; i < N + 64; i++) w[i] = sig_speech(i / 16000.0);
    static const double D[] = { 0, 1.0, 1.37, -2.6, 3.0 };
    for (size_t k = 0; k < sizeof D / sizeof D[0]; k++) {
        for (int i = 0; i < 16000; i++) {
            R[i * 2] = sig_s16(0.1 * sig_speech((i + 32) / 16000.0));
            R[i * 2 + 1] = sig_s16(0.07 * sig_speech((i + 32 - D[k]) / 16000.0) + sig_gauss() * 0.0005);
        }
        float lag = 99;
        const float c = pau_meas_corr(R, R + 1, 2, 16000, 8, &lag);
        if (fabs(lag - D[k]) > 0.15) printf("  延时 %.2f 量成 %.2f\n", D[k], lag);
        CHECK(c > 0.9f);                          /* 差半个点时高频对不齐，到不了 1 */
        CHECK(fabs(lag - D[k]) <= 0.15);
    }
    for (int i = 0; i < 32000; i++) R[i] = sig_s16(sig_gauss() * 0.01);
    CHECK(fabsf(pau_meas_corr(R, R + 1, 2, 16000, 8, NULL)) < 0.05f);
}

static void mics(double level, double noise)
{
    for (int i = 0; i < N; i++)
        for (int m = 0; m < 4; m++) R[i * 4 + m] = sig_s16(sig_speech(i / 16000.0) * sig_rms(level) + sig_gauss() * sig_rms(noise));
}

PN_TEST(mic_verdicts)
{
    pau_mics_rep_t r;
    pau_mic_lim_t lim = PAU_MIC_LIM;

    mics(-45, -80);
    pau_meas_mics(R, N, &lim, &r);
    CHECK(r.ok);
    CHECK(r.spread_db < 0.5f);
    CHECK(r.diff_lsb[0] > 2 && r.corr[0] > 0.9f);

    for (int i = 0; i < N; i++) R[i * 4 + 2] = R[i * 4 + 3] = 0;   /* MK3、MK4 那根线断 */
    pau_meas_mics(R, N, &lim, &r);
    CHECK(!r.ok && r.mic[0].st == PAU_M_OK && r.mic[2].st == PAU_M_DEAD && r.mic[3].st == PAU_M_DEAD);

    mics(-45, -80);
    for (int i = 0; i < N; i++) R[i * 4 + 1] = R[i * 4];           /* MK1、MK2 有一颗没工作 */
    pau_meas_mics(R, N, &lim, &r);
    CHECK(!r.ok && r.mic[0].st == PAU_M_COPY && r.mic[1].st == PAU_M_COPY && r.mic[2].st == PAU_M_OK);
    CHECK(r.diff_lsb[0] == 0);

    mics(-45, -80);
    for (int i = 0; i < N; i++) R[i * 4 + 3] = (int16_t)(R[i * 4 + 3] / 4);
    pau_meas_mics(R, N, &lim, &r);
    CHECK(!r.ok && r.mic[3].st == PAU_M_SPREAD && r.mic[0].st == PAU_M_OK);
    CHECK(fabsf(r.spread_db - 12) < 0.5f);

    mics(-45, -80);
    for (int i = 0; i < N; i++) R[i * 4 + 1] = (int16_t)(R[i * 4 + 1] + 6000);
    pau_meas_mics(R, N, &lim, &r);
    CHECK(r.mic[1].st == PAU_M_DC);

    mics(6, -80);
    pau_meas_mics(R, N, &lim, &r);
    CHECK(r.mic[0].st == PAU_M_CLIP);

    mics(-200, -80);                                               /* 底噪 −80，超了 −85 */
    pau_meas_mics(R, N, &lim, &r);
    CHECK(r.ok);                                                   /* 没说环境安静就不判底噪 */
    lim.quiet = true;
    pau_meas_mics(R, N, &lim, &r);
    CHECK(r.mic[0].st == PAU_M_NOISY);
    mics(-200, -90);
    pau_meas_mics(R, N, &lim, &r);
    CHECK(r.ok);
}

/* 两颗好麦，只有各自的底噪：不许判成「照抄」 */
PN_TEST(self_noise_alone_is_not_a_copy)
{
    pau_mics_rep_t r;
    mics(-200, -91);
    pau_meas_mics(R, N, &PAU_MIC_LIM, &r);
    printf("  好麦安静时两路相减 %.2f LSB（判据 %.1f）\n", r.diff_lsb[0], PAU_COPY_LSB);
    CHECK(r.ok);
    CHECK(r.diff_lsb[0] > 2 * PAU_COPY_LSB * 0.8f);
}

PN_TEST(knock_location)
{
    for (int who = 0; who < 4; who++) {
        mics(-200, -75);
        for (int m = 0; m < 4; m++)
            for (int i = 0; i < 400; i++)
                R[(8000 + i) * 4 + m] = sig_s16((m == who ? 0.3 : 0.1) * exp(-i / 80.0) * sin(0.6 * i));
        float margin = 0;
        CHECK_INT(pau_meas_loudest(R, N, &margin), who);
        CHECK(margin > 8 && margin < 11);
    }
}

/* ---------- 喇叭回路 ---------- */
static int16_t REF[4800];
static const pau_stim_t SWEEP = { .f0 = 800, .f1 = 7000, .ms = 300, .dbfs = -12 };

static void room(uint32_t hears, double loss_db, double noise, double delay_ms)
{
    /* 到 MK1–4 的直达声：0.29、0.27、0.25、0.22 ms（05 §4.15 推算） */
    static const double D[4] = { 0.29, 0.27, 0.25, 0.22 };
    for (int i = 0; i < 12000; i++)
        for (int m = 0; m < 4; m++) {
            const double t = i / 16.0 - delay_ms - D[m];
            double v = 0;
            if ((hears & (1u << m)) && t >= 0)
                v = pow(10, -loss_db / 20) * (pau_stim_at(&SWEEP, (int)(t * 48), 48000) + 0.3 * pau_stim_at(&SWEEP, (int)((t - 1.3) * 48), 48000));
            R[i * 4 + m] = sig_s16(v + sig_gauss() * sig_rms(noise));
        }
}

PN_TEST(speaker_loop)
{
    pau_loop_rep_t r;
    room(0xF, 35, -62, 53.0);
    pau_meas_loop(R, 12000, &SWEEP, &PAU_LOOP_LIM, REF, &r);
    CHECK_INT(r.heard, 0xF);
    printf("  扫频回路：相关 %.2f %.2f %.2f %.2f，延时 %.2f %.2f %.2f %.2f ms\n",
           r.corr[0], r.corr[1], r.corr[2], r.corr[3], r.lag_ms[0], r.lag_ms[1], r.lag_ms[2], r.lag_ms[3]);
    for (int m = 0; m < 4; m++) CHECK(fabsf(r.lag_ms[m] - 53.25f) < 0.1f);
    CHECK(r.lag_ms[0] > r.lag_ms[3]);                              /* MK1 最远，MK4 最近 */

    room(0xB, 35, -62, 53.0);                                      /* 只有 MK3 听不见 → 麦的问题 */
    pau_meas_loop(R, 12000, &SWEEP, &PAU_LOOP_LIM, REF, &r);
    CHECK_INT(r.heard, 0xB);

    room(0, 35, -62, 53.0);                                        /* 都听不见 → 喇叭没装或功放没开 */
    pau_meas_loop(R, 12000, &SWEEP, &PAU_LOOP_LIM, REF, &r);
    CHECK_INT(r.heard, 0);
    for (int m = 0; m < 4; m++) CHECK(r.corr[m] < 0.1f);

    room(0xF, 35, -50, 53.0);                                      /* 环境吵：噪声比回声还响 */
    pau_meas_loop(R, 12000, &SWEEP, &PAU_LOOP_LIM, REF, &r);
    printf("  信号 −47、噪声 −50 dBFS：相关 %.2f\n", r.corr[0]);
    CHECK_INT(r.heard, 0xF);
}

PN_TEST(harmonics)
{
    for (int i = 0; i < N; i++) X[i] = sig_s16(0.1 * sin(2 * M_PI * 1000 * i / 16000) + 0.001 * sin(2 * M_PI * 2000 * i / 16000) + sig_gauss() * 1e-4);
    const float d2 = pau_meas_tone_db(X, 1, N, 2000) - pau_meas_tone_db(X, 1, N, 1000);
    CHECK(fabsf(d2 + 40) < 0.3f);
}

PN_MAIN()
