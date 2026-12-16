#include "c6f_img.h"
#include <string.h>
#include "esp_rom_crc.h"
#include "esp_rom_md5.h"

#define CHIP_C6    13                   /* esp_app_format.h 的 ESP_CHIP_ID_ESP32C6 */
#define SEG_MAX    16                   /* 同上，ESP_IMAGE_MAX_SEGMENTS */
#define IMG_HEAD   24
#define SECTOR     4096u
#define FLASH_SIZE 0x400000u            /* ESP32-C6FH4，片内 4 MB */

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t min32(uint32_t a, uint32_t b) { return a < b ? a : b; }

static void md5_hex(md5_context_t *m, char out[33])
{
    static const char H[] = "0123456789abcdef";
    uint8_t d[16];
    esp_rom_md5_final(d, m);
    for (int i = 0; i < 16; i++) {
        out[2 * i] = H[d[i] >> 4];
        out[2 * i + 1] = H[d[i] & 15];
    }
    out[32] = 0;
}

/* 一份 ESP 镜像。总长不写在头里，要一段一段数过去；怎么补齐、校验字节和 SHA-256 在哪，照 IDF 的 esp_image_format.c */
static c6f_why_t image(const c6f_src_t *s, uint32_t max, c6f_seg_t *g, uint8_t sha[32], c6f_why_t bad)
{
    uint8_t h[IMG_HEAD], tail[48];
    if (s->read(s->u, g->src, h, sizeof h)) return C6F_READ;
    if (h[0] != 0xE9 || !h[1] || h[1] > SEG_MAX || h[23] != 1 /* 末尾带 SHA-256 */) return bad;
    if ((h[12] | h[13] << 8) != CHIP_C6) return C6F_CHIP;

    uint8_t sum = 0xEF;
    uint32_t end = IMG_HEAD;
    for (int i = 0; i < h[1]; i++) {
        uint8_t sh[8];
        if (max - end < sizeof sh) return bad;
        if (s->read(s->u, g->src + end, sh, sizeof sh)) return C6F_READ;
        end += sizeof sh;
        const uint32_t n = le32(sh + 4);
        if (n % 4 || n > max - end) return bad;
        end += n;
        for (int k = 0; k < 8; k++) sum ^= sh[k];       /* 校验字节只管段里的内容。下面整片一起异或，这里先把段头抵掉 */
    }
    const uint32_t body = (end + 16) & ~15u;            /* 补到 16 的倍数，最后一个字节是校验 */
    g->len = body + 32;
    if (g->len > max) return bad;

    md5_context_t md;
    esp_rom_md5_init(&md);
    void *hs = s->crypto->sha256_new(NULL);
    c6f_why_t w = hs ? C6F_OK : C6F_MEM;
    for (uint32_t off = 0, n; !w && off < g->len; off += n) {
        n = min32(g->len - off, (uint32_t)s->cap);
        if (s->read(s->u, g->src + off, s->buf, n)) w = C6F_READ;
        esp_rom_md5_update(&md, s->buf, n);
        if (off < body && s->crypto->sha256_add(NULL, hs, s->buf, min32(n, body - off))) w = C6F_READ;
        for (uint32_t i = off < IMG_HEAD ? IMG_HEAD : off; i < end && i < off + n; i++) sum ^= s->buf[i - off];
    }
    if (hs && s->crypto->sha256_end(NULL, hs, sha)) w = C6F_READ;
    if (!w && s->read(s->u, g->src + body - 16, tail, sizeof tail)) w = C6F_READ;
    if (w) return w;
    md5_hex(&md, g->md5);
    return tail[15] == sum && !memcmp(tail + 16, sha, 32) ? C6F_OK : bad;
}

/* C6 的分区表：每条 32 字节，AA 50 开头。只要三样：otadata 在哪、两个应用槽在哪 */
static bool table(const uint8_t *t, uint32_t len, c6f_plan_t *p)
{
    uint32_t room[2] = { 0 };
    for (; len >= 32 && t[0] == 0xAA && t[1] == 0x50; t += 32, len -= 32) {
        const uint32_t at = le32(t + 4), size = le32(t + 8);
        if (at % SECTOR || size % SECTOR || !size || at > FLASH_SIZE || size > FLASH_SIZE - at) return false;
        if (t[2] == 1 && t[3] == 0x00) p->seg[C6F_OTADATA] = (c6f_seg_t){ .src = C6F_BLANK, .at = at, .len = size };
        if (t[2] == 0 && (t[3] == 0x10 || t[3] == 0x11)) { p->slot[t[3] & 1] = at; room[t[3] & 1] = size; }
    }
    /* 槽比暂存区小的话，暂存区里放得下的就不一定写得进去 */
    return p->seg[C6F_OTADATA].len && room[0] >= C6F_KIT_AT && room[1] >= C6F_KIT_AT;
}

