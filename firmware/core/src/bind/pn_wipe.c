/*
 * pn_wipe.c —— 清空。解绑和恢复出厂走同一条路（docs/02 §5.6、docs/07 §9）。
 *
 *   停录音和传输 → 写结束证明 → 告诉手机 → 广播 PN_BUS_WIPE，等大家放手 → 删小文件和小数据 → 删蓝牙配对、换地址
 *
 * 每一步先记到小数据里再做，所以「记着第几步」= 前面的都做完了，这一步可能做过一半。每一步都可以重做：
 * 断电以后从记着的那步接着来。只有「删文件」要退回「广播」：开机时各模块又从没删完的文件里读了一些进来。
 * 结束证明的序号在开头就定死，接着做时用的还是它，不会多加也不会少加。
 * 哪一步怎么都做不成，也要往下走：卡在半路，比留下一个打不开的文件更糟。
 */
#include "pn_bind_i.h"
#include <string.h>

#define PN_TAG "wipe"
#define POLL_MS   100
#define REC_MS    10000         /* 等录音封口多久。没有规格出处，待样机定 */
#define TELL_MS   1000          /* 等手机回话多久，docs/02 §5.6 */
#define SETTLE_MS 60000         /* 等各模块清完多久，pn_internal.h 的 pn_settling */
#define SHOW_MS   650           /* 屏上每一步至少亮这么久，看得清在做什么。调研 01 §3.1 */
#define TRIES     3             /* 写不进、删不掉时再试几次 */
#define AGAIN_MS  300

enum { W_NONE = 0, W_STOP, W_PROOF, W_TELL, W_CLEAR, W_DATA, W_RADIO, W__N };
typedef struct { uint8_t ver, step, why, had, cuts, bind_id[16], ctr[4]; } rec_t;      /* had：有过绑定，要写证明。cuts：断电续过几次 */

typedef struct {
    rec_t r;                    /* step 不为 0 = 正在清空 */
    bool loaded;                /* 小数据里那份看过了 */
    bool going;                 /* 已经动手。解绑时先记下、回完手机才动手 */
    bool off;                   /* 要断电了，剩下的开机再做 */
    bool heard;                 /* PN_BUS_WIPE 真的送到了 */
    uint8_t tries;
    uint32_t tell;              /* 问的是哪一次：手机回晚了，别把后面的步骤当成它 */
    int64_t t0, shown, until;
    pn_timer_t t;
} wipe_t;

/* 第一次问就读：别的模块在 init 里就要知道是不是清到一半 */
static wipe_t *S(pn_core_t *c)
{
    wipe_t *s = pn_state(c, &pn_mod_wipe); const pn_port_t *p = pn_port(c); size_t n = sizeof s->r;
    if (s->loaded) return s;
    s->loaded = true;
    int e = p->kv->get(p->ctx, PN_KV_WIPE, &s->r, &n);
    if (!e && (n != sizeof s->r || s->r.ver != PN_KV_VER || s->r.step >= W__N)) e = PN_E_CRC;
    if (e) memset(&s->r, 0, sizeof s->r);
    if (e && e != PN_E_NOTFOUND) PN_LOGE(c, "清空的进度读不出来：%s", pn_err_name(e));
    return s;
}

bool pn_wiping(pn_core_t *c) { return S(c)->r.step != W_NONE; }

/* ==================== 一步一步走 ==================== */

static void run(pn_core_t *c);
static void enter(pn_core_t *c, void *step);

static pn_wstep_t shown_as(uint8_t step) { return step < W_CLEAR ? PN_WS_STOP : step < W_RADIO ? PN_WS_WIPE : PN_WS_RADIO; }

/* 这一步没成：过会儿再来。试够了返回 false，由调用方往下走 */
static bool retry(pn_core_t *c, pn_timer_fn fn, void *arg)
{
    wipe_t *s = S(c);
    if (s->tries >= TRIES) return false;
    s->tries++;
    pn_timer_start(c, &s->t, AGAIN_MS, fn, arg);
    return true;
}

static void noted(pn_core_t *c, void *arg, int err)
{
    wipe_t *s = S(c);
    if (s->off || (err && retry(c, enter, (void *)(uintptr_t)s->r.step))) return;
    s->tries = 0;
    run(c);
}

