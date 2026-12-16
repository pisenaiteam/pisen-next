#include "pn_test.h"
#include "bl_fx.h"

/* 把一个波形按毫秒展开成「振、停、振……」的长度 */
static int segs(pn_haptic_t h, int *out, int max)
{
    int n = 0;
    bool last = false;
    for (uint32_t t = 0; t < 5000; t++) {
        uint32_t left;
        const bool on = bl_hap_on(h, t, &left);
        if (left == 0) {
            break;
        }
        if (t == 0 || on != last) {
            if (n == max) {
                return n;
            }
            out[n++] = 0;
        }
        out[n - 1]++;
        last = on;
    }
    return n;
}

PN_TEST(haptic_waves_match_contract)
{
    static const struct { pn_haptic_t h; int n; int ms[5]; } want[] = {
        { PN_HAP_TICK, 1, { 40 } },             { PN_HAP_STEP, 3, { 30, 60, 30 } },
        { PN_HAP_SOFT, 1, { 120 } },            { PN_HAP_EDGE, 3, { 40, 60, 40 } },
        { PN_HAP_START, 3, { 60, 80, 60 } },    { PN_HAP_END, 1, { 90 } },
        { PN_HAP_DONE, 3, { 50, 80, 140 } },    { PN_HAP_LONG, 1, { 400 } },
        { PN_HAP_URGENT, 3, { 200, 120, 200 } },
    };
    for (size_t i = 0; i < PN_ARRAY_LEN(want); i++) {
        int got[8] = { 0 };
        CHECK_INT(segs(want[i].h, got, 8), want[i].n);
        for (int k = 0; k < want[i].n; k++) {
            CHECK_INT(got[k], want[i].ms[k]);
        }
    }
    int ring[4] = { 0 };
    CHECK_INT(segs(PN_HAP_RING, ring, 4), 4);          /* 循环，没有尽头 */
    CHECK_INT(ring[0], 400);
    CHECK_INT(ring[1], 600);
    CHECK_INT(ring[2], 400);
}

PN_TEST(every_haptic_has_a_wave)
{
    for (int h = PN_HAP_NONE + 1; h < PN_HAP_COUNT; h++) {
        uint32_t left;
        CHECK(bl_hap_on((pn_haptic_t)h, 0, &left));
        CHECK(left >= 30);
    }
    uint32_t left;
    CHECK(!bl_hap_on(PN_HAP_NONE, 0, &left));
    CHECK_INT(left, 0);
}

/* 用播放器跑到 end，返回马达总共转了几毫秒 */
static int on_ms(bl_hap_t *p, int64_t from, int64_t end)
{
    int on = 0;
    for (int64_t t = from; t < end; t++) {
        uint32_t left;
        on += bl_hap_poll(p, t, &left);
    }
    return on;
}

PN_TEST(player_stops_itself_and_on_demand)
{
    bl_hap_t p = { 0 };
    bl_hap_play(&p, PN_HAP_DONE, 1000);
    CHECK_INT(on_ms(&p, 1000, 3000), 190);
    CHECK_INT(p.cur, PN_HAP_NONE);
    bl_hap_play(&p, PN_HAP_LONG, 5000);
    CHECK_INT(on_ms(&p, 5000, 5100), 100);
    bl_hap_play(&p, PN_HAP_NONE, 5100);
    CHECK_INT(on_ms(&p, 5100, 6000), 0);               /* 说停就停 */
}

PN_TEST(ticks_merge)
{
    bl_hap_t p = { 0 };
    uint32_t left;
    bl_hap_play(&p, PN_HAP_TICK, 1000);
    bl_hap_play(&p, PN_HAP_TICK, 1020);                /* 前一下还在振：丢 */
    CHECK_INT(on_ms(&p, 1000, 1060), 40);
    bl_hap_play(&p, PN_HAP_TICK, 1100);                /* 才停 60 ms，马达没停稳：丢 */
    CHECK(!bl_hap_poll(&p, 1100, &left));
    bl_hap_play(&p, PN_HAP_TICK, 1140);
    CHECK(bl_hap_poll(&p, 1140, &left));
    CHECK_INT(left, 40);
    bl_hap_play(&p, PN_HAP_END, 1150);                 /* 要紧的马上换上去 */
    CHECK(bl_hap_poll(&p, 1150, &left));
    CHECK_INT(left, 90);
    bl_hap_play(&p, PN_HAP_TICK, 1160);                /* 碎振动打断不了它 */
    (void)bl_hap_poll(&p, 1160, &left);
    CHECK_INT(left, 80);
}

