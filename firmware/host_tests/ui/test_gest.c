/* 手势判定和主页面板的算术：纯计算 */
#include "pn_test.h"
#include "pn_gest.h"
#include "pn_sheet.h"

static pn_gest_t g;

/* 一根手指从 (x0,y0) 走到 (x1,y1)，分 10 步；返回认出来的第一个手势 */
static pn_ge_t path(pn_gest_ctx_t c, int x0, int y0, int x1, int y1, bool scrolling)
{
    pn_ge_t first = PN_GE_NONE;
    pn_gest_down(&g, &c, x0, y0);
    for (int i = 1; i <= 10; i++) {
        pn_ge_t e = pn_gest_move(&g, x0 + (x1 - x0) * i / 10, y0 + (y1 - y0) * i / 10, scrolling);
        if (first != PN_GE_NONE) CHECK_INT(e, PN_GE_NONE);      /* 一次按压只认一个 */
        else first = e;
    }
    pn_ge_t up = pn_gest_up(&g);
    if (first != PN_GE_NONE) CHECK_INT(up, PN_GE_NONE);
    return first;
}
#define CTX(...) (pn_gest_ctx_t){ __VA_ARGS__ }

PN_TEST(tabs)
{
    pn_gest_ctx_t c = CTX(.tabs = true);
    CHECK_INT(path(c, 200, 300, 271, 300, false), PN_GE_TAB_PREV);
    CHECK_INT(path(c, 200, 300, 129, 300, false), PN_GE_TAB_NEXT);
    CHECK_INT(path(c, 200, 300, 270, 300, false), PN_GE_NONE);      /* 正好 70 不算 */
    CHECK_INT(path(c, 200, 300, 300, 380, false), PN_GE_NONE);      /* 斜着走：横向要超过纵向 1.3 倍 */
    CHECK_INT(path(c, 200, 300, 300, 370, false), PN_GE_TAB_PREV);
    CHECK_INT(path(c, 200, 300, 300, 300, true), PN_GE_NONE);       /* 列表已经在滚 */
    CHECK_INT(path(CTX(0), 200, 300, 400, 300, false), PN_GE_NONE);
}

PN_TEST(edges)
{
    CHECK_INT(path(CTX(.back = true), 55, 300, 126, 300, false), PN_GE_BACK);
    CHECK_INT(path(CTX(.back = true), 56, 300, 200, 300, false), PN_GE_NONE);     /* 不是从边上起的 */
    CHECK_INT(path(CTX(.back = true), 20, 300, 100, 390, false), PN_GE_NONE);     /* 往下走得更多 */
    CHECK_INT(path(CTX(.home = true), 240, 561, 240, 490, false), PN_GE_HOME);
    CHECK_INT(path(CTX(.home = true), 240, 560, 240, 400, false), PN_GE_NONE);
    CHECK_INT(path(CTX(.cc_open = true), 240, 69, 240, 140, false), PN_GE_CC_OPEN);
    CHECK_INT(path(CTX(.cc_open = true), 240, 70, 240, 300, false), PN_GE_NONE);
    CHECK_INT(path(CTX(.cc_close = true), 240, 400, 240, 339, false), PN_GE_CC_CLOSE);
    CHECK_INT(path(CTX(.cc_close = true), 240, 400, 340, 339, false), PN_GE_NONE);
    /* 菜单页的左缘右划是换页，不是返回 */
    CHECK_INT(path(CTX(.tabs = true, .back = true), 20, 300, 120, 300, false), PN_GE_TAB_PREV);
}

