/*
 * pn_ota.c —— 升级：收包、验包。换上和试运行在 pn_ota_sw.c。
 *
 * 一次升级：ota_begin（验签、开分区）→ 手机发文件帧，边收边写，写好才确认 → ota_end（整包读回来再算一遍）→ ota_apply。
 *   先验签再动闪存：签名管住目标、版本、大小和整包的 SHA-256，别人的包连一个字节都写不进来。
 *   收包的时候背夹照常能用（docs/06 OTA-01、OTA-09）；真正换版本那一会儿 pn_ota_on 才为真，不许录音、不许关机。
 *   收到一半断了、断电了、开始录音了，写好的都还在：同一个包再来 ota_begin，从写好的地方接着收。
 *
 * 平台同一时刻只记得一个目标：开了新的，前一个验过的就不能再换上了。所以 ota_apply 换的是最后验过的那一个，
 * App 重启后对版本号，没换上的会再送一轮。
 */
#include "pn_ota_i.h"
#include "bind/pn_token.h"
#include <string.h>

#define PN_TAG     "ota"
#define BATT_MIN   30                                  /* 没接电源时至少要有多少电（docs/02a 的 ota_begin） */
#define BLK        16384u                              /* 攒够多少写一次。没写好就不确认，窗口 64 KB，所以手里最多压四五块 */
#define SAVE_STEP  65536u                              /* 写好多少记一次盘。平台断电后也是按 64 KB 一块接着来 */
#define DOC        "ota"
#define TYP_OTA    5                                   /* 升级包的签名（docs/02 §5.2） */
#define MSG_MAX    (3 + 5 + PN_S_SHORT + 4 + 32)
/* 每块分区装得下多少（firmware/p4/partitions.csv）：应用槽、C6 每槽、字库和图片 */
static const uint32_t CAP[PNE_OTA_TARGET__N] = { [PNE_OTA_TARGET_P4] = 0x480000, [PNE_OTA_TARGET_C6] = 0x1E0000, [PNE_OTA_TARGET_RES] = 0x300000 };

struct ota_blk { ota_blk_t *next; pn_core_t *c; const pn_port_t *p; uint32_t gen, off, n; int err; uint8_t d[BLK]; };

static ota_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_ota); }
static void feed(pn_core_t *c, ota_t *s);

bool pn_ota_on(pn_core_t *c) { return S(c)->sw != SW_NONE; }

/* ==================== 记盘、告诉手机 ==================== */

void ota_save(pn_core_t *c, bool now)
{
    if (pn_wiping(c)) return;
    pn_store_dirty(c, DOC);
    if (now) pn_store_flush(c);
}

static cJSON *enc(pn_core_t *c, void *st)
{
    ota_t *s = st; const ota_log_t *l = &s->log; cJSON *o = cJSON_CreateObject(); char h[65]; (void)c;
    if (s->pkg.size) {
        pn_hex(h, s->pkg.sha, 32);
        cJSON_AddNumberToObject(o, "t", s->pkg.target); cJSON_AddStringToObject(o, "v", s->pkg.ver);
        cJSON_AddNumberToObject(o, "n", s->pkg.size); cJSON_AddStringToObject(o, "h", h); cJSON_AddNumberToObject(o, "o", s->off);
    }
    if (l->st) {
        cJSON *j = cJSON_AddObjectToObject(o, "log");
        cJSON_AddNumberToObject(j, "s", l->st); cJSON_AddNumberToObject(j, "t", l->target);
        cJSON_AddStringToObject(j, "f", l->from); cJSON_AddStringToObject(j, "v", l->to);
        cJSON_AddNumberToObject(j, "e", l->err); cJSON_AddBoolToObject(j, "in", l->in); cJSON_AddBoolToObject(j, "told", l->told);
    }
    return o;
}

