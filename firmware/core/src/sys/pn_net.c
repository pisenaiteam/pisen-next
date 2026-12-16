/*
 * pn_net.c —— 背夹自己的 Wi-Fi：扫、连、记住最多 5 个、忘掉、断了怎么办。
 *
 * 分工（pn_port.h wifi_join 的说明）：平台只管眼前这一个，没连上、掉线后按 1 2 5 10 30 60 秒自己接着试。
 * 这里管「连哪个」：
 *   一轮 = 存着两个以上时先扫一遍，挑扫得到的、信号强的先连；只存了一个就直接连。
 *   一个最长 25 秒没连上换下一个；都不行就关掉 Wi-Fi 歇一会儿（1 分钟起，每次翻倍，最长 10 分钟）。
 *   歇着的时候不排定时器，借每分钟的 TICK 看到点没有：睡着的整机不用为它醒。点亮屏幕会早点再试；扫描看到存着的会马上去连。
 *   密码不对、又从没连上过的，不再自动试，等手机重新填；连上过的多半是信号差，照样接着试。
 *
 * 密码：只从手机来；存在小数据（kv）里，不进日志、埋点、画面，不回读，用完的缓冲当场抹掉。
 */
#include "pn_net_i.h"
#include "pn_diag_gen.h"
#include <string.h>

#define PN_TAG "net"

#define KV_KEY          "wifi"
#define KV_VER          1
#define KV_CAP          (2 + PN_MAX_WIFI * (3 + 32 + 64))       /* 497，小数据一个值最多 512 */
#define TRY_MS          25000               /* docs/05 wifi.join：最长 25 秒 */
#define AGAIN_MS        10000               /* 平台报了一次没连上以后，隔 1 秒、2 秒再试两次；新填的密码错三次它就不试了。再等这么久就够。待样机定 */
#define LOST_MS         60000               /* 平台前五次重连的间隔加起来 48 秒，都没成才换别的 */
#define SCAN_MS         25000               /* 平台自己 15 秒收口，前面可能还要等 Wi-Fi 打开或者手上这次连接结束 */
#define AP_FRESH_MS     30000               /* 这么久以内扫到的还能用。待样机定 */
#define REST_MIN_MS     60000               /* 调研 04 §2.10：冷却 60 秒，每次翻倍，最长 600 秒 */
#define REST_MAX_MS     600000
#define SAVE_RETRY_MS   1000

/* 没连上的原因。word 推给手机，和 events.json 的 codes.wifi 同名；plat 是平台报的原话（radio_util.c、radio_wifi.c，测试里对着它们核）。
 * 平台还有别的说法（路由器拒绝、连接超时、信号太弱…），那些没有对应的名字，原话照传，手机照着显示就行 */
static const struct { const char *word, *plat, *say; uint8_t code; } WHY[] = {
    { "psk",     "密码不对",       "密码不对，在手机 App 里重填", PN_TW_WIFI_PSK },
    { "nofound", "没找到这个网络", "附近找不到它",                PN_TW_WIFI_NOFOUND },
    { "no_ip",   "没拿到地址",     "连上了，但路由器没给地址",    PN_TW_WIFI_NO_IP },
    { "lost",    "lost",           "断开了",                      PN_TW_WIFI_LOST },       /* 用着用着断的，平台不给原话 */
    { "c6",      "Wi-Fi 打不开",   "无线没有回应",                PN_TW_WIFI_C6 },
};
#define NO_CIPHER "加密方式不支持"          /* 平台的原话。没给密码时 = 这个网络其实要密码 */
#define NO_ANSWER "连接超时"                /* 一直没有回音：用平台超时那句话 */

/* PN_BUS_WIFI 的 n 说好是 pn_wifi_st_t，这里直接放协议的枚举 */
_Static_assert((int)PNE_WIFI_ST_OFF == PN_WIFI_OFF && (int)PNE_WIFI_ST_IDLE == PN_WIFI_IDLE && (int)PNE_WIFI_ST_CONNECTING == PN_WIFI_CONNECTING
    && (int)PNE_WIFI_ST_UP == PN_WIFI_UP && (int)PNE_WIFI_ST_FAILED == PN_WIFI_FAILED, "两边的 Wi-Fi 状态编号要一样");

pn_net_st_t *pn_net_st(pn_core_t *c) { return pn_state(c, &pn_mod_net); }

const pn_m_net_t *pn_net(pn_core_t *c) { return &pn_net_st(c)->net; }

static void wash(void *p, size_t n) { volatile uint8_t *b = p; while (n--) *b++ = 0; }          /* 普通 memset 会被编译器省掉 */

int pn_net_find(const pn_net_st_t *s, const char *ssid)
{
    for (int i = 0; i < s->n; i++) if (!strcmp(s->sv[i].ssid, ssid)) return i;
    return -1;
}

const pn_ap_t *pn_net_ap(const pn_net_st_t *s, const char *ssid)
{
    for (int i = 0; i < s->n_ap; i++) if (!strcmp(s->ap[i].ssid, ssid)) return &s->ap[i];
    return NULL;
}

