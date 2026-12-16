/*
 * pn_grant.c —— 手机写来的绑定命令：signed_cmd（0x02）和 bind_req（0x03），docs/02 第 5.2–5.4 节。
 *
 *   收到 → 拆开 → 不费事的先查 → CPU 线程验签 → 回来从头再查一遍 → 写记录 → 写成了才改内存、才回 OK
 *
 * 验签约 10 ms，写记录也要几毫秒，都不在核心线程里做。等的时候情况会变：别的手机先绑上了、断了、
 * 要清空了，所以回来以后该查的重新查。一条连接同时只办一件，没办完时再写来的不理（App 是等到回话才写下一条的）。
 * 记录同时只写一份：两台手机抢着绑时，后到的等前一份写完再判断，不会把刚绑好的盖掉。
 */
#include "pn_bind_i.h"
#include <string.h>

#define PN_TAG "grant"
#define RETRY_MS     100            /* CPU 线程忙、或者别的记录正在写，过多久再来 */
#define TOKEN_MS     (PN_LIM_BIND_TOKEN_TTL_S * 1000LL)
#define MAX_BAD      3              /* 连着几次签名不对（docs/02 §5.4 第 5 步） */
#define BAN_MS       60000
#define KICK_MS      200            /* 断开前留点时间，让回话先发出去 */
#define UNBIND_MS    500            /* 「解绑 OK」最多等这么久发完，之后开始清 */
#define OLD_S        120            /* 命令签了这么久才送到 = 云端早就解绑了，先告诉用户一声 */
#define OLD_SHOW_MS  1600           /* 「云端已解绑」停多久，调研 01 §3.1 */

typedef enum { G_CMD = 0, G_BIND, G_COMMIT, G_NEXT } kind_t;       /* 签名命令；第一次绑定；提交；换手机、换密钥的第二步 */

typedef struct pn_grant {
    pn_core_t *c; const pn_port_t *p;
    uint8_t conn, kind; bool ok;                                    /* ok：拆得开 */
    uint8_t raw[PN_TOK_MAX]; size_t n;
    uint8_t sig[64], pub[64], key[32], bid[16];
    pn_token_t t;
    char phone[PN_S_NAME];
    int err;                                                        /* 验签结果 */
    const char *op; uint8_t how;
    pn_kv_bind_t b;                                                 /* 要写下去的记录 */
} grant_t;

#define S pn_bind_t *s = pn_bind_s(c)
static bool zero(const uint8_t *d, size_t n) { uint8_t v = 0; while (n--) v |= *d++; return !v; }
static bool pending(const pn_bind_t *s) { return s->b.st == PN_BIND_PENDING && s->judged; }
bool pn_swap_open(pn_core_t *c, const pn_bc_t *k) { return k->swap && pn_now(c) < k->swap_end; }

static void toss(pn_core_t *c, grant_t *g) { memset(g, 0, sizeof *g); pn_del(c, g); }       /* 里面有会话密钥 */

/* 派出去的、正在写的不能在这里放掉，等它自己回来发现没人要了再放 */
void pn_grant_drop(pn_core_t *c, pn_bc_t *k)
{
    pn_timer_stop(c, &k->t);
    if (k->g && !k->sent) toss(c, k->g);
    k->g = NULL; k->sent = false;
}

/* ==================== 回话 ==================== */

static void say(pn_core_t *c, uint8_t conn, const char *op, const char *code, const uint8_t *bid, const uint8_t *mac, pn_sent_fn sent)
{
    char t[200], h[65];
    PN_FMT(t, "{\"op\":\"%s\",\"code\":\"%s\"", op, code);
    if (bid) { pn_hex(h, bid, 16); pn_fmt(t + strlen(t), sizeof t - strlen(t), ",\"bid\":\"%s\"", h); }
    if (mac) { pn_hex(h, mac, 32); pn_fmt(t + strlen(t), sizeof t - strlen(t), ",\"mac\":\"%s\"", h); }
    pn_fmt(t + strlen(t), sizeof t - strlen(t), "}");
    int r = pn_conn_send(c, conn, PN_CH_BIND_EVT, 0, 0, t, strlen(t), sent, NULL);
    if (r) PN_LOGW(c, "%s 的结果没发出去：%s", op, pn_err_name(r));
}

