/* 暂存的 C6 固件验得对不对：好的认、坏一个字节都不认，打包脚本打出来的和这里手写的格式一模一样 */
#include <sys/stat.h>
#include <unistd.h>
#include "c6f_img.h"
#include "host_crypto.h"
#include "mk.h"
#include "pn_test.h"

static uint8_t img[MK_PART], good[MK_PART], buf[4096];
static mk_t mk;
static int reads, fail_at;                             /* 第几次读的时候出错，0 = 不出错 */
static uint32_t read_top;                              /* 读到过的最高处 */

static int rd(void *u, uint32_t off, void *p, size_t n)
{
    if (++reads == fail_at) return PN_E_IO;
    if (n > MK_PART || off > MK_PART - n) { printf("  越界读 %u + %zu\n", off, n); abort(); }
    memcpy(p, (uint8_t *)u + off, n);
    if (off + n > read_top) read_top = off + (uint32_t)n;
    return PN_OK;
}

static c6f_why_t check(c6f_plan_t *p)
{
    const c6f_src_t s = { rd, img, &pn_host_crypto, buf, sizeof buf };
    reads = 0;
    return c6f_img_check(&s, p);
}

static void fresh(void)
{
    mk_c6img(&mk, img, 1200, 4300, "1.2.3", 7);
    memcpy(good, img, sizeof img);
    fail_at = 0;
}

PN_TEST(good_one)
{
    fresh();
    c6f_plan_t p;
    char md5[33];
    CHECK_INT(check(&p), C6F_OK);
    CHECK_STR(p.ver, "1.2.3");
    uint8_t sha[32];
    mk_sha256(mk.app, mk.app_n - 32, sha);
    CHECK_INT(p.id, mk_get32(sha));
    CHECK_INT(p.slot[0], 0x20000);
    CHECK_INT(p.slot[1], 0x200000);
    const struct { uint32_t src, at, len; const void *data; } want[C6F_SEGS] = {
        { MK_KIT + 32, 0x0, (uint32_t)mk.boot_n, mk.boot },
        { MK_KIT + 32 + (uint32_t)mk.boot_n, 0x8000, 3072, mk.ptab },
        { C6F_BLANK, 0xF000, 0x2000, NULL },
        { 0, 0x20000, (uint32_t)mk.app_n, mk.app },
    };
    static uint8_t ff[0x2000];
    memset(ff, 0xFF, sizeof ff);
    for (int i = 0; i < C6F_SEGS; i++) {
        CHECK_INT(p.seg[i].src, want[i].src);
        CHECK_INT(p.seg[i].at, want[i].at);
        CHECK_INT(p.seg[i].len, want[i].len);
        mk_md5(want[i].data ? want[i].data : ff, want[i].len, md5);
        CHECK_STR(p.seg[i].md5, md5);
    }
}

/* 段的长短、补齐的字节数都变一变，长度要算得和造的一样 */
PN_TEST(every_tail_length)
{
    for (size_t body = 1000; body < 1100; body += 4) {
        mk_c6img(&mk, img, body + 200, body, "9", (unsigned)body);
        c6f_plan_t p;
        CHECK_INT(check(&p), C6F_OK);
        CHECK_INT(p.seg[0].len, mk.boot_n);
        CHECK_INT(p.seg[3].len, mk.app_n);
    }
}

/* 有用的每一个字节都翻一遍：没有一个能混过去 */
PN_TEST(any_bad_byte)
{
    fresh();
    c6f_plan_t p;
    int passed = 0, app = 0, kit = 0;
    for (uint32_t i = 0; i < mk.app_n; i++) {
        img[i] ^= 1u << i % 8;
        const c6f_why_t w = check(&p);
        passed += w == C6F_OK;
        app += w == C6F_BAD_APP;
        img[i] = good[i];
    }
    const uint32_t kit_n = mk_get32(img + MK_KIT + 24);
    for (uint32_t i = MK_KIT; i < MK_KIT + kit_n; i++) {
        img[i] ^= 1u << i % 8;
        const c6f_why_t w = check(&p);
        passed += w == C6F_OK;
        kit += w == C6F_BAD_KIT || w == C6F_NO_KIT;
        img[i] = good[i];
    }
    CHECK_INT(passed, 0);
    CHECK_INT(app, mk.app_n - 2);                      /* 另外两个字节是芯片型号 */
    CHECK_INT(kit, kit_n);
    CHECK_INT(check(&p), C6F_OK);
}

