/*
 * pn_core.c —— 运行时：事件队列、定时器、模块调度、画面数据按需刷新。
 * 任何线程都能投事件；其余全部在核心线程里跑。
 */
#include "pn_internal.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define PN_TAG "core"
#define Q_CAP      256          /* 2 的幂 */
#define BUS_CAP    64
#define STEP_LIMIT 400          /* 一次 step 最多处理多少件，防止被洪水占住 */

static const pn_module_t *const MODS[] = {
    &pn_mod_store,                              /* 第一个：别人 init 时就要读小文件 */
    &pn_mod_conn, &pn_mod_session, &pn_mod_rpc, &pn_mod_xfer, &pn_mod_voice, &pn_mod_lan,
    &pn_mod_bind, &pn_mod_wipe,
    &pn_mod_power, &pn_mod_screen, &pn_mod_fx, &pn_mod_keys, &pn_mod_nav, &pn_mod_confirm,
    &pn_mod_settings, &pn_mod_state, &pn_mod_net, &pn_mod_trace, &pn_mod_diag, &pn_mod_ota,
    &pn_mod_fsman, &pn_mod_reclib, &pn_mod_rec, &pn_mod_play,
    &pn_mod_call, &pn_mod_agenda, &pn_mod_card, &pn_mod_act, &pn_mod_ride, &pn_mod_price, &pn_mod_badge, &pn_mod_ai, &pn_mod_home,
};
#define N_MODS PN_ARRAY_LEN(MODS)

typedef struct { atomic_uint_fast32_t seq; pn_ev_t ev; } cell_t;

struct pn_core {
    pn_port_t port;
    pn_core_cfg_t cfg;
    cell_t *q;                                  /* 多写单读的有界队列（Vyukov） */
    atomic_uint_fast32_t q_head;
    uint32_t q_tail;
    pn_bus_t bus[BUS_CAP];
    uint32_t bus_h, bus_t;
    pn_timer_t *timers;
    void *st[N_MODS];
    bool on[N_MODS];
    pn_model_t *m;
    uint64_t dirty_pages;
    uint32_t dirty_ovs;
    bool dirty_sys;
    int tz;
    uint32_t caps;
    int64_t last_min, last_day;
};

/* ==================== 基本 ==================== */

const pn_port_t *pn_port(const pn_core_t *c) { return &c->port; }
const pn_core_cfg_t *pn_cfg(const pn_core_t *c) { return &c->cfg; }
pn_model_t *pn_model(pn_core_t *c) { return c->m; }
const pn_model_t *pn_core_model(const pn_core_t *c) { return c->m; }
int64_t pn_now(pn_core_t *c) { return c->port.now_ms(c->port.ctx); }
int64_t pn_epoch(pn_core_t *c) { bool ok = false; int64_t e = c->port.epoch_ms(c->port.ctx, &ok); return ok && e >= PN_EPOCH_MIN * 1000 ? e : 0; }
int pn_tz(pn_core_t *c) { return c->tz; }
void pn_tz_set(pn_core_t *c, int tz_min) { c->tz = PN_CLAMP(tz_min, -12 * 60, 14 * 60); }
bool pn_has(pn_core_t *c, pn_cap_t cap) { return c->caps >> cap & 1u; }
uint32_t pn_caps(pn_core_t *c) { return c->caps; }
int64_t pn_next_due(pn_core_t *c) { return c->timers ? c->timers->at : INT64_MAX; }
void *pn_new(pn_core_t *c, size_t n) { return c->port.alloc(c->port.ctx, n); }
void pn_del(pn_core_t *c, void *p) { if (p) c->port.free(c->port.ctx, p); }

void pn_log(pn_core_t *c, pn_log_lv_t lv, const char *tag, const char *fmt, ...)
{
    char s[192];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    c->port.log(c->port.ctx, lv, tag, s);
}

void pn_new_id(pn_core_t *c, char out[PN_S_ID], const char *prefix)
{
    uint8_t r[8]; char h[17];
    c->port.crypto->random(c->port.ctx, r, sizeof r);
    pn_hex(h, r, sizeof r);
    pn_fmt(out, PN_S_ID, "%s%s", prefix ? prefix : "", h);
}