static int why_no(const char *code)
{
    static const struct { const char *code; int no; } W[] = {
        { "TOKEN_EXPIRED", PN_TW_BIND_TOKEN_EXPIRED }, { "TOKEN_REPLAY", PN_TW_BIND_TOKEN_REPLAY }, { "SIG_BAD", PN_TW_BIND_SIG_BAD },
        { "BUSY_BOUND", PN_TW_BIND_BUSY_BOUND }, { "LOW_BATT", PN_TW_BIND_LOW_BATT }, { "NOT_BOUND", PN_TW_BIND_NOT_BOUND }, { "STORE_FAIL", PN_TW_BIND_STORE_FAIL },
    };
    for (size_t i = 0; i < PN_ARRAY_LEN(W); i++) if (!strcmp(W[i].code, code)) return W[i].no;
    return 0;
}

static void kick(pn_core_t *c, void *arg) { pn_conn_close(c, ((pn_bc_t *)arg)->conn, "签名命令连着几次不对"); }

static void refuse(pn_core_t *c, grant_t *g, const char *code)
{
    S; pn_bc_t *k = &s->cn[g->conn];
    PN_LOGW(c, "连接 %u 的 %s 没通过：%s", g->conn, g->op, code);
    if (!strcmp(code, "TOKEN_EXPIRED") && g->kind != G_NEXT) pn_chal_new(c, k);     /* 先换上新的挑战数再回话：手机一听到就会来读 */
    say(c, g->conn, g->op, code, NULL, NULL, NULL);
    if (g->kind != G_CMD) {
        pn_trace(c, PN_T_BIND_VERIFY, false, why_no(code), 0);
        pn_pair_fail(c, g->conn, code);
    } else if (!strcmp(code, "SIG_BAD") && ++k->bad >= MAX_BAD) pn_timer_start(c, &k->t, KICK_MS, kick, k);     /* 没加密也能写，不许拿它来耗 CPU */
    if (k->g == g) { k->g = NULL; k->sent = false; }
    toss(c, g);
}

/* ==================== 查 ==================== */

/* 公钥从哪来。没有返回 false。命令必须和绑定时是同一个签发方：云端绑的只认云端，这台手机自己签的只认这台手机 */
static bool find_pub(pn_core_t *c, grant_t *g, const uint8_t *given)
{
    S; const pn_core_cfg_t *f = pn_cfg(c); uint8_t kid = g->t.kid; const uint8_t *p = NULL;
    bool local = f->allow_local_issuer && pn_has(c, PN_CAP_LOCAL_ISSUER);
    if (g->kind == G_CMD && (kid == PN_KID_LOCAL) != (s->b.kid == PN_KID_LOCAL)) return false;
    if (kid == 1 || kid == 2) p = f->cloud_pub[kid - 1];
    else if (kid == PN_KID_LOCAL && local) p = g->kind == G_CMD ? s->b.pub : given;
    if (!p || zero(p, 64)) return false;
    memcpy(g->pub, p, 64);
    return true;
}

static const char *fresh(pn_core_t *c, const pn_bc_t *k, const grant_t *g)
{
    if (!pn_mem_eq(g->t.chal, k->chal, 16)) return "TOKEN_REPLAY";
    return pn_now(c) - k->chal_at > TOKEN_MS ? "TOKEN_EXPIRED" : NULL;
}

/* 现在能不能办。NULL = 能。顺序就是 docs/02 §5.4 的顺序 */
static const char *may_bind(pn_core_t *c, const pn_bc_t *k, const grant_t *g)
{
    S;
    if (!g->ok || g->t.typ != PN_TOK_BIND || strcmp(g->t.device_id, s->id.device_id)) return "SIG_BAD";
    if (s->id.bound || pn_wiping(c)) return "BUSY_BOUND";
    if (pn_bind_weak(c)) return "LOW_BATT";
    const char *no = fresh(c, k, g);
    return no ? no : pn_now(c) < s->ban_end ? "SIG_BAD" : NULL;
}

static const char *may_cmd(pn_core_t *c, const pn_bc_t *k, const grant_t *g)
{
    S; uint8_t typ = g->t.typ;
    if (pn_wiping(c) || (!s->id.bound && !pending(s))) return "NOT_BOUND";
    if (!g->ok || strcmp(g->t.device_id, s->id.device_id) || (typ != PN_TOK_UNBIND && typ != PN_TOK_SWAP && typ != PN_TOK_REKEY)) return "SIG_BAD";
    if (!pn_mem_eq(g->t.bind_id, s->b.bind_id, 16)) return "NOT_BOUND";
    if (typ == PN_TOK_UNBIND) return NULL;                  /* 绑定编号每次都新，旧的解绑命令没法再用，不用查挑战数 */
    return pending(s) ? "NOT_BOUND" : fresh(c, k, g);
}

