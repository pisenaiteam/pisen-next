/*
 * net.c —— 假的 Wi-Fi 热点表、真的局域网 TCP、真的 HTTP。
 * Wi-Fi 的先后、提示文字、退避时间照 p4/components/plat_radio/radio_wifi.c，局域网照 radio_lan.c。
 * 热点的口令是编出来测试用的；即使这样也不进日志和 /state，和真机一个规矩。
 */
#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>
#include "pn_internal.h"
#include "sim_io.h"

#define AP_MAX     16
#define SCAN_MS    1200
#define JOIN_MS    700
#define AUTH_TRIES 3                /* 新填的密码连着这么多次都不对才不再试 */
#define REC_MAX    (16384 + 16)
#define REC_MIN    (1 + 16)
#define LAN_Q      8
#define FIRST_MS   10000            /* 连上了却不说话，这么久就断开：端口只接一个人 */

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static sim_loop_t s_loop;
static pthread_t s_th;
static atomic_bool s_stop;

/* 要投给核心的先攒着，放开锁以后再投：核心可能正等着这把锁，队列又满，拿着锁去投就谁也走不动了 */
static pn_ev_t *s_ev;
static int s_ev_n, s_ev_cap;
static void say(const pn_ev_t *ev)
{
    if (s_ev_n == s_ev_cap) s_ev = realloc(s_ev, (size_t)(s_ev_cap = s_ev_cap * 2 + 8) * sizeof *s_ev);
    s_ev[s_ev_n++] = *ev;
}

/* ==================== Wi-Fi ==================== */

typedef struct { char ssid[PN_S_ID], psk[65]; int rssi; bool lock; } ap_t;
static ap_t s_ap[AP_MAX] = {
    { "PISEN-Lab", "pisen2026", -47, true }, { "PISEN-Guest", "", -58, false }, { "会议室-3F", "meeting3f", -66, true }, { "CMCC-8A2D", "12345678", -79, true },
};
static int s_ap_n = 4;
static bool s_ap_off;                                               /* 热点断电 */
static char s_fail[16];                                             /* 下面每次都这样失败：auth notfound timeout noip */
static struct { bool on; char ssid[PN_S_ID], psk[65]; } s_want;
static struct { pn_wifi_st_t st; bool trying, was_up, gave_up; int fails, auth_fails; int64_t at; uint32_t drops; } s_wifi;
static int64_t s_scan_at;

static const ap_t *find_ap(const char *ssid) { for (int i = 0; i < s_ap_n; i++) if (!strcmp(s_ap[i].ssid, ssid)) return &s_ap[i]; return NULL; }
static int rssi_of(const ap_t *a) { return sim_fault(SIM_P_WIFI) == SIM_F_WEAK ? a->rssi - 30 : a->rssi; }

static void tell(pn_wifi_st_t st, const char *err)
{
    const ap_t *a = find_ap(s_want.ssid);
    pn_ev_t ev = { .type = PN_EV_WIFI };
    ev.u.wifi.st = st;
    PN_COPY(ev.u.wifi.err, err);
    if (st > PN_WIFI_IDLE) PN_COPY(ev.u.wifi.ssid, s_want.ssid);
    if (st == PN_WIFI_UP) { PN_COPY(ev.u.wifi.ip, "127.0.0.1"); ev.u.wifi.rssi = (int8_t)(a ? rssi_of(a) : -60); }
    s_wifi.st = st;
    say(&ev);
    sim_touch();
}

static void lan_shut(void);

static void failed(const char *why, bool auth, int64_t now)
{
    static const uint8_t S[] = { 1, 2, 5, 10, 30, 60 };
    s_wifi.trying = false;
    s_wifi.auth_fails = auth ? s_wifi.auth_fails + 1 : 0;
    s_wifi.gave_up = s_wifi.auth_fails >= AUTH_TRIES && !s_wifi.was_up;
    s_wifi.fails++;
    s_wifi.at = now + S[PN_MIN(s_wifi.fails, 6) - 1] * 1000;
    tell(PN_WIFI_FAILED, why);
}

