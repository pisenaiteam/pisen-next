/* spy.h —— 借「主页」的位子当耳目：内部通知和平台事件，各模块看到什么它就看到什么。编真主页的测试不能用。 */
#pragma once
#include "fake.h"

static struct { uint16_t id; int32_t n; } g_bus[512]; static int g_nbus;
static void spy_bus(pn_core_t *c, void *st, const pn_bus_t *b) { if (g_nbus < 512) { g_bus[g_nbus].id = (uint16_t)b->id; g_bus[g_nbus++].n = b->n; } }
static int g_evn[PN_EV_COUNT]; static int32_t g_evv[PN_EV_COUNT];         /* 平台事件各来过几次，最近一次的数 */
static void spy_ev(pn_core_t *c, void *st, const pn_ev_t *e) { g_evn[e->type]++; g_evv[e->type] = e->type == PN_EV_NUMCMP ? (int32_t)e->u.numcmp.code : e->u.n; }
const pn_module_t pn_mod_home = { .name = "耳目", .on_bus = spy_bus, .on_ev = spy_ev };
static inline int bus_n(int id, int n) { int k = 0; for (int i = 0; i < g_nbus; i++) k += g_bus[i].id == id && g_bus[i].n == n; return k; }
static inline int bus_at(int id, int n) { for (int i = g_nbus; i--; ) if (g_bus[i].id == id && g_bus[i].n == n) return i; return -1; }
static inline void spy_clear(void) { g_nbus = 0; memset(g_evn, 0, sizeof g_evn); }
