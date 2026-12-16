/*
 * pn_rl.h —— P4 与 C6 之间的业务消息（radio link）。
 *
 * 走 ESP-Hosted 的自定义数据通道，只占一个消息编号 PN_RL_MSG_ID，里面再分类型。
 * P4：esp_hosted 主机侧 eh_host_peer_data_send / esp_hosted_register_custom_callback
 * C6：eh_cp_feat_peer_data_send / eh_cp_feat_peer_data_register_callback
 * 模拟器：虚拟 C6 直接用函数调用收发同样的字节。
 *
 * 分工：C6 跑蓝牙主机栈，只搬字节、不懂业务。所有判断（能不能绑、验签、会话）都在 P4。
 * 本头文件 P4、C6、模拟器、宿主测试共用：只许用标准 C11 头文件。
 *
 * 字节序：两颗芯片都是小端，结构体按字节紧排，直接收发。
 *
 * C6 → P4 没有流控，P4 叫醒后一口气会来几十条。P4 那头的 esp_hosted 只给它们留 16 格，满了就丢、只打一行日志，
 * 也没给配置项，所以 P4 工程要自己加深：编译定义 EH_RPC_DEFAULT_QUEUE_DEPTH=128u。路上丢了的靠 seq 断号发现。
 */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PN_RL_MSG_ID    0x504E3101u   /* "PN1" + 01 */
#define PN_RL_VER       1
#define PN_RL_MAX       4096          /* 单条上限；esp_hosted 自己的上限是 8166 */
#define PN_RL_CONN_ANY  0xFF
#define PN_RL_CONN_MAX  2             /* 与 CONFIG_BT_NIMBLE_MAX_CONNECTIONS 一致 */

typedef struct __attribute__((packed)) {
    uint8_t  ver;      /* PN_RL_VER */
    uint8_t  type;     /* pn_rl_type_t */
    uint16_t seq;      /* 发送方自增，跳过 0 */
    uint16_t re;       /* 回应哪一条；0 = 不是回应 */
    uint16_t len;      /* 后面正文的字节数 */
} pn_rl_hdr_t;

