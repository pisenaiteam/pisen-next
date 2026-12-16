/*
 * pn_agenda_i.h —— 日程、待办、跟进：agenda 模块内部。
 *   pn_agenda.c         数据放在哪、同步、改动、撤销、推给手机
 *   pn_agenda_store.c   存盘
 *   pn_agenda_remind.c  到点提醒
 *   pn_agenda_view.c    「我的」页、操作面板
 *   pn_todo_merge.c     合并和重复的规则，纯函数
 * 同目录的 pn_act.c 是另一个模块，只用这里的 ag_show 和 ag_snooze_at，别的都走 pn_internal.h。
 *
 * 时间：除了带 _ms 的，一律是 Unix 秒，0 = 没有（或者没对过时）。
 */
#pragma once
#include "../pn_internal.h"
#include "pn_diag_gen.h"
#include "pn_todo_merge.h"

#define AG_DAY_S    86400
#define AG_UNDO_MS  5000                                /* 撤销条留多久（调研 01 §1.4.7） */
#define AG_SHARD    20                                  /* 待办几条放一个文件 */
#define AG_SHARDS   (PN_MAX_TODOS / AG_SHARD)
enum { AG_F_CAL = AG_SHARDS /* 日程 */, AG_F_META /* 待办的总表 */, AG_FILES };

/* ---------- 一条日程 ---------- */
typedef struct {
    pn_m_event_t e;
    int64_t told;               /* 给哪个开始时间出过提醒。改期后对不上，就会再提醒一次 */
    uint32_t mark;              /* 同步用，见 ag_in_t.mark */
    int16_t  pair;              /* 换上新的一份时用：新的里面第几条是它 */
} ag_ev_t;

/* ---------- 一条待办 ---------- */
typedef enum {
    AG_CLEAN = 0,               /* 和手机一致 */
    AG_EDIT,                    /* 改了，还没交给 pn_push（撤销期里，或者发件箱满了） */
    AG_SENT,                    /* 交出去了，等手机确认 */
} ag_chg_t;
typedef enum { AG_ADD = 0, AG_DONE, AG_REOPEN, AG_LATER, AG_DEL, AG_REMINDED, AG_OPS } ag_op_t;       /* todo_op.what */
typedef struct {
    pn_m_todo_t *t;             /* NULL = 这一格空着 */
    uint32_t hash;              /* 编号的哈希：找一条不用逐条比字符串 */
    uint32_t seq;               /* 第几次改动。手机的确认带着它回来，对不上就是后来又改过了 */
    uint32_t mark;              /* 同步用，见 ag_in_t.mark */
    uint32_t fresh;             /* 等于 ag_in_t.mark = 这一轮同步开始以后才确认的，手机发来的那份可能还没带上它 */
    uint8_t  chg, op;           /* ag_chg_t；AG_CLEAN 以外时是哪种改动 ag_op_t */
    bool     known;             /* 手机有这一条 */
} ag_td_t;

/* ---------- 收到一半的同步。最后一批到了才换上；断线、隔太久就扔掉，旧数据不受影响 ---------- */
typedef struct {
    bool     on, full;
    uint32_t rev;
    uint32_t mark;              /* 这一轮的编号。写在条目的 mark 上 = 手机说删掉它 */
    int64_t  from, to;
    int      n;
    pn_timer_t t;
} ag_in_t;

/* ---------- 能撤销的那一步。同时只有一个：做下一步之前，上一步就算定了 ---------- */
typedef struct {
    bool        on;
    uint8_t     op;             /* AG_DONE AG_LATER AG_DEL */
    uint8_t     chg, was_op;    /* 改之前的 ag_td_t.chg、op、seq */
    uint32_t    seq;
    char        id[PN_S_ID];
    pn_m_todo_t was;            /* 改之前的样子 */
    int64_t     end;            /* pn_now 的时基 */
    pn_timer_t  t, tick;
} ag_undo_t;

