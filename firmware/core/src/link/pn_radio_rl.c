/* pn_radio_rl.c —— 见 pn_radio_rl.h */
#include "pn_radio_rl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N_PEND    24
#define PEND_MIN  10      /* 待投队列至少空这么多才动手：一次最多生出 5 个事件，紧接着平台说掉线还要 3 个 */

enum { ST_DOWN, ST_HELLO, ST_UP };

/* 要让 C6 保持的状态，一位一样。先后就是补发的先后：
 * 先清配对、换地址；对好时才能下闹钟；读取内容放好了才开广播，不然手机一连上就读到空的 */
enum {
    W_BOND, W_ROTATE, W_TIME,
    W_ALARM,
    W_CACHE = W_ALARM + 4,            /* 3 份 × 2 种：任意连接、连接 0、连接 1 */
    W_BATT  = W_CACHE + 6,
    W_ANCS, W_PAIR, W_ADV, W_COUNT
};
#define BIT(i)          (1u << (i))
#define EPOCH_MAX_MS    4102444800000LL   /* 2100 年。再往后的只能是坏数据 */
#define CACHE_SLOT(c)   ((c) == PN_RL_CONN_ANY ? 0 : (c) + 1)

typedef struct {
    bool     up, want;                /* want：核心等着格子，空出来要说一声 */
    uint16_t mtu, inflight;
    int64_t  credit_at;               /* 上一次有进展的时刻 */
} conn_t;

struct pn_radio_rl {
    pn_radio_rl_cfg_t cfg;
    uint8_t  st;
    bool     hold, asleep, told_lost, xtal;
    uint16_t seq, rx_seq;

    pn_rl_hello_t hello;
    uint16_t hello_seq;
    uint8_t  hello_n, probe_n;
    int64_t  hello_at, rx_at, probe_at;

    conn_t   c[PN_RL_CONN_MAX];

    uint32_t known, dirty;            /* known：核心下过的状态，C6 重启后全部重发；dirty：还没送到 C6 的 */
    uint8_t  bond_keep, time_src, batt, ancs;
    int64_t  alarm[4];
    struct { uint16_t n; uint8_t d[PN_RRL_FRAME_MAX]; } cache[6];
    pn_rl_pair_window_t pair;
    pn_rl_adv_t adv;
    int64_t  pair_end, adv_end;       /* 0 = 不限 */

    uint32_t rej_base;
    uint16_t rej_last;

    pn_ev_t  pend[N_PEND];            /* 核心队列满时先留在这里，先后不变 */
    uint8_t  pend_head, pend_n;

    pn_radio_rl_info_t inf;
    uint8_t  out[PN_RL_MAX];
};

static void lock(pn_radio_rl_t *r)   { if (r->cfg.lock) r->cfg.lock(r->cfg.u); }
static void unlock(pn_radio_rl_t *r) { if (r->cfg.unlock) r->cfg.unlock(r->cfg.u); }
#define LOCKED(expr) do { lock(r); const int rc_ = (expr); unlock(r); return rc_; } while (0)

static int64_t now(pn_radio_rl_t *r) { return r->cfg.now_ms(r->cfg.u); }

static void say(pn_radio_rl_t *r, pn_log_lv_t lv, const char *msg) { if (r->cfg.log) r->cfg.log(r->cfg.u, lv, msg); }

/* ---------- 往核心 ---------- */

static void ev_drop(pn_ev_t *ev)
{
    if (ev->type == PN_EV_RX) free(ev->u.rx.data);
    else if (ev->type == PN_EV_ANCS_ATTR) free(ev->u.attr.data);
}

static bool pend_flush(pn_radio_rl_t *r)
{
    while (r->pend_n) {
        pn_ev_t *ev = &r->pend[r->pend_head];
        const int rc = r->cfg.post(r->cfg.u, ev);
        if (rc == PN_E_AGAIN) return false;
        if (rc) ev_drop(ev);
        r->pend_head = (uint8_t)((r->pend_head + 1) % N_PEND);
        r->pend_n--;
    }
    return true;
}

static bool pend_ok(pn_radio_rl_t *r) { return pend_flush(r) || N_PEND - r->pend_n >= PEND_MIN; }

static void post(pn_radio_rl_t *r, pn_ev_t ev)
{
    ev.t_ms = now(r);
    const int rc = r->pend_n ? PN_E_AGAIN : r->cfg.post(r->cfg.u, &ev);
    if (rc == PN_E_AGAIN && r->pend_n < N_PEND) r->pend[(r->pend_head + r->pend_n++) % N_PEND] = ev;
    else if (rc) ev_drop(&ev);
}

