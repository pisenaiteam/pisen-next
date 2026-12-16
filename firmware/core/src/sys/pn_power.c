/*
 * pn_power.c —— 电量、过热、关机和重启、让不让整机睡、找背夹。
 *
 * 关机、重启走同一条路（docs/07 第 9 节）：
 *   发 PN_BUS_POWER_OFF → 每 100 ms 看一眼：大家都放手（pn_settling）、小文件都写完、录音收好了没有
 *   → 好了，或者等满 8 秒 → 「正在关机」停 1.6 秒 → 断电。等满 8 秒照样断，日志里写明是谁没放手。
 *
 * 睡眠（docs/01 第 4.1 节）：这里只算「最深允许睡到哪一级、最晚几点必须醒」，真的睡不睡由平台定。
 */
#include "pn_sys_i.h"
#include "pn_diag_gen.h"
#include <stdlib.h>
#include <string.h>

#define PN_TAG "power"

#define DOC             "power"             /* st/power.json：提醒过哪几样。深睡醒来就是重启，不记着的话，电量低时每来一条消息都会再振一次、再亮一次屏 */

/* ---------- 关机 ---------- */
#define STEP_MS         100
#define SAVE_MAX_MS     8000                /* docs/07 第 9 节 */
#define SHOW_AFTER_MS   1000                /* 存得慢时，过这么久先把「正在关机」摆出来，免得像没反应。待样机定 */
#define DOWN_MS         1600                /* 「正在关机」停多久，调研 01 §8.7 */
#define TAIL_MS         300                 /* 存好之后记的最后几条埋点也要写进闪存，至少留这么久。待样机定 */
#define LAST_MS         1000                /* 写它们的人占着不放，最多再等这么久 */
/* ---------- 没电、过热 ---------- */
#define DEAD_WAIT_MS    3000                /* 「电量太低，先接电源」显示 3 秒后关机，docs/03 A04 */
#define HOT_OFF_MS      (10 * 60000)        /* 停了录音和上网还热这么久，就关机。待样机定 */
/* ---------- 找背夹 ---------- */
#define LOCATE_MS       30000               /* docs/02a locate */
#define EAT_MS          1000                /* 停下用的那一下按键让提示页吃掉，过这么久还开着就替它收掉 */
/* ---------- 睡 ---------- */
#define DEEP_AFTER_MS   (30 * 60000)        /* docs/01 §4.1：浅睡连续 30 分钟 */
#define DEEP_MIN_MS     (10 * 60000)        /* 深睡醒来等于重启一次。不到 10 分钟又要醒就不划算，接着浅睡。待样机定 */
#define BLIND_MS        (60 * 60000)        /* 平台睡着时每小时自己醒一次量电池（plat_sys 的 PL_BATT_CHECK_MS） */
#define LOOK_MS         1000                /* 有事之后隔多久再看一眼，要短于平台「安静 2 秒才睡」（PL_QUIET_MS） */
#define SAME_MS         50                  /* 两次算出来的醒来时刻差这么点算一样 */
#define HOLD_SAY_MS     60000               /* 黑着屏被拦了这么久才记一笔是谁拦的；短的是正常干活。待样机定 */

/* 谁拦着不让睡。PN_T_SLEEP_HOLD 的 a 就是它 */
enum { BY_SCREEN = 1, BY_REC = 2, BY_CALL = 4, BY_AI = 8, BY_PLAY = 16, BY_XFER = 32, BY_OTA = 64, BY_DIAG = 128, BY_USB = 256,
       BY_WHO = 512 /* pn_no_sleep */, BY_SETTLE = 1024, BY_LOCATE = 2048, BY_OFF = 4096 };

#define WHO_MAX 12
typedef struct { struct { char who[16]; uint16_t n; } w[WHO_MAX]; uint16_t more; /* 记不下名字的 */ } holds_t;
typedef enum { PH_RUN = 0, PH_SAVE, PH_DOWN, PH_GONE } phase_t;
enum { SAID_LOW = 1, SAID_CRIT = 2, SAID_REC = 4 /* 5% 那次正录着音，只轻轻说过 */, SAID_ALL = 7 };
typedef enum { NOTE_NONE = 0, NOTE_CRIT, NOTE_DEAD, NOTE_HOT, NOTE_LOCATE } note_t;
typedef enum { NAP_NO = 0, NAP_ASKED, NAP_DONE } nap_t;     /* 这次熄屏的埋点：还没记，记了「打算睡」，记完一整遍了 */

