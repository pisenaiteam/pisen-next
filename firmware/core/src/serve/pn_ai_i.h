/*
 * pn_ai_i.h —— 按住说话的内部状态。
 *   pn_ai.c       按键、收音、发给手机、等回话、收结果
 *   pn_ai_card.c  结果卡：两颗键、按钮、倒计时、撤销、自动做；屏上写什么
 *   pn_ai_save.c  没连手机时说的话：记下、连上后问、补发、删
 *
 * 说话的问和答由手机写进主页对话（它两边都留，还要标「已撤销」），背夹只出卡，不重复写。
 */
#pragma once
#include "pn_serve_i.h"

#define AI_SHORT_MS      1200           /* 从按下算起，不到这么久当成碰了一下，丢掉。调研 01 §2.9 第 5 条 */
#define AI_LISTEN_MS     62000          /* 满 60 秒 keys 会替用户松手；万一没有，麦克风也不能一直开着 */
#define AI_THINK_MS      20000          /* 手机这么久没动静就说「网络有点慢」。docs/07 第 6 节 */
#define AI_SEND_MS       60000          /* 补发一句，最长 60 秒的声音；手机说了「还在办」以后，也最多再等这么久。待样机定 */
#define AI_CARD_MS       6000           /* 结果卡多久自己收。调研 01 §1.4.27，下面三个也是 */
#define AI_UNDO_MS       10000          /* 能撤销的 */
#define AI_TINY_MS       3000           /* 「太短了」这种看一眼就够的 */
#define AI_AUTO_MS       1600           /* 「名片亮出来了」之后多久真的亮出来 */
#define AI_LIT_MS        60000          /* 不自己收的卡（叫车）最多让屏亮这么久，之后照常熄。待样机定 */
#define AI_ASKS          8              /* 记得最近几句：晚到的结果要认得出是哪一句的 */
#define AI_SAVES         3              /* 没连手机时最多记几句。docs/07 第 6 节 */
#define AI_SAVE_KEEP_MS  (24 * 3600 * 1000LL)     /* 过了一天的话不再问要不要办：多半已经用不着了。待样机定 */

typedef enum { AI_IDLE = 0, AI_LISTEN, AI_THINK, AI_CARD } ai_st_t;

typedef struct {                        /* 说过的一句 */
    pn_p_ai_begin_t b;                  /* 发给手机的那份：编号、哪一类、说的时候眼前是什么 */
    uint32_t ms;                        /* 说了多久 */
    int64_t  at, up_at;                 /* 按下的时刻，Unix 毫秒，0 = 没对过时；松手的时刻，pn_now */
    char     ck[PN_S_ID];               /* 从哪张「现在办吗」的卡补发的 */
    bool     redo;                      /* 没连手机时说的，后来补发 */
    bool     dead;                      /* 不要了：手机那边晚到的也不理 */
    bool     done, shown;               /* 有最后的结果了；给过回话了（含「还在办」） */
    bool     asking;                    /* 手机要他再确认一次，他还没按 */
    bool     noted, kept;               /* 备注带着字挂上了；进过「记录」了 */
} ask_t;

typedef struct {                        /* 没连手机时记下的一句。声音在 ai/<第几格>.opus */
    bool     used, busy, trash;         /* 有话存着；voice 正在写它或发它；文件该删了 */
    bool     wait;                      /* 补发没成：下次连上、或者过一分钟再说 */
    uint8_t  tries;                     /* 备注自己补发，没成过几次 */
    char     req[PN_S_ID];              /* 正在补发的是哪一句（ask_t） */
    pn_p_ai_begin_t b;                  /* 说的时候眼前是什么，补发时照样带上 */
    uint32_t ms;
    int64_t  at, to;                    /* 什么时候说的、留到什么时候，Unix 毫秒；0 = 还没对过时 */
    char     ck[PN_S_ID]; uint32_t rev; /* 问「现在办吗」的那张卡 */
} slot_t;

