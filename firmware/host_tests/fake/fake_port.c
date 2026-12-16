/* fake_port.c —— 假平台的其余部分：时钟、工作线程、无线、声音、整机、升级、自检。 */
#include "fake.h"
#include "host_crypto.h"
#include <stdarg.h>
#include <time.h>

static bool verbose(void) { static int v = -1; if (v < 0) v = getenv("PN_LOG") != NULL; return v; }

void fake_bad(fake_t *f, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    f->violations++;
    printf("  违规 [%s] ", pn_cur); vprintf(fmt, ap); printf("\n");
    va_end(ap);
}
static void core_only(fake_t *f, const char *what) { if (f->cur_lane >= 0) fake_bad(f, "在工作线程里调了 %s，它只能在核心线程里调", what); }
static void worker_only(fake_t *f, const char *what) { if (f->cur_lane < 0 && f->c) fake_bad(f, "在核心线程里调了 %s，它会堵住界面", what); }

/* ---------- 基本 ---------- */
static int64_t p_now(void *ctx) { return ((fake_t *)ctx)->now; }
static int64_t p_epoch(void *ctx, bool *ok) { fake_t *f = ctx; if (ok) *ok = f->epoch_ok; return f->epoch; }
static void p_log(void *ctx, pn_log_lv_t lv, const char *tag, const char *msg)
{
    fake_t *f = ctx;
    if (lv == PN_LOG_E) { f->n_err++; pn_fmt(f->last_err, sizeof f->last_err, "%s: %s", tag, msg); }
    if (verbose()) printf("    %8lld %c %s: %s\n", (long long)f->now, "EWID"[lv], tag, msg);
}
static void *p_alloc(void *ctx, size_t n) { (void)ctx; return calloc(1, n ? n : 1); }
static void p_free(void *ctx, void *p) { (void)ctx; free(p); }
static void p_kick(void *ctx) { ((fake_t *)ctx)->kicked = true; }
static int p_submit(void *ctx, pn_lane_t l, void (*work)(void *), void (*done)(void *), void *arg)
{
    fake_t *f = ctx;
    if (f->lane[l].again > 0) { f->lane[l].again--; return PN_E_AGAIN; }
    if (f->lane[l].h - f->lane[l].t >= 64) return PN_E_AGAIN;
    f->lane[l].q[f->lane[l].h++ % 64] = (fake_job_t){ work, done, arg };
    f->kicked = true;
    return PN_OK;
}
static int p_http(void *ctx, const pn_http_req_t *q, pn_http_rsp_t *r)
{
    fake_t *f = ctx; worker_only(f, "http");
    f->n_http++; pn_copy(f->http_url, q->url, sizeof f->http_url);
    size_t n = q->body_len;
    if (q->path) { const uint8_t *d = fake_fs_get(f, q->vol, q->path, &n); if (!d) return PN_E_NOTFOUND; }
    f->http_body = n;
    memset(r, 0, sizeof *r);
    if (f->http) return f->http(f, q, r);
    r->status = 200;
    return PN_OK;
}

/* ---------- 小数据 ---------- */
static int kv_at(fake_t *f, const char *k) { for (int i = 0; i < f->n_kv; i++) if (!strcmp(f->kv[i].k, k)) return i; return -1; }
static int kv_get(void *ctx, const char *k, void *buf, size_t *n)
{
    fake_t *f = ctx; int i = kv_at(f, k);
    if (strlen(k) > 15) fake_bad(f, "键名超过 15 个字符：%s", k);
    if (i < 0) return PN_E_NOTFOUND;
    if (*n < f->kv[i].n) return PN_E_TOOBIG;
    memcpy(buf, f->kv[i].d, f->kv[i].n); *n = f->kv[i].n;
    return PN_OK;
}
static int kv_set(void *ctx, const char *k, const void *buf, size_t n)
{
    fake_t *f = ctx; int i = kv_at(f, k);
    if (strlen(k) > 15) fake_bad(f, "键名超过 15 个字符：%s", k);
    if (f->kv_fail > 0) { f->kv_fail--; return PN_E_IO; }
    if (n > sizeof f->kv[0].d) { fake_bad(f, "小数据太大：%s %zu 字节", k, n); return PN_E_TOOBIG; }
    if (i < 0) { if (f->n_kv >= 64) return PN_E_NOSPACE; i = f->n_kv++; pn_copy(f->kv[i].k, k, 16); }
    memcpy(f->kv[i].d, buf, n); f->kv[i].n = n;
    return PN_OK;
}
static int kv_del(void *ctx, const char *k) { fake_t *f = ctx; int i = kv_at(f, k); if (i < 0) return PN_E_NOTFOUND; f->kv[i] = f->kv[--f->n_kv]; return PN_OK; }
static int kv_wipe(void *ctx, const char *const *keep, size_t nk)
{
    fake_t *f = ctx;
    for (int i = f->n_kv - 1; i >= 0; i--) {
        bool k = false;
        for (size_t j = 0; j < nk; j++) if (!strcmp(keep[j], f->kv[i].k)) k = true;
        if (!k) f->kv[i] = f->kv[--f->n_kv];
    }
    return PN_OK;
}
static const pn_kv_port_t KV = { kv_get, kv_set, kv_del, kv_wipe };

