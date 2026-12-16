/*
 * pn_session.c —— 会话：hello、auth，以及「这条连接现在能做什么」。
 * 同时最多一个手机会话；产线会话（USB）单独算，两个可以同时在。
 */
#include "pn_link_i.h"
#include <string.h>

#define PN_TAG "session"
#define PROTO_MIN   1           /* 背夹支持的最低版本（docs/02 §12），最高是 PN_PROTO_VERSION */
#define MAX_FAILS   3           /* 连续几次不对就断开（docs/02 §4） */
#define KICK_MS     200         /* 断开前留点时间，让 bad_sig 先发出去 */

typedef struct { bool hello, old; uint8_t fails, platform; uint8_t n_app[16], n_clip[16]; } peer_t;     /* old：版本不相交 */
typedef struct {
    peer_t p[PN_MAX_CONN];
    int conn;                           /* 手机会话在哪条连接上，-1 没有 */
    bool usb;
    uint8_t usb_xfer[32];               /* 哪些传输编号是产线工具要的（位图）：手机也在时，截图得发回 USB */
    uint8_t kick_conn; pn_timer_t kick;
} sess_t;

static sess_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_session); }
static bool alive(pn_core_t *c, int i) { return i >= 0 && pn_conn(c, (unsigned)i)->up; }
static bool usb_xfer(const sess_t *s, int id) { return id > 0 && id < 256 && (s->usb_xfer[id / 8] >> (id % 8) & 1u); }

int  pn_sess_conn(pn_core_t *c) { sess_t *s = S(c); return alive(c, s->conn) ? s->conn : -1; }
bool pn_linked(pn_core_t *c) { return pn_sess_conn(c) >= 0; }
bool pn_usb_session(pn_core_t *c) { return S(c)->usb; }
uint8_t pn_sess_platform(pn_core_t *c, uint8_t conn) { return conn < PN_MAX_CONN && S(c)->p[conn].hello ? S(c)->p[conn].platform : PNE_PLATFORM_OTHER; }
int  pn_link_platform(pn_core_t *c) { int i = pn_sess_conn(c); return i < 0 ? 0 : S(c)->p[i].platform; }

bool pn_session_nonces(pn_core_t *c, uint8_t n_app[16], uint8_t n_clip[16])
{
    int i = pn_sess_conn(c);
    if (i < 0) return false;
    memcpy(n_app, S(c)->p[i].n_app, 16); memcpy(n_clip, S(c)->p[i].n_clip, 16);
    return true;
}

static void end(pn_core_t *c, sess_t *s, const char *why)
{
    if (s->conn < 0) return;
    PN_LOGI(c, "手机会话结束：%s", why);
    s->conn = -1;
    pn_bus(c, PN_BUS_SESSION, 0, NULL);
}

/* ==================== hello、auth ==================== */

void pn_sess_mac(const pn_port_t *p, const uint8_t key[32], const char *label, const uint8_t a[16], const uint8_t b[16], const uint8_t bid[16], uint8_t out[32])
{
    uint8_t m[64]; size_t n = strlen(label);
    memcpy(m, label, n); memcpy(m + n, a, 16); memcpy(m + n + 16, b, 16); memcpy(m + n + 32, bid, 16);
    p->crypto->hmac(p->ctx, key, 32, m, n + 48, out);
}

/* 待提交时 bind 把那个绑定编号也放在 pn_ident 里，bound 为假 */
static uint8_t bind_st(pn_core_t *c)
{
    static const uint8_t ZERO[16]; const pn_ident_t *id = pn_ident(c);
    if (pn_wiping(c)) return PNE_BIND_ST_UNBINDING;
    return pn_bound(c) ? PNE_BIND_ST_BOUND : pn_mem_eq(id->bind_id, ZERO, 16) ? PNE_BIND_ST_UNBOUND : PNE_BIND_ST_PENDING;
}

static int on_hello(pn_core_t *c, void *st, pn_rpc_t *r)
{
    sess_t *s = st; pn_q_hello_t q; PN_DEC(r, hello, &q);
    peer_t *p = &s->p[r->conn];
    if (s->conn == r->conn) end(c, s, "手机重新开场");
    pn_rpc_forget(c, r->conn, r->seq);
    p->hello = true; p->platform = (uint8_t)q.platform; p->old = q.proto < PROTO_MIN || q.proto > PN_PROTO_VERSION;
    memcpy(p->n_app, q.n_app, 16);
    pn_port(c)->crypto->random(pn_port(c)->ctx, p->n_clip, 16);
    if (p->old) PN_LOGW(c, "手机的协议版本是 %u，这里是 %u，只能升级", q.proto, PN_PROTO_VERSION);
    pn_r_hello_t a = { .proto = PN_PROTO_VERSION, .st = bind_st(c) };
    memcpy(a.n_clip, p->n_clip, 16); PN_COPY(a.device_id, pn_ident(c)->device_id); PN_COPY(a.fw, pn_cfg(c)->fw_p4);
    r->rsp = pn_r_hello_enc(&a);
    return PN_OK;
}