const char *pn_err_name(int e)
{
    switch (e) {
    case PN_OK: return "ok";
    case PN_E_AGAIN: return "again";
    case PN_E_ARG: return "arg";
    case PN_E_NOMEM: return "nomem";
    case PN_E_NOTFOUND: return "notfound";
    case PN_E_EXIST: return "exist";
    case PN_E_IO: return "io";
    case PN_E_NOSPACE: return "nospace";
    case PN_E_TIMEOUT: return "timeout";
    case PN_E_CRC: return "crc";
    case PN_E_SIG: return "sig";
    case PN_E_STATE: return "state";
    case PN_E_UNSUPPORTED: return "unsupported";
    case PN_E_TOOBIG: return "toobig";
    case PN_E_CANCELLED: return "cancelled";
    case PN_E_LINK: return "link";
    default: return "internal";
    }
}

/* ==================== 事件队列 ==================== */

int pn_core_post(pn_core_t *c, const pn_ev_t *ev)
{
    uint32_t pos = (uint32_t)atomic_load_explicit(&c->q_head, memory_order_relaxed);
    cell_t *cell;
    for (;;) {
        cell = &c->q[pos & (Q_CAP - 1)];
        int32_t d = (int32_t)((uint32_t)atomic_load_explicit(&cell->seq, memory_order_acquire) - pos);
        if (d == 0) {
            uint_fast32_t want = pos;
            if (atomic_compare_exchange_weak_explicit(&c->q_head, &want, (uint32_t)(pos + 1), memory_order_relaxed, memory_order_relaxed)) break;
            pos = (uint32_t)want;
        } else if (d < 0) {
            return PN_E_AGAIN;
        } else {
            pos = (uint32_t)atomic_load_explicit(&c->q_head, memory_order_relaxed);
        }
    }
    cell->ev = *ev;
    if (!cell->ev.t_ms) cell->ev.t_ms = c->port.now_ms(c->port.ctx);
    atomic_store_explicit(&cell->seq, (uint32_t)(pos + 1), memory_order_release);
    if (c->port.kick) c->port.kick(c->port.ctx);
    return PN_OK;
}

int pn_core_post_intent(pn_core_t *c, pn_intent_type_t type, int32_t a, int32_t b, const char *s)
{
    pn_ev_t ev = { .type = PN_EV_INTENT };
    ev.u.intent.type = type; ev.u.intent.a = a; ev.u.intent.b = b;
    PN_COPY(ev.u.intent.s, s);
    return pn_core_post(c, &ev);
}

static bool q_pop(pn_core_t *c, pn_ev_t *ev)
{
    cell_t *cell = &c->q[c->q_tail & (Q_CAP - 1)];
    if ((uint32_t)atomic_load_explicit(&cell->seq, memory_order_acquire) != c->q_tail + 1) return false;
    *ev = cell->ev;
    atomic_store_explicit(&cell->seq, (uint32_t)(c->q_tail + Q_CAP), memory_order_release);
    c->q_tail++;
    return true;
}

static void ev_free(pn_ev_t *ev)
{
    switch (ev->type) {
    case PN_EV_RX: free(ev->u.rx.data); break;
    case PN_EV_ANCS_ATTR: free(ev->u.attr.data); break;
    case PN_EV_WIFI_SCAN: free(ev->u.scan.aps); break;
    default: break;
    }
}

/* ==================== 内部通知 ==================== */

void pn_bus(pn_core_t *c, pn_bus_id_t id, int32_t n, const char *s)
{
    if (c->bus_h - c->bus_t >= BUS_CAP) { PN_LOGE(c, "内部通知积压，丢了 %d", (int)id); return; }
    pn_bus_t *b = &c->bus[c->bus_h++ % BUS_CAP];
    b->id = id; b->n = n;
    PN_COPY(b->s, s);
}

/* ==================== 定时和派活 ==================== */

