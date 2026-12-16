/* ancs_proto.h —— 苹果通知中心服务的编解码和命令排队（纯 C，宿主可测）。
 * 格式出处：苹果《Apple Notification Center Service (ANCS) Specification》，
 * 要点见 docs/调研/05 §4.8、02 §2.10。 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "pn_rl.h"

enum { ANCS_CMD_GET_ATTR = 0, ANCS_CMD_ACTION = 2 };
#define ANCS_CAT_CALL        1
#define ANCS_CAT_CALL_ACTIVE 12
#define ANCS_ATTR_N          8          /* 属性编号 0–7 */
#define ANCS_LEN_ATTRS       0x0E       /* 标题、副标题、正文（1、2、3）要带最大长度 */
#define ANCS_MAX_LEN         512        /* 单个属性最多要这么多字节，三个长属性加起来仍放得进一条消息 */
#define ANCS_GET_MAX         (5 + ANCS_ATTR_N + 3 * 2)

bool ancs_parse_notif(const uint8_t *p, size_t n, pn_rl_ancs_notif_t *out);
size_t ancs_build_get(uint8_t out[ANCS_GET_MAX], uint32_t uid, uint16_t mask, uint16_t max_len);
size_t ancs_build_action(uint8_t out[6], uint32_t uid, uint8_t action);

/* ---- 属性应答：会分成好几片通知发来，边收边写成 {u8 id, u16 len, 数据} ---- */
typedef enum { ANCS_MORE, ANCS_DONE, ANCS_BAD } ancs_feed_t;

typedef struct {
    uint32_t uid;
    uint16_t want;              /* 还没收到的属性 */
    uint8_t *out;
    size_t   cap, len;
    uint8_t  n;                 /* 已经写好几个属性 */
    uint8_t  hdr[5], hn;        /* 正在凑的头：开头 5 字节，之后每个属性 3 字节 */
    bool     head_ok;           /* 开头的命令号和编号对过了 */
    uint16_t left;              /* 当前属性还差多少字节 */
    uint16_t kept;              /* 当前属性写进 out 多少字节 */
    size_t   at;                /* 当前属性在 out 里的起点 */
} ancs_asm_t;

void ancs_asm_begin(ancs_asm_t *a, uint32_t uid, uint16_t mask, uint8_t *out, size_t cap);
ancs_feed_t ancs_asm_feed(ancs_asm_t *a, const uint8_t *p, size_t n);

/* ---- 命令排队：iPhone 一次只能办一条。接听、拒接插到取属性前面 ---- */
#define ANCS_Q 16

typedef struct {
    bool     act;               /* true = 执行动作，false = 取属性 */
    uint32_t uid;
    uint8_t  action;
    uint16_t mask, max_len, re;
} ancs_cmd_t;

typedef struct { ancs_cmd_t c[ANCS_Q]; uint8_t n; } ancs_q_t;

/* 满了就挤掉最旧的一条取属性，放进 *evicted（act=false 且 uid 有效），返回 1；
 * 正常放下返回 0；全是动作、实在放不下返回 -1。 */
int  ancs_q_put(ancs_q_t *q, const ancs_cmd_t *c, ancs_cmd_t *evicted);
bool ancs_q_take(ancs_q_t *q, ancs_cmd_t *out);
