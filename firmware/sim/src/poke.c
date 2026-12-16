/*
 * poke.c —— POST /port：在该在的线程里直接叫一个平台函数，把返回值拿回来。
 *
 * 给测试用。核心里用到某个平台函数的模块可能还没写好，而且「没同步的写入断电就丢」「麦录到了什么」这类事，
 * 隔着业务也测不准。业务流程的测试不要走这里，走 /key /touch 和手机那头。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pn_diag_gen.h"
#include "pn_internal.h"
#include "sim_io.h"

/* q、a 都是自己的一份：等到一半整机重启，工人线程可能还拿着它们 */
typedef struct { cJSON *q, *a; int (*fn)(const cJSON *q, cJSON *a); int r; atomic_bool fin; } job_t;

static const char *S(const cJSON *q, const char *k) { const char *v = cJSON_GetStringValue(cJSON_GetObjectItem(q, k)); return v ? v : ""; }
static double N(const cJSON *q, const char *k, double def) { const cJSON *v = cJSON_GetObjectItem(q, k); return cJSON_IsNumber(v) ? v->valuedouble : def; }
static bool B(const cJSON *q, const char *k) { return cJSON_IsTrue(cJSON_GetObjectItem(q, k)); }
static void out(cJSON *a, const char *k, double v) { cJSON_AddNumberToObject(a, k, v); }

/* text 原样，hex 解开。用完要 free */
static uint8_t *bytes(const cJSON *q, size_t *n)
{
    const char *h = S(q, "hex"), *t = S(q, "text");
    uint8_t *d = malloc(strlen(h) / 2 + strlen(t) + 1);
    *n = strlen(h) / 2;
    if (*n) { if (!pn_unhex(d, *n, h)) *n = 0; }
    else memcpy(d, t, *n = strlen(t));
    return d;
}
static void out_hex(cJSON *a, const char *k, const void *d, size_t n)
{
    char *h = malloc(n * 2 + 1);
    h[0] = 0;
    if (n) pn_hex(h, d, n);
    if (k) cJSON_AddStringToObject(a, k, h); else cJSON_AddItemToArray(a, cJSON_CreateString(h));
    free(h);
}

/* ==================== 文件 [工人] ==================== */

static pn_file_t *s_f[8];
static pn_vol_t vol(const cJSON *q) { return !strcmp(S(q, "vol"), "sd") ? PN_VOL_SD : PN_VOL_DATA; }
static pn_file_t **fh(const cJSON *q) { return &s_f[(int)N(q, "h", 0) & 7]; }

static int f_mount(const cJSON *q, cJSON *a) { (void)a; return sim_fs.mount(NULL, vol(q)); }
static int f_unmount(const cJSON *q, cJSON *a) { (void)a; return sim_fs.unmount(NULL, vol(q)); }
static int f_space(const cJSON *q, cJSON *a)
{
    uint64_t t = 0, f = 0;
    int r = sim_fs.space(NULL, vol(q), &t, &f);
    out(a, "total", (double)t);
    out(a, "free", (double)f);
    return r;
}
static int f_open(const cJSON *q, cJSON *a)
{
    const char *m = S(q, "mode");
    int h = 0;
    while (h < 8 && s_f[h]) h++;
    if (h == 8) return PN_E_NOMEM;
    s_f[h] = sim_fs.open(NULL, vol(q), S(q, "path"), !strcmp(m, "w") ? PN_O_WRITE : !strcmp(m, "a") ? PN_O_APPEND : !strcmp(m, "rw") ? PN_O_RDWR : PN_O_READ);
    out(a, "h", h);
    return s_f[h] ? PN_OK : PN_E_NOTFOUND;
}
static int f_write(const cJSON *q, cJSON *a)
{
    (void)a;
    size_t n;
    uint8_t *d = bytes(q, &n);
    int r = *fh(q) ? sim_fs.write(NULL, *fh(q), d, n) : PN_E_STATE;
    free(d);
    return r;
}
static int f_read(const cJSON *q, cJSON *a)
{
    size_t n = (size_t)N(q, "n", 4096);
    uint8_t *d = malloc(n + 1);
    int r = *fh(q) ? sim_fs.read(NULL, *fh(q), d, n) : PN_E_STATE;
    out_hex(a, "hex", d, r > 0 ? (size_t)r : 0);
    free(d);
    return r;
}
static int f_seek(const cJSON *q, cJSON *a) { (void)a; return *fh(q) ? sim_fs.seek(NULL, *fh(q), (uint32_t)N(q, "off", 0)) : PN_E_STATE; }
static int f_sync(const cJSON *q, cJSON *a) { (void)a; return *fh(q) ? sim_fs.sync(NULL, *fh(q)) : PN_E_STATE; }
static int f_close(const cJSON *q, cJSON *a)
{
    (void)a;
    pn_file_t *f = *fh(q);
    *fh(q) = NULL;
    return f ? sim_fs.close(NULL, f) : PN_E_STATE;
}
static int f_rename(const cJSON *q, cJSON *a) { (void)a; return (B(q, "over") ? sim_fs.replace : sim_fs.rename_)(NULL, vol(q), S(q, "path"), S(q, "to")); }
static int f_unlink(const cJSON *q, cJSON *a) { (void)a; return sim_fs.unlink_(NULL, vol(q), S(q, "path")); }

