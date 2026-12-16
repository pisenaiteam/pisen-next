/* 由 protocol/gen.py 从 protocol/protocol.json 生成，不要手改。 */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PN_PROTO_VERSION 1

#define PN_LIM_CTL_MAX 8192
#define PN_LIM_ID_MAX 32
#define PN_LIM_TITLE_MAX 120
#define PN_LIM_BODY_MAX 360
#define PN_LIM_LINE_MAX 240
#define PN_LIM_EVENTS_MAX 96
#define PN_LIM_TODOS_MAX 300
#define PN_LIM_CARDS_MAX 24
#define PN_LIM_TALK_MAX 30
#define PN_LIM_CHIPS_MAX 4
#define PN_LIM_ACTS_MAX 3
#define PN_LIM_FLIGHTS_MAX 3
#define PN_LIM_REC_MAX 500
#define PN_LIM_REC_SEG_MS 60000
#define PN_LIM_REC_LIMIT_MS 14400000
#define PN_LIM_VOICE_MAX_MS 60000
#define PN_LIM_OPUS_FRAME_MS 60
#define PN_LIM_XFER_WINDOW 65536
#define PN_LIM_RSP_TIMEOUT_MS 3000
#define PN_LIM_RSP_RETRY 2
#define PN_LIM_DEDUPE_RING 32
#define PN_LIM_BIND_TOKEN_TTL_S 300
#define PN_LIM_PAIR_WINDOW_S 180
#define PN_LIM_SWAP_WINDOW_S 60
#define PN_LIM_WIFI_MAX 5
#define PN_LIM_CALL_LINES_MAX 60

/* ---------- 枚举。前缀一律 PNE_，避免和手写的 PN_ 撞名 ---------- */
typedef enum { PNE_PLATFORM_OTHER = 0, PNE_PLATFORM_IOS, PNE_PLATFORM_ANDROID, PNE_PLATFORM_MACOS, PNE_PLATFORM_CLOUD, PNE_PLATFORM_FACTORY, PNE_PLATFORM__N } pne_platform_t;
typedef enum { PNE_EVENT_KIND_OTHER = 0, PNE_EVENT_KIND_ONLINE, PNE_EVENT_KIND_PLACE, PNE_EVENT_KIND_TRAVEL, PNE_EVENT_KIND__N } pne_event_kind_t;
typedef enum { PNE_RESP_NONE = 0, PNE_RESP_ACCEPTED, PNE_RESP_DECLINED, PNE_RESP_TENTATIVE, PNE_RESP__N } pne_resp_t;
typedef enum { PNE_TODO_STATE_OPEN = 0, PNE_TODO_STATE_DONE, PNE_TODO_STATE_DISMISSED, PNE_TODO_STATE_DELETED, PNE_TODO_STATE__N } pne_todo_state_t;
typedef enum { PNE_REPEAT_NONE = 0, PNE_REPEAT_DAILY, PNE_REPEAT_WORKDAY, PNE_REPEAT_WEEKLY, PNE_REPEAT_MONTHLY, PNE_REPEAT__N } pne_repeat_t;
typedef enum { PNE_SRC_TYPE_MANUAL = 0, PNE_SRC_TYPE_CALENDAR, PNE_SRC_TYPE_MINUTES, PNE_SRC_TYPE_VOICE, PNE_SRC_TYPE_CALL, PNE_SRC_TYPE_DINGTALK, PNE_SRC_TYPE_REMINDER, PNE_SRC_TYPE_MESSAGE, PNE_SRC_TYPE__N } pne_src_type_t;
typedef enum { PNE_ACTION_TYPE_NONE = 0, PNE_ACTION_TYPE_JOIN, PNE_ACTION_TYPE_RECORD, PNE_ACTION_TYPE_RIDE, PNE_ACTION_TYPE_NAVIGATE, PNE_ACTION_TYPE_CALLBACK, PNE_ACTION_TYPE_PRICE, PNE_ACTION_TYPE_OPEN_PHONE, PNE_ACTION_TYPE_BADGE, PNE_ACTION_TYPE_OPEN_REC, PNE_ACTION_TYPE_OPEN_TODO, PNE_ACTION_TYPE_TODO_DONE, PNE_ACTION_TYPE_TODO_LATER, PNE_ACTION_TYPE_WIFI, PNE_ACTION_TYPE_OTA, PNE_ACTION_TYPE__N } pne_action_type_t;
typedef enum { PNE_CARD_KIND_INFO = 0, PNE_CARD_KIND_JOIN, PNE_CARD_KIND_RIDE, PNE_CARD_KIND_PRICE, PNE_CARD_KIND_TODO, PNE_CARD_KIND_CALL, PNE_CARD_KIND_RESUME, PNE_CARD_KIND_OTA, PNE_CARD_KIND_STORAGE, PNE_CARD_KIND__N } pne_card_kind_t;
typedef enum { PNE_CARD_STATE_PENDING = 0, PNE_CARD_STATE_SHOWN, PNE_CARD_STATE_DONE, PNE_CARD_STATE_SKIPPED, PNE_CARD_STATE_EXPIRED, PNE_CARD_STATE_WITHDRAWN, PNE_CARD_STATE__N } pne_card_state_t;
typedef enum { PNE_CARD_KEY_LATER = 0, PNE_CARD_KEY_YES, PNE_CARD_KEY_NO, PNE_CARD_KEY_EXPIRE, PNE_CARD_KEY_CHIP, PNE_CARD_KEY__N } pne_card_key_t;
typedef enum { PNE_VIA_KEY = 0, PNE_VIA_TOUCH, PNE_VIA_VOICE, PNE_VIA_AUTO, PNE_VIA__N } pne_via_t;
typedef enum { PNE_ACT_ST_ACCEPTED = 0, PNE_ACT_ST_RUNNING, PNE_ACT_ST_HANDED_OFF, PNE_ACT_ST_SUBMITTED, PNE_ACT_ST_SUCCESS, PNE_ACT_ST_UNKNOWN, PNE_ACT_ST_FAILED, PNE_ACT_ST_NEED_PHONE, PNE_ACT_ST_NEED_CONFIRM, PNE_ACT_ST__N } pne_act_st_t;
typedef enum { PNE_RUN_NONE = 0, PNE_RUN_DING_JOIN, PNE_RUN_DING_ACCEPT, PNE_RUN_DING_DECLINE, PNE_RUN_RIDE_ESTIMATE, PNE_RUN_RIDE_ORDER, PNE_RUN_RIDE_CANCEL, PNE_RUN_RIDE_OPEN, PNE_RUN_RIDE_CHECK, PNE_RUN_PRICE_QUERY, PNE_RUN_PRICE_PICK, PNE_RUN_NAV, PNE_RUN_CALLBACK, PNE_RUN_OPEN_PHONE, PNE_RUN_RESUME_DO, PNE_RUN_RESUME_DROP, PNE_RUN_REC_RETRY, PNE_RUN__N } pne_run_t;
typedef enum { PNE_RIDE_ST_NONE = 0, PNE_RIDE_ST_ESTIMATE, PNE_RIDE_ST_EXPIRED, PNE_RIDE_ST_SUBMIT, PNE_RIDE_ST_MATCH, PNE_RIDE_ST_CALLED, PNE_RIDE_ST_ARRIVED, PNE_RIDE_ST_TRIP, PNE_RIDE_ST_PAY, PNE_RIDE_ST_CANCELLED, PNE_RIDE_ST_UNKNOWN, PNE_RIDE_ST_PHONE, PNE_RIDE_ST__N } pne_ride_st_t;
typedef enum { PNE_PRICE_ST_NONE = 0, PNE_PRICE_ST_QUERYING, PNE_PRICE_ST_READY, PNE_PRICE_ST_PARTIAL, PNE_PRICE_ST_EMPTY, PNE_PRICE_ST_HANDED, PNE_PRICE_ST_EXPIRED, PNE_PRICE_ST__N } pne_price_st_t;
typedef enum { PNE_TALK_WHO_AI = 0, PNE_TALK_WHO_ME, PNE_TALK_WHO_SYS, PNE_TALK_WHO__N } pne_talk_who_t;
typedef enum { PNE_AI_PHASE_THINKING = 0, PNE_AI_PHASE_PARTIAL, PNE_AI_PHASE_RESULT, PNE_AI_PHASE_FAIL, PNE_AI_PHASE_NEED_CONFIRM, PNE_AI_PHASE__N } pne_ai_phase_t;
typedef enum { PNE_VOICE_KIND_ASK = 0, PNE_VOICE_KIND_NOTE, PNE_VOICE_KIND_EDIT, PNE_VOICE_KIND_MEMO, PNE_VOICE_KIND_LISTEN, PNE_VOICE_KIND_CALL_NOTE, PNE_VOICE_KIND_CAPTION, PNE_VOICE_KIND__N } pne_voice_kind_t;
typedef enum { PNE_POKE_WHY_CAL_REFRESH = 0, PNE_POKE_WHY_RIDE_POLL, PNE_POKE_WHY_MEETING_CHECK, PNE_POKE_WHY_UPLOAD, PNE_POKE_WHY_TIME, PNE_POKE_WHY_CARD, PNE_POKE_WHY__N } pne_poke_why_t;
typedef enum { PNE_REC_KIND_MEETING = 0, PNE_REC_KIND_MEMO, PNE_REC_KIND_CHAT, PNE_REC_KIND_CALL, PNE_REC_KIND__N } pne_rec_kind_t;
typedef enum { PNE_REC_STATE_RECORDING = 0, PNE_REC_STATE_SAVED, PNE_REC_STATE_UPLOADING, PNE_REC_STATE_TRANSCRIBING, PNE_REC_STATE_SUMMARIZING, PNE_REC_STATE_READY, PNE_REC_STATE_FAILED, PNE_REC_STATE_TRASHED, PNE_REC_STATE_DELETED, PNE_REC_STATE__N } pne_rec_state_t;
typedef enum { PNE_REC_END_USER = 0, PNE_REC_END_STORAGE_FULL, PNE_REC_END_LOW_BATT, PNE_REC_END_THERMAL, PNE_REC_END_LIMIT, PNE_REC_END_POWER_LOSS, PNE_REC_END_POWER_OFF, PNE_REC_END_UNBIND, PNE_REC_END_ERROR, PNE_REC_END__N } pne_rec_end_t;
typedef enum { PNE_REC_DO_START = 0, PNE_REC_DO_STOP, PNE_REC_DO_MARK, PNE_REC_DO_CANCEL, PNE_REC_DO__N } pne_rec_do_t;
typedef enum { PNE_MARK_KIND_MARK = 0, PNE_MARK_KIND_NOTE, PNE_MARK_KIND_GAP, PNE_MARK_KIND_PAUSE, PNE_MARK_KIND_RESUME, PNE_MARK_KIND_CALL, PNE_MARK_KIND__N } pne_mark_kind_t;
typedef enum { PNE_AUDIO_WHERE_CLIP = 0, PNE_AUDIO_WHERE_BOTH, PNE_AUDIO_WHERE_PHONE, PNE_AUDIO_WHERE_NONE, PNE_AUDIO_WHERE__N } pne_audio_where_t;
typedef enum { PNE_FS_KIND_REC = 0, PNE_FS_KIND_MEMO, PNE_FS_KIND_CALL, PNE_FS_KIND_EXPORT, PNE_FS_KIND_LOG, PNE_FS_KIND_TRASH, PNE_FS_KIND__N } pne_fs_kind_t;
typedef enum { PNE_FS_STATE_OK = 0, PNE_FS_STATE_OFF, PNE_FS_STATE_BUSY, PNE_FS_STATE_USB, PNE_FS_STATE_FAULT, PNE_FS_STATE_NONE, PNE_FS_STATE__N } pne_fs_state_t;
typedef enum { PNE_XFER_SRC_REC = 0, PNE_XFER_SRC_MEMO, PNE_XFER_SRC_CALL, PNE_XFER_SRC_EXPORT, PNE_XFER_SRC_LOG, PNE_XFER_SRC_TRASH, PNE_XFER_SRC_CRASH, PNE_XFER_SRC__N } pne_xfer_src_t;
typedef enum { PNE_OTA_TARGET_P4 = 0, PNE_OTA_TARGET_C6, PNE_OTA_TARGET_RES, PNE_OTA_TARGET__N } pne_ota_target_t;
typedef enum { PNE_OTA_ST_IDLE = 0, PNE_OTA_ST_RECEIVING, PNE_OTA_ST_VERIFYING, PNE_OTA_ST_READY, PNE_OTA_ST_APPLYING, PNE_OTA_ST_TRIAL, PNE_OTA_ST_DONE, PNE_OTA_ST_FAILED, PNE_OTA_ST__N } pne_ota_st_t;
typedef enum { PNE_WIFI_ST_OFF = 0, PNE_WIFI_ST_IDLE, PNE_WIFI_ST_CONNECTING, PNE_WIFI_ST_UP, PNE_WIFI_ST_FAILED, PNE_WIFI_ST__N } pne_wifi_st_t;
typedef enum { PNE_CALL_BACKEND_NONE = 0, PNE_CALL_BACKEND_ANCS, PNE_CALL_BACKEND_PHONE, PNE_CALL_BACKEND_RELAY, PNE_CALL_BACKEND_SIM, PNE_CALL_BACKEND__N } pne_call_backend_t;
typedef enum { PNE_CALL_PHASE_IDLE = 0, PNE_CALL_PHASE_RINGING, PNE_CALL_PHASE_HANDOFF, PNE_CALL_PHASE_AI, PNE_CALL_PHASE_OWNER, PNE_CALL_PHASE_ENDED, PNE_CALL_PHASE__N } pne_call_phase_t;
typedef enum { PNE_CALL_BY_NONE = 0, PNE_CALL_BY_OWNER, PNE_CALL_BY_AI, PNE_CALL_BY__N } pne_call_by_t;
typedef enum { PNE_CALL_REASON_NONE = 0, PNE_CALL_REASON_REMOTE, PNE_CALL_REASON_LOCAL, PNE_CALL_REASON_REJECTED, PNE_CALL_REASON_MISSED, PNE_CALL_REASON_HANDED_OVER, PNE_CALL_REASON_LOST, PNE_CALL_REASON_GUESS, PNE_CALL_REASON__N } pne_call_reason_t;
typedef enum { PNE_CALL_WHO_PEER = 0, PNE_CALL_WHO_AI, PNE_CALL_WHO_OWNER, PNE_CALL_WHO__N } pne_call_who_t;
typedef enum { PNE_CALL_CMD_NONE = 0, PNE_CALL_CMD_ANSWER, PNE_CALL_CMD_REJECT, PNE_CALL_CMD_HANDOFF, PNE_CALL_CMD_HANGUP, PNE_CALL_CMD_TAKEOVER, PNE_CALL_CMD_SAY, PNE_CALL_CMD_MODE, PNE_CALL_CMD_LISTEN, PNE_CALL_CMD_SILENCE, PNE_CALL_CMD_NOTE, PNE_CALL_CMD_CALLBACK, PNE_CALL_CMD_TODO_ACCEPT, PNE_CALL_CMD_DISMISS, PNE_CALL_CMD_SPEAKER, PNE_CALL_CMD__N } pne_call_cmd_t;
typedef enum { PNE_CALL_WHEN_NEVER = 0, PNE_CALL_WHEN_BUSY, PNE_CALL_WHEN_ALWAYS, PNE_CALL_WHEN__N } pne_call_when_t;
typedef enum { PNE_PLAY_KIND_REPLY = 0, PNE_PLAY_KIND_CALL, PNE_PLAY_KIND_REC, PNE_PLAY_KIND_TONE, PNE_PLAY_KIND__N } pne_play_kind_t;
typedef enum { PNE_PLAY_ST_STARTED = 0, PNE_PLAY_ST_DONE, PNE_PLAY_ST_STOPPED, PNE_PLAY_ST_FAILED, PNE_PLAY_ST__N } pne_play_st_t;
typedef enum { PNE_DIAG_ST_NONE = 0, PNE_DIAG_ST_PASS, PNE_DIAG_ST_FAIL, PNE_DIAG_ST_ABSENT, PNE_DIAG_ST_SKIP, PNE_DIAG_ST_HUMAN, PNE_DIAG_ST_RUNNING, PNE_DIAG_ST__N } pne_diag_st_t;
typedef enum { PNE_DIAG_SUITE_QUICK = 0, PNE_DIAG_SUITE_FULL, PNE_DIAG_SUITE_FACTORY, PNE_DIAG_SUITE_AUDIO, PNE_DIAG_SUITE_DISPLAY, PNE_DIAG_SUITE_RADIO, PNE_DIAG_SUITE_STORAGE, PNE_DIAG_SUITE_CHAIN, PNE_DIAG_SUITE_AGING, PNE_DIAG_SUITE__N } pne_diag_suite_t;
typedef enum { PNE_LAYER_NONE = 0, PNE_LAYER_HARDWARE, PNE_LAYER_FIRMWARE, PNE_LAYER_LINK, PNE_LAYER_APP, PNE_LAYER_NETWORK, PNE_LAYER_CLOUD, PNE_LAYER_CONFIG, PNE_LAYER_USER, PNE_LAYER__N } pne_layer_t;
typedef enum { PNE_BIND_ST_UNBOUND = 0, PNE_BIND_ST_PENDING, PNE_BIND_ST_BOUND, PNE_BIND_ST_UNBINDING, PNE_BIND_ST__N } pne_bind_st_t;
typedef enum { PNE_ENDED_WHY_NONE = 0, PNE_ENDED_WHY_UNBIND, PNE_ENDED_WHY_RESET, PNE_ENDED_WHY__N } pne_ended_why_t;
typedef enum { PNE_BOOT_WHY_POWER_ON = 0, PNE_BOOT_WHY_WAKE_DEEP, PNE_BOOT_WHY_SOFT, PNE_BOOT_WHY_PANIC, PNE_BOOT_WHY_WDT, PNE_BOOT_WHY_BROWNOUT, PNE_BOOT_WHY_OTA, PNE_BOOT_WHY__N } pne_boot_why_t;
typedef enum { PNE_LAN_ST_OFF = 0, PNE_LAN_ST_READY, PNE_LAN_ST__N } pne_lan_st_t;
typedef enum { PNE_USB_MODE_NORMAL = 0, PNE_USB_MODE_DRIVE, PNE_USB_MODE__N } pne_usb_mode_t;

