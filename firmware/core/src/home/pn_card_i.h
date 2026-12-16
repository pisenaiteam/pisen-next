/*
 * pn_card_i.h —— 推送卡的内部接口。只有 home/ 里的几个文件包含它：
 *   pn_card.c       收、存、排队、提醒、拍板
 *   pn_card_view.c  CARD 弹层、「消息」和「已处理」两页的字
 *   pn_home.c、pn_home_apps.c  主页和总览，要用到「眼前这张」的按钮、说明和 1 秒保护
 */
#pragma once
#include "../pn_internal.h"
#include <string.h>

#define CARD_OFFLINE_JOIN "手机没连上，没法替你加入，别误了时间"          /* 没连手机时入会提醒照出，按钮换成「知道了」，要说明为什么（docs/07 第 11 节） */
#define CARD_DONE_MAX 24                /* 「已处理」留几条：和在办的一样多。既给人回看，也防手机重连后把旧卡又送来 */

typedef struct {
    pn_m_card_t m;
    bool    used;
    bool    own;                        /* 背夹自己生成的：不给手机回执，不进 card_list */
    bool    seen;                       /* 提醒过了。存盘，重启也不提醒第二次 */
    bool    aside;                      /* 用户先放着了：排到没看过的后面 */
    bool    told;                       /* 过期的事已经告诉手机 */
    bool    knew;                       /* 没连手机时按过「知道了」：没连着的时候不再占着主页，连上再回来 */
    bool    later_sent;                 /* 这一版已经回过「先放着」，不重复回 */
    uint8_t via;                        /* 打开叫车、比价时是怎么按的：真办成时一起报 */
    int64_t held_at;                    /* 到了点却被安静压住，从什么时候起（pn_now）；0 = 没压 */
} card_slot_t;

typedef struct {
    char     id[PN_S_ID], ref[PN_S_ID], title[PN_S_HEAD], text[PN_S_HEAD], done_text[PN_S_NAME];
    uint8_t  kind, key;                 /* PNE_CARD_KIND_xxx、PNE_CARD_KEY_YES / NO */
    bool     own, counted;
    uint32_t rev;
    int64_t  at, show_at;               /* 秒。什么时候拍的板（没对过时为 0）；那一次的提醒时刻 */
} card_done_t;

typedef struct {
    card_slot_t k[PN_MAX_CARDS];
    card_done_t done[CARD_DONE_MAX];    /* 旧的在前 */
    int      n_done;
    int32_t  day;                       /* count 是哪一天的（当地第几天）；0 = 还没对过时 */
    int      count;                     /* 今天替你办了几件 */

    char     open[PN_S_ID];             /* 弹层里是哪张 */
    bool     popped;                    /* 是自己弹出来的，不是用户点开的 */
    char     front[PN_S_ID];            /* 眼前这张，和它的版本：换了就要防误按 */
    uint32_t front_rev;
    int64_t  guard_at, calm_at, gap_at; /* 都是 pn_now 的时基：到这时才认左键；安静结束后到这时才提醒；到这时才提醒下一张 */
    bool     was_quiet;
    int      n_live;                    /* 上次告诉别人的时候，有几张等着拍板 */

    struct { bool on; char id[PN_S_ID]; uint32_t gen; bool was[PN_MAX_CHIPS]; } chip;   /* 点了条件，在等手机改卡 */
    char     note_id[PN_S_ID], note[PN_S_HINT];                                         /* 按了以后的临时说明：手机没连上、条件没改成、没发出去；拍完板以后是办得怎么样 */

    pn_timer_t t_pump, t_chip, t_note;
    pn_q_card_put_t  q;                 /* 解码和应答用。一张卡 1.8 KB，核心任务栈只有 16 KB，不放栈上 */
    pn_q_card_del_t  q_del;
    pn_r_card_list_t r_list;
} card_t;

/* 清一页的画面数据。rev 归框架，要留住 */
#define HOME_BLANK(vm) do { uint32_t rev_ = (vm)->rev; memset((vm), 0, sizeof *(vm)); (vm)->rev = rev_; } while (0)

/* ---------- pn_card.c ---------- */
bool pn_card_kind_on(pn_core_t *c, uint8_t kind);               /* 设置里没关掉这一类 */
bool pn_card_expired(const card_slot_t *k, int64_t t);          /* t = 现在，秒；0 = 没对过时，当作没过期 */
bool pn_card_due(const card_slot_t *k, int64_t t);
bool pn_card_live(pn_core_t *c, const card_slot_t *k, int64_t t);   /* 生效：到点、没过期、没被关掉 */
bool pn_card_offline_join(pn_core_t *c, const pn_m_card_t *m);  /* 入会卡，而手机没连着：按钮换成「知道了」 */

/* 给主页和总览 */
bool pn_card_guarded(pn_core_t *c);                             /* 眼前这张刚换，左键先不算 */
const char *pn_card_note(pn_core_t *c, const char *id);         /* 这张卡现在的临时说明；没有返回 NULL */
const char *pn_card_echo(pn_core_t *c);                         /* 刚拍过板的那件怎么样了，停几秒就没了；没有返回 NULL */
int  pn_card_held(pn_core_t *c);                                /* 安静时攒着几件 */
int  pn_card_soon(pn_core_t *c, const pn_m_card_t **out, int cap);   /* 今天还没到点的，早的在前 */
const pn_m_card_t *pn_card_kind(pn_core_t *c, uint8_t kind, bool *live);   /* 这一类里生效的那张；没有就最近要到点的 */
void pn_card_open(pn_core_t *c, const char *id);                /* 用户点开一张卡 */

/* ---------- pn_card_view.c ---------- */
uint8_t pn_card_icon(uint8_t kind);
void pn_card_btns(pn_core_t *c, const pn_m_card_t *m, pn_btn_vm_t *yes, pn_btn_vm_t *no);
uint8_t pn_card_chips(const pn_m_card_t *m, pn_chip_vm_t *out); /* out 至少 PN_MAX_CHIPS 个 */
void pn_card_fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov);
