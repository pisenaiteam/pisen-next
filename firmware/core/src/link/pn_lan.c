/*
 * pn_lan.c —— 局域网直连：同一个 Wi-Fi 下，大文件走这里（docs/02 第 8 节）。
 *
 *   OFF ─ lan_open ─► LISTEN ─ 有人连上 ─► CONN ─ 第一条解得开 ─► UP ─► OFF
 *
 * 平台只管 TCP：一条记录来了给过来（去掉前 2 字节长度），加解密在这里，通道也藏在密文里。
 * 钥匙每次 lan_open 都换，所以计数从 0 开始不会和上一次重复。
 */
#include "pn_link_i.h"
#include <string.h>

#define PN_TAG "lan"
#define IN_MAX    16384         /* 一条记录的明文上限（docs/02 §8.3） */
#define TTL_S     30            /* 手机没说等多久时 */
#define TTL_MAX_S 300
#define FIRST_MS  10000         /* 连上以后多久要说出第一句，和 P4 平台那侧一样 */
#define IDLE_MS   120000        /* 开着没人用，为了省 Wi-Fi 的电收掉。没有规格出处，待样机定 */
#define GRACE_MS  30000         /* 蓝牙断了以后（docs/02 §8.5） */

enum { ST_OFF = 0, ST_LISTEN, ST_CONN, ST_UP };
enum { WHY_NONE = 0, WHY_DONE, WHY_IDLE, WHY_LOST, WHY_GRACE };         /* PN_T_LAN_CLOSE 的 a */

typedef struct { uint8_t in[IN_MAX], pt[PN_FRAME_LAN + 1], rec[PN_FRAME_LAN + 17]; } buf_t;
typedef struct {
    uint8_t st; bool grace;
    uint8_t k_rx[32], k_tx[32]; uint64_t n_rx, n_tx;
    buf_t *b;                   /* 第一次用时申请，不还：断开可能正发生在处理收到的内容时 */
    size_t rec_n;               /* 封好了、平台说满了没收下的那条。计数已经用掉，只能原样再发，不能重新封 */
    uint64_t bytes; int64_t used;
    pn_timer_t t, bye;
} lan_t;

static lan_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_lan); }
#define RADIO(c) const pn_radio_port_t *radio = pn_port(c)->radio; void *ctx = pn_port(c)->ctx

bool pn_lan_up(pn_core_t *c) { return S(c)->st == ST_UP; }
bool pn_lan_grace(pn_core_t *c) { return S(c)->st == ST_UP && S(c)->grace; }

/* ==================== 加解密 ==================== */

void pn_lan_key(const pn_port_t *p, const uint8_t bind_key[32], const char *label, const uint8_t sid[16], const uint8_t na[16], const uint8_t nc[16], uint8_t out[32])
{
    uint8_t m[64]; size_t n = strlen(label);
    memcpy(m, label, n); memcpy(m + n, sid, 16); memcpy(m + n + 16, na, 16); memcpy(m + n + 32, nc, 16);
    p->crypto->hmac(p->ctx, bind_key, 32, m, n + 48, out);
}

static void nonce(uint8_t iv[12], uint64_t ctr) { memset(iv, 0, 12); for (int i = 0; i < 8; i++) iv[4 + i] = (uint8_t)(ctr >> (8 * i)); }

int pn_lan_seal(const pn_port_t *p, const uint8_t key[32], uint64_t ctr, const uint8_t *pt, size_t n, uint8_t *out)
{
    size_t len = n + 16; uint8_t iv[12], aad[2] = { (uint8_t)len, (uint8_t)(len >> 8) };
    nonce(iv, ctr);
    int r = p->crypto->gcm_seal(p->ctx, key, iv, aad, 2, pt, n, out);
    return r ? r : (int)len;
}

int pn_lan_open(const pn_port_t *p, const uint8_t key[32], uint64_t ctr, const uint8_t *rec, size_t n, uint8_t *out)
{
    uint8_t iv[12], aad[2] = { (uint8_t)n, (uint8_t)(n >> 8) };
    if (n < 17 || n > IN_MAX + 16) return PN_E_ARG;
    nonce(iv, ctr);
    int r = p->crypto->gcm_open(p->ctx, key, iv, aad, 2, rec, n, out);
    return r ? r : (int)(n - 16);
}

/* ==================== 收摊 ==================== */

