/*
 * pn_act.c —— 请手机办事，和「入会」的进度弹层。
 *
 * 一件事：推 act_do → 手机确认收到 → 手机说进展（act_put，可能好几次）→ 有结果。三条底线（docs/02 第 6 节、docs/07 第 5 节）：
 *   - 绝不自动重发。不知道办成没有就说不知道，请人去手机上看；再办一次只能是他自己再按一次。
 *   - 手机没说办好了，就不说办好了。打开了会议软件不等于进了会。
 *   - 办事和弹层无关。关掉弹层、换页、熄屏，事情照样在办。
 * 断电重启后，没等到结果的算「不知道」；手机连上以后补报的结果照收。
 */
#include "pn_agenda_i.h"                        /* 只用 ag_show、ag_snooze_at */
#include <string.h>

#define PN_TAG "act"
#define DOC       "act"
#define MAX       12                            /* 同时记着几件。办完的留着给人看，放不下时先丢最旧的 */
#define STALL_MS  15000                         /* 手机确认收到了，却没有下文（docs/02 第 6 节第 4 条） */
#define QUIET_MS  90000                         /* 说过进展，后来又没了下文。手机自己 60 秒就会收场（pn_brain 的 act.dart），这里多留一点 */
#define SAME_MS   60000                         /* 还在办的时候又按了一样的：算同一件，不再发一遍 */
#define CAL_MS    (15 * 60000)                  /* 隔多久催手机拉一次日历（调研 02 第 507 行） */
#define CAL_DARK  2                             /* 屏熄了以后最多再催几次：每催一次都要把整机叫醒。待样机定 */
static const uint8_t CHECK_S[] = { 10, 30, 60 };/* 打开会议软件以后，第几秒去查进会没有（调研 02 §4.2.3） */

#define SILENT "手机没回应，去手机上看看"       /* docs/07 第 5 节 */
#define GONE   "手机断开了，去手机上看看"

typedef struct {
    pn_act_t      a;                            /* a.no = 0：空着 */
    pn_p_act_do_t q;                            /* 发出去的那份：又按了一样的时拿来比 */
    bool          slow, lost;                   /* 久没消息；断线了在等它回来 */
    bool          own;                          /* 现在这个状态是背夹自己判的，手机没这么说 */
    bool          headed;                       /* a.title 是手机给的 */
    bool          kept;                         /* 盘上记着「还没结果」 */
    uint8_t       told;                         /* 哪个状态（+1）已经往对话里写过 */
    uint8_t       step, n_steps; char steps[PN_MAX_STEPS][PN_S_SHORT];
    pn_m_btn_t    yes, no;
    uint8_t       checks;                       /* 查过几次进会没有 */
    pn_timer_t    t, t_check;
} slot_t;

typedef struct {
    slot_t     x[MAX];
    int        no;                              /* 编到几号了 */
    int        join;                            /* 弹层上说的是哪一件 */
    pn_timer_t t_cal; int64_t cal_at; uint8_t cal_left;      /* 催日历：上次什么时候、屏熄着还能催几次 */
    pn_q_act_put_t q;
    pn_p_act_do_t  out;
} act_t;

static const char *const WHAT[PNE_RUN__N] = {
    [PNE_RUN_DING_JOIN] = "入会", [PNE_RUN_DING_ACCEPT] = "回复「参加」", [PNE_RUN_DING_DECLINE] = "回复「不参加」",
    [PNE_RUN_RIDE_ESTIMATE] = "叫车估价", [PNE_RUN_RIDE_ORDER] = "叫车", [PNE_RUN_RIDE_CANCEL] = "取消叫车", [PNE_RUN_RIDE_OPEN] = "打开叫车软件", [PNE_RUN_RIDE_CHECK] = "查订单",
    [PNE_RUN_PRICE_QUERY] = "查机票", [PNE_RUN_PRICE_PICK] = "选方案", [PNE_RUN_NAV] = "导航", [PNE_RUN_CALLBACK] = "回电", [PNE_RUN_OPEN_PHONE] = "发到手机",
    [PNE_RUN_RESUME_DO] = "接着办", [PNE_RUN_RESUME_DROP] = "不办了", [PNE_RUN_REC_RETRY] = "重新整理",
};

static act_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_act); }
static slot_t *by_no(act_t *s, int no) { for (int i = 0; i < MAX; i++) if (no > 0 && s->x[i].a.no == (uint32_t)no) return &s->x[i]; return NULL; }
static slot_t *by_id(act_t *s, const char *id) { for (int i = 0; i < MAX; i++) if (s->x[i].a.no && !strcmp(s->x[i].a.act_id, id)) return &s->x[i]; return NULL; }