static void enter(pn_core_t *c, void *step)
{
    wipe_t *s = S(c);
    s->r.step = (uint8_t)(uintptr_t)step;
    int e = pn_kv_put(c, PN_KV_WIPE, &s->r, sizeof s->r, noted, NULL);
    if (e) noted(c, NULL, e);
}

/* 换到屏上的下一行之前，这一行先亮够时间 */
static void next(pn_core_t *c, uint8_t step)
{
    wipe_t *s = S(c); int64_t left = shown_as(step) == shown_as(s->r.step) ? 0 : s->shown + SHOW_MS - pn_now(c);
    s->tries = 0;
    pn_timer_start(c, &s->t, left > 0 ? (uint32_t)left : 0, enter, (void *)(uintptr_t)step);
}

static void show(pn_core_t *c, pn_wstep_t w) { wipe_t *s = S(c); s->shown = pn_now(c); pn_pair_wipe(c, s->r.why, w); }

/* ---------- 停 ---------- */

static void stopping(pn_core_t *c, void *arg)
{
    wipe_t *s = S(c);
    if (!pn_rec_idle(c) && pn_now(c) < s->until) { pn_timer_start(c, &s->t, POLL_MS, stopping, NULL); return; }
    next(c, s->r.had ? W_PROOF : W_CLEAR);
}

static void stop(pn_core_t *c)
{
    S(c)->until = pn_now(c) + REC_MS;
    show(c, PN_WS_STOP);
    pn_bind_refresh_info(c);
    if (pn_rec_on(c)) pn_rec_stop(c, PNE_REC_END_UNBIND);
    pn_play_stop(c);
    pn_xfer_stop_all(c);
    stopping(c, NULL);
}

/* ---------- 结束证明 ---------- */

static void proof(pn_core_t *c, void *arg);

static void proofed(pn_core_t *c, void *arg, int err)
{
    if (S(c)->off || (err && retry(c, proof, NULL))) return;
    next(c, W_TELL);
}

static void proof(pn_core_t *c, void *arg) { wipe_t *s = S(c); pn_bind_ended(c, s->r.why, s->r.bind_id, (uint32_t)pn_le_get(s->r.ctr, 4), proofed); }

/* ---------- 告诉手机 ---------- */

static void told(pn_core_t *c, void *arg, int err)
{
    wipe_t *s = S(c);
    if (!err) pn_bind_told(c);
    if ((uint32_t)(uintptr_t)arg != s->tell) return;
    s->tell++;
    pn_trace(c, PN_T_RESET_TELL, !err, err, 0);
    if (!s->off) next(c, W_CLEAR);
}

static void tell_late(pn_core_t *c, void *arg) { told(c, arg, PN_E_TIMEOUT); }

static void tell(pn_core_t *c)
{
    wipe_t *s = S(c); uint8_t tail[5]; void *id = (void *)(uintptr_t)++s->tell;
    pn_p_reset_notify_t n = { .ended = { .why = s->r.why, .ctr = (uint32_t)pn_le_get(s->r.ctr, 4) } };
    memcpy(n.ended.bind_id, s->r.bind_id, 16);
    pn_proof_ended(tail, n.ended.why, n.ended.ctr);
    pn_proof(c, "ended", s->r.bind_id, 16, tail, sizeof tail, n.ended.mac);
    pn_timer_start(c, &s->t, TELL_MS, tell_late, id);
    int e = pn_push(c, pn_p_reset_notify_enc(&n), PN_P_RESET_NOTIFY_FLAGS, told, id);
    if (e) told(c, id, e);                                  /* 手机不在：它下次连上会从 dev_info 里看到 */
}

/* ---------- 请大家放手 ---------- */

static void clearing(pn_core_t *c, void *arg)
{
    wipe_t *s = S(c); bool ok = s->heard && pn_settled(c);
    if (!ok && pn_now(c) < s->until) {
        if (!s->heard) pn_bus(c, PN_BUS_WIPE, 0, NULL);     /* 内部通知满了，上一条丢了 */
        pn_timer_start(c, &s->t, POLL_MS, clearing, NULL);
        return;
    }
    if (!ok) PN_LOGE(c, "等了 %d 秒还有模块没清完，不等了", SETTLE_MS / 1000);
    pn_trace(c, PN_T_RESET_STOP, ok, ok ? 0 : PN_E_TIMEOUT, 0);
    next(c, W_DATA);
}

