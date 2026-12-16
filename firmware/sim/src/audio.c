/*
 * audio.c —— 四颗麦、喇叭、Opus。
 *
 * 编码参数和 p4/components/plat_audio 一样：16 kHz 单声道、60 ms 一包、24 kbps、VOIP、复杂度 0、VBR。
 * 喇叭说话时压住哪几个用途、攒多少才开口、断流怎么办，规矩和数也取自那里。
 * 没做的：自动增益、挑最响的一颗麦、限幅、功率限制。送进来多响，录下来就多响。
 *
 * 一个线程，每 20 ms 一拍（背夹的时间，会被一步步拨快）：先放，再收。
 * 喇叭放过的按时刻记在一个环里，/spk.wav 来取。
 */
#include <math.h>
#include <opus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pn_internal.h"
#include "sim_io.h"

#define FS        16000
#define PER_MS    (FS / 1000)
#define TICK_MS   20
#define TICK_N    (PER_MS * TICK_MS)
#define PKT_MS    60
#define PKT_N     (PER_MS * PKT_MS)
#define LATE_MS   3000                  /* 落后不到这么多就补上；再多是时间被直接拨过去了，从现在接着来 */
#define TAIL_MS   200                   /* 喇叭停下后，旁听再等这么久 */
#define SPK_N     (FS * 300)            /* 喇叭记最近 5 分钟 */

#define AHEAD_MS  300                   /* 攒够这么多才开口，每断流一次多攒 150 */
#define AHEAD_STEP 150
#define AHEAD_MAX 900
#define WAIT_MS   8000
#define BAD_MAX   8
#define PKT_MAX   1500
#define QUEUE_MAX 32768                 /* 排着的包最多占多少字节 */
#define PCM_N     (PER_MS * 240)
#define EDGE_N    (PER_MS * 5)
#define FADE_N    (PER_MS * 30)
#define TONES     8
#define TONE_DB   (-9)

#define HOLD(u)   (1u << (u))

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static sim_loop_t s_loop;
static pthread_t s_th;
static atomic_bool s_stop;
static int64_t s_next;                  /* 下一拍；0 = 没人用，停着 */

static float undb(float db) { return powf(10, db / 20); }
static int16_t s16(float v) { return (int16_t)(v >= 1 ? 32767 : v <= -1 ? -32768 : lrintf(v * 32767)); }
static float dbfs(double sum, int n) { double ms = n ? sum / n : 0; return ms < 1e-10 ? -96 : fmaxf(-96, 10 * log10f((float)ms)); }

/* ==================== 麦 ==================== */

static struct { pn_opus_sink_t fn; void *u; uint32_t base; bool started; } s_out[PN_MIC_LISTEN + 1];
static int16_t *s_q;                    /* 控制接口送来的。开着麦才往外走，所以先送后按键也听得到第一个字 */
static size_t s_q_n, s_q_r;
static bool s_q_loop;
static OpusEncoder *s_enc;
static uint8_t s_sil[64];
static int s_sil_n;
static int16_t s_frame[PKT_N];
static int s_fill;
static uint32_t s_held, s_no;           /* 凑着的这一包里哪些用途被压过；第几包 */
static double s_lv[100 / TICK_MS];
static int s_lv_i, s_level = -96;
static bool s_ears = true;              /* 至少有一颗麦能用 */

static uint32_t uses(void) { uint32_t m = 0; for (int u = PN_MIC_REC; u <= PN_MIC_LISTEN; u++) if (s_out[u].fn) m |= HOLD(u); return m; }

/* 一颗麦实际录到的：声音、它自己的底噪（规格书 −91 dBFS 上下）、它的毛病 */
static void one_mic(int ch, int64_t t, const float *src, float *out)
{
    static _Thread_local uint32_t rnd = 0x9E3779B9;
    sim_fmode_t m = sim_fault((sim_part_t)(SIM_P_MIC1 + ch));
    bool dead = m == SIM_F_DEAD || (m == SIM_F_FLAKY && t / 500 % 3 == 2);
    float gain = m == SIM_F_WEAK ? 0.05f : 1, hiss = m == SIM_F_NOISY ? 0.02f : 4.5e-5f;
    for (int i = 0; i < TICK_N; i++) {
        rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5;
        out[i] = dead ? 0 : s16(src[i] * gain + hiss * ((float)(rnd >> 8) / 8388608.0f - 1)) / 32768.0f;
    }
}

