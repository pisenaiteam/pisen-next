/* mk.h —— 造小一号的 C6 产物：镜像、分区表、整份 c6img。按格式重写一遍，不用 c6f_img.c 的任何东西 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MK_PART 0x200000u
#define MK_KIT  0x1E0000u

enum { MK_C6 = 13, MK_C3 = 5 };

/* 三段的 ESP 镜像，第一段开头放应用信息（ver 为空就不放）。body 是三段内容一共多少字节，4 的倍数，≥ 600。返回总长 */
size_t mk_image(uint8_t *out, int chip, const char *ver, size_t body, unsigned seed);
void   mk_image_seal(uint8_t *img, size_t n);          /* 改过内容以后重算校验字节和 SHA-256 */
bool   mk_boots(const uint8_t *img, size_t max);       /* C6 的引导程序认不认这一份：SHA-256 对得上 */
size_t mk_ptab(uint8_t out[3072]);                     /* 和 firmware/c6/partitions.csv 一样的表 */
void   mk_kit_seal(uint8_t *kit);                      /* 改过引导件以后重算 CRC */

typedef struct { uint8_t *img; uint8_t boot[8192], ptab[3072], app[65536]; size_t boot_n, app_n; } mk_t;
void mk_c6img(mk_t *m, uint8_t *img, size_t boot_body, size_t app_body, const char *ver, unsigned seed);

void mk_sha256(const void *p, size_t n, uint8_t out[32]);
void mk_md5(const void *p, size_t n, char hex[33]);
void mk_put32(uint8_t *p, uint32_t v);
uint32_t mk_get32(const uint8_t *p);
