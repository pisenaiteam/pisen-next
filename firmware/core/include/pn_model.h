/*
 * pn_model.h —— 核心给界面的只读数据。
 *
 * 规则：
 * 1. 这里的文字都是「直接能上屏」的：日期、时长、单位、单复数都由核心拼好。界面只管排版和颜色。
 * 2. 界面只在 pn_ui_update() 里读它，读完就把要用的抄进控件，不许留指针。
 * 3. 每一页的数据只有在那一页（或那个弹层）开着时才保证是新的。
 * 4. rev 每改一次加一；页面、弹层各有自己的 rev，界面靠它判断要不要重画。
 */
#pragma once
#include "pn_types.h"
#include "pn_intent.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ================= 页面和弹层 ================= */

typedef enum {
    PN_PG_NONE = 0,
    PN_PG_BOOT,          /* 开机动画 */
    PN_PG_DOWN,          /* 正在关机 */
    PN_PG_ONBOARD,       /* 首次引导 */
    PN_PG_PAIR,          /* 配对与绑定 */
    PN_PG_HOME,          /* 主页 */
    PN_PG_INBOX,         /* 消息 */
    PN_PG_INBOX_DONE,    /* 已处理 */
    PN_PG_AGENDA,        /* 我的 */
    PN_PG_RECORDS,       /* 记录 */
    PN_PG_RECORD,        /* 记录详情 */
    PN_PG_MEET,          /* 会议纪要入口 */
    PN_PG_REC,           /* 录音中 */
    PN_PG_MINUTES,       /* 三句话（刚录完） */
    PN_PG_TEXT,          /* 听记全文 */
    PN_PG_APPS,          /* 总览 */
    PN_PG_SETTINGS,      /* 设置 */
    PN_PG_ACCOUNT,       /* 设备与账号 */
    PN_PG_WIFI,          /* 网络 */
    PN_PG_CALL_SET,      /* 来电设置 */
    PN_PG_STORAGE,       /* 存储 */
    PN_PG_FILES,         /* 文件列表（某一类） */
    PN_PG_ABOUT,         /* 关于 */
    PN_PG_DIAG,          /* 硬件自检 */
    PN_PG_OTA,           /* 正在升级 */
    PN_PG_BADGE,         /* 我的名片 */
    PN_PG_SHOWCARD,      /* 给对方看：大名片或录音告知牌 */
    PN_PG_CALL,          /* 通话全屏：来电、转给 AI、代接中、请你接、旁听、摘要 */
    PN_PG_AOD,           /* 熄屏常显 */
    PN_PG_NOTICE,        /* 整屏提示：电量太低、过热、录音盘交给电脑了 */
    PN_PG_COUNT
} pn_page_t;

typedef enum {
    PN_OV_NONE = 0,
    PN_OV_CARD,          /* 推送卡 */
    PN_OV_JOIN,          /* 入会进度 */
    PN_OV_RIDE,          /* 叫车 */
    PN_OV_PRICE,         /* 比价 */
    PN_OV_AI,            /* 说话与结果 */
    PN_OV_CC,            /* 控制中心 */
    PN_OV_ACT,           /* 日程、待办的操作 */
    PN_OV_CONFIRM,       /* 通用确认：关机、恢复出厂、清理、格式化、删除、连电脑 */
    PN_OV_REJECT,        /* 拒绝了陌生手机 */
    PN_OV_COUNT
} pn_overlay_t;

typedef enum { PN_TR_NONE = 0, PN_TR_PUSH, PN_TR_POP, PN_TR_UP, PN_TR_FADE, PN_TR_ZOOM, PN_TR_WAKE } pn_trans_t;
typedef enum { PN_SHEET_MIN = 0, PN_SHEET_MID, PN_SHEET_MAX } pn_sheet_t;
typedef enum { PN_CC_MAIN = 0, PN_CC_WIFI, PN_CC_PHONE } pn_cc_sub_t;
typedef enum { PN_SHOW_NONE = 0, PN_SHOW_BADGE, PN_SHOW_REC } pn_showcard_t;

