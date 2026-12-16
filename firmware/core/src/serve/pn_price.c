/*
 * pn_price.c —— 比机票：请手机去几家平台查，列出来给人选，选中的在手机上打开。
 *
 * 背夹只比、只跳转，不下单、不付钱，屏上每一步都要说清楚这一点。
 * 航班价十来分钟就变：放久了的照样给看，但不能直接选，按下去是重新查。
 * 动作里的编号：price_query 的 ref = 日程编号；price_pick 的 ref = 这份结果的 act_id，arg = 航班编号。
 */
#define PN_TAG "price"
#include "pn_serve_i.h"
#include "pn_diag_gen.h"
#include <string.h>

#define VALID_MS    (10 * 60 * 1000)            /* 价格多久算过期（调研 01 §3.4：航班价 10 分钟就不准） */
#define WAIT_MS     20000                       /* 等手机查完或打开。和 protocol/events.json 里 price.query 的超时一样 */
#define OLDEST_MS   (30LL * 24 * 3600 * 1000)
#define REORDER_S   600                         /* 同一次查询里比手上的早不到十分钟 = 晚到的旧结果；差得更多是手机改了时间 */
#define DOC         "price"

typedef enum { SC_NONE = 0, SC_ASK, SC_LIST, SC_HIDDEN /* 只看直飞，可一个直飞都没有 */, SC_LATE /* 全都赶不上 */, SC_OLD, SC_OPENING, SC_EMPTY, SC_HANDED } scene_t;
typedef enum { WAIT_NO = 0, WAIT_ASK, WAIT_PICK, WAIT_PHONE /* 让手机打开那场日程，自己去看 */ } wait_t;

typedef struct {
    pn_m_price_t p; bool has;
    char     card_id[PN_S_ID], event_id[PN_S_ID];
    int64_t  asof;                              /* 什么时候查的（pn_now 的时基，可能是负数） */
    bool     undated; int64_t old_at;           /* 开机前存下来的 Unix 秒，时间对上以前算不出多旧，一律当过期 */

    uint8_t  wait; int wait_no;
    bool     picked;                            /* 是在背夹上选的：结果要写回卡和对话 */
    bool     tap;                               /* 手机在后台，要先点一下通知才打得开 */
    bool     seen;                              /* 这一份已经在屏上出现过（埋点只记一次） */
    int64_t  guard_at;
    char     why[PN_S_LINE], msg[PN_S_HINT];
    bool     setup;                             /* 没查成是因为手机上还没填好账号：左键带他去填 */
    pn_timer_t t_wait, t_old;
    pn_q_price_put_t q;                         /* 解码用，1 KB 多，不放栈上 */
} price_t;

static price_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_price); }
static void paint(pn_core_t *c) { pn_touch_ov(c, PN_OV_PRICE); }
static void save(pn_core_t *c) { pn_store_dirty(c, DOC); }
static void close_ov(pn_core_t *c) { if (pn_ov(c) == PN_OV_PRICE) pn_ov_close(c); }

/* ==================== 现在是哪种画面，选的是哪个 ==================== */

/* 屏上第 row 行是第几个航班；没有返回 -1 */
static int at_row(const price_t *s, int row)
{
    for (int i = 0; i < s->p.n_items; i++) if ((!s->p.direct_only || s->p.items[i].direct) && row-- == 0) return i;
    return -1;
}

/* 左键选哪个：推荐的，没有就第一个。赶不上的不算 */
static int best(const price_t *s)
{
    int first = -1;
    for (int r = 0, i; (i = at_row(s, r)) >= 0; r++) {
        if (s->p.items[i].late) continue;
        if (s->p.items[i].rec) return i;
        if (first < 0) first = i;
    }
    return first;
}

static scene_t scene(pn_core_t *c, const price_t *s)
{
    if (s->wait == WAIT_ASK) return SC_ASK;
    if (s->wait) return SC_OPENING;
    if (!s->has) return SC_NONE;
    if (s->p.st == PNE_PRICE_ST_HANDED) return SC_HANDED;
    if (!s->p.n_items) return SC_EMPTY;
    if (s->p.st == PNE_PRICE_ST_EXPIRED || s->undated || pn_now(c) - s->asof >= VALID_MS) return SC_OLD;
    return at_row(s, 0) < 0 ? SC_HIDDEN : best(s) < 0 ? SC_LATE : SC_LIST;
}

