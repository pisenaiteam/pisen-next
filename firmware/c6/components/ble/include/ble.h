/* ble.h —— 蓝牙外设：广播、GATT 表、配对、发通知。只搬字节，不懂业务；能不能绑、验签、会话都由 P4 判断。
 * 除了 ble_init() 和 ble_run()，都只能在 NimBLE 主机任务里调。 */
#pragma once
#include "pn_rl.h"
#include "rl.h"

#define BLE_CREDITS 16      /* 每条连接的发送格数，E_BOOT 报给 P4 的 credits */

void ble_init(void);        /* 协议栈和 GATT 表；之后别的模块才能用主机任务的事件 */
void ble_run(void);         /* 各模块都初始化完，启动主机任务 */

/* P4 的命令 */
void ble_tx(rl_in_t *m);                        /* C_TX；接管 m */
void ble_cache(uint8_t conn, uint8_t chan, const uint8_t *data, size_t len);
void ble_adv(const pn_rl_adv_t *a);
void ble_pair_window(const pn_rl_pair_window_t *w);
void ble_numcmp(uint8_t conn, bool ok);
void ble_security(uint8_t conn);
void ble_disconnect(uint8_t conn);              /* 先把排着的通知发完再断，最多等 1 秒 */
void ble_bond_clear(uint8_t keep_conn);
void ble_addr_rotate(void);
void ble_profile(uint8_t conn, uint8_t profile);
void ble_battery(uint8_t pct);

void ble_p4_restarted(void);                    /* 没发完的通知和读取缓存都作废 */
void ble_report(bool with_gone);                /* 重报每条连接的现状；with_gone = 没连着的也报一条断线 */
void ble_fill_boot(pn_rl_boot_t *b);            /* credits、bonds、addr */
void ble_fill_stats(pn_rl_stats_t *s);          /* 帧数、信号 */
