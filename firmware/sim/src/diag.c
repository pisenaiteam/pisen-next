/*
 * diag.c —— 自检：每一项给一个像真的读数。能真量的真量（录一段麦算底噪、和虚拟 C6 来回发包、等人按键），
 * 其余给上下限中间的数。坏了以后读数怎么变，和真功能查的是同一张故障表（fault.c），所以两边对得上。
 *
 * 过没过由核心按 protocol/selftest.json 判，这里不写门限；只有「没装」「跳过」「根本没反应」由这里说。
 * 要人动手的项里只有三颗键真的等人（POST /key），其余当作人已经照做了。
 * 会断电、会重启的几项（pwr.kill、age.reboot……）只给数，不真做。
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pn_diag_gen.h"
#include "pn_internal.h"
#include "pn_rl.h"
#include "sim_io.h"

#define STEP_MS 150                     /* 每项最少装作在忙多久；真机的耗时见总表的 ms */
#define KEY_MS  10000                   /* 等人按键。没按 = 跳过 */

static atomic_bool s_cancel;
static pn_boot_why_t s_why;
static bool s_crashed;
static pn_crash_t s_crash;

/* 这个部件好的时候、完全坏了、变弱、有杂音、时好时坏，各读到多少 */
static float by(sim_part_t p, float ok, float dead, float weak, float noisy, float flaky)
{
    switch (sim_fault(p)) {
    case SIM_F_DEAD: return dead;
    case SIM_F_WEAK: return weak;
    case SIM_F_NOISY: return noisy;
    case SIM_F_FLAKY: return flaky;
    default: return ok;
    }
}
static bool dead(sim_part_t p) { return sim_fault(p) == SIM_F_DEAD; }

/* 总表里只有一头有限的，或者两头都没有的，中间没法取，这里写明 */
static const float TYPICAL[PN_DIAG_N] = {
    [PN_D_CHIP_REV] = 301, [PN_D_MEM_HEAP] = 214, [PN_D_SD_SPEED_W] = 9.6f, [PN_D_SD_SPEED_R] = 17.8f, [PN_D_C6_BOOT] = 412, [PN_D_C6_HEAP] = 151,
    [PN_D_PWR_ADC] = 4, [PN_D_PWR_BATT_IN] = 40, [PN_D_SPK_LINEAR] = 0.8f, [PN_D_SPK_DELAY] = 46, [PN_D_TP_RAW] = 3.1f, [PN_D_RAIL_1V1] = 1.1f, [PN_D_RAIL_1V8] = 1.8f,
    [PN_D_MIC_SENS] = 0.9f, [PN_D_CLK_DRIFT] = 12, [PN_D_PWR_CHARGE] = 6, [PN_D_AGE_TEMP] = 52, [PN_D_AGE_LEAK] = 0.4f, [PN_D_PWR_KILL] = 14,
};
static float typical(int i)
{
    const pn_diag_def_t *d = &PN_DIAG[i];
    if (TYPICAL[i] != 0) return TYPICAL[i];
    if (isfinite(d->lo) && isfinite(d->hi)) return (d->lo + d->hi) / 2;
    return isfinite(d->lo) ? d->lo : 0;
}

static void set(pn_diag_raw_t *r, float v, int st) { r->val = v; if (st) r->st = (uint8_t)st; }

/* ==================== 麦 ==================== */

