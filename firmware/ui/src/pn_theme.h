/*
 * pn_theme.h —— 颜色、字号、圆角、间距、动画时长。
 * 数值出自调研 01 §6（颜色 §6.1、字号 §6.3、间距 §6.4、组件 §6.5、动画 §6.6）。
 * 页面里不许写十六进制颜色和物理像素：颜色用这里的名字，长度一律 DP(逻辑像素)。
 */
#pragma once
#include "lvgl.h"
#include "pn_model.h"

/* ---------- 画布：逻辑 480×640，乘 1.6 是 768×1024（调研 01 §6.2） ---------- */
#define PN_W 480
#define PN_H 640
/* 负数也要对，所以用整除而不是移位；半个像素的误差肉眼看不出来 */
#define DP(x) ((int32_t)((x) * 8 / 5))
#define LP(px) ((int32_t)((px) * 5 / 8))

/* ---------- 颜色 ---------- */
#define PN_C_BG        0x000000
#define PN_C_T1        0xF5F5F7
#define PN_C_T2        0x98989F
#define PN_C_T3        0x5E5E66
#define PN_C_C1        0x111113   /* 卡片、列表行 */
#define PN_C_C2        0x1C1C1E   /* 控件、次钮、弹层底 */
#define PN_C_C3        0x2C2C2E   /* 按下、选中、弹层里的小格子 */
#define PN_C_LN        0x1F1F22   /* 分隔线、没走到的轨道 */
#define PN_C_A         0xFF5B3A   /* 只给录音、AI 在听、标记 */
#define PN_C_OR        0xF39A1C   /* 配对、名片图标，进行中的转圈 */
#define PN_C_OK        0x30D158
#define PN_C_AMB       0xFF9F0A
#define PN_C_BLU       0x6CB8FF
#define PN_C_DANGER    0xFF453A
#define PN_C_BLACK     0x000000   /* 白钮上的字 */
#define PN_C_WHITE     0xFFFFFF
#define PN_C_LIGHT     0xF2F2F4   /* 主页浅色建议卡 */
#define PN_C_LIGHT_T   0x0B0B0C
#define PN_C_LIGHT_2   0xE2E2E7   /* 浅色卡里的次钮、条件 */
#define PN_C_OK_BG     0x0E2A16
#define PN_C_AMB_BG    0x2E2006
#define PN_C_REC_BG    0x2A0D07
#define PN_C_CHIP_AMB  0x291902   /* amb 16% 叠在黑上，直接用纯色，省一次混合 */
#define PN_C_SW_OFF    0x39393D
#define PN_C_CK        0x48484A
#define PN_C_STEP      0x3A3833   /* 步骤条还没到的圈 */
#define PN_C_PAPER     0xF4F1EA
#define PN_C_PAPER_T   0x141312
#define PN_C_PAPER_2   0x6E6A62
#define PN_C_AOD       0x4C4A45
#define PN_C_AOD_REC   0x6A6660
#define PN_C_AOD_DOT   0x5A2316
#define PN_C_CC_ON     0x0A84FF
#define PN_C_TAB_ON    0x393A3B   /* 白 13% 叠在 c2 上 */
#define PN_C_HOLD_BG   0x24231F   /* 按住圆环的底轨 */
#define PN_C_HOLD_CAN  0x6E6A62
#define PN_C_HOLD_PW   0xEDEAE2

#define PN_OPA_SCRIM   179        /* 黑 70% */
#define PN_OPA_SCRIM_S 158        /* 操作、关机面板 62% */
#define PN_OPA_SCRIM_AI 199       /* AI 78% */

/* 核心给的 pn_tone_t → 颜色 */
uint32_t pn_tone(uint8_t tone);

