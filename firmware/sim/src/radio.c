/*
 * radio.c —— 无线端口。蓝牙走固件里同一份翻译层 pn_radio_rl，两头分别是核心和虚拟 C6；
 * 链路起停、死了重来照 p4/components/plat_radio/plat_radio.c。编号 2 是局域网（net.c），3 是 USB（usb.c）。
 */
#include <stdio.h>
#include <string.h>
#include "link/pn_radio_rl.h"
#include "pn_internal.h"
#include "sim_io.h"

#define TICK_MS       100
#define RESET_AFTER   2             /* 连着这么多次没起来就先复位 C6 */
#define CAP_OFF_AFTER 3             /* 连着这么多次没起来才说「没有无线」 */

static pthread_mutex_t s_rl_mu = PTHREAD_MUTEX_INITIALIZER;         /* 翻译层的锁 */
static pn_radio_rl_t *s_rl;
static sim_loop_t s_loop;
static pthread_t s_th;
static atomic_bool s_stop, s_dead, s_booted, s_up;
static uint8_t s_wake;

/* ==================== 翻译层要的 ==================== */

static int cb_tx(void *u, const uint8_t *m, size_t n) { (void)u; return sim_c6_rx(m, n); }
static int cb_post(void *u, const pn_ev_t *ev)
{
    (void)u;
    if (ev->type == PN_EV_ALARM && ev->u.n == 3) return PN_OK;      /* 3 号是平台睡前自己订的，不报给核心 */
    if (ev->type == PN_EV_RADIO_BOOT) { atomic_store(&s_booted, true); sim_loop_kick(&s_loop); }
    return sim_post(ev);
}
static int64_t cb_now(void *u) { (void)u; return sim_now(); }
static int64_t cb_epoch(void *u, bool *ok) { (void)u; return sim_epoch(ok); }
static void cb_epoch_set(void *u, int64_t ms) { (void)u; sim_epoch_set(ms); }
static void cb_dead(void *u) { (void)u; atomic_store(&s_dead, true); sim_loop_kick(&s_loop); }
static void cb_log(void *u, pn_log_lv_t lv, const char *t) { (void)u; sim_log_put(lv, "radio.rl", t); }
static void cb_lock(void *u) { (void)u; pthread_mutex_lock(&s_rl_mu); }
static void cb_unlock(void *u) { (void)u; pthread_mutex_unlock(&s_rl_mu); }

/* ==================== 自检：一次一个 ==================== */

static pthread_mutex_t s_diag_mu = PTHREAD_MUTEX_INITIALIZER;       /* 一次只问一句 */
static struct { bool got, same; uint16_t seq; int32_t val, val2; uint8_t ok; const void *echo; size_t n; } s_ans;   /* 归翻译层的锁 */

static void cb_diag(void *u, const pn_radio_rl_diag_t *d)
{
    (void)u;
    s_ans.got = true; s_ans.seq = d->seq; s_ans.ok = d->ok; s_ans.val = d->val; s_ans.val2 = d->val2;
    s_ans.same = d->n == s_ans.n && (!d->n || (s_ans.echo && !memcmp(d->data, s_ans.echo, d->n)));
    sim_touch();
}

int sim_radio_diag(uint8_t what, int32_t arg, const void *data, size_t n, int32_t *val, int32_t *val2, int ms)
{
    uint16_t seq = 0;
    pthread_mutex_lock(&s_diag_mu);
    cb_lock(NULL);
    s_ans.got = false; s_ans.echo = data; s_ans.n = n;
    cb_unlock(NULL);
    int r = pn_radio_rl_diag(s_rl, what, arg, data, n, &seq);
    for (int64_t end = sim_now() + ms; !r; ) {
        uint32_t g = sim_gen();
        cb_lock(NULL);
        bool got = s_ans.got && s_ans.seq == seq;
        if (got) { *val = s_ans.val; *val2 = s_ans.val2; r = !s_ans.ok ? PN_E_UNSUPPORTED : what == PN_RL_DIAG_ECHO && !s_ans.same ? PN_E_CRC : PN_OK; }
        s_ans.got = false;
        cb_unlock(NULL);
        if (got) break;
        if (sim_now() >= end) r = PN_E_TIMEOUT; else sim_gen_wait(g, 50);
    }
    cb_lock(NULL);
    s_ans.echo = NULL; s_ans.n = 0;
    cb_unlock(NULL);
    pthread_mutex_unlock(&s_diag_mu);
    return r;
}

int sim_radio_input(const uint8_t *m, size_t n) { return pn_radio_rl_input(s_rl, m, n); }
bool sim_radio_up(void) { return atomic_load(&s_up); }

/* ==================== 链路 ==================== */

static void caps(bool on)
{
    static int last = -1;
    if (last == on) return;
    last = on;
    sim_post_cap(PN_CAP_WIFI, on);
    sim_post_cap(PN_CAP_LAN, on);
    sim_post_cap(PN_CAP_ANCS, on);
}

