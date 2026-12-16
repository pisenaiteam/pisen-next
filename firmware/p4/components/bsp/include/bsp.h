/*
 * bsp.h —— 板级驱动：开机判定、三颗键、三颗灯、马达、电池、电源开关、NFC 标签、片内温度、关机和重启。
 *
 * 屏、触摸、声音、存储、无线在别的组件里。它们从这里拿四样东西：
 *   bsp_rail()         屏的两路电源开关
 *   bsp_load() / bsp_caps_*()   报自己在用多少电，拿现在的上限（亮度、音量、主频）
 *   bsp_burst_begin()  SD 写、无线大块发送、马达三样错开
 *   bsp_on_quiet()     关机、重启、深睡前要做的收尾
 * 引脚号一律用 bsp_pins_gen.h 里的宏；不许对 BSP_P4_NO_RESET_MASK 里的脚调 gpio_reset_pin()。
 *
 * 返回值是 pn_err_t。某样外设没装或坏了只会返回 PN_E_UNSUPPORTED / PN_E_IO，不会拖住启动。
 */
#pragma once
#include "pn_types.h"
#include "pn_port.h"
#include "pn_event.h"
#include "esp_err.h"
#include "bsp_pins_gen.h"
#include "bl_batt.h"
#include "bl_off.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------- 启动（app_main 按这个次序调） ---------- */
typedef struct {
    pn_boot_why_t why;          /* 回滚或刚升级（PN_BOOT_OTA）由升级组件判，这里不会给 */
    bool     ext;               /* 插着外部电源 */
    bool     cold;              /* 板温低于 10 ℃：关机线和各档门限上移 */
    int      bat_mv;            /* 电池端电压；0 = 没读出来 */
    int      temp_c;            /* 刚开机的片内温度，接近板温 */
    uint32_t wake_pins;         /* 深睡醒来：哪几只脚叫的，GPIO 位图；0 = 定时器，或者不是深睡醒来 */
    /* 下面两个 bsp_gate_start() 之后才有 */
    int      last_end;          /* 上次是怎么结束的（bl_end_t）；-1 = 没留话：长按强断、电池耗尽、供电瞬断、死机 */
    bool     kill_failed;       /* 上次要关机，GPIO8 拉高 500 ms 还没断电。自检项 pwr.kill 看它 */
} bsp_boot_t;

/* 第一句就调。把所有会动作的脚放回「断」，电量太低就在这里断电、不返回。不需要 NVS 和事件 */
const bsp_boot_t *bsp_early_run(void);
const bsp_boot_t *bsp_boot(void);

/* 开机长按判定。start 要在 nvs_flash_init() 之后；两句之间可以做不费电的初始化（挂文件系统、连 C6 的准备）。
 * 没按够就直接断电；wait 返回 = 通过，这以后才许开屏、开无线 */
void bsp_gate_start(void);
void bsp_gate_wait(void);

/* 键、灯、马达、电池、NFC、温度。每样起不来只报能力位和日志 */
esp_err_t bsp_init(void);

/* 出厂标志（NVS 命名空间 pn_fac）。没写过的板子不做开机长按判定，首板和产线要的就是这个。
 * 整机出厂前由产线工具置上；恢复出厂不许擦这个命名空间，也不许用 nvs_flash_erase() */
bool      bsp_shipped(void);
esp_err_t bsp_set_shipped(bool on);

/* ---------- 键：变化投 PN_EV_KEY ---------- */
bool    bsp_key_down(pn_key_t k);       /* 去抖后的状态 */
uint8_t bsp_keys_raw(void);             /* 三颗键此刻的电平，第 n 位 = 第 n 颗按着。自检用 */

/* ---------- 灯、马达。任何任务里都能调，马上返回 ---------- */
int bsp_led(pn_led_t led, pn_led_mode_t mode);
int bsp_haptic(pn_haptic_t h);          /* PN_HAP_NONE = 马上停 */

/* ---------- 电池、外电、温度：变化投 PN_EV_BATT / PN_EV_THERMAL ---------- */
typedef struct {
    bool      valid;            /* 读到过 */
    bool      ext, absent;      /* 插着外电；没装电池 */
    uint8_t   pct;
    int       mv;               /* 最近一次电池端电压 */
    int       ocv_mv;           /* 滤波后的开路电压 */
    bl_tier_t tier;
    int       temp_c;           /* 片内温度；INT_MIN = 没读到 */
} bsp_batt_t;
void bsp_batt_get(bsp_batt_t *out);
int  bsp_batt_read_mv(void);            /* 马上读一次（16 次平均，约 4 ms）；失败返回 PN_E_IO */
bool bsp_temp_c(int *out);