/* ---------- 类型 ---------- */
typedef enum {
    /* C6 → P4 */
    PN_RL_E_BOOT        = 0x01,  /* pn_rl_boot_t；C6 启动（re = 0），或收到 HELLO 后回一条（re = HELLO 的 seq）。
                                  * 回 HELLO 时，紧跟着把现状重报一遍：每条还连着的手机依次 CONN、MTU、ENC、SUB，再报 ANCS_STATE。
                                  * P4 深睡醒来、重启、重建 SDIO 后内存里没有这些，只能靠这一遍补齐。
                                  * 排在这条 BOOT 前面的别的消息 P4 一律不认，积压的要放在它后面发。 */
    PN_RL_E_CONN        = 0x02,  /* pn_rl_conn_t */
    PN_RL_E_DISC        = 0x03,  /* pn_rl_disc_t */
    PN_RL_E_MTU         = 0x04,  /* pn_rl_mtu_t */
    PN_RL_E_ENC         = 0x05,  /* pn_rl_enc_t；加密状态变了 */
    PN_RL_E_NUMCMP      = 0x06,  /* pn_rl_numcmp_t；请 P4 显示六位数 */
    PN_RL_E_SUB         = 0x07,  /* pn_rl_sub_t；App 订阅或退订了某个通道 */
    PN_RL_E_RX          = 0x08,  /* pn_rl_data_t + 数据；App 写进来的一帧 */
    PN_RL_E_CREDIT      = 0x09,  /* pn_rl_credit_t；又能发几帧 */
    PN_RL_E_REJECT      = 0x0A,  /* pn_rl_reject_t；陌生手机被拒 */
    PN_RL_E_PAIR_END    = 0x0B,  /* pn_rl_pair_end_t；配对失败或超时 */
    PN_RL_E_NFC_FD      = 0x10,  /* u8：1 = 有手机靠近 NFC，0 = 离开 */
    PN_RL_E_TIME        = 0x11,  /* pn_rl_time_t */
    PN_RL_E_ALARM       = 0x12,  /* u8 编号；闹钟到点 */
    PN_RL_E_ANCS_STATE  = 0x20,  /* u8：pn_rl_ancs_state_t */
    PN_RL_E_ANCS_NOTIF  = 0x21,  /* pn_rl_ancs_notif_t */
    PN_RL_E_ANCS_ATTR   = 0x22,  /* pn_rl_ancs_attr_t + 若干 {u8 id, u16 len, 数据} */
    PN_RL_E_ANCS_RESULT = 0x23,  /* pn_rl_ancs_result_t */
    PN_RL_E_SLEEP_ACK   = 0x30,  /* u8 级别；C6 已经不再主动发 SDIO 数据 */
    PN_RL_E_STATS       = 0x31,  /* pn_rl_stats_t */
    PN_RL_E_LOG         = 0x32,  /* u8 级别（0 错 1 警 2 信息 3 调试）+ 文本；不许带用户内容 */
    PN_RL_E_DIAG        = 0x33,  /* pn_rl_diag_rsp_t */

    /* P4 → C6 */
    PN_RL_C_HELLO       = 0x80,  /* pn_rl_hello_t；P4 起来或醒来后第一条 */
    PN_RL_C_TX          = 0x81,  /* pn_rl_data_t + 数据；发一帧通知 */
    PN_RL_C_CACHE       = 0x82,  /* pn_rl_data_t + 数据；放 dev_info / bind_state 的读取内容。conn 可填 PN_RL_CONN_ANY：
                                  * 没有专门给某条连接放过的，都用这一份 */
    PN_RL_C_ADV         = 0x83,  /* pn_rl_adv_t */
    PN_RL_C_PAIR_WINDOW = 0x84,  /* pn_rl_pair_window_t */
    PN_RL_C_NUMCMP      = 0x85,  /* pn_rl_numcmp_rsp_t */
    PN_RL_C_SECURITY    = 0x86,  /* u8 conn；请求加密 */
    PN_RL_C_DISCONNECT  = 0x87,  /* u8 conn */
    PN_RL_C_BOND_CLEAR  = 0x88,  /* u8：PN_RL_CONN_ANY = 全清；否则留下这条连接的，清别的 */
    PN_RL_C_ADDR_ROTATE = 0x89,  /* 无正文；换随机身份地址，存 NVS，下次广播生效 */
    PN_RL_C_CONN_PROFILE= 0x8A,  /* pn_rl_conn_profile_t */
    PN_RL_C_TIME_SET    = 0x90,  /* pn_rl_time_t */
    PN_RL_C_TIME_GET    = 0x91,  /* 无正文 */
    PN_RL_C_ALARM_SET   = 0x92,  /* pn_rl_alarm_t；at_ms = 0 取消，已经过了就马上报 */
    PN_RL_C_ANCS_ENABLE = 0xA0,  /* u8 */
    PN_RL_C_ANCS_GET    = 0xA1,  /* pn_rl_ancs_get_t */
    PN_RL_C_ANCS_ACT    = 0xA2,  /* pn_rl_ancs_act_t */
    PN_RL_C_SLEEP       = 0xB0,  /* u8 pn_rl_sleep_t */
    PN_RL_C_WAKE_ACK    = 0xB1,  /* 无正文；P4 醒了，C6 放低 GPIO2 并补发积压 */
    PN_RL_C_BATT        = 0xB2,  /* u8 百分比；给标准电量服务 */
    PN_RL_C_STATS_GET   = 0xB3,
    PN_RL_C_DIAG        = 0xB4,  /* pn_rl_diag_req_t */
} pn_rl_type_t;

/* ---------- C6 → P4 ---------- */
typedef struct __attribute__((packed)) {
    uint8_t  proto;          /* PN_RL_VER */
    uint8_t  reset_reason;   /* C6 的 esp_reset_reason() */
    uint8_t  rtc_xtal32k;    /* 1 = 32.768 kHz 起振；0 = 退回内部 RC，时间不准 */
    uint8_t  time_valid;
    int64_t  epoch_ms;
    uint32_t up_ms;
    uint16_t credits;        /* 通知缓冲：每条连接各有这么多格 */
    uint8_t  bonds;
    uint8_t  addr[6];        /* 当前对外的蓝牙地址，按平时的写法，高字节在前 */
    char     fw[24];         /* 以 0 结尾 */
} pn_rl_boot_t;

typedef struct __attribute__((packed)) {
    uint8_t  conn;
    uint8_t  bonded;         /* 这台手机以前配过对 */
    uint16_t mtu;
    uint16_t itvl_x125us;    /* 连接间隔，单位 1.25 ms */
} pn_rl_conn_t;

