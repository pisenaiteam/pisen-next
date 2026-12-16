#include "pn_test.h"
#include "pau_spk.h"
#include "sig.h"

static pau_spk_t S;
static int T;
static int16_t OUT[PAU_SPK_BLK * 2 * 100];        /* 最近 1 s，左右交错 */

/* 放 sec 秒单音，OUT 里留最后 1 s */
static void play(double hz, double amp, double sec)
{
    int16_t in[PAU_SPK_BLK];
    const int n = (int)(sec * 100);
    for (int b = 0; b < n; b++) {
        for (int i = 0; i < PAU_SPK_BLK; i++, T++) in[i] = sig_s16(amp * sin(2 * M_PI * hz * T / 48000));
        if (n - b > 100) { int16_t o[PAU_SPK_BLK * 2]; pau_spk_run(&S, in, o); }
        else pau_spk_run(&S, in, OUT + (100 - n + b) * PAU_SPK_BLK * 2);
    }
}

static void fresh(uint8_t vol, float ceil_db)
{
    pau_spk_init(&S);
    pau_spk_volume(&S, vol);
    pau_spk_ceil(&S, ceil_db);
    T = 0;
    memset(OUT, 0, sizeof OUT);
}

static int peak(const int16_t *x, int n) { int p = 0; for (int i = 0; i < n; i++) if (abs(x[i]) > p) p = abs(x[i]); return p; }
static double out_db(double hz) { return 20 * log10(sig_tone(OUT, 2, 48000, hz, 48000) + 1e-9); }
static double watt(const int16_t *x, int stride, int n) { const double r = sig_rms_of(x, stride, n); return r * r * PAU_SPK_FS_W; }

PN_TEST(volume_curve)
{
    CHECK(pau_volume_db(0) == PAU_DB_FLOOR);
    CHECK(pau_volume_db(100) == 0);
    for (int p = 2; p <= 100; p++) CHECK(pau_volume_db((uint8_t)p) > pau_volume_db((uint8_t)(p - 1)));
    for (int p = 2; p <= 100; p++) CHECK(pau_volume_db((uint8_t)p) - pau_volume_db((uint8_t)(p - 1)) < 0.6f);   /* 一格不突跳 */
    CHECK(pau_volume_db(255) == 0);
}

PN_TEST(both_channels_carry_the_same_data)
{
    fresh(80, -6);
    play(1000, 0.1, 1);
    for (int i = 0; i < 48000; i++) CHECK(OUT[2 * i] == OUT[2 * i + 1]);
    CHECK(peak(OUT, 96000) > 1000);
}

PN_TEST(gain_and_highpass)
{
    static const struct { double f, want, tol; } K[] = { { 100, -24.1, 0.3 }, { 400, -3.0, 0.2 }, { 1000, -0.1, 0.15 }, { 3000, 0, 0.1 }, { 7000, 0, 0.1 } };
    for (size_t k = 0; k < sizeof K / sizeof K[0]; k++) {
        fresh(50, -6);
        play(K[k].f, 0.1, 2);
        const double g = out_db(K[k].f) + 20 - pau_volume_db(50) - PAU_SPK_BOOST_DB;
        if (fabs(g - K[k].want) > K[k].tol) printf("  %g Hz：%.2f dB\n", K[k].f, g);
        CHECK(fabs(g - K[k].want) <= K[k].tol);
    }
}

PN_TEST(mute_is_exact_zero)
{
    fresh(0, -6);
    play(1000, 0.9, 1);
    CHECK_INT(peak(OUT, 96000), 0);
}

PN_TEST(peak_ceiling_is_never_crossed)
{
    static const float C[] = { -6, -3, -12, 0 };
    for (size_t k = 0; k < 4; k++) {
        fresh(100, C[k]);
        play(1500, 1.0, 2);
        CHECK(peak(OUT, 96000) <= (int)(pau_undb(C[k]) * 32768) + 1);
        CHECK(peak(OUT, 96000) >= (int)(pau_undb(C[k]) * 32768 * 0.8f));
    }
    pau_spk_ceil(&S, 6);                           /* 设成正数也只当 0 */
    CHECK(S.lim.ceil == 1.0f);
}

