#include "sd_guard.h"

enum { CMD_SEND_STATUS = 13, CMD_READ_BLOCK = 17, CMD_READ_MULTI = 18, CMD_WRITE_BLOCK = 24, CMD_WRITE_MULTI = 25 };

/* 等事件按节拍计时，会比名义超时早醒一点 */
#define SLOP_MS 20

/* 要看的 R1 出错位：31 地址越界、30 地址没对齐、29 块长不对、26 写保护、21 纠错失败、20 控制器出错、19 其他错误。
 * 这几位都是「读了才清」。22、23 说的是上一条命令，不算。
 * 出处：SD 物理层简化规范的 Card Status 表；手头没有原文，位定义按 Linux include/linux/mmc/mmc.h 的 R1_* 核对。 */
#define R1_ERR    0xE4380000u
#define R1_OUT_OF_RANGE (1u << 31)      /* 读到盘尾时卡会多读一块，可能白报一次，规范让主机忽略 */

bool sd_guard_note(sd_guard_t *g, const sd_txn_t *t)
{
    bool hidden = !t->failed && t->timeout_ms && t->took_ms + SLOP_MS >= t->timeout_ms;
    bool wr = t->opcode == CMD_WRITE_BLOCK || t->opcode == CMD_WRITE_MULTI, rd = t->opcode == CMD_READ_BLOCK || t->opcode == CMD_READ_MULTI;
    if (wr && (t->failed || hidden)) g->wr_failed = true;
    if (!t->failed && (wr || rd || t->opcode == CMD_SEND_STATUS)) g->r1_err |= t->r1 & (g->rd ? R1_ERR & ~R1_OUT_OF_RANGE : R1_ERR);
    return hidden;
}

bool sd_guard_ok(const sd_guard_t *g) { return !g->wr_failed && !g->r1_err; }
