/*
 * pn_xfer.c —— 文件收发（docs/02 §7）。
 *
 * 发（录音、日志、截图给手机）：
 *   读盘和发送错开：一块 128 KB 的环，一半是「发了还没确认」的窗口，一半是预读。窗口里的不能丢：换了线要能重发。
 *   读盘在工人线程里，一件活开一次、读一块、关掉，不跨活开文件（盘随时可能被电脑拿走或拆下来重挂）。
 *   这块环和读盘的参数是一个整体：活还在外面时传输不要了，就把它留给那件活，活回来再释放；格子当场就能给下一个用。
 * 收（升级包）：只按顺序收。重复的丢；缺了就推 xfer_end(io)，手机从写好的地方重来。
 *   收到不等于写好：sink 的主人写完叫 pn_xfer_commit，到那儿才往回确认。校验和也只算到那儿，所以没写好的字节要留一份。
 *
 * 一次传输属于开它的那条连接。手机断了就作废，连回来带 off 重新打开；只有局域网直连还撑着时，蓝牙断了接着传。
 */
#include "pn_xfer_i.h"
#include <string.h>

#define PN_TAG      "xfer"
#define TX_N        2                                  /* 同时最多发几个（docs/02 §7） */
#define TX_RING     (2u * PN_LIM_XFER_WINDOW)          /* 一个窗口等确认，一个窗口预读 */
#define TX_READ     32768u                             /* 一次读多少。是 TX_RING 的约数，所以一块在环里总是连着的 */
#define TX_BURST    16384u                             /* 核心线程一口气最多发多少：局域网一帧要加密，别占太久 */
#define TX_JOBS     4                                  /* 外面最多挂几件读盘的活（不要了的也算）。盘卡死时别一直往外分内存 */
#define YIELD_MS    1                                  /* 发满一口气以后歇多久，让别的事先办 */
#define RETRY_MS    50                                 /* 线程忙、发送队列满，多久再试 */
#define OPEN_MS     8000                               /* 打开最多等多久：框架 10 秒会替我们回超时 */
#define IDLE_MS     30000                              /* 多久没动静就不等了。手机每半个窗口确认一次，最慢的蓝牙也就几秒。待样机定 */
#define WATCH_MS    1000
#define END_N       4                                  /* 最多欠几条 xfer_end 没推出去 */
#define LAN_MIN     1024                               /* 一帧比这大就是局域网：蓝牙最多 514 字节（MTU 517），局域网 4096（docs/02 §2） */
#define CONN_ANY    0xFF                               /* 截图：谁要的，等它来确认才知道 */

/* 一次传输的读盘参数和缓冲。活在外面时归工人，核心只碰 x */
typedef struct rd {
    pn_core_t *c; const pn_port_t *p; struct tx *x;    /* x 空 = 不要了，活回来就释放 */
    pn_vol_t vol; char path[PN_S_URL];
    uint32_t off, want, size; bool first, out; int err;
    uint8_t ring[TX_RING];
} rd_t;

typedef enum { TX_FREE = 0, TX_OPEN /* 在量大小、读第一块 */, TX_HELD /* 截图：等手机说开始 */, TX_RUN } tx_st_t;
typedef struct tx {
    tx_st_t  st; uint8_t id, conn, src;
    char     rid[PN_S_NAME], file[PN_S_ID];            /* 要的是哪个。同一个再要一次，旧的就不要了 */
    uint32_t token;                                    /* file_open 还没回 */
    uint32_t size, base, acked, sent, read, crc;       /* base 从哪开始；crc 是 [base, acked) 的 */
    size_t   max; uint32_t grid, mark, cut;            /* 见 reroute */
    rd_t    *rd; uint8_t *mem;                         /* 二选一：从盘上读，或者整份在内存里 */
    int64_t  moved;                                    /* 最近一次有进展 */
} tx_t;

typedef struct {
    bool     on, owe; uint8_t id;                      /* owe：欠一次确认没推出去 */
    uint32_t size, got, done, acked, crc;              /* 收到哪、写好到哪、确认到哪；crc 是 [打开的地方, done) 的 */
    pn_xfer_sink_fn sink; pn_xfer_gone_fn gone; void *arg;
    uint8_t *win;                                      /* 收到还没写好的，一个窗口 */
    int64_t  moved;
} rx_t;

