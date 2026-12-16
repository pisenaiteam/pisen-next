#include "bl_ndef.h"
#include <string.h>

/* NFC 论坛 URI 记录的前缀表，只用得到这四个；网址短 8 个字节 */
static const struct { uint8_t code; const char *s; } k_prefix[] = {
    { 0x02, "https://www." }, { 0x01, "http://www." }, { 0x04, "https://" }, { 0x03, "http://" },
};

int bl_ndef_build(const char *url, uint8_t out[BL_NFC_MAX_BLKS * BL_NFC_BLK])
{
    const size_t cap = BL_NFC_MAX_BLKS * BL_NFC_BLK;
    memset(out, 0, cap);
    size_t n = 0;
    if (url[0] == 0) {
        static const uint8_t empty[] = { 0x03, 0x00, 0xFE };
        memcpy(out, empty, sizeof empty);
        return 1;
    }
    uint8_t code = 0;
    for (size_t i = 0; i < PN_ARRAY_LEN(k_prefix); i++) {
        const size_t l = strlen(k_prefix[i].s);
        if (strncmp(url, k_prefix[i].s, l) == 0) {
            code = k_prefix[i].code;
            url += l;
            break;
        }
    }
    const size_t len = strlen(url);
    if (len >= PN_S_URL) {
        return PN_E_TOOBIG;
    }
    out[n++] = 0x03;                        /* NDEF 消息 TLV */
    out[n++] = (uint8_t)(5 + len);          /* 记录头 4 + 前缀码 1 + 内容；最长 133，用不到三字节长度 */
    out[n++] = 0xD1;                        /* 只有一条、短记录、知名类型 */
    out[n++] = 0x01;
    out[n++] = (uint8_t)(1 + len);
    out[n++] = 'U';
    out[n++] = code;
    memcpy(out + n, url, len);
    n += len;
    out[n++] = 0xFE;                        /* 结束符 */
    return (int)((n + BL_NFC_BLK - 1) / BL_NFC_BLK);
}

bool bl_ndef_block0(const uint8_t cur[BL_NFC_BLK], uint8_t out[BL_NFC_BLK])
{
    /* 字节 0 读出来是序列号，写进去却是 I2C 地址：必须写 0xAA（= 0x55 << 1），写错整颗芯片就换了地址。
     * 字节 10–11 是静态锁位，必须保持 00 00，锁上就再也改不了内容。
     * 12–15 能力容器：E1 10 6D = NDEF、版本 1.0、872 字节；0F = 告诉手机不许写（调研 08 §9.2 待决 9） */
    static const uint8_t want[BL_NFC_BLK] = { 0xAA, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x00, 0x00, 0xE1, 0x10, 0x6D, 0x0F };
    memcpy(out, want, sizeof want);
    return memcmp(cur + 10, want + 10, 6) != 0;
}

int bl_ndef_plan(const uint8_t *cur, const uint8_t *want, int n, bl_nfc_wr_t out[BL_NFC_MAX_WRITES])
{
    int k = 0, changed = 0;
    for (int i = 0; i < n; i++) {
        changed += memcmp(cur + i * BL_NFC_BLK, want + i * BL_NFC_BLK, BL_NFC_BLK) != 0;
    }
    if (changed == 0) {
        return 0;
    }
    if (changed > 1) {
        uint8_t empty[BL_NFC_MAX_BLKS * BL_NFC_BLK];
        (void)bl_ndef_build("", empty);
        out[k].blk = BL_NFC_USER_BLK;
        memcpy(out[k++].data, empty, BL_NFC_BLK);
    }
    for (int i = n - 1; i >= 0; i--) {
        const bool first = i == 0;
        if (memcmp(cur + i * BL_NFC_BLK, want + i * BL_NFC_BLK, BL_NFC_BLK) != 0 || (first && changed > 1)) {
            out[k].blk = (uint8_t)(BL_NFC_USER_BLK + i);
            memcpy(out[k++].data, want + i * BL_NFC_BLK, BL_NFC_BLK);
        }
    }
    return k;
}
