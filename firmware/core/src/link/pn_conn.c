/*
 * pn_conn.c —— 连接、收发帧、排队、流控。
 *
 * 收：每个通道各拆各的帧，拼好的整条交给登记的人。没加密时只收 0x02 和「读」（docs/02 §9）。
 * 发：每条连接一个控制队列，先进先出；语音和文件只在控制队列空着时放行，所以控制消息最多等路上的那几帧。
 *     平台说满了（PN_E_AGAIN）就停，等 PN_EV_LINK_ROOM 再接着来。
 * 断：先标成没连着，再告诉排着队的人、session、rpc，谁的回调里再发东西都只会得到 PN_E_LINK。
 */
#include "pn_link_i.h"
#include "pn_unframe.h"
#include <stdlib.h>
#include <string.h>

#define PN_TAG "conn"
#define IDLE_MS   10000         /* 这么久没有来往就换到省电的连接参数。没有规格出处，待样机定 */
#define RETRY_MS  100           /* 平台说忙的断开、比对结果，隔多久再说一次 */
#define FAST_MAX  8
#define READ_WAIT "{\"v\":1,\"st\":\"wait\"}"       /* 还没准备好，App 200 ms 后再读（docs/02 §1） */

enum { RX_SIGNED = 0, RX_BIND, RX_CTL, RX_N };
enum { CA_INFO = 0, CA_STATE, CA_N };

typedef struct msg { struct msg *next; pn_sent_fn sent; void *arg; uint16_t n, off, seq; uint8_t chan, flags; bool raw; uint8_t d[]; } msg_t;

typedef struct {
    pn_conn_t pub;
    uint8_t id;
    bool closing;                           /* 已经叫平台断开：路上还没到的都不要了 */
    uint8_t cmp;                            /* 比对结果还没交给平台：1 一样 2 不一样 */
    pn_unframe_t rx[RX_N];
    msg_t *q, *q_end; uint32_t qn, qbytes; bool pumping;
    char *cache[CA_N];
    int64_t last; uint8_t profile;
    pn_timer_t idle, retry;
} cn_t;

typedef struct {
    pn_core_t *c;
    cn_t cn[PN_MAX_CONN];
    struct { pn_chan_fn fn; void *st; } on[RX_N];
    struct { pn_bulk_rx_fn rx; void *rx_arg; pn_bulk_room_fn room; void *room_arg; } bulk[2];    /* 0 语音 1 文件 */
    pn_unframe_t bulk_rx;                   /* 几条连接共用：同一段声音只会走一条 */
    bool want;                              /* 有人因为满了在等 */
    pn_timer_t kick;
    const char *fast[FAST_MAX];
    pn_kvq_t kvq;
    pn_softpair_t sp;
    uint8_t out[PN_FRAME_OUTER];            /* 切帧用。太大，不放栈上 */
} conn_t;

static conn_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_conn); }
#define RADIO(c) const pn_radio_port_t *radio = pn_port(c)->radio; void *ctx = pn_port(c)->ctx
static const pn_conn_t NONE;

const pn_conn_t *pn_conn(pn_core_t *c, unsigned i) { return i < PN_MAX_CONN ? &S(c)->cn[i].pub : &NONE; }
pn_kvq_t *pn_conn_kvq(pn_core_t *c) { return &S(c)->kvq; }
pn_softpair_t *pn_conn_sp(pn_core_t *c) { return &S(c)->sp; }
static bool soft(const cn_t *n) { return n->pub.line == PN_LINE_TCP || n->pub.line == PN_LINE_USB; }

/* ==================== JSON ==================== */

cJSON *pn_json_in(const char *t, size_t n)
{
    if (!pn_utf8_valid(t, n)) return NULL;
    int deep = 0; bool str = false;
    for (size_t i = 0; i < n; i++) {
        char k = t[i];
        if (!k) return NULL;
        if (str) { if (k == '\\') i++; else if (k == '"') str = false; }
        else if (k == '"') str = true;
        else if (k == '{' || k == '[') { if (++deep > PN_JSON_DEPTH) return NULL; }
        else if (k == '}' || k == ']') deep--;
    }
    const char *end = NULL;
    cJSON *o = cJSON_ParseWithLengthOpts(t, n, &end, false);
    for (; o && end < t + n; end++) if (!strchr(" \t\r\n", *end)) { cJSON_Delete(o); o = NULL; }
    return o;
}

/* ==================== 连接参数 ==================== */

