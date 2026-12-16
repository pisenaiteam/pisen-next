/*
 * 烧 C6 的整个流程，对面是 fake_c6.c。协议那一层是真的 esp-serial-flasher。
 * 要守住的是：不管在哪一步、怎么坏，最后脚和串口都还原，C6 回到正常启动，配对密钥那一段一个字节都没动过；
 * 自动救的时候，好的固件一个字节都不动。
 */
#include "c6f_flow.h"
#include "c6f_img.h"
#include "fake_c6.h"
#include "host_crypto.h"
#include "mk.h"
#include "pn_test.h"

static uint8_t img[MK_PART], buf[4096];
static mk_t mk;
static fake_c6_t chip;
static c6f_hw_t hw;
static c6f_plan_t plan;
static c6f_res_t res;
static int reads, read_fail;

static int rd(void *u, uint32_t off, void *p, size_t n)
{
    if (++reads == read_fail) return PN_E_IO;
    memcpy(p, img + off, n);
    return PN_OK;
}
static const c6f_src_t SRC = { rd, NULL, &pn_host_crypto, buf, sizeof buf };

/* 空片 + 一份小镜像。配对密钥和第二个应用槽里放上记号 */
static void fresh(void)
{
    mk_c6img(&mk, img, 5000, 20000, "1.0.0", 3);
    reads = read_fail = 0;
    if (c6f_img_check(&SRC, &plan)) abort();
    fc_init(&chip);
    fc_hw(&chip, &hw);
    for (int i = 0x9000; i < 0xF000; i++) chip.flash[i] = (uint8_t)(i * 7);
    for (int i = 0x200000; i < 0x201000; i++) chip.flash[i] = (uint8_t)(i * 5);
    memset(chip.flash + 0xF000, 0x5A, 0x2000);          /* otadata 指着别的槽 */
    reads = 0;
}

static bool blank(uint32_t at, uint32_t n) { while (n--) if (chip.flash[at + n] != 0xFF) return false; return true; }

/* otadata 是空的，或者 C6 已经启动过、自己记了一条「用第一个槽」 */
static bool first_slot(void) { return blank(0xF020, 0x1FE0) && (blank(0xF000, 32) || mk_get32(chip.flash + 0xF000) == 1); }

static bool burned(void)
{
    return !memcmp(chip.flash, mk.boot, mk.boot_n) && !memcmp(chip.flash + 0x8000, mk.ptab, 3072) && first_slot() &&
           !memcmp(chip.flash + 0x20000, mk.app, mk.app_n);
}

/* 每次做完，成不成都要这样 */
static bool let_go(void)
{
    const bool ok = !chip.taken && chip.gives == 1 && !chip.boot_low && !chip.en_low && chip.outside == 0 && chip.gates <= 1 && !chip.pct_back;
    fc_run(&chip, 100);
    return ok && chip.mode == M_APP;                    /* 不是还留在下载模式或 stub 里 */
}

static bool clean(void)
{
    bool ok = let_go();
    for (int i = 0x9000; i < 0xF000; i++) ok &= chip.flash[i] == (uint8_t)(i * 7);
    for (int i = 0x200000; i < 0x201000; i++) ok &= chip.flash[i] == (uint8_t)(i * 5);
    return ok;
}

/* 接着在同一颗上再来一次 */
static void again(void)
{
    fc_run(&chip, 100);
    memset(chip.erases, 0, sizeof chip.erases);
    chip.gives = chip.gates = 0;
    chip.pct = -1;
}

static c6f_why_t go(void) { return c6f_flow_burn(&hw, &SRC, &plan, false, &res); }
static c6f_why_t rescue(void) { return c6f_flow_burn(&hw, &SRC, &plan, true, &res); }

PN_TEST(blank_chip)
{
    fresh();
    CHECK_INT(go(), C6F_OK);
    CHECK(burned());
    CHECK(clean());
    CHECK_INT(chip.gates, 1);
    CHECK_INT(chip.pct, 100);
    CHECK_INT(res.bps, 921600);
    CHECK_INT(res.wrote, mk.boot_n + 3072 + 0x2000 + mk.app_n);
    CHECK(res.ms > 100 && res.ms < 5000);
    CHECK_STR(chip.log, "");                            /* 一切正常时不打日志，「和要写的不一样」不算错 */
}

