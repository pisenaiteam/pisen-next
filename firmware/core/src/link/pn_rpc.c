/*
 * pn_rpc.c —— 操作分发、重复请求、晚应答、推送确认（docs/02 第 3 节）。发件箱在 pn_outbox.c。
 *
 * 请求：同一个消息号、同样的内容再来一次，就是手机没听到应答：回旧的；还在办就不吭声，办完自然会答。
 * 推送：要确认的 3 秒没应答用同一个消息号再发，最多再发两次。3 秒从整条交给线路算起，排队的时间不算。
 */
#include "pn_rpc_i.h"
#include <string.h>

#define PN_TAG "rpc"
#define LATER_MS 10000          /* PN_RPC_LATER 最多拖多久（pn_internal.h） */
#define N_LATER  16
#define N_PEND   16
#define SEQ_SPAN 30             /* 手机只记最近 32 个消息号：最老的那条还可能重发时，新号不能把它挤出去，不然它会被办两遍 */

typedef struct { uint16_t seq; bool busy; uint32_t crc; char *txt; } old_t;                     /* seq 0 = 空 */
enum { L_FREE = 0, L_RUN /* 处理函数还没返回 */, L_DONE /* 没返回就先办完了 */, L_WAIT };
typedef struct { uint8_t st, conn; bool want; uint16_t seq; pn_op_t op; uint32_t token; int64_t due; int err; cJSON *rsp; } later_t;
typedef struct { uint32_t id; uint8_t conn, tries; bool track; uint16_t seq, n; int err; int64_t due; char *txt; pn_push_cb_t cb; void *arg; } pend_t;   /* id 0 = 空 */

typedef struct {
    struct { pn_rpc_fn fn; void *st; } op[PN_OP__N];
    struct { old_t e[PN_LIM_DEDUPE_RING]; int at; } ring[PN_MAX_CONN];
    later_t later[N_LATER]; uint32_t token;
    pend_t pend[N_PEND]; uint32_t pend_id; uint16_t seq;
    uint32_t op_id;
    pn_timer_t t;
    pn_outbox_t box;
} rpc_t;

static rpc_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_rpc); }
pn_outbox_t *pn_rpc_box(pn_core_t *c) { return &S(c)->box; }

const char *pn_err_wire(int e)
{
    switch (e) {
    case PN_OK: return "ok";
    case PN_E_ARG: return PN_ERR_BAD_FIELD;
    case PN_E_NOTFOUND: return PN_ERR_NOT_FOUND;
    case PN_E_AGAIN: case PN_E_EXIST: case PN_E_STATE: return PN_ERR_BUSY;
    case PN_E_NOSPACE: return PN_ERR_NO_SPACE;
    case PN_E_UNSUPPORTED: return PN_ERR_NOT_SUPPORTED;
    case PN_E_IO: return PN_ERR_IO;
    case PN_E_TOOBIG: return PN_ERR_TOO_BIG;
    case PN_E_TIMEOUT: return PN_ERR_TIMEOUT;
    case PN_E_CRC: return PN_ERR_BAD_HASH;
    case PN_E_SIG: return PN_ERR_BAD_SIG;
    case PN_E_CANCELLED: return PN_ERR_CANCELLED;
    default: return PN_ERR_INTERNAL;
    }
}

/* ==================== 应答 ==================== */

static old_t *seen(rpc_t *s, uint8_t conn, uint16_t seq)
{
    for (int i = 0; i < PN_LIM_DEDUPE_RING; i++) if (s->ring[conn].e[i].seq == seq) return &s->ring[conn].e[i];
    return NULL;
}

static void old_free(old_t *e) { cJSON_free(e->txt); memset(e, 0, sizeof *e); }

static char *text_of(bool ok, const char *err, cJSON *data)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", ok);
    if (!ok) cJSON_AddStringToObject(o, "error", err);
    if (data && data->child) cJSON_AddItemToObject(o, "data", data); else cJSON_Delete(data);       /* 没有返回字段就省略 */
    char *t = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    return t;
}

