/*
 * pn_screen.c —— 屏的四种样子（亮、暗、常显、灭）、什么时候熄、亮度；整机状态栏（sys）、常显页、控制中心。
 *
 * 谁点亮的不一样：用户点亮的按他眼前那页的时限熄，关了「自动熄屏」就一直亮着；业务自己点亮的
 * （来了张卡、叫车有进展）没人看就按主页的时限熄，不管开关——不然一张卡能让屏亮一夜。
 *
 * 熄屏以后这里没有定时器，时钟靠核心每分钟的 PN_BUS_TICK_MIN。例外是录音、通话的计时，常显着才每秒走一下。
 */
#include "pn_ux_i.h"

#define PN_TAG "screen"
#define OFF_MIN_S    5            /* 自动熄屏最短。设置里也是从 5 秒起，这里再挡一道，免得一亮就灭 */
#define KEEP_MAX     12           /* 最多几个人同时要屏亮着 */
#define LOW_BATT     15           /* 右上角从这里起换成电量，docs/03 A04 */
#define NEXT_IN_MS   (24 * 3600000LL)    /* 常显只说一天以内的事 */
#define SEC_LATE_MS  100          /* 计时在跳秒之后这么久再看。录音时长是按收到的包推算的，前后能差几十毫秒，卡着那一刻看会漏掉一秒 */
/* 亮度，百分比。0–100 怎么对应到屏的寄存器由平台标定；这几档要在真屏上看过再定（调研 01 §8.5），待样机定 */
#define BRI_MIN      5            /* 再低就看不清了，找不到地方调回来 */
#define BRI_NIGHT    40           /* 夜间打几折 */
#define BRI_DIM      10           /* 录音页没人看的时候 */
#define BRI_AOD      8

typedef struct {
    pn_screen_t mode;
    bool        user;                                           /* 用户点亮的 */
    int64_t     last;                                           /* 上一次有动静 */
    pn_timer_t  idle, sec;
    char        keep[KEEP_MAX][12]; int n_keep;                 /* 谁要屏一直亮着 */
    bool        told; pn_screen_t told_mode; uint8_t told_pct;  /* 已经告诉屏的 */
    uint8_t     sub;                                            /* 控制中心在哪一面 */
    uint8_t     at;                                             /* 常显挪到第几个位置 */
    int64_t     call_t0; bool talk;                             /* 电话从什么时候起，0 = 没有电话；是他本人在接 */
    uint32_t    sec_ms;                                         /* 上一次走秒时看到的时长 */
} scr_t;

static scr_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_screen); }

pn_screen_t pn_screen(pn_core_t *c) { return S(c)->mode; }
bool pn_scr_lit(pn_core_t *c) { return S(c)->mode >= PN_SCR_DIM; }

/* ==================== 亮度 ==================== */

static uint8_t level(pn_core_t *c, pn_screen_t m)
{
    if (m != PN_SCR_ON) return m == PN_SCR_DIM ? BRI_DIM : m == PN_SCR_AOD ? BRI_AOD : 0;
    int bri = pn_set(c)->bri;
    if (pn_is_night(c)) bri = bri * BRI_NIGHT / 100;
    return (uint8_t)PN_CLAMP(bri, BRI_MIN, 100);
}

/* 没有屏的时候（能力没报上来）照样算，只是不去叫它；屏一来就补上 */
static void drive(pn_core_t *c, scr_t *s)
{
    const pn_port_t *p = pn_port(c);
    uint8_t pct = level(c, s->mode);
    if (!pn_has(c, PN_CAP_SCREEN)) { s->told = false; return; }
    if (s->told && s->told_mode == s->mode && s->told_pct == pct) return;
    int e = p->sys->screen(p->ctx, s->mode, pct);
    if (e) PN_LOGE(c, "屏没切到 %d：%s", s->mode, pn_err_name(e));
    s->told = !e; s->told_mode = s->mode; s->told_pct = pct;
}

/* ==================== 每秒的计时 ==================== */

static uint32_t call_ms(pn_core_t *c, const scr_t *s) { return s->call_t0 ? (uint32_t)(pn_now(c) - s->call_t0) : 0; }

static void second(pn_core_t *c, void *arg);

static void arm_second(pn_core_t *c, scr_t *s)
{
    bool rec = pn_rec_on(c);
    if (s->mode == PN_SCR_OFF || (!rec && !s->call_t0)) { pn_timer_stop(c, &s->sec); return; }
    if (s->sec.on) return;
    uint32_t ms = rec ? pn_rec_ms(c) : call_ms(c, s);
    /* 时长没往前走：他在接电话，录音先停着。老老实实一秒看一次，不能绕着同一个数空转 */
    uint32_t wait = ms == s->sec_ms ? 1000 : 1000 - (ms + 1000 - SEC_LATE_MS) % 1000;
    s->sec_ms = ms;
    pn_timer_start(c, &s->sec, wait, second, s);
}

