/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 对话规则：意图和情绪的状态、问过什么不再问、按意图的说法、推销探询、底线收尾、系统提示词。
 * 由旧固件 call_agent/src/ca_dialog.c（2026-10-23 起，10-30 加打字回复和推销探询）拆出，2026-12 改过：
 * 去掉全局变量（云端一个进程要同时接很多通）、提示词改成按需分配、底线判断移到 ca_guard。
 *
 * 意图状态：未知 →（把握 ≥ 0.6）猜测 →（同一意图连续两轮，或把握 ≥ 0.85）确认；
 * 确认后改口：新意图把握 ≥ 0.85 立即改，否则要连续两轮。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "ca_guard.h"

typedef enum {
    CA_Q_NAME = 0,    /* 称呼 */
    CA_Q_PURPOSE,     /* 事由 */
    CA_Q_URGENCY,     /* 急不急 */
    CA_Q_SOURCE,      /* 哪边找他的（意图未知时的轻问） */
    CA_Q_COUNT,
} ca_q_t;
#define CA_Q_BIT(q) (1u << (q))

typedef enum {
    CA_INTENT_UNKNOWN = 0,
    CA_INTENT_DELIVERY,   /* 快递外卖 */
    CA_INTENT_SALES,      /* 推销 */
    CA_INTENT_WORK,       /* 工作 */
    CA_INTENT_FRIEND,     /* 亲友 */
    CA_INTENT_SCAM,       /* 诈骗嫌疑 */
    CA_INTENT_OTHER,      /* 其他 */
    CA_INTENT_COUNT,
} ca_intent_t;

typedef enum { CA_ISTATE_UNKNOWN = 0, CA_ISTATE_GUESS, CA_ISTATE_CONFIRMED } ca_istate_t;

typedef enum {
    CA_MOOD_CALM = 0,     /* 平静 */
    CA_MOOD_URGENT,       /* 着急 */
    CA_MOOD_IMPATIENT,    /* 不耐烦 */
    CA_MOOD_FRIENDLY,     /* 友好 */
    CA_MOOD_ANGRY,        /* 愤怒 */
    CA_MOOD_COUNT,
} ca_mood_t;

typedef enum { CA_ACT_LISTEN = 0, CA_ACT_END, CA_ACT_TRANSFER } ca_act_t;

typedef enum {
    CA_MODE_AUTO = 0,     /* 对方说完就答 */
    CA_MODE_TYPED,        /* 我来打字：对方说完给候选、等机主打字，超时才自己答 */
    CA_MODE_LISTEN,       /* 旁听：不开口，只转写 */
    CA_MODE_COUNT,
} ca_mode_t;

typedef enum { CA_SALES_PROBE = 0, CA_SALES_BLOCK } ca_sales_mode_t;   /* 推销：先听听 / 一句谢绝 */

typedef enum {
    CA_SALES_PRODUCT = 0, /* 卖什么 */
    CA_SALES_PRICE,       /* 多少钱、怎么收费 */
    CA_SALES_TERMS,       /* 期限、条件 */
    CA_SALES_EDGE,        /* 比同类好在哪 */
    CA_SALES_CONTACT,     /* 怎么联系、后续 */
    CA_SALES_N,
} ca_sales_item_t;

typedef enum { CA_WHO_PEER = 0, CA_WHO_AI, CA_WHO_OWNER } ca_who_t;   /* 对方 / AI / 机主（打字） */

#define CA_CONV_N          8      /* 对话流最近几句（改写、候选提示用） */
#define CA_CONV_MAX        160
#define CA_SALES_MAX_TURNS 6
#define CA_RECENT_N        2
#define CA_RECENT_MAX      160
#define CA_CONF_GUESS      0.6f
#define CA_CONF_CONFIRM    0.85f
#define CA_SAY_CHARS       120    /* AI 一次最多说这么多字，模型跑飞时截在句尾 */

typedef struct {
    ca_who_t who;
    char text[CA_CONV_MAX];
} ca_line_t;

typedef struct {
    unsigned char asked[CA_Q_COUNT];      /* 本通问过几次（含开场白） */
    bool greet_asked[CA_Q_COUNT];         /* 开场白里问过 */
    char recent[CA_RECENT_N][CA_RECENT_MAX];   /* 最近说过的话，旧的在前 */
    int n_recent;
    ca_intent_t intent;                   /* 当前采用的意图（UNKNOWN = 还没采用） */
    ca_istate_t istate;
    float conf;
    int streak;                           /* 当前意图连续被观察到的轮数 */
    ca_intent_t pending;                  /* 确认后出现的另一个意图（把握不够，等第二轮） */
    ca_mood_t mood;
    char next[48];                        /* 模型说下一步最想弄清的事（none 为空） */
    int switches;                         /* 意图改了几次 */
    char last_ack[16];                    /* 上一句开头的回应词 */
    unsigned ack_idx;
    int name_mentions;                    /* 叫过对方称呼几次 */
    int replies;                          /* 模型回复轮数 */
    int hour;                             /* 本地小时，-1 = 不知道 */
    unsigned bye_seed;                    /* 收尾话术轮换 */
    ca_line_t conv[CA_CONV_N];            /* 旧的在前，含开场白 */
    int n_conv;
    int owner_lines;                      /* 机主打字几句（决定能不能学常备指令） */
    ca_sales_mode_t sales_mode;
    int sales_max_turns;
    unsigned char sales_asked[CA_SALES_N];
    bool sales_known[CA_SALES_N];
    /* 底线：对方还没被回应的几句话合起来在要什么 */
    ca_ask_t ask;
    bool cred_ctx;                        /* 上一句提过验证码 */
    bool kin;                             /* 这通自称过家人熟人 */
    bool trusted;                         /* 号码在名单里是熟人 / VIP：要钱不按诈骗算，但也不许答应 */
    bool risk;
    char risk_why[48];
} ca_dialog_t;