/* ---------- 随机数固定 ---------- */
static fake_t *g_rand;      /* random 的 ctx 就是 fake_t，这里只是省一层 */
static void c_random(void *ctx, void *buf, size_t n)
{
    fake_t *f = ctx ? ctx : g_rand; uint8_t *o = buf;
    while (n--) { f->seed ^= f->seed << 13; f->seed ^= f->seed >> 7; f->seed ^= f->seed << 17; *o++ = (uint8_t)(f->seed >> 24); }
}
static pn_crypto_port_t CR;

/* ---------- 无线 ---------- */
#define F fake_t *f = ctx
static int r_send(void *ctx, uint8_t conn, uint8_t chan, const void *buf, size_t n)
{
    F; core_only(f, "radio.send");
    if (f->room <= 0) return PN_E_AGAIN;
    f->room--;
    if (f->n_tx < (int)PN_ARRAY_LEN(f->tx)) { fake_tx_t *t = &f->tx[f->n_tx++]; t->conn = conn; t->chan = chan; t->n = (uint16_t)n; t->d = malloc(n + 1); memcpy(t->d, buf, n); t->d[n] = 0; }
    if (f->on_tx) f->on_tx(f, f->on_tx_u, conn, chan, buf, n);
    return PN_OK;
}
static int r_room(void *ctx, uint8_t conn) { F; (void)conn; return f->room; }
static int r_cache(void *ctx, uint8_t conn, uint8_t chan, const void *buf, size_t n)
{
    F; core_only(f, "radio.cache");
    int c = conn < 4 ? conn : 0, k = chan == PN_CH_BIND_STATE;
    if (n >= 512) { fake_bad(f, "读取内容超过 512 字节：%zu", n); return PN_E_TOOBIG; }
    memcpy(f->cache[c][k], buf, n); f->cache[c][k][n] = 0;
    return PN_OK;
}
static int r_close(void *ctx, uint8_t conn) { F; core_only(f, "radio.close"); f->n_close++; f->last_close = conn; pn_ev_t e = { .type = PN_EV_LINK_DOWN }; e.u.link.conn = conn; pn_core_post(f->c, &e); return PN_OK; }
static int r_profile(void *ctx, uint8_t conn, pn_profile_t p) { F; if (conn < 4) f->profile[conn] = p; return PN_OK; }
static int r_adv(void *ctx, pn_adv_t m, uint8_t flags, const uint8_t tail[2], const char *name, uint16_t sec) { F; (void)sec; f->adv = m; f->adv_flags = flags; memcpy(f->adv_tail, tail, 2); PN_COPY(f->adv_name, name); return PN_OK; }
static int r_pairw(void *ctx, bool on, uint8_t conn, uint16_t sec) { F; (void)sec; f->pair_open = on; f->pair_conn = conn; return PN_OK; }
static int r_numcmp(void *ctx, uint8_t conn, bool ok) { F; f->numcmp_conn = conn; f->numcmp_ok = ok; f->n_numcmp++; return PN_OK; }
static int r_bond(void *ctx, uint8_t keep) { F; f->bond_keep[f->n_bond_clear++ % 16] = keep; return PN_OK; }
static int r_rot(void *ctx) { F; f->n_addr_rotate++; return PN_OK; }
static int r_ancs_en(void *ctx, bool on) { F; f->ancs_on = on; return PN_OK; }
static int r_ancs_get(void *ctx, uint32_t uid, uint16_t mask, uint16_t ml) { F; (void)ml; if (f->n_ancs_get < 16) { f->ancs_get[f->n_ancs_get].uid = uid; f->ancs_get[f->n_ancs_get++].mask = mask; } return PN_OK; }
static int r_ancs_act(void *ctx, uint32_t uid, bool yes) { F; if (f->n_ancs_act < 16) { f->ancs_act[f->n_ancs_act].uid = uid; f->ancs_act[f->n_ancs_act++].yes = yes; } return PN_OK; }
static int r_time(void *ctx, int64_t e) { F; f->epoch = e; f->epoch_ok = true; return PN_OK; }
static int r_alarm(void *ctx, uint8_t id, int64_t at) { F; if (id < 8) f->alarm[id] = at; return PN_OK; }
static int r_batt(void *ctx, uint8_t p) { F; f->batt_sent = p; return PN_OK; }
static int r_stats(void *ctx) { F; pn_ev_t e = { .type = PN_EV_RADIO_STATS }; e.u.stats.rssi = -52; e.u.stats.min_heap = 90000; pn_core_post(f->c, &e); return PN_OK; }
static int r_scan(void *ctx) { F; f->n_wifi_scan++; return PN_OK; }
static int r_join(void *ctx, const char *s, const char *p, bool h) { F; f->n_wifi_join++; PN_COPY(f->wifi_ssid, s); PN_COPY(f->wifi_psk, p); f->wifi_hidden = h; return PN_OK; }
static int r_leave(void *ctx) { F; f->n_wifi_leave++; return PN_OK; }
static int r_lan(void *ctx, uint16_t ttl, uint16_t *port) { F; f->lan_on = true; f->lan_ttl = ttl; if (port) *port = 47001; return PN_OK; }
static int r_lanx(void *ctx) { F; f->lan_on = false; return PN_OK; }
static const pn_radio_port_t RADIO = {
    r_send, r_room, r_cache, r_close, r_profile, r_adv, r_pairw, r_numcmp, r_bond, r_rot, r_ancs_en, r_ancs_get, r_ancs_act,
    r_time, r_alarm, r_batt, r_stats, r_scan, r_join, r_leave, r_lan, r_lanx,
};

