/*
 * bl_ndef.h —— NFC 标签 NT3H2111 里要写哪些字节（纯逻辑，不碰 I2C）。
 * 出处：规格书 NT3H2111_2211 的存储表、会话寄存器表，转述在调研 08 §3.12。
 */
#pragma once
#include "pn_types.h"

#define BL_NFC_BLK          16                      /* I2C 一次读写一块 */
#define BL_NFC_USER_BLK     1                       /* 用户区从块 1 开始，到块 38h 的前 8 字节 */
/* TLV 头 2 + 记录头 5 + 网址（PN_S_URL 含结尾 0，去掉它正好给结束符 FEh 腾位置） */
#define BL_NFC_MAX_BLKS     ((2 + 5 + PN_S_URL + BL_NFC_BLK - 1) / BL_NFC_BLK)
#define BL_NFC_MAX_WRITES   (BL_NFC_MAX_BLKS + 1)

/* 把网址编成一条 URI 记录，补零到整块。url 为空串 = 一条空消息（清掉）。返回块数；太长返回 PN_E_TOOBIG */
int  bl_ndef_build(const char *url, uint8_t out[BL_NFC_MAX_BLKS * BL_NFC_BLK]);

/* 块 0（地址、锁、能力容器）要不要重写。cur = 读回来的块 0；要写时把内容放进 out */
bool bl_ndef_block0(const uint8_t cur[BL_NFC_BLK], uint8_t out[BL_NFC_BLK]);

/* 标签现在是 cur，要变成 want（都是 n 块）：依次写哪几块。返回写几次，0 = 已经一样。
 * 不止改一块时先把第一块写成空消息、最后才写回来，手机在半路读到的是「没有内容」，不会是半截网址 */
typedef struct { uint8_t blk; uint8_t data[BL_NFC_BLK]; } bl_nfc_wr_t;
int  bl_ndef_plan(const uint8_t *cur, const uint8_t *want, int n, bl_nfc_wr_t out[BL_NFC_MAX_WRITES]);
