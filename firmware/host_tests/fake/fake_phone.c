/*
 * fake_phone.c —— 见 fake_phone.h。
 *
 * 背夹发出去的每一帧都从 hub_tx 进来，这时正在核心的发送函数里面，只能投事件，不能让核心再跑一步；
 * 测试自己调的那些函数在外面，投完就 fake_settle。x->h->inside 就是用来分这两种情况的。
 */
#include "fake_phone.h"
#include "host_crypto.h"
#include "link/pn_link_i.h"
#include "link/pn_unframe.h"

#define PHONES    4
#define RING      64                        /* 记得最近多少个消息号 */
#define WINDOW    65536                     /* 文件没确认的最多这么多（docs/02 §7） */
#define EVT_MS    5000                      /* 等 bind_evt 多久 */
#define MERGE_MS  60000                     /* 拦下陌生手机，一分钟内只报一次（docs/02 §5.5，C6 的 guard 也是这样） */

typedef struct hub {
    phone_t *p[PHONES]; int n;
    struct { int64_t at; phone_t *p; uint32_t gen; uint16_t seq; } due[512]; int n_due;     /* 迟到的确认 */
    bool inside;
    uint64_t seed;
    int clears;                             /* 背夹清配对，看到第几次了 */
    int rejects; int64_t rej_at;
} hub_t;

struct phone_in {
    hub_t *h;
    uint32_t gen;                           /* 这次连接是背夹那头的第几次 */
    pn_unframe_t evt, st, ctl, lan_ctl, bulk;
    uint16_t seq;
    struct { uint16_t seq; int n; cJSON *j; } rsp[RING]; int rsp_at;
    struct { uint16_t seq; size_t n; char *t; } sent[RING]; int sent_at;
    struct { uint16_t seq; int at; } seen[32]; int seen_at;      /* 最近收过的推送消息号，和 App 一样记 32 个 */
    cJSON *info, *state;
    char err[64], code[24];
    uint8_t tok_bid[16], tok_key[32], tok_cmd[16];               /* 刚发出去、还没听到结果的那份 */
    bool mine, cmp; int cmp_n;                                   /* 手机点了「配对」；正等背夹按键，开始等的时候它按过几次 */
    bool lan_on; uint8_t k_tx[32], k_rx[32]; uint64_t c_tx, c_rx;
    struct { bool on, gap, done; uint8_t id; uint32_t size, got, acked, crc; uint8_t *d; } get;
    struct { bool on, end; uint8_t id; uint32_t acked; char err[32]; } put;
};

/* ==================== 小东西 ==================== */

static void random_bytes(phone_t *p, uint8_t *o, size_t n) { uint64_t *s = &p->x->h->seed; while (n--) { *s ^= *s << 13; *s ^= *s >> 7; *s ^= *s << 17; *o++ = (uint8_t)(*s >> 24); } }
static void settle(phone_t *p) { if (!p->x->h->inside) fake_settle(p->f); }
static bool online(const phone_t *p) { return p->up; }

static void forget_rings(phone_in_t *x)
{
    for (int i = 0; i < RING; i++) { cJSON_Delete(x->rsp[i].j); free(x->sent[i].t); }
    memset(x->rsp, 0, sizeof x->rsp); memset(x->sent, 0, sizeof x->sent); memset(x->seen, 0, sizeof x->seen);
    x->rsp_at = x->sent_at = x->seen_at = 0;
}

static void lan_lost(phone_t *p) { p->lan = p->via_lan = p->x->lan_on = false; pn_unframe_reset(&p->x->lan_ctl); }

/* 蓝牙（TCP、USB）那条断了。局域网那条是另一根线，不跟着断 */
static void lost(phone_t *p)
{
    phone_in_t *x = p->x;
    p->up = p->enc = p->in = false; p->code = 0;
    x->cmp = false; x->get.gap = x->get.on; x->put.end = x->put.on;
    pn_unframe_reset(&x->evt); pn_unframe_reset(&x->st); pn_unframe_reset(&x->ctl); pn_unframe_reset(&x->bulk);
    forget_rings(x);
}

/* 背夹重启、断电、主动断开，手机这边看到的都只是「断了」。背夹清了配对，手机下次拿旧的来就不认 */
static void sync(phone_t *p)
{
    fake_t *f = p->f; hub_t *h = p->x->h;
    for (int i = 0; i < h->n; i++) {
        phone_t *q = h->p[i]; const pn_conn_t *k = pn_conn(f->c, q->conn);
        if (q->up && (!k->up || k->gen != q->x->gen)) lost(q);
        if (q->x->lan_on && !pn_conn(f->c, PN_CONN_LAN)->up && q->lan) lan_lost(q);
    }
    for (; h->clears < f->n_bond_clear; h->clears++) for (int i = 0; i < h->n; i++) {
        phone_t *q = h->p[i];
        if (q->line == PN_LINE_BLE && !(q->up && q->conn == f->bond_keep[h->clears % 16])) q->bonded = false;
    }
}

/* ==================== 往背夹发 ==================== */

static void post(phone_t *p, uint8_t conn, uint8_t chan, const void *d, size_t n)
{
    pn_ev_t e = { .type = PN_EV_RX, .u.rx = { .conn = conn, .chan = chan, .len = (uint16_t)n, .data = malloc(n ? n : 1) } };
    if (n) memcpy(e.u.rx.data, d, n);
    if (!pn_core_post(p->f->c, &e)) return;
    settle(p);                                                   /* 一条长消息切成几百片，队列装不下：让它先办掉一些 */
    if (!p->x->h->inside && !pn_core_post(p->f->c, &e)) return;
    free(e.u.rx.data);
    fake_bad(p->f, "事件队列满了，假手机的一帧没投进去");
}

static bool by_lan(const phone_t *p, uint8_t chan) { return p->via_lan && p->x->lan_on && (chan == PN_CH_CTL_RX || chan == PN_CH_BULK_RX); }
static uint16_t room_of(const phone_t *p, uint8_t chan) { return by_lan(p, chan) ? PN_FRAME_LAN : p->max; }