/* 显示得出来、手机也选得了的名字：1 到 32 字节的 UTF-8，没有换行这类控制字符（会把列表那一行撑坏） */
static bool name_ok(const char *v)
{
    size_t n = strlen(v);
    if (!n || n > 32 || !pn_utf8_valid(v, n)) return false;
    for (size_t i = 0; i < n; i++) if ((uint8_t)v[i] < 0x20 || v[i] == 0x7F) return false;
    return true;
}

/* ==================== 存 ==================== */

/* 版本、个数，然后每个：标记、名字长、密码长、名字、密码 */
static size_t pack(const pn_net_st_t *s, uint8_t *b)
{
    size_t n = 0;
    b[n++] = KV_VER; b[n++] = s->n;
    for (int i = 0; i < s->n; i++) {
        size_t a = strlen(s->sv[i].ssid), k = strlen(s->sv[i].psk);
        b[n++] = s->sv[i].flags; b[n++] = (uint8_t)a; b[n++] = (uint8_t)k;
        memcpy(b + n, s->sv[i].ssid, a); n += a;
        memcpy(b + n, s->sv[i].psk, k); n += k;
    }
    return n;
}

static bool unpack(pn_net_st_t *s, const uint8_t *b, size_t n)
{
    size_t at = 2;
    if (n < 2 || b[0] != KV_VER || b[1] > PN_MAX_WIFI) return false;
    for (int i = 0; i < b[1]; i++) {
        if (at + 3 > n) return false;
        uint8_t flags = b[at], a = b[at + 1], k = b[at + 2];
        at += 3;
        if (!a || a >= sizeof s->sv[i].ssid || k >= sizeof s->sv[i].psk || at + a + k > n) return false;
        s->sv[i].flags = flags;
        memcpy(s->sv[i].ssid, b + at, a); at += a;
        if (!name_ok(s->sv[i].ssid)) return false;
        memcpy(s->sv[i].psk, b + at, k); at += k;
        s->n = (uint8_t)(i + 1);
    }
    return true;
}

typedef struct { pn_core_t *c; uint32_t gen; bool tell; uint8_t buf[KV_CAP]; size_t n; int err; } job_t;

static void save(pn_core_t *c, void *arg);

static void save_work(void *arg) { job_t *j = arg; const pn_port_t *p = pn_port(j->c); j->err = p->kv->set(p->ctx, KV_KEY, j->buf, j->n); }

static void save_done(void *arg)
{
    job_t *j = arg; pn_core_t *c = j->c; pn_net_st_t *s = pn_net_st(c);
    s->saving = false;
    int err = j->gen == s->gen ? j->err : PN_OK;                /* 清空以前的那份，成没成都不管 */
    if (err) { PN_LOGE(c, "网络没存住：%s", pn_err_name(err)); s->dirty = true; s->tell |= j->tell; }
    if (j->tell && j->gen == s->gen) pn_trace(c, PN_T_WIFI_SAVE, !err, err ? err : s->n, 0);
    if (s->dirty) pn_timer_start(c, &s->t_save, err ? SAVE_RETRY_MS : 0, save, s);          /* 写的时候又改过 */
    if (s->settle && !s->dirty) { s->settle = false; pn_settling(c, "wifi", false); }
    wash(j, sizeof *j);
    pn_del(c, j);
}

static void save(pn_core_t *c, void *arg)
{
    pn_net_st_t *s = arg;
    s->dirty = true;
    if (s->saving) return;                                      /* 写完会接着写这次的 */
    job_t *j = pn_new(c, sizeof *j);
    if (j) {
        j->c = c; j->gen = s->gen; j->tell = s->tell; j->n = pack(s, j->buf);
        if (pn_job(c, PN_LANE_DATA, save_work, save_done, j) == PN_OK) { s->dirty = s->tell = false; s->saving = true; return; }
        wash(j, sizeof *j);
        pn_del(c, j);
    }
    pn_timer_start(c, &s->t_save, SAVE_RETRY_MS, save, s);      /* 线程忙 */
}

static void load(pn_core_t *c, pn_net_st_t *s)
{
    const pn_port_t *p = pn_port(c); uint8_t b[KV_CAP]; size_t n = sizeof b;
    if (p->kv->get(p->ctx, KV_KEY, b, &n) == PN_OK && !unpack(s, b, n)) PN_LOGE(c, "存着的网络坏了，认出来 %d 个", s->n);
    wash(b, sizeof b);
}

/* 挪到最前面 = 最近用过 */
static void to_front(pn_net_st_t *s, int i)
{
    pn_saved_t t = s->sv[i];
    memmove(&s->sv[1], &s->sv[0], sizeof s->sv[0] * (size_t)i);
    s->sv[0] = t;
    wash(&t, sizeof t);
}

static void drop(pn_net_st_t *s, int i)
{
    memmove(&s->sv[i], &s->sv[i + 1], sizeof s->sv[0] * (size_t)(s->n - i - 1));
    s->n--;
    wash(&s->sv[s->n], sizeof s->sv[0]);
}

/* ==================== 告诉别人 ==================== */