static void load(pn_core_t *c, ota_t *s)
{
    cJSON *o = pn_store_read(c, DOC); const cJSON *j = cJSON_GetObjectItem(o, "log"); ota_pkg_t k = { .target = (uint8_t)pn_jn(o, "t", PNE_OTA_TARGET__N) };
    const double n = pn_jn(o, "n", 0), at = pn_jn(o, "o", 0);
    PN_COPY(k.ver, pn_js(o, "v", ""));
    if (k.target < PNE_OTA_TARGET__N && n > 0 && n <= CAP[k.target] && at >= 0 && at <= n && pn_unhex(k.sha, 32, pn_js(o, "h", ""))) { k.size = (uint32_t)n; s->pkg = k; s->off = s->saved = (uint32_t)at; }
    const double st = pn_jn(j, "s", 0), t = pn_jn(j, "t", -1);
    if (st >= LOG_TRY && st <= LOG_FAIL && t >= 0 && t < PNE_OTA_TARGET__N) {
        s->log = (ota_log_t){ .st = (uint8_t)st, .target = (uint8_t)t, .err = (int)PN_CLAMP(pn_jn(j, "e", 0), PN_E_INTERNAL, 0), .in = pn_jb(j, "in", false), .told = pn_jb(j, "told", false) };
        PN_COPY(s->log.from, pn_js(j, "f", "")); PN_COPY(s->log.to, pn_js(j, "v", ""));
    }
    cJSON_Delete(o);
}

void ota_evt(pn_core_t *c, uint8_t target, pne_ota_st_t st, uint8_t pct, const char *ver, int err)
{
    pn_p_ota_evt_t e = { .target = target, .st = (uint8_t)st, .pct = pct, .has = PN_P_OTA_EVT_HAS_VER | (err ? PN_P_OTA_EVT_HAS_ERR : 0) };
    PN_COPY(e.ver, ver);
    if (err) PN_COPY(e.err, pn_err_wire(err));
    pn_push(c, pn_p_ota_evt_enc(&e), PN_P_OTA_EVT_FLAGS, NULL, NULL);        /* 没送到也没关系：手机自己会问版本号，结果另外存着再说（docs/02 §15） */
}

/* ==================== 工人 ==================== */

static void jobs(pn_core_t *c, ota_t *s, int d)
{
    if (!s->jobs || !(s->jobs + d)) pn_settling(c, "ota", d > 0);           /* 正在写闪存：关机等它写完 */
    s->jobs += d;
}

/* "PN1" ‖ 5 ‖ kid ‖ 目标 ‖ 版本长度 ‖ 版本 ‖ 大小 ‖ SHA-256（docs/02 §5.2） */
static size_t msg_of(const ota_pkg_t *k, uint8_t b[MSG_MAX])
{
    const size_t n = strlen(k->ver); uint8_t *p = b;
    memcpy(p, "PN1", 3); p += 3;
    *p++ = TYP_OTA; *p++ = PN_KID_OTA; *p++ = (uint8_t)(k->target + 1); *p++ = (uint8_t)n;
    memcpy(p, k->ver, n); p += n;
    for (int i = 0; i < 4; i++) *p++ = (uint8_t)(k->size >> (8 * i));
    memcpy(p, k->sha, 32);
    return (size_t)(p + 32 - b);
}

static int probe(const pn_port_t *p)                   /* 试运行的「存储能写」：真写一个、读回来、删掉 */
{
    static const char NAME[] = "ota.chk", T[] = "ok"; char *b = NULL; size_t n = 0;
    int r = pn_safe_write(p, PN_VOL_DATA, NAME, T, sizeof T);
    if (!r && !(r = pn_safe_read(p, PN_VOL_DATA, NAME, &b, &n))) { if (n != sizeof T || memcmp(b, T, n)) r = PN_E_CRC; p->free(p->ctx, b); }
    p->fs->unlink_(p->ctx, PN_VOL_DATA, NAME);
    return r;
}

static void job_work(void *arg)
{
    ota_job_t *j = arg; const pn_port_t *p = j->p; const pn_ota_port_t *o = p->ota; void *ctx = p->ctx;
    switch (j->what) {
    case OJ_BEGIN: {
        uint8_t m[MSG_MAX], h[32]; const size_t n = msg_of(&j->pkg, m);
        j->err = p->crypto->sha256(ctx, m, n, h);
        if (!j->err && p->crypto->p256_verify(ctx, j->pub, h, j->sig)) j->err = PN_E_SIG;
        if (!j->err) j->err = o->begin(ctx, j->pkg.target + 1, j->pkg.size, &j->off);
        break; }
    case OJ_FINISH:  j->err = o->finish(ctx, j->pkg.sha); break;
    case OJ_ABORT:   j->err = o->abort(ctx); break;
    case OJ_APPLY:   j->err = o->apply(ctx); break;
    case OJ_ASK:     j->yes = o->on_trial(ctx); break;
    case OJ_PROBE:   j->err = probe(p); break;
    case OJ_CONFIRM: j->err = o->confirm(ctx); break;
    }
}

