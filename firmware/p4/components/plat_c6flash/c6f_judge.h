/*
 * c6f_judge.h —— 该不该自动重烧 C6。只看事实、不做事，能在 Mac 上把每一条都测到。
 *
 * 底线：C6 还能对上话就绝不动它；版本旧了走 SDIO 升级，不走这里。
 * 这里点了头也还没完：连上 C6 以后还要看它里面的固件是不是真坏了，没坏照样不写（c6f_flow.c 的 app_broken）。
 */
#pragma once
#include "c6f_why.h"

/* plat_radio 起不来时的次序：第 2 次起先复位 C6，第 4 次起 SDIO 从 40 MHz 降到 20 MHz，隔 0、2、5、15 秒再试。
 * 所以第 5 次还没起来，两种时钟、复位过的都试过了 */
#define C6F_FAILS_MIN 5
#define C6F_USED_MAX  2                 /* 同一版镜像最多自动烧几次。再烧还是那些内容，多半不是固件的事 */
#define C6F_PCT_MIN   30                /* 没插电时至少要有多少电，和升级固件同一条线（docs/03 的 Q01） */

typedef enum { C6F_UNKNOWN = -1, C6F_NO = 0, C6F_YES = 1 } c6f_tri_t;
typedef struct {
    bool up;                            /* 链路通着 */
    int  fails;                         /* 链路连着几次没起来 */
    bool busy;                          /* 在录音、通话、升级 */
    bool ext;                           /* 插着电 */
    int  pct;                           /* 电量，负数 = 读不到 */
    c6f_why_t img;                      /* 暂存的镜像验出来怎么样；C6F_EARLY = 还没验 */
    int  used;                          /* 暂存的这一版自动烧过几次。验过镜像才知道 */
    c6f_tri_t rom;                      /* C6 的 ROM 在下载模式里应不应答 */
} c6f_facts_t;

typedef enum {
    C6F_DO_STOP = 0,                    /* 不烧，理由在 why */
    C6F_DO_CHECK_IMG,                   /* 别的都满足了，去把镜像验一遍 */
    C6F_DO_ASK_ROM,                     /* 去把 C6 拉进下载模式问一声 */
    C6F_DO_BURN,
} c6f_do_t;

/* 要花时间、要动 C6 的放在后面问：能早说不的就早说 */
c6f_do_t c6f_judge(const c6f_facts_t *f, c6f_why_t *why);