static void try_join(int64_t now)                                   /* 连了 JOIN_MS 之后，看看成没成 */
{
    const ap_t *a = s_ap_off ? NULL : find_ap(s_want.ssid);
    sim_fmode_t m = sim_fault(SIM_P_WIFI);
    if (!strcmp(s_fail, "timeout") || m == SIM_F_NOISY) failed("连接超时", false, now);
    else if (!strcmp(s_fail, "noip")) failed("没拿到地址", false, now);
    else if (!a || !strcmp(s_fail, "notfound") || m == SIM_F_DEAD) failed("没找到这个网络", false, now);
    else if (!strcmp(s_fail, "auth") || (a->lock && strcmp(a->psk, s_want.psk))) failed("密码不对", true, now);
    else {
        s_wifi.trying = false; s_wifi.was_up = true; s_wifi.fails = s_wifi.auth_fails = 0;
        s_wifi.at = m == SIM_F_FLAKY ? now + 8000 : 0;              /* 时好时坏：连上 8 秒掉一次 */
        tell(PN_WIFI_UP, "");
    }
}

static void lost(int64_t now)
{
    s_wifi.drops++; s_wifi.fails = 1; s_wifi.trying = false; s_wifi.at = now + 1000;
    lan_shut();
    tell(PN_WIFI_CONNECTING, "");
}

static int by_rssi(const void *a, const void *b) { return ((const pn_ap_t *)b)->rssi - ((const pn_ap_t *)a)->rssi; }

static void scan_done(void)
{
    pn_ev_t ev = { .type = PN_EV_WIFI_SCAN };
    int n = s_ap_off || sim_fault(SIM_P_WIFI) == SIM_F_DEAD ? 0 : s_ap_n;
    pn_ap_t *a = n ? calloc((size_t)n, sizeof *a) : NULL;           /* 由核心 free */
    for (int i = 0; i < n; i++) { PN_COPY(a[i].ssid, s_ap[i].ssid); a[i].rssi = (int8_t)rssi_of(&s_ap[i]); a[i].lock = s_ap[i].lock; }
    if (n) qsort(a, (size_t)n, sizeof *a, by_rssi);
    ev.u.scan.n = (uint8_t)n; ev.u.scan.aps = a;
    say(&ev);
}

static int64_t wifi_step(int64_t now)
{
    int64_t next = INT64_MAX;
    if (s_scan_at && now >= s_scan_at) { s_scan_at = 0; scan_done(); }
    if (s_scan_at) next = s_scan_at;
    if (!s_want.on || s_wifi.gave_up) return next;
    if (s_wifi.st == PN_WIFI_UP) {
        const ap_t *a = find_ap(s_want.ssid);
        if (s_ap_off || !a || sim_fault(SIM_P_WIFI) == SIM_F_DEAD || (s_wifi.at && now >= s_wifi.at)) lost(now);
        else return s_wifi.at && s_wifi.at < next ? s_wifi.at : next;
    }
    if (now >= s_wifi.at) {
        if (s_wifi.trying) try_join(now);
        else {
            s_wifi.trying = true;
            s_wifi.at = now + JOIN_MS + (sim_fault(SIM_P_WIFI) == SIM_F_SLOW ? sim_fault_ms(SIM_P_WIFI) : 0);
            if (!s_wifi.fails) tell(PN_WIFI_CONNECTING, "");        /* 接着试的时候还显示上一次的原因，不来回闪 */
        }
    }
    return s_wifi.at && s_wifi.at < next && !s_wifi.gave_up ? s_wifi.at : next;
}

void sim_wifi_scan(void)
{
    pthread_mutex_lock(&s_mu);
    s_scan_at = sim_now() + SCAN_MS;
    pthread_mutex_unlock(&s_mu);
    sim_loop_kick(&s_loop);
}

/* 核心线程叫的：只记下要什么，事情由 net 线程去办 */
int sim_wifi_join(const char *ssid, const char *psk, bool hidden)
{
    (void)hidden;                                                   /* 指名去连，隐藏的也找得到 */
    size_t n = strlen(ssid), k = strlen(psk);
    if (!n || n > 32 || (k && (k < 8 || k > 64))) return PN_E_ARG;
    pthread_mutex_lock(&s_mu);
    s_want.on = true;
    PN_COPY(s_want.ssid, ssid);
    PN_COPY(s_want.psk, psk);
    uint32_t drops = s_wifi.drops;
    memset(&s_wifi, 0, sizeof s_wifi);
    s_wifi.drops = drops; s_wifi.st = PN_WIFI_IDLE;
    pthread_mutex_unlock(&s_mu);
    sim_loop_kick(&s_loop);
    return PN_OK;
}