void pn_timer_stop(pn_core_t *c, pn_timer_t *t)
{
    if (!t->on) return;
    for (pn_timer_t **p = &c->timers; *p; p = &(*p)->next) if (*p == t) { *p = t->next; break; }
    t->on = false; t->next = NULL;
}

static void timer_add(pn_core_t *c, pn_timer_t *t)
{
    pn_timer_t **p = &c->timers;
    while (*p && (*p)->at <= t->at) p = &(*p)->next;
    t->next = *p; *p = t; t->on = true;
}

void pn_timer_start(pn_core_t *c, pn_timer_t *t, uint32_t ms, pn_timer_fn fn, void *arg)
{
    pn_timer_stop(c, t);
    t->at = pn_now(c) + ms; t->every = 0; t->fn = fn; t->arg = arg;
    timer_add(c, t);
}

void pn_timer_every(pn_core_t *c, pn_timer_t *t, uint32_t ms, pn_timer_fn fn, void *arg)
{
    pn_timer_start(c, t, ms, fn, arg);
    t->every = ms;
}

static bool timers_run(pn_core_t *c)
{
    int64_t now = pn_now(c);
    pn_timer_t *t = c->timers;
    if (!t || t->at > now) return false;
    c->timers = t->next; t->next = NULL; t->on = false;
    if (t->every) {                                     /* 落后太多就不追，从现在重新排 */
        t->at += t->every;
        if (t->at <= now) t->at = now + t->every;
        timer_add(c, t);
    }
    t->fn(c, t->arg);
    return true;
}

int pn_job(pn_core_t *c, pn_lane_t lane, void (*work)(void *), void (*done)(void *), void *arg)
{
    return c->port.submit(c->port.ctx, lane, work, done, arg);
}

/* ==================== 调度 ==================== */

void *pn_state(pn_core_t *c, const pn_module_t *m)
{
    for (size_t i = 0; i < N_MODS; i++) if (MODS[i] == m) return c->st[i];
    return NULL;
}

void pn_touch_page(pn_core_t *c, pn_page_t p) { c->dirty_pages |= 1ULL << p; }
void pn_touch_ov(pn_core_t *c, pn_overlay_t ov) { c->dirty_ovs |= 1u << ov; }
void pn_touch_sys(pn_core_t *c) { c->dirty_sys = true; }

bool pn_dispatch_key(pn_core_t *c, pn_gesture_t g, uint32_t ms)
{
    pn_overlay_t ov = c->m->nav.ov;
    pn_page_t pg = c->m->nav.page;
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 0 && ov == PN_OV_NONE) continue;
        for (size_t i = 0; i < N_MODS; i++) {
            const pn_module_t *m = MODS[i];
            if (!c->on[i] || !m->on_key) continue;
            if (pass == 0 ? !(m->ovs >> ov & 1u) : !(m->pages >> pg & 1ULL)) continue;
            if (m->on_key(c, c->st[i], g, ms)) return true;
        }
        if (pass == 0) return false;                    /* 有弹层时，手势到弹层为止，不漏到下面的页 */
    }
    return false;
}

static void dispatch(pn_core_t *c, pn_ev_t *ev)
{
    if (ev->type == PN_EV_JOB_DONE) {
        if (ev->u.job.done) ev->u.job.done(ev->u.job.arg);
        return;
    }
    if (ev->type == PN_EV_INTENT) {
        for (size_t i = 0; i < N_MODS; i++)
            if (c->on[i] && MODS[i]->on_intent && MODS[i]->on_intent(c, c->st[i], &ev->u.intent)) return;
        return;
    }
    if (ev->type == PN_EV_CAP && ev->u.cap.cap < PN_CAP_COUNT) {
        uint32_t b = 1u << ev->u.cap.cap, old = c->caps;
        c->caps = ev->u.cap.on ? old | b : old & ~b;
        if (c->caps != old) pn_bus(c, PN_BUS_CAP, ev->u.cap.cap, ev->u.cap.on ? "1" : "0");
    }
    for (size_t i = 0; i < N_MODS; i++)
        if (c->on[i] && MODS[i]->on_ev) MODS[i]->on_ev(c, c->st[i], ev);
    ev_free(ev);
}