static void stop(pn_core_t *c, lan_t *s, uint8_t why, const char *note)
{
    if (s->st == ST_OFF) return;
    bool up = s->st == ST_UP;
    RADIO(c);
    PN_LOGI(c, "局域网直连收掉：%s，走了 %u KB", note, (unsigned)(s->bytes / 1024));
    s->st = ST_OFF; s->grace = false; s->rec_n = 0;
    memset(s->k_rx, 0, 32); memset(s->k_tx, 0, 32);
    pn_timer_stop(c, &s->t); pn_timer_stop(c, &s->bye);
    radio->lan_stop(ctx);
    pn_no_sleep(c, "lan", false);
    if (why) pn_trace(c, PN_T_LAN_CLOSE, why == WHY_DONE, why, (int32_t)(s->bytes / 1024));
    if (up) pn_conn_lan(c, false);
}

void pn_lan_shut(pn_core_t *c, const char *why) { stop(c, S(c), WHY_NONE, why); }

static void bye(pn_core_t *c, void *arg) { stop(c, arg, WHY_GRACE, "蓝牙断开太久"); }

static void idle(pn_core_t *c, void *arg)
{
    lan_t *s = arg; int64_t quiet = pn_now(c) - s->used;
    if (s->st == ST_UP && quiet < IDLE_MS) { pn_timer_start(c, &s->t, (uint32_t)(IDLE_MS - quiet), idle, s); return; }
    stop(c, s, WHY_IDLE, s->st == ST_UP ? "没人用" : s->st == ST_CONN ? "连上了却不说话" : "没人来连");
}

/* ==================== 发 ==================== */

static int push(pn_core_t *c, lan_t *s)
{
    RADIO(c);
    int r = s->rec_n ? radio->send(ctx, PN_CONN_LAN, 0, s->b->rec, s->rec_n) : PN_OK;
    if (r != PN_E_AGAIN) s->rec_n = 0;
    return r;
}

int pn_lan_tx(pn_core_t *c, uint8_t chan, const uint8_t *f, size_t n)
{
    lan_t *s = S(c);
    if (s->st != ST_UP) return PN_E_LINK;
    if (n > PN_FRAME_LAN) return PN_E_TOOBIG;
    int r = push(c, s);                                          /* 上次没收下的先走 */
    if (r) return r;
    s->b->pt[0] = chan; memcpy(s->b->pt + 1, f, n);
    int k = pn_lan_seal(pn_port(c), s->k_tx, s->n_tx, s->b->pt, n + 1, s->b->rec);
    if (k < 0) return k;
    s->n_tx++; s->rec_n = (size_t)k; s->bytes += n; s->used = pn_now(c);
    r = push(c, s);
    return r == PN_E_AGAIN ? PN_OK : r;                          /* 这条留下了，有空位时最先发 */
}

/* ==================== 收 ==================== */

static void rx(pn_core_t *c, lan_t *s, const uint8_t *d, size_t n)
{
    if (s->st != ST_CONN && s->st != ST_UP) return;              /* 上一次连接剩在队列里的 */
    int k = pn_lan_open(pn_port(c), s->k_rx, s->n_rx, d, n, s->b->in);
    if (k < 0) {
        PN_LOGW(c, "第 %u 条解不开：%s", (unsigned)s->n_rx, pn_err_name(k));
        pn_trace(c, PN_T_LAN_AUTH, false, k, 0);
        stop(c, s, s->st == ST_UP ? WHY_LOST : WHY_NONE, "解不开");
        return;
    }
    s->n_rx++; s->used = pn_now(c); s->bytes += (size_t)k;
    const uint8_t *f = s->b->in + 1; size_t fn = (size_t)k - 1; uint8_t chan = s->b->in[0];
    if (s->st == ST_UP) {
        if (chan == PN_CH_CTL_RX || chan == PN_CH_BULK_RX) pn_conn_feed(c, PN_CONN_LAN, chan, f, fn);      /* 别的通道不放行（docs/02 §8.5） */
        return;
    }
    cJSON *o = chan == PN_CH_LINK ? pn_json_in((const char *)f, fn) : NULL;
    bool ok = !strcmp(pn_js(o, "lc", ""), "lan");
    cJSON_Delete(o);
    pn_trace(c, PN_T_LAN_AUTH, ok, ok ? 0 : PN_E_ARG, 0);
    if (!ok) { stop(c, s, WHY_NONE, "第一句不对"); return; }
    s->st = ST_UP;
    pn_timer_start(c, &s->t, IDLE_MS, idle, s);
    PN_LOGI(c, "局域网直连通了");
    pn_conn_lan(c, true);
}

