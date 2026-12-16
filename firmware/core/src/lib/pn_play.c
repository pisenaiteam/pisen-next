/*
 * pn_play.c —— 喇叭。同一时刻只放一路，后来的顶掉先来的。三种来源：
 *   手机发来的   play_begin，再从大数据通道收语音帧；
 *   别的模块给的 pn_play，一包一包来要；
 *   本机录音     play_rec，从录音盘一段一段读，能暂停、能跳。只给 lib 里的记录页用。
 *
 * 平台的播放器自己有两秒以上的缓冲，这里只管源源不断地喂、数丢了几包、决定什么时候算完。
 * 给平台的编号（aid）每开一次加一，和手机的 play_id 分开：手机会重复用编号，停掉的那一路晚到的事件也不能算在新的头上。
 */
#define PN_TAG "play"
#include "pn_lib_i.h"
#include <string.h>

#define PL_RING     (64u * 1024)                       /* 手机发来还没喂下去的。App 最多比实时早送 1.5 秒（docs/02 §16），这里能装 20 秒，短句一口气发完也装得下 */
#define PL_PKT      1275                               /* 一个 Opus 包最长多少字节（RFC 6716 §3.4） */
#define PL_TICK_MS  100                                /* 多久喂一次。平台缓冲至少 2 秒，慢一两拍听不出来 */
#define PL_BURST    64                                 /* 一次回调最多处理几包：约 4 秒的声音，先装满平台的缓冲 */
#define PL_SKIP     200                                /* 跳转时一次最多跳过几包：每页都要算校验，分几次做，不占住核心线程 */
#define PL_FIRST_MS 10000                              /* 说了要放，一直没来第一包。待样机定 */
#define PL_GAP_MS   5000                               /* 没有 play_end 又没新包：当它发完了。待样机定 */
#define PL_TAIL_MS  400                                /* play_end 走另一条通道，可能比最后几包先到（docs/02 §16 同一个数） */
#define PL_EOF_MS   10000                              /* 说完「没有了」以后，播放器最多多久该放完 */
#define PL_LOAD_MS  12000                              /* 本机录音：从按下到出声最多等多久（挂盘要试三次） */
#define PL_LOST_RUN 16                                 /* 一次最多补几包。丢得更多就直接接上，不放一长段空白 */
#define PL_TABLE_TRY 2                                 /* 段表读几次还不行就算了 */

typedef enum { SRC_NONE = 0, SRC_PHONE, SRC_FN, SRC_FILE } src_t;
typedef enum { GOT = 0, WAIT, SOON, END, BROKEN } pull_t;

typedef struct {
    pn_core_t *c;
    src_t src; uint8_t kind, pid, aid;
    bool open, started, got, ended, eof;               /* 播放器开着；出过声；来过包；不会再有包了；已经告诉播放器 */
    int64_t t0, t_first, t_start, t_rx, t_tail, t_eof, t_dry;
    uint16_t seq, lost; uint32_t under_n, under_ms, bad;
    uint8_t *mem; pn_ring_t ring;
    uint8_t pkt[PL_PKT]; int pkt_n;                    /* 取出来还没喂下去的一包。-1 = 没有，0 = 这里丢了一包 */
    pn_pkt_src_t fn; void *arg;
    pn_timer_t tick;

    struct {                                           /* 本机录音 */
        char id[PN_S_ID];                              /* 停下来也留着，接着放用 */
        uint32_t pos;                                  /* 停着时的位置 */
        uint32_t want; int want_seg;                   /* 要从哪开始；want_seg 0 = 还没查段表 */
        int seg; uint32_t at, fed, pkt_ms;             /* 手上是第几段；读到、喂到整场的第几毫秒 */
        uint8_t *cur, *nxt; uint32_t nxt_n; int nxt_seg;
        ogg_rd_t ogg;
        bool reading; uint8_t tries; uint32_t gen;
    } f;
} play_t;

static play_t *play(pn_core_t *c) { return pn_state(c, &pn_mod_play); }
static void tick(pn_core_t *c, void *a);
static pull_t file_pull(play_t *s);
static void file_free(play_t *s);

/* ==================== 开和停 ==================== */

