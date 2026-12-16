/*
 * 电话助手：机主插话 / 模式切换的时序，说明见 ca_turn.h。
 */
#include "ca_turn.h"

#include <stdio.h>
#include <string.h>

static const char *const k_msg_st[] = {"queued", "rewriting", "speaking", "spoken", "failed", "cancelled"};

const char *ca_turn_msg_status_name(ca_msg_status_t st)
{
    return (unsigned)st < sizeof(k_msg_st) / sizeof(k_msg_st[0]) ? k_msg_st[st] : "queued";
}

void ca_turn_attach(ca_turn_t *t, char *bufs[CA_MSGQ_MAX])
{
    for (int i = 0; i < CA_MSGQ_MAX; i++) {
        t->q[i].text = bufs ? bufs[i] : NULL;
        if (t->q[i].text) {
            t->q[i].text[0] = '\0';
        }
    }
}

/* UTF-8 字符数；非法序列返回 -1 */
static int utf8_count(const char *s)
{
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int k = *p < 0x80 ? 1 : (*p & 0xE0) == 0xC0 ? 2 : (*p & 0xF0) == 0xE0 ? 3 : (*p & 0xF8) == 0xF0 ? 4 : 0;
        if (!k) {
            return -1;
        }
        for (int i = 1; i < k; i++) {
            if ((p[i] & 0xC0) != 0x80) {
                return -1;
            }
        }
        p += k;
        n++;
    }
    return n;
}

int ca_turn_check_text(const char *text)
{
    if (!text || !text[0]) {
        return -1;
    }
    int n = utf8_count(text);
    if (n < 0) {
        return -3;
    }
    return n > CA_SAY_MAX_CHARS || strlen(text) >= CA_SAY_IN_MAX ? -2 : 0;
}

void ca_turn_reset(ca_turn_t *t, ca_mode_t mode, int typed_wait_s)
{
    memset(t, 0, sizeof(*t));   /* 原文缓冲也清掉：调用方 reset 之后再 ca_turn_attach */
    atomic_store(&t->deadline_ms, 0);
    atomic_store(&t->cap_ms, 0);
    t->mode = mode < CA_MODE_COUNT ? mode : CA_MODE_AUTO;
    if (typed_wait_s < 5 || typed_wait_s > 60) {
        typed_wait_s = CA_TYPED_WAIT_S;
    }
    t->typed_wait_ms = typed_wait_s * 1000;
}

static bool mode_known(const char *s)
{
    return s && (!strcmp(s, "auto") || !strcmp(s, "typed") || !strcmp(s, "listen"));
}

ca_mode_t ca_turn_resolve_mode(const char *call_mode, const char *persona_mode, const char *default_mode)
{
    if (mode_known(call_mode)) {
        return ca_dialog_mode_parse(call_mode);
    }
    if (mode_known(persona_mode)) {
        return ca_dialog_mode_parse(persona_mode);
    }
    return ca_dialog_mode_parse(mode_known(default_mode) ? default_mode : "auto");
}

void ca_turn_stop_wait(ca_turn_t *t)
{
    t->waiting = false;
    t->hold_done = false;
    atomic_store(&t->deadline_ms, 0);
}

void ca_turn_set_mode(ca_turn_t *t, ca_mode_t mode)
{
    t->mode = mode < CA_MODE_COUNT ? mode : CA_MODE_AUTO;
    if (t->mode != CA_MODE_TYPED) {
        ca_turn_stop_wait(t);   /* 不再等机主 */
    }
}

ca_msg_t *ca_turn_head(ca_turn_t *t)
{
    return t->q_n ? &t->q[t->q_head] : NULL;
}

int ca_turn_queued(const ca_turn_t *t)
{
    return t->q_n;
}

/* 队首成为「待处理」：按当前状态决定现在就处理还是等时机 */
static ct_act_t head_begin(ca_turn_t *t, ct_st_t st, int64_t now)
{
    const ca_msg_t *h = &t->q[t->q_head];
    t->pending = true;
    t->raw = h->raw;
    t->in_flight = false;
    t->req_sent = false;
    t->since_ms = now;
    t->busy_since_ms = 0;
    t->cut_at_ms = 0;
    switch (st) {
    case CT_SPEAK:
    case CT_OTHER:
        return CT_NONE;   /* 说完当前这句再念（tick 里看到 LISTEN 才轮到） */
    case CT_CAPTURE:
        t->cut_at_ms = now + CA_TURN_CAPTURE_WAIT_MS;   /* 先等对方这段说完，最多 1.5 s */
        return CT_NONE;
    case CT_THINK:   /* 取消本轮自答，改走机主这句 */
    case CT_LISTEN:
    case CT_IDLE:
    default:
        t->in_flight = true;
        return CT_OWNER_NOW;
    }
}

