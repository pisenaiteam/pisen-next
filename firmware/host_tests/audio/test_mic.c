#include "pn_test.h"
#include "pau_mic.h"
#include "pn_port.h"
#include "sig.h"

#define REC    (1u << PN_MIC_REC)
#define ASK    (1u << PN_MIC_ASK)
#define LISTEN (1u << PN_MIC_LISTEN)

static pau_mic_t M;
static int T;                         /* 现在到第几点 */
static float OUT_TOP;                 /* 输出峰值 */
static double OUT_LV;                 /* 最近一次 run() 最响的 10 ms，均方根 */

typedef double (*src_t)(int mic, double t);

static void fresh(uint32_t uses) { pau_mic_init(&M); pau_mic_uses(&M, uses); T = 0; }

static void run(double sec, src_t src, bool freeze)
{
    int16_t raw[PAU_BLK * 4], out[PAU_BLK];
    OUT_TOP = 0;
    OUT_LV = 0;
    for (int b = 0; b < (int)(sec * 100); b++) {
        for (int i = 0; i < PAU_BLK; i++, T++)
            for (int m = 0; m < 4; m++) raw[i * 4 + m] = sig_s16(src(m, T / 16000.0));
        pau_mic_run(&M, raw, out, freeze);
        for (int i = 0; i < PAU_BLK; i++) OUT_TOP = fmaxf(OUT_TOP, fabsf((float)out[i]) / 32768.0f);
        OUT_LV = fmax(OUT_LV, sig_rms_of(out, 1, PAU_BLK));
    }
}

/* 麦克风自己的底噪：−91 dBFS(A)（08 §3.7），四颗互不相关 */
static double self_noise(void) { return sig_gauss() * sig_rms(-91); }

/* ---------- 频响和增益。freeze 时增益不动，整条链是线性的，可以逐点量 ---------- */
static double F;
static double tone60(int m, double t) { return sig_amp(-60) * sin(2 * M_PI * F * t); }

PN_TEST(chain_frequency_response)
{
    static const struct { double f, lo, hi; } K[] = {
        { 50, -13, -11.5 }, { 100, -3.2, -2.8 }, { 200, -0.4, 0 }, { 1000, -0.2, 0.2 }, { 4000, -0.2, 0.2 }, { 7500, -0.2, 0.2 } };
    for (size_t k = 0; k < sizeof K / sizeof K[0]; k++) {
        F = K[k].f;
        fresh(ASK);
        run(1.0, tone60, true);
        int16_t raw[PAU_BLK * 4], out[PAU_BLK * 100];
        for (int b = 0; b < 100; b++) {
            for (int i = 0; i < PAU_BLK; i++, T++) for (int m = 0; m < 4; m++) raw[i * 4 + m] = sig_s16(tone60(m, T / 16000.0));
            pau_mic_run(&M, raw, out + b * PAU_BLK, true);
        }
        const double g = 20 * log10(sig_tone(out, 1, PAU_BLK * 100, F, 16000)) + 60 - PAU_GAIN_START_DB;
        if (g < K[k].lo || g > K[k].hi) printf("  %g Hz：%.2f dB，应在 %.1f…%.1f\n", F, g, K[k].lo, K[k].hi);
        CHECK(g >= K[k].lo && g <= K[k].hi);
    }
}

/* 声音从右侧来（沿长边方向的位置差，08 §3.7 的坐标），4 kHz 单音 */
static double side4k(int m, double t)
{
    static const double X[4] = { 14.0, 46.0, 3.2, 56.8 };
    return sig_amp(-50) * sin(2 * M_PI * 4000 * (t - X[m] / 343000.0));
}

PN_TEST(why_record_picks_one_mic)
{
    fresh(ASK);                                   /* 四路平均：侧面来的 4 kHz 被抵消掉 */
    run(1, side4k, true);
    const double avg = sig_db(OUT_LV);
    fresh(REC);
    M.pick = 1;                                   /* 选一路：原样保留 */
    run(1, side4k, true);
    const double best = sig_db(OUT_LV);
    printf("  侧面 4 kHz：平均 %.1f dBFS，选一路 %.1f dBFS\n", avg, best);
    CHECK(best - avg > 25);
    CHECK(fabs(best - (-50 + PAU_GAIN_START_DB)) < 0.3);
}

