#pragma once
#include <stdint.h>
#include "esp_partition.h"

/* 把暂存区里的包传给 C6，让它换过去、重启。返回时 C6 还没起来，好了会有 PN_EV_RADIO_BOOT。工程里没有 plat_radio 时返回 PN_E_UNSUPPORTED */
int ota_c6_forward(const esp_partition_t *p, uint32_t size);