PN_TEST(page_drag)
{
    pn_gest_ctx_t c = CTX(.tabs = true, .cc_open = true, .drag = true);
    pn_gest_down(&g, &c, 240, 300);
    CHECK_INT(pn_gest_move(&g, 240, 290, false), PN_GE_NONE);
    CHECK(!g.moved);
    CHECK_INT(pn_gest_move(&g, 240, 289, false), PN_GE_ASK);
    CHECK(g.moved);
    pn_gest_answer(&g, true, false);
    CHECK_INT(pn_gest_move(&g, 100, 200, false), PN_GE_DRAG);       /* 归页面以后横着走也还是它的 */
    CHECK_INT(g.dy, -100);
    CHECK_INT(pn_gest_up(&g), PN_GE_DRAG_END);

    /* 页面说「这里往下拉当成控制中心」 */
    pn_gest_down(&g, &c, 240, 300);
    CHECK_INT(pn_gest_move(&g, 240, 320, false), PN_GE_ASK);
    pn_gest_answer(&g, false, true);
    CHECK_INT(pn_gest_move(&g, 240, 370, false), PN_GE_NONE);
    CHECK_INT(pn_gest_move(&g, 240, 371, false), PN_GE_CC_OPEN);

    /* 页面不要：只问一次 */
    pn_gest_down(&g, &c, 240, 300);
    CHECK_INT(pn_gest_move(&g, 240, 320, false), PN_GE_ASK);
    pn_gest_answer(&g, false, false);
    CHECK_INT(pn_gest_move(&g, 240, 420, false), PN_GE_NONE);
    CHECK_INT(pn_gest_up(&g), PN_GE_NONE);
}

/* 门槛出自原型 v4.js:193-223：从平时档上下 60，从展开档 90 / 330，从收起档 50 / 260 */
PN_TEST(sheet_target)
{
    static const struct { pn_sheet_t from; int dy; pn_sheet_t to; } T[] = {
        { PN_SHEET_MID, -60, PN_SHEET_MID }, { PN_SHEET_MID, -61, PN_SHEET_MAX }, { PN_SHEET_MID, 60, PN_SHEET_MID }, { PN_SHEET_MID, 61, PN_SHEET_MIN },
        { PN_SHEET_MAX, 90, PN_SHEET_MAX }, { PN_SHEET_MAX, 91, PN_SHEET_MID }, { PN_SHEET_MAX, 330, PN_SHEET_MID }, { PN_SHEET_MAX, 331, PN_SHEET_MIN },
        { PN_SHEET_MIN, -50, PN_SHEET_MIN }, { PN_SHEET_MIN, -51, PN_SHEET_MID }, { PN_SHEET_MIN, -260, PN_SHEET_MID }, { PN_SHEET_MIN, -261, PN_SHEET_MAX },
        { PN_SHEET_MAX, -200, PN_SHEET_MAX }, { PN_SHEET_MIN, 200, PN_SHEET_MIN },
    };
    for (size_t i = 0; i < sizeof T / sizeof *T; i++) CHECK_INT(pn_sheet_target(T[i].from, T[i].dy), T[i].to);
}

PN_TEST(sheet_geometry)
{
    int p, q, mid = pn_sheet_mid(DP(200));
    CHECK(abs(mid - DP(640 - 92 - 200 - 22)) <= 1);   /* 面板底边固定，内容多高上沿就在哪（几段各自取整，差一像素） */
    CHECK_INT(pn_sheet_mid(DP(600)), DP(140));         /* 内容再高也不盖住时间 */
    pn_sheet_pq(mid, mid, &p, &q);
    CHECK_INT(p, 0); CHECK_INT(q, 0);
    pn_sheet_pq(0, mid, &p, &q);
    CHECK_INT(p, 0); CHECK_INT(q, 1000);
    pn_sheet_pq(PN_SHEET_ST_MIN, mid, &p, &q);
    CHECK_INT(p, 1000); CHECK_INT(q, 0);
    pn_sheet_pq(-50, mid, &p, &q);
    CHECK_INT(q, 1000);
    CHECK_INT(pn_sheet_follow(300, -100), 200);
    CHECK_INT(pn_sheet_follow(100, -200), -30);        /* 拖出界只走三成 */
    CHECK_INT(pn_sheet_follow(PN_SHEET_ST_MIN, 100), PN_SHEET_ST_MIN + 30);
}

PN_MAIN()
