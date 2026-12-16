/* power.h —— 引脚的初始状态、轻睡，以及和 P4 互相叫醒的两根线（docs/01 第 4 节、docs/调研/07 §4）。
 *
 *   GPIO2 → P4 GPIO7：输出，高 = 有事。
 *   GPIO9 ← P4 GPIO34：输入，低 = P4 自己醒了。它也是启动绑带脚，绝不能输出。
 *
 * P4 醒着时 C6 不许轻睡，否则 SDIO 没人应。 */
#pragma once
#include <stdbool.h>

void power_init(void);
void power_on_call_failed(void (*cb)(void));    /* 深睡的 P4 叫不醒时调，之后可以再叫 */

/* 下面三个由 rl 在持锁时调，都很快返回 */
void power_p4_awake(void);
void power_p4_asleep(bool deep);                /* SLEEP_ACK 已经交给 SDIO */
void power_call_p4(bool deep);                  /* 叫醒：轻睡拉高 GPIO2 等 WAKE_ACK；深睡走 esp_hosted 重新装总线 */
