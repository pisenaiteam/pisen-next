/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 按宿主给的时区偏移换算日期。不用 localtime：云端一个进程要同时服务不同时区的用户，进程时区不能当用户时区。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int year, mon, day, hour, min;
    int wday;   /* 0 = 周日 */
} ca_tm_t;

/* epoch 秒，tz_min = 比 UTC 快多少分钟（北京 480） */
ca_tm_t ca_local(int64_t epoch, int tz_min);
/* 「2026-10-30T19:30」→ epoch 秒；格式不对、日期不存在返回 false */
bool ca_parse_local(const char *s, int tz_min, int64_t *epoch);
/* 「2026年10月30日 星期五 19:30」 */
void ca_now_text(int64_t epoch, int tz_min, char *out, size_t cap);
