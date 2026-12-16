/*
 * plat_crypto.h —— 密码学端口（pn_crypto_port_t），底下是 IDF 自带的 PSA（TF-PSA-Crypto）。
 * 哈希、AES-GCM、椭圆曲线都走 P4 的硬件加速：MBEDTLS_HARDWARE_* 默认全开，不用另配。
 * 所有函数任意线程可调，PSA 自己有锁。
 */
#pragma once
#include "plat_common.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t plat_crypto_init(void);      /* 开机时在核心起来之前调一次；HTTPS 也靠它 */
const pn_crypto_port_t *plat_crypto_port(void);

#ifdef __cplusplus
}
#endif
