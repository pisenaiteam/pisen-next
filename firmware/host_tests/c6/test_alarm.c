/* 闹钟表 */
#include "pn_test.h"
#include "alarm_tab.h"

PN_TEST(empty_table)
{
    alarm_tab_t t = { 0 };
    CHECK_INT(alarm_next(&t), 0);
    CHECK_INT(alarm_take_due(&t, INT64_MAX), -1);
}

PN_TEST(earliest_first_then_removed)
{
    alarm_tab_t t = { 0 };
    const int64_t base = 1765843200000LL;
    CHECK(alarm_set(&t, 0, base + 3000));
    CHECK(alarm_set(&t, 3, base + 1000));
    CHECK(alarm_set(&t, 1, base + 2000));
    CHECK(alarm_next(&t) == base + 1000);
    CHECK_INT(alarm_take_due(&t, base + 999), -1);
    CHECK_INT(alarm_take_due(&t, base + 1000), 3);
    CHECK_INT(alarm_take_due(&t, base + 1000), -1);
    /* 睡过头：两个都到点了，按时间先后给 */
    CHECK_INT(alarm_take_due(&t, base + 9000), 1);
    CHECK_INT(alarm_take_due(&t, base + 9000), 0);
    CHECK_INT(alarm_next(&t), 0);
}

PN_TEST(replace_cancel_and_bad_input)
{
    alarm_tab_t t = { 0 };
    CHECK(alarm_set(&t, 2, 5000));
    CHECK(alarm_set(&t, 2, 8000));
    CHECK_INT(alarm_next(&t), 8000);
    CHECK(alarm_set(&t, 2, 0));
    CHECK_INT(alarm_next(&t), 0);
    CHECK(alarm_set(&t, 2, -1));
    CHECK_INT(alarm_next(&t), 0);
    CHECK(!alarm_set(&t, 4, 1000));
    CHECK(!alarm_set(&t, 255, 1000));
}

PN_MAIN()