/* 一行字用什么颜色。具体色值在 ui/pn_theme.h */
typedef enum { PN_TONE_T1 = 0, PN_TONE_T2, PN_TONE_T3, PN_TONE_ACCENT, PN_TONE_OK, PN_TONE_WARN, PN_TONE_DANGER } pn_tone_t;

/* 图标名。图标文件在 ui/icons，按这个枚举编号 */
typedef enum {
    PN_IC_NONE = 0, PN_IC_MSG, PN_IC_HOME, PN_IC_CHECK, PN_IC_DOC, PN_IC_VIDEO, PN_IC_CAR, PN_IC_PLANE,
    PN_IC_CARD, PN_IC_PHONE, PN_IC_MIC, PN_IC_LINK, PN_IC_LOCK, PN_IC_NFC, PN_IC_SHIELD, PN_IC_RESET,
    PN_IC_WIFI, PN_IC_IPHONE, PN_IC_SUN, PN_IC_VOL, PN_IC_GEAR, PN_IC_MOON, PN_IC_BELL, PN_IC_CAL,
    PN_IC_CHEV, PN_IC_CHEV_UP, PN_IC_MORE, PN_IC_PLAY, PN_IC_PAUSE, PN_IC_TRASH, PN_IC_FOLDER, PN_IC_DISK,
    PN_IC_USB, PN_IC_WARN, PN_IC_OK, PN_IC_CLOSE, PN_IC_CLOCK, PN_IC_PIN, PN_IC_SPARK, PN_IC_POWER,
    PN_IC_CHIP, PN_IC_STAR, PN_IC_BOLT, PN_IC_NAV, PN_IC_UPLOAD, PN_IC_BT,
    PN_IC_COUNT
} pn_icon_t;

/* ================= 小零件 ================= */

typedef struct { char label[PN_S_SHORT]; bool on; bool danger; } pn_btn_vm_t;          /* label 空 = 没有这颗；on = 能点，为假画成灰的、点了没反应 */
typedef struct { char label[PN_S_NAME]; bool sel; } pn_chip_vm_t;

typedef enum { PN_STEP_TODO = 0, PN_STEP_NOW, PN_STEP_DONE, PN_STEP_WARN } pn_step_st_t;
typedef struct { uint8_t n; struct { char label[PN_S_SHORT]; uint8_t st; } s[PN_MAX_STEPS]; } pn_steps_vm_t;

/* 通用列表行：记录、设置、文件、自检、网络都用它 */
typedef enum { PN_ROW_PLAIN = 0, PN_ROW_NAV /* 右边箭头 */, PN_ROW_SWITCH, PN_ROW_VALUE, PN_ROW_SLIDER, PN_ROW_HEADER } pn_row_kind_t;
typedef struct {
    char      id[PN_S_NAME];
    uint8_t   kind;                 /* pn_row_kind_t */
    uint8_t   icon;                 /* pn_icon_t */
    uint8_t   tone;                 /* 副文案的颜色 */
    bool      on;                   /* 开关 */
    uint8_t   pct;                  /* 滑条、进度 0–100 */
    int16_t   arg;                  /* 交回给意图的 a（设置项编号等）。设置类列表里 NAV、VALUE 行点了发什么：
                                     * > 0 = PN_IN_GO，a = 页；< 0 = 直接发编号是 -arg 的意图（关机、恢复出厂、版本号）；
                                     * 0 = 这一页自己的意图（网络页和控制中心是 PN_IN_WIFI_JOIN，s = id） */
    char      badge[8];             /* 图标块里的字：「纪」「通」 */
    char      title[PN_S_TITLE];
    char      sub[PN_S_HINT];
    char      value[PN_S_NAME];
} pn_row_vm_t;

/* ================= 整机 ================= */

