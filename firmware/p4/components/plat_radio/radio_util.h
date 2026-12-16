/* radio_util.h —— 不碰 IDF 的小规则：扫到的 Wi-Fi 怎么整理、断了隔多久再来、连不上怎么说。测试在 host_tests/radio/ */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "pn_event.h"

/* 同名的留信号最强的；没名字的、名字不是 UTF-8 或带控制字符的去掉（屏和 App 都显示不了，也没法原样传回来）。
 * 按信号从强到弱排好，最多留 max 条，返回剩几条 */
int ru_aps_tidy(pn_ap_t *a, int n, int max);

bool ru_join_ok(const char *ssid, const char *psk);     /* 名字 1–32 字节；密码为空，或 8–64 字节 */

/* 连着失败 fails 次（≥ 1）以后，隔多久再来 */
uint32_t ru_wifi_wait_ms(int fails);
uint32_t ru_link_wait_ms(int fails);

/* Wi-Fi 断开原因 → 给人看的话（≤ 8 个汉字）。*auth = 像是密码不对 */
const char *ru_wifi_why(int reason, bool *auth);
