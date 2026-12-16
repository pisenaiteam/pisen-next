/*
 * test_token.c —— protocol/fixtures/{sign,proof}.json：要签名的字节怎么拆、签名怎么验、背夹的证明怎么算。
 */
#include "../link/fx.h"
#include "host_crypto.h"
#include "bind/pn_bind_i.h"

#define Y pn_host_crypto

static void pub_of(const cJSON *j, int kid, uint8_t pub[64])
{
    const cJSON *k;
    memset(pub, 0, 64);
    cJSON_ArrayForEach(k, fx_arr(j, "keys")) if (pn_jn(k, "kid", -1) == kid) fx_into(k, "pub", pub, 64);
}

static bool signed_ok(const uint8_t *b, size_t n, const uint8_t pub[64], const uint8_t sig[64]) { uint8_t h[32]; return !Y.sha256(NULL, b, n, h) && !Y.p256_verify(NULL, pub, h, sig); }

static void same_hex(const cJSON *f, const char *k, const uint8_t *got, size_t n) { const char *h = pn_js(f, k, NULL); if (h) CHECK_HEX(got, n, h); }

static void same_fields(const pn_token_t *t, const cJSON *f)
{
    static const char *const TARGET[] = { "", "p4", "c6", "res" }; const cJSON *v;
    if (pn_js(f, "device_id", NULL)) CHECK_STR(t->device_id, pn_js(f, "device_id", ""));
    same_hex(f, "bind_id", t->bind_id, 16); same_hex(f, "chal", t->chal, 16); same_hex(f, "cmd_id", t->cmd_id, 16); same_hex(f, "new_bind_id", t->new_id, 16); same_hex(f, "sha256", t->sha256, 32);
    if (cJSON_GetObjectItemCaseSensitive(f, "iat")) CHECK_INT(t->iat, pn_jn(f, "iat", -1));
    if (cJSON_GetObjectItemCaseSensitive(f, "exp")) CHECK_INT(t->exp, pn_jn(f, "exp", -1));
    if (pn_js(f, "acct_mask", NULL)) CHECK_STR(t->acct, pn_js(f, "acct_mask", ""));
    if (pn_js(f, "ver", NULL)) CHECK_STR(t->ver, pn_js(f, "ver", ""));
    if (cJSON_GetObjectItemCaseSensitive(f, "size")) CHECK_INT(t->size, pn_jn(f, "size", -1));
    if ((v = cJSON_GetObjectItemCaseSensitive(f, "target"))) { if (cJSON_IsNumber(v)) CHECK_INT(t->target, v->valueint); else CHECK_STR(TARGET[t->target & 3], v->valuestring); }
}

PN_TEST(sign_cases)
{
    cJSON *j = fx_load("sign"); const cJSON *c, *x; REQUIRE(j); int typs = 0;
    cJSON_ArrayForEach(c, fx_arr(j, "cases")) {
        const char *name = pn_js(c, "name", "?"); fx_bytes_t b = fx_hex(c, "bytes"); pn_token_t t; uint8_t h[32], sig[64], pub[64];
        if (!pn_token_parse(&t, b.d, b.n)) { PN_FAIL_("「%s」拆不开", name); free(b.d); continue; }
        CHECK_INT(t.typ, pn_jn(c, "typ", -1)); CHECK_INT(t.kid, pn_jn(c, "kid", -1)); same_fields(&t, cJSON_GetObjectItemCaseSensitive(c, "fields"));
        typs |= 1 << t.typ;
        Y.sha256(NULL, b.d, b.n, h); CHECK_HEX(h, 32, pn_js(c, "sha256", ""));
        fx_into(c, "sig", sig, 64); pub_of(j, t.kid, pub);
        if (!signed_ok(b.d, b.n, pub, sig)) PN_FAIL_("「%s」验签没过", name);
        /* 哪一位变了都不许过 */
        cJSON_ArrayForEach(x, fx_arr(c, "flip_bytes")) { b.d[x->valueint] ^= 1; if (signed_ok(b.d, b.n, pub, sig)) PN_FAIL_("「%s」第 %d 个字节改了还能过", name, x->valueint); b.d[x->valueint] ^= 1; }
        cJSON_ArrayForEach(x, fx_arr(c, "flip_sig")) { sig[x->valueint] ^= 1; if (signed_ok(b.d, b.n, pub, sig)) PN_FAIL_("「%s」签名第 %d 个字节改了还能过", name, x->valueint); sig[x->valueint] ^= 1; }
        /* 别人的公钥 */
        uint8_t other[64]; pub_of(j, t.kid == 1 ? 2 : 1, other);
        CHECK(!signed_ok(b.d, b.n, other, sig));
        free(b.d);
    }
    CHECK_INT(typs, 1 << 1 | 1 << 2 | 1 << 3 | 1 << 4 | 1 << 5);
    cJSON_ArrayForEach(c, fx_arr(j, "malformed")) {
        fx_bytes_t b = fx_hex(c, "bytes"); pn_token_t t;
        if (pn_token_parse(&t, b.d, b.n)) PN_FAIL_("坏的也拆开了：%s", pn_js(c, "why", ""));
        pn_checks++;
        free(b.d);
    }
    cJSON_Delete(j);
}