static void post_n(pn_radio_rl_t *r, pn_ev_type_t type, int32_t n) { post(r, (pn_ev_t){ .type = type, .u.n = n }); }

static void *clone(pn_radio_rl_t *r, const void *p, size_t n)
{
    void *d = r->cfg.alloc ? r->cfg.alloc(n) : malloc(n);
    if (d) memcpy(d, p, n);
    return d;
}

/* ---------- 往 C6 ---------- */

static int emit2(pn_radio_rl_t *r, uint8_t type, const void *a, size_t na, const void *b, size_t nb)
{
    const uint16_t seq = r->seq == 0xFFFF ? 1 : r->seq + 1;
    const size_t n = pn_rl_pack(r->out, sizeof(r->out), type, seq, 0, a, na, b, nb);
    if (!n) return PN_E_ARG;
    const int rc = r->cfg.tx(r->cfg.u, r->out, n);
    if (rc) return rc;                /* 没放进去就不占编号，C6 那边看不到跳号 */
    r->seq = seq;
    r->inf.tx++;
    return PN_OK;
}

static int emit(pn_radio_rl_t *r, uint8_t type, const void *a, size_t na) { return emit2(r, type, a, na, NULL, 0); }

static int64_t deadline(pn_radio_rl_t *r, uint16_t seconds) { return seconds ? now(r) + seconds * 1000LL : 0; }

/* 到期时刻还剩几秒：0 = 不限，−1 = 已经过了 */
static int left(pn_radio_rl_t *r, int64_t end)
{
    const int64_t ms = end - now(r);
    return !end ? 0 : ms > 0 ? (int)((ms + 999) / 1000) : -1;
}

static int emit_want(pn_radio_rl_t *r, int i)
{
    switch (i) {
    case W_BOND:   return emit(r, PN_RL_C_BOND_CLEAR, &r->bond_keep, 1);
    case W_ROTATE: return emit(r, PN_RL_C_ADDR_ROTATE, NULL, 0);
    case W_BATT:   return emit(r, PN_RL_C_BATT, &r->batt, 1);
    case W_ANCS:   return emit(r, PN_RL_C_ANCS_ENABLE, &r->ancs, 1);
    case W_TIME: {
        bool ok = false;
        const pn_rl_time_t m = { r->cfg.epoch_ms(r->cfg.u, &ok), 1, r->time_src };
        return ok ? emit(r, PN_RL_C_TIME_SET, &m, sizeof(m)) : PN_OK;
    }
    case W_PAIR:
    case W_ADV: {
        const int s = left(r, i == W_PAIR ? r->pair_end : r->adv_end);
        if (s < 0) return PN_OK;
        if (i == W_PAIR) {
            r->pair.seconds = (uint16_t)s;
            return emit(r, PN_RL_C_PAIR_WINDOW, &r->pair, sizeof(r->pair));
        }
        r->adv.seconds = (uint16_t)s;
        return emit(r, PN_RL_C_ADV, &r->adv, sizeof(r->adv));
    }
    default: break;
    }
    if (i < W_CACHE) {
        const pn_rl_alarm_t m = { (uint8_t)(i - W_ALARM), r->alarm[i - W_ALARM] };
        return emit(r, PN_RL_C_ALARM_SET, &m, sizeof(m));
    }
    const int k = i - W_CACHE;
    const pn_rl_data_t m = { k < 2 ? PN_RL_CONN_ANY : (uint8_t)(k / 2 - 1), k % 2 ? PN_CH_BIND_STATE : PN_CH_DEV_INFO };
    return emit2(r, PN_RL_C_CACHE, &m, sizeof(m), r->cache[k].d, r->cache[k].n);
}

/* 把欠 C6 的状态补发出去。true = 不欠了 */
static bool flush(pn_radio_rl_t *r)
{
    for (int i = 0; i < W_COUNT && r->dirty; i++) {
        if (!(r->dirty & BIT(i))) continue;
        if (emit_want(r, i) == PN_E_AGAIN) return false;
        r->dirty &= ~BIT(i);
    }
    return true;
}

static int want(pn_radio_rl_t *r, int i)
{
    r->dirty |= BIT(i);
    if (r->st == ST_UP) flush(r);     /* 没发完的 tick 接着发 */
    return PN_OK;
}

static int keep(pn_radio_rl_t *r, int i) { r->known |= BIT(i); return want(r, i); }