/* 四颗平均。坏的那几颗不算进来（真机也会把它们剔掉）；全坏了就有什么算什么 */
static bool mix(int64_t t, const float *src, float *x)
{
    float one[TICK_N];
    int good = 0, n = 0;
    for (int c = 0; c < 4; c++) good += sim_fault((sim_part_t)(SIM_P_MIC1 + c)) == SIM_F_NONE;
    memset(x, 0, TICK_N * sizeof *x);
    for (int c = 0; c < 4; c++) {
        sim_fmode_t m = sim_fault((sim_part_t)(SIM_P_MIC1 + c));
        if (m == SIM_F_DEAD || (good && m != SIM_F_NONE)) continue;
        one_mic(c, t, src, one);
        for (int i = 0; i < TICK_N; i++) x[i] += one[i];
        n++;
    }
    for (int i = 0; i < TICK_N && n; i++) x[i] /= (float)n;
    return n > 0;
}

static void hear(int64_t t, uint32_t held)
{
    float src[TICK_N], x[TICK_N];
    for (int i = 0; i < TICK_N; i++) {
        if (s_q_r == s_q_n && s_q_loop) s_q_r = 0;
        src[i] = s_q_r < s_q_n ? s_q[s_q_r++] / 32768.0f : 0;
    }
    s_ears = mix(t, src, x);
    double sum = 0;
    for (int i = 0; i < TICK_N; i++) sum += (double)x[i] * x[i];
    s_lv[s_lv_i++ % PN_ARRAY_LEN(s_lv)] = sum;
    sum = 0;
    for (size_t i = 0; i < PN_ARRAY_LEN(s_lv); i++) sum += s_lv[i];
    s_level = uses() & ~held ? (int)lrintf(dbfs(sum, (int)PN_ARRAY_LEN(s_lv) * TICK_N)) : -96;

    for (int i = 0; i < TICK_N; i++) s_frame[s_fill + i] = s16(x[i]);
    s_held |= held;
    if ((s_fill += TICK_N) < PKT_N) return;

    uint8_t pkt[1275];
    int n = uses() & ~s_held ? opus_encode(s_enc, s_frame, PKT_N, pkt, sizeof pkt) : 0;
    for (int u = PN_MIC_REC; u <= PN_MIC_LISTEN; u++) {
        if (!s_out[u].fn) continue;
        if (!s_out[u].started) { s_out[u].started = true; s_out[u].base = s_no; }
        bool real = n > 0 && !(s_held & HOLD(u));
        s_out[u].fn(s_out[u].u, real ? pkt : s_sil, (uint16_t)(real ? n : s_sil_n), (s_no - s_out[u].base) * PKT_MS);     /* 拿着锁叫：mic_close 返回以后就不会再有 */
    }
    s_no++;
    s_fill = 0; s_held = 0;
}

void sim_mic_push(const int16_t *pcm, size_t n, bool clear, int loop)
{
    pthread_mutex_lock(&s_mu);
    if (!s_q_loop) { memmove(s_q, s_q + s_q_r, (s_q_n -= s_q_r) * sizeof *s_q); s_q_r = 0; }      /* 听过的扔掉；循环时整段都要留着 */
    if (clear) s_q_n = s_q_r = 0;
    s_q = realloc(s_q, (s_q_n + n + 1) * sizeof *s_q);
    memcpy(s_q + s_q_n, pcm, n * sizeof *pcm);
    s_q_n += n;
    if (loop >= 0) s_q_loop = loop > 0;
    pthread_mutex_unlock(&s_mu);
}