static void second(pn_core_t *c, void *arg)
{
    pn_touch_sys(c);
    pn_touch_page(c, PN_PG_AOD);
    arm_second(c, arg);
}

/* ==================== 亮和熄 ==================== */

static void idle(pn_core_t *c, void *arg);

static void plan(pn_core_t *c, scr_t *s)
{
    const pn_m_settings_t *set = pn_set(c);
    /* 降到最暗那一档就停在那里，不再往下熄 */
    if (s->mode != PN_SCR_ON || s->n_keep || (s->user && !set->auto_off)) { pn_timer_stop(c, &s->idle); return; }
    bool home = !s->user || (pn_page(c) == PN_PG_HOME && !pn_ov(c));
    int64_t left = s->last + (int64_t)PN_MAX(home ? set->off_home_s : set->off_page_s, OFF_MIN_S) * 1000 - pn_now(c);
    pn_timer_start(c, &s->idle, (uint32_t)PN_MAX(left, 0), idle, s);
}

static void to(pn_core_t *c, scr_t *s, pn_screen_t m)
{
    bool same = s->mode == m;
    s->mode = m;
    drive(c, s);
    plan(c, s);
    if (same) return;
    arm_second(c, s);
    pn_touch_sys(c);
    pn_bus(c, PN_BUS_SCREEN, m, NULL);
}

/* 录音中一定是常显：红点和计时是给旁人看的告知，不随「熄屏常显」的开关 */
static pn_screen_t rest_mode(pn_core_t *c) { return pn_rec_on(c) || pn_set(c)->aod ? PN_SCR_AOD : PN_SCR_OFF; }

void pn_scr_rest(pn_core_t *c)
{
    scr_t *s = S(c);
    to(c, s, rest_mode(c));
    pn_nav_dark(c, s->mode == PN_SCR_AOD);
}

static void idle(pn_core_t *c, void *arg)
{
    scr_t *s = arg;
    if (pn_keys_busy(c) || pn_nav_closed(c)) { s->last = pn_now(c); plan(c, s); }       /* 手指还按着；开机动画、正在关机 */
    else if (pn_rec_on(c) && pn_page(c) == PN_PG_REC) to(c, s, PN_SCR_DIM);             /* 会还开着，桌上这块屏别黑掉 */
    else pn_scr_rest(c);
}

void pn_activity(pn_core_t *c)
{
    scr_t *s = S(c);
    if (!pn_scr_lit(c)) return;
    s->user = true;                                             /* 业务点亮的屏，人来动了一下，就是他在看了 */
    s->last = pn_now(c);
    to(c, s, PN_SCR_ON);
}

void pn_scr_user(pn_core_t *c)
{
    scr_t *s = S(c);
    bool lit = pn_scr_lit(c);
    s->user = true;
    s->last = pn_now(c);
    to(c, s, PN_SCR_ON);
    if (!lit) pn_nav_lit(c, true);
}

void pn_wake(pn_core_t *c, const char *why)
{
    scr_t *s = S(c);
    bool lit = pn_scr_lit(c);
    if (!lit) { s->user = false; PN_LOGI(c, "点亮：%s", why ? why : ""); }
    s->last = pn_now(c);
    to(c, s, PN_SCR_ON);
    if (!lit) pn_nav_lit(c, false);
}

void pn_scr_shown(pn_core_t *c)
{
    scr_t *s = S(c);
    if (!pn_scr_lit(c)) return;
    s->last = pn_now(c);
    to(c, s, PN_SCR_ON);
}

void pn_sleep_now(pn_core_t *c)
{
    if (pn_scr_lit(c) && !S(c)->n_keep && !pn_nav_closed(c)) pn_scr_rest(c);
}

/* 同一个人说几遍「要亮着」都算一遍，说一次「不要了」就放手。少放手一次的后果是屏亮到没电，所以不按次数配对 */
void pn_keep_on(pn_core_t *c, const char *who, bool on)
{
    scr_t *s = S(c);
    char name[sizeof s->keep[0]];
    int i = 0;
    PN_COPY(name, who);
    while (i < s->n_keep && strcmp(s->keep[i], name)) i++;
    if (on == (i < s->n_keep)) return;
    if (on && s->n_keep == KEEP_MAX) { PN_LOGE(c, "要亮屏的人太多，%s 没记下", name); return; }
    if (on) PN_COPY(s->keep[s->n_keep++], name);
    else { s->n_keep--; memmove(s->keep[i], s->keep[i + 1], (size_t)(s->n_keep - i) * sizeof s->keep[0]); }
    s->last = pn_now(c);                                        /* 放手以后从头数，别一松手就熄 */
    plan(c, s);
}

