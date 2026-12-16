/*
 * pn_call_i.h —— 来电、通话、摘要：几个文件共用的状态和约定。
 *
 *   pn_call.c       收发：手机的六个操作、平台事件、内部通知、按键、触摸
 *   pn_call_flow.c  一通电话走到哪一步：响、转、AI 说、本人说、完了；屏、灯、振动跟着它走
 *   pn_call_ask.c   用户按了什么：请谁办、办没办成、怎么说
 *   pn_call_ancs.c  iPhone 的通知：谁打来、什么时候没了
 *   pn_call_talk.c  按住说一句（代说、口述纪要）和免提旁听
 *   pn_call_end.c   挂断以后：存记录、记待办、回拨
 *   pn_call_ui.c    通话页、来电设置页
 *
 * 一通电话有两个来源：背夹从 iPhone 通知里看到的，和手机 App 报来的（安卓电话、云端代接、模拟来电）。
 * 两边说的是同一通时合成一通。谁办得到就让谁办：iPhone 上只有通知能接能拒，别的都请 App 办。
 * 同时只管一通；又来一通只提醒一句，等手上这通完了再说。
 * 正在进行的电话什么都不落盘：断电重启后没有残留，号码只在内存里。
 */
#pragma once
#include "pn_internal.h"
#include <string.h>
#include "pn_diag_gen.h"

/* ---------- 时长、门限。出处：05 = docs/调研/05，07 = docs/07，03 = docs/调研/03 ---------- */
#define GUARD_MS     800              /* 通话页刚翻出来：手可能正往屏上点别的，这段时间按的都不算（任务说明） */
#define RING_MS      60000            /* 响了一分钟还没有下文（05 §4.3） */
#define GONE_MS      3000             /* 来电通知没了，等三秒看是怎么没的（05 §4.3） */
#define HAND_MS      15000            /* 替他拒接以后，等云端接起来（05 §4.3） */
#define HAND_ACK_MS  1000             /* 拒接前先告诉手机要转，最多等这么久（05 §4.3 时序一） */
#define HAND_FAILS   2                /* 连着几次没转成就关掉（05 §4.14） */
#define LATE_MS      15000            /* 当成完了以后，云端接通、「未接来电」还可能晚到这么久（05 §4.3） */
#define ASK_MS       3000             /* 请手机办的事多久没下文算没办成（05 §4.7） */
#define TAKE_MS      32000            /* 「我来接」要等 AI 说完「您稍等」、再打给本人响 25 秒（packages/pn_callcore 的 TAKEOVER_MS） */
#define SUM_MS       20000            /* 摘要多久自己收（05 §4.3） */
#define OVER_MS      5000             /* 「已在手机上处理」「已拒接」这种看一眼就行的（05 §4.3） */
#define SAID_MS      5000             /* 「没成功，请在手机上操作」留多久，待样机定 */
#define AI_SILENT_MS 120000           /* AI 在说，手机却两分钟没提这通电话：当它断了。待样机定 */
#define BLIND_MS     600000           /* 在 iPhone 上接起来以后不知道什么时候挂，通话页最多留这么久。待样机定 */
#define QUIET_MS     30000            /* 旁听：多久没人声就问是不是讲完了（05 §4.3） */
#define WONDER_MS    10000            /* 问了以后多久没回答就当讲完了（05 §4.3） */
#define LISTEN_MS    3600000          /* 旁听最长（05 §4.3） */
#define LONG_MS      86400000u        /* 手机说的时长、接通时刻超过一天就不信 */
#define LOUD         15               /* 音量到多少算有人声，0–100，待样机定 */
#define SHORT_MS     1200             /* 按住说话短于它不算（07 §6） */
#define SPEAK_MS     60000            /* 按住说话一次最长（07 §6） */
#define THINK_MS     20000            /* 口述完，手机多久没整理出来就不等了（07 §6） */
#define MERGE_MS     600000           /* 同一个人多久内打了几次只记一条回电（任务说明） */
#define TICK_MS      200              /* 有倒数时多久刷一次 */
#define LEAVE_MS     1000             /* 通话页上面盖着别的，等它收了再退 */
#define GET_MS       1200             /* 没拿到来电人是谁，隔这么久再要。四次正好在 ring.name 那一步的 5 秒以内（protocol/events.json） */
#define GET_TRIES    4
#define PAST_N       8                /* 完了的电话记几通：十分钟内合并回电、晚到的摘要都靠它 */
#define MISS_N       4                /* 同时在问几条「未接来电」是谁 */

