/*
 * pn_keys.c —— 三颗键的按下、松开 → 手势。规则在 docs/07 第 2 节，时长在调研 01 §2.1。
 *
 * 时长一律用事件里的 t_ms（平台记下的那一刻），不用处理到它的时刻：核心忙一下，不能把短按变成长按。
 * 有键按着时每 50 ms 看一眼：画圆环、到点振一下，顺便核对键是不是真的还按着（松开的事件可能丢）。
 * 没有键按着就没有定时器，不耽误整机睡觉。
 */
#include "pn_ux_i.h"

#define PN_TAG "keys"
#define TICK_MS     50
#define RING_MS     250           /* 圆环从这里起画 */
#define REC_MS      1000          /* 左键：满了再松手 = 开始、结束录音 */
#define CANCEL_MS   3000          /* 左键：再久就是取消 */
#define SAVE_MS     5000          /* 左键：硬件按满 6–9 秒会断电，先把手上的写进盘 */
#define RIGHT_MS    1500          /* 右键：比它短才算短按 */
#define ARM_MS      500           /* AI 键：从这里起算「在说话」 */
#define BOTH_MS     2000          /* 两颗正面键 */
#define STUCK_MS    60000         /* AI 键说到这么久自动发出去；左右键按这么久是卡住了，不能让屏一直亮着 */
#define GONE_N      3             /* 连着几眼看到它没按着，才信松开的事件丢了。平台去抖 20 ms，一两眼不算数 */
#define BATT_MIN    5             /* 电量低于它不开录，docs/07 第 6 节 */
#define RETRY_MS    20            /* fac_key 的松开没投进队列，过多久再投 */
#define TAP_MS      60            /* fac_tap 没写 ms：点一下按多久、划一下用多久 */
#define SWIPE_MS    250

typedef struct {
    bool       down, dead;        /* 按着；这一次作废了，松手什么都不做 */
    bool       dark, rec;         /* 按下的那一刻：屏是熄的、正在录音 */
    bool       fac;               /* 是 fac_key 按的，没有真的手指 */
    uint8_t    miss, stage;       /* 连着几眼没按着；满 1、3、5 秒已经振到第几下 */
    int64_t    t0;
    pn_timer_t up;                /* fac_key：到点松开 */
} btn_t;

typedef enum { TO_NONE = 0, TO_OWNER, TO_HELPER } ai_to_t;      /* AI 键这一次交给了谁：没给人、页面或弹层的主人、助理 */
typedef enum { L_NONE = 0, L_DEMO, L_BLOCKED, L_START, L_STOP } left_t;

typedef struct {
    btn_t      k[PN_KEY_COUNT];
    bool       both; int64_t both_t0;                           /* 两颗正面键一起按着 */
    bool       saved;                                           /* 这次按左键已经叫人落过盘了 */
    ai_to_t    to; bool armed;
    bool       hold; uint32_t hold_seq; int64_t hold_t0;        /* 「按住右键 5 秒」正在数；数的是哪一个弹层 */
    pn_timer_t tick;
} keys_t;

static keys_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_keys); }

bool pn_keys_busy(pn_core_t *c)
{
    keys_t *s = S(c);
    for (int i = 0; i < PN_KEY_COUNT; i++) if (s->k[i].down) return true;
    return false;
}

bool pn_keys_ai_dark(pn_core_t *c) { keys_t *s = S(c); return s->to == TO_HELPER && s->k[PN_KEY_AI].dark; }

static void light(pn_core_t *c) { pn_scr_user(c); pn_fx(c, PN_HAP_TICK); }

/* 按下或者松开的那一刻屏是熄的：他没看见自己在答应什么，这一下只能算点亮 */
static bool unseen(pn_core_t *c, const btn_t *b) { return b->dark || !pn_scr_lit(c); }

/* ==================== 圆环 ==================== */

static void ring(pn_core_t *c, pn_hold_t kind, uint32_t permille, const char *text, const char *sub)
{
    pn_hold_vm_t v, *h = &pn_model(c)->hold;
    memset(&v, 0, sizeof v);
    v.kind = (uint8_t)kind; v.key = PN_KEY_LEFT;
    v.permille = (uint16_t)PN_MIN(permille, 1000);
    PN_COPY(v.text, text);
    PN_COPY(v.sub, sub);
    if (!memcmp(h, &v, sizeof v)) return;
    memcpy(h, &v, sizeof v);
    pn_touch_sys(c);
}

