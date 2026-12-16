/* 升级：断点续写、校验、双槽、试运行 */
#include "t.h"
#include "esp_image_format.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "plat_crypto.h"
#include "plat_ota.h"

#define OTA plat_ota_port()
#define CR  plat_crypto_port()
enum { HALF_SIZE = 300000, SEED = 50 };

static void want_sha(uint8_t out[32])
{
    uint8_t b[500];
    void *h = CR->sha256_new(NULL);
    for (uint32_t o = 0; o < HALF_SIZE; o += sizeof b) { t_fill(b, sizeof b, o, SEED); CR->sha256_add(NULL, h, b, sizeof b); }
    CR->sha256_end(NULL, h, out);
}

static void feed(uint32_t from, uint32_t to)
{
    uint8_t b[1000];
    while (from < to) {
        size_t n = to - from < sizeof b ? to - from : sizeof b;
        t_fill(b, n, from, SEED);
        int r = OTA->write(NULL, from, b, n);
        if (r) { T_EQ(r, PN_OK); return; }
        from += n;
    }
}

void t_ota_half(void *u)
{
    uint32_t off = 0;
    uint8_t x[4] = { 0 };
    OTA->abort(NULL);
    T_EQ(OTA->write(NULL, 0, x, 4), PN_E_STATE);                        /* 还没 begin */
    T_EQ(OTA->apply(NULL), PN_E_STATE);
    T_EQ(OTA->begin(NULL, 9, 100, &off), PN_E_UNSUPPORTED);
    T_EQ(OTA->begin(NULL, 2, 0x1E0001, &off), PN_E_TOOBIG);               /* 后面是引导件 */
    T_EQ(OTA->begin(NULL, 2, HALF_SIZE, &off), PN_OK); T_EQ(off, 0);
    feed(0, 150000);
    T_EQ(OTA->write(NULL, 0, x, 4), PN_E_STATE);                        /* 位置不对 */
    off = 150000;
    T_EQ(OTA->begin(NULL, 2, HALF_SIZE, &off), PN_OK); T_EQ(off, 150000); /* 只是断了线：原地接着写 */
    feed(150000, 170000);
}

void t_ota_rest(void *u)
{
    uint8_t h[32];
    uint32_t off = 170000;
    want_sha(h);
    T_EQ(OTA->begin(NULL, 2, HALF_SIZE, &off), PN_OK); T_EQ(off, 131072);  /* 重启过：退回 64 KB 边界 */
    feed(off, HALF_SIZE);
    T_EQ(OTA->finish(NULL, h), PN_OK);
    T_EQ(OTA->apply(NULL), PN_E_UNSUPPORTED);                           /* 这个工程里没有 esp_hosted */
    OTA->abort(NULL);

    off = 131072;
    T_EQ(OTA->begin(NULL, 2, HALF_SIZE, &off), PN_OK); T_EQ(off, 0);    /* 放弃过就从头来 */
    feed(0, HALF_SIZE - 1);
    T_EQ(OTA->finish(NULL, h), PN_E_CRC);                               /* 没收齐 */
    off = 0;
    T_EQ(OTA->begin(NULL, 3, HALF_SIZE, &off), PN_OK);                  /* 资源分区 */
    feed(0, HALF_SIZE);
    h[0] ^= 1; T_EQ(OTA->finish(NULL, h), PN_E_CRC); h[0] ^= 1;
    T_EQ(OTA->apply(NULL), PN_E_STATE);
    off = 0;
    T_EQ(OTA->begin(NULL, 3, HALF_SIZE, &off), PN_OK);
    feed(0, HALF_SIZE);
    T_EQ(OTA->finish(NULL, h), PN_OK); T_EQ(OTA->apply(NULL), PN_OK);
}

void t_ota_self(void *u)
{
    const esp_partition_t *run = esp_ota_get_running_partition();
    const esp_partition_pos_t pos = { .offset = run->address, .size = run->size };
    esp_image_metadata_t m = { 0 };
    T_EQ(esp_image_get_metadata(&pos, &m), ESP_OK);
    uint32_t size = m.image_len, off = 0;
    uint8_t *b = plat_psram(4096), h[32];
    void *s = CR->sha256_new(NULL);
    T_EQ(OTA->begin(NULL, 1, size, &off), PN_OK); T_EQ(off, 0);
    int64_t t0 = esp_timer_get_time();
    for (uint32_t o = 0; o < size; o += 4096) {
        size_t n = size - o < 4096 ? size - o : 4096;
        esp_partition_read(run, o, b, n);
        CR->sha256_add(NULL, s, b, n);
        int r = OTA->write(NULL, o, b, n);
        if (r) { T_EQ(r, PN_OK); break; }
    }
    CR->sha256_end(NULL, s, h);
    int64_t t1 = esp_timer_get_time();
    T_EQ(OTA->finish(NULL, h), PN_OK);
    int64_t t2 = esp_timer_get_time();
    T_EQ(OTA->apply(NULL), PN_OK);
    printf("   %lu 字节：写 %lld ms，读回校验 %lld ms，切换 %lld ms\n", (unsigned long)size, (long long)((t1 - t0) / 1000), (long long)((t2 - t1) / 1000), (long long)((esp_timer_get_time() - t2) / 1000));
    plat_free(b);
}

void t_ota_trial(void *u)
{
    uint32_t off = 0;
    T(OTA->on_trial(NULL));
    T_EQ(OTA->begin(NULL, 1, 100000, &off), PN_E_STATE);
}