typedef struct __attribute__((packed)) { uint8_t conn; uint8_t reason; } pn_rl_disc_t;
typedef struct __attribute__((packed)) { uint8_t conn; uint16_t mtu; } pn_rl_mtu_t;

typedef struct __attribute__((packed)) {
    uint8_t  conn;
    uint8_t  ok;             /* 1 = 加密成功 */
    uint8_t  authenticated;  /* 0 = 没比对过数字，P4 要断开它 */
    uint8_t  bonded;
    uint8_t  key_size;
    int16_t  status;         /* NimBLE 原始错误码，只进日志 */
} pn_rl_enc_t;

typedef struct __attribute__((packed)) { uint8_t conn; uint32_t code; } pn_rl_numcmp_t;
typedef struct __attribute__((packed)) { uint8_t conn; uint8_t chan; uint8_t on; } pn_rl_sub_t;
typedef struct __attribute__((packed)) { uint8_t conn; uint8_t chan; /* 后接数据 */ } pn_rl_data_t;
/* n = 这条连接刚空出几格（发出去的和丢掉的都算）；dropped = 其中丢掉的条数。连接断了不用补报，P4 收到 DISC 自己清零 */
typedef struct __attribute__((packed)) { uint8_t conn; uint16_t n; uint16_t dropped; } pn_rl_credit_t;
typedef struct __attribute__((packed)) { uint16_t n; } pn_rl_reject_t;       /* C6 这次启动以来的累计次数 */
/* status 是 NimBLE 的错误码，只进日志。13 = 30 秒没结果（蓝牙协议的上限）：之后要重新连接才能再配，C6 会接着断开它 */
typedef struct __attribute__((packed)) { uint8_t conn; int16_t status; } pn_rl_pair_end_t;

typedef struct __attribute__((packed)) {
    int64_t  epoch_ms;       /* 0 = 没对过时 */
    uint8_t  valid;
    uint8_t  src;            /* 0 没有 1 手机 2 网络 3 晶振走时 */
} pn_rl_time_t;

typedef enum { PN_RL_ANCS_NONE = 0, PN_RL_ANCS_FOUND, PN_RL_ANCS_READY, PN_RL_ANCS_DENIED, PN_RL_ANCS_LOST } pn_rl_ancs_state_t;

typedef struct __attribute__((packed)) {
    uint8_t  event;          /* 0 新增 1 修改 2 移除（Apple ANCS 原值） */
    uint8_t  flags;          /* bit0 静默 bit1 重要 bit2 旧的 bit3 有正动作 bit4 有负动作 */
    uint8_t  category;       /* 1 来电 2 未接 3 语音留言 4 社交 … 12 通话中 */
    uint8_t  count;
    uint32_t uid;
} pn_rl_ancs_notif_t;

typedef struct __attribute__((packed)) {
    uint32_t uid;
    uint8_t  last;           /* 1 = 这条通知的属性到此为止。取不到、断了也会回一条 last = 1 */
    uint8_t  n;              /* 后面有几个属性，可能比要的少，也可能是 0 */
    /* 后接 n 个 {u8 id, u16 len, 数据[len]}；UTF-8，可能被 iPhone 截断 */
} pn_rl_ancs_attr_t;

/* err：0 = 成功；iPhone 回的错误原样给（0xA0–0xA3 见苹果 ANCS 规范）；0xFFFF = 没办成（没就绪、超时、断了） */
typedef struct __attribute__((packed)) { uint32_t uid; uint8_t action; uint16_t err; } pn_rl_ancs_result_t;

typedef struct __attribute__((packed)) {
    uint32_t free_heap, min_heap;
    uint32_t rx_frames, tx_frames, tx_dropped;
    uint32_t wifi_sleep, ble_sleep;   /* 进省电的次数，没有统计就填 0 */
    int8_t   temp_c;
    int8_t   rssi;                    /* 当前连接的信号 */
    uint16_t parked;                  /* P4 睡着时积压的条数 */
} pn_rl_stats_t;

/* ---------- P4 → C6 ---------- */
typedef enum { PN_RL_WAKE_COLD = 0, PN_RL_WAKE_LIGHT, PN_RL_WAKE_DEEP, PN_RL_WAKE_SOFT } pn_rl_wake_t;

typedef struct __attribute__((packed)) {
    uint8_t  proto;
    uint8_t  wake;           /* pn_rl_wake_t */
    char     fw[24];
} pn_rl_hello_t;