static void ring_off(pn_core_t *c) { ring(c, PN_HOLD_NONE, 0, NULL, NULL); }

/* ==================== 左键 ==================== */

/* 现在按满一秒会怎样 */
static left_t left_does(pn_core_t *c, char *why, size_t cap)
{
    if (pn_nav_step(c) == OB_LEFT) return L_DEMO;
    if (pn_rec_on(c)) return L_STOP;                            /* 录着的时候，在哪一页都停得下来 */
    if (pn_nav_held(c) || pn_page(c) == PN_PG_PAIR) return L_NONE;
    if (pn_call_on(c)) { pn_copy(why, "通话中不开录音", cap); return L_BLOCKED; }
    if (pn_batt(c) >= 0 && pn_batt(c) < BATT_MIN && !pn_ext_power(c)) { pn_copy(why, "电量太低，录不了音", cap); return L_BLOCKED; }
    return pn_fs_can_rec(c, why, cap) ? L_START : L_BLOCKED;
}

static void left_track(pn_core_t *c, btn_t *b, uint32_t ms)
{
    static const uint32_t AT[] = { REC_MS, CANCEL_MS, SAVE_MS };
    static const pn_haptic_t HAP[] = { PN_HAP_TICK, PN_HAP_STEP, PN_HAP_LONG };
    static const char *const VERB[] = { [L_DEMO] = "演示录音", [L_START] = "开始录音", [L_STOP] = "结束录音" };
    char why[PN_S_NAME] = "", text[PN_S_NAME];
    if (b->dead) return;
    if (pn_rec_on(c) != b->rec) { b->dead = true; ring_off(c); return; }     /* 按着的时候录音自己开始、结束了。这一下该算开还是停说不清，作废 */
    left_t what = left_does(c, why, sizeof why);
    for (; b->stage < PN_ARRAY_LEN(AT) && ms >= AT[b->stage]; b->stage++) {
        if (what == L_NONE || (what == L_BLOCKED && b->stage == 1)) continue;
        if (what == L_BLOCKED && b->stage == 0) {
            if (!pn_scr_lit(c)) pn_scr_user(c);                              /* 想摸黑录音却录不了：亮起来，让人看见圆环上的原因 */
            pn_fx(c, PN_HAP_EDGE);
        } else pn_fx(c, HAP[b->stage]);
    }
    if (what == L_NONE || ms < RING_MS || !pn_scr_lit(c)) { ring_off(c); return; }
    if (what == L_BLOCKED) { ring(c, PN_HOLD_BLOCKED, ms, why, NULL); return; }
    if (ms >= CANCEL_MS) { ring(c, PN_HOLD_CANCEL, (ms - CANCEL_MS) * 1000 / (SAVE_MS - CANCEL_MS), "松开 = 取消", "关机：两个键一起按 2 秒"); return; }
    PN_FMT(text, "%s · %s", ms < REC_MS ? "继续按住" : "松开", VERB[what]);
    ring(c, what == L_STOP ? PN_HOLD_STOP : PN_HOLD_REC, ms * 1000 / REC_MS, text, ms < REC_MS ? NULL : "继续按住 → 取消区");
}

static void left_short(pn_core_t *c, bool dark)
{
    pn_overlay_t ov = pn_ov(c); pn_page_t p = pn_page(c);
    if (pn_rec_on(c)) {
        /* 关机确认、陌生手机、配对码、来电要的是回答，录音中也得按得动；其余时候，录音中的左键就是标记 */
        bool ask = ov == PN_OV_CONFIRM || ov == PN_OV_REJECT || (!ov && (p == PN_PG_PAIR || p == PN_PG_CALL));
        if (dark || !ask) {
            uint32_t was = pn_fx_count(c);
            int r = pn_rec_mark(c);
            if (pn_fx_count(c) == was) pn_fx(c, r < 0 ? PN_HAP_EDGE : PN_HAP_TICK);
            return;
        }
    } else if (dark) { light(c); return; }
    pn_nav_ok(c);
}