static void answer(pn_core_t *c, rpc_t *s, uint8_t conn, uint16_t seq, pn_op_t op, int err, const char *name, const char *field, cJSON *data)
{
    char e[64];
    if (err) {
        if (name) PN_COPY(e, name); else if (err == PN_E_ARG && field) PN_FMT(e, PN_ERR_BAD_FIELD ":%s", field); else PN_COPY(e, pn_err_wire(err));
        cJSON_Delete(data); data = NULL;
    } else pn_sess_answered(c, conn, op, data);
    if (!seq) { cJSON_Delete(data); return; }                    /* 手机说了不用应答 */
    char *t = text_of(!err, e, data);
    if (t && strlen(t) > PN_LIM_CTL_MAX) {                       /* 截断的 JSON 比没有更糟 */
        PN_LOGE(c, "%s 的应答有 %u 字节，超过一条的上限", (unsigned)op < PN_OP__N ? PN_OPS[op].name : "?", (unsigned)strlen(t));
        cJSON_free(t);
        t = text_of(false, PN_ERR_TOO_BIG, NULL);
    }
    if (!t) { PN_LOGE(c, "内存不够，这条没有应答"); return; }    /* 去重表里仍是「在办」，手机重问也不会再办一遍 */
    old_t *old = seen(s, conn, seq);
    if (old) { old->busy = false; old->txt = t; }
    int r = pn_conn_send(c, conn, PN_CH_CTL_TX, PN_F_RSP, seq, t, strlen(t), NULL, NULL);
    if (r) PN_LOGW(c, "应答 %u 没排上：%s", seq, pn_err_name(r));
    if (!old) cJSON_free(t);
}

/* ==================== 到点的事：晚应答超时、推送重发、通知发完了 ==================== */

static void tick(pn_core_t *c, void *arg);

static void rearm(pn_core_t *c, rpc_t *s)
{
    int64_t at = INT64_MAX, now = pn_now(c);
    for (int i = 0; i < N_LATER; i++) if (s->later[i].st == L_WAIT) at = PN_MIN(at, s->later[i].due);
    for (int i = 0; i < N_PEND; i++) if (s->pend[i].id) at = PN_MIN(at, s->pend[i].due);
    if (at == INT64_MAX) pn_timer_stop(c, &s->t);
    else pn_timer_start(c, &s->t, at > now ? (uint32_t)(at - now) : 0, tick, s);
}

static void pend_end(pn_core_t *c, pend_t *p, int err)
{
    pn_push_cb_t cb = p->cb; void *arg = p->arg;
    cJSON_free(p->txt);
    memset(p, 0, sizeof *p);                                     /* 先腾出来：回调里可能又推一条 */
    if (cb) cb(c, arg, err);
}

static void handed(pn_core_t *c, void *arg, int err)
{
    rpc_t *s = S(c);
    for (int i = 0; i < N_PEND; i++) if (s->pend[i].id == (uint32_t)(uintptr_t)arg) {
        pend_t *p = &s->pend[i];
        if (err == PN_E_LINK) return;                            /* 断了：conn 紧接着会叫 pn_rpc_forget */
        p->err = err;
        p->due = pn_now(c) + (p->track ? PN_LIM_RSP_TIMEOUT_MS : 0);
        rearm(c, s);
        return;
    }
}

static int fire(pn_core_t *c, pend_t *p)
{
    p->due = INT64_MAX;                                          /* 整条交出去以后才开始数 */
    int r = pn_conn_send(c, p->conn, PN_CH_CTL_TX, p->track ? PN_F_NEED_ACK : 0, p->seq, p->txt, p->n, handed, (void *)(uintptr_t)p->id);
    if (r == PN_E_AGAIN && p->track) { p->due = pn_now(c) + PN_LIM_RSP_TIMEOUT_MS; r = PN_OK; }      /* 队列满：当作丢了一次，到点再发 */
    return r;
}