ct_act_t ca_turn_enqueue(ca_turn_t *t, ct_st_t st, const char *text, bool raw, uint32_t id, uint32_t call_seq,
                         int64_t now, int *err)
{
    int e = 0;
    if (text && ca_turn_check_text(text) != 0) {
        e = -2;
    } else if (t->q_n >= CA_MSGQ_MAX) {
        e = -1;
    }
    if (err) {
        *err = e;
    }
    if (e) {
        return CT_NONE;
    }
    ca_msg_t *m = &t->q[(t->q_head + t->q_n) % CA_MSGQ_MAX];
    m->id = id;
    m->call_seq = call_seq;
    m->raw = raw;
    m->st = CA_MSG_QUEUED;
    if (m->text) {
        snprintf(m->text, CA_SAY_IN_MAX, "%s", text ? text : "");   /* 已校验 < CA_SAY_IN_MAX，不会截断 */
    }
    t->q_n++;
    ca_turn_stop_wait(t);   /* 机主回了：不再等、不再回退 */
    if (t->q_n > 1) {
        return CT_NONE;     /* 前面还有：排队，前一句交给 TTS 后才轮到 */
    }
    return head_begin(t, st, now);
}

ct_act_t ca_turn_owner_say(ca_turn_t *t, ct_st_t st, bool raw, int64_t now)
{
    return ca_turn_enqueue(t, st, NULL, raw, 0, 0, now, NULL);
}

int ca_turn_drain(ca_turn_t *t, uint32_t *ids, int max)
{
    int n = 0;
    for (int i = 0; i < t->q_n; i++) {
        ca_msg_t *m = &t->q[(t->q_head + i) % CA_MSGQ_MAX];
        if (ids && n < max) {
            ids[n++] = m->id;
        }
        m->st = CA_MSG_CANCELLED;
    }
    t->q_n = 0;
    t->q_head = 0;
    t->pending = t->in_flight = t->req_sent = false;
    t->busy_since_ms = 0;
    t->end_hold = 0;
    return n;
}

int ca_turn_drain_end(ca_turn_t *t, int after)
{
    if (after != CA_AFTER_LISTEN && t->q_n > 0) {
        t->end_hold = after;   /* 先念完机主已受理的话再挂断 / 转接 */
        return CA_AFTER_LISTEN;
    }
    return after;
}

int ca_turn_owner_after(ca_turn_t *t)
{
    if (t->end_hold && t->q_n == 0) {
        int a = t->end_hold;
        t->end_hold = 0;
        return a;
    }
    return CA_AFTER_LISTEN;
}

void ca_turn_rewrite_sent(ca_turn_t *t, int64_t now)
{
    t->req_sent = true;
    t->sent_ms = now;
}

void ca_turn_rewrite_busy(ca_turn_t *t, int64_t now)
{
    if (!t->busy_since_ms) {
        t->busy_since_ms = now ? now : 1;
    }
    t->retry_at_ms = now + 200;
}

void ca_turn_owner_done(ca_turn_t *t)
{
    t->in_flight = false;
    t->req_sent = false;
    t->busy_since_ms = 0;
    t->cut_at_ms = 0;
    if (t->q_n) {
        t->q_head = (uint8_t)((t->q_head + 1) % CA_MSGQ_MAX);
        t->q_n--;
    }
    t->pending = t->q_n > 0;
    if (t->pending) {
        t->raw = t->q[t->q_head].raw;   /* 下一句等 tick 给时机（前一句正在念：SPEAK 时不动） */
    }
}

bool ca_turn_peer_done(ca_turn_t *t, int64_t now)
{
    if (t->pending) {
        return false;   /* 机主那句优先：对方这句只记下来 */
    }
    switch (t->mode) {
    case CA_MODE_LISTEN:
        return false;
    case CA_MODE_TYPED: {
        t->waiting = true;
        t->hold_done = false;
        t->peer_done_ms = now;
        int64_t dl = now + t->typed_wait_ms;
        int64_t cap = now + CA_TYPING_CAP_MS;
        atomic_store(&t->cap_ms, cap > dl ? cap : dl);
        atomic_store(&t->deadline_ms, dl ? dl : 1);
        return false;
    }
    default:
        return true;
    }
}

