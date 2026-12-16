/* 该不该自动重烧 C6：条件全满足才烧，缺哪一条都不烧，而且说得出是哪一条 */
#include <limits.h>
#include "c6f_judge.h"
#include "pn_test.h"

/* 五样都满足，镜像验过、ROM 也应答了 */
static const c6f_facts_t ALL = { .up = false, .fails = 5, .busy = false, .ext = false, .pct = 30, .img = C6F_OK, .used = 0, .rom = C6F_YES };

#define IS(what, reason, ...) do { \
        c6f_facts_t f = ALL; __VA_ARGS__; \
        c6f_why_t w; \
        CHECK_INT(c6f_judge(&f, &w), what); \
        CHECK_INT(w, reason); \
    } while (0)
#define NOT(reason, ...) IS(C6F_DO_STOP, reason, __VA_ARGS__)

PN_TEST(all_met) { IS(C6F_DO_BURN, C6F_OK, (void)f); }

PN_TEST(each_one_missing)
{
    NOT(C6F_UP, f.up = true);
    NOT(C6F_EARLY, f.fails = 4);
    NOT(C6F_EARLY, f.fails = 0);
    NOT(C6F_BUSY, f.busy = true);
    NOT(C6F_POWER, f.pct = 29);
    NOT(C6F_POWER, f.pct = -1);                        /* 读不到电量不当成有电 */
    NOT(C6F_USED, f.used = 2);
    NOT(C6F_USED, f.used = 3);
    NOT(C6F_NO_ROM, f.rom = C6F_NO);
    NOT(C6F_BAD_APP, f.img = C6F_BAD_APP);
    NOT(C6F_NO_KIT, f.img = C6F_NO_KIT);
}

PN_TEST(edges)
{
    IS(C6F_DO_BURN, C6F_OK, (f.pct = -1, f.ext = true));     /* 插着电就不看电量 */
    IS(C6F_DO_BURN, C6F_OK, (f.pct = 3, f.ext = true));
    IS(C6F_DO_BURN, C6F_OK, f.used = 1);
    IS(C6F_DO_BURN, C6F_OK, f.fails = INT_MAX);
}

/* 没做过的事先做便宜的：验镜像 → 问 ROM → 烧。前面的条件不满足就一步都不做 */
PN_TEST(order)
{
    IS(C6F_DO_CHECK_IMG, C6F_OK, (f.img = C6F_EARLY, f.rom = C6F_UNKNOWN, f.used = 99));
    IS(C6F_DO_ASK_ROM, C6F_OK, f.rom = C6F_UNKNOWN);
    NOT(C6F_UP, (f.up = true, f.img = C6F_EARLY, f.rom = C6F_UNKNOWN));
    NOT(C6F_BUSY, (f.busy = true, f.img = C6F_EARLY, f.rom = C6F_UNKNOWN));
    NOT(C6F_POWER, (f.pct = 10, f.img = C6F_EARLY, f.rom = C6F_UNKNOWN));
    NOT(C6F_USED, (f.used = 2, f.rom = C6F_UNKNOWN));        /* 次数用完了，连 ROM 都不去问，C6 不被打扰 */
}

/* 链路通着的时候，别的事实怎么组合都不许烧 */
PN_TEST(never_when_up)
{
    int burn = 0;
    for (int i = 0; i < 1 << 7; i++) {
        c6f_facts_t f = { .up = true, .fails = i & 1 ? 100 : 0, .busy = i & 2, .ext = i & 4, .pct = i & 8 ? 100 : 0,
                          .img = i & 16 ? C6F_OK : C6F_EARLY, .used = i & 32 ? 0 : 2, .rom = i & 64 ? C6F_YES : C6F_UNKNOWN };
        c6f_why_t w;
        burn += c6f_judge(&f, &w) != C6F_DO_STOP || w != C6F_UP;
    }
    CHECK_INT(burn, 0);
}

PN_TEST(words)
{
    for (int i = 0; i < C6F_WHY_COUNT; i++) {
        CHECK(c6f_text(i) && strlen(c6f_text(i)) > 6);
        CHECK((c6f_err(i) == PN_OK) == (i == C6F_OK));
        CHECK(!c6f_over(i) || c6f_err(i) != PN_E_AGAIN);     /* 「过会儿再来」的不会是「不用再试」 */
    }
}

PN_MAIN()
