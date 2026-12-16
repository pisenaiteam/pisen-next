/*
 * pn_ota_i.h —— 升级自己的状态。pn_ota.c 收包、验包；pn_ota_sw.c 换上、试运行、记结果、画 OTA 页。
 */
#pragma once
#include "pn_internal.h"
#include "pn_diag_gen.h"

#define OTA_RETRY_MS  100                              /* 工人线程忙，多久再派 */

/* 一个包。size 0 = 没有。四样都一样才算同一个 */
typedef struct { uint8_t target; char ver[PN_S_SHORT]; uint32_t size; uint8_t sha[32]; } ota_pkg_t;

typedef enum { RX_IDLE = 0, RX_RECV, RX_VERIFY, RX_READY } ota_rx_t;
typedef enum {
    SW_NONE = 0,
    SW_WAIT,                                           /* 答应了，等应答送到手机再动手 */
    SW_APPLY,                                          /* 工人在换 */
    SW_RADIO,                                          /* 无线芯片换好了，等它起来 */
    SW_REBOOT,                                         /* 等着重启 */
    SW_TRIAL,                                          /* 刚换上的新版本在试运行 */
} ota_sw_t;

/* 最近一次换版本。存盘：重启以后靠它知道是成了，还是退回来了 */
typedef enum { LOG_NONE = 0, LOG_TRY /* 换上了，等它起来 */, LOG_DONE, LOG_FAIL } ota_log_st_t;
typedef struct {
    uint8_t st, target; char from[PN_S_SHORT], to[PN_S_SHORT];
    int     err;                                       /* 为什么没成，PN_E_xxx */
    bool    in, told;                                  /* in：装上过；told：手机知道结果了 */
} ota_log_t;

typedef struct ota_blk ota_blk_t;

typedef struct {
    /* 收包、验包 */
    ota_rx_t  st; uint32_t gen;                        /* gen：每次停下都换，外面的活回来时对一下还是不是这一次 */
    ota_pkg_t pkg; uint32_t off, saved;                /* 写好到哪；saved 是上次存盘时的 */
    bool      begun, writing;                          /* begun：这次开机以后平台已经开好了 */
    uint8_t   xfer; uint32_t token, op_id; int64_t t0;
    ota_blk_t *fill, *head, *tail;                     /* 正在攒的一块；攒满了等着写的 */
    pn_timer_t t_feed, t_op;
    /* 换版本 */
    ota_sw_t  sw; ota_log_t log; int64_t sw_at;
    bool      guard, telling, back;                    /* back：没过检查，正在退回去 */
    bool      disk, radio, probing, confirming, c6_up; /* 试运行的几项；c6_up：新的无线程序已经起来 */
    char      c6[24];                                  /* 这次开机以后无线芯片报的版本 */
    pn_timer_t t_sw;
    int  jobs; bool off_;                              /* off_：正在关机 */
} ota_t;

/* ---------- 派给工人的活 ---------- */
typedef enum { OJ_BEGIN = 0, OJ_FINISH, OJ_ABORT, OJ_APPLY, OJ_ASK /* 是不是在试运行 */, OJ_PROBE /* 存储能不能写 */, OJ_CONFIRM } ota_what_t;
typedef struct {
    pn_core_t *c; const pn_port_t *p; ota_what_t what; int err;
    ota_pkg_t pkg; uint32_t gen, off, op; bool yes;
    uint8_t   pub[64], sig[64];
} ota_job_t;
int  ota_post(pn_core_t *c, ota_what_t what, const ota_job_t *with);      /* with 会抄走，可为 NULL。PN_E_AGAIN = 线程忙 */

/* ---------- pn_ota.c ---------- */
const char *ota_cannot(pn_core_t *c);                                     /* 现在不能升级的原因（错误名），能就返回 NULL */
void ota_halt(pn_core_t *c, ota_t *s, int err, const char *why);          /* 停下收包，写好的留着。why 非空 = 告诉手机为什么 */
void ota_forget(pn_core_t *c, ota_t *s);                                  /* 这个包不要了，从头来 */
void ota_save(pn_core_t *c, bool now);
void ota_evt(pn_core_t *c, uint8_t target, pne_ota_st_t st, uint8_t pct, const char *ver, int err);

/* ---------- pn_ota_sw.c ---------- */
int  ota_apply(pn_core_t *c, void *st, pn_rpc_t *r);
void ota_boot(pn_core_t *c, ota_t *s);
void ota_radio_up(pn_core_t *c, ota_t *s, const char *fw);
void ota_sw_done(pn_core_t *c, ota_t *s, const ota_job_t *j);
void ota_tell(pn_core_t *c, ota_t *s);                                    /* 手机连上了：还没说的结果再说一次 */
void ota_leave(pn_core_t *c);                                             /* 开着 OTA 页就回主页 */
void ota_fill(pn_core_t *c, ota_t *s, pn_ota_vm_t *v);
