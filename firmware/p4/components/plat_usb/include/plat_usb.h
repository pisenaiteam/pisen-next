/*
 * plat_usb.h —— 插上电脑以后的事。一个高速复合设备，三样东西：
 *
 *   命令串口（CDC 0）  一条线路，外层见 docs/02 第 1 节。收到的帧投 PN_EV_RX，和蓝牙、局域网一样由核心处理
 *   日志串口（CDC 1）  ESP_LOG 的每一行都抄一份过来；没人开着就丢掉，从不等待。UART0 那一份不受影响
 *   录音盘（只读）     平时是「没插卡的读卡器」，电脑上什么都看不到；usb_drive(true) 之后才有盘
 *
 * 主程要接三处（plat_usb_init 之后、起核心之前）：
 *   static const plat_radio_line_t usb = { plat_usb_send, plat_usb_room, plat_usb_close };
 *   plat_radio_set_usb(&usb);
 *   plat_sys_bind_usb(plat_usb_drive, plat_usb_attached);
 *
 * 「接着电脑」= 电脑枚举过我们，而且总线没有静下来。充电头不会枚举，所以从来不报；板上没有单独的检测脚
 * （调研 08 §3.18），拔线是靠总线静下来 2 秒判断的，电脑睡着和拔线看起来一样，都报「拔了」。
 * 「有没有外电」是 bsp 的事（GPIO9），和这里是两回事。
 */
#pragma once
#include "plat_common.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t plat_usb_init(void);          /* 装不上时返回错误，别的函数仍然能调：都当作没接电脑 */

/* 命令串口这条线路。只许核心线程调 */
int  plat_usb_send(uint8_t chan, const void *buf, size_t n);    /* PN_OK；PN_E_AGAIN 满了，等 PN_EV_LINK_ROOM；PN_E_LINK 没连着 */
int  plat_usb_room(void);               /* 现在还能塞几帧（按最大的一帧算）。返回 0 的话，腾出地方时投 PN_EV_LINK_ROOM */
int  plat_usb_close(void);              /* 断开这次会话：投 PN_EV_LINK_DOWN；对方再说话就算重新连上 */

/* 把录音盘借给电脑 / 收回来。马上返回，挂卸在 PN_LANE_SD 上做，和核心自己的挂卸按先后排队。
 * 电脑弹出了盘、10 分钟没读过、或者挂不上，投 PN_EV_USB_DRIVE_END；核心收到后照样要调 plat_usb_drive(false)。 */
int  plat_usb_drive(bool on);
int  plat_usb_attached(void);           /* 1 = 接着电脑 */

/* ---------- 给自检 ---------- */

int  plat_usb_speed(void);              /* 总线速率，Mbps：480、12；0 = 没接电脑 */

/* usb.echo：经日志串口让电脑发 bytes 个字节过来，原样发回去，两个方向各数一遍。期间日志不往 USB 上抄。
 * 阻塞，别在核心线程调。*wrong = 两个方向错的和丢的字节总数。
 * 返回 PN_OK；PN_E_LINK 没人开着日志串口；PN_E_TIMEOUT 电脑那头没应答（没在跑 tools/pn_usb.py diag）。 */
int  plat_usb_echo(uint32_t bytes, uint32_t *wrong);

typedef struct {                        /* 开机以来的累计 */
    uint32_t rx_bad;        /* 命令串口：拆包时丢了几次 */
    uint32_t log_lost;      /* 日志串口：开着但来不及发，丢了多少字节 */
    uint32_t disk_kb;       /* 电脑读走了多少 KB */
    uint32_t disk_err;      /* 读盘失败几次 */
} plat_usb_info_t;
void plat_usb_info(plat_usb_info_t *out);

#ifdef __cplusplus
}
#endif