/* ---------- 声音 ---------- */
size_t fake_pkt(uint32_t seq, int use, uint8_t out[256])
{
    size_t n = 120 + (seq * 37 + (uint32_t)use * 11) % 100;
    out[0] = 0x58;                                          /* TOC：SILK 宽带 60 ms 单声道 1 帧 */
    for (size_t i = 1; i < n; i++) out[i] = (uint8_t)(seq * 131 + i * 7 + (uint32_t)use * 53);
    return n;
}
static int a_open(void *ctx, pn_mic_use_t u, pn_opus_sink_t s, void *p)
{
    F; core_only(f, "audio.mic_open");
    if (f->mic_fail > 0) { f->mic_fail--; return PN_E_IO; }
    if (f->mic[u].on) fake_bad(f, "同一个用途的麦开了两次（%d）", (int)u);
    f->mic[u].fn = s; f->mic[u].u = p; f->mic[u].on = true; f->mic[u].t0 = f->now; f->mic[u].n = 0;
    return PN_OK;
}
static int a_close(void *ctx, pn_mic_use_t u) { F; core_only(f, "audio.mic_close"); f->mic[u].on = false; return PN_OK; }
static int a_level(void *ctx) { F; for (int i = 0; i < 4; i++) if (f->mic[i].on) return f->mic_db; return -96; }
static int a_popen(void *ctx, uint8_t id)
{
    F; core_only(f, "audio.play_open");
    if (f->play_fail > 0) { f->play_fail--; return PN_E_IO; }
    memset(&f->play, 0, sizeof f->play); f->play.on = true; f->play.id = id; f->play.drained = f->now;
    return PN_OK;
}
static int play_left(fake_t *f) { int64_t d = f->play.drained - f->now; return d > 0 ? (int)d : 0; }
static int a_feed(void *ctx, uint8_t id, const uint8_t *p, uint16_t n)
{
    F; (void)p;
    if (!f->play.on || f->play.id != id) return PN_E_STATE;
    if (play_left(f) >= 2000) return PN_E_AGAIN;
    if (!n) { if (!f->play.pkts) fake_bad(f, "第一包就是空包"); f->play.lost++; }      /* n = 0：这里丢了一包，播放器补一段（pn_port.h） */
    if (f->play.drained < f->now) f->play.drained = f->now;
    if (!f->play.pkts) { pn_ev_t e = { .type = PN_EV_PLAY }; e.u.play.id = id; e.u.play.st = PN_PLAY_STARTED; pn_core_post(f->c, &e); }
    f->play.drained += 60; f->play.pkts++;
    return PN_OK;
}
static int a_eof(void *ctx, uint8_t id) { F; if (f->play.on && f->play.id == id) f->play.eof = true; f->kicked = true; return PN_OK; }
static int a_stop(void *ctx) { F; if (f->play.on) { f->play.on = false; pn_ev_t e = { .type = PN_EV_PLAY }; e.u.play.id = f->play.id; e.u.play.st = PN_PLAY_STOPPED; pn_core_post(f->c, &e); } return PN_OK; }
static int a_buf(void *ctx) { F; return f->play.on ? play_left(f) : 0; }
static int a_vol(void *ctx, uint8_t v) { F; f->vol = v; return PN_OK; }
static int a_tone(void *ctx, uint16_t hz, uint16_t ms) { F; (void)hz; (void)ms; f->n_tone++; return PN_OK; }
static const pn_audio_port_t AUDIO = { a_open, a_close, a_level, a_popen, a_feed, a_eof, a_stop, a_buf, a_vol, a_tone };

