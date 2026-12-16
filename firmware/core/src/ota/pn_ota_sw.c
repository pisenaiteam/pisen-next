/*
 * pn_ota_sw.c —— 换版本：装上、重启、试运行、退回，和 OTA 页。
 *
 * 主控（p4）：只改启动分区，然后重启。新版本第一次跑是「试运行」，没点头之前再重启一次就会退回旧的（启动程序管）。
 *   点头的条件：核心起来了（走到这里就算）、片内存储写得进也读得回、无线芯片报过到、并且撑过了开机头几秒。
 *   两分钟还没凑齐就不点头直接重启，让它退回去。中途死机、看门狗复位也一样会退回去。
 * 无线芯片（c6）：不重启主控，在工人线程里把程序传过去，它自己重启；报上来的版本号对得上就算成。它那边也有自己的试运行。
 * 字库和图片（res）：收的时候就直接写在那块分区上，只是重启以后才重新读。
 *
 * 换之前、换之后都记在盘上（ota_log_t）。开机时「记着要换成 X，跑的却不是 X」= 退回来了。
 * 成没成都存着，直到手机确认收到（docs/02 §15）。
 */
#include "pn_ota_i.h"
#include <string.h>

#define PN_TAG        "ota"
#define REPLY_MS      500                              /* 答应以后等多久再动手：应答和 ota_evt 要先送到手机，接下来可能就断了 */
#define C6_TYP_MS     20000                            /* 给无线芯片换程序一般多久，只用来画进度（仿真里 13–16 秒）。待样机定 */
#define C6_BOOT_MS    60000                            /* 换好以后最多等它多久 */
#define TRIAL_TICK    1000
#define TRIAL_MIN_MS  5000                             /* 开机后至少跑多久才点头：头几秒最容易死机 */
#define TRIAL_MAX_MS  120000                           /* 两分钟没过就退回去（docs/02 §7、events.json 的 ota.trial） */

static bool is_c6(const ota_t *s) { return s->log.target == PNE_OTA_TARGET_C6; }

/* 埋点里的版本号：主×10000 + 次×100 + 修 */
static int32_t ver_num(const char *v)
{
    int32_t n = 0;
    for (int i = 0; i < 3; i++) {
        int32_t k = 0;
        for (; *v >= '0' && *v <= '9'; v++) k = PN_MIN(k * 10 + (*v - '0'), i ? 99 : 9999);
        n = n * 100 + k;
        if (*v == '.') v++;
    }
    return n;
}

/* ==================== 占着屏、说结果 ==================== */

static void guard(pn_core_t *c, ota_t *s, bool on)
{
    if (on == s->guard) return;
    s->guard = on;
    pn_no_sleep(c, "ota", on);
    pn_keep_on(c, "ota", on);
}

static void show(pn_core_t *c)
{
    if (pn_page(c) == PN_PG_OTA) pn_touch_page(c, PN_PG_OTA);
    else if (pn_ota_on(c) || pn_page(c) == PN_PG_BOOT || pn_can_popup(c)) pn_go(c, PN_PG_OTA, NULL);       /* 用户正忙着别的就不抢，手机会说 */
}

void ota_leave(pn_core_t *c) { if (pn_page(c) == PN_PG_OTA) pn_home(c, PN_SHEET_MIN); }

static void told(pn_core_t *c, void *arg, int err)
{
    ota_t *s = arg;
    s->telling = false;
    if (err || s->log.st < LOG_DONE) return;
    s->log.told = true;
    ota_save(c, false);
}

void ota_tell(pn_core_t *c, ota_t *s)
{
    const ota_log_t *l = &s->log;
    if (s->sw) { ota_evt(c, l->target, s->sw == SW_TRIAL ? PNE_OTA_ST_TRIAL : PNE_OTA_ST_APPLYING, 100, l->to, 0); return; }
    if (l->st < LOG_DONE || l->told || s->telling) return;
    pn_p_ota_evt_t e = { .target = l->target, .st = l->st == LOG_DONE ? PNE_OTA_ST_DONE : PNE_OTA_ST_FAILED, .pct = 100, .has = PN_P_OTA_EVT_HAS_VER | (l->err ? PN_P_OTA_EVT_HAS_ERR : 0) };
    PN_COPY(e.ver, l->to);
    if (l->err) PN_COPY(e.err, pn_err_wire(l->err));
    s->telling = pn_push(c, pn_p_ota_evt_enc(&e), PN_PUSH_ACK, told, s) == PN_OK;          /* 要手机点头：没收到就下次连上再说 */
}

