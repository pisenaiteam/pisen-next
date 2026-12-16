/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 会话内部：call_session.c 管阶段、命令、计时；call_talk.c 管跟对方说话；call_minutes.c 管挂断后的纪要。
 */
#pragma once
#include "ca_dialog.h"
#include "ca_extract.h"
#include "ca_json.h"
#include "ca_reply.h"
#include "ca_rewrite.h"
#include "ca_text.h"
#include "ca_time.h"
#include "ca_turn.h"
#include "call_route.h"
#include "call_session.h"

/* docs/02-协议.md 第 10 节 */
enum {
    CAN_ANSWER = 1 << 0,
    CAN_REJECT = 1 << 1,
    CAN_SMS = 1 << 2,
    CAN_HANDOFF = 1 << 3,
    CAN_HANGUP = 1 << 4,
    CAN_TAKEOVER = 1 << 5,
    CAN_SAY = 1 << 6,
    CAN_MODE = 1 << 7,
    CAN_SPEAKER = 1 << 8,
    CAN_LISTEN = 1 << 9,
};

typedef enum { PH_RINGING = 0, PH_HANDOFF, PH_AI, PH_OWNER, PH_ENDED } phase_t;
typedef enum { OP_ANSWER = 0, OP_REJECT, OP_HANDOFF, OP_HANGUP, OP_TAKEOVER, OP_SPEAKER, OP_LISTEN, OP_N } op_t;
typedef enum { WO_NONE = 0, WO_ALERT, WO_TAKEOVER } wait_owner_t;

/* 每个时刻一格，0 = 没在计时 */
enum {
    T_HANDOFF = 0,   /* 倒数到点，交给 AI */
    T_PHASE,         /* 这个阶段最多待多久 */
    T_WAIT,          /* 等本人来接 */
    T_SAY,           /* 念完的消息丢了也不能卡住 */
    T_ASK,
    T_IDLE,          /* 对方不吭声 */
    T_SILENT,        /* 两边都没动静，别一直占着线 */
    T_TALK,          /* 「说完了」丢了 */
    T_MINUTES,
    T_OP,            /* 动作没回音，往后 OP_N 格 */
    T_N = T_OP + OP_N,
};

#define CS_HISTORY   16      /* 发给模型的最近几轮 */
#define CS_LINES_MAX 2000
#define CS_CIDS      8

typedef struct {
    int seq;
    ca_who_t who;
    int64_t at;              /* 第几毫秒说的 */
    char *text;
    bool off;                /* 没念出去的，不算进纪要 */
} cs_line_t;

typedef struct {
    char *user, *ai;
} cs_turn_t;

struct call_session {
    call_book_t *book;
    call_settings_t set;
    call_cfg_t cfg;

    char call_id[33], backend[8];
    bool demo, remote, system, brain, busy_call, ends;
    unsigned can;
    char number[CALL_NUMBER_LEN], name[64];
    bool contact;
    call_owner_t owner;
    char owner_note[128];
    int64_t free_at, epoch;  /* epoch = 开始那一刻，秒；0 = 不知道 */
    int tz;
    unsigned seed;
    char call_mode[8];

    call_route_t route;
    call_persona_t persona;  /* 空字段已经从模板补齐 */
    bool own_persona;        /* 专门给这个人设的 */

    int64_t t0, now, tm[T_N], down_at;
    bool down;
    char **out;              /* 还没取走的输出 */
    int out_head, out_n;
    char *last_state;

    phase_t phase;
    const char *by, *reason; /* 协议 call_by / call_reason 的名字 */
    bool connected, ai_spoke, drop, rejected, handoff_failed, guess, listening, no_auto, finished;
    bool answered;           /* 接听的动作成了，等接通 */
    bool owner_hung, todo_missed;   /* 本人按的挂断；没接到要记一条回电 */
    int own_lines;           /* 旁听到的、挂断后补的，有几句 */
    int64_t at_ring, at_number, at_conn, dur;
    const char *op_cmd[OP_N];  /* 这个动作是哪个命令要的，NULL = 自己要的 */
    bool op_wait[OP_N], op_on[OP_N];

    cs_line_t *lines;
    int n_lines, seq, part_seq;