typedef struct {
    /* 电池、温度 */
    uint8_t  pct1;                          /* 百分比 + 1；0 = 还没测到 */
    uint16_t mv; int8_t temp; bool ext, low, crit, dying, hot;
    uint8_t  said;                          /* 提醒过哪几样，SAID_xxx。低了又没提醒过 = 等方便了再说 */
    bool     owe_hot;                       /* 热了还没提醒 */
    uint8_t  note;                          /* 整屏提示现在是我的哪一条 */
    /* 关机 */
    phase_t  phase; bool reboot, told; pn_off_why_t why; char text[16];
    int64_t  t0, shown_at, saved_at;
    bool     asking;                        /* 确认框是我开的 */
    holds_t  settle, awake;
    bool     locating;
    /* 睡 */
    bool     usb, dark, fresh; int64_t dark_at, seen, wake_at; pn_sleep_t lv;
    /* 睡眠的埋点 */
    nap_t    nap; pn_sleep_t nap_lv;        /* 记的是打算睡到哪一级 */
    bool     held_on, held_said; int64_t held_at;           /* 黑着屏被拦着、记过了、从什么时候起 */
    bool     waking, first; int64_t woke_at;                /* 醒了，还没听到无线芯片；是不是这次熄屏头一回 */
    pn_timer_t t_step, t_dead, t_hot, t_loc, t_deep, t_look;
} st_t;

static st_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_power); }
static void sleep_eval(pn_core_t *c, void *arg);
static void begin(pn_core_t *c, st_t *s, bool reboot, pn_off_why_t why, const char *text);

/* ==================== 按名字计数 ==================== */

static void hold(pn_core_t *c, holds_t *h, const char *what, const char *who, bool on)
{
    char name[16]; int at = -1, empty = -1;
    PN_COPY(name, who);
    for (int i = 0; i < WHO_MAX; i++) {
        if (!h->w[i].n) { if (empty < 0) empty = i; }
        else if (!strcmp(h->w[i].who, name)) at = i;
    }
    if (on) {
        if (at < 0 && empty >= 0) { at = empty; PN_COPY(h->w[at].who, name); }
        if (at >= 0) h->w[at].n++;
        else { h->more++; PN_LOGE(c, "%s：名字太多，%s 没记下名字", what, name); }
    } else if (at >= 0) {
        h->w[at].n--;
    } else if (h->more) {
        h->more--;
    } else {
        PN_LOGE(c, "%s：%s 没占着就放", what, name);
    }
}

static int held(const holds_t *h)
{
    int n = h->more ? 1 : 0;
    for (int i = 0; i < WHO_MAX; i++) if (h->w[i].n) n++;
    return n;
}

void pn_settling(pn_core_t *c, const char *who, bool on) { hold(c, &S(c)->settle, "收尾", who, on); }
bool pn_settled(pn_core_t *c) { return !held(&S(c)->settle); }
void pn_no_sleep(pn_core_t *c, const char *who, bool on) { st_t *s = S(c); hold(c, &s->awake, "不许睡", who, on); sleep_eval(c, s); }

/* ==================== 电量、过热 ==================== */

int  pn_batt(pn_core_t *c) { return (int)S(c)->pct1 - 1; }
bool pn_ext_power(pn_core_t *c) { return S(c)->ext; }
bool pn_batt_low(pn_core_t *c) { const st_t *s = S(c); return s->pct1 && s->low; }
bool pn_batt_crit(pn_core_t *c) { const st_t *s = S(c); return s->pct1 && s->crit; }
bool pn_hot(pn_core_t *c) { return S(c)->hot; }
int  pn_batt_mv(pn_core_t *c) { return S(c)->mv; }
int  pn_batt_temp(pn_core_t *c) { return S(c)->temp; }
bool pn_ending(pn_core_t *c) { return S(c)->phase != PH_RUN; }

static void note(pn_core_t *c, st_t *s, note_t k, const pn_notice_t *n)
{
    s->note = k;
    pn_notice(c, n);
    pn_wake(c, "power");
}

static void note_end(pn_core_t *c, st_t *s, note_t k)
{
    if (s->note != k) return;
    s->note = NOTE_NONE;
    pn_notice_end(c);
}

static void said(pn_core_t *c, st_t *s, uint8_t add, uint8_t drop)
{
    const uint8_t v = (uint8_t)((s->said | add) & ~drop);
    if (v == s->said) return;
    s->said = v;
    pn_store_dirty(c, DOC);
}

/* 该说没说的。夜里、通话时、正在配对升级时不打断人，等方便了再说。
 * 录音也算安静，可录着的人最需要知道快没电了（docs/06 PWR-01）：不盖录音页，轻振一下、把屏点亮，右上角写着电量；
 * 勿扰和夜间连振也免了，和来电一个规矩（docs/07 第 10 节） */