/* 只管这一次的命令。前面还有欠着的状态就先等等，别让它插队 */
static int shot(pn_radio_rl_t *r, uint8_t type, const void *a, size_t na)
{
    if (r->st != ST_UP) return PN_E_LINK;
    return flush(r) ? emit(r, type, a, na) : PN_E_AGAIN;
}

/* ---------- 连接和格数 ---------- */

static conn_t *conn_up(pn_radio_rl_t *r, uint8_t i) { return i < PN_RL_CONN_MAX && r->c[i].up ? &r->c[i] : NULL; }

static int conn_free(const pn_radio_rl_t *r, const conn_t *c) { return r->inf.credits > c->inflight ? r->inf.credits - c->inflight : 0; }

/* 等着格子的连接，攒够四分之一再叫核心：一格叫一次的话，核心被叫醒的次数和帧数一样多 */
static void rooms(pn_radio_rl_t *r)
{
    for (uint8_t i = 0; i < PN_RL_CONN_MAX; i++) {
        conn_t *c = &r->c[i];
        if (!c->up || !c->want || (c->inflight && conn_free(r, c) * 4 < r->inf.credits)) continue;
        c->want = false;
        post(r, (pn_ev_t){ .type = PN_EV_LINK_ROOM, .u.link = { .conn = i, .line = PN_LINE_BLE } });
    }
}

static void conn_down(pn_radio_rl_t *r, uint8_t i, int reason)
{
    if (!r->c[i].up) return;
    memset(&r->c[i], 0, sizeof(r->c[i]));
    uint32_t gone = 3u << (W_CACHE + 2 * CACHE_SLOT(i));
    if (r->pair.conn == i) gone |= BIT(W_PAIR);
    if (r->bond_keep == i) gone |= BIT(W_BOND);
    r->known &= ~gone;
    r->dirty &= ~gone;
    post(r, (pn_ev_t){ .type = PN_EV_LINK_DOWN, .u.link = { .conn = i, .line = PN_LINE_BLE, .reason = (int16_t)reason } });
}

static void conns_down(pn_radio_rl_t *r) { for (uint8_t i = 0; i < PN_RL_CONN_MAX; i++) conn_down(r, i, 0); }

static uint16_t frame_max(uint16_t mtu)
{
    const int n = (mtu < 23 ? 23 : mtu) - 3;                /* 23 = ATT 默认 MTU；3 = 通知的头 */
    return (uint16_t)(n < PN_RRL_FRAME_MAX ? n : PN_RRL_FRAME_MAX);
}

/* ---------- 握手、失联 ---------- */

static void hello(pn_radio_rl_t *r)
{
    if (emit(r, PN_RL_C_HELLO, &r->hello, sizeof(r->hello))) return;   /* 发送队列满，下一拍再来 */
    r->hello_seq = r->seq;
    r->hello_at = now(r);
    r->hello_n++;
}

static void hello_start(pn_radio_rl_t *r)
{
    conns_down(r);
    r->st = ST_HELLO;
    r->hello_n = 0;
    r->asleep = false;
    hello(r);
}

/* 丢的是哪条不知道：漏掉的可能是「断线」，只有从头对一遍才不会留下一条假连接 */
static void resync(pn_radio_rl_t *r) { if (r->st == ST_UP) hello_start(r); }

static void go_down(pn_radio_rl_t *r)
{
    conns_down(r);
    r->st = ST_DOWN;
    if (r->told_lost) return;
    r->told_lost = true;
    post_n(r, PN_EV_RADIO_LOST, r->rx_at ? (int32_t)(now(r) - r->rx_at) : 0);
}

static void lose(pn_radio_rl_t *r)
{
    say(r, PN_LOG_E, "C6 没回应，重建链路");
    r->inf.lost++;
    go_down(r);
    r->cfg.dead(r->cfg.u);
}

/* C6 有准时钟，平时跟它走。两种情况反过来：本机时间刚改好、还没送过去；C6 的晶振没起振 */
static void clock_in(pn_radio_rl_t *r, int64_t epoch, bool valid)
{
    if (r->dirty & BIT(W_TIME)) return;
    bool ok = false;
    const int64_t mine = r->cfg.epoch_ms(r->cfg.u, &ok);
    valid = valid && epoch >= PN_EPOCH_MIN * 1000 && epoch < EPOCH_MAX_MS;
    if (valid && ok && llabs(epoch - mine) <= PN_RRL_SLACK_MS) return;
    if (valid && (r->xtal || !ok)) {
        r->cfg.epoch_set(r->cfg.u, epoch);
        post_n(r, PN_EV_TIME, 0);
    } else if (ok) {
        want(r, W_TIME);
    }
}

