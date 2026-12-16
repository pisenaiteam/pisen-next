/* gatt.h —— GATT 表（docs/02-协议.md 第 1 节）。组件内部用。 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "host/ble_hs.h"

/* 会发通知的四个特征，顺序就是 gatt_val[] 的下标 */
enum { GATT_BIND_EVT, GATT_BIND_STATE, GATT_CTL_TX, GATT_BULK_TX, GATT_NOTIFIERS };
extern uint16_t gatt_val[GATT_NOTIFIERS];       /* 特征值句柄 */

void gatt_register(void);
int  gatt_notifier(uint8_t chan);               /* 通道 → 下标；不是发通知的通道返回 -1 */
uint8_t gatt_notifier_chan(int i);

/* ble.c 提供：App 读、写某个通道。返回 ATT 错误码，0 = 成功 */
int ble_on_read(uint16_t handle, uint8_t chan, uint16_t offset, struct os_mbuf *om);
int ble_on_write(uint16_t handle, uint8_t chan, struct os_mbuf *om);