static void shown(pn_core_t *c, price_t *s)     /* 结果真的摆到人眼前了 */
{
    if (s->seen || !s->has || s->wait == WAIT_ASK || pn_ov(c) != PN_OV_PRICE) return;
    s->seen = true;
    pn_trace(c, PN_T_PRICE_SHOW, true, s->p.n_items, 0);
}

/* ==================== 请手机办事 ==================== */

static void wait_end(pn_core_t *c, price_t *s) { s->wait = WAIT_NO; s->wait_no = 0; pn_timer_stop(c, &s->t_wait); }

static void wait_fail(pn_core_t *c, price_t *s, const char *why)
{
    wait_end(c, s);
    if (s->has || s->setup) PN_COPY(s->msg, why); else PN_COPY(s->why, why);        /* 填账号的那一页没打开：没查成的原因和左键都留着，只在提示行说一声 */
    pn_fx(c, PN_HAP_EDGE);
    paint(c);
}
static void on_wait_timer(pn_core_t *c, void *arg) { wait_fail(c, arg, "手机没回应，去手机上看看"); }

static bool act(pn_core_t *c, price_t *s, wait_t w, uint8_t run, const char *ref, const char *arg)
{
    s->msg[0] = 0;
    if (w == WAIT_ASK) { s->why[0] = 0; s->setup = false; }
    int no = pn_bound(c) ? pn_act_do(c, run, pn_nz(s->card_id), pn_nz(ref), arg, run == PNE_RUN_PRICE_PICK) : PN_E_LINK;
    if (no <= 0) {
        wait_fail(c, s, no != PN_E_LINK ? "手机正忙，过一会儿再按一次" : w == WAIT_ASK ? "手机没连上，现在查不了价。连上以后再试" : "手机没连上，连上以后再按一次");
        return false;
    }
    s->wait = (uint8_t)w; s->wait_no = no;
    pn_timer_start(c, &s->t_wait, WAIT_MS, on_wait_timer, s);
    paint(c);
    return true;
}

static void query(pn_core_t *c, price_t *s) { act(c, s, WAIT_ASK, PNE_RUN_PRICE_QUERY, s->event_id, NULL); }

static void to_phone(pn_core_t *c, price_t *s)
{
    char arg[PN_S_ID + 8] = "";
    if (s->event_id[0]) PN_FMT(arg, "event:%s", s->event_id);
    act(c, s, WAIT_PHONE, PNE_RUN_OPEN_PHONE, s->event_id, arg);
}

static void pick(pn_core_t *c, price_t *s, int i)
{
    const pn_m_flight_t *f = &s->p.items[i];
    if (f->late) { PN_COPY(s->msg, "这一班赶不上。真要选它，去手机上看"); pn_fx(c, PN_HAP_EDGE); paint(c); return; }
    pn_fx(c, PN_HAP_TICK);
    if (!act(c, s, WAIT_PICK, PNE_RUN_PRICE_PICK, s->p.act_id, f->id)) return;
    s->picked = true;
    PN_COPY(s->p.pick, f->id); s->p.has |= PN_M_PRICE_HAS_PICK;
}

static const pn_m_flight_t *chosen(const price_t *s)
{
    for (int i = 0; s->p.pick[0] && i < s->p.n_items; i++) if (!strcmp(s->p.items[i].id, s->p.pick)) return &s->p.items[i];
    return NULL;
}

static void flight_text(const pn_m_flight_t *f, char *out, size_t cap) { pn_fmt(out, cap, "%s%s%s · %s", f->carrier, f->no[0] ? " " : "", f->no, f->price_text); }

/* 手机把那一页打开了（或者等他点通知）。只是打开，没有订 */
static void handed(pn_core_t *c, price_t *s, bool tap)
{
    wait_end(c, s);
    bool tell = s->picked;
    s->picked = false;
    s->tap = tap; s->msg[0] = 0;
    s->p.st = PNE_PRICE_ST_HANDED;
    pn_timer_stop(c, &s->t_old);
    if (tell) pn_fx(c, PN_HAP_DONE);                            /* 在手机上选的、手机又补一句话的，不振 */
    if (tell && s->card_id[0]) {                                /* 对话里那句由手机写，同叫车 */
        const pn_m_flight_t *f = chosen(s);
        char t[PN_S_HEAD];
        PN_FMT(t, "%s%s", tap ? "发到手机上了" : "已在手机上打开", tap || !f ? "" : f->platform);
        pn_card_result(c, s->card_id, t, true);
    }
    save(c); paint(c);
}