/* 已经是这一版：只把 C6 启动时自己往 otadata 记的那一条擦掉，别的不写 */
PN_TEST(same_version_again)
{
    fresh();
    CHECK_INT(go(), C6F_OK);
    again();
    CHECK(!blank(0xF000, 0x1000));                      /* 启动过了，真的会记 */
    CHECK_INT(go(), C6F_OK);
    CHECK(burned());
    CHECK_INT(res.wrote, 0x2000);
    for (int i = 0; i < 1024; i++) CHECK_INT(chip.erases[i], i == 15 || i == 16);
    CHECK_INT(chip.pct, 100);
    CHECK(clean());
}

/* 升级断电、只有应用坏了：引导程序和分区表没坏就不去擦它 */
PN_TEST(only_the_broken_part)
{
    fresh();
    CHECK_INT(go(), C6F_OK);
    again();
    memset(chip.flash + 0x22000, 0, 0x1000);
    CHECK_INT(go(), C6F_OK);
    CHECK(burned());
    CHECK_INT(res.wrote, 0x2000 + mk.app_n);
    for (int i = 0; i < 15; i++) CHECK_INT(chip.erases[i], 0);
    CHECK(clean());
}

PN_TEST(line_too_bad_for_high_speed)
{
    fresh();
    chip.fast_bad = true;
    CHECK_INT(go(), C6F_OK);
    CHECK(burned());
    CHECK_INT(res.bps, 115200);
    CHECK(clean());
}

PN_TEST(not_our_chip)
{
    fresh();
    chip.chip_id = 5;
    CHECK_INT(go(), C6F_NOT_C6);
    CHECK_INT(chip.gates, 0);
    CHECK(blank(0, 0x9000));
    CHECK(clean());
    fresh();
    chip.chip_id = 5;
    chip.no_sec_info = true;
    CHECK_INT(go(), C6F_NOT_C6);
    CHECK(clean());
    fresh();                                            /* 老 ROM 不认那条命令，靠魔数寄存器也认得出 */
    chip.no_sec_info = true;
    CHECK_INT(go(), C6F_OK);
    CHECK(burned());
    CHECK(clean());
}

/* 无线没让路：一下都不碰 */
PN_TEST(not_given)
{
    fresh();
    chip.take_rc = C6F_NO_PAUSE;
    CHECK_INT(go(), C6F_NO_PAUSE);
    CHECK_INT(chip.gives, 0);
    CHECK_INT(chip.cmds, 0);
    CHECK(chip.mode == M_APP);
    CHECK(blank(0, 0x9000));
}

/* 最后那一声没点头：闪存不动，人放回去 */
PN_TEST(gate_says_no)
{
    fresh();
    chip.gate_rc = C6F_COUNT;
    CHECK_INT(go(), C6F_COUNT);
    CHECK_INT(chip.gates, 1);
    CHECK_INT(res.wrote, 0);
    CHECK(blank(0, 0x9000));
    for (int i = 0; i < 1024; i++) CHECK_INT(chip.erases[i], 0);
    CHECK(clean());
}

PN_TEST(dead_from_the_start)
{
    fresh();
    chip.fault = F_DEAD;
    CHECK_INT(go(), C6F_NO_ROM);
    CHECK_INT(chip.gates, 0);
    CHECK(res.ms < 4000);                               /* ROM 不应答要很快有结论 */
    CHECK(clean());
}

static const char *const NAME[F_KINDS] = { "", "一条不应答", "不应答到复位", "再也不应答", "一条回错", "一直回错到复位", "自己重启", "写错一位", "MD5 总不对" };

/* 每一条命令都坏一遍，各种坏法。坏一次的、复位能好的都要烧得成；好不了的要说没成 */
PN_TEST(every_command_every_fault)
{
    fresh();
    CHECK_INT(go(), C6F_OK);
    const int all = chip.cmds;
    CHECK(all > 40);
    for (int k = F_MUTE1; k < F_KINDS; k++) {
        int ok = 0, no = 0, bad = 0;
        for (int at = 1; at <= all; at++) {
            fresh();
            chip.fault = (fault_t)k;
            chip.fault_at = at;
            const c6f_why_t w = go();
            const bool good = burned();
            /* 说成了就得真成了；没成的原因要对得上 */
            if (!clean() || (w == C6F_OK && !good) || (w && w != C6F_NO_ROM && w != C6F_TALK && w != C6F_VERIFY)) {
                bad++;
                printf("  %s，第 %d 条：结果 %d，内容 %d，模式 %d\n%s", NAME[k], at, w, good, chip.mode, chip.log);
            }
            if (w) no++; else ok++;
        }
        printf("  %-14s 共 %d 处：烧成 %d，没成 %d\n", NAME[k], all, ok, no);
        CHECK_INT(bad, 0);
        if (k == F_DEAD || k == F_MD5) CHECK(no > 0);
        else CHECK_INT(no, 0);
    }
}

