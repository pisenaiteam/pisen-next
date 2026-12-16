/*
 * test_crash.c —— 录着录着断电，开机以后能救回多少。
 *
 * 两种断法：没同步的全丢；没同步的留下一半再接一段垃圾。再加上断在改名中间：FAT 会留下两个名字指着同一份内容。
 * 断在哪：随便哪个时刻；一件活里第几次改盘的操作；救到一半又断。
 */
#include "rec_test.h"

#define SD   PN_VOL_SD
#define LOSS 50                                        /* 最多丢 3 秒 */

static uint32_t g_rnd = 1;
static int rnd(int n) { g_rnd ^= g_rnd << 13; g_rnd ^= g_rnd >> 17; g_rnd ^= g_rnd << 5; return (int)(g_rnd % (uint32_t)n); }

/* ==================== 第几次改盘的时候断电 ==================== */

/* 包在假盘外面：到点以后什么都写不进去，也读不出来，盘就停在那一步。half = 最后那次改名做到一半 */
static struct { int left, n; bool dead, half, dir; char a[PN_S_URL], b[PN_S_URL]; } K;
static const pn_fs_port_t *const R = &fake_fs_port;

static void arm_(int left, bool half) { K.left = left; K.n = 0; K.dead = false; K.half = half; }
static bool cut(void) { if (K.dead) return true; K.n++; if (K.left >= 0 && K.left-- == 0) K.dead = true; return K.dead; }

/* 两个名字指着同一份：动了一个，另一个里面就是别人的东西了 */
static void sever(fake_t *f, const char *p)
{
    char o[PN_S_URL] = "";
    if (!K.dir && K.a[0]) { if (!strcmp(p, K.a)) PN_COPY(o, K.b); else if (!strcmp(p, K.b)) PN_COPY(o, K.a); }
    if (!o[0]) return;
    K.a[0] = K.b[0] = 0;
    if (fake_fs_has(f, SD, o)) fake_fs_put(f, SD, o, "这块地方给别人用了", 27);
}

static int copy_cb(void *u, const char *name, const pn_stat_t *st)
{
    fake_t *f = u; char from[PN_S_URL], to[PN_S_URL]; size_t n; (void)st;
    PN_FMT(from, "%s/%s", K.a, name); PN_FMT(to, "%s/%s", K.b, name);
    const uint8_t *d = fake_fs_get(f, SD, from, &n);
    if (d) fake_fs_put(f, SD, to, d, n);
    return 0;
}
static void both_names(fake_t *f, const char *a, const char *b)
{
    size_t n; const uint8_t *d = fake_fs_get(f, SD, a, &n);
    PN_COPY(K.a, a); PN_COPY(K.b, b); K.dir = !d;
    if (d) fake_fs_put(f, SD, b, d, n); else R->list(f, SD, a, copy_cb, f);
}

static pn_file_t *c_open(void *c, pn_vol_t v, const char *p, pn_omode_t m)
{
    if (m == PN_O_READ ? K.dead : cut()) return NULL;
    if (m == PN_O_WRITE) sever(c, p);
    if (m != PN_O_READ && K.dir && K.a[0]) PN_FAIL_("两个名字指着同一个目录，还没都删掉就去写别的：%s", p);
    return R->open(c, v, p, m);
}
static int c_read(void *c, pn_file_t *h, void *b, size_t n) { return K.dead ? PN_E_IO : R->read(c, h, b, n); }
static int c_write(void *c, pn_file_t *h, const void *b, size_t n) { return cut() ? PN_E_IO : R->write(c, h, b, n); }
static int c_sync(void *c, pn_file_t *h) { return cut() ? PN_E_IO : R->sync(c, h); }
static int c_close(void *c, pn_file_t *h) { if (K.dead) fake_fs_fail(c, SD, FK_CLOSE, 0, 1, PN_E_IO, false); return R->close(c, h); }          /* 断了电的不能算同步过 */
static int c_rename(void *c, pn_vol_t v, const char *a, const char *b)
{
    const bool was = K.dead;
    if (!cut()) return R->rename_(c, v, a, b);
    if (!was && K.half && !fake_fs_has(c, v, b)) both_names(c, a, b);
    return PN_E_IO;
}
static int c_unlink(void *c, pn_vol_t v, const char *p) { if (cut()) return PN_E_IO; sever(c, p); return R->unlink_(c, v, p); }
static int c_rmtree(void *c, pn_vol_t v, const char *p)
{
    if (cut()) return PN_E_IO;
    int r = R->rmtree(c, v, p);
    if (K.dir && !strcmp(p, K.a)) K.a[0] = 0;
    if (K.dir && !strcmp(p, K.b)) { PN_COPY(K.b, K.a); R->rmtree(c, v, K.a); R->mkdirs(c, v, K.a); }          /* 另一个名字还在，里面空了 */
    return r;
}
static int c_mkdirs(void *c, pn_vol_t v, const char *p) { return cut() ? PN_E_IO : R->mkdirs(c, v, p); }
static int c_stat(void *c, pn_vol_t v, const char *p, pn_stat_t *st) { return K.dead ? PN_E_IO : R->stat_(c, v, p, st); }
static int c_list(void *c, pn_vol_t v, const char *p, pn_dir_cb_t cb, void *u) { return K.dead ? PN_E_IO : R->list(c, v, p, cb, u); }

