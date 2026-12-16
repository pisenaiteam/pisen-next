/*
 * pn_radio_rl.h —— 把 P4↔C6 的消息（common/include/pn_rl.h）和核心的端口函数、事件互相翻译。
 * 纯 C11，不含 IDF：P4 固件（plat_radio）和模拟器用同一份。
 *
 * 用法：
 *   r = pn_radio_rl_new(&cfg);
 *   通道通了          → pn_radio_rl_up(r, PN_RL_WAKE_COLD, "1.0.0");  // 发 HELLO，等 BOOT
 *   收到 C6 的字节     → pn_radio_rl_input(r, buf, n);                 // 返回 PN_E_AGAIN 就过几毫秒原样再喂
 *   每 100 ms 左右     → pn_radio_rl_tick(r);
 *   通道断了或起不来   → pn_radio_rl_down(r);
 *   核心线程           → pn_radio_rl_send() 等，参数和 pn_radio_port_t 一样
 * 收消息、核心、链路可以是三个线程，里面有一把锁。cfg 里的回调都在持锁时调：
 * 不许阻塞，不许回头调本文件的函数（模拟器里虚拟 C6 的回应要先排队，别在 tx 里直接喂回来）。
 *
 * C6 重启或者重新握手之后，广播、读取内容、配对窗口、对时、闹钟、ANCS 开关、电量由这里自动重发，
 * 核心不用管。旧的蓝牙连接逐条投 PN_EV_LINK_DOWN，C6 说还连着的再投 PN_EV_LINK_UP；
 * 给某条连接放的读取内容、开的配对窗口跟着那条连接作废。
 */
#pragma once
#include "pn_rl.h"
#include "pn_port.h"
#include "pn_event.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 通道自己会重传，正常走不到这些超时。没有规格出处，待样机定 */
#define PN_RRL_HELLO_MS      1500     /* HELLO 多久没回就再发 */
#define PN_RRL_HELLO_TRIES   4
#define PN_RRL_IDLE_MS       5000     /* 这么久没听到 C6 说话就问一声（顺便对时）。C6 死机最多 5 + 3×2 秒看出来 */
#define PN_RRL_PROBE_MS      2000     /* 问了多久没回音再问 */
#define PN_RRL_PROBE_TRIES   2
#define PN_RRL_STUCK_MS      10000    /* 占着格子一直等不到 CREDIT，只可能是消息丢了：手机真没信号的话，蓝牙早就断线了 */
#define PN_RRL_SLACK_MS      500      /* 两边的钟差不到这么多就不动 */

#define PN_RRL_FRAME_MAX     512      /* 蓝牙属性值最长 512 字节（核心规范 Vol 3 Part F §3.2.9），MTU 再大一帧也不能超 */

typedef struct pn_radio_rl pn_radio_rl_t;

typedef struct {
    uint16_t seq;                     /* pn_radio_rl_diag() 给的那个编号 */
    uint8_t  what, ok;
    int32_t  val, val2;
    const uint8_t *data; size_t n;    /* 只在回调里有效 */
} pn_radio_rl_diag_t;

typedef struct {
    void *u;
    int     (*tx)(void *u, const uint8_t *msg, size_t n);         /* 排进发送队列（要抄走）。PN_OK 或 PN_E_AGAIN */
    int     (*post)(void *u, const pn_ev_t *ev);                  /* 投给核心。PN_E_AGAIN = 满了，这里留着下次再投 */
    int64_t (*now_ms)(void *u);
    int64_t (*epoch_ms)(void *u, bool *valid);                    /* 本机现在的 Unix 毫秒 */
    void    (*epoch_set)(void *u, int64_t epoch_ms);              /* 按 C6 的钟改本机时间；改完这里会投 PN_EV_TIME */
    void    (*dead)(void *u);                                     /* C6 不回话了。平台重建链路，好了再调 up() */
    void    (*sleep_ack)(void *u, uint8_t level);                 /* 可空 */
    void    (*diag)(void *u, const pn_radio_rl_diag_t *d);        /* 可空 */
    void    (*log)(void *u, pn_log_lv_t lv, const char *msg);     /* 可空 */
    void   *(*alloc)(size_t n);                                   /* 可空 = malloc。实例和事件带的 data 用它，都拿 free() 放 */
    void    (*lock)(void *u);                                     /* 可空 = 只有一个线程 */
    void    (*unlock)(void *u);
} pn_radio_rl_cfg_t;