static void remind(pn_core_t *c, st_t *s)
{
    const bool low = pn_batt_low(c), crit = pn_batt_crit(c);
    if (!(low || s->owe_hot) || s->phase || s->dying) return;
    const bool can = pn_can_popup(c), quiet = pn_quiet(c), rec = pn_rec_on(c) && !pn_call_on(c);
    if (s->owe_hot && can) {
        s->owe_hot = false;
        note(c, s, NOTE_HOT, &(pn_notice_t){ .icon = PN_IC_WARN, .tone = PN_TONE_WARN, .title = "有点热，先歇一会儿",
            .body = pn_rec_on(c) ? "录音会存好停下，上网也先停。凉下来就能接着用。" : "上网先停一停，凉下来自动恢复。", .btn = "知道了" });
    } else if (crit && !(s->said & SAID_CRIT) && can && !quiet) {
        char t[PN_S_HEAD]; PN_FMT(t, "电量只剩 %d%% 了", s->pct1 - 1);
        said(c, s, SAID_ALL, 0);
        note(c, s, NOTE_CRIT, &(pn_notice_t){ .icon = PN_IC_BOLT, .tone = PN_TONE_DANGER, .title = t, .body = "先接电源。现在只能录音，别的先停一停。", .btn = "知道了" });
        pn_fx(c, PN_HAP_EDGE);
    } else if (low && (!quiet || rec)) {                    /* 15% 不整屏弹；录着音时 5% 也先这样说，整屏的等录完 */
        const bool first = !(s->said & SAID_LOW), again = rec && crit && !(s->said & (SAID_CRIT | SAID_REC));
        if (!first && !again) return;
        said(c, s, SAID_LOW | (crit ? SAID_REC : 0), 0);
        if (!quiet) pn_fx(c, PN_HAP_EDGE);
        else if (!pn_set(c)->dnd && !pn_is_night(c)) pn_fx(c, PN_HAP_SOFT);
        if (can) pn_wake(c, "lowbatt");
    }
}

static void dead_off(pn_core_t *c, void *arg)
{
    st_t *s = arg;
    pn_trace(c, PN_T_OFF_ASK, true, 4, 0);
    pn_trace(c, PN_T_OFF_YES, true, 0, 0);
    pn_trace(c, PN_T_SYS_LOWBATT, true, s->mv, 0);
    begin(c, s, false, PN_OFF_LOWBATT, "");
}

/* 往下到线就算，往上要多回几个点才算缓过来。接着电源一律不算低：没装电池的板子报的就是 0% 加外电 */
static bool under(const st_t *s, bool was, int line) { int p = s->pct1 - 1; return !s->ext && (was ? p < line + PN_BATT_BACK : p <= line); }

static void levels(pn_core_t *c, st_t *s)
{
    bool low = under(s, s->low, PN_BATT_LOW), crit = under(s, s->crit, PN_BATT_CRIT), dead = under(s, s->dying, PN_BATT_DEAD);
    s->low = low; s->crit = crit;
    if (s->phase) return;
    said(c, s, 0, (low ? 0 : SAID_LOW) | (crit ? 0 : SAID_CRIT | SAID_REC));                /* 缓过来了，下回再低再说 */
    if (!crit) note_end(c, s, NOTE_CRIT);
    if (dead != s->dying) {
        s->dying = dead;
        if (dead) {
            note(c, s, NOTE_DEAD, &(pn_notice_t){ .icon = PN_IC_BOLT, .tone = PN_TONE_DANGER, .title = "电量太低，先接电源",
                .body = pn_rec_on(c) ? "马上关机，录音会先存好。" : "马上关机，待办和消息都在。" });
            pn_timer_start(c, &s->t_dead, DEAD_WAIT_MS, dead_off, s);
        } else {                                            /* 这几秒里接上电源了 */
            pn_timer_stop(c, &s->t_dead);
            note_end(c, s, NOTE_DEAD);
        }
    }
}

static void on_batt(pn_core_t *c, st_t *s, const pn_ev_t *ev)
{
    const pn_port_t *p = pn_port(c);
    uint8_t pct1 = (uint8_t)(PN_MIN(ev->u.batt.pct, 100) + 1);
    bool moved = pct1 != s->pct1, plug = ev->u.batt.ext != s->ext;
    s->pct1 = pct1; s->ext = ev->u.batt.ext; s->mv = ev->u.batt.mv; s->temp = ev->u.batt.temp_c;
    if (moved) p->radio->batt(p->ctx, (uint8_t)(pct1 - 1));
    levels(c, s);                                           /* 先算好高低再通知：别人收到时会来问 */
    if (moved || plug) { pn_bus(c, PN_BUS_BATT, pct1 - 1, NULL); pn_state_dirty(c); pn_touch_sys(c); }
}

static void hot_off(pn_core_t *c, void *arg)
{
    st_t *s = arg;
    PN_LOGE(c, "%d 分钟还没凉下来，关机", HOT_OFF_MS / 60000);
    pn_trace(c, PN_T_OFF_ASK, true, 5, 0);
    pn_trace(c, PN_T_OFF_YES, true, 0, 0);
    begin(c, s, false, PN_OFF_THERMAL, "");
}