/* 每一页、每个弹层的 rev 在模型里的位置。所有视图结构的第一个成员都是 rev。 */
typedef struct { uint32_t off; const char *name; } vm_t;
#define VM(f) { offsetof(pn_model_t, f), #f }
static const vm_t PAGE_VM[PN_PG_COUNT] = {
    [PN_PG_ONBOARD] = VM(onboard), [PN_PG_PAIR] = VM(pair), [PN_PG_HOME] = VM(home), [PN_PG_INBOX] = VM(inbox), [PN_PG_INBOX_DONE] = VM(inbox),
    [PN_PG_AGENDA] = VM(agenda), [PN_PG_RECORDS] = VM(records), [PN_PG_RECORD] = VM(record), [PN_PG_MEET] = VM(meet), [PN_PG_REC] = VM(rec),
    [PN_PG_MINUTES] = VM(minutes), [PN_PG_TEXT] = VM(text), [PN_PG_APPS] = VM(list), [PN_PG_SETTINGS] = VM(list), [PN_PG_ACCOUNT] = VM(list),
    [PN_PG_WIFI] = VM(list), [PN_PG_CALL_SET] = VM(list), [PN_PG_STORAGE] = VM(storage), [PN_PG_FILES] = VM(list), [PN_PG_ABOUT] = VM(list),
    [PN_PG_DIAG] = VM(diag), [PN_PG_OTA] = VM(ota), [PN_PG_BADGE] = VM(badge), [PN_PG_SHOWCARD] = VM(showcard), [PN_PG_CALL] = VM(call),
    [PN_PG_AOD] = VM(aod), [PN_PG_NOTICE] = VM(notice),
};
static const vm_t OV_VM[PN_OV_COUNT] = {
    [PN_OV_CARD] = VM(card), [PN_OV_JOIN] = VM(join), [PN_OV_RIDE] = VM(ride), [PN_OV_PRICE] = VM(price), [PN_OV_AI] = VM(ai),
    [PN_OV_CC] = VM(cc), [PN_OV_ACT] = VM(act), [PN_OV_CONFIRM] = VM(confirm), [PN_OV_REJECT] = VM(confirm),
};

static void refresh(pn_core_t *c)
{
    pn_page_t pg = c->m->nav.page;
    pn_overlay_t ov = c->m->nav.ov;
    bool any = c->dirty_sys;
    for (size_t i = 0; i < N_MODS; i++) {
        const pn_module_t *m = MODS[i];
        if (!c->on[i] || !m->fill) continue;
        if (c->dirty_sys && m == &pn_mod_screen) m->fill(c, c->st[i], c->m, PN_PG_NONE, PN_OV_NONE);
        if (pg && (c->dirty_pages >> pg & 1ULL) && (m->pages >> pg & 1ULL)) { m->fill(c, c->st[i], c->m, pg, PN_OV_NONE); any = true; }
        if (ov && (c->dirty_ovs >> ov & 1u) && (m->ovs >> ov & 1u)) { m->fill(c, c->st[i], c->m, PN_PG_NONE, ov); any = true; }
    }
    if (pg && (c->dirty_pages >> pg & 1ULL) && PAGE_VM[pg].name) ++*(uint32_t *)((char *)c->m + PAGE_VM[pg].off);
    if (ov && (c->dirty_ovs >> ov & 1u) && OV_VM[ov].name) ++*(uint32_t *)((char *)c->m + OV_VM[ov].off);
    /* 没开着的页先不算，清掉也没关系：进页时 nav 会重新标脏 */
    c->dirty_pages = 0; c->dirty_ovs = 0; c->dirty_sys = false;
    if (any) c->m->rev++;
}