typedef struct {                      /* 给自检和日志看的 */
    bool     up;                      /* 和 C6 对上话了 */
    char     fw[24];                  /* C6 的版本 */
    uint8_t  addr[6];                 /* C6 现在对外的蓝牙地址 */
    uint16_t credits;                 /* 每条连接的格数 */
    uint32_t boots, c6_resets;        /* 收到几次 BOOT；其中 C6 自己重启的 */
    uint32_t lost;                    /* 判定 C6 失联几次 */
    uint32_t rx, tx;
    uint32_t bad;                     /* 畸形，丢了 */
    uint32_t gap;                     /* 序号跳了几次。C6 真发出去才编号，跳了就是路上丢的 */
    uint32_t stray;                   /* 说的是一条没听说过的连接 */
    uint32_t tx_dropped;              /* C6 说它丢掉的通知 */
    uint32_t stuck;                   /* 等不到 CREDIT，自己清零几次 */
} pn_radio_rl_info_t;

pn_radio_rl_t *pn_radio_rl_new(const pn_radio_rl_cfg_t *cfg);     /* 内存不够返回 NULL */
void pn_radio_rl_free(pn_radio_rl_t *r);

void pn_radio_rl_up(pn_radio_rl_t *r, uint8_t wake /* pn_rl_wake_t */, const char *fw);
void pn_radio_rl_down(pn_radio_rl_t *r);                          /* 还没告诉过核心就投 PN_EV_RADIO_LOST */
int  pn_radio_rl_input(pn_radio_rl_t *r, const uint8_t *msg, size_t n);   /* PN_OK、PN_E_AGAIN、PN_E_ARG（畸形，已丢） */
void pn_radio_rl_tick(pn_radio_rl_t *r);
/* 平台自己知道有消息没送到：重新握手，把两边的状态对一遍。正在握手就不用管。C6 来的断号这里自己会发现 */
void pn_radio_rl_resync(pn_radio_rl_t *r);
void pn_radio_rl_info(pn_radio_rl_t *r, pn_radio_rl_info_t *out);

void pn_radio_rl_hold(pn_radio_rl_t *r, bool on);                 /* 先别判 C6 失联：升级 C6 时它擦闪存，会有好几秒不回话 */
int  pn_radio_rl_sleep(pn_radio_rl_t *r, uint8_t level /* pn_rl_sleep_t */);   /* 睡前握手，回应走 sleep_ack；wake() 之前不再探活 */
int  pn_radio_rl_wake(pn_radio_rl_t *r);                          /* 醒了：告诉 C6 可以说话了。PN_E_AGAIN 就再调 */
int  pn_radio_rl_diag(pn_radio_rl_t *r, uint8_t what, int32_t arg, const void *data, size_t n, uint16_t *seq);   /* 自检。回应走 diag 回调，按 *seq 对号 */

/* ---------- 和 pn_radio_port_t 一一对应，第一个参数换成实例 ----------
 * 没和 C6 对上话时：会自动重发的（adv cache pair_window time alarm ancs_enable batt）和全清配对、换地址
 * 先记着，返回 PN_OK，对上话就发；其余返回 PN_E_LINK。 */