static fake_t *rig_(uint32_t seed)
{
    static pn_fs_port_t fs;
    fs = *R;
    fs.open = c_open; fs.read = c_read; fs.write = c_write; fs.sync = c_sync; fs.close = c_close; fs.rename_ = c_rename; fs.unlink_ = c_unlink; fs.rmtree = c_rmtree; fs.mkdirs = c_mkdirs; fs.stat_ = c_stat; fs.list = c_list;
    memset(&K, 0, sizeof K); arm_(-1, false); g_rnd = seed * 2654435761u | 1;
    fake_t *f = fake_new(NULL); f->port.fs = &fs;
    fake_boot(f, PN_BOOT_POWER_ON); fake_run(f, 3000);
    return f;
}
static void power_back(fake_t *f, int how) { arm_(-1, false); memset(f->sv.led, 0, sizeof f->sv.led); fake_power_cut(f, how == 0 ? FAKE_CUT_SYNCED : FAKE_CUT_TORN); }      /* 断了电灯就灭了 */
static bool until_dead(fake_t *f, int ms) { for (int i = 0; i < ms && !K.dead; i += 20) fake_run(f, 20); return K.dead; }

/* ==================== 核对 ==================== */

static char g_id[PN_S_ID];
static const char *start(fake_t *f) { CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_OK); PN_COPY(g_id, pn_rec_id(f->c)); return g_id; }
static bool on_disk(fake_t *f, const char *id) { char d[PN_S_URL]; pn_rec_dir(d, id); return fake_fs_count(f, SD, d) > 0; }
static int cards(fake_t *f, const char *title) { int n = 0; for (int i = 0; i < f->sv.n_card; i++) n += !strcmp(f->sv.card[i].title, title); return n; }

/* 救回来的这一场：前 sent 包里少不了几包，一包不错，哪儿写的都一样。spare：旁边可以留着没法删的旧名字 */
static tape_t *saved(fake_t *f, const char *id, int sent, bool spare)
{
    tape_t *t = tape_read(f, id); const pn_m_rec_t *r = pn_lib_find(f->c, id); uint32_t bytes = 0; int marks = 0;
    CHECK(t->has_meta); CHECK_INT(t->meta.state, PNE_REC_STATE_SAVED); CHECK(t->meta.recovered); CHECK_INT(t->meta.end, PNE_REC_END_POWER_LOSS);
    CHECK(t->n <= sent); if (sent - t->n > LOSS) PN_FAIL_("录了 %d 包，只保住 %d 包", sent, t->n);
    CHECK_INT(t->meta.dur_ms, REC_MS(t->n)); CHECK_INT(t->meta.segs, t->n_seg);
    for (int i = 0; i < t->n_seg; i++) bytes += t->seg[i].bytes;
    CHECK_INT(t->meta.bytes, bytes); CHECK_INT(t->n_opus, t->n_seg); CHECK(t->n_badline <= 4);         /* 写了一半的那行留在原地，读的时候丢掉。断几次留几行 */
    if (!spare) { CHECK_INT(t->n_part, 0); CHECK_INT(t->n_tmp, 0); }
    for (int i = 0; i < t->n_mark; i++) { CHECK(t->mark[i].ms <= t->meta.dur_ms); marks += t->mark[i].kind == PNE_MARK_KIND_MARK; }
    CHECK_INT(t->meta.marks, marks);
    if (!r) { PN_FAIL_("reclib 不知道有 %s", id); return t; }
    CHECK_INT(r->state, PNE_REC_STATE_SAVED); CHECK(r->recovered); CHECK_INT(r->dur_ms, t->meta.dur_ms); CHECK_INT(r->bytes, bytes); CHECK_INT(r->segs, t->n_seg); CHECK_INT(r->marks, marks); CHECK_INT(r->start, t->meta.start);
    return t;
}