static bool busy(const slot_t *x) { return x->a.no && x->a.st <= PNE_ACT_ST_RUNNING; }
static bool good(uint8_t st) { return st == PNE_ACT_ST_HANDED_OFF || st == PNE_ACT_ST_SUBMITTED || st == PNE_ACT_ST_SUCCESS; }
static bool ding(uint8_t run) { return run >= PNE_RUN_DING_JOIN && run <= PNE_RUN_DING_DECLINE; }
static bool ride(uint8_t run) { return run >= PNE_RUN_RIDE_ESTIMATE && run <= PNE_RUN_RIDE_CHECK; }
static bool on_join(uint8_t run) { return run == PNE_RUN_DING_JOIN || run == PNE_RUN_DING_ACCEPT; }      /* 「参加并入会」的 run 是 ding_accept，也有一步步的进度 */
static bool only_reply(const slot_t *x) { for (int i = 0; i < x->q.n_chips; i++) if (!strcmp(x->q.chips[i], "accept_only")) return true; return false; }
/* 卡和对话由这里写的。叫车、比价、没说完的话、重新整理各有各的主人 */
static bool mine(uint8_t run) { return ding(run) || run == PNE_RUN_NAV || run == PNE_RUN_CALLBACK || run == PNE_RUN_OPEN_PHONE; }

const pn_act_t *pn_act_get(pn_core_t *c, int no) { const slot_t *x = by_no(S(c), no); return x ? &x->a : NULL; }

/* 手机没给字时写什么，说法和手机上的一样（act.dart） */
static const char *plain(const pn_act_t *a)
{
    switch (a->st) {
    case PNE_ACT_ST_ACCEPTED:     return a->waiting ? "已交给手机，等它回话" : "手机收到了，正在办";
    case PNE_ACT_ST_RUNNING:      return "手机正在办";
    case PNE_ACT_ST_HANDED_OFF:   return "已在手机上打开";
    case PNE_ACT_ST_SUBMITTED:    return "已经提交，等结果";
    case PNE_ACT_ST_SUCCESS:      return "办好了";
    case PNE_ACT_ST_NEED_PHONE:   return "去手机上点一下";
    case PNE_ACT_ST_NEED_CONFIRM: return "要你再确认一次";
    case PNE_ACT_ST_FAILED:       return "没办成，再按一次试试";
    default:                      return "还不知道办成没有，去手机上看看";
    }
}

/* 一行字说完：办成了说办成什么样，没办成说为什么 */
static void line(const slot_t *x, char *out, size_t cap)
{
    if (good(x->a.st)) pn_copy(out, x->headed ? x->a.title : x->a.text, cap);
    else if (x->headed && x->a.text[0] && !x->own) pn_fmt(out, cap, "%s · %s", x->a.title, x->a.text);
    else pn_copy(out, x->a.text, cap);
}

/* ==================== 有了进展 ==================== */

/* 从推送卡上按的，结果写回那张卡 */
static void to_card(pn_core_t *c, const slot_t *x)
{
    const pn_act_t *a = &x->a; char w[PN_S_HEAD];
    if (!a->card_id[0] || busy(x) || !mine(a->run)) return;
    if (!good(a->st) && pn_card_find(c, a->card_id)) return;                /* 卡还摆着没拍板：没办成就让它接着摆着，写结果等于替他按了「办」 */
    line(x, w, sizeof w);
    pn_card_result(c, a->card_id, w, good(a->st));
}

/* 对话里只补两种话，别的手机自己会写（docs/08 §5.6）：手机没说话、背夹自己判的；手机要他再按一下、而眼前没有地方按的 */
static void to_talk(pn_core_t *c, const act_t *s, slot_t *x)
{
    const pn_act_t *a = &x->a; char w[PN_S_LINE];
    if (busy(x) || !mine(a->run) || x->told == a->st + 1) return;
    if (x->own) {
        if (!ding(a->run) && a->run != PNE_RUN_CALLBACK) return;            /* 只是在手机上打开个页面，没开成不用留一句话 */
        const pn_m_event_t *e = pn_cal_find(c, a->ref);
        PN_FMT(w, "%s%s%s：%s", WHAT[a->run], e ? " · " : "", e ? e->title : "", a->text);
        pn_talk_add(c, PNE_TALK_WHO_SYS, NULL, w, NULL);
    } else {
        if (!x->yes.label[0] || (pn_ov(c) == PN_OV_JOIN && s->join == (int)a->no)) return;
        pn_talk_add(c, PNE_TALK_WHO_AI, a->title, a->text, &x->yes);
    }
    x->told = a->st + 1;
}