static atomic_bool s_left;
int sim_wifi_leave(void)
{
    pthread_mutex_lock(&s_mu);
    memset(&s_want, 0, sizeof s_want);
    pthread_mutex_unlock(&s_mu);
    atomic_store(&s_left, true);
    sim_loop_kick(&s_loop);
    return PN_OK;
}

static const char *air_set(const cJSON *j)
{
    const cJSON *aps = cJSON_GetObjectItem(j, "aps"), *fail = cJSON_GetObjectItem(j, "fail"), *up = cJSON_GetObjectItem(j, "up"), *a;
    ap_t t[AP_MAX];
    int n = 0;
    if (aps && !cJSON_IsArray(aps)) return "aps 要是数组：[{\"ssid\":…,\"rssi\":…,\"psk\":…}]";
    cJSON_ArrayForEach(a, aps) {
        const char *ssid = cJSON_GetStringValue(cJSON_GetObjectItem(a, "ssid")), *psk = cJSON_GetStringValue(cJSON_GetObjectItem(a, "psk"));
        const cJSON *rssi = cJSON_GetObjectItem(a, "rssi");
        if (!ssid || !*ssid || strlen(ssid) > 32 || n == AP_MAX || (psk && strlen(psk) > 64)) return "ssid 是 1–32 字节，最多 16 个热点";
        PN_COPY(t[n].ssid, ssid);
        PN_COPY(t[n].psk, psk ? psk : "");
        t[n].rssi = cJSON_IsNumber(rssi) ? rssi->valueint : -60;
        t[n++].lock = psk && *psk;
    }
    const char *f = cJSON_GetStringValue(fail);
    if (f && *f && strcmp(f, "auth") && strcmp(f, "notfound") && strcmp(f, "timeout") && strcmp(f, "noip")) return "fail 只能是 auth notfound timeout noip，空串 = 不失败";
    pthread_mutex_lock(&s_mu);
    if (aps) { memcpy(s_ap, t, sizeof t); s_ap_n = n; }
    if (f) PN_COPY(s_fail, f);
    if (cJSON_IsBool(up)) s_ap_off = cJSON_IsFalse(up);
    pthread_mutex_unlock(&s_mu);
    return NULL;
}

const char *sim_wifi_set(const cJSON *j)
{
    const char *e = air_set(j);
    if (!e) sim_loop_kick(&s_loop);
    return e;
}

void sim_wifi_save(cJSON *w)
{
    cJSON *o = cJSON_AddObjectToObject(w, "wifi"), *a = cJSON_AddArrayToObject(o, "aps");
    cJSON_AddStringToObject(o, "fail", s_fail);
    cJSON_AddBoolToObject(o, "up", !s_ap_off);
    for (int i = 0; i < s_ap_n; i++) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "ssid", s_ap[i].ssid);
        cJSON_AddStringToObject(e, "psk", s_ap[i].psk);
        cJSON_AddNumberToObject(e, "rssi", s_ap[i].rssi);
        cJSON_AddItemToArray(a, e);
    }
}
void sim_wifi_load(const cJSON *w) { air_set(cJSON_GetObjectItem(w, "wifi")); }

int sim_wifi_rssi(void)
{
    int best = -127;
    pthread_mutex_lock(&s_mu);
    for (int i = 0; i < s_ap_n && !s_ap_off && sim_fault(SIM_P_WIFI) != SIM_F_DEAD; i++) best = PN_MAX(best, rssi_of(&s_ap[i]));
    pthread_mutex_unlock(&s_mu);
    return best;
}

static bool wifi_up(void) { pthread_mutex_lock(&s_mu); bool up = s_wifi.st == PN_WIFI_UP; pthread_mutex_unlock(&s_mu); return up; }

/* ==================== 局域网直连 ==================== */

/* 一次 listen 是一场：等一个连接，按「u16 长度 + 后面的字节」收发。加解密都在核心。 */
typedef struct rec { struct rec *next; size_t n, at; uint8_t d[]; } rec_t;
static struct {
    int ls, cs;
    bool up, want, said;            /* up：核心已经知道连上了；want：核心在等空位 */
    int64_t until;                  /* 没人来、来了不说话：到这一刻关掉 */
    rec_t *q, **q_end; int qn;
    uint8_t in[REC_MAX + 2]; size_t in_n;
    bool close;
} s_lan = { .ls = -1, .cs = -1, .q_end = &s_lan.q };

