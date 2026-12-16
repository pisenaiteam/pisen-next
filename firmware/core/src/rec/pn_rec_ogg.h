/*
 * pn_rec_ogg.h —— Ogg Opus 的封装和拆检（RFC 3533、RFC 7845）。纯函数，不依赖核心，也不分配内存。
 *
 * 一段录音 = 一个完整的文件：第 0 页 OpusHead，第 1 页 OpusTags，之后每页约 1 秒的声音，末页带结束标志。
 * 每页自带校验和页序号，断电以后能认出写到哪一页为止是好的。
 * App 用同一份样本 protocol/fixtures/ogg.json 拆这里写出来的文件，口径以它为准。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PN_REC_OGG_PRE_SKIP   312      /* 解码时开头要丢掉的样点（48 kHz）。编码器 6.5 毫秒的前瞻 */
#define PN_REC_OGG_RATE       16000    /* 写进文件头的原始采样率 */
#define PN_REC_OGG_PKT_MAX    1275     /* 一帧 Opus 最多多少字节（RFC 6716 3.2.1） */
#define PN_REC_OGG_PAGE_PKTS  64       /* 一页最多放几包。真录音用 17 包，这里留宽是为了能按别的分法对样本 */
#define PN_REC_OGG_HEAD_MAX   160      /* 头两页最多多少字节；vendor 不许超过 64 字节 */

/* 正在攒的一页。正文缓冲由调用方给，至少 per_page × PN_REC_OGG_PKT_MAX 字节 */
typedef struct {
    uint32_t serial;                   /* 流编号：每个文件不同 */
    uint32_t seq;                      /* 下一页的页序号 */
    uint64_t granule;                  /* 已经定稿的页到哪个样点（48 kHz，含 pre-skip） */
    uint32_t spp;                      /* 一包多少样点：60 毫秒 = 2880 */
    int      per_page;
    int      n;                        /* 手上这页有几包 */
    uint32_t segs;                     /* 手上这页用掉几个分段值，一页最多 255 个 */
    uint32_t len;                      /* 手上这页正文多少字节 */
    uint16_t lens[PN_REC_OGG_PAGE_PKTS];
    uint8_t *body; uint32_t cap;
} pn_rec_ogg_t;

uint32_t pn_rec_ogg_crc(uint32_t crc, const void *buf, size_t n);      /* Ogg 的 CRC-32：不反射，初值 0，和 zlib 的不是一种 */

void   pn_rec_ogg_begin(pn_rec_ogg_t *o, uint32_t serial, int frame_ms, int per_page, void *body, uint32_t cap);
size_t pn_rec_ogg_head(pn_rec_ogg_t *o, const char *vendor, uint8_t out[PN_REC_OGG_HEAD_MAX]);        /* 写头两页，返回字节数 */
bool   pn_rec_ogg_fits(const pn_rec_ogg_t *o, size_t n);               /* 这一包还放得进手上这页吗。放不进就先把这页定稿 */
void   pn_rec_ogg_add(pn_rec_ogg_t *o, const void *pkt, size_t n);     /* 空包跳过：有的解码器遇到会停 */
size_t pn_rec_ogg_page_size(const pn_rec_ogg_t *o, int n);             /* 头 n 包定稿要多少字节 */
size_t pn_rec_ogg_page(pn_rec_ogg_t *o, int n, bool eos, uint8_t *out);/* 头 n 包定稿成一页，剩下的留在手上 */

typedef struct {
    uint8_t  flags;                    /* 1 接着上一页的包 2 第一页 4 最后一页 */
    uint64_t granule;
    uint32_t serial, seq;
    uint32_t hlen, blen;               /* 页头、正文各多少字节 */
    int      pkts;                     /* 在这一页里说完的包 */
    bool     open;                     /* 最后一包没说完，要看下一页 */
} pn_rec_ogg_pg_t;
int pn_rec_ogg_parse(const uint8_t *d, size_t n, pn_rec_ogg_pg_t *p);  /* 1 好页；0 没写完；-1 坏了 */

/* 从头走一遍，遇到第一个不对的地方就停。
 * 流编号、页序号、样点位置都要对得上：FAT 的簇会重用，断电后文件尾巴上可能是别的录音留下的完好旧页 */
typedef struct {
    uint32_t good;                     /* 好的部分到哪（字节）。没有声音页时为 0 */
    uint32_t last;                     /* 最后一个好的声音页从哪开始 */
    uint32_t pkts;
    bool     eos;                      /* 好的部分以结束标志收尾 */
} pn_rec_ogg_scan_t;
void pn_rec_ogg_scan(const uint8_t *d, size_t n, uint32_t serial, int frame_ms, pn_rec_ogg_scan_t *s);
void pn_rec_ogg_set_eos(uint8_t *page);                                /* 把一个好页改成末页，重算校验 */

#ifdef __cplusplus
}
#endif