static void tick(pn_core_t *c, void *arg)
{
    rpc_t *s = arg; int64_t now = pn_now(c);
    for (int i = 0; i < N_LATER; i++) if (s->later[i].st == L_WAIT && s->later[i].due <= now) {
        later_t l = s->later[i];
        s->later[i].st = L_FREE;                                 /* 以后再 finish 会找不到号，安静丢掉 */
        PN_LOGW(c, "%s 满 %d 秒没办完", PN_OPS[l.op].name, LATER_MS / 1000);
        answer(c, s, l.conn, l.want ? l.seq : 0, l.op, PN_E_TIMEOUT, NULL, NULL, NULL);
    }
    for (int i = 0; i < N_PEND; i++) {
        pend_t *p = &s->pend[i];
        if (!p->id || p->due > now) continue;
        if (!p->track) pend_end(c, p, p->err);
        else if (p->tries++ >= PN_LIM_RSP_RETRY || fire(c, p)) pend_end(c, p, PN_E_TIMEOUT);
    }
    rearm(c, s);
}

/* ==================== 请求 ==================== */

void pn_rpc_on(pn_core_t *c, pn_op_t op, pn_rpc_fn fn, void *st)
{
    rpc_t *s = S(c);
    if (s->op[op].fn) PN_LOGE(c, "%s 被登记了两次", PN_OPS[op].name);
    s->op[op].fn = fn; s->op[op].st = st;
}

static void run(pn_core_t *c, rpc_t *s, uint8_t conn, uint16_t seq, const char *txt, size_t n)
{
    cJSON *q = pn_json_in(txt, n);
    if (!cJSON_IsObject(q)) { cJSON_Delete(q); answer(c, s, conn, seq, PN_OP__N, PN_E_ARG, PN_ERR_BAD_JSON, NULL, NULL); return; }
    const char *name = pn_js(q, "op", NULL), *deny; int k = name ? pn_op_from(name) : -1;
    later_t *l = NULL;
    for (int i = 0; i < N_LATER && !l; i++) if (s->later[i].st == L_FREE) l = &s->later[i];
    if (!name) answer(c, s, conn, seq, PN_OP__N, PN_E_ARG, NULL, "op", NULL);
    else if ((deny = pn_sess_gate(c, conn, k, q))) answer(c, s, conn, seq, PN_OP__N, PN_E_STATE, deny, NULL, NULL);
    else if (k < 0) answer(c, s, conn, seq, PN_OP__N, PN_E_ARG, PN_ERR_BAD_OP, NULL, NULL);
    else if (!s->op[k].fn) answer(c, s, conn, seq, (pn_op_t)k, PN_E_UNSUPPORTED, NULL, NULL, NULL);
    else if (!l) answer(c, s, conn, seq, (pn_op_t)k, PN_E_AGAIN, NULL, NULL, NULL);             /* 在办的太多 */
    else {
        if (k == PN_OP_PLAY_BEGIN) pn_conn_voice_new(c, (uint8_t)PN_CLAMP(pn_jn(q, "play_id", 0), 0, 255));
        *l = (later_t){ .st = L_RUN, .conn = conn, .seq = seq, .want = seq != 0, .op = (pn_op_t)k, .token = ++s->token ? s->token : ++s->token };
        pn_rpc_t r = { .op = (pn_op_t)k, .conn = conn, .seq = seq, .req = q, .token = l->token };
        int e = s->op[k].fn(c, s->op[k].st, &r);
        if (e == PN_RPC_LATER) {
            cJSON_Delete(r.rsp);
            if (l->st == L_DONE) { l->st = L_FREE; answer(c, s, conn, seq, (pn_op_t)k, l->err, NULL, NULL, l->rsp); }
            else { l->st = L_WAIT; l->due = pn_now(c) + LATER_MS; rearm(c, s); }
        } else {
            if (l->st == L_DONE) { PN_LOGE(c, "%s 已经 finish 了又直接返回", name); cJSON_Delete(l->rsp); }
            l->st = L_FREE;
            if (e > 0) { PN_LOGE(c, "%s 返回了不认识的 %d", name, e); e = PN_E_INTERNAL; }
            answer(c, s, conn, seq, (pn_op_t)k, e, r.err, r.field, r.rsp);
        }
    }
    cJSON_Delete(q);
}

void pn_rpc_finish(pn_core_t *c, uint32_t token, int err, cJSON *rsp)
{
    rpc_t *s = S(c);
    for (int i = 0; i < N_LATER; i++) {
        later_t *l = &s->later[i];
        if (l->token != token || (l->st != L_RUN && l->st != L_WAIT)) continue;
        if (l->st == L_RUN) { l->st = L_DONE; l->err = err; l->rsp = rsp; return; }
        l->st = L_FREE;
        answer(c, s, l->conn, l->want ? l->seq : 0, l->op, err, NULL, NULL, rsp);
        rearm(c, s);
        return;
    }
    cJSON_Delete(rsp);                                           /* 断线了，或者已经替它回过超时 */
}

