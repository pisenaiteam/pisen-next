/* plat_kv.h —— 小数据（pn_kv_port_t）放 NVS，命名空间 "pn"。别的模块（蓝牙、Wi-Fi）在 NVS 里的东西不归它管，wipe 也不动。 */
#pragma once
#include "plat_common.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t plat_kv_init(void);     /* NVS 坏了也返回 ESP_OK，之后 get/set/del 返回 PN_E_STATE；wipe 会整个擦掉重建 */
const pn_kv_port_t *plat_kv_port(void);

#ifdef __cplusplus
}
#endif