static void mics(int i, pn_diag_raw_t *r)
{
    float n[4], s[4], lo = 0, hi = -200;
    int alive = 0;
    for (int c = 0; c < 4; c++) {
        alive += !sim_mic_test(c, &n[c], &s[c]);
        lo = fminf(lo, s[c]); hi = fmaxf(hi, s[c]);
    }
    snprintf(r->extra, sizeof r->extra, "底噪 %.1f %.1f %.1f %.1f；1 kHz %.1f %.1f %.1f %.1f dBFS", n[0], n[1], n[2], n[3], s[0], s[1], s[2], s[3]);
    switch (i) {
    case PN_D_MIC_ALIVE: r->val = (float)alive; break;
    case PN_D_MIC_MAP: r->val = (float)alive; break;                /* 敲哪里哪一颗响；没数据的那颗对不上 */
    case PN_D_MIC_PAIR12: r->val = dead(SIM_P_MIC1) || dead(SIM_P_MIC2) ? 0 : 1.3f; break;      /* 坏的那一路照抄同一根线上的另一颗，相减就是 0 */
    case PN_D_MIC_PAIR34: r->val = dead(SIM_P_MIC3) || dead(SIM_P_MIC4) ? 0 : 1.3f; break;
    case PN_D_MIC_BALANCE: case PN_D_MIC_SENS: r->val = hi - lo + 0.4f; break;
    default: r->val = n[i - PN_D_MIC_CH1_NOISE]; break;
    }
}

/* ==================== 隔着 C6 的 ==================== */

static void ask_c6(uint8_t what, int32_t arg, int ms, pn_diag_raw_t *r, float scale)
{
    int32_t v = 0, v2 = 0;
    int e = sim_radio_diag(what, arg, NULL, 0, &v, &v2, ms);
    set(r, (float)v * scale, e ? PNE_DIAG_ST_FAIL : 0);
    r->val2 = (float)v2;
    if (e) snprintf(r->extra, sizeof r->extra, "C6 没答，错误 %d", e);
}

static void echo(int rounds, pn_diag_raw_t *r)
{
    uint8_t b[400];
    int bad = 0, v;
    for (int k = 0; k < rounds && !atomic_load(&s_cancel); k++) {
        int32_t a, c;
        arc4random_buf(b, sizeof b);
        bad += sim_radio_diag(PN_RL_DIAG_ECHO, 0, b, sizeof b, &a, &c, 1000) != PN_OK;
        if (bad >= 3) { bad += rounds - 1 - k; break; }             /* 明摆着不通，不必一包包等超时 */
    }
    v = bad;
    set(r, (float)v, 0);
    snprintf(r->extra, sizeof r->extra, "%d 包，每包 %zu 字节，错 %d", rounds, sizeof b, bad);
}

static void c6_reset(pn_diag_raw_t *r)
{
    sim_c6_reset();
    sim_nap(sim_lane_loop(), 100);                                  /* 复位脚拉低这么久 */
    for (int64_t end = sim_now() + 5000; sim_now() < end && !atomic_load(&s_cancel); ) {
        int32_t v, v2;
        if (!sim_radio_diag(PN_RL_DIAG_WAKE_PIN, 1, NULL, 0, &v, &v2, 300)) { set(r, 1, 0); return; }
    }
    set(r, 0, PNE_DIAG_ST_FAIL);
}

/* ==================== 链路 ==================== */

