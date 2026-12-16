#include "mk.h"
#include <openssl/evp.h>
#include <stdio.h>
#include <string.h>
#include "esp_rom_crc.h"

void mk_put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }
uint32_t mk_get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
void mk_sha256(const void *p, size_t n, uint8_t out[32]) { EVP_Digest(p, n, out, NULL, EVP_sha256(), NULL); }
void mk_md5(const void *p, size_t n, char hex[33])
{
    uint8_t d[16];
    EVP_Digest(p, n, d, NULL, EVP_md5(), NULL);
    for (int i = 0; i < 16; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
}

void mk_image_seal(uint8_t *img, size_t n)
{
    uint8_t sum = 0xEF;
    size_t at = 24;
    for (int i = 0; i < img[1]; i++) {
        uint32_t k = mk_get32(img + at + 4);
        at += 8;
        while (k--) sum ^= img[at++];
    }
    img[n - 33] = sum;
    mk_sha256(img, n - 32, img + n - 32);
}

bool mk_boots(const uint8_t *img, size_t max)
{
    size_t at = 24;
    if (img[0] != 0xE9 || img[1] > 16) return false;
    for (int i = 0; i < img[1]; i++) {
        if (at + 8 > max) return false;
        at += 8 + (size_t)mk_get32(img + at + 4);
    }
    const size_t n = ((at + 16) & ~(size_t)15) + 32;
    uint8_t sha[32];
    if (n > max) return false;
    mk_sha256(img, n - 32, sha);
    return !memcmp(sha, img + n - 32, 32);
}

size_t mk_image(uint8_t *out, int chip, const char *ver, size_t body, unsigned seed)
{
    const size_t part[3] = { 400, (body - 400) / 8 * 4, body - 400 - (body - 400) / 8 * 4 };
    const uint8_t head[24] = { 0xE9, 3, 2, 0x20, [8] = 0xEE, [12] = (uint8_t)chip, [17] = 99, [23] = 1 };
    memcpy(out, head, 24);
    size_t at = 24;
    for (int i = 0; i < 3; i++) {
        mk_put32(out + at, 0x42000020 + i * 0x10000u);
        mk_put32(out + at + 4, (uint32_t)part[i]);
        at += 8;
        for (size_t k = 0; k < part[i]; k++) out[at + k] = (uint8_t)((seed = seed * 1103515245u + 12345u) >> 16);
        if (!i) {
            memset(out + at, 0, 256);
            if (ver) {
                mk_put32(out + at, 0xABCD5432);
                strcpy((char *)out + at + 16, ver);
                strcpy((char *)out + at + 48, "pisen_next_c6");
            }
        }
        at += part[i];
    }
    const size_t n = ((at + 16) & ~(size_t)15) + 32;
    memset(out + at, 0, n - at);
    mk_image_seal(out, n);
    return n;
}

size_t mk_ptab(uint8_t out[3072])
{
    static const struct { uint8_t type, sub; uint32_t at, size; const char *name; } T[] = {
        { 1, 0x02, 0x9000, 0x6000, "nvs" }, { 1, 0x00, 0xF000, 0x2000, "otadata" },
        { 0, 0x10, 0x20000, 0x1E0000, "ota_0" }, { 0, 0x11, 0x200000, 0x1E0000, "ota_1" },
    };
    memset(out, 0xFF, 3072);
    uint8_t *p = out;
    for (int i = 0; i < 4; i++, p += 32) {
        memset(p, 0, 32);
        p[0] = 0xAA; p[1] = 0x50; p[2] = T[i].type; p[3] = T[i].sub;
        mk_put32(p + 4, T[i].at);
        mk_put32(p + 8, T[i].size);
        strcpy((char *)p + 12, T[i].name);
    }
    p[0] = p[1] = 0xEB;
    EVP_Digest(out, (size_t)(p - out), p + 16, NULL, EVP_md5(), NULL);
    return 3072;
}

void mk_kit_seal(uint8_t *k)
{
    mk_put32(k + 28, esp_rom_crc32_le(esp_rom_crc32_le(0, k, 28), k + 32, mk_get32(k + 24) - 32));
}

void mk_c6img(mk_t *m, uint8_t *img, size_t boot_body, size_t app_body, const char *ver, unsigned seed)
{
    m->img = img;
    m->boot_n = mk_image(m->boot, MK_C6, NULL, boot_body, seed);
    m->app_n = mk_image(m->app, MK_C6, ver, app_body, seed + 1);
    mk_ptab(m->ptab);
    memset(img, 0xFF, MK_PART);
    memcpy(img, m->app, m->app_n);
    uint8_t *k = img + MK_KIT;
    const uint32_t h[7] = { 0x4B364350, 1, 32, (uint32_t)m->boot_n, 32 + (uint32_t)m->boot_n, 3072, 32 + (uint32_t)m->boot_n + 3072 };
    for (int i = 0; i < 7; i++) mk_put32(k + 4 * i, h[i]);
    memcpy(k + 32, m->boot, m->boot_n);
    memcpy(k + 32 + m->boot_n, m->ptab, 3072);
    mk_kit_seal(k);
}
