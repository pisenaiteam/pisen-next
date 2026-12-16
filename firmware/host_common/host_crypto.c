#include "host_crypto.h"
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/ecdsa.h>
#include <openssl/core_names.h>
#include <openssl/param_build.h>
#include <string.h>

static void h_random(void *ctx, void *buf, size_t n) { (void)ctx; RAND_bytes(buf, (int)n); }

static int h_sha256(void *ctx, const void *buf, size_t n, uint8_t out[32])
{
    (void)ctx; unsigned k = 32;
    return EVP_Digest(buf, n, out, &k, EVP_sha256(), NULL) == 1 ? PN_OK : PN_E_INTERNAL;
}
static void *h_new(void *ctx)
{
    (void)ctx; EVP_MD_CTX *m = EVP_MD_CTX_new();
    if (m && EVP_DigestInit_ex(m, EVP_sha256(), NULL) != 1) { EVP_MD_CTX_free(m); m = NULL; }
    return m;
}
static int h_add(void *ctx, void *h, const void *buf, size_t n) { (void)ctx; return EVP_DigestUpdate(h, buf, n) == 1 ? PN_OK : PN_E_INTERNAL; }
static int h_end(void *ctx, void *h, uint8_t out[32])
{
    (void)ctx; unsigned k = 32; int r = EVP_DigestFinal_ex(h, out, &k);
    EVP_MD_CTX_free(h);
    return r == 1 ? PN_OK : PN_E_INTERNAL;
}
static int h_hmac(void *ctx, const uint8_t *key, size_t klen, const void *buf, size_t n, uint8_t out[32])
{
    (void)ctx; unsigned k = 32;
    return HMAC(EVP_sha256(), key, (int)klen, buf, n, out, &k) ? PN_OK : PN_E_INTERNAL;
}

static EVP_PKEY *mk_key(const uint8_t pub[64], const uint8_t *priv)
{
    uint8_t pt[65] = { 4 };
    memcpy(pt + 1, pub, 64);
    EVP_PKEY *k = NULL;
    OSSL_PARAM_BLD *b = OSSL_PARAM_BLD_new();
    BIGNUM *d = priv ? BN_bin2bn(priv, 32, NULL) : NULL;
    OSSL_PARAM_BLD_push_utf8_string(b, OSSL_PKEY_PARAM_GROUP_NAME, "P-256", 0);
    OSSL_PARAM_BLD_push_octet_string(b, OSSL_PKEY_PARAM_PUB_KEY, pt, sizeof pt);
    if (d) OSSL_PARAM_BLD_push_BN(b, OSSL_PKEY_PARAM_PRIV_KEY, d);
    OSSL_PARAM *p = OSSL_PARAM_BLD_to_param(b);
    EVP_PKEY_CTX *c = EVP_PKEY_CTX_new_from_name(NULL, "EC", NULL);
    if (p && c && EVP_PKEY_fromdata_init(c) == 1) EVP_PKEY_fromdata(c, &k, priv ? EVP_PKEY_KEYPAIR : EVP_PKEY_PUBLIC_KEY, p);
    EVP_PKEY_CTX_free(c); OSSL_PARAM_free(p); OSSL_PARAM_BLD_free(b); BN_free(d);
    return k;
}

static int h_verify(void *ctx, const uint8_t pub[64], const uint8_t hash[32], const uint8_t sig[64])
{
    (void)ctx;
    int r = PN_E_SIG;
    EVP_PKEY *k = mk_key(pub, NULL);
    ECDSA_SIG *s = ECDSA_SIG_new();
    unsigned char *der = NULL;
    if (k && s && ECDSA_SIG_set0(s, BN_bin2bn(sig, 32, NULL), BN_bin2bn(sig + 32, 32, NULL)) == 1) {
        int n = i2d_ECDSA_SIG(s, &der);
        EVP_PKEY_CTX *c = EVP_PKEY_CTX_new(k, NULL);
        if (n > 0 && c && EVP_PKEY_verify_init(c) == 1 && EVP_PKEY_verify(c, der, (size_t)n, hash, 32) == 1) r = PN_OK;
        EVP_PKEY_CTX_free(c);
    }
    OPENSSL_free(der); ECDSA_SIG_free(s); EVP_PKEY_free(k);
    return r;
}