typedef struct {
    struct { pn_xfer_res_fn fn; void *st; } res[PNE_XFER_SRC__N];
    tx_t tx[TX_N]; rx_t rx; uint8_t turn, last_id;
    int  jobs; bool busy, off;                         /* busy：占着快档和不睡 */
    pn_p_xfer_end_t end[END_N]; int n_end;
    pn_timer_t t_go, t_retry, t_owe, t_watch, t_line;
    uint8_t fr[4096];                                  /* 拼一帧用。局域网一帧最多这么长 */
} xfer_t;

static xfer_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_xfer); }
static void pump(pn_core_t *c, xfer_t *s);

/* ==================== 占着什么 ==================== */

static void hold(pn_core_t *c, xfer_t *s);

static void jobs(pn_core_t *c, xfer_t *s, int d)
{
    if (!s->jobs || !(s->jobs + d)) pn_settling(c, "xfer", d > 0);       /* 工人还在读盘：关机、清空要等它 */
    s->jobs += d;
}

static uint8_t new_id(xfer_t *s)
{
    for (;;) {
        uint8_t i = s->last_id = (uint8_t)(s->last_id % 255 + 1); bool used = s->rx.on && s->rx.id == i;
        for (int k = 0; k < TX_N; k++) used |= s->tx[k].st && s->tx[k].id == i;
        if (!used) return i;
    }
}

/* ==================== 往回说 ==================== */

static void owe_fire(pn_core_t *c, void *arg);

/* 推送队列满的时候先欠着：xfer_end 丢了，手机要干等好几秒才重来 */
static void settle(pn_core_t *c, xfer_t *s)
{
    rx_t *r = &s->rx; int e = PN_OK;
    while (s->n_end && (e = pn_push(c, pn_p_xfer_end_enc(&s->end[0]), PN_P_XFER_END_FLAGS, NULL, NULL)) != PN_E_AGAIN)
        memmove(&s->end[0], &s->end[1], (size_t)--s->n_end * sizeof s->end[0]);
    if (r->on && r->owe) {
        pn_p_xfer_ack_t a = { .has = PN_P_XFER_ACK_HAS_CRC32, .xfer = r->id, .off = r->done, .crc32 = r->crc };
        e = pn_push(c, pn_p_xfer_ack_enc(&a), PN_P_XFER_ACK_FLAGS, NULL, NULL);
        if (e != PN_E_AGAIN) { r->owe = false; r->acked = a.off; }
    }
    if (s->n_end || (r->on && r->owe)) pn_timer_start(c, &s->t_owe, RETRY_MS, owe_fire, s);
}
static void owe_fire(pn_core_t *c, void *arg) { settle(c, arg); }

static void say_end(pn_core_t *c, xfer_t *s, uint8_t id, uint32_t size, uint32_t crc, const char *err)
{
    if (s->n_end == END_N) memmove(&s->end[0], &s->end[1], (size_t)--s->n_end * sizeof s->end[0]);
    pn_p_xfer_end_t *e = &s->end[s->n_end++];
    *e = (pn_p_xfer_end_t){ .xfer = id, .ok = !err, .size = size, .crc32 = crc, .has = err ? PN_P_XFER_END_HAS_ERR : 0 };
    if (err) PN_COPY(e->err, err);
    settle(c, s);
}

/* ==================== 发：开始和结束 ==================== */

static tx_t *tx_find(xfer_t *s, uint8_t id) { for (int i = 0; i < TX_N; i++) if (s->tx[i].st && s->tx[i].id == id) return &s->tx[i]; return NULL; }

/* 收掉一个。err：PN_OK 传完了；PN_E_LINK 手机不在了，不用说。name 空 = 按 err 换算 */
static void tx_end(pn_core_t *c, xfer_t *s, tx_t *x, int err, const char *name)
{
    const tx_t was = *x;
    memset(x, 0, sizeof *x);
    if (was.rd && was.rd->out) was.rd->x = NULL; else pn_del(c, was.rd);
    pn_del(c, was.mem);
    hold(c, s);
    if (err) PN_LOGI(c, "传输 %u 停在 %u/%u：%s", was.id, (unsigned)was.acked, (unsigned)was.size, name ? name : pn_err_name(err));
    if (was.token) { pn_trace(c, PN_T_XFER_START, false, err, 0); pn_rpc_finish(c, was.token, err, NULL); }
    else if (err != PN_E_LINK) say_end(c, s, was.id, was.size, was.crc, err ? name ? name : pn_err_wire(err) : NULL);
}