/* ==================== lan_open ==================== */

static int on_open(pn_core_t *c, void *st, pn_rpc_t *r)
{
    lan_t *s = st; pn_q_lan_open_t q; PN_DEC(r, lan_open, &q);
    const pn_m_net_t *net = pn_net(c); uint8_t na[16], nc[16];
    if (!pn_has(c, PN_CAP_LAN) || net->st != PNE_WIFI_ST_UP || !net->ip[0]) return PN_E_UNSUPPORTED;
    if (!pn_session_nonces(c, na, nc)) { r->err = PN_ERR_NO_SESSION; return PN_E_STATE; }
    if (!s->b && !(s->b = pn_new(c, sizeof *s->b))) return PN_E_NOMEM;
    stop(c, s, WHY_NONE, "手机重新要了一条");
    uint16_t ttl = q.ttl_s ? PN_MIN(q.ttl_s, TTL_MAX_S) : TTL_S;
    pn_r_lan_open_t a = { .st = PNE_LAN_ST_READY, .has = PN_R_LAN_OPEN_HAS_IP | PN_R_LAN_OPEN_HAS_PORT | PN_R_LAN_OPEN_HAS_SID };
    RADIO(c);
    int e = radio->lan_listen(ctx, ttl, &a.port);
    pn_trace(c, PN_T_LAN_LISTEN, e == PN_OK, e, 0);
    if (e) { PN_LOGW(c, "开不了端口：%s", pn_err_name(e)); return e == PN_E_LINK ? PN_E_UNSUPPORTED : e; }
    pn_port(c)->crypto->random(ctx, a.sid, 16);
    pn_lan_key(pn_port(c), pn_ident(c)->bind_key, "lan a2c", a.sid, na, nc, s->k_rx);
    pn_lan_key(pn_port(c), pn_ident(c)->bind_key, "lan c2a", a.sid, na, nc, s->k_tx);
    PN_COPY(a.ip, net->ip);
    s->st = ST_LISTEN; s->n_rx = s->n_tx = 0; s->bytes = 0;
    pn_no_sleep(c, "lan", true);
    pn_timer_start(c, &s->t, ttl * 1000u, idle, s);
    r->rsp = pn_r_lan_open_enc(&a);
    return PN_OK;
}

/* ==================== 模块 ==================== */

static int init(pn_core_t *c, void *st) { pn_rpc_on(c, PN_OP_LAN_OPEN, on_open, st); return PN_OK; }

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    lan_t *s = st;
    if (ev->type == PN_EV_RX) { if (ev->u.rx.conn == PN_CONN_LAN) rx(c, s, ev->u.rx.data, ev->u.rx.len); return; }
    if (ev->type < PN_EV_LINK_UP || ev->type > PN_EV_LINK_ROOM || ev->u.link.conn != PN_CONN_LAN) return;
    if (ev->type == PN_EV_LINK_UP && s->st == ST_LISTEN) { s->st = ST_CONN; pn_timer_start(c, &s->t, FIRST_MS, idle, s); }
    /* LISTEN 时来的是上一次连接迟到的「断了」，不算数 */
    if (ev->type == PN_EV_LINK_DOWN && s->st > ST_LISTEN) { bool busy = pn_xfer_busy(c); stop(c, s, busy ? WHY_LOST : WHY_DONE, busy ? "传到一半断了" : "手机用完了"); }
    if (ev->type == PN_EV_LINK_ROOM && s->st == ST_UP) push(c, s);
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    lan_t *s = st;
    switch (b->id) {
    case PN_BUS_SESSION:
        if (b->n) { s->grace = false; pn_timer_stop(c, &s->bye); }
        else if (s->st == ST_UP) { s->grace = true; pn_timer_start(c, &s->bye, GRACE_MS, bye, s); }
        else stop(c, s, WHY_NONE, "会话没了");
        break;
    case PN_BUS_WIFI: if (b->n != PN_WIFI_UP) stop(c, s, WHY_LOST, "Wi-Fi 断了"); break;
    case PN_BUS_WIPE: case PN_BUS_POWER_OFF: stop(c, s, WHY_NONE, "要清空或者关机了"); break;
    default: break;
    }
}

const pn_module_t pn_mod_lan = { .name = "lan", .state_size = sizeof(lan_t), .init = init, .on_ev = on_ev, .on_bus = on_bus };