static void after(pn_core_t *c, act_t *s, slot_t *x)
{
    if (x->kept != busy(x)) { x->kept = busy(x); pn_store_dirty(c, DOC); }
    to_card(c, x);
    to_talk(c, s, x);
    if (s->join == (int)x->a.no) pn_touch_ov(c, PN_OV_JOIN);
    pn_bus(c, PN_BUS_ACT, (int32_t)x->a.no, x->a.act_id);
}

/* 没等到手机的话，背夹自己判的。waiting 不动：别的模块靠它分清「手机说没办成」和「手机没说话」 */
static void judge(pn_core_t *c, slot_t *x, uint8_t st, const char *text)
{
    pn_timer_stop(c, &x->t);
    x->a.st = st; x->a.at = pn_now(c); x->own = true;
    PN_COPY(x->a.text, text);
    PN_LOGW(c, "动作 %u（%d）没等到手机的话，状态 %d", (unsigned)x->a.no, x->a.run, st);
    after(c, S(c), x);
}

static void on_late(pn_core_t *c, void *arg);
static void watch(pn_core_t *c, slot_t *x, uint32_t ms) { pn_timer_start(c, &x->t, ms, on_late, x); }
static void on_late(pn_core_t *c, void *arg)
{
    slot_t *x = arg;
    if (!busy(x)) return;
    if (x->lost) judge(c, x, PNE_ACT_ST_UNKNOWN, GONE);
    else if (x->a.waiting) judge(c, x, PNE_ACT_ST_UNKNOWN, SILENT);
    else if (x->slow) judge(c, x, PNE_ACT_ST_UNKNOWN, "手机那边没了下文，去手机上看看");
    else { x->slow = true; watch(c, x, QUIET_MS - STALL_MS); pn_touch_ov(c, PN_OV_JOIN); }
}

/* 推送的回音。只说明手机收没收到，不说明办得怎么样 */
static void on_ack(pn_core_t *c, void *arg, int err)
{
    slot_t *x = by_no(S(c), (int)(uintptr_t)arg);
    if (!x || !busy(x) || !x->a.waiting || pn_wiping(c)) return;            /* 手机已经直接说进展了；正在清空（link 先收到清空，会当断线来回） */
    if (err == PN_OK) watch(c, x, STALL_MS);
    else if (err == PN_E_TIMEOUT) judge(c, x, PNE_ACT_ST_FAILED, SILENT);
    else if (err == PN_E_LINK) judge(c, x, PNE_ACT_ST_UNKNOWN, GONE);       /* 说不准它收到没有 */
    else judge(c, x, PNE_ACT_ST_FAILED, "手机那边办不了，去手机上看看");
}

/* ==================== 催手机 ==================== */

static void poke(pn_core_t *c, uint8_t why, const char *act_id)
{
    pn_p_poke_t p = { .has = act_id ? PN_P_POKE_HAS_ACT_ID : 0, .why = why };
    PN_COPY(p.act_id, act_id);
    pn_push(c, pn_p_poke_enc(&p), PN_P_POKE_FLAGS, NULL, NULL);
}

/* 会议软件打开以后进没进会，只有手机查得到。App 多半在后台，到时间叫它一声 */
static void on_check(pn_core_t *c, void *arg)
{
    slot_t *x = arg;
    poke(c, PNE_POKE_WHY_MEETING_CHECK, x->a.act_id);
    if (++x->checks < PN_ARRAY_LEN(CHECK_S)) pn_timer_start(c, &x->t_check, (uint32_t)(CHECK_S[x->checks] - CHECK_S[x->checks - 1]) * 1000, on_check, x);
}

static void on_cal(pn_core_t *c, void *arg);
static void cal_plan(pn_core_t *c, act_t *s)
{
    if (!pn_linked(c) || !s->cal_left) { pn_timer_stop(c, &s->t_cal); return; }
    pn_timer_start(c, &s->t_cal, (uint32_t)PN_CLAMP(s->cal_at + CAL_MS - pn_now(c), 0, CAL_MS), on_cal, s);
}
static void on_cal(pn_core_t *c, void *arg)
{
    act_t *s = arg;
    poke(c, PNE_POKE_WHY_CAL_REFRESH, NULL);
    s->cal_at = pn_now(c);
    if (pn_screen(c) < PN_SCR_DIM) s->cal_left--;
    cal_plan(c, s);
}

/* ==================== 手机说进展 ==================== */

/* 控制符画不出来。换行只有正文里能有，标题、步骤、按钮都是一行字 */
static void tidy(char *t, bool lines) { for (; *t; t++) if ((unsigned char)*t < 0x20 && !(lines && *t == '\n')) *t = ' '; }

