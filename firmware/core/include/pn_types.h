/*
 * pn_types.h —— 业务核心的基础类型、返回码、容量。
 * 核心是纯 C11：不许包含 ESP-IDF、FreeRTOS、LVGL 的头文件；JSON 用 cJSON。
 */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------- 返回码：0 成功，负数失败 ---------- */
typedef enum {
    PN_OK = 0,
    PN_E_AGAIN = -1,        /* 现在不行，稍后再来（队列满） */
    PN_E_ARG = -2,
    PN_E_NOMEM = -3,
    PN_E_NOTFOUND = -4,
    PN_E_EXIST = -5,
    PN_E_IO = -6,
    PN_E_NOSPACE = -7,
    PN_E_TIMEOUT = -8,
    PN_E_CRC = -9,
    PN_E_SIG = -10,
    PN_E_STATE = -11,       /* 当前状态不允许 */
    PN_E_UNSUPPORTED = -12, /* 这台机器没有这个能力 */
    PN_E_TOOBIG = -13,
    PN_E_CANCELLED = -14,
    PN_E_LINK = -15,        /* 没连上 */
    PN_E_INTERNAL = -99,
} pn_err_t;

const char *pn_err_name(int e);

/* ---------- 文本容量（含结尾 0）。和 protocol.json 的 strN 对应 ---------- */
#define PN_S_ID       33
#define PN_S_SHORT    25     /* 按钮、车牌、价格 */
#define PN_S_NAME     49     /* 姓名、来源 */
#define PN_S_HEAD     97     /* 卡片标题 */
#define PN_S_TITLE    121    /* 日程、待办、录音标题 */
#define PN_S_HINT     161
#define PN_S_LINE     241    /* 纪要一句 */
#define PN_S_BODY     361
#define PN_S_URL      129

/* ---------- 数量上限 ---------- */
#define PN_MAX_EVENTS     96
#define PN_MAX_TODOS      300
#define PN_MAX_TRACKS     6
#define PN_MAX_CARDS      24
#define PN_MAX_TALK       30
#define PN_MAX_CHIPS      4
#define PN_MAX_BTNS       3
#define PN_MAX_FLIGHTS    3
#define PN_MAX_PEERS      50
#define PN_MAX_RECS       500
#define PN_MAX_MARKS      200
#define PN_MAX_MTODOS     5
#define PN_MAX_WIFI       5
#define PN_MAX_SCAN       16
#define PN_MAX_CALL_LINES 60
#define PN_MAX_DIAG       96
#define PN_MAX_CONN       4      /* 蓝牙 2 + 局域网 1 + USB 1 */
#define PN_CONN_LAN       2      /* 连接编号固定：蓝牙 0、1（就是 C6 的编号），局域网 2，USB 3 */
#define PN_CONN_USB       3
#define PN_MAX_STEPS      5

/* ---------- 通道编号（docs/02-协议.md 第 1 节） ---------- */
typedef enum {
    PN_CH_DEV_INFO   = 0x01,
    PN_CH_SIGNED_CMD = 0x02,
    PN_CH_BIND_REQ   = 0x03,
    PN_CH_BIND_EVT   = 0x04,
    PN_CH_BIND_STATE = 0x05,
    PN_CH_CTL_RX     = 0x10,
    PN_CH_CTL_TX     = 0x11,
    PN_CH_BULK_RX    = 0x12,
    PN_CH_BULK_TX    = 0x13,
    PN_CH_LINK       = 0xF0,
} pn_chan_t;

typedef enum { PN_LINE_BLE = 0, PN_LINE_TCP, PN_LINE_LAN, PN_LINE_USB } pn_line_t;

/* ---------- 按键 ---------- */
typedef enum { PN_KEY_LEFT = 0, PN_KEY_RIGHT, PN_KEY_AI, PN_KEY_COUNT } pn_key_t;

/* ---------- 振动。V3 是偏心转子马达，只能靠次数和长短区分（调研 01 §8.4） ---------- */
typedef enum {
    PN_HAP_NONE = 0,
    PN_HAP_TICK,    /* 40               轻点、标记、满 1 秒 */
    PN_HAP_STEP,    /* 30/60/30         满 3 秒 */
    PN_HAP_SOFT,    /* 120              来了一张卡 */
    PN_HAP_EDGE,    /* 40/60/40         到底了、不行 */
    PN_HAP_START,   /* 60/80/60         开始录音 */
    PN_HAP_END,     /* 90               结束 */
    PN_HAP_DONE,    /* 50/80/140        办好了 */
    PN_HAP_LONG,    /* 400              满 5 秒、危险动作 */
    PN_HAP_RING,    /* 400/600 循环     来电 */
    PN_HAP_URGENT,  /* 200/120/200      对方有急事 */
    PN_HAP_COUNT
} pn_haptic_t;

/* ---------- 灯。三颗单色灯，用位置和节奏代替颜色（调研 01 §8.3） ---------- */
typedef enum { PN_LED_LEFT = 0, PN_LED_RIGHT, PN_LED_REC, PN_LED_COUNT } pn_led_t;
typedef enum {
    PN_LED_OFF = 0,
    PN_LED_ON,
    PN_LED_BREATH,   /* 1.6 s 呼吸：录音中 */
    PN_LED_BLINK,    /* 慢闪：等你按键 */
    PN_LED_RING,     /* 1.2 s 呼吸：来电 */
    PN_LED_PULSE,    /* 闪一下 */
} pn_led_mode_t;

/* ---------- 屏 ---------- */
typedef enum { PN_SCR_OFF = 0, PN_SCR_AOD, PN_SCR_DIM, PN_SCR_ON } pn_screen_t;

/* ---------- 睡眠级别（docs/01 第 4.1 节） ---------- */
typedef enum { PN_SLEEP_NONE = 0, PN_SLEEP_LIGHT, PN_SLEEP_DEEP, PN_SLEEP_OFF } pn_sleep_t;

/* ---------- 归因层：出问题时是谁的 ---------- */
typedef enum {
    PN_LAYER_NONE = 0, PN_LAYER_HW, PN_LAYER_FW, PN_LAYER_LINK, PN_LAYER_APP,
    PN_LAYER_NET, PN_LAYER_CLOUD, PN_LAYER_CFG, PN_LAYER_USER,
} pn_layer_t;

/* ---------- 能力位 ---------- */
typedef enum {
    PN_CAP_SD = 0, PN_CAP_SCREEN, PN_CAP_TOUCH, PN_CAP_NFC, PN_CAP_MIC, PN_CAP_SPK,
    PN_CAP_WIFI, PN_CAP_ANCS, PN_CAP_LAN, PN_CAP_USB_DRIVE, PN_CAP_SLEEP_LIGHT,
    PN_CAP_SLEEP_DEEP, PN_CAP_LOCAL_ISSUER, PN_CAP_COUNT
} pn_cap_t;

#define PN_ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

/* 2025-01-01，比它小就当没对过时 */
#define PN_EPOCH_MIN 1735689600LL

#ifdef __cplusplus
}
#endif
