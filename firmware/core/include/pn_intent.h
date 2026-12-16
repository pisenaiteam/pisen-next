/*
 * pn_intent.h —— 界面把用户的触摸操作变成「意图」，投给核心。
 * 界面不改任何业务状态，也不自己决定下一页是什么。
 */
#pragma once
#include "pn_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PN_IN_NONE = 0,

    /* 导航 */
    PN_IN_TOUCH,          /* 有触摸（按下、移动）。只用来重置熄屏计时，熄屏时 = 点亮 */
    PN_IN_GO,             /* a = pn_page_t；s = 对象 id（可空） */
    PN_IN_BACK,           /* 左缘右划，等同右键 */
    PN_IN_HOME,           /* 底边上推 */
    PN_IN_TAB,            /* a = -1 上一个菜单页，1 下一个；或 a = 100 + pn_page_t 直接去 */
    PN_IN_SHEET,          /* 主页面板吸附到 a = pn_sheet_t */
    PN_IN_CC,             /* 控制中心：a = 1 打开，0 关 */
    PN_IN_CC_SUB,         /* a = pn_cc_sub_t */
    PN_IN_OV_CLOSE,       /* 点遮罩、点「好」 */
    PN_IN_SCROLL_END,     /* 列表滚到底，要下一页。a = pn_page_t */

    /* 弹层和卡片通用按钮：按当前弹层解释 */
    PN_IN_PRIMARY,        /* 白钮，等同左键 */
    PN_IN_SECONDARY,      /* 次钮 */
    PN_IN_BTN,            /* a = 第几个按钮（AI 结果卡、操作面板） */
    PN_IN_LINK,           /* AI 结果卡、对话里的链接；s = 对话 id（在对话里时） */
    PN_IN_CHIP,           /* a = 第几个条件 */
    PN_IN_UNDO,           /* 当前能撤销的那件事 */

    /* 推送卡 */
    PN_IN_CARD_OPEN,      /* s = 卡 id */
    PN_IN_CARD_YES,       /* s = 卡 id；消息页右侧小钮 */

    /* 日程、待办 */
    PN_IN_DAY,            /* a = 相对今天的天数 */
    PN_IN_ITEM_OPEN,      /* s = 日程或待办 id：出操作面板 */
    PN_IN_ITEM_ACT,       /* s = id；行右边那个动作胶囊 */
    PN_IN_TODO_TOGGLE,    /* s = id */
    PN_IN_TODO_SNOOZE,    /* s = id；a = pn_snooze_t */
    PN_IN_TODO_DELETE,    /* s = id */
    PN_IN_FOLD,           /* a = 0 跟进中，1 已完成：展开或收起 */

    /* 听记、记录 */
    PN_IN_REC_START,
    PN_IN_REC_STOP,
    PN_IN_REC_MARK,       /* 点屏幕任意处 */
    PN_IN_REC_FILTER,     /* a = -1 全部，或 pn_rec_kind_t */
    PN_IN_REC_OPEN,       /* s = id */
    PN_IN_REC_TEXT,       /* s = id；看全文 */
    PN_IN_REC_TEXT_PAGE,  /* a = 页 */
    PN_IN_REC_TODOS,      /* 会后待办全部转进待办 */
    PN_IN_REC_RESUME,     /* 5 秒内「撤销 · 继续录」 */
    PN_IN_REC_PLAY,       /* s = id；a = 1 放，0 停 */
    PN_IN_REC_SEEK,       /* a = 毫秒 */
    PN_IN_REC_SEND,       /* s = id；发到手机 */
    PN_IN_REC_DELETE,     /* s = id */
    PN_IN_REC_RETRY,      /* s = id；重新整理 */

    /* 叫车、比价 */
    PN_IN_RIDE_OPEN,
    PN_IN_PRICE_PICK,     /* a = 第几个方案 */
    PN_IN_PRICE_DIRECT,   /* 只看直飞 开 / 关 */

    /* 名片 */
    PN_IN_BADGE_SHOW,     /* 亮出名片 */
    PN_IN_SHOWCARD,       /* 给对方看：a = pn_showcard_t；0 收起 */

    /* 电话 */
    PN_IN_CALL_ANSWER, PN_IN_CALL_REJECT, PN_IN_CALL_HANDOFF, PN_IN_CALL_HANGUP,
    PN_IN_CALL_TAKEOVER, PN_IN_CALL_LISTEN, PN_IN_CALL_SPEAKER,
    PN_IN_CALL_SAY,       /* a = 第几条候选 */
    PN_IN_CALL_TODO, PN_IN_CALL_BACK, PN_IN_CALL_DISMISS,

    /* 设置 */
    PN_IN_SET_TOGGLE,     /* a = pn_set_id_t */
    PN_IN_SET_VALUE,      /* a = pn_set_id_t；b = 值 */
    PN_IN_WIFI_SCAN, PN_IN_WIFI_JOIN /* s = 名字 */, PN_IN_WIFI_FORGET,

    /* 存储 */
    PN_IN_FS_KIND,        /* a = pn_fs_kind_t */
    PN_IN_FS_CLEAN,       /* 先出确认卡 */
    PN_IN_FS_REPAIR, PN_IN_FS_USB,
    PN_IN_FS_DELETE, PN_IN_FS_RESTORE,   /* s = id */

    /* 电源、恢复出厂、自检、升级 */
    PN_IN_POWER_ASK, PN_IN_POWER_OFF, PN_IN_REBOOT,
    PN_IN_RESET_ASK,
    PN_IN_DIAG_START,     /* a = pn_diag_suite_t */
    PN_IN_DIAG_STOP,
    PN_IN_DIAG_HUMAN,     /* a = 1 看到了，0 没看到 */
    PN_IN_VERSION_TAP,    /* 连按 5 次版本号进自检 */

    PN_IN_COUNT
} pn_intent_type_t;

typedef enum { PN_SNOOZE_1H = 0, PN_SNOOZE_TONIGHT, PN_SNOOZE_TOMORROW, PN_SNOOZE_WEEK } pn_snooze_t;

typedef struct {
    pn_intent_type_t type;
    int32_t a, b;
    char    s[PN_S_NAME];
} pn_intent_t;

#ifdef __cplusplus
}
#endif