static void retune(pn_core_t *c, conn_t *s, cn_t *n)
{
    if (!n->pub.up || n->pub.line != PN_LINE_BLE) return;
    bool fast = false;
    for (int i = 0; i < FAST_MAX; i++) fast |= s->fast[i] != NULL;
    int64_t quiet = pn_now(c) - n->last;
    pn_profile_t p = fast && pn_sess_conn(c) == n->id ? PN_PROFILE_BULK : quiet < IDLE_MS ? PN_PROFILE_NORMAL : PN_PROFILE_IDLE;
    if (p == n->profile) return;
    RADIO(c);
    n->profile = p;
    if (radio->profile(ctx, n->id, p) == PN_E_AGAIN) n->profile = 0xFF;            /* 下一次有来往时再说一遍 */
}

static void idle_up(pn_core_t *c, void *arg)
{
    cn_t *n = arg; int64_t quiet = pn_now(c) - n->last;
    if (quiet < IDLE_MS) { pn_timer_start(c, &n->idle, (uint32_t)(IDLE_MS - quiet), idle_up, n); return; }
    retune(c, S(c), n);
}

static void active(pn_core_t *c, conn_t *s, cn_t *n)
{
    if (n->pub.line != PN_LINE_BLE) return;
    n->last = pn_now(c);
    retune(c, s, n);
    if (!n->idle.on) pn_timer_start(c, &n->idle, IDLE_MS, idle_up, n);              /* 一直有来往就不重排，到点再看 */
}

void pn_link_fast(pn_core_t *c, const char *who, bool on)
{
    conn_t *s = S(c); int at = -1, hole = -1;
    for (int i = FAST_MAX - 1; i >= 0; i--) { if (!s->fast[i]) hole = i; else if (!strcmp(s->fast[i], who)) at = i; }
    if (on == (at >= 0)) return;
    if (on && hole < 0) { PN_LOGW(c, "要快档的人太多，没记下 %s", who); return; }
    if (on) s->fast[hole] = who; else s->fast[at] = NULL;
    for (int i = 0; i < PN_MAX_CONN; i++) retune(c, s, &s->cn[i]);
}

/* ==================== 发 ==================== */

static int put(pn_core_t *c, cn_t *n, uint8_t chan, const uint8_t *d, size_t k)
{
    if (n->id == PN_CONN_LAN) return pn_lan_tx(c, chan, d, k);
    RADIO(c);
    return radio->send(ctx, n->id, chan, d, k);
}

static void pop(pn_core_t *c, cn_t *n, int err)
{
    msg_t *m = n->q;
    n->q = m->next; n->qn--; n->qbytes -= m->n;
    if (!n->q) n->q_end = NULL;
    if (m->sent) m->sent(c, m->arg, err);
    pn_del(c, m);
}

static void kick_bulk(pn_core_t *c, void *arg) { if (S(c)->want) pn_conn_room(c); }

static void pump(pn_core_t *c, conn_t *s, cn_t *n)
{
    if (n->pumping || !n->q) return;                            /* 前一半：sent 回调里又排了一条，外面这一圈会接着发 */
    n->pumping = true;
    while (n->q && n->pub.up) {
        msg_t *m = n->q; uint16_t next = m->n; int r;
        if (m->raw) r = put(c, n, m->chan, m->d, m->n);
        else {
            size_t k = pn_frame_cut(s->out, n->pub.max, PN_MAGIC_CTL, m->flags, 0, m->seq, m->d, m->n, m->off, &next);
            r = put(c, n, m->chan, s->out, k);
        }
        if (r == PN_E_AGAIN || r == PN_E_LINK) break;            /* 断了的话马上会有 LINK_DOWN，在那里一起收 */
        if (r) { PN_LOGE(c, "连接 %u 发不出去：%s", n->id, pn_err_name(r)); pop(c, n, r); continue; }
        active(c, s, n);
        m->off = next;
        if (next == m->n) pop(c, n, PN_OK);
    }
    n->pumping = false;
    /* 大数据刚才是被控制消息挡住的，线路自己没满，不会再来 ROOM。放到外面叫：这里可能正在某个模块的函数里 */
    if (!n->q && s->want && !s->kick.on) pn_timer_start(c, &s->kick, 0, kick_bulk, NULL);
}