static void left_hold(pn_core_t *c, bool dark, uint32_t ms)
{
    char why[PN_S_NAME];
    left_t what = left_does(c, why, sizeof why);
    if (what == L_BLOCKED) return;                              /* 圆环上已经写了为什么 */
    if (what == L_NONE || what == L_DEMO) {
        if (dark) light(c); else if (what == L_DEMO) pn_dispatch_key(c, PN_G_HOLD_LEFT, ms);
        return;
    }
    if (!dark && pn_dispatch_key(c, PN_G_HOLD_LEFT, ms)) return;
    uint32_t was = pn_fx_count(c);
    const pn_m_event_t *e = what == L_START && pn_epoch(c) ? pn_cal_now(c, pn_epoch(c)) : NULL;
    int r = what == L_STOP ? pn_rec_stop(c, PNE_REC_END_USER) : pn_rec_start(c, e ? e->title : "", e ? e->id : "", PNE_VIA_KEY);
    if (pn_fx_count(c) == was) pn_fx(c, r < 0 ? PN_HAP_EDGE : what == L_STOP ? PN_HAP_END : PN_HAP_START);
}

static void left_up(pn_core_t *c, btn_t *b, uint32_t ms)
{
    left_track(c, b, ms);                                       /* 最后看一眼：核心忙时，50 ms 那一下可能没赶上 */
    ring_off(c);
    if (b->dead || ms >= CANCEL_MS) return;
    bool dark = unseen(c, b);
    if (ms < REC_MS) left_short(c, dark); else left_hold(c, dark, ms);
}

/* ==================== 右键 ==================== */

static void hold_begin(pn_core_t *c, keys_t *s, int64_t t0)
{
    s->hold = pn_confirm_holding(c);
    s->hold_seq = pn_model(c)->nav.ov_seq;
    s->hold_t0 = t0;
}

static void hold_end(pn_core_t *c, keys_t *s)
{
    if (s->hold && pn_confirm_holding(c)) pn_dispatch_key(c, PN_G_HOLD_RIGHT_END, 0);
    s->hold = false;
}

static void right_track(pn_core_t *c, keys_t *s, int64_t now)
{
    if (s->k[PN_KEY_RIGHT].dead) return;
    /* 按着右键的时候确认才弹出来：从弹出来算起。不能让之前按的那几秒也算同意 */
    if (!s->hold || s->hold_seq != pn_model(c)->nav.ov_seq) hold_begin(c, s, now);
    if (s->hold && pn_confirm_holding(c)) pn_dispatch_key(c, PN_G_HOLD_RIGHT_TICK, (uint32_t)(now - s->hold_t0));
}

static void right_up(pn_core_t *c, keys_t *s, uint32_t ms)
{
    const btn_t *b = &s->k[PN_KEY_RIGHT];
    hold_end(c, s);
    if (b->dead) return;
    if (unseen(c, b)) light(c); else if (ms < RIGHT_MS) pn_nav_back(c);
}

/* ==================== AI 键 ==================== */

static void ai_send(pn_core_t *c, const keys_t *s, pn_gesture_t g, uint32_t ms)
{
    if (s->to == TO_OWNER) pn_dispatch_key(c, g, ms);
    else if (s->to == TO_HELPER) pn_ai_key(c, g, ms);
}

static void ai_down(pn_core_t *c, keys_t *s)
{
    pn_page_t p = pn_page(c); int ob = pn_nav_step(c);
    s->to = TO_NONE; s->armed = false;
    bool test = pn_diag_on(c) || p == PN_PG_DIAG;               /* 自检要试这颗键，没绑定时也要能试；这时不找助理 */
    if (!test && (!pn_bound(c) || pn_ota_on(c) || p == PN_PG_PAIR || (ob >= 0 && ob != OB_AI))) return;
    if (p == PN_PG_CALL && !pn_scr_lit(c)) pn_scr_user(c);      /* 通话页要接这颗键，先亮出来 */
    if (pn_scr_lit(c) && pn_dispatch_key(c, PN_G_AI_DOWN, 0)) { s->to = TO_OWNER; return; }
    if (test) return;
    s->to = TO_HELPER;
    pn_ai_key(c, PN_G_AI_DOWN, 0);
}

static void ai_track(pn_core_t *c, keys_t *s, uint32_t ms)
{
    if (s->armed || ms < ARM_MS) return;
    s->armed = true;
    ai_send(c, s, PN_G_AI_ARM, ms);
}

