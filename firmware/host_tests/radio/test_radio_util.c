/* plat_radio 里不碰 IDF 的小规则 */
#include "pn_test.h"
#include "radio_util.h"

static pn_ap_t ap(const char *ssid, int rssi, bool lock)
{
    pn_ap_t a = { .rssi = (int8_t)rssi, .lock = lock };
    strncpy(a.ssid, ssid, sizeof(a.ssid) - 1);
    return a;
}

PN_TEST(strongest_first_one_per_name)
{
    pn_ap_t a[] = { ap("家里", -70, true), ap("office", -50, true), ap("家里", -45, true), ap("", -30, true), ap("guest", -80, false), ap("office", -60, false) };
    CHECK_INT(ru_aps_tidy(a, PN_ARRAY_LEN(a), 16), 3);
    CHECK_STR(a[0].ssid, "家里");
    CHECK_INT(a[0].rssi, -45);
    CHECK_STR(a[1].ssid, "office");
    CHECK(a[1].lock);
    CHECK_STR(a[2].ssid, "guest");
    CHECK(!a[2].lock);
    CHECK_INT(ru_aps_tidy(a, 0, 16), 0);
}

PN_TEST(keeps_the_strongest_max)
{
    pn_ap_t a[40];
    for (int i = 0; i < 40; i++) {
        char s[8];
        snprintf(s, sizeof(s), "n%02d", i);
        a[i] = ap(s, -90 + i, true);
    }
    CHECK_INT(ru_aps_tidy(a, 40, 16), 16);
    CHECK_STR(a[0].ssid, "n39");
    CHECK_STR(a[15].ssid, "n24");
}

PN_TEST(unprintable_names_are_dropped)
{
    const char *const bad[] = {
        "\xBC\xD2\xC0\xEF",                     /* GBK 的「家里」 */
        "a\x01z", "\x7F", "\xC0\x80", "\xE0\x80\x80", "\xED\xA0\x80", "\xF4\x90\x80\x80", "\xF5\x80\x80\x80", "ab\xE5\xAE", "\x80",
    };
    const char *const good[] = { "家", "é", "\xF0\x9F\x8F\xA0", "a b", "12345678901234567890123456789012" };
    for (size_t i = 0; i < PN_ARRAY_LEN(bad); i++) {
        pn_ap_t a = ap(bad[i], -40, true);
        CHECK_INT(ru_aps_tidy(&a, 1, 16), 0);
    }
    for (size_t i = 0; i < PN_ARRAY_LEN(good); i++) {
        pn_ap_t a = ap(good[i], -40, true);
        CHECK_INT(ru_aps_tidy(&a, 1, 16), 1);
    }
}

PN_TEST(join_limits)
{
    CHECK(ru_join_ok("a", ""));
    CHECK(ru_join_ok("12345678901234567890123456789012", "12345678"));
    CHECK(!ru_join_ok("123456789012345678901234567890123", ""));
    CHECK(!ru_join_ok("", "12345678"));
    CHECK(!ru_join_ok("a", "1234567"));
    char psk[66];
    memset(psk, 'a', sizeof(psk));
    psk[64] = 0;
    CHECK(ru_join_ok("a", psk));
    psk[64] = 'a';
    psk[65] = 0;
    CHECK(!ru_join_ok("a", psk));
}

PN_TEST(backoff)
{
    static const uint32_t wifi[] = { 1000, 2000, 5000, 10000, 30000, 60000, 60000 };
    static const uint32_t link[] = { 0, 2000, 5000, 15000, 30000, 60000, 60000 };
    for (int i = 0; i < 7; i++) {
        CHECK_INT(ru_wifi_wait_ms(i + 1), wifi[i]);
        CHECK_INT(ru_link_wait_ms(i + 1), link[i]);
    }
    CHECK_INT(ru_wifi_wait_ms(100000), 60000);
}

PN_TEST(reasons_fit_the_screen)
{
    for (int r = 0; r < 256; r++) {
        bool auth;
        const char *s = ru_wifi_why(r, &auth);
        CHECK(s[0] && strlen(s) < PN_S_SHORT);
        CHECK_INT(auth, !strcmp(s, "密码不对"));
    }
    bool auth;
    CHECK_STR(ru_wifi_why(201, &auth), "没找到这个网络");
    CHECK_STR(ru_wifi_why(15, &auth), "密码不对");
}

PN_MAIN()