static uint8_t volume(pn_core_t *c, uint8_t kind) { const pn_m_settings_t *v = pn_set(c); return kind == PNE_PLAY_KIND_CALL ? v->call_vol : v->vol; }

/* 现在这种声音能不能放。返回协议里的错误名，NULL = 能 */
static const char *refuse(pn_core_t *c, uint8_t kind)
{
    if (pn_wiping(c) || pn_ota_on(c)) return PN_ERR_BUSY;
    if (kind == PNE_PLAY_KIND_CALL) return NULL;       /* 用户选了在背夹上听通话，录着音、勿扰都照放。快没电了要不要收线，归 call 管 */
    if (pn_call_on(c)) return PN_ERR_IN_CALL;
    if (pn_rec_on(c)) return PN_ERR_RECORDING;         /* 放出来会录进去 */
    if (pn_batt_crit(c)) return PN_ERR_LOW_BATT;       /* 剩下的电只留给录音（pn_internal.h 的 pn_batt_crit） */
    if (kind == PNE_PLAY_KIND_REC) return pn_set(c)->dnd ? PN_ERR_DENIED : NULL;                        /* 夜间自己点开听是可以的 */
    if (kind == PNE_PLAY_KIND_REPLY && !pn_set(c)->say_reply) return PN_ERR_DENIED;
    return pn_quiet(c) ? PN_ERR_DENIED : NULL;
}
const char *play_why(pn_core_t *c)
{
    const char *e = refuse(c, PNE_PLAY_KIND_REC);
    return !e ? NULL : !strcmp(e, PN_ERR_RECORDING) ? "正在录音，录完再听" : !strcmp(e, PN_ERR_IN_CALL) ? "正在通话，打完再听" : !strcmp(e, PN_ERR_LOW_BATT) ? "电量太低，先接电源再听" : !strcmp(e, PN_ERR_DENIED) ? "勿扰开着，不出声" : "现在不能放，等一会儿";
}

static void dry_end(play_t *s) { if (s->t_dry) { s->under_ms += (uint32_t)(pn_now(s->c) - s->t_dry); s->t_dry = 0; } }
static void arm(play_t *s, uint32_t ms) { pn_timer_start(s->c, &s->tick, ms, tick, s); }

/* 放到整场的第几毫秒 */
static uint32_t file_pos(play_t *s)
{
    if (s->src != SRC_FILE) return s->f.pos;
    if (!s->open || !s->f.fed) return s->f.want;
    const pn_port_t *p = pn_port(s->c); int b = p->audio->play_buffered_ms(p->ctx);
    uint32_t left = b > 0 ? (uint32_t)b : 0;
    return PN_MAX(s->f.fed > left ? s->f.fed - left : 0, s->f.want);
}

static void touch(play_t *s) { pn_touch_page(s->c, PN_PG_RECORD); }

