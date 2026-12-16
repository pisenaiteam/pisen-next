/* diag.h —— C6 自己能测的几样东西，以及运行统计。在 NimBLE 主机任务里调。 */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "pn_rl.h"

void diag_run(const pn_rl_diag_req_t *q, const uint8_t *data, size_t n, uint16_t re);
void diag_stats(uint16_t re);