typedef struct {
    char    clock[8];               /* "14:05"；没对过时为 "--:--" */
    char    date[PN_S_NAME];        /* "周四 11月26日" */
    uint8_t batt;                   /* 0–100 */
    bool    ext_power, low_batt;
    bool    linked;                 /* 手机连着且会话已校验 */
    bool    bound;
    bool    wifi_up;
    bool    dnd, night;
    bool    reduce_motion;
    bool    recording;
    char    rec_clock[12];          /* "12:34" 或 "1:02:03" */
    bool    in_call;
    char    call_clock[12];
    uint8_t screen;                 /* pn_screen_t */
    uint8_t bri, vol;
    char    chip[PN_S_SHORT];       /* 右上角小标：「未连手机」「电量 12%」；空 = 不显示 */
    uint8_t inbox_n;                /* 菜单栏「消息」角标 */
    uint32_t caps;                  /* 第 n 位 = pn_cap_t n */
} pn_sys_vm_t;

typedef struct {
    pn_page_t    page;
    pn_overlay_t ov;
    pn_trans_t   trans;             /* 进这一页用什么动画 */
    uint32_t     page_seq;          /* 换页就加一：界面据此重建 */
    uint32_t     ov_seq;            /* 换弹层就加一 */
    bool         dark_under;        /* 从熄屏里唤起的：弹层后面全黑 */
    bool         touch_lock;        /* 给对方看时锁触摸 */
} pn_nav_vm_t;

/* 按住圆环（左下角） */
typedef enum { PN_HOLD_NONE = 0, PN_HOLD_REC, PN_HOLD_STOP, PN_HOLD_CANCEL, PN_HOLD_RESET, PN_HOLD_BLOCKED } pn_hold_t;
typedef struct {
    uint8_t  kind;                  /* pn_hold_t */
    uint8_t  key;                   /* pn_key_t */
    uint16_t permille;              /* 圆环进度 0–1000 */
    char     text[PN_S_NAME];       /* 「松开 · 开始录音」 */
    char     sub[PN_S_NAME];
} pn_hold_vm_t;

/* ================= 各页 ================= */

typedef struct {
    uint32_t rev;
    uint8_t  step;                  /* 0–4 */
    bool     learned;               /* 这一步已经学会 */
    bool     can_skip;
    char     title[PN_S_HEAD], body[PN_S_HINT], tip[PN_S_HINT], btn[PN_S_SHORT];
} pn_onboard_vm_t;

typedef enum {
    PN_PAIR_UNBOUND = 0, PN_PAIR_FOUND, PN_PAIR_PASSKEY, PN_PAIR_VERIFY, PN_PAIR_ANCS, PN_PAIR_TEST,
    PN_PAIR_DONE, PN_PAIR_UNBINDING, PN_PAIR_PENDING, PN_PAIR_RESET, PN_PAIR_FAILED,
} pn_pair_st_t;
typedef struct {
    uint32_t rev;
    uint8_t  st;                    /* pn_pair_st_t */
    uint8_t  icon;
    char     kicker[PN_S_NAME], title[PN_S_HEAD], body[PN_S_LINE], foot[PN_S_HINT];
    char     device_id[17], qr[PN_S_URL];
    char     code[8];               /* "482913"，界面中间加空 */
    bool     code_ok_here;          /* 背夹这边已确认 */
    bool     busy;                  /* 转圈 */
    pn_steps_vm_t steps;
    pn_btn_vm_t yes, no;
} pn_pair_vm_t;

/* 主页 */
typedef struct {
    char    id[PN_S_ID];
    uint8_t who;                    /* 0 助理 1 我 2 系统小字 */
    bool    undone;
    char    at[8];
    char    head[PN_S_HEAD], text[PN_S_BODY], link[PN_S_SHORT];
} pn_talk_vm_t;

