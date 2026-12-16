#include "pn_test.h"
#include <string.h>
#include "host_crypto.h"
#include "vectors.h"

PN_TEST(vectors)
{
    const pn_crypto_port_t *c = &pn_host_crypto;
    uint8_t w[128], o[128], pub[64], sig[64], h[32], k[32], iv[12], aad[20], pt[64];
    v_hex(V_SHA, w);
    CHECK_INT(c->sha256(NULL, V_SHA_MSG, 3, o), PN_OK); CHECK_MEM(o, w, 32);
    v_hex(V_HMAC, w);
    CHECK_INT(c->hmac(NULL, (const uint8_t *)V_HMAC_KEY, 4, V_HMAC_MSG, strlen(V_HMAC_MSG), o), PN_OK); CHECK_MEM(o, w, 32);
    CHECK_INT(v_hex(V_EC_PUB, pub), 64); CHECK_INT(v_hex(V_EC_SIG, sig), 64);
    c->sha256(NULL, V_EC_MSG, strlen(V_EC_MSG), h);
    CHECK_INT(c->p256_verify(NULL, pub, h, sig), PN_OK);
    sig[0] ^= 1; CHECK_INT(c->p256_verify(NULL, pub, h, sig), PN_E_SIG);
    v_hex(V_GCM_KEY, k); v_hex(V_GCM_IV, iv);
    size_t na = v_hex(V_GCM_AAD, aad), np = v_hex(V_GCM_PT, pt), nc = v_hex(V_GCM_CT, w);
    CHECK_INT(nc, np + 16);
    CHECK_INT(c->gcm_seal(NULL, k, iv, aad, na, pt, np, o), PN_OK); CHECK_MEM(o, w, nc);
    CHECK_INT(c->gcm_open(NULL, k, iv, aad, na, w, nc, o), PN_OK); CHECK_MEM(o, pt, np);
}

PN_MAIN()