/* ==================== 升级、自检、网络 [工人] ==================== */

static int o_begin(const cJSON *q, cJSON *a)
{
    uint32_t off = (uint32_t)N(q, "off", 0);
    int r = sim_ota.begin(NULL, (int)N(q, "target", 1), (uint32_t)N(q, "size", 0), &off);
    out(a, "off", off);
    return r;
}
static int o_write(const cJSON *q, cJSON *a)
{
    (void)a;
    size_t n;
    uint8_t *d = bytes(q, &n);
    int r = sim_ota.write(NULL, (uint32_t)N(q, "off", 0), d, n);
    free(d);
    return r;
}
static int o_finish(const cJSON *q, cJSON *a) { (void)a; uint8_t h[32] = { 0 }; pn_unhex(h, 32, S(q, "sha256")); return sim_ota.finish(NULL, h); }
static int o_apply(const cJSON *q, cJSON *a) { (void)q; (void)a; return sim_ota.apply(NULL); }
static int o_abort(const cJSON *q, cJSON *a) { (void)q; (void)a; return sim_ota.abort(NULL); }
static int o_confirm(const cJSON *q, cJSON *a) { (void)q; (void)a; return sim_ota.confirm(NULL); }
static int o_on_trial(const cJSON *q, cJSON *a) { (void)q; (void)a; return sim_ota.on_trial(NULL); }

static int d_run(const cJSON *q, cJSON *a)
{
    static const char *const ST[] = { "none", "pass", "fail", "absent", "skip", "human", "running" };
    pn_diag_raw_t m;
    int r = sim_diag.run(NULL, S(q, "id"), &m), i = pn_diag_find(S(q, "id"));
    if (r) return r;
    out(a, "val", (double)m.val);
    out(a, "val2", (double)m.val2);
    cJSON_AddStringToObject(a, "st", ST[m.st]);
    cJSON_AddStringToObject(a, "judge", ST[pn_diag_judge(i, (pn_diag_st_t)m.st, m.val)]);      /* 按总表的上下限复核以后 */
    cJSON_AddStringToObject(a, "extra", m.extra);
    return r;
}
static int d_crash(const cJSON *q, cJSON *a)
{
    (void)q;
    pn_crash_t c;
    int r = sim_diag.crash(NULL, &c);
    if (r) return r;
    cJSON_AddStringToObject(a, "why", c.why);
    cJSON_AddStringToObject(a, "ver", c.ver);
    out(a, "at", (double)c.at);
    out(a, "size", c.size);
    return r;
}

static int n_http(const cJSON *q, cJSON *a)
{
    size_t n;
    uint8_t *d = bytes(q, &n);
    const char *path = S(q, "path"), *m = S(q, "method");
    pn_http_rsp_t p;
    pn_http_req_t h = { .method = *m ? m : "GET", .url = S(q, "url"), .headers = S(q, "headers"), .body = d, .body_len = n, .vol = vol(q), .path = *path ? path : NULL, .timeout_ms = (uint32_t)N(q, "timeout_ms", 0) };
    int r = sim_http(NULL, &h, &p);
    out(a, "status", p.status);
    out(a, "len", (double)p.len);
    cJSON_AddStringToObject(a, "body", p.body ? p.body : "");
    free(p.body);
    free(d);
    return r;
}

/* ==================== 无线 [核心] ==================== */