typedef enum { PN_RL_ADV_OFF = 0, PN_RL_ADV_PAIR, PN_RL_ADV_FAST, PN_RL_ADV_SLOW } pn_rl_adv_mode_t;

typedef struct __attribute__((packed)) {
    uint8_t  mode;           /* pn_rl_adv_mode_t；FAST 满 30 s 后 C6 自己降到 SLOW */
    uint8_t  flags;          /* 广播里的状态位，见 docs/02-协议.md 1.1 */
    uint8_t  tail[2];        /* 设备尾号 */
    uint16_t seconds;        /* PAIR 模式最长多久；0 = 不限 */
    char     name[12];       /* 以 0 结尾，"PISEN 4E1A" */
} pn_rl_adv_t;

typedef struct __attribute__((packed)) {
    uint8_t  on;
    uint8_t  conn;           /* 只许这条连接配对；PN_RL_CONN_ANY = 谁都行（没绑定时） */
    uint16_t seconds;        /* 到点自己关；0 = 不限 */
} pn_rl_pair_window_t;

typedef struct __attribute__((packed)) { uint8_t conn; uint8_t ok; } pn_rl_numcmp_rsp_t;

typedef enum { PN_RL_PROFILE_IDLE = 0, PN_RL_PROFILE_NORMAL, PN_RL_PROFILE_BULK } pn_rl_profile_t;
typedef struct __attribute__((packed)) { uint8_t conn; uint8_t profile; } pn_rl_conn_profile_t;

typedef struct __attribute__((packed)) { uint8_t id; int64_t at_ms; } pn_rl_alarm_t;  /* id 0–3 */

typedef struct __attribute__((packed)) { uint32_t uid; uint16_t mask; uint16_t max_len; } pn_rl_ancs_get_t; /* mask 第 n 位 = 属性 n */
typedef struct __attribute__((packed)) { uint32_t uid; uint8_t action; } pn_rl_ancs_act_t;                  /* 0 正动作 1 负动作 */

typedef enum { PN_RL_SLEEP_NONE = 0, PN_RL_SLEEP_LIGHT, PN_RL_SLEEP_DEEP } pn_rl_sleep_t;

/* 自检用：让 C6 做一件事，返回测到的数 */
typedef enum {
    PN_RL_DIAG_ECHO = 1,     /* 原样返回，测 SDIO 误码 */
    PN_RL_DIAG_WAKE_PIN,     /* arg = 电平；把 GPIO2 置成这个电平 */
    PN_RL_DIAG_NFC_FD,       /* 返回 GPIO3 电平 */
    PN_RL_DIAG_RTC32K,       /* 返回实测频率，单位 0.01 Hz。偏差超过 0.05% 和没起振一样，回 ok = 0 */
    PN_RL_DIAG_TEMP,         /* 返回片内温度，单位 0.1 ℃ */
    PN_RL_DIAG_BLE_SCAN,     /* arg = 秒数；返回扫到的设备数，val2 = 最强信号 */
    PN_RL_DIAG_BOOT_PIN,     /* 返回 GPIO9 电平 */
} pn_rl_diag_t;

typedef struct __attribute__((packed)) { uint8_t what; int32_t arg; /* ECHO 后接数据 */ } pn_rl_diag_req_t;
typedef struct __attribute__((packed)) { uint8_t what; uint8_t ok; int32_t val; int32_t val2; /* ECHO 后接数据 */ } pn_rl_diag_rsp_t;

/* ---------- 编解码（firmware/common/src/pn_rl.c） ---------- */

/* 把头和正文拼进 out，返回总长；放不下或参数不对返回 0。body2 可为空，用于「定长头 + 变长数据」。 */
size_t pn_rl_pack(uint8_t *out, size_t cap, uint8_t type, uint16_t seq, uint16_t re,
                  const void *body, size_t body_len, const void *body2, size_t body2_len);

/* 校验一条收到的消息：版本、长度、该类型的最短正文。通过后 *body 指向正文。 */
bool pn_rl_parse(const uint8_t *buf, size_t len, pn_rl_hdr_t *hdr, const uint8_t **body);

/* 该类型正文的最短长度；不认识的类型返回 -1。 */
int pn_rl_min_len(uint8_t type);
const char *pn_rl_name(uint8_t type);

#ifdef __cplusplus
}
#endif
