/*
 * plat_sys.h —— 核心的 pn_sys_port_t：灯、振动、按键、关机、NFC 直接接 bsp；屏、USB、C6 链路由别的组件登记进来。
 * 睡眠（docs/01 §4.1 的 S2、S3）也在这里：核心说最深能到哪一级，这里看够不够闲、和 C6 说好、再真的睡。
 * 两个开关 CONFIG_PN_SLEEP_LIGHT、CONFIG_PN_SLEEP_DEEP 默认关，没上板验过。关着时熄屏只降主频。
 */
#pragma once
#include "plat_common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* bsp_early_run() 之后马上调。深睡中每小时醒一次量电池，bsp_early_run() 已经量过、电还够的话，
 * 这里直接接着睡，不返回；别的情况马上返回 */
void plat_sys_early(void);
esp_err_t plat_sys_init(void);              /* bsp_init() 之后 */
const pn_sys_port_t *plat_sys_port(void);

/* ---------- 登记。都在 app_main 里、核心起来之前调一次；没登记的功能返回 PN_E_UNSUPPORTED ---------- */

/* now 返回屏实际到了哪一步：屏和 DSI 都断了电才是 PN_SCR_OFF，没到之前不睡。plat_display 的
 * plat_display_screen / plat_display_now 直接填进来 */
void plat_sys_bind_screen(int (*set)(pn_screen_t mode, uint8_t pct), pn_screen_t (*now)(void));

/* attached 返回 1 = 有电脑连着；连着就不睡 */
void plat_sys_bind_usb(int (*drive)(bool on), int (*attached)(void));

/* C6 链路（plat_radio）。都在睡眠任务里调，可以阻塞 */
typedef struct {
    /* 1. wake_at_ms 不是 0：先 ALARM_SET 交给 C6，由它到点叫醒（它有准时钟，P4 睡着时没有）
     * 2. 发 SLEEP(level)，等 SLEEP_ACK。深睡再把要留的东西收好
     * 返回 PN_OK = C6 不会再主动发 SDIO 数据，可以睡了；别的 = 这次不睡 */
    int  (*sleep_req)(pn_sleep_t level, int64_t wake_at_ms, uint32_t timeout_ms);
    /* 轻睡醒来，或者答应了要睡又没睡成。C6 已经被叫醒（GPIO34 的脉冲在这里发过了），发 WAKE_ACK 收积压 */
    void (*woke)(void);
    /* 进深睡：esp_hosted_power_save_init() + esp_hosted_power_save_start(深睡)。成功不返回。
     * 脚已经锁好，GPIO 和定时器的唤醒源也配好了，别再动 */
    void (*deep_enter)(void);
} plat_link_sleep_t;
void plat_sys_bind_link(const plat_link_sleep_t *ops);

#ifdef __cplusplus
}
#endif