/* ---------- 能力位（docs/02 第 10 节） ---------- */
#define CAN_ANSWER   (1u << 0)
#define CAN_REJECT   (1u << 1)
#define CAN_SMS      (1u << 2)
#define CAN_HAND     (1u << 3)
#define CAN_HANGUP   (1u << 4)
#define CAN_TAKEOVER (1u << 5)
#define CAN_SAY      (1u << 6)
#define CAN_SPEAKER  (1u << 8)
#define CAN_LISTEN   (1u << 9)

typedef enum {
    CS_NONE = 0,
    CS_RING,                          /* 在响 */
    CS_GONE,                          /* iPhone 的来电通知没了，还不知道是接了、拒了还是对方挂了 */
    CS_HANDOFF,                       /* 正在转给 AI */
    CS_AI,                            /* AI 在说 */
    CS_OWNER,                         /* 本人在说 */
    CS_END,                           /* 完了，屏上还留着结果或摘要 */
} call_st_t;

/* 电话是怎么完的。屏上那句话、要不要进记录、要不要记回电、屏上留多久，都按它查表（pn_call_end.c） */
typedef enum {
    OUT_NONE = 0,
    OUT_MISSED,                       /* 没接到 */
    OUT_REJECT,                       /* 拒接了 */
    OUT_GUESS,                        /* 通知没了，不知道是接了还是拒了 */
    OUT_NOHAND,                       /* 替他拒接了，可 AI 那头没接起来 */
    OUT_LOST,                         /* 手机断开了，后来怎样不知道 */
    OUT_BLANK,                        /* 响了一分钟没有下文 */
    OUT_OWNER,                        /* 本人接的 */
    OUT_AI,                           /* AI 接的 */
    OUT_N
} call_out_t;

/* 一通电话。完了以后抄一份留着：摘要、云端接通、「未接来电」都可能在后面才来 */
typedef struct {
    char     id[PN_S_ID], alt[PN_S_ID];         /* 跟手机说话用的编号；换过编号时旧的那个，拿它来问也得认 */
    char     rec[PN_S_ID], todo[PN_S_ID];       /* 存成了哪条记录；记了哪条回电。空 = 还没有 */
    char     name[PN_S_NAME], no[PN_S_ID];      /* 名字；号码（只在内存里） */
    char     label[PN_S_NAME], app[PN_S_NAME];  /* 来意；哪个 App 打来的，iPhone 给的标识 */
    uint8_t  via, repeat, out;                  /* PNE_CALL_BACKEND_xxx；几分钟内第几次；call_out_t */
    bool     seen, told, summed;                /* 背夹从通知里看到的；手机 App 说过这一通；摘要来过了 */
    bool     demo, sms, heard;                  /* 模拟来电；拒接时带的短信发出去了；旁听过 */
    uint16_t can;                               /* 手机说能做什么 */
    int64_t  t0, talk, end;                     /* 响的、接起来的、完的时刻（pn_now）；0 = 没有 */
    int64_t  start;                             /* 响的时刻，Unix 秒；没对过时 = 0 */
    uint32_t ms;                                /* 说了多久；0 = 不知道 */
} one_t;

/* 一条 iPhone 通知。编号可以是 0，所以另外记在不在 */
typedef struct { bool on, old, need; uint8_t acts, tries; uint32_t uid; } note_t;       /* old 连上时就在了；need 还没拿到是谁；acts 位 0 能接、位 1 能拒 */
typedef struct { one_t k; note_t n; } slot_t;

typedef struct { uint16_t seq; uint8_t who; bool partial, fail; char text[PN_S_LINE]; } line_t;

