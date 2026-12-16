/*
 * plat_radio.h —— 无线：和 C6 的链路、Wi-Fi、局域网直连，接成核心的 pn_radio_port_t。
 *
 * 链路在后台起来，断了自己重建：核心只看到 PN_EV_RADIO_LOST 和之后的 PN_EV_RADIO_BOOT。重建要复位 C6，手机的蓝牙会断一下。
 * C6 上的广播、读取内容、闹钟、对时在重建后自动补发（core/src/link/pn_radio_rl.h）。
 * esp_hosted 由这里一家启动和拆除，别处不许调 esp_hosted_init / deinit / connect_to_slave；
 * Wi-Fi 的 esp_wifi_* 也只在这里调。任何人都不许调 sdmmc_host_deinit()：SD 和 C6 在同一个控制器上。
 */
#pragma once
#include "plat_common.h"
#include "pn_radio_rl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 马上返回，链路在后台起。要先做完：nvs_flash_init()、esp_event_loop_create_default()、plat_store_init()（借它的 SDMMC 锁）。
 * 核心可以晚点再接（plat_set_post）：C6 报到、还连着的手机这些先留着，一接上就投。
 * 本机时间就是 gettimeofday()，小于 PN_EPOCH_MIN 算没对过；pn_sys_port_t 的 epoch_ms 要和它一致。 */
esp_err_t plat_radio_init(void);
const pn_radio_port_t *plat_radio_port(void);

/* PN_CONN_USB 那条的收发由 USB 组件登记进来，端口函数按连接编号分派过去。上线、下线、收到的帧由 USB 组件自己投事件 */
typedef struct {
    int (*send)(uint8_t chan, const void *buf, size_t n);
    int (*room)(void);
    int (*close)(void);
} plat_radio_line_t;
void plat_radio_set_usb(const plat_radio_line_t *ops);      /* 传常量表，这里只记指针 */

/* ---------- 给自检页和日志看 ---------- */
typedef struct {
    pn_radio_rl_info_t rl;      /* up fw credits … */
    bool     paused;
    uint32_t khz;               /* SDIO 时钟实际多快。C6 不报「支持高速」时，设成 40000 也只跑 20000 */
    uint32_t opens, fails;      /* 起过几次链路；没起来的、起来后又断的一共几次 */
    uint32_t row;               /* 连着几次没起来，C6 一报到、或者交出去过，就从 0 数起。满 5 次 = 复位过、两种时钟都试过了 */
    uint32_t resets;            /* 主动拉 GPIO15 复位 C6 几次（驱动自己拉的不算在内） */
    uint32_t tx_lost, rx_lost;  /* 没交到 C6 的、没来得及收下的。两样都会触发重新握手 */
    uint32_t boot_ms;           /* 最近一次从开始起链路到 C6 报到用了多久 */
    pn_wifi_st_t wifi;
    int8_t   wifi_rssi;
    uint32_t wifi_drops;        /* 连上以后掉线几次 */
} plat_radio_info_t;
void plat_radio_info(plat_radio_info_t *out);

/* 让 C6 做一项自检（pn_rl_diag_t），等它答完。在工人线程里调，一次一个。
 * 返回 PN_OK 只说明它答了，做没做成看 rsp->ok。ECHO 的回显和发出去的不一样时返回 PN_E_CRC。 */
int plat_radio_diag(uint8_t what, int32_t arg, const void *data, size_t n, pn_rl_diag_rsp_t *rsp, uint32_t timeout_ms);

/* 换 SDIO 时钟（20000 或 40000）并重建链路，等 C6 报到。keep = 存进 NVS，以后开机都用它：
 * 自检发现 40 MHz 有错时存 20000，修好了再存 40000。在工人线程里调。
 * PN_E_UNSUPPORTED = 链路好了，但跑不到这么快（看 info 的 khz），这时不存。 */
int plat_radio_clock(uint32_t khz, bool keep, uint32_t timeout_ms);

/* ---------- 升级 C6、救砖 ---------- */
/* 经 SDIO 升级 C6 的前后各调一次：这期间它擦闪存会好几秒不回话，别当成失联去重建 */
void plat_radio_hold(bool on);
/* 让 C6 用新固件重启（esp_hosted_cp_ota_activate）之后调：拆链路，等它自己起来再连，不去复位它。
 * 新固件要和 P4 对过话才算数，在那之前又复位一次，引导程序就退回旧的。3 秒后连不上才复位，那时退回去正是要的。 */
void plat_radio_c6_restarting(void);
/* 交出 C6：拆掉链路，返回后 GPIO12、13、15、34 和槽 1 归调用方（量复位、进下载模式、串口烧录）。
 * resume 从复位 C6 开始重新起链路，马上就试，不等结果。在工人线程里调。 */
int  plat_radio_pause(uint32_t timeout_ms);
void plat_radio_resume(void);

/* ---------- 睡眠。填进 plat_sys 的登记表：{ plat_radio_sleep, plat_radio_wake, plat_radio_deep_enter } ---------- */
/* 让 C6 到点叫醒（wake_at_ms，0 = 不用），把手头的发完，之后不再主动发 SDIO。在睡眠任务里调，会等。
 *   PN_OK        可以睡了。之后有事它会拉高 GPIO7
 *   PN_E_AGAIN   还有东西没发给 C6，过会儿再问
 *   PN_E_LINK    没和 C6 对上话（起不来，或正在重建）
 *   PN_E_TIMEOUT C6 没答应，已经撤回，不要睡 */
int  plat_radio_sleep(pn_sleep_t level, int64_t wake_at_ms, uint32_t timeout_ms);
/* 轻睡醒来，或者答应了又不睡了：告诉 C6 可以说话了。C6 自己也睡着的话，先由调用方 bsp_c6_wake() */
void plat_radio_wake(void);
/* 进深睡，成功不返回；返回了就是没睡成，GPIO7 的中断已经装上，只能重启。
 * 先 plat_radio_sleep(PN_SLEEP_DEEP) 得到 PN_OK，脚锁好、别的唤醒源配好，最后调它 */
void plat_radio_deep_enter(void);

#ifdef __cplusplus
}
#endif
