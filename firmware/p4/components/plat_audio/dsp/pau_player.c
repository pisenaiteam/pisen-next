#include "pau_player.h"
#include <string.h>

#define EDGE (PAU_EDGE_MS * PAU_OUT_MS)

enum { ST_IDLE = 0, ST_WAIT /* 攒数据 */, ST_PLAY, ST_FADE /* 被喊停，正在渐弱 */ };

static uint32_t umin(uint32_t a, uint32_t b) { return a < b ? a : b; }

int pau_opus_dur(const uint8_t *pkt, uint32_t n)
{
    if (n < 1) return -1;
    static const uint16_t SILK[4] = { 480, 960, 1920, 2880 }, CELT[4] = { 120, 240, 480, 960 };
    const uint8_t cfg = pkt[0] >> 3, code = pkt[0] & 3;
    const int one = cfg < 12 ? SILK[cfg & 3] : cfg < 16 ? SILK[cfg & 1] : CELT[cfg & 3];
    if (code == 3 && n < 2) return -1;
    const int cnt = code == 0 ? 1 : code == 3 ? pkt[1] & 0x3F : 2;
    const int dur = one * cnt;
    return dur > 0 && dur <= PAU_DEC_MAX ? dur : -1;
}

/* ---------- 包队列 ---------- */

static void pk_put(pau_player_t *p, const uint8_t *d, uint32_t n)
{
    uint32_t w = (p->pk_r + p->pk_used) % p->pk_cap;
    const uint32_t a = umin(n, p->pk_cap - w);
    memcpy(p->pk + w, d, a);
    memcpy(p->pk, d + a, n - a);
    p->pk_used += n;
}

static void pk_get(pau_player_t *p, uint8_t *d, uint32_t n)
{
    const uint32_t a = umin(n, p->pk_cap - p->pk_r);
    memcpy(d, p->pk + p->pk_r, a);
    memcpy(d + a, p->pk, n - a);
    p->pk_r = (p->pk_r + n) % p->pk_cap;
    p->pk_used -= n;
}

/* ---------- 状态 ---------- */

void pau_player_init(pau_player_t *p, uint8_t *pk, uint32_t pk_cap, int16_t *pcm, uint32_t pcm_cap)
{
    memset(p, 0, sizeof *p);
    p->pk = pk;
    p->pk_cap = pk_cap;
    p->pcm = pcm;
    p->pcm_cap = pcm_cap;
}

static void clear(pau_player_t *p)
{
    p->pk_r = p->pk_used = p->pk_smp = 0;
    p->pcm_r = p->pcm_used = 0;
    p->busy = false;
    p->gen++;
}

static void finish(pau_player_t *p, pn_play_st_t st)
{
    /* 事件最多积 4 条：放音任务每 10 ms 取一次，核心来不及连着开关这么多段 */
    if (p->ev_n < PN_ARRAY_LEN(p->ev)) {
        p->ev[p->ev_n].id = p->id;
        p->ev[p->ev_n++].st = (uint8_t)st;
    }
    p->st = ST_IDLE;
    clear(p);
}

/* 声音放到一半突然不要了：记下来，下一块从断点滑到 0 */
static void cut_off(pau_player_t *p, pn_play_st_t st)
{
    p->cut |= p->st == ST_PLAY || p->st == ST_FADE;
    finish(p, st);
}

void pau_player_open(pau_player_t *p, uint8_t id)
{
    if (p->st != ST_IDLE) cut_off(p, PN_PLAY_STOPPED);
    clear(p);
    p->id = id;
    p->st = ST_WAIT;
    p->eof = p->spoke = false;
    p->wait = 0;
    p->ahead = PAU_PLAY_AHEAD_MS * PAU_OUT_MS;
    p->bad_run = 0;
    p->last_dur = 60 * PAU_OUT_MS;
}

int pau_player_feed(pau_player_t *p, uint8_t id, const uint8_t *pkt, uint32_t n)
{
    if (p->st == ST_IDLE || p->st == ST_FADE || p->id != id || p->eof) return PN_E_STATE;
    if (n > PAU_PKT_IN_MAX) return PN_E_TOOBIG;
    if (n) {
        const int dur = pau_opus_dur(pkt, n);
        if (dur < 0) return PN_E_ARG;
        p->last_dur = (uint32_t)dur;
    }
    if (p->pk_used + n + 4 > p->pk_cap) return PN_E_AGAIN;
    /* 头 4 字节：长度、时长。丢的那包按上一包的时长算 */
    const uint8_t h[4] = { (uint8_t)n, (uint8_t)(n >> 8), (uint8_t)p->last_dur, (uint8_t)(p->last_dur >> 8) };
    pk_put(p, h, 4);
    if (n) pk_put(p, pkt, n); else p->lost++;
    p->pk_smp += p->last_dur;
    return PN_OK;
}

int pau_player_eof(pau_player_t *p, uint8_t id)
{
    if (p->st == ST_IDLE || p->id != id) return PN_E_STATE;
    p->eof = true;
    return PN_OK;
}

void pau_player_stop(pau_player_t *p)
{
    if (p->st == ST_WAIT) {
        finish(p, PN_PLAY_STOPPED);
    } else if (p->st == ST_PLAY) {
        p->st = ST_FADE;
        p->env_step = -1.0f / (PAU_FADE_STOP_MS * PAU_OUT_MS);
    }
}

int pau_player_buffered_ms(const pau_player_t *p)
{
    return p->st == ST_IDLE ? 0 : (int)((p->pk_smp + p->pcm_used) / PAU_OUT_MS);
}

