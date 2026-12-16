/* core.c —— 核心线程，和固件里的写法一样：处理事件、到点的定时，屏亮着就把模型递给界面，然后睡到下一件事。 */
#include "sim.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_crypto.h"
#include "sim_io.h"

typedef struct call { struct call *next; void (*fn)(pn_core_t *, void *); void *arg; bool run, done; } call_t;

static sim_loop_t s_loop;
static pthread_t s_th;
static pthread_rwlock_t s_rw = PTHREAD_RWLOCK_INITIALIZER;          /* 护着 s_c：别的线程投事件时核心不能被拆掉 */
static pn_core_t *s_c;
static atomic_bool s_starting, s_up, s_stop;

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;            /* 下面这些 */
static pthread_cond_t s_called = PTHREAD_COND_INITIALIZER, s_changed = PTHREAD_COND_INITIALIZER;
static call_t *s_calls;
static uint32_t s_gen;

/* ==================== 端口的零碎 ==================== */

static int64_t p_now(void *ctx) { (void)ctx; return sim_now(); }
static int64_t p_epoch(void *ctx, bool *ok) { (void)ctx; return sim_epoch(ok); }
static void p_log(void *ctx, pn_log_lv_t lv, const char *tag, const char *msg) { (void)ctx; sim_log_put(lv, tag, msg); }
static void p_kick(void *ctx) { (void)ctx; sim_core_kick(); }

const pn_port_t sim_port = {
    .now_ms = p_now, .epoch_ms = p_epoch, .log = p_log, .alloc = sim_alloc, .free = sim_free, .submit = sim_submit, .kick = p_kick, .http = sim_http,
    .fs = &sim_fs, .kv = &sim_kv, .crypto = &pn_host_crypto, .radio = &sim_radio, .audio = &sim_audio, .sys = &sim_sys, .ota = &sim_ota, .diag = &sim_diag,
};

/* ==================== 别的线程找核心 ==================== */

bool sim_core_starting(void) { return atomic_load(&s_starting); }
void sim_core_kick(void) { sim_loop_kick(&s_loop); }

static const char *const EV[PN_EV_COUNT] = {
    "NONE", "BOOT", "KEY", "INTENT", "LINK_UP", "LINK_DOWN", "LINK_ENC", "LINK_MTU", "LINK_ROOM", "LINK_SUB", "RX", "NUMCMP", "PAIR_END", "REJECTED",
    "ANCS_STATE", "ANCS_NOTIF", "ANCS_ATTR", "ANCS_RESULT", "RADIO_BOOT", "RADIO_LOST", "RADIO_STATS", "NFC_FIELD", "TIME", "ALARM",
    "BATT", "PLAY", "WIFI", "WIFI_SCAN", "USB", "USB_DRIVE_END", "WAKE", "CAP", "THERMAL", "JOB_DONE",
};
_Static_assert(PN_EV_JOB_DONE == 33 && PN_EV_COUNT == 34, "pn_event.h 加了事件，上面的名字要跟着加");
static atomic_uint s_ev_n[PN_EV_COUNT];

int sim_post(const pn_ev_t *ev)
{
    pn_ev_type_t t = ev->type;                                      /* 投进去以后核心可能已经处理完，先记下 */
    pthread_rwlock_rdlock(&s_rw);
    int r = s_c ? pn_core_post(s_c, ev) : PN_E_STATE;
    pthread_rwlock_unlock(&s_rw);
    if (!r) atomic_fetch_add(&s_ev_n[t], 1);
    return r;
}

void sim_core_state(cJSON *sim)
{
    cJSON *o = cJSON_AddObjectToObject(sim, "events");
    for (int i = 0; i < PN_EV_COUNT; i++) if (atomic_load(&s_ev_n[i])) cJSON_AddNumberToObject(o, EV[i], atomic_load(&s_ev_n[i]));
}

void sim_post_n(pn_ev_type_t type, int32_t n)
{
    pn_ev_t ev = { .type = type };
    ev.u.n = n;
    if (sim_role == SIM_T_CORE) sim_post(&ev); else sim_post_must(&ev);
}

void sim_post_must(const pn_ev_t *ev)
{
    const struct timespec t = { 0, 2000000 };
    while (sim_post(ev) == PN_E_AGAIN) nanosleep(&t, NULL);
}

void sim_post_cap(pn_cap_t cap, bool on)
{
    pn_ev_t ev = { .type = PN_EV_CAP };
    ev.u.cap.cap = cap; ev.u.cap.on = on;
    if (sim_role == SIM_T_CORE) sim_post(&ev); else sim_post_must(&ev);
}