/* ---------- 存盘 ---------- */
typedef struct {
    int64_t  due[AG_FILES];     /* 改过了，最晚什么时候写（pn_now 的时基）；0 = 和盘上一样 */
    bool     busy, holding;     /* 正在写；占着 pn_settling */
    bool     edited, synced;    /* 用户改过待办、手机换过日程：写成以后各打一个埋点 */
    uint8_t  fails;             /* 连着几次没写进去 */
    int      n;                 /* 总表上写着几条待办 */
    uint32_t gen;               /* 清空一次加一：派出去的活回来时对不上就作废 */
    pn_timer_t t;
} ag_file_t;

/* ---------- 操作面板上的一颗按钮。画的时候记下来，按的时候照记的办：两次之间过了一分钟也不会按错 ---------- */
typedef enum { AG_B_ACT = 0, AG_B_DONE, AG_B_REOPEN, AG_B_LATER, AG_B_DEL, AG_B_SNOOZE } ag_bkind_t;
typedef struct { uint8_t kind, icon; bool off, danger; char label[PN_S_SHORT]; pn_m_action_t act; int64_t at; /* 推迟到几点 */ } ag_btn_t;

/* 排序用的一行 */
typedef struct { int64_t key; int16_t i; uint8_t cls; bool ev; } ag_row_t;
#define AG_ROWS (PN_MAX_EVENTS + PN_MAX_TODOS)
#define AG_IDX  512                                     /* 按编号找格子的索引有几个位置，要比待办多，才总能停下来 */
_Static_assert(AG_IDX > PN_MAX_TODOS, "索引放不下");

typedef struct {
    pn_core_t *c;

    /* 日程，按开始时间排 */
    ag_ev_t *ev[PN_MAX_EVENTS];
    int      n_ev;
    uint32_t cal_rev;
    int64_t  cal_from, cal_to;                          /* 手机说这一段送全了；0 = 没说 */
    pn_m_track_t track[PN_MAX_TRACKS];
    int      n_track;

    /* 待办。格子不挪位置：第 i 格永远在第 i / AG_SHARD 个文件里，改一条只重写一个文件 */
    ag_td_t  td[PN_MAX_TODOS];
    int      n_td;
    uint32_t todo_rev, seq;
    int64_t  sync_at;                                   /* 最近一次和手机对得上的时刻 */

    /* 同步 */
    ag_in_t  in_cal, in_todo;
    uint32_t round;
    ag_ev_t     *cal_new[PN_MAX_EVENTS];
    pn_m_todo_t *todo_new[PN_MAX_TODOS];

    ag_undo_t  undo;
    ag_file_t  file;
    pn_timer_t t_rem;
    int64_t    next_at;                                 /* 下一次提醒是什么时候，0 = 没有 */

    /* 页面 */
    int8_t   day;                                       /* 看的是相对今天第几天 */
    bool     track_open, done_open;
    char     act_id[PN_S_ID];                           /* 操作面板开着的那一条；也可能是一件跟进 */
    bool     act_later;                                 /* 面板上正在选推迟到什么时候 */
    int      act_no;                                    /* 从面板上请手机办的那件事 */
    char     act_note[PN_S_HEAD];
    ag_btn_t btn[6];
    int      n_btn;

    /* 大块的中间结果放这里，不放栈上（核心任务的栈只有 16 KB） */
    union { pn_q_cal_sync_t cal; pn_q_todo_sync_t todo; pn_q_track_put_t track; pn_q_todo_pull_t pull; } q;
    pn_m_todo_t    tmp;
    pn_p_todo_op_t op;
    pn_m_card_t    card;
    pn_m_track_t   track_new[PN_MAX_TRACKS];
    union {                                             /* 都只在一次回调里用，碰不到一起 */
        ag_row_t row[AG_ROWS];                          /* 画页面时排序 */
        struct { int16_t slot[AG_IDX], at[PN_MAX_TODOS]; } idx;        /* 换上整份待办时：索引；第 i 条新的对着哪一格 */
    };
} agenda_t;