static double front(int m, double t) { return sig_amp(-60) * sin(2 * M_PI * 1000 * t) + sig_gauss() * sig_rms(-70); }
static double hiss(int m, double t) { return sig_gauss() * sig_rms(-70); }

PN_TEST(average_gains_6db_over_one_mic)
{
    double snr[2];
    for (int k = 0; k < 2; k++) {
        fresh(k ? ASK : REC);
        if (!k) M.pick = 0;
        double n = 0, s = 0;
        int16_t raw[PAU_BLK * 4], out[PAU_BLK];
        for (int pass = 0; pass < 2; pass++)
            for (int b = 0; b < 300; b++) {
                for (int i = 0; i < PAU_BLK; i++, T++)
                    for (int m = 0; m < 4; m++) raw[i * 4 + m] = sig_s16((pass ? front : hiss)(m, T / 16000.0));
                pau_mic_run(&M, raw, out, true);
                const double r = sig_rms_of(out, 1, PAU_BLK);
                if (b > 20) *(pass ? &s : &n) += r * r;
            }
        snr[k] = 10 * log10((s - n) / n);
    }
    printf("  单颗信噪比 %.1f dB，四颗平均 %.1f dB\n", snr[0], snr[1]);
    CHECK(fabs(snr[1] - snr[0] - 6.0) < 0.5);
}

/* ---------- 自动增益 ---------- */
static double GAP;                                /* 说话声比满幅低多少 */
static double talk(int m, double t) { return sig_speech(t) * sig_rms(GAP) + self_noise() + sig_gauss() * sig_rms(GAP - 25); }
static double room(int m, double t) { return self_noise() + sig_gauss() * sig_rms(-82); }
static double boom(int m, double t) { return sig_speech(t) * sig_rms(-14); }

PN_TEST(agc_reaches_target_at_every_distance)
{
    static const struct { uint32_t use; double in, sec, want; } K[] = {
        { REC, -60, 20, -20 }, { REC, -45, 15, -20 }, { REC, -30, 10, -20 },
        { ASK, -50, 4, -18 }, { ASK, -35, 3, -18 }, { LISTEN, -40, 5, -18 } };
    for (size_t k = 0; k < sizeof K / sizeof K[0]; k++) {
        fresh(K[k].use);
        GAP = K[k].in;
        run(K[k].sec, talk, false);
        run(3.2, talk, false);
        const double db = sig_db(OUT_LV);
        printf("  用途 %u 输入 %.0f dBFS → 最响处 %.1f dBFS（目标 %.0f），增益 %.1f dB\n", K[k].use, GAP, db, K[k].want, M.gain_db);
        CHECK(fabs(db - K[k].want) < 5);
        CHECK(OUT_TOP <= pau_undb(PAU_MIC_CEIL_DB) * 1.001f);
    }
}

PN_TEST(agc_holds_in_silence)
{
    fresh(REC);
    GAP = -55;
    run(15, talk, false);
    const float g = M.gain_db;
    run(1, room, false);
    run(30, room, false);
    CHECK(fabsf(M.gain_db - g) < 0.5f);
    CHECK(sig_db(OUT_LV) < -40);                  /* 底噪没有被越拉越响 */
}

PN_TEST(agc_does_not_chase_steady_noise)
{
    fresh(REC);
    GAP = -55;
    run(10, talk, false);
    const float g = M.gain_db;
    GAP = -300;                                   /* 风扇一类的稳定噪声突然出现，没人说话 */
    run(1.6, hiss, false);                        /* 底噪估计要 1.5 s 才认出来，这段时间里会误涨几分贝 */
    const float g1 = M.gain_db;
    CHECK(g1 - g < 6.5f);
    run(20, hiss, false);
    CHECK(fabsf(M.gain_db - g1) < 0.1f);          /* 认出来以后不再涨 */
}

PN_TEST(agc_ignores_own_speaker)
{
    fresh(ASK);
    GAP = -50;
    run(4, talk, false);
    const float g = M.gain_db;
    run(10, boom, true);                          /* 喇叭在说话，很响 */
    CHECK(M.gain_db == g);
    CHECK(OUT_TOP <= pau_undb(PAU_MIC_CEIL_DB) * 1.001f);
}