static void news(pn_core_t *c, act_t *s, slot_t *x, const pn_q_act_put_t *q)
{
    pn_act_t *a = &x->a; const bool said = !a->waiting && !x->own;          /* 现在这个状态是手机说的 */
    if (said && a->st == PNE_ACT_ST_SUCCESS && q->st != PNE_ACT_ST_SUCCESS) return;                  /* 办好了就是办好了，后到的是旧消息 */
    if (said && q->st <= PNE_ACT_ST_RUNNING && (good(a->st) || a->st == PNE_ACT_ST_FAILED || a->st == PNE_ACT_ST_UNKNOWN)) return;       /* 有结果了又说「正在办」：先后颠倒的 */
    const bool opened = said && good(a->st), moved = q->st != a->st;
    a->waiting = false; a->st = q->st; a->at = pn_now(c);
    x->own = x->slow = x->lost = false;
    if (q->has & PN_Q_ACT_PUT_HAS_STEPS) { x->n_steps = q->n_steps; memcpy(x->steps, q->steps, sizeof x->steps); }
    if (q->has & PN_Q_ACT_PUT_HAS_STEP) x->step = q->step;
    x->headed = q->title[0];
    PN_COPY(a->title, q->title[0] ? q->title : WHAT[a->run]);
    PN_COPY(a->text, q->text[0] ? q->text : plain(a));
    PN_COPY(a->err, q->err);
    x->yes = q->yes; x->no = q->no;
    if (busy(x)) watch(c, x, STALL_MS); else pn_timer_stop(c, &x->t);
    if (on_join(a->run)) {
        if (a->run == PNE_RUN_DING_JOIN && !opened && good(a->st)) pn_trace(c, PN_T_JOIN_SHOW, true, 0, 0);      /* 「一键入会」这条链，手机那边也只记 ding_join */
        if (a->st == PNE_ACT_ST_SUCCESS) pn_timer_stop(c, &x->t_check);
        else if (moved && a->st == PNE_ACT_ST_HANDED_OFF) { x->checks = 0; pn_timer_start(c, &x->t_check, CHECK_S[0] * 1000u, on_check, x); }
    }
    PN_LOGI(c, "动作 %u（%d）状态 %d，第 %d 步", (unsigned)a->no, a->run, a->st, x->step);
    after(c, s, x);
}

static int on_act_put(pn_core_t *c, void *st, pn_rpc_t *r)
{
    act_t *s = st; pn_q_act_put_t *q = &s->q; slot_t *x;
    if (pn_wiping(c) || !pn_bound(c)) { r->err = PN_ERR_NOT_BOUND; return PN_E_STATE; }
    PN_DEC(r, act_put, q);
    if (!pn_id_ok(q->act_id)) { r->field = "act_id"; return PN_E_ARG; }
    if (q->card_id[0] && !pn_id_ok(q->card_id)) { r->field = "card_id"; return PN_E_ARG; }
    tidy(q->title, false); tidy(q->text, true); tidy(q->yes.label, false); tidy(q->no.label, false);
    for (int i = 0; i < q->n_steps; i++) tidy(q->steps[i], false);
    if ((x = by_id(s, q->act_id))) news(c, s, x, q);
    /* 不是背夹上按的：在手机上点的，或者太久以前的。背夹上那张卡办完了就收掉 */
    else if (q->card_id[0] && good(q->st) && mine(q->run)) pn_card_result(c, q->card_id, q->title[0] ? q->title : q->text, true);
    return PN_OK;
}

/* ==================== 请手机办 ==================== */

static void open_join(pn_core_t *c, act_t *s, const slot_t *x) { s->join = (int)x->a.no; pn_ov_open(c, PN_OV_JOIN); }

/* 正在办的同一件：连按两下，或者卡上按了又到日程里按（说的是同一条日程，从哪儿按的就不分了）。和手机上的规则一样（act.dart） */
static slot_t *same(pn_core_t *c, act_t *s, const pn_p_act_do_t *q)
{
    for (int i = 0; i < MAX; i++) {
        slot_t *x = &s->x[i]; const pn_p_act_do_t *o = &x->q;
        if (!busy(x) || pn_now(c) - x->a.at >= SAME_MS || o->run != q->run || o->confirmed != q->confirmed) continue;
        if (strcmp(o->ref, q->ref) || (!q->ref[0] && strcmp(o->card_id, q->card_id))) continue;
        if (!strcmp(o->arg, q->arg) && o->n_chips == q->n_chips && !memcmp(o->chips, q->chips, sizeof q->chips)) return x;
    }
    return NULL;
}

