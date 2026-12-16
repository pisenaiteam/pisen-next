/* radio_util.c —— 见 radio_util.h */
#include "radio_util.h"

#include <stdlib.h>
#include <string.h>

static bool name_ok(const char *s)
{
    const uint8_t *p = (const uint8_t *)s;
    if (!*p) return false;
    while (*p) {
        const uint8_t c = *p++;
        if (c < 0x20 || c == 0x7F) return false;
        int more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;
        if (more < 0 || (c == 0xE0 && *p < 0xA0) || (c == 0xED && *p >= 0xA0) || (c == 0xF0 && *p < 0x90) || (c == 0xF4 && *p >= 0x90)) return false;
        while (more--) if ((*p++ & 0xC0) != 0x80) return false;
    }
    return true;
}

static int stronger(const void *a, const void *b) { return ((const pn_ap_t *)b)->rssi - ((const pn_ap_t *)a)->rssi; }

int ru_aps_tidy(pn_ap_t *a, int n, int max)
{
    int m = 0;
    qsort(a, (size_t)n, sizeof(*a), stronger);          /* 排过以后，同名的第一个就是最强的 */
    for (int i = 0; i < n && m < max; i++) {
        bool dup = !name_ok(a[i].ssid);
        for (int k = 0; k < m && !dup; k++) dup = !strcmp(a[k].ssid, a[i].ssid);
        if (!dup) a[m++] = a[i];
    }
    return m;
}

bool ru_join_ok(const char *ssid, const char *psk)
{
    const size_t s = strlen(ssid), p = strlen(psk);
    return s && s <= 32 && (!p || (p >= 8 && p <= 64)); /* 8–63 个字符的口令，或 64 位十六进制的密钥 */
}

static uint32_t pick(const uint8_t *sec, int n, int fails) { return sec[fails > n ? n - 1 : fails - 1] * 1000u; }

uint32_t ru_wifi_wait_ms(int fails)
{
    static const uint8_t s[] = { 1, 2, 5, 10, 30, 60 };
    return pick(s, sizeof(s), fails);
}

uint32_t ru_link_wait_ms(int fails)
{
    static const uint8_t s[] = { 0, 2, 5, 15, 30, 60 };   /* 多半是偶发的，第一次马上重来 */
    return pick(s, sizeof(s), fails);
}

/* 编号见 IDF 的 esp_wifi_types_generic.h wifi_err_reason_t；radio_wifi.c 里有编译期核对 */
const char *ru_wifi_why(int reason, bool *auth)
{
    *auth = false;
    switch (reason) {
    case 14: case 15: case 202: case 204:               /* 校验不过、四次握手超时、认证失败、握手超时 */
        *auth = true;
        return "密码不对";
    case 201: return "没找到这个网络";
    case 210: case 211: return "加密方式不支持";
    case 212: return "信号太弱";
    case 5: case 203: return "路由器拒绝";
    case 2: case 4: case 39: case 200: return "连接超时";
    default: return "连不上";
    }
}
