/*
 * pn_outer.h —— TCP、USB 的外层：在每帧外面写明属于哪个通道、有多长（docs/02 第 1 节）。
 * 纯函数，不依赖核心：模拟器的 TCP、P4 的 USB 命令串口、宿主测试用同一份。
 *
 *   TCP：通道 ‖ u16 长度 ‖ 帧
 *   USB：0x7E ‖ 通道 ‖ u16 长度 ‖ 帧 ‖ u16 CRC16（算 通道‖长度‖帧）
 *
 *   static uint8_t buf[PN_OUTER_BUF];
 *   pn_outer_t o = { .buf = buf };
 *   收到字节：pn_usb_feed(&o, d, n, on_frame, u);     // 每收完一帧叫一次 on_frame，里面不许再喂同一个 o
 *   收了一半又有 100 ms 没来新字节：pn_usb_idle(&o, on_frame, u);
 *   重新连上：o.r = o.w = 0;
 */
#pragma once
#include "pn_types.h"

#define PN_OUTER_MAX 4096                   /* 一帧最多多少字节 */
#define PN_OUTER_BUF (PN_OUTER_MAX + 6)     /* 装得下一整帧就够：缓冲满时总能往前走一步 */
#define PN_OUTER_IDLE_MS 100

typedef struct { uint8_t *buf; size_t r, w; uint32_t bad, skipped; } pn_outer_t;    /* bad：丢了几个 0x7E；skipped：丢了几个字节 */
typedef void (*pn_outer_fn)(void *u, uint8_t chan, const uint8_t *frame, size_t n);

bool   pn_outer_chan_ok(uint8_t chan);
/* 包好的总长。通道不认识、帧太长、out 放不下返回 0 */
size_t pn_tcp_wrap(uint8_t *out, size_t cap, uint8_t chan, const void *frame, size_t n);
size_t pn_usb_wrap(uint8_t *out, size_t cap, uint8_t chan, const void *frame, size_t n);
/* TCP 不丢字节，通道不认识或太长只能是对方写错了：返回 PN_E_ARG，这条连接要断开 */
int    pn_tcp_feed(pn_outer_t *o, const uint8_t *d, size_t n, pn_outer_fn fn, void *u);
void   pn_usb_feed(pn_outer_t *o, const uint8_t *d, size_t n, pn_outer_fn fn, void *u);
/* 放弃最前面那个 0x7E，从它后面重新找。不这样做的话，杂字节凑出来的一个假长度会让后面的真命令一直等着 */
void   pn_usb_idle(pn_outer_t *o, pn_outer_fn fn, void *u);