static int queue(pn_core_t *c, uint8_t conn, uint8_t chan, uint8_t flags, uint16_t seq, bool raw, const char *txt, size_t k, pn_sent_fn sent, void *arg)
{
    conn_t *s = S(c);
    if (conn >= PN_MAX_CONN || !s->cn[conn].pub.up || s->cn[conn].closing) return PN_E_LINK;
    cn_t *n = &s->cn[conn];
    if (!k || k > PN_LIM_CTL_MAX) return PN_E_TOOBIG;
    if (n->qn >= PN_TX_MSGS || n->qbytes + k > PN_TX_BYTES) {
        PN_LOGW(c, "连接 %u 排着 %u 条 %u 字节，这条不收", conn, (unsigned)n->qn, (unsigned)n->qbytes);
        return PN_E_AGAIN;
    }
    msg_t *m = pn_new(c, sizeof *m + k);
    if (!m) return PN_E_NOMEM;
    m->sent = sent; m->arg = arg; m->n = (uint16_t)k; m->seq = seq; m->chan = chan; m->flags = flags; m->raw = raw;
    memcpy(m->d, txt, k);
    if (n->q_end) n->q_end->next = m; else n->q = m;
    n->q_end = m; n->qn++; n->qbytes += (uint32_t)k;
    pump(c, s, n);
    return PN_OK;
}

int pn_conn_send(pn_core_t *c, uint8_t conn, uint8_t chan, uint8_t flags, uint16_t seq, const char *txt, size_t k, pn_sent_fn sent, void *arg)
{
    return queue(c, conn, chan, flags, seq, false, txt, k, sent, arg);
}

int pn_conn_send_raw(pn_core_t *c, uint8_t conn, uint8_t chan, const char *txt)
{
    size_t k = strlen(txt);
    if (k > pn_conn(c, conn)->max) return PN_E_TOOBIG;
    return queue(c, conn, chan, 0, 0, true, txt, k, NULL, NULL);
}

int pn_conn_cache(pn_core_t *c, uint8_t conn, uint8_t chan, const char *txt)
{
    conn_t *s = S(c); size_t k = strlen(txt);
    if (conn >= PN_MAX_CONN || !s->cn[conn].pub.up) return PN_E_LINK;
    if (k >= 512) { PN_LOGE(c, "通道 %02x 的读取内容有 %u 字节，装不下", chan, (unsigned)k); return PN_E_TOOBIG; }   /* 蓝牙属性值最长 512 */
    cn_t *n = &s->cn[conn];
    if (!soft(n)) { RADIO(c); return radio->cache(ctx, conn, chan, txt, k); }
    char **p = &n->cache[chan == PN_CH_BIND_STATE ? CA_STATE : CA_INFO], *b = pn_new(c, k + 1);
    if (!b) return PN_E_NOMEM;
    memcpy(b, txt, k);
    pn_del(c, *p); *p = b;
    return PN_OK;
}

/* ==================== 大数据 ==================== */

void pn_bulk_on(pn_core_t *c, uint8_t magic, pn_bulk_rx_fn rx, pn_bulk_room_fn room, void *arg)
{
    int i = magic == PN_MAGIC_FILE; conn_t *s = S(c);
    if (rx) { s->bulk[i].rx = rx; s->bulk[i].rx_arg = arg; }
    if (room) { s->bulk[i].room = room; s->bulk[i].room_arg = arg; }
}

int pn_bulk_send(pn_core_t *c, const uint8_t *frame, size_t k)
{
    conn_t *s = S(c); int i = pn_sess_bulk_out(c, frame);
    if (i < 0) return PN_E_LINK;
    cn_t *n = &s->cn[i];
    if (k > n->pub.max) return PN_E_TOOBIG;                      /* 刚从局域网换回蓝牙：重新问 pn_bulk_max 再切 */
    int r = n->q ? PN_E_AGAIN : put(c, n, PN_CH_BULK_TX, frame, k);
    if (r == PN_E_AGAIN) s->want = true;
    else if (!r) active(c, s, n);
    return r;
}

size_t pn_bulk_max(pn_core_t *c)
{
    int i = pn_sess_bulk_out(c, NULL);
    return i < 0 ? PN_FRAME_BLE_MIN : S(c)->cn[i].pub.max;
}

/* 语音先来：说话等不得，文件可以慢一点 */
void pn_conn_room(pn_core_t *c)
{
    conn_t *s = S(c);
    s->want = false;
    pn_timer_stop(c, &s->kick);                                  /* 这就叫了，不用再补一次 */
    for (int i = 0; i < 2; i++) if (s->bulk[i].room) s->bulk[i].room(c, s->bulk[i].room_arg);
}

void pn_conn_voice_new(pn_core_t *c, uint8_t stream) { pn_unframe_voice_new(&S(c)->bulk_rx, stream); }

