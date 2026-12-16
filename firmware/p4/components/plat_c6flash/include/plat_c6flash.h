/*
 * plat_c6flash.h —— P4 用串口烧 C6。C6 出厂是空片，板上没有给它单独留烧写口；升级断电变砖了，也只有这条路救得回来。
 *
 * 烧的是 P4 的 c6img 分区里那一份：应用是出厂时放的、或者最近一次升级写进去的；引导程序和分区表是出厂时放的。
 * 和 C6 里一样的段会跳过，所以重复调没有坏处；配对密钥（C6 的 nvs）从不碰。
 * 自动救（auto）更小心：C6 里只要有一份应用是完整的，就不动应用，哪怕和暂存的不是同一版。
 *
 * run auto probe 都要几秒到几十秒，在工人线程里调，同一时间只许一个，再来的返回 PN_E_AGAIN。
 * 放在 PN_LANE_CPU：升级也在那条线程里，c6img 就不会一边被改写一边被烧。
 * 期间 C6 的链路是断的，所以系统也不会去睡。
 */
#pragma once
#include "plat_common.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t plat_c6flash_init(void);              /* plat_radio_init() 之后 */

/* 人要它烧就烧：产线、USB 命令、界面上的「修复」。不看电量，也不管 C6 现在好不好，调的人自己把关。
 * pct 是 0–100，只增不减，在调用的线程里回调，可空。返回 PN_OK 时 C6 已经放开了，链路随后自己起来（PN_EV_RADIO_BOOT） */
typedef void (*plat_c6flash_pct_t)(void *u, int pct);
int plat_c6flash_run(plat_c6flash_pct_t pct, void *u);

/* 该救才救，规则见 c6f_judge.h。链路没起来的时候隔几秒调一次，不到火候马上返回：
 *   PN_OK        烧过了
 *   PN_E_AGAIN   还不用，或者现在不方便，过会儿再来
 *   PN_E_STATE   C6 好好的；或者这次开机不用再试了，原因看 plat_c6flash_state()
 *   其余         没烧成 */
typedef struct {
    bool busy;                                  /* 正在录音、通话、升级 */
    bool ext;                                   /* 插着电 */
    int  pct;                                   /* 电量，-1 = 读不到 */
} plat_c6flash_ask_t;
int plat_c6flash_auto(const plat_c6flash_ask_t *ask, plat_c6flash_pct_t pct, void *u);

/* 自检项 c6.dl：拉进下载模式、和 ROM 对一次话、再放回正常固件，等它重新报到。不写闪存。
 * 返回 PN_OK = 应答了而且回得来；PN_E_LINK = 不应答；PN_E_TIMEOUT = 应答了（out 已填好），但 back_ms 内没回来 */
typedef struct { uint16_t rev; uint8_t mac[6]; } plat_c6flash_chip_t;       /* rev = 主版本 × 100 + 次版本 */
int plat_c6flash_probe(plat_c6flash_chip_t *out, uint32_t back_ms);

/* 给界面、自检和 USB 命令看。哪里都能调，不等 */
typedef enum {
    PLAT_C6F_IDLE = 0,                          /* 这次开机还没烧过 */
    PLAT_C6F_CHECK,                             /* 在验镜像、连 C6 */
    PLAT_C6F_BURN,                              /* 在烧，看 pct */
    PLAT_C6F_DONE,
    PLAT_C6F_FAIL,                              /* 没成，看 err 和 why */
} plat_c6flash_st_t;
typedef struct {
    plat_c6flash_st_t st;
    uint8_t  pct;
    bool     by_itself;                         /* 上面说的这一次是自动的 */
    bool     over;                              /* 自动救在这次开机里不会再试了 */
    uint8_t  used;                              /* 暂存的这一版自动烧过几次，最多 2 次 */
    int8_t   err;                               /* PN_OK 或 PN_E_* */
    const char *why;                            /* 一句话，可以直接显示：烧好了、为什么没成、为什么还没去救。没有话说时是空串 */
    char     ver[32];                           /* 暂存的是哪一版；空 = 没验过或者坏的 */
    uint32_t wrote, bps, ms;                    /* 写了多少字节、最后用的波特率、一共多久。同一版再 run 一遍是 8192：
                                                 * C6 启动时往 otadata 记过一条，要擦掉 */
} plat_c6flash_state_t;
void plat_c6flash_state(plat_c6flash_state_t *out);

#ifdef __cplusplus
}
#endif
