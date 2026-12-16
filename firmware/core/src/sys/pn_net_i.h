/* pn_net_i.h —— Wi-Fi 模块两个文件共用的状态。别的模块不许包含 */
#pragma once
#include "pn_sys_i.h"

#define PN_NET_HIDDEN    1                  /* 不广播名字的网络 */
#define PN_NET_BAD       2                  /* 密码不对，而且从没连上过：不再自动试，等手机重新填 */
#define PN_NET_GOOD      4                  /* 这个密码连上过。以后再报密码不对多半是信号差，接着试 */

typedef struct { char ssid[PN_S_ID], psk[65]; uint8_t flags; } pn_saved_t;

typedef enum {
    PN_NET_OFF = 0,     /* 关着，或者没电、太热、无线没起来，不许用 */
    PN_NET_IDLE,        /* 能用，但没有可连的 */
    PN_NET_LOOK,        /* 先扫一遍，看存着的哪个在附近 */
    PN_NET_TRY,         /* 正在连 cur */
    PN_NET_UP,
    PN_NET_LOST,        /* 连着的断了，平台正在自己重连 */
    PN_NET_REST,        /* 一轮都没连上，歇一会儿再来 */
} pn_net_mode_t;

typedef struct {
    pn_saved_t sv[PN_MAX_WIFI]; uint8_t n;  /* 最近用过的排前面 */
    pn_net_mode_t mode;
    bool     down;                          /* C6 没回应 */
    char     cur[PN_S_ID];                  /* 眼前这个 */
    char     err[PN_S_SHORT];               /* 最近一次没连上的原因，见 pn_net.c 的 WHY */
    uint8_t  tried;                         /* 这一轮试过哪几个（位） */
    bool     seen;                          /* 这一轮扫成了，按扫到的来挑 */
    uint32_t rest_ms; int64_t rest_at;
    pn_m_net_t net; char told_ip[17];       /* 给别人看的；上次说出去的地址 */

    pn_ap_t  ap[PN_MAX_SCAN]; uint8_t n_ap; /* 上次扫到的，信号强的在前 */
    int64_t  ap_at;                         /* 什么时候扫的（没扫成也记，免得一直扫）；0 = 没扫过 */
    bool     scanning; uint32_t op;         /* 手机要的那次扫描的编号；0 = 不是手机要的 */

    uint32_t gen;                           /* 清空一次加一：在写的那份回来时不认 */
    bool     dirty, saving, tell, settle;   /* 要写盘；正在写；写完打「存下了」；关机、清空等着我 */
    bool     awake;                         /* 我占着不让睡 */
    pn_timer_t t_try, t_scan, t_save, t_auto;
} pn_net_st_t;

pn_net_st_t *pn_net_st(pn_core_t *c);
int  pn_net_find(const pn_net_st_t *s, const char *ssid);           /* 存着的第几个；-1 没有 */
const pn_ap_t *pn_net_ap(const pn_net_st_t *s, const char *ssid);   /* 上次扫到过没有；没有返回 NULL */
const char *pn_net_why(const char *err);                            /* 没连上的原因 → 屏上的话 */
int  pn_net_scan(pn_core_t *c, pn_net_st_t *s);                     /* 正在扫也算成功 */
void pn_net_fill(pn_core_t *c, pn_net_st_t *s, pn_list_vm_t *l);
