/* sys.c —— 整机：屏的模式、马达、灯、按键、电池、睡眠许可、NFC 标签、U 盘模式。 */
#include "sim.h"
#include <malloc/malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "sim_io.h"

#define HAP_N 50
#define HARD_OFF_MS 8000                            /* 左键按住这么久，硬件直接断电（芯片手册 6–9 秒） */
#define BOOT_HOLD_MS 2200                           /* 出过厂的要按这么久才开机 */
#define REPORT_MS 60000                             /* 电量没变化也每分钟报一次 */
#define PSRAM_MAX (20u << 20)                       /* 32 MB 里去掉固件、画面缓冲、字库缓存，留给业务的大概数 */
#define INTERNAL_FREE 180000

static const char *const KEY[PN_KEY_COUNT] = { "left", "right", "ai" };
static const char *const LED[PN_LED_COUNT] = { "left", "right", "rec" };
static const char *const LEDM[] = { "off", "on", "breath", "blink", "ring", "pulse" };
static const char *const HAP[PN_HAP_COUNT] = { "none", "tick", "step", "soft", "edge", "start", "end", "done", "long", "ring", "urgent" };
static const char *const SCR[] = { "off", "aod", "dim", "on" };
static const char *const SLEEP[] = { "none", "light", "deep", "off" };

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static sim_loop_t s_loop;
static pthread_t s_th;
static atomic_bool s_stop;

static struct { pn_screen_t mode; uint8_t pct; } s_scr;
static pn_led_mode_t s_led[PN_LED_COUNT];
static struct { pn_haptic_t h; int64_t t; } s_hap[HAP_N];
static uint32_t s_hap_n;
static struct { bool down, felt; int64_t t0; int last_ms; uint32_t n; } s_key[PN_KEY_COUNT];
static struct { int pct, mv, temp; bool ext, hot; } s_bat = { 82, 4010, 28, false, false };
static struct { pn_sleep_t level; int64_t wake_at; bool told; } s_sleep;
static char s_nfc[256];
static bool s_usb_in, s_usb_out, s_drive;                           /* s_usb_out：被 POST /usb 拔掉的，对面说话也不算插上 */
static atomic_size_t s_used;

/* ==================== 内存 ==================== */

void *sim_alloc(void *ctx, size_t n)
{
    (void)ctx;
    if (atomic_load(&s_used) + n > PSRAM_MAX) return NULL;
    void *p = calloc(1, n ? n : 1);
    if (p) atomic_fetch_add(&s_used, malloc_size(p));
    return p;
}
void sim_free(void *ctx, void *p)
{
    (void)ctx;
    if (p) atomic_fetch_sub(&s_used, malloc_size(p));
    free(p);
}

/* ==================== 端口 ==================== */

pn_screen_t sim_sys_screen(uint8_t *pct)
{
    pthread_mutex_lock(&s_mu);
    pn_screen_t m = s_scr.mode;
    if (pct) *pct = s_scr.pct;
    pthread_mutex_unlock(&s_mu);
    return m;
}

static int p_screen(void *ctx, pn_screen_t mode, uint8_t pct)
{
    (void)ctx;
    ON_CORE();
    pthread_mutex_lock(&s_mu);
    s_scr.mode = mode; s_scr.pct = pct;
    pthread_mutex_unlock(&s_mu);
    sim_ui_screen(mode);
    sim_touch();
    return sim_fault(SIM_P_PANEL) == SIM_F_DEAD ? PN_E_IO : PN_OK;
}

static int p_haptic(void *ctx, pn_haptic_t h)
{
    (void)ctx;
    ON_CORE();
    if ((unsigned)h >= PN_HAP_COUNT) return PN_E_ARG;
    if (sim_fault(SIM_P_MOTOR) == SIM_F_DEAD || sim_flaky(SIM_P_MOTOR)) return PN_OK;      /* 坏了的马达不会自己报错，只是不振 */
    pthread_mutex_lock(&s_mu);
    s_hap[s_hap_n % HAP_N].h = h;
    s_hap[s_hap_n++ % HAP_N].t = sim_now();
    pthread_mutex_unlock(&s_mu);
    sim_touch();
    return PN_OK;
}

