/*
 * pn_ride.c —— 叫车：估价、下单、找司机、上车、待付款、取消。屏上写什么在 pn_ride_view.c。
 *
 * 三条底线：
 *   1. 没有新鲜的估价不下单。估价变了、过期了，要用户对着新价格再按一次。
 *   2. 按一次只发一次下单。没收到结果不等于没下成：停在「没收到结果」，请手机去查，绝不自己再下一次。
 *   3. 真相在手机和滴滴那边，这里只记「我发过什么」。先存盘再发，断电重启后还知道可能有一单在外面。
 *
 * 滴滴没有「几点出发」这个参数，确认那一刻就开始叫车（调研 01 §9.1 第 16 条），所以屏上不写出发时刻。
 * 动作里的编号：ride_estimate 的 ref = 日程编号；其余 ride_ 动作的 ref = 手机那份 ride 的 act_id。
 */
#define PN_TAG "ride"
#include "pn_ride_i.h"
#include <string.h>

#define WAIT_MS         20000               /* 等手机估价、打开滴滴、取消的兜底。没回应 act 自己 15 秒就会说，这里防它漏报 */
#define ORDER_WAIT_MS   15000               /* 下单后多久没有新进展算没收到结果（docs/02 第 6 节第 4 条） */
#define ORDER_SLOW_MS   3000                /* 先告诉他还在等，免得以为没按上。待样机定 */
#define SAVE_POLL_MS    50                  /* 「要下单了」存好没有，隔多久看一次 */
#define SAVE_WAIT_MS    2000                /* 最多等多久。盘坏了也照样发：手机那头也记着账。待样机定 */
#define RETRY_MS        300                 /* 动作太多没排上，过一会儿再发 */
#define RETRY_MAX       10
#define POLL_MATCH_MS   30000               /* 找司机、等车、没收到结果 30 秒催一次，到了以后 60 秒（docs/03 D07，滴滴官方的数） */
#define POLL_TRIP_MS    60000
#define POLL_PAY_MS     300000              /* 待付款：只为了付完以后把主页那行撤掉，不急 */
#define POLL_MAX_MS     600000
#define LONG_MATCH_MS   (5 * 60 * 1000)     /* 找多久没司机就问要不要继续等（docs/03 D11）。待样机定 */
#define KEEP_UNSURE_MS  (30 * 60 * 1000)    /* 没收到结果、等手机确认、取消了、没叫成的：半小时没下文就收掉。待样机定 */
#define KEEP_PAY_MS     (2 * 3600 * 1000)   /* 待付款。待样机定 */
#define KEEP_GOING_MS   (3 * 3600 * 1000)   /* 找司机到下车：三小时没有新消息，多半是手机再也没连上。待样机定 */
#define REORDER_S       600                 /* 同一单里比手上的早不到十分钟 = 晚到的旧状态；差得更多是手机改了时间，要认 */
#define UNDO_RACE_MS    10000               /* 刚取消成，手机之前查到的「已接单」可能还在路上 */
#define OLDEST_MS       (7 * 24 * 3600 * 1000LL)    /* 再旧也只说 7 天：一单车早就结束了 */

#define DOC      "ride"
#define X_OURS   1
#define X_TOLD   2
#define X_CANCEL 4
#define X_RAN    8

static ride_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_ride); }
static void wait_fail(pn_core_t *c, ride_t *s, const char *why);
static void on_order_timer(pn_core_t *c, void *arg);
static void on_poll(pn_core_t *c, void *arg);

static void paint(pn_core_t *c)
{
    pn_touch_ov(c, PN_OV_RIDE);
    pn_touch_page(c, PN_PG_HOME);                   /* 主页顶上那行叫车状态 */
}
static void save(pn_core_t *c) { pn_store_dirty(c, DOC); }
static void close_ov(pn_core_t *c) { if (pn_ov(c) == PN_OV_RIDE) pn_ov_close(c); }

static void say(pn_core_t *c, ride_t *s, const char *text)      /* 没办成：提示行写一句，振一下 */
{
    PN_COPY(s->msg, text);
    pn_fx(c, PN_HAP_EDGE);
    paint(c);
}

/* 手机写的时刻换成本机的时基。没对过时就当是刚才的 */
static int64_t asof(pn_core_t *c, int64_t at_s)
{
    int64_t e = pn_epoch(c);
    return pn_now(c) - (e && at_s ? PN_CLAMP(e - at_s * 1000, 0, OLDEST_MS) : 0);
}

static void date_it(pn_core_t *c, ride_t *s)                    /* 开机前存下来的那份，现在能算出多旧了 */
{
    if (!s->undated || !s->old_at || !pn_epoch(c)) return;
    s->asof = asof(c, s->old_at); s->undated = false;
}

static void set_st(pn_core_t *c, ride_t *s, uint8_t st)
{
    s->r.st = st; s->has = true; s->old = s->undated = s->tap = false;
    s->since = s->asof = pn_now(c);
    s->msg[0] = 0;
}

static void reset(pn_core_t *c, ride_t *s)                      /* 这一单过去了。从哪张卡、为哪件事叫的还留着，重新估价用得上 */
{
    pn_timer_stop(c, &s->t_wait); pn_timer_stop(c, &s->t_est); pn_timer_stop(c, &s->t_order); pn_timer_stop(c, &s->t_poll);
    s->has = s->old = s->undated = s->tap = s->ran = s->slow = s->ours = s->told = s->checked = s->heard = s->gone = s->ask_cancel = s->cancel_sent = s->long_match = s->setup = false;
    s->wait = WAIT_NO; s->order = ORDER_NO; s->why_kind = WHY_NO;
    s->wait_no = s->order_no = s->check_no = 0;
    s->miss = 0; s->msg[0] = s->why[0] = 0;
    paint(c);
}

static void explain(pn_core_t *c, ride_t *s, ride_why_t kind, const char *why)      /* 手上没有单，只剩一句话 */
{
    s->why_kind = kind; s->since = pn_now(c); s->setup = false;
    PN_COPY(s->why, why);
    paint(c);
}

/* ==================== 请手机办事 ==================== */

static int act(pn_core_t *c, const ride_t *s, uint8_t run, bool confirmed)
{
    if (!pn_bound(c)) return PN_E_LINK;
    int no = pn_act_do(c, run, pn_nz(s->card_id), pn_nz(run == PNE_RUN_RIDE_ESTIMATE ? s->event_id : s->r.act_id), NULL, confirmed);
    return no ? no : PN_E_INTERNAL;
}
static const char *no_send(int err) { return err == PN_E_LINK ? "手机没连上，连上以后再按一次" : "手机正忙，过一会儿再按一次"; }