/* 这一路到此为止。st 是怎么完的；tell = 是手机的就告诉它 */
static void finish(play_t *s, pn_play_st_t st, int err, bool tell)
{
    pn_core_t *c = s->c; const pn_port_t *p = pn_port(c); src_t src = s->src;
    if (src == SRC_NONE) return;
    uint32_t pos = file_pos(s); int64_t now = pn_now(c);
    dry_end(s);
    if (s->open && (st == PN_PLAY_STOPPED || err)) p->audio->play_stop(p->ctx);          /* 平台自己说放完、放不了的，它已经关了 */
    if (src == SRC_PHONE) {
        if (s->kind == PNE_PLAY_KIND_REPLY && st != PN_PLAY_STOPPED) {
            if (s->started) pn_trace(c, PN_T_SAY_DONE, st == PN_PLAY_DONE, st == PN_PLAY_DONE ? (int32_t)(now - s->t_start) : err, (int32_t)s->under_n);
            else if (st == PN_PLAY_FAILED) pn_trace(c, PN_T_SAY_PLAY, false, err, 0);
        }
        if (s->kind == PNE_PLAY_KIND_CALL && !s->started && st == PN_PLAY_FAILED) pn_trace(c, PN_T_CALL_PLAY, false, err, 0);
        if (tell) {
            static const uint8_t ST[] = { [PN_PLAY_STARTED] = PNE_PLAY_ST_STARTED, [PN_PLAY_DONE] = PNE_PLAY_ST_DONE, [PN_PLAY_STOPPED] = PNE_PLAY_ST_STOPPED, [PN_PLAY_FAILED] = PNE_PLAY_ST_FAILED };
            pn_p_play_evt_t e = { .play_id = s->pid, .st = ST[st], .lost = s->lost, .has = PN_P_PLAY_EVT_HAS_LOST };
            pn_push(c, pn_p_play_evt_enc(&e), PN_P_PLAY_EVT_FLAGS, NULL, NULL);
        }
        pn_link_fast(c, "play", false);
    }
    if (s->under_n) pn_trace(c, PN_T_AUDIO_UNDERRUN, false, (int32_t)s->under_n, (int32_t)s->under_ms);
    if (st == PN_PLAY_FAILED || s->lost || s->bad) PN_LOGW(c, "放音 %u 结束（%d，%s）：丢 %u 包，坏 %u 帧，断 %u 次", s->aid, (int)st, pn_err_name(err), s->lost, (unsigned)s->bad, (unsigned)s->under_n);
    pn_timer_stop(c, &s->tick);
    pn_ring_clear(&s->ring);
    s->src = SRC_NONE; s->open = s->started = s->got = s->ended = s->eof = false; s->pkt_n = -1; s->fn = NULL; s->arg = NULL;
    s->aid++;
    if (src == SRC_FILE) {
        file_free(s);
        if (st == PN_PLAY_STOPPED) s->f.pos = pos; else { s->f.pos = 0; s->f.id[0] = 0; }
        if (st == PN_PLAY_FAILED) lib_note(c, "这段声音放不出来");
    }
    pn_bus(c, PN_BUS_PLAY, st, "");
    touch(s);
}

/* 前一路已经用 finish 收干净了 */
static void begin(play_t *s, src_t src, uint8_t kind)
{
    s->src = src; s->kind = kind; s->aid++;
    s->lost = 0; s->bad = s->under_n = s->under_ms = 0; s->t0 = pn_now(s->c); s->t_rx = s->t_dry = 0;
    pn_ring_clear(&s->ring);
    arm(s, PL_TICK_MS);
}

/* ==================== 喂 ==================== */

/* 第一包到手才开播放器：手机可能先说要放、过几秒才合成好，这段时间不该占着喇叭，也不该压着麦克风 */
static int dev_open(play_t *s)
{
    const pn_port_t *p = pn_port(s->c);
    if (s->open) return PN_OK;
    p->audio->volume(p->ctx, volume(s->c, s->kind));
    int r = p->audio->play_open(p->ctx, s->aid);
    s->open = !r;
    return r;
}

static pull_t pull(play_t *s)
{
    pn_core_t *c = s->c; int n;
    if (s->src == SRC_FILE) return file_pull(s);
    if (s->src == SRC_FN) {
        n = s->fn(c, s->arg, s->pkt, sizeof s->pkt);
        if (n == PN_E_AGAIN) return WAIT;
        if (n < 0 || n > PL_PKT) return BROKEN;
        if (!n) return END;
        s->pkt_n = n;
        return GOT;
    }
    n = pn_ring_get(&s->ring, NULL, s->pkt, sizeof s->pkt);
    if (n < 0) return s->ended && pn_now(c) >= s->t_tail ? END : WAIT;
    s->pkt_n = n;
    return GOT;
}