int sim_mic_test(int ch, float *noise_db, float *signal_db)
{
    float quiet[TICK_N] = { 0 }, beep[TICK_N], x[TICK_N];
    double a = 0, b = 0;
    for (int i = 0; i < TICK_N; i++) beep[i] = 0.1f * sinf(6.2831853f * 1000 * (float)i / FS);
    for (int k = 0; k < 50; k++) {                                  /* 一秒 */
        one_mic(ch, k * TICK_MS, quiet, x);
        for (int i = 0; i < TICK_N; i++) a += (double)x[i] * x[i];
        one_mic(ch, k * TICK_MS, beep, x);
        for (int i = 0; i < TICK_N; i++) b += (double)x[i] * x[i];
    }
    *noise_db = dbfs(a, 50 * TICK_N);
    *signal_db = dbfs(b, 50 * TICK_N);
    return b > 0 ? PN_OK : PN_E_IO;                                 /* 一动不动 = 这颗麦没数据 */
}

/* ==================== 喇叭 ==================== */

typedef struct pkt { struct pkt *next; uint16_t n, ms; uint8_t d[]; } pkt_t;
enum { IDLE = 0, WAIT /* 攒数据 */, PLAY, FADE /* 被喊停，正在渐弱 */ };

static struct {
    int st;
    uint8_t id;
    bool eof, spoke;                    /* spoke：这一段出过声了，断流的空当也算还在说 */
    pkt_t *q, **q_end;
    size_t q_bytes;
    int q_ms, ahead, wait, bad_run, last_ms;
    int16_t pcm[PCM_N];
    int pcm_n;
    float env, step;
    uint32_t starves, lost, bad;        /* 累计 */
} s_pl = { .q_end = &s_pl.q };
static OpusDecoder *s_dec;
static int64_t s_quiet_at = INT64_MIN / 2;     /* 最近一次说完的时刻 */
static int s_vol;                              /* 开机后核心会来设；没人设就是静音，和真机一样 */
static struct { uint16_t hz, ms; } s_tone[TONES];
static int s_tone_n, s_tone_i;

static pn_ev_t s_ev[16];                       /* 要报告的先攒着，放开锁再投：核心可能正等着这把锁 */
static int s_ev_n;
static void say(pn_play_st_t st)
{
    if (s_ev_n == PN_ARRAY_LEN(s_ev)) return;
    s_ev[s_ev_n] = (pn_ev_t){ .type = PN_EV_PLAY };
    s_ev[s_ev_n].u.play.id = s_pl.id;
    s_ev[s_ev_n++].u.play.st = st;
}

static bool speaking(void) { return s_pl.st >= PLAY || (s_pl.st == WAIT && s_pl.spoke); }

static void finish(int64_t t, pn_play_st_t st)
{
    if (speaking()) s_quiet_at = t;
    say(st);
    while (s_pl.q) { pkt_t *p = s_pl.q; s_pl.q = p->next; free(p); }
    s_pl.q_end = &s_pl.q;
    s_pl.st = IDLE; s_pl.q_bytes = 0; s_pl.q_ms = s_pl.pcm_n = 0;
}

static void decode(int64_t t)
{
    while (s_pl.q && s_pl.pcm_n + s_pl.q->ms * PER_MS <= PCM_N) {
        pkt_t *p = s_pl.q;
        if (!(s_pl.q = p->next)) s_pl.q_end = &s_pl.q;
        s_pl.q_bytes -= p->n + 4u;
        s_pl.q_ms -= p->ms;
        int n = opus_decode(s_dec, p->n ? p->d : NULL, p->n, s_pl.pcm + s_pl.pcm_n, p->n ? PCM_N - s_pl.pcm_n : p->ms * PER_MS, 0);
        free(p);
        if (n > 0) { s_pl.pcm_n += n; s_pl.bad_run = 0; continue; }
        s_pl.bad++;
        if (++s_pl.bad_run >= BAD_MAX) { finish(t, PN_PLAY_FAILED); return; }
    }
}