static void wait_end(pn_core_t *c, ride_t *s) { s->wait = WAIT_NO; s->wait_no = 0; pn_timer_stop(c, &s->t_wait); }
static void on_wait_timer(pn_core_t *c, void *arg) { wait_fail(c, arg, "手机没回应，去手机上看看"); }
static void wait_start(pn_core_t *c, ride_t *s, ride_wait_t w, int no)
{
    s->wait = w; s->wait_no = no;
    pn_timer_start(c, &s->t_wait, WAIT_MS, on_wait_timer, s);
    paint(c);
}

static void ask_off(pn_core_t *c, ride_t *s)                    /* 不等这次估价了，条件也还原 */
{
    wait_end(c, s);
    if (s->has) for (int i = 0; i < s->r.n_chips; i++) s->r.chips[i].sel = s->sel_was[i];
}

static void wait_fail(pn_core_t *c, ride_t *s, const char *why)
{
    bool page = s->wait == WAIT_SETUP;                          /* 填账号的那一页没打开：没估成的原因和左键都留着，只在提示行说一声 */
    if (s->wait == WAIT_ASK) ask_off(c, s); else wait_end(c, s);
    if (!s->has && !page) { explain(c, s, WHY_PRICE, why); pn_fx(c, PN_HAP_EDGE); return; }
    say(c, s, why);
}

/* 请手机估价。手上有一份就先留着给人看（按钮是灰的），没有就写「正在估价」 */
static void ask(pn_core_t *c, ride_t *s)
{
    s->why_kind = WHY_NO; s->msg[0] = 0;
    int no = act(c, s, PNE_RUN_RIDE_ESTIMATE, false);
    if (no > 0) { wait_start(c, s, WAIT_ASK, no); return; }
    s->wait = WAIT_ASK;
    wait_fail(c, s, no == PN_E_LINK ? "手机没连上，现在叫不了车。连上以后再试" : "手机正忙，过一会儿再试");
}
static void keep_sel(ride_t *s) { for (int i = 0; i < PN_MAX_CHIPS; i++) s->sel_was[i] = i < s->r.n_chips && s->r.chips[i].sel; }
static void ask_again(pn_core_t *c, ride_t *s) { keep_sel(s); ask(c, s); }
static void ask_new(pn_core_t *c, ride_t *s) { reset(c, s); save(c); ask(c, s); }

static void hand(pn_core_t *c, ride_t *s)                       /* 让手机打开滴滴。不花钱，没成可以再按 */
{
    s->msg[0] = 0;
    int no = act(c, s, PNE_RUN_RIDE_OPEN, true);
    if (no <= 0) { say(c, s, no_send(no)); return; }
    if (!pn_ride_going(s)) { s->ours = true; s->told = false; }         /* 手机的回话丢了，他照样可能在滴滴里点了「呼叫」：之后叫到车，卡上还是要写 */
    wait_start(c, s, WAIT_HAND, no);
}

static void setup(pn_core_t *c, ride_t *s)                      /* 手机上还没填好账号：带他去填 */
{
    s->msg[0] = 0;
    int no = pn_act_do(c, PNE_RUN_OPEN_PHONE, NULL, NULL, PN_SETUP_ARG, true);
    if (no > 0) { pn_fx(c, PN_HAP_TICK); wait_start(c, s, WAIT_SETUP, no); } else say(c, s, no_send(no));
}

/* 没收到结果：请手机拿滴滴的「未完成订单」对一下。没送到就等下一次轮询再请 */
static void check(pn_core_t *c, ride_t *s)
{
    if (s->checked || !pn_linked(c)) return;
    int no = act(c, s, PNE_RUN_RIDE_CHECK, false);
    if (no > 0) { s->checked = true; s->check_no = no; }
}

/* ==================== 定时催手机查单 ==================== */

static uint32_t poll_ms(const ride_t *s)
{
    uint32_t ms;
    switch (s->has ? s->r.st : PNE_RIDE_ST_NONE) {
    case PNE_RIDE_ST_MATCH: case PNE_RIDE_ST_CALLED: case PNE_RIDE_ST_UNKNOWN: case PNE_RIDE_ST_PHONE: ms = POLL_MATCH_MS; break;
    case PNE_RIDE_ST_ARRIVED: case PNE_RIDE_ST_TRIP: ms = POLL_TRIP_MS; break;
    case PNE_RIDE_ST_PAY: ms = POLL_PAY_MS; break;
    default: return 0;
    }
    return PN_CLAMP(s->r.poll_s * 1000u, ms, POLL_MAX_MS);      /* 被滴滴限流时手机会要求慢一点；要求更快的不理 */
}

static void poll_arm(pn_core_t *c, ride_t *s)
{
    uint32_t ms = poll_ms(s);
    if (ms && pn_linked(c)) pn_timer_start(c, &s->t_poll, ms, on_poll, s); else pn_timer_stop(c, &s->t_poll);
}

static void poke(pn_core_t *c, ride_t *s)
{
    if (s->r.st == PNE_RIDE_ST_UNKNOWN && !s->checked) { check(c, s); return; }
    pn_p_poke_t p = { .has = PN_P_POKE_HAS_ACT_ID, .why = PNE_POKE_WHY_RIDE_POLL };
    PN_COPY(p.act_id, s->r.act_id);
    if (pn_push(c, pn_p_poke_enc(&p), PN_P_POKE_FLAGS, NULL, NULL) < 0) return;
    if (s->miss < 255) s->miss++;
    if (s->miss > RIDE_MISS_MAX) paint(c);                      /* 「手机 App 没在运行」 */
}

static void on_poll(pn_core_t *c, void *arg)
{
    ride_t *s = arg;
    if (!poll_ms(s) || !pn_linked(c)) return;
    poke(c, s);
    poll_arm(c, s);
}

/* ==================== 状态变了，该告诉谁 ==================== */