static void acked(pn_core_t *c, rpc_t *s, uint8_t conn, uint16_t seq, const char *txt, size_t n)
{
    for (int i = 0; i < N_PEND; i++) {
        pend_t *p = &s->pend[i];
        if (!p->id || !p->track || p->conn != conn || p->seq != seq) continue;
        cJSON *o = pn_json_in(txt, n);
        bool ok = pn_jb(o, "ok", false);
        if (!ok) PN_LOGW(c, "手机不收推送 %u：%s", seq, pn_js(o, "error", "?"));
        cJSON_Delete(o);
        pend_end(c, p, ok ? PN_OK : PN_E_STATE);
        rearm(c, s);
        return;
    }                                                            /* 重发过的那条会应答两次，第二次走到这里 */
}

static void on_ctl(pn_core_t *c, void *st, uint8_t conn, const pn_fhdr_t *h, const char *txt, size_t n)
{
    rpc_t *s = st; uint16_t seq = h->flags & PN_F_NEED_ACK ? h->seq : 0;
    if (conn == pn_sess_conn(c)) pn_box_heard(c);
    if (h->flags & PN_F_RSP) { acked(c, s, conn, h->seq, txt, n); return; }
    if (seq) {
        uint32_t crc = pn_crc32(0, txt, n);
        old_t *e = seen(s, conn, seq);
        if (e && e->crc == crc) {
            if (!e->busy) pn_conn_send(c, conn, PN_CH_CTL_TX, PN_F_RSP, seq, e->txt, strlen(e->txt), NULL, NULL);
            return;
        }
        if (!e) { e = &s->ring[conn].e[s->ring[conn].at]; s->ring[conn].at = (s->ring[conn].at + 1) % PN_LIM_DEDUPE_RING; }
        old_free(e);
        *e = (old_t){ .seq = seq, .busy = true, .crc = crc };
    }
    run(c, s, conn, seq, txt, n);
}

void pn_rpc_forget(pn_core_t *c, uint8_t conn, uint16_t keep)
{
    rpc_t *s = S(c);
    for (int i = 0; i < PN_LIM_DEDUPE_RING; i++) if (!keep || s->ring[conn].e[i].seq != keep) old_free(&s->ring[conn].e[i]);
    for (int i = 0; i < N_LATER; i++) if (s->later[i].st == L_WAIT && s->later[i].conn == conn) s->later[i].st = L_FREE;
    for (int i = 0; i < N_PEND; i++) if (s->pend[i].id && s->pend[i].conn == conn) pend_end(c, &s->pend[i], PN_E_LINK);
    rearm(c, s);
}

/* ==================== 推送 ==================== */

static pend_t *slot(rpc_t *s) { for (int i = 0; i < N_PEND; i++) if (!s->pend[i].id) return &s->pend[i]; return NULL; }

static uint16_t next_seq(rpc_t *s)
{
    uint16_t q = (uint16_t)(s->seq + 1 ? s->seq + 1 : 1);
    for (int i = 0; i < N_PEND; i++) if (s->pend[i].id && s->pend[i].track && (uint16_t)(q - s->pend[i].seq) >= SEQ_SPAN) return 0;
    return s->seq = q;
}

static int launch(pn_core_t *c, uint8_t conn, const char *txt, size_t n, bool track, pn_push_cb_t cb, void *arg)
{
    rpc_t *s = S(c); pend_t *p = slot(s);
    uint16_t seq = p && track ? next_seq(s) : 0;
    if (!p || (track && !seq)) return PN_E_AGAIN;
    char *t = cJSON_malloc(n + 1);
    if (!t) return PN_E_NOMEM;
    memcpy(t, txt, n); t[n] = 0;
    if (!++s->pend_id) ++s->pend_id;
    *p = (pend_t){ .id = s->pend_id, .conn = conn, .track = track, .seq = seq, .n = (uint16_t)n, .txt = t, .cb = cb, .arg = arg };
    int r = fire(c, p);
    if (r) { cJSON_free(t); memset(p, 0, sizeof *p); }
    rearm(c, s);
    return r;
}