static void pump(play_t *s)
{
    const pn_port_t *p = pn_port(s->c); uint32_t next = PL_TICK_MS;
    if (s->started && !s->ended && !s->eof && !s->t_dry && p->audio->play_buffered_ms(p->ctx) <= 0) { s->t_dry = pn_now(s->c); s->under_n++; }       /* 接不上了。已经说过没有了、只是在等尾巴的不算 */
    for (int i = 0; i < PL_BURST && s->src != SRC_NONE && !s->eof; i++) {
        if (s->pkt_n < 0) {
            pull_t g = pull(s);
            if (g == WAIT) break;
            if (g == SOON) { next = 1; break; }
            if (g == BROKEN) { finish(s, PN_PLAY_FAILED, PN_E_IO, true); return; }
            if (g == END) {
                if (!s->open) { finish(s, s->src == SRC_FILE ? PN_PLAY_FAILED : PN_PLAY_DONE, s->src == SRC_FILE ? PN_E_NOTFOUND : PN_OK, true); return; }     /* 一包都没有 */
                p->audio->play_eof(p->ctx, s->aid);
                s->eof = true; s->t_eof = pn_now(s->c); dry_end(s);
                break;
            }
        }
        int r = dev_open(s);
        if (!r) r = p->audio->play_feed(p->ctx, s->aid, s->pkt, (uint16_t)s->pkt_n);
        if (r == PN_E_AGAIN) break;                    /* 满了，包留着下次再喂 */
        if (r == PN_E_ARG) { s->lost++; s->pkt_n = -1; continue; }                          /* 这一包解不开 */
        if (r) { finish(s, PN_PLAY_FAILED, r, true); return; }
        s->pkt_n = -1;
        if (s->src == SRC_FILE) s->f.fed = s->f.pkt_ms;
        dry_end(s);
    }
    if (s->src != SRC_NONE) arm(s, next);
}

static void tick(pn_core_t *c, void *a)
{
    play_t *s = a; int64_t now = pn_now(c);
    if (s->src == SRC_PHONE && !s->ended && now - (s->got ? s->t_rx : s->t0) >= (s->got ? PL_GAP_MS : PL_FIRST_MS)) {
        PN_LOGW(c, "手机没再发声音过来，当它发完了");
        s->ended = true; s->t_tail = now;
        if (!s->got) { finish(s, PN_PLAY_FAILED, PN_E_TIMEOUT, true); return; }
    }
    if (s->src == SRC_FILE && !s->started && now - s->t0 >= PL_LOAD_MS) { finish(s, PN_PLAY_FAILED, PN_E_TIMEOUT, true); return; }
    if (s->eof && now - s->t_eof >= PL_EOF_MS) { finish(s, PN_PLAY_FAILED, PN_E_TIMEOUT, true); return; }
    pump(s);
}

/* ==================== 手机发来的 ==================== */

static int op_begin(pn_core_t *c, void *st, pn_rpc_t *r)
{
    play_t *s = st; pn_q_play_begin_t q;
    PN_DEC(r, play_begin, &q);
    if (!pn_enum_known(PN_EN_PLAY_KIND, pn_js(r->req, "kind", ""))) { r->field = "kind"; return PN_E_ARG; }
    if ((r->err = refuse(c, q.kind)) != NULL) return PN_E_STATE;
    finish(s, PN_PLAY_STOPPED, 0, !(s->src == SRC_PHONE && s->pid == q.play_id));            /* 同一个编号重新开始：别告诉它「停了」，它会以为是新的这一路 */
    begin(s, SRC_PHONE, q.kind);
    s->pid = q.play_id;
    pn_link_fast(c, "play", true);
    return PN_OK;
}
static int op_end(pn_core_t *c, void *st, pn_rpc_t *r)
{
    play_t *s = st; pn_q_play_end_t q;
    PN_DEC(r, play_end, &q);
    if (s->src == SRC_PHONE && s->pid == q.play_id && !s->ended) { s->ended = true; s->t_tail = pn_now(c) + PL_TAIL_MS; }
    return PN_OK;                                      /* 这一路已经停了也算收到 */
}
static int op_stop(pn_core_t *c, void *st, pn_rpc_t *r) { (void)st; (void)r; pn_play_stop(c); return PN_OK; }