/* 有结果了。ran：新版本跑起来过（或者本该跑起来） */
static void result(pn_core_t *c, ota_t *s, int err, bool ran)
{
    ota_log_t *l = &s->log;
    pn_timer_stop(c, &s->t_sw);
    if (ran) pn_trace(c, PN_T_OTA_TRIAL, !err, err, ver_num(l->to));
    if (err) PN_LOGE(c, "目标 %u 没换成 %s：%s", l->target, l->to, pn_err_name(err)); else PN_LOGI(c, "目标 %u 已经是 %s", l->target, l->to);
    l->st = err ? LOG_FAIL : LOG_DONE; l->err = err; l->in = ran; l->told = false;
    s->sw = SW_NONE;
    guard(c, s, false);
    ota_save(c, true);
    ota_tell(c, s);
    show(c);
}

/* ==================== 换上 ==================== */

static void late_fire(pn_core_t *c, void *arg) { result(c, arg, PN_E_TIMEOUT, true); }         /* 无线芯片一直没起来 */

static void apply_fire(pn_core_t *c, void *arg)
{
    ota_t *s = arg;
    if (s->sw == SW_WAIT) {
        s->sw = SW_APPLY; s->sw_at = pn_now(c);
        if (is_c6(s)) { s->log.st = LOG_TRY; ota_save(c, true); }            /* 要传十几秒到一分钟，中间断电的话开机要知道换到一半 */
        int r = ota_post(c, OJ_APPLY, NULL);
        if (r == PN_E_AGAIN) s->sw = SW_WAIT; else if (r) { result(c, s, r, false); return; }
    }
    pn_timer_start(c, &s->t_sw, s->sw == SW_WAIT ? OTA_RETRY_MS : TRIAL_TICK, apply_fire, s);      /* 之后每秒重画一次进度 */
    pn_touch_page(c, PN_PG_OTA);
}

int ota_apply(pn_core_t *c, void *st, pn_rpc_t *r)
{
    ota_t *s = st;
    if (s->sw) return PN_E_AGAIN;
    if (s->st != RX_READY) return PN_E_NOTFOUND;
    if ((r->err = ota_cannot(c))) return PN_E_STATE;
    const pn_m_fw_t *fw = pn_fw(c); const ota_pkg_t k = s->pkg;
    ota_halt(c, s, PN_E_CANCELLED, NULL);
    ota_forget(c, s);                                  /* 换了以后平台就不认这个包了，没换成也得重新收 */
    s->log = (ota_log_t){ .target = k.target };
    PN_COPY(s->log.to, k.ver);
    PN_COPY(s->log.from, k.target == PNE_OTA_TARGET_P4 ? fw->p4 : k.target == PNE_OTA_TARGET_C6 ? fw->c6 : fw->res);
    s->sw = SW_WAIT; s->sw_at = pn_now(c); s->c6_up = false;
    guard(c, s, true);
    pn_wake(c, "ota");
    show(c);
    ota_tell(c, s);
    pn_timer_start(c, &s->t_sw, REPLY_MS, apply_fire, s);
    return PN_OK;
}

static void applied(pn_core_t *c, ota_t *s, int err)
{
    if (s->sw != SW_APPLY) return;
    pn_trace(c, PN_T_OTA_APPLY, !err, err ? err : ver_num(s->log.from), 0);
    if (err) { result(c, s, err, false); return; }
    s->log.in = true;
    if (is_c6(s)) {
        if (s->c6_up) { result(c, s, PN_OK, true); return; }
        s->sw = SW_RADIO;
        pn_timer_start(c, &s->t_sw, C6_BOOT_MS, late_fire, s);
        return;
    }
    s->log.st = LOG_TRY; s->sw = SW_REBOOT;
    pn_timer_stop(c, &s->t_sw);
    ota_save(c, true);
    pn_power_reboot(c, "升级");                          /* 它会等盘写完 */
}

void ota_radio_up(pn_core_t *c, ota_t *s, const char *fw)
{
    PN_COPY(s->c6, fw); s->radio = true;
    if (!is_c6(s) || s->log.st != LOG_TRY) return;
    const bool hit = !strncmp(s->c6, s->log.to, sizeof s->c6 - 1);
    if (s->sw == SW_APPLY) s->c6_up |= hit;            /* 它起来得比工人交差还早 */
    else if (s->sw == SW_RADIO || !s->sw) result(c, s, hit ? PN_OK : PN_E_INTERNAL, true);
}

/* ==================== 开机、试运行 ==================== */

static void ask_fire(pn_core_t *c, void *arg) { ota_boot(c, arg); }
void ota_boot(pn_core_t *c, ota_t *s)
{
    if (ota_post(c, OJ_ASK, NULL)) pn_timer_start(c, &s->t_sw, OTA_RETRY_MS, ask_fire, s);
}

