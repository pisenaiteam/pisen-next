/* hci_ledger.h —— 从标准 HCI 包推出「我们的哪几帧通知真的在空口发完了」（纯 C，宿主可测）。
 *
 * 为什么要自己记：NimBLE 的 NOTIFY_TX 事件在把数据交给下层时就当场触发
 * （IDF 6.1 nimble/host/src/ble_gatts.c 的 ble_gatts_notify_custom），不代表发出去了。
 * 控制器每发完一个 ACL 包会报一次 Number Of Completed Packets（蓝牙核心规范 卷 4 部分 E 7.7.19），
 * 记下每帧通知的最后一片是第几个包，就能对上。 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LEDGER_FRAMES 8         /* 同时在途的帧数上限，不小于 TXQ_WINDOW */
#define LEDGER_PEEK   11        /* 认一帧通知要看的字节数：HCI 头 4 + L2CAP 头 4 + ATT 操作码 1 + 属性句柄 2 */

typedef struct {
    uint32_t sent, done;        /* 交给控制器、控制器报完成的 ACL 包数 */
    uint16_t left;              /* 当前这条 L2CAP 包还差多少字节 */
    bool     ours;              /* 当前这条是不是我们的通知 */
    uint32_t end[LEDGER_FRAMES];/* 在途每一帧的最后一个包是第几个 */
    uint8_t  head, n;
} hci_ledger_t;

/* 主机交给控制器一个 ACL 包。p 是包的开头 min(LEDGER_PEEK, 包长) 字节，val 是我们的通知特征值句柄。 */
void ledger_tx(hci_ledger_t *l, const uint8_t *p, size_t have, size_t pkt_len,
               const uint16_t *val, unsigned nval);
/* 控制器报完成了 pkts 个包；返回因此整条发完的通知帧数。 */
unsigned ledger_completed(hci_ledger_t *l, unsigned pkts);

/* 收到的 ACL 包是不是一条配对请求（安全管理通道 0x0006，操作码 0x01）。 */
bool hci_is_pairing_request(const uint8_t *p, size_t have);