typedef struct {
    uint32_t rev;
    uint8_t  sheet;                 /* pn_sheet_t */
    /* 有单时的状态行 */
    bool     has_status; uint8_t status_tone; char status_head[PN_S_NAME], status_text[PN_S_HEAD];
    char     pill[PN_S_HEAD];       /* 收起档的胶囊 */
    char     info[PN_S_HINT];       /* 助理气泡：事实 */
    bool     has_card;              /* 有建议卡 */
    char     card_id[PN_S_ID], say[PN_S_HINT];
    pn_btn_vm_t yes, no;
    uint8_t  n_chips; pn_chip_vm_t chips[PN_MAX_CHIPS];
    char     meta[PN_S_HEAD];       /* 「今天替你办了 2 件 · 往上拉看今天的对话」 */
    char     chat_head[PN_S_HEAD];  /* 展开档页头 */
    uint8_t  chat_tone;
    uint8_t  n_talk; pn_talk_vm_t talk[PN_MAX_TALK];   /* 旧的在前 */
    uint8_t  voice;                 /* 展开档里说话：0 没有 1 在听 2 在想 */
    char     heard[PN_S_LINE];
    char     chat_note[PN_S_HEAD];  /* 展开档里一直显示的一行小字「回答由 AI 生成，可能有错」（国家规定要标，docs/08 第 13 节） */
} pn_home_vm_t;

/* 消息 */
typedef struct {
    char    id[PN_S_ID];
    uint8_t sect;                   /* 0 建议 1 到点再提醒 2 错过的 3 已处理 */
    uint8_t icon, tone;
    char    tag[PN_S_SHORT];        /* 「现在」「今天」「参考」 */
    char    title[PN_S_HEAD], sub[PN_S_HEAD], btn[PN_S_SHORT];
} pn_inbox_row_t;
typedef struct {
    uint32_t rev;
    char     empty[PN_S_HEAD];      /* 没有建议时写什么 */
    char     done_line[PN_S_HEAD];  /* 「处理过 3 条 · 可回看」 */
    uint8_t  n; pn_inbox_row_t rows[PN_MAX_CARDS * 2];
} pn_inbox_vm_t;

/* 我的 */
typedef struct {
    char    id[PN_S_ID];
    bool    is_todo, done, past, now_line_before, important;
    uint8_t icon, tone;
    char    time[8], title[PN_S_TITLE], sub[PN_S_HINT], late[PN_S_SHORT], act[PN_S_SHORT], src[8];
} pn_agenda_row_t;
typedef struct {
    uint32_t rev;
    int8_t   day;                   /* 选中的是相对今天第几天 */
    char     count[PN_S_NAME];      /* 「1 件待办 · 3 个日程」 */
    char     synced[PN_S_NAME];     /* 没连手机时：「手机没连上 · 上次同步 14:00」 */
    char     now_text[PN_S_SHORT];  /* 「现在 14:05」 */
    struct { char wd[4], dd[4]; bool dot; int8_t off; } week[7];
    uint8_t  n; pn_agenda_row_t rows[48];
    uint16_t n_total;               /* 当天一共几条，超过 48 条时提示去手机看 */
    bool     track_open, done_open;
    uint8_t  n_track; struct { char id[PN_S_ID], title[PN_S_TITLE], hint[PN_S_HINT]; } track[PN_MAX_TRACKS];
    uint8_t  n_done;  struct { char id[PN_S_ID], title[PN_S_TITLE]; } done[24];
    char     empty[PN_S_HEAD], empty2[PN_S_HEAD];
    char     undo[PN_S_HEAD];       /* 「已完成「确认物料清单」」；空 = 没有撤销条 */
    uint16_t undo_permille;         /* 撤销倒计时剩余 */
} pn_agenda_vm_t;

/* 记录 */
typedef struct {
    uint32_t rev;
    int8_t   filter;                /* -1 全部 */
    uint16_t total;
    bool     more;
    char     empty[PN_S_HEAD];
    uint8_t  n; pn_row_vm_t rows[40];   /* id = 记录编号。翻过一段以后第一行是「看更近的」，id 是 newer，照样当一行点 */
} pn_records_vm_t;