/* 平台报的时候已经带了 10 ℃ 回差，这里照单全收。停录音是 rec 的事，停上网是 net 的事，它们自己听这条事件 */
static void on_hot(pn_core_t *c, st_t *s, bool hot)
{
    if (hot == s->hot) return;
    s->hot = s->owe_hot = hot;
    pn_state_dirty(c);
    if (s->phase) return;
    if (hot) {
        pn_trace(c, PN_T_SYS_HOT, true, s->temp * 10, pn_rec_on(c) ? 3 : 2);
        pn_timer_start(c, &s->t_hot, HOT_OFF_MS, hot_off, s);
    } else {
        pn_timer_stop(c, &s->t_hot);
        note_end(c, s, NOTE_HOT);
    }
}

/* ==================== 找背夹 ==================== */

static void loc_note_end(pn_core_t *c, void *arg) { note_end(c, arg, NOTE_LOCATE); }

/* user：有人按了键、碰了屏。提示页先留着，让它吃掉这一下，不然会落到底下那一页上 */
static void locate_stop(pn_core_t *c, st_t *s, bool user)
{
    const pn_port_t *p = pn_port(c);
    if (!s->locating) return;
    s->locating = false;
    if (!pn_call_on(c)) p->sys->haptic(p->ctx, PN_HAP_NONE);                                /* 来电了马达就归来电，别替它停 */
    pn_led(c, "locate", PN_LED_LEFT, PN_LED_OFF);
    pn_led(c, "locate", PN_LED_RIGHT, PN_LED_OFF);
    if (user) pn_timer_start(c, &s->t_loc, EAT_MS, loc_note_end, s);
    else { pn_timer_stop(c, &s->t_loc); note_end(c, s, NOTE_LOCATE); }
    sleep_eval(c, s);
}

static void locate_late(pn_core_t *c, void *arg) { locate_stop(c, arg, false); }

static void locate_start(pn_core_t *c, st_t *s)
{
    const pn_port_t *p = pn_port(c);
    pn_timer_start(c, &s->t_loc, LOCATE_MS, locate_late, s);                                /* 再点一次 = 重新数 30 秒 */
    if (s->locating) return;
    s->locating = true;
    p->sys->haptic(p->ctx, PN_HAP_RING);                                                    /* 直接找马达：设置里关了振动，找东西时也得振 */
    pn_led(c, "locate", PN_LED_LEFT, PN_LED_BLINK);
    pn_led(c, "locate", PN_LED_RIGHT, PN_LED_BLINK);
    if (pn_can_popup(c) && !pn_rec_on(c)) note(c, s, NOTE_LOCATE, &(pn_notice_t){ .icon = PN_IC_BELL, .tone = PN_TONE_ACCENT, .title = "我在这儿", .body = "手机在找这台背夹。按任意键停下。", .btn = "停下" });
    else pn_wake(c, "locate");
    sleep_eval(c, s);
}

static int op_locate(pn_core_t *c, void *st, pn_rpc_t *r)
{
    st_t *s = st; pn_q_locate_t q;
    PN_DEC(r, locate, &q);
    if (!q.on) { locate_stop(c, s, false); return PN_OK; }
    if (pn_call_on(c)) { r->err = PN_ERR_IN_CALL; return PN_E_STATE; }                      /* 马达正给来电用着 */
    if (s->phase) return PN_E_STATE;
    locate_start(c, s);
    return PN_OK;
}

/* ==================== 关机、重启 ==================== */

static void blame(pn_core_t *c, st_t *s)
{
    for (int i = 0; i < WHO_MAX; i++) if (s->settle.w[i].n) PN_LOGE(c, "等了 %d 秒，%s 还没收尾", SAVE_MAX_MS / 1000, s->settle.w[i].who);
    if (!pn_store_idle(c)) PN_LOGE(c, "等了 %d 秒，小文件还没写完", SAVE_MAX_MS / 1000);
    if (!pn_rec_idle(c)) PN_LOGE(c, "等了 %d 秒，录音还没收好", SAVE_MAX_MS / 1000);
}

static void show_down(pn_core_t *c, st_t *s)
{
    if (s->shown_at) return;
    s->shown_at = pn_now(c);
    pn_ov_close(c);
    pn_replace(c, PN_PG_DOWN, s->reboot ? "reboot" : NULL);
    pn_wake(c, "power");                                                                    /* 手机叫关的时候屏可能黑着 */
}