char *pn_core_dump(const pn_core_t *c)
{
    const pn_model_t *m = c->m;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "rev", m->rev);
    cJSON_AddItemToObject(o, "sys", pn_vm_dump(m, "sys"));
    cJSON_AddItemToObject(o, "nav", pn_vm_dump(m, "nav"));
    if (m->hold.kind) cJSON_AddItemToObject(o, "hold", pn_vm_dump(m, "hold"));
    const char *p = PAGE_VM[m->nav.page].name, *v = OV_VM[m->nav.ov].name;
    if (p) cJSON_AddItemToObject(o, p, pn_vm_dump(m, p));
    if (v) cJSON_AddItemToObject(o, v, pn_vm_dump(m, v));
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    return s;
}

static void minute(pn_core_t *c)
{
    int64_t e = pn_epoch(c);
    int64_t m = e ? e / 60000 : pn_now(c) / 60000;
    if (m == c->last_min) return;
    bool first = c->last_min < 0;
    c->last_min = m;
    if (!first) pn_bus(c, PN_BUS_TICK_MIN, 0, NULL);
    int64_t d = e ? pn_day(e, c->tz) : -1;
    if (d != c->last_day) {
        if (c->last_day >= 0 && d >= 0) pn_bus(c, PN_BUS_DAY, 0, NULL);
        c->last_day = d;
    }
    pn_touch_sys(c);
}

int64_t pn_core_step(pn_core_t *c)
{
    bool more = true;
    for (int i = 0; i < STEP_LIMIT && more; i++) {
        pn_ev_t ev;
        if (c->bus_h != c->bus_t) {
            pn_bus_t b = c->bus[c->bus_t++ % BUS_CAP];
            for (size_t k = 0; k < N_MODS; k++) if (c->on[k] && MODS[k]->on_bus) MODS[k]->on_bus(c, c->st[k], &b);
        } else if (q_pop(c, &ev)) {
            dispatch(c, &ev);
        } else if (!timers_run(c)) {
            minute(c);
            more = c->bus_h != c->bus_t;
        }
    }
    refresh(c);
    int64_t now = pn_now(c);
    if (more) return now;
    int64_t e = pn_epoch(c), next = now + (e ? 60000 - e % 60000 : 60000 - now % 60000);
    if (c->timers && c->timers->at < next) next = c->timers->at;
    return next < now ? now : next;
}

/* ==================== 建和拆 ==================== */

pn_core_t *pn_core_create(const pn_port_t *port, const pn_core_cfg_t *cfg)
{
    pn_core_t *c = port->alloc(port->ctx, sizeof *c);
    if (!c) return NULL;
    c->port = *port; c->cfg = *cfg; c->tz = 480; c->last_min = -1; c->last_day = -1;
    c->q = pn_new(c, sizeof(cell_t) * Q_CAP);
    c->m = pn_new(c, sizeof *c->m);
    if (!c->q || !c->m) { pn_core_destroy(c); return NULL; }
    for (uint32_t i = 0; i < Q_CAP; i++) atomic_init(&c->q[i].seq, i);
    /* 先把状态都分好：init 里可能互相调 */
    for (size_t i = 0; i < N_MODS; i++) {
        if (!MODS[i]->name) continue;
        c->st[i] = pn_new(c, MODS[i]->state_size ? MODS[i]->state_size : 1);
        if (!c->st[i]) { pn_core_destroy(c); return NULL; }
        c->on[i] = true;
    }
    for (size_t i = 0; i < N_MODS; i++) {
        if (!c->on[i] || !MODS[i]->init) continue;
        int r = MODS[i]->init(c, c->st[i]);
        if (r) { PN_LOGE(c, "模块 %s 停用：%s", MODS[i]->name, pn_err_name(r)); c->on[i] = false; }
    }
    pn_touch_sys(c);
    return c;
}

void pn_core_destroy(pn_core_t *c)
{
    if (!c) return;
    pn_ev_t ev;
    if (c->q) while (q_pop(c, &ev)) ev_free(&ev);
    for (size_t i = 0; i < N_MODS; i++) pn_del(c, c->st[i]);
    pn_del(c, c->m); pn_del(c, c->q);
    c->port.free(c->port.ctx, c);
}