static int p_led(void *ctx, pn_led_t led, pn_led_mode_t mode)
{
    (void)ctx;
    ON_CORE();
    if ((unsigned)led >= PN_LED_COUNT || (unsigned)mode > PN_LED_PULSE) return PN_E_ARG;
    pthread_mutex_lock(&s_mu);
    s_led[led] = mode;
    pthread_mutex_unlock(&s_mu);
    sim_touch();
    return PN_OK;
}

static bool p_key_down(void *ctx, pn_key_t k)
{
    (void)ctx;
    ON_CORE();
    pthread_mutex_lock(&s_mu);
    bool d = s_key[k].down && s_key[k].felt;
    pthread_mutex_unlock(&s_mu);
    return d;
}

/* 这两个不返回：核心线程停在这里，等主线程把整个进程换掉 */
static void p_shutdown(void *ctx, pn_off_why_t why)
{
    (void)ctx;
    ON_CORE();
    sim_log(PN_LOG_I, "sys", "关机，原因 %d", why);
    sim_go(SIM_GO_OFF, PN_BOOT_POWER_ON);
    for (;;) pause();
}
static void p_reboot(void *ctx, const char *why)
{
    (void)ctx;
    ON_CORE();
    sim_log(PN_LOG_I, "sys", "重启：%s", why);
    sim_go(SIM_GO_REBOOT, PN_BOOT_SOFT);
    for (;;) pause();
}

/* 到了该醒的时刻没有。那一刻核心自己的定时器也到了，它可能抢先来改下一个时刻，所以两边谁先看见谁报，一次只报一回。拿着 s_mu 叫 */
static pn_sleep_t woken(void)
{
    if (!s_sleep.level || !s_sleep.wake_at || s_sleep.told || s_sleep.wake_at > sim_epoch(NULL)) return PN_SLEEP_NONE;
    s_sleep.told = true;
    return s_sleep.level;
}

static void p_allow_sleep(void *ctx, pn_sleep_t level, int64_t wake_at_ms)
{
    (void)ctx;
    ON_CORE();
    pthread_mutex_lock(&s_mu);
    const pn_sleep_t wake = woken();
    bool change = level != s_sleep.level || wake_at_ms != s_sleep.wake_at;
    if (change) { s_sleep.level = level; s_sleep.wake_at = wake_at_ms; s_sleep.told = false; }
    pthread_mutex_unlock(&s_mu);
    if (wake) sim_post_n(PN_EV_WAKE, wake);
    if (change) { sim_loop_kick(&s_loop); sim_touch(); }
}

static int p_nfc_url(void *ctx, const char *url)
{
    (void)ctx;
    ON_CORE();
    if (strlen(url) >= sizeof s_nfc) return PN_E_TOOBIG;
    if (sim_fault(SIM_P_NFC) == SIM_F_DEAD || sim_flaky(SIM_P_NFC)) return PN_E_IO;
    pthread_mutex_lock(&s_mu);
    snprintf(s_nfc, sizeof s_nfc, "%s", url);
    pthread_mutex_unlock(&s_mu);
    sim_touch();
    return PN_OK;
}

static int p_usb_drive(void *ctx, bool on)
{
    (void)ctx;
    ON_CORE();
    if (on && sim_fs_mounted(PN_VOL_SD)) { sim_bad("录音盘没卸载就交给电脑"); return PN_E_STATE; }
    if (on && !sim_fs_sd_ok()) return PN_E_NOTFOUND;
    sim_fs_usb(on);
    pthread_mutex_lock(&s_mu);
    s_drive = on;
    pthread_mutex_unlock(&s_mu);
    sim_touch();
    return PN_OK;
}

static int p_usb_attached(void *ctx) { (void)ctx; return sim_sys_usb_in(); }
static uint32_t p_free_mem(void *ctx, bool internal) { (void)ctx; return internal ? INTERNAL_FREE : PSRAM_MAX - (uint32_t)atomic_load(&s_used); }