static void step(pn_core_t *c, void *arg)
{
    st_t *s = arg; const pn_port_t *p = pn_port(c); int64_t now = pn_now(c);
    if (!s->told) { pn_bus(c, PN_BUS_POWER_OFF, s->why, NULL); return; }                    /* 内部通知满了，上一条被丢了 */
    bool idle = pn_store_idle(c), rec = pn_rec_idle(c), ok = idle && rec && pn_settled(c);
    if (!idle) pn_store_flush(c);                                                           /* 线程忙时它自己要 5 秒后才再试，等不起 */
    if (s->phase == PH_SAVE) {
        int32_t waited = (int32_t)(now - s->t0);
        if (!ok && waited < SAVE_MAX_MS) { if (waited >= SHOW_AFTER_MS) show_down(c, s); return; }
        if (!ok) blame(c, s);
        s->phase = PH_DOWN; s->saved_at = now;
        show_down(c, s);
        if (s->reboot) return;
        pn_trace(c, PN_T_OFF_SAVE, ok, ok ? waited : PN_E_TIMEOUT, held(&s->settle) + !idle + !rec);
        pn_trace(c, PN_T_OFF_CUT, true, (int32_t)(PN_MAX(now, s->shown_at + DOWN_MS) - s->t0), 0);     /* 先记下再断电：docs/05 说写完这条才许断 */
        return;
    }
    if (now - s->shown_at < DOWN_MS || now - s->saved_at < (ok ? TAIL_MS : DOWN_MS + LAST_MS)) return;
    pn_timer_stop(c, &s->t_step);
    s->phase = PH_GONE;
    PN_LOGI(c, "%s，一共 %d ms", s->reboot ? "重启" : "断电", (int)(now - s->t0));
    if (s->reboot) p->sys->reboot(p->ctx, s->text); else p->sys->shutdown(p->ctx, s->why);
}

static void begin(pn_core_t *c, st_t *s, bool reboot, pn_off_why_t why, const char *text)
{
    if (s->phase) return;                                                                   /* 已经在走了，不改主意 */
    s->phase = PH_SAVE; s->reboot = reboot; s->why = why; s->told = false;
    s->t0 = pn_now(c); s->shown_at = s->saved_at = 0;
    PN_COPY(s->text, text);
    PN_LOGI(c, "要%s，原因 %d %s", reboot ? "重启" : "关机", (int)why, s->text);
    locate_stop(c, s, false);
    pn_timer_stop(c, &s->t_dead); pn_timer_stop(c, &s->t_hot);
    pn_bus(c, PN_BUS_POWER_OFF, why, NULL);
    pn_timer_every(c, &s->t_step, STEP_MS, step, s);
    sleep_eval(c, s);
}

void pn_power_off(pn_core_t *c, pn_off_why_t why) { begin(c, S(c), false, why, ""); }
void pn_power_reboot(pn_core_t *c, const char *why) { begin(c, S(c), true, PN_OFF_USER, why); }

static void off_answer(pn_core_t *c, void *arg, bool yes)
{
    ((st_t *)arg)->asking = false;
    pn_trace(c, yes ? PN_T_OFF_YES : PN_T_OFF_NO, true, 0, 0);
    if (yes) pn_power_off(c, PN_OFF_USER);
}

static void reboot_answer(pn_core_t *c, void *arg, bool yes)
{
    ((st_t *)arg)->asking = false;
    if (yes) pn_power_reboot(c, "user");
}

/* 写到一半不能断电 */
static bool busy(pn_core_t *c) { return pn_ota_on(c) || pn_wiping(c); }

static void ask(pn_core_t *c, st_t *s, bool reboot, int who)
{
    if (s->phase || (s->asking && pn_ov(c) == PN_OV_CONFIRM)) return;
    if (busy(c)) { pn_fx(c, PN_HAP_EDGE); return; }
    if (!reboot) pn_trace(c, PN_T_OFF_ASK, true, who, 0);
    pn_wake(c, "power");                                                                    /* 熄屏时两键一起按也会走到这里 */
    const char *rec = pn_rec_on(c) ? "正在录音，会先把这一场存好。" : "录音、待办和消息都还在。";
    pn_confirm(c, reboot
        ? &(pn_confirm_t){ .tone = PN_TONE_WARN, .icon = PN_IC_RESET, .kicker = "重启", .title = "要重启吗？", .body = rec, .hint = "大约要十几秒", .yes = "重启", .no = "取消", .fn = reboot_answer, .arg = s }
        : &(pn_confirm_t){ .tone = PN_TONE_WARN, .icon = PN_IC_POWER, .kicker = "关机", .title = "要关机吗？", .body = rec, .hint = "再开机：按住左键两秒多", .yes = "关机", .no = "取消", .fn = off_answer, .arg = s });
    s->asking = true;                                                                       /* 放在后面：顶掉自己上一个时，上一个的回话会把它清掉 */
}

