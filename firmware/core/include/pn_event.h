/*
 * pn_event.h —— 平台送进核心的事件。
 * 一律经 pn_core_post() 投递，核心线程逐条处理。
 */
#pragma once
#include "pn_types.h"
#include "pn_intent.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PN_BOOT_POWER_ON = 0, PN_BOOT_WAKE_DEEP, PN_BOOT_SOFT, PN_BOOT_PANIC,
    PN_BOOT_WDT, PN_BOOT_BROWNOUT, PN_BOOT_OTA,
} pn_boot_why_t;

typedef enum { PN_PLAY_STARTED = 0, PN_PLAY_DONE, PN_PLAY_STOPPED, PN_PLAY_FAILED } pn_play_st_t;
typedef enum { PN_WIFI_OFF = 0, PN_WIFI_IDLE, PN_WIFI_CONNECTING, PN_WIFI_UP, PN_WIFI_FAILED } pn_wifi_st_t;
typedef enum { PN_ANCS_NONE = 0, PN_ANCS_FOUND, PN_ANCS_READY, PN_ANCS_DENIED, PN_ANCS_LOST } pn_ancs_st_t;

typedef struct { char ssid[PN_S_ID]; int8_t rssi; bool lock; } pn_ap_t;

typedef enum {
    PN_EV_NONE = 0,
    PN_EV_BOOT,            /* u.boot；平台起来后的第一条 */
    PN_EV_KEY,             /* u.key；已去抖。t_ms 是按下或松开那一刻 */
    PN_EV_INTENT,          /* u.intent */

    /* 线路 */
    PN_EV_LINK_UP,         /* u.link */
    PN_EV_LINK_DOWN,       /* u.link（reason） */
    PN_EV_LINK_ENC,        /* u.link（encrypted authenticated bonded） */
    PN_EV_LINK_MTU,        /* u.link（mtu = 一帧最多多少字节） */
    PN_EV_LINK_ROOM,       /* u.link.conn：又能发了 */
    PN_EV_LINK_SUB,        /* u.link（chan, on） */
    PN_EV_RX,              /* u.rx；data 由核心处理完后 free */
    PN_EV_NUMCMP,          /* u.numcmp */
    PN_EV_PAIR_END,        /* u.link：配对失败或超时 */
    PN_EV_REJECTED,        /* u.n：拒绝了陌生手机，累计次数 */

    /* iPhone 通知 */
    PN_EV_ANCS_STATE,      /* u.n = pn_ancs_st_t */
    PN_EV_ANCS_NOTIF,      /* u.ancs */
    PN_EV_ANCS_ATTR,       /* u.attr；data 同 RX */
    PN_EV_ANCS_RESULT,     /* u.ancs_rsp */

    /* C6 */
    PN_EV_RADIO_BOOT,      /* u.radio */
    PN_EV_RADIO_LOST,      /* C6 没回应了，或者平台在重建链路。u.n = 多少毫秒没听到它了，0 = 开机后还没听到过 */
    PN_EV_RADIO_STATS,     /* u.stats */
    PN_EV_NFC_FIELD,       /* u.n：1 有手机靠近 */
    PN_EV_TIME,            /* 时间变了（核心自己再去读 epoch_ms） */
    PN_EV_ALARM,           /* u.n = 编号 */

    /* 整机 */
    PN_EV_BATT,            /* u.batt */
    PN_EV_PLAY,            /* u.play */
    PN_EV_WIFI,            /* u.wifi */
    PN_EV_WIFI_SCAN,       /* u.scan；aps 由核心 free */
    PN_EV_USB,             /* u.n：1 插着电脑，0 拔了 */
    PN_EV_USB_DRIVE_END,   /* 电脑用完了录音盘 */
    PN_EV_WAKE,            /* u.n = 从哪一级睡眠醒来（pn_sleep_t） */
    PN_EV_CAP,             /* u.cap：某个能力有或没有 */
    PN_EV_THERMAL,         /* u.n：1 过热 */

    PN_EV_JOB_DONE,        /* u.job；平台为 submit 投的，核心直接执行 done(arg) */
    PN_EV_COUNT
} pn_ev_type_t;

typedef struct pn_ev {
    pn_ev_type_t type;
    int64_t t_ms;                    /* 发生时刻（now_ms 的时基）；0 = 由 pn_core_post 填 */
    union {
        int32_t n;
        struct { pn_boot_why_t why; bool first_power; } boot;
        struct { pn_key_t key; bool down; } key;
        pn_intent_t intent;
        struct {
            uint8_t conn; uint8_t line /* pn_line_t */; uint8_t chan; uint8_t on;
            uint16_t mtu; uint8_t encrypted, authenticated, bonded; int16_t reason;
        } link;
        struct { uint8_t conn; uint8_t chan; uint16_t len; uint8_t *data; } rx;
        struct { uint8_t conn; uint32_t code; } numcmp;
        struct { uint8_t event, flags, category, count; uint32_t uid; } ancs;
        struct { uint32_t uid; uint8_t last, n; uint16_t len; uint8_t *data; } attr;   /* data = n 个 {u8 id,u16 len,…} */
        struct { uint32_t uid; uint8_t positive; uint16_t err; } ancs_rsp;
        struct { char fw[24]; uint8_t xtal32k, time_valid, bonds, reset_reason; } radio;
        struct { int8_t rssi, temp_c; uint32_t min_heap, tx_dropped; uint16_t parked; } stats;
        struct { uint8_t pct; uint16_t mv; bool ext; int8_t temp_c; } batt;
        struct { uint8_t id; pn_play_st_t st; } play;
        struct { pn_wifi_st_t st; int8_t rssi; char ssid[PN_S_ID]; char ip[16]; char err[PN_S_SHORT]; } wifi;
        struct { uint8_t n; pn_ap_t *aps; } scan;
        struct { pn_cap_t cap; bool on; } cap;
        struct { void (*done)(void *arg); void *arg; } job;
    } u;
} pn_ev_t;

#ifdef __cplusplus
}
#endif