/* 整个盘的样子：再开一次机，什么都不该变 */
static uint32_t disk_sum(fake_t *f, const char *id)
{
    char dir[PN_S_URL], path[PN_S_URL]; uint32_t k = 0; size_t n; static const char *const EXT[] = { "opus", "part", "tmp" };
    pn_rec_dir(dir, id);
    for (int i = 1; i < 12; i++) for (int e = 0; e < 3; e++) { rec_seg_path(path, dir, i, EXT[e]); const uint8_t *d = fake_fs_get(f, SD, path, &n); if (d) k = pn_crc32(k ^ (uint32_t)(i * 4 + e), d, n); }
    static const char *const F[] = { "meta.a.json", "meta.b.json", "index.jsonl", "marks.jsonl" };
    for (int i = 0; i < 4; i++) { PN_FMT(path, "%s/%s", dir, F[i]); const uint8_t *d = fake_fs_get(f, SD, path, &n); if (d) k = pn_crc32(k ^ (uint32_t)i, d, n); }
    return k;
}
static void calm(fake_t *f, const char *id)
{
    const uint32_t k = disk_sum(f, id); const int n = f->sv.n_card; arm_(-1, false);
    fake_reboot(f); fake_run(f, 4000);
    CHECK_INT(disk_sum(f, id), k); CHECK_INT(f->sv.n_card, n); CHECK_INT(K.n, 0); clean(f);
}

/* ==================== 随便什么时候断 ==================== */

PN_TEST(any_moment)
{
    int gone = 0, worst = 0;
    for (int i = 0; i < 90; i++) {
        fake_t *f = rig_((uint32_t)i + 1); char id[PN_S_ID]; int total = 0, ms = i % 3 ? rnd(70000) : rnd(8000); const int how = i & 1;
        fake_run(f, rnd(1000)); PN_COPY(id, start(f));
        while (total < ms) {
            const int step = 1 + rnd(3000); fake_run(f, step); total += step;
            if (rnd(4) == 0) pn_rec_mark(f->c);
            if (rnd(6) == 0) f->lane[PN_LANE_SD].again = rnd(4);
        }
        const int sent = mic_n(f);
        if (rnd(3) == 0) f->sv.n_rec = 0;              /* reclib 那边没来得及存下来 */
        power_back(f, how); fake_run(f, 8000);
        if (!on_disk(f, id)) { gone++; CHECK(sent < 100); CHECK_INT(f->sv.n_card, 0); const pn_m_rec_t *r = pn_lib_find(f->c, id); CHECK(!r || r->state == PNE_REC_STATE_DELETED); }       /* 盘上还不到 3 秒的，和太短的一样不留 */
        else {
            tape_t *t = saved(f, id, sent, false); same(t, 0, t->n, 0); worst = PN_MAX(worst, sent - t->n);
            CHECK_INT(cards(f, "上次录音中断了"), 1); CHECK_INT(f->sv.n_card, 1); CHECK_STR(f->sv.card[0].ref, id); CHECK_HAS(f->sv.card[0].pill, "上次录音中断了，已保住 ");
            CHECK_INT(fake_trace_n(f, PN_T_STORE_RECOVER), 1);
        }
        clean(f); calm(f, id);
        fake_free(f);
    }
    printf("    最多丢 %d 毫秒，%d 次太短没留\n", worst * 60, gone);
    CHECK(gone > 5 && gone < 40); CHECK(worst * 60 <= 3000);
}

/* 左键一直按着：到硬件断电（6–9 秒）之前，手上有的都该在盘上了 */
PN_TEST(long_press)
{
    for (int i = 0; i < 12; i++) {
        fake_t *f = rig_((uint32_t)i + 100); char id[PN_S_ID]; PN_COPY(id, start(f)); fake_run(f, 20000 + rnd(3000));
        pn_rec_flush(f->c); fake_run(f, 1000 + rnd(3500)); const int sent = mic_n(f);
        power_back(f, i & 1); fake_run(f, 8000);
        tape_t *t = saved(f, id, sent, false); same(t, 0, t->n, 0); CHECK(sent - t->n <= 5);
        fake_free(f);
    }
}

