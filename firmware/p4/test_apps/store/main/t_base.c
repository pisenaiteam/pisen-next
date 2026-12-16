/* 线程、小数据、密码学 */
#include "t.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "plat_crypto.h"
#include "plat_jobs.h"
#include "plat_kv.h"
#include "vectors.h"

bool t_pump(uint32_t ms);

void t_fill(uint8_t *p, size_t n, uint32_t off, uint32_t seed)
{
    for (size_t i = 0; i < n; i++, off++) p[i] = (uint8_t)(((off >> 2) * 2654435761u ^ seed * 40503u) >> (8 * (off & 3)));
}
bool t_same(const uint8_t *p, size_t n, uint32_t off, uint32_t seed)
{
    uint8_t w;
    for (size_t i = 0; i < n; i++) { t_fill(&w, 1, off + i, seed); if (p[i] != w) { printf("  第 %lu 字节不对\n", (unsigned long)(off + i)); return false; } }
    return true;
}

/* ---------- 线程 ---------- */
static int s_seen[PLAT_JOBS_CAP + 4], s_nseen, s_ndone;
static TaskHandle_t s_main;
static SemaphoreHandle_t s_gate;
static void w_gate(void *a) { xSemaphoreTake(s_gate, portMAX_DELAY); }
static void w_note(void *a) { s_seen[s_nseen++] = (int)(intptr_t)a; }
static void d_note(void *a) { if (xTaskGetCurrentTaskHandle() == s_main) s_ndone++; }

void t_jobs(void)
{
    printf("== 工作线程\n");
    s_main = xTaskGetCurrentTaskHandle();
    s_gate = xSemaphoreCreateBinary();
    T_EQ(plat_jobs_submit(NULL, PN_LANE_DIAG, w_gate, d_note, NULL), PN_OK);
    for (int i = 1; i < PLAT_JOBS_CAP; i++) T_EQ(plat_jobs_submit(NULL, PN_LANE_DIAG, w_note, d_note, (void *)(intptr_t)i), PN_OK);
    T_EQ(plat_jobs_submit(NULL, PN_LANE_DIAG, w_note, d_note, NULL), PN_E_AGAIN);
    vTaskDelay(pdMS_TO_TICKS(20));
    plat_jobs_stat_t s;
    plat_jobs_stats(PN_LANE_DIAG, &s);
    T(s.book.busy_since > 0); T_EQ(s.book.pending, PLAT_JOBS_CAP);
    xSemaphoreGive(s_gate);
    while (s_ndone < PLAT_JOBS_CAP && t_pump(1000)) { }       /* 收件的队列只有 8 格，线程那边得一直重投 */
    T_EQ(s_ndone, PLAT_JOBS_CAP); T_EQ(s_nseen, PLAT_JOBS_CAP - 1);
    for (int i = 0; i < s_nseen; i++) T_EQ(s_seen[i], i + 1);
    plat_jobs_stats(PN_LANE_DIAG, &s);
    T_EQ(s.book.rejected, 1); T_EQ(s.book.max_pending, PLAT_JOBS_CAP); T_EQ(s.book.pending, 0); T_EQ(s.book.busy_since, 0); T(s.book.max_run_ms >= 15);
    T_EQ(plat_jobs_submit(NULL, PN_LANE_COUNT, w_note, NULL, NULL), PN_E_ARG);
}

/* ---------- 小数据 ---------- */
void t_kv(void *u)
{
    const pn_kv_port_t *kv = plat_kv_port();
    uint8_t a[64], b[64];
    size_t n = sizeof b;
    t_fill(a, sizeof a, 0, 7);
    kv->del(NULL, "t_a");
    T_EQ(kv->get(NULL, "t_a", b, &n), PN_E_NOTFOUND);
    T_EQ(kv->del(NULL, "t_a"), PN_E_NOTFOUND);
    T_EQ(kv->set(NULL, "t_a", a, 40), PN_OK);
    T_EQ(kv->set(NULL, "t_fifteen_chars", a, 1), PN_OK);
    T_EQ(kv->set(NULL, "t_sixteen__chars", a, 1), PN_E_ARG);
    n = sizeof b; T_EQ(kv->get(NULL, "t_a", b, &n), PN_OK); T_EQ(n, 40); T(!memcmp(a, b, 40));
    n = 39; T_EQ(kv->get(NULL, "t_a", b, &n), PN_E_TOOBIG);
    T_EQ(kv->set(NULL, "t_a", a, 64), PN_OK);
    n = sizeof b; T_EQ(kv->get(NULL, "t_a", b, &n), PN_OK); T_EQ(n, 64);
    static const char *const KEEP[] = { "t_step", "t_a" };
    T_EQ(kv->wipe(NULL, KEEP, 2), PN_OK);
    n = sizeof b; T_EQ(kv->get(NULL, "t_fifteen_chars", b, &n), PN_E_NOTFOUND);
    n = sizeof b; T_EQ(kv->get(NULL, "t_a", b, &n), PN_OK);
    T_EQ(kv->del(NULL, "t_a"), PN_OK);
}

