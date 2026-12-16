/* vectors.h —— 公开的标准测试向量。宿主测试用 OpenSSL 跑同一份，先证明向量没抄错。 */
#pragma once
#define V_SHA_MSG  "abc"                                                   /* FIPS 180-4 */
#define V_SHA      "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
#define V_HMAC_KEY "Jefe"                                                  /* RFC 4231 第 2 组 */
#define V_HMAC_MSG "what do ya want for nothing?"
#define V_HMAC     "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"
#define V_EC_MSG   "sample"                                                /* RFC 6979 A.2.5，P-256，SHA-256 */
#define V_EC_PUB   "60fed4ba255a9d31c961eb74c6356d68c049b8923b61fa6ce669622e60f29fb67903fe1008b8bc99a41ae9e95628bc64f2f1b20c2d7e9f5177a3c294d4462299"
#define V_EC_SIG   "efd48b2aacb6a8fd1140dd9cd45e81d69d2c877b56aaf991c34d0ea84eaf3716f7cb1c942d657c41d436c7a1b6e29f65f3e900dbb9aff4064dc4ab2f843acda8"
#define V_GCM_KEY  "feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308"   /* GCM 规范第 16 组 */
#define V_GCM_IV   "cafebabefacedbaddecaf888"
#define V_GCM_AAD  "feedfacedeadbeeffeedfacedeadbeefabaddad2"
#define V_GCM_PT   "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39"
#define V_GCM_CT   "522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662" "76fc6ece0f4e1768cddf8853bb2d551b"

static inline size_t v_hex(const char *h, uint8_t *out)
{
    size_t n = 0;
    for (; h[0]; h += 2) out[n++] = (uint8_t)(((h[0] % 32 + 9) % 25) * 16 + (h[1] % 32 + 9) % 25);
    return n;
}