static void lan_ev(pn_ev_type_t type)
{
    pn_ev_t ev = { .type = type };
    ev.u.link.conn = PN_CONN_LAN; ev.u.link.line = PN_LINE_LAN; ev.u.link.mtu = REC_MAX;
    say(&ev);
}

static void lan_shut(void)
{
    if (s_lan.ls >= 0) close(s_lan.ls);
    if (s_lan.cs >= 0) close(s_lan.cs);
    s_lan.ls = s_lan.cs = -1;
    while (s_lan.q) { rec_t *r = s_lan.q; s_lan.q = r->next; free(r); }
    s_lan.q_end = &s_lan.q; s_lan.qn = 0; s_lan.in_n = 0; s_lan.want = false; s_lan.close = false;
    if (s_lan.up) { s_lan.up = false; lan_ev(PN_EV_LINK_DOWN); sim_touch(); }
}

static void lan_out(void)
{
    while (s_lan.q) {
        rec_t *r = s_lan.q;
        ssize_t k = send(s_lan.cs, r->d + r->at, r->n - r->at, 0);
        if (k < 0 && (errno == EAGAIN || errno == EINTR)) return;
        if (k <= 0) { lan_shut(); return; }
        if ((r->at += (size_t)k) < r->n) continue;
        if (!(s_lan.q = r->next)) s_lan.q_end = &s_lan.q;
        s_lan.qn--;
        free(r);
        if (s_lan.want && s_lan.qn <= LAN_Q / 2) { s_lan.want = false; lan_ev(PN_EV_LINK_ROOM); }
    }
}