/* 平台看得到的就那么多：绑没绑、会话过没过，真正知道的是核心 */
static void links(int i, pn_diag_raw_t *r)
{
    cJSON *w = cJSON_CreateObject(), *c;
    sim_c6_state(w);
    sim_wifi_state(w);
    const cJSON *ble = cJSON_GetObjectItem(w, "ble"), *wifi = cJSON_GetObjectItem(w, "wifi");
    bool enc = false, up = !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(wifi, "st")), "up"), cfg = *cJSON_GetStringValue(cJSON_GetObjectItem(wifi, "ssid")), ok;
    cJSON_ArrayForEach(c, cJSON_GetObjectItem(w, "conns")) enc |= cJSON_IsTrue(cJSON_GetObjectItem(c, "enc"));
    int kbps = cJSON_GetObjectItem(ble, "kbps")->valueint, lag = cJSON_GetObjectItem(ble, "lag_ms")->valueint;
    bool bound = cJSON_GetObjectItem(w, "bonds")->valueint > 0, ancs = !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(w, "ancs"), "st")), "ready");
    cJSON_Delete(w);
    const int FAIL = PNE_DIAG_ST_FAIL, ABSENT = PNE_DIAG_ST_ABSENT;
    switch (i) {
    case PN_D_CONN_BOUND: set(r, bound, bound ? 0 : ABSENT); break;
    case PN_D_CONN_PHONE: case PN_D_CONN_SESSION: set(r, enc, enc ? 0 : FAIL); break;
    case PN_D_CONN_TIME: sim_epoch(&ok); set(r, ok, ok ? 0 : FAIL); break;
    case PN_D_CONN_RTT: set(r, (float)(90 + 2 * lag) + by(SIM_P_BLE, 0, 0, 900, 200, 400), enc ? 0 : FAIL); break;
    case PN_D_CONN_RSSI: set(r, by(SIM_P_BLE, -54, -127, -91, -70, -82), enc ? 0 : FAIL); break;
    case PN_D_CONN_TPUT: set(r, (float)kbps * by(SIM_P_BLE, 0.85f, 0, 0.14f, 0.5f, 0.3f), enc ? 0 : FAIL); break;
    case PN_D_CONN_ANCS: set(r, ancs, ancs ? 0 : ABSENT); break;
    case PN_D_CONN_WIFI_CFG: set(r, cfg, cfg ? 0 : ABSENT); break;
    case PN_D_CONN_WIFI: set(r, up, cfg ? 0 : ABSENT); break;
    case PN_D_CONN_GW: set(r, up ? by(SIM_P_WIFI, 0, 5, 2, 3, 2) : 5, cfg ? 0 : ABSENT); break;
    default: set(r, up ? by(SIM_P_WIFI, 900, 0, 60, 150, 120) : 0, cfg ? 0 : ABSENT); break;        /* conn.lan */
    }
}

static void wifi_scan(pn_diag_raw_t *r)
{
    int best = sim_wifi_rssi();
    set(r, (float)best, dead(SIM_P_WIFI) ? PNE_DIAG_ST_FAIL : best <= -127 ? PNE_DIAG_ST_SKIP : 0);
}

/* ==================== 一项 ==================== */