static int r_send(const cJSON *q, cJSON *a)                         /* 连着发 count 帧，直到满。每帧开头 4 字节是编号 */
{
    int n = PN_MAX(4, (int)N(q, "n", 244)), count = (int)N(q, "count", 1), k = 0, r = PN_OK;
    uint32_t no = (uint32_t)N(q, "no", 0);
    uint8_t *d = calloc(1, (size_t)n);
    for (; k < count && !r; k++) {
        memcpy(d, &no, 4);
        if ((r = sim_radio.send(NULL, (uint8_t)N(q, "conn", 0), (uint8_t)N(q, "chan", PN_CH_BULK_TX), d, (size_t)n))) break;
        no++;
    }
    free(d);
    out(a, "sent", k);
    return r;
}
static int r_room(const cJSON *q, cJSON *a) { (void)a; return sim_radio.room(NULL, (uint8_t)N(q, "conn", 0)); }
static int r_cache(const cJSON *q, cJSON *a) { (void)a; const char *t = S(q, "text"); return sim_radio.cache(NULL, (uint8_t)N(q, "conn", 0), (uint8_t)N(q, "chan", 1), t, strlen(t)); }
static int r_close(const cJSON *q, cJSON *a) { (void)a; return sim_radio.close(NULL, (uint8_t)N(q, "conn", 0)); }
static int r_adv(const cJSON *q, cJSON *a) { (void)a; return sim_radio.adv(NULL, (pn_adv_t)N(q, "mode", 0), (uint8_t)N(q, "flags", 0), (const uint8_t[]){ 0x4E, 0x1A }, "PISEN 4E1A", (uint16_t)N(q, "seconds", 0)); }
static int r_window(const cJSON *q, cJSON *a) { (void)a; return sim_radio.pair_window(NULL, B(q, "on"), (uint8_t)N(q, "conn", 0xFF), (uint16_t)N(q, "seconds", 0)); }
static int r_numcmp(const cJSON *q, cJSON *a) { (void)a; return sim_radio.numcmp(NULL, (uint8_t)N(q, "conn", 0), B(q, "ok")); }
static int r_bond_clear(const cJSON *q, cJSON *a) { (void)a; return sim_radio.bond_clear(NULL, (uint8_t)N(q, "keep", 0xFF)); }
static int r_rotate(const cJSON *q, cJSON *a) { (void)q; (void)a; return sim_radio.addr_rotate(NULL); }
static int r_alarm(const cJSON *q, cJSON *a) { (void)a; return sim_radio.alarm(NULL, (uint8_t)N(q, "id", 0), (int64_t)N(q, "at_ms", 0)); }
static int r_time(const cJSON *q, cJSON *a) { (void)a; return sim_radio.time_set(NULL, (int64_t)N(q, "epoch_ms", 0)); }
static int r_ancs(const cJSON *q, cJSON *a) { (void)a; return sim_radio.ancs_enable(NULL, B(q, "on")); }
static int r_ancs_get(const cJSON *q, cJSON *a) { (void)a; return sim_radio.ancs_get(NULL, (uint32_t)N(q, "uid", 0), (uint16_t)N(q, "mask", 0xFF), (uint16_t)N(q, "max_len", 64)); }
static int r_ancs_act(const cJSON *q, cJSON *a) { (void)a; return sim_radio.ancs_act(NULL, (uint32_t)N(q, "uid", 0), B(q, "positive")); }
static int r_scan(const cJSON *q, cJSON *a) { (void)q; (void)a; return sim_radio.wifi_scan(NULL); }
static int r_join(const cJSON *q, cJSON *a) { (void)a; return sim_radio.wifi_join(NULL, S(q, "ssid"), S(q, "psk"), B(q, "hidden")); }
static int r_leave(const cJSON *q, cJSON *a) { (void)q; (void)a; return sim_radio.wifi_leave(NULL); }
static int r_listen(const cJSON *q, cJSON *a)
{
    uint16_t port = 0;
    int r = sim_radio.lan_listen(NULL, (uint16_t)N(q, "ttl_s", 30), &port);
    out(a, "port", port);
    return r;
}
static int r_lan_stop(const cJSON *q, cJSON *a) { (void)q; (void)a; return sim_radio.lan_stop(NULL); }

/* ==================== 声音 [核心] ==================== */

/* 麦录到的包先存着，mic.take 来取。在声音线程里写，所以要锁 */
static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static struct { uint16_t n[4096]; uint8_t *d; size_t len; int count; uint32_t t0, t1; } s_mic[PN_MIC_LISTEN + 1];

