/*
 * pn_ride_i.h —— 叫车的内部状态。pn_ride.c 管状态怎么变，pn_ride_view.c 管屏上写什么。
 */
#pragma once
#include "pn_serve_i.h"

#define RIDE_EST_VALID_MS (5 * 60 * 1000)           /* 估价多久不再给人确认。滴滴只说「几分钟」没给数，真过期由手机回 expired；待样机定 */
#define RIDE_MISS_MAX     2                         /* 连着催两次没回应，就当手机上的 App 没在跑（调研 02） */

/* 现在是哪一种画面。画面和两颗键都照它来，免得屏上写的和按下去办的不是一回事 */
typedef enum {
    SC_NONE = 0,            /* 没有单。why_kind 非 0 = 有话要说 */
    SC_ASK,                 /* 在等手机估价 */
    SC_EST,                 /* 估价在手，按左键就叫 */
    SC_OLD,                 /* 估价放太久了，要重新估 */
    SC_HAND,                /* 正在让手机打开滴滴，或者打开填账号的那一页 */
    SC_SUBMIT, SC_MATCH,
    SC_LONG,                /* 找了很久还没有司机：继续等还是取消 */
    SC_CALLED, SC_ARRIVED, SC_TRIP, SC_PAY,
    SC_CANCEL_ASK,          /* 问要不要取消。左键落在「不取消」 */
    SC_CANCELLING,
    SC_CANCELLED,           /* 他自己取消的，在背夹上或者在手机上 */
    SC_LOST,                /* 不是他取消的：司机不来了、滴滴那边停了 */
    SC_UNKNOWN,             /* 没收到结果 */
    SC_PHONE,               /* 等用户在手机上确认 */
} ride_scene_t;

typedef enum { ORDER_NO = 0, ORDER_SAVING /* 先把「要下单了」存盘 */, ORDER_SENT } ride_order_t;
typedef enum { WAIT_NO = 0, WAIT_ASK, WAIT_HAND, WAIT_CANCEL, WAIT_SETUP /* 打开填账号的那一页 */ } ride_wait_t;     /* 在等手机回哪件事。同时只会有一件 */
typedef enum { WHY_NO = 0, WHY_PRICE /* 没估出来 */, WHY_ORDER /* 没叫成 */, WHY_INFO /* 手机说了句话，比如晚点再提醒 */ } ride_why_t;

typedef struct {
    pn_m_ride_t r;                                  /* 手机给的最近一份；st 会被本机改成 submit、unknown、phone */
    bool     has;
    char     card_id[PN_S_ID], event_id[PN_S_ID];   /* 从哪张卡、为哪件事叫的；都可能是空的 */
    int64_t  asof;                                  /* 这是什么时候的状态（pn_now 的时基，开机前的是负数）。手机查失败时会把旧的再发一遍，所以不能拿收到的时刻当 */
    int64_t  since;                                 /* 从什么时候起是这个状态 */
    bool     old;                                   /* 上次开机前存下来的，还没收到新的 */
    bool     undated; int64_t old_at;               /* 存的是 Unix 秒 old_at（0 = 存的时候就没对过时），时间对上以前换算不出 asof */

    uint8_t  wait; int wait_no;                     /* ride_wait_t 和动作编号 */
    bool     sel_was[PN_MAX_CHIPS];                 /* 换条件之前选的是哪几个：没估成要还原，不然画面上是专车、价格是快车 */
    int64_t  est_at, guard_at;
    uint8_t  why_kind; char why[PN_S_LINE];         /* 没有单时说的话；等手机确认时是手机说的下一步，「目的地没填上，进去以后自己填…」 */
    bool     setup;                                 /* 没估成、没叫成是因为手机上还没填好账号：左键带他去填 */
    char     msg[PN_S_HINT];                        /* 提示行临时换成这句 */

    uint8_t  order; int order_no, tries;
    bool     slow;                                  /* 下单后 3 秒还没回话 */
    bool     ours;                                  /* 这一单是在背夹上按出来的：结果要写回卡和对话 */
    bool     told;                                  /* 「已叫车」已经报过 */
    bool     checked, heard; int check_no;          /* 没收到结果以后：已经请手机去查；手机查完了 */
    bool     gone;                                  /* 手机说过「没有这一单」，但那时还没查过，先记着 */
    bool     tap;                                   /* 等手机确认时：手机在后台，要先点一下通知才打得开滴滴 */
    bool     ran;                                   /* 没收到结果的这一单，原来是叫到过的：滴滴里后来查不到它了 */

    bool     ask_cancel, cancel_sent;               /* 正在问；已经请手机取消过（之后来的 cancelled 算自己取消的） */
    int64_t  match_at; bool long_match;
    uint8_t  miss;                                  /* 连着催了几次没有回应 */

    pn_timer_t t_wait, t_est, t_order, t_poll;
    pn_q_ride_put_t q;                              /* 解码用。1 KB 多，核心任务栈只有 16 KB，不放栈上 */
} ride_t;

bool pn_ride_going(const ride_t *s);                                /* 有一单在外面（含不知道成没成的） */

/* ---------- pn_ride_view.c ---------- */
ride_scene_t pn_ride_scene(pn_core_t *c, const ride_t *s);
int64_t pn_ride_age(pn_core_t *c, const ride_t *s);                 /* 这份状态有多旧，毫秒；-1 = 说不出来 */
bool pn_ride_can_order(const pn_m_ride_t *r);                       /* 能在背夹上直接下单：手机说能，而且屏上写得出价钱 */
void pn_ride_title(const pn_m_ride_t *r, char *out, size_t cap);    /* 「快车 · 约 ¥38」 */
void pn_ride_fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov);