static void lan_tx(phone_t *p, uint8_t chan, const void *d, size_t n)
{
    phone_in_t *x = p->x; uint8_t *pt = malloc(n + 1), *rec = malloc(n + 17);
    pt[0] = chan; if (n) memcpy(pt + 1, d, n);
    int k = pn_lan_seal(&p->f->port, x->k_tx, x->c_tx++, pt, n + 1, rec);
    if (k > 0) post(p, PN_CONN_LAN, 0, rec, (size_t)k); else fake_bad(p->f, "局域网的一条封不起来：%d", k);
    free(pt); free(rec);
}

static void out(phone_t *p, uint8_t chan, const void *d, size_t n) { if (by_lan(p, chan)) lan_tx(p, chan, d, n); else post(p, p->conn, chan, d, n); }

static void send_ctl(phone_t *p, uint8_t chan, uint8_t flags, uint16_t seq, const char *t, size_t n)
{
    if (!online(p)) return;
    if (p->lose_out > 0) { p->lose_out--; p->n_lost++; return; }
    uint8_t *fr = malloc(PN_FRAME_OUTER); uint16_t off = 0, next = 0;
    do { size_t k = pn_frame_cut(fr, room_of(p, chan), PN_MAGIC_CTL, flags, 0, seq, (const uint8_t *)t, (uint16_t)n, off, &next); out(p, chan, fr, k); off = next; } while (off < n);
    free(fr);
}

static void say_ok(phone_t *p, uint16_t seq, bool ok)
{
    const char *t = ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"internal\"}";
    bool lan = p->via_lan; p->via_lan = false;                   /* 从哪条来的就从哪条回：要确认的推送只走蓝牙 */
    send_ctl(p, PN_CH_CTL_RX, PN_F_RSP, seq, t, strlen(t));
    p->via_lan = lan;
}

void phone_raw(phone_t *p, uint8_t chan, const void *d, size_t n) { if (online(p)) out(p, chan, d, n); settle(p); }

/* ==================== 收 ==================== */

static void push_rx(phone_t *p, const pn_fhdr_t *h, cJSON *o)
{
    phone_in_t *x = p->x; bool need = h->flags & PN_F_NEED_ACK; const char *type = pn_js(o, "type", "");
    if (!type[0]) fake_bad(p->f, "背夹推来一条没有 type 的");
    if (x->put.on && (int)pn_jn(o, "xfer", -1) == x->put.id) {
        if (!strcmp(type, "xfer_ack")) x->put.acked = (uint32_t)pn_jn(o, "off", 0);
        if (!strcmp(type, "xfer_end")) { x->put.end = true; PN_COPY(x->put.err, pn_jb(o, "ok", false) ? "ok" : pn_js(o, "err", "failed")); }
    }
    if (need) for (int i = 0; i < 32; i++) if (x->seen[i].seq == h->seq) {
        phone_push_t *old = x->seen[i].at >= 0 ? &p->push[x->seen[i].at] : NULL;
        if (old) old->again++;
        cJSON_Delete(o);
        if (p->ack || (old && old->acked)) say_ok(p, h->seq, true);      /* 背夹没听到上次的，再说一遍 */
        return;
    }
    p->push = realloc(p->push, (size_t)(p->n_push + 1) * sizeof *p->push);
    p->push[p->n_push++] = (phone_push_t){ .j = o, .seq = h->seq, .need_ack = need, .at = p->f->now };
    if (!need) return;
    x->seen[x->seen_at].seq = h->seq; x->seen[x->seen_at].at = p->n_push - 1; x->seen_at = (x->seen_at + 1) % 32;
    if (!p->ack) return;
    if (!p->ack_ms) { p->push[p->n_push - 1].acked = true; say_ok(p, h->seq, true); return; }
    hub_t *b = x->h;
    if (b->n_due >= (int)PN_ARRAY_LEN(b->due)) { fake_bad(p->f, "攒着没回的确认太多"); return; }
    b->due[b->n_due].at = p->f->now + p->ack_ms; b->due[b->n_due].p = p; b->due[b->n_due].gen = x->gen; b->due[b->n_due++].seq = h->seq;
}

static void ctl_rx(phone_t *p, const pn_fhdr_t *h, const uint8_t *b, uint16_t n)
{
    phone_in_t *x = p->x; cJSON *o = cJSON_ParseWithLength((const char *)b, n);
    if (!o) { fake_bad(p->f, "背夹发来的不是 JSON：%.*s", (int)PN_MIN(n, 80), (const char *)b); return; }
    if (p->lose_in > 0) { p->lose_in--; p->n_lost++; cJSON_Delete(o); return; }
    if (!(h->flags & PN_F_RSP)) { push_rx(p, h, o); return; }
    int i = 0;
    while (i < RING && x->rsp[i].seq != h->seq) i++;
    if (i == RING) { i = x->rsp_at; x->rsp_at = (x->rsp_at + 1) % RING; cJSON_Delete(x->rsp[i].j); x->rsp[i].j = NULL; x->rsp[i].n = 0; x->rsp[i].seq = h->seq; }
    cJSON_Delete(x->rsp[i].j);
    x->rsp[i].j = o; x->rsp[i].n++;
}

static cJSON *ask_obj(const char *op, const char *json);
static uint16_t ask(phone_t *p, cJSON *o);

static void get_rx(phone_t *p, const pn_fhdr_t *h, const uint8_t *b, uint16_t n)
{
    phone_in_t *x = p->x; uint32_t off = h->seq | (uint32_t)h->total << 16; bool last = h->flags & PN_F_LAST;
    if (off < x->get.got) return;                                /* 重复的 */
    if (off > x->get.got || x->get.got + n > x->get.size) { x->get.gap = true; return; }
    if (n) memcpy(x->get.d + off, b, n);
    x->get.crc = pn_crc32(x->get.crc, b, n); x->get.got += n;
    if (last || x->get.got - x->get.acked >= WINDOW / 2) {
        char t[96]; x->get.acked = x->get.got;
        PN_FMT(t, "{\"xfer\":%u,\"off\":%u,\"crc32\":%u}", x->get.id, (unsigned)x->get.got, (unsigned)x->get.crc);
        ask(p, ask_obj("xfer_ack", t));
    }
    if (last) x->get.done = true;
}