/* 有事要他知道。安静时（开会、通话、夜里）只振一下，主页那行字照样会变 */
static void notify(pn_core_t *c, ride_t *s, pn_haptic_t h)
{
    if (pn_quiet(c)) { pn_fx(c, PN_HAP_SOFT); return; }
    pn_fx(c, h);
    bool lit = pn_screen(c) >= PN_SCR_DIM;
    if (pn_ov(c) == PN_OV_RIDE && lit) { s->guard_at = pn_now(c) + PN_GUARD_MS; return; }       /* 正看着 */
    if (!pn_can_popup(c) || pn_ai_busy(c) || (lit && pn_ov(c) != PN_OV_NONE)) return;
    pn_wake(c, "ride");
    if (!lit) {                                                 /* 熄屏前留下的页面和弹层没人在看了 */
        if (pn_ov(c) != PN_OV_NONE) pn_ov_close(c);
        pn_home(c, PN_SHEET_MID);
    }
    s->guard_at = pn_now(c) + PN_GUARD_MS;
    pn_ov_open(c, PN_OV_RIDE);
}

static void to_card(pn_core_t *c, const ride_t *s, const char *text, bool counted) { if (s->card_id[0]) pn_card_result(c, s->card_id, text, counted); }

/* 真的叫到了，写回卡上。对话里那句由手机写（docs/08 第 5 节第 6 条：它两边都留，还会补「已接单」「到了」），背夹不再写一遍 */
static void placed(pn_core_t *c, ride_t *s)
{
    if (!s->ours || s->told) return;
    s->told = true;
    to_card(c, s, "已叫车", true);
}

static void to_unknown(pn_core_t *c, ride_t *s)
{
    PN_LOGW(c, "下单没收到结果，不重发，请手机去查");
    s->order = ORDER_NO; s->slow = s->checked = s->heard = s->ran = false;
    pn_timer_stop(c, &s->t_order);
    set_st(c, s, PNE_RIDE_ST_UNKNOWN);
    check(c, s);
    poll_arm(c, s);
    save(c); paint(c);
    notify(c, s, PN_HAP_EDGE);
}

static void to_phone(pn_core_t *c, ride_t *s, const pn_act_t *a)        /* 交给手机了。只能说打开了，不能说叫到了 */
{
    s->order = ORDER_NO; s->slow = s->told = false; s->ours = true; s->miss = 0;
    pn_timer_stop(c, &s->t_order); pn_timer_stop(c, &s->t_est);
    set_st(c, s, PNE_RIDE_ST_PHONE);
    s->tap = a->st == PNE_ACT_ST_NEED_PHONE;
    PN_COPY(s->why, a->text);
    to_card(c, s, "发到手机滴滴了", false);
    pn_fx(c, PN_HAP_DONE);
    poll_arm(c, s);
    save(c); paint(c);
}

static void not_placed(pn_core_t *c, ride_t *s, const char *why, bool setup)    /* 确定没叫成，可以重新来 */
{
    reset(c, s);
    explain(c, s, WHY_ORDER, why);
    s->setup = setup;
    save(c);
    notify(c, s, PN_HAP_EDGE);
}

static void no_such(pn_core_t *c, ride_t *s, const char *why)       /* 没收到结果的那一单，现在知道滴滴里没有了 */
{
    if (!s->ran) { not_placed(c, s, *why ? why : "滴滴里没有这一单，刚才没有叫成", false); return; }
    reset(c, s); save(c); close_ov(c);                          /* 叫到过的，说过查不到了。手机也不再记着它：收掉，不能说成没叫成 */
}

static void cancelled(pn_core_t *c, ride_t *s, const char *card)    /* 自己取消成了 */
{
    wait_end(c, s);
    if (s->cancel_sent) pn_fx(c, PN_HAP_DONE);                  /* 在手机上取消的不振：他正看着手机 */
    s->ask_cancel = s->told = false; s->cancel_sent = true;      /* told：真要是没取消成、车还来，卡上再改回「已叫车」 */
    set_st(c, s, PNE_RIDE_ST_CANCELLED);
    if (s->ours) to_card(c, s, card, false);
    poll_arm(c, s);
    save(c); paint(c);
}

/* ==================== 下单 ==================== */

static void order_send(pn_core_t *c, ride_t *s)
{
    int no = act(c, s, PNE_RUN_RIDE_ORDER, true);
    if (no == PN_E_AGAIN && s->tries++ < RETRY_MAX) { pn_timer_start(c, &s->t_order, RETRY_MS, on_order_timer, s); return; }
    if (no > 0) {
        s->order = ORDER_SENT; s->order_no = no;
        pn_timer_start(c, &s->t_order, ORDER_SLOW_MS, on_order_timer, s);
        return;
    }
    /* 没发出去：确实没有下单，回到估价那一步。盘上的「要下单了」也要改回来 */
    PN_LOGW(c, "下单没发出去：%s", pn_err_name(no));
    s->order = ORDER_NO; s->ours = false;
    set_st(c, s, PNE_RIDE_ST_ESTIMATE);
    save(c);
    say(c, s, no == PN_E_LINK ? "手机刚断开，没有下单。连上以后再按一次" : "手机正忙，没有下单。过一会儿再按一次");
}

static void on_order_timer(pn_core_t *c, void *arg)
{
    ride_t *s = arg;
    if (s->order == ORDER_SAVING) {
        if (!s->tries && !pn_store_idle(c) && pn_now(c) - s->since < SAVE_WAIT_MS) pn_timer_start(c, &s->t_order, SAVE_POLL_MS, on_order_timer, s);
        else order_send(c, s);
    } else if (s->order == ORDER_SENT) {
        if (s->slow) { to_unknown(c, s); return; }
        s->slow = true;
        pn_timer_start(c, &s->t_order, ORDER_WAIT_MS - ORDER_SLOW_MS, on_order_timer, s);
        paint(c);
    }
}

static void order_alive(pn_core_t *c, ride_t *s) { pn_timer_start(c, &s->t_order, s->slow ? ORDER_WAIT_MS : ORDER_SLOW_MS, on_order_timer, s); }

/* 用户对着现在这个价格按了确认 */
static void confirm(pn_core_t *c, ride_t *s)
{
    if (!pn_linked(c)) { say(c, s, "手机没连上，现在叫不了车。连上以后再按一次"); return; }
    if (!pn_ride_can_order(&s->r)) { pn_fx(c, PN_HAP_TICK); hand(c, s); return; }
    set_st(c, s, PNE_RIDE_ST_SUBMIT);
    s->order = ORDER_SAVING; s->tries = 0; s->order_no = s->check_no = 0; s->miss = 0;
    s->ours = true; s->slow = s->told = s->checked = s->heard = s->gone = s->cancel_sent = false;
    save(c); pn_store_flush(c);
    pn_timer_start(c, &s->t_order, SAVE_POLL_MS, on_order_timer, s);
    pn_fx(c, PN_HAP_TICK);
    paint(c);
}