typedef enum { PN_RK_MEETING = 0, PN_RK_MEMO, PN_RK_CHAT, PN_RK_CALL } pn_rec_kind_t;
typedef struct {
    uint32_t rev;
    char     id[PN_S_ID];
    uint8_t  kind;                  /* pn_rec_kind_t */
    char     kicker[PN_S_HEAD];     /* 「纪要 · 昨天 16:00 · 32 分钟」 */
    char     title[PN_S_TITLE];
    uint8_t  n_lines; char lines[3][PN_S_LINE];
    char     body[PN_S_BODY];       /* 闪记、对话的正文 */
    char     state[PN_S_HEAD];      /* 「正在整理…」「没整理成，原声在」；空 = 好了 */
    uint8_t  state_tone;
    bool     busy;
    pn_btn_vm_t main, alt;          /* 看全文 / 转成待办 / 重新整理 / 回拨 */
    bool     can_play, playing;
    uint32_t pos_ms, dur_ms;
    char     pos_text[12], dur_text[12];
    char     foot[PN_S_HEAD];       /* 最下面一行小字，有字就要画：「AI 生成 · …」是规定要标的；按了按钮以后几秒里是那一下的结果 */
} pn_record_vm_t;

typedef struct {
    uint32_t rev;
    char     left[PN_S_NAME];       /* 「还能录约 31 小时」 */
    bool     blocked; char why[PN_S_HEAD];
    bool     has_last; pn_row_vm_t last;
    char     btn[PN_S_SHORT];
    bool     low;                   /* 不到 2 小时：left 那行变橙（docs/03 G02） */
} pn_meet_vm_t;

#define PN_WAVE_N 36
typedef struct {
    uint32_t rev;
    char     title[PN_S_TITLE], clock[12];
    uint8_t  wave[PN_WAVE_N];       /* 0–100，最新的在最右 */
    uint16_t n_marks, n_notes;
    uint8_t  n_dots; struct { uint16_t permille; uint8_t note; } dots[40];   /* 时间线上的位置 */
    uint16_t now_permille;
    char     count[PN_S_HEAD];      /* 「1 处重点 · 0 条备注」 */
    char     caption[PN_S_LINE];    /* 没有字幕时为空 */
    char     warn[PN_S_HEAD];       /* 「还能录 15 分钟」 */
} pn_rec_vm_t;

typedef struct {
    uint32_t rev;
    char     id[PN_S_ID], kicker[PN_S_HEAD], title[PN_S_TITLE];
    bool     busy; char busy_text[PN_S_HEAD];
    uint8_t  n_lines; char lines[3][PN_S_LINE];
    char     full[PN_S_NAME];       /* 「看全文 · 8 句」；空 = 还没有 */
    pn_btn_vm_t todos, done;        /* 「转成待办 · 2」「完成」 */
    uint16_t undo_permille;         /* >0：显示「撤销 · 继续录」 */
} pn_minutes_vm_t;

typedef struct {
    uint32_t rev;
    char     id[PN_S_ID], kicker[PN_S_HEAD], title[PN_S_TITLE];
    uint16_t page, pages; bool loading; char note[PN_S_HEAD];       /* page 从 0 起。note：n = 0 时说为什么没有字 */
    uint8_t  n; struct { char at[12], who[PN_S_NAME], text[PN_S_BODY]; bool mark; } rows[12];
} pn_text_vm_t;

/* 通用列表页：总览、设置、账号、网络、来电设置、存储、文件、关于 */
#define PN_LIST_MAX 32
typedef struct {
    uint32_t rev;
    char     title[PN_S_NAME], sub[PN_S_HEAD], foot[PN_S_HEAD];
    bool     busy;
    uint8_t  n; pn_row_vm_t rows[PN_LIST_MAX];
    pn_btn_vm_t main;
} pn_list_vm_t;

