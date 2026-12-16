/*
 * pn_fx.c —— 振动和三颗灯。
 *
 * 振动：别人只管说振哪一种，能不能振在这里一处决定。
 * 灯：几个模块会抢同一颗（录音、来电、等你按键）。每颗灯一个队，最后来的显示，它说 OFF 就还给前一个。
 * 录音灯是给旁人看的告知：录音时它一定呼吸，谁也关不掉、盖不住，也不看振动开关。
 */
#include "pn_ux_i.h"

#define PN_TAG "fx"
#define LED_WHO   8               /* 一颗灯最多几个人同时要 */
#define PULSE_MS  200             /* 「闪一下」多久后还回去。平台亮 150 ms 就自己灭，留一点余量 */

typedef struct { char who[12]; uint8_t mode; } req_t;
typedef struct { req_t q[LED_WHO]; uint8_t n, shown; pn_timer_t pulse; } lamp_t;
typedef struct { lamp_t led[PN_LED_COUNT]; bool ringing; uint32_t count; } fx_t;

static fx_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_fx); }

/* ==================== 振动 ==================== */

static void motor(pn_core_t *c, pn_haptic_t h) { const pn_port_t *p = pn_port(c); p->sys->haptic(p->ctx, h); }

/* 来电、对方有急事：还要看「来电振动」，勿扰和夜间只亮屏不振（docs/07 第 10 节） */
static bool may_ring(pn_core_t *c) { return pn_set(c)->haptic && pn_set_call(c)->vibrate && !pn_set(c)->dnd && !pn_is_night(c); }

void pn_fx(pn_core_t *c, pn_haptic_t h)
{
    fx_t *s = S(c);
    if ((unsigned)h >= PN_HAP_COUNT) return;
    if (h == PN_HAP_NONE) { s->ringing = false; motor(c, h); return; }
    s->count++;
    if (h == PN_HAP_RING || h == PN_HAP_URGENT ? !may_ring(c) : !pn_set(c)->haptic) return;
    if (h == PN_HAP_RING) s->ringing = true;
    motor(c, h);
}

uint32_t pn_fx_count(pn_core_t *c) { return S(c)->count; }

/* 来电的振动是循环的，只有 PN_HAP_NONE 能停。响着的时候打开勿扰、电话断了，都在这里收住 */
static void hush(pn_core_t *c, fx_t *s) { if (s->ringing) pn_fx(c, PN_HAP_NONE); }

/* ==================== 灯 ==================== */

static void show(pn_core_t *c, fx_t *s, lamp_t *l)
{
    const pn_port_t *p = pn_port(c);
    pn_led_t led = (pn_led_t)(l - s->led);
    uint8_t m = l->pulse.on ? PN_LED_PULSE : l->n ? l->q[l->n - 1].mode : PN_LED_OFF;
    if (led == PN_LED_REC && pn_rec_on(c)) m = PN_LED_BREATH;
    if (m == l->shown) return;
    l->shown = m;
    p->sys->led(p->ctx, led, (pn_led_mode_t)m);
}

static void pulse_end(pn_core_t *c, void *arg) { show(c, S(c), arg); }

static void pulse(pn_core_t *c, fx_t *s, lamp_t *l)
{
    if (l == &s->led[PN_LED_REC] && pn_rec_on(c)) return;              /* 闪完那一下是灭的，录音灯不能灭 */
    pn_timer_start(c, &l->pulse, PULSE_MS, pulse_end, l);
    l->shown = PN_LED_OFF;                                             /* 连着闪两下，第二下也要发出去 */
    show(c, s, l);
}

static void forget(lamp_t *l, int i)
{
    l->n--;
    memmove(&l->q[i], &l->q[i + 1], (size_t)(l->n - i) * sizeof l->q[0]);
}

void pn_led(pn_core_t *c, const char *who, pn_led_t led, pn_led_mode_t mode)
{
    if ((unsigned)led >= PN_LED_COUNT || (unsigned)mode > PN_LED_PULSE) return;
    fx_t *s = S(c); lamp_t *l = &s->led[led];
    if (mode == PN_LED_PULSE) { pulse(c, s, l); return; }
    req_t r = { .mode = mode };
    PN_COPY(r.who, who);
    int i = 0;
    while (i < l->n && strcmp(l->q[i].who, r.who)) i++;
    if (i < l->n && l->q[i].mode == mode) return;                      /* 同样的话再说一遍不算后来的，不然谁刷新谁就抢到前面 */
    if (i < l->n) forget(l, i);
    if (mode != PN_LED_OFF) {
        if (l->n == LED_WHO) { PN_LOGE(c, "灯 %d 排满了，最早那个不要了", led); forget(l, 0); }
        l->q[l->n++] = r;
    }
    show(c, s, l);
}

static void lamps_off(pn_core_t *c, fx_t *s)
{
    for (int i = 0; i < PN_LED_COUNT; i++) {
        pn_timer_stop(c, &s->led[i].pulse);
        s->led[i].n = 0;
        show(c, s, &s->led[i]);
    }
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    fx_t *s = st;
    switch (b->id) {
    case PN_BUS_REC: show(c, s, &s->led[PN_LED_REC]); break;
    case PN_BUS_CALL: if (!b->n) hush(c, s); break;
    case PN_BUS_SETTINGS: case PN_BUS_QUIET: if (!may_ring(c)) hush(c, s); break;
    case PN_BUS_WIPE: case PN_BUS_POWER_OFF: hush(c, s); lamps_off(c, s); break;
    default: break;
    }
}

const pn_module_t pn_mod_fx = { .name = "fx", .state_size = sizeof(fx_t), .on_bus = on_bus };
