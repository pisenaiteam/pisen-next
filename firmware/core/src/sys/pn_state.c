/*
 * pn_state.c —— 整机状态汇总推给手机、对时、第几次开机、固件版本。
 *
 * 推送的节奏（docs/02a state）：会话刚成立先推一次；有变化时两秒内的多次合成一次；没变化每 10 分钟推一次。
 * 那个 10 分钟不用定时器，借每分钟一次的 TICK：设了定时器，睡着的整机就会为它醒来。
 */
#include "pn_sys_i.h"
#include "pn_diag_gen.h"
#include <string.h>

#define PN_TAG "state"

#define DOC             "state"                         /* st/state.json：时区。重启后要按它显示钟点 */
#define MERGE_MS        2000                            /* 任务书：2 秒合并 */
#define BEAT_MS         (10 * 60000)                    /* docs/02a：每 10 分钟 */
#define BEAT_SLACK_MS   30000                           /* TICK 一分钟一次，差半分钟以内就算到了 */
#define EPOCH_MAX_MS    4102444800000LL                 /* 2100-01-01。手机的钟比这还晚就是坏了 */
#define TZ_LO           (-12 * 60)
#define TZ_HI           (14 * 60)
#define WHY_POWER       1                               /* PN_T_TIME_LOST 的 a */
#define WHY_RADIO       2

/* 手机连上后本来就会先对时，等一会儿还没对才去要；要不到就隔得越来越久，要够次数就算了，下次连上再说 */
static const uint32_t ASK_MS[] = { 3000, 30000, 300000 };

typedef struct {
    uint32_t boot;                                      /* 第几次开机；0 = 还没取 */
    uint8_t  boot_why, ancs, asks, lost;
    uint16_t radio_boots, radio_lost;                   /* 这次开机里无线芯片报到几次、没反应几次 */
    bool     fw_ok, scr;                                /* 版本填过了；上次推的时候屏亮不亮 */
    pn_m_fw_t fw;
    int64_t  pushed_at, set_at;                         /* pn_now；0 = 还没有过 */
    pn_timer_t t_push, t_ask;
} st_t;

static st_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_state); }

/* ==================== 给别人读的 ==================== */

uint32_t pn_boot_id(pn_core_t *c)
{
    st_t *s = S(c);
    if (s->boot) return s->boot;
    const pn_port_t *p = pn_port(c); uint32_t n = 0; size_t len = sizeof n;
    if (p->kv->get(p->ctx, PN_KV_BOOT_N, &n, &len) != PN_OK || len != sizeof n) n = 0;
    s->boot = ++n ? n : 1;                              /* 加到头从 1 再来，0 留给「没有」 */
    int e = p->kv->set(p->ctx, PN_KV_BOOT_N, &s->boot, sizeof s->boot);
    if (e) PN_LOGE(c, "开机序号没存住，下次会和这次一样：%s", pn_err_name(e));
    return s->boot;
}

const pn_m_fw_t *pn_fw(pn_core_t *c)
{
    st_t *s = S(c);
    if (!s->fw_ok) {
        const pn_core_cfg_t *f = pn_cfg(c);
        PN_COPY(s->fw.p4, f->fw_p4); PN_COPY(s->fw.c6, f->fw_c6); PN_COPY(s->fw.res, f->fw_res);
        PN_COPY(s->fw.core, f->fw_p4);                  /* 核心和 P4 的程序是一起编的 */
        s->fw_ok = true;
    }
    return &s->fw;
}

uint8_t pn_ancs_now(pn_core_t *c) { return S(c)->ancs; }

void pn_state_revs(pn_core_t *c, pn_m_revs_t *o)
{
    memset(o, 0, sizeof *o);
    o->cal = pn_cal_rev(c); o->todo = pn_todo_rev(c); o->badge = pn_badge_rev(c);
    o->set = pn_set(c)->rev; o->call = pn_set_call(c)->rev;
}

static bool lit(pn_core_t *c) { return pn_screen(c) >= PN_SCR_DIM; }                    /* 常显不算亮着 */