/* ==================== 断在一件活的每一步 ==================== */

/* 每种断法、每一步都来一遍。sc：从哪开始、干什么；返回以后盘要么停在了那一步，要么做完了 */
typedef struct { int sent; bool stopped; } scene_t;
typedef void (*scene_fn)(fake_t *f, char id[PN_S_ID], scene_t *s);

static void sc_begin(fake_t *f, char id[PN_S_ID], scene_t *s) { pn_copy(id, start(f), PN_S_ID); until_dead(f, 7000); s->sent = mic_n(f); }
static void sc_seal(fake_t *f, char id[PN_S_ID], scene_t *s)
{
    const int left = K.left; K.left = -1; pn_copy(id, start(f), PN_S_ID); fake_run(f, 57000); pn_rec_mark(f->c); fake_run(f, 1500);
    arm_(left, K.half); until_dead(f, 5000); s->sent = mic_n(f);
}
static void sc_stop(fake_t *f, char id[PN_S_ID], scene_t *s)
{
    const int left = K.left; K.left = -1; pn_copy(id, start(f), PN_S_ID); fake_run(f, 11000); pn_rec_mark(f->c); fake_run(f, 900);
    arm_(left, K.half); s->sent = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); until_dead(f, 2000); s->stopped = true;
}
/* 停了又撤销，接着录：麦重新开过，第二截的包从 0 数起 */
static int g_first;
static void sc_resume(fake_t *f, char id[PN_S_ID], scene_t *s)
{
    const int left = K.left; K.left = -1; pn_copy(id, start(f), PN_S_ID); fake_run(f, 8000); g_first = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 2000);
    arm_(left, K.half); fake_in(f, PN_IN_UNDO, 0, 0, NULL); until_dead(f, 5000); s->sent = g_first + mic_n(f);
}

static void sweep(scene_fn fn, int most, int parts)
{
    int steps = 0;
    for (int how = 0; how < 3; how++) for (int at = 0; at < most; at++) {
        fake_t *f = rig_((uint32_t)at + 7); char id[PN_S_ID]; scene_t s = { 0 }; const int was = pn_fails;
        arm_(at, how == 2); fn(f, id, &s);
        const bool dead = K.dead;
        power_back(f, how); fake_run(f, 8000);
        if (!on_disk(f, id)) CHECK(s.sent < 100);
        else if (!dead && s.stopped) { tape_ok(f, id, s.sent); CHECK_INT(f->sv.n_card, 0); }
        else {
            tape_t *t = tape_read(f, id);
            if (t->has_meta && t->meta.end == PNE_REC_END_USER) CHECK_INT(t->n, parts ? g_first : s.sent);     /* 元数据已经写成存好了 */
            else { t = saved(f, id, s.sent, how == 2); CHECK_INT(cards(f, "上次录音中断了"), 1); }
            if (parts) { same(t, 0, g_first, 0); same(t, g_first, t->n - g_first, 0); } else same(t, 0, t->n, 0);
            if (s.stopped) CHECK(s.sent - t->n <= LOSS);
        }
        clean(f); calm(f, id);
        if (pn_fails != was) printf("    ↑ 断法 %d，第 %d 步\n", how, at);
        fake_free(f);
        if (!dead) { steps = at; break; }
        CHECK(at < most - 1);                          /* 步数比想的多：往大里调 */
    }
    printf("    %d 步\n", steps);
}

PN_TEST(cut_begin) { sweep(sc_begin, 60, 0); }
PN_TEST(cut_seal) { sweep(sc_seal, 60, 0); }
PN_TEST(cut_stop) { sweep(sc_stop, 60, 0); }
PN_TEST(cut_resume) { sweep(sc_resume, 60, 1); }

