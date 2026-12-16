/* pn_token.c —— 见 pn_token.h。 */
#include "pn_token.h"
#include <string.h>

typedef struct { const uint8_t *p; size_t n; bool bad; } rd_t;

static const uint8_t *take(rd_t *r, size_t n)
{
    static const uint8_t ZERO[256];
    if (r->n < n) { r->bad = true; r->n = 0; return ZERO; }
    const uint8_t *p = r->p;
    r->p += n; r->n -= n;
    return p;
}
static uint8_t  u8(rd_t *r) { return *take(r, 1); }
static uint32_t u32(rd_t *r) { const uint8_t *p = take(r, 4); return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void     raw(rd_t *r, uint8_t *out, size_t n) { memcpy(out, take(r, n), n); }

/* 长度 u8 ‖ 文字。clip = 太长时截断，否则算格式不对 */
static void text(rd_t *r, char *out, size_t cap, bool clip)
{
    size_t n = u8(r); const char *s = (const char *)take(r, n);
    if (r->bad || (!clip && n >= cap) || !pn_utf8_valid(s, n) || memchr(s, 0, n)) { r->bad = true; return; }
    n = pn_utf8_clip(s, n, cap - 1);
    memcpy(out, s, n); out[n] = 0;
}

bool pn_token_parse(pn_token_t *t, const uint8_t *b, size_t n)
{
    rd_t r = { b, n, false };
    memset(t, 0, sizeof *t);
    if (memcmp(take(&r, 3), "PN1", 3)) return false;
    t->typ = u8(&r); t->kid = u8(&r);
    if (t->typ == PN_TOK_FW) {
        t->target = u8(&r);
        text(&r, t->ver, sizeof t->ver, false);
        t->size = u32(&r); raw(&r, t->sha256, 32);
        return !r.bad && !r.n;
    }
    text(&r, t->device_id, sizeof t->device_id, false);
    raw(&r, t->bind_id, 16);
    switch (t->typ) {
    case PN_TOK_BIND:
        take(&r, 8);                                /* account_tag：给云端对账用，背夹不看 */
        raw(&r, t->chal, 16); t->iat = u32(&r); t->exp = u32(&r);
        text(&r, t->acct, sizeof t->acct, true);
        break;
    case PN_TOK_UNBIND: raw(&r, t->cmd_id, 16); t->iat = u32(&r); break;
    case PN_TOK_SWAP: case PN_TOK_REKEY: raw(&r, t->chal, 16); raw(&r, t->new_id, 16); t->iat = u32(&r); break;
    default: return false;
    }
    return !r.bad && !r.n;
}

size_t pn_proof_msg(uint8_t out[PN_PROOF_MAX], const char *label, const char *id, const void *a, size_t an, const void *b, size_t bn)
{
    size_t l = strlen(label), d = strlen(id);
    memcpy(out, label, l); memcpy(out + l, id, d); memcpy(out + l + d, a, an);
    if (bn) memcpy(out + l + d + an, b, bn);
    return l + d + an + bn;
}

void pn_proof_ended(uint8_t out[5], uint8_t why, uint32_t ctr) { out[0] = why; for (int i = 0; i < 4; i++) out[1 + i] = (uint8_t)(ctr >> (8 * i)); }

bool pn_dev_id_ok(const char *id, uint8_t tail[2])
{
    uint8_t v[4] = { 0 };
    if (strlen(id) != 13 || memcmp(id, "PSN-", 4) || id[8] != '-') return false;
    for (int i = 0; i < 8; i++) {
        char k = id[4 + i + i / 4]; int x = k >= '0' && k <= '9' ? k - '0' : k >= 'A' && k <= 'F' ? k - 'A' + 10 : -1;
        if (x < 0) return false;
        v[i / 2] = (uint8_t)(v[i / 2] << 4 | x);
    }
    if (tail) memcpy(tail, v, 2);
    return true;
}