static void push_evt(pn_core_t *c, pn_net_st_t *s, bool scan)
{
    pn_p_wifi_evt_t o = { .net = s->net };
    cJSON *a = NULL;
    if (scan) {
        a = cJSON_CreateArray();
        for (int i = 0; i < s->n_ap; i++) {
            const pn_ap_t *x = &s->ap[i];
            pn_m_ap_t m = { .has = PN_M_AP_HAS_RSSI | PN_M_AP_HAS_LOCK | PN_M_AP_HAS_SAVED | PN_M_AP_HAS_UP, .rssi = x->rssi, .lock = x->lock,
                .saved = pn_net_find(s, x->ssid) >= 0, .up = s->mode == PN_NET_UP && !strcmp(x->ssid, s->cur) };
            PN_COPY(m.ssid, x->ssid);
            cJSON_AddItemToArray(a, pn_m_ap_enc(&m));
        }
        o.scan = a; o.has = PN_P_WIFI_EVT_HAS_SCAN;
    }
    pn_push(c, pn_p_wifi_evt_enc(&o), PN_P_WIFI_EVT_FLAGS, NULL, NULL);
}

static void touch(pn_core_t *c) { pn_touch_page(c, PN_PG_WIFI); pn_touch_ov(c, PN_OV_CC); }

/* 状态变了：算出给别人看的那一份，真的不一样才通知。信号强弱自己会晃，不算；地址换了要算，局域网直连靠它 */
static void set_mode(pn_core_t *c, pn_net_st_t *s, pn_net_mode_t m)
{
    static const uint8_t ST[] = { PNE_WIFI_ST_OFF, PNE_WIFI_ST_IDLE, PNE_WIFI_ST_CONNECTING, PNE_WIFI_ST_CONNECTING, PNE_WIFI_ST_UP, PNE_WIFI_ST_CONNECTING, PNE_WIFI_ST_FAILED };
    s->mode = m;
    bool busy = s->scanning || m == PN_NET_LOOK || m == PN_NET_TRY || m == PN_NET_LOST;
    if (busy != s->awake) { s->awake = busy; pn_no_sleep(c, "wifi", busy); }                /* 连到一半整机睡了，C6 那头就没人管了 */
    pn_m_net_t o = s->net;
    bool name = m >= PN_NET_TRY && s->cur[0], err = m != PN_NET_UP && m != PN_NET_OFF && s->err[0];
    o.st = m == PN_NET_REST && !name ? PNE_WIFI_ST_IDLE : ST[m];                            /* 存着的都不在附近，谈不上「没连成」 */
    if (m != PN_NET_UP) { o.ip[0] = 0; o.rssi = 0; o.has &= ~(uint64_t)(PN_M_NET_HAS_IP | PN_M_NET_HAS_RSSI); }
    PN_COPY(o.ssid, name ? s->cur : "");
    PN_COPY(o.err, err ? s->err : "");
    o.has = (o.has & (PN_M_NET_HAS_IP | PN_M_NET_HAS_RSSI)) | (name ? PN_M_NET_HAS_SSID : 0) | (err ? PN_M_NET_HAS_ERR : 0);
    bool diff = o.st != s->net.st || strcmp(o.ssid, s->net.ssid) || strcmp(o.err, s->net.err) || strcmp(o.ip, s->told_ip);
    s->net = o;
    PN_COPY(s->told_ip, o.ip);
    touch(c);
    if (!diff) return;
    pn_bus(c, PN_BUS_WIFI, o.st, NULL);
    pn_state_dirty(c);
    pn_touch_sys(c);                                            /* 菜单栏上的 Wi-Fi 小标 */
    push_evt(c, s, false);
}

/* ==================== 没连上的原因 ==================== */

static int why_at(const char *err)
{
    for (int i = 0; i < (int)PN_ARRAY_LEN(WHY); i++) if (!strcmp(WHY[i].word, err) || !strcmp(WHY[i].plat, err)) return i;
    return -1;
}

const char *pn_net_why(const char *err) { int i = why_at(err); return i >= 0 ? WHY[i].say : err; }

static void take_err(pn_net_st_t *s, const char *plat)
{
    int i = why_at(plat), k = pn_net_find(s, s->cur);
    if (!strcmp(plat, NO_CIPHER) && k >= 0 && !s->sv[k].psk[0]) i = why_at("psk");
    PN_COPY(s->err, i >= 0 ? WHY[i].word : plat);
}

static void trace_fail(pn_core_t *c, const char *err)
{
    int i = why_at(err), code = i >= 0 ? WHY[i].code : PN_TW_WIFI_LOST;                     /* 其余几种的办法都是「靠近路由器再试」，归到它 */
    pn_trace(c, code == PN_TW_WIFI_NO_IP ? PN_T_WIFI_IP : PN_T_WIFI_JOIN, false, code, 0);
}

/* ==================== 扫 ==================== */

static void round_next(pn_core_t *c, pn_net_st_t *s);
static int  choose(const pn_net_st_t *s);
static void off_radio(pn_core_t *c) { const pn_port_t *p = pn_port(c); p->radio->wifi_leave(p->ctx); }

