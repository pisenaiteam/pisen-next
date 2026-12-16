/* 首板点亮工程内部用 */
#pragma once
#include "bsp.h"

/* ---------- io.c：菜单同时走 USB 串口和 UART0（TP103/TP104），哪边来字都认。USB 没枚举出来时还有另一边能用 ---------- */
void io_start(void);
void out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int  in_key(uint32_t wait_ms);          /* 等一个字；到点没有返回 -1 */
bool io_opened(void);                   /* 电脑刚打开 USB 串口：返回一次 true */

/* ---------- items.c ---------- */
void menu_show(void);
void menu_run(char key);
void boot_show(void);
