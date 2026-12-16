/* 两个盘的文件操作，录音盘的速度、故障、写满、断电 */
#include "t.h"
#include "bsp.h"
#include "esp_timer.h"
#include "plat_store.h"
#include "sd_card.h"

#define FS plat_store_port()
#define DIRN "_t"
#define BUFN 65536

static uint8_t *buf(void) { static uint8_t *b; if (!b) b = plat_psram(BUFN); return b; }

/* 返回第一个出的错 */
static int put(pn_vol_t v, const char *path, pn_omode_t m, uint32_t off, uint32_t n, uint32_t seed, size_t step)
{
    pn_file_t *f = FS->open(NULL, v, path, m);
    if (!f) return PN_E_NOTFOUND;
    int r = PN_OK;
    for (uint32_t i = 0; i < n && r == PN_OK; i += step) {
        size_t k = n - i < step ? n - i : step;
        t_fill(buf(), k, off + i, seed);
        r = FS->write(NULL, f, buf(), k);
    }
    int s = FS->sync(NULL, f), c = FS->close(NULL, f);
    return r ? r : s ? s : c;
}

static bool check(pn_vol_t v, const char *path, uint32_t n, uint32_t seed)
{
    pn_file_t *f = FS->open(NULL, v, path, PN_O_READ);
    if (!f) return false;
    bool ok = true;
    for (uint32_t i = 0; i < n && ok; i += BUFN) {
        size_t k = n - i < BUFN ? n - i : BUFN;
        ok = FS->read(NULL, f, buf(), k) == (int)k && t_same(buf(), k, i, seed);
    }
    FS->close(NULL, f);
    return ok;
}

static int mount_or_format(pn_vol_t v)
{
    int r = FS->mount(NULL, v);
    if (r == PN_E_CRC) { printf("   没有文件系统，格式化\n"); r = FS->format(NULL, v); }
    return r;
}

static int count(void *u, const char *name, const pn_stat_t *st) { int *c = u; c[st->dir]++; return 0; }
static int one(void *u, const char *name, const pn_stat_t *st) { ++*(int *)u; return 1; }
static int nested(void *u, const char *name, const pn_stat_t *st) { pn_stat_t s; char p[64]; snprintf(p, sizeof p, DIRN "/many/%s", name); if (FS->stat_(NULL, *(pn_vol_t *)u, p, &s) == PN_OK) FS->unlink_(NULL, *(pn_vol_t *)u, p); return 1; }