static void bulk_rx(phone_t *p, uint8_t conn, const pn_fhdr_t *h, const uint8_t *b, uint16_t n)
{
    phone_in_t *x = p->x; bool file = h->magic == PN_MAGIC_FILE;
    if (file && x->get.on && !x->get.gap && h->id == x->get.id) { get_rx(p, h, b, n); return; }
    p->bulk = realloc(p->bulk, (size_t)(p->n_bulk + 1) * sizeof *p->bulk);
    phone_bulk_t *k = &p->bulk[p->n_bulk++];
    *k = (phone_bulk_t){ .magic = h->magic, .id = h->id, .conn = conn, .last = file && (h->flags & PN_F_LAST), .at = file ? h->seq | (uint32_t)h->total << 16 : h->seq, .n = n, .d = malloc(n + 1u) };
    memcpy(k->d, b, n); k->d[n] = 0;
}

/* TCP、USB 上代替配对的几句明文（docs/02 §9） */
static void link_rx(phone_t *p, const uint8_t *d, size_t n)
{
    cJSON *o = cJSON_ParseWithLength((const char *)d, n); const char *lc = pn_js(o, "lc", "");
    if (!strcmp(lc, "num")) p->code = (uint32_t)pn_jn(o, "code", 0);
    else if (!strcmp(lc, "enc")) {
        if (pn_jb(o, "ok", false)) { p->enc = p->bonded = true; if (!pn_unhex(p->ltk, 16, pn_js(o, "ltk", ""))) fake_bad(p->f, "enc 里没有 ltk"); }
        else PN_COPY(p->why, pn_js(o, "why", "?"));
    } else fake_bad(p->f, "看不懂背夹在 0xF0 上说的：%s", lc);
    cJSON_Delete(o);
}

static void keep_json(cJSON **at, const uint8_t *d, size_t n) { cJSON_Delete(*at); *at = cJSON_ParseWithLength((const char *)d, n); }

static void rx(phone_t *p, uint8_t conn, uint8_t chan, const uint8_t *d, size_t n)
{
    phone_in_t *x = p->x; pn_unframe_t *u = NULL; pn_fhdr_t h; const uint8_t *b; uint16_t bn;
    if (conn != PN_CONN_LAN && n > p->max) fake_bad(p->f, "背夹发来一帧 %zu 字节，线路只容得下 %u", n, p->max);
    if (conn != PN_CONN_LAN && !p->enc && p->line != PN_LINE_USB && (chan == PN_CH_BIND_STATE || chan == PN_CH_CTL_TX || chan == PN_CH_BULK_TX)) fake_bad(p->f, "还没加密，背夹就在通道 %02x 上发东西", chan);
    switch (chan) {
    case PN_CH_LINK: link_rx(p, d, n); return;
    case PN_CH_DEV_INFO: keep_json(&x->info, d, n); return;
    case PN_CH_BIND_STATE: if (n && d[0] == '{') { keep_json(&x->state, d, n); return; } u = &x->st; break;
    case PN_CH_BIND_EVT: u = &x->evt; break;
    case PN_CH_CTL_TX: u = conn == PN_CONN_LAN ? &x->lan_ctl : &x->ctl; break;
    case PN_CH_BULK_TX: u = &x->bulk; break;
    default: fake_bad(p->f, "背夹在通道 %02x 上发东西", chan); return;
    }
    uint32_t bad = u->bad; int got = pn_unframe_push(u, d, n, &h, &b, &bn);
    if (u->bad != bad) { p->bad++; fake_bad(p->f, "背夹在通道 %02x 上发来坏帧", chan); }
    if (!got) return;
    if (chan == PN_CH_BULK_TX) { bulk_rx(p, conn, &h, b, bn); return; }
    if (h.magic != PN_MAGIC_CTL) { fake_bad(p->f, "背夹在通道 %02x 上发的不是控制帧", chan); return; }
    if (chan == PN_CH_BIND_EVT) { keep_json(&p->evt, b, bn); p->n_evt++; }
    else if (chan == PN_CH_BIND_STATE) { keep_json(&p->note, b, bn); p->n_note++; }
    else ctl_rx(p, &h, b, bn);
}

static void lan_rx(phone_t *p, const uint8_t *d, size_t n)
{
    phone_in_t *x = p->x; uint8_t *pt = malloc(n);
    int k = pn_lan_open(&p->f->port, x->k_rx, x->c_rx, d, n, pt);
    if (k < 1) fake_bad(p->f, "局域网上第 %u 条解不开", (unsigned)x->c_rx);
    else { x->c_rx++; rx(p, PN_CONN_LAN, pt[0], pt + 1, (size_t)k - 1); }
    free(pt);
}

static void hub_tx(fake_t *f, void *u, uint8_t conn, uint8_t chan, const uint8_t *d, size_t n)
{
    hub_t *h = u; bool was = h->inside;
    (void)f;
    h->inside = true;
    for (int i = 0; i < h->n; i++) {
        phone_t *p = h->p[i];
        if (conn == PN_CONN_LAN) { if (p->x->lan_on) lan_rx(p, d, n); }
        else if (p->up && p->conn == conn) rx(p, conn, chan, d, n);
    }
    h->inside = was;
}

/* ==================== 建、走时间、放掉 ==================== */

phone_t *phone_new(fake_t *f, uint8_t conn, uint8_t line)
{
    hub_t *h = f->on_tx == hub_tx ? f->on_tx_u : NULL;
    if (!h) { h = calloc(1, sizeof *h); h->seed = 0xA5A5F00D12345678ull; h->clears = f->n_bond_clear; f->on_tx = hub_tx; f->on_tx_u = h; }
    if (h->n >= PHONES) { fake_bad(f, "假手机太多"); abort(); }
    phone_t *p = calloc(1, sizeof *p); phone_in_t *x = p->x = calloc(1, sizeof *x);
    h->p[h->n++] = p; x->h = h;
    p->f = f; p->conn = conn; p->line = line; p->max = line == PN_LINE_BLE ? 244 : PN_FRAME_OUTER;
    p->platform = PNE_PLATFORM_IOS; p->proto = PN_PROTO_VERSION; p->ack = true;
    PN_COPY(p->name, "iPhone 15 Pro"); PN_COPY(p->acct, "138****6688");
    if (pn_host_p256_gen(p->priv, p->pub)) { fake_bad(f, "生成不了钥匙"); abort(); }
    pn_unframe_t u = { .port = &f->port, .ctl_max = PN_LIM_CTL_MAX, .voice_max = PN_VOICE_PKT_MAX };
    x->evt = x->st = x->ctl = x->lan_ctl = x->bulk = u;
    return p;
}

