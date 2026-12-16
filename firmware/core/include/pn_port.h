/*
 * pn_port.h —— 核心要用到的平台能力。核心只认这张函数表，不认硬件。
 *   P4 固件：firmware/p4/components/plat_* 给真实现
 *   模拟器： firmware/sim 给假实现（文件、声音、TCP 当蓝牙）
 *   宿主测试：firmware/host_tests/fake_port 给可控实现（假时钟、可注入故障）
 *
 * 线程约定：
 *   [核心] = 只在核心线程里调，必须马上返回（< 1 ms）
 *   [工人] = 在工作线程里调，可以阻塞
 *   [任意] = 哪里都能调
 * 平台往核心送东西只有一条路：pn_core_post()（见 pn_core.h），任何线程、不许在中断里调。
 */
#pragma once
#include "pn_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pn_ev pn_ev_t;

/* ---------- 工作线程 ---------- */
typedef enum {
    PN_LANE_SD = 0,   /* 只有它碰录音盘 */
    PN_LANE_DATA,     /* 片内闪存上的小文件（LittleFS）、NVS */
    PN_LANE_CPU,      /* 验签、算哈希 */
    PN_LANE_NET,      /* HTTP */
    PN_LANE_DIAG,     /* 硬件自检 */
    PN_LANE_COUNT
} pn_lane_t;

/* ---------- 文件 ---------- */
typedef enum { PN_VOL_DATA = 0, PN_VOL_SD, PN_VOL_COUNT } pn_vol_t;
typedef enum { PN_O_READ = 0, PN_O_WRITE /* 新建或清空 */, PN_O_APPEND, PN_O_RDWR /* 已存在，不清空 */ } pn_omode_t;
typedef struct pn_file pn_file_t;
typedef struct { uint32_t size; int64_t mtime /* Unix 毫秒 */; bool dir; } pn_stat_t;
typedef int (*pn_dir_cb_t)(void *u, const char *name, const pn_stat_t *st);   /* 返回非 0 停止 */

typedef struct {                                        /* 全部 [工人] */
    /* 录音盘：上电、初始化、挂载。PN_E_NOTFOUND = 卡不应答；PN_E_CRC = 卡在，但没有认得出的文件系统（绝不自动格式化）；
     * PN_E_IO = 卡在，读写出错。读写时收到 PN_E_IO，要关掉所有文件、unmount、再 mount 才能接着用 */
    int (*mount)(void *ctx, pn_vol_t v);
    int (*unmount)(void *ctx, pn_vol_t v);              /* 录音盘：卸载、断电。还有文件开着时返回 PN_E_STATE */
    int (*format)(void *ctx, pn_vol_t v);
    int (*space)(void *ctx, pn_vol_t v, uint64_t *total, uint64_t *free_);
    pn_file_t *(*open)(void *ctx, pn_vol_t v, const char *path, pn_omode_t mode);   /* 失败返回 NULL */
    int (*read)(void *ctx, pn_file_t *f, void *buf, size_t n);                      /* 返回读到的字节，负数失败 */
    int (*write)(void *ctx, pn_file_t *f, const void *buf, size_t n);               /* 必须全部写完，否则负数 */
    int (*seek)(void *ctx, pn_file_t *f, uint32_t off);
    int (*sync)(void *ctx, pn_file_t *f);
    int (*close)(void *ctx, pn_file_t *f);              /* 返回写盘结果 */
    int (*rename_)(void *ctx, pn_vol_t v, const char *from, const char *to);        /* 目标存在时失败 */
    int (*replace)(void *ctx, pn_vol_t v, const char *from, const char *to);        /* 盖掉目标，断电安全。只有 DATA 有，录音盘返回 PN_E_UNSUPPORTED */
    int (*unlink_)(void *ctx, pn_vol_t v, const char *path);
    int (*rmtree)(void *ctx, pn_vol_t v, const char *path);
    int (*mkdirs)(void *ctx, pn_vol_t v, const char *path);
    int (*stat_)(void *ctx, pn_vol_t v, const char *path, pn_stat_t *st);
    int (*list)(void *ctx, pn_vol_t v, const char *path, pn_dir_cb_t cb, void *u);
} pn_fs_port_t;

/* ---------- 小数据（P4 = NVS） ---------- */
typedef struct {                                        /* [工人]，启动时也许在核心线程调 */
    int (*get)(void *ctx, const char *key, void *buf, size_t *len);   /* key ≤ 15 字符 */
    int (*set)(void *ctx, const char *key, const void *buf, size_t len);
    int (*del)(void *ctx, const char *key);
    int (*wipe)(void *ctx, const char *const *keep, size_t n_keep);   /* 清空，保留名单里的键 */
} pn_kv_port_t;