static void lan_in(void)
{
    ssize_t k = recv(s_lan.cs, s_lan.in + s_lan.in_n, sizeof s_lan.in - s_lan.in_n, 0);
    if (k < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (k <= 0) { lan_shut(); return; }
    s_lan.in_n += (size_t)k;
    while (s_lan.in_n >= 2) {
        size_t n = s_lan.in[0] | (size_t)s_lan.in[1] << 8;
        if (n < REC_MIN || n > REC_MAX) { sim_log(PN_LOG_W, "lan", "记录长度不对：%zu", n); lan_shut(); return; }
        if (s_lan.in_n < n + 2) return;
        pn_ev_t ev = { .type = PN_EV_RX };
        ev.u.rx.conn = PN_CONN_LAN; ev.u.rx.len = (uint16_t)n; ev.u.rx.data = malloc(n);
        memcpy(ev.u.rx.data, s_lan.in + 2, n);
        say(&ev);
        s_lan.said = true;
        memmove(s_lan.in, s_lan.in + n + 2, s_lan.in_n -= n + 2);
    }
}

int sim_lan_listen(uint16_t ttl_s, uint16_t *port)
{
    int p = 0, r = PN_OK;
    pthread_mutex_lock(&s_mu);
    lan_shut();                                                     /* 上一场还没完就又开：旧的作废 */
    if (s_wifi.st != PN_WIFI_UP) r = PN_E_LINK;
    else if ((s_lan.ls = sim_listen(-1, 0, &p)) < 0) r = PN_E_NOMEM;
    else {
        fcntl(s_lan.ls, F_SETFD, FD_CLOEXEC);
        fcntl(s_lan.ls, F_SETFL, O_NONBLOCK);                       /* poll 说有人来，到 accept 时那人可能已经走了 */
        s_lan.until = sim_now() + ttl_s * 1000;
        s_lan.said = false;
        *port = (uint16_t)p;
    }
    pthread_mutex_unlock(&s_mu);
    sim_loop_kick(&s_loop);
    return r;
}

int sim_lan_stop(void)
{
    pthread_mutex_lock(&s_mu);
    if (s_lan.ls >= 0 || s_lan.cs >= 0) s_lan.close = true;
    pthread_mutex_unlock(&s_mu);
    sim_loop_kick(&s_loop);
    return PN_OK;
}

int sim_lan_room(void)
{
    pthread_mutex_lock(&s_mu);
    int n = s_lan.up && !s_lan.close ? LAN_Q - s_lan.qn : 0;
    if (n <= 0) s_lan.want = true;
    pthread_mutex_unlock(&s_mu);
    return n;
}

int sim_lan_send(const void *buf, size_t n)
{
    int r = PN_OK;
    pthread_mutex_lock(&s_mu);
    if (!s_lan.up || s_lan.close) r = PN_E_LINK;
    else if (n > REC_MAX) r = PN_E_TOOBIG;
    else if (s_lan.qn >= LAN_Q) { s_lan.want = true; r = PN_E_AGAIN; }
    else {
        rec_t *m = malloc(sizeof *m + n + 2);
        *m = (rec_t){ .n = n + 2 };
        m->d[0] = (uint8_t)n; m->d[1] = (uint8_t)(n >> 8);
        memcpy(m->d + 2, buf, n);
        *s_lan.q_end = m; s_lan.q_end = &m->next; s_lan.qn++;
    }
    pthread_mutex_unlock(&s_mu);
    if (!r) sim_loop_kick(&s_loop);
    return r;
}

/* ==================== 循环 ==================== */

static void *run(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&s_mu);
    while (!atomic_load(&s_stop)) {
        int64_t now = sim_now();
        if (atomic_exchange(&s_left, false)) {
            lan_shut();
            if (s_wifi.st != PN_WIFI_OFF && !s_want.on) { uint32_t d = s_wifi.drops; memset(&s_wifi, 0, sizeof s_wifi); s_wifi.drops = d; tell(PN_WIFI_OFF, ""); }
        }
        int64_t next = wifi_step(now);
        if (s_lan.close) lan_shut();
        if (s_lan.ls >= 0 || (s_lan.cs >= 0 && !s_lan.said)) {
            if (now >= s_lan.until) lan_shut(); else if (s_lan.until < next) next = s_lan.until;
        }
        struct pollfd p[2] = { { .fd = s_lan.ls, .events = POLLIN }, { .fd = s_lan.cs, .events = (short)(POLLIN | (s_lan.q ? POLLOUT : 0)) } };
        pn_ev_t *ev = s_ev;
        int n = s_ev_n;
        s_ev = NULL; s_ev_n = s_ev_cap = 0;
        pthread_mutex_unlock(&s_mu);
        /* 核心满了就停在这里不再读套接字，对方自然慢下来 */
        for (int i = 0; i < n; i++) {
            if (ev[i].type == PN_EV_RX && sim_fault(SIM_P_WIFI) == SIM_F_SLOW) sim_nap(&s_loop, sim_fault_ms(SIM_P_WIFI));
            sim_post_must(&ev[i]);
        }
        free(ev);
        sim_loop_wait(&s_loop, p, 2, next);
        pthread_mutex_lock(&s_mu);
        if (p[0].revents && s_lan.ls >= 0 && p[0].fd == s_lan.ls) {
            int one = 1, fd = accept(s_lan.ls, NULL, NULL);
            if (fd >= 0) {
                close(s_lan.ls);                                    /* 只接一个 */
                s_lan.ls = -1; s_lan.cs = fd; s_lan.up = true; s_lan.until = sim_now() + FIRST_MS;
                fcntl(fd, F_SETFL, O_NONBLOCK);
                fcntl(fd, F_SETFD, FD_CLOEXEC);
                setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
                lan_ev(PN_EV_LINK_UP);
                sim_touch();
            }
        }
        if (s_lan.cs >= 0 && p[1].fd == s_lan.cs) {
            if (p[1].revents & (POLLIN | POLLHUP | POLLERR)) lan_in();
            if (s_lan.cs >= 0 && (p[1].revents & POLLOUT)) lan_out();
        }
    }
    lan_shut();
    pthread_mutex_unlock(&s_mu);
    return NULL;
}

void sim_net_init(void)
{
    curl_global_init(CURL_GLOBAL_DEFAULT);
    sim_loop_init(&s_loop, "net", false);
}
void sim_net_start(void) { s_th = sim_thread("net", run, NULL); }
void sim_net_stop(void)
{
    atomic_store(&s_stop, true);
    sim_loop_kick(&s_loop);
    pthread_join(s_th, NULL);
}