static void scan_end(pn_core_t *c, pn_net_st_t *s, int err)
{
    uint32_t op = s->op;
    pn_timer_stop(c, &s->t_scan);
    s->scanning = false; s->op = 0;
    s->ap_at = pn_now(c);
    if (err) s->n_ap = 0;                                       /* 以前扫到的也过时了 */
    if (op) { if (!err) push_evt(c, s, true); pn_op_done(c, op, PN_OP_WIFI_SCAN, err, NULL); }
    if (s->mode == PN_NET_LOOK || s->mode == PN_NET_REST) {     /* 歇着时看到存着的就去连，不用等到点 */
        s->seen = !err; s->tried = 0;
        if (s->mode == PN_NET_LOOK || (!err && choose(s) >= 0)) { round_next(c, s); return; }
    }
    if (s->mode == PN_NET_OFF || s->mode == PN_NET_IDLE || s->mode == PN_NET_REST) off_radio(c);    /* 只为看一眼开的，看完关掉 */
    set_mode(c, s, s->mode);                                    /* 可以睡了 */
}

static void scan_late(pn_core_t *c, void *arg)
{
    PN_LOGW(c, "扫描 %d 秒没有结果", SCAN_MS / 1000);
    scan_end(c, arg, PN_E_TIMEOUT);
}

int pn_net_scan(pn_core_t *c, pn_net_st_t *s)
{
    const pn_port_t *p = pn_port(c);
    if (s->scanning) return PN_OK;
    if (!pn_has(c, PN_CAP_WIFI) || s->down) return PN_E_UNSUPPORTED;
    if (pn_batt_crit(c) || pn_hot(c) || pn_wiping(c) || pn_ending(c)) return PN_E_STATE;
    int e = p->radio->wifi_scan(p->ctx);
    if (e) { PN_LOGW(c, "没扫成：%s", pn_err_name(e)); s->ap_at = pn_now(c); return e; }
    s->scanning = true;
    pn_timer_start(c, &s->t_scan, SCAN_MS, scan_late, s);
    set_mode(c, s, s->mode);
    return PN_OK;
}

/* 同名的取最强的一个，按信号从强到弱放，最多 PN_MAX_SCAN 个。隐藏的没有名字，在 name_ok 那里就不要了 */
static void take_aps(pn_net_st_t *s, const pn_ap_t *a, int n)
{
    s->n_ap = 0;
    for (int i = 0; a && i < n; i++) {
        pn_ap_t x = a[i]; int at;
        x.ssid[sizeof x.ssid - 1] = 0;
        if (!name_ok(x.ssid)) continue;
        for (at = 0; at < s->n_ap && strcmp(s->ap[at].ssid, x.ssid); at++) { }
        if (at < s->n_ap) {
            if (s->ap[at].rssi >= x.rssi) continue;
            memmove(&s->ap[at], &s->ap[at + 1], sizeof s->ap[0] * (size_t)(s->n_ap - at - 1));
            s->n_ap--;
        }
        for (at = 0; at < s->n_ap && s->ap[at].rssi >= x.rssi; at++) { }
        if (at >= PN_MAX_SCAN) continue;
        int keep = PN_MIN(s->n_ap, PN_MAX_SCAN - 1);
        memmove(&s->ap[at + 1], &s->ap[at], sizeof s->ap[0] * (size_t)(keep - at));
        s->ap[at] = x;
        s->n_ap = (uint8_t)(keep + 1);
    }
}

/* ==================== 连哪个 ==================== */

/* 现在许不许用 Wi-Fi。没电时只保录音；太热时先停上网 */
static bool allowed(pn_core_t *c, const pn_net_st_t *s)
{
    return pn_set(c)->wifi_on && pn_has(c, PN_CAP_WIFI) && !s->down && !pn_batt_crit(c) && !pn_hot(c) && !pn_wiping(c) && !pn_ending(c);
}

static int usable(const pn_net_st_t *s) { int n = 0; for (int i = 0; i < s->n; i++) n += !(s->sv[i].flags & PN_NET_BAD); return n; }

/* 这一轮接着试哪个。扫成了：信号强的在前，隐藏的排最后；没扫：按最近用过的顺序 */
static int choose(const pn_net_st_t *s)
{
    int best = -1, power = -129;
    for (int i = 0; i < s->n; i++) {
        if (s->tried >> i & 1 || s->sv[i].flags & PN_NET_BAD) continue;
        if (!s->seen) return i;
        const pn_ap_t *a = pn_net_ap(s, s->sv[i].ssid);
        int r = a ? a->rssi : -128;
        if ((a || s->sv[i].flags & PN_NET_HIDDEN) && r > power) { best = i; power = r; }
    }
    return best;
}

static void stop(pn_core_t *c, pn_net_st_t *s, pn_net_mode_t m)
{
    pn_timer_stop(c, &s->t_try);
    s->tried = 0;
    off_radio(c);
    set_mode(c, s, m);
}

static void give_up(pn_core_t *c, void *arg);

static bool join(pn_core_t *c, pn_net_st_t *s, int i)
{
    const pn_port_t *p = pn_port(c); const pn_saved_t *v = &s->sv[i];
    s->tried |= (uint8_t)(1u << i);
    s->err[0] = 0;
    PN_COPY(s->cur, v->ssid);
    int e = p->radio->wifi_join(p->ctx, v->ssid, v->psk, v->flags & PN_NET_HIDDEN);
    if (e) { PN_LOGW(c, "没法连：%s", pn_err_name(e)); PN_COPY(s->err, "c6"); return false; }
    pn_timer_start(c, &s->t_try, TRY_MS, give_up, s);
    set_mode(c, s, PN_NET_TRY);
    return true;
}