/* 救到一半又断电，断几次都行 */
PN_TEST(cut_again)
{
    for (int how = 0; how < 3; how++) for (int at = 0; at < 60; at++) {
        fake_t *f = rig_((uint32_t)at + 31); char id[PN_S_ID]; const int was = pn_fails; PN_COPY(id, start(f)); fake_run(f, 62500); pn_rec_mark(f->c); fake_run(f, 4000 + rnd(2000)); const int sent = mic_n(f);
        power_back(f, how); arm_(at, how == 2);
        bool dead = until_dead(f, 4000);
        for (int more = 0; K.dead && more < 3; more++) { power_back(f, how); arm_(rnd(14), how == 2); until_dead(f, 4000); }
        power_back(f, how); fake_run(f, 8000);
        tape_t *t = saved(f, id, sent, true); same(t, 0, t->n, 0); CHECK_INT(t->n_seg, 2); CHECK_INT(t->n_mark, 1); CHECK_INT(cards(f, "上次录音中断了"), 1); CHECK_INT(f->sv.n_card, 1);
        clean(f); calm(f, id);
        if (pn_fails != was) printf("    ↑ 断法 %d，第 %d 步\n", how, at);
        fake_free(f);
        if (!dead) { printf("    %d 步\n", at); break; }
        CHECK(at < 59);
    }
}

/* 太短的、手机说不要的，删到一半断电：接着删完，不会又冒出来 */
PN_TEST(cut_drop)
{
    for (int how = 0; how < 3; how++) for (int at = 0; at < 8; at++) {
        fake_t *f = rig_((uint32_t)at + 51); char id[PN_S_ID], x[PN_S_URL], d[PN_S_URL]; PN_COPY(id, start(f)); fake_run(f, 30000); CHECK(on_disk(f, id)); pn_rec_dir(d, id); PN_FMT(x, "%.11sx-%s", d, id);
        arm_(at, how == 2); RPC_OK(f, "rec_ctl", "{\"do\":\"cancel\"}"); CHECK_INT(pn_lib_find(f->c, id)->state, PNE_REC_STATE_DELETED); until_dead(f, 1000); const bool dead = K.dead;
        f->sv.n_rec = 0; power_back(f, how); fake_run(f, 8000);
        CHECK(!fake_fs_has(f, SD, x));
        if (at == 0 && how < 2) CHECK_INT(f->sv.rec[0].state, PNE_REC_STATE_SAVED);           /* 名字都没来得及改：盘上看不出是要删的，靠 reclib 记着 */
        else { CHECK(!on_disk(f, id)); CHECK(!fake_fs_has(f, SD, d)); CHECK_INT(f->sv.n_rec, 0); CHECK_INT(f->sv.n_card, 0); }
        fake_run(f, 1000); start(f); fake_run(f, 5000); clean((pn_rec_stop(f->c, PNE_REC_END_USER), fake_run(f, 70000), f));
        fake_free(f);
        if (!dead) break;
    }
}

/* ==================== 各种不凑巧 ==================== */

static void cut_at(fake_t *f, int how) { power_back(f, how); fake_run(f, 8000); }
static void sd_put(fake_t *f, const char *id, const char *name, const void *d, size_t n) { char p[PN_S_URL], dir[PN_S_URL]; pn_rec_dir(dir, id); PN_FMT(p, "%s/%s", dir, name); fake_fs_put(f, SD, p, d, n); }
static const uint8_t *sd_get(fake_t *f, const char *id, const char *name, size_t *n) { char p[PN_S_URL], dir[PN_S_URL]; pn_rec_dir(dir, id); PN_FMT(p, "%s/%s", dir, name); return fake_fs_get(f, SD, p, n); }

PN_TEST(no_clock)
{
    fake_t *f = rig_(3); char id[PN_S_ID]; f->epoch_ok = false; PN_COPY(id, start(f)); CHECK(!strncmp(id, "r0-", 3)); fake_run(f, 20000); const int sent = mic_n(f);
    cut_at(f, 1);
    tape_t *t = saved(f, id, sent, false); same(t, 0, t->n, 0); CHECK_INT(t->meta.start, 0); CHECK(!t->meta.clock); CHECK_STR(t->meta.title, "录音"); CHECK_STR(f->sv.card[0].body, "录「录音」的时候背夹没电或者重启了，前面的 18 秒 都在。");
    calm(f, id); fake_free(f);
}

