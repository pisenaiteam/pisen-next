/* alarm_tab.h —— 四个一次性闹钟（纯 C，宿主可测）。时刻是世界时毫秒，0 = 没设。 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define ALARM_N 4           /* pn_rl_alarm_t：编号 0–3 */

typedef struct { int64_t at[ALARM_N]; } alarm_tab_t;

bool alarm_set(alarm_tab_t *t, uint8_t id, int64_t at_ms);  /* at_ms ≤ 0 取消；编号不对返回 false */
int  alarm_take_due(alarm_tab_t *t, int64_t now_ms);        /* 取走一个到点的，先到的先给；没有返回 -1 */
int64_t alarm_next(const alarm_tab_t *t);                   /* 最近的时刻；0 = 一个都没有 */