void t_fs(void *vol)
{
    pn_vol_t v = (pn_vol_t)(intptr_t)vol;
    uint64_t total = 0, fr = 0;
    pn_stat_t st;
    int r = mount_or_format(v);
    T_EQ(r, PN_OK);
    if (r) return;
    T_EQ(FS->mount(NULL, v), PN_OK);                                    /* 再挂一次没事 */
    T_EQ(FS->space(NULL, v, &total, &fr), PN_OK); T(total > 0 && fr <= total);
    printf("   容量 %llu KB，空闲 %llu KB\n", (unsigned long long)(total / 1024), (unsigned long long)(fr / 1024));
    if (v == PN_VOL_SD) { T(plat_cap_get(PN_CAP_SD)); plat_sd_info_t i; plat_store_sd_info(&i); printf("   卡 %s，%llu KB，%lu kHz\n", i.name, (unsigned long long)(i.bytes / 1024), (unsigned long)i.khz); }
    FS->rmtree(NULL, v, DIRN);

    T(!FS->open(NULL, v, DIRN "/a", PN_O_WRITE));                       /* 上级目录不在 */
    T_EQ(FS->mkdirs(NULL, v, "/" DIRN "/d1/d2/"), PN_OK);
    T_EQ(FS->mkdirs(NULL, v, DIRN "/d1/d2"), PN_OK);
    T(!FS->open(NULL, v, DIRN "/a", PN_O_READ));
    T(!FS->open(NULL, v, DIRN "/a", PN_O_RDWR));
    T(!FS->open(NULL, v, DIRN "/d1", PN_O_WRITE));                      /* 是目录 */
    T_EQ(put(v, DIRN "/a", PN_O_WRITE, 0, 33333, 1, 777), PN_OK);
    T_EQ(put(v, DIRN "/a", PN_O_APPEND, 33333, 1000, 1, 1000), PN_OK);
    T(check(v, DIRN "/a", 34333, 1));
    T_EQ(FS->mkdirs(NULL, v, DIRN "/a"), PN_E_EXIST);                   /* 同名的是文件 */
    T_EQ(FS->stat_(NULL, v, DIRN "/a", &st), PN_OK); T_EQ(st.size, 34333); T(!st.dir);
    T_EQ(FS->stat_(NULL, v, DIRN "/d1", &st), PN_OK); T(st.dir);
    T_EQ(FS->stat_(NULL, v, DIRN "/zz", &st), PN_E_NOTFOUND);

    pn_file_t *f = FS->open(NULL, v, DIRN "/a", PN_O_RDWR);             /* 中间改一段，不能清空 */
    T(f != NULL);
    if (f) {
        uint8_t x[4] = { 9, 9, 9, 9 }, y[4];
        T_EQ(FS->seek(NULL, f, 100), PN_OK); T_EQ(FS->write(NULL, f, x, 4), PN_OK);
        T_EQ(FS->seek(NULL, f, 100), PN_OK); T_EQ(FS->read(NULL, f, y, 4), 4); T(!memcmp(x, y, 4));
        T_EQ(FS->seek(NULL, f, 34331), PN_OK); T_EQ(FS->read(NULL, f, y, 4), 2); T_EQ(FS->read(NULL, f, y, 4), 0);
        T(FS->unlink_(NULL, v, DIRN "/a") != PN_OK);                    /* 开着的文件不许删 */
        T_EQ(FS->unmount(NULL, v), PN_E_STATE);
        T_EQ(FS->close(NULL, f), PN_OK);
    }
    T_EQ(FS->stat_(NULL, v, DIRN "/a", &st), PN_OK); T_EQ(st.size, 34333);

    T_EQ(put(v, DIRN "/b", PN_O_WRITE, 0, 100, 2, 100), PN_OK);
    T_EQ(FS->rename_(NULL, v, DIRN "/a", DIRN "/b"), PN_E_EXIST);
    T_EQ(FS->rename_(NULL, v, DIRN "/zz", DIRN "/c"), PN_E_NOTFOUND);
    T_EQ(FS->rename_(NULL, v, DIRN "/b", DIRN "/d1/d2/seg_0001.opus"), PN_OK);
    T(check(v, DIRN "/d1/d2/seg_0001.opus", 100, 2));
    T_EQ(put(v, DIRN "/b", PN_O_WRITE, 0, 200, 3, 200), PN_OK);
    if (v == PN_VOL_DATA) {
        T_EQ(FS->replace(NULL, v, DIRN "/b", DIRN "/a"), PN_OK);
        T_EQ(FS->stat_(NULL, v, DIRN "/b", NULL), PN_E_NOTFOUND); T(check(v, DIRN "/a", 200, 3));
    } else T_EQ(FS->replace(NULL, v, DIRN "/b", DIRN "/a"), PN_E_UNSUPPORTED);

    T_EQ(FS->mkdirs(NULL, v, DIRN "/many/sub"), PN_OK);
    for (int i = 0; i < 60; i++) { char p[64]; snprintf(p, sizeof p, DIRN "/many/%sf_%03d.part", i % 3 ? "" : "sub/", i); T_EQ(put(v, p, PN_O_WRITE, 0, 10, 4, 10), PN_OK); }
    int c[2] = { 0 }, n = 0;
    T_EQ(FS->list(NULL, v, DIRN "/many", count, c), PN_OK); T_EQ(c[0], 40); T_EQ(c[1], 1);
    T_EQ(FS->list(NULL, v, DIRN "/many", one, &n), PN_OK); T_EQ(n, 1);
    T_EQ(FS->list(NULL, v, DIRN "/many/sub", nested, &v), PN_OK);       /* 回调里再调别的函数，不许锁死 */
    T_EQ(FS->list(NULL, v, DIRN "/none", count, c), PN_E_NOTFOUND);
    T_EQ(FS->list(NULL, v, "", count, c), PN_OK);

    char lng[260]; memset(lng, 'x', sizeof lng); lng[259] = 0;
    T_EQ(FS->stat_(NULL, v, "../data/x", NULL), PN_E_ARG); T_EQ(FS->stat_(NULL, v, DIRN "/../x", NULL), PN_E_ARG);
    T_EQ(FS->stat_(NULL, v, lng, NULL), PN_E_TOOBIG); T_EQ(FS->rmtree(NULL, v, "/"), PN_E_ARG);
    T_EQ(FS->unlink_(NULL, v, DIRN "/zz"), PN_E_NOTFOUND); T_EQ(FS->rmtree(NULL, v, DIRN "/zz"), PN_E_NOTFOUND);

    if (v == PN_VOL_SD) {                                              /* 一次最多 8 个 */
        pn_file_t *h[9]; char p[32];
        for (int i = 0; i < 9; i++) { snprintf(p, sizeof p, DIRN "/h%d", i); h[i] = FS->open(NULL, v, p, PN_O_WRITE); T((h[i] != NULL) == (i < 8)); }
        for (int i = 0; i < 9; i++) if (h[i]) T_EQ(FS->close(NULL, h[i]), PN_OK);
    }
    int64_t t0 = esp_timer_get_time();
    T_EQ(FS->rmtree(NULL, v, DIRN), PN_OK);
    printf("   删掉 60 多个文件的目录 %lld ms\n", (long long)((esp_timer_get_time() - t0) / 1000));
    T_EQ(FS->stat_(NULL, v, DIRN, NULL), PN_E_NOTFOUND);

    T_EQ(FS->unmount(NULL, v), PN_OK);
    T(!FS->open(NULL, v, "x", PN_O_READ)); T_EQ(FS->stat_(NULL, v, "x", NULL), PN_E_STATE);
    t0 = esp_timer_get_time();
    T_EQ(FS->mount(NULL, v), PN_OK);
    printf("   重新挂载 %lld ms\n", (long long)((esp_timer_get_time() - t0) / 1000));
}

