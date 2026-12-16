/*
 * pn_voice.c —— 上行语音：按住说一句、录音时的字幕、通话旁听，和断线时存下来的补发。
 *
 * 采集线程把 Opus 包放进一个小环，核心线程每 60 毫秒取进来攒着。开口就录，不等手机：
 *   能发了（pn_voice_send）先推 ai_begin，再从攒着的第一包补起，之后边收边发。
 *   「说一句」发过的也留着：说到一半断了，连回来主人换个编号从头再发，手机那边不会缺前半句。字幕和旁听发完就扔，断了不补（docs/02 §14）。
 * 松手（pn_voice_end、pn_voice_save）以后句柄就不归主人了，剩下的这里自己办完：
 *   麦多开 120 毫秒，最后一个字才完整 → 发完剩下的 → 推 ai_end；或者存成文件。
 * 断着线松手：pn_voice_end 返回 PN_E_LINK，声音和句柄都还在，主人接着调 pn_voice_save。几秒没人要就丢掉。
 *
 * 和手机的连接只认会话：会话一断，正在发的全部作废，不等线路自己报错。
 */
#include "pn_xfer_i.h"
#include "pn_voice_q.h"
#include <string.h>

#define PN_TAG    "voice"
#define V_N       8                                    /* 说一句和旁听各一路，上一句还在发，再加几条在存、在补发的 */
#define RING      8192                                 /* 采集线程到核心线程，约 45 包、2.7 秒：核心线程卡一下也不丢 */
#define TICK_MS   PN_LIM_OPUS_FRAME_MS
#define TAIL_MS   120                                  /* 「说一句」松手以后再录多久（pn_port.h 的 mic_close） */
#define KEEP_MS   5000                                 /* 断着线松手，等主人来存多久 */
#define STALL_MS  10000                                /* 一包都送不出去，多久就算了。待样机定 */
#define BURST     48                                   /* 一口气最多发几包：补发的 60 秒有 1000 包 */
#define YIELD_MS  1
#define LEVEL_LO  (-60)                                /* 音量的上下限，dBFS，和听记的波形一样（rec/pn_rec_ui.c） */
#define LEVEL_HI  (-12)

typedef enum {
    V_FREE = 0,
    V_LIVE,                                            /* 主人拿着句柄，麦开着 */
    V_KEEP,                                            /* 断着线松的手，等主人来存 */
    V_SEND,                                            /* 松手了，或者是补发：发完剩下的，推 ai_end */
    V_ACK,                                             /* 补发：都推出去了，等手机确认 */
    V_SAVE,                                            /* 存成文件 */
    V_LOAD,                                            /* 补发：在读文件，或者读好了还没推 ai_begin */
} vst_t;

typedef struct {
    vst_t st; uint8_t use; uint16_t gen;
    bool  mic, on, replay, cancel, out;                /* on：ai_begin 推了，正在发；out：有件活在工人手里 */
    pn_ring_t ring; uint8_t *ring_buf; pn_timer_t t_mic;
    vq_t  q; uint32_t got, sent;                       /* 收了几包；这个流发了几包，也是下一包的序号 */
    pn_p_ai_begin_t b;
    char  path[PN_S_URL]; pn_voice_done_fn done; void *arg; int acks;
    int64_t t0, moved;
} voice_t;

typedef struct {
    voice_t v[V_N]; uint8_t last_stream; int jobs;
    bool any, fast, save, stuck, off;                  /* stuck：有包发不出去，在等空位 */
    pn_timer_t t_tick, t_go;
    uint8_t pkt[VQ_PKT_MAX], fr[PN_FRAME_HDR + VQ_PKT_MAX];
} vo_t;

typedef struct { pn_core_t *c; const pn_port_t *p; int h; bool load; char path[PN_S_URL]; vq_t q; int err; } vjob_t;

static vo_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_voice); }
static void pump(pn_core_t *c, vo_t *s);
static void tick(pn_core_t *c, void *arg);
static void go_fire(pn_core_t *c, void *arg) { pump(c, arg); }

/* ==================== 一路的开头和结尾 ==================== */

/* 句柄 = 第几次用这一格 + 哪一格。格子再用时旧句柄就对不上了 */
static int handle(const vo_t *s, const voice_t *v) { return (int)v->gen << 4 | (int)(v - s->v + 1); }
static voice_t *find(vo_t *s, int h)
{
    const int i = (h & 15) - 1;
    return h > 0 && i >= 0 && i < V_N && s->v[i].st && s->v[i].gen == h >> 4 ? &s->v[i] : NULL;
}
/* 主人手里的句柄还算不算数 */
static voice_t *mine(vo_t *s, int h) { voice_t *v = find(s, h); return v && (v->st == V_LIVE || v->st == V_KEEP) ? v : NULL; }