static int op_power(pn_core_t *c, void *st, pn_rpc_t *r)
{
    st_t *s = st; pn_q_power_t q;
    PN_DEC(r, power, &q);
    bool off = !strcmp(q.do_, "off");
    if (!off && strcmp(q.do_, "reboot")) { r->field = "do"; return PN_E_ARG; }
    if (busy(c)) return PN_E_STATE;
    if (!off) { pn_power_reboot(c, "phone"); return PN_OK; }
    if (!s->phase) { pn_trace(c, PN_T_OFF_ASK, true, 3, 0); pn_trace(c, PN_T_OFF_YES, true, 0, 0); }
    pn_power_off(c, r->conn == PN_CONN_USB ? PN_OFF_FACTORY : PN_OFF_USER);
    return PN_OK;
}

/* ==================== 让不让睡 ==================== */

static uint32_t blockers(pn_core_t *c, st_t *s)
{
    return (pn_screen(c) != PN_SCR_OFF ? BY_SCREEN : 0) | (pn_rec_on(c) || !pn_rec_idle(c) ? BY_REC : 0) | (pn_call_on(c) ? BY_CALL : 0)
         | (pn_ai_busy(c) ? BY_AI : 0) | (pn_playing(c) ? BY_PLAY : 0) | (pn_xfer_busy(c) ? BY_XFER : 0) | (pn_ota_on(c) ? BY_OTA : 0)
         | (pn_diag_on(c) ? BY_DIAG : 0) | (s->usb || pn_usb_session(c) ? BY_USB : 0) | (held(&s->awake) ? BY_WHO : 0)
         | (held(&s->settle) || pn_wiping(c) ? BY_SETTLE : 0) | (s->locating ? BY_LOCATE : 0) | (s->phase ? BY_OFF : 0);
}

/* 最晚几点必须醒，Unix 毫秒；0 = 没有要等的事。
 * 各模块的到点提醒都排着定时器，最早的一个就够了；日程再单独看一遍，万一有人忘了排，开会前也醒得来 */
static int64_t wake_time(pn_core_t *c, int64_t now, int64_t e)
{
    int64_t at = INT64_MAX, due = pn_next_due(c);
    const pn_m_settings_t *v = pn_set(c);
    if (due != INT64_MAX) at = e + PN_MAX(due - now, 0);
    if (v->push_join) {
        const int64_t before = v->join_before_min * 60;                                     /* 日程的时间是秒 */
        const pn_m_event_t *a = pn_cal_next(c, e / 1000 + before), *b = pn_cal_next(c, e / 1000);
        if (a) at = PN_MIN(at, (a->start - before) * 1000);                                 /* 还没到提前叫的时候 */
        if (b) at = PN_MIN(at, b->start * 1000);
    }
    return at == INT64_MAX ? 0 : at;
}

/* 埋点（docs/05 第 7 节 sleep）。手机的诊断看见「打算睡」后面几秒没有下文，就会说「没能睡着」「无线部分没反应」，所以有头就要有尾。
 * 一次熄屏只记一遍，走完头一回睡醒就够了：每条蓝牙消息都会叫醒它，次次都记的话，光是把记录发给手机、收手机的回应，就会没完没了地再叫醒它 */
static void trace_sleep(pn_core_t *c, st_t *s, uint32_t by, pn_sleep_t lv, pn_sleep_t can, int32_t secs)
{
    const bool over = by & (BY_SCREEN | BY_OFF), held_on = by && !over;
    if (held_on && !s->held_on) s->held_at = pn_now(c);
    if (!held_on) s->held_said = false;
    s->held_on = held_on;
    if (over) {
        if (s->nap == NAP_ASKED) pn_trace(c, PN_T_SLEEP_HOLD, true, (int32_t)by, 0);        /* 一回都没睡成就亮屏了 */
        s->nap = NAP_NO;
    } else if (held_on) {
        if (s->held_said || s->waking || pn_now(c) - s->held_at < HOLD_SAY_MS) return;      /* 上一遍还没记完就不开新的，免得把「无线没反应」盖掉 */
        s->held_said = true; s->nap = NAP_NO;
        pn_trace(c, PN_T_SLEEP_ASK, true, can, 0);
        pn_trace(c, PN_T_SLEEP_HOLD, true, (int32_t)by, 0);
    } else if (lv && !s->waking && (s->nap == NAP_NO || lv > s->nap_lv)) {                  /* 换成更深的一级再记一遍，退回来的不记 */
        pn_trace(c, PN_T_SLEEP_ASK, true, lv, secs);
        s->nap = NAP_ASKED; s->nap_lv = lv;
    }
}

