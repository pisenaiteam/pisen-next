/*
 * pn_home_i.h —— 主页和总览共用的一点东西。只有 pn_home.c、pn_home_apps.c 包含它。
 */
#pragma once
#include "pn_card_i.h"

/* 在主页气泡或总览页脚里临时说一句（手机没连上、没办成）。page 是说给哪一页的，换页就不显示 */
void pn_home_say(pn_core_t *c, pn_page_t page, const char *text);

/* 句子里的标题最多 12 个字，长了加「…」：气泡只有三行，一个长标题会把后面的话挤掉 */
void pn_home_brief(char *dst, size_t cap, const char *title);

/* 日程里挑一件：前三种是今天之内、还没开始的第一件，NOW 是这会儿正在进行的。取消的、全天的不算；没对过时返回 NULL */
typedef enum { HOME_EV_ANY = 0, HOME_EV_MEET /* 线上会 */, HOME_EV_RIDE /* 值得叫车的 */, HOME_EV_NOW } home_ev_t;
const pn_m_event_t *pn_home_event(pn_core_t *c, home_ev_t what);

void pn_apps_fill(pn_core_t *c, pn_list_vm_t *v, const char *note);
bool pn_apps_tap(pn_core_t *c, const char *id);                 /* id = 行的 id；不认识返回 false */