static c6f_why_t kit(const c6f_src_t *s, c6f_plan_t *p)
{
    uint8_t h[C6F_KIT_HEAD], sha[32];
    if (s->read(s->u, C6F_KIT_AT, h, sizeof h)) return C6F_READ;
    if (le32(h) != C6F_KIT_MAGIC || le32(h + 4) != C6F_KIT_VER) return C6F_NO_KIT;
    const uint32_t boot = le32(h + 8), boot_n = le32(h + 12), tab = le32(h + 16), tab_n = le32(h + 20), len = le32(h + 24);
    if (len > C6F_KIT_SIZE || boot < C6F_KIT_HEAD || boot > len || boot_n > len - boot || tab < C6F_KIT_HEAD || tab > len ||
        tab_n > len - tab || tab_n > SECTOR || (boot | tab | tab_n) % 4) return C6F_BAD_KIT;

    uint32_t crc = esp_rom_crc32_le(0, h, 28);
    for (uint32_t off = C6F_KIT_HEAD, n; off < len; off += n) {
        n = min32(len - off, (uint32_t)s->cap);
        if (s->read(s->u, C6F_KIT_AT + off, s->buf, n)) return C6F_READ;
        crc = esp_rom_crc32_le(crc, s->buf, n);
    }
    if (crc != le32(h + 28)) return C6F_BAD_KIT;

    c6f_seg_t *g = p->seg;
    g[C6F_BOOT] = (c6f_seg_t){ .src = C6F_KIT_AT + boot, .at = C6F_BOOT_AT };
    const c6f_why_t w = image(s, min32(boot_n, C6F_PTAB_AT), &g[C6F_BOOT], sha, C6F_BAD_KIT);
    if (w) return w;

    g[C6F_PTAB] = (c6f_seg_t){ .src = C6F_KIT_AT + tab, .at = C6F_PTAB_AT, .len = tab_n };
    if (s->read(s->u, g[C6F_PTAB].src, s->buf, tab_n)) return C6F_READ;
    if (!table(s->buf, tab_n, p)) return C6F_BAD_KIT;
    g[C6F_APP] = (c6f_seg_t){ .src = 0, .at = p->slot[0] };
    md5_context_t md;
    esp_rom_md5_init(&md);
    esp_rom_md5_update(&md, s->buf, tab_n);
    md5_hex(&md, g[C6F_PTAB].md5);
    memset(s->buf, 0xFF, s->cap);
    esp_rom_md5_init(&md);
    for (uint32_t off = 0, n = g[C6F_OTADATA].len; off < n; off += s->cap) esp_rom_md5_update(&md, s->buf, min32(n - off, (uint32_t)s->cap));
    md5_hex(&md, g[C6F_OTADATA].md5);
    return C6F_OK;
}

c6f_why_t c6f_img_check(const c6f_src_t *s, c6f_plan_t *p)
{
    memset(p, 0, sizeof *p);
    c6f_why_t w = kit(s, p);
    uint8_t sha[32], d[64];
    if (!w) w = image(s, C6F_KIT_AT, &p->seg[C6F_APP], sha, C6F_BAD_APP);
    if (!w && s->read(s->u, IMG_HEAD + 8, d, sizeof d)) w = C6F_READ;
    if (w) return w;
    if (le32(d) != 0xABCD5432) return C6F_BAD_APP;      /* esp_app_desc_t 在第一段开头。没有它的不是应用，C6 的引导程序不会启动它 */
    memcpy(p->ver, d + 16, sizeof p->ver - 1);
    p->id = le32(sha);
    return C6F_OK;
}

c6f_why_t c6f_img_app(const c6f_src_t *s, uint32_t at)
{
    c6f_seg_t g = { .src = at };
    uint8_t sha[32];
    return image(s, C6F_KIT_AT, &g, sha, C6F_BAD_APP);
}