/* 平台真的睡下去过才会报醒来，所以「睡着了」到这时才补记。at = 什么时候醒的 */
static void woke(pn_core_t *c, st_t *s, int64_t at, int64_t slept_ms)
{
    s->waking = true; s->woke_at = at;
    s->first = s->nap == NAP_ASKED;
    if (!s->first) return;
    s->nap = NAP_DONE;
    pn_trace(c, PN_T_SLEEP_IN, true, 0, 0);
    pn_trace(c, PN_T_SLEEP_WAKE, true, 0, (int32_t)PN_MIN(slept_ms / 1000, INT32_MAX));     /* 谁叫醒的平台没说，填 0 */
}

/* 醒来后无线芯片有回音了，或者平台说它没反应 */
static void c6_heard(pn_core_t *c, st_t *s, bool ok)
{
    if (!s->waking) return;
    if (!ok) { pn_trace(c, PN_T_SLEEP_C6, false, PN_E_TIMEOUT, 0); s->first = true; return; }       /* 接着等：后来通了要补一条成功的，不然诊断一直停在这里 */
    s->waking = false;
    if (!s->first) return;
    const int32_t ms = (int32_t)PN_CLAMP(pn_now(c) - s->woke_at, 0, INT32_MAX);
    pn_trace(c, PN_T_SLEEP_C6, true, ms, 0);
    pn_trace(c, PN_T_SLEEP_READY, true, ms, 0);                                             /* 它是最后一个缓过来的 */
}

static void decide(pn_core_t *c, st_t *s)
{
    const pn_port_t *p = pn_port(c);
    int64_t now = pn_now(c), e = pn_epoch(c), at = 0;
    bool light = pn_has(c, PN_CAP_SLEEP_LIGHT), deep = pn_has(c, PN_CAP_SLEEP_DEEP);
    uint32_t by = blockers(c, s);
    pn_sleep_t lv = PN_SLEEP_NONE;
    s->seen = now;
    pn_timer_stop(c, &s->t_look);                                                           /* 自己的复查不能算成「下一件要醒的事」 */
    if (by || (!light && !deep)) {
        s->dark = false;
        pn_timer_stop(c, &s->t_deep);
    } else {
        if (!s->dark) { s->dark = true; s->dark_at = now; }
        /* 没对过时不给深睡：醒来就是重启，什么时候该醒又说不出来 */
        int64_t left = s->dark_at + DEEP_AFTER_MS - now;
        bool ripe = deep && (left <= 0 || pn_batt_low(c));                                  /* 深睡醒来先量过电池才许接着深睡，不然一直量不到，放空了也不会自己关机 */
        if (ripe || !deep || !e) pn_timer_stop(c, &s->t_deep);
        else if (!s->t_deep.on) pn_timer_start(c, &s->t_deep, (uint32_t)left, sleep_eval, s);
        if (e) {
            at = wake_time(c, now, e);
            bool go = ripe && pn_store_idle(c) && (!at || at - e >= DEEP_MIN_MS);           /* 深睡内存就没了，小文件要先写完 */
            lv = go ? PN_SLEEP_DEEP : light ? PN_SLEEP_LIGHT : PN_SLEEP_NONE;
        } else {
            /* 没对过时：叫醒的时刻只能用钟点说，说不出来就等于没人叫。一小时内有定时的事就别睡，免得误了；
             * 没有的话浅睡没关系，平台自己每小时会醒一次。手机一连上就会对时，这种情况很短 */
            int64_t due = pn_next_due(c);
            if (light && (due == INT64_MAX || due - now >= BLIND_MS)) lv = PN_SLEEP_LIGHT;
        }
    }
    if (lv == PN_SLEEP_NONE) at = 0;
    if (light || deep) trace_sleep(c, s, by, lv, light ? PN_SLEEP_LIGHT : PN_SLEEP_DEEP, at ? (int32_t)PN_MIN((at - e) / 1000, INT32_MAX) : 0);
    if (lv == s->lv && (at == s->wake_at || (at && s->wake_at && llabs(at - s->wake_at) <= SAME_MS))) return;
    s->lv = lv; s->wake_at = at;
    p->sys->allow_sleep(p->ctx, lv, at);
}

static void look_again(pn_core_t *c, void *arg);

/* 有两种变化没人通知这里：派出去的活做完了、别的模块的定时器到点办了事。所以熄着屏时
 *   刚有过事（fresh）：一秒后再看一次，够派出去的小活做完；
 *   没事了：跟着最早的那个定时器，它一到点就重看，免得拿着过了时的醒来时刻；
 *   有人拦着：每秒看一次他完了没有。反正整机醒着，费不了什么 */