static slot_t *room(pn_core_t *c, act_t *s)
{
    slot_t *old = NULL;
    for (int i = 0; i < MAX; i++) {
        slot_t *x = &s->x[i];
        if (!x->a.no) return x;
        if (busy(x) || (pn_ov(c) == PN_OV_JOIN && s->join == (int)x->a.no)) continue;
        if (!old || x->a.no < old->a.no) old = x;
    }
    if (old) { pn_timer_stop(c, &old->t); pn_timer_stop(c, &old->t_check); memset(old, 0, sizeof *old); }
    return old;
}

/* 现在选中的条件。叫车弹层开着时以弹层上的为准，其余看按的那张卡。有条件但一个没选，也要说清楚是空的 */
static void pick_chips(pn_core_t *c, pn_p_act_do_t *q)
{
    const pn_m_card_t *k = q->card_id[0] ? pn_card_find(c, q->card_id) : NULL; char pick[PN_MAX_CHIPS][PN_S_SHORT];
    const int n = ride(q->run) ? pn_ride_chips(c, pick) : -1;
    if (n >= 0) for (int i = 0; i < PN_MIN(n, PN_MAX_CHIPS); i++) PN_COPY(q->chips[q->n_chips++], pick[i]);
    else for (int i = 0; k && i < k->n_chips; i++) if (k->chips[i].sel) PN_COPY(q->chips[q->n_chips++], k->chips[i].key);
    if (n >= 0 || (k && k->n_chips)) q->has |= PN_P_ACT_DO_HAS_CHIPS;
}

int pn_act_do(pn_core_t *c, uint8_t run, const char *card_id, const char *ref, const char *arg, bool confirmed)
{
    act_t *s = S(c); pn_p_act_do_t *q = &s->out; slot_t *x;
    const bool card = card_id && *card_id, obj = ref && *ref;
    if (run == PNE_RUN_NONE || run >= PNE_RUN__N || (card && !pn_id_ok(card_id)) || (obj && !pn_id_ok(ref))) return PN_E_ARG;
    if (arg && strlen(arg) >= sizeof q->arg) return PN_E_TOOBIG;            /* 截短了就不是那个东西了 */
    if (pn_wiping(c)) return PN_E_STATE;
    if (!pn_linked(c)) return PN_E_LINK;
    memset(q, 0, sizeof *q);
    q->run = run; q->confirmed = confirmed; q->at = pn_epoch(c) / 1000;
    if (card) { PN_COPY(q->card_id, card_id); q->has |= PN_P_ACT_DO_HAS_CARD_ID; }
    if (obj) { PN_COPY(q->ref, ref); q->has |= PN_P_ACT_DO_HAS_REF; }
    if (arg && *arg) { PN_COPY(q->arg, arg); q->has |= PN_P_ACT_DO_HAS_ARG; }
    pick_chips(c, q);
    if (ding(run) && !card && obj) {                                        /* 从日程里按的，手机那张入会卡也还等着：一起了结。编号见 docs/08 第 4 节 */
        char id[PN_S_ID]; const char *d = strchr(ref, '-');
        PN_FMT(id, "cj-%s", d ? d + 1 : ref);
        if (pn_card_find(c, id)) { PN_COPY(q->card_id, id); q->has |= PN_P_ACT_DO_HAS_CARD_ID; }
    }
    if ((x = same(c, s, q))) { if (on_join(run)) open_join(c, s, x); return (int)x->a.no; }
    if (!(x = room(c, s))) return PN_E_AGAIN;

    pn_new_id(c, q->act_id, "ac-");
    const int no = s->no = s->no < INT32_MAX ? s->no + 1 : 1;
    x->q = *q;
    x->a.no = (uint32_t)no; x->a.run = run; x->a.waiting = true; x->a.at = pn_now(c);
    PN_COPY(x->a.act_id, q->act_id); PN_COPY(x->a.card_id, q->card_id); PN_COPY(x->a.ref, q->ref);
    PN_COPY(x->a.title, WHAT[run]); PN_COPY(x->a.text, plain(&x->a));
    const int r = pn_push(c, pn_p_act_do_enc(q), PN_P_ACT_DO_FLAGS, on_ack, (void *)(uintptr_t)no);      /* 格子要先占好：回音可能这里面就来 */
    if (run == PNE_RUN_DING_JOIN) pn_trace(c, PN_T_JOIN_DO, !r, r, 0);
    if (r) { PN_LOGW(c, "动作 %d 没发出去：%s", run, pn_err_name(r)); memset(x, 0, sizeof *x); return r; }
    PN_LOGI(c, "动作 %d（%d）交给手机", no, run);
    x->kept = true; pn_store_dirty(c, DOC);
    if (confirmed && (ding(run) || ride(run))) pn_store_flush(c);           /* 花钱的、对外答应的：马上记下，这时断电重启后也知道有这么一件 */
    if (on_join(run)) open_join(c, s, x);
    return no;
}

