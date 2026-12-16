/* P4 的 ROM 里的 CRC32，和 zlib 的 crc32 一样：第一次传 0 */
#pragma once
#include <stdint.h>
static inline uint32_t esp_rom_crc32_le(uint32_t crc, const uint8_t *p, uint32_t n)
{
    for (crc = ~crc; n--; p++) {
        crc ^= *p;
        for (int k = 0; k < 8; k++) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
    }
    return ~crc;
}