/* 升级包写到一半断了：前面是新的，后面是擦空的或者旧的 */
PN_TEST(cut_short)
{
    fresh();
    c6f_plan_t p;
    for (uint32_t cut = 0; cut < mk.app_n; cut += 37) {
        memset(img + cut, 0xFF, mk.app_n - cut);
        CHECK_INT(check(&p), C6F_BAD_APP);
        memset(img + cut, 0x00, mk.app_n - cut);
        CHECK_INT(check(&p), C6F_BAD_APP);
        memcpy(img, good, mk.app_n);
    }
    memset(img, 0xFF, sizeof img);                     /* 出厂时只烧了 P4 的程序，没带 c6img */
    CHECK_INT(check(&p), C6F_NO_KIT);
}

PN_TEST(wrong_chip)
{
    fresh();
    c6f_plan_t p;
    mk.app_n = mk_image(img, MK_C3, "1.2.3", 4300, 1);
    CHECK_INT(check(&p), C6F_CHIP);
    fresh();
    mk_image(img + MK_KIT + 32, MK_C3, NULL, 1200, 1);
    mk_kit_seal(img + MK_KIT);
    CHECK_INT(check(&p), C6F_CHIP);
}

/* 校验全都重算过的「合法」坏东西：长度越界不许读出分区，也不许放行 */
PN_TEST(lengths_out_of_range)
{
    c6f_plan_t p;
    static const uint32_t bad[] = { 0xFFFFFFFC, 0xFFFFFFF0, 0x7FFFFFFC, 0x200000, 0x1E0000, 401, 402 };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        fresh();
        mk_put32(img + 28, bad[i]);
        CHECK_INT(check(&p), C6F_BAD_APP);
        for (int f = 2; f <= 6; f++) {                 /* 引导件头里的五个偏移和长度 */
            fresh();
            mk_put32(img + MK_KIT + 4 * f, bad[i]);
            if (mk_get32(img + MK_KIT + 24) <= 0x20000) mk_kit_seal(img + MK_KIT);
            CHECK(check(&p) == C6F_BAD_KIT);
        }
    }
    for (int n = 0; n < 256; n++) {                    /* 段数 */
        fresh();
        if (n == 3) continue;
        img[1] = (uint8_t)n;
        CHECK_INT(check(&p), C6F_BAD_APP);
    }
    /* 正好顶满应用区能用，再多 16 个字节就不行 */
    static uint8_t big[0x1F0000];
    const uint32_t full = MK_KIT - 24 - 3 * 8 - 16 - 32;
    fresh();
    CHECK_INT(mk_image(big, MK_C6, "1", full, 3), MK_KIT);
    memcpy(img, big, MK_KIT);
    CHECK_INT(check(&p), C6F_OK);
    CHECK_INT(p.seg[3].len, MK_KIT);
    CHECK_INT(mk_image(big, MK_C6, "1", full + 16, 3), MK_KIT + 16);
    memcpy(img, big, MK_KIT);
    CHECK_INT(check(&p), C6F_BAD_APP);
}

/* 校验字节错、可 SHA-256 是照着错的算的：C6 的引导程序认校验字节，这种烧进去起不来 */
PN_TEST(checksum_byte_alone)
{
    fresh();
    c6f_plan_t p;
    img[mk.app_n - 33] ^= 0x40;
    mk_sha256(img, mk.app_n - 32, img + mk.app_n - 32);
    CHECK_INT(check(&p), C6F_BAD_APP);
}