static int h_seal(void *ctx, const uint8_t key[32], const uint8_t iv[12], const void *aad, size_t alen, const void *pt, size_t n, uint8_t *ct)
{
    (void)ctx; int k, r = PN_E_INTERNAL;
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    if (c && EVP_EncryptInit_ex(c, EVP_aes_256_gcm(), NULL, key, iv) == 1 && (!alen || EVP_EncryptUpdate(c, NULL, &k, aad, (int)alen) == 1)
        && EVP_EncryptUpdate(c, ct, &k, pt, (int)n) == 1 && EVP_EncryptFinal_ex(c, ct + n, &k) == 1
        && EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, 16, ct + n) == 1) r = PN_OK;
    EVP_CIPHER_CTX_free(c);
    return r;
}
static int h_open(void *ctx, const uint8_t key[32], const uint8_t iv[12], const void *aad, size_t alen, const void *ct, size_t n, uint8_t *pt)
{
    (void)ctx; int k, r = PN_E_SIG;
    if (n < 16) return PN_E_ARG;
    uint8_t tag[16]; memcpy(tag, (const uint8_t *)ct + n - 16, 16);
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    if (c && EVP_DecryptInit_ex(c, EVP_aes_256_gcm(), NULL, key, iv) == 1 && (!alen || EVP_DecryptUpdate(c, NULL, &k, aad, (int)alen) == 1)
        && EVP_DecryptUpdate(c, pt, &k, ct, (int)(n - 16)) == 1 && EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_TAG, 16, tag) == 1
        && EVP_DecryptFinal_ex(c, pt + n - 16, &k) == 1) r = PN_OK;
    EVP_CIPHER_CTX_free(c);
    return r;
}

const pn_crypto_port_t pn_host_crypto = {
    .random = h_random, .sha256 = h_sha256, .sha256_new = h_new, .sha256_add = h_add, .sha256_end = h_end,
    .hmac = h_hmac, .p256_verify = h_verify, .gcm_seal = h_seal, .gcm_open = h_open,
};

int pn_host_p256_gen(uint8_t priv[32], uint8_t pub[64])
{
    int r = -1; size_t n = 0; uint8_t pt[65]; BIGNUM *d = NULL;
    EVP_PKEY *k = EVP_PKEY_Q_keygen(NULL, NULL, "EC", "P-256");
    if (k && EVP_PKEY_get_octet_string_param(k, OSSL_PKEY_PARAM_PUB_KEY, pt, sizeof pt, &n) == 1 && n == 65
        && EVP_PKEY_get_bn_param(k, OSSL_PKEY_PARAM_PRIV_KEY, &d) == 1 && BN_bn2binpad(d, priv, 32) == 32) { memcpy(pub, pt + 1, 64); r = 0; }
    BN_clear_free(d); EVP_PKEY_free(k);
    return r;
}

int pn_host_p256_sign(const uint8_t priv[32], const uint8_t pub[64], const uint8_t hash[32], uint8_t sig[64])
{
    int r = -1; uint8_t der[80]; size_t n = sizeof der;
    EVP_PKEY *k = mk_key(pub, priv);
    EVP_PKEY_CTX *c = k ? EVP_PKEY_CTX_new(k, NULL) : NULL;
    if (c && EVP_PKEY_sign_init(c) == 1 && EVP_PKEY_sign(c, der, &n, hash, 32) == 1) {
        const unsigned char *p = der;
        ECDSA_SIG *s = d2i_ECDSA_SIG(NULL, &p, (long)n);
        if (s && BN_bn2binpad(ECDSA_SIG_get0_r(s), sig, 32) == 32 && BN_bn2binpad(ECDSA_SIG_get0_s(s), sig + 32, 32) == 32) r = 0;
        ECDSA_SIG_free(s);
    }
    EVP_PKEY_CTX_free(c); EVP_PKEY_free(k);
    return r;
}