static void rd_work(void *arg)                         /* [工人] */
{
    rd_t *b = arg; const pn_fs_port_t *fs = b->p->fs; void *ctx = b->p->ctx;
    b->err = PN_OK;
    if (b->first) {
        pn_stat_t st;
        int r = fs->stat_(ctx, b->vol, b->path, &st);
        if (r || st.dir) { b->err = r ? r : PN_E_NOTFOUND; return; }
        b->size = b->size ? PN_MIN(b->size, st.size) : st.size;                  /* 边录边长的文件：打开时多长就传多长 */
        b->off = PN_MIN(b->off, b->size);
        b->want = PN_MIN(TX_READ - b->off % TX_READ, b->size - b->off);          /* 第一块读到整块的边界，后面的就都对齐 */
    }
    if (!b->want) return;
    pn_file_t *f = fs->open(ctx, b->vol, b->path, PN_O_READ);
    if (!f) { pn_stat_t st; b->err = fs->stat_(ctx, b->vol, b->path, &st) == PN_E_NOTFOUND ? PN_E_NOTFOUND : PN_E_IO; return; }      /* 传到一半被删掉，不是盘坏了 */
    int r = fs->seek(ctx, f, b->off);
    uint32_t got = 0;
    while (!r && got < b->want) {
        int n = fs->read(ctx, f, b->ring + b->off % TX_RING + got, b->want - got);
        if (n <= 0) r = n ? n : PN_E_IO;               /* 比打开时短了 */
        else got += (uint32_t)n;
    }
    fs->close(ctx, f);
    b->err = r;
}

static void rd_done(void *arg);
static int rd_post(pn_core_t *c, xfer_t *s, rd_t *b)
{
    b->err = PN_E_STATE;                               /* 录音盘挂不上时 work 不跑、done 照来（pn_sd_job） */
    int r = b->vol == PN_VOL_SD ? pn_sd_job(c, rd_work, rd_done, b) : pn_job(c, PN_LANE_DATA, rd_work, rd_done, b);
    if (!r) { b->out = true; jobs(c, s, 1); }
    return r;
}

static void retry_fire(pn_core_t *c, void *arg);

/* 预读下一块。环里留着没确认的，放不下就等 */
static void more(pn_core_t *c, xfer_t *s, tx_t *x)
{
    rd_t *b = x->rd;
    if (x->st != TX_RUN || !b || b->out || x->read == x->size) return;
    uint32_t n = PN_MIN(TX_READ - x->read % TX_READ, x->size - x->read);
    if (x->read + n - x->acked > TX_RING) return;
    b->off = x->read; b->want = n;
    int r = rd_post(c, s, b);
    if (r == PN_E_AGAIN) pn_timer_start(c, &s->t_retry, RETRY_MS, retry_fire, s);
    else if (r) tx_end(c, s, x, r, PN_ERR_NO_MEDIA);   /* 盘被拿走了 */
}

static void retry_fire(pn_core_t *c, void *arg)
{
    xfer_t *s = arg;
    for (int i = 0; i < TX_N; i++) {
        tx_t *x = &s->tx[i];
        if (x->st != TX_OPEN) { more(c, s, x); continue; }
        if (x->rd->out) continue;
        int r = rd_post(c, s, x->rd);
        if (r == PN_E_AGAIN) pn_timer_start(c, &s->t_retry, RETRY_MS, retry_fire, s);
        else if (r) tx_end(c, s, x, r, NULL);
    }
}

static cJSON *opened(pn_core_t *c, const tx_t *x)
{
    pn_trace(c, PN_T_XFER_START, true, x->id, (int32_t)(x->size / 1024));
    PN_LOGI(c, "传输 %u：来源 %u，%u 字节，从 %u 开始", x->id, x->src, (unsigned)x->size, (unsigned)x->base);
    const pn_r_file_open_t a = { .xfer = x->id, .size = x->size };
    return pn_r_file_open_enc(&a);
}