PN_TEST(no_hash_or_no_version)
{
    c6f_plan_t p;
    fresh();
    img[23] = 0;                                       /* 末尾没带 SHA-256 的镜像不收 */
    CHECK_INT(check(&p), C6F_BAD_APP);
    fresh();
    mk_image(img, MK_C6, NULL, 4300, 2);               /* 引导程序那样的镜像，格式都对，可它不是应用 */
    CHECK_INT(check(&p), C6F_BAD_APP);
}

/* 引导程序不许盖到分区表；分区表里要找得到 otadata 和应用槽 */
PN_TEST(kit_contents)
{
    c6f_plan_t p;
    fresh();
    uint8_t *k = img + MK_KIT;
    const size_t n = mk_image(k + 32, MK_C6, NULL, 0x8000, 5);
    mk_put32(k + 12, (uint32_t)n);
    mk_put32(k + 16, 32 + (uint32_t)n);
    mk_put32(k + 24, 32 + (uint32_t)n + 3072);
    mk_ptab(k + 32 + n);
    mk_kit_seal(k);
    CHECK_INT(check(&p), C6F_BAD_KIT);

    static const struct { int at; uint8_t v; } edit[] = {
        { 32 + 3, 1 },              /* 没有 otadata（改成了别的子类型） */
        { 32 + 5, 0xF1 },           /* otadata 没对齐到扇区 */
        { 32 + 9, 0x00 },           /* otadata 大小是 0 */
        { 64 + 3, 0x11 },           /* 没有 ota_0 */
        { 96 + 3, 0x12 },           /* 没有 ota_1 */
        { 64 + 10, 0x1D },          /* 应用槽比暂存区小 */
        { 96 + 10, 0x1D },
        { 96 + 7, 0x10 },           /* 有一条跑到 4 MB 外面 */
        { 96 + 11, 0xF0 },
    };
    for (size_t i = 0; i < sizeof edit / sizeof *edit; i++) {
        fresh();
        uint8_t *t = k + mk_get32(k + 16);
        CHECK(t[edit[i].at] != edit[i].v);
        t[edit[i].at] = edit[i].v;
        mk_kit_seal(k);
        CHECK_INT(check(&p), C6F_BAD_KIT);
    }
}

/* 单看一份应用：放在哪里都行，好的认、坏的不认，读的位置和长度都对齐到 4（C6 那头只这么读） */
static int rd4(void *u, uint32_t off, void *p, size_t n)
{
    if (off % 4 || n % 4) { printf("  没对齐：%#x + %zu\n", off, n); abort(); }
    return rd(u, off, p, n);
}

PN_TEST(one_app_anywhere)
{
    const c6f_src_t s = { rd4, img, &pn_host_crypto, buf, sizeof buf };
    fail_at = 0;
    for (size_t body = 4300; body < 4364; body += 4) {
        memset(img, 0xFF, sizeof img);
        const size_t n = mk_image(img + 0x1000, MK_C6, "2.0.0", body, (unsigned)body);
        reads = 0;
        CHECK_INT(c6f_img_app(&s, 0x1000), C6F_OK);
        const int all = reads;
        for (fail_at = 1; fail_at <= all; fail_at++) {
            reads = 0;
            CHECK_INT(c6f_img_app(&s, 0x1000), C6F_READ);
        }
        fail_at = 0;
        CHECK_INT(c6f_img_app(&s, 0), C6F_BAD_APP);
        CHECK_INT(c6f_img_app(&s, 0x1004), C6F_BAD_APP);
        img[0x1000 + n - 1] ^= 1;
        CHECK_INT(c6f_img_app(&s, 0x1000), C6F_BAD_APP);
    }
    mk_image(img, MK_C3, "2.0.0", 4300, 1);
    CHECK_INT(c6f_img_app(&s, 0), C6F_CHIP);
}

/* 闪存读不出来：哪一次读出错都要说读不出来，不许当成好的 */
PN_TEST(read_errors)
{
    fresh();
    c6f_plan_t p;
    CHECK_INT(check(&p), C6F_OK);
    const int all = reads;
    CHECK(all > 10);
    for (fail_at = 1; fail_at <= all; fail_at++) CHECK_INT(check(&p), C6F_READ);
    fail_at = 0;
    CHECK(read_top <= MK_PART);
}