static void play(int64_t t, float *x)
{
    decode(t);
    bool ended = s_pl.eof && !s_pl.q;
    if (s_pl.st == WAIT) {
        if (s_pl.pcm_n && (s_pl.eof || s_pl.pcm_n / PER_MS + s_pl.q_ms >= s_pl.ahead)) {
            s_pl.st = PLAY; s_pl.env = 0; s_pl.step = 1.0f / EDGE_N;
            if (!s_pl.spoke) say(PN_PLAY_STARTED);
            s_pl.spoke = true;
        } else if (ended) finish(t, PN_PLAY_DONE);                  /* 一包都没有就说完了 */
        else if ((s_pl.wait += TICK_MS) > WAIT_MS) finish(t, PN_PLAY_FAILED);
    }
    if (s_pl.st != PLAY && s_pl.st != FADE) return;

    int m = s_pl.pcm_n < TICK_N ? s_pl.pcm_n : TICK_N;
    for (int i = 0; i < m; i++) {
        s_pl.env = fminf(1, fmaxf(0, s_pl.env + s_pl.step));
        x[i] += s_pl.env * s_pl.pcm[i] / 32768.0f;
    }
    memmove(s_pl.pcm, s_pl.pcm + m, (size_t)(s_pl.pcm_n -= m) * sizeof *s_pl.pcm);
    if (s_pl.st == FADE) { if (s_pl.env <= 0 || !s_pl.pcm_n) finish(t, PN_PLAY_STOPPED); }
    else if (ended) { if (!s_pl.pcm_n) finish(t, PN_PLAY_DONE); }
    else if (s_pl.pcm_n < TICK_N && !s_pl.q) {                      /* 断流：停下来多攒一点再说 */
        s_pl.st = WAIT; s_pl.wait = 0; s_pl.starves++;
        s_pl.ahead = PN_MIN(s_pl.ahead + AHEAD_STEP, AHEAD_MAX);
    }
}

static void tones(float *x)
{
    for (int i = 0; i < TICK_N && s_tone_n; i++) {
        int n = s_tone[0].ms * PER_MS, e = PN_MIN(s_tone_i, n - 1 - s_tone_i);
        float a = undb(TONE_DB) * (e < EDGE_N ? (float)e / EDGE_N : 1);
        if (s_tone[0].hz) x[i] += a * sinf(6.2831853f * (float)(s_tone_i * s_tone[0].hz % FS) / FS);
        if (++s_tone_i >= n) { s_tone_i = 0; memmove(s_tone, s_tone + 1, (size_t)--s_tone_n * sizeof *s_tone); }
    }
}

/* 音量 → 分贝，表同 pau_spk.c */
static float volume_db(int pct)
{
    static const struct { int p, db; } K[] = { { 1, -32 }, { 20, -22 }, { 50, -11 }, { 100, 0 } };
    int i = 1;
    while (pct > K[i].p) i++;
    return K[i - 1].db + (float)((K[i].db - K[i - 1].db) * (pct - K[i - 1].p)) / (float)(K[i].p - K[i - 1].p);
}

static int16_t *s_spk;
static int64_t s_spk_end;                       /* 记到哪了：从开机起第几个样点 */

static void record(int64_t t, const float *x)   /* 这一拍是 [t − 20, t) */
{
    int64_t at = (t - TICK_MS) * PER_MS;
    sim_fmode_t m = sim_fault(SIM_P_SPK);
    float g = s_vol ? undb(volume_db(s_vol)) : 0;
    if (m == SIM_F_DEAD || (m == SIM_F_FLAKY && t / 500 % 3 == 2)) g = 0;
    if (m == SIM_F_WEAK) g *= 0.1f;
    for (int64_t i = s_spk_end > at - SPK_N ? s_spk_end : at - SPK_N; i < at; i++) s_spk[i % SPK_N] = 0;       /* 没放东西的那段是静音 */
    for (int i = 0; i < TICK_N; i++) {
        float v = x[i] * g;
        if (m == SIM_F_NOISY) v = fminf(0.2f * g, fmaxf(-0.2f * g, v * 4));     /* 破音 */
        s_spk[(at + i) % SPK_N] = s16(v);
    }
    s_spk_end = at + TICK_N;
}

static void le(uint8_t *p, uint32_t v, int n) { for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> 8 * i); }

