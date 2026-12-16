/*
 * usb_logic.h —— plat_usb 里不碰硬件的判断：发送队列、插拔、录音盘的「插卡」状态、回传测试的花样。
 * 宿主测试编的是同一份（host_tests/usb）。都不加锁，谁用谁管。
 */
#pragma once
#include "pn_types.h"
#include "pn_outer.h"

/* ---------- 命令串口的发送队列：核心往里放整帧，USB 那边按字节往外拿 ---------- */

typedef struct { uint8_t *buf; size_t cap, r, w; bool want; } usb_out_t;

int    usb_out_put(usb_out_t *o, uint8_t chan, const void *frame, size_t n);    /* 整帧放得下才放。PN_OK / PN_E_AGAIN / PN_E_ARG / PN_E_TOOBIG */
int    usb_out_room(usb_out_t *o);                                              /* 还能放几帧最大的 */
size_t usb_out_peek(const usb_out_t *o, const uint8_t **p);
bool   usb_out_eat(usb_out_t *o, size_t n);     /* 拿走 n 字节。返回 true = 有人吃过闭门羹，现在空出一半了，该告诉他 */
void   usb_out_clear(usb_out_t *o);

/* ---------- 插拔 ---------- */

#define USB_GONE_MS   2000      /* 总线静了这么久算拔线。docs/06 FS-11 要求拔线 5 秒内收回录音盘 */
#define USB_SETTLE_MS 100       /* 插头接触的瞬间总线会乱跳，醒来后稳住这么久才算数（TinyUSB usbd.c 的 DCD_EVENT_SUSPEND 注释） */

typedef enum { USB_PLUG_SAME = 0, USB_PLUG_IN, USB_PLUG_OUT, USB_PLUG_SWAP } usb_plug_ev_t;
typedef struct { bool on, asleep; int64_t since; } usb_plug_t;

/* fresh：上次调用以后电脑又枚举过一遍。已经接着的时候再枚举，可能是两秒内换了台电脑，也可能是同一台把口复位了，
 * 分不出来，一律报 SWAP：当成先拔后插，之前答应借出去的录音盘就不算数了。 */
usb_plug_ev_t usb_plug_step(usb_plug_t *p, int64_t now, bool fresh, bool mounted, bool asleep);

/* ---------- 录音盘 ---------- */

#define USB_DISK_SECTOR  512u
#define USB_DISK_IDLE_MS (10 * 60 * 1000)       /* 调研 03 §4.9：10 分钟没有读写就收回 */

typedef struct { uint32_t sectors; bool fresh; int64_t used_at; } usb_disk_t;   /* sectors == 0：没有盘 */
typedef enum { USB_DISK_OK = 0, USB_DISK_NONE, USB_DISK_CHANGED } usb_disk_st_t;

void usb_disk_put(usb_disk_t *d, uint32_t sectors, int64_t now);
void usb_disk_pull(usb_disk_t *d);
/* 电脑来问「好了没」。刚放进来的盘先答一次「换过了」，它才会重新去读容量和分区，不用上次记住的 */
usb_disk_st_t usb_disk_poll(usb_disk_t *d);
bool usb_disk_read_ok(usb_disk_t *d, uint32_t lba, uint32_t n, int64_t now);    /* 能读就顺便记下「刚用过」 */
bool usb_disk_idle(const usb_disk_t *d, int64_t now);

/* ---------- 回传测试：第 i 个字节该是什么。tools/pn_usb.py 的 echo_block() 是同一个算法 ---------- */

/* 4093 是质数，和 512 字节的包、各级缓冲的大小都凑不整：丢一包、重一包、错一位都会显出来 */
#define USB_ECHO_BLOCK 4093u
uint32_t usb_echo_check(const uint8_t *buf, size_t n, uint32_t at);             /* buf 是第 at 个字节起的 n 个，返回错了几个 */
