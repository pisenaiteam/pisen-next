/*
 * pn_ride_view.c —— 叫车屏上写什么：弹层和主页顶上那一行。不改状态。
 *
 * 文案的规矩：
 *   - 滴滴确认就开始叫，没有预约，所以不写出发时刻，并且明说「不是预约」。
 *   - 没收到结果就说没收到，不猜。状态旧了要写明多旧，不拿三分钟前的「3 分钟后到」糊弄人。
 *   - 滴滴完单后不返回实付金额，待付款时不写钱数。
 */
#define PN_TAG "ride"
#include "pn_ride_i.h"
#include <string.h>

#define STALE_MS  (2 * 60 * 1000)           /* 状态多旧要说出来：30 秒问一次，漏三四次 */
#define ETA_MAX   600                       /* 大于 10 小时的到达时间是坏数据，当没给 */

static ride_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_ride); }

int64_t pn_ride_age(pn_core_t *c, const ride_t *s) { return s->undated ? -1 : pn_now(c) - s->asof; }

bool pn_ride_can_order(const pn_m_ride_t *r) { return r->direct && r->price_text[0]; }

ride_scene_t pn_ride_scene(pn_core_t *c, const ride_t *s)
{
    if (s->wait == WAIT_ASK) return SC_ASK;
    if (s->wait == WAIT_HAND || s->wait == WAIT_SETUP) return SC_HAND;
    if (s->wait == WAIT_CANCEL) return SC_CANCELLING;
    if (!s->has) return SC_NONE;
    if (s->ask_cancel) return SC_CANCEL_ASK;
    switch (s->r.st) {
    case PNE_RIDE_ST_ESTIMATE: case PNE_RIDE_ST_EXPIRED: return pn_now(c) - s->est_at < RIDE_EST_VALID_MS ? SC_EST : SC_OLD;
    case PNE_RIDE_ST_SUBMIT:    return SC_SUBMIT;
    case PNE_RIDE_ST_MATCH:     return s->long_match ? SC_LONG : SC_MATCH;
    case PNE_RIDE_ST_CALLED:    return SC_CALLED;
    case PNE_RIDE_ST_ARRIVED:   return SC_ARRIVED;
    case PNE_RIDE_ST_TRIP:      return SC_TRIP;
    case PNE_RIDE_ST_PAY:       return SC_PAY;
    case PNE_RIDE_ST_CANCELLED: return s->cancel_sent ? SC_CANCELLED : SC_LOST;
    case PNE_RIDE_ST_PHONE:     return SC_PHONE;
    default:                    return SC_UNKNOWN;
    }
}

/* 几段话用「 · 」连起来，空的跳过 */
static void join2(char *out, size_t cap, const char *a, const char *b) { pn_fmt(out, cap, "%s%s%s", a, *a && *b ? " · " : "", b); }

void pn_ride_title(const pn_m_ride_t *r, char *out, size_t cap) { join2(out, cap, r->product, r->price_text); }

static bool stale(pn_core_t *c, const ride_t *s) { return s->old || s->miss > RIDE_MISS_MAX || pn_ride_age(c, s) >= STALE_MS; }

static void stale_text(pn_core_t *c, const ride_t *s, char *out, size_t cap)
{
    int64_t min = pn_ride_age(c, s) / 60000;
    char span[PN_S_SHORT];
    if (min < 1) { pn_copy(out, "状态可能不是最新", cap); return; }
    pn_fmt_span(span, sizeof span, (uint32_t)min);
    pn_fmt(out, cap, "%s前更新", span);
}

static const char *eta(const pn_m_ride_t *r, char *big)         /* 数字放 big，返回单位；没有数字返回 NULL */
{
    if (!(r->has & PN_M_RIDE_HAS_ETA_MIN) || r->eta_min > ETA_MAX) return NULL;
    if (!r->eta_min) { pn_copy(big, "马上", PN_S_SHORT); return "就到"; }
    pn_fmt(big, PN_S_SHORT, "%u", (unsigned)r->eta_min);
    return "分钟后到";
}