typedef enum { PN_EN_PLATFORM, PN_EN_EVENT_KIND, PN_EN_RESP, PN_EN_TODO_STATE, PN_EN_REPEAT, PN_EN_SRC_TYPE, PN_EN_ACTION_TYPE, PN_EN_CARD_KIND, PN_EN_CARD_STATE, PN_EN_CARD_KEY, PN_EN_VIA, PN_EN_ACT_ST, PN_EN_RUN, PN_EN_RIDE_ST, PN_EN_PRICE_ST, PN_EN_TALK_WHO, PN_EN_AI_PHASE, PN_EN_VOICE_KIND, PN_EN_POKE_WHY, PN_EN_REC_KIND, PN_EN_REC_STATE, PN_EN_REC_END, PN_EN_REC_DO, PN_EN_MARK_KIND, PN_EN_AUDIO_WHERE, PN_EN_FS_KIND, PN_EN_FS_STATE, PN_EN_XFER_SRC, PN_EN_OTA_TARGET, PN_EN_OTA_ST, PN_EN_WIFI_ST, PN_EN_CALL_BACKEND, PN_EN_CALL_PHASE, PN_EN_CALL_BY, PN_EN_CALL_REASON, PN_EN_CALL_WHO, PN_EN_CALL_CMD, PN_EN_CALL_WHEN, PN_EN_PLAY_KIND, PN_EN_PLAY_ST, PN_EN_DIAG_ST, PN_EN_DIAG_SUITE, PN_EN_LAYER, PN_EN_BIND_ST, PN_EN_ENDED_WHY, PN_EN_BOOT_WHY, PN_EN_LAN_ST, PN_EN_USB_MODE, PN_EN__N } pn_enum_id_t;
const char *pn_enum_str(pn_enum_id_t e, int v);          /* 越界回第一个 */
int pn_enum_from(pn_enum_id_t e, const char *s);         /* 不认识回 0（第一个） */
bool pn_enum_known(pn_enum_id_t e, const char *s);

/* ---------- 错误名 ---------- */
#define PN_ERR_BAD_JSON "bad_json"   /* 不是合法的 JSON */
#define PN_ERR_BAD_OP "bad_op"   /* 没有这个操作 */
#define PN_ERR_BAD_FIELD "bad_field"   /* 缺字段或字段不对，冒号后面是字段名 */
#define PN_ERR_TOO_BIG "too_big"   /* 太长 */
#define PN_ERR_NO_SESSION "no_session"   /* 还没通过会话校验 */
#define PN_ERR_NOT_BOUND "not_bound"   /* 还没绑定 */
#define PN_ERR_DENIED "denied"   /* 这条通道不允许 */
#define PN_ERR_BUSY "busy"   /* 正在忙别的 */
#define PN_ERR_NOT_FOUND "not_found"   /* 没有这条 */
#define PN_ERR_NO_SPACE "no_space"   /* 空间不够 */
#define PN_ERR_NO_MEDIA "no_media"   /* 录音盘不可用 */
#define PN_ERR_LOW_BATT "low_batt"   /* 电量太低 */
#define PN_ERR_RECORDING "recording"   /* 正在录音 */
#define PN_ERR_IN_CALL "in_call"   /* 正在通话 */
#define PN_ERR_EXPIRED "expired"   /* 过期了 */
#define PN_ERR_BAD_SIG "bad_sig"   /* 签名不对 */
#define PN_ERR_BAD_HASH "bad_hash"   /* 校验不对 */
#define PN_ERR_NOT_SUPPORTED "not_supported"   /* 这台机器没有这个能力 */
#define PN_ERR_NEED_SCREEN "need_screen"   /* 要在背夹上确认 */
#define PN_ERR_CANCELLED "cancelled"   /* 用户取消了 */
#define PN_ERR_IO "io"   /* 读写失败 */
#define PN_ERR_TIMEOUT "timeout"   /* 超时 */
#define PN_ERR_INTERNAL "internal"   /* 内部错误 */

/* ---------- 能力名，顺序和 pn_cap_t 一致 ---------- */
extern const char *const PN_CAP_NAMES[13];

/* ---------- 对象。dec 返回 NULL = 成功，否则是出错字段的名字。enc 的结果由调用方 cJSON_Delete ---------- */
/* 各类数据的版本号。App 据此决定补发哪些。 */
typedef struct {
    uint32_t cal;
    uint32_t todo;
    uint32_t set;
    uint32_t badge;
    uint32_t call;
} pn_m_revs_t;

const char *pn_m_revs_dec(const cJSON *j, pn_m_revs_t *o);
cJSON *pn_m_revs_enc(const pn_m_revs_t *i);

/* 一条待办从哪来。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_SRC_HAS_xxx */
    uint8_t type;   /* pne_src_type_t */
    char ref[49];   /* 来源对象，写法 meeting:<id> call:<序号> memo:<id> cal:<id> */
    uint32_t at_ms;   /* 在录音里的位置 */
    char who[49];
} pn_m_src_t;
#define PN_M_SRC_HAS_REF (1ULL << 0)
#define PN_M_SRC_HAS_AT_MS (1ULL << 1)
#define PN_M_SRC_HAS_WHO (1ULL << 2)

const char *pn_m_src_dec(const cJSON *j, pn_m_src_t *o);
cJSON *pn_m_src_enc(const pn_m_src_t *i);

/* 一条日程、待办或 AI 结果能触发的动作。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_ACTION_HAS_xxx */
    uint8_t type;   /* pne_action_type_t */
    char label[25];   /* 按钮上的字 */
    char arg[65];   /* open_phone 的取值见 docs/02-协议.md 第 13 节 */
} pn_m_action_t;
#define PN_M_ACTION_HAS_LABEL (1ULL << 0)
#define PN_M_ACTION_HAS_ARG (1ULL << 1)

const char *pn_m_action_dec(const cJSON *j, pn_m_action_t *o);
cJSON *pn_m_action_enc(const pn_m_action_t *i);

/* 日程。永远以日历为准，背夹只读。id 由 App 生成（外部编号的短哈希），外部编号只留在 App。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_EVENT_HAS_xxx */
    char id[33];
    char title[121];
    int64_t start;
    int64_t end;
    bool all_day;
    uint8_t kind;   /* pne_event_kind_t */
    char place[121];
    uint16_t people;   /* 参加人数 */
    char who[49];   /* 发起人 */
    uint8_t resp;   /* pne_resp_t */
    bool join;   /* 手机上有入会链接 */
    bool cancelled;
    char hint[161];   /* 助理替它做到哪一步了，优先显示 */
    pn_m_action_t act;
    bool ride;   /* 有地点、值得叫车 */
    char met[49];   /* 收过名片的人 */
} pn_m_event_t;
#define PN_M_EVENT_HAS_ALL_DAY (1ULL << 0)
#define PN_M_EVENT_HAS_KIND (1ULL << 1)
#define PN_M_EVENT_HAS_PLACE (1ULL << 2)
#define PN_M_EVENT_HAS_PEOPLE (1ULL << 3)
#define PN_M_EVENT_HAS_WHO (1ULL << 4)
#define PN_M_EVENT_HAS_RESP (1ULL << 5)
#define PN_M_EVENT_HAS_JOIN (1ULL << 6)
#define PN_M_EVENT_HAS_CANCELLED (1ULL << 7)
#define PN_M_EVENT_HAS_HINT (1ULL << 8)
#define PN_M_EVENT_HAS_ACT (1ULL << 9)
#define PN_M_EVENT_HAS_RIDE (1ULL << 10)
#define PN_M_EVENT_HAS_MET (1ULL << 11)

const char *pn_m_event_dec(const cJSON *j, pn_m_event_t *o);
cJSON *pn_m_event_enc(const pn_m_event_t *i);

/* 待办。两边都能改，按字段组合并（docs/02-协议.md 第 11 节）。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_TODO_HAS_xxx */
    char id[33];
    char title[121];
    char note[361];
    int64_t due;
    bool all_day;
    int64_t remind_at;
    int64_t snooze_until;
    uint8_t state;   /* pne_todo_state_t */
    int64_t done_at;
    int64_t created_at;
    int64_t updated_at;
    pn_m_src_t src;
    char assignee[49];
    pn_m_action_t action;
    uint8_t pri;   /* 0 普通 1 重要 */
    uint8_t repeat;   /* pne_repeat_t */
    int64_t reminded_at;   /* 已经提醒过的时刻 */
    uint32_t rev;
    int64_t g_text;   /* 标题和说明最后改动的时间 */
    int64_t g_time;   /* 时间类字段最后改动的时间 */
    int64_t g_state;   /* 完成状态最后改动的时间 */
} pn_m_todo_t;
#define PN_M_TODO_HAS_NOTE (1ULL << 0)
#define PN_M_TODO_HAS_DUE (1ULL << 1)
#define PN_M_TODO_HAS_ALL_DAY (1ULL << 2)
#define PN_M_TODO_HAS_REMIND_AT (1ULL << 3)
#define PN_M_TODO_HAS_SNOOZE_UNTIL (1ULL << 4)
#define PN_M_TODO_HAS_DONE_AT (1ULL << 5)
#define PN_M_TODO_HAS_SRC (1ULL << 6)
#define PN_M_TODO_HAS_ASSIGNEE (1ULL << 7)
#define PN_M_TODO_HAS_ACTION (1ULL << 8)
#define PN_M_TODO_HAS_PRI (1ULL << 9)
#define PN_M_TODO_HAS_REPEAT (1ULL << 10)
#define PN_M_TODO_HAS_REMINDED_AT (1ULL << 11)
#define PN_M_TODO_HAS_REV (1ULL << 12)
#define PN_M_TODO_HAS_G_TEXT (1ULL << 13)
#define PN_M_TODO_HAS_G_TIME (1ULL << 14)
#define PN_M_TODO_HAS_G_STATE (1ULL << 15)