PN_TEST(shout_after_whisper_does_not_clip)
{
    fresh(REC);
    GAP = -62;
    run(20, talk, false);
    CHECK(M.gain_db > 35);
    run(3, boom, false);
    CHECK(OUT_TOP <= pau_undb(PAU_MIC_CEIL_DB) * 1.001f);
    CHECK(M.gain_db < 10);
}

PN_TEST(gain_carries_over_to_next_session)
{
    fresh(ASK);
    GAP = -38;
    run(6, talk, false);
    const float g = M.gain_db;
    pau_mic_start(&M);
    CHECK(M.gain_db == g);
    pau_mic_uses(&M, ASK);
    CHECK(M.gain_db == g);
}

/* ---------- 坏麦 ---------- */
static uint32_t DEAD;                             /* 哪些麦一动不动 */
static int COPY = -1;                             /* 这颗照抄同线的另一颗 */
static int LOUD = -1; static double LOUD_DB;      /* 这颗偏响或偏轻多少 */
static double faulty(int m, double t)
{
    static double v[4];
    if (DEAD & (1u << m)) return 0.01;            /* 卡在一个固定值上 */
    v[m] = sig_speech(t) * sig_rms(-45) + sig_gauss() * sig_rms(-72) + self_noise();
    if (m == LOUD) v[m] *= pow(10, LOUD_DB / 20);
    if (m == COPY) v[m] = v[m - 1];
    return v[m];
}
static void good(void) { DEAD = 0; COPY = LOUD = -1; }

PN_TEST(dead_line_is_dropped_in_half_a_second)
{
    good();
    DEAD = 0xC;                                   /* MK3、MK4 那根线断了 */
    fresh(ASK);
    run(0.45, faulty, false);
    CHECK_INT(pau_mic_usable(&M), 0xF);
    run(0.15, faulty, false);
    CHECK_INT(pau_mic_usable(&M), 0x3);
    CHECK_INT(M.bad[2], PAU_BAD_FLAT);
    run(0.05, faulty, false);
    CHECK(fabsf(M.wt[0] - 0.5f) < 1e-6f && M.wt[3] == 0);   /* 剩下两颗分摊，音量不掉 */
    good();
    run(0.6, faulty, false);
    CHECK_INT(pau_mic_usable(&M), 0xF);           /* 恢复了就放回来 */
}

PN_TEST(copied_mic_is_dropped)
{
    good();
    COPY = 1;
    fresh(ASK);
    run(0.9, faulty, false);
    CHECK_INT(pau_mic_usable(&M), 0xF);
    run(0.3, faulty, false);
    CHECK_INT(pau_mic_usable(&M), 0xD);
    CHECK_INT(M.bad[1], PAU_BAD_COPY);
    good();
    run(1.2, faulty, false);
    CHECK_INT(pau_mic_usable(&M), 0xF);
}

/* 安静房间里只有一点低频，两颗好麦收到的几乎一样，只差各自的底噪。不许当成「照抄」 */
static double rumble(int m, double t) { return sig_amp(-72) * sin(2 * M_PI * 130 * t) + self_noise(); }

PN_TEST(two_good_mics_in_quiet_room_are_not_copies)
{
    fresh(REC);
    for (int i = 0; i < 60; i++) { run(1, rumble, false); CHECK_INT(pau_mic_usable(&M), 0xF); }
}

PN_TEST(noisy_or_covered_mic_is_dropped)
{
    static const double DB[] = { 20, -20 };
    for (int k = 0; k < 2; k++) {
        good();
        LOUD = 2; LOUD_DB = DB[k];
        fresh(ASK);
        run(8, faulty, false);
        CHECK_INT(pau_mic_usable(&M), 0xB);
        CHECK_INT(M.bad[2], PAU_BAD_ODD);
        good();
        run(8, faulty, false);
        CHECK_INT(pau_mic_usable(&M), 0xF);
    }
}

