#include "ancs_proto.h"

#include <string.h>

static uint32_t le32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static size_t put_head(uint8_t *out, uint8_t cmd, uint32_t uid)
{
    out[0] = cmd;
    out[1] = (uint8_t)uid;
    out[2] = (uint8_t)(uid >> 8);
    out[3] = (uint8_t)(uid >> 16);
    out[4] = (uint8_t)(uid >> 24);
    return 5;
}

bool ancs_parse_notif(const uint8_t *p, size_t n, pn_rl_ancs_notif_t *out)
{
    if (n < 8 || p[0] > 2) {
        return false;
    }
    *out = (pn_rl_ancs_notif_t){ .event = p[0], .flags = p[1], .category = p[2], .count = p[3], .uid = le32(p + 4) };
    return true;
}

size_t ancs_build_get(uint8_t out[ANCS_GET_MAX], uint32_t uid, uint16_t mask, uint16_t max_len)
{
    if (max_len > ANCS_MAX_LEN) {
        max_len = ANCS_MAX_LEN;
    }
    size_t n = put_head(out, ANCS_CMD_GET_ATTR, uid);
    for (uint8_t id = 0; id < ANCS_ATTR_N; id++) {
        if (!(mask & (1u << id))) {
            continue;
        }
        out[n++] = id;
        if (ANCS_LEN_ATTRS & (1u << id)) {
            out[n++] = (uint8_t)max_len;
            out[n++] = (uint8_t)(max_len >> 8);
        }
    }
    return n;
}

size_t ancs_build_action(uint8_t out[6], uint32_t uid, uint8_t action)
{
    const size_t n = put_head(out, ANCS_CMD_ACTION, uid);
    out[n] = action;
    return n + 1;
}

void ancs_asm_begin(ancs_asm_t *a, uint32_t uid, uint16_t mask, uint8_t *out, size_t cap)
{
    *a = (ancs_asm_t){ .uid = uid, .want = mask & ((1u << ANCS_ATTR_N) - 1), .out = out, .cap = cap };
}

/* 一个属性收完：补上实际写进去的长度。放不下被截短时退到完整的 UTF-8 字符边界。 */
static void attr_close(ancs_asm_t *a, bool cut)
{
    uint8_t *d = a->out + a->at + 3;
    if (cut) {
        while (a->kept > 0 && (d[a->kept - 1] & 0xC0) == 0x80) {
            a->kept--;
        }
        if (a->kept > 0 && d[a->kept - 1] >= 0xC0) {
            a->kept--;
        }
    }
    a->out[a->at + 1] = (uint8_t)a->kept;
    a->out[a->at + 2] = (uint8_t)(a->kept >> 8);
    a->len = a->at + 3 + a->kept;
    a->n++;
}

ancs_feed_t ancs_asm_feed(ancs_asm_t *a, const uint8_t *p, size_t n)
{
    for (;;) {
        if (a->head_ok && a->left == 0 && a->want == 0) {
            return ANCS_DONE;
        }
        if (n == 0) {
            return ANCS_MORE;
        }
        if (a->left > 0) {
            const size_t take = n < a->left ? n : a->left;
            const size_t at = a->at + 3 + a->kept;
            const size_t room = a->cap - at;
            const size_t keep = take < room ? take : room;
            memcpy(a->out + at, p, keep);
            a->kept = (uint16_t)(a->kept + keep);
            a->left = (uint16_t)(a->left - take);
            p += take;
            n -= take;
            if (a->left == 0) {
                attr_close(a, keep < take);     /* 前面截短过的话，最后这一片一个字节也放不下 */
            }
            continue;
        }
        a->hdr[a->hn++] = *p++;
        n--;
        if (a->hn < (a->head_ok ? 3 : 5)) {
            continue;
        }
        a->hn = 0;
        if (!a->head_ok) {
            if (a->hdr[0] != ANCS_CMD_GET_ATTR || le32(a->hdr + 1) != a->uid) {
                return ANCS_BAD;
            }
            a->head_ok = true;
            continue;
        }
        const uint8_t id = a->hdr[0];
        if (id >= ANCS_ATTR_N || !(a->want & (1u << id)) || a->len + 3 > a->cap) {
            return ANCS_BAD;
        }
        a->want &= (uint16_t)~(1u << id);
        a->at = a->len;
        a->out[a->at] = id;
        a->kept = 0;
        a->left = (uint16_t)(a->hdr[1] | a->hdr[2] << 8);
        if (a->left == 0) {
            attr_close(a, false);
        }
    }
}

int ancs_q_put(ancs_q_t *q, const ancs_cmd_t *c, ancs_cmd_t *evicted)
{
    int rc = 0;
    if (q->n == ANCS_Q) {
        uint8_t i = 0;
        while (i < q->n && q->c[i].act) {
            i++;
        }
        if (i == q->n) {
            return -1;
        }
        *evicted = q->c[i];
        memmove(&q->c[i], &q->c[i + 1], (size_t)(q->n - i - 1) * sizeof(q->c[0]));
        q->n--;
        rc = 1;
    }
    uint8_t at = q->n;
    if (c->act) {
        for (at = 0; at < q->n && q->c[at].act; at++) {
        }
        memmove(&q->c[at + 1], &q->c[at], (size_t)(q->n - at) * sizeof(q->c[0]));
    }
    q->c[at] = *c;
    q->n++;
    return rc;
}

bool ancs_q_take(ancs_q_t *q, ancs_cmd_t *out)
{
    if (q->n == 0) {
        return false;
    }
    *out = q->c[0];
    q->n--;
    memmove(&q->c[0], &q->c[1], q->n * sizeof(q->c[0]));
    return true;
}