/* 一帧一个 Opus 包。序号跳了就是丢了，不等；重复的、更旧的不要（docs/02 §2） */
static void rx(pn_core_t *c, void *arg, const pn_fhdr_t *h, const uint8_t *body, uint16_t n)
{
    play_t *s = arg; int gap = 0;
    if (s->src != SRC_PHONE || h->id != s->pid || s->eof) return;                            /* 停掉的那一路还在路上的 */
    if ((h->flags & (PN_F_FIRST | PN_F_LAST)) != (PN_F_FIRST | PN_F_LAST) || h->total != n || !n || n > PL_PKT) { s->bad++; return; }
    if (s->got) {
        int d = (int16_t)(uint16_t)(h->seq - s->seq);
        if (d <= 0) { s->bad++; return; }
        gap = d - 1;
    } else { s->got = true; s->t_first = pn_now(c); }
    s->seq = h->seq; s->t_rx = pn_now(c);
    s->lost = (uint16_t)PN_MIN(s->lost + gap, 0xFFFF);
    for (int i = 0; i < PN_MIN(gap, PL_LOST_RUN); i++) pn_ring_put(&s->ring, 0, "", 0);
    if (!pn_ring_put(&s->ring, 0, body, n) && s->lost < 0xFFFF) s->lost++;                   /* 满了：丢新来的 */
    pump(s);
}

/* ==================== 公开的函数 ==================== */

int pn_play(pn_core_t *c, uint8_t kind, pn_pkt_src_t src, void *arg)
{
    play_t *s = play(c);
    if (!src || kind >= PNE_PLAY_KIND__N) return PN_E_ARG;
    if (refuse(c, kind)) return PN_E_STATE;
    finish(s, PN_PLAY_STOPPED, 0, true);
    begin(s, SRC_FN, kind);
    s->fn = src; s->arg = arg;
    uint8_t id = s->aid;
    pump(s);
    return id;
}
void pn_play_stop(pn_core_t *c) { finish(play(c), PN_PLAY_STOPPED, 0, true); }
bool pn_playing(pn_core_t *c) { return play(c)->src != SRC_NONE; }

/* ==================== 本机录音 ==================== */

typedef struct { play_t *s; uint32_t gen; int seg, r; bool ran; char dir[PN_S_URL]; uint8_t *buf; uint32_t n; } rd_t;
static void rd_work(void *v) { rd_t *j = v; j->ran = true; j->r = w_read_seg(pn_port(j->s->c), j->dir, j->seg, &j->buf, &j->n); }
static void rd_done(void *v)
{
    rd_t *j = v; play_t *s = j->s; pn_core_t *c = s->c;
    s->f.reading = false;
    if (j->ran && j->r) fsm_fault(c, j->r, FS_OP_READ);
    if (j->gen == s->f.gen && s->src == SRC_FILE) {
        if (j->r) { PN_LOGW(c, "第 %d 段读不出来：%s", j->seg, pn_err_name(j->r)); j->n = 0; }       /* 跳过这一段，接着放后面的 */
        pn_del(c, s->f.nxt); s->f.nxt = j->buf; s->f.nxt_n = j->n; s->f.nxt_seg = j->seg; j->buf = NULL;
        pump(s);
    }
    pn_del(c, j->buf); pn_del(c, j);
}
static int file_read(play_t *s, int seg)
{
    pn_core_t *c = s->c; const lib_rec_t *e = lib_get(c, s->f.id); rd_t *j;
    if (s->f.reading) return PN_OK;                    /* 一次只读一段 */
    if (!e || !lib_has_audio(e)) return PN_E_NOTFOUND;
    if (!(j = pn_new(c, sizeof *j))) return PN_E_NOMEM;
    j->s = s; j->gen = s->f.gen; j->seg = seg; j->r = PN_E_IO;
    int r = lib_path(j->dir, e) ? pn_sd_job(c, rd_work, rd_done, j) : PN_E_NOTFOUND;
    if (r) { pn_del(c, j); return r; }
    s->f.reading = true;
    return PN_OK;
}
static void file_free(play_t *s)
{
    pn_del(s->c, s->f.cur); pn_del(s->c, s->f.nxt);
    s->f.cur = s->f.nxt = NULL; s->f.seg = s->f.nxt_seg = s->f.want_seg = 0; s->f.fed = 0; s->f.gen++;
}

static int seg_from(const lib_segs_t *t, int k) { while (k <= t->n && !t->s[k - 1].bytes) k++; return k <= t->n ? k : 0; }
static int seg_at(const lib_segs_t *t, uint32_t ms) { for (int k = seg_from(t, 1); k; k = seg_from(t, k + 1)) if (t->s[k - 1].t0_ms + t->s[k - 1].dur_ms > ms) return k; return 0; }