/* 烧到一半彻底断了，下次接着来能烧好，已经写好的段不重写 */
PN_TEST(cut_then_again)
{
    fresh();
    CHECK_INT(go(), C6F_OK);
    const int all = chip.cmds;
    fresh();
    chip.fault = F_DEAD;
    chip.fault_at = all - 4;                            /* 在写应用的时候 */
    CHECK(go() != C6F_OK);
    CHECK(!burned());
    CHECK(clean());
    chip.fault = F_NONE;
    again();
    CHECK_INT(rescue(), C6F_OK);
    CHECK(burned());
    CHECK_INT(res.wrote, mk.app_n);
    CHECK_INT(chip.erases[0], 0);
    CHECK(clean());
}

/* P4 自己的闪存读不出来：哪一次读都试一遍。没读全就不能说烧好了，别的照样收拾干净 */
PN_TEST(source_read_errors)
{
    fresh();
    CHECK_INT(go(), C6F_OK);
    const int all = reads;
    CHECK(all >= 8);
    for (int i = 1; i <= all; i++) {
        fresh();
        read_fail = i;
        CHECK_INT(go(), C6F_READ);
        CHECK(!burned());
        CHECK(clean());
    }
}

/* 验过以后镜像被人改了：写进去的和验过的对不上，要露出来 */
PN_TEST(source_changed_after_check)
{
    fresh();
    img[9000] ^= 4;
    CHECK_INT(go(), C6F_VERIFY);
    CHECK(clean());
}

/* ---------- 自动救：没有人点头，C6 里的固件没坏就一个字节都不许写 ---------- */

static uint8_t was[sizeof chip.flash];
static size_t old_n;                                    /* 那一版应用多长 */

/* 一颗好好的 C6：引导程序、分区表是出厂那一份，应用是另外一版，放在第 slot 个槽，另一个槽是半截的。已经启动过 */
static uint8_t *good_chip(int slot)
{
    fresh();
    uint8_t *const app[2] = { chip.flash + 0x20000, chip.flash + 0x200000 };
    memcpy(chip.flash, mk.boot, mk.boot_n);
    memcpy(chip.flash + 0x8000, mk.ptab, 3072);
    memset(chip.flash + 0xF000, 0xFF, 0x2000);
    old_n = mk_image(app[slot], MK_C6, "0.9.0", 30000, 77);
    memcpy(app[!slot], mk.app, mk.app_n / 2);
    fc_power(&chip);
    memcpy(was, chip.flash, sizeof was);
    return app[slot];
}

static bool same_from(uint32_t at) { return !memcmp(chip.flash + at, was + at, sizeof was - at); }

PN_TEST(rescue_leaves_good_firmware)
{
    for (int slot = 0; slot < 2; slot++) {
        good_chip(slot);
        CHECK(!blank(0xF000, 0x1000));
        CHECK_INT(rescue(), C6F_INTACT);
        CHECK(same_from(0));
        CHECK_INT(res.wrote, 0);
        CHECK_INT(chip.gates, 0);                       /* 没动手就不算用掉一次 */
        CHECK_INT(res.bps, 921600);
        CHECK_STR(chip.log, "");
        CHECK(let_go());
        again();
        CHECK_INT(go(), C6F_OK);                        /* 人点了头的照样烧 */
        CHECK(burned());
    }
}

/* 好好的 C6，每一条命令都坏一遍：不管怎么坏都不许动它，也不许说成是烧好了 */
PN_TEST(rescue_good_firmware_every_fault)
{
    good_chip(1);
    CHECK_INT(rescue(), C6F_INTACT);
    const int all = chip.cmds;
    for (int k = F_MUTE1; k < F_KINDS; k++) {
        int saw = 0, no = 0, bad = 0;
        for (int at = 1; at <= all; at++) {
            good_chip(1);
            chip.fault = (fault_t)k;
            chip.fault_at = at;
            const c6f_why_t w = rescue();
            const bool kept = same_from(0);
            if (!let_go() || !kept || !same_from(0) || (w != C6F_INTACT && w != C6F_NO_ROM && w != C6F_TALK && w != C6F_VERIFY)) {
                bad++;
                printf("  %s，第 %d 条：结果 %d，内容没动 %d，模式 %d\n%s", NAME[k], at, w, kept, chip.mode, chip.log);
            }
            if (w == C6F_INTACT) saw++; else no++;
        }
        printf("  %-14s 共 %d 处：看出固件没坏 %d，没说上话 %d\n", NAME[k], all, saw, no);
        CHECK_INT(bad, 0);
        if (k == F_DEAD || k == F_MD5) CHECK(no > 0);
        else CHECK_INT(no, 0);
    }
}