/* 这一轮接着试下一个；没有了就歇着 */
static void round_next(pn_core_t *c, pn_net_st_t *s)
{
    if (!allowed(c, s)) { s->err[0] = 0; stop(c, s, PN_NET_OFF); return; }
    if (!usable(s)) { stop(c, s, s->err[0] ? PN_NET_REST : PN_NET_IDLE); return; }          /* 有原因 = 刚试过的密码不对，要一直看得到 */
    for (int i; (i = choose(s)) >= 0;) if (join(c, s, i)) return;
    if (!s->tried) { s->cur[0] = 0; PN_COPY(s->err, "nofound"); }       /* 扫过了，存着的一个都不在附近 */
    s->rest_ms = s->rest_ms ? PN_MIN(s->rest_ms * 2, REST_MAX_MS) : REST_MIN_MS;
    s->rest_at = pn_now(c);
    stop(c, s, PN_NET_REST);
}

/* 从头来一轮 */
static void round_begin(pn_core_t *c, pn_net_st_t *s)
{
    s->tried = 0; s->seen = false;
    if (allowed(c, s) && usable(s) > 1) {
        if (s->ap_at && pn_now(c) - s->ap_at < AP_FRESH_MS && s->n_ap) s->seen = true;
        else if (pn_net_scan(c, s) == PN_OK) { set_mode(c, s, PN_NET_LOOK); return; }
    }
    round_next(c, s);
}

static void give_up(pn_core_t *c, void *arg)
{
    pn_net_st_t *s = arg; bool lost = s->mode == PN_NET_LOST; int i = pn_net_find(s, s->cur);
    if (!s->err[0]) PN_COPY(s->err, lost ? "lost" : NO_ANSWER);
    if (!lost) trace_fail(c, s->err);                           /* 断的那一刻已经记过了 */
    if (i >= 0 && !strcmp(s->err, "psk") && !(s->sv[i].flags & PN_NET_GOOD)) { s->sv[i].flags |= PN_NET_BAD; save(c, s); }
    off_radio(c);                                               /* 不然挑别的时候，平台还在后台连它 */
    set_mode(c, s, PN_NET_REST);                                /* 先把「这个没连上」说出去，再去试下一个 */
    if (lost) round_begin(c, s); else round_next(c, s);         /* 断了一分钟没接上，多半是换了地方 */
}

/* 情况变好了（无线能用了、打开开关、充上电、点亮屏幕），没在连就从头来一轮 */
static void kick(pn_core_t *c, pn_net_st_t *s)
{
    if (s->mode != PN_NET_OFF && s->mode != PN_NET_IDLE && s->mode != PN_NET_REST) return;
    s->rest_ms = 0;
    round_begin(c, s);
}

/* 指名连这一个。不行再按老办法试别的 */
static void join_named(pn_core_t *c, pn_net_st_t *s, int i)
{
    pn_timer_stop(c, &s->t_try);
    s->tried = 0; s->seen = false; s->rest_ms = 0;
    if (!join(c, s, i)) round_next(c, s);
}

/* 该关就关，该开就开。开关、电量、温度、能力变了都走这里 */
static void check(pn_core_t *c, pn_net_st_t *s)
{
    if (allowed(c, s)) { if (s->mode == PN_NET_OFF) kick(c, s); }
    else if (s->mode != PN_NET_OFF) { s->err[0] = 0; stop(c, s, PN_NET_OFF); }
}

static void on_up(pn_core_t *c, pn_net_st_t *s, const pn_ev_t *ev)
{
    bool first = s->mode != PN_NET_UP; int i = pn_net_find(s, s->cur);
    s->net.rssi = ev->u.wifi.rssi; PN_COPY(s->net.ip, ev->u.wifi.ip);
    s->net.has |= PN_M_NET_HAS_RSSI | (s->net.ip[0] ? PN_M_NET_HAS_IP : 0);
    if (first) {
        pn_timer_stop(c, &s->t_try);
        s->tried = 0; s->rest_ms = 0; s->err[0] = 0;
        pn_trace(c, PN_T_WIFI_JOIN, true, ev->u.wifi.rssi, 0);                              /* 频道平台没报 */
        pn_trace(c, PN_T_WIFI_IP, true, 0, 0);
        uint8_t was = i >= 0 ? s->sv[i].flags : 0, now = (was & ~PN_NET_BAD) | PN_NET_GOOD;
        if (i > 0 || (i == 0 && now != was)) { s->sv[i].flags = now; to_front(s, i); save(c, s); }
    }
    set_mode(c, s, PN_NET_UP);
}