static void ship_path(char p[640]) { snprintf(p, 640, "%s/.sim/shipped", g_opt.data); }
static int p_shipped(void *ctx)
{
    (void)ctx;
    ON_CORE();
    char p[640];
    ship_path(p);
    return sim_write_file(p, "1", 1) ? PN_OK : PN_E_IO;
}

const pn_sys_port_t sim_sys = {
    .screen = p_screen, .haptic = p_haptic, .led = p_led, .key_down = p_key_down, .shutdown = p_shutdown, .reboot = p_reboot,
    .allow_sleep = p_allow_sleep, .nfc_url = p_nfc_url, .usb_drive = p_usb_drive, .usb_attached = p_usb_attached, .free_mem = p_free_mem,
    .shipped = p_shipped,
};

/* ==================== 外面来动它 ==================== */

static void post_key(pn_key_t k, bool down)
{
    pn_ev_t ev = { .type = PN_EV_KEY, .t_ms = sim_now() };
    ev.u.key.key = k; ev.u.key.down = down;
    sim_post_must(&ev);
}

const char *sim_sys_key(const char *key, bool down, bool *felt)
{
    int k = 0;
    while (k < PN_KEY_COUNT && strcmp(key, KEY[k])) k++;
    if (k == PN_KEY_COUNT) return "key 只能是 left、right、ai";
    sim_part_t part = (sim_part_t)(SIM_P_KEY_LEFT + k);
    sim_fmode_t m = sim_fault(part);
    pthread_mutex_lock(&s_mu);
    bool change = s_key[k].down != down;
    if (change && down) { s_key[k].felt = m != SIM_F_DEAD && m != SIM_F_WEAK && !sim_flaky(part); s_key[k].t0 = sim_now(); }
    if (change && !down) { s_key[k].last_ms = (int)(sim_now() - s_key[k].t0); if (s_key[k].felt) s_key[k].n++; }
    s_key[k].down = down;
    *felt = s_key[k].felt;
    pthread_mutex_unlock(&s_mu);
    if (!change) return down ? "这颗键已经按着了" : "这颗键没按着";
    sim_loop_kick(&s_loop);
    sim_touch();
    if (*felt && !sim_is_off()) {
        if (m == SIM_F_SLOW) usleep((useconds_t)sim_fault_ms(part) * 1000);
        post_key((pn_key_t)k, down);
        if (m == SIM_F_NOISY && down) { post_key((pn_key_t)k, false); post_key((pn_key_t)k, true); }      /* 触点抖：一下变两下 */
    }
    return NULL;
}

int sim_sys_keys_held(void)
{
    int n = 0;
    pthread_mutex_lock(&s_mu);
    for (int i = 0; i < PN_KEY_COUNT; i++) n += s_key[i].down && s_key[i].felt;
    pthread_mutex_unlock(&s_mu);
    return n;
}

int sim_sys_key_wait(pn_key_t k, int ms, const atomic_bool *stop)
{
    pthread_mutex_lock(&s_mu);
    uint32_t n = s_key[k].n;
    pthread_mutex_unlock(&s_mu);
    for (int64_t end = sim_now() + ms; sim_now() < end && !atomic_load(stop); ) {
        uint32_t g = sim_gen();
        pthread_mutex_lock(&s_mu);
        int got = s_key[k].n != n ? s_key[k].last_ms : 0;
        pthread_mutex_unlock(&s_mu);
        if (got) return got;
        sim_gen_wait(g, 200);
    }
    return 0;
}

/* 锂电池空载电压，粗略的一条线：界面只看百分比，电压给自检和日志用 */
static int mv_of(int pct) { return pct <= 0 ? 3300 : pct < 10 ? 3300 + pct * 35 : 3650 + (pct - 10) * 55 / 9; }

