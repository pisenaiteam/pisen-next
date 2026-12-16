/* timekeep.h —— 靠 32.768 kHz 晶振走的准时间，和四个闹钟。都在 NimBLE 主机任务里调。 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "pn_rl.h"

void timekeep_init(void);
bool timekeep_xtal_ok(void);                    /* 慢钟确实在用晶振；不是的话时间只能当个大概 */
void timekeep_set(const pn_rl_time_t *t);
void timekeep_get(pn_rl_time_t *out);
void timekeep_alarm(uint8_t id, int64_t at_ms); /* at_ms = 0 取消 */