/* 从头到尾每个长度都截一次、每个字节都改一次：不越界（每份都是正好那么大的内存），长短不合的一律不收 */
PN_TEST(parse_never_reads_past_the_end)
{
    cJSON *j = fx_load("sign"); const cJSON *c; REQUIRE(j);
    cJSON_ArrayForEach(c, fx_arr(j, "cases")) {
        fx_bytes_t b = fx_hex(c, "bytes"); pn_token_t t;
        for (size_t n = 0; n < b.n; n++) { uint8_t *d = malloc(n ? n : 1); memcpy(d, b.d, n); if (pn_token_parse(&t, d, n)) PN_FAIL_("「%s」截到 %zu 字节也收了", pn_js(c, "name", ""), n); free(d); }
        for (size_t i = 0; i < b.n; i++) for (int v = 0; v < 256; v += 51) {
            uint8_t *d = malloc(b.n); memcpy(d, b.d, b.n); d[i] = (uint8_t)v;
            if (pn_token_parse(&t, d, b.n)) { CHECK(strlen(t.device_id) < sizeof t.device_id); CHECK(strlen(t.acct) < sizeof t.acct); CHECK(pn_utf8_valid(t.acct, strlen(t.acct))); }
            free(d);
        }
        free(b.d);
    }
    cJSON_Delete(j);
}

PN_TEST(proof_cases)
{
    cJSON *j = fx_load("proof"); const cJSON *c; REQUIRE(j); int n = 0;
    uint8_t key[32], chal[16], bid[16], cmd[16], nonce[16]; const char *id = pn_js(j, "device_id", "");
    fx_into(j, "device_key", key, 32); fx_into(j, "chal", chal, 16); fx_into(j, "bind_id", bid, 16); fx_into(j, "cmd_id", cmd, 16); fx_into(j, "nonce", nonce, 16);
    cJSON_ArrayForEach(c, fx_arr(j, "cases")) {
        const char *k = pn_js(c, "kind", ""); uint8_t m[PN_PROOF_MAX], mac[32], tail[5]; size_t len = 0;
        if (!strcmp(k, "info")) len = pn_proof_msg(m, "info", id, chal, 16, NULL, 0);
        else if (!strcmp(k, "bind")) len = pn_proof_msg(m, "bind", id, bid, 16, NULL, 0);
        else if (!strcmp(k, "unbind")) len = pn_proof_msg(m, "unbind", id, bid, 16, cmd, 16);
        else if (!strcmp(k, "ended")) { pn_proof_ended(tail, (uint8_t)pn_jn(c, "why", 0), (uint32_t)pn_jn(c, "ctr", 0)); len = pn_proof_msg(m, "ended", id, bid, 16, tail, 5); }
        else if (!strcmp(k, "cloud")) len = pn_proof_msg(m, "cloud", id, nonce, 16, NULL, 0);
        else PN_FAIL_("不认识的证明 %s", k);
        CHECK(len <= PN_PROOF_MAX); CHECK_HEX(m, len, pn_js(c, "msg", ""));
        Y.hmac(NULL, key, 32, m, len, mac); CHECK_HEX(mac, 32, pn_js(c, "mac", ""));
        n++;
    }
    CHECK_INT(n, 6);
    cJSON_Delete(j);
}

PN_TEST(device_id_shape)
{
    uint8_t t[2];
    CHECK(pn_dev_id_ok("PSN-4E1A-07C2", t)); CHECK_INT(t[0], 0x4E); CHECK_INT(t[1], 0x1A);
    static const char *const BAD[] = { "", "PSN-4E1A-07C", "PSN-4E1A-07C22", "PSN-4e1a-07C2", "PSN_4E1A-07C2", "PSN-4E1A_07C2", "PSN-4E1A-07CG", "XSN-4E1A-07C2" };
    for (size_t i = 0; i < PN_ARRAY_LEN(BAD); i++) if (pn_dev_id_ok(BAD[i], NULL)) PN_FAIL_("「%s」不该过", BAD[i]);
}

PN_MAIN()