/* ---------- 整机 ---------- */
static int s_screen(void *ctx, pn_screen_t m, uint8_t p) { F; core_only(f, "sys.screen"); f->screen = m; f->bri = p; return PN_OK; }
static int s_hap(void *ctx, pn_haptic_t h) { F; core_only(f, "sys.haptic"); f->hap[h]++; f->last_hap = h; return PN_OK; }
static int s_led(void *ctx, pn_led_t l, pn_led_mode_t m) { F; core_only(f, "sys.led"); f->led[l] = m; return PN_OK; }
static bool s_key(void *ctx, pn_key_t k) { F; return f->key[k]; }
static void s_off(void *ctx, pn_off_why_t w) { F; core_only(f, "sys.shutdown"); f->off++; f->off_why = w; if (f->open_files) fake_bad(f, "关机时还有 %d 个文件没关", f->open_files); }
static void s_reboot(void *ctx, const char *w) { F; f->reboots++; PN_COPY(f->reboot_why, w); if (f->open_files) fake_bad(f, "重启时还有 %d 个文件没关", f->open_files); }
static void s_sleep(void *ctx, pn_sleep_t l, int64_t at) { F; f->sleep = l; f->wake_at = at; }
static int s_nfc(void *ctx, const char *u) { F; f->n_nfc++; if (f->nfc_fail) return f->nfc_fail; PN_COPY(f->nfc, u); return PN_OK; }
static int s_usbd(void *ctx, bool on) { F; if (on && f->mounted[PN_VOL_SD]) fake_bad(f, "录音盘没卸载就交给电脑"); f->usb_drive = on; return PN_OK; }
static int s_usba(void *ctx) { F; return f->usb_attached; }
static uint32_t s_mem(void *ctx, bool in) { (void)ctx; return in ? 180000 : 9000000; }
static int s_shipped(void *ctx) { F; if (f->shipped_fail) return PN_E_IO; f->n_shipped++; return PN_OK; }
static const pn_sys_port_t SYS = { s_screen, s_hap, s_led, s_key, s_off, s_reboot, s_sleep, s_nfc, s_usbd, s_usba, s_mem, s_shipped };