sim_batt_t sim_sys_batt_get(void)
{
    static atomic_uint turn;
    pthread_mutex_lock(&s_mu);
    sim_batt_t b = { s_bat.pct, s_bat.mv, s_bat.temp, s_bat.ext };
    pthread_mutex_unlock(&s_mu);
    int sway = atomic_fetch_add(&turn, 1) % 2 ? 1 : -1;
    switch (sim_fault(SIM_P_BATT)) {
    case SIM_F_DEAD: b.pct = 0; b.mv = 0; break;                                    /* 采样线断了读到 0 */
    case SIM_F_WEAK: b.mv -= 400; b.pct /= 2; break;                                /* 老化：一带载电压就掉 */
    case SIM_F_NOISY: case SIM_F_FLAKY: b.pct += sway * 12; b.mv += sway * 150; break;
    default: break;
    }
    switch (sim_fault(SIM_P_TEMP)) {
    case SIM_F_DEAD: b.temp_c = -40; break;                                         /* 热敏电阻断了 */
    case SIM_F_WEAK: b.temp_c += 25; break;
    case SIM_F_NOISY: case SIM_F_FLAKY: b.temp_c += sway * 15; break;
    default: break;
    }
    b.pct = b.pct < 0 ? 0 : b.pct > 100 ? 100 : b.pct;
    return b;
}

static void post_batt(void)
{
    sim_batt_t b = sim_sys_batt_get();
    pn_ev_t ev = { .type = PN_EV_BATT };
    ev.u.batt.pct = (uint8_t)b.pct; ev.u.batt.mv = (uint16_t)(b.mv > 0 ? b.mv : 0); ev.u.batt.ext = b.ext; ev.u.batt.temp_c = (int8_t)b.temp_c;
    if (sim_role == SIM_T_CORE) sim_post(&ev); else sim_post_must(&ev);
}

const char *sim_sys_batt(const cJSON *j)
{
    const cJSON *pct = cJSON_GetObjectItem(j, "pct"), *mv = cJSON_GetObjectItem(j, "mv"), *ext = cJSON_GetObjectItem(j, "ext"), *t = cJSON_GetObjectItem(j, "temp_c");
    if ((pct && (!cJSON_IsNumber(pct) || pct->valueint < 0 || pct->valueint > 100)) || (mv && !cJSON_IsNumber(mv)) || (ext && !cJSON_IsBool(ext)) || (t && !cJSON_IsNumber(t)))
        return "pct 是 0–100，mv、temp_c 是数，ext 是 true/false";
    pthread_mutex_lock(&s_mu);
    if (pct) { s_bat.pct = pct->valueint; s_bat.mv = mv_of(pct->valueint); }
    if (mv) s_bat.mv = mv->valueint;
    if (ext) s_bat.ext = cJSON_IsTrue(ext);
    if (t) s_bat.temp = t->valueint;
    pthread_mutex_unlock(&s_mu);
    if (!sim_is_off()) post_batt();
    sim_touch();
    return NULL;
}

void sim_sys_thermal(bool on)
{
    pthread_mutex_lock(&s_mu);
    s_bat.hot = on;
    pthread_mutex_unlock(&s_mu);
    sim_post_n(PN_EV_THERMAL, on);
    sim_touch();
}

bool sim_sys_usb_in(void) { pthread_mutex_lock(&s_mu); bool in = s_usb_in; pthread_mutex_unlock(&s_mu); return in; }

void sim_sys_usb(bool in)
{
    pthread_mutex_lock(&s_mu);
    bool change = s_usb_in != in, drive = !in && s_drive;
    s_usb_in = in;
    s_usb_out = !in;
    pthread_mutex_unlock(&s_mu);
    if (!change) return;
    sim_post_n(PN_EV_USB, in);
    if (drive) sim_post_n(PN_EV_USB_DRIVE_END, 0);                  /* 线都拔了，盘当然也用完了 */
    if (!in) sim_usb_close();
    sim_touch();
}

bool sim_sys_usb_talk(void)
{
    pthread_mutex_lock(&s_mu);
    bool in = s_usb_in, out = s_usb_out;
    pthread_mutex_unlock(&s_mu);
    if (!in && !out) sim_sys_usb(true);
    return !out;
}

const char *sim_sys_drive_end(void)
{
    pthread_mutex_lock(&s_mu);
    bool on = s_drive;
    pthread_mutex_unlock(&s_mu);
    if (!on) return "录音盘现在没交给电脑";
    sim_post_n(PN_EV_USB_DRIVE_END, 0);
    return NULL;
}

