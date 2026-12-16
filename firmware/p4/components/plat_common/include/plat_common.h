/*
 * plat_common.h —— P4 各平台组件（plat_*）的公共约定。
 *
 * 1. 平台往核心送事件只用 plat_post()。投不进去（队列满）返回 PN_E_AGAIN，带 data 的由调用方释放。
 * 2. 每个 plat_xxx 组件导出两样：
 *      esp_err_t plat_xxx_init(void);
 *      const pn_xxx_port_t *plat_xxx_port(void);
 *    某个外设坏了或没装，init 仍要返回，端口函数返回 PN_E_UNSUPPORTED，并用 plat_cap() 报告，不许 abort。
 * 3. 大块内存一律 plat_psram()；DMA、任务栈、中断里要用的放内部内存。
 */
#pragma once
#include "pn_types.h"
#include "pn_port.h"
#include "pn_event.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef int (*plat_post_fn)(void *u, const pn_ev_t *ev);
void plat_set_post(plat_post_fn fn, void *u);
int  plat_post(const pn_ev_t *ev);                    /* 不许在中断里调 */
int  plat_post_n(pn_ev_type_t type, int32_t n);
void plat_cap(pn_cap_t cap, bool on);                 /* 记下来并投 PN_EV_CAP */
bool plat_cap_get(pn_cap_t cap);

int64_t plat_now_ms(void);
void *plat_psram(size_t n);                           /* 清零，失败返回 NULL */
void *plat_internal(size_t n);
void  plat_free(void *p);

/* ---------- 任务表：优先级、核、栈（字节）。新任务先在这里登记 ----------
 * 核 0：业务和无线。核 1：界面和声音。数字越大越优先。 */
#define PLAT_T_AUDIO_IN_PRIO   20
#define PLAT_T_AUDIO_IN_CORE   1
#define PLAT_T_AUDIO_IN_STACK  6144
#define PLAT_T_AUDIO_OUT_PRIO  19
#define PLAT_T_AUDIO_OUT_CORE  1
#define PLAT_T_AUDIO_OUT_STACK 6144
#define PLAT_T_OPUS_PRIO       12
#define PLAT_T_OPUS_CORE       1
#define PLAT_T_OPUS_STACK      40960   /* Opus 编码吃栈，可以放 PSRAM */
#define PLAT_T_KEYS_PRIO       15
#define PLAT_T_KEYS_CORE       0
#define PLAT_T_KEYS_STACK      3072
#define PLAT_T_CORE_PRIO       10
#define PLAT_T_CORE_CORE       0
#define PLAT_T_CORE_STACK      24576   /* 业务核心：内部内存 */
#define PLAT_T_LVGL_PRIO       8
#define PLAT_T_LVGL_CORE       1
#define PLAT_T_LVGL_STACK      16384
#define PLAT_T_DISP_PRIO       7       /* 屏上下电、亮度：全是等待和发命令 */
#define PLAT_T_DISP_CORE       1
#define PLAT_T_DISP_STACK      4096
#define PLAT_T_SD_PRIO         9
#define PLAT_T_SD_CORE         0
#define PLAT_T_SD_STACK        8192
#define PLAT_T_DATA_PRIO       6
#define PLAT_T_DATA_CORE       0
#define PLAT_T_DATA_STACK      8192
#define PLAT_T_CPU_PRIO        4
#define PLAT_T_CPU_CORE        0
#define PLAT_T_CPU_STACK       12288
#define PLAT_T_NET_PRIO        5
#define PLAT_T_NET_CORE        0
#define PLAT_T_NET_STACK       12288
/* radio 和 pump 不绑核：esp_hosted 的几条任务优先级 22，C6 出毛病时它会占住一个核空转，这两条得能在另一个核上把链路拆了重来 */
#define PLAT_T_RADIO_PRIO      5       /* C6 链路起停、重建、Wi-Fi：每一步都要等 C6 回话 */
#define PLAT_T_RADIO_CORE      tskNO_AFFINITY
#define PLAT_T_RADIO_STACK     6144
#define PLAT_T_PUMP_PRIO       12      /* 和 C6 收发消息。比核心高：核心忙的时候也要把消息收进来 */
#define PLAT_T_PUMP_CORE       tskNO_AFFINITY
#define PLAT_T_PUMP_STACK      4096
#define PLAT_T_LAN_PRIO        6       /* 局域网直连收、发各一个，有连接时才有 */
#define PLAT_T_LAN_CORE        0
#define PLAT_T_LAN_STACK       4096
#define PLAT_T_DIAG_PRIO       5
#define PLAT_T_DIAG_CORE       0
#define PLAT_T_DIAG_STACK      12288
#define PLAT_T_USB_PRIO        7       /* TinyUSB 自己的任务：协议栈，电脑读录音盘时也在它里面等卡 */
#define PLAT_T_USB_CORE        0
#define PLAT_T_USB_STACK       6144
#define PLAT_T_USBSVC_PRIO     6       /* USB 命令串口的收发、插拔判断。让着 TinyUSB，它一停电脑就得等 */
#define PLAT_T_USBSVC_CORE     0
#define PLAT_T_USBSVC_STACK    4096
#define PLAT_T_BSP_PRIO        7       /* 电池、外电、温度采样和 NFC 写；按键、灯、马达不在这里 */
#define PLAT_T_BSP_CORE        0
#define PLAT_T_BSP_STACK       4096
#define PLAT_T_SLEEP_PRIO      2       /* 决定什么时候睡：比干活的都低，轮得到它就说明大家都闲了 */
#define PLAT_T_SLEEP_CORE      0
#define PLAT_T_SLEEP_STACK     4096

#ifdef __cplusplus
}
#endif