static pull_t file_pull(play_t *s)
{
    pn_core_t *c = s->c; const lib_segs_t *t;
    for (int skip = 0;;) {
        if (s->f.seg) {
            int n = ogg_next(&s->f.ogg, s->pkt, sizeof s->pkt);
            if (n > 0) {
                s->f.at += ogg_pkt_ms(s->pkt, n);
                if (s->f.at <= s->f.want) { if (++skip >= PL_SKIP) return SOON; continue; }      /* 还没到要跳的地方 */
                s->pkt_n = n; s->f.pkt_ms = s->f.at;
                return GOT;
            }
            pn_del(c, s->f.cur); s->f.cur = NULL;
            s->f.want_seg = s->f.seg + 1; s->f.seg = 0;
        }
        if (!(t = lib_segs(c, s->f.id))) return s->f.tries > PL_TABLE_TRY ? BROKEN : WAIT;       /* 读好了会有 PN_BUS_REC_CHANGED */
        int k = s->f.want_seg ? seg_from(t, s->f.want_seg) : seg_at(t, s->f.want);
        if (!k) return END;
        s->f.want_seg = k;
        if (s->f.nxt_seg != k) {
            int r = file_read(s, k);
            return r && r != PN_E_AGAIN && r != PN_E_NOMEM ? BROKEN : WAIT;
        }
        s->f.cur = s->f.nxt; s->f.nxt = NULL; s->f.nxt_seg = 0; s->f.seg = k; s->f.at = t->s[k - 1].t0_ms;
        ogg_open(&s->f.ogg, s->f.cur, s->f.nxt_n);
        if ((k = seg_from(t, k + 1)) != 0) file_read(s, k);                                      /* 一段 60 秒，现在就把下一段备好；没排上也不要紧，用到时还会再读 */
    }
}

int play_rec(pn_core_t *c, const char *id, uint32_t pos)
{
    play_t *s = play(c); const lib_rec_t *e = lib_get(c, id); const lib_segs_t *t;
    if (!e || e->del || !lib_on_sd(e) || !lib_has_audio(e)) return PN_E_NOTFOUND;
    if (play_why(c)) return PN_E_STATE;
    int r = fsm_why(c);
    if (r) return r;
    if (e->r.dur_ms && pos >= e->r.dur_ms) pos = 0;    /* 停在最后：从头来 */
    if (s->src == SRC_FILE && !strcmp(s->f.id, id)) {  /* 跳着听：播放器里攒着的不要了，手上这一段还用得着就留着 */
        const pn_port_t *p = pn_port(c);
        if (s->open) { p->audio->play_stop(p->ctx); s->aid++; }
        s->open = s->started = s->eof = false; s->pkt_n = -1; s->t_dry = 0; s->t0 = pn_now(c); s->f.want = pos; s->f.fed = 0;
        t = lib_segs(c, id);
        if (s->f.seg && t && seg_at(t, pos) == s->f.seg) { ogg_open(&s->f.ogg, s->f.cur, s->f.ogg.n); s->f.at = t->s[s->f.seg - 1].t0_ms; }
        else { pn_del(c, s->f.cur); s->f.cur = NULL; s->f.seg = s->f.want_seg = 0; }
    } else {
        finish(s, PN_PLAY_STOPPED, 0, true);
        begin(s, SRC_FILE, PNE_PLAY_KIND_REC);
        PN_COPY(s->f.id, id); s->f.want = pos; s->f.want_seg = 0; s->f.tries = 0;
    }
    touch(s);
    pump(s);
    return PN_OK;
}
void play_rec_pause(pn_core_t *c) { play_t *s = play(c); if (s->src == SRC_FILE) finish(s, PN_PLAY_STOPPED, 0, true); }
void play_rec_drop(pn_core_t *c, const char *id)
{
    play_t *s = play(c);
    if (!s->c || !s->f.id[0] || (id && strcmp(id, s->f.id))) return;
    play_rec_pause(c);
    s->f.id[0] = 0; s->f.pos = 0;
    touch(s);
}
void play_rec_get(pn_core_t *c, play_rec_t *o)
{
    play_t *s = play(c); const lib_rec_t *e = s->f.id[0] ? lib_get(c, s->f.id) : NULL;
    memset(o, 0, sizeof *o);
    if (!e) return;
    PN_COPY(o->id, s->f.id);
    o->on = s->src == SRC_FILE; o->paused = !o->on; o->loading = o->on && !s->started;
    o->dur_ms = e->r.dur_ms; o->pos_ms = PN_MIN(file_pos(s), e->r.dur_ms);
}

