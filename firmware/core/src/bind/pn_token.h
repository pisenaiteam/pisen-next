/*
 * pn_token.h —— 要签名的内容、背夹的证明：字节怎么排（docs/02 第 5.2、5.3 节）。
 * 纯函数，不依赖核心。和 App 的 sign.dart、云端跑同一份样本 protocol/fixtures/{sign,proof}.json。升级包的签名（typ 5）也用它拆。
 */
#pragma once
#include "../base/pn_base.h"

typedef enum { PN_TOK_BIND = 1, PN_TOK_UNBIND, PN_TOK_SWAP, PN_TOK_REKEY, PN_TOK_FW } pn_tok_typ_t;
#define PN_KID_OTA   3
#define PN_KID_LOCAL 255            /* 手机自己当签发方，公钥在绑定时带来 */
#define PN_TOK_MAX   384            /* 最长的绑定令牌 = 6 + 16 + 64 + 1 + 255 */

typedef struct {
    uint8_t  typ, kid;
    char     device_id[17];         /* typ 5 没有 */
    uint8_t  bind_id[16], chal[16], cmd_id[16], new_id[16];
    uint32_t iat, exp;
    char     acct[PN_S_SHORT];      /* 脱敏账号，太长就按字截断 */
    uint8_t  target; char ver[PN_S_SHORT]; uint32_t size; uint8_t sha256[32];       /* typ 5 */
} pn_token_t;

/* 头不对、类型不认识、长短不合、后面还有多余的字节，一律 false */
bool pn_token_parse(pn_token_t *t, const uint8_t *b, size_t n);

/* 证明的原文 = 名字 ‖ device_id ‖ a ‖ b。返回长度。再用 pn_dev_mac 算出证明 */
#define PN_PROOF_MAX 64
size_t pn_proof_msg(uint8_t out[PN_PROOF_MAX], const char *label, const char *device_id, const void *a, size_t an, const void *b, size_t bn);
/* 「结束」的 b：why ‖ ctr */
void   pn_proof_ended(uint8_t out[5], uint8_t why, uint32_t ctr);

/* 正好是 PSN-XXXX-XXXX（大写十六进制）。tail 收到中间四位的两个字节，可为 NULL */
bool   pn_dev_id_ok(const char *id, uint8_t tail[2]);