/* ---------- 升级 ---------- */
static int o_begin(void *ctx, int t, uint32_t size, uint32_t *off)
{
    F; worker_only(f, "ota.begin");
    if (off && *off && (*off != f->ota.got || f->ota.target != t)) *off = 0;
    if (!off || !*off) { if (f->ota.h) { uint8_t x[32]; pn_host_crypto.sha256_end(NULL, f->ota.h, x); } f->ota.h = pn_host_crypto.sha256_new(NULL); f->ota.got = 0; }
    f->ota.target = t; f->ota.size = size; f->ota.begun = true; f->ota.fin = false;
    return PN_OK;
}
static int o_write(void *ctx, uint32_t off, const void *b, size_t n)
{
    F; worker_only(f, "ota.write");
    if (!f->ota.begun || off != f->ota.got) { fake_bad(f, "升级写的位置不对：%u，应为 %u", off, f->ota.got); return PN_E_STATE; }
    if (f->ota.fail_write > 0) { f->ota.fail_write--; return PN_E_IO; }
    pn_host_crypto.sha256_add(NULL, f->ota.h, b, n); f->ota.got += (uint32_t)n;
    return PN_OK;
}
static int o_finish(void *ctx, const uint8_t want[32]) { F; uint8_t h[32]; if (!f->ota.h) return PN_E_STATE; pn_host_crypto.sha256_end(NULL, f->ota.h, h); f->ota.h = NULL; f->ota.begun = false; if (f->ota.got != f->ota.size || memcmp(h, want, 32)) return PN_E_CRC; f->ota.fin = true; return PN_OK; }
static int o_apply(void *ctx) { F; if (!f->ota.fin) return PN_E_STATE; f->ota.applied = true; return PN_OK; }
static int o_abort(void *ctx) { F; f->ota.begun = false; return PN_OK; }
static int o_confirm(void *ctx) { F; f->ota.confirmed = true; f->ota.trial = false; return PN_OK; }
static bool o_trial(void *ctx) { F; return f->ota.trial; }
static const pn_ota_port_t OTA = { o_begin, o_write, o_finish, o_apply, o_abort, o_confirm, o_trial };

/* ---------- 自检 ---------- */
static int d_run(void *ctx, const char *id, pn_diag_raw_t *out)
{
    F; worker_only(f, "diag.run");
    f->n_diag++; memset(out, 0, sizeof *out);
    if (f->diag) return f->diag(f, id, out);
    out->val = 1; out->st = PNE_DIAG_ST_PASS;
    return PN_OK;
}
static void d_cancel(void *ctx) { (void)ctx; }
static int d_crash(void *ctx, pn_crash_t *o) { F; worker_only(f, "diag.crash"); if (!f->has_crash) return PN_E_NOTFOUND; *o = f->crash; return PN_OK; }
static int d_shot(void *ctx, void **buf, uint32_t *size, uint16_t *w, uint16_t *h)
{
    F; worker_only(f, "diag.shot");
    *w = 8; *h = 4; *size = 64; *buf = f->port.alloc(ctx, 64); memset(*buf, 0x5A, 64);
    return PN_OK;
}
static int d_tap(void *ctx, uint16_t x, uint16_t y, uint16_t x2, uint16_t y2, uint16_t ms) { F; f->n_tap++; f->tap[0] = x; f->tap[1] = y; f->tap[2] = x2; f->tap[3] = y2; f->tap[4] = ms; return PN_OK; }
static const pn_diag_port_t DIAG = { d_run, d_cancel, d_crash, d_shot, d_tap };

/* ==================== 控制 ==================== */

fake_t *fake_of(pn_core_t *c) { return pn_port(c)->ctx; }
const pn_model_t *fake_m(fake_t *f) { return pn_core_model(f->c); }

