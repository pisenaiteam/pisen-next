/* tap.h —— 在协议栈和控制器之间旁听 HCI 包。组件内部用。
 *
 * 有两件事 NimBLE 不告诉应用层，只能从这里看：
 *   1. 配对窗口关着时，协议栈自己回「不支持」就完了，没有任何事件（ble_sm.c 的 ble_sm_pair_req_rx）；
 *   2. 一帧通知什么时候真的在空口发完（NOTIFY_TX 在交给下层时就触发了）。
 * 用链接器的 --wrap 接进去，不改 IDF；esp_hosted 自己也是这样接 Wi-Fi 的。 */
#pragma once
#include <stdint.h>
#include "host/ble_hs.h"

void tap_init(void);

/* ble.c 提供。前两个在 NimBLE 主机任务里调 */
void ble_tap_pairing(uint16_t handle);                  /* 对方发来一条配对请求，协议栈还没处理 */
void ble_tap_completed(uint16_t handle, unsigned pkts); /* 控制器报告发完了几个 ACL 包 */
void ble_tap_sent(uint16_t handle, const uint8_t *head, size_t have, size_t pkt_len);