static void hold(pn_core_t *c, vo_t *s)
{
    bool any = false, fast = false, save = s->jobs > 0;
    for (int i = 0; i < V_N; i++) {
        const voice_t *v = &s->v[i];
        any |= v->st != V_FREE; save |= v->st == V_SAVE;
        fast |= v->st && v->use != PN_MIC_LISTEN;      /* 字幕一开就是一两个小时，每秒才 3 KB，不值得一直占着快档 */
    }
    if (any != s->any) {
        s->any = any; pn_no_sleep(c, "voice", any);
        if (any) pn_timer_every(c, &s->t_tick, TICK_MS, tick, s); else pn_timer_stop(c, &s->t_tick);
    }
    if (fast != s->fast) { s->fast = fast; pn_link_fast(c, "voice", fast); }
    if (save != s->save) { s->save = save; pn_settling(c, "voice", save); }
}

static voice_t *take_slot(pn_core_t *c, vo_t *s, vst_t st, uint8_t use)
{
    for (int i = 0; i < V_N; i++) {
        voice_t *v = &s->v[i];
        if (v->st) continue;
        v->gen = (uint16_t)(v->gen + 1 ? v->gen + 1 : 1);
        v->st = st; v->use = use; v->t0 = v->moved = pn_now(c);
        return v;
    }
    return NULL;
}

/* 把采集线程放进来的取走 */
static void take(pn_core_t *c, vo_t *s, voice_t *v)
{
    uint32_t tag; int n;
    while (v->mic && (n = pn_ring_get(&v->ring, &tag, s->pkt, sizeof s->pkt)) != -1)
        if (n > 0 && vq_put(pn_port(c), &v->q, s->pkt, (uint16_t)n)) v->got++;
}

static void mic_off(pn_core_t *c, vo_t *s, voice_t *v)
{
    if (!v->mic) return;
    const pn_port_t *p = pn_port(c);
    pn_timer_stop(c, &v->t_mic);
    p->audio->mic_close(p->ctx, (pn_mic_use_t)v->use);           /* 返回以后采集线程就不再碰这个环 */
    take(c, s, v);
    v->mic = false;
    pn_del(c, v->ring_buf); v->ring_buf = NULL;
}

/* 这一路到头了。先收干净再告诉主人：它可能马上又开一路 */
static void over(pn_core_t *c, vo_t *s, voice_t *v, int err)
{
    const pn_voice_done_fn done = v->done; void *arg = v->arg; const uint16_t gen = v->gen;
    mic_off(c, s, v);
    vq_free(pn_port(c), &v->q);
    memset(v, 0, sizeof *v); v->gen = gen;
    hold(c, s);
    if (s->stuck) pn_timer_start(c, &s->t_go, 0, go_fire, s);    /* 堵着的也许就是它：重新算一遍，别让文件白等 */
    if (done) done(c, arg, err);
}

static uint32_t lost(voice_t *v) { return v->q.lost + (uint32_t)atomic_load(&v->ring.dropped); }
static void said(pn_core_t *c, voice_t *v, int err)
{
    if (v->use != PN_MIC_ASK || v->cancel) return;
    pn_trace(c, PN_T_PTT_END, !err, err ? err : (int32_t)(v->sent * PN_LIM_OPUS_FRAME_MS), (int32_t)lost(v));
}

/* ==================== 发 ==================== */

/* 补发的两条（ai_begin、ai_end）手机都确认了才算送到：主人要靠这个决定删不删文件 */
static void acked(pn_core_t *c, void *arg, int err)
{
    vo_t *s = S(c); voice_t *v = find(s, (int)(intptr_t)arg);
    if (!v || !v->replay) return;
    v->acks--;
    if (err || (v->st == V_ACK && !v->acks)) over(c, s, v, err);
}

static uint8_t new_stream(vo_t *s)
{
    for (;;) {
        bool used = false;
        s->last_stream = (uint8_t)(s->last_stream % 255 + 1);
        for (int i = 0; i < V_N; i++) used |= s->v[i].on && s->v[i].b.stream == s->last_stream;
        if (!used) return s->last_stream;
    }
}

