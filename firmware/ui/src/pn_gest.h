/*
 * pn_gest.h —— 手势判定。纯计算，坐标是逻辑像素（阈值出自调研 01 §2.8，底边按 640 高改成 560）。
 *
 * 和原型的差别：原型松手才判，这里过线就判，手感更跟手。过线以后这次按压不再算点击。
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define PN_G_SLOP      10     /* 位移在这以内还算点按 */
#define PN_G_EDGE_X    56
#define PN_G_EDGE_TOP  70
#define PN_G_EDGE_BOT  560
#define PN_G_FAR       70     /* 换页、返回、回主页、下拉都要走这么远 */
#define PN_G_CLOSE     60     /* 往上推收起控制中心 */

typedef enum {
    PN_GE_NONE = 0, PN_GE_BACK, PN_GE_HOME, PN_GE_TAB_PREV, PN_GE_TAB_NEXT, PN_GE_CC_OPEN, PN_GE_CC_CLOSE,
    PN_GE_ASK,         /* 竖着拖起来了：问页面要不要，答复写回 pn_gest_answer */
    PN_GE_DRAG,        /* 归页面的拖动在继续 */
    PN_GE_DRAG_END,
} pn_ge_t;

/* 这一刻哪些手势有效。按下时由框架给 */
typedef struct { bool tabs, back, home, cc_open, cc_close, drag; } pn_gest_ctx_t;

typedef enum { PN_GS_IDLE = 0, PN_GS_OPEN /* 还没定 */, PN_GS_DRAG, PN_GS_DONE } pn_gs_t;
typedef struct {
    pn_gest_ctx_t ctx;
    uint8_t st;
    bool moved, asked, cc_any;
    int x0, y0, dx, dy;
} pn_gest_t;

void pn_gest_down(pn_gest_t *g, const pn_gest_ctx_t *ctx, int x, int y);
/* scrolling：列表已经在滚了，左右划换页让给它 */
pn_ge_t pn_gest_move(pn_gest_t *g, int x, int y, bool scrolling);
void pn_gest_answer(pn_gest_t *g, bool mine, bool cc);
pn_ge_t pn_gest_up(pn_gest_t *g);
