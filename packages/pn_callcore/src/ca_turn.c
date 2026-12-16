/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ca_turn.h"

#include <string.h>

#include "ca_text.h"

const char *ca_turn_msg_status_name(ca_msg_status_t st)
{
    static const char *const nm[] = {"queued", "rewriting", "speaking", "spoken", "failed", "cancelled"};
    return (unsigned)st < sizeof(nm) / sizeof(nm[0]) ? nm[st] : nm[0];
}

int ca_turn_check_text(const char *text)
{
    int n = ca_blank(text) ? 0 : ca_u8_count(text);
    return n < 0 ? -3 : !n ? -1 : n > CA_TYPED_CHARS ? -2 : 0;
}

void ca_turn_reset(ca_turn_t *t, ca_mode_t mode, int typed_wait_s)
{
    memset(t, 0, sizeof(*t));
    t->mode = mode < CA_MODE_COUNT ? mode : CA_MODE_AUTO;
    t->typed_wait_ms = (typed_wait_s < 5 || typed_wait_s > 60 ? CA_TYPED_WAIT_S : typed_wait_s) * 1000;
}

ca_mode_t ca_turn_resolve_mode(const char *call_mode, const char *persona_mode, const char *default_mode)
{
    const char *const from[] = {call_mode, persona_mode, default_mode};
    for (int i = 0; i < 3; i++) {
        int m = ca_dialog_mode_parse(from[i]);
        if (m >= 0) {
            return (ca_mode_t)m;
        }
    }
    return CA_MODE_AUTO;
}

void ca_turn_stop_wait(ca_turn_t *t)
{
    t->waiting = false;
    t->hold_done = false;
    t->deadline_ms = 0;
}

void ca_turn_set_mode(ca_turn_t *t, ca_mode_t mode)
{
    t->mode = mode < CA_MODE_COUNT ? mode : CA_MODE_AUTO;
    if (t->mode != CA_MODE_TYPED) {
        ca_turn_stop_wait(t);
    }
}

const ca_msg_t *ca_turn_head(const ca_turn_t *t) { return t->n ? &t->q[t->head] : NULL; }

ct_act_t ca_turn_enqueue(ca_turn_t *t, ct_st_t st, const char *text, bool raw, uint32_t id, int64_t now, int *err)
{
    *err = ca_turn_check_text(text) ? -2 : t->n >= CA_MSGQ_MAX ? -1 : 0;
    if (*err) {
        return CT_NONE;
    }
    ca_msg_t *m = &t->q[(t->head + t->n) % CA_MSGQ_MAX];
    m->id = id;
    m->raw = raw;
    ca_copy(m->text, sizeof(m->text), text);
    t->n++;
    ca_turn_stop_wait(t);   /* 机主回了：不再等、不再退回 */
    return t->n > 1 ? CT_NONE : ca_turn_tick(t, st, now);
}

int ca_turn_drain(ca_turn_t *t, uint32_t ids[CA_MSGQ_MAX])
{
    int n = t->n;
    for (int i = 0; i < n; i++) {
        ids[i] = t->q[(t->head + i) % CA_MSGQ_MAX].id;
    }
    t->n = t->head = 0;
    t->in_flight = t->req_sent = false;
    t->cut_at_ms = 0;
    t->end_hold = CA_AFTER_LISTEN;
    return n;
}

ca_after_t ca_turn_drain_end(ca_turn_t *t, ca_after_t after)
{
    if (after != CA_AFTER_LISTEN && t->n > 0) {
        t->end_hold = after;
        return CA_AFTER_LISTEN;
    }
    return after;
}

ca_after_t ca_turn_owner_after(ca_turn_t *t)
{
    ca_after_t a = t->n ? CA_AFTER_LISTEN : t->end_hold;
    t->end_hold = t->n ? t->end_hold : CA_AFTER_LISTEN;
    return a;
}

void ca_turn_rewrite_sent(ca_turn_t *t, int64_t now)
{
    t->req_sent = true;
    t->sent_ms = now;
}

void ca_turn_put_back(ca_turn_t *t)
{
    t->in_flight = t->req_sent = false;
    t->cut_at_ms = 0;
}

void ca_turn_owner_done(ca_turn_t *t)
{
    ca_turn_put_back(t);
    if (t->n) {
        t->head = (t->head + 1) % CA_MSGQ_MAX;
        t->n--;
    }
}

bool ca_turn_peer_done(ca_turn_t *t, int64_t now)
{
    if (t->n || t->mode == CA_MODE_LISTEN) {
        return false;   /* 机主那句优先：对方这句只记下来 */
    }
    if (t->mode != CA_MODE_TYPED) {
        return true;
    }
    t->waiting = true;
    t->hold_done = false;
    t->peer_done_ms = now;
    t->deadline_ms = now + t->typed_wait_ms;
    t->cap_ms = now + (t->typed_wait_ms > CA_TYPING_CAP_MS ? t->typed_wait_ms : CA_TYPING_CAP_MS);
    return false;
}

ct_act_t ca_turn_tick(ca_turn_t *t, ct_st_t st, int64_t now)
{
    if (t->n && !t->in_flight) {
        if (st == CT_CAPTURE && !t->cut_at_ms) {
            t->cut_at_ms = now + CA_TURN_CAPTURE_WAIT_MS;
        }
        if (st == CT_LISTEN || st == CT_THINK || (st == CT_CAPTURE && now >= t->cut_at_ms)) {
            t->in_flight = true;
            return CT_OWNER_NOW;
        }
        return CT_NONE;
    }
    if (t->n) {
        return t->req_sent && now - t->sent_ms >= CA_TURN_REWRITE_MS ? CT_OWNER_RAW : CT_NONE;
    }
    if (t->waiting && st == CT_LISTEN) {
        if (now >= t->deadline_ms) {
            ca_turn_stop_wait(t);
            t->fallbacks++;
            return CT_FALLBACK;
        }
        if (!t->hold_done && now - t->peer_done_ms >= CA_TYPED_HOLD_MS) {
            t->hold_done = true;
            return CT_HOLD;
        }
    }
    return CT_NONE;
}

int64_t ca_turn_next(const ca_turn_t *t, ct_st_t st)
{
    if (t->n && !t->in_flight) {
        return st == CT_CAPTURE && t->cut_at_ms ? t->cut_at_ms : INT64_MAX;
    }
    if (t->n) {
        return t->req_sent ? t->sent_ms + CA_TURN_REWRITE_MS : INT64_MAX;
    }
    if (t->waiting && st == CT_LISTEN) {
        int64_t hold = t->peer_done_ms + CA_TYPED_HOLD_MS;
        return !t->hold_done && hold < t->deadline_ms ? hold : t->deadline_ms;
    }
    return INT64_MAX;
}

int64_t ca_turn_typing(ca_turn_t *t, int64_t now)
{
    if (!t->waiting) {
        return 0;
    }
    int64_t want = now + CA_TYPING_EXTEND_MS;
    want = want > t->cap_ms ? t->cap_ms : want;
    t->deadline_ms = want > t->deadline_ms ? want : t->deadline_ms;
    return t->deadline_ms > now ? t->deadline_ms - now : 0;
}

void ca_turn_shift(ca_turn_t *t, int64_t ms)
{
    int64_t *const at[] = {&t->cut_at_ms, &t->sent_ms, &t->peer_done_ms, &t->deadline_ms, &t->cap_ms};
    for (int i = 0; i < 5; i++) {
        *at[i] += *at[i] ? ms : 0;
    }
}

bool ca_turn_quiet(const ca_turn_t *t) { return t->mode == CA_MODE_LISTEN || t->waiting || t->n > 0; }