uint8_t *sim_spk_wav(int64_t since_ms, size_t *n)
{
    pthread_mutex_lock(&s_mu);
    int64_t to = sim_now() * PER_MS, from = since_ms * PER_MS;
    if (from < to - SPK_N) from = to - SPK_N;
    if (from < 0) from = 0;
    if (from > to) from = to;
    uint32_t bytes = (uint32_t)(to - from) * 2;
    uint8_t *w = malloc(44 + bytes);
    memcpy(w, "RIFF....WAVEfmt ....................data", 40);
    le(w + 4, 36 + bytes, 4); le(w + 16, 16, 4); le(w + 20, 1, 2); le(w + 22, 1, 2); le(w + 24, FS, 4); le(w + 28, FS * 2, 4); le(w + 32, 2, 2); le(w + 34, 16, 2);
    le(w + 40, bytes, 4);
    for (int64_t i = from; i < to; i++) le(w + 44 + (i - from) * 2, (uint16_t)(i < s_spk_end && i >= s_spk_end - SPK_N ? s_spk[i % SPK_N] : 0), 2);
    pthread_mutex_unlock(&s_mu);
    *n = 44 + bytes;
    return w;
}

/* ==================== 循环 ==================== */

static void tick(int64_t t)
{
    float x[TICK_N] = { 0 };
    bool was = speaking();
    if (s_pl.st) play(t, x);
    tones(x);
    record(t, x);
    uint32_t held = was || speaking() ? HOLD(PN_MIC_ASK) | HOLD(PN_MIC_LISTEN) : t - s_quiet_at < TAIL_MS ? HOLD(PN_MIC_LISTEN) : 0;
    if (uses()) hear(t, held);
}

static void *run(void *arg)
{
    (void)arg;
    bool told = true;                                               /* 上次告诉核心的：麦能用 */
    pthread_mutex_lock(&s_mu);
    while (!atomic_load(&s_stop)) {
        int64_t now = sim_now();
        bool on = uses() || s_pl.st || s_tone_n;
        if (!on) s_next = 0;
        else if (!s_next) s_next = now + TICK_MS;
        else if (now - s_next > LATE_MS) { s_no += (uint32_t)((now - s_next) / PKT_MS); s_next = now; }
        while (s_next && s_next <= now) { tick(s_next); s_next += TICK_MS; if (!uses() && !s_pl.st && !s_tone_n) s_next = 0; }

        /* 四颗全坏要开着麦才发现得了；好了（故障清掉）马上说 */
        for (int c = 0; c < 4 && !s_ears; c++) s_ears = sim_fault((sim_part_t)(SIM_P_MIC1 + c)) != SIM_F_DEAD;
        bool ears = s_ears;
        pn_ev_t ev[PN_ARRAY_LEN(s_ev)];
        int n = s_ev_n;
        memcpy(ev, s_ev, sizeof ev);
        s_ev_n = 0;
        int64_t next = s_next ? s_next : INT64_MAX;
        pthread_mutex_unlock(&s_mu);
        for (int i = 0; i < n; i++) sim_post_must(&ev[i]);
        if (ears != told) { told = ears; sim_post_cap(PN_CAP_MIC, ears); }
        if (n) sim_touch();
        sim_loop_wait(&s_loop, NULL, 0, next);
        pthread_mutex_lock(&s_mu);
    }
    pthread_mutex_unlock(&s_mu);
    return NULL;
}

void sim_audio_start(void)
{
    int e1, e2;
    s_spk = calloc(SPK_N, sizeof *s_spk);
    s_enc = opus_encoder_create(FS, 1, OPUS_APPLICATION_VOIP, &e1);
    s_dec = opus_decoder_create(FS, 1, &e2);
    if (!s_enc || !s_dec) { fprintf(stderr, "libopus 起不来：%d %d\n", e1, e2); exit(1); }
    opus_encoder_ctl(s_enc, OPUS_SET_BITRATE(24000));
    opus_encoder_ctl(s_enc, OPUS_SET_COMPLEXITY(0));
    opus_encoder_ctl(s_enc, OPUS_SET_VBR(1));
    for (int i = 0; i < 3; i++) s_sil_n = opus_encode(s_enc, s_frame, PKT_N, s_sil, sizeof s_sil);     /* 头一包带着起头的状态，取第三包 */
    sim_loop_init(&s_loop, "audio", false);
    s_th = sim_thread("audio", run, NULL);
}