/* ==================== 状态栏 ==================== */

static void fill_sys(pn_core_t *c, const scr_t *s, pn_sys_vm_t *v)
{
    const pn_m_settings_t *set = pn_set(c);
    int64_t e = pn_epoch(c); int batt = pn_batt(c);
    memset(v, 0, sizeof *v);
    if (e) { pn_fmt_hm(v->clock, sizeof v->clock, e, pn_tz(c)); pn_fmt_date(v->date, sizeof v->date, e, pn_tz(c)); }
    else PN_COPY(v->clock, "--:--");
    v->batt = (uint8_t)PN_CLAMP(batt, 0, 100);
    v->ext_power = pn_ext_power(c);
    v->low_batt = batt >= 0 && batt <= LOW_BATT && !v->ext_power;        /* 没测到不等于没电 */
    v->linked = pn_linked(c);
    v->bound = pn_bound(c);
    v->wifi_up = pn_net(c)->st == PNE_WIFI_ST_UP;
    v->dnd = set->dnd;
    v->night = pn_is_night(c);
    v->reduce_motion = set->reduce;
    v->recording = pn_rec_on(c);
    if (v->recording) pn_fmt_clock(v->rec_clock, sizeof v->rec_clock, pn_rec_ms(c));
    v->in_call = pn_call_on(c);
    if (v->in_call) pn_fmt_clock(v->call_clock, sizeof v->call_clock, call_ms(c, s));
    v->screen = s->mode;
    v->bri = set->bri;
    v->vol = set->vol;
    if (v->low_batt) PN_FMT(v->chip, "电量 %d%%", v->batt);
    else if (v->bound && !v->linked) PN_COPY(v->chip, "未连手机");
    v->inbox_n = (uint8_t)PN_MIN(pn_card_count(c), 99);
    v->caps = pn_caps(c);
}

/* ==================== 常显 ==================== */

static void fill_aod(pn_core_t *c, const scr_t *s, pn_aod_vm_t *v)
{
    static const int8_t SHIFT[][2] = { { 0, 0 }, { 4, 0 }, { 4, 4 }, { 0, 4 }, { -4, 4 }, { -4, 0 }, { -4, -4 }, { 0, -4 }, { 4, -4 } };   /* 调研 01 §2.4：±4 像素 */
    int64_t e = pn_epoch(c); int tz = pn_tz(c);
    UX_BLANK(v);
    v->dx = SHIFT[s->at % PN_ARRAY_LEN(SHIFT)][0];
    v->dy = SHIFT[s->at % PN_ARRAY_LEN(SHIFT)][1];
    if (pn_rec_on(c)) {
        v->style = 1;
        pn_fmt_clock(v->big, sizeof v->big, pn_rec_ms(c));
        PN_COPY(v->sub, s->talk ? "正在通话，先停着，挂了接着录" : "录音中 · 单按左键标记");
        return;
    }
    if (pn_call_on(c)) {
        v->style = 3;
        pn_fmt_clock(v->big, sizeof v->big, call_ms(c, s));
        PN_COPY(v->sub, "通话中");
        return;
    }
    if (e) pn_fmt_hm(v->big, sizeof v->big, e, tz); else PN_COPY(v->big, "--:--");
    if (pn_set(c)->dnd || pn_is_night(c)) { v->style = 2; return; }
    const pn_m_event_t *ev = e ? pn_cal_next(c, e) : NULL;
    if (!ev || ev->start > e + NEXT_IN_MS) return;
    char when[PN_S_SHORT];
    pn_fmt_when(when, sizeof when, ev->start, e, tz);
    PN_FMT(v->sub, "%s %s", when, ev->title);
}

/* ==================== 控制中心 ==================== */

static void fill_cc(pn_core_t *c, const scr_t *s, pn_cc_vm_t *v)
{
    static const char *const NET[PNE_WIFI_ST__N] = {
        [PNE_WIFI_ST_OFF] = "已关", [PNE_WIFI_ST_IDLE] = "没连上", [PNE_WIFI_ST_CONNECTING] = "正在连", [PNE_WIFI_ST_FAILED] = "没连上",
    };
    const pn_m_net_t *net = pn_net(c); const pn_ident_t *id = pn_ident(c);
    UX_BLANK(v);
    v->sub = s->sub;
    PN_COPY(v->wifi, net->st == PNE_WIFI_ST_UP ? net->ssid : net->st < PNE_WIFI_ST__N ? NET[net->st] : "");
    PN_COPY(v->phone, id->phone[0] ? id->phone : "手机");
    PN_COPY(v->phone_sub, pn_linked(c) ? "已连接" : "没连上 · 靠近手机后会自动重连");
    if (s->sub == PN_CC_WIFI) v->n = (uint8_t)PN_MAX(pn_net_rows(c, v->rows, PN_ARRAY_LEN(v->rows)), 0);
    v->badge_ready = pn_badge_ready(c);
}