/* 应用好好的，坏的是引导程序或者分区表：只补坏的那一段 */
PN_TEST(rescue_mends_the_front)
{
    static const struct { uint32_t at, wrote; } T[] = { { 3000, 0 }, { 0x8000 + 40, 3072 } };
    for (int i = 0; i < 2; i++) {
        good_chip(1);
        chip.flash[T[i].at] ^= 8;
        CHECK_INT(rescue(), C6F_OK);
        CHECK(same_from(0));
        CHECK_INT(res.wrote, i ? T[i].wrote : mk.boot_n);
        CHECK_INT(chip.gates, 1);
        CHECK_INT(chip.pct, 100);
        CHECK(let_go());
    }
}

/* 两个槽里都没有完整的应用，才整个重写。坏在最后一个字节也要看得出来 */
PN_TEST(rescue_when_really_broken)
{
    for (int slot = 0; slot < 2; slot++) {
        for (int how = 0; how < 4; how++) {
            uint8_t *app = good_chip(slot);
            if (how == 0) app[old_n - 1] ^= 1;
            if (how == 1) app[15000] ^= 1;
            if (how == 2) memset(app + old_n - 100, 0xFF, 100);
            if (how == 3) mk_image(app, MK_C3, "0.9.0", 30000, 77);
            CHECK_INT(rescue(), C6F_OK);
            CHECK(burned());
            CHECK_INT(res.wrote, 0x2000 + mk.app_n);
            CHECK_INT(chip.erases[0] + chip.erases[8], 0);
            CHECK_INT(chip.gates, 1);
            CHECK(let_go());
        }
    }
}

/* 空片和坏了一半的，自动救也是每一条命令都坏一遍 */
PN_TEST(rescue_broken_every_fault)
{
    for (int blank_one = 0; blank_one < 2; blank_one++) {
        int all = 0;
        for (int k = F_NONE; k < F_KINDS; k++) {
            int ok = 0, bad = 0;
            for (int at = 1; at <= (k ? all : 1); at++) {
                if (blank_one) fresh();
                else good_chip(0)[29000] ^= 1;
                chip.fault = (fault_t)k;
                chip.fault_at = at;
                const c6f_why_t w = rescue();
                const bool good = burned();
                if (!k) all = chip.cmds;
                if (!let_go() || (w == C6F_OK && !good) || w == C6F_INTACT) {
                    bad++;
                    printf("  %s，第 %d 条：结果 %d，内容 %d，模式 %d\n%s", NAME[k], at, w, good, chip.mode, chip.log);
                }
                ok += !w;
            }
            CHECK_INT(bad, 0);
            CHECK(k == F_DEAD || k == F_MD5 ? ok < all : ok == (k ? all : 1));
        }
    }
}

PN_TEST(probe)
{
    fresh();
    c6f_chip_t c;
    memcpy(was, chip.flash, sizeof was);
    CHECK_INT(c6f_flow_probe(&hw, &c), C6F_OK);
    CHECK_MEM(c.mac, ((uint8_t[]){ 0xF0, 0xC6, 0x01, 0xC0, 0xDB, 0x02 }), 6);
    CHECK_MEM(chip.flash, was, sizeof was);
    CHECK(clean());
    const int all = chip.cmds;
    CHECK(all > 3 && all < 12);
    for (int k = F_MUTE1; k <= F_REBOOT; k++) {         /* 中间哪里坏了都要放回去 */
        for (int at = 1; at <= all; at++) {
            fresh();
            chip.fault = (fault_t)k;
            chip.fault_at = at;
            c6f_flow_probe(&hw, &c);
            CHECK(clean());
        }
    }
    fresh();
    chip.fault = F_DEAD;
    CHECK_INT(c6f_flow_probe(&hw, &c), C6F_NO_ROM);
    CHECK(clean());
    fresh();
    chip.chip_id = 5;
    CHECK_INT(c6f_flow_probe(&hw, &c), C6F_NOT_C6);
    CHECK(clean());
}

PN_MAIN()