static void on_wifi(pn_core_t *c, pn_net_st_t *s, const pn_ev_t *ev)
{
    const char *err = ev->u.wifi.err;
    if (s->mode != PN_NET_TRY && s->mode != PN_NET_UP && s->mode != PN_NET_LOST) return;    /* 已经不要它了，迟到的消息 */
    if (ev->u.wifi.ssid[0] && strcmp(ev->u.wifi.ssid, s->cur)) return;                      /* 上一个网络的 */
    if (ev->u.wifi.st == PN_WIFI_UP) { on_up(c, s, ev); return; }
    if (err[0]) take_err(s, err);
    if (s->mode == PN_NET_UP) {                                                             /* 平台会自己重连，给它一分钟 */
        if (!err[0]) PN_COPY(s->err, "lost");
        trace_fail(c, s->err);
        pn_timer_start(c, &s->t_try, LOST_MS, give_up, s);
        set_mode(c, s, PN_NET_LOST);
        return;
    }
    /* 同一个原因平台只报一次，自己接着试。原因先让手机和屏上看到，等它再试两次 */
    if (s->mode == PN_NET_TRY && ev->u.wifi.st == PN_WIFI_FAILED && pn_now(c) + AGAIN_MS < s->t_try.at) pn_timer_start(c, &s->t_try, AGAIN_MS, give_up, s);
    set_mode(c, s, s->mode);
}

/* ==================== 手机来的操作 ==================== */

static int op_scan(pn_core_t *c, void *st, pn_rpc_t *r)
{
    pn_net_st_t *s = st;
    int e = pn_net_scan(c, s);
    if (e == PN_E_STATE && pn_batt_crit(c)) r->err = PN_ERR_LOW_BATT;
    if (e) return e;
    if (!s->op) s->op = pn_op_new(c);                           /* 正在扫就合成一次，给同一个编号 */
    pn_r_wifi_scan_t o = { .op_id = s->op };
    r->rsp = pn_r_wifi_scan_enc(&o);
    return PN_OK;
}

static int op_list(pn_core_t *c, void *st, pn_rpc_t *r)
{
    pn_net_st_t *s = st; pn_r_wifi_list_t o = { .net = s->net, .n_saved = s->n };
    for (int i = 0; i < s->n; i++) {
        pn_m_ap_t *m = &o.saved[i]; const pn_ap_t *a = pn_net_ap(s, s->sv[i].ssid);
        PN_COPY(m->ssid, s->sv[i].ssid);
        m->has = PN_M_AP_HAS_SAVED | PN_M_AP_HAS_UP | PN_M_AP_HAS_LOCK;
        m->saved = true; m->lock = s->sv[i].psk[0] != 0;
        m->up = s->mode == PN_NET_UP && !strcmp(m->ssid, s->cur);
        if (a) { m->rssi = a->rssi; m->has |= PN_M_AP_HAS_RSSI; }
    }
    r->rsp = pn_r_wifi_list_enc(&o);
    return PN_OK;
}

/* 解码会把超长的名字截短，截短了就不是那个网络了，所以看原文 */
static bool ssid_ok(const cJSON *req) { return name_ok(pn_js(req, "ssid", "")); }

/* 空 = 没有密码；8–63 个可见字符；或者 64 位十六进制的密钥 */
static bool psk_ok(const cJSON *req)
{
    const char *v = pn_js(req, "psk", ""); size_t n = strlen(v); uint8_t key[32];
    if (!n) return true;
    if (n == 64) { bool ok = pn_unhex(key, sizeof key, v); wash(key, sizeof key); return ok; }
    if (n < 8 || n > 63) return false;
    for (size_t i = 0; i < n; i++) if ((uint8_t)v[i] < 0x20 || (uint8_t)v[i] > 0x7E) return false;
    return true;
}

static int put(pn_core_t *c, pn_net_st_t *s, pn_rpc_t *r, pn_q_wifi_set_t *q)
{
    r->field = pn_q_wifi_set_dec(r->req, q);
    if (!r->field) r->field = !ssid_ok(r->req) ? "ssid" : !psk_ok(r->req) ? "psk" : NULL;
    if (r->field) return PN_E_ARG;
    if (pn_wiping(c)) return PN_E_STATE;
    bool given = q->has & PN_Q_WIFI_SET_HAS_PSK;
    int i = pn_net_find(s, q->ssid); const pn_ap_t *a = pn_net_ap(s, q->ssid);
    const char *psk = given ? q->psk : i >= 0 ? s->sv[i].psk : "";                          /* 没带密码 = 用存着的 */
    if (a && a->lock && !psk[0]) { r->field = "psk"; return PN_E_ARG; }                     /* 明明要密码又没有 */
    if (i < 0) {
        if (s->n == PN_MAX_WIFI) drop(s, s->n - 1);                                         /* 满了挤掉最久没用的 */
        i = s->n++;
        PN_COPY(s->sv[i].ssid, q->ssid);
    }
    pn_saved_t *v = &s->sv[i];
    if (given && strcmp(v->psk, q->psk)) { wash(v->psk, sizeof v->psk); PN_COPY(v->psk, q->psk); v->flags &= ~PN_NET_GOOD; }
    if (q->has & PN_Q_WIFI_SET_HAS_HIDDEN) v->flags = (v->flags & ~PN_NET_HIDDEN) | (q->hidden ? PN_NET_HIDDEN : 0);
    v->flags &= ~PN_NET_BAD;
    to_front(s, i);
    s->tell = true;
    save(c, s);
    PN_LOGI(c, "存下一个网络，现在有 %d 个", s->n);
    if (!pn_set(c)->wifi_on) {                                                              /* 手机让连，就是要开 */
        pn_m_settings_t p = { .has = PN_M_SETTINGS_HAS_WIFI_ON, .wifi_on = true };
        pn_set_change(c, &p, NULL);
    }
    if (allowed(c, s)) join_named(c, s, 0); else touch(c);                                  /* 没电、太热：先存着，好了会自己连 */
    return PN_OK;
}