static void cc_sub(pn_core_t *c, scr_t *s, int32_t sub)
{
    if (pn_ov(c) != PN_OV_CC || sub < PN_CC_MAIN || sub > PN_CC_PHONE) return;
    s->sub = (uint8_t)sub;
    pn_touch_ov(c, PN_OV_CC);
    if (sub == PN_CC_WIFI) pn_core_post_intent(c, PN_IN_WIFI_SCAN, 0, 0, NULL);      /* 打开就扫一遍，结果回来 net 会标脏 */
}

static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms)
{
    scr_t *s = st;
    if (g != PN_G_RIGHT || s->sub == PN_CC_MAIN) return false;  /* 主面板上右键照常：关掉 */
    cc_sub(c, s, PN_CC_MAIN);
    return true;
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in)
{
    scr_t *s = st;
    if (pn_nav_closed(c)) return true;                          /* 开机动画、关机画面上点什么都不算 */
    if (!pn_scr_lit(c)) { pn_scr_user(c); pn_fx(c, PN_HAP_TICK); return true; }      /* 熄着的时候，头一下只管点亮 */
    pn_activity(c);
    switch (in->type) {
    case PN_IN_TOUCH: return true;
    case PN_IN_CC:
        if (!in->a) { if (pn_ov(c) == PN_OV_CC) pn_ov_close(c); }
        else if (!pn_ov(c) && !pn_nav_held(c) && !pn_model(c)->nav.touch_lock) { s->sub = PN_CC_MAIN; pn_ov_open(c, PN_OV_CC); }
        return true;
    case PN_IN_CC_SUB: cc_sub(c, s, in->a); return true;
    case PN_IN_OV_CLOSE:                                        /* 点旁边是整个不要了，不像右键那样一层一层退 */
        if (pn_ov(c) != PN_OV_CC) return false;
        pn_ov_close(c);
        return true;
    default: return false;
    }
}

/* ==================== 模块 ==================== */

static void repaint(pn_core_t *c) { pn_touch_sys(c); pn_touch_page(c, PN_PG_AOD); pn_touch_ov(c, PN_OV_CC); }

/* 熄着的时候，该常显还是全黑可能变了：录音开始、结束，或者改了「熄屏常显」 */
static void reaim(pn_core_t *c, const scr_t *s) { if (!pn_scr_lit(c) && !pn_nav_closed(c) && s->mode != rest_mode(c)) pn_scr_rest(c); }

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    scr_t *s = st;
    switch (b->id) {
    case PN_BUS_TICK_MIN: s->at++; drive(c, s); break;          /* 正在录音时进出夜间，没有别的通知 */
    case PN_BUS_SETTINGS: case PN_BUS_QUIET: drive(c, s); plan(c, s); reaim(c, s); break;
    case PN_BUS_REC: pn_scr_shown(c); reaim(c, s); arm_second(c, s); break;      /* 停了就别再停在最暗那档 */
    case PN_BUS_CALL:
        s->call_t0 = !b->n ? 0 : s->call_t0 ? s->call_t0 : PN_MAX(pn_now(c), 1);
        s->talk = s->talk && b->n;
        arm_second(c, s);
        break;
    case PN_BUS_CALL_TALK: s->talk = b->n; break;
    case PN_BUS_CAP: if (b->n == PN_CAP_SCREEN) drive(c, s); break;
    case PN_BUS_WIPE:                                           /* 画面里还留着手机名、附近的网络名、下一场会的标题 */
        UX_BLANK(&pn_model(c)->cc);
        UX_BLANK(&pn_model(c)->aod);
        break;
    case PN_BUS_TIME_SET: case PN_BUS_DAY: case PN_BUS_SESSION: case PN_BUS_BOUND: case PN_BUS_BATT:
    case PN_BUS_WIFI: case PN_BUS_CARD: case PN_BUS_AGENDA: break;
    default: return;
    }
    repaint(c);
}

static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov)
{
    const scr_t *s = st;
    if (page == PN_PG_AOD) fill_aod(c, s, &m->aod);
    else if (ov == PN_OV_CC) fill_cc(c, s, &m->cc);
    else fill_sys(c, s, &m->sys);
}

const pn_module_t pn_mod_screen = {
    .name = "screen", .state_size = sizeof(scr_t), .pages = 1ULL << PN_PG_AOD, .ovs = 1u << PN_OV_CC,
    .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = fill,
};