static void kick(pn_core_t *c, void *arg) { pn_conn_close(c, ((sess_t *)arg)->kick_conn, "三次都没认出来"); }

static int on_auth(pn_core_t *c, void *st, pn_rpc_t *r)
{
    sess_t *s = st; pn_q_auth_t q; PN_DEC(r, auth, &q);
    peer_t *p = &s->p[r->conn]; const pn_ident_t *id = pn_ident(c); uint8_t want[32];
    if (!p->hello) { r->err = PN_ERR_NO_SESSION; return PN_E_STATE; }
    if (p->old) { r->err = PN_ERR_DENIED; return PN_E_STATE; }
    if (!pn_bound(c) || pn_wiping(c)) { r->err = PN_ERR_NOT_BOUND; return PN_E_STATE; }
    pn_sess_mac(pn_port(c), id->bind_key, "app", p->n_clip, p->n_app, id->bind_id, want);
    if (!pn_mem_eq(want, q.mac, 32)) {
        p->fails++;
        PN_LOGW(c, "连接 %u 没认出来，第 %u 次", r->conn, p->fails);
        if (p->fails >= MAX_FAILS) {
            pn_trace(c, PN_T_LINK_AUTH_FAIL, false, pn_conn(c, r->conn)->line, 0);
            s->kick_conn = r->conn;
            pn_timer_start(c, &s->kick, KICK_MS, kick, s);
        }
        return PN_E_SIG;
    }
    p->fails = 0;
    if (s->conn != r->conn) {
        if (s->conn >= 0) {                                     /* 同一台手机换了条连接，旧的那条多半已经是死的 */
            int old = s->conn;
            end(c, s, "手机换了一条连接");
            pn_conn_close(c, (uint8_t)old, "会话搬走了");
        }
        s->conn = r->conn;
        PN_LOGI(c, "手机会话开始，连接 %u 平台 %u", r->conn, p->platform);
        pn_bus(c, PN_BUS_SESSION, 1, NULL);
    }
    pn_r_auth_t a = { .boot_id = pn_boot_id(c), .time_ok = pn_epoch(c) != 0 };
    pn_sess_mac(pn_port(c), id->bind_key, "clip", p->n_app, p->n_clip, id->bind_id, a.mac);
    for (int i = 0; i < PN_CAP_COUNT; i++) if (pn_has(c, (pn_cap_t)i)) PN_COPY(a.caps[a.n_caps++], PN_CAP_NAMES[i]);
    pn_state_revs(c, &a.revs);
    r->rsp = pn_r_auth_enc(&a);
    return PN_OK;
}

void pn_sess_void(pn_core_t *c, const char *why)
{
    sess_t *s = S(c);
    for (int i = 0; i < PN_MAX_CONN; i++) s->p[i].hello = false;
    pn_lan_shut(c, why);
    end(c, s, why);
}

void pn_sess_usb(pn_core_t *c, bool on)
{
    sess_t *s = S(c);
    memset(s->usb_xfer, 0, sizeof s->usb_xfer);
    if (on == s->usb) return;
    s->usb = on;
    PN_LOGI(c, "产线会话%s", on ? "开始" : "结束");
    pn_bus(c, PN_BUS_USB_SESSION, on, NULL);
}

void pn_sess_gone(pn_core_t *c, uint8_t conn)
{
    sess_t *s = S(c);
    memset(&s->p[conn], 0, sizeof s->p[conn]);
    if (s->kick_conn == conn) pn_timer_stop(c, &s->kick);
    if (conn == PN_CONN_USB) pn_sess_usb(c, false);
    if (s->conn == conn) end(c, s, "断了");
}

/* ==================== 放行 ==================== */

/* 产线会话里能做的。xfer_ack、xfer_abort、死机转储的 file_open 在协议表里归「会话」，
 * 可是截图（fac_shot）和 crash_get 都靠它们把文件取走，不放行就等于没有 */
static bool usb_may(pn_op_t op, const cJSON *req)
{
    uint8_t g = PN_OPS[op].stage;
    if (g == PN_STAGE_USB || g == PN_STAGE_BOUND_OR_USB || op == PN_OP_XFER_ACK || op == PN_OP_XFER_ABORT) return true;
    return op == PN_OP_FILE_OPEN && !strcmp(pn_js(req, "src", ""), "crash");
}

