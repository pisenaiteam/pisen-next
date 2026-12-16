#include "pau_uplink.h"
#include <string.h>

void pau_fq_init(pau_fq_t *q, pau_frame_t *f, uint32_t n)
{
    q->f = f;
    q->n = n;
    atomic_init(&q->w, 0);
    atomic_init(&q->r, 0);
}

const pau_frame_t *pau_fq_peek(const pau_fq_t *q)
{
    const uint32_t r = atomic_load_explicit(&q->r, memory_order_relaxed);
    return r == atomic_load_explicit(&q->w, memory_order_acquire) ? NULL : &q->f[r % q->n];
}

void pau_fq_pop(pau_fq_t *q) { atomic_fetch_add_explicit(&q->r, 1, memory_order_release); }

/* ---------- 凑包 ---------- */

void pau_pack_init(pau_pack_t *p, pau_fq_t *q)
{
    memset(p, 0, sizeof *p);
    p->q = q;
}

void pau_pack_start(pau_pack_t *p) { p->fill = 0; }

bool pau_pack_push(pau_pack_t *p, const int16_t *blk, uint8_t held)
{
    pau_fq_t *q = p->q;
    const uint32_t w = atomic_load_explicit(&q->w, memory_order_relaxed);
    if (p->fill == 0) {
        p->held = 0;
        p->full = w - atomic_load_explicit(&q->r, memory_order_acquire) >= q->n;
    }
    pau_frame_t *fr = &q->f[w % q->n];
    if (!p->full) {
        if (blk) memcpy(fr->pcm + p->fill, blk, PAU_BLK * sizeof *blk);
        else memset(fr->pcm + p->fill, 0, PAU_BLK * sizeof *blk);
    }
    p->held |= held;
    p->fill += PAU_BLK;
    if (p->fill < PAU_FRAME_N) return false;
    p->fill = 0;
    const uint32_t no = p->no++;
    if (p->full) { p->dropped++; return false; }
    fr->no = no;
    fr->held = p->held;
    atomic_store_explicit(&q->w, w + 1, memory_order_release);
    return true;
}

/* ---------- 分发 ---------- */

int pau_fan_open(pau_fan_t *f, pn_mic_use_t use, pn_opus_sink_t sink, void *u)
{
    if (use < PN_MIC_REC || use > PN_MIC_LISTEN || !sink) return PN_E_ARG;
    if (f->out[use].sink) return PN_E_STATE;
    f->out[use].u = u;
    f->out[use].started = false;
    f->out[use].sink = sink;
    return PN_OK;
}

void pau_fan_close(pau_fan_t *f, pn_mic_use_t use) { f->out[use].sink = NULL; }

uint32_t pau_fan_mask(const pau_fan_t *f)
{
    uint32_t m = 0;
    for (int u = PN_MIC_REC; u <= PN_MIC_LISTEN; u++) if (f->out[u].sink) m |= 1u << u;
    return m;
}

bool pau_fan_need(const pau_fan_t *f, const pau_frame_t *fr) { return (pau_fan_mask(f) & ~(uint32_t)fr->held) != 0; }

static void one(pau_fan_t *f, int use, uint32_t no, const uint8_t *pkt, int n)
{
    if (!f->out[use].started) { f->out[use].base = no; f->out[use].started = true; }
    f->out[use].sink(f->out[use].u, pkt, (uint16_t)n, (no - f->out[use].base) * PAU_PKT_MS);
}

void pau_fan_send(pau_fan_t *f, const pau_frame_t *fr, const uint8_t *pkt, int n)
{
    if (!f->synced) { f->next = fr->no; f->synced = true; }
    for (int u = PN_MIC_REC; u <= PN_MIC_LISTEN; u++) {
        if (!f->out[u].sink) continue;
        /* 编码任务太忙、队列满过：中间丢的包补静音。刚开的出口不补它开之前的 */
        if (f->out[u].started)
            for (uint32_t no = f->next; no != fr->no; no++) one(f, u, no, f->sil, f->sil_n);
        const bool real = n > 0 && !(fr->held & (1u << u));
        one(f, u, fr->no, real ? pkt : f->sil, real ? n : f->sil_n);
    }
    f->next = fr->no + 1;
}