bool sim_core_call(void (*fn)(pn_core_t *, void *), void *arg)
{
    call_t c = { .fn = fn, .arg = arg };
    pthread_rwlock_rdlock(&s_rw);
    bool up = s_c != NULL;
    pthread_rwlock_unlock(&s_rw);
    if (!up) return false;
    pthread_mutex_lock(&s_mu);
    call_t **p = &s_calls;
    while (*p) p = &(*p)->next;
    *p = &c;
    sim_core_kick();
    for (int64_t end = sim_real() + 5000; !c.done && (c.run || sim_real() < end); ) sim_cv_wait(&s_called, &s_mu, 100);
    if (!c.done) for (p = &s_calls; *p; p = &(*p)->next) if (*p == &c) { *p = c.next; break; }     /* 没轮到就不等了 */
    pthread_mutex_unlock(&s_mu);
    return c.done;
}

static void serve_calls(void)
{
    pthread_mutex_lock(&s_mu);
    for (call_t *c; (c = s_calls); ) {
        s_calls = c->next;
        c->run = true;
        pthread_mutex_unlock(&s_mu);
        c->fn(s_c, c->arg);
        pthread_mutex_lock(&s_mu);
        c->done = true;
        pthread_cond_broadcast(&s_called);
    }
    pthread_mutex_unlock(&s_mu);
}

void sim_touch(void) { pthread_mutex_lock(&s_mu); s_gen++; pthread_cond_broadcast(&s_changed); pthread_mutex_unlock(&s_mu); }
uint32_t sim_gen(void) { pthread_mutex_lock(&s_mu); uint32_t g = s_gen; pthread_mutex_unlock(&s_mu); return g; }
void sim_gen_wait(uint32_t seen, int ms)
{
    pthread_mutex_lock(&s_mu);
    if (s_gen == seen) sim_cv_wait(&s_changed, &s_mu, ms);
    pthread_mutex_unlock(&s_mu);
}

/* ==================== 核心线程 ==================== */

typedef struct { pn_boot_why_t why; bool first; } boot_t;

static void *run(void *arg)
{
    boot_t b = *(boot_t *)arg;
    free(arg);
    sim_role = SIM_T_CORE;
    atomic_store(&s_starting, true);
    pn_core_cfg_t cfg = { .fw_c6 = "", .hw = "sim", .model = "PN1", .allow_local_issuer = true, .skip_onboard = !g_opt.onboard };
    char p4[24], res[24];
    sim_ota_version(1, p4);
    sim_ota_version(3, res);
    cfg.fw_p4 = p4;
    cfg.fw_res = res;
    memcpy(cfg.cloud_pub, g_opt.pub, sizeof cfg.cloud_pub);
    memcpy(cfg.ota_pub, g_opt.pub[2], sizeof cfg.ota_pub);
    sim_c6_mac(cfg.fake_mac);
    pn_core_t *c = pn_core_create(&sim_port, &cfg);
    if (!c) { fprintf(stderr, "核心没建起来\n"); exit(1); }
    atomic_store(&s_starting, false);
    pthread_rwlock_wrlock(&s_rw);
    s_c = c;
    pthread_rwlock_unlock(&s_rw);

    pn_ev_t ev = { .type = PN_EV_BOOT };
    ev.u.boot.why = b.why; ev.u.boot.first_power = b.first;
    sim_post(&ev);
    sim_sys_boot_events();
    atomic_store(&s_up, true);
    sim_touch();
    uint32_t rev = 0;
    while (!atomic_load(&s_stop)) {
        serve_calls();
        int64_t next = pn_core_step(c);
        if (sim_sys_screen(NULL) != PN_SCR_OFF) sim_ui_update(pn_core_model(c));      /* 不用拿界面锁（pn_ui.h） */
        if (pn_core_model(c)->rev != rev) { rev = pn_core_model(c)->rev; sim_touch(); }
        sim_loop_wait(&s_loop, NULL, 0, next);
    }
    pthread_rwlock_wrlock(&s_rw);
    s_c = NULL;
    pthread_rwlock_unlock(&s_rw);
    pn_core_destroy(c);
    return NULL;
}

void sim_core_start(pn_boot_why_t why, bool first_power)
{
    boot_t *b = malloc(sizeof *b);
    *b = (boot_t){ why, first_power };
    sim_loop_init(&s_loop, "core", false);
    s_th = sim_thread("core", run, b);
    /* 等「开机」这一条排进去了才放别的线程开工，和固件里的先后一样；不然 C6 报到会赶在核心建好之前，就丢了 */
    for (uint32_t g = sim_gen(); !atomic_load(&s_up); g = sim_gen()) sim_gen_wait(g, 50);
}

void sim_core_stop(void)
{
    atomic_store(&s_stop, true);
    sim_core_kick();
    pthread_join(s_th, NULL);
}