/* 元数据两份都坏了，reclib 也不记得：从编号推出是什么时候录的。索引也坏了：段文件自己会说 */
PN_TEST(meta_gone)
{
    for (int how = 0; how < 3; how++) {
        fake_t *f = rig_(4); char id[PN_S_ID]; PN_COPY(id, start(f)); fake_run(f, 30000); pn_rec_mark(f->c); fake_run(f, 100000); const int sent = mic_n(f);
        f->sv.n_rec = 0; sd_put(f, id, "meta.a.json", "坏了", 6); sd_put(f, id, "meta.b.json", "", 0);
        if (how == 1) sd_put(f, id, "index.jsonl", "\0\0\0\0{\"n\":1}#00000000\n", 21);
        if (how == 2) { size_t n; const uint8_t *d = sd_get(f, id, "index.jsonl", &n); char *x = calloc(1, n + 600); memcpy(x + 600, d, n); sd_put(f, id, "index.jsonl", x, n + 600); free(x); }           /* 前面一大段全是零，后面的行还是好的 */
        cut_at(f, 0);
        tape_t *t = tape_read(f, id); CHECK(t->n >= sent - LOSS); same(t, 0, t->n, 0); CHECK_INT(t->n_seg, 3); CHECK_INT(t->n_mark, 1); CHECK_INT(t->meta.marks, 1); CHECK(t->meta.recovered); CHECK_INT(t->meta.state, PNE_REC_STATE_SAVED); CHECK_INT(t->meta.dur_ms, REC_MS(t->n)); CHECK_STR(t->meta.title, "录音 11-26 14:05"); CHECK_INT(t->meta.start, 1795673100); CHECK(t->meta.clock);
        const pn_m_rec_t *r = pn_lib_find(f->c, id); REQUIRE(r); CHECK_STR(r->title, "录音 11-26 14:05"); CHECK_INT(r->start, 1795673100); CHECK(r->clock); CHECK_INT(r->dur_ms, REC_MS(t->n));
        CHECK_INT(f->sv.n_seg, how == 1 ? 5 : 3);      /* 断电前报过两段；索引没了的，三段都重报一遍 */
        clean(f); calm(f, id); fake_free(f);
    }
}

/* 盘上有好几场，reclib 全忘了：只动没收好的那一场，存好的碰都不碰 */
PN_TEST(only_the_broken_one)
{
    fake_t *f = rig_(5); char id[4][PN_S_ID]; uint32_t k[4]; int n[4];
    for (int i = 0; i < 4; i++) { PN_COPY(id[i], start(f)); fake_run(f, 8000 + i * 3000); n[i] = mic_n(f); if (i < 3) { pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 70000); k[i] = disk_sum(f, id[i]); } }
    f->sv.n_rec = 0; f->sv.n_card = 0; cut_at(f, 1);
    for (int i = 0; i < 3; i++) { CHECK_INT(disk_sum(f, id[i]), k[i]); CHECK(!pn_lib_find(f->c, id[i])); tape_ok(f, id[i], n[i]); }
    saved(f, id[3], n[3], false); CHECK_INT(f->sv.n_card, 1); CHECK_INT(f->sv.n_rec, 1);
    clean(f); fake_free(f);
}

/* 停了又撤销，接着录的时候断电，而 reclib 存在片内的还写着「存好了」：最近的一场总要看一眼 */
PN_TEST(lib_says_saved)
{
    fake_t *f = rig_(6); char id[PN_S_ID]; PN_COPY(id, start(f)); fake_run(f, 8000); const int n1 = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000); const pn_m_rec_t was = f->sv.rec[0]; CHECK_INT(was.state, PNE_REC_STATE_SAVED);
    fake_in(f, PN_IN_REC_RESUME, 0, 0, NULL); fake_run(f, 30000); const int n2 = mic_n(f);
    f->sv.rec[0] = was; cut_at(f, 0);
    tape_t *t = saved(f, id, n1 + n2, false); same(t, 0, n1, 0); same(t, n1, t->n - n1, 0); CHECK_INT(t->n_seg, 2); CHECK_INT(cards(f, "上次录音中断了"), 1);
    /* 反过来：盘上收好了，片内的还写着「录音中」。不用救，把它说对就行，也不出卡 */
    f->sv.n_card = 0; PN_COPY(id, start(f)); fake_run(f, 8000); const int n = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000); REQUIRE(f->sv.n_rec == 2); f->sv.rec[1].state = PNE_REC_STATE_RECORDING; f->sv.rec[1].dur_ms = 3000;
    cut_at(f, 0); tape_ok(f, id, n); CHECK_INT(f->sv.rec[1].state, PNE_REC_STATE_SAVED); CHECK_INT(f->sv.rec[1].dur_ms, n * 60); CHECK(!f->sv.rec[1].recovered); CHECK_INT(f->sv.n_card, 0);
    fake_free(f);
}