const char *pn_sess_gate(pn_core_t *c, uint8_t conn, int op, const cJSON *req)
{
    sess_t *s = S(c); int g = op < 0 ? -1 : PN_OPS[op].stage;
    if (conn == PN_CONN_LAN) {                                  /* 继承蓝牙那条的会话，自己不开场 */
        if (g == PN_STAGE_OPEN || g == PN_STAGE_USB || op == PN_OP_LAN_OPEN) return PN_ERR_DENIED;
        if (pn_linked(c)) return NULL;
        return pn_lan_grace(c) && (op == PN_OP_XFER_ACK || op == PN_OP_XFER_ABORT || op == PN_OP_REC_ACK) ? NULL : PN_ERR_NO_SESSION;
    }
    if (g == PN_STAGE_OPEN) return pn_conn(c, conn)->enc ? NULL : PN_ERR_DENIED;                     /* USB 上没配对就想当手机用 */
    if (s->conn == conn) return g == PN_STAGE_USB ? PN_ERR_DENIED : NULL;
    if (conn == PN_CONN_USB && s->usb) return op < 0 || usb_may((pn_op_t)op, req) ? NULL : PN_ERR_DENIED;
    if (conn == PN_CONN_USB && (g == PN_STAGE_USB || g == PN_STAGE_BOUND_OR_USB)) return PN_ERR_DENIED;        /* 锁定了，或者没说过 lc:usb */
    if (!s->p[conn].hello || !s->p[conn].old) return PN_ERR_NO_SESSION;
    return op < 0 || op == PN_OP_STATE_GET || !strncmp(PN_OPS[op].name, "ota_", 4) ? NULL : PN_ERR_DENIED;    /* 太旧或太新的 App：只让它升级（docs/02 §12） */
}

/* 版本不相交的那条连接：没有会话时，升级用的推送和文件帧走它 */
static int old_peer(pn_core_t *c)
{
    sess_t *s = S(c);
    for (int i = 0; i < PN_MAX_CONN; i++) if (s->p[i].hello && s->p[i].old && pn_conn(c, (unsigned)i)->enc) return i;
    return -1;
}

bool pn_sess_bulk_in(pn_core_t *c, uint8_t conn)
{
    sess_t *s = S(c);
    if (conn == PN_CONN_LAN) return pn_lan_up(c);
    return s->conn == conn || (conn == PN_CONN_USB && s->usb) || (s->p[conn].hello && s->p[conn].old);
}

int pn_sess_bulk_out(pn_core_t *c, const uint8_t *f)
{
    sess_t *s = S(c);
    if (f && f[0] == PN_MAGIC_FILE && usb_xfer(s, f[3]) && s->usb) return PN_CONN_USB;
    if (pn_lan_up(c)) return PN_CONN_LAN;
    if (pn_linked(c)) return s->conn;
    int i = old_peer(c);
    return i >= 0 ? i : s->usb ? PN_CONN_USB : -1;
}

static bool in(const char *t, const char *const *l) { for (; *l; l++) if (!strcmp(t, *l)) return true; return false; }

int pn_sess_route(pn_core_t *c, const char *type, const cJSON *body, uint8_t to[2])
{
    static const char *const USB[] = { "diag_item", "diag_done", "evt_batch", "op_done", "xfer_ack", "xfer_end", NULL };
    static const char *const OLD[] = { "ota_evt", "op_done", "xfer_ack", "xfer_end", NULL };
    static const char *const LAN[] = { "xfer_ack", "xfer_end", NULL };
    sess_t *s = S(c); int n = 0, o = old_peer(c);
    bool usb = s->usb && in(type, USB);
    if (usb && usb_xfer(s, (int)pn_jn(body, "xfer", 0))) { to[0] = PN_CONN_USB; return 1; }      /* 它自己的那个传输，不打扰手机 */
    if (pn_linked(c)) to[n++] = (uint8_t)s->conn;
    else if (pn_lan_grace(c) && in(type, LAN)) to[n++] = PN_CONN_LAN;
    else if (o >= 0 && in(type, OLD)) to[n++] = (uint8_t)o;
    if (usb) to[n++] = PN_CONN_USB;
    return n;
}

void pn_sess_answered(pn_core_t *c, uint8_t conn, pn_op_t op, const cJSON *data)
{
    sess_t *s = S(c); int id = (int)pn_jn(data, "xfer", 0);
    if (op == PN_OP_PLAY_BEGIN || id <= 0 || id > 255) return;
    uint8_t b = (uint8_t)(1u << (id % 8));
    if (conn == PN_CONN_USB && s->usb) s->usb_xfer[id / 8] |= b; else s->usb_xfer[id / 8] &= (uint8_t)~b;
}

/* ==================== 模块 ==================== */

static int init(pn_core_t *c, void *st)
{
    ((sess_t *)st)->conn = -1;
    pn_rpc_on(c, PN_OP_HELLO, on_hello, st);
    pn_rpc_on(c, PN_OP_AUTH, on_auth, st);
    return PN_OK;
}

const pn_module_t pn_mod_session = { .name = "session", .state_size = sizeof(sess_t), .init = init };