static void rd_done(void *arg)
{
    rd_t *b = arg; pn_core_t *c = b->c; xfer_t *s = S(c); tx_t *x = b->x;
    b->out = false; jobs(c, s, -1);
    if (b->err && b->err != PN_E_STATE && b->err != PN_E_NOTFOUND && b->vol == PN_VOL_SD) pn_sd_fault(c, b->err);
    if (!x) { pn_del(c, b); return; }
    if (b->err) { tx_end(c, s, x, b->err == PN_E_STATE ? PN_E_IO : b->err, b->err == PN_E_STATE ? PN_ERR_NO_MEDIA : NULL); return; }
    x->moved = pn_now(c);
    if (b->first) {
        b->first = false;
        x->st = TX_RUN; x->size = b->size;
        x->base = x->acked = x->sent = x->read = b->off;                        /* 手机要的位置比文件还长：照实回大小，它会从头来 */
        const uint32_t token = x->token; x->token = 0;
        pn_rpc_finish(c, token, PN_OK, opened(c, x));                            /* 先应答，再发第一块 */
    }
    x->read += b->want;
    more(c, s, x);
    pump(c, s);
}

/* ==================== 发：往线上送 ==================== */

/*
 * 换了一条线（局域网通了，或者断了回到蓝牙）：在路上的可能没到，从确认过的地方重发。
 * 手机只认「正好接上」的块，跨在断点上的整块会被它丢掉，所以重发的这一截（到 mark 为止）照原来的边界切，不能跨过去。
 */
static void reroute(tx_t *x, size_t max)
{
    if (x->max && x->sent >= x->mark) { x->grid = x->acked; x->mark = x->sent; x->cut = (uint32_t)x->max - PN_FRAME_HDR; }
    x->sent = x->acked; x->max = max;
}

static void take(const tx_t *x, uint8_t *out, uint32_t off, uint32_t n)
{
    if (x->mem) { memcpy(out, x->mem + off, n); return; }
    const uint32_t at = off % TX_RING, a = PN_MIN(n, TX_RING - at);
    memcpy(out, x->rd->ring + at, a);
    memcpy(out + a, x->rd->ring, n - a);
}

/* 发一块。返回发了多少字节，0 = 眼下没有能发的，负数 = 线上不收 */
static int step(pn_core_t *c, xfer_t *s, tx_t *x)
{
    if (x->st != TX_RUN) return 0;
    const size_t max = PN_MIN(pn_bulk_max(c), sizeof s->fr);
    if (max != x->max) reroute(x, max);
    uint32_t n = PN_MIN((uint32_t)max - PN_FRAME_HDR, x->size - x->sent);
    if (x->sent < x->mark) n = PN_MIN(PN_MIN(n, x->mark - x->sent), x->cut - (x->sent - x->grid) % x->cut);
    /* 不够一整块就等：块的边界要规整，重发时才对得上 */
    if (!n || x->sent + n > x->read || x->sent + n - x->acked > PN_LIM_XFER_WINDOW) return 0;
    const pn_fhdr_t h = { .magic = PN_MAGIC_FILE, .flags = x->sent + n == x->size ? PN_F_LAST : 0, .id = x->id, .seq = (uint16_t)x->sent, .total = (uint16_t)(x->sent >> 16) };
    pn_fhdr_put(s->fr, &h);
    take(x, s->fr + PN_FRAME_HDR, x->sent, n);
    int r = pn_bulk_send(c, s->fr, PN_FRAME_HDR + n);
    if (r) return r;
    x->sent += n;
    return (int)n;
}

static void go_fire(pn_core_t *c, void *arg) { pump(c, arg); }
static void pump(pn_core_t *c, xfer_t *s)
{
    int left = TX_BURST;
    for (int idle = 0; idle < TX_N; s->turn = (uint8_t)((s->turn + 1) % TX_N)) {        /* 两个一人一块轮着来 */
        if (pn_voice_pending(c)) return;
        tx_t *x = &s->tx[s->turn];
        int r = step(c, s, x);
        if (r == PN_E_AGAIN) return;                                                    /* 有空位时会再叫 */
        if (r < 0) tx_end(c, s, x, PN_E_LINK, NULL);
        if (r <= 0) { idle++; continue; }
        idle = 0; left -= r;
        if (left <= 0) { pn_timer_start(c, &s->t_go, YIELD_MS, go_fire, s); return; }
    }
}