const char *pn_m_todo_dec(const cJSON *j, pn_m_todo_t *o);
cJSON *pn_m_todo_enc(const pn_m_todo_t *i);

/* 「助理在跟进」的一件事，不能勾。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_TRACK_HAS_xxx */
    char id[33];
    char title[121];
    char hint[161];
    pn_m_action_t act;
} pn_m_track_t;
#define PN_M_TRACK_HAS_ACT (1ULL << 0)

const char *pn_m_track_dec(const cJSON *j, pn_m_track_t *o);
cJSON *pn_m_track_enc(const pn_m_track_t *i);

/* 卡片上不说话也能改的条件。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_CHIP_HAS_xxx */
    char key[25];   /* accept_only 只回复参加、later10 晚 10 分钟、lux 换专车、direct 只看直飞；背夹只原样带回，不看含义 */
    char label[49];
    bool sel;
} pn_m_chip_t;
#define PN_M_CHIP_HAS_SEL (1ULL << 0)

const char *pn_m_chip_dec(const cJSON *j, pn_m_chip_t *o);
cJSON *pn_m_chip_enc(const pn_m_chip_t *i);

/* 推送卡时间轴上的一格。 */
typedef struct {
    int64_t at;
    char label[25];
} pn_m_tl_t;

const char *pn_m_tl_dec(const cJSON *j, pn_m_tl_t *o);
cJSON *pn_m_tl_enc(const pn_m_tl_t *i);

/* 推送卡。App 提前发来，背夹按 show_at 用自己的时钟弹出；手机不在身边也照常弹。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_CARD_HAS_xxx */
    char id[33];
    uint8_t kind;   /* pne_card_kind_t */
    uint8_t pri;   /* 0 最急 */
    int64_t show_at;
    int64_t due_at;
    int64_t expire_at;
    bool loud;   /* 勿扰、录音时也要提醒（叫车出发） */
    char pill[97];   /* 主页和消息页的一句话 */
    char title[97];
    char body[361];
    char facts[97];   /* 主页气泡里的事实句 */
    char say[161];   /* 主页气泡里的建议句；没有就用 title */
    uint8_t n_tl; pn_m_tl_t tl[3];   /* 时间轴 */
    char src[49];   /* 数据来源 */
    char yes[25];   /* 左键做什么 */
    char no[25];
    uint8_t n_chips; pn_m_chip_t chips[4];
    uint8_t yes_run;   /* pne_run_t */
    uint8_t no_run;   /* pne_run_t */
    char done_text[49];   /* 办完显示什么 */
    char off_text[121];   /* 手机没连时，按左键后显示什么 */
    char ref[33];   /* 日程、待办或录音的编号。kind=info 且 ref 是录音编号时，按左键打开那条记录 */
    uint32_t rev;
} pn_m_card_t;
#define PN_M_CARD_HAS_DUE_AT (1ULL << 0)
#define PN_M_CARD_HAS_LOUD (1ULL << 1)
#define PN_M_CARD_HAS_BODY (1ULL << 2)
#define PN_M_CARD_HAS_FACTS (1ULL << 3)
#define PN_M_CARD_HAS_SAY (1ULL << 4)
#define PN_M_CARD_HAS_TL (1ULL << 5)
#define PN_M_CARD_HAS_SRC (1ULL << 6)
#define PN_M_CARD_HAS_NO (1ULL << 7)
#define PN_M_CARD_HAS_CHIPS (1ULL << 8)
#define PN_M_CARD_HAS_YES_RUN (1ULL << 9)
#define PN_M_CARD_HAS_NO_RUN (1ULL << 10)
#define PN_M_CARD_HAS_DONE_TEXT (1ULL << 11)
#define PN_M_CARD_HAS_OFF_TEXT (1ULL << 12)
#define PN_M_CARD_HAS_REF (1ULL << 13)

const char *pn_m_card_dec(const cJSON *j, pn_m_card_t *o);
cJSON *pn_m_card_enc(const pn_m_card_t *i);

/* 结果卡上的按钮。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_BTN_HAS_xxx */
    char label[25];
    uint8_t run;   /* pne_run_t */
    pn_m_action_t do_;
    char arg[65];
} pn_m_btn_t;
#define PN_M_BTN_HAS_RUN (1ULL << 0)
#define PN_M_BTN_HAS_DO (1ULL << 1)
#define PN_M_BTN_HAS_ARG (1ULL << 2)

const char *pn_m_btn_dec(const cJSON *j, pn_m_btn_t *o);
cJSON *pn_m_btn_enc(const pn_m_btn_t *i);

/* 主页展开后那条对话里的一句。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_TALK_HAS_xxx */
    char id[33];
    int64_t at;
    uint8_t who;   /* pne_talk_who_t */
    char text[361];
    char head[97];
    pn_m_btn_t link;
    bool undone;
} pn_m_talk_t;
#define PN_M_TALK_HAS_HEAD (1ULL << 0)
#define PN_M_TALK_HAS_LINK (1ULL << 1)
#define PN_M_TALK_HAS_UNDONE (1ULL << 2)

const char *pn_m_talk_dec(const cJSON *j, pn_m_talk_t *o);
cJSON *pn_m_talk_enc(const pn_m_talk_t *i);

/* 当前这一单。同一时间只有一单。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_RIDE_HAS_xxx */
    char act_id[33];
    char event_id[33];
    uint8_t st;   /* pne_ride_st_t */
    char pickup[97];
    char dest[97];
    int64_t depart;   /* 建议出发时间 */
    uint32_t route_s;
    uint32_t dist_m;
    char product[49];
    char price_text[25];   /* 写明是估价 */
    uint16_t eta_min;
    char plate[25];
    char car[49];
    char driver[49];
    char cancel_fee[49];
    uint16_t poll_s;   /* 背夹隔多久催手机查一次 */
    int64_t at;   /* 这份状态是什么时候查到的 */
    uint8_t n_chips; pn_m_chip_t chips[4];
    bool direct;   /* 能在背夹上直接下单；没有或 false 时主钮写「去手机滴滴确认」 */
    char note[97];   /* 要特别说一句的：「比刚才贵 ¥3」「司机取消了」 */
    char err[97];
    bool by_me;   /* cancelled 时：是用户自己取消的（比如在手机上点的）。没有 = 司机或平台取消的，或者不知道 */
} pn_m_ride_t;
#define PN_M_RIDE_HAS_EVENT_ID (1ULL << 0)
#define PN_M_RIDE_HAS_PICKUP (1ULL << 1)
#define PN_M_RIDE_HAS_DEST (1ULL << 2)
#define PN_M_RIDE_HAS_DEPART (1ULL << 3)
#define PN_M_RIDE_HAS_ROUTE_S (1ULL << 4)
#define PN_M_RIDE_HAS_DIST_M (1ULL << 5)
#define PN_M_RIDE_HAS_PRODUCT (1ULL << 6)
#define PN_M_RIDE_HAS_PRICE_TEXT (1ULL << 7)
#define PN_M_RIDE_HAS_ETA_MIN (1ULL << 8)
#define PN_M_RIDE_HAS_PLATE (1ULL << 9)
#define PN_M_RIDE_HAS_CAR (1ULL << 10)
#define PN_M_RIDE_HAS_DRIVER (1ULL << 11)
#define PN_M_RIDE_HAS_CANCEL_FEE (1ULL << 12)
#define PN_M_RIDE_HAS_POLL_S (1ULL << 13)
#define PN_M_RIDE_HAS_CHIPS (1ULL << 14)
#define PN_M_RIDE_HAS_DIRECT (1ULL << 15)
#define PN_M_RIDE_HAS_NOTE (1ULL << 16)
#define PN_M_RIDE_HAS_ERR (1ULL << 17)
#define PN_M_RIDE_HAS_BY_ME (1ULL << 18)

const char *pn_m_ride_dec(const cJSON *j, pn_m_ride_t *o);
cJSON *pn_m_ride_enc(const pn_m_ride_t *i);

/* 一个机票方案。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_FLIGHT_HAS_xxx */
    char id[33];
    char carrier[49];
    char no[17];
    int64_t dep;
    int64_t arr;
    char from[33];
    char to[33];
    char price_text[25];
    char platform[25];
    bool rec;   /* 推荐 */
    bool direct;
    bool late;   /* 赶不上 */
    char why[49];
} pn_m_flight_t;
#define PN_M_FLIGHT_HAS_FROM (1ULL << 0)
#define PN_M_FLIGHT_HAS_TO (1ULL << 1)
#define PN_M_FLIGHT_HAS_REC (1ULL << 2)
#define PN_M_FLIGHT_HAS_DIRECT (1ULL << 3)
#define PN_M_FLIGHT_HAS_LATE (1ULL << 4)
#define PN_M_FLIGHT_HAS_WHY (1ULL << 5)

const char *pn_m_flight_dec(const cJSON *j, pn_m_flight_t *o);
cJSON *pn_m_flight_enc(const pn_m_flight_t *i);

/* 比价结果。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_PRICE_HAS_xxx */
    char act_id[33];
    char event_id[33];
    uint8_t st;   /* pne_price_st_t */
    char title[97];
    int64_t at;
    uint8_t n_items; pn_m_flight_t items[3];
    bool direct_only;
    char pick[33];
    char note[97];   /* 哪一家没查到 */
} pn_m_price_t;
#define PN_M_PRICE_HAS_EVENT_ID (1ULL << 0)
#define PN_M_PRICE_HAS_DIRECT_ONLY (1ULL << 1)
#define PN_M_PRICE_HAS_PICK (1ULL << 2)
#define PN_M_PRICE_HAS_NOTE (1ULL << 3)

const char *pn_m_price_dec(const cJSON *j, pn_m_price_t *o);
cJSON *pn_m_price_enc(const pn_m_price_t *i);

/* 我的名片。电话和邮箱不进背夹，只放网页。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_BADGE_HAS_xxx */
    uint32_t rev;
    bool ready;   /* 没做名片时为 false */
    char name[49];
    char org[97];
    char title[65];
    char url[129];
    bool nfc;   /* 要不要把链接写进 NFC 标签 */
    bool nfc_keep;   /* 收起名片后链接还留在标签里，别人随时碰得开；没有 = 收起就擦掉 */
} pn_m_badge_t;
#define PN_M_BADGE_HAS_NAME (1ULL << 0)
#define PN_M_BADGE_HAS_ORG (1ULL << 1)
#define PN_M_BADGE_HAS_TITLE (1ULL << 2)
#define PN_M_BADGE_HAS_URL (1ULL << 3)
#define PN_M_BADGE_HAS_NFC (1ULL << 4)
#define PN_M_BADGE_HAS_NFC_KEEP (1ULL << 5)

const char *pn_m_badge_dec(const cJSON *j, pn_m_badge_t *o);
cJSON *pn_m_badge_enc(const pn_m_badge_t *i);

/* 对方回递的名片。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_PEER_HAS_xxx */
    char id[33];
    char name[49];
    char org[97];
    char title[65];
    int64_t at;
    char event_id[33];
} pn_m_peer_t;
#define PN_M_PEER_HAS_ORG (1ULL << 0)
#define PN_M_PEER_HAS_TITLE (1ULL << 1)
#define PN_M_PEER_HAS_EVENT_ID (1ULL << 2)

const char *pn_m_peer_dec(const cJSON *j, pn_m_peer_t *o);
cJSON *pn_m_peer_enc(const pn_m_peer_t *i);

/* 录音里的一个标记。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_MARK_HAS_xxx */
    uint32_t ms;
    uint8_t kind;   /* pne_mark_kind_t */
    char text[241];
} pn_m_mark_t;
#define PN_M_MARK_HAS_TEXT (1ULL << 0)

const char *pn_m_mark_dec(const cJSON *j, pn_m_mark_t *o);
cJSON *pn_m_mark_enc(const pn_m_mark_t *i);

/* 一条记录：听记、闪记、对话或通话。id 例 r261216-1430-7f3a；没对时用 r0-<开机序号>-<随机>。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_REC_HAS_xxx */
    char id[33];
    uint8_t kind;   /* pne_rec_kind_t */
    char title[121];
    int64_t start;
    bool clock;   /* false = 录的时候没对过时 */
    uint32_t dur_ms;
    uint8_t state;   /* pne_rec_state_t */
    uint8_t end;   /* pne_rec_end_t */
    bool recovered;
    uint16_t segs;
    uint32_t bytes;
    uint16_t marks;
    uint16_t notes;
    char event_id[33];
    uint8_t audio;   /* pne_audio_where_t */
    uint16_t acked;   /* 手机已确认收到的段数 */
    char line[241];   /* 第一句，列表里显示 */
    char err[49];
    uint32_t rev;
} pn_m_rec_t;
#define PN_M_REC_HAS_END (1ULL << 0)
#define PN_M_REC_HAS_RECOVERED (1ULL << 1)
#define PN_M_REC_HAS_SEGS (1ULL << 2)
#define PN_M_REC_HAS_BYTES (1ULL << 3)
#define PN_M_REC_HAS_MARKS (1ULL << 4)
#define PN_M_REC_HAS_NOTES (1ULL << 5)
#define PN_M_REC_HAS_EVENT_ID (1ULL << 6)
#define PN_M_REC_HAS_AUDIO (1ULL << 7)
#define PN_M_REC_HAS_ACKED (1ULL << 8)
#define PN_M_REC_HAS_LINE (1ULL << 9)
#define PN_M_REC_HAS_ERR (1ULL << 10)
#define PN_M_REC_HAS_REV (1ULL << 11)