/* ---------- 密码学 ---------- */
typedef struct {                                        /* [任意]，验签约 10 ms 放 CPU 线程 */
    void (*random)(void *ctx, void *buf, size_t n);
    int (*sha256)(void *ctx, const void *buf, size_t n, uint8_t out[32]);
    void *(*sha256_new)(void *ctx);
    int (*sha256_add)(void *ctx, void *h, const void *buf, size_t n);
    int (*sha256_end)(void *ctx, void *h, uint8_t out[32]);           /* 同时释放 h */
    int (*hmac)(void *ctx, const uint8_t *key, size_t klen, const void *buf, size_t n, uint8_t out[32]);
    /* pub = X‖Y 64 字节；sig = r‖s 64 字节；hash = SHA-256 */
    int (*p256_verify)(void *ctx, const uint8_t pub[64], const uint8_t hash[32], const uint8_t sig[64]);
    int (*gcm_seal)(void *ctx, const uint8_t key[32], const uint8_t iv[12], const void *aad, size_t alen,
                    const void *pt, size_t n, uint8_t *ct /* n+16 */);
    int (*gcm_open)(void *ctx, const uint8_t key[32], const uint8_t iv[12], const void *aad, size_t alen,
                    const void *ct, size_t n /* 含 16 字节标签 */, uint8_t *pt);
} pn_crypto_port_t;

/* ---------- 无线和线路 ---------- */
typedef enum { PN_ADV_OFF = 0, PN_ADV_PAIR, PN_ADV_FAST, PN_ADV_SLOW } pn_adv_t;
typedef enum { PN_PROFILE_IDLE = 0, PN_PROFILE_NORMAL, PN_PROFILE_BULK } pn_profile_t;

typedef struct {                                        /* 全部 [核心] */
    /* 发一帧。PN_E_AGAIN = 满了，等 PN_EV_LINK_ROOM 再发 */
    int (*send)(void *ctx, uint8_t conn, uint8_t chan, const void *buf, size_t n);
    /* 现在还能放几帧 */
    int (*room)(void *ctx, uint8_t conn);
    /* 放读取内容：dev_info（每条连接一份）、bind_state */
    int (*cache)(void *ctx, uint8_t conn, uint8_t chan, const void *buf, size_t n);
    int (*close)(void *ctx, uint8_t conn);
    int (*profile)(void *ctx, uint8_t conn, pn_profile_t p);

    int (*adv)(void *ctx, pn_adv_t mode, uint8_t flags, const uint8_t tail[2], const char *name, uint16_t seconds);
    int (*pair_window)(void *ctx, bool on, uint8_t conn /* 0xFF 任意 */, uint16_t seconds);
    int (*numcmp)(void *ctx, uint8_t conn, bool ok);
    int (*bond_clear)(void *ctx, uint8_t keep_conn /* 0xFF 全清 */);
    int (*addr_rotate)(void *ctx);

    int (*ancs_enable)(void *ctx, bool on);
    int (*ancs_get)(void *ctx, uint32_t uid, uint16_t mask, uint16_t max_len);
    int (*ancs_act)(void *ctx, uint32_t uid, bool positive);

    int (*time_set)(void *ctx, int64_t epoch_ms);       /* 交给 C6 的准时钟 */
    int (*alarm)(void *ctx, uint8_t id /* 0–2；3 号平台自己留着，睡前订「到点叫醒」 */, int64_t at_ms /* 0 取消 */);
    int (*batt)(void *ctx, uint8_t pct);
    int (*stats)(void *ctx);                            /* 结果走 PN_EV_RADIO_STATS */

    int (*wifi_scan)(void *ctx);
    /* 平台只管眼前这一个网络：连，掉了自己按 1 2 5 10 30 60 秒退避重连，直到换一个或 wifi_leave。
     * 记住哪几个（最多 PN_MAX_WIFI）、开机连哪个、连不上换哪个，由核心 net 管；
     * 密码放 kv（P4 上是 NVS），不许进 DATA 盘的文件和日志。psk 为空 = 这个网络没有密码 */
    int (*wifi_join)(void *ctx, const char *ssid, const char *psk, bool hidden);
    int (*wifi_leave)(void *ctx);                       /* 断开，把 Wi-Fi 关掉省电 */
    /* 连上后走 PN_EV_LINK_UP(conn=PN_CONN_LAN, line=LAN)。这条连接上 send 和 PN_EV_RX 的一帧 =
     * 一条记录去掉前 2 字节长度（密文 + 标签），chan 没用、填 0：真通道在密文里，由核心解出来 */
    int (*lan_listen)(void *ctx, uint16_t ttl_s, uint16_t *port);
    int (*lan_stop)(void *ctx);
} pn_radio_port_t;

