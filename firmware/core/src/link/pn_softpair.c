/*
 * pn_softpair.c —— TCP、USB 上的 0xF0（docs/02 §9）。
 * 蓝牙的配对、配对窗口、拦陌生手机都在 C6 里做；这两种线路没有 C6，由这里照同样的规矩做一遍，
 * 再把结果当成平台事件投回去，所以 bind 不用知道是哪种线路。
 */
#include "pn_link_i.h"
#include <string.h>

#define PN_TAG "softpair"
#define PAIR_MS     30000       /* 两边都点头的时限，和蓝牙配对一样（C6 的 NUMCMP_MS） */
#define STRANGER_MS 10000       /* 已绑定时，连上这么久还没加密就请走（docs/02 §5.5） */
#define MERGE_MS    60000       /* 拦下的次数，一分钟内只算一次 */
#define KV_LTK      "ltk"

#define SP pn_softpair_t *s = pn_conn_sp(c)

static bool window(pn_core_t *c, uint8_t conn) { SP; return s->win && pn_now(c) < s->win_end && (s->win_conn == 0xFF || s->win_conn == conn); }

static void post(pn_core_t *c, pn_ev_t e) { if (pn_core_post(c, &e)) PN_LOGE(c, "事件队列满了"); }

static void say_enc(pn_core_t *c, uint8_t conn, const char *why, const uint8_t *ltk)
{
    char t[96], h[33];
    if (why) PN_FMT(t, "{\"lc\":\"enc\",\"ok\":false,\"why\":\"%s\"}", why);
    else if (ltk) { pn_hex(h, ltk, 16); PN_FMT(t, "{\"lc\":\"enc\",\"ok\":true,\"ltk\":\"%s\"}", h); }
    else PN_COPY(t, "{\"lc\":\"enc\",\"ok\":true}");
    pn_conn_send_raw(c, conn, PN_CH_LINK, t);
    memset(t, 0, sizeof t); memset(h, 0, sizeof h);
}

static void save(pn_core_t *c) { SP; pn_kv_put(c, KV_LTK, s->ltk, s->n_ltk * 16u, NULL, NULL); }

static void encrypted(pn_core_t *c, uint8_t conn, const uint8_t ltk[16])
{
    SP; pn_spc_t *n = &s->cn[conn];
    pn_timer_stop(c, &n->kick);
    memcpy(n->ltk, ltk, 16); n->has_ltk = true;
    say_enc(c, conn, NULL, ltk);
    pn_conn_enc(c, conn, true);
    post(c, (pn_ev_t){ .type = PN_EV_LINK_ENC, .u.link = { .conn = conn, .line = pn_conn(c, conn)->line, .encrypted = 1, .authenticated = 1, .bonded = 1 } });
}

/* ==================== 配对 ==================== */

static void fail(pn_core_t *c, uint8_t conn, const char *why)
{
    SP; pn_spc_t *n = &s->cn[conn];
    n->on = false;
    pn_timer_stop(c, &n->t);
    say_enc(c, conn, why, NULL);
    post(c, (pn_ev_t){ .type = PN_EV_PAIR_END, .u.link = { .conn = conn, .line = pn_conn(c, conn)->line } });
}

static void late(pn_core_t *c, void *arg) { fail(c, ((pn_spc_t *)arg)->conn, "PAIR_TIMEOUT"); }

static void both(pn_core_t *c, uint8_t conn)
{
    SP; pn_spc_t *n = &s->cn[conn];
    if (!n->phone || !n->me) return;
    uint8_t k[16];
    n->on = false;
    pn_timer_stop(c, &n->t);
    pn_port(c)->crypto->random(pn_port(c)->ctx, k, sizeof k);
    /* 最多记两台，和蓝牙一样：换手机时新旧各一台 */
    if (s->n_ltk) memcpy(s->ltk[1], s->ltk[0], 16);
    memcpy(s->ltk[0], k, 16);
    if (s->n_ltk < 2) s->n_ltk++;
    save(c);
    encrypted(c, conn, k);
    memset(k, 0, sizeof k);
}

static void begin(pn_core_t *c, uint8_t conn)
{
    SP; pn_spc_t *n = &s->cn[conn];
    if (pn_conn(c, conn)->enc) { say_enc(c, conn, NULL, n->has_ltk ? n->ltk : NULL); return; }
    if (n->on) return;                                          /* 还在等两边点头 */
    if (!window(c, conn)) { say_enc(c, conn, pn_bound(c) ? "BUSY_BOUND" : "PAIR_TIMEOUT", NULL); return; }
    uint32_t r; char t[48];
    pn_port(c)->crypto->random(pn_port(c)->ctx, &r, sizeof r);
    n->code = 100000 + r % 900000;
    n->on = true; n->phone = n->me = false;
    PN_FMT(t, "{\"lc\":\"num\",\"code\":%u}", (unsigned)n->code);
    pn_conn_send_raw(c, conn, PN_CH_LINK, t);
    post(c, (pn_ev_t){ .type = PN_EV_NUMCMP, .u.numcmp = { .conn = conn, .code = n->code } });
    pn_timer_start(c, &n->t, PAIR_MS, late, n);
}