PN_TEST(ring_goes_on_until_stopped)
{
    bl_hap_t p = { 0 };
    uint32_t left;
    bl_hap_play(&p, PN_HAP_RING, 1000);
    CHECK(bl_hap_poll(&p, 1000, &left));
    CHECK_INT(left, 400);
    CHECK(!bl_hap_poll(&p, 1500, &left));
    bl_hap_play(&p, PN_HAP_STEP, 1500);                /* 插进来一个 */
    CHECK(bl_hap_poll(&p, 1500, &left));
    CHECK_INT(left, 30);
    CHECK(!bl_hap_poll(&p, 1620, &left));              /* 放完，先停 100 ms */
    CHECK_INT(left, 100);
    CHECK(bl_hap_poll(&p, 1720, &left));               /* 来电接着振 */
    CHECK_INT(left, 400);
    bl_hap_play(&p, PN_HAP_NONE, 1800);
    CHECK_INT(on_ms(&p, 1800, 4000), 0);
    (void)bl_hap_poll(&p, 4000, &left);
    CHECK_INT(left, 0);
}

PN_TEST(led_modes)
{
    uint32_t left;
    CHECK_INT(bl_led_level(PN_LED_OFF, 123, &left), 0);
    CHECK_INT(left, 0);
    CHECK_INT(bl_led_level(PN_LED_ON, 123, &left), 255);
    CHECK_INT(left, 0);
    CHECK_INT(bl_led_level(PN_LED_BREATH, 0, &left), 0);
    CHECK_INT(bl_led_level(PN_LED_BREATH, 800, &left), 255);
    CHECK_INT(bl_led_level(PN_LED_BREATH, 1600, &left), 0);
    CHECK_INT(left, BL_LED_FRAME_MS);
    CHECK_INT(bl_led_level(PN_LED_RING, 600, &left), 255);
    CHECK_INT(bl_led_level(PN_LED_RING, 1200, &left), 0);
    CHECK_INT(bl_led_level(PN_LED_BLINK, 0, &left), 255);
    CHECK_INT(left, BL_LED_BLINK_ON_MS);
    CHECK_INT(bl_led_level(PN_LED_BLINK, BL_LED_BLINK_ON_MS, &left), 0);
    CHECK_INT(left, BL_LED_BLINK_OFF_MS);
    CHECK_INT(bl_led_level(PN_LED_BLINK, 3 * 1500 + 10, &left), 255);
    CHECK_INT(bl_led_level(PN_LED_PULSE, 0, &left), 255);
    CHECK_INT(left, BL_LED_PULSE_MS);
    CHECK_INT(bl_led_level(PN_LED_PULSE, BL_LED_PULSE_MS, &left), 0);
    CHECK_INT(left, 0);
}

PN_TEST(pulse_returns_to_previous_mode)
{
    bl_led_t l = { 0 };
    uint32_t left;
    bl_led_set(&l, PN_LED_BREATH, 1000);
    CHECK_INT(bl_led_poll(&l, 1800, &left), 255);
    bl_led_set(&l, PN_LED_PULSE, 2600);                /* 正好在最暗的时候闪一下 */
    CHECK_INT(bl_led_poll(&l, 2600, &left), 255);
    CHECK_INT(left, BL_LED_PULSE_MS);
    CHECK_INT(bl_led_poll(&l, 2600 + BL_LED_PULSE_MS, &left), bl_led_level(PN_LED_BREATH, 1600 + BL_LED_PULSE_MS, &left));
    CHECK_INT(left, BL_LED_FRAME_MS);                  /* 录音灯接着呼吸 */
    bl_led_set(&l, PN_LED_BREATH, 3000);               /* 重复设同一个：相位不变 */
    CHECK_INT(bl_led_poll(&l, 3400, &left), 255);      /* 1000 + 1.5 × 1600 */
    bl_led_set(&l, PN_LED_OFF, 3500);
    bl_led_set(&l, PN_LED_PULSE, 3600);
    CHECK_INT(bl_led_poll(&l, 3700, &left), 255);
    CHECK_INT(bl_led_poll(&l, 3600 + BL_LED_PULSE_MS, &left), 0);
    CHECK_INT(left, 0);
}

PN_TEST(breath_is_smooth)
{
    int prev = 0;
    for (uint32_t t = 0; t <= 1600; t += BL_LED_FRAME_MS) {
        uint32_t left;
        const int v = bl_led_level(PN_LED_BREATH, t, &left);
        CHECK(abs(v - prev) <= 16);
        CHECK(t <= 800 ? v >= prev : v <= prev);
        prev = v;
    }
}

PN_MAIN()