static const char *may(pn_core_t *c, const grant_t *g)
{
    S; const pn_bc_t *k = &s->cn[g->conn];
    if (g->kind == G_BIND) return may_bind(c, k, g);
    if (g->kind == G_CMD) return may_cmd(c, k, g);
    if (pn_wiping(c) || (!s->id.bound && (g->kind == G_NEXT || !pending(s)))) return "NOT_BOUND";
    if (g->kind == G_COMMIT) return g->ok && pn_mem_eq(g->bid, s->b.bind_id, 16) ? NULL : "NOT_BOUND";
    if (!g->ok) return "SIG_BAD";
    return pn_swap_open(c, k) && pn_mem_eq(g->bid, k->nb, 16) ? NULL : "TOKEN_EXPIRED";
}

/* ==================== 写下去 ==================== */

static void stored(pn_core_t *c, void *arg, int err)
{
    grant_t *g = arg; S; pn_bc_t *k = &s->cn[g->conn]; bool here = k->g == g; uint8_t mac[32];
    s->writing = false;
    const char *no = pn_wiping(c) ? "BUSY_BOUND" : err ? "STORE_FAIL" : NULL;               /* 正在清空：排在它后面的清空会把这份一起删掉 */
    if (no) { if (here) refuse(c, g, no); else toss(c, g); return; }
    pn_bind_adopt(c, &g->b);
    if (g->kind != G_COMMIT) { pn_proof(c, "bind", g->b.bind_id, 16, NULL, 0, mac); pn_trace(c, PN_T_BIND_VERIFY, true, 0, 0); }
    if (g->kind == G_NEXT) { pn_sess_void(c, "换了钥匙"); k->swap = 0; pn_conn_pair_window(c, false, g->conn, 0); }
    if (here) say(c, g->conn, g->op, "OK", g->b.bind_id, g->kind == G_COMMIT ? NULL : mac, NULL);
    if (g->kind == G_BIND) { s->bad = 0; if (here) pn_pair_kept(c, g->conn); }
    else {
        PN_LOGI(c, "绑定完成（令牌类型 %u）", g->how);
        if (here) {                                         /* 刚好断了就先不动，等它连回来认过再清别人的（见 pn_bind.c） */
            pn_bond_keep(c, g->conn);
            for (uint8_t i = 0; i < PN_CONN_LAN; i++) if (i != g->conn) pn_conn_close(c, i, "已经绑给别的手机");
        }
        pn_pair_ok(c, here ? g->conn : 0xFF, g->how);
    }
    if (here) { k->g = NULL; k->sent = false; }
    toss(c, g);
}

static void save(pn_core_t *c, grant_t *g)
{
    S;
    g->b.ver = PN_KV_VER;
    pn_le_put(g->b.at, (uint64_t)PN_MAX(pn_epoch(c) / 1000, (int64_t)g->t.iat), 8);
    s->writing = true;
    s->cn[g->conn].sent = true;
    int r = pn_kv_put(c, PN_KV_BIND, &g->b, sizeof g->b, stored, g);
    if (r) stored(c, g, r);
}

/* 签名里的时间比背夹的新：顺手对一次（docs/02 §5.4 第 6 步） */
static void clock_from(pn_core_t *c, uint32_t iat)
{
    const pn_port_t *p = pn_port(c); int64_t ms = iat * 1000LL;
    if (iat < PN_EPOCH_MIN || ms <= pn_epoch(c)) return;
    if (p->radio->time_set(p->ctx, ms) == PN_OK) pn_bus(c, PN_BUS_TIME_SET, 0, NULL);
}

/* ==================== 办 ==================== */

static void unbind_go(pn_core_t *c, void *arg) { pn_wipe_go(c); }
static void unbind_said(pn_core_t *c, void *arg, int err) { S; if (s->go.on) pn_timer_start(c, &s->go, 0, unbind_go, NULL); }

/* 「要清空」记下了才回 OK：手机一听到就会删掉自己的钥匙，这边哪怕马上断电，开机也得接着清 */
static void unbind_saved(pn_core_t *c, void *arg, int err)
{
    grant_t *g = arg; S; pn_bc_t *k = &s->cn[g->conn]; bool here = k->g == g; uint8_t mac[32]; int64_t now = pn_epoch(c) / 1000;
    if (err) { pn_wipe_drop(c); if (here) refuse(c, g, "STORE_FAIL"); else toss(c, g); return; }
    bool old = now && now - g->t.iat > OLD_S;
    pn_timer_start(c, &s->go, old ? OLD_SHOW_MS : here ? UNBIND_MS : 0, unbind_go, NULL);
    if (here) {
        pn_proof(c, "unbind", g->t.bind_id, 16, g->t.cmd_id, 16, mac);
        say(c, g->conn, g->op, "OK", g->t.bind_id, mac, old ? NULL : unbind_said);
        k->g = NULL; k->sent = false;
    }
    if (old) pn_pair_asked(c);
    toss(c, g);
}