void sim_audio_stop(void)
{
    atomic_store(&s_stop, true);
    sim_loop_kick(&s_loop);
    pthread_join(s_th, NULL);
    opus_encoder_destroy(s_enc);
    opus_decoder_destroy(s_dec);
    free(s_spk);
    free(s_q);
}

/* ==================== 端口 [核心] ==================== */

static int p_mic_open(void *ctx, pn_mic_use_t use, pn_opus_sink_t sink, void *u)
{
    (void)ctx;
    ON_CORE();
    if (use < PN_MIC_REC || use > PN_MIC_LISTEN || !sink) return PN_E_ARG;
    pthread_mutex_lock(&s_mu);
    bool busy = s_out[use].fn;
    if (!busy) {
        if (!uses()) {                                              /* 从关着到开：编码器从干净的状态起，第一个字才不发糊 */
            opus_encoder_ctl(s_enc, OPUS_RESET_STATE);
            s_fill = 0; s_held = 0;
            memset(s_lv, 0, sizeof s_lv);
        }
        s_out[use].fn = sink; s_out[use].u = u; s_out[use].started = false;
    }
    pthread_mutex_unlock(&s_mu);
    sim_loop_kick(&s_loop);
    sim_touch();
    return busy ? PN_E_STATE : PN_OK;
}

static int p_mic_close(void *ctx, pn_mic_use_t use)
{
    (void)ctx;
    ON_CORE();
    if (use < PN_MIC_REC || use > PN_MIC_LISTEN) return PN_E_ARG;
    pthread_mutex_lock(&s_mu);
    s_out[use].fn = NULL;
    if (!uses()) s_level = -96;
    pthread_mutex_unlock(&s_mu);
    sim_touch();
    return PN_OK;
}

static int p_mic_level(void *ctx) { (void)ctx; ON_CORE(); pthread_mutex_lock(&s_mu); int v = s_level; pthread_mutex_unlock(&s_mu); return v; }

static int p_play_open(void *ctx, uint8_t id)
{
    (void)ctx;
    ON_CORE();
    pthread_mutex_lock(&s_mu);
    if (s_pl.st) finish(sim_now(), PN_PLAY_STOPPED);                /* 正在放别的就切掉 */
    s_pl.st = WAIT; s_pl.id = id; s_pl.eof = s_pl.spoke = false;
    s_pl.wait = s_pl.bad_run = 0; s_pl.ahead = AHEAD_MS; s_pl.last_ms = PKT_MS;
    opus_decoder_ctl(s_dec, OPUS_RESET_STATE);
    pthread_mutex_unlock(&s_mu);
    sim_loop_kick(&s_loop);
    sim_touch();
    return PN_OK;
}

static int p_play_feed(void *ctx, uint8_t id, const uint8_t *d, uint16_t n)
{
    (void)ctx;
    ON_CORE();
    int r = PN_OK, smp = n ? opus_packet_get_nb_samples(d, n, FS) : 0;
    if (n > PKT_MAX) return PN_E_TOOBIG;
    if (n && (smp <= 0 || smp > FS / 1000 * 120)) return PN_E_ARG;
    pthread_mutex_lock(&s_mu);
    if (!s_pl.st || s_pl.st == FADE || s_pl.id != id || s_pl.eof) r = PN_E_STATE;
    else if (s_pl.q_bytes + n + 4 > QUEUE_MAX) r = PN_E_AGAIN;
    else {
        if (n) s_pl.last_ms = smp / PER_MS; else s_pl.lost++;       /* 丢的那包按上一包的时长补 */
        pkt_t *p = malloc(sizeof *p + n);
        *p = (pkt_t){ .n = n, .ms = (uint16_t)s_pl.last_ms };
        if (n) memcpy(p->d, d, n);
        *s_pl.q_end = p; s_pl.q_end = &p->next;
        s_pl.q_bytes += n + 4u;
        s_pl.q_ms += p->ms;
    }
    pthread_mutex_unlock(&s_mu);
    return r;
}