/* ---------- 字样：名字 = 字号档 + 粗细。行高跟着用途走（调研 01 §6.3），18 是下限 ---------- */
typedef enum {
    PN_T_CAP = 0, PN_T_CAP_B,    /* 18：眉标、时间戳、提示、菜单栏字 */
    PN_T_SUB, PN_T_SUB_B,        /* 20：列表副行、胶囊、按钮小字 */
    PN_T_SUB_P,                  /* 20，行高 1.5：弹层正文、AI 结果正文 */
    PN_T_BODY, PN_T_BODY_B,      /* 22：列表标题、主页按钮、圆环字 */
    PN_T_BODY_P,                 /* 22，行高 1.45：三句话 */
    PN_T_MSG, PN_T_MSG_B,        /* 24，行高 1.35：主页两句话 */
    PN_T_T3, PN_T_T3_B,          /* 28：弹层标题、比价价格 */
    PN_T_T2_B,                   /* 30：页标题、「你说」、配对标题 */
    PN_T_T1_B,                   /* 38：消息页标题、名片姓名 */
    PN_T_NUM_M,                  /* 56：车还有几分钟、待付款金额 */
    PN_T_NUM_78, PN_T_NUM_96,    /* 主页时间、录音计时、配对码 */
    PN_T_NUM_100,                /* 常显里的录音计时 */
    PN_T_NUM_124,                /* 常显时间 */
    PN_T_NUM_XL,                 /* 150：朝外计时 */
    PN_T_COUNT
} pn_type_t;

/* ---------- 间距和圆角 ---------- */
#define PN_MARGIN      28    /* 左右安全边距：图标、按钮、文字不许比它更靠边，底色可以铺满 */
#define PN_LIST_X      24    /* 列表行左右 */
#define PN_CARD_INSET  12    /* 弹层卡离屏边 */
#define PN_SHEET_INSET 16    /* 底部面板离屏边 */
#define PN_GAP         10    /* 行间距 */
#define PN_TOUCH_MIN   60    /* 最小可点高度 */
#define PN_R_CARD      22
#define PN_R_ROW       20
#define PN_R_OV        32
#define PN_R_SHEET     30
#define PN_R_BUBBLE    24
#define PN_R_BUBBLE_S  8     /* 靠说话人那个角 */
#define PN_BTN_H       64
#define PN_ROW_H       84    /* 原型 76，字提到 18 以后加高（调研 01 §6.3） */
#define PN_TABBAR_H    62
#define PN_TABBAR_B    16    /* 离屏底 */

/* ---------- 动画（毫秒） ---------- */
#define PN_MS_PUSH     340
#define PN_MS_POP      300
#define PN_MS_UP       400
#define PN_MS_ZOOM     320
#define PN_MS_FADE     300
#define PN_MS_WAKE     500
#define PN_MS_RISE     400
#define PN_MS_SCRIM    100    /* 原型 250。遮罩每变一次就要重画整屏，短一点，后面就只剩卡片自己在动 */
#define PN_MS_AI_IN    450
#define PN_MS_SNAP     440
#define PN_MS_SPIN     1000
#define PN_MS_BREATH   1600
#define PN_MS_WAVE     1050

/* 屏是 RGB565，图形库直接砍掉低位：0x1C1C1E 会变成 (24,28,24)，深灰发绿、浅灰发粉。
 * 这里先四舍五入到最近的一档，再让灰色（红绿相等）的几个通道落在同一档上，看着才是中性的灰。
 * 暖灰（红比绿多 3 以上，像名片的纸色）不能这么拉，拉平了会发黄绿 */
static inline lv_color_t pn_c(uint32_t hex)
{
    int r = hex >> 16 & 255, g = hex >> 8 & 255, b = hex & 255;
    int r5 = (r * 31 + 127) / 255, g6 = (g * 63 + 127) / 255, b5 = (b * 31 + 127) / 255;
    if (LV_ABS(r - g) < 3) {
        g6 = (r5 * 63 + 15) / 31;
        if (LV_ABS(b - r) < 6) b5 = r5;
    }
    return lv_color_make((uint8_t)(r5 << 3 | r5 >> 2), (uint8_t)(g6 << 2 | g6 >> 4), (uint8_t)(b5 << 3 | b5 >> 2));
}