void sim_wifi_state(cJSON *sim)
{
    static const char *const ST[] = { "off", "idle", "connecting", "up", "failed" };
    pthread_mutex_lock(&s_mu);
    cJSON *o = cJSON_AddObjectToObject(sim, "wifi");
    cJSON_AddStringToObject(o, "st", ST[s_wifi.st]);
    cJSON_AddStringToObject(o, "ssid", s_want.on ? s_want.ssid : "");
    cJSON_AddNumberToObject(o, "drops", s_wifi.drops);
    cJSON_AddStringToObject(o, "fail", s_fail);
    cJSON_AddBoolToObject(o, "ap_up", !s_ap_off);
    cJSON *a = cJSON_AddArrayToObject(o, "aps");
    for (int i = 0; i < s_ap_n; i++) cJSON_AddItemToArray(a, cJSON_CreateString(s_ap[i].ssid));
    cJSON_AddStringToObject(o, "lan", s_lan.up ? "up" : s_lan.ls >= 0 ? "listen" : "off");
    pthread_mutex_unlock(&s_mu);
}

/* ==================== HTTP ==================== */

#define BODY_MAX (256u << 10)
#define REDIRECTS 5

typedef struct {
    pn_http_rsp_t *rsp; size_t cap; bool big;
    char next[2048];                                                /* 要跳去哪 */
    pn_file_t *f; int err;
    int64_t moved; curl_off_t last; uint32_t timeout;
} call_t;

static size_t on_body(char *d, size_t sz, size_t n, void *u)
{
    call_t *c = u;
    n *= sz;
    if (c->rsp->len + n > BODY_MAX) { c->big = true; return 0; }
    if (c->rsp->len + n + 1 > c->cap) c->rsp->body = realloc(c->rsp->body, c->cap = (c->rsp->len + n + 1) * 2);
    memcpy(c->rsp->body + c->rsp->len, d, n);
    c->rsp->len += n;
    c->rsp->body[c->rsp->len] = 0;
    return n;
}
static size_t on_file(char *d, size_t sz, size_t n, void *u)
{
    call_t *c = u;
    int k = sim_fs.read(NULL, c->f, d, sz * n);
    if (k < 0) { c->err = k; return CURL_READFUNC_ABORT; }
    return (size_t)k;
}
static int on_tick(void *u, curl_off_t dt, curl_off_t dn, curl_off_t ut, curl_off_t un)
{
    call_t *c = u;
    (void)dt; (void)ut;
    if (dn + un != c->last) { c->last = dn + un; c->moved = sim_real(); }
    return sim_going() || atomic_load(&s_stop) || sim_real() - c->moved > c->timeout;       /* 说的是多久没进展，不是总时长 */
}

static bool is_local(const char *url, char origin[256])
{
    const char *h = strstr(url, "://");
    size_t n = h ? strcspn(h + 3, "/?#") : 0;
    if (!h || n + (size_t)(h + 3 - url) >= 256) return false;
    snprintf(origin, 256, "%.*s", (int)(h + 3 - url + (long)n), url);
    h += 3;
    return !strncmp(h, "127.0.0.1", 9) && (h[9] == ':' || h[9] == '/' || h[9] == '?' || !h[9]);      /* 写成 127.0.0.1.x.com、带用户名的都不算 */
}