static void on_act(pn_core_t *c, price_t *s, int no)
{
    const pn_act_t *a = s->wait_no && no == s->wait_no ? pn_act_get(c, no) : NULL;
    if (!a) return;
    const char *said = a->text[0] && !a->waiting ? a->text : "手机没回应，去手机上看看";
    bool on_phone = a->st == PNE_ACT_ST_HANDED_OFF || a->st == PNE_ACT_ST_NEED_PHONE, tap = a->st == PNE_ACT_ST_NEED_PHONE;
    if (a->st == PNE_ACT_ST_ACCEPTED || a->st == PNE_ACT_ST_RUNNING) {      /* 手机隔十秒报一声「正在办」：它还在说话就接着等 */
        if (!a->waiting) pn_timer_start(c, &s->t_wait, WAIT_MS, on_wait_timer, s);
        return;
    }
    if (a->st == PNE_ACT_ST_FAILED || a->st == PNE_ACT_ST_UNKNOWN || (s->wait == WAIT_ASK && on_phone)) {
        bool ask = s->wait == WAIT_ASK;
        if (!a->waiting) { s->picked = false; s->p.pick[0] = 0; }           /* 手机说没成。一直没回话的先留着：它可能晚一点才说打开了 */
        if (!strcmp(a->err, "stale")) { s->p.st = PNE_PRICE_ST_EXPIRED; save(c); }      /* 手机上已经没有这份结果了：再选多少次都一样，左键换成「重新查一次」 */
        wait_fail(c, s, said);
        if (ask) s->setup = !s->has && pn_need_setup(a);
        return;
    }
    if (s->wait == WAIT_ASK || (!on_phone && a->st != PNE_ACT_ST_SUCCESS)) return;                  /* 查价的结果等 price_put */
    if (s->wait == WAIT_PICK) { handed(c, s, tap); return; }
    wait_end(c, s);
    if (!s->setup) PN_COPY(s->msg, tap ? "去手机上点一下通知" : "已在手机上打开");
    else { s->setup = false; PN_COPY(s->why, tap ? "去手机上点一下通知，填好以后再查一次。" : "已在手机上打开，填好以后再查一次。"); }       /* 填没填好这边不知道，左键换回「再查一次」 */
    pn_fx(c, PN_HAP_DONE);
    paint(c);
}

/* ==================== 手机发来的结果 ==================== */

static void on_old_timer(pn_core_t *c, void *arg) { paint(c); }

static void date_it(pn_core_t *c, price_t *s, int64_t at_s)     /* 手机写的时刻换成本机的时基，到点把「选」换成「重新查」 */
{
    int64_t e = pn_epoch(c), now = pn_now(c);
    s->asof = now - (e && at_s ? PN_CLAMP(e - at_s * 1000, 0, OLDEST_MS) : 0);
    s->undated = false;
    if (now - s->asof < VALID_MS) pn_timer_start(c, &s->t_old, (uint32_t)(s->asof + VALID_MS - now), on_old_timer, s); else pn_timer_stop(c, &s->t_old);
}

static const char *bad_field(const cJSON *raw, pn_m_price_t *p)
{
    if (!pn_enum_known(PN_EN_PRICE_ST, pn_js(raw, "st", ""))) return "st";
    if (!pn_id_ok(p->act_id) && (p->st != PNE_PRICE_ST_NONE || p->act_id[0])) return "act_id";
    if (p->event_id[0] && !pn_id_ok(p->event_id)) return "event_id";
    if (p->at < 0 || p->at > PN_LATEST_S) return "at";
    int n = 0;
    for (int i = 0; i < p->n_items; i++) {                      /* 没编号的选不了，时间离谱的没法看，都不要 */
        const pn_m_flight_t *f = &p->items[i];
        if (pn_id_ok(f->id) && f->dep > 0 && f->dep <= f->arr && f->arr < PN_LATEST_S) p->items[n++] = *f;
    }
    p->n_items = (uint8_t)n;
    return NULL;
}