/* 推 ai_begin，从攒着的第一包发起。每次都换一个流编号：手机凭它分清是不是上一次剩下的包 */
static int start(pn_core_t *c, vo_t *s, voice_t *v)
{
    v->b.stream = new_stream(s);
    int r = pn_push(c, pn_p_ai_begin_enc(&v->b), PN_P_AI_BEGIN_FLAGS, v->replay ? acked : NULL, (void *)(intptr_t)handle(s, v));
    if (r) return r;
    if (v->replay) v->acks++;
    v->on = true; v->sent = 0; v->moved = pn_now(c);
    vq_rewind(&v->q);
    return PN_OK;
}

static int send_one(pn_core_t *c, vo_t *s, voice_t *v)
{
    const int n = vq_peek(&v->q, s->pkt);
    while (v->q.cut < n) {
        uint16_t next = 0;
        const size_t k = pn_frame_cut(s->fr, PN_MIN(pn_bulk_max(c), sizeof s->fr), PN_MAGIC_VOICE, 0, v->b.stream, (uint16_t)v->sent, s->pkt, (uint16_t)n, v->q.cut, &next);
        int r = pn_bulk_send(c, s->fr, k);
        if (r) return r;
        v->q.cut = next;
    }
    vq_next(&v->q, v->use != PN_MIC_LISTEN);
    v->sent++; v->moved = pn_now(c);
    return PN_OK;
}

/* 都发完了：推 ai_end。ms 按发出去的包算，手机拿它数丢了几包（docs/02 §16） */
static void finish(pn_core_t *c, vo_t *s, voice_t *v)
{
    pn_p_ai_end_t e = { .ms = v->sent * PN_LIM_OPUS_FRAME_MS, .cancelled = v->cancel };
    PN_COPY(e.req_id, v->b.req_id);
    int r = pn_push(c, pn_p_ai_end_enc(&e), PN_P_AI_END_FLAGS, v->replay ? acked : NULL, (void *)(intptr_t)handle(s, v));
    if (r == PN_E_AGAIN) return;                                 /* 下一拍再推 */
    if (v->replay && !r) { v->acks++; v->on = false; v->st = V_ACK; return; }
    said(c, v, r);
    over(c, s, v, r);
}

/* 线还连着，却好久一包都送不出去。只送到一半的话不能当整句用：告诉手机不算 */
static void give_up(pn_core_t *c, vo_t *s, voice_t *v)
{
    pn_p_ai_end_t e = { .ms = v->sent * PN_LIM_OPUS_FRAME_MS, .cancelled = true };
    PN_COPY(e.req_id, v->b.req_id);
    PN_LOGW(c, "语音堵住了，从第 %u 包起没送出去", (unsigned)v->sent);
    pn_push(c, pn_p_ai_end_enc(&e), PN_P_AI_END_FLAGS, NULL, NULL);
    said(c, v, PN_E_TIMEOUT);
    over(c, s, v, PN_E_TIMEOUT);
}

/* 先说一句，再旁听，最后补发 */
static int rank(const voice_t *v) { return v->replay ? 2 : v->use == PN_MIC_LISTEN ? 1 : 0; }

static void pump(pn_core_t *c, vo_t *s)
{
    const bool was = s->stuck; int left = BURST;
    s->stuck = false;
    for (int k = 0; k < 3; k++) for (int i = 0; i < V_N && !s->stuck; i++) {
        voice_t *v = &s->v[i]; int r = PN_OK;
        if (!v->on || rank(v) != k) continue;
        while (v->q.left && left > 0 && !(r = send_one(c, s, v))) left--;
        if (r == PN_E_AGAIN || (!r && v->q.left)) s->stuck = true;
        else if (!r && v->st == V_SEND && !v->mic) finish(c, s, v);
    }
    if (s->stuck && left <= 0) pn_timer_start(c, &s->t_go, YIELD_MS, go_fire, s);
    if (was && !s->stuck) pn_xfer_kick(c);
}

bool pn_voice_pending(pn_core_t *c) { return S(c)->stuck; }
static void on_room(pn_core_t *c, void *arg) { pump(c, arg); }

/* ==================== 存盘和读回来 ==================== */

static void job_work(void *arg) { vjob_t *j = arg; j->err = j->load ? vq_load(j->p, &j->q, j->path) : vq_save(j->p, &j->q, j->path); }      /* [工人] */

static void loaded(pn_core_t *c, vo_t *s, voice_t *v)
{
    int r = pn_linked(c) ? start(c, s, v) : PN_E_LINK;
    if (!r) { v->st = V_SEND; pump(c, s); }
    else if (r != PN_E_AGAIN) over(c, s, v, r);                  /* AGAIN：下一拍再推 */
}