static int one(call_t *c, const pn_http_req_t *q, const char *method, const char *url, bool with_head, bool with_body)
{
    CURL *e = curl_easy_init();
    struct curl_slist *hs = NULL;
    pn_stat_t st = { 0 };
    int r = PN_OK;
    if (with_head && q->headers) for (const char *p = q->headers; *p; ) {
        size_t n = strcspn(p, "\r\n");
        char line[2048];
        if (n && n < sizeof line) { snprintf(line, sizeof line, "%.*s", (int)n, p); hs = curl_slist_append(hs, line); }
        p += n;
        p += strspn(p, "\r\n");
    }
    hs = curl_slist_append(hs, "Expect:");
    curl_easy_setopt(e, CURLOPT_URL, url);
    curl_easy_setopt(e, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(e, CURLOPT_USERAGENT, "PISEN-Next");
    curl_easy_setopt(e, CURLOPT_PROXY, "");                         /* 电脑上的代理不能替背夹做主 */
    curl_easy_setopt(e, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(e, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(e, CURLOPT_XFERINFOFUNCTION, on_tick);
    curl_easy_setopt(e, CURLOPT_XFERINFODATA, c);
    curl_easy_setopt(e, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(e, CURLOPT_WRITEDATA, c);
    if (with_body && q->path) {
        if (sim_fs.stat_(NULL, q->vol, q->path, &st) || !(c->f = sim_fs.open(NULL, q->vol, q->path, PN_O_READ))) r = PN_E_NOTFOUND;
        curl_easy_setopt(e, CURLOPT_UPLOAD, 1L);
        curl_easy_setopt(e, CURLOPT_READFUNCTION, on_file);
        curl_easy_setopt(e, CURLOPT_READDATA, c);
        curl_easy_setopt(e, CURLOPT_INFILESIZE_LARGE, (curl_off_t)st.size);
    } else if (with_body && q->body_len) {
        curl_easy_setopt(e, CURLOPT_POSTFIELDS, (const char *)q->body);
        curl_easy_setopt(e, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)q->body_len);
    } else if (with_body && strcmp(method, "GET")) curl_easy_setopt(e, CURLOPT_POSTFIELDS, "");
    if (!strcmp(method, "HEAD")) curl_easy_setopt(e, CURLOPT_NOBODY, 1L);
    curl_easy_setopt(e, CURLOPT_CUSTOMREQUEST, method);
    curl_easy_setopt(e, CURLOPT_HTTPHEADER, hs);
    c->moved = sim_real(); c->last = 0; c->rsp->len = 0; c->err = 0; c->big = false; c->next[0] = 0;
    if (!r) {
        CURLcode k = curl_easy_perform(e);
        long code = 0;
        char *to = NULL;
        curl_easy_getinfo(e, CURLINFO_RESPONSE_CODE, &code);
        curl_easy_getinfo(e, CURLINFO_REDIRECT_URL, &to);
        c->rsp->status = (int)code;
        if (to && strlen(to) < sizeof c->next) snprintf(c->next, sizeof c->next, "%s", to);
        if (k) r = c->big ? PN_E_TOOBIG : c->err ? c->err : k == CURLE_ABORTED_BY_CALLBACK && !sim_going() ? PN_E_TIMEOUT : PN_E_LINK;
    }
    if (c->f) sim_fs.close(NULL, c->f);
    c->f = NULL;
    curl_slist_free_all(hs);
    curl_easy_cleanup(e);
    return r;
}

int sim_http(void *ctx, const pn_http_req_t *q, pn_http_rsp_t *rsp)
{
    (void)ctx;
    ON_WORKER();
    memset(rsp, 0, sizeof *rsp);
    if (!q->url || !q->method || strlen(q->url) >= 2048) return PN_E_ARG;
    if (!wifi_up()) return PN_E_LINK;
    char url[2048], method[8], from[256] = "", to[256] = "";
    snprintf(url, sizeof url, "%s", q->url);
    snprintf(method, sizeof method, "%s", q->method);
    call_t c = { .rsp = rsp, .timeout = q->timeout_ms ? q->timeout_ms : 15000 };
    bool head = true, body = true;
    int r = PN_E_LINK;
    is_local(url, from);
    for (int i = 0; i <= REDIRECTS; i++) {
        bool local = is_local(url, to);
        sim_log(PN_LOG_I, "http", "%s %.*s", method, (int)strcspn(url, "?"), url);      /* 问号后面可能有签名，不记 */
        if (!local && !g_opt.net) { sim_log(PN_LOG_W, "http", "没加 --net，只许访问 127.0.0.1"); r = PN_E_LINK; break; }
        if (strcmp(from, to)) head = false;                         /* 换了地方就不带原来的头，里面可能有令牌 */
        if ((r = one(&c, q, method, url, head, body))) break;
        int s = rsp->status;
        if (!c.next[0] || (s != 301 && s != 302 && s != 303 && s != 307 && s != 308)) break;
        if (!strncasecmp(url, "https:", 6) && strncasecmp(c.next, "https:", 6)) { r = PN_E_LINK; break; }       /* 不许从加密退回明文 */
        if (s == 303 || ((s == 301 || s == 302) && !strcmp(method, "POST"))) { snprintf(method, sizeof method, "GET"); body = false; }
        snprintf(url, sizeof url, "%s", c.next);
        if (i == REDIRECTS) r = PN_E_LINK;
    }
    if (r) { free(rsp->body); memset(rsp, 0, sizeof *rsp); }
    return r;
}
