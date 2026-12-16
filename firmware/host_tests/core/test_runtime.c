/* 运行时：事件、定时、派活、小文件、断电 */
#include "fake.h"
#include <pthread.h>

/* ---------- 一个测试用的模块，借用 pn_mod_home 的位置 ---------- */
typedef struct { int n_ev, n_min, n_day, n_bus, fills; pn_timer_t t1, t2; int hits1, hits2; int order[8], n_order; int val; } st_t;
static st_t *S(fake_t *f) { return pn_state(f->c, &pn_mod_home); }
static cJSON *enc(pn_core_t *c, void *p) { cJSON *o = cJSON_CreateObject(); cJSON_AddNumberToObject(o, "val", ((st_t *)p)->val); return o; }
static int init(pn_core_t *c, void *p)
{
    st_t *s = p; cJSON *j = pn_store_read(c, "mod");
    s->val = (int)pn_jn(j, "val", -1); cJSON_Delete(j);
    pn_store_bind(c, "mod", enc, s);
    return 0;
}
static void on_ev(pn_core_t *c, void *p, const pn_ev_t *e) { ((st_t *)p)->n_ev++; }
static void on_bus(pn_core_t *c, void *p, const pn_bus_t *b) { st_t *s = p; s->n_bus++; if (b->id == PN_BUS_TICK_MIN) s->n_min++; if (b->id == PN_BUS_DAY) s->n_day++; if (b->id == PN_BUS_SETTINGS && s->n_order < 8) s->order[s->n_order++] = b->n; }
static bool on_in(pn_core_t *c, void *p, const pn_intent_t *in) { if (in->type == PN_IN_UNDO) { pn_touch_page(c, PN_PG_HOME); return true; } return false; }
static void fill(pn_core_t *c, void *p, pn_model_t *m, pn_page_t pg, pn_overlay_t ov) { st_t *s = p; s->fills++; PN_FMT(m->home.pill, "第 %d 次", s->fills); }
const pn_module_t pn_mod_home = { .name = "test", .state_size = sizeof(st_t), .pages = 1ULL << PN_PG_HOME, .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = on_in, .fill = fill };

PN_TEST(boots_and_fills_only_when_dirty)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON);
    CHECK_INT(S(f)->n_ev, 1); CHECK_INT(S(f)->fills, 1);
    uint32_t r = fake_m(f)->home.rev;
    fake_settle(f); CHECK_INT(S(f)->fills, 1); CHECK_INT(fake_m(f)->home.rev, r);
    fake_in(f, PN_IN_UNDO, 0, 0, NULL); CHECK_INT(S(f)->fills, 2); CHECK_INT(fake_m(f)->home.rev, r + 1); CHECK_STR(fake_m(f)->home.pill, "第 2 次");
    fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL);
    fake_in(f, PN_IN_UNDO, 0, 0, NULL); CHECK_INT(S(f)->fills, 2);          /* 没开着的页不填 */
    cJSON *d = fake_dump(f);
    CHECK_STR(pn_js(cJSON_GetObjectItem(d, "nav"), "page", ""), "AGENDA"); CHECK(cJSON_GetObjectItem(d, "agenda") != NULL); CHECK(cJSON_GetObjectItem(d, "home") == NULL);
    cJSON_Delete(d);
    fake_free(f);
}

static void h1(pn_core_t *c, void *a) { ((st_t *)a)->hits1++; }
static void h2(pn_core_t *c, void *a) { st_t *s = a; s->hits2++; if (s->hits2 == 3) pn_timer_stop(c, &s->t2); }
PN_TEST(timers)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); st_t *s = S(f);
    pn_timer_start(f->c, &s->t1, 1000, h1, s); pn_timer_every(f->c, &s->t2, 300, h2, s);
    fake_run(f, 999); CHECK_INT(s->hits1, 0); CHECK_INT(s->hits2, 3);
    fake_run(f, 1); CHECK_INT(s->hits1, 1);
    fake_run(f, 5000); CHECK_INT(s->hits1, 1); CHECK_INT(s->hits2, 3);
    pn_timer_start(f->c, &s->t1, 1000, h1, s); fake_run(f, 900); pn_timer_start(f->c, &s->t1, 1000, h1, s); fake_run(f, 900); CHECK_INT(s->hits1, 1);
    fake_run(f, 100); CHECK_INT(s->hits1, 2);
    fake_free(f);
}