/* ==================== 弹层 ==================== */

static void btn(pn_btn_vm_t *b, const char *label, bool on, bool danger) { PN_COPY(b->label, label); b->on = on; b->danger = danger; }

static void cell(pn_ride_vm_t *v, const char *k, const char *val)
{
    if (!*val || v->n_cells >= PN_ARRAY_LEN(v->cells)) return;
    PN_COPY(v->cells[v->n_cells].k, k); PN_COPY(v->cells[v->n_cells].v, val);
    v->n_cells++;
}

static void route(pn_ride_vm_t *v, const pn_m_ride_t *r)
{
    char t[PN_S_NAME] = "";
    if (r->route_s) pn_fmt_span(t, sizeof t, (r->route_s + 59) / 60);
    cell(v, "去", r->dest); cell(v, "路上", t); cell(v, "上车点", r->pickup);
}

/* 走到第几步（从 1 数），这一步是什么样 */
static void steps(pn_ride_vm_t *v, int at, uint8_t st)
{
    static const char *const NAME[] = { "确认", "下单", "匹配", "已接单" };
    v->steps.n = PN_ARRAY_LEN(NAME);
    for (int i = 0; i < (int)PN_ARRAY_LEN(NAME); i++) {
        PN_COPY(v->steps.s[i].label, NAME[i]);
        v->steps.s[i].st = i + 1 < at ? PN_STEP_DONE : i + 1 == at ? st : PN_STEP_TODO;
    }
}

static void fill_price(pn_core_t *c, const ride_t *s, pn_ride_vm_t *v, ride_scene_t sc)
{
    const pn_m_ride_t *r = &s->r;
    bool changed = r->st == PNE_RIDE_ST_EXPIRED, can = pn_ride_can_order(r), asking = sc == SC_ASK;
    char price[PN_S_HEAD];
    pn_ride_title(r, price, sizeof price);
    PN_COPY(v->kicker, "叫车 · 滴滴估价");
    PN_COPY(v->title, price[0] ? price : "没有给出价钱");
    route(v, r);
    v->n_chips = r->n_chips;
    for (int i = 0; i < r->n_chips; i++) { PN_COPY(v->chips[i].label, r->chips[i].label); v->chips[i].sel = r->chips[i].sel; }
    steps(v, 1, PN_STEP_NOW);
    btn(&v->no, "先不叫", true, false);
    if (asking) {
        PN_COPY(v->body, "正在重新估价，等新价格出来再确认。");
        btn(&v->yes, can ? "确认叫车" : "去手机滴滴确认", false, false);
        return;
    }
    if (sc == SC_OLD) {
        v->tone = PN_TONE_WARN;
        PN_COPY(v->kicker, "这个价放太久了");
        PN_COPY(v->body, "估价只管几分钟，重新估一次再叫。");
        btn(&v->yes, "重新估价", pn_linked(c), false);
        return;
    }
    btn(&v->yes, !can ? "去手机滴滴确认" : changed ? "按新价格叫车" : "确认叫车", pn_linked(c), false);
    if (changed) {
        v->tone = PN_TONE_WARN;
        PN_COPY(v->kicker, "价格变了");
        PN_COPY(v->title, "刚才的估价过期了");
        PN_FMT(v->body, "我重新估了一次：%s%s%s。", price[0] ? price : "没有给出价钱", r->note[0] ? "，" : "", r->note);
        PN_COPY(v->hint, "要你再确认一次，不会按旧价格下单");
    } else {
        PN_FMT(v->body, "%s%s%s", r->note, r->note[0] ? "。" : "", can ? "确认后马上开始叫车，不是预约。" : "");
        PN_COPY(v->hint, "确认前不会下单、不会产生费用 · 估价几分钟内有效");
    }
    if (!can) PN_COPY(v->hint, "这台还不能直接下单，交给手机完成");
}