typedef struct {
    uint8_t  st;                        /* ai_st_t */
    bool     inl;                       /* 在主页展开的对话里说，没有弹层 */
    bool     lit;                       /* 占着屏不让熄 */
    bool     off;                       /* 正在关机 */

    /* 键和麦 */
    bool     held, armed;               /* AI 键按着；按满半秒了 */
    int      h, mic_err;                /* 收音的句柄，0 = 没开；为什么没开成 */
    bool     sent;                      /* ai_begin 已经推出去了 */
    uint8_t  level;
    int64_t  down_at; char rec_id[PN_S_ID]; uint32_t rec_ms;    /* 按下那一刻：Unix 毫秒；正在录哪一场、录到哪儿 */
    char     last_rec[PN_S_ID];         /* 刚停的那场录音：停了以后才听出来的备注还能挂上 */

    ask_t    ask[AI_ASKS]; uint32_t n_ask;
    ask_t   *cur;                       /* 屏上说的是哪一句。st 不是 AI_IDLE 时一定有 */
    char     heard[PN_S_BODY];          /* 听出来的字 */
    char     wait[PN_S_NAME];           /* 等的时候手机说的话，「还在想，再等一下」 */
    uint8_t  under; char under_id[PN_S_ID], where[17];      /* 说话前开着哪个弹层、是哪一条（看完结果要还回去）；那时在哪一页 */

    /* 卡 */
    pn_q_ai_put_t in, res;              /* in 解码用；res 是卡上现在这份，自己出的提示也用它装。2 KB，不放栈上 */
    uint8_t  phase, tone;               /* pn_ai_phase_t、pn_tone_t */
    uint32_t span; int64_t until;       /* 这一步最多停多久；到什么时候，0 = 不自己收 */
    int64_t  shown_at, guard_at, undo_to;       /* 卡是什么时候出来的；到这时才认花钱的按钮；到这时还能撤销，0 = 不能撤 */
    bool     keep;                      /* 等卡收起再进「记录」：能撤销的先不留，免得撤了还在 */
    bool     undoing; uint32_t gen;     /* 撤销发出去了，等手机说撤没撤成；第几次撤销 */
    char     undo_req[PN_S_ID];         /* 撤的是哪一句，还没有下文。卡关掉了也留着：没撤成得告诉他 */
    int      act_no;                    /* 按了卡上的按钮，正在等手机办 */

    slot_t   slot[AI_SAVES], *saving;   /* saving：屏上「正在记下…」说的是哪一格 */
    bool     sweeping, settling;

    pn_timer_t t_end, t_tick, t_auto, t_lit, t_sweep;
    union { pn_m_rec_t rec; pn_m_card_t card; } u;      /* 临时拼一条记录、一张卡用，都有一两 KB，不放栈上 */
} ai_t;

/* ---------- pn_ai.c ---------- */
ai_t *pn_ai(pn_core_t *c);
ask_t *pn_ai_ask(ai_t *s);                                          /* 新的一句，最旧的让位 */
ask_t *pn_ai_find(ai_t *s, const char *req_id);
void pn_ai_tidy(pn_core_t *c, ai_t *s);                             /* 画面被别人换掉了就收场 */
void pn_ai_leave(pn_core_t *c, ai_t *s);                            /* 这一轮结束：关麦、停表、松开屏。弹层不动，由叫的人决定接着显示什么 */
void pn_ai_close(pn_core_t *c, ai_t *s);                            /* 结束并关掉弹层；说话前开着的那个还回去 */
void pn_ai_wait(pn_core_t *c, ai_t *s, uint32_t ms, uint32_t tick); /* 这一步最多停多久（0 = 不自己收）、多久看一眼画面 */
void pn_ai_think(pn_core_t *c, ai_t *s, uint32_t ms);               /* 「正在理解…」，最多等 ms */

/* ---------- pn_ai_card.c ---------- */
void pn_ai_say(pn_core_t *c, ai_t *s, uint8_t phase, uint32_t ms, const char *kicker, const char *head, const char *body);      /* 背夹自己说的一张卡 */
void pn_ai_note(pn_core_t *c, ai_t *s, int err, const char *body);  /* 备注挂上了没有 */
void pn_ai_put(pn_core_t *c, ai_t *s, bool first);                  /* s->in 是眼前这一句的结果：出卡。first = 第一次，不是重发或更新 */
void pn_ai_undone(pn_core_t *c, ai_t *s, bool mine);                /* s->in 是撤销的下文 */
void pn_ai_undo_fail(pn_core_t *c, ai_t *s, const char *head, const char *body);
bool pn_ai_keeps(const pn_q_ai_put_t *q);                           /* 要不要进「记录」 */
void pn_ai_keep(pn_core_t *c, ai_t *s, ask_t *a, const pn_q_ai_put_t *q);
void pn_ai_act(pn_core_t *c, ai_t *s, int no);                      /* 手机办事有进展 */
bool pn_ai_card_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms);
bool pn_ai_card_intent(pn_core_t *c, void *st, const pn_intent_t *in);
void pn_ai_fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov);

/* ---------- pn_ai_save.c ---------- */
void pn_ai_save_init(pn_core_t *c, ai_t *s);
bool pn_ai_save_full(const ai_t *s);
bool pn_ai_save(pn_core_t *c, ai_t *s);                             /* 把刚说完的这一句记下来。false = 没记成 */
void pn_ai_save_tick(pn_core_t *c, ai_t *s);                        /* 刚连上手机、每过一分钟：过期的删掉，没办的问一次 */
void pn_ai_save_wipe(pn_core_t *c, ai_t *s);
