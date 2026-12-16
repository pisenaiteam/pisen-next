/* sim_io.h —— 对外的几条线：虚拟 C6、蓝牙、Wi-Fi、局域网、USB、声音、升级、自检。 */
#pragma once
#include "sim.h"

/* ==================== 虚拟 C6（c6.c） ==================== */
void sim_c6_mac(uint8_t mac[6]);                        /* 出厂 MAC，由数据目录里的种子推出来 */
void sim_c6_start(int listen_fd);
void sim_c6_stop(void);
int  sim_c6_rx(const uint8_t *msg, size_t n);           /* P4 发来一条。PN_OK 或 PN_E_AGAIN */
const char *sim_c6_link(const cJSON *j);                /* /link。返回 NULL = 成；否则是人话 */
const char *sim_c6_ancs(const cJSON *j, cJSON *out);    /* /ancs */
void sim_c6_nfc(bool near_);
void sim_c6_reset(void);                                /* C6 复位（自检、升级用） */
void sim_c6_kick(void);                                 /* 故障表变了，叫它看一眼 */
void sim_c6_state(cJSON *sim);
void sim_c6_save(cJSON *w);                             /* P4 重启时 C6 没断电：连接、钟都留着 */
void sim_c6_load(const cJSON *w);                       /* NULL = 刚上电 */
void sim_air_save(cJSON *w);
void sim_air_load(const cJSON *w);
void sim_c6_clock_set(int64_t epoch_ms);                /* 直接改 C6 的钟；0 = 没对过时 */

/* ==================== 无线端口（radio.c）、Wi-Fi 和局域网（net.c） ==================== */
extern const pn_radio_port_t sim_radio;
void sim_radio_init(uint8_t wake);                      /* 在核心之前：建好翻译层和循环 */
void sim_radio_start(void);                             /* 在核心之后：放线程，和 C6 打招呼 */
void sim_radio_stop(void);
int  sim_radio_input(const uint8_t *msg, size_t n);     /* C6 来一条。PN_E_AGAIN = 稍后原样再喂 */
int  sim_radio_diag(uint8_t what, int32_t arg, const void *data, size_t n, int32_t *val, int32_t *val2, int ms);    /* 自检：问 C6 一句，等它答 */
bool sim_radio_up(void);                                /* 和 C6 对上话了 */
void sim_radio_state(cJSON *sim);

int  sim_http(void *ctx, const pn_http_req_t *req, pn_http_rsp_t *rsp);
void sim_net_init(void);
void sim_net_start(void);
void sim_net_stop(void);
void sim_wifi_scan(void);
int  sim_wifi_join(const char *ssid, const char *psk, bool hidden);
int  sim_wifi_leave(void);
const char *sim_wifi_set(const cJSON *j);               /* /wifi */
void sim_wifi_state(cJSON *sim);
void sim_wifi_save(cJSON *w);
void sim_wifi_load(const cJSON *w);
int  sim_wifi_rssi(void);                               /* 自检用：扫到的最强信号，一个都没有 = −127 */
int  sim_lan_listen(uint16_t ttl_s, uint16_t *port);
int  sim_lan_stop(void);
int  sim_lan_send(const void *buf, size_t n);
int  sim_lan_room(void);

/* ==================== USB（usb.c） ==================== */
bool sim_usb_open(int master, int slave);               /* ≥ 0 = 上一世留下的，路径就不会变 */
void sim_usb_start(void);
void sim_usb_stop(void);
const char *sim_usb_path(void);
void sim_usb_fds(int *master, int *slave);
int  sim_usb_send(uint8_t chan, const void *buf, size_t n);
int  sim_usb_room(void);
int  sim_usb_close(void);

/* ==================== 声音（audio.c） ==================== */
extern const pn_audio_port_t sim_audio;
void sim_audio_start(void);
void sim_audio_stop(void);
void sim_mic_push(const int16_t *pcm, size_t n, bool clear, int loop /* -1 不变 */);
uint8_t *sim_spk_wav(int64_t since_ms, size_t *n);      /* 喇叭从这一刻起放过的 */
void sim_audio_state(cJSON *sim);
int  sim_mic_test(int ch, float *noise_db, float *signal_db);   /* 自检：这颗麦现在听到的 */

/* ==================== 升级（ota.c） ==================== */
extern const pn_ota_port_t sim_ota;
void sim_ota_init(pn_boot_why_t *why);                  /* 挑启动槽；上次没确认就退回去，*why 改成对应的原因 */
void sim_ota_version(int target, char out[24]);         /* 1 p4 2 c6 3 res */
void sim_ota_state(cJSON *sim);

/* ==================== 自检（diag.c） ==================== */
extern const pn_diag_port_t sim_diag;
void sim_diag_crash(pn_boot_why_t why);                 /* 开机原因是死机：留下一份摘要和转储 */