void t_sd_speed(void *u)
{
    enum { TOTAL = 8 << 20 };
    static const size_t STEP[] = { 4096, 16384, 65536 };
    T_EQ(FS->mkdirs(NULL, PN_VOL_SD, DIRN), PN_OK);
    for (size_t i = 0; i < PN_ARRAY_LEN(STEP); i++) {
        int64_t tw = 0, tr = 0;
        pn_file_t *f = FS->open(NULL, PN_VOL_SD, DIRN "/speed", PN_O_WRITE);
        T(f != NULL);
        if (!f) return;
        for (uint32_t o = 0; o < TOTAL; o += STEP[i]) {
            t_fill(buf(), STEP[i], o, 5);
            int64_t t = esp_timer_get_time();
            T_EQ(FS->write(NULL, f, buf(), STEP[i]), PN_OK);
            tw += esp_timer_get_time() - t;
        }
        int64_t t = esp_timer_get_time();
        T_EQ(FS->close(NULL, f), PN_OK);
        tw += esp_timer_get_time() - t;
        f = FS->open(NULL, PN_VOL_SD, DIRN "/speed", PN_O_READ);
        bool ok = true;
        for (uint32_t o = 0; o < TOTAL && ok; o += STEP[i]) {
            t = esp_timer_get_time();
            ok = FS->read(NULL, f, buf(), STEP[i]) == (int)STEP[i];
            tr += esp_timer_get_time() - t;
            ok = ok && t_same(buf(), STEP[i], o, 5);
        }
        T(ok);
        FS->close(NULL, f);
        double w = TOTAL / (double)tw, r = TOTAL / (double)tr;
        printf("   每次 %u KB：写 %.1f MB/s，读 %.1f MB/s%s\n", (unsigned)(STEP[i] / 1024), w, r, STEP[i] == 65536 && (w < 4 || r < 8) ? "  ← 低于自检线：写 4、读 8（调研 08 §3.9）" : "");
    }
    plat_sd_info_t i; plat_store_sd_info(&i);
    printf("   单次读写最久 %lu ms，重试 %lu，断电重来 %lu\n", (unsigned long)i.max_io_ms, (unsigned long)i.retries, (unsigned long)i.restarts);
    T_EQ(FS->unlink_(NULL, PN_VOL_SD, DIRN "/speed"), PN_OK);
}