static void sink(void *u, const uint8_t *pkt, uint16_t n, uint32_t t)
{
    int k = (int)(intptr_t)u;
    pthread_mutex_lock(&s_mu);
    if (s_mic[k].count < 4096) {
        s_mic[k].d = realloc(s_mic[k].d, s_mic[k].len + n);
        memcpy(s_mic[k].d + s_mic[k].len, pkt, n);
        s_mic[k].len += n;
        if (!s_mic[k].count) s_mic[k].t0 = t;
        s_mic[k].t1 = t;
        s_mic[k].n[s_mic[k].count++] = n;
    }
    pthread_mutex_unlock(&s_mu);
}
static int use(const cJSON *q) { const char *s = S(q, "use"); return !strcmp(s, "rec") ? PN_MIC_REC : !strcmp(s, "ask") ? PN_MIC_ASK : PN_MIC_LISTEN; }
static int m_open(const cJSON *q, cJSON *a)
{
    (void)a;
    int u = use(q), r = sim_audio.mic_open(NULL, (pn_mic_use_t)u, sink, (void *)(intptr_t)u);
    if (r) return r;
    pthread_mutex_lock(&s_mu);                                      /* 上一次剩下没取走的不要了 */
    s_mic[u].count = 0; s_mic[u].len = 0;
    pthread_mutex_unlock(&s_mu);
    return PN_OK;
}
static int m_close(const cJSON *q, cJSON *a) { (void)a; return sim_audio.mic_close(NULL, (pn_mic_use_t)use(q)); }
static int m_take(const cJSON *q, cJSON *a)
{
    int u = use(q);
    pthread_mutex_lock(&s_mu);
    cJSON *l = cJSON_AddArrayToObject(a, "pkts");
    for (size_t i = 0, at = 0; i < (size_t)s_mic[u].count; at += s_mic[u].n[i++]) out_hex(l, NULL, s_mic[u].d + at, s_mic[u].n[i]);
    out(a, "t0", s_mic[u].t0);
    out(a, "t1", s_mic[u].t1);
    s_mic[u].count = 0; s_mic[u].len = 0;
    pthread_mutex_unlock(&s_mu);
    return PN_OK;
}
static int p_open(const cJSON *q, cJSON *a) { (void)a; return sim_audio.play_open(NULL, (uint8_t)N(q, "id", 1)); }
static int p_feed(const cJSON *q, cJSON *a)                         /* pkts：十六进制的 Opus 包；空串 = 这里丢了一包 */
{
    const cJSON *e;
    int r = PN_OK, k = 0;
    cJSON_ArrayForEach(e, cJSON_GetObjectItem(q, "pkts")) {
        size_t n = strlen(e->valuestring) / 2;
        uint8_t *d = malloc(n + 1);
        r = n && !pn_unhex(d, n, e->valuestring) ? PN_E_ARG : sim_audio.play_feed(NULL, (uint8_t)N(q, "id", 1), d, (uint16_t)n);
        free(d);
        if (r) break;
        k++;
    }
    out(a, "fed", k);
    return r;
}
static int p_eof(const cJSON *q, cJSON *a) { (void)a; return sim_audio.play_eof(NULL, (uint8_t)N(q, "id", 1)); }
static int p_stop(const cJSON *q, cJSON *a) { (void)q; (void)a; return sim_audio.play_stop(NULL); }
static int p_volume(const cJSON *q, cJSON *a) { (void)a; return sim_audio.volume(NULL, (uint8_t)N(q, "pct", 60)); }
static int p_tone(const cJSON *q, cJSON *a) { (void)a; return sim_audio.tone(NULL, (uint16_t)N(q, "hz", 1000), (uint16_t)N(q, "ms", 100)); }

/* ==================== 整机 [核心] ==================== */

static int y_sleep(const cJSON *q, cJSON *a) { (void)a; sim_sys.allow_sleep(NULL, (pn_sleep_t)N(q, "level", 0), (int64_t)N(q, "wake_at", 0)); return PN_OK; }
static int y_haptic(const cJSON *q, cJSON *a) { (void)a; return sim_sys.haptic(NULL, (pn_haptic_t)N(q, "h", 1)); }
static int y_led(const cJSON *q, cJSON *a) { (void)a; return sim_sys.led(NULL, (pn_led_t)N(q, "led", 0), (pn_led_mode_t)N(q, "mode", 1)); }
static int y_nfc(const cJSON *q, cJSON *a) { (void)a; return sim_sys.nfc_url(NULL, S(q, "url")); }
static int y_drive(const cJSON *q, cJSON *a) { (void)a; return sim_sys.usb_drive(NULL, B(q, "on")); }
static int y_shipped(const cJSON *q, cJSON *a) { (void)q; (void)a; return sim_sys.shipped(NULL); }

/* ==================== 分发 ==================== */