static void measure(int i, pn_diag_raw_t *r)
{
    const bool sd_gone = dead(SIM_P_SD), batt_dead = dead(SIM_P_BATT);
    sim_batt_t b;
    uint64_t cap, left;
    int ms;
    r->val = typical(i);
    if (PN_DIAG[i].by == PN_DIAG_BY_HUMAN) { r->st = PNE_DIAG_ST_HUMAN; return; }
    switch (i) {
    case PN_D_CHIP_CRASH: r->val = !s_crashed; break;
    case PN_D_CHIP_BROWNOUT: r->val = s_why != PN_BOOT_BROWNOUT; break;
    case PN_D_CHIP_TEMP: r->val = (float)sim_sys_batt_get().temp_c + 13; break;
    case PN_D_FLASH_RW: case PN_D_DATA_RW: r->val = by(SIM_P_FLASH, 0, 4096, 4096, 8, 3); break;
    case PN_D_DATA_MOUNT: r->val = !dead(SIM_P_FLASH); break;
    case PN_D_FW_TRIAL: r->val = !sim_ota.on_trial(NULL); break;
    case PN_D_FAC_ID: r->val = 1; break;

    case PN_D_PWR_VBAT: b = sim_sys_batt_get(); set(r, (float)b.mv, 0); break;
    case PN_D_PWR_EXT: r->val = sim_sys_batt_get().ext; break;
    case PN_D_PWR_BATT_IN: r->val = by(SIM_P_BATT, 40, 2400, 360, 420, 350); if (batt_dead) r->st = PNE_DIAG_ST_ABSENT; break;
    case PN_D_PWR_ADC: r->val = by(SIM_P_BATT, 4, 3900, 400, 150, 150); break;
    case PN_D_PWR_CHARGE: if (!sim_sys_batt_get().ext) set(r, 0, PNE_DIAG_ST_SKIP); else r->val = by(SIM_P_BATT, 6, 0, 2, 5, 1); break;
    case PN_D_KEY_STUCK: r->val = (float)sim_sys_keys_held(); break;

    case PN_D_SD_MOUNT:
        sim_fs_sd_space(&cap, &left);
        if (sd_gone) set(r, 0, PNE_DIAG_ST_ABSENT); else r->val = (float)cap / 1e6f;
        break;
    case PN_D_SD_RW: case PN_D_SD_FS: case PN_D_AGE_MIX: r->val = by(SIM_P_SD, 0, 0, 512, 64, 12); if (sd_gone) r->st = PNE_DIAG_ST_ABSENT; break;
    case PN_D_SD_SPEED_W: case PN_D_SD_SPEED_R:
        r->val *= sim_fault(SIM_P_SD) == SIM_F_SLOW ? 0.08f : by(SIM_P_SD, 1, 0, 0.3f, 1, 0.6f);
        if (sd_gone) r->st = PNE_DIAG_ST_ABSENT;
        break;
    case PN_D_SD_SYNC: r->val = 21 + (float)(sim_fault(SIM_P_SD) == SIM_F_SLOW ? sim_fault_ms(SIM_P_SD) : 0); if (sd_gone) r->st = PNE_DIAG_ST_ABSENT; break;
    case PN_D_SD_FREE: sim_fs_sd_space(&cap, &left); r->val = (float)left / 1e6f; if (sd_gone) r->st = PNE_DIAG_ST_ABSENT; break;
    case PN_D_SD_OFF: if (sd_gone) set(r, 0, PNE_DIAG_ST_ABSENT); break;
    case PN_D_SD_CYCLE: r->val = by(SIM_P_SD, 10, 0, 8, 10, 7); if (sd_gone) r->st = PNE_DIAG_ST_ABSENT; break;

    case PN_D_C6_BOOT: case PN_D_C6_FW: case PN_D_C6_CRASH: case PN_D_C6_HEAP:
        if (!sim_radio_up()) set(r, i == PN_D_C6_BOOT ? 30000 : 0, PNE_DIAG_ST_FAIL);
        else if (i == PN_D_C6_BOOT && sim_fault(SIM_P_C6) == SIM_F_SLOW) r->val += (float)sim_fault_ms(SIM_P_C6) * 4;
        break;
    case PN_D_C6_SDIO_ECHO: echo(16, r); break;
    case PN_D_C6_SDIO_FAST: echo(8, r); break;
    case PN_D_C6_WAKE_P4: ask_c6(PN_RL_DIAG_WAKE_PIN, 1, 1000, r, 1); break;
    case PN_D_C6_WAKE_C6: ask_c6(PN_RL_DIAG_BOOT_PIN, 0, 1000, r, 1); break;
    case PN_D_C6_RESET: c6_reset(r); break;
    case PN_D_CLK_SRC: r->val = by(SIM_P_C6, 1, 0, 0, 1, 1); if (dead(SIM_P_C6)) r->st = PNE_DIAG_ST_FAIL; break;
    case PN_D_CLK_FREQ: ask_c6(PN_RL_DIAG_RTC32K, 1000, 3000, r, 0.01f); break;
    case PN_D_CLK_DRIFT: r->val = by(SIM_P_C6, 12, 0, 4800, 12, 12); if (dead(SIM_P_C6)) r->st = PNE_DIAG_ST_FAIL; break;
    case PN_D_C6_TEMP: ask_c6(PN_RL_DIAG_TEMP, 0, 1000, r, 0.1f); break;
    case PN_D_RF_BLE:
        ask_c6(PN_RL_DIAG_BLE_SCAN, 3000, 5000, r, 1);              /* 扫到几台、最强的多少；这一项要的是后一个 */
        if (!r->st && !r->val) r->st = dead(SIM_P_BLE) ? PNE_DIAG_ST_FAIL : PNE_DIAG_ST_SKIP;
        snprintf(r->extra, sizeof r->extra, "扫到 %.0f 台", r->val);
        r->val = r->val2;
        break;
    case PN_D_RF_WIFI: wifi_scan(r); break;

    case PN_D_NFC_TAG: r->val = by(SIM_P_NFC, 4, 0, 4, 4, 0); if (dead(SIM_P_NFC)) r->st = PNE_DIAG_ST_FAIL; break;
    case PN_D_NFC_FORMAT: r->val = by(SIM_P_NFC, 1, 0, 1, 1, 0); break;
    case PN_D_NFC_RW: r->val = by(SIM_P_NFC, 0, 64, 0, 9, 5); break;
    case PN_D_NFC_FIELD: r->val = by(SIM_P_NFC, 1, 0, 0, 1, 0); break;

    case PN_D_MIC_ALIVE: case PN_D_MIC_PAIR12: case PN_D_MIC_PAIR34: case PN_D_MIC_CH1_NOISE: case PN_D_MIC_CH2_NOISE: case PN_D_MIC_CH3_NOISE: case PN_D_MIC_CH4_NOISE:
    case PN_D_MIC_BALANCE: case PN_D_MIC_MAP: case PN_D_MIC_SENS: mics(i, r); break;

    case PN_D_SPK_LOOP: r->val = by(SIM_P_SPK, 34, 0.3f, 14, 31, 12); if (dead(SIM_P_SPK)) r->st = PNE_DIAG_ST_ABSENT; break;
    case PN_D_SPK_LINEAR: r->val = by(SIM_P_SPK, 0.8f, 9, 3.6f, 4.2f, 5); break;
    case PN_D_SPK_SLOT: r->val = by(SIM_P_SPK, 6, 0, 6, 6, 3); break;
    case PN_D_SPK_THD: r->val = by(SIM_P_SPK, -42, 0, -38, -12, -24); break;
    case PN_D_MOTOR_RUN: r->val = by(SIM_P_MOTOR, 27, 0.2f, 9, 22, 8); if (dead(SIM_P_MOTOR)) r->st = PNE_DIAG_ST_ABSENT; break;

    case PN_D_KEY_LEFT: case PN_D_KEY_RIGHT: case PN_D_KEY_AI:
        ms = sim_sys_key_wait((pn_key_t)(i - PN_D_KEY_LEFT + PN_KEY_LEFT), KEY_MS, &s_cancel);
        set(r, (float)ms, ms ? 0 : PNE_DIAG_ST_SKIP);
        break;
    case PN_D_KEY_AI_BOOT: r->val = by(SIM_P_KEY_AI, 1, 0, 0, 1, 0); break;

    case PN_D_TP_ID: r->val = by(SIM_P_TOUCH, 1, 0, 1, 1, 0); if (dead(SIM_P_PANEL)) set(r, 0, PNE_DIAG_ST_ABSENT); break;
    case PN_D_DISP_DSI: r->val = by(SIM_P_PANEL, 1, 0, 1, 1, 0); break;
    case PN_D_DISP_CYCLE: r->val = by(SIM_P_PANEL, 100, 0, 100, 100, 67); break;
    case PN_D_TP_GRID: r->val = by(SIM_P_TOUCH, 0, 192, 12, 0, 31); break;
    case PN_D_TP_RAW: r->val = by(SIM_P_TOUCH, 3.1f, 100, 18, 44, 25); break;

    case PN_D_USB_ENUM: if (!sim_sys_usb_in()) set(r, 0, PNE_DIAG_ST_SKIP); break;

    case PN_D_CONN_BOUND: case PN_D_CONN_PHONE: case PN_D_CONN_SESSION: case PN_D_CONN_TIME: case PN_D_CONN_RTT: case PN_D_CONN_RSSI: case PN_D_CONN_TPUT: case PN_D_CONN_ANCS:
    case PN_D_CONN_WIFI_CFG: case PN_D_CONN_WIFI: case PN_D_CONN_GW: case PN_D_CONN_LAN: links(i, r); break;
    default: break;
    }
}