static void reset(pn_core_t *c, price_t *s)
{
    wait_end(c, s);
    pn_timer_stop(c, &s->t_old);
    s->has = s->picked = s->tap = s->seen = s->undated = s->setup = false;
    s->msg[0] = s->why[0] = 0;
    paint(c);
}
static void drop(pn_core_t *c, price_t *s) { reset(c, s); save(c); }

static int on_put(pn_core_t *c, void *st, pn_rpc_t *r)
{
    price_t *s = st;
    PN_DEC(r, price_put, &s->q);
    pn_m_price_t *p = &s->q.price;
    r->field = bad_field(cJSON_GetObjectItem(r->req, "price"), p);
    if (r->field) return PN_E_ARG;
    bool same = s->has && !strcmp(p->act_id, s->p.act_id), asked = s->wait == WAIT_ASK;
    bool tap = same && s->tap && s->p.st == PNE_PRICE_ST_HANDED;            /* 手机补一句「航班号复制好了」，不等于他已经点过通知 */
    if (same && p->at < s->p.at && s->p.at - p->at <= REORDER_S) return PN_OK;
    if (asked && p->event_id[0] && s->event_id[0] && strcmp(p->event_id, s->event_id)) return PN_OK;       /* 他正等着看的不是这一件 */

    if (p->st == PNE_PRICE_ST_NONE) {
        if (s->has && p->act_id[0] && !same) return PN_OK;
        if (!s->has && !asked) return PN_OK;
        drop(c, s);
        if (asked) { PN_COPY(s->why, p->note[0] ? p->note : "没查到，去手机上看看"); pn_fx(c, PN_HAP_EDGE); } else close_ov(c);
        return PN_OK;
    }
    if (p->st == PNE_PRICE_ST_QUERYING) {                       /* 还在查：接着等 */
        if (!asked) return PN_OK;
        PN_COPY(s->p.title, p->title);
        pn_timer_start(c, &s->t_wait, WAIT_MS, on_wait_timer, s);
        paint(c);
        return PN_OK;
    }
    if (s->wait == WAIT_PICK && same && p->st != PNE_PRICE_ST_HANDED) return PN_OK;      /* 已经选了，正在打开：这时换一份列表只会添乱 */

    if (!asked && p->event_id[0] && strcmp(p->event_id, s->event_id)) s->card_id[0] = 0;     /* 是另一件事的，和原来那张卡没关系 */
    if (p->event_id[0]) PN_COPY(s->event_id, p->event_id);
    if (p->st == PNE_PRICE_ST_HANDED && same && !p->n_items) {  /* 只说「打开了」，航班还是手上这几个 */
        memcpy(p->items, s->p.items, sizeof p->items); p->n_items = s->p.n_items;
        if (!p->title[0]) PN_COPY(p->title, s->p.title);
    }
    if (!pn_id_ok(p->pick)) PN_COPY(p->pick, same ? s->p.pick : "");
    if (same && !(p->has & PN_M_PRICE_HAS_DIRECT_ONLY)) p->direct_only = s->p.direct_only;        /* 用户自己点过「只看直飞」 */
    if (!same) s->picked = false;
    wait_end(c, s);
    s->p = *p; s->has = true;
    s->seen = s->seen && same && !asked; s->tap = false;
    s->msg[0] = s->why[0] = 0;
    date_it(c, s, p->at);
    if (pn_ov(c) == PN_OV_PRICE) s->guard_at = pn_now(c) + PN_GUARD_MS;
    if (p->st == PNE_PRICE_ST_HANDED) handed(c, s, tap);
    shown(c, s);
    save(c); paint(c);
    return PN_OK;
}

/* ==================== 用户按的 ==================== */

static void primary(pn_core_t *c, price_t *s)
{
    scene_t sc = scene(c, s);
    if (pn_now(c) < s->guard_at || sc == SC_ASK || sc == SC_OPENING) { pn_fx(c, PN_HAP_EDGE); return; }
    if (sc == SC_LIST) { pick(c, s, best(s)); return; }
    pn_fx(c, PN_HAP_TICK);
    switch (sc) {
    case SC_OLD: query(c, s); break;
    case SC_EMPTY: case SC_LATE: to_phone(c, s); break;
    case SC_HIDDEN: s->p.direct_only = false; paint(c); break;
    case SC_NONE:
        if (s->setup) act(c, s, WAIT_PHONE, PNE_RUN_OPEN_PHONE, NULL, PN_SETUP_ARG);
        else if (s->why[0]) query(c, s);
        else close_ov(c);
        break;
    default: close_ov(c); break;
    }
}