static void on_boot(pn_radio_rl_t *r, const pn_rl_hdr_t *h, const pn_rl_boot_t *m)
{
    if (r->st == ST_DOWN) return;
    r->inf.boots++;
    if (h->re == 0) {                                        /* C6 刚启动：以前说过的它全忘了 */
        if (r->st == ST_UP) { r->inf.c6_resets++; say(r, PN_LOG_W, "C6 重启了"); }
        hello_start(r);
        return;
    }
    if (r->st != ST_HELLO || h->re != r->hello_seq) return;  /* 回的是更早的那条；最后一条的回应在后面 */

    r->st = ST_UP;
    r->told_lost = false;
    r->probe_n = 0;
    r->xtal = m->rtc_xtal32k;
    r->inf.credits = m->credits;
    memcpy(r->inf.addr, m->addr, sizeof(r->inf.addr));
    memcpy(r->inf.fw, m->fw, sizeof(r->inf.fw) - 1);
    pn_ev_t ev = { .type = PN_EV_RADIO_BOOT, .u.radio = {
        .xtal32k = m->rtc_xtal32k, .time_valid = m->time_valid, .bonds = m->bonds, .reset_reason = m->reset_reason } };
    memcpy(ev.u.radio.fw, r->inf.fw, sizeof(ev.u.radio.fw));
    post(r, ev);
    clock_in(r, m->epoch_ms, m->time_valid);
    r->dirty |= r->known;
    flush(r);
}

/* ---------- 收 ---------- */

static bool tlvs_ok(const uint8_t *p, size_t n, unsigned cnt)
{
    while (cnt--) {
        if (n < 3) return false;
        const size_t l = 3u + p[1] + ((size_t)p[2] << 8);
        if (n < l) return false;
        p += l;
        n -= l;
    }
    return n == 0;
}