static void fill_car(pn_core_t *c, const ride_t *s, pn_ride_vm_t *v, ride_scene_t sc)
{
    const pn_m_ride_t *r = &s->r;
    v->tone = PN_TONE_OK;
    join2(v->car, sizeof v->car, r->car, r->plate);
    btn(&v->yes, "好", true, false);
    if (sc == SC_TRIP) {
        PN_COPY(v->kicker, "行程中");
        PN_FMT(v->title, "%s%s", r->dest[0] ? "去" : "在路上", r->dest);
        PN_COPY(v->body, r->note);
        return;
    }
    btn(&v->no, "取消行程", true, true);
    PN_COPY(v->body, r->note);                                  /* 「日程取消了，这辆车还叫着。不坐了记得取消」 */
    PN_COPY(v->hint, "上车前能取消；上车后就不能在背夹上取消了");
    if (sc == SC_ARRIVED) {
        PN_COPY(v->kicker, "司机到了");
        PN_COPY(v->title, r->pickup[0] ? r->pickup : "在上车点等你");
        return;
    }
    if (!r->note[0] && r->pickup[0]) PN_FMT(v->body, "上车点：%s", r->pickup);
    const char *unit = stale(c, s) ? NULL : eta(r, v->big);     /* 旧了就不写还有几分钟，那个数已经不对 */
    PN_COPY(v->kicker, "司机已接单");
    if (unit) PN_COPY(v->big_unit, unit); else PN_COPY(v->title, "司机在路上");
    steps(v, 5, PN_STEP_DONE);
}

static void fill_why(const ride_t *s, pn_ride_vm_t *v)
{
    PN_COPY(v->kicker, "叫车");
    PN_COPY(v->body, s->why);
    if (s->why_kind == WHY_PRICE || s->why_kind == WHY_ORDER) {
        v->tone = PN_TONE_WARN;
        PN_COPY(v->title, s->why_kind == WHY_PRICE ? "没估出来" : "没有叫成");
        btn(&v->yes, s->setup ? "去手机上填" : s->why_kind == WHY_PRICE ? "再试一次" : "重新估价", true, false);
        btn(&v->no, "先不叫", true, false);
    } else {
        PN_COPY(v->title, s->why_kind ? "先不叫" : "现在没有叫车");
        btn(&v->yes, "好", true, false);
    }
}