enum { CORE = -1, VOL = -2 /* 录音盘归 SD 那条，别的归 DATA 那条 */ };
static const struct { const char *fn; int lane; int (*run)(const cJSON *q, cJSON *a); } F[] = {
    { "fs.mount", VOL, f_mount }, { "fs.unmount", VOL, f_unmount }, { "fs.space", VOL, f_space }, { "fs.open", VOL, f_open }, { "fs.write", VOL, f_write },
    { "fs.read", VOL, f_read }, { "fs.seek", VOL, f_seek }, { "fs.sync", VOL, f_sync }, { "fs.close", VOL, f_close }, { "fs.rename", VOL, f_rename }, { "fs.unlink", VOL, f_unlink },
    { "ota.begin", PN_LANE_CPU, o_begin }, { "ota.write", PN_LANE_CPU, o_write }, { "ota.finish", PN_LANE_CPU, o_finish }, { "ota.apply", PN_LANE_CPU, o_apply },
    { "ota.abort", PN_LANE_CPU, o_abort }, { "ota.confirm", PN_LANE_CPU, o_confirm }, { "ota.on_trial", PN_LANE_CPU, o_on_trial },
    { "diag.run", PN_LANE_DIAG, d_run }, { "diag.crash", PN_LANE_DIAG, d_crash }, { "http", PN_LANE_NET, n_http },
    { "radio.send", CORE, r_send }, { "radio.room", CORE, r_room }, { "radio.cache", CORE, r_cache }, { "radio.close", CORE, r_close }, { "radio.adv", CORE, r_adv },
    { "radio.pair_window", CORE, r_window }, { "radio.numcmp", CORE, r_numcmp }, { "radio.bond_clear", CORE, r_bond_clear }, { "radio.addr_rotate", CORE, r_rotate },
    { "radio.alarm", CORE, r_alarm }, { "radio.time_set", CORE, r_time }, { "radio.ancs_enable", CORE, r_ancs }, { "radio.ancs_get", CORE, r_ancs_get }, { "radio.ancs_act", CORE, r_ancs_act },
    { "radio.wifi_scan", CORE, r_scan }, { "radio.wifi_join", CORE, r_join }, { "radio.wifi_leave", CORE, r_leave }, { "radio.lan_listen", CORE, r_listen }, { "radio.lan_stop", CORE, r_lan_stop },
    { "mic.open", CORE, m_open }, { "mic.close", CORE, m_close }, { "mic.take", CORE, m_take },
    { "play.open", CORE, p_open }, { "play.feed", CORE, p_feed }, { "play.eof", CORE, p_eof }, { "play.stop", CORE, p_stop }, { "volume", CORE, p_volume }, { "tone", CORE, p_tone },
    { "sys.allow_sleep", CORE, y_sleep }, { "sys.haptic", CORE, y_haptic }, { "sys.led", CORE, y_led }, { "sys.nfc_url", CORE, y_nfc }, { "sys.usb_drive", CORE, y_drive }, { "sys.shipped", CORE, y_shipped },
};

static void work(void *p) { job_t *j = p; j->r = j->fn(j->q, j->a); }
static void fin(void *p) { atomic_store(&((job_t *)p)->fin, true); sim_touch(); }
static void in_core(pn_core_t *c, void *p) { (void)c; work(p); }

const char *sim_poke(const cJSON *q, cJSON *a)
{
    size_t i = 0;
    while (i < PN_ARRAY_LEN(F) && strcmp(F[i].fn, S(q, "fn"))) i++;
    if (i == PN_ARRAY_LEN(F)) return "没有这个 fn，能叫的见 docs/09";
    job_t *j = calloc(1, sizeof *j);
    j->q = cJSON_Duplicate(q, true); j->a = cJSON_CreateObject(); j->fn = F[i].run;
    int lane = F[i].lane == VOL ? (vol(q) == PN_VOL_SD ? PN_LANE_SD : PN_LANE_DATA) : F[i].lane;
    bool ok = lane == CORE ? sim_core_call(in_core, j) : !sim_submit(NULL, (pn_lane_t)lane, work, fin, j);
    while (ok && lane != CORE && !atomic_load(&j->fin)) {
        if (sim_going()) return "正在重启";                         /* 那条线程可能还拿着 j，不放它：整个进程马上就换掉了 */
        uint32_t g = sim_gen();
        if (!atomic_load(&j->fin)) sim_gen_wait(g, 200);
    }
    for (cJSON *e; (e = j->a->child); ) cJSON_AddItemToObject(a, e->string, cJSON_DetachItemViaPointer(j->a, e));
    out(a, "r", j->r);
    cJSON_Delete(j->q);
    cJSON_Delete(j->a);
    free(j);
    return ok ? NULL : "核心没理，或者那条工作线程压满了";
}