static void clear(pn_core_t *c)
{
    wipe_t *s = S(c);
    s->until = pn_now(c) + SETTLE_MS; s->heard = false;
    show(c, PN_WS_WIPE);
    pn_sess_void(c, "清空");
    pn_bind_gone(c);
    pn_bus(c, PN_BUS_WIPE, 0, NULL);
    pn_timer_start(c, &s->t, POLL_MS, clearing, NULL);      /* 通知要等这里返回以后才送到，所以晚一点再看 */
}

/* ---------- 删小文件和小数据 [工人] ---------- */

#define BATCH 8
typedef struct { pn_core_t *c; const pn_port_t *p; int err, files, n; char name[BATCH][PN_S_URL]; bool dir[BATCH]; } del_t;

static int pick(void *u, const char *name, const pn_stat_t *st)
{
    del_t *d = u;
    if (!strcmp(name, ".") || !strcmp(name, "..") || strlen(name) >= PN_S_URL) return 0;
    PN_COPY(d->name[d->n], name); d->dir[d->n] = st->dir;
    return ++d->n == BATCH;
}

static int count(void *u, const char *name, const pn_stat_t *st) { (void)name; ((del_t *)u)->files += !st->dir; return 0; }

/* 片内闪存上的文件不分是谁的，从根上全删：谁新加了一个目录、忘了在清空时删，也漏不掉 */
static int del_files(del_t *d)
{
    const pn_fs_port_t *fs = d->p->fs; void *x = d->p->ctx;
    for (;;) {
        d->n = 0;
        int e = fs->list(x, PN_VOL_DATA, "", pick, d);
        if (e == PN_E_NOTFOUND || (!e && !d->n)) return PN_OK;
        for (int i = 0; i < d->n && !e; i++) {
            if (d->dir[i]) fs->list(x, PN_VOL_DATA, d->name[i], count, d); else d->files++;
            e = d->dir[i] ? fs->rmtree(x, PN_VOL_DATA, d->name[i]) : fs->unlink_(x, PN_VOL_DATA, d->name[i]);
        }
        if (e) return e;
    }
}

static void del_work(void *arg)
{
    del_t *d = arg; static const char *const KEEP[] = { PN_KV_ID, PN_KV_ENDED, PN_KV_WIPE, PN_KV_BOOT_N };
    int a = del_files(d), b = d->p->kv->wipe(d->p->ctx, KEEP, PN_ARRAY_LEN(KEEP));          /* 前一个没删成，后一个照删 */
    d->err = b ? b : a;
}

static void data(pn_core_t *c, void *arg);

static void del_done(void *arg)
{
    del_t *d = arg; pn_core_t *c = d->c; wipe_t *s = S(c); int err = d->err, files = d->files;
    pn_del(c, d);
    if (err) PN_LOGE(c, "没删干净：%s", pn_err_name(err));
    if (s->off || (err && retry(c, data, NULL))) return;
    pn_trace(c, PN_T_RESET_WIPE, !err, err ? err : files, s->r.cuts);
    next(c, W_RADIO);
}

static void data(pn_core_t *c, void *arg)
{
    del_t *d = pn_new(c, sizeof *d);
    if (d) { d->c = c; d->p = pn_port(c); }
    pn_store_wipe(c);                                       /* 攒着没写的先作废，不然刚删完又写回来 */
    if (d && !pn_job(c, PN_LANE_DATA, del_work, del_done, d)) return;
    pn_del(c, d);
    pn_timer_start(c, &S(c)->t, AGAIN_MS, data, NULL);      /* 线程忙 */
}

/* ---------- 无线，然后收尾 ---------- */

static void end(pn_core_t *c, void *arg);

static void finished(pn_core_t *c, void *arg, int err)
{
    wipe_t *s = S(c);
    if (s->off || (err && retry(c, end, NULL))) return;
    int took = (int)((pn_now(c) - s->t0) / 1000); uint8_t why = s->r.why;
    memset(&s->r, 0, sizeof s->r);
    s->going = false;
    pn_no_sleep(c, "wipe", false);
    PN_LOGI(c, "清完了，用了 %d 秒", took);
    pn_trace(c, PN_T_RESET_DONE, true, took, 0);
    pn_bind_open(c);
    pn_pair_wipe(c, why, PN_WS_END);
}