void phone_free(fake_t *f)
{
    if (f->on_tx != hub_tx) return;
    hub_t *h = f->on_tx_u;
    for (int i = 0; i < h->n; i++) {
        phone_t *p = h->p[i]; phone_in_t *x = p->x;
        lost(p); phone_push_clear(p); phone_bulk_clear(p);
        cJSON_Delete(p->evt); cJSON_Delete(p->note); cJSON_Delete(x->info); cJSON_Delete(x->state); free(x->get.d);
        free(p->push); free(p->bulk); free(x); free(p);
    }
    free(h);
    f->on_tx = NULL; f->on_tx_u = NULL;
}

void phone_run(fake_t *f, int64_t ms)
{
    hub_t *h = f->on_tx == hub_tx ? f->on_tx_u : NULL; int64_t end = f->now + ms;
    bool slow = false;                                           /* 有人要拖着回：一小步一小步走，到点就回 */
    for (int i = 0; h && i < h->n; i++) slow |= h->p[i]->ack_ms > 0;
    if (!slow && !(h && h->n_due)) { fake_run(f, ms); if (h && h->n) sync(h->p[0]); return; }
    while (f->now < end) {
        fake_run(f, PN_MIN(10, end - f->now));
        sync(h->p[0]);
        for (int i = 0; i < h->n_due; ) {
            if (h->due[i].at > f->now) { i++; continue; }
            phone_t *p = h->due[i].p; uint16_t seq = h->due[i].seq; bool same = h->due[i].gen == p->x->gen && p->up;
            h->due[i] = h->due[--h->n_due];
            if (!same) continue;
            for (int k = 0; k < 32; k++) if (p->x->seen[k].seq == seq && p->x->seen[k].at >= 0) p->push[p->x->seen[k].at].acked = true;
            say_ok(p, seq, true);
            fake_settle(f);
        }
    }
}

/* ==================== 连上、断开、读 ==================== */

void phone_up(phone_t *p)
{
    fake_t *f = p->f;
    sync(p);
    if (p->up) return;
    for (int i = 0; i < p->x->h->n; i++) if (p->x->h->p[i]->up && p->x->h->p[i]->conn == p->conn) fake_bad(f, "连接 %u 上已经有一台手机了", p->conn);
    p->up = true; p->x->seq = 0; p->why[0] = 0;
    fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_UP, .u.link = { .conn = p->conn, .line = p->line, .mtu = p->max, .bonded = p->bonded } });
    p->x->gen = pn_conn(f->c, p->conn)->gen;
    sync(p);
}

void phone_away(phone_t *p) { sync(p); phone_lan_down(p); phone_ble_away(p); }

void phone_ble_away(phone_t *p)
{
    sync(p);
    if (!p->up) return;
    lost(p);
    fake_ev(p->f, (pn_ev_t){ .type = PN_EV_LINK_DOWN, .u.link = { .conn = p->conn, .line = p->line, .reason = 0x13 } });      /* 0x13 = 对方主动断开 */
}

static const cJSON *read_chan(phone_t *p, uint8_t chan, cJSON **at)
{
    sync(p);
    cJSON_Delete(*at); *at = NULL;
    if (!p->up) return NULL;
    if (p->line == PN_LINE_BLE) *at = cJSON_Parse(p->f->cache[p->conn][chan == PN_CH_BIND_STATE]);      /* C6 拿 P4 提前给的内容代答 */
    else { post(p, p->conn, chan, NULL, 0); fake_settle(p->f); }
    return *at;
}
const cJSON *phone_info(phone_t *p) { return read_chan(p, PN_CH_DEV_INFO, &p->x->info); }
const cJSON *phone_state(phone_t *p) { if (p->line == PN_LINE_BLE && !p->enc) return NULL; return read_chan(p, PN_CH_BIND_STATE, &p->x->state); }

/* ==================== 配对 ==================== */

static void say_lc(phone_t *p, const char *t) { post(p, p->conn, PN_CH_LINK, t, strlen(t)); fake_settle(p->f); }

bool phone_resume(phone_t *p)
{
    char t[80], h[33];
    sync(p);
    if (!p->up || p->enc) return p->enc;
    if (!p->bonded) return false;
    if (p->line == PN_LINE_BLE) {
        p->enc = true;
        fake_ev(p->f, (pn_ev_t){ .type = PN_EV_LINK_ENC, .u.link = { .conn = p->conn, .line = p->line, .mtu = p->max, .encrypted = 1, .authenticated = 1, .bonded = 1 } });
    } else {
        pn_hex(h, p->ltk, 16); PN_FMT(t, "{\"lc\":\"resume\",\"ltk\":\"%s\"}", h);
        say_lc(p, t);
        if (!p->enc) p->bonded = false;
    }
    sync(p);
    return p->enc;
}

bool phone_pair_rest(phone_t *p)
{
    fake_t *f = p->f; phone_in_t *x = p->x;
    sync(p);
    if (p->line != PN_LINE_BLE || !x->cmp || !p->up) return p->enc;
    bool said = f->n_numcmp != x->cmp_n;
    if (!said && x->mine) return false;                          /* 还在等背夹按键 */
    x->cmp = false;
    if (said && f->numcmp_ok && x->mine) {
        p->enc = p->bonded = true;
        fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_ENC, .u.link = { .conn = p->conn, .line = p->line, .mtu = p->max, .encrypted = 1, .authenticated = 1, .bonded = 1 } });
    } else fake_ev(f, (pn_ev_t){ .type = PN_EV_PAIR_END, .u.link = { .conn = p->conn, .line = p->line, .reason = 12 } });      /* 12 = 数字没比对上 */
    sync(p);
    return p->enc;
}

