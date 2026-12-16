/* ota_book.h —— 升级包写到哪了、该擦哪里、断了从哪接。纯 C。 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 擦除和续传的粒度。按 64 KB 擦典型 0.25 s、最坏 1.6 s；按 4 KB 一个个擦，最坏 800 ms 一个（调研 08 §3.10） */
#define OTA_BLK 65536u

typedef struct { uint32_t addr, size, done; } ota_mark_t;      /* 存进 NVS 的断点：写到哪个分区、整包多大、写完多少（OTA_BLK 的整数倍） */

typedef struct {
    ota_mark_t m;
    uint32_t got;        /* 已经写进去多少 */
    uint32_t erased;     /* 擦到哪了，OTA_BLK 的整数倍 */
} ota_book_t;

/* want = 核心想从哪接着写，0 = 从头。返回同意的位置，只会往前退，不会比 want 大 */
uint32_t ota_book_begin(ota_book_t *b, const ota_mark_t *saved, uint32_t addr, uint32_t size, uint32_t want);
/* 接着写 n 个字节之前要先擦多少。从 b->erased 开始擦，0 = 不用擦 */
uint32_t ota_book_erase(const ota_book_t *b, size_t n);
/* 擦完也写完 n 个字节了。返回 true = 又过了一个整块，该把 b->m 存起来 */
bool ota_book_wrote(ota_book_t *b, size_t n);
