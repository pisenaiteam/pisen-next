/*
 * pn_ui_int.h —— 写页面只需要包含这一个头文件。怎么加页面见 ../README.md。
 */
#pragma once
#include "pn_ui.h"
#include "pn_widgets.h"

/* update 的原因，可以叠加 */
enum { PN_WHY_FIRST = 1 /* 刚建好 */, PN_WHY_VM = 2 /* 这一页的数据变了 */, PN_WHY_SYS = 4 /* 时钟、电量、连接这些变了 */ };

/* 页面在框架里的表现 */
enum {
    PN_VF_TABBAR   = 1 << 0,   /* 四个菜单页：底下有菜单栏，左右划换页 */
    PN_VF_FADE     = 1 << 1,   /* 菜单栏后面垫一层黑渐变（列表页要，主页不要） */
    PN_VF_BACK     = 1 << 2,   /* 左缘右划 = 返回 */
    PN_VF_HOME     = 1 << 3,   /* 底边上推 = 回主页 */
    PN_VF_CC       = 1 << 4,   /* 顶边下拉 = 控制中心 */
    PN_VF_BANNER   = 1 << 5,   /* 录音、通话时顶上出一条 */
    PN_VF_NAV      = PN_VF_BACK | PN_VF_HOME | PN_VF_CC | PN_VF_BANNER,   /* 普通页面 */
    PN_VF_AI_SCRIM = 1 << 6,   /* 弹层：遮罩 78% */
    PN_VF_S_SCRIM  = 1 << 7,   /* 弹层：遮罩 62% */
    PN_VF_STILL    = 1 << 8,   /* 弹层：自己做进场动画 */
};

typedef struct pn_view pn_view_t;

/* 页面自己要跟手的上下拖动（主页面板）。坐标是逻辑像素；px_dy 是物理像素，跟手用它，免得一格一格跳 */
typedef enum { PN_DRAG_BEGIN = 0, PN_DRAG_MOVE, PN_DRAG_END } pn_drag_ph_t;
typedef enum { PN_DRAG_NO = 0, PN_DRAG_MINE, PN_DRAG_CC /* 这里往下拉当成顶边下拉 */ } pn_drag_rt_t;
typedef struct { pn_drag_ph_t ph; int x0, y0, dy, px_dy; } pn_drag_t;

typedef struct {
    const char *name;
    uint16_t flags;
    uint16_t st_size;                          /* 页面自己的状态，框架分配并清零 */
    uint32_t vm_off, vm_size;                  /* 用 PN_VM(home) 填 */
    void (*create)(pn_view_t *v);              /* 往 v->root 里建控件。这时候 v->vm 已经有数据 */
    void (*update)(pn_view_t *v, uint32_t why);
    void (*destroy)(pn_view_t *v);             /* 可空：控件和动画由框架删，这里只收自己开的定时器 */
    pn_drag_rt_t (*drag)(pn_view_t *v, const pn_drag_t *d);   /* 可空。只有 BEGIN 的返回值有用 */
} pn_view_def_t;

struct pn_view {
    const pn_view_def_t *def;
    lv_obj_t *root;                            /* 铺满全屏，透明的。页面后面就是黑的屏幕，弹层后面是遮罩 */
    const void *vm;                            /* 这一页数据的副本，到下次 update 前不变 */
    void *st;
    uint32_t why;
};

#define PN_VM(field) (uint32_t)offsetof(pn_model_t, field), (uint32_t)sizeof(((pn_model_t *)0)->field)
#define PN_VM_NONE 0, 0

const pn_sys_vm_t *pn_sys(void);               /* 整机状态的副本 */
bool pn_low_mem(void);
void pn_tabbar_shift(int permille);            /* 主页面板展开时把菜单栏沉下去：0 原位，1000 完全收走 */

/* pn_views.c：页面、弹层总表 */
const pn_view_def_t *pn_page_def(pn_page_t p);
const pn_view_def_t *pn_overlay_def(pn_overlay_t o);

/* 按着的这一下作废，松手不算点击。卡片在手指底下换了内容时调 */
void pn_touch_cancel(void);

/* ---------- 框架内部 ---------- */
pn_view_t *pn_live_page(void);
pn_view_t *pn_live_overlay(void);
const pn_nav_vm_t *pn_nav(void);
void pn_touch_attach(lv_display_t *disp);
void pn_touch_detach(void);
void pn_touch_guard(uint32_t ms);              /* 从现在起这么久之内按下的都不算 */
/* 手按着的时候换了页或弹层：这一下不算点击，滑到一半的手势也不认了。只是上面盖了张卡、底下面板正拖着的，让它拖完 */
void pn_touch_swapped(bool page);

typedef struct { lv_obj_t *box, *ic[4], *text[4], *badge, *num, *fade; int sel; } pn_tabbar_t;
void pn_tabbar_make(pn_tabbar_t *t, lv_obj_t *parent);
void pn_tabbar_set(pn_tabbar_t *t, pn_page_t page, int badge, bool fade);
extern const pn_page_t PN_TABS[4];

typedef struct { lv_obj_t *box, *arc, *text, *sub; uint8_t kind; } pn_holdfx_t;
void pn_holdfx_make(pn_holdfx_t *h, lv_obj_t *parent);
void pn_holdfx_set(pn_holdfx_t *h, const pn_hold_vm_t *vm);

typedef struct { lv_obj_t *box, *dot, *icon, *text; } pn_banner_t;
void pn_banner_make(pn_banner_t *b, lv_obj_t *parent);
void pn_banner_set(pn_banner_t *b, const pn_sys_vm_t *s, bool show);