bool phone_pair(phone_t *p, bool mine, int clip)
{
    fake_t *f = p->f; phone_in_t *x = p->x; hub_t *h = x->h;
    sync(p);
    if (!p->up || p->enc) return p->enc;
    p->why[0] = 0; p->code = 0; x->mine = mine;
    if (p->line == PN_LINE_BLE) {
        if (!f->pair_open || (f->pair_conn != 0xFF && f->pair_conn != p->conn)) {       /* C6 自己就拒绝了 */
            PN_COPY(p->why, "refused");
            if (!h->rejects || f->now < h->rej_at || f->now - h->rej_at >= MERGE_MS) { h->rejects++; h->rej_at = f->now; fake_ev(f, (pn_ev_t){ .type = PN_EV_REJECTED, .u.n = h->rejects }); }
            return false;
        }
        uint32_t r; random_bytes(p, (uint8_t *)&r, sizeof r);
        p->code = 100000 + r % 900000;
        x->cmp = true; x->cmp_n = f->n_numcmp;
        fake_ev(f, (pn_ev_t){ .type = PN_EV_NUMCMP, .u.numcmp = { p->conn, p->code } });
    } else {
        say_lc(p, "{\"lc\":\"pair\"}");
        if (!p->code) return p->enc;
        say_lc(p, mine ? "{\"lc\":\"num_ok\",\"ok\":true}" : "{\"lc\":\"num_ok\",\"ok\":false}");
    }
    if (clip >= 0) fake_gesture(f, clip ? PN_G_LEFT : PN_G_RIGHT, 0);
    return phone_pair_rest(p);
}

/* ==================== 绑定 ==================== */

void phone_token(phone_t *p, uint8_t typ, pn_token_t *t)
{
    const cJSON *i = phone_info(p); int64_t now = (p->f->epoch + p->skew_ms) / 1000;
    memset(t, 0, sizeof *t);
    t->typ = typ; t->kid = PN_KID_LOCAL;
    PN_COPY(t->device_id, pn_js(i, "id", "PSN-0000-0000"));
    pn_unhex(t->chal, 16, pn_js(i, "chal", ""));
    t->iat = (uint32_t)now; t->exp = t->iat + PN_LIM_BIND_TOKEN_TTL_S;
    PN_COPY(t->acct, p->acct);
    random_bytes(p, t->cmd_id, 16); random_bytes(p, t->new_id, 16);
    if (typ == PN_TOK_BIND) random_bytes(p, t->bind_id, 16); else memcpy(t->bind_id, p->bind_id, 16);
}

typedef struct { uint8_t *p; } wr_t;
static void raw(wr_t *w, const void *d, size_t n) { memcpy(w->p, d, n); w->p += n; }
static void u8(wr_t *w, uint8_t v) { *w->p++ = v; }
static void u32(wr_t *w, uint32_t v) { for (int i = 0; i < 4; i++) u8(w, (uint8_t)(v >> (8 * i))); }
static void text(wr_t *w, const char *s) { size_t n = strlen(s); u8(w, (uint8_t)n); raw(w, s, n); }

/* docs/02 §5.2 */
size_t phone_token_bytes(const phone_t *p, const pn_token_t *t, uint8_t o[PN_TOK_MAX])
{
    wr_t w = { o }; uint8_t h[32];
    raw(&w, "PN1", 3); u8(&w, t->typ); u8(&w, t->kid);
    if (t->typ == PN_TOK_FW) { u8(&w, t->target); text(&w, t->ver); u32(&w, t->size); raw(&w, t->sha256, 32); return (size_t)(w.p - o); }
    text(&w, t->device_id); raw(&w, t->bind_id, 16);
    if (t->typ == PN_TOK_BIND) { pn_host_crypto.sha256(NULL, p->pub, 64, h); raw(&w, h, 8); raw(&w, t->chal, 16); u32(&w, t->iat); u32(&w, t->exp); text(&w, t->acct); }
    else if (t->typ == PN_TOK_UNBIND) { raw(&w, t->cmd_id, 16); u32(&w, t->iat); }
    else { raw(&w, t->chal, 16); raw(&w, t->new_id, 16); u32(&w, t->iat); }
    return (size_t)(w.p - o);
}

void phone_sign(phone_t *p, const uint8_t *b, size_t n, bool bad, char out_[PHONE_SIGNED_MAX])
{
    uint8_t h[32], sig[64]; char s[129]; size_t k = strlen("\"t\":\"");
    pn_host_crypto.sha256(NULL, b, n, h);
    if (pn_host_p256_sign(p->priv, p->pub, h, sig)) fake_bad(p->f, "签不了名");
    if (bad) sig[10] ^= 1;
    pn_hex(s, sig, 64);
    memcpy(out_, "\"t\":\"", k); pn_hex(out_ + k, b, n);
    pn_fmt(out_ + strlen(out_), PHONE_SIGNED_MAX - strlen(out_), "\",\"s\":\"%s\"", s);
}

const char *phone_write(phone_t *p, uint8_t chan, const char *json)
{
    phone_in_t *x = p->x; int n = p->n_evt;
    x->code[0] = 0;
    sync(p);
    if (!p->up) return x->code;
    if (!++x->seq) ++x->seq;
    send_ctl(p, chan, 0, x->seq, json, strlen(json));
    fake_settle(p->f);
    for (int64_t end = p->f->now + EVT_MS; p->n_evt == n && p->up && p->f->now < end; ) phone_run(p->f, 50);
    if (p->n_evt != n) PN_COPY(x->code, pn_js(p->evt, "code", "?"));
    sync(p);
    return x->code;
}

static void key_json(phone_t *p, char *o, size_t cap)
{
    char h[65];
    random_bytes(p, p->x->tok_key, 32); pn_hex(h, p->x->tok_key, 32);
    pn_fmt(o, cap, "\"k\":\"%s\",\"pid\":\"phone-%u\",\"pn\":\"%s\"", h, p->conn, p->name);
}

const char *phone_bind_with(phone_t *p, const pn_token_t *t, bool bad)
{
    uint8_t b[PN_TOK_MAX]; char s[PHONE_SIGNED_MAX], k[200], pub[129], j[PHONE_SIGNED_MAX + 400];
    phone_sign(p, b, phone_token_bytes(p, t, b), bad, s);
    key_json(p, k, sizeof k); pn_hex(pub, p->pub, 64);
    if (t->kid == PN_KID_LOCAL) PN_FMT(j, "{%s,%s,\"pub\":\"%s\"}", s, k, pub); else PN_FMT(j, "{%s,%s}", s, k);
    memcpy(p->x->tok_bid, t->bind_id, 16);
    const char *code = phone_write(p, PN_CH_BIND_REQ, j);
    if (!strcmp(code, "OK")) { memcpy(p->bind_id, p->x->tok_bid, 16); memcpy(p->bind_key, p->x->tok_key, 32); p->bound = false; }
    return code;
}