void pn_xfer_kick(pn_core_t *c) { pump(c, S(c)); }

/* ==================== 收 ==================== */

static void rx_free(pn_core_t *c, xfer_t *s) { pn_del(c, s->rx.win); memset(&s->rx, 0, sizeof s->rx); hold(c, s); }

static void rx_fail(pn_core_t *c, xfer_t *s, int err, const char *name)
{
    const rx_t r = s->rx;
    if (!r.on) return;
    rx_free(c, s);
    PN_LOGW(c, "收 %u 停在 %u/%u：%s", r.id, (unsigned)r.done, (unsigned)r.size, name ? name : pn_err_name(err));
    if (err != PN_E_LINK) say_end(c, s, r.id, r.size, r.crc, name ? name : pn_err_wire(err));
    r.gone(c, r.arg, err);
}

static void on_frame(pn_core_t *c, void *arg, const pn_fhdr_t *h, const uint8_t *d, uint16_t n)
{
    xfer_t *s = arg; rx_t *r = &s->rx;
    const uint32_t off = h->seq | (uint32_t)h->total << 16; const uint64_t end = (uint64_t)off + n;
    if (!r->on || h->id != r->id || !n) return;                                         /* 上一次剩在路上的 */
    if (end > r->size) { rx_fail(c, s, PN_E_CRC, NULL); return; }                       /* 比说好的长：不是同一个包 */
    if (off > r->got) { rx_fail(c, s, PN_E_IO, NULL); return; }                         /* 中间丢了 */
    if (end <= r->got) return;                                                          /* 重复的 */
    if (end - r->done > PN_LIM_XFER_WINDOW) { rx_fail(c, s, PN_E_IO, NULL); return; }   /* 没等确认就多发 */
    d += r->got - off; n = (uint16_t)(end - r->got);
    const uint32_t at = r->got, i = at % PN_LIM_XFER_WINDOW, a = PN_MIN(n, PN_LIM_XFER_WINDOW - i);
    memcpy(r->win + i, d, a);
    memcpy(r->win, d + a, n - a);
    r->got += n; r->moved = pn_now(c);
    const uint8_t id = r->id;
    int e = r->sink(c, r->arg, at, d, n, r->got == r->size);
    if (e && r->on && r->id == id) rx_fail(c, s, e, NULL);
}

int pn_xfer_recv(pn_core_t *c, uint32_t size, uint32_t off, pn_xfer_sink_fn sink, pn_xfer_gone_fn gone, void *arg, uint8_t *xfer)
{
    xfer_t *s = S(c); rx_t *r = &s->rx;
    if (!size || off > size || !sink || !gone || !xfer) return PN_E_ARG;
    if (r->on || s->off || pn_wiping(c)) return PN_E_AGAIN;
    uint8_t *win = pn_new(c, PN_LIM_XFER_WINDOW);
    if (!win) return PN_E_NOMEM;
    *r = (rx_t){ .on = true, .size = size, .got = off, .done = off, .acked = off, .sink = sink, .gone = gone, .arg = arg, .win = win, .moved = pn_now(c) };
    r->id = *xfer = new_id(s);
    hold(c, s);
    return PN_OK;
}

void pn_xfer_commit(pn_core_t *c, uint8_t xfer, uint32_t off)
{
    xfer_t *s = S(c); rx_t *r = &s->rx;
    if (!r->on || r->id != xfer || off <= r->done || off > r->got) return;
    while (r->done < off) {
        const uint32_t i = r->done % PN_LIM_XFER_WINDOW, n = PN_MIN(off - r->done, PN_LIM_XFER_WINDOW - i);
        r->crc = pn_crc32(r->crc, r->win + i, n);
        r->done += n;
    }
    r->moved = pn_now(c);
    if (r->done - r->acked >= PN_LIM_XFER_WINDOW / 2 || r->done == r->size) { r->owe = true; settle(c, s); }
}

void pn_xfer_recv_end(pn_core_t *c, uint8_t xfer)
{
    xfer_t *s = S(c);
    if (s->rx.on && s->rx.id == xfer) rx_free(c, s);
}

/* ==================== 操作 ==================== */