const char *pn_m_rec_dec(const cJSON *j, pn_m_rec_t *o);
cJSON *pn_m_rec_enc(const pn_m_rec_t *i);

/* 录音的一段，每段都是能单独播放的 Ogg Opus。 */
typedef struct {
    uint16_t n;   /* 从 1 开始 */
    uint32_t t0_ms;
    uint32_t dur_ms;
    uint32_t bytes;
    uint32_t crc32;
} pn_m_segment_t;

const char *pn_m_segment_dec(const cJSON *j, pn_m_segment_t *o);
cJSON *pn_m_segment_enc(const pn_m_segment_t *i);

/* 纪要里抽出来、还没进待办的一条。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_MTODO_HAS_xxx */
    uint8_t idx;
    char title[121];
    int64_t due;
    char who[49];
    bool added;
} pn_m_mtodo_t;
#define PN_M_MTODO_HAS_DUE (1ULL << 0)
#define PN_M_MTODO_HAS_WHO (1ULL << 1)
#define PN_M_MTODO_HAS_ADDED (1ULL << 2)

const char *pn_m_mtodo_dec(const cJSON *j, pn_m_mtodo_t *o);
cJSON *pn_m_mtodo_enc(const pn_m_mtodo_t *i);

/* 全文里的一句。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_UTT_HAS_xxx */
    uint16_t i;
    uint32_t t0_ms;
    uint8_t spk;
    char text[361];
    bool mark;
} pn_m_utt_t;
#define PN_M_UTT_HAS_MARK (1ULL << 0)

const char *pn_m_utt_dec(const cJSON *j, pn_m_utt_t *o);
cJSON *pn_m_utt_enc(const pn_m_utt_t *i);

/* 说话人编号对应的名字。 */
typedef struct {
    uint8_t n;
    char name[49];
} pn_m_spk_t;

const char *pn_m_spk_dec(const cJSON *j, pn_m_spk_t *o);
cJSON *pn_m_spk_enc(const pn_m_spk_t *i);

/* 文件列表里的一行。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_FS_ITEM_HAS_xxx */
    uint8_t kind;   /* pne_fs_kind_t */
    char id[49];
    char title[121];
    uint32_t bytes;
    int64_t at;
    uint8_t audio;   /* pne_audio_where_t */
    uint16_t files;
    int64_t expire;   /* 回收站里哪天清掉 */
} pn_m_fs_item_t;
#define PN_M_FS_ITEM_HAS_AUDIO (1ULL << 0)
#define PN_M_FS_ITEM_HAS_FILES (1ULL << 1)
#define PN_M_FS_ITEM_HAS_EXPIRE (1ULL << 2)

const char *pn_m_fs_item_dec(const cJSON *j, pn_m_fs_item_t *o);
cJSON *pn_m_fs_item_enc(const pn_m_fs_item_t *i);

/* 存储用量，单位 KB。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_FS_INFO_HAS_xxx */
    uint8_t st;   /* pne_fs_state_t */
    uint32_t total;
    uint32_t free;
    uint32_t rec;
    uint32_t text;
    uint32_t trash;
    uint32_t export;
    uint32_t log;
    uint32_t free_min;   /* 还能录多少分钟 */
    uint16_t unsynced;   /* 几场还没传到手机 */
    uint32_t cleanable;
    char err[49];
} pn_m_fs_info_t;
#define PN_M_FS_INFO_HAS_ERR (1ULL << 0)

const char *pn_m_fs_info_dec(const cJSON *j, pn_m_fs_info_t *o);
cJSON *pn_m_fs_info_enc(const pn_m_fs_info_t *i);

/* 背夹自己的 Wi-Fi。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_NET_HAS_xxx */
    uint8_t st;   /* pne_wifi_st_t */
    char ssid[33];
    int32_t rssi;
    char ip[17];
    char err[49];   /* 没连上的原因：psk 密码不对，nofound 附近找不到，no_ip 没拿到地址，lost 用着断了，c6 无线没回应（和 events.json 的 codes.wifi 同名）；别的情况是一句给人看的话。connecting 时也可能带着：还在试 */
} pn_m_net_t;
#define PN_M_NET_HAS_SSID (1ULL << 0)
#define PN_M_NET_HAS_RSSI (1ULL << 1)
#define PN_M_NET_HAS_IP (1ULL << 2)
#define PN_M_NET_HAS_ERR (1ULL << 3)

const char *pn_m_net_dec(const cJSON *j, pn_m_net_t *o);
cJSON *pn_m_net_enc(const pn_m_net_t *i);

/* 扫到或存着的一个网络。不回密码。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_AP_HAS_xxx */
    char ssid[33];
    int32_t rssi;
    bool lock;
    bool saved;
    bool up;
} pn_m_ap_t;
#define PN_M_AP_HAS_RSSI (1ULL << 0)
#define PN_M_AP_HAS_LOCK (1ULL << 1)
#define PN_M_AP_HAS_SAVED (1ULL << 2)
#define PN_M_AP_HAS_UP (1ULL << 3)

const char *pn_m_ap_dec(const cJSON *j, pn_m_ap_t *o);
cJSON *pn_m_ap_enc(const pn_m_ap_t *i);

/* 三份固件的版本。 */
typedef struct {
    char p4[25];
    char c6[25];
    char res[25];
    char core[25];
} pn_m_fw_t;

const char *pn_m_fw_dec(const cJSON *j, pn_m_fw_t *o);
cJSON *pn_m_fw_enc(const pn_m_fw_t *i);

/* 设置。只发变了的字段；两边都改时以 rev 大的为准。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_SETTINGS_HAS_xxx */
    uint32_t rev;
    uint8_t bri;   /* 0-100 */
    uint8_t vol;   /* 0-100 */
    uint8_t call_vol;   /* 0-100 */
    bool dnd;
    bool night;   /* 夜间安静 */
    uint16_t night_from;   /* 分钟 */
    uint16_t night_to;
    bool aod;
    bool auto_off;
    uint16_t off_home_s;
    uint16_t off_page_s;
    bool reduce;   /* 减少动态效果 */
    bool haptic;
    bool say_reply;   /* 朗读回复 */
    bool rec_sync;   /* 录完自动传到手机 */
    bool caption;   /* 录音时显示字幕 */
    bool cloud_ok;   /* 同意录音上云 */
    bool auto_clean;
    bool push_join;
    bool push_ride;
    bool push_price;
    bool push_todo;
    uint8_t join_before_min;
    char lang[9];
    bool wifi_on;   /* Wi-Fi 总开关 */
} pn_m_settings_t;
#define PN_M_SETTINGS_HAS_REV (1ULL << 0)
#define PN_M_SETTINGS_HAS_BRI (1ULL << 1)
#define PN_M_SETTINGS_HAS_VOL (1ULL << 2)
#define PN_M_SETTINGS_HAS_CALL_VOL (1ULL << 3)
#define PN_M_SETTINGS_HAS_DND (1ULL << 4)
#define PN_M_SETTINGS_HAS_NIGHT (1ULL << 5)
#define PN_M_SETTINGS_HAS_NIGHT_FROM (1ULL << 6)
#define PN_M_SETTINGS_HAS_NIGHT_TO (1ULL << 7)
#define PN_M_SETTINGS_HAS_AOD (1ULL << 8)
#define PN_M_SETTINGS_HAS_AUTO_OFF (1ULL << 9)
#define PN_M_SETTINGS_HAS_OFF_HOME_S (1ULL << 10)
#define PN_M_SETTINGS_HAS_OFF_PAGE_S (1ULL << 11)
#define PN_M_SETTINGS_HAS_REDUCE (1ULL << 12)
#define PN_M_SETTINGS_HAS_HAPTIC (1ULL << 13)
#define PN_M_SETTINGS_HAS_SAY_REPLY (1ULL << 14)
#define PN_M_SETTINGS_HAS_REC_SYNC (1ULL << 15)
#define PN_M_SETTINGS_HAS_CAPTION (1ULL << 16)
#define PN_M_SETTINGS_HAS_CLOUD_OK (1ULL << 17)
#define PN_M_SETTINGS_HAS_AUTO_CLEAN (1ULL << 18)
#define PN_M_SETTINGS_HAS_PUSH_JOIN (1ULL << 19)
#define PN_M_SETTINGS_HAS_PUSH_RIDE (1ULL << 20)
#define PN_M_SETTINGS_HAS_PUSH_PRICE (1ULL << 21)
#define PN_M_SETTINGS_HAS_PUSH_TODO (1ULL << 22)
#define PN_M_SETTINGS_HAS_JOIN_BEFORE_MIN (1ULL << 23)
#define PN_M_SETTINGS_HAS_LANG (1ULL << 24)
#define PN_M_SETTINGS_HAS_WIFI_ON (1ULL << 25)

const char *pn_m_settings_dec(const cJSON *j, pn_m_settings_t *o);
cJSON *pn_m_settings_enc(const pn_m_settings_t *i);

/* 来电设置。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_CALL_CFG_HAS_xxx */
    uint32_t rev;
    bool popup;   /* 来电弹屏 */
    bool vibrate;
    uint8_t answer_when;   /* pne_call_when_t；什么时候让 AI 接 */
    uint8_t answer_sec;   /* 几秒后交给 AI */
    uint8_t vip_sec;
    bool handoff_ok;   /* 遇忙转移已经验证过 */
    bool disclose;   /* 开口先说明是 AI */
    bool keep_audio;
    bool missed_todo;   /* 未接来电自动记待办 */
    uint8_t n_sms; char sms[3][97];   /* 拒接时能选的短信 */
    char relay_no[33];   /* 云端代接的号码；从它打来的是转回来的，不再转出去 */
} pn_m_call_cfg_t;
#define PN_M_CALL_CFG_HAS_REV (1ULL << 0)
#define PN_M_CALL_CFG_HAS_POPUP (1ULL << 1)
#define PN_M_CALL_CFG_HAS_VIBRATE (1ULL << 2)
#define PN_M_CALL_CFG_HAS_ANSWER_WHEN (1ULL << 3)
#define PN_M_CALL_CFG_HAS_ANSWER_SEC (1ULL << 4)
#define PN_M_CALL_CFG_HAS_VIP_SEC (1ULL << 5)
#define PN_M_CALL_CFG_HAS_HANDOFF_OK (1ULL << 6)
#define PN_M_CALL_CFG_HAS_DISCLOSE (1ULL << 7)
#define PN_M_CALL_CFG_HAS_KEEP_AUDIO (1ULL << 8)
#define PN_M_CALL_CFG_HAS_MISSED_TODO (1ULL << 9)
#define PN_M_CALL_CFG_HAS_SMS (1ULL << 10)
#define PN_M_CALL_CFG_HAS_RELAY_NO (1ULL << 11)

const char *pn_m_call_cfg_dec(const cJSON *j, pn_m_call_cfg_t *o);
cJSON *pn_m_call_cfg_enc(const pn_m_call_cfg_t *i);

/* 通话里抽出来的待办。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_CTODO_HAS_xxx */
    uint8_t idx;
    char title[121];
    char detail[121];
    int64_t due;
    char who[49];
    char number[33];
    bool added;
    bool auto_;
} pn_m_ctodo_t;
#define PN_M_CTODO_HAS_DETAIL (1ULL << 0)
#define PN_M_CTODO_HAS_DUE (1ULL << 1)
#define PN_M_CTODO_HAS_WHO (1ULL << 2)
#define PN_M_CTODO_HAS_NUMBER (1ULL << 3)
#define PN_M_CTODO_HAS_ADDED (1ULL << 4)
#define PN_M_CTODO_HAS_AUTO (1ULL << 5)

const char *pn_m_ctodo_dec(const cJSON *j, pn_m_ctodo_t *o);
cJSON *pn_m_ctodo_enc(const pn_m_ctodo_t *i);

/* 一项自检的结果。id 见 protocol/selftest.json。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_DIAG_ITEM_HAS_xxx */
    char id[33];
    uint8_t st;   /* pne_diag_st_t */
    float val;
    float lo;
    float hi;
    char unit[13];
    uint32_t ms;
    uint8_t layer;   /* pne_layer_t */
    char why[161];   /* 坏了大概率是什么 */
    char ask[121];   /* 要人看的时候问什么 */
    char extra[241];   /* 原始测量值 */
} pn_m_diag_item_t;
#define PN_M_DIAG_ITEM_HAS_VAL (1ULL << 0)
#define PN_M_DIAG_ITEM_HAS_LO (1ULL << 1)
#define PN_M_DIAG_ITEM_HAS_HI (1ULL << 2)
#define PN_M_DIAG_ITEM_HAS_UNIT (1ULL << 3)
#define PN_M_DIAG_ITEM_HAS_MS (1ULL << 4)
#define PN_M_DIAG_ITEM_HAS_LAYER (1ULL << 5)
#define PN_M_DIAG_ITEM_HAS_WHY (1ULL << 6)
#define PN_M_DIAG_ITEM_HAS_ASK (1ULL << 7)
#define PN_M_DIAG_ITEM_HAS_EXTRA (1ULL << 8)

const char *pn_m_diag_item_dec(const cJSON *j, pn_m_diag_item_t *o);
cJSON *pn_m_diag_item_enc(const pn_m_diag_item_t *i);