void pn_sp_numcmp(pn_core_t *c, uint8_t conn, bool ok)
{
    SP; pn_spc_t *n = &s->cn[conn];
    if (!n->on) return;
    if (!ok) { fail(c, conn, "USER_NO"); return; }
    n->me = true;
    both(c, conn);
}

static void resume(pn_core_t *c, uint8_t conn, const char *hex)
{
    SP; uint8_t k[16];
    if (hex && pn_unhex(k, 16, hex)) for (int i = 0; i < s->n_ltk; i++) if (pn_mem_eq(s->ltk[i], k, 16)) { encrypted(c, conn, k); return; }
    say_enc(c, conn, "NOT_BOUND", NULL);
}

void pn_sp_rx(pn_core_t *c, uint8_t conn, const uint8_t *d, size_t n)
{
    SP; pn_spc_t *k = &s->cn[conn];
    if (n > 256) return;                                        /* 这里的消息都不到 100 字节 */
    cJSON *o = pn_json_in((const char *)d, n);
    const char *lc = pn_js(o, "lc", "");
    if (!strcmp(lc, "pair")) begin(c, conn);
    else if (!strcmp(lc, "resume")) resume(c, conn, pn_js(o, "ltk", NULL));
    else if (!strcmp(lc, "num_ok") && k->on) {
        if (pn_jb(o, "ok", false)) { k->phone = true; both(c, conn); } else fail(c, conn, "USER_NO");
    } else if (!strcmp(lc, "usb") && pn_conn(c, conn)->line == PN_LINE_USB) {
        /* 不回话（docs/02 §9）。线一直插着，产线工具关了又开，消息号会从 1 重新数：和重新连上一样处理。
         * 不算加密：绑定通道照旧不放行，产线操作由 session 各自判断，锁定了就回 denied，比一声不吭好查 */
        pn_rpc_forget(c, conn, 0);
        pn_sess_usb(c, s->usb_ok);
    }
    cJSON_Delete(o);
}

/* ==================== 陌生手机 ==================== */

static void stranger(pn_core_t *c, void *arg)
{
    pn_spc_t *n = arg; SP; uint8_t conn = n->conn;
    if (pn_conn(c, conn)->enc) return;
    if (!pn_bound(c) || window(c, conn)) { pn_timer_start(c, &n->kick, STRANGER_MS, stranger, n); return; }       /* 谁都能来的时候；过会儿再看 */
    if (!s->rejects || pn_now(c) - s->rej_at >= MERGE_MS) {
        s->rej_at = pn_now(c); s->rejects++;
        post(c, (pn_ev_t){ .type = PN_EV_REJECTED, .u.n = s->rejects });
    }
    pn_conn_close(c, conn, "陌生手机");
}

/* ==================== 连上、断开 ==================== */

void pn_sp_up(pn_core_t *c, uint8_t conn)
{
    SP; pn_spc_t *n = &s->cn[conn];
    if (pn_conn(c, conn)->line == PN_LINE_TCP) pn_timer_start(c, &n->kick, STRANGER_MS, stranger, n);       /* USB 线是人插上的，不赶 */
}

void pn_sp_down(pn_core_t *c, uint8_t conn)
{
    SP; pn_spc_t *n = &s->cn[conn];
    pn_timer_stop(c, &n->t); pn_timer_stop(c, &n->kick);
    n->on = n->has_ltk = false;
    memset(n->ltk, 0, sizeof n->ltk);
    if (s->win_conn == conn) s->win = false;                    /* 给它一个人开的窗口跟着作废 */
}

void pn_sp_bond_clear(pn_core_t *c, uint8_t keep)
{
    SP;
    bool have = keep < PN_MAX_CONN && s->cn[keep].has_ltk;
    if (!s->n_ltk) return;
    memset(s->ltk, 0, sizeof s->ltk);
    s->n_ltk = have;
    if (have) memcpy(s->ltk[0], s->cn[keep].ltk, 16);
    save(c);
}

void pn_sp_init(pn_core_t *c)
{
    SP; const pn_port_t *p = pn_port(c); size_t n = sizeof s->ltk;
    for (uint8_t i = 0; i < PN_MAX_CONN; i++) s->cn[i].conn = i;
    if (!p->kv->get(p->ctx, KV_LTK, s->ltk, &n)) s->n_ltk = (uint8_t)PN_MIN(n / 16, 2);
}