/* 本通已知信息（模型每轮 notes 合并出来的）和环境 */
typedef struct {
    const char *number;                   /* 只取尾号四位进提示词 */
    const char *caller, *purpose, *urgency, *category;
    int turns;
    const char *greeting;                 /* 实际说的开场白 */
    const char *owner_ctx;                /* 允许告诉对方的机主近况，可空 */
    const char *owner_call;               /* 提到机主时怎么叫，空 = 「他」 */
    const char *now_text;                 /* 「2026年10月30日 星期五 19:30」，可空 */
    int max_turns;                        /* 0 = 不限 */
    ca_mode_t mode;
    const char *persona_block;            /* call_persona_prompt_block 的结果，NULL = 没命中人设 */
    const char *persona_name;             /* 改写、候选提示里的「对方」 */
    const char *scene_block;              /* 意图确认且命中常备指令时 */
    const char *scene_index_line;         /* 意图没确认前：已采用的常备指令一行索引 */
    const ca_say_ctx_t *guard;            /* 出口检查用，NULL = 什么都不许说 */
} ca_known_t;

/* 模型一轮回复；缺的字段给 NULL、confidence 给负数 */
typedef struct {
    const char *say;
    ca_act_t act;
    const char *intent;
    float confidence;
    const char *mood;
    const char *next;
    bool risk;
    const char *sales[CA_SALES_N];
} ca_reply_t;

/* 新一通：清零，开场白里问到的记为问过。seed 决定收尾话术从哪句开始轮换 */
void ca_dialog_reset(ca_dialog_t *d, const char *greeting, int hour, unsigned seed);
void ca_dialog_set_sales(ca_dialog_t *d, ca_sales_mode_t mode, int max_turns);

/* 说出口 / 听到 / 机主打字念出去一句 */
void ca_dialog_note_said(ca_dialog_t *d, const char *text);
void ca_dialog_note_heard(ca_dialog_t *d, const char *text);
void ca_dialog_note_owner(ca_dialog_t *d, const char *said);

/* 这句话问了哪些问题（CA_Q_BIT 位或），只看问句 */
unsigned ca_dialog_questions(const char *text);
bool ca_dialog_is_question(const char *text);
bool ca_dialog_exhausted(const ca_dialog_t *d, ca_q_t q);
/* 去掉问到 mask 的小句 / 含客服腔的小句（原地）；剩下为空则不改，返回 false */
bool ca_dialog_strip(char *text, size_t cap, unsigned mask);
bool ca_dialog_strip_banned(char *text, size_t cap);
/* 「未知」「不详」「无」都不算已知 */
bool ca_dialog_known_value(const char *v);

ca_intent_t ca_dialog_intent_parse(const char *s);
const char *ca_dialog_intent_name(ca_intent_t i);     /* 快递外卖 / 推销 / … 与模型输出同名 */
ca_mood_t ca_dialog_mood_parse(const char *s);
const char *ca_dialog_mode_name(ca_mode_t m);          /* auto / typed / listen */
int ca_dialog_mode_parse(const char *s);               /* 不认识返回 -1 */
/* 一轮观察：更新意图状态，返回意图变没变 */
bool ca_dialog_observe(ca_dialog_t *d, ca_intent_t obs, float conf, ca_mood_t mood, const char *next);
/* 屏上标签：「像是快递 · 不急」「工作 · 很急」；还没采用意图时为空串。name = 换个说法（「外卖」），可 NULL */
void ca_dialog_intent_label(const ca_dialog_t *d, const char *name, const char *urgency, char *out, size_t cap);

unsigned ca_dialog_sales_questions(const char *text);
void ca_dialog_note_sales(ca_dialog_t *d, const char *const vals[CA_SALES_N]);
int ca_dialog_sales_known_count(const ca_dialog_t *d);
const char *ca_dialog_sales_key(ca_sales_item_t i);

/* 对方这几句已经踩了底线（要验证码、要转账、冒充家人要钱）：out 给出拒绝并道别的话，不用再问模型 */
bool ca_dialog_refuse_now(ca_dialog_t *d, const ca_known_t *k, char *out, size_t cap);
/* 处理模型一轮回复，out 是真正要念的话，返回动作。不调用 note_said，说出口了再由调用者记 */
ca_act_t ca_dialog_on_reply(ca_dialog_t *d, const ca_known_t *k, const ca_reply_t *r, char *out, size_t cap);

const char *ca_dialog_misheard_line(int n);   /* 本通第 n 次没听清（从 1 起） */
const char *ca_dialog_giveup_line(void);
const char *ca_dialog_idle_line(void);
const char *ca_dialog_invalid_line(void);     /* 模型回了解析不出的东西时念这句 */
const char *ca_dialog_bye_line(unsigned idx);
void ca_dialog_bye_for(ca_dialog_t *d, const char *purpose, char *out, size_t cap);
const char *ca_dialog_daypart(int hour);      /* 早上 / 中午 / 下午 / 晚上；不知道几点返回 NULL */
/* 以「您好」开头的开场白换成「晚上好」等 */
void ca_dialog_greeting(const char *base, int hour, char *out, size_t cap);

/* 本轮系统提示（调用者 free）；内存不够返回 NULL */
char *ca_dialog_prompt(const ca_dialog_t *d, const ca_known_t *k);