/* 一条埋点。名字见 protocol/events.json。不许带标题、人名、号码、录音文字。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_M_EVT_HAS_xxx */
    int64_t t;   /* Unix 毫秒，没对时为 0 */
    uint32_t up;   /* 开机后的毫秒 */
    char n[33];
    uint8_t layer;   /* pne_layer_t */
    bool ok;
    int32_t a;
    int32_t b;
    int32_t c;
    char s[49];
} pn_m_evt_t;
#define PN_M_EVT_HAS_LAYER (1ULL << 0)
#define PN_M_EVT_HAS_OK (1ULL << 1)
#define PN_M_EVT_HAS_A (1ULL << 2)
#define PN_M_EVT_HAS_B (1ULL << 3)
#define PN_M_EVT_HAS_C (1ULL << 4)
#define PN_M_EVT_HAS_S (1ULL << 5)

const char *pn_m_evt_dec(const cJSON *j, pn_m_evt_t *o);
cJSON *pn_m_evt_enc(const pn_m_evt_t *i);

/* 上一次绑定是怎么结束的，以及证明。 */
typedef struct {
    uint8_t why;   /* pne_ended_why_t */
    uint8_t bind_id[16];
    uint32_t ctr;
    uint8_t mac[32];
} pn_m_ended_t;

const char *pn_m_ended_dec(const cJSON *j, pn_m_ended_t *o);
cJSON *pn_m_ended_enc(const pn_m_ended_t *i);

/* ---------- 操作（App → 背夹） ---------- */
typedef enum { PN_OP_HELLO, PN_OP_AUTH, PN_OP_TIME_SET, PN_OP_STATE_GET, PN_OP_SETTINGS_GET, PN_OP_SETTINGS_SET, PN_OP_LOCATE, PN_OP_POWER, PN_OP_CAL_SYNC, PN_OP_TRACK_PUT, PN_OP_TODO_SYNC, PN_OP_TODO_PULL, PN_OP_CARD_PUT, PN_OP_CARD_DEL, PN_OP_CARD_LIST, PN_OP_TALK_PUT, PN_OP_ACT_PUT, PN_OP_RIDE_PUT, PN_OP_PRICE_PUT, PN_OP_BADGE_SET, PN_OP_BADGE_EVT, PN_OP_AI_PUT, PN_OP_PLAY_BEGIN, PN_OP_PLAY_END, PN_OP_PLAY_STOP, PN_OP_REC_CTL, PN_OP_REC_LIST, PN_OP_REC_GET, PN_OP_REC_ACK, PN_OP_REC_RENAME, PN_OP_REC_REMOVE, PN_OP_REC_STATE_PUT, PN_OP_MINUTES_PUT, PN_OP_TEXT_PUT, PN_OP_CAPTION_PUT, PN_OP_UPLOAD_TICKET, PN_OP_MARK_PUT, PN_OP_REC_WATCH, PN_OP_FS_STAT, PN_OP_FS_LIST, PN_OP_FS_REMOVE, PN_OP_FS_RESTORE, PN_OP_FS_CLEAN, PN_OP_FS_CHECK, PN_OP_FS_FORMAT, PN_OP_USB_DRIVE, PN_OP_FILE_OPEN, PN_OP_XFER_ACK, PN_OP_XFER_ABORT, PN_OP_CALL_PUT, PN_OP_CALL_LINE, PN_OP_CALL_OPTIONS, PN_OP_CALL_ALERT, PN_OP_CALL_SUMMARY, PN_OP_CALL_CMD_DONE, PN_OP_WIFI_SCAN, PN_OP_WIFI_LIST, PN_OP_WIFI_SET, PN_OP_WIFI_DEL, PN_OP_LAN_OPEN, PN_OP_OTA_BEGIN, PN_OP_OTA_END, PN_OP_OTA_APPLY, PN_OP_OTA_ABORT, PN_OP_DIAG_START, PN_OP_DIAG_STOP, PN_OP_DIAG_HUMAN, PN_OP_DIAG_LAST, PN_OP_EVT_PULL, PN_OP_CRASH_GET, PN_OP_FAC_INFO, PN_OP_FAC_WRITE, PN_OP_FAC_LOCK, PN_OP_FAC_KEY, PN_OP_FAC_TAP, PN_OP_FAC_SHOT, PN_OP__N } pn_op_t;
typedef enum { PN_STAGE_SESSION = 0, PN_STAGE_OPEN, PN_STAGE_BOUND_OR_USB, PN_STAGE_USB } pn_stage_t;
typedef struct { const char *name; pn_stage_t stage; } pn_op_info_t;
extern const pn_op_info_t PN_OPS[PN_OP__N];
int pn_op_from(const char *name);   /* 没有返回 -1 */

/* 连上后第一条。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_HELLO_HAS_xxx */
    uint8_t n_app[16];
    uint8_t proto;
    char app_ver[17];
    uint8_t platform;   /* pne_platform_t */
    char phone_name[33];
} pn_q_hello_t;
#define PN_Q_HELLO_HAS_PHONE_NAME (1ULL << 0)

const char *pn_q_hello_dec(const cJSON *j, pn_q_hello_t *o);

/* hello 的返回 */
typedef struct {
    uint8_t n_clip[16];
    char device_id[17];
    uint8_t proto;
    char fw[25];
    uint8_t st;   /* pne_bind_st_t */
} pn_r_hello_t;

cJSON *pn_r_hello_enc(const pn_r_hello_t *i);

/* 互相证明持有同一把会话密钥。过了这一步，其他操作才放行。 */
typedef struct {
    uint8_t mac[32];
} pn_q_auth_t;

const char *pn_q_auth_dec(const cJSON *j, pn_q_auth_t *o);

/* auth 的返回 */
typedef struct {
    uint8_t mac[32];
    uint32_t boot_id;
    bool time_ok;
    uint8_t n_caps; char caps[24][17];
    pn_m_revs_t revs;
} pn_r_auth_t;

cJSON *pn_r_auth_enc(const pn_r_auth_t *i);

/* 每次连上必发。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_TIME_SET_HAS_xxx */
    int64_t epoch_ms;
    int32_t tz_min;
    char tz[41];
} pn_q_time_set_t;
#define PN_Q_TIME_SET_HAS_TZ (1ULL << 0)

const char *pn_q_time_set_dec(const cJSON *j, pn_q_time_set_t *o);

/* settings_get 的返回 */
typedef struct {
    pn_m_settings_t set;
    pn_m_call_cfg_t call;
} pn_r_settings_get_t;

cJSON *pn_r_settings_get_enc(const pn_r_settings_get_t *i);

/* 只发变了的字段。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_SETTINGS_SET_HAS_xxx */
    pn_m_settings_t set;
    pn_m_call_cfg_t call;
} pn_q_settings_set_t;
#define PN_Q_SETTINGS_SET_HAS_SET (1ULL << 0)
#define PN_Q_SETTINGS_SET_HAS_CALL (1ULL << 1)

const char *pn_q_settings_set_dec(const cJSON *j, pn_q_settings_set_t *o);

/* settings_set 的返回 */
typedef struct {
    uint32_t rev;
} pn_r_settings_set_t;

cJSON *pn_r_settings_set_enc(const pn_r_settings_set_t *i);

/* 找背夹：振动加亮灯，最多 30 秒。 */
typedef struct {
    bool on;
} pn_q_locate_t;

const char *pn_q_locate_dec(const cJSON *j, pn_q_locate_t *o);

/* 录音中会先保存。 */
typedef struct {
    char do_[9];   /* reboot 或 off */
} pn_q_power_t;

const char *pn_q_power_dec(const cJSON *j, pn_q_power_t *o);

/* 分批发，first 是第一批，more=false 是最后一批；full 时最后一批到了才整体替换。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_CAL_SYNC_HAS_xxx */
    uint32_t rev;
    bool full;
    bool first;
    bool more;
    int64_t from;
    int64_t to;
    const cJSON *events;   /* event[12]，逐个用 pn_m_event_dec 解 */
    uint8_t n_del; char del[40][33];
} pn_q_cal_sync_t;
#define PN_Q_CAL_SYNC_HAS_FROM (1ULL << 0)
#define PN_Q_CAL_SYNC_HAS_TO (1ULL << 1)
#define PN_Q_CAL_SYNC_HAS_DEL (1ULL << 2)

const char *pn_q_cal_sync_dec(const cJSON *j, pn_q_cal_sync_t *o);

/* cal_sync 的返回 */
typedef struct {
    uint32_t rev;
    uint16_t n;
} pn_r_cal_sync_t;

cJSON *pn_r_cal_sync_enc(const pn_r_cal_sync_t *i);

/* 整体替换。 */
typedef struct {
    const cJSON *items;   /* track[6]，逐个用 pn_m_track_dec 解 */
} pn_q_track_put_t;

const char *pn_q_track_put_dec(const cJSON *j, pn_q_track_put_t *o);

/* App 的主库发给背夹。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_TODO_SYNC_HAS_xxx */
    uint32_t rev;
    bool full;
    bool first;
    bool more;
    const cJSON *items;   /* todo[8]，逐个用 pn_m_todo_dec 解 */
    uint8_t n_del; char del[40][33];
} pn_q_todo_sync_t;
#define PN_Q_TODO_SYNC_HAS_DEL (1ULL << 0)

const char *pn_q_todo_sync_dec(const cJSON *j, pn_q_todo_sync_t *o);

/* todo_sync 的返回 */
typedef struct {
    uint32_t rev;
    uint16_t n;
} pn_r_todo_sync_t;

cJSON *pn_r_todo_sync_enc(const pn_r_todo_sync_t *i);

/* App 读背夹的副本，用来对账。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_TODO_PULL_HAS_xxx */
    char cursor[33];
    uint8_t limit;
} pn_q_todo_pull_t;
#define PN_Q_TODO_PULL_HAS_CURSOR (1ULL << 0)

const char *pn_q_todo_pull_dec(const cJSON *j, pn_q_todo_pull_t *o);

/* todo_pull 的返回 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_R_TODO_PULL_HAS_xxx */
    const cJSON *items;   /* todo[8]，逐个用 pn_m_todo_dec 解 */
    char next[33];
} pn_r_todo_pull_t;
#define PN_R_TODO_PULL_HAS_NEXT (1ULL << 0)

cJSON *pn_r_todo_pull_enc(const pn_r_todo_pull_t *i);

/* 同一个 id 再发就是更新；rev 小的忽略。 */
typedef struct {
    pn_m_card_t card;
} pn_q_card_put_t;

const char *pn_q_card_put_dec(const cJSON *j, pn_q_card_put_t *o);

/* 会议改期、手机上已经办了。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_CARD_DEL_HAS_xxx */
    char id[33];
    char why[25];
} pn_q_card_del_t;
#define PN_Q_CARD_DEL_HAS_WHY (1ULL << 0)

const char *pn_q_card_del_dec(const cJSON *j, pn_q_card_del_t *o);

/* card_list 的返回 */
typedef struct {
    uint8_t n_ids; char ids[24][33];
} pn_r_card_list_t;

cJSON *pn_r_card_list_enc(const pn_r_card_list_t *i);

/* 往对话里加；同 id 是更新。 */
typedef struct {
    const cJSON *items;   /* talk[8]，逐个用 pn_m_talk_dec 解 */
} pn_q_talk_put_t;

const char *pn_q_talk_put_dec(const cJSON *j, pn_q_talk_put_t *o);

/* 一个动作办到哪一步了。handed_off 只表示已在手机打开，不等于办成。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_ACT_PUT_HAS_xxx */
    char act_id[33];
    char card_id[33];
    uint8_t run;   /* pne_run_t */
    uint8_t st;   /* pne_act_st_t */
    uint8_t step;
    uint8_t n_steps; char steps[5][25];
    char title[97];
    char text[241];
    pn_m_btn_t yes;
    pn_m_btn_t no;
    char err[49];
} pn_q_act_put_t;
#define PN_Q_ACT_PUT_HAS_CARD_ID (1ULL << 0)
#define PN_Q_ACT_PUT_HAS_STEP (1ULL << 1)
#define PN_Q_ACT_PUT_HAS_STEPS (1ULL << 2)
#define PN_Q_ACT_PUT_HAS_TITLE (1ULL << 3)
#define PN_Q_ACT_PUT_HAS_TEXT (1ULL << 4)
#define PN_Q_ACT_PUT_HAS_YES (1ULL << 5)
#define PN_Q_ACT_PUT_HAS_NO (1ULL << 6)
#define PN_Q_ACT_PUT_HAS_ERR (1ULL << 7)

const char *pn_q_act_put_dec(const cJSON *j, pn_q_act_put_t *o);

typedef struct {
    pn_m_ride_t ride;
} pn_q_ride_put_t;

const char *pn_q_ride_put_dec(const cJSON *j, pn_q_ride_put_t *o);

typedef struct {
    pn_m_price_t price;
} pn_q_price_put_t;

const char *pn_q_price_put_dec(const cJSON *j, pn_q_price_put_t *o);

typedef struct {
    pn_m_badge_t badge;
} pn_q_badge_set_t;

const char *pn_q_badge_set_dec(const cJSON *j, pn_q_badge_set_t *o);

/* 对方打开了名片页，或者回递了名片。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_BADGE_EVT_HAS_xxx */
    bool opened;
    pn_m_peer_t peer;
} pn_q_badge_evt_t;
#define PN_Q_BADGE_EVT_HAS_OPENED (1ULL << 0)
#define PN_Q_BADGE_EVT_HAS_PEER (1ULL << 1)

const char *pn_q_badge_evt_dec(const cJSON *j, pn_q_badge_evt_t *o);