PN_TEST(minute_and_day_ticks)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); st_t *s = S(f);
    fake_run(f, 30000); CHECK_INT(s->n_min, 0);
    fake_run(f, 30000); CHECK_INT(s->n_min, 1);                              /* 14:06:00 整 */
    CHECK_INT(s->n_day, 0);
    fake_time(f, 2026, 11, 26, 23, 59); int m = s->n_min;
    fake_run(f, 60000); CHECK_INT(s->n_day, 1); CHECK(s->n_min > m);
    fake_run(f, 24LL * 3600000); CHECK_INT(s->n_day, 2);
    /* 没对过时也有分钟，但没有「换天」 */
    f->epoch_ok = false; fake_run(f, 60000); m = s->n_min; fake_run(f, 180000); CHECK_INT(s->n_min, m + 3); CHECK_INT(s->n_day, 2); CHECK_INT(pn_epoch(f->c), 0);
    fake_free(f);
}

PN_TEST(bus_is_deferred_and_ordered)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); st_t *s = S(f);
    for (int i = 1; i <= 5; i++) pn_bus(f->c, PN_BUS_SETTINGS, i, NULL);
    CHECK_INT(s->n_order, 0);
    fake_settle(f); CHECK_INT(s->n_order, 5);
    for (int i = 0; i < 5; i++) CHECK_INT(s->order[i], i + 1);
    fake_free(f);
}

/* 8 个线程一起投，一条不丢、不乱 */
typedef struct { pn_core_t *c; int id; } th_t;
static void *spam(void *u) { th_t *t = u; for (int i = 0; i < 5000; i++) { pn_ev_t e = { .type = PN_EV_REJECTED, .t_ms = 1 }; e.u.n = t->id * 10000 + i; while (pn_core_post(t->c, &e)) { } } return NULL; }
PN_TEST(queue_many_producers)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); st_t *s = S(f); int base = s->n_ev;
    pthread_t t[8]; th_t a[8];
    for (int i = 0; i < 8; i++) { a[i] = (th_t){ f->c, i }; pthread_create(&t[i], NULL, spam, &a[i]); }
    while (s->n_ev - base < 40000) pn_core_step(f->c);
    for (int i = 0; i < 8; i++) pthread_join(t[i], NULL);
    fake_settle(f); CHECK_INT(s->n_ev - base, 40000);
    fake_free(f);
}
PN_TEST(queue_full_keeps_ownership)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON);
    pn_ev_t e = { .type = PN_EV_REJECTED }; int n = 0;
    while (!pn_core_post(f->c, &e)) n++;
    CHECK_INT(n, 256); CHECK_INT(pn_core_post(f->c, &e), PN_E_AGAIN);
    fake_settle(f); CHECK_INT(pn_core_post(f->c, &e), PN_OK);
    e.type = PN_EV_RX; e.u.rx.data = malloc(10); e.u.rx.len = 10; CHECK_INT(pn_core_post(f->c, &e), PN_OK);   /* data 由核心 free；漏了 asan 会报 */
    fake_free(f);
}

