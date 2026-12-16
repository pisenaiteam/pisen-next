/* t.h —— 几个文件共用的小东西 */
#pragma once
#include "esp_log.h"
#include "plat_radio.h"

extern int t_pass, t_fail;
#define OK(cond, fmt, ...) do { const bool ok_ = (cond); ok_ ? t_pass++ : t_fail++; \
    printf("[%s] " fmt "\n", ok_ ? "过" : "没过", ##__VA_ARGS__); } while (0)

/* 等一个事件，途中别的事件顺手处理掉（打印、局域网上收到什么就发回去） */
bool t_wait(pn_ev_type_t want, uint32_t ms, pn_ev_t *out);

extern uint32_t t_rooms;         /* 见过几次 LAN 的 LINK_ROOM */
void t_lan(void);                /* t_lan.c：自己连自己 */