/* ---------- 网络请求 [工人] ---------- */
typedef struct {
    const char *method;                 /* "PUT" "GET" "POST" */
    const char *url;
    const char *headers;                /* "名字: 值\n…"，可为空 */
    const void *body;  size_t body_len; /* 或者从文件里发： */
    pn_vol_t vol; const char *path;     /* path 非空时用文件当正文 */
    uint32_t timeout_ms;                /* 多久没有进展算超时，不是总时长；0 = 平台默认 */
} pn_http_req_t;
typedef struct { int status; char *body; size_t len; } pn_http_rsp_t;   /* body 由调用方 free */

/* ---------- 声音 ---------- */
typedef enum { PN_MIC_OFF = 0, PN_MIC_REC /* 听记 */, PN_MIC_ASK /* 说一句 */, PN_MIC_LISTEN /* 免提旁听 */ } pn_mic_use_t;

/* 在采集任务里调用；实现只做「放进环形缓冲」，不许阻塞、不许碰文件。 */
typedef void (*pn_opus_sink_t)(void *u, const uint8_t *pkt, uint16_t n, uint32_t t_ms /* 这包开头相对开麦的时间 */);

typedef struct {                                        /* 全部 [核心] */
    /* 一个用途一个出口，可以同时开（录音中按 AI 键说备注）。麦克风只开一份。
     * 喇叭在说话（play_open 的内容，不含 tone）时，ASK、LISTEN 收到的是静音包，t_ms 照走不跳；
     * ASK 在声音停下时放开，LISTEN 再等 200 ms（调研 05 §4.9）。REC 照录。要打断 AI 就先 play_stop 再 mic_open。 */
    int (*mic_open)(void *ctx, pn_mic_use_t use, pn_opus_sink_t sink, void *u);
    int (*mic_close)(void *ctx, pn_mic_use_t use);      /* 马上停，返回后不再回调；没凑满 60 ms 的尾巴不要了。「说一句」松键后晚 120 ms 再关，最后一个字才完整 */
    int (*mic_level)(void *ctx);                        /* 最近 100 ms 的音量，单位 dBFS 的整数。没开，或开着的用途这会儿全被放音压着，回 -96 */

    int (*play_open)(void *ctx, uint8_t id);            /* 16 kHz 单声道 Opus；结果走 PN_EV_PLAY */
    int (*play_feed)(void *ctx, uint8_t id, const uint8_t *pkt, uint16_t n);  /* PN_E_AGAIN = 缓冲满；n = 0 表示这里丢了一包，平台补一段 */
    int (*play_eof)(void *ctx, uint8_t id);
    int (*play_stop)(void *ctx);
    int (*play_buffered_ms)(void *ctx);
    int (*volume)(void *ctx, uint8_t pct);
    int (*tone)(void *ctx, uint16_t hz, uint16_t ms);
} pn_audio_port_t;

/* ---------- 整机 ---------- */
typedef enum { PN_OFF_USER = 0, PN_OFF_LOWBATT, PN_OFF_THERMAL, PN_OFF_FACTORY } pn_off_why_t;

typedef struct {                                        /* 全部 [核心] */
    int  (*screen)(void *ctx, pn_screen_t mode, uint8_t pct);
    int  (*haptic)(void *ctx, pn_haptic_t h);           /* PN_HAP_NONE 停 */
    int  (*led)(void *ctx, pn_led_t led, pn_led_mode_t mode);
    bool (*key_down)(void *ctx, pn_key_t k);            /* 现在按着没有 */
    void (*shutdown)(void *ctx, pn_off_why_t why);      /* 所有文件已经收好后才调，不返回 */
    void (*reboot)(void *ctx, const char *why);
    /* 允许进入的最深睡眠；平台自己决定什么时候真的睡。wake_at_ms = 下一次必须醒的时刻（Unix 毫秒） */
    void (*allow_sleep)(void *ctx, pn_sleep_t level, int64_t wake_at_ms);
    int  (*nfc_url)(void *ctx, const char *url);        /* 空串 = 清掉 */
    int  (*usb_drive)(void *ctx, bool on);              /* 把录音盘交给电脑（只读） */
    int  (*usb_attached)(void *ctx);
    uint32_t (*free_mem)(void *ctx, bool internal);
    /* 产线锁定时叫（fac_lock）：记下「已出厂」，从此开机要按满 2.2 秒，口袋里误碰不会开机。
     * 记在平台自己的区里，恢复出厂不擦。不为 0 时 fac_lock 也算没办成。没有实现可以为 NULL */
    int  (*shipped)(void *ctx);
} pn_sys_port_t;