void pn_state_fill(pn_core_t *c, pn_p_state_t *o)
{
    st_t *s = S(c); int b = pn_batt(c), t = pn_batt_temp(c);
    memset(o, 0, sizeof *o);
    o->boot_id = pn_boot_id(c);
    o->boot_why = s->boot_why;
    o->up_s = (uint32_t)(pn_now(c) / 1000);
    o->batt = (uint8_t)PN_MAX(b, 0);                    /* 没测到时 batt 和 batt_mv 都是 0 */
    o->batt_mv = (uint16_t)pn_batt_mv(c);
    o->ext_power = pn_ext_power(c);
    o->low = pn_batt_low(c);
    if (t) { o->temp = t; o->has |= PN_P_STATE_HAS_TEMP; }
    o->screen = lit(c);
    o->net = *pn_net(c);
    o->fs = *pn_fs(c);
    o->fw = *pn_fw(c);
    if (pn_rec_on(c)) { PN_COPY(o->rec, pn_rec_id(c)); o->has |= PN_P_STATE_HAS_REC; }
    o->ancs = s->ancs == PN_ANCS_READY;
    o->time_ok = pn_epoch(c) != 0;
    pn_state_revs(c, &o->revs);
    o->pending = (uint16_t)PN_MIN(pn_outbox_count(c), UINT16_MAX);
}

/* ==================== 推 ==================== */

static void push(pn_core_t *c, void *arg)
{
    st_t *s = arg;
    pn_p_state_t *o = pn_new(c, sizeof *o);
    int e = o ? PN_OK : PN_E_NOMEM;
    pn_timer_stop(c, &s->t_push);
    if (o) {
        pn_state_fill(c, o);
        s->scr = o->screen;
        e = pn_push(c, pn_p_state_enc(o), PN_P_STATE_FLAGS, NULL, NULL);
        pn_del(c, o);
    }
    if (!e) s->pushed_at = pn_now(c);
    else if (e != PN_E_LINK) pn_timer_start(c, &s->t_push, MERGE_MS, push, s);          /* 队列满：过会儿再来。断了：连上时会推 */
}

void pn_state_dirty(pn_core_t *c)
{
    st_t *s = S(c);
    if (pn_linked(c) && !pn_wiping(c) && !s->t_push.on) pn_timer_start(c, &s->t_push, MERGE_MS, push, s);      /* 清到一半的样子不用给人看 */
}

/* ==================== 对时 ==================== */

static void ask(pn_core_t *c, void *arg)
{
    st_t *s = arg;
    pn_p_time_req_t o = { 0 };
    PN_COPY(o.why, s->lost == WHY_RADIO ? "radio" : "power");
    pn_push(c, pn_p_time_req_enc(&o), PN_P_TIME_REQ_FLAGS, NULL, NULL);
    if (++s->asks < PN_ARRAY_LEN(ASK_MS)) pn_timer_start(c, &s->t_ask, ASK_MS[s->asks], ask, s);
}

static void ask_begin(pn_core_t *c, st_t *s)
{
    pn_timer_stop(c, &s->t_ask);
    s->asks = 0;
    if (pn_linked(c) && !pn_epoch(c)) pn_timer_start(c, &s->t_ask, ASK_MS[0], ask, s);
}

static int op_time_set(pn_core_t *c, void *st, pn_rpc_t *r)
{
    st_t *s = st; pn_q_time_set_t q;
    PN_DEC(r, time_set, &q);
    if (q.epoch_ms < PN_EPOCH_MIN * 1000 || q.epoch_ms > EPOCH_MAX_MS) { r->field = "epoch_ms"; return PN_E_ARG; }
    if (q.tz_min < TZ_LO || q.tz_min > TZ_HI) { r->field = "tz_min"; return PN_E_ARG; }
    const pn_port_t *p = pn_port(c); int64_t old = pn_epoch(c), now = pn_now(c);
    int e = p->radio->time_set(p->ctx, q.epoch_ms);
    if (e) { PN_LOGE(c, "对时没成：%s", pn_err_name(e)); return e; }
    int64_t moved = old ? PN_CLAMP(q.epoch_ms - old, INT32_MIN, INT32_MAX) : 0;
    pn_trace(c, PN_T_TIME_SET, true, (int32_t)moved, s->set_at ? (int32_t)((now - s->set_at) / 1000) : 0);
    s->set_at = now;
    if (q.tz_min != pn_tz(c)) { pn_tz_set(c, q.tz_min); pn_store_dirty(c, DOC); }
    pn_bus(c, PN_BUS_TIME_SET, 0, NULL);                /* 平台只在它自己改了钟的时候报 PN_EV_TIME，这次是我们改的，得自己说 */
    return PN_OK;
}