static int op_set(pn_core_t *c, void *st, pn_rpc_t *r)
{
    pn_q_wifi_set_t q;
    int e = put(c, st, r, &q);
    wash(&q, sizeof q);
    return e;
}

static void forget(pn_core_t *c, pn_net_st_t *s, int i)
{
    bool cur = !strcmp(s->sv[i].ssid, s->cur), busy = s->mode == PN_NET_TRY || s->mode == PN_NET_UP || s->mode == PN_NET_LOST;
    drop(s, i);
    save(c, s);
    s->tried = 0;                                                                           /* 后面的往前挪了，位对不上 */
    if (!cur) {
        if (s->mode == PN_NET_TRY) s->tried = (uint8_t)(1u << pn_net_find(s, s->cur));
        touch(c);
        return;
    }
    s->cur[0] = s->err[0] = 0;
    if (busy) { stop(c, s, PN_NET_IDLE); kick(c, s); }                                      /* 断开它，看看还有没有别的 */
    else set_mode(c, s, s->mode == PN_NET_REST && !usable(s) ? PN_NET_IDLE : s->mode);
}

static int op_del(pn_core_t *c, void *st, pn_rpc_t *r)
{
    pn_net_st_t *s = st; pn_q_wifi_del_t q;
    PN_DEC(r, wifi_del, &q);
    if (!ssid_ok(r->req)) { r->field = "ssid"; return PN_E_ARG; }
    int i = pn_net_find(s, q.ssid);
    if (i < 0) return PN_E_NOTFOUND;
    forget(c, s, i);
    return PN_OK;
}

/* ==================== 在屏上点 ==================== */

static void forget_yes(pn_core_t *c, void *arg, bool yes)
{
    pn_net_st_t *s = pn_net_st(c); char *ssid = arg;
    int i = yes ? pn_net_find(s, ssid) : -1;
    if (i >= 0) forget(c, s, i);
    pn_del(c, ssid);
}

static void phone_yes(pn_core_t *c, void *arg, bool yes)
{
    char *ssid = arg, to[PN_S_HEAD];
    if (yes && pn_linked(c)) {
        PN_FMT(to, "wifi:%s", ssid);                                                        /* docs/02 第 13 节：手机弹出输密码那一页 */
        if (pn_act_do(c, PNE_RUN_OPEN_PHONE, NULL, NULL, to, true) < 0) pn_fx(c, PN_HAP_EDGE);
    }
    pn_del(c, ssid);
}

static char *keep(pn_core_t *c, const char *ssid) { char *p = pn_new(c, PN_S_ID); if (p) pn_copy(p, ssid, PN_S_ID); return p; }

static void forget_ask(pn_core_t *c, pn_net_st_t *s, const char *ssid)
{
    char title[PN_S_HEAD], *arg;
    if (pn_net_find(s, ssid) < 0 || !(arg = keep(c, ssid))) { pn_fx(c, PN_HAP_EDGE); return; }
    PN_FMT(title, "忘掉「%s」？", ssid);
    pn_confirm(c, &(pn_confirm_t){ .tone = PN_TONE_WARN, .icon = PN_IC_WIFI, .kicker = "网络", .title = title, .body = "以后不再自动连它。要再连，得在手机 App 里重新填密码。", .yes = "忘掉", .no = "取消", .fn = forget_yes, .arg = arg });
}

static void phone_ask(pn_core_t *c, const char *ssid, bool bad)
{
    char body[PN_S_BODY], *arg = keep(c, ssid); bool on = pn_linked(c);
    if (!arg) { pn_fx(c, PN_HAP_EDGE); return; }
    PN_FMT(body, "「%s」%s。%s", ssid, bad ? "的密码不对" : "还没存过", on ? "密码在手机 App 里填，填好背夹会自己连上" : "先连上手机，在手机 App 的「背夹 Wi-Fi」里选它、填密码");
    pn_confirm(c, &(pn_confirm_t){ .tone = PN_TONE_ACCENT, .icon = PN_IC_LOCK, .kicker = "网络", .title = "要在手机上填密码", .body = body, .yes = on ? "在手机上打开" : "知道了", .no = on ? "取消" : NULL, .fn = phone_yes, .arg = arg });
}

/* 点了网络列表里的一行 */
static void pick(pn_core_t *c, pn_net_st_t *s, const char *ssid)
{
    int i = pn_net_find(s, ssid);
    if (!ssid[0]) return;
    if (i < 0 || s->sv[i].flags & PN_NET_BAD) { phone_ask(c, ssid, i >= 0); return; }
    if (s->mode == PN_NET_UP && !strcmp(ssid, s->cur)) { forget_ask(c, s, ssid); return; }  /* 已经连着，再点就是不想要了 */
    if (!allowed(c, s)) { pn_fx(c, PN_HAP_EDGE); return; }
    join_named(c, s, i);
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in)
{
    pn_net_st_t *s = st;
    switch (in->type) {
    case PN_IN_WIFI_SCAN: if (pn_set(c)->wifi_on && pn_net_scan(c, s)) pn_fx(c, PN_HAP_EDGE); return true;      /* 控制中心一打开网络那一面就会发一次，开关关着时不必扫 */
    case PN_IN_WIFI_JOIN: pick(c, s, in->s); return true;
    case PN_IN_WIFI_FORGET: forget_ask(c, s, in->s); return true;
    default: return false;
    }
}