static void do_unbind(pn_core_t *c, grant_t *g)
{
    S; pn_bc_t *k = &s->cn[g->conn]; uint8_t mac[32];
    if (s->id.bound) {
        k->sent = true;
        if (pn_wipe_hold(c, PNE_ENDED_WHY_UNBIND, unbind_saved, g)) refuse(c, g, "STORE_FAIL");
        return;
    }
    pn_proof(c, "unbind", g->t.bind_id, 16, g->t.cmd_id, 16, mac);          /* 还没提交的：背夹上什么都没有，忘掉就行 */
    say(c, g->conn, g->op, "OK", g->t.bind_id, mac, NULL);
    k->g = NULL; k->sent = false;
    pn_bind_forget(c);
    toss(c, g);
}

static void do_window(pn_core_t *c, grant_t *g)
{
    S; pn_bc_t *k = &s->cn[g->conn];
    k->g = NULL; k->sent = false;
    k->swap = g->t.typ; memcpy(k->nb, g->t.new_id, 16);
    k->swap_end = pn_now(c) + PN_LIM_SWAP_WINDOW_S * 1000LL;
    pn_chal_new(c, k);
    pn_conn_pair_window(c, true, g->conn, PN_LIM_SWAP_WINDOW_S);
    say(c, g->conn, g->op, "OK", NULL, NULL, NULL);         /* 屏上不用说什么，手机接着就来比数字（docs/06 BIND-11） */
    toss(c, g);
}

/* 该查的从头查一遍，过了就办 */
static void decide(pn_core_t *c, void *arg)
{
    grant_t *g = arg; S; pn_bc_t *k = &s->cn[g->conn];
    if (s->writing) { k->sent = false; pn_timer_start(c, &k->t, RETRY_MS, decide, g); return; }
    const char *no = may(c, g);
    if (!no && g->err) {
        no = "SIG_BAD";
        if (g->kind == G_BIND && ++s->bad >= MAX_BAD) { s->bad = 0; s->ban_end = pn_now(c) + BAN_MS; }
    }
    if (no) { refuse(c, g, no); return; }
    if (g->kind == G_CMD) {
        k->bad = 0;
        clock_from(c, g->t.iat);
        if (g->t.typ == PN_TOK_UNBIND) do_unbind(c, g); else do_window(c, g);
        return;
    }
    if (g->kind == G_COMMIT && s->id.bound) {               /* 手机没听到上次的回话，再来一次 */
        say(c, g->conn, g->op, "OK", s->id.bind_id, NULL, NULL);
        k->g = NULL; k->sent = false;
        toss(c, g);
        return;
    }
    if (g->kind == G_BIND) {
        clock_from(c, g->t.iat);
        pn_chal_new(c, k);                                  /* 这个挑战数用过了 */
        g->b = (pn_kv_bind_t){ .st = PN_BIND_PENDING, .kid = g->t.kid };
        memcpy(g->b.bind_id, g->t.bind_id, 16); memcpy(g->b.key, g->key, 32);
        if (g->t.kid == PN_KID_LOCAL) memcpy(g->b.pub, g->pub, 64);
        PN_COPY(g->b.acct, g->t.acct); PN_COPY(g->b.phone, g->phone);
    } else {
        g->b = s->b;
        g->b.st = PN_BIND_DONE;
        if (g->kind == G_NEXT) { memcpy(g->b.bind_id, g->bid, 16); memcpy(g->b.key, g->key, 32); PN_COPY(g->b.phone, g->phone); }
    }
    save(c, g);
}

/* ==================== 验签 ==================== */

static void verify(void *arg)
{
    grant_t *g = arg; const pn_crypto_port_t *y = g->p->crypto; uint8_t h[32];
    g->err = y->sha256(g->p->ctx, g->raw, g->n, h) || y->p256_verify(g->p->ctx, g->pub, h, g->sig) ? PN_E_SIG : PN_OK;
}

static void verified(void *arg)
{
    grant_t *g = arg; pn_core_t *c = g->c; S;
    if (s->cn[g->conn].g != g) { toss(c, g); return; }      /* 断了、要清空了 */
    decide(c, g);
}

static void send_verify(pn_core_t *c, void *arg)
{
    grant_t *g = arg; S; pn_bc_t *k = &s->cn[g->conn];
    k->sent = pn_job(c, PN_LANE_CPU, verify, verified, g) == PN_OK;
    if (!k->sent) pn_timer_start(c, &k->t, RETRY_MS, send_verify, g);
}