/* 一次说话的中间和最终结果。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_AI_PUT_HAS_xxx */
    char req_id[33];
    uint8_t phase;   /* pne_ai_phase_t */
    char say[361];   /* 识别出的原话 */
    char kicker[49];
    char head[97];
    char body[361];
    uint8_t n_btns; pn_m_btn_t btns[3];
    pn_m_btn_t link;
    bool keep;   /* 不自动收起 */
    bool undo;
    uint8_t record;   /* pne_rec_kind_t；要不要留进记录 */
    pn_m_action_t auto_;   /* 结果出来 1.6 秒后自动做，不用再按：亮出名片 */
    char err[49];
} pn_q_ai_put_t;
#define PN_Q_AI_PUT_HAS_SAY (1ULL << 0)
#define PN_Q_AI_PUT_HAS_KICKER (1ULL << 1)
#define PN_Q_AI_PUT_HAS_HEAD (1ULL << 2)
#define PN_Q_AI_PUT_HAS_BODY (1ULL << 3)
#define PN_Q_AI_PUT_HAS_BTNS (1ULL << 4)
#define PN_Q_AI_PUT_HAS_LINK (1ULL << 5)
#define PN_Q_AI_PUT_HAS_KEEP (1ULL << 6)
#define PN_Q_AI_PUT_HAS_UNDO (1ULL << 7)
#define PN_Q_AI_PUT_HAS_RECORD (1ULL << 8)
#define PN_Q_AI_PUT_HAS_AUTO (1ULL << 9)
#define PN_Q_AI_PUT_HAS_ERR (1ULL << 10)

const char *pn_q_ai_put_dec(const cJSON *j, pn_q_ai_put_t *o);

/* 接着从大数据通道发语音帧，会话号 = play_id。16 kHz 单声道 Opus。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_PLAY_BEGIN_HAS_xxx */
    uint8_t play_id;
    uint8_t kind;   /* pne_play_kind_t */
    char text[241];
} pn_q_play_begin_t;
#define PN_Q_PLAY_BEGIN_HAS_TEXT (1ULL << 0)

const char *pn_q_play_begin_dec(const cJSON *j, pn_q_play_begin_t *o);

/* 数据发完了；背夹放完缓冲后推 play_evt(done)。 */
typedef struct {
    uint8_t play_id;
} pn_q_play_end_t;

const char *pn_q_play_end_dec(const cJSON *j, pn_q_play_end_t *o);

/* App 远程开停、AI 听懂「开始录音」时用。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_REC_CTL_HAS_xxx */
    uint8_t do_;   /* pne_rec_do_t */
    char title[121];
    char event_id[33];
} pn_q_rec_ctl_t;
#define PN_Q_REC_CTL_HAS_TITLE (1ULL << 0)
#define PN_Q_REC_CTL_HAS_EVENT_ID (1ULL << 1)

const char *pn_q_rec_ctl_dec(const cJSON *j, pn_q_rec_ctl_t *o);

/* rec_ctl 的返回 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_R_REC_CTL_HAS_xxx */
    char id[33];
    uint8_t state;   /* pne_rec_state_t */
} pn_r_rec_ctl_t;
#define PN_R_REC_CTL_HAS_ID (1ULL << 0)
#define PN_R_REC_CTL_HAS_STATE (1ULL << 1)

cJSON *pn_r_rec_ctl_enc(const pn_r_rec_ctl_t *i);

/* 按时间倒序。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_REC_LIST_HAS_xxx */
    uint8_t kind;   /* pne_rec_kind_t */
    char cursor[33];
    uint8_t limit;
} pn_q_rec_list_t;
#define PN_Q_REC_LIST_HAS_KIND (1ULL << 0)
#define PN_Q_REC_LIST_HAS_CURSOR (1ULL << 1)

const char *pn_q_rec_list_dec(const cJSON *j, pn_q_rec_list_t *o);

/* rec_list 的返回 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_R_REC_LIST_HAS_xxx */
    const cJSON *items;   /* rec[10]，逐个用 pn_m_rec_dec 解 */
    char next[33];
} pn_r_rec_list_t;
#define PN_R_REC_LIST_HAS_NEXT (1ULL << 0)

cJSON *pn_r_rec_list_enc(const pn_r_rec_list_t *i);

/* 一场录音的段和标记，多了就翻页。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_REC_GET_HAS_xxx */
    char id[33];
    uint16_t seg_from;
    uint16_t mark_from;
} pn_q_rec_get_t;
#define PN_Q_REC_GET_HAS_SEG_FROM (1ULL << 0)
#define PN_Q_REC_GET_HAS_MARK_FROM (1ULL << 1)

const char *pn_q_rec_get_dec(const cJSON *j, pn_q_rec_get_t *o);

/* rec_get 的返回 */
typedef struct {
    pn_m_rec_t rec;
    const cJSON *segs;   /* segment[60]，逐个用 pn_m_segment_dec 解 */
    const cJSON *marks;   /* mark[40]，逐个用 pn_m_mark_dec 解 */
    bool more;
} pn_r_rec_get_t;

cJSON *pn_r_rec_get_enc(const pn_r_rec_get_t *i);

/* 手机已经收到并校验过这一段。只有全部确认过的录音才允许被自动清理。 */
typedef struct {
    char id[33];
    uint16_t seg;
    uint32_t crc32;
} pn_q_rec_ack_t;

const char *pn_q_rec_ack_dec(const cJSON *j, pn_q_rec_ack_t *o);

/* rec_ack 的返回 */
typedef struct {
    uint16_t acked;
} pn_r_rec_ack_t;

cJSON *pn_r_rec_ack_enc(const pn_r_rec_ack_t *i);

typedef struct {
    char id[33];
    char title[121];
} pn_q_rec_rename_t;

const char *pn_q_rec_rename_dec(const cJSON *j, pn_q_rec_rename_t *o);

/* 默认进回收站。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_REC_REMOVE_HAS_xxx */
    char id[33];
    bool hard;
} pn_q_rec_remove_t;
#define PN_Q_REC_REMOVE_HAS_HARD (1ULL << 0)

const char *pn_q_rec_remove_dec(const cJSON *j, pn_q_rec_remove_t *o);

/* 手机告诉背夹：在传、在转写、在总结、没整理成。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_REC_STATE_PUT_HAS_xxx */
    char id[33];
    uint8_t state;   /* pne_rec_state_t */
    uint8_t pct;
    char err[49];
} pn_q_rec_state_put_t;
#define PN_Q_REC_STATE_PUT_HAS_PCT (1ULL << 0)
#define PN_Q_REC_STATE_PUT_HAS_ERR (1ULL << 1)

const char *pn_q_rec_state_put_dec(const cJSON *j, pn_q_rec_state_put_t *o);

/* 三句话和会后待办。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_MINUTES_PUT_HAS_xxx */
    char id[33];
    uint32_t rev;
    char title[121];
    uint8_t n_lines; char lines[3][241];
    uint8_t n_todos; pn_m_mtodo_t todos[5];
    uint16_t pages;
    uint16_t n_utt;   /* 全文一共几句 */
    const cJSON *spks;   /* spk[8]，逐个用 pn_m_spk_dec 解 */
} pn_q_minutes_put_t;
#define PN_Q_MINUTES_PUT_HAS_N_UTT (1ULL << 0)
#define PN_Q_MINUTES_PUT_HAS_SPKS (1ULL << 1)

const char *pn_q_minutes_put_dec(const cJSON *j, pn_q_minutes_put_t *o);

/* 全文的一页。 */
typedef struct {
    char id[33];
    uint32_t rev;
    uint16_t page;
    uint16_t pages;
    const cJSON *items;   /* utt[12]，逐个用 pn_m_utt_dec 解 */
} pn_q_text_put_t;

const char *pn_q_text_put_dec(const cJSON *j, pn_q_text_put_t *o);

/* 录音中的实时字幕，只显示不保存。 */
typedef struct {
    char id[33];
    char text[241];
    bool final;
} pn_q_caption_put_t;

const char *pn_q_caption_put_dec(const cJSON *j, pn_q_caption_put_t *o);

/* 背夹用自己的 Wi-Fi 把一段直接 PUT 到这个地址，一段一个地址。地址只放内存，不进日志。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_UPLOAD_TICKET_HAS_xxx */
    char id[33];
    uint16_t seg;
    char url[1025];
    char ctype[49];   /* 要带的 Content-Type；没有就不带 */
    int64_t expire;
} pn_q_upload_ticket_t;
#define PN_Q_UPLOAD_TICKET_HAS_CTYPE (1ULL << 0)

const char *pn_q_upload_ticket_dec(const cJSON *j, pn_q_upload_ticket_t *o);

/* 没连手机时说的备注，转成字以后写回背夹。按 ms 和 kind 找到那个标记；找不到就补一个。 */
typedef struct {
    char id[33];
    uint32_t ms;
    uint8_t kind;   /* pne_mark_kind_t */
    char text[241];
} pn_q_mark_put_t;

const char *pn_q_mark_put_dec(const cJSON *j, pn_q_mark_put_t *o);

/* 手机正开着录音页。开着时背夹每秒发 rec_level；断线自动当作关。 */
typedef struct {
    bool on;
} pn_q_rec_watch_t;

const char *pn_q_rec_watch_dec(const cJSON *j, pn_q_rec_watch_t *o);

/* fs_stat 的返回 */
typedef struct {
    pn_m_fs_info_t info;
} pn_r_fs_stat_t;

cJSON *pn_r_fs_stat_enc(const pn_r_fs_stat_t *i);

typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_FS_LIST_HAS_xxx */
    uint8_t kind;   /* pne_fs_kind_t */
    char cursor[49];
    uint8_t limit;
} pn_q_fs_list_t;
#define PN_Q_FS_LIST_HAS_CURSOR (1ULL << 0)

const char *pn_q_fs_list_dec(const cJSON *j, pn_q_fs_list_t *o);

/* fs_list 的返回 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_R_FS_LIST_HAS_xxx */
    const cJSON *items;   /* fs_item[16]，逐个用 pn_m_fs_item_dec 解 */
    char next[49];
} pn_r_fs_list_t;
#define PN_R_FS_LIST_HAS_NEXT (1ULL << 0)

cJSON *pn_r_fs_list_enc(const pn_r_fs_list_t *i);

/* 默认进回收站，7 天后清。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_FS_REMOVE_HAS_xxx */
    uint8_t kind;   /* pne_fs_kind_t */
    uint8_t n_ids; char ids[20][49];
    bool hard;
} pn_q_fs_remove_t;
#define PN_Q_FS_REMOVE_HAS_HARD (1ULL << 0)

const char *pn_q_fs_remove_dec(const cJSON *j, pn_q_fs_remove_t *o);

/* fs_remove 的返回 */
typedef struct {
    uint16_t n;
    uint32_t freed_kb;
} pn_r_fs_remove_t;

cJSON *pn_r_fs_remove_enc(const pn_r_fs_remove_t *i);

/* 从回收站拿回。 */
typedef struct {
    uint8_t n_ids; char ids[20][49];
} pn_q_fs_restore_t;

const char *pn_q_fs_restore_dec(const cJSON *j, pn_q_fs_restore_t *o);

/* fs_restore 的返回 */
typedef struct {
    uint16_t n;
} pn_r_fs_restore_t;

cJSON *pn_r_fs_restore_enc(const pn_r_fs_restore_t *i);

/* dry=true 只算会删什么。只删已确认在手机里的声音，文字留着。 */
typedef struct {
    bool dry;
} pn_q_fs_clean_t;

const char *pn_q_fs_clean_dec(const cJSON *j, pn_q_fs_clean_t *o);

/* fs_clean 的返回 */
typedef struct {
    uint16_t n;
    uint32_t freed_kb;
} pn_r_fs_clean_t;

cJSON *pn_r_fs_clean_enc(const pn_r_fs_clean_t *i);

/* 慢操作，办完推 op_done。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_FS_CHECK_HAS_xxx */
    bool repair;
} pn_q_fs_check_t;
#define PN_Q_FS_CHECK_HAS_REPAIR (1ULL << 0)

const char *pn_q_fs_check_dec(const cJSON *j, pn_q_fs_check_t *o);

/* fs_check 的返回 */
typedef struct {
    uint32_t op_id;
} pn_r_fs_check_t;

cJSON *pn_r_fs_check_enc(const pn_r_fs_check_t *i);

/* fs_format 的返回 */
typedef struct {
    uint32_t op_id;
} pn_r_fs_format_t;

cJSON *pn_r_fs_format_enc(const pn_r_fs_format_t *i);

/* 让电脑只读取走录音。要在背夹屏上按 ✓。 */
typedef struct {
    bool on;
} pn_q_usb_drive_t;

const char *pn_q_usb_drive_dec(const cJSON *j, pn_q_usb_drive_t *o);

/* usb_drive 的返回 */
typedef struct {
    uint32_t op_id;
} pn_r_usb_drive_t;

cJSON *pn_r_usb_drive_enc(const pn_r_usb_drive_t *i);

/* 打开后背夹从大数据通道发文件帧。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_FILE_OPEN_HAS_xxx */
    uint8_t src;   /* pne_xfer_src_t */
    char id[49];
    char file[33];   /* 只认名字，不认路径 */
    uint32_t off;
} pn_q_file_open_t;
#define PN_Q_FILE_OPEN_HAS_OFF (1ULL << 0)

const char *pn_q_file_open_dec(const cJSON *j, pn_q_file_open_t *o);

/* file_open 的返回 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_R_FILE_OPEN_HAS_xxx */
    uint8_t xfer;
    uint32_t size;
    uint32_t crc32;
} pn_r_file_open_t;
#define PN_R_FILE_OPEN_HAS_CRC32 (1ULL << 0)

cJSON *pn_r_file_open_enc(const pn_r_file_open_t *i);

/* 每收满一个窗口回一次；背夹据此往下发。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_XFER_ACK_HAS_xxx */
    uint8_t xfer;
    uint32_t off;
    uint32_t crc32;
} pn_q_xfer_ack_t;
#define PN_Q_XFER_ACK_HAS_CRC32 (1ULL << 0)

const char *pn_q_xfer_ack_dec(const cJSON *j, pn_q_xfer_ack_t *o);