int pn_act_run(pn_core_t *c, const pn_m_action_t *a, const char *ref)
{
    const char *own = ref && pn_id_ok(ref) ? ref : NULL, *id = pn_id_ok(a->arg) ? a->arg : own;       /* 写明了对象就用它（跟进里的「叫车」写的是哪条日程），没写就是按钮所在的那一条 */
    const pn_m_event_t *e = pn_cal_find(c, id); char arg[PN_S_NAME];
    const char *ev = e ? e->id : pn_id_ok(a->arg) ? a->arg : NULL;
    switch (a->type) {
    case PNE_ACTION_TYPE_JOIN:
        return ev ? pn_act_do(c, PNE_RUN_DING_JOIN, NULL, ev, NULL, true) : PN_E_NOTFOUND;
    case PNE_ACTION_TYPE_RECORD:
        if (pn_rec_on(c)) { pn_go(c, PN_PG_REC, NULL); return PN_OK; }
        return pn_rec_start(c, e ? e->title : NULL, e ? e->id : NULL, PNE_VIA_TOUCH);
    case PNE_ACTION_TYPE_RIDE:
        if (!pn_linked(c) && !pn_ride(c)) return PN_E_LINK;
        pn_ride_open(c, NULL, ev);
        return PN_OK;
    case PNE_ACTION_TYPE_PRICE:
        pn_price_open(c, NULL, ev);
        return PN_OK;
    case PNE_ACTION_TYPE_NAVIGATE:                                          /* 没写去哪，手机按日程上的地点找 */
        return e && id == a->arg ? pn_act_do(c, PNE_RUN_NAV, NULL, id, NULL, true) : pn_act_do(c, PNE_RUN_NAV, NULL, own, a->arg, true);
    case PNE_ACTION_TYPE_CALLBACK:
        return pn_act_do(c, PNE_RUN_CALLBACK, NULL, own, a->arg, true);
    case PNE_ACTION_TYPE_OPEN_PHONE:
        return pn_act_do(c, PNE_RUN_OPEN_PHONE, NULL, own, a->arg, true);
    case PNE_ACTION_TYPE_BADGE:
        pn_badge_show(c, true);
        return PN_OK;
    case PNE_ACTION_TYPE_OPEN_REC:
        if (!id) return PN_E_NOTFOUND;
        if (pn_lib_find(c, id)) { pn_go(c, PN_PG_RECORD, id); return PN_OK; }
        PN_FMT(arg, "rec:%s", id);                                          /* 背夹上已经清掉了，手机上还有 */
        return pn_act_do(c, PNE_RUN_OPEN_PHONE, NULL, NULL, arg, true);
    case PNE_ACTION_TYPE_OPEN_TODO:
        if (!id) return PN_E_NOTFOUND;
        ag_show(c, id);
        return PN_OK;
    case PNE_ACTION_TYPE_TODO_DONE:  return pn_todo_set_done(c, id, true);
    case PNE_ACTION_TYPE_TODO_LATER: return pn_epoch(c) ? pn_todo_snooze(c, id, ag_snooze_at(pn_epoch(c), pn_tz(c), PN_SNOOZE_1H)) : PN_E_STATE;
    case PNE_ACTION_TYPE_WIFI: pn_go(c, PN_PG_WIFI, NULL); return PN_OK;
    case PNE_ACTION_TYPE_OTA:  pn_go(c, PN_PG_ABOUT, NULL); return PN_OK;
    default: return PN_E_ARG;
    }
}

/* ==================== 入会弹层 ==================== */

/* 手机还没说话时的几步。没答应回复的就没有第一步；用的是哪家的会议软件，只有手机知道 */
static void fill_steps(const slot_t *x, pn_steps_vm_t *o)
{
    static const char *const W[] = { "回复参加", "打开会议软件", "在软件里入会" };
    const uint8_t st = x->a.st; const int from = x->a.run == PNE_RUN_DING_JOIN, n = x->n_steps ? x->n_steps : only_reply(x) ? 1 : 3 - from;
    int at = x->step;
    if (st == PNE_ACT_ST_SUCCESS) at = n; else if (st == PNE_ACT_ST_HANDED_OFF && at < n - 1) at = n - 1;       /* 打开了：只剩他自己点「加入」 */
    o->n = (uint8_t)n;
    for (int i = 0; i < n; i++) {
        PN_COPY(o->s[i].label, x->n_steps ? x->steps[i] : W[from + i]);
        o->s[i].st = i < at ? PN_STEP_DONE : i > at ? PN_STEP_TODO : busy(x) || good(st) ? PN_STEP_NOW : PN_STEP_WARN;
    }
}

