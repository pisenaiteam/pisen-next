/*
 * pn_widgets.h —— 组件。坐标和尺寸参数都是逻辑像素（里面自己乘 1.6），文字宽高的返回值是物理像素的会写明。
 * 组件只管画，数据变了就再调一次 *_set；要发给核心的操作用 pn_on_tap 绑一条意图。
 */
#pragma once
#include "pn_text.h"
#include "pn_intent.h"

/* ---------- 盒子 ---------- */
lv_obj_t *pn_box(lv_obj_t *parent);                                   /* 空盒子：透明、不滚动、不吃触摸 */
lv_obj_t *pn_fill(lv_obj_t *parent, uint32_t color, int r);           /* 有底色和圆角的盒子 */
void pn_at(lv_obj_t *o, int x, int y, int w, int h);                  /* 位置和大小 */
void pn_pos(lv_obj_t *o, int x, int y);
void pn_show(lv_obj_t *o, bool on);
void pn_bg(lv_obj_t *o, uint32_t color);

/* 单行标签：垂直方向以 cy 为中线放。align：-1 左边贴 x，0 以 x 居中，1 右边贴 x */
void pn_mid(lv_obj_t *label, int x, int cy, int align);

/* ---------- 图标 ---------- */
lv_obj_t *pn_icon(lv_obj_t *parent, uint8_t ic, int size, uint32_t color);
void pn_icon_set(lv_obj_t *o, uint8_t ic);

/* ---------- 点一下发一条意图。重复调用 = 换成新的 ---------- */
void pn_on_tap(lv_obj_t *o, pn_intent_type_t type, int32_t a, const char *s);
void pn_off_tap(lv_obj_t *o);
void pn_send(pn_intent_type_t type, int32_t a, int32_t b, const char *s);

/* ---------- 按钮 ---------- */
typedef enum {
    PN_BTN_MAIN = 0,    /* 白底黑字 */
    PN_BTN_SUB,         /* 页面上的次钮：c2 底 */
    PN_BTN_OV,          /* 弹层里的次钮：c3 底（弹层自己是 c2，用 c2 看不出形状，调研 01 §6.5） */
    PN_BTN_LIGHT_MAIN,  /* 浅色卡里的主钮：黑底白字 */
    PN_BTN_LIGHT_SUB,   /* 浅色卡里的次钮 */
} pn_btn_kind_t;
lv_obj_t *pn_btn(lv_obj_t *parent, pn_btn_kind_t kind, pn_type_t type);
void pn_btn_set(lv_obj_t *btn, const pn_btn_vm_t *vm, uint8_t icon);  /* icon 0 = 没有；vm->on 为假画成灰的、点了没反应 */
int  pn_btn_w(lv_obj_t *btn);                                         /* 内容有多宽，不含左右内边 */

/* 一排两颗：主钮占剩下的宽度，次钮按字宽。label 空的那颗不画，另一颗占满。返回这一排的高度，两颗都没有 = 0 */
typedef struct { lv_obj_t *yes, *no; } pn_btns_t;
void pn_btns_make(pn_btns_t *b, lv_obj_t *parent, pn_btn_kind_t yes, pn_btn_kind_t no, pn_type_t type);
int  pn_btns_set(pn_btns_t *b, const pn_btn_vm_t *yes, const pn_btn_vm_t *no, int x, int y, int w, int h, int pad, int gap);

/* ---------- 条件胶囊：一行，放不下可以左右滑。点第 i 颗发 PN_IN_CHIP a = i（可改成别的意图） ---------- */
typedef enum { PN_CHIP_OV = 0 /* 弹层里 */, PN_CHIP_LIGHT /* 浅色卡里 */, PN_CHIP_PAGE /* 页面上 */ } pn_chip_kind_t;
typedef struct { lv_obj_t *row, *c[8]; uint8_t kind; pn_type_t type; int h; pn_intent_type_t intent; } pn_chips_t;
void pn_chips_make(pn_chips_t *c, lv_obj_t *parent, pn_chip_kind_t kind, int h);
int  pn_chips_set(pn_chips_t *c, const pn_chip_vm_t *vm, int n, int x, int y, int w);   /* 返回高度，n = 0 时 0 */

/* ---------- 气泡：圆角 24，靠说话人那个角 8 ---------- */
typedef enum { PN_BUB_AI = 0 /* 深底，左下角尖 */, PN_BUB_ME /* 浅底，右下角尖 */, PN_BUB_SUG /* 建议卡：浅底，左上角尖 */ } pn_bubble_kind_t;
lv_obj_t *pn_bubble(lv_obj_t *parent, pn_bubble_kind_t kind);

/* ---------- 列表行 432×84，pn_row_vm_t 的每一种都能画 ---------- */
#define PN_ROW_W 432
lv_obj_t *pn_row(lv_obj_t *parent);
/* 点整行发什么由 vm->arg 定（约定见 pn_model.h）：大于 0 = 去那一页，小于 0 = 直接发编号是 -arg 的意图，0 = 发 tap；
 * 都带 s = vm->id。开关行固定发 SET_TOGGLE，滑条行固定发 SET_VALUE，PLAIN 和分组标题点了没反应 */
void pn_row_set(lv_obj_t *row, const pn_row_vm_t *vm, pn_intent_type_t tap);
int  pn_row_h(const pn_row_vm_t *vm);                                 /* 逻辑高度：普通 84，滑条 96，分组标题 44 */