static void tap_row(pn_core_t *c, price_t *s, int row)
{
    scene_t sc = scene(c, s);
    int i = row < 0 ? -1 : at_row(s, row);
    if (i < 0 || pn_now(c) < s->guard_at || (sc != SC_LIST && sc != SC_LATE && sc != SC_OLD)) { pn_fx(c, PN_HAP_EDGE); return; }
    if (sc == SC_OLD) { pn_fx(c, PN_HAP_TICK); query(c, s); return; }       /* 这个价多半已经变了：先重新查，看清楚再选 */
    pick(c, s, i);
}

/* ==================== 给别的模块 ==================== */

pn_serve_ctx_t pn_price_ctx(pn_core_t *c)
{
    const price_t *s = S(c);
    return (pn_serve_ctx_t){ .act_id = s->has ? s->p.act_id : "", .card_id = s->card_id, .event_id = s->event_id };
}

static void open_ov(pn_core_t *c, price_t *s)
{
    s->guard_at = pn_now(c) + PN_GUARD_MS;                      /* 在卡上连按两下左键，第二下不许变成选中 */
    pn_ov_open(c, PN_OV_PRICE);
    paint(c);
}

void pn_price_back(pn_core_t *c) { open_ov(c, S(c)); }

void pn_price_open(pn_core_t *c, const char *card_id, const char *event_id)
{
    price_t *s = S(c);
    const char *card = pn_nz(card_id), *event = pn_nz(event_id);
    bool same = event ? !strcmp(event, s->event_id) || (s->has && !strcmp(event, s->p.act_id)) : card ? !strcmp(card, s->card_id) : true;
    open_ov(c, s);
    scene_t sc = scene(c, s);
    /* 选过的：从那件事点进来是回看；从总览点进来而价格早过期了，是想再查一次 */
    bool look = sc == SC_HANDED && (card || event || (!s->undated && pn_now(c) - s->asof < VALID_MS));
    if (same && (s->wait || look || sc == SC_LIST || sc == SC_HIDDEN || sc == SC_LATE)) {
        if (card) PN_COPY(s->card_id, card);
        shown(c, s);
        return;
    }
    if (!same) { drop(c, s); PN_COPY(s->card_id, card); PN_COPY(s->event_id, event); }
    query(c, s);
}

/* ==================== 画面 ==================== */

static void steps(pn_price_vm_t *v, int at)
{
    static const char *const NAME[] = { "比价", "选一个", "在手机打开", "出票" };
    v->steps.n = PN_ARRAY_LEN(NAME);
    for (int i = 0; i < (int)PN_ARRAY_LEN(NAME); i++) {
        PN_COPY(v->steps.s[i].label, NAME[i]);
        v->steps.s[i].st = i + 1 < at ? PN_STEP_DONE : i + 1 == at ? PN_STEP_NOW : PN_STEP_TODO;
    }
}

static void yes(pn_price_vm_t *v, const char *label, bool on) { PN_COPY(v->yes.label, label); v->yes.on = on; }

static void fill_rows(pn_core_t *c, const price_t *s, pn_price_vm_t *v)
{
    int tz = pn_tz(c);
    for (int i; v->n < PN_MAX_FLIGHTS && (i = at_row(s, v->n)) >= 0; v->n++) {
        const pn_m_flight_t *f = &s->p.items[i];
        char dep[8], arr[8];
        pn_fmt_hm(dep, sizeof dep, f->dep * 1000, tz); pn_fmt_hm(arr, sizeof arr, f->arr * 1000, tz);
        int days = pn_day(f->arr * 1000, tz) - pn_day(f->dep * 1000, tz);
        PN_FMT(v->rows[v->n].head, "%s%s%s", f->carrier, f->no[0] ? " " : "", f->no);
        PN_FMT(v->rows[v->n].sub, "%s → %s%s%s%s%s%s", dep, days ? "次日 " : "", arr, f->direct ? "" : " · 中转", f->platform[0] ? " · " : "", f->platform, f->late ? " · 赶不上" : "");
        PN_COPY(v->rows[v->n].price, f->price_text);
        v->rows[v->n].rec = f->rec && !f->late; v->rows[v->n].late = f->late;
    }
}