fake_t *fake_new(const pn_core_cfg_t *cfg)
{
    fake_t *f = calloc(1, sizeof *f);
    g_rand = f;
    f->seed = 0x9E3779B97F4A7C15ull; f->cur_lane = -1; f->room = 1000000; f->mic_auto = true; f->mic_db = -30; f->batt_sent = -1;
    f->epoch = 1795673100000LL; f->epoch_ok = true;        /* 2026-11-26 14:05:00 +08:00，周四 */
    f->cap[PN_VOL_DATA] = 2u << 20; f->cap[PN_VOL_SD] = 480000000ull; f->mounted[PN_VOL_DATA] = true;
    f->cfg = cfg ? *cfg : (pn_core_cfg_t){ .fw_p4 = "0.1.0", .fw_c6 = "", .fw_res = "0.1.0", .hw = "sim", .model = "PN1", .allow_local_issuer = true, .skip_onboard = true, .fake_mac = { 0x10, 0xbd, 0x4e, 0x1a, 0x07, 0xc2 } };
    CR = pn_host_crypto; CR.random = c_random;
    f->port = (pn_port_t){ .ctx = f, .now_ms = p_now, .epoch_ms = p_epoch, .log = p_log, .alloc = p_alloc, .free = p_free, .submit = p_submit, .kick = p_kick, .http = p_http,
        .fs = &fake_fs_port, .kv = &KV, .crypto = &CR, .radio = &RADIO, .audio = &AUDIO, .sys = &SYS, .ota = &OTA, .diag = &DIAG };
    fake_sv_init(f);
    return f;
}

static bool pump(fake_t *f)
{
    bool did = false;
    for (int l = 0; l < PN_LANE_COUNT; l++) {
        if (f->lane[l].hold || f->lane[l].h == f->lane[l].t) continue;
        fake_job_t j = f->lane[l].q[f->lane[l].t++ % 64];
        f->cur_lane = l;
        if (j.work) j.work(j.arg);
        f->cur_lane = -1;
        pn_ev_t e = { .type = PN_EV_JOB_DONE }; e.u.job.done = j.done; e.u.job.arg = j.arg;
        if (pn_core_post(f->c, &e)) fake_bad(f, "事件队列满了，活干完了报不回来");
        did = true;
    }
    return did;
}

int64_t fake_settle(fake_t *f)
{
    for (int i = 0; i < 20000; i++) {
        struct timespec a, b;
        f->kicked = false;
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a);
        int64_t nx = pn_core_step(f->c);
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
        f->step_ms_max = PN_MAX(f->step_ms_max, (double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) / 1e6);
        if (!pump(f) && !f->kicked && nx > f->now) return nx;
    }
    fake_bad(f, "停不下来：一直有事做");
    return f->now + 1;
}

static void advance(fake_t *f, int64_t to) { f->epoch += to - f->now; f->now = to; }

void fake_run(fake_t *f, int64_t ms)
{
    int64_t end = f->now + ms;
    for (;;) {
        int64_t nx = fake_settle(f);
        if (f->mic_auto) for (int u = 0; u < 4; u++) if (f->mic[u].on) nx = PN_MIN(nx, f->mic[u].t0 + ((int64_t)f->mic[u].n + 1) * 60);
        if (f->play.on && f->play.eof) nx = PN_MIN(nx, PN_MAX(f->play.drained, f->now + 1));
        if (nx > end) { advance(f, end); break; }
        advance(f, nx);
        for (int u = 0; u < 4 && f->mic_auto; u++) while (f->mic[u].on && f->mic[u].t0 + ((int64_t)f->mic[u].n + 1) * 60 <= f->now) {
            uint8_t p[256]; size_t n = fake_pkt(f->mic[u].n, u, p);
            f->cur_lane = 90;                                   /* 采集任务：既不是核心也不是工作线程 */
            f->mic[u].fn(f->mic[u].u, p, (uint16_t)n, f->mic[u].n * 60);
            f->cur_lane = -1;
            f->mic[u].n++;
        }
        if (f->play.on && f->play.eof && f->play.drained <= f->now) { f->play.on = false; pn_ev_t e = { .type = PN_EV_PLAY }; e.u.play.id = f->play.id; e.u.play.st = PN_PLAY_DONE; pn_core_post(f->c, &e); }
    }
    fake_settle(f);
}

void fake_boot(fake_t *f, pn_boot_why_t why)
{
    f->c = NULL;                                                /* 建的过程中允许读小文件 */
    pn_core_t *c = pn_core_create(&f->port, &f->cfg);
    if (!c) { fake_bad(f, "核心没建起来"); abort(); }
    f->c = c;
    pn_ev_t e = { .type = PN_EV_BOOT }; e.u.boot.why = why;
    fake_ev(f, e);
}

