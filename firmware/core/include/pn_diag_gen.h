/*
 * pn_diag_gen.h —— 自检项总表、埋点编号。
 * 由 protocol/gen_diag.py 从 selftest.json、events.json 生成，不要手改。说明见 docs/05-自检与埋点.md。
 */
#pragma once
#include "pn_types.h"
#include "pn_proto_gen.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== 自检 ==================== */
typedef pne_diag_st_t    pn_diag_st_t;       /* PNE_DIAG_ST_xxx */
typedef pne_diag_suite_t pn_diag_suite_t;    /* PNE_DIAG_SUITE_xxx */

/* 谁来判。P4、C6 测的也可能要人配合（按一下键、贴一下手机）：那时 ask 不为空，把话显示出来，但结果由机器定。
 * 只有 HUMAN 才等人回答「看到了 / 没看到」。 */
typedef enum { PN_DIAG_BY_P4 = 0, PN_DIAG_BY_C6, PN_DIAG_BY_HUMAN } pn_diag_by_t;
/* 上下限从哪来。TBD = 待样机定：现在的数是先用着的，没过不等于坏了。 */
typedef enum { PN_DIAG_SPEC = 0, PN_DIAG_CALC, PN_DIAG_TBD } pn_diag_basis_t;

/* 下标。顺序就是执行顺序：依赖的项一定排在前面。 */
typedef enum {
    PN_D_CHIP_REV = 0,
    PN_D_CHIP_STRAP,
    PN_D_CHIP_CRASH,
    PN_D_CHIP_BROWNOUT,
    PN_D_CHIP_TEMP,
    PN_D_MEM_SIZE,
    PN_D_MEM_RW,
    PN_D_MEM_HEAP,
    PN_D_CHIP_UART,
    PN_D_FLASH_ID,
    PN_D_FLASH_QE,
    PN_D_FLASH_RW,
    PN_D_FW_PARTS,
    PN_D_FW_ASSETS,
    PN_D_FW_TRIAL,
    PN_D_NVS_OPEN,
    PN_D_DATA_MOUNT,
    PN_D_DATA_RW,
    PN_D_FAC_ID,
    PN_D_PWR_VBAT,
    PN_D_PWR_EXT,
    PN_D_PWR_BATT_IN,
    PN_D_KEY_STUCK,
    PN_D_SD_MOUNT,
    PN_D_SD_RW,
    PN_D_SD_SPEED_W,
    PN_D_SD_SPEED_R,
    PN_D_SD_SYNC,
    PN_D_SD_FS,
    PN_D_SD_FREE,
    PN_D_SD_OFF,
    PN_D_SD_CYCLE,
    PN_D_C6_BOOT,
    PN_D_C6_FW,
    PN_D_C6_CRASH,
    PN_D_C6_SDIO_ECHO,
    PN_D_C6_SDIO_FAST,
    PN_D_C6_WAKE_P4,
    PN_D_C6_WAKE_C6,
    PN_D_C6_HEAP,
    PN_D_C6_DROP,
    PN_D_CLK_SRC,
    PN_D_CLK_FREQ,
    PN_D_C6_TEMP,
    PN_D_NFC_TAG,
    PN_D_NFC_FORMAT,
    PN_D_NFC_RW,
    PN_D_NFC_FIELD,
    PN_D_NFC_PHONE,
    PN_D_MIC_ALIVE,
    PN_D_MIC_PAIR12,
    PN_D_MIC_PAIR34,
    PN_D_MIC_CH1_NOISE,
    PN_D_MIC_CH2_NOISE,
    PN_D_MIC_CH3_NOISE,
    PN_D_MIC_CH4_NOISE,
    PN_D_MIC_BALANCE,
    PN_D_MIC_MAP,
    PN_D_MIC_SENS,
    PN_D_MIC_DROP,
    PN_D_SPK_LOOP,
    PN_D_SPK_HEAR,
    PN_D_SPK_LINEAR,
    PN_D_SPK_SLOT,
    PN_D_SPK_THD,
    PN_D_SPK_DELAY,
    PN_D_MOTOR_RUN,
    PN_D_MOTOR_FEEL,
    PN_D_LED_LEFT,
    PN_D_LED_RIGHT,
    PN_D_LED_REC,
    PN_D_KEY_LEFT,
    PN_D_KEY_RIGHT,
    PN_D_KEY_AI,
    PN_D_KEY_AI_BOOT,
    PN_D_TP_ID,
    PN_D_DISP_DSI,
    PN_D_DISP_BARS,
    PN_D_DISP_RED,
    PN_D_DISP_GREEN,
    PN_D_DISP_BLUE,
    PN_D_DISP_WHITE,
    PN_D_DISP_BLACK,
    PN_D_DISP_GRADIENT,
    PN_D_DISP_DIM,
    PN_D_TP_GRID,
    PN_D_TP_RAW,
    PN_D_DISP_ELVDD,
    PN_D_DISP_ELVSS,
    PN_D_DISP_AVDD,
    PN_D_RF_BLE,
    PN_D_RF_BLE_TX,
    PN_D_RF_WIFI,
    PN_D_USB_ENUM,
    PN_D_USB_ECHO,
    PN_D_PWR_CHG_USB,
    PN_D_PWR_CHG_CONTACT,
    PN_D_PWR_ADC,
    PN_D_RAIL_3V25,
    PN_D_RAIL_EN,
    PN_D_RAIL_1V1,
    PN_D_RAIL_1V8,
    PN_D_CONN_BOUND,
    PN_D_CONN_PHONE,
    PN_D_CONN_SESSION,
    PN_D_CONN_TIME,
    PN_D_CONN_RTT,
    PN_D_CONN_RSSI,
    PN_D_CONN_TPUT,
    PN_D_CONN_ANCS,
    PN_D_CONN_WIFI_CFG,
    PN_D_CONN_WIFI,
    PN_D_CONN_GW,
    PN_D_CONN_LAN,
    PN_D_CLK_DRIFT,
    PN_D_PWR_CHARGE,
    PN_D_AGE_MIX,
    PN_D_AGE_TEMP,
    PN_D_AGE_LEAK,
    PN_D_DISP_CYCLE,
    PN_D_AGE_REBOOT,
    PN_D_C6_RESET,
    PN_D_C6_DL,
    PN_D_PWR_RESTART,
    PN_D_PWR_KILL,
    PN_DIAG_N
} pn_diag_idx_t;