static void fill_list(pn_core_t *c, const price_t *s, pn_price_vm_t *v, scene_t sc)
{
    const pn_m_price_t *p = &s->p;
    char at[8], n[PN_S_SHORT];
    fill_rows(c, s, v);
    pn_fmt_hm(at, sizeof at, p->at * 1000, pn_tz(c));
    PN_FMT(n, "%d 个方案", v->n ? v->n : p->n_items);
    PN_FMT(v->kicker, "%s%s%s · %s 查的", p->title, p->title[0] ? " · " : "", n, at);
    steps(v, sc == SC_OPENING ? 3 : 2);
    int b = best(s);
    const char *why = b >= 0 ? p->items[b].why : "";
    PN_FMT(v->body, "%s%s%s", p->note, p->note[0] && why[0] ? " · " : "", why);
    PN_COPY(v->hint, "左键选推荐的 · 点一行选别的 · 只查询，下单在平台官方页面");
    switch (sc) {
    case SC_OPENING:
        PN_COPY(v->body, "正在手机上打开，稍等一下。");
        yes(v, "正在打开", false);
        break;
    case SC_OLD:
        PN_COPY(v->title, "价格可能变了");
        PN_COPY(v->body, "机票价十来分钟就变，重新查一次再选。");
        PN_COPY(v->hint, "只查询，下单在平台官方页面");
        yes(v, "重新查一次", pn_linked(c));
        break;
    case SC_HIDDEN:
        PN_COPY(v->title, "没有直飞的");
        PN_FMT(v->body, "查到的 %d 个都要中转。", (int)p->n_items);
        PN_COPY(v->hint, "只查询，下单在平台官方页面");
        yes(v, "看全部", true);
        break;
    case SC_LATE:
        PN_COPY(v->title, "这几班都赶不上");
        PN_COPY(v->body, "去手机上看看别的时间。");
        PN_COPY(v->hint, "只查询，下单在平台官方页面");
        yes(v, "去手机看看", pn_linked(c));
        break;
    default:
        yes(v, b >= 0 && p->items[b].rec ? "选推荐的" : "选第一个", pn_linked(c));
        if (b >= 0 && !p->items[b].rec) PN_COPY(v->hint, "左键选第一个赶得上的 · 点一行选别的 · 只查询，不下单");
        break;
    }
}

static void fill_handed(const price_t *s, pn_price_vm_t *v)
{
    const pn_m_flight_t *f = chosen(s);
    const char *where = f ? f->platform : "";
    v->handed = true;
    if (s->tap) PN_COPY(v->kicker, "去手机上点一下通知"); else PN_FMT(v->kicker, "已在手机上打开%s", where);
    if (f) flight_text(f, v->title, sizeof v->title); else PN_COPY(v->title, s->p.title);
    PN_FMT(v->body, "%s%s，价格以那里为准。还没下单。", s->tap ? "点了通知就会打开" : "在手机上打开了", where[0] ? where : "那个平台");
    PN_COPY(v->hint, s->p.note);
    steps(v, 4);
    yes(v, "好", true);
}

static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov)
{
    const price_t *s = st;
    if (ov != PN_OV_PRICE) return;
    pn_price_vm_t *v = &m->price;
    PN_BLANK(v);
    v->direct_only = s->has && s->p.direct_only;
    scene_t sc = scene(c, s);
    v->busy = sc == SC_ASK || sc == SC_OPENING;
    PN_COPY(v->kicker, "比机票");
    switch (sc) {
    case SC_NONE:
        PN_COPY(v->title, s->why[0] ? "没查到" : "还没查过机票");
        PN_COPY(v->body, s->why);
        yes(v, s->setup ? "去手机上填" : s->why[0] ? "再查一次" : "好", true);
        break;
    case SC_ASK:
        PN_COPY(v->title, "正在查机票");
        PN_COPY(v->body, "几家平台一起查，要等几秒。");
        PN_COPY(v->hint, "只查询，下单在平台官方页面");
        steps(v, 1);
        yes(v, "正在查", false);
        break;
    case SC_EMPTY:
        if (s->p.title[0]) PN_COPY(v->kicker, s->p.title);
        PN_COPY(v->title, "没查到合适的航班");
        PN_COPY(v->body, s->p.note[0] ? s->p.note : "几家都没查到，去手机看看。");
        yes(v, "去手机看看", pn_linked(c));
        break;
    case SC_HANDED: fill_handed(s, v); break;
    case SC_OPENING: if (!s->has || !s->p.n_items) { PN_COPY(v->title, "正在手机上打开"); yes(v, "正在打开", false); break; }
        /* fallthrough */
    default: fill_list(c, s, v, sc); break;
    }
    if (s->msg[0]) PN_COPY(v->hint, s->msg);
    else if (!pn_linked(c) && sc != SC_HANDED && sc != SC_NONE) PN_COPY(v->hint, "手机没连上，连上以后才能查、才能选");
}

