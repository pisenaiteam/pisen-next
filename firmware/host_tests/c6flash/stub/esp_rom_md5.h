/* P4 的 ROM 里的 MD5。这里借烧录库自带的那份，假 C6 那边用 OpenSSL 算，两边正好互相验 */
#pragma once
#include "md5_hash.h"
typedef struct MD5Context md5_context_t;
static inline void esp_rom_md5_init(md5_context_t *c) { MD5Init(c); }
static inline void esp_rom_md5_update(md5_context_t *c, const void *p, uint32_t n) { MD5Update(c, p, n); }
static inline void esp_rom_md5_final(uint8_t *d, md5_context_t *c) { MD5Final(d, c); }