static void on_order_act(pn_core_t *c, ride_t *s, const pn_act_t *a)
{
    switch (a->st) {
    case PNE_ACT_ST_ACCEPTED: case PNE_ACT_ST_RUNNING: order_alive(c, s); break;
    case PNE_ACT_ST_SUBMITTED: case PNE_ACT_ST_SUCCESS:         /* 滴滴收下了。司机、车牌等 ride_put 来 */
        s->order = ORDER_NO; s->slow = false;
        pn_timer_stop(c, &s->t_order);
        set_st(c, s, PNE_RIDE_ST_MATCH);
        s->match_at = pn_now(c); s->long_match = false;
        placed(c, s);
        pn_fx(c, PN_HAP_DONE);
        poll_arm(c, s);
        save(c); paint(c);
        break;
    case PNE_ACT_ST_HANDED_OFF: case PNE_ACT_ST_NEED_PHONE: to_phone(c, s, a); break;
    case PNE_ACT_ST_NEED_CONFIRM: ask_new(c, s); break;         /* 手机没办，要再确认：拿新估价来重新按 */
    case PNE_ACT_ST_FAILED:
        /* 手机没回过话 = 推送没人确认。可能根本没送到，也可能办了、回执丢了，所以只能算不知道 */
        if (a->waiting) to_unknown(c, s); else not_placed(c, s, a->text[0] ? a->text : "没有叫成，去手机上看看", pn_need_setup(a));
        break;
    default: to_unknown(c, s); break;
    }
}

/* ==================== 手机回了别的动作 ==================== */

static void on_wait_act(pn_core_t *c, ride_t *s, const pn_act_t *a)
{
    bool dead = a->st == PNE_ACT_ST_FAILED || a->st == PNE_ACT_ST_UNKNOWN, tap = a->st == PNE_ACT_ST_NEED_PHONE;
    bool on_phone = tap || a->st == PNE_ACT_ST_HANDED_OFF;
    const char *said = a->text[0] && !a->waiting ? a->text : NULL, *quiet = "手机没回应，去手机上看看";
    if (a->st == PNE_ACT_ST_ACCEPTED || a->st == PNE_ACT_ST_RUNNING) {      /* 估价、取消都可能要二十多秒，手机隔十秒报一声「正在办」：它还在说话就接着等 */
        if (!a->waiting) pn_timer_start(c, &s->t_wait, WAIT_MS, on_wait_timer, s);
        return;
    }
    if (s->wait == WAIT_ASK) {                                  /* 成了的话等 ride_put，它才有价格 */
        if (!dead && !on_phone) return;
        wait_fail(c, s, said ? said : on_phone ? "要在手机上接着办，去手机上看看" : quiet);
        s->setup = !s->has && pn_need_setup(a);
    } else if (s->wait == WAIT_HAND) {
        if (dead) { wait_fail(c, s, said ? said : quiet); return; }
        if (!on_phone && a->st != PNE_ACT_ST_SUCCESS) return;
        wait_end(c, s);
        if (!pn_ride_going(s) || s->r.st == PNE_RIDE_ST_PHONE) { to_phone(c, s, a); return; }       /* ride_put(phone) 可能比这句先到 */
        PN_COPY(s->msg, tap ? "去手机上点一下通知，就能打开滴滴" : "已在手机上打开滴滴");       /* 去付款、去看有没有这一单 */
        pn_fx(c, PN_HAP_DONE);
        paint(c);
    } else if (s->wait == WAIT_SETUP) {
        if (dead) { wait_fail(c, s, said ? said : quiet); return; }
        wait_end(c, s);
        explain(c, s, s->why_kind, tap ? "去手机上点一下通知，填好以后再试一次。" : "已在手机上打开，填好以后再试一次。");      /* 填没填好这边不知道，左键换回「再试一次」 */
        pn_fx(c, PN_HAP_DONE);
    } else if (s->wait == WAIT_CANCEL) {
        if (a->st == PNE_ACT_ST_SUCCESS) cancelled(c, s, "叫了车，又取消了");
        else if (a->st == PNE_ACT_ST_NEED_CONFIRM) {            /* 要付取消费之类：把手机说的话摆出来再问一次 */
            wait_end(c, s);
            s->cancel_sent = false; s->ask_cancel = true; s->guard_at = pn_now(c) + PN_GUARD_MS;
            say(c, s, said ? said : "滴滴说要再确认一次");
        } else if (dead) {
            if (a->st == PNE_ACT_ST_FAILED && !a->waiting) s->cancel_sent = false;      /* 确定没取消。不确定的留着，之后来的 cancelled 仍算自己取消的 */
            wait_fail(c, s, said ? said : "取消没收到回音，去手机滴滴看看");
            poke(c, s);
        }
    }
}

static void on_act(pn_core_t *c, ride_t *s, int no)
{
    const pn_act_t *a = pn_act_get(c, no);
    if (!a) return;
    if (s->order == ORDER_SENT && no == s->order_no) on_order_act(c, s, a);
    else if (s->check_no && no == s->check_no && s->r.st == PNE_RIDE_ST_UNKNOWN) {
        if (a->st == PNE_ACT_ST_SUCCESS) {
            s->heard = true;                                    /* 查完了。有单子的话 ride_put 会说；说过没有，这时就能信了 */
            if (s->gone) no_such(c, s, "");
        } else if (a->waiting && a->st == PNE_ACT_ST_FAILED) { s->checked = false; s->check_no = 0; }       /* 没送到，下次轮询再请 */
    } else if (s->wait && s->wait_no && no == s->wait_no) on_wait_act(c, s, a);
}

/* ==================== 手机发来的 ride ==================== */

bool pn_ride_going(const ride_t *s)
{
    uint8_t st = s->r.st;
    return s->has && ((st >= PNE_RIDE_ST_SUBMIT && st <= PNE_RIDE_ST_PAY) || st == PNE_RIDE_ST_UNKNOWN || st == PNE_RIDE_ST_PHONE);
}

/* 没收到结果时，手机说「没有这一单」能不能信。
 * 点名说的就是这一单（它的账是先存盘再下单的），或者它刚查完，才算数；
 * 光说「没有单」可能只是 App 刚启动还没想起来，信了就会叫出两辆车。 */
static bool trust_none(const ride_t *s, const pn_m_ride_t *q) { return q->act_id[0] || s->heard; }