typedef struct {
    const char *id;              /* 和 pn_diag_port_t.run、diag_item.id 用的是同一个名字 */
    const char *name;
    const char *unit;            /* "" = 没有单位 */
    const char *why;             /* 没过时大概率是什么。放得进 diag_item.why */
    const char *ask;             /* 要人配合时显示的话，放得进 diag_item.ask；NULL = 不用人 */
    float       lo, hi;          /* 没有这一头就是 ∓INFINITY；发给手机前用 isfinite 判断要不要带 */
    uint32_t    ms;              /* 预计耗时，给进度条用 */
    uint16_t    suites;          /* 1u << PNE_DIAG_SUITE_xxx */
    uint8_t     needs[4], n_needs;   /* 依赖谁，PN_DIAG 的下标 */
    uint8_t     group;           /* PN_DIAG_GROUPS 的下标 */
    uint8_t     by, basis;       /* pn_diag_by_t、pn_diag_basis_t */
    uint8_t     layer;           /* pn_layer_t：没过算谁的 */
    uint8_t     ask_kind;        /* pn_diag_ask_t（pn_model.h） */
} pn_diag_def_t;

extern const pn_diag_def_t PN_DIAG[PN_DIAG_N];
#define PN_DIAG_GROUP_N 15
extern const char *const PN_DIAG_GROUPS[PN_DIAG_GROUP_N];    /* 分组的中文名 */
extern const char *const PN_LAYER_NAMES[PNE_LAYER__N];       /* 归因层的中文名：「硬件」「手机」… */

int pn_diag_find(const char *id);                            /* 没有返回 -1 */

