/* test_fx.c —— 振动开关、勿扰和夜间、灯的抢占、录音灯。 */
#include "ux_t.h"

PN_TEST(haptic_switch)
{
    fake_t *f = up();
    for (int h = 1; h < PN_HAP_COUNT; h++) { pn_fx(f->c, (pn_haptic_t)h); CHECK_INT(f->hap[h], 1); }
    pn_fx(f->c, PN_HAP_NONE);
    hap_clear(f);
    pn_fx(f->c, (pn_haptic_t)PN_HAP_COUNT);          /* 越界的不理 */
    pn_fx(f->c, (pn_haptic_t)-1);
    CHECK_INT(hap_n(f), 0); CHECK_INT(f->last_hap, PN_HAP_NONE);
    f->sv.set.haptic = false;
    for (int h = 1; h < PN_HAP_COUNT; h++) pn_fx(f->c, (pn_haptic_t)h);
    CHECK_INT(hap_n(f), 0);
    pn_fx(f->c, PN_HAP_NONE);                        /* 停永远能停 */
    CHECK_INT(f->hap[PN_HAP_NONE], 1); CHECK_INT(hap_n(f), 0);
    fake_free(f);
}

PN_TEST(ring_rules)
{
    fake_t *f = up();
    f->sv.call.vibrate = false;
    pn_fx(f->c, PN_HAP_RING); pn_fx(f->c, PN_HAP_URGENT);
    CHECK_INT(hap_n(f), 0);                          /* 来电振动关了：来电不振，别的照振 */
    pn_fx(f->c, PN_HAP_TICK);
    CHECK_INT(f->hap[PN_HAP_TICK], 1);
    f->sv.call.vibrate = true;
    f->sv.set.dnd = true;
    pn_fx(f->c, PN_HAP_RING); pn_fx(f->c, PN_HAP_URGENT);
    CHECK_INT(f->hap[PN_HAP_RING] + f->hap[PN_HAP_URGENT], 0);
    pn_fx(f->c, PN_HAP_DONE);
    CHECK_INT(f->hap[PN_HAP_DONE], 1);               /* 勿扰只挡来电，自己按键的手感还在 */
    f->sv.set.dnd = false; f->sv.night = true;
    pn_fx(f->c, PN_HAP_RING);
    CHECK_INT(f->hap[PN_HAP_RING], 0);
    f->sv.night = false;
    pn_fx(f->c, PN_HAP_RING); pn_fx(f->c, PN_HAP_URGENT);
    CHECK_INT(f->hap[PN_HAP_RING], 1);
    CHECK_INT(f->hap[PN_HAP_URGENT], 1);
    fake_free(f);
}

/* 来电一直在振，这时打开勿扰、进了夜间、关了振动、电话断了，都要马上停 */
PN_TEST(ring_stops)
{
    fake_t *f = up();
    pn_fx(f->c, PN_HAP_RING); hap_clear(f);
    bus(f, PN_BUS_SETTINGS, 0);
    CHECK_INT(f->hap[PN_HAP_NONE], 0);               /* 改的是别的设置，接着振 */
    f->sv.set.dnd = true; bus(f, PN_BUS_QUIET, 1);
    CHECK_INT(f->hap[PN_HAP_NONE], 1);
    bus(f, PN_BUS_QUIET, 1);
    CHECK_INT(f->hap[PN_HAP_NONE], 1);               /* 已经停了，不再多说 */
    f->sv.set.dnd = false;

    pn_fx(f->c, PN_HAP_RING); hap_clear(f);
    f->sv.set.haptic = false; bus(f, PN_BUS_SETTINGS, PN_SET_HAPTIC);
    CHECK_INT(f->hap[PN_HAP_NONE], 1);
    f->sv.set.haptic = true;

    pn_fx(f->c, PN_HAP_RING); hap_clear(f);
    bus(f, PN_BUS_CALL, 0);
    CHECK_INT(f->hap[PN_HAP_NONE], 1);
    fake_free(f);
}

PN_TEST(led_stack)
{
    fake_t *f = up();
    pn_led(f->c, "card", PN_LED_LEFT, PN_LED_BLINK);
    CHECK_INT(f->led[PN_LED_LEFT], PN_LED_BLINK);
    pn_led(f->c, "call", PN_LED_LEFT, PN_LED_RING);
    CHECK_INT(f->led[PN_LED_LEFT], PN_LED_RING);     /* 后来的优先 */
    pn_led(f->c, "card", PN_LED_LEFT, PN_LED_BLINK);
    CHECK_INT(f->led[PN_LED_LEFT], PN_LED_RING);     /* 说的还是原来那句，不算后来的 */
    pn_led(f->c, "call", PN_LED_LEFT, PN_LED_OFF);
    CHECK_INT(f->led[PN_LED_LEFT], PN_LED_BLINK);    /* 还给前一个 */
    pn_led(f->c, "call", PN_LED_LEFT, PN_LED_OFF);   /* 没要过的说关，没影响 */
    CHECK_INT(f->led[PN_LED_LEFT], PN_LED_BLINK);
    pn_led(f->c, "call", PN_LED_LEFT, PN_LED_RING);
    pn_led(f->c, "card", PN_LED_LEFT, PN_LED_OFF);   /* 压在下面的先走 */
    CHECK_INT(f->led[PN_LED_LEFT], PN_LED_RING);
    pn_led(f->c, "call", PN_LED_LEFT, PN_LED_OFF);
    CHECK_INT(f->led[PN_LED_LEFT], PN_LED_OFF);
    CHECK_INT(f->led[PN_LED_RIGHT], PN_LED_OFF);     /* 三颗互不相干 */
    pn_led(f->c, "x", (pn_led_t)PN_LED_COUNT, PN_LED_ON);
    pn_led(f->c, "x", (pn_led_t)-1, PN_LED_ON);
    pn_led(f->c, "x", PN_LED_LEFT, (pn_led_mode_t)99);
    CHECK_INT(f->led[PN_LED_LEFT], PN_LED_OFF);
    fake_free(f);
}