/* ==================== 收包 ==================== */

static void drop(pn_core_t *c, ota_t *s)
{
    for (ota_blk_t *b = s->head, *n; b; b = n) { n = b->next; pn_del(c, b); }
    pn_del(c, s->fill);
    s->fill = s->head = s->tail = NULL;
    pn_timer_stop(c, &s->t_feed);
}

void ota_halt(pn_core_t *c, ota_t *s, int err, const char *why)
{
    const uint8_t x = s->xfer; const uint32_t token = s->token;
    s->gen++; s->xfer = 0; s->token = 0;
    drop(c, s);
    if (s->st == RX_RECV) s->st = RX_IDLE;
    if (token) pn_rpc_finish(c, token, err, NULL);
    if (!x) return;
    pn_xfer_recv_end(c, x);
    if (!why) return;
    PN_LOGW(c, "收包停在 %u/%u：%s", (unsigned)s->off, (unsigned)s->pkg.size, why);
    pn_p_xfer_end_t e = { .xfer = x, .size = s->pkg.size, .has = PN_P_XFER_END_HAS_ERR };
    PN_COPY(e.err, why);
    pn_push(c, pn_p_xfer_end_enc(&e), PN_P_XFER_END_FLAGS, NULL, NULL);      /* 没排上的话，手机等不到确认，20 秒后自己会重来 */
}

void ota_forget(pn_core_t *c, ota_t *s)
{
    if (s->st == RX_VERIFY) pn_op_done(c, s->op_id, PN_OP_OTA_END, PN_E_CANCELLED, NULL);
    memset(&s->pkg, 0, sizeof s->pkg);
    s->off = s->saved = 0; s->begun = false; s->st = RX_IDLE;
    ota_save(c, false);
}

static void wr_work(void *arg) { ota_blk_t *b = arg; b->err = b->p->ota->write(b->p->ctx, b->off, b->d, b->n); }        /* [工人] */

static void wr_done(void *arg)
{
    ota_blk_t *b = arg; pn_core_t *c = b->c; ota_t *s = S(c); const bool mine = b->gen == s->gen; const int err = b->err; const uint32_t end = b->off + b->n;
    pn_del(c, b);
    s->writing = false; jobs(c, s, -1);
    if (mine && err) { pn_trace(c, PN_T_OTA_DATA, false, err, 0); ota_halt(c, s, err, pn_err_wire(err)); }
    else if (mine) {
        s->off = end;
        if (s->off - s->saved >= SAVE_STEP || s->off == s->pkg.size) { s->saved = s->off; ota_save(c, false); }
        pn_xfer_commit(c, s->xfer, s->off);
        if (s->off == s->pkg.size) pn_trace(c, PN_T_OTA_DATA, true, s->pkg.target, (int32_t)((pn_now(c) - s->t0) / 1000));
    }
    feed(c, s);
}

static void feed_fire(pn_core_t *c, void *arg) { feed(c, arg); }
/* 一块一块来：前一块没写好，后面的写了也白写 */
static void feed(pn_core_t *c, ota_t *s)
{
    ota_blk_t *b = s->head;
    if (!b || s->writing) return;
    int r = pn_job(c, PN_LANE_CPU, wr_work, wr_done, b);
    if (r == PN_E_AGAIN) { pn_timer_start(c, &s->t_feed, OTA_RETRY_MS, feed_fire, s); return; }
    if (r) { ota_halt(c, s, r, pn_err_wire(r)); return; }
    if (!(s->head = b->next)) s->tail = NULL;
    s->writing = true; jobs(c, s, 1);
}

static int sink(pn_core_t *c, void *arg, uint32_t off, const uint8_t *d, uint16_t n, bool last)
{
    ota_t *s = arg;
    for (uint32_t k; n; d += k, off += k, n = (uint16_t)(n - k)) {
        ota_blk_t *b = s->fill;
        if (!b) {
            if (!(b = s->fill = pn_new(c, sizeof *b))) return PN_E_NOMEM;
            b->c = c; b->p = pn_port(c); b->gen = s->gen; b->off = off;
        }
        k = PN_MIN(n, BLK - b->n);
        memcpy(b->d + b->n, d, k);
        b->n += k;
        if (b->n < BLK && !(last && k == n)) continue;
        if (s->tail) s->tail->next = b; else s->head = b;
        s->tail = b; s->fill = NULL;
    }
    feed(c, s);
    return PN_OK;
}