/* 上次开机盘一直不好，没救成，reclib 等不及替我们收了尾，后来又录了新的。再开机还得认出它没救过 */
PN_TEST(lib_gave_up_on_it)
{
    fake_t *f = rig_(12); char id[PN_S_ID]; PN_COPY(id, start(f)); fake_run(f, 30000); const int sent = mic_n(f); power_back(f, 0);
    pn_m_rec_t *r = f->sv.rec; r[0].state = PNE_REC_STATE_SAVED; r[0].end = PNE_REC_END_POWER_LOSS; r[0].recovered = true; r[0].has |= PN_M_REC_HAS_END | PN_M_REC_HAS_RECOVERED;
    r[1] = r[0]; PN_COPY(r[1].id, "r261126-2300-0a0b"); r[1].end = PNE_REC_END_USER; r[1].recovered = false; f->sv.n_rec = 2;
    fake_run(f, 8000); tape_t *t = saved(f, id, sent, false); CHECK_INT(r[0].dur_ms, t->n * 60); CHECK_INT(r[0].segs, 1); CHECK_INT(f->sv.n_card, 1);
    const uint32_t sum = disk_sum(f, id); f->sv.n_card = 0; cut_at(f, 0); CHECK_INT(disk_sum(f, id), sum); CHECK_INT(f->sv.n_card, 0);          /* 救过的只看一眼 */
    fake_free(f);
}

/* 刚说不要，盘上删干净了，reclib 还没记下来就断电：它那里还是「录音中」，得告诉它没了 */
PN_TEST(lib_says_recording_but_gone)
{
    fake_t *f = rig_(7); char id[PN_S_ID], d[PN_S_URL]; PN_COPY(id, start(f)); fake_run(f, 30000); const pn_m_rec_t was = f->sv.rec[0]; CHECK_INT(was.state, PNE_REC_STATE_RECORDING); RPC_OK(f, "rec_ctl", "{\"do\":\"cancel\"}"); fake_run(f, 1000); pn_rec_dir(d, id); CHECK(!fake_fs_has(f, SD, d));
    f->sv.rec[0] = was; cut_at(f, 0); CHECK_INT(f->sv.rec[0].state, PNE_REC_STATE_DELETED); CHECK_INT(f->sv.n_card, 0);
    /* 盘一时读不出来不能当成没有 */
    PN_COPY(id, start(f)); fake_run(f, 10000); const int sent = mic_n(f); power_back(f, 0); fake_fs_fail(f, SD, FK_LIST, 0, 2, PN_E_IO, false); fake_run(f, 8000); saved(f, id, sent, false);
    fake_free(f);
}

/* 开机马上又录：新的先写，旧的照样救回来 */
PN_TEST(record_again_at_once)
{
    fake_t *f = rig_(8); char a[PN_S_ID], b[PN_S_ID]; PN_COPY(a, start(f)); fake_run(f, 40000); const int na = mic_n(f);
    power_back(f, 1); fake_run(f, 300); PN_COPY(b, start(f)); CHECK(strcmp(a, b)); fake_run(f, 20000);
    saved(f, a, na, false); CHECK(pn_rec_on(f->c)); const int nb = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000); tape_ok(f, b, nb); CHECK_INT(f->sv.n_card, 1);
    fake_run(f, 70000); clean(f); fake_free(f);
}