typedef struct {
    uint8_t xfer;
} pn_q_xfer_abort_t;

const char *pn_q_xfer_abort_dec(const cJSON *j, pn_q_xfer_abort_t *o);

/* App 知道的通话状态：安卓电话、云端代接、模拟来电都用它。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_CALL_PUT_HAS_xxx */
    char call_id[33];
    uint8_t backend;   /* pne_call_backend_t */
    uint8_t phase;   /* pne_call_phase_t */
    char name[49];
    char number[33];
    char label[49];   /* 对来意的猜测 */
    uint8_t brain;   /* pne_call_by_t */
    uint8_t by;   /* pne_call_by_t */
    uint8_t reason;   /* pne_call_reason_t */
    uint16_t can;   /* 能做什么，位的含义见 docs/02-协议.md 第 10 节 */
    uint32_t handoff_ms;
    int64_t started;
    uint32_t dur_ms;
    uint8_t repeat;   /* 几分钟内第几次打来 */
    bool demo;   /* 模拟来电，屏上固定写「演示」 */
} pn_q_call_put_t;
#define PN_Q_CALL_PUT_HAS_NAME (1ULL << 0)
#define PN_Q_CALL_PUT_HAS_NUMBER (1ULL << 1)
#define PN_Q_CALL_PUT_HAS_LABEL (1ULL << 2)
#define PN_Q_CALL_PUT_HAS_BRAIN (1ULL << 3)
#define PN_Q_CALL_PUT_HAS_BY (1ULL << 4)
#define PN_Q_CALL_PUT_HAS_REASON (1ULL << 5)
#define PN_Q_CALL_PUT_HAS_HANDOFF_MS (1ULL << 6)
#define PN_Q_CALL_PUT_HAS_STARTED (1ULL << 7)
#define PN_Q_CALL_PUT_HAS_DUR_MS (1ULL << 8)
#define PN_Q_CALL_PUT_HAS_REPEAT (1ULL << 9)
#define PN_Q_CALL_PUT_HAS_DEMO (1ULL << 10)

const char *pn_q_call_put_dec(const cJSON *j, pn_q_call_put_t *o);

/* 一句字幕。同 seq 再发就是更新。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_CALL_LINE_HAS_xxx */
    char call_id[33];
    uint16_t seq;
    uint8_t who;   /* pne_call_who_t */
    char text[241];
    bool partial;
    char st[13];
} pn_q_call_line_t;
#define PN_Q_CALL_LINE_HAS_PARTIAL (1ULL << 0)
#define PN_Q_CALL_LINE_HAS_ST (1ULL << 1)

const char *pn_q_call_line_dec(const cJSON *j, pn_q_call_line_t *o);

/* 打字模式下的三条候选。deadline_ms 是剩余时间。 */
typedef struct {
    char call_id[33];
    uint16_t turn;
    uint8_t n_options; char options[3][97];
    uint32_t deadline_ms;
} pn_q_call_options_t;

const char *pn_q_call_options_dec(const cJSON *j, pn_q_call_options_t *o);

/* 对方有急事，请你接。 */
typedef struct {
    char call_id[33];
    char reason[121];
    uint32_t deadline_ms;
} pn_q_call_alert_t;

const char *pn_q_call_alert_dec(const cJSON *j, pn_q_call_alert_t *o);

/* 通话后的摘要。背夹存进记录。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_CALL_SUMMARY_HAS_xxx */
    char call_id[33];
    char rec_id[33];
    char name[49];
    char label[49];
    char outcome[49];
    uint8_t n_lines; char lines[3][241];
    uint8_t n_todos; pn_m_ctodo_t todos[3];
    uint32_t dur_ms;
} pn_q_call_summary_t;
#define PN_Q_CALL_SUMMARY_HAS_NAME (1ULL << 0)
#define PN_Q_CALL_SUMMARY_HAS_LABEL (1ULL << 1)
#define PN_Q_CALL_SUMMARY_HAS_OUTCOME (1ULL << 2)
#define PN_Q_CALL_SUMMARY_HAS_TODOS (1ULL << 3)

const char *pn_q_call_summary_dec(const cJSON *j, pn_q_call_summary_t *o);

/* 手机执行接听、拒接等命令的结果。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_CALL_CMD_DONE_HAS_xxx */
    char call_id[33];
    uint8_t cmd;   /* pne_call_cmd_t */
    bool ok;
    char err[49];
} pn_q_call_cmd_done_t;
#define PN_Q_CALL_CMD_DONE_HAS_ERR (1ULL << 0)

const char *pn_q_call_cmd_done_dec(const cJSON *j, pn_q_call_cmd_done_t *o);

/* wifi_scan 的返回 */
typedef struct {
    uint32_t op_id;
} pn_r_wifi_scan_t;

cJSON *pn_r_wifi_scan_enc(const pn_r_wifi_scan_t *i);

/* wifi_list 的返回 */
typedef struct {
    pn_m_net_t net;
    uint8_t n_saved; pn_m_ap_t saved[5];
} pn_r_wifi_list_t;

cJSON *pn_r_wifi_list_enc(const pn_r_wifi_list_t *i);

/* 存下并连接。密码不进日志、不回读。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_WIFI_SET_HAS_xxx */
    char ssid[33];
    char psk[65];
    bool hidden;
} pn_q_wifi_set_t;
#define PN_Q_WIFI_SET_HAS_PSK (1ULL << 0)
#define PN_Q_WIFI_SET_HAS_HIDDEN (1ULL << 1)

const char *pn_q_wifi_set_dec(const cJSON *j, pn_q_wifi_set_t *o);

typedef struct {
    char ssid[33];
} pn_q_wifi_del_t;

const char *pn_q_wifi_del_dec(const cJSON *j, pn_q_wifi_del_t *o);

/* 在同一个 Wi-Fi 下开一条加密直连，传大文件用。 */
typedef struct {
    uint16_t ttl_s;
} pn_q_lan_open_t;

const char *pn_q_lan_open_dec(const cJSON *j, pn_q_lan_open_t *o);

/* lan_open 的返回 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_R_LAN_OPEN_HAS_xxx */
    uint8_t st;   /* pne_lan_st_t */
    char ip[17];
    uint16_t port;
    uint8_t sid[16];
} pn_r_lan_open_t;
#define PN_R_LAN_OPEN_HAS_IP (1ULL << 0)
#define PN_R_LAN_OPEN_HAS_PORT (1ULL << 1)
#define PN_R_LAN_OPEN_HAS_SID (1ULL << 2)

cJSON *pn_r_lan_open_enc(const pn_r_lan_open_t *i);

/* 录音中、电量不到 30% 又没接电源时拒绝。签名对 sha256、目标和版本。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_OTA_BEGIN_HAS_xxx */
    uint8_t target;   /* pne_ota_target_t */
    char ver[25];
    uint32_t size;
    uint8_t sha256[32];
    uint8_t kid;
    uint8_t sig[64];
    uint32_t off;
} pn_q_ota_begin_t;
#define PN_Q_OTA_BEGIN_HAS_OFF (1ULL << 0)

const char *pn_q_ota_begin_dec(const cJSON *j, pn_q_ota_begin_t *o);

/* ota_begin 的返回 */
typedef struct {
    uint8_t xfer;
    uint32_t off;
} pn_r_ota_begin_t;

cJSON *pn_r_ota_begin_enc(const pn_r_ota_begin_t *i);

/* 校验整包，成功后推 ota_evt(ready)。 */
typedef struct {
    uint8_t target;   /* pne_ota_target_t */
} pn_q_ota_end_t;

const char *pn_q_ota_end_dec(const cJSON *j, pn_q_ota_end_t *o);

/* ota_end 的返回 */
typedef struct {
    uint32_t op_id;
} pn_r_ota_end_t;

cJSON *pn_r_ota_end_enc(const pn_r_ota_end_t *i);

/* 按整套或按项跑。结果逐项推。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_DIAG_START_HAS_xxx */
    uint8_t suite;   /* pne_diag_suite_t */
    uint8_t n_ids; char ids[24][33];
} pn_q_diag_start_t;
#define PN_Q_DIAG_START_HAS_SUITE (1ULL << 0)
#define PN_Q_DIAG_START_HAS_IDS (1ULL << 1)

const char *pn_q_diag_start_dec(const cJSON *j, pn_q_diag_start_t *o);

/* diag_start 的返回 */
typedef struct {
    uint32_t run;
    uint16_t n;
} pn_r_diag_start_t;

cJSON *pn_r_diag_start_enc(const pn_r_diag_start_t *i);

/* 要人看的项，回答看到或没看到。 */
typedef struct {
    char id[33];
    bool ok;
} pn_q_diag_human_t;

const char *pn_q_diag_human_dec(const cJSON *j, pn_q_diag_human_t *o);

/* 上一次的完整结果。 */
typedef struct {
    uint16_t from;
} pn_q_diag_last_t;

const char *pn_q_diag_last_dec(const cJSON *j, pn_q_diag_last_t *o);

/* diag_last 的返回 */
typedef struct {
    int64_t at;
    const cJSON *items;   /* diag_item[12]，逐个用 pn_m_diag_item_dec 解 */
    bool more;
} pn_r_diag_last_t;

cJSON *pn_r_diag_last_enc(const pn_r_diag_last_t *i);

/* 拉埋点。 */
typedef struct {
    uint32_t since;
    uint8_t limit;
} pn_q_evt_pull_t;

const char *pn_q_evt_pull_dec(const cJSON *j, pn_q_evt_pull_t *o);

/* evt_pull 的返回 */
typedef struct {
    const cJSON *items;   /* evt[30]，逐个用 pn_m_evt_dec 解 */
    uint32_t next;
    uint32_t lost;
} pn_r_evt_pull_t;

cJSON *pn_r_evt_pull_enc(const pn_r_evt_pull_t *i);

/* crash_get 的返回 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_R_CRASH_GET_HAS_xxx */
    bool found;
    char why[97];
    char task[25];
    char pc[17];
    char ver[25];
    int64_t at;
    uint32_t size;
} pn_r_crash_get_t;
#define PN_R_CRASH_GET_HAS_WHY (1ULL << 0)
#define PN_R_CRASH_GET_HAS_TASK (1ULL << 1)
#define PN_R_CRASH_GET_HAS_PC (1ULL << 2)
#define PN_R_CRASH_GET_HAS_VER (1ULL << 3)
#define PN_R_CRASH_GET_HAS_AT (1ULL << 4)
#define PN_R_CRASH_GET_HAS_SIZE (1ULL << 5)

cJSON *pn_r_crash_get_enc(const pn_r_crash_get_t *i);

/* fac_info 的返回 */
typedef struct {
    char device_id[17];
    char sn[33];
    char hw[17];
    char mac_c6[21];
    bool locked;
    pn_m_fw_t fw;
} pn_r_fac_info_t;

cJSON *pn_r_fac_info_enc(const pn_r_fac_info_t *i);

/* 写设备 ID 和设备密钥，只能写一次。密钥不回读、不进日志。 */
typedef struct {
    char device_id[17];
    char sn[33];
    char hw[17];
    uint8_t secret[32];
} pn_q_fac_write_t;

const char *pn_q_fac_write_dec(const cJSON *j, pn_q_fac_write_t *o);

/* fac_write 的返回 */
typedef struct {
    uint8_t info_mac[32];
} pn_r_fac_write_t;

cJSON *pn_r_fac_write_enc(const pn_r_fac_write_t *i);

/* 模拟按键。锁定后不可用。 */
typedef struct {
    char key[9];   /* left right ai */
    uint16_t ms;
} pn_q_fac_key_t;

const char *pn_q_fac_key_dec(const cJSON *j, pn_q_fac_key_t *o);

/* 模拟手指点一下或划一下，物理像素。屏和触摸没装也能操作界面、跑自动化测试。锁定后不可用。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_Q_FAC_TAP_HAS_xxx */
    uint16_t x;
    uint16_t y;
    uint16_t x2;
    uint16_t y2;
    uint16_t ms;
} pn_q_fac_tap_t;
#define PN_Q_FAC_TAP_HAS_X2 (1ULL << 0)
#define PN_Q_FAC_TAP_HAS_Y2 (1ULL << 1)
#define PN_Q_FAC_TAP_HAS_MS (1ULL << 2)

const char *pn_q_fac_tap_dec(const cJSON *j, pn_q_fac_tap_t *o);

/* fac_shot 的返回 */
typedef struct {
    uint8_t xfer;
    uint16_t w;
    uint16_t h;
    uint32_t size;
} pn_r_fac_shot_t;

cJSON *pn_r_fac_shot_enc(const pn_r_fac_shot_t *i);

/* ---------- 推送（背夹 → App）。对象数组字段的 cJSON 所有权交给返回值 ---------- */
#define PN_PUSH_ACK  1   /* 要手机确认 */
#define PN_PUSH_KEEP 2   /* 断线时留在发件箱 */
#define PN_P_STATE_FLAGS 0
/* 连上时、有变化时、每 10 分钟各发一次。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_STATE_HAS_xxx */
    uint32_t boot_id;
    uint8_t boot_why;   /* pne_boot_why_t */
    uint32_t up_s;
    uint8_t batt;
    uint16_t batt_mv;
    bool ext_power;
    bool low;
    int32_t temp;
    bool screen;
    pn_m_net_t net;
    pn_m_fs_info_t fs;
    pn_m_fw_t fw;
    char rec[33];   /* 正在录的那场 */
    bool ancs;
    bool time_ok;
    pn_m_revs_t revs;
    uint16_t pending;   /* 没确认送达的消息数 */
} pn_p_state_t;
#define PN_P_STATE_HAS_TEMP (1ULL << 0)
#define PN_P_STATE_HAS_REC (1ULL << 1)

cJSON *pn_p_state_enc(const pn_p_state_t *i);