/* 这一份要不要理 */
static bool wanted(pn_core_t *c, ride_t *s, const pn_m_ride_t *q)
{
    uint8_t st = s->has ? s->r.st : PNE_RIDE_ST_NONE;
    bool same = s->has && !strcmp(q->act_id, s->r.act_id);
    bool known = st >= PNE_RIDE_ST_MATCH && st <= PNE_RIDE_ST_PAY;      /* 已经知道叫到了 */
    if (same && q->at < s->r.at && s->r.at - q->at <= REORDER_S) return false;
    if (q->st == PNE_RIDE_ST_PAY && !same && s->wait == WAIT_ASK) return false;         /* 正在给下一趟估价，手机马上会把上一趟换掉：先让他看到新的价 */
    switch (q->st) {
    case PNE_RIDE_ST_NONE:
        if (q->act_id[0] && !same) return false;                /* 说的是更早的一单：重新估价时，手机会先说一声旧的没有了 */
        if (st == PNE_RIDE_ST_CANCELLED) return false;          /* 手机收掉了，可他还没看到「司机取消了」：等他自己关 */
        if (st == PNE_RIDE_ST_SUBMIT || (st == PNE_RIDE_ST_UNKNOWN && !trust_none(s, q))) { s->gone = true; return false; }
        return true;
    case PNE_RIDE_ST_ESTIMATE:                                  /* 有单在外面时来的估价，是按下之前发的，或者在手机上随手看的 */
        return !pn_ride_going(s) || st == PNE_RIDE_ST_PHONE;
    case PNE_RIDE_ST_UNKNOWN:                                   /* 叫到过的也会：手机查通了好几次，滴滴里都没有这一单了 */
        return !known || same;
    case PNE_RIDE_ST_EXPIRED:                                   /* 「价格过期，没有下」：对正在下的这一单是准话 */
    case PNE_RIDE_ST_SUBMIT: case PNE_RIDE_ST_PHONE:
        return !known;
    case PNE_RIDE_ST_CANCELLED:                                 /* 手上没有单，用不着说取消了 */
        return pn_ride_going(s) || st == PNE_RIDE_ST_CANCELLED;
    default:
        return !(st == PNE_RIDE_ST_CANCELLED && s->cancel_sent && pn_now(c) - s->since < UNDO_RACE_MS);
    }
}

static void take_none(pn_core_t *c, ride_t *s, const pn_m_ride_t *q)
{
    uint8_t st = s->has ? s->r.st : PNE_RIDE_ST_NONE;
    bool asked = s->wait == WAIT_ASK, price = asked || st == PNE_RIDE_ST_ESTIMATE || st == PNE_RIDE_ST_EXPIRED;
    if (st == PNE_RIDE_ST_UNKNOWN) { no_such(c, s, q->err); return; }
    if (!s->has && !asked) return;
    reset(c, s);
    save(c);
    if (price && pn_ov(c) == PN_OV_RIDE && (asked || q->note[0])) {     /* 没估成；或者选了「10 分钟后再提醒」，手机说到时候再来 */
        bool bad = q->err[0] || !q->note[0];
        explain(c, s, bad ? WHY_PRICE : WHY_INFO, q->err[0] ? q->err : q->note[0] ? q->note : "没估出来，去手机上看看");
        pn_fx(c, bad ? PN_HAP_EDGE : PN_HAP_TICK);
    } else close_ov(c);                                         /* 付完了，或者在手机上了结了：没什么可看的 */
}

static void on_est_timer(pn_core_t *c, void *arg) { paint(c); }     /* 屏上的价格放久了，按钮换成「重新估价」 */

static void take_price(pn_core_t *c, ride_t *s, const pn_m_ride_t *q)
{
    bool mine = s->wait == WAIT_ASK || (pn_ride_going(s) && s->r.st != PNE_RIDE_ST_PHONE) || (s->has && !strcmp(q->act_id, s->r.act_id))
                || (q->event_id[0] && !strcmp(q->event_id, s->event_id));
    if (!mine) s->card_id[0] = 0;                               /* 是为另一件事估的，和原来那张卡没关系了 */
    if (!mine || q->event_id[0]) PN_COPY(s->event_id, q->event_id);
    if (s->wait != WAIT_HAND) reset(c, s);                      /* 正让手机打开滴滴时只换数字，不打断它 */
    s->r = *q;
    set_st(c, s, q->st);
    s->asof = asof(c, q->at);
    s->est_at = pn_now(c);
    pn_timer_start(c, &s->t_est, RIDE_EST_VALID_MS, on_est_timer, s);
    if (pn_ov(c) == PN_OV_RIDE) s->guard_at = s->est_at + PN_GUARD_MS;      /* 屏上的数字刚换，这时落下的手指不算确认 */
    if (q->st == PNE_RIDE_ST_EXPIRED) pn_fx(c, PN_HAP_EDGE);
    save(c); paint(c);
}

static void take_trip(pn_core_t *c, ride_t *s, const pn_m_ride_t *q)
{
    uint8_t was = s->has ? s->r.st : PNE_RIDE_ST_NONE, st = q->st;
    bool new_car = was == st && st == PNE_RIDE_ST_CALLED && strcmp(q->plate, s->r.plate);      /* 换了一辆车来接 */
    bool same = was == st && !new_car, word = same && q->note[0] && strcmp(q->note, s->r.note);     /* word：状态没变，手机有话要说（「日程取消了，这辆车还叫着」） */
    bool on = was >= PNE_RIDE_ST_MATCH && was <= PNE_RIDE_ST_PAY;
    int64_t now = pn_now(c), since = s->since;
    if (q->event_id[0]) PN_COPY(s->event_id, q->event_id);
    if (s->wait == WAIT_ASK || s->wait == WAIT_SETUP) wait_end(c, s);
    s->r = *q;
    if (same) { s->since = since; s->old = s->undated = false; } else { set_st(c, s, st); s->why[0] = 0; }
    s->asof = asof(c, q->at);
    s->why_kind = WHY_NO;
    pn_timer_stop(c, &s->t_est);
    if (st == PNE_RIDE_ST_SUBMIT) { s->order = ORDER_SENT; order_alive(c, s); }         /* 手机已经在下了：还没发出去的那次也不用发了 */
    else { s->order = ORDER_NO; s->slow = false; pn_timer_stop(c, &s->t_order); }
    if (st == PNE_RIDE_ST_TRIP || st == PNE_RIDE_ST_PAY || st == PNE_RIDE_ST_UNKNOWN) s->ask_cancel = false;       /* 上了车、查不到这一单了：没得取消，别再问 */
    if ((st == PNE_RIDE_ST_TRIP || st == PNE_RIDE_ST_PAY) && s->wait == WAIT_CANCEL) wait_end(c, s);
    if (st >= PNE_RIDE_ST_MATCH && st <= PNE_RIDE_ST_PAY) placed(c, s);
    poll_arm(c, s);
    if (word) { save(c); notify(c, s, PN_HAP_SOFT); }
    if (!same) {
        save(c);
        switch (st) {
        case PNE_RIDE_ST_MATCH:
            s->match_at = now; s->long_match = false;
            if (was == PNE_RIDE_ST_SUBMIT || was == PNE_RIDE_ST_UNKNOWN) pn_fx(c, PN_HAP_DONE);
            else if (was == PNE_RIDE_ST_CALLED || was == PNE_RIDE_ST_ARRIVED) notify(c, s, PN_HAP_EDGE);       /* 说好要来的车不来了，滴滴在换一辆 */
            break;
        case PNE_RIDE_ST_CALLED:  notify(c, s, PN_HAP_DONE); break;
        case PNE_RIDE_ST_ARRIVED: notify(c, s, PN_HAP_SOFT); break;
        case PNE_RIDE_ST_PAY:     pn_fx(c, PN_HAP_SOFT); break;
        case PNE_RIDE_ST_UNKNOWN: s->checked = true; s->ran = on; notify(c, s, PN_HAP_EDGE); break;      /* 手机自己在查，不用再请 */
        default: break;
        }
    }
    paint(c);
}

