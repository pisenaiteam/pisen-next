/*
 * pn_ux_i.h —— ux/ 里五个模块互相要用的。别的目录不许包含。
 *
 *   screen   亮、暗、常显、灭；什么时候熄
 *   nav      眼前是哪一页、哪个弹层。m->nav 只有它写
 *   keys     按键 → 手势
 *   confirm  通用确认
 *   fx       振动和灯
 *
 * 亮灭由 screen 决定，定了以后叫 nav 换画面；nav 换了画面叫 screen 重新计时。谁都不直接改别人的状态。
 */
#pragma once
#include "../pn_internal.h"
#include <string.h>

/* 擦掉一份画面数据。rev 留着：界面靠它看出变没变，往回走就看不出来了 */
#define UX_BLANK(vm) do { uint32_t rev_ = (vm)->rev; memset((vm), 0, sizeof *(vm)); (vm)->rev = rev_; } while (0)

/* 首次引导走到哪一步（pn_onboard_vm_t.step）。第 1 步的画面是配对页，归 bind */
enum { OB_HELLO = 0, OB_PAIR, OB_AI, OB_LEFT, OB_READY, OB_STEPS };

/* ---------- pn_nav.c ---------- */
bool pn_nav_closed(pn_core_t *c);                          /* 开机动画、正在关机：按键和触摸都不认 */
void pn_nav_lit(pn_core_t *c, bool user);                  /* 屏亮了：掀掉常显；用户点亮的回主页收起档 */
void pn_nav_dark(pn_core_t *c, bool aod);                  /* 屏熄了：弹层关掉；aod = 换成常显画面 */
void pn_nav_ok(pn_core_t *c);                              /* 左键、白钮：给主人；没人要振一下 EDGE */
void pn_nav_back(pn_core_t *c);                            /* 右键、左缘右划、点遮罩：先给主人；没人要就关弹层或退一页 */
bool pn_nav_ov_new(pn_core_t *c, pn_overlay_t ov);         /* 打开弹层，已经开着也算新的一个（界面重新建）。现在开不了返回 false */
void pn_nav_spoke(pn_core_t *c, uint32_t ms);              /* 对助理说完了一句，一共按了多久。引导第 3 步要用 */
int  pn_nav_step(pn_core_t *c);                            /* 引导走到第几步；没在引导返回 -1 */
bool pn_nav_held(pn_core_t *c);                            /* 没绑定、引导、清空、升级、自检：触摸不能把人带到别处 */

/* ---------- pn_screen.c ---------- */
bool pn_scr_lit(pn_core_t *c);                             /* 亮着（包括调暗）。常显不算 */
void pn_scr_user(pn_core_t *c);                            /* 用户点亮；已经亮着就只重新计时 */
void pn_scr_rest(pn_core_t *c);                            /* 进熄屏或常显，不问有没有人要亮着 */
void pn_scr_shown(pn_core_t *c);                           /* 换页、换弹层了：新东西从头计时 */

/* ---------- pn_keys.c ---------- */
bool pn_keys_busy(pn_core_t *c);                           /* 有键按着，先别熄屏 */
bool pn_keys_ai_dark(pn_core_t *c);                        /* AI 键按着，而且是从熄屏里按的 */

/* ---------- pn_confirm.c ---------- */
bool pn_confirm_holding(pn_core_t *c);                     /* 眼前是「按住右键 5 秒」的确认 */
void pn_confirm_gone(pn_core_t *c);                        /* 确认弹层没等到回答就没了：算不同意 */

/* ---------- pn_fx.c ---------- */
uint32_t pn_fx_count(pn_core_t *c);                        /* 一共被叫过几次。前后比一比，就知道刚才那件事自己振过没有 */