const char *sim_sys_nfc_tap(char url[256])
{
    if (sim_fault(SIM_P_NFC) == SIM_F_DEAD) return "NFC 坏了，手机读不到";
    pthread_mutex_lock(&s_mu);
    snprintf(url, sizeof s_nfc, "%s", s_nfc);
    pthread_mutex_unlock(&s_mu);
    sim_c6_nfc(true);
    usleep(300000);
    sim_c6_nfc(false);
    return NULL;
}

/* ==================== 到点的事 ==================== */

static void *run(void *arg)
{
    (void)arg;
    int64_t batt_at = 0;
    while (!atomic_load(&s_stop)) {
        int64_t now = sim_now(), next = INT64_MAX;
        pthread_mutex_lock(&s_mu);
        const pn_sleep_t wake = woken();
        if (s_sleep.level && s_sleep.wake_at && !s_sleep.told) next = now + s_sleep.wake_at - sim_epoch(NULL);
        bool hold = s_key[PN_KEY_LEFT].down && s_key[PN_KEY_LEFT].felt, cut = false;
        if (hold) {
            int64_t at = s_key[PN_KEY_LEFT].t0 + HARD_OFF_MS;
            if (at <= now) cut = true; else if (at < next) next = at;
        }
        pthread_mutex_unlock(&s_mu);
        if (wake) sim_post_n(PN_EV_WAKE, wake);
        if (cut) {
            sim_log(PN_LOG_W, "sys", "左键按住 %d 秒，硬件断电", HARD_OFF_MS / 1000);
            sim_go(SIM_GO_PULL, PN_BOOT_POWER_ON);
            return NULL;
        }
        if (batt_at <= now) { if (batt_at) post_batt(); batt_at = now + REPORT_MS; }
        sim_loop_wait(&s_loop, NULL, 0, next < batt_at ? next : batt_at);
    }
    return NULL;
}

void sim_sys_boot_events(void)
{
    static const pn_cap_t ON[] = { PN_CAP_SCREEN, PN_CAP_TOUCH, PN_CAP_NFC, PN_CAP_MIC, PN_CAP_SPK, PN_CAP_USB_DRIVE, PN_CAP_SLEEP_LIGHT, PN_CAP_SLEEP_DEEP };
    static const int PART[] = { SIM_P_PANEL, SIM_P_TOUCH, SIM_P_NFC, -1, SIM_P_SPK, -1, -1, -1 };
    for (size_t i = 0; i < PN_ARRAY_LEN(ON); i++) sim_post_cap(ON[i], PART[i] < 0 || sim_fault((sim_part_t)PART[i]) != SIM_F_DEAD);
    post_batt();
    if (sim_sys_usb_in()) sim_post_n(PN_EV_USB, 1);
    if (strstr(" " SIM_STUBS " ", " screen ")) p_screen(NULL, PN_SCR_ON, 70);      /* 管屏的模块还没写：没人开屏，这里替它开 */
}

void sim_sys_start(void)
{
    sim_loop_init(&s_loop, "sys", false);
    s_th = sim_thread("sys", run, NULL);
}
void sim_sys_stop(void)
{
    atomic_store(&s_stop, true);
    sim_loop_kick(&s_loop);
    pthread_join(s_th, NULL);
}

/* ==================== 状态 ==================== */

void sim_sys_save(cJSON *w)                                         /* 重启以后还在的：电池、插着的线、标签里的网址 */
{
    cJSON *o = cJSON_AddObjectToObject(w, "sys");
    cJSON_AddNumberToObject(o, "pct", s_bat.pct);
    cJSON_AddNumberToObject(o, "mv", s_bat.mv);
    cJSON_AddNumberToObject(o, "temp", s_bat.temp);
    cJSON_AddBoolToObject(o, "ext", s_bat.ext);
    cJSON_AddBoolToObject(o, "usb", s_usb_in);
    cJSON_AddBoolToObject(o, "usb_out", s_usb_out);
    cJSON_AddStringToObject(o, "nfc", s_nfc);
}