void pn_ride_fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov)
{
    const ride_t *s = st; const pn_m_ride_t *r = &s->r;
    if (ov != PN_OV_RIDE) return;
    pn_ride_vm_t *v = &m->ride;
    PN_BLANK(v);
    v->tone = PN_TONE_T2;
    v->st = s->has ? s->r.st : PNE_RIDE_ST_NONE;
    v->ask_cancel = s->ask_cancel;
    PN_COPY(v->kicker, "叫车 · 滴滴");

    ride_scene_t sc = pn_ride_scene(c, s);
    switch (sc) {
    case SC_NONE: fill_why(s, v); break;
    case SC_ASK:
        if (s->has) { fill_price(c, s, v, sc); break; }
        PN_COPY(v->kicker, "叫车 · 滴滴估价");
        PN_COPY(v->title, "正在估价");
        PN_COPY(v->body, "手机在问滴滴要多少钱、路上多久。");
        PN_COPY(v->hint, "确认前不会下单、不会产生费用");
        btn(&v->yes, "确认叫车", false, false);
        btn(&v->no, "先不叫", true, false);
        break;
    case SC_EST: case SC_OLD: fill_price(c, s, v, sc); break;
    case SC_HAND:
        PN_COPY(v->title, s->wait == WAIT_SETUP ? "正在手机上打开" : "正在手机上打开滴滴");
        btn(&v->yes, "正在打开", false, false);
        break;
    case SC_SUBMIT:
        PN_COPY(v->title, "正在下单");
        PN_COPY(v->body, s->slow ? "还在等滴滴回话。别重复下单，我只发了这一次。" : "正在发给滴滴。");
        steps(v, 2, PN_STEP_NOW);
        btn(&v->yes, "正在下单", false, false);
        break;
    case SC_MATCH:
        PN_COPY(v->title, "正在找司机");
        PN_COPY(v->body, r->note[0] ? r->note : "有司机接单我马上告诉你。");
        steps(v, 3, PN_STEP_NOW);
        btn(&v->yes, "回主页等", true, false);
        btn(&v->no, "取消", true, true);
        break;
    case SC_LONG:
        v->tone = PN_TONE_WARN;
        PN_COPY(v->title, "还没找到司机");
        PN_COPY(v->body, "继续等，还是取消？");
        steps(v, 3, PN_STEP_WARN);
        btn(&v->yes, "继续等", true, false);
        btn(&v->no, "取消", true, true);
        break;
    case SC_CALLED: case SC_ARRIVED: case SC_TRIP: fill_car(c, s, v, sc); break;
    case SC_PAY:
        v->tone = PN_TONE_WARN;
        PN_COPY(v->kicker, "到了 · 待付款");
        PN_COPY(v->title, "去滴滴付款");
        PN_COPY(v->body, "付款不经过背夹，在滴滴 App 里付。");
        btn(&v->yes, "在手机打开滴滴", pn_linked(c), false);
        btn(&v->no, "稍后", true, false);
        break;
    case SC_CANCEL_ASK: {
        bool taken = r->st == PNE_RIDE_ST_CALLED || r->st == PNE_RIDE_ST_ARRIVED;
        v->tone = PN_TONE_WARN;
        PN_COPY(v->kicker, r->st == PNE_RIDE_ST_ARRIVED ? "司机已经到了" : taken ? "司机已经接单" : "还没有司机接单");
        if (!taken) PN_COPY(v->title, "要取消叫车吗");
        else if (r->cancel_fee[0]) PN_FMT(v->title, "现在取消，%s", r->cancel_fee);
        else PN_COPY(v->title, "现在取消可能要付取消费");
        PN_COPY(v->body, taken ? "费用按滴滴的规则算，背夹上看不到具体金额。取消后这辆车就走了。" : "取消后要用车得重新估价。");
        btn(&v->yes, "不取消", true, false);
        btn(&v->no, "还是取消", true, true);
        break;
    }
    case SC_CANCELLING:
        PN_COPY(v->title, "正在取消");
        PN_COPY(v->body, "等滴滴回话。");
        btn(&v->yes, "正在取消", false, false);
        break;
    case SC_CANCELLED:
        PN_COPY(v->title, "已取消");
        PN_COPY(v->body, r->note);
        btn(&v->yes, "好", true, false);
        break;
    case SC_LOST:
        v->tone = PN_TONE_WARN;
        PN_COPY(v->title, r->note[0] ? r->note : "这一单取消了");
        PN_COPY(v->body, "没有替你再叫。再叫一次吗？先看新的估价。");
        btn(&v->yes, "重新估价", pn_linked(c), false);
        btn(&v->no, "不叫了", true, false);
        break;
    case SC_UNKNOWN:
        v->tone = PN_TONE_WARN;
        if (s->ran) {
            PN_COPY(v->title, "滴滴里查不到这一单了");
            PN_COPY(v->body, "可能已经取消了，也可能坐完了。先去手机滴滴看看，别急着再叫。");
        } else {
            PN_COPY(v->kicker, "叫车结果没确认");
            PN_COPY(v->title, "下单超时了");
            PN_COPY(v->body, "没收到结果，别重复下单，先去手机看看。我没有再叫一次，免得叫出两辆车。");
            steps(v, 2, PN_STEP_WARN);
        }
        if (pn_linked(c)) { btn(&v->yes, "去滴滴 App 看看", true, false); btn(&v->no, "好", true, false); }
        else btn(&v->yes, "好", true, false);
        break;
    case SC_PHONE:
        v->tone = PN_TONE_WARN;
        PN_COPY(v->kicker, "等你在手机上确认");
        PN_COPY(v->title, s->tap ? "去手机上点一下通知" : "已在手机上打开滴滴");
        PN_COPY(v->body, s->why[0] ? s->why : "在滴滴里点「呼叫」才会叫车。");     /* 目的地填没填上只有手机知道 */
        steps(v, 2, PN_STEP_NOW);
        btn(&v->yes, "好", true, false);
        btn(&v->no, "不叫了", true, false);
        break;
    }

    if (s->msg[0]) PN_COPY(v->hint, s->msg);
    else if (pn_ride_going(s) && sc != SC_SUBMIT) {
        if (!pn_linked(c)) PN_COPY(v->hint, "手机没连上，状态可能不是最新");
        else if (s->miss > RIDE_MISS_MAX) PN_COPY(v->hint, "手机 App 没在运行，打开一次就能更新");
        else if (sc != SC_PHONE && sc != SC_PAY && sc != SC_UNKNOWN && stale(c, s)) stale_text(c, s, v->hint, sizeof v->hint);
    } else if (!pn_linked(c) && (sc == SC_EST || sc == SC_OLD || sc == SC_LOST)) PN_COPY(v->hint, "手机没连上，连上以后才能叫车");
}