ct_act_t ca_turn_tick(ca_turn_t *t, ct_st_t st, int64_t now)
{
    if (t->pending) {
        if (!t->in_flight) {
            if (st == CT_CAPTURE && !t->cut_at_ms) {
            t->cut_at_ms = now + CA_TURN_CAPTURE_WAIT_MS;   /* 排队轮到时对方正说着：同样最多等 1.5 s */
        }
        bool go = st == CT_LISTEN || st == CT_IDLE || st == CT_THINK ||
                      (st == CT_CAPTURE && t->cut_at_ms && now >= t->cut_at_ms);
            if (go) {
                t->in_flight = true;
                return CT_OWNER_NOW;
            }
            return CT_NONE;
        }
        if (t->raw) {
            return CT_NONE;
        }
        if (!t->req_sent) {
            if (t->busy_since_ms && now - t->busy_since_ms >= CA_TURN_BUSY_WAIT_MS) {
                return CT_OWNER_RAW;
            }
            return t->busy_since_ms && now >= t->retry_at_ms ? CT_OWNER_RETRY : CT_NONE;
        }
        if (now - t->sent_ms >= CA_TURN_REWRITE_MS) {
            return CT_OWNER_RAW;
        }
        return CT_NONE;
    }
    if (t->mode == CA_MODE_TYPED && t->waiting && (st == CT_LISTEN || st == CT_IDLE)) {
        int64_t el = now - t->peer_done_ms;
        int64_t dl = atomic_load(&t->deadline_ms);
        if (dl && now >= dl) {
            ca_turn_stop_wait(t);
            t->fallbacks++;
            return CT_FALLBACK;
        }
        if (!t->hold_done && el >= CA_TYPED_HOLD_MS) {
            t->hold_done = true;
            return CT_HOLD;
        }
    }
    return CT_NONE;
}

int64_t ca_turn_typing(ca_turn_t *t, int64_t now)
{
    int64_t dl = atomic_load(&t->deadline_ms);
    while (dl) {
        int64_t cap = atomic_load(&t->cap_ms);
        int64_t want = now + CA_TYPING_EXTEND_MS;
        int64_t nd = want > dl ? want : dl;
        if (nd > cap) {
            nd = cap > dl ? cap : dl;
        }
        if (atomic_compare_exchange_weak(&t->deadline_ms, &dl, nd)) {
            return nd > now ? nd - now : 0;
        }
    }
    return 0;
}

int64_t ca_turn_typed_remaining(ca_turn_t *t, int64_t now)
{
    int64_t dl = atomic_load(&t->deadline_ms);
    return dl ? (dl > now ? dl - now : 0) : -1;
}

bool ca_turn_quiet(const ca_turn_t *t)
{
    return t->mode == CA_MODE_LISTEN || (t->mode == CA_MODE_TYPED && t->waiting) || t->pending;
}

int ca_turn_label_speaker(uint64_t e_peer, uint64_t e_owner)
{
    if (e_peer + e_owner < 64) {
        return -1;
    }
    if (e_owner * 2 > e_peer * 3) {
        return 1;
    }
    if (e_peer * 2 > e_owner * 3) {
        return 0;
    }
    return -1;
}

int ca_gate_accept(ca_gate_t *g)
{
    if (g->closing) {
        return -2;
    }
    if (g->reserved >= CA_MSGQ_MAX) {
        return -1;
    }
    g->reserved++;
    return 0;
}

void ca_gate_release(ca_gate_t *g, int n)
{
    g->reserved -= n;
    if (g->reserved < 0) {
        g->reserved = 0;
    }
}

int ca_gate_end_decision(ca_gate_t *g, ca_turn_t *t, int after)
{
    if (after == CA_AFTER_LISTEN) {
        return after;
    }
    if (g->reserved > 0) {
        t->end_hold = after;   /* 已受理的（含还在任务队列里的）先念完 */
        return CA_AFTER_LISTEN;
    }
    g->closing = true;
    return after;
}

const char *ca_turn_tts_verdict(bool got_chunk, int done_err, uint32_t rx_samples, uint32_t done_samples,
                                bool chunk_dropped, bool short_write, bool done_lost)
{
    if (done_lost) {
        return "tts_done_lost";
    }
    if (!got_chunk) {
        return "tts";
    }
    if (done_err != 0 || chunk_dropped || (done_samples && rx_samples != done_samples)) {
        return "tts_partial";
    }
    if (short_write) {
        return "ul_overflow";
    }
    return NULL;
}

bool ca_turn_tts_overdue(bool streaming, int64_t last_ms, int64_t now)
{
    return streaming && now - last_ms >= CA_TTS_DONE_TIMEOUT_MS;
}