static int d_run(void *ctx, const char *id, pn_diag_raw_t *r)
{
    (void)ctx;
    ON_WORKER();
    int i = pn_diag_find(id);
    if (i < 0) return PN_E_UNSUPPORTED;
    atomic_store(&s_cancel, false);
    memset(r, 0, sizeof *r);
    sim_nap(sim_lane_loop(), PN_MIN((int)PN_DIAG[i].ms, STEP_MS));
    measure(i, r);
    if (!r->extra[0]) snprintf(r->extra, sizeof r->extra, "模拟器给的 %.4g", r->val);
    return atomic_load(&s_cancel) ? PN_E_CANCELLED : PN_OK;
}

static void d_cancel(void *ctx) { (void)ctx; atomic_store(&s_cancel, true); sim_touch(); }

/* ==================== 死机 ==================== */

static void crash_path(char p[640]) { snprintf(p, 640, "%s/.sim/crash.json", g_opt.data); }

/* 真机是把闪存里的转储抄到片内盘。这里编一份，大小和去处一样，内容一看就知道是假的 */
void sim_diag_crash(pn_boot_why_t why)
{
    char p[640], dir[640];
    s_why = why;
    s_crashed = why == PN_BOOT_PANIC || why == PN_BOOT_WDT;
    crash_path(p);
    if (s_crashed) {
        static const char TEXT[] = "pn_sim 编的死机转储，不是真的 ELF。\n";
        uint8_t dump[4096] = { 0 };
        snprintf(dir, sizeof dir, "%s/data/crash", g_opt.data);
        sim_mkdirs(dir);
        snprintf(dir, sizeof dir, "%s/data/crash/last.bin", g_opt.data);
        memcpy(dump, TEXT, sizeof TEXT);
        sim_write_file(dir, dump, sizeof dump);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "why", why == PN_BOOT_WDT ? "看门狗超时" : "Load access fault");
        cJSON_AddNumberToObject(o, "at", (double)g_opt.epoch_ms);
        cJSON_AddNumberToObject(o, "size", sizeof dump);
        char *t = cJSON_PrintUnformatted(o);
        sim_write_file(p, t, strlen(t));
        cJSON_free(t);
        cJSON_Delete(o);
    }
    uint8_t *t = sim_read_file(p, NULL);
    cJSON *o = t ? cJSON_Parse((char *)t) : NULL;
    if (o) {
        snprintf(s_crash.why, sizeof s_crash.why, "%s", cJSON_GetStringValue(cJSON_GetObjectItem(o, "why")));
        snprintf(s_crash.task, sizeof s_crash.task, "core");
        snprintf(s_crash.pc, sizeof s_crash.pc, "0x4ff1a2c4");
        sim_ota_version(1, s_crash.ver);
        s_crash.at = (int64_t)cJSON_GetObjectItem(o, "at")->valuedouble;
        s_crash.size = (uint32_t)cJSON_GetObjectItem(o, "size")->valueint;
    }
    free(t);
    cJSON_Delete(o);
}

static int d_crash(void *ctx, pn_crash_t *out)
{
    (void)ctx;
    ON_WORKER();
    if (!s_crash.why[0]) return PN_E_NOTFOUND;
    *out = s_crash;
    return PN_OK;
}

/* ==================== 截图、代点 ==================== */

static int d_shot(void *ctx, void **buf, uint32_t *size, uint16_t *w, uint16_t *h) { (void)ctx; return sim_ui_shot(buf, size, w, h); }

static void *tap_run(void *arg)
{
    sim_pt_t *p = arg;
    sim_ui_touch(p, 2);
    free(p);
    return NULL;
}

static int d_tap(void *ctx, uint16_t x, uint16_t y, uint16_t x2, uint16_t y2, uint16_t ms)
{
    (void)ctx;
    sim_pt_t *p = malloc(2 * sizeof *p);
    p[0] = (sim_pt_t){ x, y, 0 };
    p[1] = (sim_pt_t){ x2, y2, ms };
    pthread_detach(sim_thread("tap", tap_run, p));                  /* 马上返回，手指慢慢抬 */
    return PN_OK;
}

const pn_diag_port_t sim_diag = { .run = d_run, .cancel = d_cancel, .crash = d_crash, .shot = d_shot, .tap = d_tap };