static void take_cancelled(pn_core_t *c, ride_t *s, const pn_m_ride_t *q)
{
    uint8_t was = s->r.st;
    if (was == PNE_RIDE_ST_CANCELLED) return;
    s->r = *q;
    /* 自己取消的：在背夹上、在手机上，或者本来就在等手机确认、他说不叫了 */
    if (s->cancel_sent || q->by_me || was == PNE_RIDE_ST_PHONE) { cancelled(c, s, was == PNE_RIDE_ST_PHONE ? "没有叫车" : "叫了车，又取消了"); return; }
    wait_end(c, s);
    pn_timer_stop(c, &s->t_order);
    s->order = ORDER_NO; s->ask_cancel = s->told = false;
    set_st(c, s, PNE_RIDE_ST_CANCELLED);
    if (s->ours) to_card(c, s, q->note[0] ? q->note : "这一单取消了", false);
    poll_arm(c, s);
    save(c); paint(c);
    notify(c, s, PN_HAP_EDGE);
}

static const char *bad_field(const cJSON *raw, pn_m_ride_t *q)
{
    /* 不认识的状态会被解成第一个值「没有单」，把好好的一单抹掉，所以拿原文再对一遍 */
    if (!pn_enum_known(PN_EN_RIDE_ST, pn_js(raw, "st", ""))) return "st";
    if (!pn_id_ok(q->act_id) && (q->st != PNE_RIDE_ST_NONE || q->act_id[0])) return "act_id";
    if (q->event_id[0] && !pn_id_ok(q->event_id)) return "event_id";
    if (q->at < 0 || q->at > PN_LATEST_S) return "at";
    int n = 0;
    for (int i = 0; i < q->n_chips; i++) if (q->chips[i].key[0] && q->chips[i].label[0]) q->chips[n++] = q->chips[i];       /* 没名字的画不出来，按了也说不清 */
    q->n_chips = (uint8_t)n;
    return NULL;
}

static int on_put(pn_core_t *c, void *st, pn_rpc_t *r)
{
    ride_t *s = st;
    PN_DEC(r, ride_put, &s->q);
    pn_m_ride_t *q = &s->q.ride;
    r->field = bad_field(cJSON_GetObjectItem(r->req, "ride"), q);
    if (r->field) return PN_E_ARG;
    s->miss = 0;                                                /* 理不理都说明手机上的 App 在跑 */
    if (!wanted(c, s, q)) { PN_LOGI(c, "不理这份状态：手上 %d，来的 %d", s->has ? (int)s->r.st : 0, (int)q->st); paint(c); return PN_OK; }
    switch (q->st) {
    case PNE_RIDE_ST_NONE: take_none(c, s, q); break;
    case PNE_RIDE_ST_ESTIMATE: case PNE_RIDE_ST_EXPIRED: take_price(c, s, q); break;
    case PNE_RIDE_ST_CANCELLED: take_cancelled(c, s, q); break;
    default: take_trip(c, s, q); break;
    }
    return PN_OK;
}

/* ==================== 用户按的 ==================== */

static bool can_cancel(ride_scene_t sc) { return sc == SC_MATCH || sc == SC_LONG || sc == SC_CALLED || sc == SC_ARRIVED; }

static void chip(pn_core_t *c, ride_t *s, int i)
{
    ride_scene_t sc = pn_ride_scene(c, s);
    if ((sc != SC_EST && sc != SC_OLD) || i < 0 || i >= s->r.n_chips) { pn_fx(c, PN_HAP_EDGE); return; }
    if (!pn_linked(c)) { say(c, s, "手机没连上，条件改不了"); return; }
    keep_sel(s);
    s->r.chips[i].sel = !s->r.chips[i].sel;                     /* 先翻过来给手指一个反应；没估成再还原 */
    pn_fx(c, PN_HAP_TICK);
    ask(c, s);
}

static void do_cancel(pn_core_t *c, ride_t *s)
{
    if (pn_now(c) < s->guard_at) { pn_fx(c, PN_HAP_EDGE); return; }     /* 正问着，司机刚好接单了：要不要付取消费已经不一样，让他再看一眼 */
    s->ask_cancel = false;
    int no = act(c, s, PNE_RUN_RIDE_CANCEL, true);
    if (no <= 0) { say(c, s, no == PN_E_LINK ? "手机没连上，取消不了。去手机滴滴里取消" : "手机正忙，没有取消。再按一次"); return; }
    s->cancel_sent = true; s->msg[0] = 0;
    save(c);
    pn_fx(c, PN_HAP_TICK);
    wait_start(c, s, WAIT_CANCEL, no);
}

static void drop(pn_core_t *c, ride_t *s) { reset(c, s); save(c); }     /* 只清背夹这边，滴滴里有没有单由手机管 */

