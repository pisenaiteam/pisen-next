/* radio_priv.h —— plat_radio 内部几个文件之间的约定 */
#pragma once
#include "plat_radio.h"

#define RADIO_NEVER  INT64_MAX

extern pn_radio_rl_t *g_rl;             /* 和 C6 的翻译层。plat_radio_init() 里建好就不再变 */

/* ---------- plat_radio.c ---------- */
typedef enum { MSG_KICK = 0, MSG_STA_START, MSG_SCAN_DONE, MSG_JOINED, MSG_GONE, MSG_IP, MSG_IP_LOST } radio_msg_id_t;
typedef struct {
    uint8_t id;                         /* radio_msg_id_t */
    int16_t v;                          /* SCAN_DONE：0 = 成功；GONE：原因 */
    union { char ssid[PN_S_ID]; uint32_t ip; };
} radio_msg_t;
void radio_msg(const radio_msg_t *m);   /* 交给 radio 任务，队列满了等一小会儿 */
void radio_kick(void);                  /* 叫 radio 任务再看一遍要干什么。不等 */
void radio_redo(const char *why);       /* 链路不行了，重建。why 可空 */
bool radio_post(pn_ev_t *ev);           /* 在自己的任务里投事件，核心满了就等。false = 核心不收，data 仍归调用方 */

/* ---------- radio_link.c：和 C6 的 SDIO 链路。open close reset 只在 radio 任务里调 ---------- */
esp_err_t link_init(void);
int  link_open(uint32_t khz, uint8_t wake);             /* PN_E_LINK 没起来，可以再试；PN_E_INTERNAL 驱动起不来，再试也没用 */
void link_close(void);
bool link_is_open(void);
void link_reset_c6(void);                               /* 拉 GPIO15，约 1 秒 */
int  link_tx(void *u, const uint8_t *msg, size_t n);    /* 翻译层的 tx */
bool link_idle(void);                                   /* 发出去的都有回应了 */
void link_hold(bool on);
void link_lost(uint32_t *tx, uint32_t *rx);
uint32_t link_khz(void);                                /* 最近一次链路实际跑多快 */

/* ---------- radio_wifi.c。want scan time_set is_up now 在哪里都能调，其余只在 radio 任务里 ---------- */
esp_err_t wifi_init(void);
int     wifi_want(const char *ssid, const char *psk);   /* ssid = NULL：不要 Wi-Fi 了 */
void    wifi_scan(void);
void    wifi_time_set(void);                            /* 手机刚对过时 */
bool    wifi_is_up(void);
void    wifi_now(plat_radio_info_t *out);
int64_t wifi_step(bool link, int64_t now);              /* 看看该干什么，返回最晚什么时候再来看 */
void    wifi_msg(const radio_msg_t *m, int64_t now);
void    wifi_link_down(void);                           /* 链路要拆：C6 上的 Wi-Fi 状态不作数了 */

/* ---------- radio_lan.c。在哪里都能调 ---------- */
esp_err_t lan_init(void);
int lan_listen(uint16_t ttl_s, uint16_t *port);
int lan_stop(void);
int lan_send(const void *buf, size_t n);
int lan_room(void);