/* 返回 PN_E_AGAIN 时什么都没动过；PN_E_ARG = 内容不对；PN_E_NOTFOUND = 没听说过的连接 */
static int handle(pn_radio_rl_t *r, const pn_rl_hdr_t *h, const uint8_t *b)
{
    union {
        pn_rl_boot_t boot; pn_rl_conn_t conn; pn_rl_disc_t disc; pn_rl_mtu_t mtu; pn_rl_enc_t enc; pn_rl_numcmp_t num;
        pn_rl_sub_t sub; pn_rl_data_t data; pn_rl_credit_t credit; pn_rl_reject_t rej; pn_rl_pair_end_t pair; pn_rl_time_t time;
        pn_rl_ancs_notif_t notif; pn_rl_ancs_attr_t attr; pn_rl_ancs_result_t res; pn_rl_stats_t stats; pn_rl_diag_rsp_t diag;
    } m;                                                     /* b 不一定对齐 */
    const size_t fixed = (size_t)pn_rl_min_len(h->type);
    const uint8_t *more = b + fixed;
    const size_t n = h->len - fixed;
    memcpy(&m, b, fixed);

    if (h->type == PN_RL_E_BOOT) { on_boot(r, h, &m.boot); return PN_OK; }
    if (h->type == PN_RL_E_LOG) {
        char s[160];
        snprintf(s, sizeof(s), "C6：%.*s", (int)n, (const char *)more);
        say(r, b[0] < PN_LOG_D ? (pn_log_lv_t)b[0] : PN_LOG_D, s);
        return PN_OK;
    }
    if (r->st != ST_UP) return PN_OK;                        /* 没对上话之前的都是旧账，对上话后 C6 会重报 */

    conn_t *c = NULL;
    switch (h->type) {                                       /* 这几种第一个字节都是连接编号，而且必须是连着的 */
    case PN_RL_E_DISC: case PN_RL_E_MTU: case PN_RL_E_ENC: case PN_RL_E_NUMCMP:
    case PN_RL_E_SUB: case PN_RL_E_RX: case PN_RL_E_CREDIT:
        if (!(c = conn_up(r, b[0]))) return PN_E_NOTFOUND;
        break;
    default: break;
    }

    switch (h->type) {
    case PN_RL_E_CONN:
        if (m.conn.conn >= PN_RL_CONN_MAX) return PN_E_NOTFOUND;
        conn_down(r, m.conn.conn, 0);                        /* 没断就又连上，是中间那条断线丢了 */
        c = &r->c[m.conn.conn];
        c->up = true;
        c->mtu = frame_max(m.conn.mtu);
        post(r, (pn_ev_t){ .type = PN_EV_LINK_UP, .u.link = {
            .conn = m.conn.conn, .line = PN_LINE_BLE, .mtu = c->mtu, .bonded = m.conn.bonded } });
        break;
    case PN_RL_E_DISC:
        conn_down(r, m.disc.conn, m.disc.reason);
        break;
    case PN_RL_E_MTU:
        c->mtu = frame_max(m.mtu.mtu);
        post(r, (pn_ev_t){ .type = PN_EV_LINK_MTU, .u.link = { .conn = m.mtu.conn, .line = PN_LINE_BLE, .mtu = c->mtu } });
        break;
    case PN_RL_E_ENC:
        post(r, (pn_ev_t){ .type = PN_EV_LINK_ENC, .u.link = { .conn = m.enc.conn, .line = PN_LINE_BLE, .mtu = c->mtu,
            .encrypted = m.enc.ok, .authenticated = m.enc.authenticated, .bonded = m.enc.bonded, .reason = m.enc.status } });
        break;
    case PN_RL_E_NUMCMP:
        post(r, (pn_ev_t){ .type = PN_EV_NUMCMP, .u.numcmp = { m.num.conn, m.num.code } });
        break;
    case PN_RL_E_SUB:
        post(r, (pn_ev_t){ .type = PN_EV_LINK_SUB, .u.link = { .conn = m.sub.conn, .line = PN_LINE_BLE, .chan = m.sub.chan, .on = m.sub.on } });
        break;
    case PN_RL_E_RX: {
        if (!n) return PN_E_ARG;
        uint8_t *d = clone(r, more, n);
        if (!d) return PN_E_AGAIN;
        post(r, (pn_ev_t){ .type = PN_EV_RX, .u.rx = { m.data.conn, m.data.chan, (uint16_t)n, d } });
        break;
    }
    case PN_RL_E_CREDIT:
        c->inflight = c->inflight > m.credit.n ? c->inflight - m.credit.n : 0;
        c->credit_at = now(r);
        r->inf.tx_dropped += m.credit.dropped;
        rooms(r);
        break;
    case PN_RL_E_REJECT:
        if (m.rej.n < r->rej_last) r->rej_base += r->rej_last;   /* C6 重启后从头数 */
        r->rej_last = m.rej.n;
        post_n(r, PN_EV_REJECTED, (int32_t)(r->rej_base + m.rej.n));
        break;
    case PN_RL_E_PAIR_END:
        post(r, (pn_ev_t){ .type = PN_EV_PAIR_END, .u.link = { .conn = m.pair.conn, .line = PN_LINE_BLE, .reason = m.pair.status } });
        break;
    case PN_RL_E_NFC_FD: post_n(r, PN_EV_NFC_FIELD, b[0]); break;
    case PN_RL_E_TIME:   clock_in(r, m.time.epoch_ms, m.time.valid); break;
    case PN_RL_E_ALARM:
        if (b[0] >= PN_ARRAY_LEN(r->alarm)) return PN_E_ARG;
        r->known &= ~BIT(W_ALARM + b[0]);
        post_n(r, PN_EV_ALARM, b[0]);
        break;
    case PN_RL_E_ANCS_STATE: post_n(r, PN_EV_ANCS_STATE, b[0]); break;
    case PN_RL_E_ANCS_NOTIF:
        post(r, (pn_ev_t){ .type = PN_EV_ANCS_NOTIF, .u.ancs = { m.notif.event, m.notif.flags, m.notif.category, m.notif.count, m.notif.uid } });
        break;
    case PN_RL_E_ANCS_ATTR: {
        if (!tlvs_ok(more, n, m.attr.n)) return PN_E_ARG;
        uint8_t *d = n ? clone(r, more, n) : NULL;
        if (n && !d) return PN_E_AGAIN;
        post(r, (pn_ev_t){ .type = PN_EV_ANCS_ATTR, .u.attr = { m.attr.uid, m.attr.last, m.attr.n, (uint16_t)n, d } });
        break;
    }
    case PN_RL_E_ANCS_RESULT:
        post(r, (pn_ev_t){ .type = PN_EV_ANCS_RESULT, .u.ancs_rsp = { m.res.uid, m.res.action == 0, m.res.err } });
        break;
    case PN_RL_E_SLEEP_ACK:
        if (r->cfg.sleep_ack) r->cfg.sleep_ack(r->cfg.u, b[0]);
        break;
    case PN_RL_E_STATS:
        post(r, (pn_ev_t){ .type = PN_EV_RADIO_STATS, .u.stats = {
            m.stats.rssi, m.stats.temp_c, m.stats.min_heap, m.stats.tx_dropped, m.stats.parked } });
        break;
    case PN_RL_E_DIAG:
        if (r->cfg.diag) {
            const pn_radio_rl_diag_t d = { h->re, m.diag.what, m.diag.ok, m.diag.val, m.diag.val2, more, n };
            r->cfg.diag(r->cfg.u, &d);
        }
        break;
    default: break;
    }
    return PN_OK;
}