/* ==================== 收 ==================== */

void pn_conn_on(pn_core_t *c, uint8_t chan, pn_chan_fn fn, void *st)
{
    int i = chan == PN_CH_SIGNED_CMD ? RX_SIGNED : chan == PN_CH_BIND_REQ ? RX_BIND : RX_CTL;
    S(c)->on[i].fn = fn; S(c)->on[i].st = st;
}

/* 坏帧多半一来就是一串，埋点只在 1、2、4、8… 次时打 */
static void bad(pn_core_t *c, cn_t *n, uint8_t chan)
{
    uint32_t k = ++n->pub.bad;
    if (k & (k - 1)) return;
    PN_LOGW(c, "连接 %u 通道 %02x 收到坏数据，累计 %u 帧", n->id, chan, (unsigned)k);
    pn_trace(c, PN_T_LINK_BAD_FRAME, false, chan, (int32_t)k);
}

static void read_req(pn_core_t *c, cn_t *n, uint8_t chan)
{
    if (chan == PN_CH_BIND_STATE && !n->pub.enc) return;
    const char *t = n->cache[chan == PN_CH_BIND_STATE ? CA_STATE : CA_INFO];
    pn_conn_send_raw(c, n->id, chan, t ? t : READ_WAIT);
}

void pn_conn_feed(pn_core_t *c, uint8_t conn, uint8_t chan, const uint8_t *d, size_t k)
{
    conn_t *s = S(c);
    if (conn >= PN_MAX_CONN || !s->cn[conn].pub.up || s->cn[conn].closing) return;
    cn_t *n = &s->cn[conn];
    active(c, s, n);
    if (soft(n)) {
        if (chan == PN_CH_LINK) { pn_sp_rx(c, conn, d, k); return; }
        if (!k && (chan == PN_CH_DEV_INFO || chan == PN_CH_BIND_STATE)) { read_req(c, n, chan); return; }
    }
    bool usb = n->pub.line == PN_LINE_USB && (chan == PN_CH_CTL_RX || chan == PN_CH_BULK_RX);       /* 产线会话不用加密，能做什么由 session 说了算 */
    if (!n->pub.enc && !usb && chan != PN_CH_SIGNED_CMD) return;
    pn_fhdr_t h; const uint8_t *b; uint16_t bn;
    if (chan == PN_CH_BULK_RX) {
        if (!pn_sess_bulk_in(c, conn)) return;
        uint32_t was = s->bulk_rx.bad; int got = pn_unframe_push(&s->bulk_rx, d, k, &h, &b, &bn);
        if (s->bulk_rx.bad != was) bad(c, n, chan);
        if (!got) return;
        int i = h.magic == PN_MAGIC_FILE;
        if (h.magic == PN_MAGIC_CTL || !s->bulk[i].rx) bad(c, n, chan);
        else s->bulk[i].rx(c, s->bulk[i].rx_arg, &h, b, bn);
        return;
    }
    int i = chan == PN_CH_SIGNED_CMD ? RX_SIGNED : chan == PN_CH_BIND_REQ ? RX_BIND : chan == PN_CH_CTL_RX ? RX_CTL : -1;
    if (i < 0) { bad(c, n, chan); return; }
    uint32_t was = n->rx[i].bad; int got = pn_unframe_push(&n->rx[i], d, k, &h, &b, &bn);
    if (n->rx[i].bad != was) bad(c, n, chan);
    if (!got) return;
    if (h.magic != PN_MAGIC_CTL) bad(c, n, chan);
    else if (s->on[i].fn) s->on[i].fn(c, s->on[i].st, conn, &h, (const char *)b, bn);
}

/* ==================== 连上、断开 ==================== */

static void down(pn_core_t *c, conn_t *s, cn_t *n)
{
    if (!n->pub.up) return;
    uint32_t gen = n->pub.gen;
    n->pub = (pn_conn_t){ .gen = gen };
    n->closing = false; n->cmp = 0;
    pn_timer_stop(c, &n->idle); pn_timer_stop(c, &n->retry);
    while (n->q) pop(c, n, PN_E_LINK);
    for (int i = 0; i < RX_N; i++) pn_unframe_reset(&n->rx[i]);
    for (int i = 0; i < CA_N; i++) { pn_del(c, n->cache[i]); n->cache[i] = NULL; }
    bool any = false;
    for (int i = 0; i < PN_MAX_CONN; i++) any |= s->cn[i].pub.up;
    if (!any) pn_unframe_reset(&s->bulk_rx);
    pn_sp_down(c, n->id);
    pn_sess_gone(c, n->id);
    pn_rpc_forget(c, n->id, 0);
    if (s->want && !s->kick.on) pn_timer_start(c, &s->kick, 0, kick_bulk, NULL);    /* 等的那条没了：让等的人知道，换条路或者作罢 */
}