    /* ---- 跟对方说话 ---- */
    ca_dialog_t dlg;
    ca_turn_t turn;
    char greeting[256], caller[64], purpose[192], urgency[24], category[32];
    cs_turn_t hist[CS_HISTORY];
    int n_hist;
    ca_sb_t heard, told;     /* 对方说过的全部、机主打字念出去的全部：守住底线时要对照 */
    char *unsent;            /* 对方说了、还没进历史的 */
    size_t asked;            /* 其中多少已经交给模型 */
    bool fresh;              /* 有新的一句还没处理 */
    int ids;                 /* ask 和 say 的编号 */
    int ask_id, rw_id, sug_id, minutes_id;
    int tries;               /* 这一轮问了几次模型 */
    int say_id, say_seq;     /* say_seq = 正在念的是哪条打字消息，0 = AI 说的 */
    const char *say_kind;
    char *say_text, *next_say;
    const char *next_kind;
    char *typed;             /* 打字那句改好了，等正在念的念完 */
    ca_after_t after, next_after;
    bool say_retry, talking, hanging, engaged, idle_asked, model_failed, transfer_failed, risk_noted;
    wait_owner_t wait;
    const char *take_cmd;    /* 「您稍等」念完就去请本人 */
    char hold[CA_SAY_MAX], opt[CA_SUGGEST_N][CA_SUGGEST_MAX];
    int n_opt, round;        /* 打字模式第几次等本人 */
    int64_t opt_until;       /* 下面三个：上次推出去的是什么样 */
    int opt_n, opt_round;
    int turns, errors, misheard, nospeech;
    const call_scene_t *scene;
    struct {
        char *text;
        int64_t end;         /* 念完的时刻，0 = 还在念 */
    } said[4];               /* 最近说过的，认回声用 */
    int n_said;
    struct {
        char cid[33];
        int64_t at;
        int seq;
    } cids[CS_CIDS];
    int n_cids;
    struct {
        int asks, fails, echoes, guarded, raw, rewritten;
    } stat;

    int minutes_try;
};

/* call_session.c */
cJSON *cs_new(const char *what);               /* {"do":what} */
void cs_emit(call_session_t *s, cJSON *o);     /* 连 o 一起收走 */
void cs_tip(call_session_t *s, const char *code, const char *text);
void cs_cmd_done(call_session_t *s, const char *cmd, const char *err, int seq, const char *cid);
void cs_phone(call_session_t *s, op_t op, const char *cmd, bool on, const char *sms);
/* 动作有了结果：回命令。没在等这个动作返回 false */
bool cs_settle(call_session_t *s, op_t op, const char *err);
int cs_line(call_session_t *s, ca_who_t who, const char *text, const char *st);
void cs_line_update(call_session_t *s, int seq, const char *text, const char *st);
void cs_end(call_session_t *s, const char *reason);
int64_t cs_epoch(const call_session_t *s);
const char *cs_he(const call_session_t *s);    /* 跟对方提到机主时怎么叫 */
bool cs_trusted(const call_session_t *s);
void cs_label(const call_session_t *s, char *out, size_t cap);   /* 聊出来的是什么事：「外卖 · 不急」 */

/* call_talk.c */
void talk_begin(call_session_t *s);
void talk_stop(call_session_t *s);             /* 离开 AI 阶段：没念的、没回的都作废 */
void talk_hang(call_session_t *s, const char *cmd);   /* 不说了，挂断 */
void talk_hear(call_session_t *s, const char *text, bool fail);
void talk_resume(call_session_t *s);           /* 空下来了：看看有没有攒着没答的 */
bool talk_model(call_session_t *s, int id, const char *text);   /* text = NULL：没调成 */
void talk_said(call_session_t *s, int id, bool ok);
void talk_say(call_session_t *s, const char *text, int raw, const char *cid);
void talk_mode(call_session_t *s, const char *mode);
void talk_typing(call_session_t *s);
void talk_takeover(call_session_t *s, const char *cmd);
void talk_takeover_failed(call_session_t *s);
void talk_dismiss(call_session_t *s);
void talk_tick(call_session_t *s);
int64_t talk_next(const call_session_t *s);
void talk_fire(call_session_t *s, int timer);
void talk_relink(call_session_t *s);

int cs_ask_minutes(call_session_t *s, const char *sys, const char *user, bool backup);

/* call_minutes.c */
void minutes_begin(call_session_t *s);
bool minutes_model(call_session_t *s, int id, const char *text);
void minutes_timeout(call_session_t *s);
void minutes_note(call_session_t *s, const char *text);