static void trial_tick(pn_core_t *c, void *arg)
{
    ota_t *s = arg; const int64_t up = pn_now(c);
    if (!s->disk && !s->probing) s->probing = ota_post(c, OJ_PROBE, NULL) == PN_OK;
    if (s->disk && s->radio && up >= TRIAL_MIN_MS && !s->confirming) s->confirming = ota_post(c, OJ_CONFIRM, NULL) == PN_OK;
    if (up < TRIAL_MAX_MS) return;
    /* 没过：不点头就重启，启动程序会换回旧版本。原因记在盘上，旧版本起来以后告诉手机 */
    pn_timer_stop(c, &s->t_sw);
    s->log.err = s->disk ? PN_E_TIMEOUT : PN_E_IO;
    PN_LOGE(c, "新版本 %s 没过检查：存储 %d，无线 %d", s->log.to, s->disk, s->radio);
    s->sw = SW_REBOOT; s->back = true;
    ota_save(c, true);
    show(c);
    pn_power_reboot(c, "升级");
}

static void asked(pn_core_t *c, ota_t *s, bool trial)
{
    ota_log_t *l = &s->log; const pn_m_fw_t *fw = pn_fw(c);
    if (trial) {
        if (l->st != LOG_TRY || l->target != PNE_OTA_TARGET_P4) *l = (ota_log_t){ .st = LOG_TRY, .target = PNE_OTA_TARGET_P4, .in = true };     /* 换上以后马上断电，没来得及记 */
        PN_COPY(l->to, fw->p4);
        s->sw = SW_TRIAL;
        guard(c, s, true);
        show(c);
        pn_timer_every(c, &s->t_sw, TRIAL_TICK, trial_tick, s);
        return;
    }
    if (l->st != LOG_TRY) return;
    if (l->target == PNE_OTA_TARGET_P4) result(c, s, strcmp(fw->p4, l->to) ? l->err ? l->err : PN_E_INTERNAL : PN_OK, true);
    else if (l->target == PNE_OTA_TARGET_RES) result(c, s, strcmp(fw->res, l->to) ? PN_E_INTERNAL : PN_OK, true);
    else if (s->radio) ota_radio_up(c, s, s->c6);      /* 换到一半断的电：平台开机会自己把它救回来，看它报哪个版本 */
    else pn_timer_start(c, &s->t_sw, C6_BOOT_MS, late_fire, s);
}

void ota_sw_done(pn_core_t *c, ota_t *s, const ota_job_t *j)
{
    if (j->what == OJ_ASK) asked(c, s, j->yes);
    else if (j->what == OJ_APPLY) applied(c, s, j->err);
    else if (j->what == OJ_PROBE) { s->probing = false; s->disk = !j->err; if (j->err) PN_LOGW(c, "存储写不进：%s", pn_err_name(j->err)); }
    else if (j->what == OJ_CONFIRM) { s->confirming = false; if (!j->err && s->sw == SW_TRIAL) result(c, s, PN_OK, true); }        /* 没点成的下一秒再来 */
}

/* ==================== 画面 ==================== */

void ota_fill(pn_core_t *c, ota_t *s, pn_ota_vm_t *v)
{
    const ota_log_t *l = &s->log; const uint32_t rev = v->rev;
    memset(v, 0, sizeof *v); v->rev = rev; v->pct = 100;
    if (s->sw == SW_TRIAL) { PN_COPY(v->title, "正在检查新版本"); PN_COPY(v->sub, "别断电，马上就好"); return; }
    if (s->back) { PN_COPY(v->title, "正在退回原来的版本"); PN_COPY(v->sub, "别断电，马上就好"); return; }
    if (s->sw) {
        PN_COPY(v->title, "正在升级，别断电");
        PN_COPY(v->sub, is_c6(s) ? "在更新蓝牙和 Wi-Fi，手机会断开一会儿" : "马上会自己重启，等一会儿就好");
        if (is_c6(s)) v->pct = (uint8_t)(s->sw == SW_WAIT ? 0 : PN_MIN((pn_now(c) - s->sw_at) * 100 / C6_TYP_MS, 95));        /* 平台不报进度，照一般要多久估的 */
        return;
    }
    v->failed = l->st == LOG_FAIL;
    v->main = (pn_btn_vm_t){ .label = "好", .on = true };
    if (!v->failed) {
        PN_COPY(v->title, "升级好了");
        if (l->target == PNE_OTA_TARGET_P4) PN_FMT(v->sub, "现在的版本是 %s", l->to);
        else PN_COPY(v->sub, is_c6(s) ? "蓝牙和 Wi-Fi 已经是新的了" : "字体和图片已经是新的了");
    } else if (!l->in) { PN_COPY(v->title, "没装上"); PN_COPY(v->sub, "原来的版本不受影响，在手机上再升级一次"); }
    else if (l->target == PNE_OTA_TARGET_P4) {
        PN_COPY(v->title, "新版本没启动成功");
        PN_FMT(v->sub, "已经退回%s%s，照常能用", l->from[0] ? " " : "原来的版本", l->from);
    } else { PN_COPY(v->title, "没升级成"); PN_COPY(v->sub, is_c6(s) ? "蓝牙和 Wi-Fi 还是原来的版本，在手机上再升级一次" : "字体和图片没换成，在手机上再升级一次"); }
}