/* ==================== 主页顶上那一行 ==================== */

bool pn_ride_line(pn_core_t *c, char *head, size_t hcap, char *text, size_t tcap, uint8_t *tone)
{
    const ride_t *s = S(c); const pn_m_ride_t *r = &s->r;
    const char *h = NULL, *t = "点开看看";
    char hb[PN_S_HEAD], tb[PN_S_HEAD], big[PN_S_SHORT]; const char *unit;
    bool old = s->has && pn_ride_going(s) && (stale(c, s) || !pn_linked(c));
    *tone = PN_TONE_OK;
    if (!s->has) {                                              /* 没叫成，而那一下没能弹出来：不说的话他以为车在路上 */
        if (s->why_kind != WHY_ORDER) return false;
        h = "没有叫成"; *tone = PN_TONE_WARN;
    } else switch (r->st) {
        case PNE_RIDE_ST_SUBMIT: h = "正在下单"; t = "滴滴回话之前别重复叫"; break;
        case PNE_RIDE_ST_MATCH:
            h = s->long_match ? "还没找到司机" : "正在叫车"; t = s->long_match ? "点开决定等还是取消" : "等司机接单";
            if (s->long_match) *tone = PN_TONE_WARN;
            break;
        case PNE_RIDE_ST_CALLED:
            h = "司机已接单"; t = r->plate[0] ? r->plate : "在来的路上";
            if (!old && (unit = eta(r, big)) != NULL) { if (r->eta_min) PN_FMT(hb, "车还有 %s 分钟到", big); else PN_COPY(hb, "车马上就到"); h = hb; }
            break;
        case PNE_RIDE_ST_ARRIVED: h = "司机到了"; join2(tb, sizeof tb, r->pickup, r->plate); t = tb; break;
        case PNE_RIDE_ST_TRIP: h = "行程中"; PN_FMT(tb, "%s%s", r->dest[0] ? "去" : "在路上", r->dest); t = tb; break;
        case PNE_RIDE_ST_PAY: h = "到了 · 待付款"; t = "在滴滴 App 里付"; *tone = PN_TONE_WARN; break;
        case PNE_RIDE_ST_UNKNOWN: h = s->ran ? "查不到这辆车了" : "叫车没确认"; t = "去手机滴滴看看，别重复叫"; *tone = PN_TONE_WARN; break;
        case PNE_RIDE_ST_PHONE: h = "等你确认叫车"; t = "在手机滴滴里点「呼叫」"; *tone = PN_TONE_WARN; break;
        case PNE_RIDE_ST_CANCELLED:
            if (s->cancel_sent) return false;
            h = r->note[0] ? r->note : "这一单取消了"; *tone = PN_TONE_WARN;
            break;
        default: return false;
    }
    pn_copy(head, h, hcap);
    if (old && (r->st == PNE_RIDE_ST_MATCH || r->st == PNE_RIDE_ST_CALLED || r->st == PNE_RIDE_ST_ARRIVED)) {
        char w[PN_S_HEAD];
        stale_text(c, s, w, sizeof w);
        pn_fmt(text, tcap, "%s · %s", t, w);
    } else pn_copy(text, t, tcap);
    return true;
}