void pn_xfer_on(pn_core_t *c, uint8_t src, pn_xfer_res_fn fn, void *st)
{
    xfer_t *s = S(c);
    if (src < PNE_XFER_SRC__N) { s->res[src].fn = fn; s->res[src].st = st; }
}

/* 编号和文件名来自手机。登记的人会按自己的规矩细查，这里先把能拼出别的目录、能弄坏日志的挡在外面 */
static bool name_ok(const char *t)
{
    if (strstr(t, "..")) return false;
    for (; *t; t++) if ((uint8_t)*t < 0x20 || *t == 0x7F || *t == '/' || *t == '\\') return false;
    return true;
}

static int open_file(pn_core_t *c, xfer_t *s, pn_rpc_t *r)
{
    pn_q_file_open_t q; PN_DEC(r, file_open, &q);
    if (!pn_enum_known(PN_EN_XFER_SRC, pn_js(r->req, "src", ""))) { r->field = "src"; return PN_E_ARG; }
    if (!name_ok(q.id)) { r->field = "id"; return PN_E_ARG; }
    if (!name_ok(q.file)) { r->field = "file"; return PN_E_ARG; }
    if (s->off || pn_wiping(c)) return PN_E_AGAIN;
    if (pn_batt_crit(c)) { r->err = PN_ERR_LOW_BATT; return PN_E_STATE; }
    if (!s->res[q.src].fn) return PN_E_UNSUPPORTED;
    tx_t *x = NULL;
    for (int i = 0; i < TX_N; i++) {
        tx_t *o = &s->tx[i];
        if (o->st && o->src == q.src && o->conn == r->conn && !strcmp(o->rid, q.id) && !strcmp(o->file, q.file)) tx_end(c, s, o, o->token ? PN_E_CANCELLED : PN_E_LINK, NULL);
        if (!o->st) x = o;
    }
    if (!x || s->jobs >= TX_JOBS) return PN_E_AGAIN;
    pn_xfer_file_t f; memset(&f, 0, sizeof f);
    int e = s->res[q.src].fn(c, s->res[q.src].st, q.id, q.file, &f);
    if (!e && !f.mem && !f.path[0]) e = PN_E_NOTFOUND;
    if (e) return e;
    tx_t n = { .conn = r->conn, .src = q.src, .moved = pn_now(c) };
    const uint32_t off = q.has & PN_Q_FILE_OPEN_HAS_OFF ? q.off : 0;
    PN_COPY(n.rid, q.id); PN_COPY(n.file, q.file);
    if (f.mem) {                                       /* 内存里的是别人的，随时会变：抄一份 */
        if (!(n.mem = pn_new(c, (size_t)f.size + 1))) return PN_E_NOMEM;
        memcpy(n.mem, f.mem, f.size);
        n.size = n.read = f.size;
        n.base = n.acked = n.sent = PN_MIN(off, f.size);
        n.id = new_id(s); n.st = TX_RUN;
        *x = n;
        hold(c, s);
        r->rsp = opened(c, x);
        pn_timer_start(c, &s->t_go, 0, go_fire, s);    /* 等应答排上再发 */
        return PN_OK;
    }
    rd_t *b = pn_new(c, sizeof *b);
    if (!b) return PN_E_NOMEM;
    b->c = c; b->p = pn_port(c); b->x = x; b->vol = f.vol; b->size = f.size; b->off = off; b->first = true;
    PN_COPY(b->path, f.path);
    e = rd_post(c, s, b);
    if (e && e != PN_E_AGAIN) { pn_del(c, b); r->err = PN_ERR_NO_MEDIA; return PN_E_STATE; }        /* 没有盘、坏了、正给电脑用 */
    n.rd = b; n.id = new_id(s); n.token = r->token; n.st = TX_OPEN;
    *x = n;
    hold(c, s);
    if (e) pn_timer_start(c, &s->t_retry, RETRY_MS, retry_fire, s);
    return PN_RPC_LATER;
}

static int on_open(pn_core_t *c, void *st, pn_rpc_t *r)
{
    int e = open_file(c, st, r);
    if (e < 0) pn_trace(c, PN_T_XFER_START, false, e, 0);
    return e;
}