/* ==================== 模块 ==================== */

static int init(pn_core_t *c, void *st)
{
    play_t *s = st;
    if (!(s->mem = pn_new(c, PL_RING))) return PN_E_NOMEM;
    s->c = c; s->pkt_n = -1;
    pn_ring_init(&s->ring, s->mem, PL_RING);
    pn_rpc_on(c, PN_OP_PLAY_BEGIN, op_begin, s); pn_rpc_on(c, PN_OP_PLAY_END, op_end, s); pn_rpc_on(c, PN_OP_PLAY_STOP, op_stop, s);
    pn_bulk_on(c, PN_MAGIC_VOICE, rx, NULL, s);
    return PN_OK;
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    play_t *s = st;
    if (ev->type != PN_EV_PLAY || s->src == SRC_NONE || !s->open || ev->u.play.id != s->aid) return;
    if (ev->u.play.st != PN_PLAY_STARTED) { finish(s, ev->u.play.st, ev->u.play.st == PN_PLAY_FAILED ? PN_E_IO : PN_OK, true); return; }
    if (s->started) return;
    s->started = true; s->t_start = pn_now(c);
    if (s->src == SRC_PHONE) {
        if (s->kind == PNE_PLAY_KIND_REPLY) pn_trace(c, PN_T_SAY_PLAY, true, (int32_t)(s->t_start - s->t_first), 0);
        if (s->kind == PNE_PLAY_KIND_CALL) pn_trace(c, PN_T_CALL_PLAY, true, 0, 0);
        pn_p_play_evt_t e = { .play_id = s->pid, .st = PNE_PLAY_ST_STARTED };
        pn_push(c, pn_p_play_evt_enc(&e), PN_P_PLAY_EVT_FLAGS, NULL, NULL);
    }
    pn_bus(c, PN_BUS_PLAY, PN_PLAY_STARTED, "");
    touch(s);
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    play_t *s = st;
    switch (b->id) {
    case PN_BUS_WIPE: finish(s, PN_PLAY_STOPPED, 0, true); file_free(s); s->f.id[0] = 0; s->f.pos = 0; memset(s->mem, 0, PL_RING); memset(s->pkt, 0, sizeof s->pkt); return;
    case PN_BUS_POWER_OFF: finish(s, PN_PLAY_STOPPED, 0, true); return;
    case PN_BUS_SETTINGS:
        if (s->open) { const pn_port_t *p = pn_port(c); p->audio->volume(p->ctx, volume(c, s->kind)); }
        break;
    case PN_BUS_SESSION: if (!b->n && s->src == SRC_PHONE && !s->ended) { s->ended = true; s->t_tail = pn_now(c); } return;       /* 断了：手上有的放完就算完 */
    case PN_BUS_REC_CHANGED: if (s->src == SRC_FILE && !strcmp(b->s, s->f.id)) { if (!s->f.seg && !lib_segs_busy(c, s->f.id) && !lib_segs(c, s->f.id)) s->f.tries++; pump(s); } return;      /* 还在读的时候来的是别的变化（传了百分之几），不算读失败 */
    case PN_BUS_REC: case PN_BUS_CALL: case PN_BUS_QUIET: case PN_BUS_BATT: break;
    default: return;
    }
    /* 情况变了：开始录音、来电、勿扰、夜间、快没电。正在放的还能不能放，用同一把尺子再量一次 */
    if (s->src == SRC_NONE || !refuse(c, s->kind)) return;
    if (s->src == SRC_FILE) { const char *w = play_why(c); if (w) lib_note(c, w); }
    finish(s, PN_PLAY_STOPPED, 0, true);
}

const pn_module_t pn_mod_play = { .name = "play", .state_size = sizeof(play_t), .init = init, .on_ev = on_ev, .on_bus = on_bus };