static void ai_up(pn_core_t *c, keys_t *s, uint32_t ms)
{
    const btn_t *b = &s->k[PN_KEY_AI];
    uint32_t was = pn_fx_count(c);
    ai_to_t to = s->to;
    ai_track(c, s, ms);
    ai_send(c, s, PN_G_AI_UP, ms);
    s->to = TO_NONE;
    if (to == TO_HELPER) pn_nav_spoke(c, ms);
    if (to == TO_OWNER) return;
    if (b->dark && (ms < ARM_MS || to == TO_NONE)) light(c);    /* 只是碰了一下，或者现在叫不了助理：当成普通的点亮 */
    else if (to == TO_HELPER && ms < ARM_MS && pn_fx_count(c) == was) pn_fx(c, PN_HAP_TICK);
}

/* ==================== 两颗正面键一起 ==================== */

static void both_begin(pn_core_t *c, keys_t *s, int64_t t)
{
    if (s->to) { ai_send(c, s, PN_G_AI_CANCEL, 0); s->to = TO_NONE; s->k[PN_KEY_AI].dead = true; }
    hold_end(c, s);
    ring_off(c);
    s->k[PN_KEY_LEFT].dead = s->k[PN_KEY_RIGHT].dead = true;
    s->both = true; s->both_t0 = t;                             /* 从后按下的那颗算起 */
}

static void both_track(pn_core_t *c, keys_t *s, int64_t now)
{
    uint32_t ms = (uint32_t)(now - s->both_t0);
    if (ms < BOTH_MS) {
        if (ms >= RING_MS && pn_scr_lit(c)) ring(c, PN_HOLD_RESET, ms * 1000 / BOTH_MS, "继续按住 · 关机确认", NULL);
        return;
    }
    if (!pn_scr_lit(c)) pn_scr_user(c);
    if (!pn_dispatch_key(c, PN_G_BOTH, ms) && pn_core_post_intent(c, PN_IN_POWER_ASK, 0, 0, NULL) != PN_OK) return;      /* 队列满了，下一眼再来 */
    s->both = false;
    ring_off(c);
    pn_fx(c, PN_HAP_SOFT);
}

/* ==================== 按下、松开 ==================== */

/* real = 等到了松开的事件。没等到的说不准是什么时候松的：左右键作废，AI 键照样把说过的话发出去 */
static void up(pn_core_t *c, keys_t *s, pn_key_t k, int64_t t, bool real)
{
    btn_t *b = &s->k[k];
    if (!b->down) return;                                       /* 开机时就按着的，没有按下的事件，松开不算 */
    uint32_t ms = t > b->t0 ? (uint32_t)(t - b->t0) : 0;
    if (!real && k != PN_KEY_AI) b->dead = true;
    if (k != PN_KEY_AI) s->both = false;
    if (k == PN_KEY_LEFT) left_up(c, b, ms);
    else if (k == PN_KEY_RIGHT) { ring_off(c); right_up(c, s, ms); }
    else if (!b->dead) ai_up(c, s, ms);
    b->down = b->fac = false;
    if (!pn_keys_busy(c)) pn_timer_stop(c, &s->tick);
    pn_activity(c);
}

static bool held(pn_core_t *c, const keys_t *s, pn_key_t k)
{
    const pn_port_t *p = pn_port(c);
    return s->k[k].down && (s->k[k].fac || p->sys->key_down(p->ctx, k));
}

static void tick(pn_core_t *c, void *arg)
{
    keys_t *s = arg;
    int64_t now = pn_now(c);
    for (int i = 0; i < PN_KEY_COUNT; i++) {
        btn_t *b = &s->k[i];
        if (!b->down) continue;
        b->miss = held(c, s, (pn_key_t)i) ? 0 : b->miss + 1;
        if (b->miss >= GONE_N || now - b->t0 >= STUCK_MS) up(c, s, (pn_key_t)i, now, false);
    }
    btn_t *l = &s->k[PN_KEY_LEFT], *a = &s->k[PN_KEY_AI];
    if (s->both) both_track(c, s, now);
    if (l->down) {
        left_track(c, l, (uint32_t)(now - l->t0));
        if (!s->saved && now - l->t0 >= SAVE_MS) { s->saved = true; pn_rec_flush(c); pn_store_flush(c); }     /* 作废了也要：断电只看手指，不看我们怎么算 */
    }
    if (s->k[PN_KEY_RIGHT].down) right_track(c, s, now);
    if (a->down && !a->dead) ai_track(c, s, (uint32_t)(now - a->t0));
}