/* 电量掉档时正放着歌：上限马上生效 */
PN_TEST(ceiling_can_drop_while_playing)
{
    fresh(100, -3);
    play(1500, 1.0, 1);
    pau_spk_ceil(&S, -12);
    play(1500, 1.0, 1);
    CHECK(peak(OUT + PAU_SPK_BLK * 2, 96000 - PAU_SPK_BLK * 2) <= (int)(pau_undb(-12) * 32768) + 1);
}

PN_TEST(average_power_is_capped)
{
    fresh(100, 0);                                 /* 峰值放开到满幅，只剩平均功率管着 */
    play(1500, 1.0, 10);
    const double w = watt(OUT, 2, 48000);
    printf("  满音量满幅正弦连放 10 s：%.2f W（上限 %.2f，额定 0.5）\n", w, PAU_SPK_AVG_W);
    CHECK(w <= PAU_SPK_AVG_W * 1.02);
    fresh(100, 0);
    play(1500, 0.5, 0.1);                          /* 100 ms 的一声不该被压 */
    CHECK(peak(OUT + 99 * PAU_SPK_BLK * 2, PAU_SPK_BLK * 2) > 32000);
}

/* 满幅方波的功率是正弦的两倍，最坏情况 */
PN_TEST(square_wave_is_capped_too)
{
    fresh(100, 0);
    int16_t in[PAU_SPK_BLK], o[PAU_SPK_BLK * 2];
    double e = 0;
    for (int b = 0; b < 1000; b++) {
        for (int i = 0; i < PAU_SPK_BLK; i++, T++) in[i] = (T / 24) & 1 ? 32767 : -32767;
        pau_spk_run(&S, in, o);
        if (b >= 900) e += watt(o, 2, PAU_SPK_BLK) / 100;
    }
    CHECK(e <= PAU_SPK_AVG_W * 1.02);
}

static const int16_t ZERO[PAU_SPK_BLK];
static int run_tones(int blocks)
{
    for (int b = 0; b < blocks; b++) pau_spk_run(&S, ZERO, OUT + b * PAU_SPK_BLK * 2);
    return blocks * PAU_SPK_BLK;
}

PN_TEST(tones)
{
    fresh(100, -3);
    CHECK(pau_spk_tone(&S, 2000, 100));
    CHECK(pau_spk_tone(&S, 0, 50));
    CHECK(pau_spk_tone(&S, 1500, 100));
    run_tones(26);
    CHECK(!pau_spk_toning(&S));
    const int lag = 96;                                             /* 限幅延时 2 ms */
    CHECK(fabs(20 * log10(sig_tone(OUT + 2 * (lag + 960), 2, 2400, 2000, 48000)) - (PAU_TONE_DB + PAU_SPK_BOOST_DB)) < 0.2);
    CHECK_INT(peak(OUT + 2 * (lag + 4800), 2 * 2400), 0);            /* 中间停 50 ms */
    CHECK(sig_tone(OUT + 2 * (lag + 7200 + 960), 2, 2400, 1500, 48000) > 0.5);
    CHECK(abs(OUT[2 * lag + 2]) < 200);                             /* 5 ms 渐强，没有「咔」 */
    CHECK_INT(peak(OUT + 2 * (lag + 12000), 2 * (26 * 480 - 12000 - lag)), 0);

    for (int i = 0; i < PAU_TONE_Q; i++) CHECK(pau_spk_tone(&S, 1000, 20));
    CHECK(!pau_spk_tone(&S, 1000, 20));
    pau_spk_tone_clear(&S);
    CHECK(!pau_spk_toning(&S));
}

PN_TEST(tone_follows_volume)
{
    fresh(50, -3);
    pau_spk_tone(&S, 2000, 500);
    run_tones(50);
    CHECK(fabs(20 * log10(sig_tone(OUT + 2 * 4800, 2, 14400, 2000, 48000)) - (PAU_TONE_DB + PAU_SPK_BOOST_DB + pau_volume_db(50))) < 0.2);
}