typedef struct {
    uint32_t rev;
    char     left[PN_S_NAME];       /* 「还能录约 31 小时」 */
    uint16_t seg[4];                /* 录音、文字、待清理、空闲，千分比 */
    char     seg_text[4][PN_S_SHORT];
    char     unsynced[PN_S_HEAD];   /* 「12 场还没传到手机」 */
    char     err[PN_S_HEAD];
    bool     busy; char busy_text[PN_S_HEAD];   /* busy 时是正在做什么；不 busy 而有字 = 刚做完那件事的结果，几秒后自己清空 */
    uint8_t  n; pn_row_vm_t rows[8];/* 各类文件、清理、连电脑、最近删除 */
} pn_storage_vm_t;

typedef struct {
    uint32_t rev;
    bool     running;
    uint16_t done, total, pass, fail, absent, skip, human;
    char     title[PN_S_HEAD], now[PN_S_HEAD];
    bool     ask; char ask_text[PN_S_HINT]; uint8_t ask_kind;   /* ask_kind：界面要配合做什么，见 pn_diag_ask_t */
    uint8_t  n; pn_row_vm_t rows[PN_MAX_DIAG];
    pn_btn_vm_t main, alt;
} pn_diag_vm_t;
/* 自检要界面配合画的东西 */
typedef enum { PN_ASK_PLAIN = 0, PN_ASK_RED, PN_ASK_GREEN, PN_ASK_BLUE, PN_ASK_WHITE, PN_ASK_BLACK, PN_ASK_GRADIENT, PN_ASK_TOUCH_GRID, PN_ASK_KEYS } pn_diag_ask_t;

typedef struct {
    uint32_t rev;
    uint8_t  pct; char title[PN_S_HEAD], sub[PN_S_HEAD]; bool failed; pn_btn_vm_t main;
} pn_ota_vm_t;

typedef struct {
    uint32_t rev;
    bool     ready;                 /* 没做名片时为 false，显示 hint */
    char     hint[PN_S_HEAD];
    char     name[PN_S_NAME], org[PN_S_HEAD], title[PN_S_HEAD], url[PN_S_URL];
    char     strip_head[PN_S_HEAD], strip_sub[PN_S_HEAD]; uint8_t strip_tone;   /* 「王敏 回递了名片」 */
    char     foot[PN_S_HEAD];
} pn_badge_vm_t;

typedef struct {
    uint32_t rev;
    uint8_t  kind;                  /* pn_showcard_t */
    char     big[PN_S_NAME], clock[12], sub[PN_S_HEAD];
} pn_showcard_vm_t;

typedef struct {
    uint32_t rev;
    uint8_t  style;                 /* 0 平时 1 录音中 2 勿扰或夜间 3 通话中 */
    char     big[12], sub[PN_S_HEAD];
    int8_t   dx, dy;                /* 防烧屏位移，每分钟换 */
} pn_aod_vm_t;

typedef struct {
    uint32_t rev;
    uint8_t  icon, tone;
    char     title[PN_S_HEAD], body[PN_S_HINT]; pn_btn_vm_t main;
} pn_notice_vm_t;

/* 电话 */
typedef enum {
    PN_CS_NONE = 0, PN_CS_INCOMING, PN_CS_HANDOFF, PN_CS_AI, PN_CS_ALERT, PN_CS_TRANSFER,
    PN_CS_TALKING, PN_CS_LISTEN, PN_CS_SUMMARY,
} pn_call_scr_t;
typedef struct {
    uint32_t rev;
    uint8_t  scr;                   /* pn_call_scr_t */
    bool     demo;                  /* 固定显示「演示」 */
    char     name[PN_S_NAME], label[PN_S_HEAD], state[PN_S_HEAD]; uint8_t state_tone;
    uint16_t ring_permille;         /* 倒计时环；0 = 不画 */
    char     clock[12];
    uint16_t can;                   /* docs/02-协议.md 第 10 节 */
    uint8_t  n_lines; struct { uint8_t who; bool partial; char text[PN_S_LINE]; } lines[4];
    uint8_t  n_opts; char opts[3][PN_S_HEAD]; uint16_t opts_permille;
    uint8_t  n_sum; char sum[3][PN_S_LINE];
    pn_btn_vm_t b1, b2, b3;         /* 从左到右、从主到次 */
    uint8_t  i1, i2, i3;            /* 对应的 pn_intent_type_t 相对 PN_IN_CALL_ANSWER 的偏移 */
    char     tip[PN_S_HEAD];        /* 左下角键位提示 */
} pn_call_vm_t;

