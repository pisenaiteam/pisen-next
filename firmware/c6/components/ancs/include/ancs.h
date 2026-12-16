/* ancs.h —— 苹果通知中心的客户端：iPhone 连上以后，在同一条加密连接上反过来读它的通知。
 * 全部函数只能在 NimBLE 主机任务里调。日志里不许出现通知内容。 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "host/ble_hs.h"
#include "pn_rl.h"

void ancs_init(void);

/* P4 的命令。订阅的那一刻 iPhone 会弹授权框，所以什么时候打开由 P4 定 */
void ancs_enable(bool on);
void ancs_get(const pn_rl_ancs_get_t *g, uint16_t re);
void ancs_act(const pn_rl_ancs_act_t *a, uint16_t re);
void ancs_report(void);         /* 重报状态 */

/* 下面三个由 ble 调 */
void ancs_secured(uint16_t conn);       /* 这条连接已加密、比对过数字、绑定了。已经在服务别的连接就不换 */
void ancs_disconnected(uint16_t conn);
void ancs_notified(uint16_t conn, uint16_t attr, const struct os_mbuf *om);
