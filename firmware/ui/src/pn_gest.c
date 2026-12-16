#include "pn_gest.h"
#include <stdlib.h>
#include <string.h>

void pn_gest_down(pn_gest_t *g, const pn_gest_ctx_t *ctx, int x, int y)
{
    memset(g, 0, sizeof *g);
    g->ctx = *ctx;
    g->st = PN_GS_OPEN;
    g->x0 = x;
    g->y0 = y;
}

/* 先后顺序就是优先级（调研 01 §2.8） */
static pn_ge_t judge(const pn_gest_t *g, bool scrolling)
{
    const int ax = abs(g->dx), ay = abs(g->dy);
    if (g->ctx.tabs && !scrolling && ax > PN_G_FAR && ax * 10 > ay * 13) return g->dx > 0 ? PN_GE_TAB_PREV : PN_GE_TAB_NEXT;
    if (g->ctx.back && g->x0 < PN_G_EDGE_X && g->dx > PN_G_FAR && ay < g->dx) return PN_GE_BACK;
    if (g->ctx.home && g->y0 > PN_G_EDGE_BOT && g->dy < -PN_G_FAR) return PN_GE_HOME;
    if (g->ctx.cc_close && g->dy < -PN_G_CLOSE && ay > ax) return PN_GE_CC_CLOSE;
    if (g->ctx.cc_open && (g->y0 < PN_G_EDGE_TOP || g->cc_any) && g->dy > PN_G_FAR) return PN_GE_CC_OPEN;
    return PN_GE_NONE;
}

pn_ge_t pn_gest_move(pn_gest_t *g, int x, int y, bool scrolling)
{
    if (g->st == PN_GS_IDLE || g->st == PN_GS_DONE) return PN_GE_NONE;
    g->dx = x - g->x0;
    g->dy = y - g->y0;
    if (g->st == PN_GS_DRAG) return PN_GE_DRAG;
    if (abs(g->dx) > PN_G_SLOP || abs(g->dy) > PN_G_SLOP) g->moved = true;
    pn_ge_t e = judge(g, scrolling);
    if (e != PN_GE_NONE) { g->st = PN_GS_DONE; return e; }
    if (g->ctx.drag && !g->asked && g->moved && abs(g->dy) > abs(g->dx)) { g->asked = true; return PN_GE_ASK; }
    return PN_GE_NONE;
}

void pn_gest_answer(pn_gest_t *g, bool mine, bool cc)
{
    if (mine) g->st = PN_GS_DRAG;
    g->cc_any = cc;
}

pn_ge_t pn_gest_up(pn_gest_t *g)
{
    pn_ge_t e = g->st == PN_GS_DRAG ? PN_GE_DRAG_END : PN_GE_NONE;
    g->st = PN_GS_IDLE;
    return e;
}