static int input(pn_radio_rl_t *r, const uint8_t *msg, size_t n)
{
    pn_rl_hdr_t h;
    const uint8_t *b;
    if (!pn_rl_parse(msg, n, &h, &b) || h.type >= PN_RL_C_HELLO) { r->inf.bad++; return PN_E_ARG; }
    if (!pend_ok(r)) return PN_E_AGAIN;
    const int rc = handle(r, &h, b);
    if (rc == PN_E_AGAIN) return rc;
    if (rc == PN_E_ARG) r->inf.bad++;
    if (rc == PN_E_NOTFOUND) r->inf.stray++;

    const bool gap = h.type != PN_RL_E_BOOT && r->rx_seq && h.seq != (r->rx_seq == 0xFFFF ? 1 : r->rx_seq + 1);
    r->rx_seq = h.seq;
    r->inf.rx++;
    r->rx_at = now(r);
    r->probe_n = 0;
    if (gap) {
        r->inf.gap++;
        say(r, PN_LOG_W, "C6 来的消息断号，重新对一遍状态");
        resync(r);
    }
    return rc == PN_E_ARG ? rc : PN_OK;
}

static void tick(pn_radio_rl_t *r)
{
    if (!pend_ok(r) || r->st == ST_DOWN) return;
    const int64_t t = now(r);
    if (r->st == ST_HELLO) {
        if (r->hold || (r->hello_n && t - r->hello_at < PN_RRL_HELLO_MS)) return;
        if (r->hello_n < PN_RRL_HELLO_TRIES) hello(r); else lose(r);
        return;
    }
    flush(r);
    if (r->asleep) return;
    for (uint8_t i = 0; i < PN_RL_CONN_MAX; i++) {
        conn_t *c = &r->c[i];
        if (r->hold || !c->inflight || t - c->credit_at < PN_RRL_STUCK_MS) continue;
        say(r, PN_LOG_W, "等不到 CREDIT，格数清零");
        c->inflight = 0;
        r->inf.stuck++;
    }
    rooms(r);
    if (r->hold || (r->probe_n ? t - r->probe_at < PN_RRL_PROBE_MS : t - r->rx_at < PN_RRL_IDLE_MS)) return;
    if (r->probe_n == PN_RRL_PROBE_TRIES) { lose(r); return; }
    if (emit(r, PN_RL_C_TIME_GET, NULL, 0)) return;
    r->probe_at = t;
    r->probe_n++;
}

/* ---------- 对外：链路 ---------- */

pn_radio_rl_t *pn_radio_rl_new(const pn_radio_rl_cfg_t *cfg)
{
    pn_radio_rl_t *r = cfg->alloc ? cfg->alloc(sizeof(*r)) : malloc(sizeof(*r));
    if (!r) return NULL;
    memset(r, 0, sizeof(*r));
    r->cfg = *cfg;
    r->time_src = 3;                                         /* 还没人对过时，本机的时间只能是走出来的 */
    return r;
}

void pn_radio_rl_free(pn_radio_rl_t *r)
{
    if (!r) return;
    while (r->pend_n) ev_drop(&r->pend[(r->pend_head + --r->pend_n) % N_PEND]);
    free(r);
}

void pn_radio_rl_up(pn_radio_rl_t *r, uint8_t wake, const char *fw)
{
    lock(r);
    r->hello = (pn_rl_hello_t){ .proto = PN_RL_VER, .wake = wake };
    strncpy(r->hello.fw, fw, sizeof(r->hello.fw) - 1);
    r->rx_seq = 0;
    hello_start(r);
    unlock(r);
}