/* ================= 弹层 ================= */

typedef struct {
    uint32_t rev;
    char     id[PN_S_ID]; uint8_t icon, tone;
    char     kicker[PN_S_HEAD], more[PN_S_SHORT];     /* 「助理 · 钉钉日历」「还有 2 件」 */
    char     title[PN_S_HEAD], body[PN_S_BODY];
    uint8_t  n_tl; struct { char t[8], label[PN_S_SHORT]; } tl[3];
    uint8_t  n_chips; pn_chip_vm_t chips[PN_MAX_CHIPS];
    pn_btn_vm_t yes, no;
    char     hint[PN_S_HINT];
} pn_card_vm_t;

typedef struct {
    uint32_t rev;
    char     kicker[PN_S_HEAD], title[PN_S_HEAD], body[PN_S_LINE], hint[PN_S_HINT];
    uint8_t  tone;
    pn_steps_vm_t steps;
    pn_btn_vm_t yes, no;
} pn_join_vm_t;

typedef struct {
    uint32_t rev;
    uint8_t  st;                    /* ride_st 枚举值（pn_proto_gen.h） */
    uint8_t  tone;
    bool     ask_cancel;            /* 正在问「要不要取消」 */
    char     kicker[PN_S_HEAD], title[PN_S_HEAD], big[PN_S_SHORT], big_unit[PN_S_NAME];
    char     body[PN_S_LINE], car[PN_S_HEAD], hint[PN_S_HINT];
    uint8_t  n_cells; struct { char k[PN_S_SHORT], v[PN_S_NAME]; } cells[3];
    uint8_t  n_chips; pn_chip_vm_t chips[PN_MAX_CHIPS];
    pn_steps_vm_t steps;
    pn_btn_vm_t yes, no;
} pn_ride_vm_t;

typedef struct {
    uint32_t rev;
    bool     handed, busy;
    char     kicker[PN_S_HEAD], title[PN_S_HEAD], body[PN_S_LINE], hint[PN_S_HINT];
    uint8_t  n; struct { char head[PN_S_NAME], sub[PN_S_HEAD], price[PN_S_SHORT]; bool rec, late; } rows[PN_MAX_FLIGHTS];
    bool     direct_only;
    pn_steps_vm_t steps;
    pn_btn_vm_t yes;
} pn_price_vm_t;

typedef enum { PN_AI_LISTEN = 0, PN_AI_THINK, PN_AI_RESULT, PN_AI_SHORT, PN_AI_OFFLINE, PN_AI_FAIL } pn_ai_phase_t;
typedef struct {
    uint32_t rev;
    uint8_t  phase;                 /* pn_ai_phase_t */
    bool     note;                  /* 录音中的会议备注 */
    uint8_t  level;                 /* 音量 0–100 */
    char     title[PN_S_NAME];      /* 「AI 在听…」 */
    char     say[PN_S_BODY];        /* 你说的话 */
    char     kicker[PN_S_NAME], head[PN_S_HEAD], body[PN_S_BODY], link[PN_S_HEAD]; uint8_t tone;
    pn_btn_vm_t btns[PN_MAX_BTNS];
    uint16_t left_permille;         /* 自动收起的倒计时；0 = 不自动收 */
    bool     can_undo;
} pn_ai_vm_t;