static void job_done(void *arg)
{
    vjob_t *j = arg; pn_core_t *c = j->c; vo_t *s = S(c); voice_t *v = find(s, j->h); const int err = j->err; const bool load = j->load;
    if (v && load && !err) { v->q = j->q; memset(&j->q, 0, sizeof j->q); }
    vq_free(j->p, &j->q); pn_del(c, j);
    s->jobs--; hold(c, s);
    if (!v) return;                                              /* 等的时候清空了，或者断线了 */
    v->out = false;
    if (load && !err) loaded(c, s, v); else over(c, s, v, err);
}

static int post(pn_core_t *c, vo_t *s, voice_t *v, bool load)
{
    vjob_t *j = pn_new(c, sizeof *j);
    if (!j) return PN_E_NOMEM;
    *j = (vjob_t){ .c = c, .p = pn_port(c), .h = handle(s, v), .load = load, .q = v->q };
    PN_COPY(j->path, v->path);
    int r = pn_job(c, PN_LANE_DATA, job_work, job_done, j);
    if (r) { pn_del(c, j); return r; }
    memset(&v->q, 0, sizeof v->q);                               /* 攒着的跟着活走 */
    v->out = true; s->jobs++; hold(c, s);
    return PN_OK;
}

static void store(pn_core_t *c, vo_t *s, voice_t *v)
{
    int r = v->q.n ? post(c, s, v, false) : PN_E_NOTFOUND;       /* 一包都没录到，没什么可存 */
    if (r && r != PN_E_AGAIN) over(c, s, v, r);
}

/* ==================== 走时间 ==================== */

static void tick(pn_core_t *c, void *arg)
{
    vo_t *s = arg; const int64_t now = pn_now(c);
    for (int i = 0; i < V_N; i++) {
        voice_t *v = &s->v[i];
        take(c, s, v);
        if (v->st == V_SAVE && !v->out && !v->mic) store(c, s, v);
        else if (v->st == V_LOAD && !v->out) loaded(c, s, v);
        else if (v->st == V_KEEP && now - v->moved >= KEEP_MS) { PN_LOGW(c, "断着线说的 %u 包没人要，丢掉", (unsigned)v->got); over(c, s, v, PN_E_LINK); }
        else if (v->st == V_SEND && now - v->moved >= STALL_MS) give_up(c, s, v);
    }
    pump(c, s);
}

static void mic_fire(pn_core_t *c, void *arg) { mic_off(c, S(c), arg); tick(c, S(c)); }

/* 松手了 */
static void release(pn_core_t *c, vo_t *s, voice_t *v)
{
    v->moved = pn_now(c);
    if (!v->mic || v->t_mic.on) return;
    if (v->use == PN_MIC_ASK) pn_timer_start(c, &v->t_mic, TAIL_MS, mic_fire, v); else mic_off(c, s, v);
}

/* ==================== 给别的模块 ==================== */

static void sink(void *u, const uint8_t *pkt, uint16_t n, uint32_t t_ms) { pn_ring_put(u, t_ms, pkt, n); }      /* [采集线程] */

int pn_voice_open(pn_core_t *c, pn_mic_use_t use)
{
    vo_t *s = S(c); const pn_port_t *p = pn_port(c);
    if (use != PN_MIC_ASK && use != PN_MIC_LISTEN) return PN_E_ARG;
    if (s->off || pn_wiping(c)) return PN_E_STATE;
    for (int i = 0; i < V_N; i++) {
        voice_t *o = &s->v[i];
        if (!o->mic || o->use != use) continue;
        if (o->st == V_LIVE) return PN_E_STATE;
        mic_off(c, s, o);                                        /* 上一句的尾巴还没录完又按下了：尾巴不等了 */
    }
    voice_t *v = take_slot(c, s, V_LIVE, (uint8_t)use);
    if (!v) return PN_E_AGAIN;
    int r = (v->ring_buf = pn_new(c, RING)) ? PN_OK : PN_E_NOMEM;
    if (!r) { pn_ring_init(&v->ring, v->ring_buf, RING); r = p->audio->mic_open(p->ctx, use, sink, &v->ring); }
    if (r) { pn_del(c, v->ring_buf); v->ring_buf = NULL; over(c, s, v, r); return r < 0 ? r : PN_E_IO; }
    v->mic = true;
    hold(c, s);
    return handle(s, v);
}