/* ---------- 升级 [工人]（CPU 线程） ---------- */
typedef struct {
    /* *resume_off 又进又出。进 = 核心记得写到哪了，从头来或者换了一个包都必须填 0（平台认不出是不是同一个包）；
     * 出 = 从哪接着写，不会比进来的大。新固件还没 confirm 时不许升级 P4，返回 PN_E_STATE */
    int (*begin)(void *ctx, int target /* 1 p4 2 c6 3 res */, uint32_t size, uint32_t *resume_off);
    int (*write)(void *ctx, uint32_t off, const void *buf, size_t n);
    int (*finish)(void *ctx, const uint8_t sha256[32]);  /* 读回整包再算一遍 */
    /* p4：只设启动分区，之后由核心重启。c6：在这里传过去（十几秒到一分钟），再让它重启；返回时它还没起来，
     * 好了会有 PN_EV_RADIO_BOOT，带着新版本号。res：什么都不做 */
    int (*apply)(void *ctx);
    int (*abort)(void *ctx);
    int (*confirm)(void *ctx);                           /* 新固件自检过了，取消回退 */
    bool (*on_trial)(void *ctx);                         /* 现在跑的是刚换上、还没确认的固件 */
} pn_ota_port_t;

/* ---------- 硬件自检 [工人]（DIAG 线程） ---------- */
typedef struct {
    float   val;                /* 主测量值；没有就 0 */
    float   val2;
    uint8_t st;                 /* pn_diag_st_t；由平台按测到的情况先给，核心再按上下限复核 */
    char    extra[PN_S_LINE];   /* 原始测量值，给人看 */
} pn_diag_raw_t;
typedef struct {                                        /* 上一次死机 */
    char     why[PN_S_HEAD], task[PN_S_SHORT], pc[12], ver[PN_S_SHORT];
    int64_t  at;                                        /* Unix 毫秒，不知道为 0 */
    uint32_t size;                                      /* 完整转储多少字节，0 = 没有 */
} pn_crash_t;
typedef struct {
    /* id 是 protocol/selftest.json 里的名字。不认识或没实现返回 PN_E_UNSUPPORTED */
    int (*run)(void *ctx, const char *id, pn_diag_raw_t *out);
    void (*cancel)(void *ctx);                          /* [任意] 让正在跑的那一项尽快返回 */
    /* 上次死机的摘要；没有返回 PN_E_NOTFOUND。完整转储由平台在开机时存成 DATA 盘的 crash/last.bin */
    int (*crash)(void *ctx, pn_crash_t *out);
    /* 把当前画面按 RGB565 抄出来（没有屏也行）。buf 用 port->free 释放 */
    int (*shot)(void *ctx, void **buf, uint32_t *size, uint16_t *w, uint16_t *h);
    /* [任意] 当成手指点一下或划一下，物理像素；马上返回，ms 内由平台送进图形库。没有实现可以为 NULL */
    int (*tap)(void *ctx, uint16_t x, uint16_t y, uint16_t x2, uint16_t y2, uint16_t ms);
} pn_diag_port_t;

/* ---------- 总表 ---------- */
typedef enum { PN_LOG_E = 0, PN_LOG_W, PN_LOG_I, PN_LOG_D } pn_log_lv_t;

typedef struct pn_port {
    void *ctx;

    int64_t (*now_ms)(void *ctx);                       /* 开机后的毫秒，单调。[任意] */
    int64_t (*epoch_ms)(void *ctx, bool *valid);        /* Unix 毫秒。[任意] */
    void    (*log)(void *ctx, pn_log_lv_t lv, const char *tag, const char *msg);   /* [任意] */
    void   *(*alloc)(void *ctx, size_t n);              /* 清零；P4 上来自 PSRAM。[任意] */
    void    (*free)(void *ctx, void *p);

    /* 派一件活到工作线程。work 在工人线程里跑，跑完平台把 done 投回核心线程执行。
     * 同一条线程里按先后顺序做。返回 PN_E_AGAIN = 队列满。 */
    int (*submit)(void *ctx, pn_lane_t lane, void (*work)(void *arg), void (*done)(void *arg), void *arg);
    /* 叫醒核心线程（投事件时平台自己调，核心不用管） */
    void (*kick)(void *ctx);

    int (*http)(void *ctx, const pn_http_req_t *req, pn_http_rsp_t *rsp);          /* [工人] */

    const pn_fs_port_t     *fs;
    const pn_kv_port_t     *kv;
    const pn_crypto_port_t *crypto;
    const pn_radio_port_t  *radio;
    const pn_audio_port_t  *audio;
    const pn_sys_port_t    *sys;
    const pn_ota_port_t    *ota;
    const pn_diag_port_t   *diag;
} pn_port_t;

#ifdef __cplusplus
}
#endif
