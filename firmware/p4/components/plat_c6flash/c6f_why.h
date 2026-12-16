/*
 * c6f_why.h —— 没烧、没烧成，是因为什么。判断、验镜像、烧写三处共用这一张表：返回码和给人看的话都在里面。
 *
 * 第三列：1 = 自动救在这次开机里不用再试，再试也是一样的结果；0 = 过会儿可以再来。
 */
#pragma once
#include "pn_types.h"

#define C6F_WHYS(X) \
    X(OK,       PN_OK,            0, "烧好了") \
    /* 判断 */ \
    X(UP,       PN_E_STATE,       0, "无线芯片是好的，不用烧") \
    X(EARLY,    PN_E_AGAIN,       0, "再等等，它可能自己起来") \
    X(BUSY,     PN_E_AGAIN,       0, "正在录音、通话或升级，忙完再说") \
    X(POWER,    PN_E_AGAIN,       0, "电不够，插上电再说") \
    X(USED,     PN_E_STATE,       1, "这一版已经自动烧过两次，还是不行") \
    X(COUNT,    PN_E_IO,          1, "次数记不下来，不自动烧") \
    X(INTACT,   PN_E_STATE,       1, "无线芯片里的固件没坏，问题不在固件") \
    /* 暂存的固件。不管哪一条不对，都不会去碰 C6 */ \
    X(NO_PART,  PN_E_NOTFOUND,    1, "没有暂存无线芯片固件的地方") \
    X(READ,     PN_E_IO,          0, "暂存的固件读不出来") \
    X(NO_KIT,   PN_E_NOTFOUND,    1, "没有出厂时放的引导件") \
    X(BAD_KIT,  PN_E_CRC,         1, "出厂时放的引导件坏了") \
    X(BAD_APP,  PN_E_CRC,         1, "暂存的固件不完整") \
    X(CHIP,     PN_E_UNSUPPORTED, 1, "暂存的固件不是给这颗无线芯片的") \
    /* 烧写 */ \
    X(MEM,      PN_E_NOMEM,       0, "内存不够") \
    X(NO_PAUSE, PN_E_AGAIN,       0, "无线那边没有让出芯片") \
    X(PORT,     PN_E_IO,          0, "串口打不开") \
    X(NO_ROM,   PN_E_LINK,        1, "无线芯片没有应答，是硬件问题") \
    X(NOT_C6,   PN_E_UNSUPPORTED, 1, "应答的不是 ESP32-C6") \
    X(TALK,     PN_E_IO,          0, "烧到一半，无线芯片不回话了") \
    X(VERIFY,   PN_E_CRC,         0, "写进去的和原来的对不上")

typedef enum {
#define X(name, err, over, text) C6F_##name,
    C6F_WHYS(X)
#undef X
    C6F_WHY_COUNT
} c6f_why_t;

int         c6f_err(c6f_why_t w);       /* PN_OK 或 PN_E_* */
bool        c6f_over(c6f_why_t w);      /* 第三列 */
const char *c6f_text(c6f_why_t w);