void pn_radio_rl_down(pn_radio_rl_t *r) { lock(r); go_down(r); unlock(r); }
int  pn_radio_rl_input(pn_radio_rl_t *r, const uint8_t *msg, size_t n) { LOCKED(input(r, msg, n)); }
void pn_radio_rl_tick(pn_radio_rl_t *r) { lock(r); tick(r); unlock(r); }
void pn_radio_rl_resync(pn_radio_rl_t *r) { lock(r); resync(r); unlock(r); }
void pn_radio_rl_info(pn_radio_rl_t *r, pn_radio_rl_info_t *out) { lock(r); *out = r->inf; out->up = r->st == ST_UP; unlock(r); }

/* 停过探活之后重新计时，不然一恢复就当成早就没声音了 */
static void fresh(pn_radio_rl_t *r)
{
    r->rx_at = r->hello_at = now(r);
    r->probe_n = 0;
    for (uint8_t i = 0; i < PN_RL_CONN_MAX; i++) r->c[i].credit_at = r->rx_at;
}

void pn_radio_rl_hold(pn_radio_rl_t *r, bool on) { lock(r); r->hold = on; fresh(r); unlock(r); }

static int sleep_(pn_radio_rl_t *r, uint8_t level)
{
    const int rc = shot(r, PN_RL_C_SLEEP, &level, 1);
    if (!rc) r->asleep = true;
    return rc;
}
int pn_radio_rl_sleep(pn_radio_rl_t *r, uint8_t level) { LOCKED(sleep_(r, level)); }

static int wake_(pn_radio_rl_t *r)
{
    const int rc = shot(r, PN_RL_C_WAKE_ACK, NULL, 0);
    if (!rc) { r->asleep = false; fresh(r); }
    return rc;
}
int pn_radio_rl_wake(pn_radio_rl_t *r) { LOCKED(wake_(r)); }

static int diag(pn_radio_rl_t *r, uint8_t what, int32_t arg, const void *data, size_t n, uint16_t *seq)
{
    if (r->st != ST_UP) return PN_E_LINK;
    const pn_rl_diag_req_t m = { what, arg };
    const int rc = emit2(r, PN_RL_C_DIAG, &m, sizeof(m), data, n);
    if (!rc) *seq = r->seq;
    return rc;
}
int pn_radio_rl_diag(pn_radio_rl_t *r, uint8_t what, int32_t arg, const void *data, size_t n, uint16_t *seq) { LOCKED(diag(r, what, arg, data, n, seq)); }

/* ---------- 对外：端口 ---------- */

static int send_(pn_radio_rl_t *r, uint8_t conn, uint8_t chan, const void *buf, size_t n)
{
    conn_t *c = conn_up(r, conn);
    if (!c) return PN_E_LINK;
    if (n > c->mtu) return PN_E_TOOBIG;
    const pn_rl_data_t m = { conn, chan };
    const int rc = conn_free(r, c) && flush(r) ? emit2(r, PN_RL_C_TX, &m, sizeof(m), buf, n) : PN_E_AGAIN;
    if (rc == PN_E_AGAIN) c->want = true;
    if (rc) return rc;
    if (!c->inflight++) c->credit_at = now(r);
    return PN_OK;
}
int pn_radio_rl_send(pn_radio_rl_t *r, uint8_t conn, uint8_t chan, const void *buf, size_t n) { LOCKED(send_(r, conn, chan, buf, n)); }

static int room(pn_radio_rl_t *r, uint8_t conn)
{
    conn_t *c = conn_up(r, conn);
    if (!c) return 0;
    const int n = conn_free(r, c);
    if (!n) c->want = true;
    return n;
}
int pn_radio_rl_room(pn_radio_rl_t *r, uint8_t conn) { LOCKED(room(r, conn)); }

static int cache(pn_radio_rl_t *r, uint8_t conn, uint8_t chan, const void *buf, size_t n)
{
    if ((conn >= PN_RL_CONN_MAX && conn != PN_RL_CONN_ANY) || (chan != PN_CH_DEV_INFO && chan != PN_CH_BIND_STATE)) return PN_E_ARG;
    if (n > PN_RRL_FRAME_MAX) return PN_E_TOOBIG;
    const int k = 2 * CACHE_SLOT(conn) + (chan == PN_CH_BIND_STATE);
    memcpy(r->cache[k].d, buf, n);
    r->cache[k].n = (uint16_t)n;
    return keep(r, W_CACHE + k);
}
int pn_radio_rl_cache(pn_radio_rl_t *r, uint8_t conn, uint8_t chan, const void *buf, size_t n) { LOCKED(cache(r, conn, chan, buf, n)); }

