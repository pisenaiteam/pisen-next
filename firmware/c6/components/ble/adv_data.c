#include "adv_data.h"

#include <string.h>
#include "ancs_uuid.h"
#include "pn_uuid.h"

/* AD 类型：蓝牙 Assigned Numbers 第 2.3 节 */
#define AD_FLAGS          0x01
#define AD_UUID128_ALL    0x07
#define AD_NAME_SHORT     0x08
#define AD_NAME_FULL      0x09
#define AD_SOLICIT_128    0x15
#define AD_MANUFACTURER   0xFF

size_t adv_build(uint8_t out[ADV_MAX], uint8_t status, const uint8_t tail[2])
{
    const uint8_t pkt[ADV_MAX] = {
        2, AD_FLAGS, 0x06,                                  /* 普通可发现 + 不支持经典蓝牙 */
        17, AD_UUID128_ALL, PN_UUID_BIND(PN_UUID_BIND_SVC),
        9, AD_MANUFACTURER, ADV_COMPANY & 0xFF, ADV_COMPANY >> 8,
        ADV_PROTO_VER, status, tail[0], tail[1], 0, 0,
    };
    memcpy(out, pkt, sizeof(pkt));
    return sizeof(pkt);
}

size_t adv_build_rsp(uint8_t out[ADV_MAX], const char *name)
{
    const uint8_t ancs[18] = { 17, AD_SOLICIT_128, ANCS_UUID_SVC };
    memcpy(out, ancs, sizeof(ancs));
    size_t n = sizeof(ancs);
    const size_t room = ADV_MAX - n - 2;
    const size_t full = strlen(name);
    const size_t len = full > room ? room : full;
    if (len > 0) {
        out[n++] = (uint8_t)(len + 1);
        out[n++] = len < full ? AD_NAME_SHORT : AD_NAME_FULL;
        memcpy(out + n, name, len);
        n += len;
    }
    return n;
}