/* 断了、缺了一块、手机不要了 */
static void gone(pn_core_t *c, void *arg, int err)
{
    ota_t *s = arg;
    s->xfer = 0;                                       /* 那边已经收掉了 */
    if (s->st != RX_RECV) return;
    if (s->off < s->pkg.size) pn_trace(c, PN_T_OTA_DATA, false, err, 0);
    ota_halt(c, s, err, NULL);
}

/* ==================== 操作 ==================== */

const char *ota_cannot(pn_core_t *c)
{
    const int b = pn_batt(c);
    if (pn_rec_on(c) || !pn_rec_idle(c)) return PN_ERR_RECORDING;
    if (pn_call_on(c)) return PN_ERR_IN_CALL;
    if (S(c)->off_ || pn_wiping(c) || pn_diag_on(c)) return PN_ERR_BUSY;
    return b >= 0 && b < BATT_MIN && !pn_ext_power(c) ? PN_ERR_LOW_BATT : NULL;        /* 没测到电量（-1）时不拦 */
}

static bool same(const ota_pkg_t *a, const ota_pkg_t *b) { return a->size && a->size == b->size && a->target == b->target && !strcmp(a->ver, b->ver) && !memcmp(a->sha, b->sha, 32); }

/* 版本要写进日志、画在屏上、再报给手机，只许字母、数字和 . + _ - */
static bool ver_ok(const char *v)
{
    static const char OK[] = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.+_-";
    const size_t n = strlen(v);
    return n && n < PN_S_SHORT && strspn(v, OK) == n && !strchr(".+_-", v[0]);
}

/* 叫 xfer 开始收，编成 ota_begin 的应答 */
static int open_rx(pn_core_t *c, ota_t *s, cJSON **rsp)
{
    int e = pn_xfer_recv(c, s->pkg.size, s->off, sink, gone, s, &s->xfer);
    if (e) return e;
    const pn_r_ota_begin_t a = { .xfer = s->xfer, .off = s->off };
    *rsp = pn_r_ota_begin_enc(&a);
    s->t0 = pn_now(c);
    PN_LOGI(c, "收升级包：目标 %u，版本 %s，%u 字节，从 %u 开始", s->pkg.target, s->pkg.ver, (unsigned)s->pkg.size, (unsigned)s->off);
    return PN_OK;
}

static int begin(pn_core_t *c, ota_t *s, pn_rpc_t *r)
{
    static const uint8_t NONE[64]; pn_q_ota_begin_t q; PN_DEC(r, ota_begin, &q);
    if (!pn_enum_known(PN_EN_OTA_TARGET, pn_js(r->req, "target", ""))) { r->field = "target"; return PN_E_ARG; }
    if (!ver_ok(q.ver)) { r->field = "ver"; return PN_E_ARG; }
    if (!q.size) { r->field = "size"; return PN_E_ARG; }
    if (q.size > CAP[q.target]) return PN_E_TOOBIG;
    if (s->sw || s->st == RX_VERIFY) return PN_E_AGAIN;
    if ((r->err = ota_cannot(c))) return PN_E_STATE;
    if (q.kid != PN_KID_OTA || !memcmp(pn_cfg(c)->ota_pub, NONE, 64)) return PN_E_SIG;             /* 没烧公钥的机器什么包都不收 */
    ota_job_t *j = pn_new(c, sizeof *j);
    if (!j) return PN_E_NOMEM;
    j->pkg.target = q.target; j->pkg.size = q.size;
    PN_COPY(j->pkg.ver, q.ver); memcpy(j->pkg.sha, q.sha256, 32);
    memcpy(j->pub, pn_cfg(c)->ota_pub, 64); memcpy(j->sig, q.sig, 64);
    if (same(&j->pkg, &s->pkg)) j->off = q.has & PN_Q_OTA_BEGIN_HAS_OFF ? PN_MIN(q.off, s->off) : s->off;       /* 换了包、没写过：从头来 */
    ota_halt(c, s, PN_E_CANCELLED, NULL);              /* 上一次没收完的不等了：手机重新来，就是那边已经断了 */
    j->gen = s->gen;
    const bool ready = s->st == RX_READY && j->off == j->pkg.size;        /* 就是刚验过的那一个：不用再动闪存 */
    int e = ready ? open_rx(c, s, &r->rsp) : ota_post(c, OJ_BEGIN, j);
    pn_del(c, j);
    if (e || ready) return e;
    s->token = r->token;
    return PN_RPC_LATER;
}