typedef struct {
    uint32_t rev;
    uint8_t  sub;                   /* pn_cc_sub_t */
    char     wifi[PN_S_ID], phone[PN_S_NAME], phone_sub[PN_S_HEAD];
    uint8_t  n; pn_row_vm_t rows[PN_MAX_WIFI + 3];    /* 网络子页 */
    bool     badge_ready;
} pn_cc_vm_t;

typedef struct {
    uint32_t rev;
    char     id[PN_S_ID], kicker[PN_S_HEAD], title[PN_S_TITLE], state[PN_S_HINT], hint[PN_S_HEAD];
    uint8_t  n; struct { uint8_t icon; pn_btn_vm_t b; } btns[6];
} pn_act_vm_t;

typedef struct {
    uint32_t rev;
    uint8_t  tone, icon;
    char     kicker[PN_S_NAME], title[PN_S_HEAD], body[PN_S_BODY], hint[PN_S_HEAD];
    pn_btn_vm_t yes, no;
    bool     hold;                  /* 要按住右键 5 秒才执行（恢复出厂） */
    uint16_t hold_permille; char hold_text[PN_S_NAME];
} pn_confirm_vm_t;

/* ================= 总表 ================= */

typedef struct pn_model {
    uint32_t     rev;
    pn_sys_vm_t  sys;
    pn_nav_vm_t  nav;
    pn_hold_vm_t hold;

    pn_onboard_vm_t  onboard;
    pn_pair_vm_t     pair;
    pn_home_vm_t     home;
    pn_inbox_vm_t    inbox;         /* 消息和已处理共用 */
    pn_agenda_vm_t   agenda;
    pn_records_vm_t  records;
    pn_record_vm_t   record;
    pn_meet_vm_t     meet;
    pn_rec_vm_t      rec;
    pn_minutes_vm_t  minutes;
    pn_text_vm_t     text;
    pn_list_vm_t     list;          /* 总览、设置、账号、网络、来电设置、文件、关于 */
    pn_storage_vm_t  storage;
    pn_diag_vm_t     diag;
    pn_ota_vm_t      ota;
    pn_badge_vm_t    badge;
    pn_showcard_vm_t showcard;
    pn_aod_vm_t      aod;
    pn_notice_vm_t   notice;
    pn_call_vm_t     call;

    pn_card_vm_t     card;
    pn_join_vm_t     join;
    pn_ride_vm_t     ride;
    pn_price_vm_t    price;
    pn_ai_vm_t       ai;
    pn_cc_vm_t       cc;
    pn_act_vm_t      act;
    pn_confirm_vm_t  confirm;       /* 通用确认和「拒绝陌生手机」共用 */
} pn_model_t;

/* ---------- 设置项编号：PN_IN_SET_TOGGLE / PN_IN_SET_VALUE 的 a，以及行的 arg ---------- */
typedef enum {
    PN_SET_NONE = 0,
    PN_SET_BRI, PN_SET_VOL, PN_SET_CALL_VOL, PN_SET_DND, PN_SET_NIGHT, PN_SET_AOD, PN_SET_AUTO_OFF,
    PN_SET_REDUCE, PN_SET_HAPTIC, PN_SET_SAY_REPLY, PN_SET_REC_SYNC, PN_SET_CAPTION, PN_SET_CLOUD_OK,
    PN_SET_AUTO_CLEAN, PN_SET_PUSH_JOIN, PN_SET_PUSH_RIDE, PN_SET_PUSH_PRICE, PN_SET_PUSH_TODO,
    PN_SET_CALL_POPUP, PN_SET_CALL_VIBRATE, PN_SET_CALL_WHEN, PN_SET_CALL_SEC, PN_SET_CALL_MISSED,
    PN_SET_WIFI_ON,
    PN_SET_COUNT
} pn_set_id_t;

#ifdef __cplusplus
}
#endif