static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms)
{
    if (g != PN_G_LEFT || !pn_set(c)->wifi_on) return false;
    if (pn_net_scan(c, st)) pn_fx(c, PN_HAP_EDGE);
    return true;
}

/* ==================== 模块 ==================== */

static int init(pn_core_t *c, void *st)
{
    pn_net_st_t *s = st;
    load(c, s);
    pn_rpc_on(c, PN_OP_WIFI_SCAN, op_scan, s);
    pn_rpc_on(c, PN_OP_WIFI_LIST, op_list, s);
    pn_rpc_on(c, PN_OP_WIFI_SET, op_set, s);
    pn_rpc_on(c, PN_OP_WIFI_DEL, op_del, s);
    return PN_OK;
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    pn_net_st_t *s = st;
    switch (ev->type) {
    case PN_EV_WIFI: on_wifi(c, s, ev); break;
    case PN_EV_WIFI_SCAN:
        take_aps(s, ev->u.scan.aps, ev->u.scan.n);                                          /* 数组马上要被释放，当场抄走 */
        scan_end(c, s, PN_OK);                                                              /* 等过了头才到的也有用：单子是新的，存着的在附近就去连 */
        break;
    case PN_EV_THERMAL: check(c, s); break;                                                 /* power 排在前面，已经记下来了 */
    case PN_EV_RADIO_LOST:                                                                  /* 连它的手机也一起断了，等它报到再说 */
        s->down = true;
        if (s->mode == PN_NET_UP || s->mode == PN_NET_TRY) trace_fail(c, "c6");
        if (s->scanning) scan_end(c, s, PN_E_LINK);
        check(c, s);
        touch(c);
        break;
    case PN_EV_RADIO_BOOT:
        s->down = false;
        check(c, s);                                                                        /* 没报过丢失也会再报到一次（平台重新对状态），那时 Wi-Fi 没断，不用动 */
        touch(c);
        break;
    default: break;
    }
}

static void timers_off(pn_core_t *c, pn_net_st_t *s) { pn_timer_stop(c, &s->t_try); pn_timer_stop(c, &s->t_scan); pn_timer_stop(c, &s->t_auto); }

static void wipe(pn_core_t *c, pn_net_st_t *s)
{
    uint32_t gen = s->gen + 1; bool saving = s->saving, awake = s->awake, settle = s->settle, down = s->down;
    timers_off(c, s); pn_timer_stop(c, &s->t_save);
    wash(s, sizeof *s);
    s->gen = gen; s->saving = saving; s->down = down;
    s->settle = saving;                                                                     /* 正在写的那份落了地，才许清小数据 */
    if (saving != settle) pn_settling(c, "wifi", saving);
    if (awake) pn_no_sleep(c, "wifi", false);
    off_radio(c);
    pn_bus(c, PN_BUS_WIFI, PNE_WIFI_ST_OFF, NULL);
    touch(c);
}

/* 一轮都没连上，等着再来一轮 */
static bool resting(const pn_net_st_t *s) { return s->mode == PN_NET_REST && usable(s); }

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    pn_net_st_t *s = st; int64_t now = pn_now(c);
    switch (b->id) {
    case PN_BUS_CAP: if (b->n == PN_CAP_WIFI) { check(c, s); touch(c); } break;
    case PN_BUS_SETTINGS: if (b->n == PN_SET_WIFI_ON || !b->n) { check(c, s); touch(c); } break;
    case PN_BUS_BATT: check(c, s); break;
    case PN_BUS_TICK_MIN:
        check(c, s);
        if (resting(s) && now - s->rest_at >= s->rest_ms) round_begin(c, s);
        break;
    case PN_BUS_SCREEN: if (b->n == PN_SCR_ON && resting(s) && now - s->rest_at >= REST_MIN_MS) kick(c, s); break;
    case PN_BUS_PAGE:
        if (b->n != PN_PG_WIFI || !allowed(c, s)) break;
        if (!s->ap_at || now - s->ap_at >= AP_FRESH_MS) pn_net_scan(c, s);                  /* 扫到存着的会自己去连 */
        else if (resting(s)) kick(c, s);
        break;
    case PN_BUS_WIPE: wipe(c, s); break;
    case PN_BUS_POWER_OFF:
        timers_off(c, s);
        check(c, s);
        if ((s->dirty || s->saving) && !s->settle) { s->settle = true; pn_settling(c, "wifi", true); if (s->dirty) save(c, s); }
        break;
    default: break;
    }
}

static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov) { if (page == PN_PG_WIFI) pn_net_fill(c, st, &m->list); }

const pn_module_t pn_mod_net = {
    .name = "net", .state_size = sizeof(pn_net_st_t), .pages = 1ULL << PN_PG_WIFI,
    .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = fill,
};