static int on_begin(pn_core_t *c, void *st, pn_rpc_t *r)
{
    int e = begin(c, st, r);
    if (e < 0) pn_trace(c, PN_T_OTA_BEGIN, false, e, 0);
    return e;
}

static void begun(pn_core_t *c, ota_t *s, const ota_job_t *j)
{
    const uint32_t token = s->token; int e = j->err; cJSON *rsp = NULL;
    if (!token || j->gen != s->gen) return;            /* 等的时候不要了 */
    s->token = 0;
    if (e != PN_E_SIG) {                               /* 签名不对就没动过闪存，原来收到一半的还在 */
        memset(&s->log, 0, sizeof s->log);             /* 开始新的一轮：上一次的结果不用再说了 */
        ota_leave(c);
        s->pkg = j->pkg; s->off = s->saved = e ? 0 : PN_MIN(j->off, j->pkg.size); s->begun = !e; s->st = RX_IDLE;
        if (e) memset(&s->pkg, 0, sizeof s->pkg);
        ota_save(c, false);
    }
    if (!e && ota_cannot(c)) e = PN_E_STATE;           /* 验签的这一会儿开始录音了：手机过一会儿再来 */
    if (!e && !(e = open_rx(c, s, &rsp))) s->st = RX_RECV;
    if (e) PN_LOGW(c, "不能升级：%s", pn_err_name(e));
    pn_trace(c, PN_T_OTA_BEGIN, !e, e ? e : s->pkg.target, 0);
    pn_rpc_finish(c, token, e, rsp);
}

static void op_fire(pn_core_t *c, void *arg) { ota_t *s = arg; pn_op_done(c, s->op_id, PN_OP_OTA_END, PN_OK, NULL); }

static int on_end(pn_core_t *c, void *st, pn_rpc_t *r)
{
    ota_t *s = st; pn_q_ota_end_t q; PN_DEC(r, ota_end, &q);
    if (!pn_enum_known(PN_EN_OTA_TARGET, pn_js(r->req, "target", ""))) { r->field = "target"; return PN_E_ARG; }
    if (!s->pkg.size || q.target != s->pkg.target) return PN_E_NOTFOUND;
    if (s->sw || s->token || s->st == RX_VERIFY) return PN_E_AGAIN;
    if (s->st != RX_READY && (!s->begun || s->off != s->pkg.size)) return PN_E_IO;         /* 没收齐：手机会从写好的地方重新来 */
    if (s->st != RX_READY) {
        const uint32_t op = pn_op_new(c);
        int e = ota_post(c, OJ_FINISH, &(ota_job_t){ .pkg = s->pkg, .op = op });
        if (e) return e;
        s->op_id = op; s->st = RX_VERIFY;
        ota_evt(c, s->pkg.target, PNE_OTA_ST_VERIFYING, 100, s->pkg.ver, 0);
    } else {                                           /* 验过了，手机没听见又问一次。等应答先走，再说办好了 */
        s->op_id = pn_op_new(c);
        pn_timer_start(c, &s->t_op, 0, op_fire, s);
    }
    ota_halt(c, s, PN_E_CANCELLED, NULL);              /* 收齐了，传输那边可以收掉 */
    const pn_r_ota_end_t a = { .op_id = s->op_id };
    r->rsp = pn_r_ota_end_enc(&a);
    return PN_OK;
}

static void finished(pn_core_t *c, ota_t *s, const ota_job_t *j)
{
    if (s->st != RX_VERIFY || s->op_id != j->op) return;
    pn_trace(c, PN_T_OTA_VERIFY, !j->err, j->err ? j->err : j->pkg.target, 0);
    s->st = RX_READY;
    if (j->err) { PN_LOGW(c, "整包没验过：%s", pn_err_name(j->err)); ota_forget(c, s); }
    ota_evt(c, j->pkg.target, j->err ? PNE_OTA_ST_FAILED : PNE_OTA_ST_READY, 100, j->pkg.ver, j->err);
    pn_op_done(c, j->op, PN_OP_OTA_END, j->err, NULL);
}