/* 写卡、无线、马达错开 */
static void turns(void)
{
    int64_t t[2];
    for (int i = 0; i < 2; i++) {
        if (i) T(bsp_burst_begin(BSP_BURST_WIFI, 0));                  /* 无线一直占着不放：写卡等够了照写 */
        t[i] = esp_timer_get_time();
        T_EQ(put(PN_VOL_SD, DIRN "/f", PN_O_WRITE, 0, 16384, 9, 16384), PN_OK);
        t[i] = esp_timer_get_time() - t[i];
        if (i) bsp_burst_end(BSP_BURST_WIFI);
    }
    printf("   写 16 KB：平时 %lld ms，无线占着时 %lld ms\n", (long long)(t[0] / 1000), (long long)(t[1] / 1000));
    T(t[1] - t[0] >= 100000);
    T(bsp_burst_begin(BSP_BURST_WIFI, 0)); bsp_burst_end(BSP_BURST_WIFI);      /* 写完有没有让出来 */
}

void t_sd_fault(void *u)
{
    static const struct { sd_fault_t k; const char *n; } K[] = { { SD_FAULT_TIMEOUT, "超时被盖掉" }, { SD_FAULT_CMD25, "CMD25 出错被盖掉" }, { SD_FAULT_R1, "R1 出错位没人看" } };
    plat_sd_info_t a, b;
    T_EQ(FS->mkdirs(NULL, PN_VOL_SD, DIRN), PN_OK);
    T_EQ(put(PN_VOL_SD, DIRN "/old", PN_O_WRITE, 0, 50000, 8, 4096), PN_OK);
    turns();
    for (size_t i = 0; i < PN_ARRAY_LEN(K); i++) {
        plat_store_sd_info(&a);
        sd_card_fault(K[i].k, 2);                                      /* 坏两次，第三次就好 */
        T_EQ(put(PN_VOL_SD, DIRN "/f", PN_O_WRITE, 0, 100000, 10 + i, 32768), PN_OK);
        sd_card_fault(SD_FAULT_NONE, 0);
        plat_store_sd_info(&b);
        printf("   %s：重试 %lu 次，其中驱动说成功的 %lu 次\n", K[i].n, (unsigned long)(b.retries - a.retries), (unsigned long)(b.hidden - a.hidden));
        T_EQ(b.retries - a.retries, 2); T_EQ(b.restarts, a.restarts);
        T(check(PN_VOL_SD, DIRN "/f", 100000, 10 + i));
    }
    plat_store_sd_info(&a);
    sd_card_fault(SD_FAULT_R1, 3);                                     /* 坏三次：断电重来以后好了，文件不用重开 */
    T_EQ(put(PN_VOL_SD, DIRN "/f", PN_O_WRITE, 0, 100000, 20, 32768), PN_OK);
    sd_card_fault(SD_FAULT_NONE, 0);
    plat_store_sd_info(&b);
    T_EQ(b.restarts - a.restarts, 1); T(check(PN_VOL_SD, DIRN "/f", 100000, 20));
    printf("   断电重来以后的时钟 %lu kHz\n", (unsigned long)b.khz);

    int64_t t0 = esp_timer_get_time();
    sd_card_fault(SD_FAULT_TIMEOUT, 1 << 30);                          /* 一直坏 */
    T_EQ(put(PN_VOL_SD, DIRN "/g", PN_O_WRITE, 0, 100000, 21, 32768), PN_E_IO);
    printf("   一直写不进：%lld ms 后报错\n", (long long)((esp_timer_get_time() - t0) / 1000));
    sd_card_fault(SD_FAULT_NONE, 0);
    T_EQ(FS->unmount(NULL, PN_VOL_SD), PN_OK);
    T_EQ(FS->mount(NULL, PN_VOL_SD), PN_OK);
    T(check(PN_VOL_SD, DIRN "/old", 50000, 8));
    T_EQ(FS->rmtree(NULL, PN_VOL_SD, DIRN), PN_OK);
}

