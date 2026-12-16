/* 配对窗口、陌生手机计时、拒绝计数（docs/02-协议.md 5.5） */
#include "pn_test.h"
#include "guard.h"

PN_TEST(closed_by_default)
{
    guard_t g = { 0 };
    CHECK(!guard_window_open(&g, 0));
    CHECK(!guard_may_pair(&g, 0, 5000));
    CHECK_INT(guard_next_check(&g), 0);
    CHECK_INT(guard_overstayed(&g, 1000000), -1);
}

PN_TEST(window_for_anyone_expires)
{
    guard_t g = { 0 };
    guard_window(&g, true, GUARD_ANY, 180, 1000);
    CHECK(guard_may_pair(&g, 0, 1000));
    CHECK(guard_may_pair(&g, 1, 180999));
    CHECK(!guard_may_pair(&g, 0, 181000));
    guard_window(&g, true, GUARD_ANY, 180, 200000);
    guard_window(&g, false, GUARD_ANY, 0, 200001);
    CHECK(!guard_may_pair(&g, 0, 200002));
}

PN_TEST(window_for_one_connection_only)
{
    guard_t g = { 0 };
    guard_connect(&g, 0, false, 0);
    guard_connect(&g, 1, false, 0);
    guard_window(&g, true, 1, 60, 1000);
    CHECK(guard_may_pair(&g, 1, 2000));
    CHECK(!guard_may_pair(&g, 0, 2000));
    /* 那台手机走了，窗口跟着关；下一台占用同一编号的不能捡便宜 */
    guard_disconnect(&g, 1);
    guard_connect(&g, 1, false, 3000);
    CHECK(!guard_may_pair(&g, 1, 3001));
}

PN_TEST(window_without_time_limit)
{
    guard_t g = { 0 };
    guard_connect(&g, 0, false, 0);
    guard_window(&g, true, GUARD_ANY, 0, 100);
    CHECK(guard_may_pair(&g, 0, 1LL << 50));
    CHECK_INT(guard_next_check(&g), 0);
    CHECK_INT(guard_overstayed(&g, 1LL << 50), -1);
    guard_window(&g, false, GUARD_ANY, 0, 500000);
    CHECK_INT(guard_next_check(&g), 510000);
}

PN_TEST(stranger_has_ten_seconds)
{
    guard_t g = { 0 };
    guard_connect(&g, 1, false, 5000);
    CHECK_INT(guard_next_check(&g), 15000);
    CHECK_INT(guard_overstayed(&g, 14999), -1);
    CHECK_INT(guard_overstayed(&g, 15000), 1);
    guard_disconnect(&g, 1);
    CHECK_INT(guard_overstayed(&g, 15000), -1);
    CHECK_INT(guard_next_check(&g), 0);
}

PN_TEST(bonded_or_encrypted_is_left_alone)
{
    guard_t g = { 0 };
    guard_connect(&g, 0, true, 0);
    guard_connect(&g, 1, false, 0);
    guard_known(&g, 1);
    CHECK_INT(guard_next_check(&g), 0);
    CHECK_INT(guard_overstayed(&g, 99999), -1);
}

PN_TEST(window_extends_the_deadline)
{
    guard_t g = { 0 };
    guard_connect(&g, 0, false, 0);
    guard_connect(&g, 1, false, 1000);
    guard_window(&g, true, 0, 60, 5000);            /* P4 验过签名，给 0 号开 60 秒 */
    CHECK_INT(guard_overstayed(&g, 11000), 1);      /* 1 号不受照顾 */
    guard_disconnect(&g, 1);
    CHECK_INT(guard_overstayed(&g, 70000), -1);
    CHECK_INT(guard_next_check(&g), 75000);         /* 窗口 65 秒关，再给 10 秒 */
    CHECK_INT(guard_overstayed(&g, 75000), 0);
}

PN_TEST(closing_the_window_restarts_the_count)
{
    guard_t g = { 0 };
    guard_connect(&g, 0, false, 0);
    guard_window(&g, true, GUARD_ANY, 180, 100);
    guard_window(&g, false, GUARD_ANY, 0, 50000);
    CHECK_INT(guard_overstayed(&g, 50001), -1);
    CHECK_INT(guard_next_check(&g), 60000);
}

PN_TEST(refusals_within_a_minute_count_once)
{
    guard_t g = { 0 };
    CHECK(guard_refused(&g, 0));
    CHECK_INT(g.total, 1);
    CHECK(!guard_refused(&g, 1));
    CHECK(!guard_refused(&g, 59999));
    CHECK_INT(g.total, 1);
    CHECK(guard_refused(&g, 60000));
    CHECK_INT(g.total, 2);
    g.total = 0xFFFF;
    CHECK(guard_refused(&g, 500000));
    CHECK_INT(g.total, 0xFFFF);                     /* 到顶不回绕 */
}

PN_MAIN()