const char *phone_bind(phone_t *p) { pn_token_t t; phone_token(p, PN_TOK_BIND, &t); return phone_bind_with(p, &t, false); }

const char *phone_commit(phone_t *p)
{
    char h[33], j[64];
    pn_hex(h, p->bind_id, 16); PN_FMT(j, "{\"commit\":\"%s\"}", h);
    const char *code = phone_write(p, PN_CH_BIND_REQ, j);
    if (!strcmp(code, "OK")) p->bound = true;
    return code;
}

const char *phone_cmd_with(phone_t *p, const pn_token_t *t, bool bad)
{
    uint8_t b[PN_TOK_MAX]; char s[PHONE_SIGNED_MAX], j[PHONE_SIGNED_MAX + 8];
    phone_sign(p, b, phone_token_bytes(p, t, b), bad, s); PN_FMT(j, "{%s}", s);
    memcpy(p->x->tok_bid, t->new_id, 16); memcpy(p->x->tok_cmd, t->cmd_id, 16);
    return phone_write(p, PN_CH_SIGNED_CMD, j);
}

const char *phone_unbind(phone_t *p)
{
    pn_token_t t; phone_token(p, PN_TOK_UNBIND, &t);
    const char *code = phone_cmd_with(p, &t, false);
    if (!strcmp(code, "OK")) p->bound = false;
    return code;
}

/* 换手机、换密钥的第二步 */
static const char *next_key(phone_t *p)
{
    char h[33], k[200], j[300];
    pn_hex(h, p->x->tok_bid, 16); key_json(p, k, sizeof k); PN_FMT(j, "{%s,\"nb\":\"%s\"}", k, h);
    const char *code = phone_write(p, PN_CH_BIND_REQ, j);
    if (!strcmp(code, "OK")) { memcpy(p->bind_id, p->x->tok_bid, 16); memcpy(p->bind_key, p->x->tok_key, 32); p->bound = true; p->in = false; }
    return code;
}

const char *phone_rekey(phone_t *p)
{
    pn_token_t t; phone_token(p, PN_TOK_REKEY, &t);
    const char *code = phone_cmd_with(p, &t, false);
    return strcmp(code, "OK") ? code : next_key(p);
}

const char *phone_swap(phone_t *p, const phone_t *old)
{
    pn_token_t t;
    memcpy(p->priv, old->priv, 32); memcpy(p->pub, old->pub, 64); memcpy(p->bind_id, old->bind_id, 16); PN_COPY(p->acct, old->acct);
    phone_up(p);
    phone_token(p, PN_TOK_SWAP, &t);
    const char *code = phone_cmd_with(p, &t, false);
    if (strcmp(code, "OK")) return code;
    if (!phone_resume(p) && !phone_pair(p, true, 1)) return p->why[0] ? p->why : "no_pair";
    return next_key(p);
}

void phone_usb(phone_t *p) { sync(p); if (p->up) say_lc(p, "{\"lc\":\"usb\"}"); }

/* ==================== 开场、请求 ==================== */

static cJSON *ask_obj(const char *op, const char *json)
{
    cJSON *q = json && *json ? cJSON_Parse(json) : cJSON_CreateObject(), *o = cJSON_CreateObject();
    if (!q) PN_FAIL_("测试里的 JSON 写错了：%s", json);
    cJSON_AddStringToObject(o, "op", op);
    while (q && q->child) { cJSON *i = cJSON_DetachItemViaPointer(q, q->child); cJSON_AddItemToObject(o, i->string, i); }
    cJSON_Delete(q);
    return o;
}

uint16_t phone_text(phone_t *p, uint8_t flags, uint16_t seq, const char *txt, size_t n)
{
    phone_in_t *x = p->x;
    if (!x->h->inside) sync(p);
    if (!p->up) return 0;
    if (!seq) { if (!++x->seq) ++x->seq; seq = x->seq; }
    int i = x->sent_at; x->sent_at = (i + 1) % RING;
    free(x->sent[i].t);
    x->sent[i].seq = seq; x->sent[i].n = n; x->sent[i].t = malloc(n + 1); memcpy(x->sent[i].t, txt, n); x->sent[i].t[n] = 0;
    for (int k = 0; k < RING; k++) if (x->rsp[k].seq == seq) { cJSON_Delete(x->rsp[k].j); x->rsp[k].j = NULL; x->rsp[k].n = 0; x->rsp[k].seq = 0; }      /* 号用回来了，以前的应答不算 */
    send_ctl(p, PN_CH_CTL_RX, flags, seq, txt, n);
    settle(p);
    return seq;
}

static uint16_t ask(phone_t *p, cJSON *o) { char *t = cJSON_PrintUnformatted(o); uint16_t s = phone_text(p, PN_F_NEED_ACK, 0, t, strlen(t)); cJSON_free(t); cJSON_Delete(o); return s; }
uint16_t phone_ask(phone_t *p, const char *op, const char *json) { return ask(p, ask_obj(op, json)); }

void phone_resend(phone_t *p, uint16_t seq)
{
    phone_in_t *x = p->x;
    sync(p);
    for (int i = 0; i < RING; i++) if (x->sent[i].seq == seq && x->sent[i].t) { send_ctl(p, PN_CH_CTL_RX, PN_F_NEED_ACK, seq, x->sent[i].t, x->sent[i].n); settle(p); return; }
}

static int rsp_of(phone_t *p, uint16_t seq) { for (int i = 0; i < RING; i++) if (seq && p->x->rsp[i].seq == seq && p->x->rsp[i].j) return i; return -1; }
int phone_answers(phone_t *p, uint16_t seq) { int i = rsp_of(p, seq); return i < 0 ? 0 : p->x->rsp[i].n; }

bool phone_answer(phone_t *p, uint16_t seq, cJSON **data, const char **err)
{
    phone_in_t *x = p->x; int i = rsp_of(p, seq);
    if (data) *data = NULL;
    if (i < 0) { if (err) *err = "no_reply"; return false; }
    if (pn_jb(x->rsp[i].j, "ok", false)) { PN_COPY(x->err, "ok"); if (data) *data = cJSON_DetachItemFromObjectCaseSensitive(x->rsp[i].j, "data"); }
    else PN_COPY(x->err, pn_js(x->rsp[i].j, "error", "?"));
    if (err) *err = x->err;
    return true;
}