static void *run(void *arg)
{
    (void)arg;
    static const int WAIT_S[] = { 0, 2, 5, 15, 30, 60 };            /* ru_link_wait_ms：多半是偶发的，第一次马上重来 */
    int fails = 0;
    int64_t again = 0;                                              /* 断着时，到这一刻再试 */
    bool open = false;
    while (!atomic_load(&s_stop)) {
        int64_t now = sim_now();
        if (atomic_exchange(&s_booted, false) && open) { fails = 0; s_wake = PN_RL_WAKE_SOFT; atomic_store(&s_up, true); caps(true); sim_touch(); }
        if (atomic_exchange(&s_dead, false) && open) {
            open = false;
            atomic_store(&s_up, false);
            pn_radio_rl_down(s_rl);
            if (++fails == CAP_OFF_AFTER) caps(false);
            again = now + WAIT_S[PN_MIN(fails, 6) - 1] * 1000;
        }
        if (!open && now >= again) {
            if (fails >= RESET_AFTER) sim_c6_reset();
            open = true;
            char fw[24];
            sim_ota_version(1, fw);
            pn_radio_rl_up(s_rl, s_wake, fw);
        }
        if (open) pn_radio_rl_tick(s_rl);
        sim_loop_wait(&s_loop, NULL, 0, open ? now + TICK_MS : again);
    }
    return NULL;
}

/* 核心一开工就可能叫无线的函数，所以翻译层和各个循环要先建好，线程等核心起来了再放 */
void sim_radio_init(uint8_t wake)
{
    static const pn_radio_rl_cfg_t C = {
        .tx = cb_tx, .post = cb_post, .now_ms = cb_now, .epoch_ms = cb_epoch, .epoch_set = cb_epoch_set, .dead = cb_dead,
        .diag = cb_diag, .log = cb_log, .lock = cb_lock, .unlock = cb_unlock,
    };
    s_wake = wake;
    s_rl = pn_radio_rl_new(&C);
    sim_loop_init(&s_loop, "radio", true);
    sim_net_init();
}

void sim_radio_start(void)
{
    s_th = sim_thread("radio", run, NULL);
    sim_net_start();
}

void sim_radio_stop(void)
{
    sim_net_stop();
    atomic_store(&s_stop, true);
    sim_loop_kick(&s_loop);
    pthread_join(s_th, NULL);
}

void sim_radio_state(cJSON *sim)
{
    pn_radio_rl_info_t i;
    pn_radio_rl_info(s_rl, &i);
    cJSON *o = cJSON_AddObjectToObject(sim, "radio");
    cJSON_AddBoolToObject(o, "up", i.up);
    cJSON_AddNumberToObject(o, "boots", i.boots);
    cJSON_AddNumberToObject(o, "c6_resets", i.c6_resets);
    cJSON_AddNumberToObject(o, "lost", i.lost);
    cJSON_AddNumberToObject(o, "gap", i.gap);
    cJSON_AddNumberToObject(o, "bad", i.bad);
    cJSON_AddNumberToObject(o, "stray", i.stray);
    cJSON_AddNumberToObject(o, "stuck", i.stuck);
}

/* ==================== 端口 ==================== */

static pn_radio_rl_t *rl(void) { ON_CORE(); return s_rl; }
PN_RADIO_RL_THUNKS(rl())

static int p_send(void *ctx, uint8_t conn, uint8_t chan, const void *b, size_t n)
{
    (void)ctx;
    ON_CORE();
    return conn == PN_CONN_LAN ? sim_lan_send(b, n) : conn == PN_CONN_USB ? sim_usb_send(chan, b, n) : pn_radio_rl_send(s_rl, conn, chan, b, n);
}
static int p_room(void *ctx, uint8_t conn)
{
    (void)ctx;
    ON_CORE();
    return conn == PN_CONN_LAN ? sim_lan_room() : conn == PN_CONN_USB ? sim_usb_room() : pn_radio_rl_room(s_rl, conn);
}
static int p_close(void *ctx, uint8_t conn)
{
    (void)ctx;
    ON_CORE();
    return conn == PN_CONN_LAN ? sim_lan_stop() : conn == PN_CONN_USB ? sim_usb_close() : pn_radio_rl_close(s_rl, conn);
}
static int p_bond_clear(void *ctx, uint8_t keep) { (void)ctx; ON_CORE(); return pn_radio_rl_bond_clear(s_rl, keep); }
static int p_time_set(void *ctx, int64_t ms)
{
    (void)ctx;
    ON_CORE();
    sim_epoch_set(ms);
    return pn_radio_rl_time(s_rl, 1);
}
static int p_wifi_scan(void *ctx) { (void)ctx; ON_CORE(); sim_wifi_scan(); return PN_OK; }
static int p_wifi_join(void *ctx, const char *ssid, const char *psk, bool hidden) { (void)ctx; ON_CORE(); return sim_wifi_join(ssid, psk, hidden); }
static int p_wifi_leave(void *ctx) { (void)ctx; ON_CORE(); return sim_wifi_leave(); }
static int p_lan_listen(void *ctx, uint16_t ttl_s, uint16_t *port) { (void)ctx; ON_CORE(); return sim_lan_listen(ttl_s, port); }
static int p_lan_stop(void *ctx) { (void)ctx; ON_CORE(); return sim_lan_stop(); }

const pn_radio_port_t sim_radio = {
    PN_RADIO_RL_PORT_FNS,
    .send = p_send, .room = p_room, .close = p_close, .bond_clear = p_bond_clear, .time_set = p_time_set,
    .wifi_scan = p_wifi_scan, .wifi_join = p_wifi_join, .wifi_leave = p_wifi_leave, .lan_listen = p_lan_listen, .lan_stop = p_lan_stop,
};