static void look_later(pn_core_t *c, st_t *s, bool fresh)
{
    if (pn_screen(c) != PN_SCR_OFF || !(pn_has(c, PN_CAP_SLEEP_LIGHT) || pn_has(c, PN_CAP_SLEEP_DEEP))) return;      /* 熄屏会有通知 */
    int64_t due = pn_next_due(c), wait = due == INT64_MAX ? INT64_MAX : PN_MAX(due - pn_now(c), 0);
    bool soon = fresh || !s->lv;
    if (!soon && wait == INT64_MAX) return;
    if (soon) wait = PN_MIN(wait, LOOK_MS);
    s->fresh = !soon || wait < LOOK_MS;                                                     /* 到时候刚有别人的定时器办完事 */
    pn_timer_start(c, &s->t_look, (uint32_t)PN_MIN(wait, INT32_MAX), look_again, s);
}

static void look_again(pn_core_t *c, void *arg) { st_t *s = arg; bool fresh = s->fresh; decide(c, s); look_later(c, s, fresh); }

static void sleep_eval(pn_core_t *c, void *arg) { decide(c, arg); look_later(c, arg, true); }

/* 每来一件事都重看一遍 */
static void look(pn_core_t *c, st_t *s) { remind(c, s); sleep_eval(c, s); }

/* ==================== 模块 ==================== */

static cJSON *enc(pn_core_t *c, void *st) { cJSON *o = cJSON_CreateObject(); cJSON_AddNumberToObject(o, "said", ((st_t *)st)->said); return o; }

static int init(pn_core_t *c, void *st)
{
    st_t *s = st; cJSON *j = pn_store_read(c, DOC); const double n = pn_jn(j, "said", 0);
    cJSON_Delete(j);
    s->said = n > 0 && n <= SAID_ALL ? (uint8_t)n : 0;
    s->low = s->said != 0; s->crit = s->said & (SAID_CRIT | SAID_REC);                      /* 接着用上次的回差，不然在门限上跳一下又提醒一次 */
    pn_store_bind(c, DOC, enc, st);
    pn_rpc_on(c, PN_OP_POWER, op_power, st);
    pn_rpc_on(c, PN_OP_LOCATE, op_locate, st);
    return PN_OK;
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    st_t *s = st; const pn_port_t *p = pn_port(c);
    switch (ev->type) {
    case PN_EV_BOOT:
        pn_trace(c, PN_T_BOOT_START, true, ev->u.boot.why, (int32_t)pn_boot_id(c));
        if (ev->u.boot.why == PN_BOOT_WAKE_DEEP) { s->nap = NAP_ASKED; woke(c, s, 0, 0); }  /* 深睡醒来就是重启。睡了多久不知道，填 0 */
        s->usb = p->sys->usb_attached(p->ctx) > 0;
        break;
    case PN_EV_BATT: on_batt(c, s, ev); break;
    case PN_EV_THERMAL: on_hot(c, s, ev->u.n != 0); break;
    case PN_EV_USB: s->usb = ev->u.n != 0; break;
    case PN_EV_KEY: if (ev->u.key.down) locate_stop(c, s, true); break;
    case PN_EV_WAKE: woke(c, s, ev->t_ms, pn_now(c) - s->seen); p->radio->stats(p->ctx); break;     /* 从浅睡醒来。随便问无线芯片一句，有回音就是它也醒了 */
    case PN_EV_RADIO_STATS: case PN_EV_RADIO_BOOT: c6_heard(c, s, true); break;
    case PN_EV_RADIO_LOST: c6_heard(c, s, false); break;
    default: break;
    }
    look(c, s);
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    st_t *s = st;
    switch (b->id) {
    case PN_BUS_POWER_OFF: s->told = true; break;
    case PN_BUS_WIPE: locate_stop(c, s, false); break;
    case PN_BUS_CALL: if (b->n) locate_stop(c, s, false); break;
    case PN_BUS_PAGE: if (pn_page(c) != PN_PG_NOTICE) s->note = NOTE_NONE; break;           /* 用户已经关掉了 */
    default: break;
    }
    look(c, s);
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in)
{
    st_t *s = st;
    switch (in->type) {
    case PN_IN_TOUCH: locate_stop(c, s, true); return false;                                /* 亮屏计时归 screen，这里只顺便停下 */
    case PN_IN_POWER_ASK: ask(c, s, false, in->s[0] ? 2 : 1); return true;                  /* 屏上点的带着行名，两键一起按的不带 */
    case PN_IN_REBOOT: ask(c, s, true, 0); return true;
    case PN_IN_POWER_OFF:
        if (s->phase) return true;
        if (busy(c)) { pn_fx(c, PN_HAP_EDGE); return true; }
        pn_trace(c, PN_T_OFF_ASK, true, 2, 0); pn_trace(c, PN_T_OFF_YES, true, 0, 0);
        pn_power_off(c, PN_OFF_USER);
        return true;
    default: return false;
    }
}

const pn_module_t pn_mod_power = { .name = "power", .state_size = sizeof(st_t), .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = on_intent };