/* ==================== 收 ==================== */

/* 令牌、签名拆进 g。签名缺了也把令牌留着：回话要靠第 4 个字节知道回哪个 op */
static bool take(grant_t *g, const cJSON *o)
{
    const char *t = pn_js(o, "t", ""); size_t n = strlen(t) / 2;
    if (!n || n > sizeof g->raw || !pn_unhex(g->raw, n, t)) return false;
    g->n = n;
    return pn_unhex(g->sig, 64, pn_js(o, "s", "")) && pn_token_parse(&g->t, g->raw, n) && !zero(g->t.bind_id, 16);
}

/* 手机名会显示在屏上：去掉换行、响铃这类字符。进来时已经查过是合法的 UTF-8 */
static void phone_name(char out[PN_S_NAME], const char *in)
{
    size_t n = 0, k;
    for (; *in; in += k) {
        for (k = 1; ((unsigned char)in[k] & 0xC0) == 0x80; k++) { }
        if (n + k >= PN_S_NAME) break;
        if ((unsigned char)*in >= 0x20 && *in != 0x7f) { memcpy(out + n, in, k); n += k; }
    }
    out[n] = 0;
}

static grant_t *begin(pn_core_t *c, uint8_t conn)
{
    S; pn_bc_t *k = &s->cn[conn];
    if (k->g || s->off || k->t.on) return NULL;             /* 上一件没办完；或者正要请它走 */
    grant_t *g = pn_new(c, sizeof *g);
    if (!g) { PN_LOGE(c, "内存不够，这条命令没办"); return NULL; }
    g->c = c; g->p = pn_port(c); g->conn = conn;
    k->g = g;
    return g;
}

static void on_signed(pn_core_t *c, void *st, uint8_t conn, const pn_fhdr_t *h, const char *txt, size_t n)
{
    grant_t *g = begin(c, conn);
    if (!g) return;
    cJSON *o = pn_json_in(txt, n);
    g->kind = G_CMD;
    g->ok = take(g, o) && !((g->t.typ == PN_TOK_SWAP || g->t.typ == PN_TOK_REKEY) && zero(g->t.new_id, 16));
    cJSON_Delete(o);
    uint8_t typ = g->n > 3 ? g->raw[3] : 0;
    g->op = typ == PN_TOK_SWAP ? "swap" : typ == PN_TOK_REKEY ? "rekey" : "unbind"; g->how = typ;
    const char *no = may(c, g);
    if (!no && !find_pub(c, g, NULL)) no = "SIG_BAD";
    if (no) refuse(c, g, no); else send_verify(c, g);
}

static void on_bind(pn_core_t *c, void *st, uint8_t conn, const pn_fhdr_t *h, const char *txt, size_t n)
{
    S; grant_t *g = begin(c, conn);
    if (!g) return;
    cJSON *o = pn_json_in(txt, n); const char *commit = pn_js(o, "commit", NULL), *nb = pn_js(o, "nb", NULL); uint8_t pub[64] = { 0 };
    g->op = "bind"; g->how = PN_TOK_BIND;
    phone_name(g->phone, pn_js(o, "pn", ""));
    if (commit) { g->kind = G_COMMIT; g->op = "commit"; g->ok = pn_unhex(g->bid, 16, commit); }
    else {
        bool key = pn_unhex(g->key, 32, pn_js(o, "k", ""));
        if (nb) {
            g->kind = G_NEXT;
            g->how = s->cn[conn].swap == PN_TOK_REKEY ? PN_TOK_REKEY : PN_TOK_SWAP; g->op = g->how == PN_TOK_REKEY ? "rekey" : "swap";
            g->ok = key && pn_unhex(g->bid, 16, nb);
        } else { g->kind = G_BIND; g->ok = take(g, o) && key; pn_unhex(pub, 64, pn_js(o, "pub", "")); }
    }
    cJSON_Delete(o);
    if (g->kind != G_BIND) { decide(c, g); return; }
    const char *no = may(c, g);
    if (!no) pn_pair_check(c, conn, PN_TOK_BIND);
    if (!no && !find_pub(c, g, pub)) { g->err = PN_E_SIG; decide(c, g); return; }       /* 没有这把公钥，算验签不过：一样计数 */
    if (no) refuse(c, g, no); else send_verify(c, g);
}

void pn_grant_init(pn_core_t *c)
{
    pn_conn_on(c, PN_CH_SIGNED_CMD, on_signed, NULL);
    pn_conn_on(c, PN_CH_BIND_REQ, on_bind, NULL);
}