/* ---------- 用电登记和上限（规则见 bl_batt.h）。上限只是告诉你，执行由各组件自己做 ---------- */
typedef enum {
    BSP_LOAD_SCREEN = 0,        /* v = 屏模组现在大约多少毫瓦，0 = 灭 */
    BSP_LOAD_WIFI_TX,           /* v = 1 正在连续发 */
    BSP_LOAD_SPK,               /* v = 1 喇叭在响 */
} bsp_load_t;
void bsp_load(bsp_load_t what, int v);
void bsp_caps_get(bl_caps_t *out);
/* 登记时先拿现在的值叫你一次，以后变了再叫（在板级服务任务里，别久留）。最多 4 个人听 */
esp_err_t bsp_caps_listen(void (*fn)(void *u, const bl_caps_t *caps), void *u);

/* ---------- 屏的两路电源。SD 那一路归 plat_store、功放归 plat_audio 自己管 ---------- */
typedef enum {
    BSP_RAIL_DISP_1V8 = 0,      /* 屏 VDDI 和触摸 IO。关着时 LCD_RESX、TP_RST、触摸 I2C 都不许出高 */
    BSP_RAIL_DISP_3V0,          /* 屏 VCI 和触摸 AVDD */
} bsp_rail_t;
/* 开机判定没过、或电池低到点不了屏时，开电源返回 PN_E_STATE */
int bsp_rail(bsp_rail_t r, bool on);

/* ---------- 大电流错开（旧规则 FW-SD-TX）：SD 写不和无线发送同时，马达不和 SD 写同时 ----------
 * 写卡和大块发送的一方，每干一小块（几十毫秒以内）前后各调一次。
 * begin 最多等 wait_ms，等不到返回 false，由你决定跳过还是硬上；返回 true 才需要 end。马达在 bsp 里面自己让 */
typedef enum { BSP_BURST_SD = 0, BSP_BURST_WIFI } bsp_burst_t;
bool bsp_burst_begin(bsp_burst_t who, uint32_t wait_ms);
void bsp_burst_end(bsp_burst_t who);

/* ---------- NFC 标签（有没有手机靠近由 C6 报） ---------- */
int bsp_nfc_url(const char *url);       /* 马上返回，后台写；内容没变就不写。空串 = 清掉 */
int bsp_nfc_sync(uint32_t wait_ms);     /* 等后台写完，返回那次的结果。下面四个都给自检和点亮用，会阻塞 */
int bsp_nfc_uid(uint8_t uid[7]);
int bsp_nfc_read(uint8_t blk, uint8_t out[16]);
int bsp_nfc_rw_check(void);             /* 在最后一块用户区写一块、读回、恢复原样。返回错了几个字节 */

/* ---------- 收尾 ---------- */
typedef enum { BSP_QUIET_SCREEN = 0, BSP_QUIET_AUDIO, BSP_QUIET_SD, BSP_QUIET_COUNT } bsp_quiet_t;
/* 登记「关机、重启、深睡前怎么把你这一块停下」。按枚举次序调；每项一个，后登记的顶掉先登记的。
 * SD 那一项：停写、卸载、释放槽（只拆自己的槽，绝不调 sdmmc_host_deinit()，C6 也在同一个控制器上） */
void bsp_on_quiet(bsp_quiet_t what, void (*fn)(void *u), void *u);

void bsp_power_off(pn_off_why_t why) __attribute__((noreturn));
void bsp_reboot(const char *why) __attribute__((noreturn));
void bsp_download_mode(void) __attribute__((noreturn));   /* 进 ROM 下载。没上板验过，第一次用之前先在开发板上试 */

/* ---------- 睡眠：脚怎么摆。什么时候睡由 plat_sys 定，别的组件不用管 ---------- */
bool bsp_can_sleep(void);               /* 键都松着、灯和马达都停着、C6 没在叫、没有 NFC 要写 */
void bsp_light_sleep_arm(void);         /* 三颗键、外电、C6 的叫醒线配成唤醒源 */
bool bsp_light_sleep_done(void);        /* 改回中断，重新采一遍键和电池。返回是不是 C6 叫醒的 */
void bsp_quiet_for_deep_sleep(void);    /* 停下各外设，记下「进了深睡」 */
void bsp_deep_sleep_arm(void);          /* 该锁的脚锁住，唤醒源配好。之后由调用方进深睡 */
/* C6 轻睡时把它叫醒：GPIO34 拉低 20 ms 再放开。和复位 C6（GPIO15）绝不能重叠，叠上了 C6 会掉进下载模式 */
void bsp_c6_wake(void);

#ifdef __cplusplus
}
#endif
