/* usb_int.h —— plat_usb 几个文件之间共用的。 */
#pragma once
#include "plat_usb.h"
#include "usb_logic.h"
#include "tinyusb.h"

enum { USB_CMD = 0, USB_LOG };          /* 两个串口的序号，和 usb_desc.c 里接口的先后一致 */

/* 服务任务的通知位 */
#define USB_B_FRESH  BIT(0)             /* 电脑刚配置好我们（又枚举了一遍） */
#define USB_B_HUNGUP BIT(1)             /* 命令串口被关过。关了马上又开，光看现在的状态看不出来 */
#define USB_B_CLOSE  BIT(2)             /* 核心要断开这次会话 */
#define USB_B_EJECT  BIT(3)             /* 录音盘用完了，告诉核心 */
#define USB_B_POKE   BIT(4)             /* 没有别的意思，起来看一眼：总线变了、来了数据、发完了一段 */
void usb_kick(uint32_t bits);

const tinyusb_desc_config_t *usb_desc(void);

void usb_log_init(void);
void usb_log_event(void);               /* 日志串口来了数据或发完了一段。在 TinyUSB 的任务里调 */
void usb_log_info(plat_usb_info_t *out);

void usb_disk_init(void);
void usb_disk_gone(void);               /* 拔线、换电脑：不等核心来收，马上让盘消失 */
void usb_disk_tick(void);               /* 太久没读就收回 */
void usb_disk_info(plat_usb_info_t *out);