static void halt(fake_t *f)
{
    pn_core_destroy(f->c); f->c = NULL;
    for (int l = 0; l < PN_LANE_COUNT; l++) { f->lane[l].h = f->lane[l].t = 0; f->lane[l].hold = false; f->lane[l].again = 0; }
    memset(f->mic, 0, sizeof f->mic); memset(&f->play, 0, sizeof f->play); memset(f->led, 0, sizeof f->led); memset(f->key, 0, sizeof f->key); memset(f->fault, 0, sizeof f->fault);
    f->screen = PN_SCR_OFF; f->now = 0; f->cur_lane = -1;
    /* 谁登记了什么：重启后各模块会在 init 里重新登记，不清会被当成登记两次。状态类的字段（连着没、待办、日程…）留着给测试用 */
    memset(f->sv.op, 0, sizeof f->sv.op); memset(f->sv.xfer_fn, 0, sizeof f->sv.xfer_fn); memset(f->sv.xfer_st, 0, sizeof f->sv.xfer_st);
    memset(f->sv.bulk_rx, 0, sizeof f->sv.bulk_rx); memset(f->sv.bulk_room, 0, sizeof f->sv.bulk_room);
    /* 开着的麦、等着的确认、成对的计数也跟着核心没了 */
    memset(f->sv.voice, 0, sizeof f->sv.voice); f->sv.voice_done = NULL; f->sv.confirm_on = false;
    f->sv.n_settling = f->sv.n_keep_on = f->sv.n_no_sleep = f->sv.n_fast = 0;
}
void fake_reboot(fake_t *f) { fake_settle(f); halt(f); fake_fs_cut(f, FAKE_CUT_SYNCED); fake_boot(f, PN_BOOT_SOFT); }
void fake_power_cut(fake_t *f, fake_cut_t how) { halt(f); fake_fs_cut(f, how); fake_boot(f, PN_BOOT_POWER_ON); }

void fake_free(fake_t *f)
{
    if (f->violations) PN_FAIL_("有 %d 处违规", f->violations);
    pn_core_destroy(f->c);
    for (int i = 0; i < f->n_tx; i++) free(f->tx[i].d);
    fake_push_clear(f);
    free(f);                                                    /* 文件节点不回收：进程马上就退 */
}

void fake_ev(fake_t *f, pn_ev_t ev) { if (pn_core_post(f->c, &ev)) fake_bad(f, "事件投不进去"); fake_settle(f); }
void fake_in(fake_t *f, pn_intent_type_t t, int32_t a, int32_t b, const char *s) { if (pn_core_post_intent(f->c, t, a, b, s)) fake_bad(f, "意图投不进去"); fake_settle(f); }
void fake_key(fake_t *f, pn_key_t k, bool down) { f->key[k] = down; pn_ev_t e = { .type = PN_EV_KEY }; e.u.key.key = k; e.u.key.down = down; fake_ev(f, e); }
void fake_press(fake_t *f, pn_key_t k, int64_t ms) { fake_key(f, k, true); fake_run(f, ms); fake_key(f, k, false); }
bool fake_gesture(fake_t *f, pn_gesture_t g, uint32_t ms) { bool r = pn_dispatch_key(f->c, g, ms); fake_settle(f); return r; }
void fake_time(fake_t *f, int y, int mon, int d, int h, int mi)
{
    pn_tm_t t = { .year = y, .mon = mon, .day = d, .hour = h, .min = mi };
    f->epoch = pn_tm_to_epoch(&t, f->c ? pn_tz(f->c) : 480); f->epoch_ok = true;
    if (f->c) { pn_bus(f->c, PN_BUS_TIME_SET, 0, NULL); pn_ev_t e = { .type = PN_EV_TIME }; fake_ev(f, e); }
}
void fake_cap(fake_t *f, pn_cap_t cap, bool on) { pn_ev_t e = { .type = PN_EV_CAP }; e.u.cap.cap = cap; e.u.cap.on = on; fake_ev(f, e); }
void fake_caps_all(fake_t *f) { for (int i = 0; i < PN_CAP_COUNT; i++) fake_cap(f, (pn_cap_t)i, true); }
cJSON *fake_dump(fake_t *f) { char *s = pn_core_dump(f->c); cJSON *j = cJSON_Parse(s); free(s); return j; }