PN_TEST(small_mismatch_is_fine)
{
    good();
    LOUD = 3; LOUD_DB = 5;
    fresh(REC);
    run(15, faulty, false);
    CHECK_INT(pau_mic_usable(&M), 0xF);
    good();
}

PN_TEST(all_dead_gives_silence_not_garbage)
{
    good();
    DEAD = 0xF;
    fresh(REC);
    run(1, faulty, false);
    CHECK_INT(pau_mic_usable(&M), 0);
    run(0.5, faulty, false);
    CHECK(OUT_TOP == 0);
    CHECK_INT(pau_mic_level(&M), -96);
    good();
}

/* ---------- 选麦 ---------- */
PN_TEST(pick_follows_the_call_assistant_rule)
{
    good();
    LOUD = 1; LOUD_DB = 6;
    fresh(REC);
    run(1.5, faulty, false);
    CHECK_INT(M.pick, -1);                        /* 没攒够 2 s 说话声，先用平均 */
    run(4, faulty, false);
    CHECK_INT(M.pick, 1);
    run(0.1, faulty, false);
    CHECK(M.wt[1] == 1.0f && M.wt[0] == 0);

    LOUD = 2;                                     /* 换成 MK3 响：要连续 3 次（3 s 说话声）才换 */
    run(2.0, faulty, false);
    CHECK_INT(M.pick, 1);
    run(6, faulty, false);
    CHECK_INT(M.pick, 2);

    LOUD = 0; LOUD_DB = 2;                        /* 只响 2 dB，不换 */
    run(12, faulty, false);
    CHECK_INT(M.pick, 2);
    good();
}

static double uneven_noise(int m, double t) { return sig_gauss() * sig_rms(m == 3 ? -70 : -80); }

PN_TEST(pick_ignores_noise_when_nobody_talks)
{
    fresh(LISTEN);
    run(20, uneven_noise, false);
    CHECK_INT(M.pick, -1);
}

PN_TEST(picked_mic_dies_falls_back)
{
    good();
    LOUD = 3; LOUD_DB = 6;
    fresh(REC);
    run(6, faulty, false);
    CHECK_INT(M.pick, 3);
    DEAD = 0xC;
    run(0.7, faulty, false);
    CHECK_INT(M.pick, -1);
    CHECK(M.wt[3] == 0 && M.wt[0] > 0 && M.wt[1] > 0);
    good();
}

/* 换麦时不能有「咔」声：同一个正弦，换麦前后每点变化量不该突然变大 */
PN_TEST(switching_is_click_free)
{
    fresh(REC);
    F = 200;
    M.pick = 0;
    run(0.5, tone60, true);
    int16_t raw[PAU_BLK * 4], out[PAU_BLK * 10];
    for (int b = 0; b < 10; b++) {
        if (b == 3) M.pick = 2;
        for (int i = 0; i < PAU_BLK; i++, T++)
            for (int m = 0; m < 4; m++) raw[i * 4 + m] = sig_s16(tone60(m, T / 16000.0) * (m == 2 ? 0.5 : 1));
        pau_mic_run(&M, raw, out + b * PAU_BLK, true);
    }
    const double amp = sig_amp(-60 + PAU_GAIN_START_DB) * 32768, step = amp * 2 * M_PI * 200 / 16000;
    for (int i = 1; i < PAU_BLK * 10; i++) CHECK(abs(out[i] - out[i - 1]) < step * 1.3 + 3);
}

PN_TEST(record_settings_win)
{
    fresh(LISTEN | ASK | REC);
    CHECK(M.pf == &PAU_PROFILE[PN_MIC_REC]);
    pau_mic_uses(&M, LISTEN | ASK);
    CHECK(M.pf == &PAU_PROFILE[PN_MIC_ASK]);
    pau_mic_uses(&M, LISTEN);
    CHECK(M.pf == &PAU_PROFILE[PN_MIC_LISTEN]);
}

PN_TEST(level_meter)
{
    fresh(ASK);
    F = 1000;
    run(0.3, tone60, true);
    CHECK_INT(pau_mic_level(&M), (int)(-60 + PAU_GAIN_START_DB));
    pau_mic_init(&M);
    CHECK_INT(pau_mic_level(&M), -96);
}

PN_MAIN()