static void primary(pn_core_t *c, ride_t *s)                    /* 左键 ／ 白钮 */
{
    ride_scene_t sc = pn_ride_scene(c, s);
    if (pn_now(c) < s->guard_at || sc == SC_ASK || sc == SC_HAND || sc == SC_SUBMIT || sc == SC_CANCELLING) { pn_fx(c, PN_HAP_EDGE); return; }
    if (sc == SC_EST) { confirm(c, s); return; }                /* 手机没连上时它自己振、自己说 */
    if (sc == SC_NONE && s->setup) { setup(c, s); return; }
    pn_fx(c, PN_HAP_TICK);
    switch (sc) {
    case SC_OLD: ask_again(c, s); return;
    case SC_LOST: ask_new(c, s); return;
    case SC_PAY: hand(c, s); return;
    case SC_UNKNOWN: if (pn_linked(c)) { hand(c, s); return; } break;
    case SC_CANCEL_ASK: s->ask_cancel = false; s->msg[0] = 0; paint(c); return;
    case SC_LONG: s->match_at = pn_now(c); s->long_match = false; paint(c); break;
    case SC_CANCELLED: drop(c, s); break;
    case SC_NONE: if (s->why_kind == WHY_PRICE || s->why_kind == WHY_ORDER) { ask_new(c, s); return; } break;
    default: break;
    }
    close_ov(c);
}

static void secondary(pn_core_t *c, ride_t *s)
{
    ride_scene_t sc = pn_ride_scene(c, s);
    if (sc == SC_CANCEL_ASK) { do_cancel(c, s); return; }
    if (sc == SC_HAND || sc == SC_SUBMIT || sc == SC_TRIP || sc == SC_CANCELLING || sc == SC_CANCELLED) { pn_fx(c, PN_HAP_EDGE); return; }      /* 这几种画面没有第二颗钮 */
    pn_fx(c, PN_HAP_TICK);
    if (can_cancel(sc)) { s->ask_cancel = true; s->msg[0] = 0; paint(c); return; }
    if (sc == SC_ASK) ask_off(c, s);
    if (sc == SC_PHONE) act(c, s, PNE_RUN_RIDE_CANCEL, false);  /* 手机也别再等他点「呼叫」了，不然下次连上又会说起这一单。没送到就算了，那时再按一次。
                                                                 * 不带「确认过」：他要是刚在滴滴里点过「呼叫」，这不算同意取消，手机会接着报那辆车 */
    if (sc == SC_PHONE || sc == SC_LOST || sc == SC_NONE) drop(c, s);
    if (pn_ride_going(s) || !pn_put_off(c, s->card_id, PNE_VIA_TOUCH)) close_ov(c);
}

/* ==================== 给别的模块 ==================== */

const pn_m_ride_t *pn_ride(pn_core_t *c) { const ride_t *s = S(c); return pn_ride_going(s) ? &s->r : NULL; }

int pn_ride_chips(pn_core_t *c, char out[PN_MAX_CHIPS][PN_S_SHORT])
{
    const ride_t *s = S(c);
    if (!s->has || !s->r.n_chips) return -1;
    int n = 0;
    for (int i = 0; i < s->r.n_chips; i++) if (s->r.chips[i].sel) pn_copy(out[n++], s->r.chips[i].key, PN_S_SHORT);
    return n;
}

pn_serve_ctx_t pn_ride_ctx(pn_core_t *c)
{
    const ride_t *s = S(c);
    return (pn_serve_ctx_t){ .act_id = s->has ? s->r.act_id : "", .card_id = s->card_id, .event_id = s->event_id };
}

static void open_ov(pn_core_t *c, ride_t *s)
{
    s->ask_cancel = false;
    s->guard_at = pn_now(c) + PN_GUARD_MS;                      /* 在卡上连按两下左键，第二下不许变成下单 */
    pn_ov_open(c, PN_OV_RIDE);
    pn_touch_ov(c, PN_OV_RIDE);
}

void pn_ride_back(pn_core_t *c) { open_ov(c, S(c)); }

/* 手上这份估价还能不能直接拿来看：没过期，而且卡上选的条件和估价时的一样 */
static bool usable(pn_core_t *c, const ride_t *s, const char *card_id)
{
    if (pn_ride_scene(c, s) != SC_EST) return false;
    const pn_m_card_t *k = card_id ? pn_card_find(c, card_id) : NULL;
    for (int i = 0; k && i < k->n_chips; i++) {
        bool sel = false;
        for (int j = 0; j < s->r.n_chips; j++) if (!strcmp(s->r.chips[j].key, k->chips[i].key)) sel = s->r.chips[j].sel;
        if (sel != k->chips[i].sel) return false;
    }
    return true;
}

void pn_ride_open(pn_core_t *c, const char *card_id, const char *event_id)
{
    ride_t *s = S(c);
    const char *card = pn_nz(card_id), *event = pn_nz(event_id);
    open_ov(c, s);
    bool same = event ? !strcmp(event, s->event_id) : card ? !strcmp(card, s->card_id) : true;
    if (pn_ride_going(s) && (same || s->r.st != PNE_RIDE_ST_PAY)) return;       /* 同一时间只有一单，先看这一单。只差付款的不挡着下一趟 */
    if (!card && !event && (s->why_kind == WHY_ORDER || pn_ride_scene(c, s) == SC_LOST)) return;    /* 点主页那行进来的：先让他看到出了什么事 */
    if (same && (s->wait || usable(c, s, card))) {
        if (card) PN_COPY(s->card_id, card);
        return;
    }
    if (card || event) { PN_COPY(s->card_id, card); PN_COPY(s->event_id, event); }
    ask_new(c, s);
}

void pn_ride_go(pn_core_t *c, const char *card_id, int64_t seen_at, bool order)
{
    ride_t *s = S(c);
    if (pn_ride_scene(c, s) != SC_EST) {
        if (s->has || s->wait) open_ov(c, s); else pn_ride_open(c, NULL, NULL);
        return;
    }
    bool seen = s->est_at <= seen_at;
    if (!s->card_id[0]) PN_COPY(s->card_id, card_id);
    open_ov(c, s);
    if (!seen) return;
    s->guard_at = 0;
    if (order) confirm(c, s); else { pn_fx(c, PN_HAP_TICK); hand(c, s); }
}

void pn_ride_cancel(pn_core_t *c, int64_t seen_at)
{
    ride_t *s = S(c);
    open_ov(c, s);
    if (!can_cancel(pn_ride_scene(c, s))) return;
    s->ask_cancel = true;
    if (seen_at && s->since <= seen_at) { s->guard_at = 0; do_cancel(c, s); }
}

/* ==================== 通知、按键、存盘 ==================== */

