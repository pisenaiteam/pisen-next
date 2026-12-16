/* host_crypto.h —— 电脑上用 OpenSSL 实现的 pn_crypto_port_t。宿主测试和模拟器共用。 */
#pragma once
#include "pn_port.h"
/* ctx 不用。random 用系统随机数；测试想要可重复的随机数就换掉 random 这一项 */
extern const pn_crypto_port_t pn_host_crypto;
/* 测试和模拟器用：生成一对 P-256 钥匙、签名。失败返回非 0 */
int pn_host_p256_gen(uint8_t priv[32], uint8_t pub[64]);
int pn_host_p256_sign(const uint8_t priv[32], const uint8_t pub[64], const uint8_t hash[32], uint8_t sig[64]);