static int on_ack(pn_core_t *c, void *st, pn_rpc_t *r)
{
    xfer_t *s = st; pn_q_xfer_ack_t q; PN_DEC(r, xfer_ack, &q);
    tx_t *x = tx_find(s, q.xfer);
    if (!x || x->st == TX_OPEN) return PN_E_NOTFOUND;
    if (x->st == TX_HELD && !q.off) { x->st = TX_RUN; x->conn = r->conn; x->moved = pn_now(c); pn_timer_start(c, &s->t_go, 0, go_fire, s); return PN_OK; }
    if (q.off > PN_MAX(x->sent, x->mark)) { r->field = "off"; return PN_E_ARG; }        /* 还没发到那儿 */
    if (q.off < x->acked) return PN_OK;                                                 /* 迟到的 */
    while (x->acked < q.off) {
        const uint32_t i = x->acked % TX_RING, n = x->mem ? q.off - x->acked : PN_MIN(q.off - x->acked, TX_RING - i);
        x->crc = pn_crc32(x->crc, x->mem ? x->mem + x->acked : x->rd->ring + i, n);
        x->acked += n;
    }
    x->sent = PN_MAX(x->sent, x->acked); x->moved = pn_now(c);
    if ((q.has & PN_Q_XFER_ACK_HAS_CRC32) && q.crc32 != x->crc) { tx_end(c, s, x, PN_E_CRC, NULL); return PN_OK; }
    if (x->acked == x->size) { tx_end(c, s, x, PN_OK, NULL); return PN_OK; }
    more(c, s, x);
    pump(c, s);
    return PN_OK;
}

/* 已经不在了也回好：它就是想让这个编号停下 */
static int on_abort(pn_core_t *c, void *st, pn_rpc_t *r)
{
    xfer_t *s = st; pn_q_xfer_abort_t q; PN_DEC(r, xfer_abort, &q);
    tx_t *x = tx_find(s, q.xfer);
    if (x) tx_end(c, s, x, x->token ? PN_E_CANCELLED : PN_E_LINK, NULL);
    if (s->rx.on && s->rx.id == q.xfer) {
        const rx_t was = s->rx;
        rx_free(c, s);
        was.gone(c, was.arg, PN_E_CANCELLED);
    }
    return PN_OK;
}

int pn_xfer_send_mem(pn_core_t *c, void *mem, uint32_t size, uint8_t *xfer)
{
    xfer_t *s = S(c); tx_t *x = NULL;
    for (int i = 0; i < TX_N && !x; i++) if (!s->tx[i].st) x = &s->tx[i];
    if (!mem || !size || !xfer || !x || s->off || pn_wiping(c)) { pn_del(c, mem); return mem && size && xfer ? PN_E_AGAIN : PN_E_ARG; }
    *x = (tx_t){ .st = TX_HELD, .id = new_id(s), .conn = CONN_ANY, .mem = mem, .size = size, .read = size, .moved = pn_now(c) };
    *xfer = x->id;
    hold(c, s);
    return PN_OK;
}

/* ==================== 断线、停下 ==================== */

/* 这个编号还有没有路可走。不真发：只有帧头，长度报成哪条线都放不下的 */
static bool reach(pn_core_t *c, uint8_t id)
{
    uint8_t h[PN_FRAME_HDR]; const pn_fhdr_t fh = { .magic = PN_MAGIC_FILE, .id = id };
    if (pn_linked(c)) return true;
    pn_fhdr_put(h, &fh);
    return pn_bulk_send(c, h, SIZE_MAX) != PN_E_LINK;
}

static void sweep(pn_core_t *c, xfer_t *s)
{
    for (int i = 0; i < TX_N; i++) if (s->tx[i].st && !reach(c, s->tx[i].id)) tx_end(c, s, &s->tx[i], PN_E_LINK, NULL);
    if (s->rx.on && !reach(c, s->rx.id)) rx_fail(c, s, PN_E_LINK, NULL);
}

static void on_room(pn_core_t *c, void *arg) { sweep(c, arg); pump(c, arg); }
static void line_fire(pn_core_t *c, void *arg) { sweep(c, arg); }