int pn_rpc_track(pn_core_t *c, uint8_t conn, const char *txt, size_t n, pn_push_cb_t cb, void *arg) { return launch(c, conn, txt, n, true, cb, arg); }

int pn_push(pn_core_t *c, cJSON *body, int flags, pn_push_cb_t cb, void *arg)
{
    char type[PN_S_SHORT]; uint8_t to[2];
    PN_COPY(type, pn_js(body, "type", ""));
    char *t = body && type[0] ? cJSON_PrintUnformatted(body) : NULL;
    int k = pn_sess_route(c, type, body, to), r = PN_OK; size_t n = t ? strlen(t) : 0;
    cJSON_Delete(body);
    if (!t) { PN_LOGE(c, "推送 %s 编不出来", type); return PN_E_NOMEM; }
    if (n > PN_LIM_CTL_MAX) { PN_LOGE(c, "推送 %s 有 %u 字节，超过一条的上限", type, (unsigned)n); r = PN_E_TOOBIG; }
    else if (flags & PN_PUSH_KEEP) r = pn_box_put(c, type, t, n, cb, arg);
    else if (!k) r = PN_E_LINK;
    else if (flags & PN_PUSH_ACK) r = launch(c, to[0], t, n, true, cb, arg);
    else if (cb) r = launch(c, to[0], t, n, false, cb, arg);      /* 借推送的位子，等这个函数返回以后再告诉它「发出去了」 */
    else r = pn_conn_send(c, to[0], PN_CH_CTL_TX, 0, 0, t, n, NULL, NULL);
    if (!r && !(flags & PN_PUSH_KEEP) && k > 1) pn_conn_send(c, to[1], PN_CH_CTL_TX, 0, 0, t, n, NULL, NULL);
    cJSON_free(t);
    if (!r && !strcmp(type, "state")) pn_box_open(c);
    return r;
}

uint32_t pn_op_new(pn_core_t *c)
{
    rpc_t *s = S(c);
    return ++s->op_id ? s->op_id : ++s->op_id;
}

void pn_op_done(pn_core_t *c, uint32_t id, pn_op_t op, int err, const char *text)
{
    pn_p_op_done_t p = { .op_id = id, .ok = err == PN_OK };
    PN_COPY(p.op, PN_OPS[op].name);
    if (err) { p.has |= PN_P_OP_DONE_HAS_ERR; PN_COPY(p.err, pn_err_wire(err)); }
    if (text) { p.has |= PN_P_OP_DONE_HAS_TEXT; PN_COPY(p.text, text); }
    int r = pn_push(c, pn_p_op_done_enc(&p), PN_P_OP_DONE_FLAGS, NULL, NULL);
    if (r) PN_LOGW(c, "%s 办完了，没告诉上手机：%s", p.op, pn_err_name(r));
}

/* ==================== 模块 ==================== */

static int init(pn_core_t *c, void *st)
{
    rpc_t *s = st;                                               /* 别的模块可能已经登记过操作，不许整个清零 */
    /* 从随机数开始：重启以后的编号不会和上一次的撞上，App 不会把旧结果当新的 */
    pn_port(c)->crypto->random(pn_port(c)->ctx, &s->op_id, sizeof s->op_id);
    s->op_id &= 0x3FFFFFFF;                                      /* JSON 的数字在有的语言里是有符号 32 位 */
    pn_conn_on(c, PN_CH_CTL_RX, on_ctl, st);
    pn_box_init(c);
    return PN_OK;
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    rpc_t *s = st;
    if (b->id == PN_BUS_SESSION) pn_box_session(c, b->n != 0);
    if (b->id != PN_BUS_WIPE) return;
    pn_box_wipe(c);
    for (uint8_t i = 0; i < PN_MAX_CONN; i++) pn_rpc_forget(c, i, 0);       /* 旧应答里也有用户的东西 */
    pn_timer_stop(c, &s->t);
}

const pn_module_t pn_mod_rpc = { .name = "rpc", .state_size = sizeof(rpc_t), .init = init, .on_bus = on_bus };