int pn_voice_send(pn_core_t *c, int h, pn_p_ai_begin_t *b)
{
    vo_t *s = S(c); voice_t *v = mine(s, h); const int64_t e = pn_epoch(c);
    if (!v || !b) return v ? PN_E_ARG : PN_E_STATE;
    if (!pn_linked(c)) return PN_E_LINK;
    b->at = e ? (e - (pn_now(c) - v->t0)) / 1000 : 0;            /* 开口的时候。没对过时就是 0 */
    v->b = *b;
    int r = start(c, s, v);
    b->stream = v->b.stream;
    if (!r) pump(c, s);
    return r;
}

int pn_voice_end(pn_core_t *c, int h, bool cancelled)
{
    vo_t *s = S(c); voice_t *v = mine(s, h);
    if (!v) return PN_E_STATE;
    if (cancelled) {
        mic_off(c, s, v);
        vq_free(pn_port(c), &v->q);
        v->cancel = true;
        if (v->on && pn_linked(c)) { v->st = V_SEND; v->moved = pn_now(c); finish(c, s, v); } else over(c, s, v, PN_OK);
        return PN_OK;
    }
    release(c, s, v);
    if (!v->on || !pn_linked(c)) { v->on = false; v->st = V_KEEP; return PN_E_LINK; }
    v->st = V_SEND;
    pump(c, s);
    return PN_OK;
}

uint32_t pn_voice_ms(pn_core_t *c, int h)
{
    vo_t *s = S(c); voice_t *v = mine(s, h);
    if (!v) return 0;
    take(c, s, v);
    return v->got * PN_LIM_OPUS_FRAME_MS;
}

int pn_voice_level(pn_core_t *c, int h)
{
    const pn_port_t *p = pn_port(c); const voice_t *v = mine(S(c), h);
    return v && v->mic ? PN_CLAMP((p->audio->mic_level(p->ctx) - LEVEL_LO) * 100 / (LEVEL_HI - LEVEL_LO), 0, 100) : 0;
}

int pn_voice_save(pn_core_t *c, int h, const char *path, pn_voice_done_fn done, void *arg)
{
    vo_t *s = S(c); voice_t *v = mine(s, h);
    if (!v) return PN_E_STATE;
    if (!path || !path[0] || strlen(path) >= sizeof v->path) return PN_E_ARG;
    release(c, s, v);
    v->st = V_SAVE; v->on = false; v->done = done; v->arg = arg;
    PN_COPY(v->path, path);
    hold(c, s);
    if (!v->mic) store(c, s, v);
    return PN_OK;
}

int pn_voice_replay(pn_core_t *c, const char *path, pn_p_ai_begin_t *b, pn_voice_done_fn done, void *arg)
{
    vo_t *s = S(c);
    if (!b || !path || !path[0] || strlen(path) >= PN_S_URL) return PN_E_ARG;
    if (s->off || pn_wiping(c)) return PN_E_STATE;
    if (!pn_linked(c)) return PN_E_LINK;
    voice_t *v = take_slot(c, s, V_LOAD, PN_MIC_OFF);
    if (!v) return PN_E_AGAIN;
    v->replay = true; v->b = *b;                                 /* at 是当时说话的时候，主人填好了 */
    PN_COPY(v->path, path);
    int r = post(c, s, v, true);
    if (r) { over(c, s, v, r); return r; }
    v->done = done; v->arg = arg;
    return PN_OK;
}

/* ==================== 模块 ==================== */

static int init(pn_core_t *c, void *st) { pn_bulk_on(c, PN_MAGIC_VOICE, NULL, on_room, st); return PN_OK; }

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    vo_t *s = st;
    if (b->id == PN_BUS_POWER_OFF) { s->off = true; return; }    /* 正在存的接着存完：占着 pn_settling */
    if (b->id == PN_BUS_WIPE) { for (int i = 0; i < V_N; i++) if (s->v[i].st) over(c, s, &s->v[i], PN_E_CANCELLED); return; }
    if (b->id != PN_BUS_SESSION || b->n) return;
    for (int i = 0; i < V_N; i++) {
        voice_t *v = &s->v[i];
        if (v->st == V_LIVE || v->st == V_KEEP) { v->on = false; vq_rewind(&v->q); }     /* 等主人连回来再发，或者松手时存下来 */
        else if (v->st && v->st != V_SAVE) { said(c, v, PN_E_LINK); over(c, s, v, PN_E_LINK); }
    }
}

const pn_module_t pn_mod_voice = { .name = "voice", .state_size = sizeof(vo_t), .init = init, .on_bus = on_bus };