static int op_state_get(pn_core_t *c, void *st, pn_rpc_t *r)
{
    pn_p_state_t *o = pn_new(c, sizeof *o);
    if (!o) return PN_E_NOMEM;
    pn_state_fill(c, o);
    r->rsp = pn_p_state_enc(o);
    pn_del(c, o);
    cJSON_DeleteItemFromObjectCaseSensitive(r->rsp, "type");                            /* 这是应答，不是推送 */
    return PN_OK;
}

/* ==================== 模块 ==================== */

static cJSON *enc(pn_core_t *c, void *st) { cJSON *o = cJSON_CreateObject(); cJSON_AddNumberToObject(o, "tz", pn_tz(c)); return o; }

static int init(pn_core_t *c, void *st)
{
    pn_boot_id(c);
    cJSON *j = pn_store_read(c, DOC);
    double tz = pn_jn(j, "tz", pn_tz(c));
    if (tz >= TZ_LO && tz <= TZ_HI) pn_tz_set(c, (int)tz);
    cJSON_Delete(j);
    pn_store_bind(c, DOC, enc, st);
    pn_rpc_on(c, PN_OP_TIME_SET, op_time_set, st);
    pn_rpc_on(c, PN_OP_STATE_GET, op_state_get, st);
    return PN_OK;
}

/* C6 报到。它的钟断过电，P4 这边也没有，才是真丢了：P4 醒着时自己也在走，会把时间补给它 */
static void radio_boot(pn_core_t *c, st_t *s, const pn_ev_t *ev)
{
    pn_fw(c);
    PN_COPY(s->fw.c6, ev->u.radio.fw);
    s->radio_boots++;
    pn_trace(c, PN_T_BOOT_C6, true, (int32_t)PN_MIN(pn_now(c), INT32_MAX), s->radio_boots - 1);
    if (!ev->u.radio.time_valid && !pn_epoch(c)) {
        s->lost = s->radio_boots > 1 ? WHY_RADIO : WHY_POWER;
        pn_trace(c, PN_T_TIME_LOST, true, s->lost, 0);
        ask_begin(c, s);
    }
    pn_state_dirty(c);
}

/* 一次都没报到过 = 没起来，报到过才叫断了。平台自己重建链路（升级、救砖）也会报，那时 ms 很小，看记录的人靠它分 */
static void radio_lost(pn_core_t *c, st_t *s, int32_t ms)
{
    if (s->radio_boots) pn_trace(c, PN_T_C6_LOST, true, ++s->radio_lost, ms);
    else pn_trace(c, PN_T_BOOT_C6, false, PN_E_TIMEOUT, 0);
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    st_t *s = st;
    switch (ev->type) {
    case PN_EV_BOOT: s->boot_why = (uint8_t)ev->u.boot.why; break;                      /* 两边的枚举数值一样，见 pn_event.h */
    case PN_EV_RADIO_BOOT: radio_boot(c, s, ev); break;
    case PN_EV_RADIO_LOST: radio_lost(c, s, ev->u.n); break;
    case PN_EV_TIME: pn_bus(c, PN_BUS_TIME_SET, 0, NULL); break;
    case PN_EV_ANCS_STATE:
        if (s->ancs != ev->u.n) { s->ancs = (uint8_t)ev->u.n; pn_state_dirty(c); }
        break;
    default: break;
    }
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    st_t *s = st;
    switch (b->id) {
    case PN_BUS_SESSION:
        if (b->n) { push(c, s); ask_begin(c, s); }
        else { pn_timer_stop(c, &s->t_push); pn_timer_stop(c, &s->t_ask); }
        break;
    case PN_BUS_TICK_MIN:
        if (pn_now(c) - s->pushed_at >= BEAT_MS - BEAT_SLACK_MS) pn_state_dirty(c);
        break;
    case PN_BUS_TIME_SET: ask_begin(c, s); pn_state_dirty(c); break;
    case PN_BUS_SCREEN: if (lit(c) != s->scr) pn_state_dirty(c); break;                 /* 调暗又调亮不用说 */
    case PN_BUS_FS: case PN_BUS_REC: case PN_BUS_AGENDA: pn_state_dirty(c); break;      /* 电量、网络、设置由改的人自己标 */
    case PN_BUS_WIPE:
        pn_timer_stop(c, &s->t_push); pn_timer_stop(c, &s->t_ask);
        s->set_at = 0; s->ancs = PN_ANCS_NONE;
        break;
    default: break;
    }
}

const pn_module_t pn_mod_state = { .name = "state", .state_size = sizeof(st_t), .init = init, .on_ev = on_ev, .on_bus = on_bus };