int pn_radio_rl_close(pn_radio_rl_t *r, uint8_t conn)
{
    LOCKED(conn_up(r, conn) ? shot(r, PN_RL_C_DISCONNECT, &conn, 1) : PN_E_LINK);
}

int pn_radio_rl_profile(pn_radio_rl_t *r, uint8_t conn, pn_profile_t p)
{
    const pn_rl_conn_profile_t m = { conn, (uint8_t)p };
    LOCKED(conn_up(r, conn) ? shot(r, PN_RL_C_CONN_PROFILE, &m, sizeof(m)) : PN_E_LINK);
}

int pn_radio_rl_numcmp(pn_radio_rl_t *r, uint8_t conn, bool ok)
{
    const pn_rl_numcmp_rsp_t m = { conn, ok };
    LOCKED(conn_up(r, conn) ? shot(r, PN_RL_C_NUMCMP, &m, sizeof(m)) : PN_E_LINK);
}

int pn_radio_rl_adv(pn_radio_rl_t *r, pn_adv_t mode, uint8_t flags, const uint8_t tail[2], const char *name, uint16_t seconds)
{
    lock(r);
    r->adv = (pn_rl_adv_t){ .mode = (uint8_t)mode, .flags = flags, .tail = { tail[0], tail[1] } };
    strncpy(r->adv.name, name, sizeof(r->adv.name) - 1);
    r->adv_end = deadline(r, seconds);
    const int rc = keep(r, W_ADV);
    unlock(r);
    return rc;
}

static int pair_window(pn_radio_rl_t *r, bool on, uint8_t conn, uint16_t seconds)
{
    if (conn != PN_RL_CONN_ANY && !conn_up(r, conn)) return PN_E_LINK;
    r->pair = (pn_rl_pair_window_t){ .on = on, .conn = conn };
    r->pair_end = deadline(r, seconds);
    return keep(r, W_PAIR);
}
int pn_radio_rl_pair_window(pn_radio_rl_t *r, bool on, uint8_t conn, uint16_t seconds) { LOCKED(pair_window(r, on, conn, seconds)); }

static int bond_clear(pn_radio_rl_t *r, uint8_t keep_conn)
{
    if (keep_conn != PN_RL_CONN_ANY && !conn_up(r, keep_conn)) return PN_E_LINK;
    r->bond_keep = keep_conn;
    return want(r, W_BOND);
}
int pn_radio_rl_bond_clear(pn_radio_rl_t *r, uint8_t keep_conn) { LOCKED(bond_clear(r, keep_conn)); }
int pn_radio_rl_addr_rotate(pn_radio_rl_t *r) { LOCKED(want(r, W_ROTATE)); }

int pn_radio_rl_ancs_enable(pn_radio_rl_t *r, bool on) { lock(r); r->ancs = on; const int rc = keep(r, W_ANCS); unlock(r); return rc; }

int pn_radio_rl_ancs_get(pn_radio_rl_t *r, uint32_t uid, uint16_t mask, uint16_t max_len)
{
    const pn_rl_ancs_get_t m = { uid, mask, max_len };
    LOCKED(shot(r, PN_RL_C_ANCS_GET, &m, sizeof(m)));
}

int pn_radio_rl_ancs_act(pn_radio_rl_t *r, uint32_t uid, bool positive)
{
    const pn_rl_ancs_act_t m = { uid, positive ? 0 : 1 };
    LOCKED(shot(r, PN_RL_C_ANCS_ACT, &m, sizeof(m)));
}

int pn_radio_rl_time(pn_radio_rl_t *r, uint8_t src) { lock(r); r->time_src = src; const int rc = want(r, W_TIME); unlock(r); return rc; }

static int alarm_(pn_radio_rl_t *r, uint8_t id, int64_t at_ms)
{
    if (id >= PN_ARRAY_LEN(r->alarm)) return PN_E_ARG;
    r->alarm[id] = at_ms;
    const int rc = keep(r, W_ALARM + id);
    if (!at_ms) r->known &= ~BIT(W_ALARM + id);              /* 取消只用说一次 */
    return rc;
}
int pn_radio_rl_alarm(pn_radio_rl_t *r, uint8_t id, int64_t at_ms) { LOCKED(alarm_(r, id, at_ms)); }

int pn_radio_rl_batt(pn_radio_rl_t *r, uint8_t pct) { lock(r); r->batt = pct; const int rc = keep(r, W_BATT); unlock(r); return rc; }
int pn_radio_rl_stats(pn_radio_rl_t *r) { LOCKED(shot(r, PN_RL_C_STATS_GET, NULL, 0)); }