static int on_abort(pn_core_t *c, void *st, pn_rpc_t *r)
{
    ota_t *s = st;
    if (s->sw) return PN_E_AGAIN;                      /* 已经在换了，停不下来 */
    ota_halt(c, s, PN_E_CANCELLED, NULL);
    ota_forget(c, s);
    ota_post(c, OJ_ABORT, NULL);                       /* 线程忙就算了：下一次 ota_begin 带着 0 进去，平台自己会从头来 */
    return PN_OK;
}

/* ==================== 活做完了 ==================== */

static void job_done(void *arg)
{
    ota_job_t *j = arg; pn_core_t *c = j->c; ota_t *s = S(c);
    jobs(c, s, -1);
    if (j->what == OJ_BEGIN) begun(c, s, j); else if (j->what == OJ_FINISH) finished(c, s, j); else if (j->what != OJ_ABORT) ota_sw_done(c, s, j);
    pn_del(c, j);
}

int ota_post(pn_core_t *c, ota_what_t what, const ota_job_t *with)
{
    ota_job_t *j = pn_new(c, sizeof *j);
    if (!j) return PN_E_NOMEM;
    if (with) *j = *with;
    j->c = c; j->p = pn_port(c); j->what = what;
    int r = pn_job(c, what == OJ_PROBE ? PN_LANE_DATA : PN_LANE_CPU, job_work, job_done, j);
    if (r) pn_del(c, j); else jobs(c, S(c), 1);
    return r;
}

/* ==================== 模块 ==================== */

static int init(pn_core_t *c, void *st)
{
    load(c, st);
    pn_store_bind(c, DOC, enc, st);
    pn_rpc_on(c, PN_OP_OTA_BEGIN, on_begin, st);
    pn_rpc_on(c, PN_OP_OTA_END, on_end, st);
    pn_rpc_on(c, PN_OP_OTA_APPLY, ota_apply, st);
    pn_rpc_on(c, PN_OP_OTA_ABORT, on_abort, st);
    return PN_OK;
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    if (ev->type == PN_EV_BOOT) ota_boot(c, st);
    else if (ev->type == PN_EV_RADIO_BOOT) ota_radio_up(c, st, ev->u.radio.fw);
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    ota_t *s = st;
    switch (b->id) {
    /* 收到一半开始录音、来电话：先让路，写好的留着。手机知道原因，过一会儿自己接着来（App 的 ota.dart） */
    case PN_BUS_REC:  if (b->n && (s->xfer || s->token)) ota_halt(c, s, PN_E_STATE, PN_ERR_RECORDING); break;
    case PN_BUS_CALL: if (b->n && (s->xfer || s->token)) ota_halt(c, s, PN_E_STATE, PN_ERR_IN_CALL); break;
    case PN_BUS_SESSION: if (b->n) ota_tell(c, s); break;
    case PN_BUS_SCREEN:  if (b->n < PN_SCR_DIM && !s->sw) ota_leave(c); break;                    /* 结果看过了（或者没人看）：开着这一页别的卡都弹不出来 */
    case PN_BUS_POWER_OFF: s->off_ = true; ota_halt(c, s, PN_E_CANCELLED, NULL); break;
    case PN_BUS_WIPE:
        ota_halt(c, s, PN_E_CANCELLED, NULL);
        pn_timer_stop(c, &s->t_op);
        memset(&s->pkg, 0, sizeof s->pkg); s->off = s->saved = 0; s->begun = false; s->st = RX_IDLE;
        if (!s->sw) memset(&s->log, 0, sizeof s->log);
        break;
    default: break;
    }
}

static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms)
{
    if (((ota_t *)st)->sw) return true;                /* 正在换版本：哪颗键都不管用 */
    if (g != PN_G_LEFT && g != PN_G_RIGHT) return false;
    ota_leave(c);
    return true;
}

static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov) { if (page == PN_PG_OTA) ota_fill(c, st, &m->ota); }

const pn_module_t pn_mod_ota = {
    .name = "ota", .state_size = sizeof(ota_t), .pages = 1ULL << PN_PG_OTA,
    .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_key = on_key, .fill = fill,
};