cJSON *phone_call(phone_t *p, const char *op, const char *json, const char **err)
{
    cJSON *data = NULL; uint16_t seq = phone_ask(p, op, json);
    for (int go = 0; seq && go <= PN_LIM_RSP_RETRY; go++) {
        if (go) phone_resend(p, seq);
        if (phone_answer(p, seq, &data, err)) return data;
        for (int t = 0; t < PN_LIM_RSP_TIMEOUT_MS && p->up; t += 50) { phone_run(p->f, 50); if (phone_answer(p, seq, &data, err)) return data; }
    }
    PN_COPY(p->x->err, "no_reply"); *err = p->x->err;
    return NULL;
}

const char *phone_login(phone_t *p)
{
    phone_in_t *x = p->x; const char *err; char t[256], h[65]; uint8_t mac[32], got[32];
    p->in = false;
    random_bytes(p, p->n_app, 16); pn_hex(h, p->n_app, 16);
    PN_FMT(t, "{\"n_app\":\"%s\",\"proto\":%u,\"app_ver\":\"1.0.0\",\"platform\":\"%s\",\"phone_name\":\"%s\"}", h, p->proto, pn_enum_str(PN_EN_PLATFORM, p->platform), p->name);
    cJSON *r = phone_call(p, "hello", t, &err);
    if (strcmp(err, "ok")) return err;
    if (!pn_unhex(p->n_clip, 16, pn_js(r, "n_clip", ""))) fake_bad(p->f, "hello 的应答里没有 n_clip");
    cJSON_Delete(r);
    pn_sess_mac(&p->f->port, p->bind_key, "app", p->n_clip, p->n_app, p->bind_id, mac); pn_hex(h, mac, 32);
    PN_FMT(t, "{\"mac\":\"%s\"}", h);
    r = phone_call(p, "auth", t, &err);
    if (strcmp(err, "ok")) { cJSON_Delete(r); return err; }
    pn_sess_mac(&p->f->port, p->bind_key, "clip", p->n_app, p->n_clip, p->bind_id, mac);
    bool ok = pn_unhex(got, 32, pn_js(r, "mac", "")) && !memcmp(got, mac, 32);
    cJSON_Delete(r);
    if (!ok) { PN_COPY(x->err, "bad_clip_mac"); return x->err; }
    p->in = true;
    return err;
}

bool phone_ready(phone_t *p)
{
    fake_t *f = p->f; const char *st, *code, *at = NULL;
    sync(p);
    if (p->in && pn_linked(f->c)) return true;
    phone_up(p);
    st = pn_js(phone_info(p), "st", "");
    if (!p->up) at = "连不上"; else if (!st[0]) at = "读不到 dev_info";
    else if (!phone_resume(p) && !phone_pair(p, true, 1)) at = "没配上对";
    else if (!p->bound && strcmp(code = phone_bind(p), "OK")) { PN_FAIL_("phone_ready：绑定被拒绝，%s", code[0] ? code : "没回话"); return false; }
    else if (!p->bound && strcmp(code = phone_commit(p), "OK")) { PN_FAIL_("phone_ready：提交被拒绝，%s", code[0] ? code : "没回话"); return false; }
    else if (strcmp(code = phone_login(p), "ok")) { PN_FAIL_("phone_ready：没通过校验，%s", code); return false; }
    if (at) { PN_FAIL_("phone_ready：%s %s", at, p->why); return false; }
    /* 配对页上剩下的几步：iPhone 的通知先跳过，「绑好了」按左键回主页 */
    for (int i = 0; i < 4 && pn_page(f->c) == PN_PG_PAIR; i++) fake_gesture(f, fake_m(f)->pair.st == PN_PAIR_DONE ? PN_G_LEFT : PN_G_RIGHT, 0);
    return p->in;
}

/* ==================== 推送 ==================== */

int phone_push_n(const phone_t *p, const char *type) { int n = 0; for (int i = 0; i < p->n_push; i++) n += !strcmp(pn_js(p->push[i].j, "type", ""), type); return n; }
const phone_push_t *phone_push_at(const phone_t *p, const char *type, int nth)
{
    if (nth < 0) nth += phone_push_n(p, type);
    for (int i = 0; i < p->n_push; i++) if (!strcmp(pn_js(p->push[i].j, "type", ""), type) && !nth--) return &p->push[i];
    return NULL;
}
const cJSON *phone_push(const phone_t *p, const char *type, int nth) { const phone_push_t *k = phone_push_at(p, type, nth); return k ? k->j : NULL; }

void phone_ack(phone_t *p, const char *type, int nth, bool ok)
{
    phone_push_t *k = (phone_push_t *)(uintptr_t)phone_push_at(p, type, nth);
    if (!k || !k->need_ack) { PN_FAIL_("没有等着确认的 %s 第 %d 条", type, nth); return; }
    k->acked = true;
    say_ok(p, k->seq, ok);
    settle(p);
}

void phone_push_clear(phone_t *p)
{
    for (int i = 0; i < p->n_push; i++) cJSON_Delete(p->push[i].j);
    p->n_push = 0;
    for (int i = 0; i < 32; i++) p->x->seen[i].at = -1;
}

/* ==================== 语音和文件 ==================== */

static void cut(phone_t *p, uint8_t magic, uint8_t id, uint16_t seq, const void *d, uint16_t n)
{
    uint8_t *fr = malloc(PN_FRAME_OUTER); uint16_t off = 0, next = 0;
    do { size_t k = pn_frame_cut(fr, room_of(p, PN_CH_BULK_RX), magic, 0, id, seq, d, n, off, &next); out(p, PN_CH_BULK_RX, fr, k); off = next; } while (off < n);
    free(fr);
}

void phone_voice(phone_t *p, uint8_t stream, uint16_t seq, const void *opus, uint16_t n) { sync(p); if (p->up) cut(p, PN_MAGIC_VOICE, stream, seq, opus, n); settle(p); }