static void put(const char *dir, const char *name, const void *p, size_t n)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(p, 1, n, f) != n || fclose(f)) { printf("  写不了 %s\n", path); abort(); }
}

/* 假的 C6 编译目录 → 打包脚本 → 和手写的一模一样，固件那边认 */
PN_TEST(pack_script)
{
    char dir[] = "/tmp/c6f.XXXXXX", cmd[1024];
    REQUIRE(mkdtemp(dir));
    fresh();
    static const char args[] =
        "{\"extra_esptool_args\":{\"chip\":\"esp32c6\"},\"bootloader\":{\"offset\":\"0x0\",\"file\":\"b.bin\"},"
        "\"partition-table\":{\"offset\":\"0x8000\",\"file\":\"t.bin\"},\"otadata\":{\"offset\":\"0xf000\",\"file\":\"o.bin\"},"
        "\"app\":{\"offset\":\"0x20000\",\"file\":\"a.bin\"}}";
    static uint8_t ff[0x2000];
    memset(ff, 0xFF, sizeof ff);
    put(dir, "flasher_args.json", args, sizeof args - 1);
    put(dir, "b.bin", mk.boot, mk.boot_n);
    put(dir, "t.bin", mk.ptab, 3072);
    put(dir, "o.bin", ff, sizeof ff);
    put(dir, "a.bin", mk.app, mk.app_n);
#define PY(fmt, ...) (snprintf(cmd, sizeof cmd, "python3 firmware/tools/pack_c6img.py " fmt " >/dev/null 2>&1", __VA_ARGS__), system(cmd))
    CHECK_INT(PY("-o %s/c6img.bin --c6 %s", dir, dir), 0);
    char path[512];
    snprintf(path, sizeof path, "%s/c6img.bin", dir);
    FILE *f = fopen(path, "rb");
    REQUIRE(f);
    CHECK_INT(fread(img, 1, sizeof img, f), sizeof img);
    CHECK_INT(fgetc(f), EOF);
    fclose(f);
    CHECK_MEM(img, good, sizeof img);
    c6f_plan_t p;
    CHECK_INT(check(&p), C6F_OK);
    CHECK_INT(PY("--check %s/c6img.bin --c6 %s", dir, dir), 0);

    /* 该拦的要拦住：改坏一个字节、和编译目录里的不是同一份、C6 的布局变了、给别的芯片的 */
    img[500] ^= 1;
    put(dir, "bad.bin", img, sizeof img);
    CHECK(PY("--check %s/bad.bin", dir) != 0);
    mk.app_n = mk_image(mk.app, MK_C6, "1.2.4", 4300, 9);
    put(dir, "a.bin", mk.app, mk.app_n);
    CHECK_INT(PY("--check %s/c6img.bin", dir), 0);
    CHECK(PY("--check %s/c6img.bin --c6 %s", dir, dir) != 0);
    mk.ptab[2 * 32 + 6] = 3;                            /* ota_0 挪到 0x30000，烧录清单没跟着改 */
    put(dir, "t.bin", mk.ptab, 3072);
    CHECK(PY("-o %s/x.bin --c6 %s", dir, dir) != 0);
    mk_ptab(mk.ptab);
    mk.ptab[3 * 32 + 3] = 0x12;                         /* 没有第二个应用槽 */
    put(dir, "t.bin", mk.ptab, 3072);
    CHECK(PY("-o %s/x.bin --c6 %s", dir, dir) != 0);
    mk_ptab(mk.ptab);
    put(dir, "t.bin", mk.ptab, 3072);
    mk.app_n = mk_image(mk.app, MK_C3, "1.2.4", 4300, 9);
    put(dir, "a.bin", mk.app, mk.app_n);
    CHECK(PY("-o %s/x.bin --c6 %s", dir, dir) != 0);
    snprintf(path, sizeof path, "%s/x.bin", dir);
    CHECK(access(path, F_OK) != 0);                     /* 没成就不留文件 */
    snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
    CHECK_INT(system(cmd), 0);
}

PN_MAIN()