/* usb：只停产线工具的；phone：只停手机的。截图还没说开始的两边都算 */
static void drop(pn_core_t *c, xfer_t *s, bool usb, bool phone)
{
    for (int i = 0; i < TX_N; i++) {
        tx_t *x = &s->tx[i]; const bool u = x->conn == PN_CONN_USB || x->conn == CONN_ANY, p = x->conn != PN_CONN_USB;
        if (x->st && ((usb && u) || (phone && p))) tx_end(c, s, x, PN_E_LINK, NULL);
    }
}

static void stop(pn_core_t *c, xfer_t *s, int err, const char *name)
{
    for (int i = 0; i < TX_N; i++) if (s->tx[i].st) tx_end(c, s, &s->tx[i], err, name);
    rx_fail(c, s, err, name);
}

bool pn_xfer_busy(pn_core_t *c) { const xfer_t *s = S(c); return s->busy || s->jobs; }
void pn_xfer_stop_all(pn_core_t *c) { stop(c, S(c), PN_E_CANCELLED, NULL); }

static void watch(pn_core_t *c, void *arg)
{
    xfer_t *s = arg; const int64_t now = pn_now(c);
    for (int i = 0; i < TX_N; i++) {
        tx_t *x = &s->tx[i];
        if (x->st && now - x->moved >= (x->st == TX_OPEN ? OPEN_MS : IDLE_MS)) tx_end(c, s, x, x->st == TX_OPEN && !x->rd->out ? PN_E_AGAIN : PN_E_TIMEOUT, NULL);
    }
    if (s->rx.on && now - s->rx.moved >= IDLE_MS) rx_fail(c, s, PN_E_TIMEOUT, NULL);
}

static void hold(pn_core_t *c, xfer_t *s)
{
    bool on = s->rx.on;
    for (int i = 0; i < TX_N; i++) on |= s->tx[i].st != TX_FREE;
    if (on == s->busy) return;
    s->busy = on;
    pn_link_fast(c, "xfer", on);
    pn_no_sleep(c, "xfer", on);
    if (on) pn_timer_every(c, &s->t_watch, WATCH_MS, watch, s); else pn_timer_stop(c, &s->t_watch);
}

/* ==================== 模块 ==================== */

static int init(pn_core_t *c, void *st)
{
    pn_rpc_on(c, PN_OP_FILE_OPEN, on_open, st);        /* 别的模块可能已经登记过来源，不许把状态整个清零 */
    pn_rpc_on(c, PN_OP_XFER_ACK, on_ack, st);
    pn_rpc_on(c, PN_OP_XFER_ABORT, on_abort, st);
    pn_bulk_on(c, PN_MAGIC_FILE, on_frame, on_room, st);
    return PN_OK;
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    xfer_t *s = st;
    /* 版本太旧的 App 没有会话，断了也没有 PN_BUS_SESSION；局域网那条又排在我们后面才处理。所以等这一圈转完再看还通不通 */
    if (ev->type == PN_EV_LINK_DOWN && s->busy) pn_timer_start(c, &s->t_line, 0, line_fire, s);
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    xfer_t *s = st;
    switch (b->id) {
    case PN_BUS_SESSION:
        if (b->n) break;
        /* 蓝牙断了、局域网还通着时接着传（docs/02 §8）。产线会话也开着就分不清是哪条，当断了算，重开一次而已 */
        if (pn_bulk_max(c) < LAN_MIN || pn_usb_session(c)) { drop(c, s, false, true); rx_fail(c, s, PN_E_LINK, NULL); } else sweep(c, s);
        break;
    case PN_BUS_USB_SESSION: if (!b->n) { drop(c, s, true, false); sweep(c, s); } break;
    case PN_BUS_BATT:        if (pn_batt_crit(c)) stop(c, s, PN_E_STATE, PN_ERR_LOW_BATT); break;      /* 只保录音 */
    case PN_BUS_POWER_OFF:   s->off = true; stop(c, s, PN_E_CANCELLED, NULL); break;
    case PN_BUS_WIPE:
        stop(c, s, PN_E_CANCELLED, NULL);
        s->n_end = 0;
        pn_timer_stop(c, &s->t_go); pn_timer_stop(c, &s->t_retry); pn_timer_stop(c, &s->t_owe); pn_timer_stop(c, &s->t_line);
        break;
    default: break;
    }
}

const pn_module_t pn_mod_xfer = { .name = "xfer", .state_size = sizeof(xfer_t), .init = init, .on_ev = on_ev, .on_bus = on_bus };
