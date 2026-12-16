/* rl.h —— 和 P4 收发业务消息（common/include/pn_rl.h）的通道。
 *
 * 收：P4 来的命令按先后交给 cmd()，在 NimBLE 主机任务里跑。C6 上的业务代码全在那个任务里，
 *     所以各模块之间不用加锁。
 * 发：rl_put() 排队，由自己的任务交给 SDIO。P4 睡着时只排队不发，该叫醒的叫醒，醒了按顺序补发。 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "pn_rl.h"

/* P4 发来的一条。谁拿着谁负责 rl_free()。C_TX 放在事先留好的格子里，格数之内一定收得下；其余临时分配。 */
typedef struct rl_in {
    struct rl_in *next;         /* 给拿着它的人排队用 */
    pn_rl_hdr_t   h;
    uint8_t       body[];
} rl_in_t;

typedef struct {
    void (*cmd)(rl_in_t *m);    /* 除 SLEEP、WAKE_ACK 以外的命令；收到 HELLO 要重报现状，完了调 rl_synced() */
    void (*ready)(void);        /* SDIO 刚通：报一条 E_BOOT */
    void (*lost)(void);         /* P4 睡太久，现状类消息丢过：重报一遍（包括哪些连接已经断了），完了调 rl_synced() */
} rl_handler_t;

/* tx_slots = 给 C_TX 留几个格子 */
void rl_start(const rl_handler_t *h, size_t tx_slots);
void rl_free(rl_in_t *m);

typedef struct {
    const void *data;           /* 定长头后面的变长数据 */
    size_t      data_len;
    uint16_t    re;             /* 回应哪一条 */
    bool        wake;           /* P4 睡着时为它叫醒 */
    bool        first;          /* 只给重报用：排在别的前面 */
} rl_opt_t;

/* 哪个任务都能调。返回 false = 放不下（只会发生在 App 写进来的数据和非来电通知上）。
 * 例：rl_put(PN_RL_E_RX, &d, sizeof(d), .data = p, .data_len = n, .wake = true) */
#define rl_put(type, body, len, ...) rl_put_(type, body, len, &(const rl_opt_t){ __VA_ARGS__ })
bool rl_put_(uint8_t type, const void *body, size_t len, const rl_opt_t *o);

void rl_credit(uint8_t conn, unsigned n, unsigned dropped);     /* 还格，攒着一起报 */
void rl_nudge(void);                                            /* 有人在等 P4 回话，睡着的话叫醒 */
void rl_synced(void);
void rl_fill_stats(pn_rl_stats_t *s);                                /* 填 parked */

/* 同时打到串口和 P4，只给值得留在 P4 日志里的事用。不许带用户内容：标题、号码、正文、文件名都不行。 */
enum { RL_LOG_E, RL_LOG_W, RL_LOG_I, RL_LOG_D };        /* 编号照 PN_RL_E_LOG */
void rl_log(uint8_t level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
