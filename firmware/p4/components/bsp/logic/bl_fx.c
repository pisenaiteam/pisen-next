#include "bl_fx.h"

static uint8_t breath(uint32_t t_ms, uint32_t period)
{
    const uint32_t half = period / 2, p = t_ms % period;
    const uint32_t x = (p < half ? p : period - p) * 255 / half;
    return (uint8_t)(x * x / 255);          /* 平方：人眼对暗处更敏感，直线变化看着像一下就亮了 */
}

uint8_t bl_led_level(pn_led_mode_t mode, uint32_t t_ms, uint32_t *left_ms)
{
    *left_ms = 0;
    switch (mode) {
    case PN_LED_ON:
        return 255;
    case PN_LED_BREATH:
        *left_ms = BL_LED_FRAME_MS;
        return breath(t_ms, BL_LED_BREATH_MS);
    case PN_LED_RING:
        *left_ms = BL_LED_FRAME_MS;
        return breath(t_ms, BL_LED_RING_MS);
    case PN_LED_BLINK: {
        const uint32_t p = t_ms % (BL_LED_BLINK_ON_MS + BL_LED_BLINK_OFF_MS);
        const bool on = p < BL_LED_BLINK_ON_MS;
        *left_ms = on ? BL_LED_BLINK_ON_MS - p : BL_LED_BLINK_ON_MS + BL_LED_BLINK_OFF_MS - p;
        return on ? 255 : 0;
    }
    case PN_LED_PULSE:
        if (t_ms < BL_LED_PULSE_MS) {
            *left_ms = BL_LED_PULSE_MS - t_ms;
            return 255;
        }
        return 0;
    case PN_LED_OFF:
    default:
        return 0;
    }
}

void bl_led_set(bl_led_t *l, pn_led_mode_t mode, int64_t now_ms)
{
    if (mode == PN_LED_PULSE) {
        l->pulse_ms = now_ms;
    } else if (mode != l->mode) {           /* 同一个节奏再设一遍不重来，不然呼吸灯会一抖一抖 */
        l->mode = mode;
        l->start_ms = now_ms;
    }
}

uint8_t bl_led_poll(bl_led_t *l, int64_t now_ms, uint32_t *left_ms)
{
    if (l->pulse_ms) {
        const uint8_t v = bl_led_level(PN_LED_PULSE, (uint32_t)(now_ms - l->pulse_ms), left_ms);
        if (*left_ms) {
            return v;
        }
        l->pulse_ms = 0;
    }
    return bl_led_level(l->mode, (uint32_t)(now_ms - l->start_ms), left_ms);
}

typedef struct {
    uint16_t ms[6];        /* 振、停、振……，0 结束 */
    bool     loop;
    bool     tiny;         /* 来得密的碎振动：能丢 */
} wave_t;

/* 毫秒数照 pn_types.h 里 pn_haptic_t 的注释，出处是调研 01 §8.4，上机再调 */
static const wave_t k_wave[PN_HAP_COUNT] = {
    [PN_HAP_TICK]   = { .ms = { 40 }, .tiny = true },
    [PN_HAP_STEP]   = { .ms = { 30, 60, 30 } },
    [PN_HAP_SOFT]   = { .ms = { 120 } },
    [PN_HAP_EDGE]   = { .ms = { 40, 60, 40 }, .tiny = true },
    [PN_HAP_START]  = { .ms = { 60, 80, 60 } },
    [PN_HAP_END]    = { .ms = { 90 } },
    [PN_HAP_DONE]   = { .ms = { 50, 80, 140 } },
    [PN_HAP_LONG]   = { .ms = { 400 } },
    [PN_HAP_RING]   = { .ms = { 400, 600 }, .loop = true },
    [PN_HAP_URGENT] = { .ms = { 200, 120, 200 } },
};

bool bl_hap_on(pn_haptic_t h, uint32_t t_ms, uint32_t *left_ms)
{
    const wave_t *w = &k_wave[h];
    uint32_t total = 0;
    for (size_t i = 0; i < PN_ARRAY_LEN(w->ms); i++) {
        total += w->ms[i];
    }
    *left_ms = 0;
    if (w->loop) {
        t_ms %= total;
    }
    for (size_t i = 0; i < PN_ARRAY_LEN(w->ms) && w->ms[i]; i++) {
        if (t_ms < w->ms[i]) {
            *left_ms = w->ms[i] - t_ms;
            return i % 2 == 0;
        }
        t_ms -= w->ms[i];
    }
    return false;
}

void bl_hap_play(bl_hap_t *p, pn_haptic_t h, int64_t now_ms)
{
    if (h == PN_HAP_NONE) {
        if (p->cur != PN_HAP_NONE) {
            p->quiet_ms = now_ms;
        }
        p->cur = PN_HAP_NONE;
        p->ring = false;
        return;
    }
    if (h == PN_HAP_RING) {
        p->ring = true;
        return;                     /* 由 poll 起头：别的正放着就等它放完 */
    }
    if (k_wave[h].tiny && (p->cur != PN_HAP_NONE || now_ms - p->quiet_ms < BL_HAP_GAP_MS)) {
        return;
    }
    p->cur = h;
    p->start_ms = now_ms;
}

bool bl_hap_poll(bl_hap_t *p, int64_t now_ms, uint32_t *left_ms)
{
    if (p->cur != PN_HAP_NONE) {
        const bool on = bl_hap_on(p->cur, (uint32_t)(now_ms - p->start_ms), left_ms);
        if (*left_ms) {
            return on;
        }
        p->cur = PN_HAP_NONE;
        p->quiet_ms = now_ms;
    }
    *left_ms = 0;
    if (!p->ring) {
        return false;
    }
    const int64_t quiet = now_ms - p->quiet_ms;
    if (quiet < BL_HAP_GAP_MS) {
        *left_ms = (uint32_t)(BL_HAP_GAP_MS - quiet);
        return false;
    }
    p->cur = PN_HAP_RING;
    p->start_ms = now_ms;
    return bl_hap_on(PN_HAP_RING, 0, left_ms);
}