static void up(pn_core_t *c, conn_t *s, uint8_t i, uint8_t line, uint16_t mtu)
{
    cn_t *n = &s->cn[i];
    down(c, s, n);                                               /* 平台漏报了断开：当作断过一次 */
    uint16_t def = line == PN_LINE_BLE ? PN_FRAME_BLE_MIN : PN_FRAME_OUTER;
    n->pub = (pn_conn_t){ .up = true, .line = line, .gen = n->pub.gen + 1, .max = mtu ? PN_CLAMP(mtu, PN_FRAME_BLE_MIN, PN_FRAME_OUTER) : def };
    n->profile = 0xFF;
    pn_rpc_forget(c, i, 0);
    if (soft(n)) pn_sp_up(c, i);
    active(c, s, n);
}

void pn_conn_lan(pn_core_t *c, bool on)
{
    conn_t *s = S(c); cn_t *n = &s->cn[PN_CONN_LAN];
    if (on) { up(c, s, PN_CONN_LAN, PN_LINE_LAN, PN_FRAME_LAN); n->pub.enc = true; }
    else if (n->pub.up) down(c, s, n);
    else return;
    if (!s->kick.on) { s->want = true; pn_timer_start(c, &s->kick, 0, kick_bulk, NULL); }      /* 路换了 */
}

static void gone(pn_core_t *c, const cn_t *n)
{
    pn_ev_t e = { .type = PN_EV_LINK_DOWN, .u.link = { .conn = n->id, .line = n->pub.line } };
    if (pn_core_post(c, &e)) PN_LOGE(c, "事件队列满了");
}

static void retry(pn_core_t *c, void *arg)
{
    cn_t *n = arg; RADIO(c);
    if (!n->pub.up) return;
    if (n->closing) {
        int r = radio->close(ctx, n->id);
        if (r == PN_E_AGAIN) pn_timer_start(c, &n->retry, RETRY_MS, retry, n);
        else if (r) gone(c, n);                                  /* 平台说没有这条连接：当它已经断了，不然这个位子会一直占着 */
        return;
    }
    if (n->cmp) {
        if (radio->numcmp(ctx, n->id, n->cmp == 1) == PN_E_AGAIN) pn_timer_start(c, &n->retry, RETRY_MS, retry, n);
        else n->cmp = 0;
    }
}

void pn_conn_close(pn_core_t *c, uint8_t conn, const char *why)
{
    conn_t *s = S(c);
    if (conn == PN_CONN_LAN) { pn_lan_shut(c, why); return; }
    if (conn >= PN_MAX_CONN || !s->cn[conn].pub.up || s->cn[conn].closing) return;
    PN_LOGI(c, "断开连接 %u：%s", conn, why);
    s->cn[conn].closing = true;
    retry(c, &s->cn[conn]);
}

void pn_conn_close_all(pn_core_t *c, const char *why) { for (uint8_t i = 0; i < PN_MAX_CONN; i++) pn_conn_close(c, i, why); }

void pn_link_kick(pn_core_t *c, const char *why)
{
    int i = pn_sess_conn(c);
    if (i >= 0) pn_conn_close(c, (uint8_t)i, why);
}

/* ==================== 加密和配对 ==================== */

void pn_conn_enc(pn_core_t *c, uint8_t conn, bool bonded)
{
    cn_t *n = &S(c)->cn[conn];
    n->pub.enc = true; n->pub.bonded = bonded;
}

void pn_conn_numcmp(pn_core_t *c, uint8_t conn, bool ok)
{
    conn_t *s = S(c);
    if (conn >= PN_MAX_CONN || !s->cn[conn].pub.up) return;
    cn_t *n = &s->cn[conn];
    if (soft(n)) { pn_sp_numcmp(c, conn, ok); return; }
    n->cmp = ok ? 1 : 2;
    retry(c, n);
}

void pn_conn_pair_window(pn_core_t *c, bool on, uint8_t conn, uint16_t sec)
{
    pn_softpair_t *p = &S(c)->sp; RADIO(c);
    p->win = on; p->win_conn = conn; p->win_end = pn_now(c) + sec * 1000LL;
    if (conn == 0xFF || pn_conn(c, conn)->line == PN_LINE_BLE) radio->pair_window(ctx, on, conn, sec);
}

