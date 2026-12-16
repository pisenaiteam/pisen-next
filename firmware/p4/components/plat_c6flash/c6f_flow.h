/*
 * c6f_flow.h —— 用串口烧 C6 的整个过程。协议那一层是 esp-serial-flasher；脚、串口、延时、让无线让路都从 c6f_hw_t 来，
 * 所以在 Mac 上能接一颗假的 C6 把每一步的失败都走一遍。
 *
 * 次序（调研 08 §3.16）：让无线放开 C6 → 启动脚拉低、复位，进下载模式 → 连 ROM、认芯片、装 stub、提速 →
 * 引导程序、分区表、擦 otadata、应用 → 放开启动脚、复位、还原、叫无线重新连。
 *
 * 每一段先拿 MD5 问 C6：和要写的一样就跳过。C6 里没坏的部分不去动它，断过电的接着烧也不用从头来。
 * 自己来救的（rescue，没有人点头）多一道：C6 里只要有一份应用是完整的，就绝不动应用，哪怕不是同一版。
 * 先用高速走一遍，哪里不顺就用 115200 从头再走一遍，写好的段会跳过。
 * 不管在哪一步停下，结尾都一样：C6 回到正常启动，脚和串口还原。
 */
#pragma once
#include "c6f_img.h"

typedef struct {
    void *ctx;
    c6f_why_t (*take)(void *ctx);               /* 让无线放开 C6、打开串口、接管两只控制脚。不行就自己还原好再返回 */
    void   (*give)(void *ctx);                  /* 脚和串口还原，叫无线重新连。take 成了才会叫，而且一定会叫 */
    c6f_why_t (*gate)(void *ctx);               /* 下一步就要改 C6 的闪存了，最后问一声。只问一次，不是 C6F_OK 就不写 */
    void   (*pct)(void *ctx, int pct);          /* 0–100，只增不减 */
    void   (*boot)(void *ctx, bool low);        /* C6 的启动脚：低 + 复位 = 下载模式 */
    void   (*en)(void *ctx, bool low);          /* C6 的复位脚 */
    void   (*baud)(void *ctx, uint32_t bps);    /* 换自己这头的波特率。之前发的要先发完 */
    void   (*tx)(void *ctx, const void *p, size_t n);
    size_t (*rx)(void *ctx, void *p, size_t n, uint32_t ms);     /* 最多等 ms，返回收到几个字节 */
    void   (*rx_drop)(void *ctx);               /* 已经收到的不要了 */
    void   (*sleep)(void *ctx, uint32_t ms);
    uint32_t (*now)(void *ctx);                 /* 毫秒，会绕回 */
    void   (*log)(void *ctx, const char *line);
} c6f_hw_t;

typedef struct {
    uint32_t wrote;                             /* 真的写了多少字节。0 = 没动过 C6 的闪存 */
    uint32_t bps;                               /* 最后用的波特率 */
    uint32_t ms;
} c6f_res_t;

/* 把 plan 里的几段写进 C6。会阻塞几十秒。rescue 时没有一处坏的就什么都不写，返回 C6F_INTACT */
c6f_why_t c6f_flow_burn(const c6f_hw_t *hw, const c6f_src_t *src, const c6f_plan_t *plan, bool rescue, c6f_res_t *res);

/* 只进下载模式对一次话，再回到正常固件。不写闪存，连 stub 都不装 */
typedef struct { uint16_t rev; uint8_t mac[6]; } c6f_chip_t;       /* rev：主版本 × 100 + 次版本 */
c6f_why_t c6f_flow_probe(const c6f_hw_t *hw, c6f_chip_t *out);