typedef struct {
    uint8_t  st;                                /* call_st_t */
    slot_t   cur;                               /* 手上这通。st == CS_END 时是刚完的那通 */
    slot_t   wait; bool waiting, xfer;          /* 又来的一通；xfer：它就是云端转回来给本人的 */
    slot_t   miss[MISS_N];                      /* 没看见它响就已经未接了的，正在问是谁 */
    one_t    past[PAST_N];                      /* 完了的几通，0 最新 */

    /* 对外的样子，都由 pn_call_sync 算 */
    bool     on, talk, buzz, keep; uint8_t lamp[PN_LED_COUNT]; uint32_t every;
    bool     shown, want, up, hush;             /* 通话页翻出来过；想翻可这一刻不行；现在开着；他按左键停了振 */
    bool     rung, buzzed, named, taken, chose; /* 埋点：ring 链路开着；这一步打过没有；chose = 转给 AI 是他点的 */
    bool     spk, shut;                         /* 免提开着；这次连着没转成、把转给 AI 关掉了 */
    int64_t  guard;                             /* 在这之前按的不算 */

    /* 正在问的事。ancs：由背夹按 iPhone 的通知；first：先告诉手机，它回话再按；ok：手机说办了，等它报新阶段 */
    struct { uint8_t cmd; bool ancs, first, ok, sms; uint32_t no; } ask; uint32_t ask_no;
    char     said[PN_S_HEAD]; uint8_t said_tone;

    /* 倒数。end 是 pn_now 的时刻，0 = 没有 */
    int64_t  hand_end, alert_end, opts_end; uint32_t hand_all, alert_all, opts_all;
    char     reason[PN_S_TITLE];
    uint8_t  n_opts; char opts[3][PN_S_HEAD];

    line_t   line[PN_MAX_CALL_LINES]; uint8_t n_line;
    pn_q_call_summary_t sum; bool has_sum;      /* 手上这通的摘要。todos[i].added = 已经转进待办 */

    /* 麦 */
    struct { bool on, armed, note; int h; } mic; bool thinking;                             /* 按住说一句；口述完等手机整理 */
    struct { bool on; int h; int64_t t0, loud, ask_end; } lis;                              /* 旁听；ask_end 非 0 = 正在问是不是讲完了 */

    uint8_t  ancs, hand_fail; bool ancs_on, talk_on; uint32_t talk_uid;                     /* pn_ancs_st_t；连着几次没转成；iPhone 上「通话中」那条通知 */
    pn_timer_t t_st, t_hand, t_ask, t_said, t_tick, t_lis, t_get, t_leave;

    /* 大的临时对象，不放栈上 */
    union { pn_q_call_put_t put; pn_q_call_line_t line; pn_q_call_options_t opts; pn_q_call_alert_t alert; pn_q_call_summary_t sum; pn_q_call_cmd_done_t done; } q;
    slot_t   tmp; pn_m_rec_t rec; pn_m_todo_t todo; char body[3 * PN_S_LINE + 4];
} call_t;

/* ---------- pn_call_flow.c ---------- */
bool pn_call_ready(pn_core_t *c);                                             /* 假 = 没绑定、引导中、正在清空：来电当没看见 */
static inline bool pn_call_live(const call_t *s) { return s->st && s->st != CS_END; }
static inline bool pn_call_blind(const call_t *s) { return s->st == CS_OWNER && s->cur.k.via == PNE_CALL_BACKEND_ANCS; }   /* iPhone 接起来以后不告诉我们什么时候挂 */
bool pn_call_is(const one_t *k, const char *id);
void pn_call_new(pn_core_t *c, one_t *k, int64_t t0);                         /* 背夹自己看到的一通：起编号、记时刻 */
void pn_call_sync(pn_core_t *c, call_t *s);                                   /* 状态变了就叫：屏、灯、振动、对外的通知都从状态重新算 */
bool pn_call_show(pn_core_t *c, call_t *s);                                   /* 翻到通话页、点亮 */
void pn_call_begin(pn_core_t *c, call_t *s, const slot_t *a);                 /* 换成管这一通，还没定到哪一步 */
void pn_call_ring(pn_core_t *c, call_t *s, const slot_t *a, int64_t since);   /* 来了一通新的：手上没有就管起来，忙着就只提醒一句。since：哪一刻知道的 */
void pn_call_wait_who(pn_core_t *c, call_t *s);                               /* 又来的那一通：来了，或者刚知道是谁 */
void pn_call_wait_gone(pn_core_t *c, call_t *s);                              /* 又来的那一通不响了 */
void pn_call_gone(pn_core_t *c, call_t *s);                                   /* 来电通知没了，又不是我们按的 */
void pn_call_handing(pn_core_t *c, call_t *s);
void pn_call_ai(pn_core_t *c, call_t *s, int64_t started);
void pn_call_owner(pn_core_t *c, call_t *s, int64_t started);
void pn_call_end(pn_core_t *c, call_t *s, uint8_t out, uint32_t ms);          /* ms：说了多久，0 = 自己算 */
void pn_call_shelve(pn_core_t *c, call_t *s);                                 /* 手上这通翻篇，屏不动 */
void pn_call_quit(pn_core_t *c, call_t *s);                                   /* 翻篇，屏退回原来那一页 */
void pn_call_linger(pn_core_t *c, call_t *s);                                 /* 结果在屏上重新留一会儿 */
void pn_call_take_back(pn_core_t *c, call_t *s, one_t *k, slot_t *a);         /* 以为完了，其实没有：从完了的那几通里拿出来，放进 a */
one_t *pn_call_bury(call_t *s, const one_t *k);                               /* 记到完了的那几通里，返回它在那儿的地方 */
void pn_call_count(pn_core_t *c, call_t *s, uint32_t ms);                     /* 「几秒后转给 AI」；0 = 不倒了 */
void pn_call_drop_all(pn_core_t *c, call_t *s);                               /* 清空、关机：全停下、全忘掉 */

