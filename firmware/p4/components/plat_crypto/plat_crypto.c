#include "plat_crypto.h"
#include <stdlib.h>
#include <string.h>
#include "esp_random.h"
#include "psa/crypto.h"

#define TAG_LEN 16

static int cerr(psa_status_t s)
{
    switch (s) {
    case PSA_SUCCESS: return PN_OK;
    case PSA_ERROR_INVALID_SIGNATURE: return PN_E_SIG;
    case PSA_ERROR_INVALID_ARGUMENT: return PN_E_ARG;
    case PSA_ERROR_INSUFFICIENT_MEMORY: return PN_E_NOMEM;
    default: return PN_E_INTERNAL;
    }
}

/* P4 没有射频，真随机靠 v3.x 的 TRNG（环振荡器），IDF 开机就打开（esp_hw_support/hw_random.c 的 init_rng）。
 * 不要在应用里调 bootloader_random_disable()：它会把 TRNG 的时钟一起关掉（bootloader_random_esp32p4.c）。 */
static void c_random(void *ctx, void *buf, size_t n) { esp_fill_random(buf, n); }

static int c_sha256(void *ctx, const void *buf, size_t n, uint8_t out[32])
{
    size_t k;
    return cerr(psa_hash_compute(PSA_ALG_SHA_256, buf, n, out, 32, &k));
}

static void *c_sha_new(void *ctx)
{
    psa_hash_operation_t *h = calloc(1, sizeof *h);
    if (h && psa_hash_setup(h, PSA_ALG_SHA_256) != PSA_SUCCESS) { free(h); h = NULL; }
    return h;
}

static int c_sha_add(void *ctx, void *h, const void *buf, size_t n) { return cerr(psa_hash_update(h, buf, n)); }

static int c_sha_end(void *ctx, void *h, uint8_t out[32])
{
    size_t k;
    int r = cerr(psa_hash_finish(h, out, 32, &k));
    psa_hash_abort(h);
    free(h);
    return r;
}

static psa_status_t import_key(psa_key_type_t type, size_t bits, psa_algorithm_t alg, psa_key_usage_t use, const uint8_t *k, size_t n, psa_key_id_t *id)
{
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&a, type);
    psa_set_key_bits(&a, bits);
    psa_set_key_algorithm(&a, alg);
    psa_set_key_usage_flags(&a, use);
    return psa_import_key(&a, k, n, id);
}

static int c_hmac(void *ctx, const uint8_t *key, size_t klen, const void *buf, size_t n, uint8_t out[32])
{
    const psa_algorithm_t alg = PSA_ALG_HMAC(PSA_ALG_SHA_256);
    psa_key_id_t id;
    size_t k;
    psa_status_t s = import_key(PSA_KEY_TYPE_HMAC, 0, alg, PSA_KEY_USAGE_SIGN_MESSAGE, key, klen, &id);
    if (s != PSA_SUCCESS) return cerr(s);
    s = psa_mac_compute(id, alg, buf, n, out, 32, &k);
    psa_destroy_key(id);
    return cerr(s);
}

static int c_verify(void *ctx, const uint8_t pub[64], const uint8_t hash[32], const uint8_t sig[64])
{
    const psa_algorithm_t alg = PSA_ALG_ECDSA(PSA_ALG_SHA_256);
    uint8_t pt[65] = { 0x04 };          /* PSA 要的是「未压缩点」写法，前面多一个 04 */
    psa_key_id_t id;
    memcpy(pt + 1, pub, 64);
    psa_status_t s = import_key(PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1), 256, alg, PSA_KEY_USAGE_VERIFY_HASH, pt, sizeof pt, &id);
    if (s != PSA_SUCCESS) return cerr(s);
    s = psa_verify_hash(id, alg, hash, 32, sig, 64);
    psa_destroy_key(id);
    return cerr(s);
}

static int c_seal(void *ctx, const uint8_t key[32], const uint8_t iv[12], const void *aad, size_t alen, const void *pt, size_t n, uint8_t *ct)
{
    psa_key_id_t id;
    size_t k;
    psa_status_t s = import_key(PSA_KEY_TYPE_AES, 256, PSA_ALG_GCM, PSA_KEY_USAGE_ENCRYPT, key, 32, &id);
    if (s != PSA_SUCCESS) return cerr(s);
    s = psa_aead_encrypt(id, PSA_ALG_GCM, iv, 12, aad, alen, pt ? pt : "", n, ct, n + TAG_LEN, &k);      /* 空正文也不许给空指针 */
    psa_destroy_key(id);
    return cerr(s);
}

static int c_open(void *ctx, const uint8_t key[32], const uint8_t iv[12], const void *aad, size_t alen, const void *ct, size_t n, uint8_t *pt)
{
    psa_key_id_t id;
    size_t k;
    uint8_t none;
    if (n < TAG_LEN) return PN_E_ARG;
    psa_status_t s = import_key(PSA_KEY_TYPE_AES, 256, PSA_ALG_GCM, PSA_KEY_USAGE_DECRYPT, key, 32, &id);
    if (s != PSA_SUCCESS) return cerr(s);
    s = psa_aead_decrypt(id, PSA_ALG_GCM, iv, 12, aad, alen, ct, n, pt ? pt : &none, n - TAG_LEN, &k);
    psa_destroy_key(id);
    return cerr(s);
}

static const pn_crypto_port_t PORT = {
    .random = c_random, .sha256 = c_sha256, .sha256_new = c_sha_new, .sha256_add = c_sha_add, .sha256_end = c_sha_end,
    .hmac = c_hmac, .p256_verify = c_verify, .gcm_seal = c_seal, .gcm_open = c_open,
};
const pn_crypto_port_t *plat_crypto_port(void) { return &PORT; }

esp_err_t plat_crypto_init(void) { return psa_crypto_init() == PSA_SUCCESS ? ESP_OK : ESP_FAIL; }