#define PN_P_SETTINGS_CHG_FLAGS 1
/* 在背夹上改了设置。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_SETTINGS_CHG_HAS_xxx */
    pn_m_settings_t set;
    pn_m_call_cfg_t call;
} pn_p_settings_chg_t;
#define PN_P_SETTINGS_CHG_HAS_SET (1ULL << 0)
#define PN_P_SETTINGS_CHG_HAS_CALL (1ULL << 1)

cJSON *pn_p_settings_chg_enc(const pn_p_settings_chg_t *i);

#define PN_P_TIME_REQ_FLAGS 0
/* 时间丢了。 */
typedef struct {
    char why[25];
} pn_p_time_req_t;

cJSON *pn_p_time_req_enc(const pn_p_time_req_t *i);

#define PN_P_POKE_FLAGS 0
/* 叫醒后台的 App 办一件事。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_POKE_HAS_xxx */
    uint8_t why;   /* pne_poke_why_t */
    char act_id[33];
} pn_p_poke_t;
#define PN_P_POKE_HAS_ACT_ID (1ULL << 0)

cJSON *pn_p_poke_enc(const pn_p_poke_t *i);

#define PN_P_OP_DONE_FLAGS 1
/* 慢操作的结果。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_OP_DONE_HAS_xxx */
    uint32_t op_id;
    char op[25];
    bool ok;
    char err[49];
    char text[121];
} pn_p_op_done_t;
#define PN_P_OP_DONE_HAS_ERR (1ULL << 0)
#define PN_P_OP_DONE_HAS_TEXT (1ULL << 1)

cJSON *pn_p_op_done_enc(const pn_p_op_done_t *i);

#define PN_P_REJECT_EVT_FLAGS 0
/* 有陌生手机想连。 */
typedef struct {
    uint16_t n;
    int64_t at;
} pn_p_reject_evt_t;

cJSON *pn_p_reject_evt_enc(const pn_p_reject_evt_t *i);

#define PN_P_RESET_NOTIFY_FLAGS 1
/* 恢复出厂前告诉手机。 */
typedef struct {
    pn_m_ended_t ended;
} pn_p_reset_notify_t;

cJSON *pn_p_reset_notify_enc(const pn_p_reset_notify_t *i);

#define PN_P_TODO_OP_FLAGS 3
/* 在背夹上改了待办，带改完的整条。断线时存着，连上后补发。 */
typedef struct {
    char op_id[33];
    pn_m_todo_t todo;
    char what[13];   /* add done reopen later edit del reminded */
} pn_p_todo_op_t;

cJSON *pn_p_todo_op_enc(const pn_p_todo_op_t *i);

#define PN_P_CARD_ACK_FLAGS 3
/* 办、不办、先放着是三种不同的结果。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_CARD_ACK_HAS_xxx */
    char id[33];
    uint32_t rev;
    uint8_t key;   /* pne_card_key_t */
    char chip[25];
    int64_t at;
    uint8_t via;   /* pne_via_t */
} pn_p_card_ack_t;
#define PN_P_CARD_ACK_HAS_CHIP (1ULL << 0)

cJSON *pn_p_card_ack_enc(const pn_p_card_ack_t *i);

#define PN_P_ACT_DO_FLAGS 1
/* 用户要办一件事。act_id 去重：手机见过的直接回旧结果。断线时不发也不留，卡还在，连上后由用户再按一次。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_ACT_DO_HAS_xxx */
    char act_id[33];
    uint8_t run;   /* pne_run_t */
    char card_id[33];
    char ref[33];
    char arg[65];
    uint8_t n_chips; char chips[4][25];
    bool confirmed;
    int64_t at;
} pn_p_act_do_t;
#define PN_P_ACT_DO_HAS_CARD_ID (1ULL << 0)
#define PN_P_ACT_DO_HAS_REF (1ULL << 1)
#define PN_P_ACT_DO_HAS_ARG (1ULL << 2)
#define PN_P_ACT_DO_HAS_CHIPS (1ULL << 3)

cJSON *pn_p_act_do_enc(const pn_p_act_do_t *i);

#define PN_P_BADGE_SHOW_FLAGS 0
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_BADGE_SHOW_HAS_xxx */
    bool on;
    bool tapped;   /* 有手机靠近了 NFC */
    int64_t at;
} pn_p_badge_show_t;
#define PN_P_BADGE_SHOW_HAS_TAPPED (1ULL << 0)

cJSON *pn_p_badge_show_enc(const pn_p_badge_show_t *i);

#define PN_P_AI_BEGIN_FLAGS 1
/* 接着从大数据通道发语音帧，会话号 = stream。listen 和 caption 不受 60 秒上限。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_AI_BEGIN_HAS_xxx */
    char req_id[33];
    uint8_t stream;
    uint8_t kind;   /* pne_voice_kind_t */
    char page[17];
    char card_id[33];
    char event_id[33];
    char todo_id[33];
    char act_id[33];   /* 眼前是哪一单车、哪一次比价 */
    char call_id[33];
    char rec_id[33];
    uint32_t rec_ms;
    int64_t at;
} pn_p_ai_begin_t;
#define PN_P_AI_BEGIN_HAS_PAGE (1ULL << 0)
#define PN_P_AI_BEGIN_HAS_CARD_ID (1ULL << 1)
#define PN_P_AI_BEGIN_HAS_EVENT_ID (1ULL << 2)
#define PN_P_AI_BEGIN_HAS_TODO_ID (1ULL << 3)
#define PN_P_AI_BEGIN_HAS_ACT_ID (1ULL << 4)
#define PN_P_AI_BEGIN_HAS_CALL_ID (1ULL << 5)
#define PN_P_AI_BEGIN_HAS_REC_ID (1ULL << 6)
#define PN_P_AI_BEGIN_HAS_REC_MS (1ULL << 7)

cJSON *pn_p_ai_begin_enc(const pn_p_ai_begin_t *i);

#define PN_P_AI_END_FLAGS 1
typedef struct {
    char req_id[33];
    uint32_t ms;
    bool cancelled;
} pn_p_ai_end_t;

cJSON *pn_p_ai_end_enc(const pn_p_ai_end_t *i);

#define PN_P_AI_UNDO_FLAGS 1
typedef struct {
    char req_id[33];
} pn_p_ai_undo_t;

cJSON *pn_p_ai_undo_enc(const pn_p_ai_undo_t *i);

#define PN_P_PLAY_EVT_FLAGS 0
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_PLAY_EVT_HAS_xxx */
    uint8_t play_id;
    uint8_t st;   /* pne_play_st_t */
    uint16_t lost;
} pn_p_play_evt_t;
#define PN_P_PLAY_EVT_HAS_LOST (1ULL << 0)

cJSON *pn_p_play_evt_enc(const pn_p_play_evt_t *i);

#define PN_P_REC_EVT_FLAGS 3
/* 开始、结束、恢复、改名、删除后各发一次。 */
typedef struct {
    pn_m_rec_t rec;
} pn_p_rec_evt_t;

cJSON *pn_p_rec_evt_enc(const pn_p_rec_evt_t *i);

#define PN_P_REC_SEG_FLAGS 0
/* 封好了一段，可以来拿。 */
typedef struct {
    char id[33];
    pn_m_segment_t seg;
} pn_p_rec_seg_t;

cJSON *pn_p_rec_seg_enc(const pn_p_rec_seg_t *i);

#define PN_P_REC_MARK_FLAGS 0
typedef struct {
    char id[33];
    pn_m_mark_t mark;
} pn_p_rec_mark_t;

cJSON *pn_p_rec_mark_enc(const pn_p_rec_mark_t *i);

#define PN_P_REC_LEVEL_FLAGS 0
/* 每秒一次，只在 rec_watch(on=true) 以后发。 */
typedef struct {
    char id[33];
    uint32_t ms;
    int32_t db;
} pn_p_rec_level_t;

cJSON *pn_p_rec_level_enc(const pn_p_rec_level_t *i);

#define PN_P_TEXT_NEED_FLAGS 0
/* 背夹翻到了没有的一页。 */
typedef struct {
    char id[33];
    uint16_t page;
} pn_p_text_need_t;

cJSON *pn_p_text_need_enc(const pn_p_text_need_t *i);

#define PN_P_MTODO_ADD_FLAGS 3
/* 把会后待办转进待办。 */
typedef struct {
    char id[33];
    uint8_t n_idx; uint8_t idx[5];
} pn_p_mtodo_add_t;

cJSON *pn_p_mtodo_add_enc(const pn_p_mtodo_add_t *i);

#define PN_P_UPLOAD_DONE_FLAGS 1
/* Wi-Fi 直传一段的结果。 */
typedef struct {
    char id[33];
    uint16_t seg;
    bool ok;
    int32_t code;
} pn_p_upload_done_t;

cJSON *pn_p_upload_done_enc(const pn_p_upload_done_t *i);

#define PN_P_FS_EVT_FLAGS 0
typedef struct {
    pn_m_fs_info_t info;
} pn_p_fs_evt_t;

cJSON *pn_p_fs_evt_enc(const pn_p_fs_evt_t *i);

#define PN_P_XFER_ACK_FLAGS 0
/* 背夹收文件时（升级包）每收满半个窗口回一次，手机据此往下发。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_XFER_ACK_HAS_xxx */
    uint8_t xfer;
    uint32_t off;
    uint32_t crc32;
} pn_p_xfer_ack_t;
#define PN_P_XFER_ACK_HAS_CRC32 (1ULL << 0)

cJSON *pn_p_xfer_ack_enc(const pn_p_xfer_ack_t *i);

#define PN_P_XFER_END_FLAGS 0
/* 这次传输发完或断了。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_XFER_END_HAS_xxx */
    uint8_t xfer;
    bool ok;
    uint32_t size;
    uint32_t crc32;
    char err[49];
} pn_p_xfer_end_t;
#define PN_P_XFER_END_HAS_ERR (1ULL << 0)

cJSON *pn_p_xfer_end_enc(const pn_p_xfer_end_t *i);

#define PN_P_CALL_EVT_FLAGS 1
/* 背夹自己知道的来电（iPhone 通知）。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_CALL_EVT_HAS_xxx */
    char call_id[33];
    uint8_t backend;   /* pne_call_backend_t */
    uint8_t phase;   /* pne_call_phase_t */
    char name[49];
    char app[49];
    uint8_t by;   /* pne_call_by_t */
    uint8_t reason;   /* pne_call_reason_t */
    int64_t at;
    uint32_t dur_ms;
} pn_p_call_evt_t;
#define PN_P_CALL_EVT_HAS_NAME (1ULL << 0)
#define PN_P_CALL_EVT_HAS_APP (1ULL << 1)
#define PN_P_CALL_EVT_HAS_BY (1ULL << 2)
#define PN_P_CALL_EVT_HAS_REASON (1ULL << 3)
#define PN_P_CALL_EVT_HAS_DUR_MS (1ULL << 4)

cJSON *pn_p_call_evt_enc(const pn_p_call_evt_t *i);

#define PN_P_CALL_CMD_FLAGS 1
/* 用户在背夹上按了什么。 */
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_CALL_CMD_HAS_xxx */
    char call_id[33];
    uint8_t cmd;   /* pne_call_cmd_t */
    char arg[241];
    uint8_t n_idx; uint8_t idx[3];
    bool drop;   /* 拒接时让 AI 只说一句就挂 */
} pn_p_call_cmd_t;
#define PN_P_CALL_CMD_HAS_ARG (1ULL << 0)
#define PN_P_CALL_CMD_HAS_IDX (1ULL << 1)
#define PN_P_CALL_CMD_HAS_DROP (1ULL << 2)

cJSON *pn_p_call_cmd_enc(const pn_p_call_cmd_t *i);

#define PN_P_WIFI_EVT_FLAGS 0
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_WIFI_EVT_HAS_xxx */
    pn_m_net_t net;
    const cJSON *scan;   /* ap[16]，逐个用 pn_m_ap_dec 解 */
} pn_p_wifi_evt_t;
#define PN_P_WIFI_EVT_HAS_SCAN (1ULL << 0)

cJSON *pn_p_wifi_evt_enc(const pn_p_wifi_evt_t *i);

#define PN_P_OTA_EVT_FLAGS 0
typedef struct {
    uint64_t has;   /* 第 n 位 = 下面 PN_P_OTA_EVT_HAS_xxx */
    uint8_t target;   /* pne_ota_target_t */
    uint8_t st;   /* pne_ota_st_t */
    uint8_t pct;
    char ver[25];
    char err[49];
} pn_p_ota_evt_t;
#define PN_P_OTA_EVT_HAS_VER (1ULL << 0)
#define PN_P_OTA_EVT_HAS_ERR (1ULL << 1)

cJSON *pn_p_ota_evt_enc(const pn_p_ota_evt_t *i);

#define PN_P_DIAG_ITEM_FLAGS 0
typedef struct {
    uint32_t run;
    uint16_t i;
    uint16_t n;
    pn_m_diag_item_t item;
} pn_p_diag_item_t;

cJSON *pn_p_diag_item_enc(const pn_p_diag_item_t *i);

#define PN_P_DIAG_DONE_FLAGS 1
typedef struct {
    uint32_t run;
    uint16_t pass;
    uint16_t fail;
    uint16_t absent;
    uint16_t skip;
    uint16_t human;
    uint32_t ms;
} pn_p_diag_done_t;

cJSON *pn_p_diag_done_enc(const pn_p_diag_done_t *i);

#define PN_P_EVT_BATCH_FLAGS 1
/* 攒够 30 条或 10 分钟发一次。 */
typedef struct {
    uint32_t from;
    const cJSON *items;   /* evt[30]，逐个用 pn_m_evt_dec 解 */
} pn_p_evt_batch_t;

cJSON *pn_p_evt_batch_enc(const pn_p_evt_batch_t *i);

#ifdef __cplusplus
}
#endif