/* 开机时盘还没好、一直出错：不着急，好了再救。救的时候出一两次错，重来 */
PN_TEST(disk_not_ready)
{
    fake_t *f = rig_(9); char id[PN_S_ID]; PN_COPY(id, start(f)); fake_run(f, 20000); int sent = mic_n(f);
    f->sv.fs.st = PNE_FS_STATE_NONE; power_back(f, 0); fake_run(f, 20000); CHECK_INT(f->sv.n_card, 0); CHECK(!f->sv.n_sd_fault);
    f->sv.fs.st = PNE_FS_STATE_OK; bus(f, PN_BUS_CAP, PN_CAP_SD); fake_run(f, 1000); saved(f, id, sent, false); CHECK_INT(f->sv.n_card, 1);
    static const fake_fop_t OP[] = { FK_LIST, FK_OPEN, FK_READ, FK_WRITE, FK_SYNC, FK_CLOSE, FK_RENAME, FK_UNLINK, FK_STAT };
    for (size_t i = 0; i < PN_ARRAY_LEN(OP); i++) for (int skip = 0; skip < 4; skip++) {
        fake_fs_rm_all(f, SD); f->sv.n_card = 0; f->sv.n_rec = 0; pn_rec_start(f->c, "周会", NULL, PNE_VIA_KEY); PN_COPY(id, pn_rec_id(f->c)); fake_run(f, 8000); sent = mic_n(f); power_back(f, 1);
        fake_fs_fail(f, SD, OP[i], skip, 1 + skip % 2, PN_E_IO, false); fake_run(f, 8000);
        const int was = pn_fails; tape_t *t = saved(f, id, sent, true); CHECK_STR(t->meta.title, "周会"); same(t, 0, t->n, 0); CHECK_INT(f->sv.n_card, 1); if (pn_fails != was) printf("    ↑ 操作 %d 第 %d 次\n", (int)OP[i], skip);
    }
    /* 一直错：试五次就放下，隔 1、2、4 … 64 分钟各来一回，再不行就不试了；盘的状态变了再试 */
    fake_fs_rm_all(f, SD); f->sv.n_card = 0; PN_COPY(id, start(f)); fake_run(f, 8000); sent = mic_n(f); power_back(f, 1); fake_fs_fail(f, SD, FK_READ, 0, 100000, PN_E_IO, false); fake_run(f, 30000);
    const int tries = f->fs_ops[FK_STAT], scans = f->fs_ops[FK_LIST]; CHECK(f->sv.n_sd_fault >= 3); fake_run(f, 20000); CHECK_INT(f->fs_ops[FK_STAT], tries);
    fake_run(f, 4 * 3600000); CHECK_INT(f->fs_ops[FK_LIST] - scans, 7 * 3 /* 有哪些月、那个月有哪些场、最后一次试时那一场有哪些段 */); const int all = f->fs_ops[FK_STAT]; fake_run(f, 4 * 3600000); CHECK_INT(f->fs_ops[FK_STAT], all);
    memset(f->fault, 0, sizeof f->fault); bus(f, PN_BUS_FS, 0); fake_run(f, 2000); saved(f, id, sent, false); CHECK_INT(f->sv.n_card, 1);
    clean(f); fake_free(f);
}

/* 深睡醒来：睡之前都收好了，不用把录音盘叫醒。真有没收好的才去看 */
PN_TEST(wake_from_sleep)
{
    fake_t *f = rig_(10); char id[PN_S_ID]; PN_COPY(id, start(f)); fake_run(f, 8000); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 70000);
    fake_reboot(f); fake_run(f, 4000); pn_core_destroy(f->c); arm_(-1, false); memset(f->fs_ops, 0, sizeof f->fs_ops); memset(f->sv.op, 0, sizeof f->sv.op); fake_boot(f, PN_BOOT_WAKE_DEEP); fake_run(f, 20000);
    int ops = 0; for (int i = 0; i < FK_OPS; i++) ops += f->fs_ops[i]; CHECK_INT(ops, 0);
    PN_COPY(id, start(f)); fake_run(f, 8000); const int sent = mic_n(f); power_back(f, 0); pn_core_destroy(f->c); memset(f->sv.op, 0, sizeof f->sv.op); fake_boot(f, PN_BOOT_WAKE_DEEP); fake_run(f, 4000); saved(f, id, sent, false);
    fake_free(f);
}

/* 救的时候要清空、要关机：不再写盘 */
PN_TEST(wipe_while_fixing)
{
    for (int how = 0; how < 2; how++) {
        fake_t *f = rig_(11); char id[PN_S_ID]; PN_COPY(id, start(f)); fake_run(f, 20000); power_back(f, 0); f->lane[PN_LANE_SD].hold = true; fake_run(f, 3000);
        if (how) bus(f, PN_BUS_POWER_OFF, PN_OFF_USER); else { f->sv.wiping = true; bus(f, PN_BUS_WIPE, 0); }
        CHECK_INT(f->sv.n_settling, 0);                /* 救到一半断电也不要紧，不耽误关机 */
        f->lane[PN_LANE_SD].hold = false; fake_settle(f); K.n = 0; fake_run(f, 20000); CHECK_INT(K.n, 0); CHECK_INT(f->sv.n_card, 0);
        fake_free(f);
    }
}

PN_MAIN()