static void end(pn_core_t *c, void *arg) { int e = pn_kv_put(c, PN_KV_WIPE, NULL, 0, finished, NULL); if (e) finished(c, NULL, e); }

static void radio(pn_core_t *c)
{
    wipe_t *s = S(c); const pn_port_t *p = pn_port(c);
    show(c, PN_WS_RADIO);
    pn_conn_close_all(c, "清空了");
    pn_bond_keep(c, 0xFF);
    int e = p->radio->addr_rotate(p->ctx);
    if (e == PN_E_UNSUPPORTED) e = PN_OK;
    pn_trace(c, PN_T_RESET_RADIO, !e, e, 0);
    pn_timer_start(c, &s->t, SHOW_MS, end, NULL);
}

static void run(pn_core_t *c)
{
    switch (S(c)->r.step) {
    case W_STOP: stop(c); break;
    case W_PROOF: proof(c, NULL); break;
    case W_TELL: tell(c); break;
    case W_CLEAR: clear(c); break;
    case W_DATA: data(c, NULL); break;
    default: radio(c); break;
    }
}

/* ==================== 开始 ==================== */

int pn_wipe_hold(pn_core_t *c, uint8_t why, pn_kv_fn saved, void *arg)
{
    wipe_t *s = S(c); const pn_kv_bind_t *b = &pn_bind_s(c)->b;
    if (why != PNE_ENDED_WHY_UNBIND && why != PNE_ENDED_WHY_RESET) return PN_E_ARG;
    if (s->r.step) return PN_E_STATE;
    s->r = (rec_t){ .ver = PN_KV_VER, .step = W_STOP, .why = why, .had = b->st != PN_BIND_NONE };
    memcpy(s->r.bind_id, b->bind_id, 16);
    pn_le_put(s->r.ctr, pn_bind_ctr(c) + 1u, 4);
    int e = pn_kv_put(c, PN_KV_WIPE, &s->r, sizeof s->r, saved, arg);
    if (e) memset(&s->r, 0, sizeof s->r);
    return e;
}

void pn_wipe_drop(pn_core_t *c) { wipe_t *s = S(c); if (!s->going) memset(&s->r, 0, sizeof s->r); }

static void begin(pn_core_t *c)
{
    wipe_t *s = S(c);
    s->going = true; s->t0 = pn_now(c); s->tries = 0;
    pn_no_sleep(c, "wipe", true);
}

void pn_wipe_go(pn_core_t *c)
{
    wipe_t *s = S(c);
    if (!s->r.step || s->going || s->off) return;
    PN_LOGI(c, "开始清空，原因 %u", s->r.why);
    if (s->r.why == PNE_ENDED_WHY_UNBIND) pn_trace(c, PN_T_UNBIND_WIPE, true, 0, 0);
    pn_trace(c, PN_T_RESET_HOLD, true, s->r.why, 0);
    begin(c);
    run(c);
}

/* 进度没记上也接着清：人已经按满五秒了。后面每一步还会再记 */
static void start(pn_core_t *c, void *arg, int err) { pn_wipe_go(c); }
int pn_wipe_start(pn_core_t *c, uint8_t why) { return pn_wipe_hold(c, why, start, NULL); }

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    wipe_t *s = S(c);
    if (ev->type != PN_EV_BOOT || !s->r.step) return;
    if (s->r.cuts < UINT8_MAX) s->r.cuts++;
    PN_LOGW(c, "上次清到第 %u 步断电了，接着清", s->r.step);
    begin(c);
    show(c, shown_as(s->r.step));
    enter(c, (void *)(uintptr_t)(s->r.step == W_DATA ? W_CLEAR : s->r.step));
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    wipe_t *s = S(c);
    if (b->id == PN_BUS_WIPE) s->heard = true;
    if (b->id == PN_BUS_POWER_OFF) { s->off = true; pn_timer_stop(c, &s->t); }
}

const pn_module_t pn_mod_wipe = { .name = "wipe", .state_size = sizeof(wipe_t), .on_ev = on_ev, .on_bus = on_bus };