/* 一整套有哪些项，按执行顺序写进 out，返回个数。依赖的项一定也在里面。out 至少 PN_MAX_DIAG 格。 */
int pn_diag_suite(pn_diag_suite_t suite, uint8_t *out, int cap);
/* 点名跑几项：把它们依赖的项一起补上，按执行顺序写进 out。不认识的名字跳过。 */
int pn_diag_pick(char (*ids)[33], int n_ids, uint8_t *out, int cap);

/* 按上下限复核。平台说没装、跳过、坏了，照平台的；平台说过了或没表态，再看读数。
 * 读数不是数（NaN）算没过。by = HUMAN 的项回 PNE_DIAG_ST_HUMAN，等人回答；它的上下限是给拿表量的人看的。 */
pn_diag_st_t pn_diag_judge(int i, pn_diag_st_t st, float val);
/* 依赖里第一个没过的（坏了、没装、被跳过），返回它的下标；-1 = 可以测。st[] 是这一轮每一项的结果。 */
int pn_diag_blocked_by(int i, const uint8_t st[PN_DIAG_N]);

/* ==================== 埋点 ==================== */
/* pn_trace(c, PN_T_xxx, ok, a, b)。a、b 填什么写在每一行后面；ok = false 时，写着「失败 a=」的换成填原因码，没写的照旧。 */
typedef enum {
    PN_T_BOOT_START = 0,   /* 通电，程序开始跑；a=开机原因：0 按键 1 深睡醒来 2 软件重启 3 死机 4 看门狗 5 掉电 6 升级后；b=第几次开机 */
    PN_T_BOOT_HOLD,   /* 按够了时间；a=从通电算起多少毫秒 */
    PN_T_BOOT_CFG,   /* 读出设置；失败 a=PN_E_xxx */
    PN_T_BOOT_FS,   /* 待办日程小盘挂上；失败 a=PN_E_xxx */
    PN_T_BOOT_C6,   /* 无线芯片报到；a=从通电算起多少毫秒；b=复位了几次；失败 a=PN_E_xxx */
    PN_T_BOOT_UI,   /* 界面起来；a=有没有屏：1 有 0 没有 */
    PN_T_BOOT_CHECK,   /* 开机快检跑完；a=没过的项数；b=用了多少毫秒 */
    PN_T_BOOT_READY,   /* 可以用了；a=从通电算起多少毫秒；b=片内内存还剩多少 KB */
    PN_T_BIND_NUM,   /* 屏上显示配对码 */
    PN_T_BIND_VERIFY,   /* 背夹验过许可；失败 a=PN_TW_BIND_xxx */
    PN_T_SESS_OUTBOX,   /* 背夹攒的都发完；a=补发了几条 */
    PN_T_RELINK_ADV,   /* 背夹开始等手机；a=断开原因（HCI 码） */
    PN_T_PTT_DOWN,   /* 按下 AI 键；a=手机连着没有：1 连着 0 没连 */
    PN_T_PTT_MIC,   /* 麦开了；失败 a=PN_E_xxx */
    PN_T_PTT_SHORT,   /* 说得太短；a=按了多少毫秒 */
    PN_T_PTT_SAVE,   /* 没连手机，先记下；a=现在存着几条；失败 a=PN_E_xxx */
    PN_T_PTT_BEGIN,   /* 开始往手机送；失败 a=PN_E_xxx */
    PN_T_PTT_END,   /* 松手，送完了；a=说了多少毫秒；b=丢了几包 */
    PN_T_PTT_SHOW,   /* 屏上显示结果；a=从松手算起多少毫秒 */
    PN_T_SAY_PLAY,   /* 喇叭响了；a=收到第一包后多少毫秒出声；失败 a=PN_E_xxx */
    PN_T_SAY_DONE,   /* 放完了；a=放了多少毫秒；b=中间断了几次；失败 a=PN_E_xxx */
    PN_T_CARD_RECV,   /* 背夹存下；a=现在排着几张；失败 a=PN_E_xxx */
    PN_T_CARD_SHOW,   /* 弹出来提醒；a=怎么提醒的：0 只更新主页 1 亮屏 2 弹出；b=因为安静晚了多少秒 */
    PN_T_JOIN_DO,   /* 按了「入会」 */
    PN_T_JOIN_SHOW,   /* 背夹显示已打开 */
    PN_T_PRICE_SHOW,   /* 屏上显示 */
    PN_T_REC_START,   /* 开始录；a=怎么开始的：1 左键 2 屏上 3 手机；失败 a=PN_E_xxx */
    PN_T_REC_MIC,   /* 开麦；a=几路有声音；失败 a=PN_E_xxx */
    PN_T_REC_ENC,   /* 编码出第一包；失败 a=PN_E_xxx */
    PN_T_REC_DISK,   /* 第一次落盘；a=写和同步用了多少毫秒；失败 a=PN_E_xxx */
    PN_T_REC_SEAL,   /* 封好一段；a=第几段；b=多少字节；失败 a=PN_E_xxx */
    PN_T_REC_CANCEL,   /* 不要了 */
    PN_T_REC_STOP,   /* 停下并存好；a=一共多少秒；b=一共几段；失败 a=PN_E_xxx */
    PN_T_TODO_EDIT,   /* 改了一条；a=改了什么：1 完成 2 推迟 3 新建 4 删除 5 改时间 */
    PN_T_TODO_SAVE,   /* 背夹存下；失败 a=PN_E_xxx */
    PN_T_CAL_STORE,   /* 背夹存好、排好提醒；a=几条；b=离下一次提醒多少秒；失败 a=PN_E_xxx */
    PN_T_XFER_START,   /* 背夹打开文件；a=传输编号；b=多少 KB；失败 a=PN_E_xxx */
    PN_T_RING_IN,   /* 知道有来电；a=从哪来：1 iPhone 通知 2 手机 App 3 模拟 */
    PN_T_RING_SHOW,   /* 来电屏出来；a=从知道算起多少毫秒 */
    PN_T_RING_NAME,   /* 来电人补上；失败 a=PN_E_xxx */
    PN_T_RING_BUZZ,   /* 振动；失败 a=PN_E_xxx */
    PN_T_RING_KEY,   /* 你按了键；a=1 接听 2 拒接 3 转给 AI 4 静音 */
    PN_T_RING_ACT,   /* 手机照办了；失败 a=PN_E_xxx */
    PN_T_RING_END,   /* 来电结束；a=1 接了 2 拒了 3 对方挂了 4 转给 AI 5 没等到结果；b=响了多少秒 */
    PN_T_CALL_RING,   /* 背夹响了 */
    PN_T_CALL_TAKE,   /* 转给 AI 或自己接；a=1 你点了转给 AI 2 倒计时到了 3 你自己接 */
    PN_T_CALL_PLAY,   /* 喇叭放出来；失败 a=PN_E_xxx */
    PN_T_CALL_SHOW,   /* 小结到背夹 */
    PN_T_BADGE_OPEN,   /* 打开名片；a=第几张 */
    PN_T_BADGE_TAG,   /* 名片写进标签；a=多少字节；失败 a=PN_E_xxx */
    PN_T_BADGE_NEAR,   /* 有手机靠近；a=第几次 */
    PN_T_BADGE_CLOSE,   /* 收起名片；a=亮了多少秒；b=碰了几次 */
    PN_T_WIFI_SAVE,   /* 背夹存下；a=存了几个；失败 a=PN_E_xxx */
    PN_T_WIFI_JOIN,   /* 连上路由器；a=信号 dBm；b=频道；失败 a=PN_TW_WIFI_xxx */
    PN_T_WIFI_IP,   /* 路由器给了地址；失败 a=PN_TW_WIFI_xxx */
    PN_T_LAN_LISTEN,   /* 背夹准备好；失败 a=PN_E_xxx */
    PN_T_LAN_AUTH,   /* 认出是绑定的手机；失败 a=PN_E_xxx */
    PN_T_LAN_CLOSE,   /* 关掉了；a=1 传完 2 没人用 3 断了 4 蓝牙断开满 30 秒；b=一共多少 KB */
    PN_T_OTA_BEGIN,   /* 背夹同意升级；a=哪一块：0 主控 1 无线芯片 2 字库；失败 a=PN_E_xxx */
    PN_T_OTA_DATA,   /* 背夹收齐；a=哪一块；b=多少秒；失败 a=PN_E_xxx */
    PN_T_OTA_VERIFY,   /* 验过没问题；a=哪一块；失败 a=PN_E_xxx */
    PN_T_OTA_APPLY,   /* 装好，重启；a=从哪个版本，数字写成 主×10000 + 次×100 + 修；失败 a=PN_E_xxx */
    PN_T_OTA_TRIAL,   /* 新版本跑起来；a=没过的快检项数；b=新版本，写法同上一步；失败 a=PN_E_xxx */
    PN_T_OFF_ASK,   /* 要关机；a=谁要关：1 两键 2 屏上 3 手机 4 电量低 5 太热 */
    PN_T_OFF_NO,   /* 没关 */
    PN_T_OFF_YES,   /* 确认关机 */
    PN_T_OFF_SAVE,   /* 都存好了；a=等了多少毫秒；b=有几个模块没等到；失败 a=PN_E_xxx */
    PN_T_OFF_CUT,   /* 断电；a=从确认算起多少毫秒 */
    PN_T_SLEEP_ASK,   /* 打算睡；a=睡多深：1 轻睡 2 深睡；b=最多睡多少秒 */
    PN_T_SLEEP_HOLD,   /* 有人不让睡；a=谁拦着（睡眠许可的位） */
    PN_T_SLEEP_IN,   /* 睡着了；失败 a=PN_E_xxx */
    PN_T_SLEEP_WAKE,   /* 醒了；a=谁叫醒的：1 按键 2 无线芯片 3 定时 4 触摸 5 接上电源；b=睡了多少秒 */
    PN_T_SLEEP_C6,   /* 和无线芯片说上话；a=多少毫秒；失败 a=PN_E_xxx */
    PN_T_SLEEP_READY,   /* 能用了；a=从醒来算起多少毫秒 */
    PN_T_UNBIND_WIPE,   /* 背夹开始清；失败 a=PN_E_xxx */
    PN_T_RESET_HOLD,   /* 确认清空；a=为什么：1 解绑 2 恢复出厂 */
    PN_T_RESET_TELL,   /* 告诉手机；失败 a=PN_E_xxx */
    PN_T_RESET_STOP,   /* 录音和传输都停了；a=有几个模块没等到；失败 a=PN_E_xxx */
    PN_T_RESET_WIPE,   /* 数据清完；a=删了多少个文件；b=断电续清过几次；失败 a=PN_E_xxx */
    PN_T_RESET_RADIO,   /* 换了新的蓝牙身份；失败 a=PN_E_xxx */
    PN_T_RESET_DONE,   /* 回到配对页；a=一共多少秒 */
    PN_T_LINK_BAD_FRAME,   /* 收到坏数据；a=哪个通道；b=这次连接累计几次 */
    PN_T_LINK_AUTH_FAIL,   /* 认人连续 3 次不对；a=哪条线路 */
    PN_T_LINK_REJECT,   /* 拦下陌生手机；a=累计几次 */
    PN_T_ALARM_FIRE,   /* 到点提醒响了；a=晚了多少毫秒；b=1 日程 2 待办 */
    PN_T_TIME_SET,   /* 对了一次时；a=改了多少毫秒；b=离上次多少秒 */
    PN_T_TIME_LOST,   /* 时间丢了；a=为什么：1 断过电 2 无线芯片重启 */
    PN_T_SYS_PANIC,   /* 上次死机了；a=复位原因：3 死机 4 看门狗；b=转储多少 KB */
    PN_T_SYS_BROWNOUT,   /* 上次掉电了；a=掉电前的电池电压 mV；b=当时开着什么（位：1 屏 2 喇叭 4 Wi-Fi 8 马达） */
    PN_T_SYS_LOWBATT,   /* 没电关机；a=电池电压 mV */
    PN_T_SYS_HOT,   /* 太热降档；a=温度，0.1 ℃；b=停了什么：1 降亮度 2 停 Wi-Fi 3 停录音 */
    PN_T_MEM_LOW,   /* 内存快没了；a=片内还剩多少 KB；b=最大连续块 KB */
    PN_T_C6_LOST,   /* 无线芯片没反应；a=第几次；b=多少毫秒没回 */
    PN_T_STORE_MOUNT,   /* 录音盘挂上；a=上电到能用多少毫秒；b=挂载多少毫秒；失败 a=PN_E_xxx */
    PN_T_STORE_ERR,   /* 录音盘读写出错；b=哪一步：1 打开 2 读 3 写 4 同步 5 改名 6 删除；失败 a=PN_E_xxx */
    PN_T_STORE_SYNC,   /* 存盘快慢；a=最慢的 1% 多少毫秒；b=最慢一次多少毫秒 */
    PN_T_STORE_REMOUNT,   /* 录音盘重新挂；a=第几次；失败 a=PN_E_xxx */
    PN_T_STORE_RECOVER,   /* 抢救了一场录音；a=保住多少秒；b=丢了多少毫秒；失败 a=PN_E_xxx */
    PN_T_STORE_CLEAN,   /* 自动清理；a=清了多少 MB；b=还剩多少 MB */
    PN_T_STORE_FULL,   /* 录音盘满了；a=还剩多少 MB */
    PN_T_STORE_USB,   /* 当 U 盘用；a=1 接上电脑 0 收回来；b=用了多少秒 */
    PN_T_AUDIO_UNDERRUN,   /* 放音断了；a=断了几次；b=一共多少毫秒 */
    PN_T_AUDIO_DROP,   /* 收音丢了一点；a=丢了几帧；b=这一场多少秒 */
    PN_T_OFF_STUCK,   /* 断不了电；a=拉高 GPIO8 后还跑了多少毫秒 */
    PN_T__N
} pn_trace_id_t;