PN_TEST(stimulus)
{
    const pau_stim_t one = { .f0 = 1000, .ms = 1000, .dbfs = -20 };
    static int16_t x[48000];
    for (int i = 0; i < 48000; i++) x[i] = pau_s16(pau_stim_at(&one, i, 48000));
    CHECK(fabs(20 * log10(sig_tone(x + 4800, 1, 38400, 1000, 48000)) + 20) < 0.02);
    CHECK(pau_stim_at(&one, 48000, 48000) == 0 && pau_stim_at(&one, -1, 48000) == 0);
    /* 放久了相位也准：5 s 处和理论值比 */
    const pau_stim_t lng = { .f0 = 1777, .ms = 10000, .dbfs = 0 };
    for (int i = 240000; i < 240100; i++) CHECK(fabs(pau_stim_at(&lng, i, 48000) - sin(2 * M_PI * 1777.0 * i / 48000)) < 1e-4);

    /* 扫频：开头接近 f0，结尾接近 f1，两种采样率是同一段波形 */
    const pau_stim_t sw = { .f0 = 800, .f1 = 7000, .ms = 300, .dbfs = -12 };
    int z0 = 0, z1 = 0;
    for (int i = 0; i < 2400; i++) z0 += (pau_stim_at(&sw, 480 + i, 48000) < 0) != (pau_stim_at(&sw, 481 + i, 48000) < 0);
    for (int i = 0; i < 2400; i++) z1 += (pau_stim_at(&sw, 11500 + i, 48000) < 0) != (pau_stim_at(&sw, 11501 + i, 48000) < 0);
    CHECK(z0 * 10 > 950 && z0 * 10 < 1120);                        /* 50 ms 里过零次数 ÷ 2 ÷ 0.05 = 平均频率 */
    CHECK(z1 * 10 > 5200 && z1 * 10 < 5750);
    for (int i = 0; i < 4700; i++) CHECK(fabsf(pau_stim_at(&sw, i, 16000) - pau_stim_at(&sw, 3 * i, 48000)) < 2e-3f);
}

PN_TEST(stimulus_to_amp)
{
    const pau_stim_t both = { .f0 = 1000, .ms = 1000, .dbfs = -20 }, left = { .f0 = 1000, .ms = 1000, .dbfs = -20, .left_only = true };
    fresh(0, -6);                                                  /* 音量是 0 也要放得出来 */
    for (int b = 0; b < 100; b++) pau_spk_stim(&S, &both, b * PAU_SPK_BLK, OUT + b * PAU_SPK_BLK * 2);
    CHECK(fabs(20 * log10(sig_tone(OUT + 9600, 2, 38400, 1000, 48000)) + 20) < 0.02);
    for (int i = 0; i < 48000; i++) CHECK(OUT[2 * i] == OUT[2 * i + 1]);
    for (int b = 0; b < 100; b++) pau_spk_stim(&S, &left, b * PAU_SPK_BLK, OUT + b * PAU_SPK_BLK * 2);
    /* 功放取左右平均：只写一边，两边一平均正好小一半 */
    static int16_t avg[48000];
    for (int i = 0; i < 48000; i++) { CHECK_INT(OUT[2 * i + 1], 0); avg[i] = (int16_t)(OUT[2 * i] / 2); }
    CHECK(fabs(20 * log10(sig_tone(avg + 4800, 1, 38400, 1000, 48000)) + 26) < 0.1);

    const pau_stim_t hot = { .f0 = 1000, .ms = 1000, .dbfs = 0 };
    pau_spk_ceil(&S, -12);
    for (int b = 0; b < 100; b++) pau_spk_stim(&S, &hot, b * PAU_SPK_BLK, OUT + b * PAU_SPK_BLK * 2);
    CHECK(peak(OUT, 96000) <= (int)(pau_undb(-12) * 32768) + 1);
    /* 是调小不是削顶：三次谐波要在 −70 dBc 以下，否则自检会把它当成喇叭失真 */
    const double f1 = 20 * log10(sig_tone(OUT + 9600, 2, 38400, 1000, 48000)), f3 = 20 * log10(sig_tone(OUT + 9600, 2, 38400, 3000, 48000));
    CHECK(fabs(f1 + 12) < 0.02);
    CHECK(f3 - f1 < -70);
}

PN_MAIN()