static int p_play_eof(void *ctx, uint8_t id)
{
    (void)ctx;
    ON_CORE();
    pthread_mutex_lock(&s_mu);
    bool mine = s_pl.st && s_pl.id == id;
    if (mine) s_pl.eof = true;
    pthread_mutex_unlock(&s_mu);
    return mine ? PN_OK : PN_E_STATE;
}

static int p_play_stop(void *ctx)
{
    (void)ctx;
    ON_CORE();
    pthread_mutex_lock(&s_mu);
    if (s_pl.st == PLAY) { s_pl.st = FADE; s_pl.step = -1.0f / FADE_N; }
    else if (s_pl.st == WAIT) finish(sim_now(), PN_PLAY_STOPPED);
    pthread_mutex_unlock(&s_mu);
    sim_loop_kick(&s_loop);
    return PN_OK;
}

static int buffered(void) { return s_pl.st ? s_pl.q_ms + s_pl.pcm_n / PER_MS : 0; }
static int p_play_buffered_ms(void *ctx) { (void)ctx; ON_CORE(); pthread_mutex_lock(&s_mu); int v = buffered(); pthread_mutex_unlock(&s_mu); return v; }

static int p_volume(void *ctx, uint8_t pct)
{
    (void)ctx;
    ON_CORE();
    pthread_mutex_lock(&s_mu);
    s_vol = PN_MIN(pct, 100);
    pthread_mutex_unlock(&s_mu);
    sim_touch();
    return PN_OK;
}

static int p_tone(void *ctx, uint16_t hz, uint16_t ms)
{
    (void)ctx;
    ON_CORE();
    pthread_mutex_lock(&s_mu);
    bool ok = s_tone_n < TONES;
    if (ok && ms) { s_tone[s_tone_n].hz = hz; s_tone[s_tone_n++].ms = ms; }
    pthread_mutex_unlock(&s_mu);
    sim_loop_kick(&s_loop);
    return ok ? PN_OK : PN_E_AGAIN;
}

const pn_audio_port_t sim_audio = {
    .mic_open = p_mic_open, .mic_close = p_mic_close, .mic_level = p_mic_level, .play_open = p_play_open, .play_feed = p_play_feed,
    .play_eof = p_play_eof, .play_stop = p_play_stop, .play_buffered_ms = p_play_buffered_ms, .volume = p_volume, .tone = p_tone,
};

void sim_audio_state(cJSON *sim)
{
    static const char *const USE[] = { "off", "rec", "ask", "listen" }, *const ST[] = { "idle", "wait", "play", "fade" };
    pthread_mutex_lock(&s_mu);
    cJSON *a = cJSON_AddArrayToObject(sim, "mic_open"), *o = cJSON_AddObjectToObject(sim, "mic");
    for (int u = PN_MIC_REC; u <= PN_MIC_LISTEN; u++) if (s_out[u].fn) cJSON_AddItemToArray(a, cJSON_CreateString(USE[u]));
    cJSON_AddNumberToObject(o, "level", s_level);
    cJSON_AddNumberToObject(o, "queued_ms", (double)((s_q_n - s_q_r) / PER_MS));
    cJSON_AddBoolToObject(o, "loop", s_q_loop);
    o = cJSON_AddObjectToObject(sim, "spk");
    cJSON_AddStringToObject(o, "st", ST[s_pl.st]);
    cJSON_AddNumberToObject(o, "id", s_pl.id);
    cJSON_AddNumberToObject(o, "buffered_ms", buffered());
    cJSON_AddNumberToObject(o, "volume", s_vol);
    cJSON_AddNumberToObject(o, "tones", s_tone_n);
    cJSON_AddNumberToObject(o, "starves", s_pl.starves);
    cJSON_AddNumberToObject(o, "lost", s_pl.lost);
    cJSON_AddNumberToObject(o, "bad", s_pl.bad);
    pthread_mutex_unlock(&s_mu);
}