/* ---------- pn_call_ask.c ---------- */
uint16_t pn_call_can(pn_core_t *c, const call_t *s);                          /* 现在真能做的几件，按钮只看它 */
bool pn_call_may_hand(pn_core_t *c, const call_t *s, bool self);              /* iPhone 上能不能替他拒接、转给 AI。self：不是他点的 */
void pn_call_press(pn_core_t *c, call_t *s, const pn_intent_t *in);
void pn_call_hand(pn_core_t *c, call_t *s);
void pn_call_say(pn_core_t *c, call_t *s, uint8_t tone, const char *text);    /* 说一句，几秒后自己消失 */
void pn_call_ask_wait(pn_core_t *c, call_t *s, uint8_t cmd);                  /* 没人按，可马上就该有下文：先写「正在…」 */
void pn_call_ask_drop(pn_core_t *c, call_t *s);
bool pn_call_ask_ancs(const call_t *s);                                       /* 正等着 iPhone 照办 */
void pn_call_acted(pn_core_t *c, call_t *s);                                  /* iPhone 照办了 */
void pn_call_refused(pn_core_t *c, call_t *s, uint16_t err);
void pn_call_cmd_done(pn_core_t *c, call_t *s, const pn_q_call_cmd_done_t *q);
int  pn_call_cmd(pn_core_t *c, const one_t *k, uint8_t cmd, const char *arg); /* 说一声就行，不等结果 */
const char *pn_call_doing(const call_t *s);                                   /* 「正在接听…」；没在办返回 NULL */
const char *pn_call_sms(pn_core_t *c, int i);                                 /* 拒接时能带的第 i 句，从 0 数；没有返回 NULL */

/* ---------- pn_call_ancs.c ---------- */
void pn_call_ancs_switch(pn_core_t *c, call_t *s);                            /* 该不该收 iPhone 的通知 */
void pn_call_ancs_state(pn_core_t *c, call_t *s, uint8_t st);
void pn_call_notif(pn_core_t *c, call_t *s, const pn_ev_t *ev);
void pn_call_attr(pn_core_t *c, call_t *s, const pn_ev_t *ev);
void pn_call_tidy(char *s);                                                   /* 去掉控制字符、看不见的方向符、两头的空格 */
bool pn_call_same_no(const char *a, const char *b);
bool pn_call_sys(const one_t *k);                                             /* 确实是系统电话。还不知道哪个 App 时是假 */
const char *pn_call_app(const one_t *k);                                      /* 「微信」「网络」；系统电话、还不知道的返回 NULL */

/* ---------- pn_call_talk.c ---------- */
bool pn_call_ai_key(pn_core_t *c, call_t *s, pn_gesture_t g, uint32_t ms);
void pn_call_mic_off(pn_core_t *c, call_t *s);
bool pn_call_can_listen(pn_core_t *c);
void pn_call_listen(pn_core_t *c, call_t *s);                                 /* 开；已经开着 = 停。正问「结束了吗」时 = 还在说 */
void pn_call_listen_off(pn_core_t *c, call_t *s);

/* ---------- pn_call_end.c ---------- */
void pn_call_who(const one_t *k, char *out, size_t cap, bool whole);          /* 名字、号码或「来电」。whole 为假：号码只给后四位 */
void pn_call_out_text(const one_t *k, char *out, size_t cap, uint8_t *tone);
uint32_t pn_call_stay(const one_t *k);
void pn_call_tell(pn_core_t *c, const one_t *k, uint8_t phase, uint8_t reason);   /* 推 call_evt；手机自己报来的不用推 */
void pn_call_save(pn_core_t *c, call_t *s, one_t *k, const pn_q_call_summary_t *q);
void pn_call_settle(pn_core_t *c, call_t *s, one_t *k, bool last);            /* 完了：存记录、记回电、告诉手机。last：要翻篇了，不再等手机的摘要 */
void pn_call_summary(pn_core_t *c, call_t *s, one_t *k, pn_q_call_summary_t *q);
bool pn_call_todo_left(const call_t *s);                                      /* 摘要里还有没转的待办 */
void pn_call_todos(pn_core_t *c, call_t *s);
void pn_call_back(pn_core_t *c, call_t *s);

/* ---------- pn_call_ui.c ---------- */
void pn_call_fill(pn_core_t *c, const call_t *s, pn_call_vm_t *v);
void pn_call_fill_set(pn_core_t *c, const call_t *s, pn_list_vm_t *v);
#define CALL_BLANK(v) do { uint32_t rev_ = (v)->rev; memset((v), 0, sizeof *(v)); (v)->rev = rev_; } while (0)