static void minute(pn_core_t *c, ride_t *s)
{
    uint8_t st = s->has ? s->r.st : PNE_RIDE_ST_NONE;
    if (st == PNE_RIDE_ST_NONE && s->why_kind != WHY_ORDER) return;
    int64_t stay = pn_now(c) - s->since, age = pn_ride_age(c, s);       /* 这个状态停了多久；多久没有新消息 */
    if (s->old) { stay = PN_MAX(stay, age); age = stay; }
    bool going = st >= PNE_RIDE_ST_SUBMIT && st <= PNE_RIDE_ST_TRIP;
    if (st == PNE_RIDE_ST_PAY ? stay > KEEP_PAY_MS : going ? age > KEEP_GOING_MS : stay > KEEP_UNSURE_MS) {
        PN_LOGI(c, "状态 %d 太久没有下文，收掉", (int)st);
        drop(c, s); close_ov(c);
        return;
    }
    if (st == PNE_RIDE_ST_MATCH && !s->long_match && pn_now(c) - s->match_at >= LONG_MATCH_MS) { s->long_match = true; notify(c, s, PN_HAP_SOFT); }
    if (pn_ride_going(s)) paint(c);                             /* 「3 分钟前更新」 */
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    ride_t *s = st;
    switch (b->id) {
    case PN_BUS_ACT: on_act(c, s, (int)b->n); break;
    case PN_BUS_TICK_MIN: minute(c, s); break;
    case PN_BUS_SESSION:
        if (b->n) {                                             /* 连上马上问一次，不等下一轮 */
            s->miss = 0;
            if (!s->heard) s->checked = false;                  /* 上次连着时请它查的，没等到结果 */
            if (poll_ms(s)) { poke(c, s); poll_arm(c, s); }
        } else {
            pn_timer_stop(c, &s->t_poll);
            if (s->wait == WAIT_ASK) wait_fail(c, s, "手机断开了，没估出来。连上以后再试");
        }
        paint(c);
        break;
    case PN_BUS_TIME_SET:
        date_it(c, s); paint(c);
        break;
    case PN_BUS_WIPE:
        reset(c, s);
        s->card_id[0] = s->event_id[0] = s->why[0] = 0;
        memset(&s->r, 0, sizeof s->r); memset(&s->q, 0, sizeof s->q);
        PN_BLANK(&pn_model(c)->ride);
        close_ov(c);
        break;
    default: break;
    }
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in)
{
    ride_t *s = st;
    if (in->type == PN_IN_RIDE_OPEN) { pn_ride_open(c, NULL, NULL); return true; }
    if (pn_ov(c) != PN_OV_RIDE) return false;
    if (in->type == PN_IN_SECONDARY) { secondary(c, s); return true; }
    if (in->type == PN_IN_CHIP) { chip(c, s, (int)in->a); return true; }
    return false;
}

static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms)
{
    ride_t *s = st;
    if (g == PN_G_LEFT) { primary(c, s); return true; }
    if (g != PN_G_RIGHT) return false;                          /* AI 键交给说话 */
    if (s->ask_cancel) { s->ask_cancel = false; s->msg[0] = 0; pn_fx(c, PN_HAP_TICK); paint(c); return true; }      /* 退一步 = 不取消 */
    ride_scene_t sc = pn_ride_scene(c, s);
    if (sc == SC_LOST || sc == SC_CANCELLED || sc == SC_NONE) drop(c, s);       /* 看过了 */
    return sc != SC_HAND && !pn_ride_going(s) && pn_put_off(c, s->card_id, PNE_VIA_KEY);            /* 已经叫了的：只是关弹层，单子照走 */
}

static cJSON *enc(pn_core_t *c, void *st)
{
    const ride_t *s = st;
    cJSON *o = cJSON_CreateObject();
    bool keep = pn_ride_going(s) || (s->has && s->r.st == PNE_RIDE_ST_CANCELLED && !s->cancel_sent);       /* 估价不留：重启后那个价早就不准了 */
    if (!o || !keep) return o;
    cJSON *r = pn_m_ride_enc(&s->r);
    if (!r || !cJSON_AddItemToObject(o, "ride", r)) { cJSON_Delete(r); cJSON_Delete(o); return NULL; }
    int64_t e = pn_epoch(c), at = s->undated ? s->old_at : e ? (e - (pn_now(c) - s->asof)) / 1000 : s->r.at;
    if (!cJSON_AddStringToObject(o, "card", s->card_id) || !cJSON_AddStringToObject(o, "event", s->event_id) || !cJSON_AddNumberToObject(o, "asof", (double)at)
        || !cJSON_AddNumberToObject(o, "x", (s->ours ? X_OURS : 0) | (s->told ? X_TOLD : 0) | (s->cancel_sent ? X_CANCEL : 0) | (s->ran ? X_RAN : 0))) { cJSON_Delete(o); return NULL; }
    return o;
}

static int init(pn_core_t *c, void *st)
{
    ride_t *s = st;
    pn_rpc_on(c, PN_OP_RIDE_PUT, on_put, s);
    pn_store_bind(c, DOC, enc, s);
    cJSON *o = pn_store_read(c, DOC);
    const cJSON *r = cJSON_GetObjectItem(o, "ride");
    if (r && !pn_m_ride_dec(r, &s->r) && !bad_field(r, &s->r)) {
        int x = (int)PN_CLAMP(pn_jn(o, "x", 0), 0, 255);
        s->has = s->old = true;
        PN_COPY(s->card_id, pn_js_id(o, "card")); PN_COPY(s->event_id, pn_js_id(o, "event"));
        s->ours = x & X_OURS; s->told = x & X_TOLD; s->cancel_sent = x & X_CANCEL; s->ran = x & X_RAN;
        s->since = s->match_at = pn_now(c);
        s->undated = true; s->old_at = (int64_t)PN_CLAMP(pn_jn(o, "asof", 0), 0, PN_LATEST_S);
        date_it(c, s);
        /* 正在下单时断了电：发没发出去说不准，按可能已经下了处理 */
        if (s->r.st == PNE_RIDE_ST_SUBMIT) { s->r.st = PNE_RIDE_ST_UNKNOWN; pn_store_dirty(c, DOC); }
        if (!pn_ride_going(s) && s->r.st != PNE_RIDE_ST_CANCELLED) s->has = false;
    }
    cJSON_Delete(o);
    return PN_OK;
}

const pn_module_t pn_mod_ride = {
    .name = "ride", .state_size = sizeof(ride_t), .ovs = 1u << PN_OV_RIDE,
    .init = init, .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = pn_ride_fill,
};