void pn_conn_bond_clear(pn_core_t *c, uint8_t keep)
{
    RADIO(c);
    bool ble = keep != 0xFF && pn_conn(c, keep)->up && pn_conn(c, keep)->line == PN_LINE_BLE;
    radio->bond_clear(ctx, ble ? keep : 0xFF);
    pn_sp_bond_clear(c, keep);
}

void pn_conn_usb_ok(pn_core_t *c, bool ok)
{
    S(c)->sp.usb_ok = ok;
    if (!ok) pn_sess_usb(c, false);
}

/* ==================== 模块 ==================== */

static int init(pn_core_t *c, void *st)
{
    conn_t *s = st;                                              /* 别的模块可能已经登记过收方，不许整个清零 */
    s->c = c;
    for (uint8_t i = 0; i < PN_MAX_CONN; i++) {
        s->cn[i].id = i;
        for (int k = 0; k < RX_N; k++) { s->cn[i].rx[k].port = pn_port(c); s->cn[i].rx[k].ctl_max = k == RX_CTL ? PN_LIM_CTL_MAX : PN_BIND_MSG_MAX; }
    }
    s->bulk_rx.port = pn_port(c); s->bulk_rx.voice_max = PN_VOICE_PKT_MAX;
    pn_sp_init(c);
    return PN_OK;
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    conn_t *s = st; uint8_t i = ev->u.link.conn;
    bool mine = i < PN_MAX_CONN && i != PN_CONN_LAN;            /* 局域网那条由 lan 说了算 */
    switch (ev->type) {
    case PN_EV_LINK_UP: if (mine) up(c, s, i, i == PN_CONN_USB ? PN_LINE_USB : ev->u.link.line, ev->u.link.mtu); break;
    case PN_EV_LINK_DOWN: if (mine) down(c, s, &s->cn[i]); break;
    case PN_EV_LINK_MTU: if (mine && s->cn[i].pub.up) { s->cn[i].pub.max = PN_CLAMP(ev->u.link.mtu, PN_FRAME_BLE_MIN, PN_FRAME_OUTER); } break;
    case PN_EV_LINK_ENC:
        if (!mine || !s->cn[i].pub.up || soft(&s->cn[i])) break;
        s->cn[i].pub.enc = ev->u.link.encrypted && ev->u.link.authenticated; s->cn[i].pub.bonded = ev->u.link.bonded;
        /* 加密了但没比对过数字（对方没有屏幕键盘）：谁都能冒充，断开。配对记录由 C6 自己删（docs/02 §5.5） */
        if (ev->u.link.encrypted && !ev->u.link.authenticated) pn_conn_close(c, i, "没比对过数字");
        break;
    case PN_EV_LINK_ROOM:
        if (i >= PN_MAX_CONN) break;
        if (i == PN_CONN_LAN ? !pn_lan_up(c) : !s->cn[i].pub.up) break;
        pump(c, s, &s->cn[i]);
        if (s->want && !s->cn[i].q) pn_conn_room(c);
        break;
    case PN_EV_RX:
        i = ev->u.rx.conn;
        if (i == PN_CONN_LAN) break;
        if (i == PN_CONN_USB && !s->cn[i].pub.up) {             /* 串口没有「连上」这回事，平台也许没报：补一个，让大家都看到 */
            pn_ev_t e = { .type = PN_EV_LINK_UP, .u.link = { .conn = PN_CONN_USB, .line = PN_LINE_USB } };
            pn_core_post(c, &e);
            e = *ev; e.u.rx.data = malloc(ev->u.rx.len + 1u);   /* 事件带的内存由核心 free，所以用 malloc */
            if (!e.u.rx.data) break;
            if (ev->u.rx.len) memcpy(e.u.rx.data, ev->u.rx.data, ev->u.rx.len);
            if (pn_core_post(c, &e)) free(e.u.rx.data);
            break;
        }
        pn_conn_feed(c, i, ev->u.rx.chan, ev->u.rx.data, ev->u.rx.len);
        break;
    case PN_EV_USB: if (!ev->u.n && s->cn[PN_CONN_USB].pub.up) gone(c, &s->cn[PN_CONN_USB]); break;        /* 线拔了 */
    default: break;
    }
}

const pn_module_t pn_mod_conn = { .name = "conn", .state_size = sizeof(conn_t), .init = init, .on_ev = on_ev };