void t_sd_full(void *u)
{
    uint64_t total, f0, f1;
    T_EQ(FS->mkdirs(NULL, PN_VOL_SD, DIRN), PN_OK);
    T_EQ(put(PN_VOL_SD, DIRN "/keep", PN_O_WRITE, 0, 100000, 30, 65536), PN_OK);
    T_EQ(FS->space(NULL, PN_VOL_SD, &total, &f0), PN_OK);
    pn_file_t *f = FS->open(NULL, PN_VOL_SD, DIRN "/big", PN_O_WRITE);
    int r = PN_OK;
    uint64_t n = 0;
    t_fill(buf(), BUFN, 0, 31);
    while (r == PN_OK) { r = FS->write(NULL, f, buf(), BUFN); n += r == PN_OK ? BUFN : 0; }
    T_EQ(r, PN_E_NOSPACE);
    T_EQ(FS->close(NULL, f), PN_OK);
    T_EQ(FS->space(NULL, PN_VOL_SD, &total, &f1), PN_OK); T(f1 < 16384);
    printf("   写进 %llu KB 后满了，剩 %llu 字节\n", (unsigned long long)(n / 1024), (unsigned long long)f1);
    T(put(PN_VOL_SD, DIRN "/more", PN_O_WRITE, 0, 20000, 32, 20000) != PN_OK);
    T(check(PN_VOL_SD, DIRN "/keep", 100000, 30));
    T_EQ(FS->unlink_(NULL, PN_VOL_SD, DIRN "/big"), PN_OK);
    FS->unlink_(NULL, PN_VOL_SD, DIRN "/more");
    T_EQ(FS->space(NULL, PN_VOL_SD, &total, &f1), PN_OK); T_EQ(f1, f0);
    T_EQ(put(PN_VOL_SD, DIRN "/more", PN_O_WRITE, 0, 20000, 32, 20000), PN_OK);
    T_EQ(FS->rmtree(NULL, PN_VOL_SD, DIRN), PN_OK);
}

void t_crash_make(void *u)
{
    T_EQ(FS->mkdirs(NULL, PN_VOL_DATA, DIRN), PN_OK);
    T_EQ(put(PN_VOL_DATA, DIRN "/cfg", PN_O_WRITE, 0, 3000, 40, 3000), PN_OK);
    pn_file_t *t = FS->open(NULL, PN_VOL_DATA, DIRN "/cfg.tmp", PN_O_WRITE);
    t_fill(buf(), 5000, 0, 41);
    T_EQ(FS->write(NULL, t, buf(), 5000), PN_OK);

    T_EQ(FS->mkdirs(NULL, PN_VOL_SD, DIRN "/rec"), PN_OK);
    T_EQ(put(PN_VOL_SD, DIRN "/rec/seg_0001.opus", PN_O_WRITE, 0, 180000, 42, 65536), PN_OK);
    pn_file_t *f = FS->open(NULL, PN_VOL_SD, DIRN "/rec/seg_0002.part", PN_O_WRITE);
    t_fill(buf(), 60000, 0, 43);
    T_EQ(FS->write(NULL, f, buf(), 60000), PN_OK);
    T_EQ(FS->sync(NULL, f), PN_OK);
    T_EQ(FS->write(NULL, f, buf(), 60000), PN_OK);                      /* 这一段没同步 */
    sd_card_stop();                                                     /* bsp 关机前走的就是这里。两个文件都没关 */
    int64_t t0 = esp_timer_get_time();
    T_EQ(FS->write(NULL, f, buf(), 60000), PN_E_IO);
    T(sd_card_mount() != PN_OK);                                        /* 断了就不许再上电 */
    printf("   停下以后再写、再挂，%lld ms 就报错\n", (long long)((esp_timer_get_time() - t0) / 1000));
}

void t_crash_check(void *u)
{
    pn_stat_t st = { 0 };
    T(check(PN_VOL_DATA, DIRN "/cfg", 3000, 40));
    T_EQ(FS->rmtree(NULL, PN_VOL_DATA, DIRN), PN_OK);
    T_EQ(FS->mount(NULL, PN_VOL_SD), PN_OK);
    T(check(PN_VOL_SD, DIRN "/rec/seg_0001.opus", 180000, 42));
    T(check(PN_VOL_SD, DIRN "/rec/seg_0002.part", 60000, 43));          /* 同步过的都在 */
    T_EQ(FS->stat_(NULL, PN_VOL_SD, DIRN "/rec/seg_0002.part", &st), PN_OK);
    printf("   没关的文件重启后是 %lu 字节（同步到 60000）\n", (unsigned long)st.size);
    T_EQ(FS->rmtree(NULL, PN_VOL_SD, DIRN), PN_OK);
    T_EQ(FS->unmount(NULL, PN_VOL_SD), PN_OK);
}
