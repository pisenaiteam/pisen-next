/* pn_uuid.h —— 服务和特征的 128 位编号（docs/02-协议.md 第 1 节），按空口的小端字节序写。
 * 同一服务里只有一个字节不同，所以做成带参数的宏。BLE_UUID128_INIT() 也用这个顺序。 */
#pragma once

/* 5b793fXX-279b-451e-9f84-a4291d745151 */
#define PN_UUID_BIND(x) 0x51, 0x51, 0x74, 0x1d, 0x29, 0xa4, 0x84, 0x9f, 0x1e, 0x45, 0x9b, 0x27, (x), 0x3f, 0x79, 0x5b
#define PN_UUID_BIND_SVC    0xc4
#define PN_UUID_DEV_INFO    0xc5
#define PN_UUID_SIGNED_CMD  0xc6
#define PN_UUID_BIND_REQ    0xc7
#define PN_UUID_BIND_EVT    0xc8
#define PN_UUID_BIND_STATE  0xc9

/* f96b58XX-c6a0-46cf-9be8-b2db56bf9c65 */
#define PN_UUID_DATA(x) 0x65, 0x9c, 0xbf, 0x56, 0xdb, 0xb2, 0xe8, 0x9b, 0xcf, 0x46, 0xa0, 0xc6, (x), 0x58, 0x6b, 0xf9
#define PN_UUID_DATA_SVC    0xdd
#define PN_UUID_CTL_RX      0xde
#define PN_UUID_CTL_TX      0xdf
#define PN_UUID_BULK_RX     0xe0
#define PN_UUID_BULK_TX     0xe1

/* 通道编号（docs/02 第 1 节），pn_rl_data_t.chan 用它 */
enum {
    PN_CHAN_DEV_INFO = 0x01, PN_CHAN_SIGNED_CMD = 0x02, PN_CHAN_BIND_REQ = 0x03,
    PN_CHAN_BIND_EVT = 0x04, PN_CHAN_BIND_STATE = 0x05,
    PN_CHAN_CTL_RX = 0x10, PN_CHAN_CTL_TX = 0x11, PN_CHAN_BULK_RX = 0x12, PN_CHAN_BULK_TX = 0x13,
};
