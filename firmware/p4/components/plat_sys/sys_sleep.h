/* 睡眠任务。plat_sys 内部用 */
#pragma once
#include "plat_sys.h"

esp_err_t   sys_sleep_start(void);
void        sys_sleep_allow(pn_sleep_t level, int64_t wake_at_ms);
void        sys_sleep_link(const plat_link_sleep_t *ops);
pn_screen_t sys_screen_now(void);        /* 在 plat_sys.c；没屏算灭 */
bool        sys_usb_attached(void);