void sim_sys_load(const cJSON *w)
{
    const cJSON *o = cJSON_GetObjectItem(w, "sys"), *v;
    if ((v = cJSON_GetObjectItem(o, "pct"))) s_bat.pct = v->valueint;
    if ((v = cJSON_GetObjectItem(o, "mv"))) s_bat.mv = v->valueint;
    if ((v = cJSON_GetObjectItem(o, "temp"))) s_bat.temp = v->valueint;
    s_bat.ext = cJSON_IsTrue(cJSON_GetObjectItem(o, "ext"));
    s_usb_in = cJSON_IsTrue(cJSON_GetObjectItem(o, "usb"));
    s_usb_out = cJSON_IsTrue(cJSON_GetObjectItem(o, "usb_out"));
    if ((v = cJSON_GetObjectItem(o, "nfc")) && v->valuestring) snprintf(s_nfc, sizeof s_nfc, "%s", v->valuestring);
}

void sim_sys_state(cJSON *sim)
{
    char p[640];
    ship_path(p);
    sim_batt_t b = sim_sys_batt_get();
    bool led_dead = sim_fault(SIM_P_LED) == SIM_F_DEAD;
    pthread_mutex_lock(&s_mu);
    cJSON *o = cJSON_AddObjectToObject(sim, "screen");
    cJSON_AddStringToObject(o, "mode", SCR[s_scr.mode]);
    cJSON_AddNumberToObject(o, "pct", s_scr.pct);
    o = cJSON_AddObjectToObject(sim, "leds");
    for (int i = 0; i < PN_LED_COUNT; i++) cJSON_AddStringToObject(o, LED[i], LEDM[led_dead ? 0 : s_led[i]]);      /* 眼睛看到的，不是核心要的 */
    o = cJSON_AddArrayToObject(sim, "haptics");
    for (uint32_t i = s_hap_n > HAP_N ? s_hap_n - HAP_N : 0; i < s_hap_n; i++) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddNumberToObject(e, "n", i);
        cJSON_AddNumberToObject(e, "t", (double)s_hap[i % HAP_N].t);
        cJSON_AddStringToObject(e, "kind", HAP[s_hap[i % HAP_N].h]);
        cJSON_AddItemToArray(o, e);
    }
    o = cJSON_AddObjectToObject(sim, "keys");
    for (int i = 0; i < PN_KEY_COUNT; i++) cJSON_AddBoolToObject(o, KEY[i], s_key[i].down);
    cJSON_AddStringToObject(sim, "nfc_url", s_nfc);
    o = cJSON_AddObjectToObject(sim, "batt");
    cJSON_AddNumberToObject(o, "pct", b.pct);
    cJSON_AddNumberToObject(o, "mv", b.mv);
    cJSON_AddBoolToObject(o, "ext", b.ext);
    cJSON_AddNumberToObject(o, "temp_c", b.temp_c);
    cJSON_AddBoolToObject(o, "hot", s_bat.hot);
    o = cJSON_AddObjectToObject(sim, "sleep");
    cJSON_AddStringToObject(o, "level", SLEEP[s_sleep.level]);
    cJSON_AddNumberToObject(o, "wake_at", (double)s_sleep.wake_at);
    o = cJSON_AddObjectToObject(sim, "usb");
    cJSON_AddBoolToObject(o, "in", s_usb_in);
    cJSON_AddBoolToObject(o, "drive", s_drive);
    cJSON_AddStringToObject(o, "path", sim_usb_path());
    pthread_mutex_unlock(&s_mu);
    cJSON_AddNumberToObject(sim, "mem_used", (double)atomic_load(&s_used));
    cJSON_AddBoolToObject(sim, "shipped", !access(p, F_OK));
}

const char *sim_sys_boot_hold(int ms)                               /* 关着机时按住左键：够久才开机 */
{
    char p[640];
    ship_path(p);
    if (!access(p, F_OK) && ms < BOOT_HOLD_MS) return "出过厂的要按住 2.2 秒才开机";
    sim_go(SIM_GO_ON, PN_BOOT_POWER_ON);
    return NULL;
}