typedef struct { const char *name; uint8_t layer; } pn_trace_def_t;   /* name = evt.n；layer = 失败时默认算谁的 */
extern const pn_trace_def_t PN_TRACES[PN_T__N];
int pn_trace_find(const char *name);                         /* 没有返回 -1 */

/* 原因码。标着 pn 的埋点直接填 PN_E_xxx，其余用下面的。 */
typedef enum {   /* 绑定和解绑。1–9 对应 docs/02 §5.4 的错误码，10、11 是手机自己判的 */
    PN_TW_BIND_TOKEN_EXPIRED = 1,   /* 令牌超过 300 秒 */
    PN_TW_BIND_TOKEN_REPLAY = 2,   /* 挑战数对不上或用过了 */
    PN_TW_BIND_SIG_BAD = 3,   /* 签名验不过：签发方的钥匙和背夹里的公钥不是一对 */
    PN_TW_BIND_BUSY_BOUND = 4,   /* 已经绑着别的手机 */
    PN_TW_BIND_LOW_BATT = 5,   /* 电量不到 10% 又没接电源 */
    PN_TW_BIND_NOT_BOUND = 6,   /* 背夹上没有绑定 */
    PN_TW_BIND_STORE_FAIL = 7,   /* 背夹存不下绑定信息，查 nvs.open、flash.rw */
    PN_TW_BIND_USER_NO = 8,   /* 有一边点了不同意 */
    PN_TW_BIND_PAIR_TIMEOUT = 9,   /* 30 秒没确认 */
    PN_TW_BIND_NO_REPLY = 10,   /* 背夹没应答 */
    PN_TW_BIND_LINK_LOST = 11,   /* 中途断开 */
} pn_tw_bind_t;
typedef enum {   /* 背夹连 Wi-Fi 的错 */
    PN_TW_WIFI_PSK = 1,   /* 密码不对 */
    PN_TW_WIFI_NOFOUND = 2,   /* 扫不到。无线芯片只支持 2.4 GHz */
    PN_TW_WIFI_NO_IP = 3,   /* 连上了但没分到 IP */
    PN_TW_WIFI_LOST = 4,   /* 用着用着断了 */
    PN_TW_WIFI_C6 = 5,   /* 无线芯片没回应，对照 c6.lost */
} pn_tw_wifi_t;

#ifdef __cplusplus
}
#endif