/* ---------- 密码学 ---------- */
void t_crypto(void *u)
{
    const pn_crypto_port_t *c = plat_crypto_port();
    uint8_t want[128], out[128], key[32], iv[12], aad[20], pt[64], pub[64], sig[64], h[32];
    v_hex(V_SHA, want);
    T_EQ(c->sha256(NULL, V_SHA_MSG, 3, out), PN_OK); T(!memcmp(out, want, 32));
    void *s = c->sha256_new(NULL);
    T_EQ(c->sha256_add(NULL, s, "a", 1), PN_OK); T_EQ(c->sha256_add(NULL, s, "bc", 2), PN_OK);
    T_EQ(c->sha256_end(NULL, s, out), PN_OK); T(!memcmp(out, want, 32));
    v_hex(V_HMAC, want);
    T_EQ(c->hmac(NULL, (const uint8_t *)V_HMAC_KEY, 4, V_HMAC_MSG, strlen(V_HMAC_MSG), out), PN_OK); T(!memcmp(out, want, 32));

    v_hex(V_EC_PUB, pub); v_hex(V_EC_SIG, sig);
    c->sha256(NULL, V_EC_MSG, strlen(V_EC_MSG), h);
    int64_t t0 = esp_timer_get_time();
    T_EQ(c->p256_verify(NULL, pub, h, sig), PN_OK);
    int64_t t1 = esp_timer_get_time();
    sig[63] ^= 1; T_EQ(c->p256_verify(NULL, pub, h, sig), PN_E_SIG); sig[63] ^= 1;
    h[0] ^= 1; T_EQ(c->p256_verify(NULL, pub, h, sig), PN_E_SIG);
    pub[0] ^= 1; T(c->p256_verify(NULL, pub, h, sig) != PN_OK);        /* 不在曲线上的公钥 */

    v_hex(V_GCM_KEY, key); v_hex(V_GCM_IV, iv);
    size_t na = v_hex(V_GCM_AAD, aad), np = v_hex(V_GCM_PT, pt), nc = v_hex(V_GCM_CT, want);
    T_EQ(c->gcm_seal(NULL, key, iv, aad, na, pt, np, out), PN_OK); T_EQ(nc, np + 16); T(!memcmp(out, want, nc));
    T_EQ(c->gcm_open(NULL, key, iv, aad, na, want, nc, out), PN_OK); T(!memcmp(out, pt, np));
    want[0] ^= 1; T_EQ(c->gcm_open(NULL, key, iv, aad, na, want, nc, out), PN_E_SIG); want[0] ^= 1;
    T_EQ(c->gcm_open(NULL, key, iv, aad, na - 1, want, nc, out), PN_E_SIG);
    T_EQ(c->gcm_open(NULL, key, iv, aad, na, want, 15, out), PN_E_ARG);
    T_EQ(c->gcm_seal(NULL, key, iv, NULL, 0, NULL, 0, out), PN_OK);    /* 空正文也要有标签 */
    T_EQ(c->gcm_open(NULL, key, iv, NULL, 0, out, 16, NULL), PN_OK);

    uint8_t r1[32] = { 0 }, r2[32] = { 0 };
    c->random(NULL, r1, 32); c->random(NULL, r2, 32); T(memcmp(r1, r2, 32));

    enum { BIG = 256 * 1024 };
    uint8_t *big = plat_psram(BIG + 16);
    int64_t t2 = esp_timer_get_time();
    T_EQ(c->sha256(NULL, big, BIG, out), PN_OK);
    int64_t t3 = esp_timer_get_time();
    T_EQ(c->gcm_seal(NULL, key, iv, NULL, 0, big, BIG, big), PN_OK);   /* 原地加密 */
    int64_t t4 = esp_timer_get_time();
    T_EQ(c->gcm_open(NULL, key, iv, NULL, 0, big, BIG + 16, big), PN_OK);
    bool zero = true;
    for (int i = 0; i < BIG; i++) zero &= !big[i];
    T(zero);
    plat_free(big);
    printf("   验签 %lld us；256 KB（PSRAM）哈希 %lld us，GCM 加密 %lld us\n", (long long)(t1 - t0), (long long)(t3 - t2), (long long)(t4 - t3));
}
