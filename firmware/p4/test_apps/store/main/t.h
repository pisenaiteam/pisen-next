/* t.h —— 上板测试的小工具 */
#pragma once
#include <stdio.h>
#include <string.h>
#include "plat_common.h"

extern int t_fails;
#define T(c) do { if (!(c)) { printf("  没过 %s:%d  %s\n", __FILE_NAME__, __LINE__, #c); t_fails++; } } while (0)
#define T_EQ(a, b) do { long long a_ = (long long)(a), b_ = (long long)(b); if (a_ != b_) { printf("  没过 %s:%d  %s = %lld，应为 %lld\n", __FILE_NAME__, __LINE__, #a, a_, b_); t_fails++; } } while (0)

/* 可重算的假数据：第 off 个字节只由 off 和 seed 决定 */
void t_fill(uint8_t *p, size_t n, uint32_t off, uint32_t seed);
bool t_same(const uint8_t *p, size_t n, uint32_t off, uint32_t seed);

void t_jobs(void);                    /* 在主任务里跑 */
void t_kv(void *u);
void t_crypto(void *u);
void t_fs(void *vol);                 /* 两个盘都跑一遍 */
void t_sd_speed(void *u);
void t_sd_fault(void *u);
void t_sd_full(void *u);
void t_crash_make(void *u);           /* 写一半就断电 */
void t_crash_check(void *u);
void t_ota_half(void *u);             /* 写一半就重启 */
void t_ota_rest(void *u);
void t_ota_self(void *u);             /* 把正在跑的固件抄到另一个槽，设成启动 */
void t_ota_trial(void *u);            /* 试运行中：应该不许再升级 */
bool t_net_up(void);                  /* 这两个只有 T_NET=1 时才编 */
void t_http(void *u);
