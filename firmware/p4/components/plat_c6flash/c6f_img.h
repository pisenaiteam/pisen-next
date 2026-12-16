/*
 * c6f_img.h —— c6img 分区里放的东西，和烧之前把它从头到尾验一遍。没有驱动，能在 Mac 上测。
 *
 *   0x000000  C6 的应用镜像。出厂时有一份，以后每次升级 C6 也先写到这里（plat_ota），所以它总是最近的一版
 *   0x1E0000  引导件：32 字节的头 + C6 的引导程序 + C6 的分区表。出厂放好，升级不碰它
 *
 * 引导件的头，八个小端 32 位数：魔数、格式版本、引导程序的偏移和长度、分区表的偏移和长度（偏移从引导件开头数）、
 * 引导件总长、CRC32。CRC 算的是总长以内除了它自己的全部字节。
 * 打包的是 firmware/tools/pack_c6img.py，格式要两边一起改。
 */
#pragma once
#include "c6f_why.h"
#include "pn_port.h"

#define C6F_PART_SIZE 0x200000u
#define C6F_KIT_AT    0x1E0000u         /* 也就是应用镜像最大多大，和 C6 的应用槽一样大 */
#define C6F_KIT_SIZE  0x20000u
#define C6F_KIT_MAGIC 0x4B364350u       /* "PC6K" */
#define C6F_KIT_VER   1u
#define C6F_KIT_HEAD  32u
/* 写到 C6 的哪里。引导程序的位置是芯片定死的，分区表的位置编在引导程序里（firmware/c6 的 CONFIG_PARTITION_TABLE_OFFSET），
 * 打包时核对过。其余的位置从分区表里读 */
#define C6F_BOOT_AT   0x0u
#define C6F_PTAB_AT   0x8000u

typedef struct {
    int (*read)(void *u, uint32_t off, void *buf, size_t n);    /* 读 c6img 分区。返回 PN_OK 或 PN_E_* */
    void *u;
    const pn_crypto_port_t *crypto;
    uint8_t *buf;                       /* 干活用的内存 */
    size_t cap;                         /* 至少 4096，4 的倍数。也是一次发给 C6 多少 */
} c6f_src_t;

#define C6F_BLANK UINT32_MAX            /* 这一段不是写东西，是要它全空（0xFF） */
typedef struct {
    uint32_t src;                       /* 在 c6img 里从哪开始；C6F_BLANK = 擦空 */
    uint32_t at, len;                   /* 在 C6 的闪存里。都是 4 的倍数 */
    char md5[33];                       /* 验镜像时顺手算的，烧之前拿它看要不要烧，烧完拿它核对 */
} c6f_seg_t;

/* 按这个次序写。otadata 擦空 = 从第一个应用槽启动；C6 头一次启动时自己会往里记一条，所以再烧一遍总要擦它 */
enum { C6F_BOOT, C6F_PTAB, C6F_OTADATA, C6F_APP, C6F_SEGS };
typedef struct {
    c6f_seg_t seg[C6F_SEGS];
    uint32_t slot[2];                   /* C6 的两个应用槽在哪。烧的总是第一个 */
    char ver[32];                       /* 应用镜像的版本 */
    uint32_t id;                        /* 应用镜像的 SHA-256 头 4 字节，用来认是不是同一版 */
} c6f_plan_t;

/* 全对才返回 C6F_OK 并填好 out。任何一样不对就是不能烧 */
c6f_why_t c6f_img_check(const c6f_src_t *s, c6f_plan_t *out);

/* 从 at 开始的这一份应用完不完整：C6F_OK 完整，C6F_READ 读不出来，C6F_MEM 内存不够，其余都是坏的。
 * 也拿来看 C6 自己的闪存，那时 s 的偏移就是闪存地址。读的位置和长度都是 4 的倍数 */
c6f_why_t c6f_img_app(const c6f_src_t *s, uint32_t at);