/* ---------- 小文件 ---------- */
PN_TEST(store_merges_writes)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); st_t *s = S(f);
    CHECK_INT(s->val, -1);
    int w = f->fs_ops[FK_RENAME];
    for (int i = 0; i < 20; i++) { s->val = i; pn_store_dirty(f->c, "mod"); fake_run(f, 10); }
    CHECK(!pn_store_idle(f->c));
    fake_run(f, 2000); CHECK_INT(f->fs_ops[FK_RENAME], w + 1); CHECK(pn_store_idle(f->c));
    fake_reboot(f); CHECK_INT(S(f)->val, 19);
    fake_free(f);
}
PN_TEST(store_survives_power_cut_anywhere)
{
    /* 在每一步文件操作上断电：读回来的要么是旧的、要么是新的，绝不能没有 */
    for (int how = 0; how < 2; how++) for (int k = 0; k < 14; k++) {
        fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON);
        S(f)->val = 100; pn_store_dirty(f->c, "mod"); fake_run(f, 2000);
        S(f)->val = 200; pn_store_dirty(f->c, "mod");
        /* 第 k 次写盘动作起全部失败，等同于断电在那一刻 */
        fake_fop_t ops[] = { FK_OPEN, FK_WRITE, FK_WRITE, FK_SYNC, FK_CLOSE, FK_OPEN, FK_RENAME };
        fake_fs_fail(f, PN_VOL_DATA, ops[k % 7], k >= 7 || k == 2 ? 1 : 0, 1000, PN_E_IO, false);
        fake_run(f, 900);
        fake_power_cut(f, how ? FAKE_CUT_TORN : FAKE_CUT_SYNCED);
        int v = S(f)->val;
        if (v != 100 && v != 200) { CHECK_INT(v, 100); printf("    how=%d k=%d\n", how, k); fake_fs_ls(f, PN_VOL_DATA); }
        else CHECK(true);
        fake_free(f);
    }
}
PN_TEST(store_retries_and_catches_silent_failure)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON);
    S(f)->val = 1; pn_store_dirty(f->c, "mod"); fake_run(f, 2000);
    fake_fs_fail(f, PN_VOL_DATA, FK_WRITE, 1, 1, 0, true);                   /* 报成功，其实没写进去 */
    S(f)->val = 2; pn_store_dirty(f->c, "mod"); fake_run(f, 2000);
    CHECK_INT(f->n_err, 1); CHECK_HAS(f->last_err, "没写进去");
    fake_run(f, 6000); CHECK(pn_store_idle(f->c));                           /* 5 秒后自己重试成功 */
    fake_power_cut(f, FAKE_CUT_SYNCED); CHECK_INT(S(f)->val, 2);
    fake_free(f);
}
PN_TEST(store_wipe_wins_over_pending_write)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON);
    S(f)->val = 7; pn_store_dirty(f->c, "mod"); fake_run(f, 2000);
    f->lane[PN_LANE_DATA].hold = true;
    S(f)->val = 8; pn_store_dirty(f->c, "mod"); fake_run(f, 2000);           /* 写到一半 */
    pn_store_wipe(f->c); CHECK(!pn_store_idle(f->c));
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 3000);
    CHECK(pn_store_idle(f->c)); CHECK(!fake_fs_has(f, PN_VOL_DATA, "st/mod.json"));
    fake_reboot(f); CHECK_INT(S(f)->val, -1);
    fake_free(f);
}
PN_TEST(store_lane_busy)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON);
    f->lane[PN_LANE_DATA].again = 3; S(f)->val = 5; pn_store_dirty(f->c, "mod");
    fake_run(f, 30000); CHECK(pn_store_idle(f->c));
    fake_reboot(f); CHECK_INT(S(f)->val, 5);
    fake_free(f);
}

/* ---------- 录音盘上的 a/b 两份 ---------- */
static int g_r; static char *g_b; static size_t g_n; static const char *g_txt; static fake_t *g_f;
static void w_job(void *a) { g_r = pn_safe_write(&g_f->port, PN_VOL_SD, "rec/x/meta.%c.json", g_txt, strlen(g_txt)); }
static void r_job(void *a) { g_b = NULL; g_r = pn_safe_read(&g_f->port, PN_VOL_SD, "rec/x/meta.%c.json", &g_b, &g_n); }
static void m_job(void *a) { g_f->port.fs->mount(g_f, PN_VOL_SD); g_f->port.fs->mkdirs(g_f, PN_VOL_SD, "rec/x"); }
static void on_sd(fake_t *f, void (*fn)(void *)) { g_f = f; pn_job(f->c, PN_LANE_SD, fn, NULL, NULL); fake_settle(f); }
PN_TEST(sd_ab_files_survive_power_cut)
{
    for (int how = 0; how < 2; how++) for (int k = 0; k < 6; k++) {
        fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); on_sd(f, m_job);
        g_txt = "第一版"; on_sd(f, w_job); CHECK_INT(g_r, 0);
        g_txt = "第二版"; on_sd(f, w_job); CHECK_INT(g_r, 0);
        CHECK(fake_fs_has(f, PN_VOL_SD, "rec/x/meta.a.json") && fake_fs_has(f, PN_VOL_SD, "rec/x/meta.b.json"));
        static const fake_fop_t ops[] = { FK_WRITE, FK_WRITE, FK_SYNC, FK_CLOSE, FK_OPEN, FK_READ };
        fake_fs_fail(f, PN_VOL_SD, ops[k], k == 1 ? 1 : k == 4 ? 2 : k == 5 ? 4 : 0, 1, PN_E_IO, false);
        g_txt = "第三版"; on_sd(f, w_job);
        fake_power_cut(f, how ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); on_sd(f, m_job); on_sd(f, r_job);
        CHECK_INT(g_r, 0);
        if (!g_r) { CHECK(!strcmp(g_b, "第二版") || !strcmp(g_b, "第三版")); free(g_b); }
        fake_free(f);
    }
}
PN_TEST(sd_ab_detects_silent_failure)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); on_sd(f, m_job);
    on_sd(f, r_job); CHECK_INT(g_r, PN_E_NOTFOUND);
    g_txt = "好的"; on_sd(f, w_job); CHECK_INT(g_r, 0);
    fake_fs_fail(f, PN_VOL_SD, FK_WRITE, 1, 1, 0, true);
    g_txt = "坏的"; on_sd(f, w_job); CHECK_INT(g_r, PN_E_IO);
    on_sd(f, r_job); CHECK_INT(g_r, 0); CHECK_STR(g_b, "好的"); free(g_b);
    g_txt = "又好了"; on_sd(f, w_job); CHECK_INT(g_r, 0);
    on_sd(f, r_job); CHECK_STR(g_b, "又好了"); free(g_b);
    fake_free(f);
}