static void fill_join(pn_core_t *c, act_t *s, pn_join_vm_t *v)
{
    const slot_t *x = by_no(s, s->join); uint32_t rev = v->rev;
    memset(v, 0, sizeof *v);
    v->rev = rev;                                               /* rev 归框架，清空时要留住 */
    if (!x) return;
    const pn_act_t *a = &x->a; const pn_m_event_t *e = pn_cal_find(c, a->ref); const bool only = only_reply(x), on = busy(x), ok = good(a->st);
    PN_COPY(v->kicker, only ? "回复" : "入会");
    if (e) { char w[8]; pn_fmt_hm(w, sizeof w, e->start * 1000, pn_tz(c)); PN_FMT(v->kicker, "%s · %s %s", only ? "回复" : "入会", w, e->title); }
    fill_steps(x, &v->steps);
    v->tone = on ? PN_TONE_ACCENT : ok ? PN_TONE_OK : PN_TONE_WARN;
    if (on) PN_COPY(v->title, only ? "正在请手机回复「参加」…" : "正在请手机打开会议…");
    else if (ok) PN_COPY(v->title, only ? "已回复「参加」" : a->st == PNE_ACT_ST_SUCCESS ? "已入会" : "会议已在手机上打开");
    else PN_COPY(v->title, a->st == PNE_ACT_ST_UNKNOWN ? "不知道办成没有" : a->st == PNE_ACT_ST_FAILED ? "没办成" : a->st == PNE_ACT_ST_NEED_PHONE ? "去手机上点一下" : "要再确认一次");
    if (x->headed && !x->own) PN_COPY(v->title, a->title);
    PN_COPY(v->body, on && a->waiting ? "手机收到后就开始。" : a->text);
    if (x->lost && on) PN_COPY(v->body, "手机断开了，正在等它连上。");
    if (on) PN_COPY(v->hint, x->slow ? "等久了可以先去手机上看看" : "关掉这张卡也会接着办");
    else if (ok && !only && !pn_rec_on(c)) PN_COPY(v->hint, "想录这场会：按住左键，圆环转满就松手");
    PN_COPY(v->yes.label, !on && x->yes.label[0] ? x->yes.label : "好");
    v->yes.on = !on;                                            /* 在办的时候左键不动作，免得手快把结果点没了。右键照样能关 */
    if (!on && x->yes.label[0]) { PN_COPY(v->no.label, x->no.label[0] ? x->no.label : "先不办"); v->no.on = true; }
}

static void tap(pn_core_t *c, act_t *s, bool second)
{
    slot_t *x = by_no(s, s->join);
    if (x && busy(x)) { pn_fx(c, PN_HAP_EDGE); return; }
    const pn_m_btn_t *b = x ? second ? &x->no : &x->yes : NULL; int r = PN_OK;
    if (b && b->label[0]) {                                     /* 手机给的钮，例如「去手机上填」「回复参加」。他刚按的，算数 */
        const char *ref = pn_id_ok(b->arg) ? b->arg : x->a.ref;
        if (b->has & PN_M_BTN_HAS_DO) r = pn_act_run(c, &b->do_, ref); else if (b->run != PNE_RUN_NONE) r = pn_act_do(c, b->run, x->a.card_id, ref, b->arg, true);
    }
    if (r < 0) { PN_COPY(x->a.text, r == PN_E_LINK ? "手机没连上，连上以后再按一次" : "没办成，再按一次试试"); pn_touch_ov(c, PN_OV_JOIN); pn_fx(c, PN_HAP_EDGE); return; }
    pn_fx(c, PN_HAP_TICK);
    if (pn_ov(c) == PN_OV_JOIN && (!x || s->join == (int)x->a.no)) pn_ov_close(c);       /* 接着办的那件要是也有进度，弹层已经换成它了 */
}

/* ==================== 存盘 ==================== */

/* 只存还没结果的，而且只存编号：重启以后要说的只有「不知道办成没有」 */
static cJSON *enc(pn_core_t *c, void *st)
{
    (void)c;
    const act_t *s = st; cJSON *o = cJSON_CreateObject(), *l = cJSON_AddArrayToObject(o, "items");
    for (int i = 0; i < MAX; i++) {
        const pn_act_t *a = &s->x[i].a;
        if (!busy(&s->x[i])) continue;
        cJSON *j = cJSON_CreateObject();
        cJSON_AddStringToObject(j, "act", a->act_id); cJSON_AddStringToObject(j, "card", a->card_id); cJSON_AddStringToObject(j, "ref", a->ref);
        cJSON_AddNumberToObject(j, "run", a->run);
        cJSON_AddItemToArray(l, j);
    }
    return o;
}