/* 清空时把画面上的旧字也擦掉：那一页不再打开，字就一直留在内存里。rev 归框架管，留着 */
#define AG_BLANK(vm) do { uint32_t rev_ = (vm)->rev; memset((vm), 0, sizeof *(vm)); (vm)->rev = rev_; } while (0)

/* ---------- pn_agenda.c ---------- */
static inline int64_t ag_now(pn_core_t *c) { return pn_epoch(c) / 1000; }
static inline bool ag_closed(pn_core_t *c) { return pn_wiping(c) || !pn_bound(c); }      /* 没有主人：不收、不存、不提醒 */
int  ag_find(const agenda_t *s, const char *id);                                        /* 第几格，-1 没有。含已删、还没告诉手机的 */
void ag_td_set(agenda_t *s, int i, pn_m_todo_t *t);                                     /* 放进第 i 格（原来是空的），t 的内存归它 */
void ag_push(pn_core_t *c, agenda_t *s, int i, ag_op_t op);                             /* 这一条改过了：记下来，马上告诉手机 */
void ag_undo(pn_core_t *c, agenda_t *s);                                                /* 用户按了「撤销」 */
int64_t ag_snooze_at(int64_t now_ms, int tz, int kind);                                 /* 推迟到什么时候。kind = pn_snooze_t */

/* 这条待办排在什么时候，0 = 没写时间。*all_day = 只有日子没有钟点 */
int64_t ag_todo_when(const pn_m_todo_t *t, bool *all_day);
bool ag_meeting(const pn_m_event_t *e);                                                 /* 看着像开会：要不要给「听记」、会前要不要提醒 */
static inline int64_t ag_ev_end(const pn_m_event_t *e) { return e->end > e->start ? e->end : e->start + 3600; }    /* 没写多久的按一小时（调研 03 §2.10） */

/* ---------- pn_agenda_store.c ---------- */
void ag_store_load(pn_core_t *c, agenda_t *s);                                          /* 只在 init 里叫。发现要补写的先记着，开机事件来了由 ag_store_now 写 */
void ag_store_dirty(pn_core_t *c, agenda_t *s, int file, bool urgent);                  /* urgent = 用户看得见的改动；「手机确认了」这类记号不急 */
static inline void ag_store_todo(pn_core_t *c, agenda_t *s, int i, bool urgent) { ag_store_dirty(c, s, i / AG_SHARD, urgent); }
void ag_store_all(pn_core_t *c, agenda_t *s);
void ag_store_now(pn_core_t *c, agenda_t *s);                                           /* 要关机、要睡了：没写的马上写 */
void ag_store_drop(pn_core_t *c, agenda_t *s);                                          /* 正在清空：没写的都不写了 */

/* ---------- pn_agenda_remind.c ---------- */
void ag_remind(pn_core_t *c, agenda_t *s);                                              /* 该提醒的提醒，再把定时器排到下一件 */
void ag_remind_hush(pn_m_todo_t *t, int64_t now);                                       /* 手机刚送来、早就过点的：当作提醒过了 */
void ag_remind_drop_todo(pn_core_t *c, const pn_m_todo_t *t);                           /* 办完了、推迟了、删了：提醒卡收掉 */
void ag_remind_drop_ev(pn_core_t *c, const ag_ev_t *e);                                 /* 改期了、取消了、不去了 */

/* ---------- pn_agenda_view.c ---------- */
void ag_show(pn_core_t *c, const char *id);                                             /* 去「我的」，把这一条的操作面板打开 */
void ag_view_reset(agenda_t *s);
void ag_view_open(pn_core_t *c, agenda_t *s, const char *id);                           /* 打开操作面板 */
void ag_view_page(pn_core_t *c, agenda_t *s, int page);                                 /* 换页了 */
bool ag_view_intent(pn_core_t *c, agenda_t *s, const pn_intent_t *in);
bool ag_view_key(pn_core_t *c, agenda_t *s, pn_gesture_t g);
void ag_view_fill(pn_core_t *c, agenda_t *s, pn_model_t *m, pn_page_t page, pn_overlay_t ov);
