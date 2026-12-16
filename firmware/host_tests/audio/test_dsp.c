#include "pn_test.h"
#include "pau_dsp.h"
#include "sig.h"

/* 数字巴特沃斯的理论响应 */
static double theory(double f, double fc, double fs)
{
    const double k = tan(M_PI * fc / fs) / tan(M_PI * f / fs);
    return -10 * log10(1 + k * k * k * k);
}

PN_TEST(hpf_response_matches_theory)
{
    static const double F[] = { 20, 50, 100, 200, 300, 1000, 3000, 7000 };
    for (size_t k = 0; k < sizeof F / sizeof F[0]; k++) {
        pau_biquad_t q;
        pau_hpf_init(&q, 16000, 100);
        double c = 0, s = 0;
        for (int i = 0; i < 64000; i++) {
            const double y = pau_biquad(&q, (float)(0.5 * sin(2 * M_PI * F[k] * i / 16000)));
            if (i >= 32000) { c += y * cos(2 * M_PI * F[k] * i / 16000); s += y * sin(2 * M_PI * F[k] * i / 16000); }
        }
        const double got = 20 * log10(2 * sqrt(c * c + s * s) / 32000 / 0.5), want = theory(F[k], 100, 16000);
        if (fabs(got - want) > 0.05) printf("  %g Hz 实测 %.3f dB 理论 %.3f dB\n", F[k], got, want);
        CHECK(fabs(got - want) <= 0.05);
    }
}

PN_TEST(hpf_removes_dc_without_thump)
{
    pau_biquad_t q;
    pau_hpf_init(&q, 16000, 100);
    pau_hpf_prime(&q, 0.3f);
    float top = 0;
    for (int i = 0; i < 16000; i++) top = fmaxf(top, fabsf(pau_biquad(&q, 0.3f)));
    CHECK(top < 1e-5f);
    /* 不预置就会有一声 0.3 的「咚」，说明预置确实有用 */
    pau_hpf_init(&q, 16000, 100);
    CHECK(fabsf(pau_biquad(&q, 0.3f)) > 0.25f);
}

PN_TEST(limiter_never_exceeds)
{
    for (int trial = 0; trial < 40; trial++) {
        pau_lim_t l;
        pau_lim_init(&l, 40, 16000, -1, 60);
        float top = 0;
        for (int b = 0; b < 400; b++) {
            float x[160];
            const double a = pow(10, (sig_uni() * 70 - 50) / 20);   /* −50…+20 dBFS 乱跳 */
            for (int i = 0; i < 160; i++) x[i] = (float)(a * (sig_uni() * 2 - 1));
            pau_lim_run(&l, x, 160);
            for (int i = 0; i < 160; i++) top = fmaxf(top, fabsf(x[i]));
        }
        CHECK(top <= pau_undb(-1) * 1.0001f);
        CHECK(top > pau_undb(-1) * 0.9f);      /* 也没有压过头 */
    }
}

PN_TEST(limiter_leaves_quiet_signal_alone)
{
    pau_lim_t l;
    pau_lim_init(&l, 40, 16000, -1, 60);
    float in[1600], out[1600];
    for (int i = 0; i < 1600; i++) in[i] = out[i] = (float)(0.5 * sin(0.3 * i));
    pau_lim_run(&l, out, 1600);
    for (int i = 40; i < 1600; i++) CHECK(out[i] == in[i - 40]);
}

PN_TEST(limiter_recovers)
{
    pau_lim_t l;
    pau_lim_init(&l, 40, 16000, -1, 60);
    float x[1600];
    for (int i = 0; i < 1600; i++) x[i] = 8.0f;                     /* +18 dB */
    pau_lim_run(&l, x, 1600);
    CHECK(fabsf(x[1599] - pau_undb(-1)) < 1e-3f);
    int n = 0;
    for (float last = 0; last < 0.0999f && n < 16000; n += 160) {
        for (int i = 0; i < 160; i++) x[i] = 0.1f;
        pau_lim_run(&l, x, 160);
        last = x[159];
    }
    CHECK(n > 3200 && n < 8000);                                    /* 19 dB ÷ 60 dB/s ≈ 0.32 s */
}

PN_TEST(db_helpers)
{
    CHECK(fabsf(pau_db(1.0f)) < 1e-4f);
    CHECK(fabsf(pau_undb(-20) - 0.1f) < 1e-6f);
    CHECK(fabsf(pau_ms_db(0.5f)) < 1e-4f);                          /* 满幅正弦 = 0 dBFS */
    CHECK(pau_ms_db(0) == PAU_DB_FLOOR);
    CHECK_INT(pau_s16(2.0f), 32767);
    CHECK_INT(pau_s16(-2.0f), -32768);
    CHECK_INT(pau_s16(-0.5f), -16384);
}

PN_MAIN()