/* ==================== 通知、按键、存盘 ==================== */

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    price_t *s = st;
    switch (b->id) {
    case PN_BUS_ACT: on_act(c, s, (int)b->n); break;
    case PN_BUS_SESSION:
        if (!b->n && s->wait == WAIT_ASK) wait_fail(c, s, "手机断开了，没查完。连上以后再试");
        paint(c);
        break;
    case PN_BUS_TIME_SET:
        if (s->undated && s->old_at && pn_epoch(c)) { date_it(c, s, s->old_at); paint(c); }
        break;
    case PN_BUS_WIPE:
        reset(c, s);
        s->card_id[0] = s->event_id[0] = 0;
        memset(&s->p, 0, sizeof s->p); memset(&s->q, 0, sizeof s->q);
        PN_BLANK(&pn_model(c)->price);
        close_ov(c);
        break;
    default: break;
    }
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in)
{
    price_t *s = st;
    if (pn_ov(c) != PN_OV_PRICE) return false;
    if (in->type == PN_IN_PRICE_PICK) { tap_row(c, s, (int)in->a); return true; }
    if (in->type == PN_IN_PRICE_DIRECT) {                       /* 只在查到的几个里筛，不重新查（docs/03 D15） */
        if (!s->has || s->wait || !s->p.n_items || s->p.st == PNE_PRICE_ST_HANDED) { pn_fx(c, PN_HAP_EDGE); return true; }
        s->p.direct_only = !s->p.direct_only; s->p.has |= PN_M_PRICE_HAS_DIRECT_ONLY;
        s->msg[0] = 0;
        pn_fx(c, PN_HAP_TICK);
        save(c); paint(c);
        return true;
    }
    return false;
}

static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms)
{
    price_t *s = st;
    if (g == PN_G_LEFT) { primary(c, s); return true; }
    scene_t sc = scene(c, s);
    return g == PN_G_RIGHT && sc != SC_OPENING && sc != SC_HANDED && pn_put_off(c, s->card_id, PNE_VIA_KEY);        /* AI 键交给说话 */
}

static cJSON *enc(pn_core_t *c, void *st)
{
    const price_t *s = st;
    cJSON *o = cJSON_CreateObject();
    if (!o || !s->has || !s->p.n_items) return o;
    cJSON *p = pn_m_price_enc(&s->p);
    if (!p || !cJSON_AddItemToObject(o, "price", p)) { cJSON_Delete(p); cJSON_Delete(o); return NULL; }
    if (!cJSON_AddStringToObject(o, "card", s->card_id) || !cJSON_AddStringToObject(o, "event", s->event_id) || !cJSON_AddBoolToObject(o, "tap", s->tap)) { cJSON_Delete(o); return NULL; }
    return o;
}

static int init(pn_core_t *c, void *st)
{
    price_t *s = st;
    pn_rpc_on(c, PN_OP_PRICE_PUT, on_put, s);
    pn_store_bind(c, DOC, enc, s);
    cJSON *o = pn_store_read(c, DOC);
    const cJSON *p = cJSON_GetObjectItem(o, "price");
    if (p && !pn_m_price_dec(p, &s->p) && !bad_field(p, &s->p) && s->p.n_items) {
        s->has = s->undated = true;
        s->tap = pn_jb(o, "tap", false);
        PN_COPY(s->card_id, pn_js_id(o, "card")); PN_COPY(s->event_id, pn_js_id(o, "event"));
        s->old_at = s->p.at;
        if (pn_epoch(c)) date_it(c, s, s->old_at);
    }
    cJSON_Delete(o);
    return PN_OK;
}

const pn_module_t pn_mod_price = {
    .name = "price", .state_size = sizeof(price_t), .ovs = 1u << PN_OV_PRICE,
    .init = init, .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = fill,
};