bool pau_player_busy(const pau_player_t *p) { return p->st != ST_IDLE || p->ev_n || p->cut; }
bool pau_player_speaking(const pau_player_t *p) { return p->st >= ST_PLAY || (p->st == ST_WAIT && p->spoke); }

bool pau_player_event(pau_player_t *p, uint8_t *id, pn_play_st_t *st)
{
    if (!p->ev_n) return false;
    *id = p->ev[0].id;
    *st = (pn_play_st_t)p->ev[0].st;
    p->ev_n--;
    memmove(&p->ev[0], &p->ev[1], p->ev_n * sizeof p->ev[0]);
    return true;
}

/* ---------- 解码任务 ---------- */

int pau_player_take(pau_player_t *p, uint8_t *buf, uint32_t *gen)
{
    if (p->busy || !p->pk_used || p->st == ST_IDLE || p->st == ST_FADE) return -1;
    uint8_t h[4];
    const uint32_t r = p->pk_r;
    pk_get(p, h, 4);
    const uint32_t n = h[0] | (uint32_t)h[1] << 8, dur = h[2] | (uint32_t)h[3] << 8;
    if (p->pcm_cap - p->pcm_used < dur) {        /* 放不下，先不拿 */
        p->pk_r = r;
        p->pk_used += 4;
        return -1;
    }
    pk_get(p, buf, n);
    p->pk_smp -= dur;
    p->busy = true;
    *gen = p->gen;
    return (int)n;
}

void pau_player_put(pau_player_t *p, uint32_t gen, const int16_t *pcm, int n)
{
    if (gen != p->gen) return;                   /* 这一段已经被切掉了 */
    p->busy = false;
    if (n <= 0) {
        p->bad++;
        if (++p->bad_run >= PAU_PLAY_BAD_MAX) cut_off(p, PN_PLAY_FAILED);
        return;
    }
    p->bad_run = 0;
    const uint32_t w = (p->pcm_r + p->pcm_used) % p->pcm_cap, m = umin((uint32_t)n, p->pcm_cap - p->pcm_used);
    const uint32_t a = umin(m, p->pcm_cap - w);
    memcpy(p->pcm + w, pcm, a * sizeof *pcm);
    memcpy(p->pcm, pcm + a, (m - a) * sizeof *pcm);
    p->pcm_used += m;
}

/* ---------- 放音任务 ---------- */

static void waiting(pau_player_t *p, int n, bool ended)
{
    const bool enough = p->eof || p->pcm_used + p->pk_smp >= p->ahead;
    const bool ready = p->pcm_used >= p->pcm_cap / 2 || ended;
    if (p->pcm_used && enough && ready) {
        p->st = ST_PLAY;
        p->env = 0;
        p->env_step = 1.0f / EDGE;
        if (!p->spoke && p->ev_n < PN_ARRAY_LEN(p->ev)) {
            p->ev[p->ev_n].id = p->id;
            p->ev[p->ev_n++].st = PN_PLAY_STARTED;
        }
        p->spoke = true;
    } else if (ended) {                           /* 一包都没有就结束了 */
        finish(p, PN_PLAY_DONE);
    } else if ((p->wait += (uint32_t)n) > PAU_PLAY_WAIT_MS * PAU_OUT_MS) {
        finish(p, PN_PLAY_FAILED);
    }
}

void pau_player_pull(pau_player_t *p, int16_t *dst, int n)
{
    memset(dst, 0, (size_t)n * sizeof *dst);
    const bool ended = p->eof && !p->pk_used && !p->busy;
    if (p->st == ST_WAIT) waiting(p, n, ended);
    if (p->st == ST_PLAY || p->st == ST_FADE) {
        const int had = (int)p->pcm_used, m = had < n ? had : n, left = had - m;
        const bool dry = p->st == ST_PLAY && !ended && left < n;    /* 下一块凑不满，趁现在收尾，不等硬断 */
        /* 离不得不静音还有多少点。最后 5 ms 按它往下收，不管是说完了、断流了还是喊停 */
        const int rem = dry ? m : ended || p->st == ST_FADE ? had : INT32_MAX;
        for (int i = 0; i < m; i++) {
            p->env += p->env_step;
            if (p->env > 1) p->env = 1;
            if (p->env < 0) p->env = 0;
            if (rem - i < EDGE && p->env > (float)(rem - i) / EDGE) p->env = (float)(rem - i) / EDGE;
            dst[i] = (int16_t)(p->env * p->pcm[p->pcm_r]);
            p->pcm_r = p->pcm_r + 1 == p->pcm_cap ? 0 : p->pcm_r + 1;
        }
        p->pcm_used -= (uint32_t)m;
        if (p->st == ST_FADE) {
            if (p->env <= 0 || left == 0) finish(p, PN_PLAY_STOPPED);
        } else if (ended && left == 0) {
            finish(p, PN_PLAY_DONE);
        } else if (dry) {
            p->st = ST_WAIT;
            p->wait = 0;
            p->starves++;
            p->ahead = umin(p->ahead + PAU_PLAY_AHEAD_STEP * PAU_OUT_MS, PAU_PLAY_AHEAD_MAX * PAU_OUT_MS);
        }
    }
    if (p->cut) {
        for (int i = 0; i < EDGE && i < n; i++) dst[i] = (int16_t)(dst[i] + p->last * (EDGE - i) / EDGE);
        p->cut = false;
    }
    p->last = dst[n - 1];
}