void phone_file(phone_t *p, uint8_t xfer, uint32_t off, bool last, const void *d, uint16_t n)
{
    sync(p);
    uint8_t *fr = malloc(PN_FRAME_OUTER); uint16_t max = (uint16_t)(room_of(p, PN_CH_BULK_RX) - PN_FRAME_HDR), at = 0;
    while (p->up) {
        uint16_t k = (uint16_t)PN_MIN(max, n - at); bool end = at + k == n; uint32_t o = off + at;
        pn_fhdr_t h = { PN_MAGIC_FILE, 1, end && last ? PN_F_LAST : 0, xfer, (uint16_t)o, (uint16_t)(o >> 16) };
        pn_fhdr_put(fr, &h); if (k) memcpy(fr + PN_FRAME_HDR, (const uint8_t *)d + at, k);
        out(p, PN_CH_BULK_RX, fr, PN_FRAME_HDR + k);
        at = (uint16_t)(at + k);
        if (end) break;
    }
    free(fr);
    settle(p);
}

void phone_bulk_clear(phone_t *p) { for (int i = 0; i < p->n_bulk; i++) free(p->bulk[i].d); p->n_bulk = 0; }

uint8_t *phone_fetch(phone_t *p, const char *json, size_t *n, const char **err)
{
    phone_in_t *x = p->x; cJSON *q = cJSON_Parse(json), *r = phone_call(p, "file_open", json, err); uint32_t from = (uint32_t)pn_jn(q, "off", 0);
    cJSON_Delete(q);
    *n = 0;
    if (strcmp(*err, "ok")) return NULL;
    uint32_t size = (uint32_t)pn_jn(r, "size", 0), whole = (uint32_t)pn_jn(r, "crc32", 0); bool has = cJSON_HasObjectItem(r, "crc32");
    free(x->get.d);
    memset(&x->get, 0, sizeof x->get);
    x->get.id = (uint8_t)pn_jn(r, "xfer", 0); x->get.size = size; x->get.got = x->get.acked = from; x->get.d = calloc(1, size + 1u); x->get.on = true;
    cJSON_Delete(r);
    /* 应答和头几帧可能是一起到的，已经收进 bulk 了：捡回来 */
    int keep = 0;
    x->h->inside = true;
    for (int i = 0; i < p->n_bulk; i++) {
        phone_bulk_t b = p->bulk[i];
        if (b.magic != PN_MAGIC_FILE || b.id != x->get.id) { p->bulk[keep++] = b; continue; }
        pn_fhdr_t h = { PN_MAGIC_FILE, 1, b.last ? PN_F_LAST : 0, b.id, (uint16_t)b.at, (uint16_t)(b.at >> 16) };
        get_rx(p, &h, b.d, b.n); free(b.d);
    }
    p->n_bulk = keep;
    x->h->inside = false;
    uint32_t was = UINT32_MAX;
    for (int idle = 0; !x->get.done && !x->get.gap && p->up && idle < 500; idle++) { if (x->get.got != was) { was = x->get.got; idle = 0; } phone_run(p->f, 10); }
    fake_settle(p->f);
    bool ok = x->get.done && x->get.got == size && (!has || from || whole == pn_crc32(0, x->get.d, size));
    const char *no = !p->up ? "link" : x->get.gap ? "gap" : x->get.done ? "bad_hash" : "stalled";
    if (!ok) {
        if (p->up) { char t[32]; PN_FMT(t, "{\"xfer\":%u}", x->get.id); phone_ask(p, "xfer_abort", t); }        /* 中间丢了、等不到了：告诉背夹别发了（docs/02 第 7 节） */
        PN_COPY(x->err, no); *err = x->err; free(x->get.d);
    }
    uint8_t *d = ok ? x->get.d : NULL;
    if (ok) *n = size;
    memset(&x->get, 0, sizeof x->get);
    return d;
}

const char *phone_send_file(phone_t *p, uint8_t xfer, uint32_t off, const uint8_t *d, uint32_t size)
{
    phone_in_t *x = p->x; uint32_t at = off;
    memset(&x->put, 0, sizeof x->put);
    x->put.on = true; x->put.id = xfer; x->put.acked = off;
    for (int idle = 0; p->up && !x->put.end && x->put.acked < size && idle < 500; ) {
        if (at < size && at - x->put.acked < WINDOW) {
            uint16_t k = (uint16_t)PN_MIN(PN_MIN(4000u, size - at), WINDOW - (at - x->put.acked));
            phone_file(p, xfer, at, at + k == size, d + at, k); at += k; idle = 0;
        } else { uint32_t was = x->put.acked; phone_run(p->f, 10); idle = x->put.acked == was ? idle + 1 : 0; }
    }
    x->put.on = false;
    PN_COPY(x->err, x->put.end ? x->put.err : x->put.acked == size ? "ok" : "no_reply");
    return x->err;
}

/* ==================== 局域网直连 ==================== */

const char *phone_lan(phone_t *p)
{
    phone_in_t *x = p->x; fake_t *f = p->f; const char *err; uint8_t sid[16];
    cJSON *r = phone_call(p, "lan_open", "{\"ttl_s\":30}", &err);
    if (strcmp(err, "ok")) return err;
    bool ok = pn_unhex(sid, 16, pn_js(r, "sid", "")) && pn_jn(r, "port", 0) > 0 && pn_js(r, "ip", "")[0] && !strcmp(pn_js(r, "st", ""), "ready");
    cJSON_Delete(r);
    if (!ok) { PN_COPY(x->err, "bad_lan_rsp"); return x->err; }
    pn_lan_key(&f->port, p->bind_key, "lan a2c", sid, p->n_app, p->n_clip, x->k_tx);
    pn_lan_key(&f->port, p->bind_key, "lan c2a", sid, p->n_app, p->n_clip, x->k_rx);
    x->c_tx = x->c_rx = 0; x->lan_on = true;
    fake_ev(f, (pn_ev_t){ .type = PN_EV_LINK_UP, .u.link = { .conn = PN_CONN_LAN, .line = PN_LINE_LAN, .mtu = PN_FRAME_LAN } });
    lan_tx(p, PN_CH_LINK, "{\"lc\":\"lan\"}", 12);
    fake_settle(f);
    p->lan = pn_lan_up(f->c);
    if (!p->lan) { lan_lost(p); PN_COPY(x->err, "lan_refused"); return x->err; }
    return err;
}

void phone_lan_down(phone_t *p)
{
    if (!p->x->lan_on) return;
    lan_lost(p);
    fake_ev(p->f, (pn_ev_t){ .type = PN_EV_LINK_DOWN, .u.link = { .conn = PN_CONN_LAN, .line = PN_LINE_LAN } });
}
