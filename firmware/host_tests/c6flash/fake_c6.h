/*
 * fake_c6.h —— 一颗假的 C6：复位脚、启动脚、串口，背后是 ROM、stub 和 4 MB 闪存。接在 c6f_hw_t 后面，用虚拟时钟，不用真等。
 * 协议照官方串口协议写（esptool 文档的 Serial Protocol），回应的格式 ROM 和 stub 不一样的地方都分开了。
 *
 * 坏的情况从 fault 注入：从第 fault_at 条命令起怎么不对。
 */
#pragma once
#include "c6f_flow.h"

typedef enum {
    F_NONE = 0,
    F_MUTE1,        /* 这一条不应答，后面正常 */
    F_MUTE,         /* 从这条起不应答，复位能好 */
    F_DEAD,         /* 从这条起再也不应答，复位也没用 */
    F_ERR1,         /* 这一条回「失败」 */
    F_ERR,          /* 从这条起都回「失败」，复位能好 */
    F_REBOOT,       /* 收到这条时自己掉电重启了一次，回到正常启动 */
    F_FLIP,         /* 写闪存时从这条起有一个位没写对（只错一次） */
    F_MD5,          /* 从这条起 MD5 都算得不对，再也好不了 */
    F_KINDS
} fault_t;

typedef enum { M_HELD = 0, M_STARTING, M_ROM, M_STUB, M_APP } mode_t_;

typedef struct {
    /* 怎么坏 */
    fault_t fault;
    int  fault_at;
    bool fast_bad;                      /* 高于 115200 就全是乱码（线质量差） */
    bool no_sec_info;                   /* 不认 GET_SECURITY_INFO，只能读魔数寄存器认芯片 */
    uint8_t chip_id;                    /* 13 = C6 */
    c6f_why_t take_rc, gate_rc;

    /* 看得见的 */
    bool taken, boot_low, en_low;
    int  gives, gates, cmds, pct, pct_back;
    uint32_t host_bps;
    char log[4096];

    /* 芯片里 */
    mode_t_ mode;
    uint32_t chip_bps;
    uint8_t flash[0x400000];
    int  erases[1024];                  /* 每个扇区擦过几次 */
    int  outside;                       /* 写或擦到了不该碰的地方（配对密钥那一段、第二个应用槽） */
    bool broken, flipped;               /* fault 已经生效 */

    /* 内部 */
    uint64_t us, sample_us, hold_us;
    struct { uint64_t at; uint8_t b; } q[16384];
    unsigned qh, qt;
    uint64_t line_us;                   /* C6 的发送线什么时候空 */
    uint8_t  pkt[0x1900];
    size_t   pkt_n;
    bool     in_pkt, esc;
    uint32_t mem_at, mem_seen;
    uint32_t fl_at, fl_seq, fl_left, fl_block;
    uint32_t rd_at, rd_len, rd_sent, rd_block;      /* 正在往外读闪存：rd_len 不是 0 */
    uint32_t spi[0x60 / 4];
    unsigned rnd;
} fake_c6_t;

void fc_init(fake_c6_t *f);             /* 出厂空片，上了电 */
void fc_power(fake_c6_t *f);            /* 重新上一次电，按现在闪存里的内容启动 */
void fc_hw(fake_c6_t *f, c6f_hw_t *hw);
void fc_run(fake_c6_t *f, uint32_t ms); /* 让时间过去 */