static void down(pn_core_t *c, keys_t *s, pn_key_t k, int64_t t)
{
    btn_t *b = &s->k[k];
    up(c, s, k, t, false);                                      /* 上一次的松开丢了，先了结它 */
    b->down = true; b->t0 = t;
    b->miss = b->stage = 0;
    b->dark = !pn_scr_lit(c); b->rec = pn_rec_on(c);
    b->dead = pn_nav_closed(c) || pn_wiping(c);
    if (!s->tick.on) pn_timer_every(c, &s->tick, TICK_MS, tick, s);
    pn_activity(c);
    if (k == PN_KEY_LEFT) s->saved = false;
    if (b->dead) return;
    if (k == PN_KEY_AI) { ai_down(c, s); return; }
    pn_key_t o = k == PN_KEY_LEFT ? PN_KEY_RIGHT : PN_KEY_LEFT;
    if (held(c, s, o)) both_begin(c, s, t);                     /* 真的还按着才算两颗一起 */
    else if (k == PN_KEY_RIGHT) hold_begin(c, s, t);
}

/* ==================== 产线：用命令代替手指 ==================== */

static int post_key(pn_core_t *c, pn_key_t k, bool dn)
{
    pn_ev_t ev = { .type = PN_EV_KEY };
    ev.u.key.key = k; ev.u.key.down = dn;
    return pn_core_post(c, &ev);
}

static void fac_up(pn_core_t *c, void *arg)
{
    btn_t *b = arg;
    if (post_key(c, (pn_key_t)(b - S(c)->k), false)) pn_timer_start(c, &b->up, RETRY_MS, fac_up, b);          /* 松开丢了，这颗键就一直按着了 */
}

static int op_fac_key(pn_core_t *c, void *st, pn_rpc_t *r)
{
    static const char *const NAME[PN_KEY_COUNT] = { [PN_KEY_LEFT] = "left", [PN_KEY_RIGHT] = "right", [PN_KEY_AI] = "ai" };
    keys_t *s = st; pn_q_fac_key_t q; int k = 0;
    PN_DEC(r, fac_key, &q);
    while (k < PN_KEY_COUNT && strcmp(NAME[k], q.key)) k++;
    if (k == PN_KEY_COUNT) { r->field = "key"; return PN_E_ARG; }
    btn_t *b = &s->k[k];
    if (b->down || b->up.on) return PN_E_AGAIN;
    int e = post_key(c, (pn_key_t)k, true);
    if (e) return e;
    b->fac = true;
    pn_timer_start(c, &b->up, q.ms, fac_up, b);
    return PN_OK;
}

static int op_fac_tap(pn_core_t *c, void *st, pn_rpc_t *r)
{
    const pn_port_t *p = pn_port(c); pn_q_fac_tap_t q;
    PN_DEC(r, fac_tap, &q);
    if (!p->diag->tap) return PN_E_UNSUPPORTED;
    uint16_t x2 = q.has & PN_Q_FAC_TAP_HAS_X2 ? q.x2 : q.x, y2 = q.has & PN_Q_FAC_TAP_HAS_Y2 ? q.y2 : q.y;
    uint16_t ms = q.has & PN_Q_FAC_TAP_HAS_MS ? q.ms : x2 == q.x && y2 == q.y ? TAP_MS : SWIPE_MS;
    return p->diag->tap(p->ctx, q.x, q.y, x2, y2, ms);
}

/* ==================== 模块 ==================== */

static int init(pn_core_t *c, void *st)
{
    pn_rpc_on(c, PN_OP_FAC_KEY, op_fac_key, st);
    pn_rpc_on(c, PN_OP_FAC_TAP, op_fac_tap, st);
    return 0;
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    if (ev->type != PN_EV_KEY || (unsigned)ev->u.key.key >= PN_KEY_COUNT) return;
    int64_t t = PN_MIN(ev->t_ms, pn_now(c));
    if (ev->u.key.down) down(c, st, (pn_key_t)ev->u.key.key, t); else up(c, st, (pn_key_t)ev->u.key.key, t, true);
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    keys_t *s = st;
    if (b->id != PN_BUS_WIPE && b->id != PN_BUS_POWER_OFF) return;
    pn_timer_stop(c, &s->tick);
    for (int i = 0; i < PN_KEY_COUNT; i++) pn_timer_stop(c, &s->k[i].up);
    memset(s, 0, sizeof *s);                                    /* 手指还按着也算了，等它下一次按下 */
    ring_off(c);
}

const pn_module_t pn_mod_keys = { .name = "keys", .state_size = sizeof(keys_t), .init = init, .on_ev = on_ev, .on_bus = on_bus };