/* ---------- 假服务自己要可靠 ---------- */
PN_TEST(fake_mic_and_player)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON);
    static pn_ring_t r; static uint8_t b[65536]; pn_ring_init(&r, b, sizeof b);
    extern void sink(void *, const uint8_t *, uint16_t, uint32_t);
    f->port.audio->mic_open(f, PN_MIC_REC, sink, &r);
    fake_run(f, 6000); uint8_t p[256], q[256]; uint32_t t; int n, k = 0;
    while ((n = pn_ring_get(&r, &t, p, sizeof p)) >= 0) { CHECK_INT(t, k * 60); CHECK_INT(n, fake_pkt((uint32_t)k, PN_MIC_REC, q)); CHECK_MEM(p, q, n); k++; }
    CHECK_INT(k, 100);
    f->port.audio->mic_close(f, PN_MIC_REC);
    f->port.audio->play_open(f, 3); int ok = 0; for (int i = 0; i < 50; i++) if (!f->port.audio->play_feed(f, 3, p, 100)) ok++;
    CHECK_INT(ok, 34); CHECK_INT(f->port.audio->play_buffered_ms(f), 2040);
    f->port.audio->play_eof(f, 3); fake_run(f, 2039); CHECK(f->play.on); fake_run(f, 2); CHECK(!f->play.on);
    fake_free(f);
}
void sink(void *u, const uint8_t *p, uint16_t n, uint32_t t) { pn_ring_put(u, t, p, n); }
PN_TEST(crypto_round_trip)
{
    const pn_crypto_port_t *c = fake_new(NULL)->port.crypto; uint8_t pr[32], pu[64], h[32], s[64], k[32] = { 1 }, iv[12] = { 2 }, ct[21], pt[6] = { 0 };
    extern int pn_host_p256_gen(uint8_t *, uint8_t *); extern int pn_host_p256_sign(const uint8_t *, const uint8_t *, const uint8_t *, uint8_t *);
    CHECK_INT(c->sha256(NULL, "abc", 3, h), 0); char x[65]; pn_hex(x, h, 32); CHECK_STR(x, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    REQUIRE(pn_host_p256_gen(pr, pu) == 0); REQUIRE(pn_host_p256_sign(pr, pu, h, s) == 0);
    CHECK_INT(c->p256_verify(NULL, pu, h, s), PN_OK); s[10] ^= 1; CHECK_INT(c->p256_verify(NULL, pu, h, s), PN_E_SIG);
    CHECK_INT(c->gcm_seal(NULL, k, iv, "ad", 2, "hello", 5, ct), 0); CHECK_INT(c->gcm_open(NULL, k, iv, "ad", 2, ct, 21, pt), 0); CHECK_STR((char *)pt, "hello");
    ct[3] ^= 1; CHECK_INT(c->gcm_open(NULL, k, iv, "ad", 2, ct, 21, pt), PN_E_SIG);
}
PN_MAIN()