static void load(pn_core_t *c, act_t *s)
{
    cJSON *o = pn_store_read(c, DOC); const cJSON *j;
    cJSON_ArrayForEach(j, cJSON_GetObjectItemCaseSensitive(o, "items")) {
        const char *id = pn_js(j, "act", ""), *card = pn_js(j, "card", ""), *ref = pn_js(j, "ref", ""); const double run = pn_jn(j, "run", 0);
        if (s->no >= MAX || !pn_id_ok(id) || (*card && !pn_id_ok(card)) || (*ref && !pn_id_ok(ref)) || run < 1 || run >= PNE_RUN__N) continue;
        slot_t *x = &s->x[s->no]; pn_act_t *a = &x->a;
        a->no = (uint32_t)++s->no; a->run = (uint8_t)run; a->st = PNE_ACT_ST_UNKNOWN; a->waiting = true; x->own = x->kept = true;
        PN_COPY(a->act_id, id); PN_COPY(a->card_id, card); PN_COPY(a->ref, ref);
        PN_COPY(a->title, WHAT[a->run]); PN_COPY(a->text, "办到一半断电了，去手机上看看");
    }
    cJSON_Delete(o);
}

/* ==================== 模块 ==================== */

static int init(pn_core_t *c, void *st)
{
    act_t *s = st;
    s->cal_at = -CAL_MS;
    pn_rpc_on(c, PN_OP_ACT_PUT, on_act_put, s);
    pn_store_bind(c, DOC, enc, s);
    if (pn_bound(c) && !pn_wiping(c)) load(c, s);
    return PN_OK;
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    act_t *s = st;
    if (ev->type != PN_EV_BOOT) return;
    for (int i = 0; i < MAX; i++) if (s->x[i].a.no) after(c, s, &s->x[i]);        /* 上次没等到结果的，各说一声 */
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    act_t *s = st;
    switch (b->id) {
    case PN_BUS_SESSION:
        for (int i = 0; i < MAX; i++) {
            slot_t *x = &s->x[i];
            if (!b->n) pn_timer_stop(c, &x->t_check);
            if (!busy(x)) continue;
            x->lost = !b->n;                                    /* 断一下很常见：等它回来。连上以后手机会把最后的进展再说一遍 */
            x->slow = false;
            watch(c, x, STALL_MS);
        }
        pn_touch_ov(c, PN_OV_JOIN);
        if (b->n) { s->cal_at = pn_now(c); if (pn_screen(c) >= PN_SCR_DIM) s->cal_left = CAL_DARK; }        /* 刚连上时手机自己会拉一次 */
        cal_plan(c, s);
        break;
    case PN_BUS_SCREEN:
        if (b->n < PN_SCR_DIM) break;
        s->cal_left = CAL_DARK;                                 /* 人在看：隔久了的马上催 */
        cal_plan(c, s);
        break;
    case PN_BUS_REC: pn_touch_ov(c, PN_OV_JOIN); break;         /* 「想录这场会」那句要收起来 */
    case PN_BUS_WIPE:
        for (int i = 0; i < MAX; i++) { pn_timer_stop(c, &s->x[i].t); pn_timer_stop(c, &s->x[i].t_check); }
        pn_timer_stop(c, &s->t_cal);
        memset(s->x, 0, sizeof s->x); memset(&s->q, 0, sizeof s->q); memset(&s->out, 0, sizeof s->out);
        s->join = 0; s->cal_left = 0;
        if (pn_ov(c) == PN_OV_JOIN) pn_ov_close(c);
        AG_BLANK(&pn_model(c)->join);
        break;
    default: break;
    }
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in)
{
    if (pn_ov(c) != PN_OV_JOIN || in->type != PN_IN_SECONDARY) return false;
    tap(c, st, true);
    return true;
}

static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms)
{
    (void)ms;
    if (pn_ov(c) != PN_OV_JOIN || g != PN_G_LEFT) return false;             /* 右键照常关弹层；按住左键照常开录音 */
    tap(c, st, false);
    return true;
}

static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov) { (void)page; if (ov == PN_OV_JOIN) fill_join(c, st, &m->join); }

const pn_module_t pn_mod_act = {
    .name = "act", .state_size = sizeof(act_t), .ovs = 1u << PN_OV_JOIN,
    .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = fill,
};