PN_TEST(led_full_and_100_times)
{
    fake_t *f = up();
    char who[12];
    for (int i = 0; i < 12; i++) { PN_FMT(who, "w%d", i); pn_led(f->c, who, PN_LED_RIGHT, i & 1 ? PN_LED_ON : PN_LED_BLINK); }
    CHECK_INT(f->led[PN_LED_RIGHT], PN_LED_ON);      /* 挤掉的是最早的，最后来的还在 */
    for (int i = 11; i >= 0; i--) { PN_FMT(who, "w%d", i); pn_led(f->c, who, PN_LED_RIGHT, PN_LED_OFF); }
    CHECK_INT(f->led[PN_LED_RIGHT], PN_LED_OFF);
    for (int i = 0; i < 100; i++) {
        pn_led(f->c, "ai", PN_LED_RIGHT, PN_LED_BREATH);
        pn_led(f->c, "call", PN_LED_RIGHT, PN_LED_RING);
        pn_led(f->c, "ai", PN_LED_RIGHT, PN_LED_OFF);
        pn_led(f->c, "call", PN_LED_RIGHT, PN_LED_OFF);
        CHECK_INT(f->led[PN_LED_RIGHT], PN_LED_OFF);
    }
    pn_led(f->c, "ai", PN_LED_RIGHT, PN_LED_BREATH);
    CHECK_INT(f->led[PN_LED_RIGHT], PN_LED_BREATH);
    fake_free(f);
}

PN_TEST(led_pulse)
{
    fake_t *f = up();
    pn_led(f->c, "card", PN_LED_LEFT, PN_LED_BLINK);
    pn_led(f->c, "mark", PN_LED_LEFT, PN_LED_PULSE);
    CHECK_INT(f->led[PN_LED_LEFT], PN_LED_PULSE);
    fake_run(f, 100);
    f->led[PN_LED_LEFT] = PN_LED_OFF;                /* 平台闪完自己灭了 */
    pn_led(f->c, "mark", PN_LED_LEFT, PN_LED_PULSE);
    CHECK_INT(f->led[PN_LED_LEFT], PN_LED_PULSE);    /* 连着两下，第二下也要闪 */
    f->led[PN_LED_LEFT] = PN_LED_OFF;
    fake_run(f, 250);
    CHECK_INT(f->led[PN_LED_LEFT], PN_LED_BLINK);    /* 还回去 */
    fake_run(f, 5000);
    CHECK_INT(f->led[PN_LED_LEFT], PN_LED_BLINK);
    fake_free(f);
}

/* 录音灯是给旁人看的：录音时一定亮，别人要它、关它、振动开关都不影响 */
PN_TEST(rec_lamp)
{
    fake_t *f = up();
    f->sv.set.haptic = false;
    f->sv.rec_on = true; bus(f, PN_BUS_REC, 1);
    CHECK_INT(f->led[PN_LED_REC], PN_LED_BREATH);
    pn_led(f->c, "ai", PN_LED_REC, PN_LED_OFF);
    pn_led(f->c, "ai", PN_LED_REC, PN_LED_ON);
    pn_led(f->c, "ai", PN_LED_REC, PN_LED_PULSE);
    fake_run(f, 1000);
    CHECK_INT(f->led[PN_LED_REC], PN_LED_BREATH);
    pn_led(f->c, "ai", PN_LED_LEFT, PN_LED_PULSE);   /* 录音不碍别的灯闪 */
    CHECK_INT(f->led[PN_LED_LEFT], PN_LED_PULSE);
    f->sv.rec_on = false; bus(f, PN_BUS_REC, 0);
    CHECK_INT(f->led[PN_LED_REC], PN_LED_ON);        /* 录完还给刚才要它的 */
    pn_led(f->c, "ai", PN_LED_REC, PN_LED_OFF);
    CHECK_INT(f->led[PN_LED_REC], PN_LED_OFF);
    pn_led(f->c, "ai", PN_LED_REC, PN_LED_PULSE);    /* 没在录的时候它就是一颗普通的灯 */
    CHECK_INT(f->led[PN_LED_REC], PN_LED_PULSE);
    fake_run(f, 250);
    CHECK_INT(f->led[PN_LED_REC], PN_LED_OFF);
    fake_free(f);
}

PN_TEST(wipe_and_off)
{
    static const pn_bus_id_t WHY[] = { PN_BUS_WIPE, PN_BUS_POWER_OFF };
    for (int i = 0; i < 2; i++) {
        fake_t *f = up();
        pn_led(f->c, "card", PN_LED_RIGHT, PN_LED_BLINK);
        pn_led(f->c, "ai", PN_LED_RIGHT, PN_LED_PULSE);
        pn_fx(f->c, PN_HAP_RING); hap_clear(f);
        bus(f, WHY[i], 0);
        CHECK_INT(f->hap[PN_HAP_NONE], 1);
        CHECK_INT(f->led[PN_LED_RIGHT], PN_LED_OFF);
        fake_run(f, 1000);
        CHECK_INT(f->led[PN_LED_RIGHT], PN_LED_OFF);
        fake_free(f);
    }
}

PN_MAIN()
