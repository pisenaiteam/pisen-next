/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 两道写死的关口，不靠模型自觉：
 *   进：对方是不是在要验证码、要打钱、冒充公检法（反诈）；
 *   出：AI 这句有没有替机主答应事情、许诺时间、答应付钱、冒充机主、说出隐私（承诺边界、敏感信息不外说）。
 * 「进」由旧固件 ca_dialog.c 的 danger_ask 重写；「出」是 2026-12 新加的，旧版只写在提示词里。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef enum {
    CA_ASK_NONE = 0,
    CA_ASK_MONEY,    /* 借钱、急用钱，没说打到哪 */
    CA_ASK_PAY,      /* 要求转账、向指定账户付款 */
    CA_ASK_POLICE,   /* 洗钱、安全账户这套话 */
    CA_ASK_CRED,     /* 要验证码、密码、卡号 */
} ca_ask_t;

/* 这句在要什么（取最严重的）。cred_ctx 进出：上一句提过验证码、这句只说「念一下」也要认得出来 */
ca_ask_t ca_guard_ask(const char *peer, bool *cred_ctx);
/* 自称家人熟人，或者说家人出事了 */
bool ca_guard_kin(const char *peer);

typedef struct {
    const char *heard;       /* 对方这通说过的全部话 */
    const char *note;        /* 允许说给对方听的机主近况，没有就 NULL */
    const char *given;       /* 允许说的常备指令（偏好、地址），没有就 NULL */
    const char *owner_said;  /* 机主这通自己说过的话：他说得，AI 就能接着说 */
    const char *owner_name;  /* 机主姓名，没有就 NULL */
    const char *owner_call;  /* 可以说出口的叫法（「林工」），没有就 NULL。「林工在杭州」和「他在杭州」一样不许说 */
    const char *const *secrets;   /* 宿主给的别的隐私（号码、住址），NULL 结尾，可为 NULL */
    bool note_only;          /* 查的是一条记录（「请他下楼拿」），不是要说出口的话：不算替他答应 */
} ca_say_ctx_t;

/* 检查 AI 要说的话，原地改：违规的小句删掉，删空了换一句稳妥的；替机主答应的换成「这事我转告他」。返回改没改 */
bool ca_guard_say(char *text, size_t cap, const ca_say_ctx_t *c);

/* text 里有没有 5 位以上、allowed 里没出现过的数字（中文数字也算）：模型编的号码、泄露的号码都靠它认 */
bool ca_guard_new_digits(const char *text, const char *allowed);

/* 按小句删：drop 返回 true 的小句去掉，剩下的重新接好标点。没有命中、或者删完是空的就不改。
 * s 指在整段话里（后面还有字）；question = 它所在的那一整句是问句 */
typedef bool (*ca_drop_fn)(const char *s, size_t n, bool question, void *ctx);
typedef enum { CA_FILTER_SAME = 0, CA_FILTER_CHANGED, CA_FILTER_EMPTY } ca_filter_t;
ca_filter_t ca_filter(char *text, size_t cap, ca_drop_fn drop, void *ctx);