int pn_radio_rl_send(pn_radio_rl_t *r, uint8_t conn, uint8_t chan, const void *buf, size_t n);
int pn_radio_rl_room(pn_radio_rl_t *r, uint8_t conn);
int pn_radio_rl_cache(pn_radio_rl_t *r, uint8_t conn, uint8_t chan, const void *buf, size_t n);
int pn_radio_rl_close(pn_radio_rl_t *r, uint8_t conn);
int pn_radio_rl_profile(pn_radio_rl_t *r, uint8_t conn, pn_profile_t p);
int pn_radio_rl_adv(pn_radio_rl_t *r, pn_adv_t mode, uint8_t flags, const uint8_t tail[2], const char *name, uint16_t seconds);
int pn_radio_rl_pair_window(pn_radio_rl_t *r, bool on, uint8_t conn, uint16_t seconds);
int pn_radio_rl_numcmp(pn_radio_rl_t *r, uint8_t conn, bool ok);
int pn_radio_rl_bond_clear(pn_radio_rl_t *r, uint8_t keep_conn);
int pn_radio_rl_addr_rotate(pn_radio_rl_t *r);
int pn_radio_rl_ancs_enable(pn_radio_rl_t *r, bool on);
int pn_radio_rl_ancs_get(pn_radio_rl_t *r, uint32_t uid, uint16_t mask, uint16_t max_len);
int pn_radio_rl_ancs_act(pn_radio_rl_t *r, uint32_t uid, bool positive);
int pn_radio_rl_time(pn_radio_rl_t *r, uint8_t src /* 1 手机 2 网络 */);   /* 本机时间刚改好，告诉 C6。发出去的是发送那一刻的本机时间 */
int pn_radio_rl_alarm(pn_radio_rl_t *r, uint8_t id, int64_t at_ms);
int pn_radio_rl_batt(pn_radio_rl_t *r, uint8_t pct);
int pn_radio_rl_stats(pn_radio_rl_t *r);

/* 端口函数的 ctx 是整张 pn_port_t 共用的，不是这里的实例。不用另加动作的这些，平台在自己的 .c 里写一行
 * PN_RADIO_RL_THUNKS(取实例的表达式) 就生成好（表达式里可以用 ctx），再把 PN_RADIO_RL_PORT_FNS 放进表里。
 * 其余的（send room close bond_clear time_set wifi_* lan_*）要看连接编号或另有动作，平台自己写。 */
#define PN_RADIO_RL_THUNKS(R) \
    static int rl_cache_(void *ctx, uint8_t c, uint8_t ch, const void *b, size_t n) { (void)ctx; return pn_radio_rl_cache((R), c, ch, b, n); } \
    static int rl_profile_(void *ctx, uint8_t c, pn_profile_t p) { (void)ctx; return pn_radio_rl_profile((R), c, p); } \
    static int rl_adv_(void *ctx, pn_adv_t m, uint8_t f, const uint8_t t[2], const char *n, uint16_t s) { (void)ctx; return pn_radio_rl_adv((R), m, f, t, n, s); } \
    static int rl_pair_window_(void *ctx, bool on, uint8_t c, uint16_t s) { (void)ctx; return pn_radio_rl_pair_window((R), on, c, s); } \
    static int rl_numcmp_(void *ctx, uint8_t c, bool ok) { (void)ctx; return pn_radio_rl_numcmp((R), c, ok); } \
    static int rl_addr_rotate_(void *ctx) { (void)ctx; return pn_radio_rl_addr_rotate((R)); } \
    static int rl_ancs_enable_(void *ctx, bool on) { (void)ctx; return pn_radio_rl_ancs_enable((R), on); } \
    static int rl_ancs_get_(void *ctx, uint32_t u, uint16_t m, uint16_t l) { (void)ctx; return pn_radio_rl_ancs_get((R), u, m, l); } \
    static int rl_ancs_act_(void *ctx, uint32_t u, bool p) { (void)ctx; return pn_radio_rl_ancs_act((R), u, p); } \
    static int rl_alarm_(void *ctx, uint8_t id, int64_t at) { (void)ctx; return pn_radio_rl_alarm((R), id, at); } \
    static int rl_batt_(void *ctx, uint8_t pct) { (void)ctx; return pn_radio_rl_batt((R), pct); } \
    static int rl_stats_(void *ctx) { (void)ctx; return pn_radio_rl_stats((R)); }
#define PN_RADIO_RL_PORT_FNS \
    .cache = rl_cache_, .profile = rl_profile_, .adv = rl_adv_, .pair_window = rl_pair_window_, .numcmp = rl_numcmp_, \
    .addr_rotate = rl_addr_rotate_, .ancs_enable = rl_ancs_enable_, .ancs_get = rl_ancs_get_, .ancs_act = rl_ancs_act_, \
    .alarm = rl_alarm_, .batt = rl_batt_, .stats = rl_stats_

#ifdef __cplusplus
}
#endif