/* ---------- 只建看得见的行的长列表 ---------- */
typedef struct {
    int  (*height)(void *u, int i);                                   /* 第 i 行多高（逻辑像素） */
    uint8_t (*type)(void *u, int i);                                  /* 可空。同一类的行才互相顶替 */
    lv_obj_t *(*make)(lv_obj_t *list, uint8_t type, void *u);
    void (*bind)(lv_obj_t *row, int i, void *u);
} pn_vlist_ops_t;
lv_obj_t *pn_vlist(lv_obj_t *parent, const pn_vlist_ops_t *ops, void *u, int gap);
/* 数据变了就调。keep = 留在原来的滚动位置。head / tail：第一行上面、最后一行下面留多少 */
void pn_vlist_set(lv_obj_t *list, int n, int head, int tail, bool keep);
void pn_vlist_on_end(lv_obj_t *list, int32_t page);                   /* 滚到底发 PN_IN_SCROLL_END a = page，每次 set 以后最多一次 */
int  pn_vlist_alive(lv_obj_t *list);                                  /* 现在真正建着的行数（测试用） */

/* 通用列表：直接喂 pn_row_vm_t 数组。rows 要在列表活着期间一直有效（v->vm 里的就行） */
typedef struct { lv_obj_t *list; const pn_row_vm_t *rows; pn_intent_type_t tap; } pn_rows_t;
void pn_rows_make(pn_rows_t *r, lv_obj_t *parent, int y, int h, pn_intent_type_t tap);
void pn_rows_set(pn_rows_t *r, const pn_row_vm_t *rows, int n, int tail, bool keep);

/* ---------- 步骤条：圈 26、字 18。返回高度 ---------- */
typedef struct { lv_obj_t *box; struct { lv_obj_t *line, *ring, *mark, *spin, *label; } s[PN_MAX_STEPS]; } pn_steps_t;
void pn_steps_make(pn_steps_t *s, lv_obj_t *parent);
int  pn_steps_set(pn_steps_t *s, const pn_steps_vm_t *vm, int x, int y, int w);

/* ---------- 状态条：一行彩底，点 + 粗体 + 细字 + 箭头 ---------- */
typedef struct { lv_obj_t *box, *dot, *head, *text, *chev; } pn_status_t;
void pn_status_make(pn_status_t *s, lv_obj_t *parent, int x, int y, int w);
void pn_status_set(pn_status_t *s, uint8_t tone, const char *head, const char *text);

/* ---------- 小零件。会一直动的那几个（转圈、呼吸点、竖条、三个点、声波），藏起来会自己停，露出来接着动 ---------- */
lv_obj_t *pn_arc(lv_obj_t *parent, int size, int width, uint32_t color, uint32_t track);   /* 从 12 点开始顺时针的圆环进度 */
void pn_arc_set(lv_obj_t *o, int permille);
lv_obj_t *pn_spinner(lv_obj_t *parent, int size, int border, uint32_t color);      /* 一秒一圈 */
lv_obj_t *pn_dot(lv_obj_t *parent, int size, uint32_t color, bool breath);
lv_obj_t *pn_switch(lv_obj_t *parent);
void pn_switch_set(lv_obj_t *o, bool on);
lv_obj_t *pn_slider(lv_obj_t *parent, int w);                                      /* 0–100，拖动时边拖边发 */
void pn_slider_set(lv_obj_t *o, int pct, int32_t set_id);
lv_obj_t *pn_progress(lv_obj_t *parent, int w, int h, uint32_t color, uint32_t track);
void pn_progress_set(lv_obj_t *o, int permille);
lv_obj_t *pn_line_timer(lv_obj_t *parent, int w, uint32_t color);                  /* 倒计时线：越走越短 */
void pn_line_timer_set(lv_obj_t *o, int permille);
lv_obj_t *pn_bars(lv_obj_t *parent, int n, int w, int h, int gap, uint32_t color); /* 在听：几根竖条一起跳 */
void pn_bars_level(lv_obj_t *o, int level);                                        /* 跟着音量 0–100 变高变矮；不调就一直满幅 */
lv_obj_t *pn_think(lv_obj_t *parent, uint32_t color);                              /* 在想：三个点 */
lv_obj_t *pn_rings(lv_obj_t *parent, int cx, int cy, int size, uint32_t color);    /* 声波：从 AI 键那一侧往外扩的圆环 */
lv_obj_t *pn_qr(lv_obj_t *parent, int size, uint32_t dark, uint32_t light);
bool pn_qr_set(lv_obj_t *o, const char *text);
lv_obj_t *pn_wave(lv_obj_t *parent, int w, int h, uint32_t color);                 /* 录音波形 PN_WAVE_N 根 */
void pn_wave_set(lv_obj_t *o, const uint8_t lv[PN_WAVE_N]);

/* 撤销条：「已完成「确认物料清单」」 + 撤销 + 剩余时间线。text 空 = 收起 */
typedef struct { lv_obj_t *box, *text, *btn, *line; } pn_undo_t;
void pn_undo_make(pn_undo_t *u, lv_obj_t *parent, int y);
void pn_undo_set(pn_undo_t *u, const char *text, int permille);

/* ---------- 弹层底部的卡：左右下各离屏边 inset。内容从上往下摆完，再用总高收一次尾。
 * inset 用 PN_CARD_INSET（弹层卡，顶上自带小横杠，内容从 y = 24 开始）或 PN_SHEET_INSET（操作、关机这类面板） ---------- */
lv_obj_t *pn_ovcard(lv_obj_t *root, int inset, int r);
void pn_ovcard_fit(lv_obj_t *card, int inset, int h);

/* ---------- 动画 ---------- */
bool pn_motion(void);                                                  /* 「减少动态效果」没开 */
/* 从偏移 (dx,dy) 淡入到原位 */
void pn_enter(lv_obj_t *o, int dx, int dy, uint32_t ms, uint32_t delay);
void pn_anim_bezier(lv_anim_t *a, float x1, float y1, float x2, float y2);
