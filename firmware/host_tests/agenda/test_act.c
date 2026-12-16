/* 请手机办事：发了什么、每种回音怎么说、绝不自己重发、断线断电以后怎么交代；入会弹层；各种胶囊按下去办什么 */
#include "agenda_t.h"

/* 叫车弹层上选着的条件，-1 = 弹层上没有。换掉假服务里那个 */
static int g_chips = -1;
int pn_ride_chips(pn_core_t *c, char out[PN_MAX_CHIPS][PN_S_SHORT]) { (void)c; for (int i = 0; i < g_chips; i++) pn_copy(out[i], i ? "two" : "cheap", PN_S_SHORT); return g_chips; }

/* 同时在路上的推送满了：pn_push 当场就不收。换掉假服务里那个，别的照旧 */
static int g_push_err;
int pn_push(pn_core_t *c, cJSON *b, int flags, pn_push_cb_t cb, void *arg)
{
    fake_sv_t *s = &fake_of(c)->sv;
    if (g_push_err || (!s->linked && !(flags & PN_PUSH_KEEP))) { cJSON_Delete(b); return g_push_err ? g_push_err : PN_E_LINK; }
    s->push[s->n_push++] = (fake_push_t){ b, flags, cb, arg, false };
    return PN_OK;
}

#define SILENT "手机没回应，去手机上看看"
#define GONE   "手机断开了，去手机上看看"

static int N_DO(fake_t *f) { return fake_push_n(f, "act_do"); }
static const cJSON *do_(fake_t *f, int nth) { return fake_push(f, "act_do", nth); }
static const char *do_s(fake_t *f, int nth, const char *k) { return pn_js(do_(f, nth), k, ""); }
static const pn_act_t *A(fake_t *f, int no) { static const pn_act_t none; const pn_act_t *a = pn_act_get(f->c, no); return a ? a : &none; }

/* 手机说进展。more 以逗号开头 */
static const char *put_id(fake_t *f, const char *id, const char *run, const char *st, const char *more)
{
    static char q[1500]; const char *e;
    snprintf(q, sizeof q, "{\"act_id\":\"%s\",\"run\":\"%s\",\"st\":\"%s\"%s}", id, run, st, more ? more : "");
    cJSON_Delete(fake_rpc(f, "act_put", q, &e));
    return e;
}
static const char *put_(fake_t *f, int no, const char *st, const char *more)
{
    static const char *const RUN[] = { "none", "ding_join", "ding_accept", "ding_decline", "ride_estimate", "ride_order", "ride_cancel", "ride_open", "ride_check", "price_query", "price_pick", "nav", "callback", "open_phone", "resume_do", "resume_drop", "rec_retry" };
    return put_id(f, A(f, no)->act_id, RUN[A(f, no)->run], st, more);
}
static const fake_sv_t *sv(fake_t *f) { return &f->sv; }
static int last_trace(fake_t *f, uint16_t code) { for (int i = sv(f)->n_trace - 1; i >= 0; i--) if (sv(f)->trace[i].code == code) return i; return -1; }
static int add_card(fake_t *f, const char *id, const char *ref) { pn_m_card_t *k = &f->sv.card[f->sv.n_card]; memset(k, 0, sizeof *k); PN_COPY(k->id, id); PN_COPY(k->ref, ref); return f->sv.n_card++; }
static fake_t *with_meeting(void)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-0123456789abcdef", "产品评审", AT(14, 10), 60, "\"join\":true"), ev_("ev-2", "晚饭", AT(19, 0), 90, "\"ride\":true,\"place\":\"鹿港小镇\""))), "ok");
    return f;
}
static int join(fake_t *f) { return pn_act_do(f->c, PNE_RUN_DING_JOIN, "cj-0123456789abcdef", "ev-0123456789abcdef", NULL, true); }

/* ==================== 入会，一路顺利 ==================== */

PN_TEST(join_all_the_way)
{
    fake_t *f = with_meeting(); const pn_join_vm_t *v = JOINV(f);
    const int no = join(f); fake_settle(f);
    CHECK(no > 0); CHECK_INT(N_DO(f), 1); CHECK_STR(do_s(f, 0, "run"), "ding_join"); CHECK_STR(do_s(f, 0, "card_id"), "cj-0123456789abcdef"); CHECK_STR(do_s(f, 0, "ref"), "ev-0123456789abcdef");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(do_(f, 0), "confirmed"))); CHECK_INT(pn_jn(do_(f, 0), "at", 0), AT(14, 5)); CHECK(!cJSON_HasObjectItem(do_(f, 0), "arg")); CHECK(!cJSON_HasObjectItem(do_(f, 0), "chips"));
    CHECK(pn_id_ok(do_s(f, 0, "act_id"))); CHECK_STR(do_s(f, 0, "act_id"), A(f, no)->act_id);
    CHECK_INT(f->sv.push[f->sv.n_push - 1].flags, PN_PUSH_ACK);              /* 要确认，但断线时绝不留着补发 */
    CHECK_INT(fake_trace_n(f, PN_T_JOIN_DO), 1);
    CHECK_INT(OV(f), PN_OV_JOIN); CHECK_STR(v->kicker, "入会 · 14:10 产品评审"); CHECK_STR(v->title, "正在请手机打开会议…"); CHECK_STR(v->body, "手机收到后就开始。"); CHECK_INT(v->tone, PN_TONE_ACCENT);
    CHECK_INT(v->steps.n, 2); CHECK_STR(v->steps.s[0].label, "打开会议软件"); CHECK_INT(v->steps.s[0].st, PN_STEP_NOW); CHECK_STR(v->steps.s[1].label, "在软件里入会"); CHECK_INT(v->steps.s[1].st, PN_STEP_TODO);
    CHECK_STR(v->hint, "关掉这张卡也会接着办"); CHECK(!v->yes.on); CHECK_STR(v->yes.label, "好"); CHECK(!v->no.on); CHECK_STR(v->no.label, "");
    CHECK(LEFT(f)); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); CHECK_INT(OV(f), PN_OV_JOIN);          /* 还没结果：左键不动作 */
    fake_push_ack(f, "act_do", 0, PN_OK); CHECK(A(f, no)->waiting); CHECK_INT(A(f, no)->st, PNE_ACT_ST_ACCEPTED);
    CHECK_STR(put_(f, no, "running", ",\"step\":0,\"steps\":[\"打开钉钉\",\"在钉钉里加入\"],\"text\":\"正在打开钉钉\""), "ok");
    CHECK(!A(f, no)->waiting); CHECK_INT(A(f, no)->st, PNE_ACT_ST_RUNNING); CHECK_STR(v->steps.s[0].label, "打开钉钉"); CHECK_STR(v->body, "正在打开钉钉"); CHECK_STR(v->title, "正在请手机打开会议…"); CHECK_INT(f->sv.n_result, 0);
    CHECK_STR(put_(f, no, "handed_off", ",\"step\":1,\"title\":\"已在手机上打开钉钉\",\"text\":\"在钉钉里点一下「加入」\""), "ok");
    CHECK_STR(v->title, "已在手机上打开钉钉"); CHECK_STR(v->body, "在钉钉里点一下「加入」"); CHECK_INT(v->tone, PN_TONE_OK); CHECK_INT(v->steps.s[0].st, PN_STEP_DONE); CHECK_INT(v->steps.s[1].st, PN_STEP_NOW);
    CHECK_STR(v->hint, "想录这场会：按住左键，圆环转满就松手"); CHECK(v->yes.on);
    CHECK_INT(fake_trace_n(f, PN_T_JOIN_SHOW), 1);
    CHECK_INT(f->sv.n_result, 1); CHECK_STR(f->sv.result[0].id, "cj-0123456789abcdef"); CHECK_STR(f->sv.result[0].text, "已在手机上打开钉钉"); CHECK(f->sv.result[0].counted);
    /* 真进会了没有，10、30、60 秒各请手机查一次 */
    const int64_t t0 = f->now;
    fake_run(f, 9999); CHECK_INT(fake_push_n(f, "poke"), 0);
    fake_run(f, 1); CHECK_INT(fake_push_n(f, "poke"), 1); CHECK_STR(pn_js(fake_push(f, "poke", 0), "why", ""), "meeting_check"); CHECK_STR(pn_js(fake_push(f, "poke", 0), "act_id", ""), A(f, no)->act_id);
    fake_run(f, 20000); CHECK_INT(fake_push_n(f, "poke"), 2); CHECK_INT(f->now - t0, 30000);
    CHECK_STR(put_(f, no, "success", ",\"title\":\"已入会\""), "ok");
    CHECK_STR(v->title, "已入会"); CHECK_INT(v->steps.s[1].st, PN_STEP_DONE); CHECK_STR(f->sv.result[1].text, "已入会");
    fake_run(f, 60000); CHECK_INT(fake_push_n(f, "poke"), 2);              /* 查到了就不再查 */
    /* 后到的旧消息 */
    CHECK_STR(put_(f, no, "handed_off", ",\"title\":\"已在手机上打开钉钉\""), "ok"); CHECK_STR(put_(f, no, "running", NULL), "ok"); CHECK_STR(put_(f, no, "failed", NULL), "ok");
    CHECK_INT(A(f, no)->st, PNE_ACT_ST_SUCCESS); CHECK_STR(v->title, "已入会"); CHECK_INT(fake_trace_n(f, PN_T_JOIN_SHOW), 1);
    CHECK(LEFT(f)); CHECK_INT(OV(f), PN_OV_NONE);
    CHECK_INT(N_DO(f), 1); CHECK_INT(f->sv.n_talk, 0);                      /* 办成了由手机往对话里写 */
    fake_free(f);
}

/* 手机一个字都没给时背夹自己写的：没查到进会之前，哪儿都不能出现「已入会」 */
PN_TEST(words_of_our_own)
{
    static const struct { const char *st, *title, *body; uint8_t tone, s0, s1; } T[] = {
        { "accepted",     "正在请手机打开会议…", "手机收到了，正在办",           PN_TONE_ACCENT, PN_STEP_NOW,  PN_STEP_TODO },
        { "running",      "正在请手机打开会议…", "手机正在办",                   PN_TONE_ACCENT, PN_STEP_NOW,  PN_STEP_TODO },
        { "handed_off",   "会议已在手机上打开",   "已在手机上打开",               PN_TONE_OK,     PN_STEP_DONE, PN_STEP_NOW },
        { "need_phone",   "去手机上点一下",       "去手机上点一下",               PN_TONE_WARN,   PN_STEP_WARN, PN_STEP_TODO },
        { "need_confirm", "要再确认一次",         "要你再确认一次",               PN_TONE_WARN,   PN_STEP_WARN, PN_STEP_TODO },
        { "failed",       "没办成",               "没办成，再按一次试试",         PN_TONE_WARN,   PN_STEP_WARN, PN_STEP_TODO },
        { "unknown",      "不知道办成没有",       "还不知道办成没有，去手机上看看", PN_TONE_WARN, PN_STEP_WARN, PN_STEP_TODO },
        { "success",      "已入会",               "办好了",                       PN_TONE_OK,     PN_STEP_DONE, PN_STEP_DONE },
    };
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) {
        fake_t *f = with_meeting(); const pn_join_vm_t *v = JOINV(f); const int no = join(f); fake_push_ack(f, "act_do", 0, PN_OK);
        CHECK_STR(put_(f, no, T[i].st, NULL), "ok");
        CHECK_STR(v->title, T[i].title); CHECK_STR(v->body, T[i].body); CHECK_INT(v->tone, T[i].tone); CHECK_INT(v->steps.s[0].st, T[i].s0); CHECK_INT(v->steps.s[1].st, T[i].s1);
        CHECK_STR(A(f, no)->title, "入会");
        if (strcmp(T[i].st, "success")) { cJSON *d = fake_dump(f); char *s = cJSON_PrintUnformatted(d); CHECK(!strstr(s, "已入会")); free(s); cJSON_Delete(d); for (int k = 0; k < f->sv.n_result; k++) CHECK(!strstr(f->sv.result[k].text, "已入会")); }
        fake_free(f);
    }
}

/* 「参加并入会」和「只回复参加」 */
PN_TEST(accept)
{
    fake_t *f = with_meeting(); const pn_join_vm_t *v = JOINV(f);
    int k = add_card(f, "cj-0123456789abcdef", "ev-0123456789abcdef"); f->sv.card[k].n_chips = 2; PN_COPY(f->sv.card[k].chips[0].key, "accept"); PN_COPY(f->sv.card[k].chips[1].key, "accept_only"); f->sv.card[k].chips[0].sel = true;
    int no = pn_act_do(f->c, PNE_RUN_DING_ACCEPT, "cj-0123456789abcdef", "ev-0123456789abcdef", NULL, true); fake_settle(f);
    CHECK_INT(OV(f), PN_OV_JOIN); CHECK_INT(v->steps.n, 3); CHECK_STR(v->steps.s[0].label, "回复参加"); CHECK_STR(pn_js(cJSON_GetArrayItem(cJSON_GetObjectItem(do_(f, 0), "chips"), 0), "", cJSON_GetArrayItem(cJSON_GetObjectItem(do_(f, 0), "chips"), 0)->valuestring), "accept");
    f->sv.card[k].chips[0].sel = false; f->sv.card[k].chips[1].sel = true;
    const int no2 = pn_act_do(f->c, PNE_RUN_DING_ACCEPT, "cj-0123456789abcdef", "ev-0123456789abcdef", NULL, true); fake_settle(f);
    CHECK(no2 != no);                                                       /* 条件换了就不是同一件 */
    CHECK_STR(v->kicker, "回复 · 14:10 产品评审"); CHECK_STR(v->title, "正在请手机回复「参加」…"); CHECK_INT(v->steps.n, 1); CHECK_STR(v->steps.s[0].label, "回复参加");
    CHECK_STR(put_(f, no2, "success", NULL), "ok"); CHECK_STR(v->title, "已回复「参加」"); CHECK_STR(v->hint, "");          /* 只回复参加：没有要录的会 */
    CHECK_INT(fake_trace_n(f, PN_T_JOIN_DO), 0); CHECK_INT(fake_trace_n(f, PN_T_JOIN_SHOW), 0);          /* 「一键入会」那条链两头都不记它 */
    /* 一个条件都没选，也要说清楚是空的 */
    f->sv.card[k].chips[1].sel = false;
    no = pn_act_do(f->c, PNE_RUN_DING_DECLINE, "cj-0123456789abcdef", "ev-0123456789abcdef", NULL, true); fake_settle(f);
    CHECK(no > 0); CHECK(cJSON_IsArray(cJSON_GetObjectItem(do_(f, 2), "chips"))); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(do_(f, 2), "chips")), 0);
    fake_free(f);
}

/* 关掉弹层，事情照样在办 */
PN_TEST(closing_does_not_stop_it)
{
    fake_t *f = with_meeting(); const int no = join(f); fake_push_ack(f, "act_do", 0, PN_OK);
    CHECK(!RIGHT(f)); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); screen(f, PN_SCR_OFF);
    CHECK_STR(put_(f, no, "handed_off", ",\"title\":\"已在手机上打开钉钉\""), "ok");
    CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(A(f, no)->st, PNE_ACT_ST_HANDED_OFF); CHECK_STR(f->sv.result[0].text, "已在手机上打开钉钉");
    fake_run(f, 60000); CHECK_INT(fake_push_n(f, "poke"), 3);
    fake_free(f);
}

/* ==================== 没办成的各种说法 ==================== */

PN_TEST(no_answer)
{
    fake_t *f = with_meeting(); add_card(f, "cj-0123456789abcdef", ""); const pn_join_vm_t *v = JOINV(f);
    int no = join(f); fake_push_ack(f, "act_do", 0, PN_E_TIMEOUT);           /* 发了三次都没确认 */
    CHECK_INT(A(f, no)->st, PNE_ACT_ST_FAILED); CHECK_STR(A(f, no)->text, SILENT); CHECK(A(f, no)->waiting);
    CHECK_STR(v->title, "没办成"); CHECK_STR(v->body, SILENT); CHECK(v->yes.on); CHECK_STR(v->steps.s[0].label, "打开会议软件"); CHECK_INT(v->steps.s[0].st, PN_STEP_WARN);
    CHECK_INT(f->sv.n_talk, 1); CHECK_INT(f->sv.talk[0].who, PNE_TALK_WHO_SYS); CHECK_STR(f->sv.talk[0].text, "入会 · 产品评审：" SILENT);
    CHECK_INT(f->sv.n_result, 0);                                           /* 卡还摆着：别替他按「办」 */
    fake_run(f, 600000); CHECK_INT(N_DO(f), 1);                             /* 绝不自己再发 */
    f->sv.n_card = 0;
    no = join(f); CHECK_INT(N_DO(f), 2);                                    /* 他自己再按一次，才是再办一次 */
    CHECK(strcmp(do_s(f, 0, "act_id"), do_s(f, 1, "act_id")) != 0);
    fake_push_ack(f, "act_do", 1, PN_E_LINK); CHECK_INT(A(f, no)->st, PNE_ACT_ST_UNKNOWN); CHECK_STR(A(f, no)->text, GONE); CHECK_STR(f->sv.result[0].text, GONE); CHECK(!f->sv.result[0].counted);
    no = join(f); fake_push_ack(f, "act_do", 2, PN_E_STATE); CHECK_INT(A(f, no)->st, PNE_ACT_ST_FAILED); CHECK_STR(A(f, no)->text, "手机那边办不了，去手机上看看");
    CHECK_INT(f->sv.n_talk, 3);
    fake_free(f);
}

/* 确认收到了，15 秒没有下文 */
PN_TEST(silent_after_ack)
{
    fake_t *f = with_meeting(); const int no = join(f);
    fake_run(f, 8000); fake_push_ack(f, "act_do", 0, PN_OK);
    fake_run(f, 14999); CHECK_INT(A(f, no)->st, PNE_ACT_ST_ACCEPTED);
    fake_run(f, 1); CHECK_INT(A(f, no)->st, PNE_ACT_ST_UNKNOWN); CHECK_STR(A(f, no)->text, SILENT); CHECK_STR(JOINV(f)->title, "不知道办成没有"); CHECK_INT(JOINV(f)->tone, PN_TONE_WARN);
    CHECK_INT(f->sv.n_talk, 1);
    /* 手机后来又说话了：以它说的为准，对话里不再补 */
    CHECK_STR(put_(f, no, "running", NULL), "ok"); CHECK_INT(A(f, no)->st, PNE_ACT_ST_RUNNING); CHECK_STR(JOINV(f)->title, "正在请手机打开会议…");
    CHECK_STR(put_(f, no, "success", ",\"title\":\"已入会\""), "ok"); CHECK_STR(JOINV(f)->title, "已入会"); CHECK_INT(f->sv.n_talk, 1);
    CHECK_INT(N_DO(f), 1);
    fake_free(f);
}

/* 说过「正在办」，后来没了下文 */
PN_TEST(silent_halfway)
{
    fake_t *f = with_meeting(); const int no = join(f); fake_push_ack(f, "act_do", 0, PN_OK);
    CHECK_STR(put_(f, no, "running", NULL), "ok"); CHECK_STR(JOINV(f)->hint, "关掉这张卡也会接着办");
    fake_run(f, 15000); CHECK_INT(A(f, no)->st, PNE_ACT_ST_RUNNING); CHECK_STR(JOINV(f)->hint, "等久了可以先去手机上看看");
    fake_run(f, 74999); CHECK_INT(A(f, no)->st, PNE_ACT_ST_RUNNING);
    fake_run(f, 1); CHECK_INT(A(f, no)->st, PNE_ACT_ST_UNKNOWN); CHECK_STR(A(f, no)->text, "手机那边没了下文，去手机上看看"); CHECK(!A(f, no)->waiting);
    fake_free(f);
}

PN_TEST(link_lost_and_back)
{
    fake_t *f = with_meeting(); int no = join(f); fake_push_ack(f, "act_do", 0, PN_OK); fake_run(f, 10000);
    phone(f, false); CHECK_STR(JOINV(f)->body, "手机断开了，正在等它连上。"); CHECK_INT(A(f, no)->st, PNE_ACT_ST_ACCEPTED);
    fake_run(f, 10000); phone(f, true); CHECK_STR(JOINV(f)->body, "手机收到后就开始。");         /* 断一下很常见 */
    fake_run(f, 14000); CHECK_STR(put_(f, no, "handed_off", NULL), "ok"); CHECK_INT(A(f, no)->st, PNE_ACT_ST_HANDED_OFF);
    fake_run(f, 10000); CHECK_INT(fake_push_n(f, "poke"), 1); phone(f, false); fake_run(f, 60000); CHECK_INT(fake_push_n(f, "poke"), 1);          /* 断着就不催了 */
    CHECK_INT(A(f, no)->st, PNE_ACT_ST_HANDED_OFF);                          /* 有了结果的不受断线影响 */
    phone(f, true); no = join(f); fake_push_ack(f, "act_do", 1, PN_OK);
    phone(f, false); fake_run(f, 14999); CHECK_INT(A(f, no)->st, PNE_ACT_ST_ACCEPTED); fake_run(f, 1);
    CHECK_INT(A(f, no)->st, PNE_ACT_ST_UNKNOWN); CHECK_STR(A(f, no)->text, GONE);
    phone(f, true); fake_run(f, 60000); CHECK_INT(N_DO(f), 2);
    fake_free(f);
}

PN_TEST(not_linked)
{
    fake_t *f = with_meeting(); phone(f, false);
    CHECK_INT(join(f), PN_E_LINK); CHECK_INT(N_DO(f), 0); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(f->sv.n_talk, 0);
    phone(f, true); fake_run(f, 60000); CHECK_INT(N_DO(f), 0);               /* 连上以后也不补办 */
    fake_free(f);
}

PN_TEST(bad_arguments)
{
    fake_t *f = with_meeting(); char big[80]; memset(big, 'a', sizeof big); big[79] = 0;
    CHECK_INT(pn_act_do(f->c, PNE_RUN_NONE, NULL, NULL, NULL, true), PN_E_ARG); CHECK_INT(pn_act_do(f->c, PNE_RUN__N, NULL, NULL, NULL, true), PN_E_ARG); CHECK_INT(pn_act_do(f->c, 255, NULL, NULL, NULL, true), PN_E_ARG);
    CHECK_INT(pn_act_do(f->c, PNE_RUN_NAV, "../x", NULL, NULL, true), PN_E_ARG); CHECK_INT(pn_act_do(f->c, PNE_RUN_NAV, NULL, "a b", NULL, true), PN_E_ARG); CHECK_INT(pn_act_do(f->c, PNE_RUN_NAV, NULL, NULL, big, true), PN_E_TOOBIG);
    CHECK(!pn_act_get(f->c, 0)); CHECK(!pn_act_get(f->c, -1)); CHECK(!pn_act_get(f->c, 99));
    f->sv.wiping = true; CHECK_INT(join(f), PN_E_STATE); f->sv.wiping = false;
    CHECK_INT(N_DO(f), 0);
    const int no = join(f); const char *id = A(f, no)->act_id; char q[400];
    RPC_ERR(f, "act_put", "{\"run\":\"nav\",\"st\":\"running\"}", "bad_field:act_id"); RPC_ERR(f, "act_put", "{\"act_id\":\"a b\",\"run\":\"nav\",\"st\":\"running\"}", "bad_field:act_id");
    snprintf(q, sizeof q, "{\"act_id\":\"%s\",\"run\":\"nav\"}", id); RPC_ERR(f, "act_put", q, "bad_field:st");
    CHECK_STR(put_(f, no, "running", ",\"card_id\":\"../x\""), "bad_field:card_id");
    CHECK_INT(A(f, no)->st, PNE_ACT_ST_ACCEPTED); CHECK(A(f, no)->waiting);
    /* 步数乱写、字里夹着控制符、步骤太多 */
    CHECK_STR(put_(f, no, "running", ",\"step\":250,\"title\":\"一\\n二\\t三\",\"steps\":[\"a\",\"b\",\"c\",\"d\",\"e\",\"f\",\"g\"]"), "ok");
    CHECK_INT(JOINV(f)->steps.n, 5); for (int i = 0; i < 5; i++) CHECK_INT(JOINV(f)->steps.s[i].st, PN_STEP_DONE); CHECK_STR(JOINV(f)->title, "一 二 三");
    f->sv.bound = false; CHECK_STR(put_(f, no, "running", NULL), "not_bound"); f->sv.bound = true; f->sv.wiping = true; CHECK_STR(put_(f, no, "running", NULL), "not_bound");
    fake_free(f);
}

/* ==================== 连按、按满 ==================== */

PN_TEST(pressed_twice)
{
    fake_t *f = with_meeting(); const int no = join(f); fake_push_ack(f, "act_do", 0, PN_OK); CHECK_STR(put_(f, no, "running", NULL), "ok");
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    CHECK_INT(join(f), no); fake_settle(f); CHECK_INT(OV(f), PN_OV_JOIN);      /* 又按一次：把进度再给他看，不再发一遍 */
    CHECK_INT(pn_act_do(f->c, PNE_RUN_DING_JOIN, NULL, "ev-0123456789abcdef", NULL, true), no);           /* 从日程那一行按的，也是同一件 */
    CHECK_INT(N_DO(f), 1);
    CHECK(pn_act_do(f->c, PNE_RUN_DING_JOIN, NULL, "ev-2", NULL, true) != no); CHECK_INT(N_DO(f), 2);      /* 另一场 */
    CHECK(pn_act_do(f->c, PNE_RUN_NAV, NULL, "ev-2", "鹿港小镇", true) != pn_act_do(f->c, PNE_RUN_NAV, NULL, "ev-2", "别的地方", true)); CHECK_INT(N_DO(f), 4);
    CHECK(pn_act_do(f->c, PNE_RUN_RIDE_ESTIMATE, NULL, "ev-2", NULL, false) != pn_act_do(f->c, PNE_RUN_RIDE_ESTIMATE, NULL, "ev-2", NULL, true)); CHECK_INT(N_DO(f), 6);
    CHECK_STR(put_(f, no, "running", NULL), "ok"); fake_run(f, 59000); CHECK_INT(join(f), no); fake_run(f, 1000);
    CHECK(join(f) != no); CHECK_INT(N_DO(f), 7);                            /* 一分钟没有动静还按：当作要再来一次 */
    fake_free(f);
}

PN_TEST(no_more_room)
{
    fake_t *f = with_meeting(); int no[13]; char arg[40];
    const int j = join(f); fake_push_ack(f, "act_do", 0, PN_OK); CHECK_STR(put_(f, j, "success", NULL), "ok");         /* 最旧的一件，办完了，弹层还开着 */
    for (int i = 0; i < 11; i++) { snprintf(arg, sizeof arg, "去处 %d", i); no[i] = pn_act_do(f->c, PNE_RUN_NAV, NULL, NULL, arg, true); CHECK(no[i] > 0); }
    CHECK_INT(pn_act_do(f->c, PNE_RUN_NAV, NULL, NULL, "放不下", true), PN_E_AGAIN); CHECK_INT(N_DO(f), 12);
    CHECK(pn_act_get(f->c, j) != NULL);                                     /* 正看着的不丢 */
    CHECK_STR(put_(f, no[3], "handed_off", NULL), "ok"); CHECK_STR(put_(f, no[7], "handed_off", NULL), "ok");
    CHECK((no[11] = pn_act_do(f->c, PNE_RUN_NAV, NULL, NULL, "放得下", true)) > 0); CHECK(!pn_act_get(f->c, no[3])); CHECK(pn_act_get(f->c, no[7]) != NULL);       /* 办完的里面丢最旧的 */
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    CHECK((no[12] = pn_act_do(f->c, PNE_RUN_NAV, NULL, NULL, "又一个", true)) > 0); CHECK(!pn_act_get(f->c, j));
    fake_free(f);
}

/* ==================== 卡和对话 ==================== */

PN_TEST(cards_and_talk)
{
    fake_t *f = with_meeting(); add_card(f, "cj-0123456789abcdef", "ev-0123456789abcdef");
    /* 从日程里按的：手机那张入会卡也一起了结 */
    int no = pn_act_do(f->c, PNE_RUN_DING_JOIN, NULL, "ev-0123456789abcdef", NULL, true); CHECK_STR(do_s(f, 0, "card_id"), "cj-0123456789abcdef");
    CHECK_STR(put_(f, no, "failed", ",\"title\":\"没打开\",\"text\":\"钉钉没装\""), "ok"); CHECK_INT(f->sv.n_result, 0);
    f->sv.n_card = 0; CHECK_STR(put_(f, no, "failed", ",\"title\":\"没打开\",\"text\":\"钉钉没装\""), "ok"); CHECK_STR(f->sv.result[0].text, "没打开 · 钉钉没装"); CHECK(!f->sv.result[0].counted);
    /* 叫车、比价、重新整理的卡和对话归它们自己 */
    f->sv.n_result = f->sv.n_talk = 0;
    no = pn_act_do(f->c, PNE_RUN_RIDE_ORDER, "cr-1", "ev-2", NULL, true); fake_push_ack(f, "act_do", 1, PN_E_TIMEOUT); CHECK_INT(f->sv.n_result, 0); CHECK_INT(f->sv.n_talk, 0); CHECK_STR(A(f, no)->text, SILENT);
    /* 只是在手机上打开个页面，没开成不用在对话里留一句；回电要 */
    pn_act_do(f->c, PNE_RUN_OPEN_PHONE, NULL, NULL, "todo:td-1", true); fake_push_ack(f, "act_do", 2, PN_E_TIMEOUT); CHECK_INT(f->sv.n_talk, 0);
    pn_act_do(f->c, PNE_RUN_CALLBACK, NULL, NULL, "cl-1", true); fake_push_ack(f, "act_do", 3, PN_E_TIMEOUT); CHECK_INT(f->sv.n_talk, 1); CHECK_STR(f->sv.talk[0].text, "回电：" SILENT);
    /* 手机要他再按一下，弹层又没开着：写进对话，带着那颗钮。只写一次 */
    f->sv.n_talk = 0; no = join(f); fake_settle(f); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    for (int i = 0; i < 3; i++) CHECK_STR(put_(f, no, "need_phone", ",\"title\":\"要先在钉钉登录\",\"text\":\"登录后再入会\",\"yes\":{\"label\":\"去手机登录\",\"run\":\"open_phone\",\"arg\":\"event:ev-1\"}"), "ok");
    CHECK_INT(f->sv.n_talk, 1); CHECK_INT(f->sv.talk[0].who, PNE_TALK_WHO_AI); CHECK_STR(f->sv.talk[0].head, "要先在钉钉登录"); CHECK_STR(f->sv.talk[0].link, "去手机登录");
    fake_free(f);
}

/* 不是从背夹上办的：在手机上点的，背夹上那张卡也收掉 */
PN_TEST(done_on_the_phone)
{
    fake_t *f = with_meeting();
    CHECK_STR(put_id(f, "ph-1", "ding_join", "handed_off", ",\"card_id\":\"cj-1\",\"title\":\"已在手机上打开钉钉\""), "ok");
    CHECK_INT(f->sv.n_result, 1); CHECK_STR(f->sv.result[0].id, "cj-1"); CHECK_STR(f->sv.result[0].text, "已在手机上打开钉钉"); CHECK(f->sv.result[0].counted);
    CHECK_STR(put_id(f, "ph-2", "ding_join", "failed", ",\"card_id\":\"cj-1\""), "ok"); CHECK_STR(put_id(f, "ph-3", "ride_order", "success", ",\"card_id\":\"cr-1\""), "ok"); CHECK_STR(put_id(f, "ph-4", "ding_join", "success", NULL), "ok");
    CHECK_INT(f->sv.n_result, 1); CHECK_INT(OV(f), PN_OV_NONE);
    fake_free(f);
}

/* ==================== 弹层上的钮 ==================== */

PN_TEST(buttons_from_the_phone)
{
    fake_t *f = with_meeting(); const pn_join_vm_t *v = JOINV(f); int no = join(f);
    const char *NEED = ",\"title\":\"要先在钉钉登录\",\"yes\":{\"label\":\"去手机登录\",\"run\":\"open_phone\",\"arg\":\"event:ev-1\"},\"no\":{\"label\":\"算了\"}";
    CHECK_STR(put_(f, no, "need_phone", NEED), "ok"); CHECK_STR(v->yes.label, "去手机登录"); CHECK(v->yes.on); CHECK_STR(v->no.label, "算了"); CHECK(v->no.on); CHECK_STR(v->title, "要先在钉钉登录"); CHECK_INT(f->sv.n_talk, 0);
    CHECK(LEFT(f)); CHECK_INT(N_DO(f), 2); CHECK_STR(do_s(f, 1, "run"), "open_phone"); CHECK_STR(do_s(f, 1, "arg"), "event:ev-1"); CHECK_STR(do_s(f, 1, "card_id"), "cj-0123456789abcdef"); CHECK_INT(OV(f), PN_OV_NONE);
    /* 第二颗 */
    no = join(f); CHECK_STR(put_(f, no, "need_phone", NEED), "ok"); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(N_DO(f), 3);
    /* 「回复参加」那种：接着办的也有进度，弹层换成它的 */
    no = join(f); CHECK_STR(put_(f, no, "need_confirm", ",\"title\":\"还没回复参加\",\"yes\":{\"label\":\"回复参加\",\"run\":\"ding_accept\"}"), "ok"); CHECK_STR(v->no.label, "先不办");
    CHECK(LEFT(f)); CHECK_STR(do_s(f, 4, "run"), "ding_accept"); CHECK_STR(do_s(f, 4, "ref"), "ev-0123456789abcdef"); CHECK_INT(OV(f), PN_OV_JOIN); CHECK_INT(v->steps.n, 3);
    /* 钮上写的是背夹自己能办的动作 */
    no = join(f); CHECK_STR(put_(f, no, "failed", ",\"yes\":{\"label\":\"录下来\",\"do\":{\"type\":\"record\"}}"), "ok"); CHECK(LEFT(f)); CHECK_INT(f->sv.n_rec_start, 1); CHECK_STR(f->sv.last_rec_title, "产品评审"); CHECK_INT(OV(f), PN_OV_NONE);
    f->sv.rec_on = false; note(f, PN_BUS_REC, 0);
    /* 背夹自己办的也可能办不成（找不到那条日程） */
    no = join(f); CHECK_STR(put_(f, no, "failed", ",\"yes\":{\"label\":\"去看看\",\"do\":{\"type\":\"open_todo\"}}"), "ok"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    no = pn_act_do(f->c, PNE_RUN_DING_JOIN, NULL, NULL, "dingtalk://x", true); fake_settle(f); CHECK_STR(put_(f, no, "failed", ",\"yes\":{\"label\":\"去看看\",\"do\":{\"type\":\"open_todo\"}}"), "ok"); CHECK(LEFT(f)); CHECK_STR(v->body, "没办成，再按一次试试"); CHECK_INT(OV(f), PN_OV_JOIN); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    /* 按的时候断线了 */
    no = join(f); CHECK_STR(put_(f, no, "need_phone", NEED), "ok"); f->sv.linked = false; const int n = N_DO(f);
    CHECK(LEFT(f)); CHECK_INT(OV(f), PN_OV_JOIN); CHECK_STR(v->body, "手机没连上，连上以后再按一次"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); CHECK_INT(N_DO(f), n);
    /* 别的弹层、没有弹层时不抢键 */
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); CHECK(!LEFT(f));
    fake_free(f);
}

PN_TEST(recording_hint)
{
    fake_t *f = with_meeting(); const int no = join(f); CHECK_STR(put_(f, no, "handed_off", NULL), "ok"); CHECK_HAS(JOINV(f)->hint, "按住左键");
    CHECK(!fake_gesture(f, PN_G_HOLD_LEFT, 1500));                           /* 按住左键照常开录音，这里不拦 */
    f->sv.rec_on = true; note(f, PN_BUS_REC, 1); CHECK_STR(JOINV(f)->hint, "");
    fake_free(f);
}

/* ==================== 断电、清空 ==================== */

PN_TEST(power_cut_halfway)
{
    for (int how = FAKE_CUT_SYNCED; how <= FAKE_CUT_TORN; how++) {
        fake_t *f = with_meeting(); fake_run(f, 2000); add_card(f, "cr-1", "ev-2"); char id[40];
        const int no = join(f); PN_COPY(id, A(f, no)->act_id); fake_settle(f);                  /* 对外答应的事：马上就写盘 */
        cut(f, (fake_cut_t)how); fake_settle(f);
        CHECK_INT(A(f, 1)->st, PNE_ACT_ST_UNKNOWN); CHECK(A(f, 1)->waiting); CHECK_STR(A(f, 1)->act_id, id); CHECK_STR(A(f, 1)->ref, "ev-0123456789abcdef"); CHECK_STR(A(f, 1)->text, "办到一半断电了，去手机上看看");
        CHECK_INT(f->sv.n_talk, 1); CHECK_STR(f->sv.talk[0].text, "入会 · 产品评审：办到一半断电了，去手机上看看");
        CHECK_INT(f->sv.n_result, 1); CHECK_STR(f->sv.result[0].id, "cj-0123456789abcdef"); CHECK(!f->sv.result[0].counted);
        CHECK_INT(OV(f), PN_OV_NONE); phone(f, true); fake_run(f, 60000); CHECK_INT(N_DO(f), 0);   /* 重启以后绝不自己再办一遍 */
        /* 手机连上以后补报结果 */
        CHECK_STR(put_(f, 1, "success", ",\"title\":\"已入会\""), "ok"); CHECK_INT(A(f, 1)->st, PNE_ACT_ST_SUCCESS); CHECK_STR(f->sv.result[1].text, "已入会");
        fake_run(f, 2000); f->sv.n_talk = 0; reboot(f); CHECK(!pn_act_get(f->c, 1)); CHECK_INT(f->sv.n_talk, 0);        /* 说过一次就够了 */
        fake_free(f);
    }
}

PN_TEST(only_the_unfinished_are_kept)
{
    fake_t *f = with_meeting(); char arg[40];
    for (int i = 0; i < 4; i++) { snprintf(arg, sizeof arg, "去处 %d", i); pn_act_do(f->c, PNE_RUN_NAV, NULL, "ev-2", arg, true); }
    CHECK_STR(put_(f, 1, "handed_off", NULL), "ok"); CHECK_STR(put_(f, 2, "failed", NULL), "ok"); fake_run(f, 2000);
    cJSON *d = disk(f, "act"); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(d, "items")), 2); cJSON_Delete(d);
    CHECK(!disk_has(f, "act", "去处"));                                      /* 盘上只有编号 */
    reboot(f); CHECK(pn_act_get(f->c, 1)); CHECK(pn_act_get(f->c, 2)); CHECK(!pn_act_get(f->c, 3)); CHECK_INT(f->sv.n_talk, 0);
    fake_run(f, 2000); d = disk(f, "act"); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(d, "items")), 0); cJSON_Delete(d);
    int no = pn_act_do(f->c, PNE_RUN_NAV, NULL, "ev-2", "新的", true); CHECK_INT(no, 3);    /* 编号接着往下编 */
    fake_run(f, 2000); CHECK(disk_has(f, "act", A(f, no)->act_id)); CHECK_STR(put_(f, no, "handed_off", NULL), "ok"); fake_run(f, 2000); CHECK(!disk_has(f, "act", A(f, no)->act_id));         /* 一有结果就从盘上划掉 */
    fake_free(f);
}

PN_TEST(wipe)
{
    fake_t *f = with_meeting(); int no = join(f); fake_push_ack(f, "act_do", 0, PN_OK); CHECK_STR(put_(f, no, "handed_off", NULL), "ok");
    const int no2 = pn_act_do(f->c, PNE_RUN_NAV, NULL, "ev-2", NULL, true); CHECK_STR(put_(f, no2, "running", ",\"text\":\"去机密的地方\""), "ok"); fake_run(f, 3000); screen(f, PN_SCR_OFF);
    const int no3 = pn_act_do(f->c, PNE_RUN_CALLBACK, NULL, NULL, "cl-1", true); CHECK(no3 > 0);
    f->sv.linked = false; f->sv.wiping = true; const int said = f->sv.n_talk; fake_push_ack(f, "act_do", -1, PN_E_LINK); CHECK_INT(f->sv.n_talk, said);          /* link 比这里先收到清空，把没确认的都当断线回了：不往对话里写 */
    note(f, PN_BUS_WIPE, 0); pn_store_wipe(f->c);
    CHECK_INT(OV(f), PN_OV_NONE); CHECK(!pn_act_get(f->c, no)); CHECK(!pn_act_get(f->c, no2)); CHECK(!mem_has(fake_m(f), sizeof(pn_model_t), "产品评审"));
    CHECK(!mem_has(pn_state(f->c, &pn_mod_act), pn_mod_act.state_size, "ev-")); CHECK(!mem_has(pn_state(f->c, &pn_mod_act), pn_mod_act.state_size, "机密")); CHECK_INT(pn_next_due(f->c), INT64_MAX);        /* 定时器当场就停 */
    const int cards = f->sv.n_result, talks = f->sv.n_talk, pokes = fake_push_n(f, "poke");
    fake_push_ack(f, "act_do", 1, PN_E_LINK);                               /* 清空前发的，回音这时才来 */
    fake_run(f, 120000);
    CHECK_INT(f->sv.n_result, cards); CHECK_INT(f->sv.n_talk, talks); CHECK_INT(fake_push_n(f, "poke"), pokes); CHECK_INT(fake_fs_count(f, PN_VOL_DATA, "st"), 0);
    CHECK_INT(pn_next_due(f->c), INT64_MAX);
    f->sv.wiping = false; f->sv.bound = true; phone(f, true); no = pn_act_do(f->c, PNE_RUN_NAV, NULL, NULL, "新主人", true); CHECK(no > no2);
    fake_free(f);
}

PN_TEST(odd_file)
{
    fake_t *f = up(); static const char J[] = "{\"items\":[1,{},{\"act\":\"../x\",\"run\":1},{\"act\":\"ac-1\",\"run\":0},{\"act\":\"ac-2\",\"run\":99},{\"act\":\"ac-3\",\"run\":11,\"card\":\"a b\"},{\"act\":\"ac-5\"},{\"act\":\"ac-6\",\"run\":17},{\"act\":\"ac-7\",\"run\":11,\"ref\":\"a b\"},{\"act\":\"ac-4\",\"run\":11,\"ref\":5}]}";
    char b[600]; const int k = snprintf(b, sizeof b, "PN1 1 %08x %u\n%s", (unsigned)pn_crc32(0, J, sizeof J - 1), (unsigned)sizeof J - 1, J);
    fake_fs_put(f, PN_VOL_DATA, "st/act.json", b, (size_t)k);
    reboot(f);
    CHECK_STR(A(f, 1)->act_id, "ac-4"); CHECK_STR(A(f, 1)->ref, ""); CHECK(!pn_act_get(f->c, 2));
    /* 写着十五件：只认得下十二件 */
    char m[900] = "{\"items\":["; for (int i = 0; i < 15; i++) snprintf(m + strlen(m), sizeof m - strlen(m), "%s{\"act\":\"ac-%d\",\"run\":11}", i ? "," : "", i);
    strcat(m, "]}"); char b2[1100]; const int k2 = snprintf(b2, sizeof b2, "PN1 9 %08x %u\n%s", (unsigned)pn_crc32(0, m, strlen(m)), (unsigned)strlen(m), m);
    fake_fs_put(f, PN_VOL_DATA, "st/act.json", b2, (size_t)k2); reboot(f); CHECK(pn_act_get(f->c, 12)); CHECK(!pn_act_get(f->c, 13));
    /* 没有主人：盘上还有上一个人的，也不读 */
    fake_fs_put(f, PN_VOL_DATA, "st/act.json", b2, (size_t)k2); f->sv.bound = false; reboot(f); CHECK(!pn_act_get(f->c, 1));
    fake_free(f);
}

/* ==================== 催日历 ==================== */

PN_TEST(calendar_poke)
{
    fake_t *f = up(); f->sv.linked = false; phone(f, false); screen(f, PN_SCR_ON); phone(f, true);
    fake_run(f, 899999); CHECK_INT(fake_push_n(f, "poke"), 0); fake_run(f, 1); CHECK_INT(fake_push_n(f, "poke"), 1); CHECK_STR(pn_js(fake_push(f, "poke", 0), "why", ""), "cal_refresh"); CHECK(!cJSON_HasObjectItem(fake_push(f, "poke", 0), "act_id"));
    fake_run(f, 1800000); CHECK_INT(fake_push_n(f, "poke"), 3);
    screen(f, PN_SCR_OFF); fake_run(f, 4 * 3600000); CHECK_INT(fake_push_n(f, "poke"), 5);       /* 熄屏放着：再催两次就让它睡 */
    CHECK_INT(pn_next_due(f->c), INT64_MAX);
    screen(f, PN_SCR_DIM); CHECK_INT(fake_push_n(f, "poke"), 6); fake_run(f, 4 * 900000); CHECK_INT(fake_push_n(f, "poke"), 10); for (int i = 0; i < 4; i++) f->sv.n_push--, cJSON_Delete(f->sv.push[f->sv.n_push].body);          /* 调暗了也还是亮着 */
    screen(f, PN_SCR_ON); CHECK_INT(fake_push_n(f, "poke"), 6);                /* 拿起来看：马上催一次 */
    screen(f, PN_SCR_OFF); screen(f, PN_SCR_ON); CHECK_INT(fake_push_n(f, "poke"), 6);           /* 不会一亮就催 */
    phone(f, false); fake_run(f, 3600000); CHECK_INT(fake_push_n(f, "poke"), 6);
    phone(f, true); CHECK_INT(fake_push_n(f, "poke"), 6);                      /* 刚连上，手机自己会拉 */
    fake_run(f, 900000); CHECK_INT(fake_push_n(f, "poke"), 7);
    fake_free(f);
}

/* ==================== 每种动作按下去 ==================== */

static int go(fake_t *f, uint8_t type, const char *arg, const char *ref) { static pn_m_action_t a; memset(&a, 0, sizeof a); a.type = type; PN_COPY(a.arg, arg); const int r = pn_act_run(f->c, &a, ref); fake_settle(f); return r; }

PN_TEST(every_action)
{
    fake_t *f = with_meeting();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "")), "ok");
    CHECK(go(f, PNE_ACTION_TYPE_JOIN, NULL, "ev-0123456789abcdef") > 0); CHECK_INT(OV(f), PN_OV_JOIN); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    CHECK_INT(go(f, PNE_ACTION_TYPE_JOIN, NULL, "td-1"), PN_E_NOTFOUND);
    CHECK_INT(go(f, PNE_ACTION_TYPE_RECORD, NULL, "ev-0123456789abcdef"), PN_OK); CHECK_STR(f->sv.last_rec_event, "ev-0123456789abcdef"); CHECK_STR(f->sv.last_rec_title, "产品评审");
    CHECK_INT(go(f, PNE_ACTION_TYPE_RECORD, NULL, NULL), PN_OK); CHECK_INT(pn_page(f->c), PN_PG_REC); CHECK_INT(f->sv.n_rec_start, 1); f->sv.rec_on = false;
    CHECK_INT(go(f, PNE_ACTION_TYPE_RECORD, NULL, "td-1"), PN_OK); CHECK_STR(f->sv.last_rec_event, ""); f->sv.rec_on = false;
    CHECK_INT(go(f, PNE_ACTION_TYPE_RIDE, NULL, "ev-2"), PN_OK); CHECK_STR(f->sv.open_event, "ev-2"); CHECK_INT(go(f, PNE_ACTION_TYPE_RIDE, "ev-2", "tk-1"), PN_OK); CHECK_STR(f->sv.open_event, "ev-2");
    CHECK_INT(go(f, PNE_ACTION_TYPE_PRICE, "ev-2", "tk-1"), PN_OK); CHECK_STR(f->sv.open_event, "ev-2"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    const int n = N_DO(f);
    CHECK(go(f, PNE_ACTION_TYPE_NAVIGATE, NULL, "ev-2") > 0); CHECK_STR(do_s(f, n, "run"), "nav"); CHECK_STR(do_s(f, n, "ref"), "ev-2"); CHECK_STR(do_s(f, n, "arg"), "");
    CHECK(go(f, PNE_ACTION_TYPE_NAVIGATE, "科兴科学园 B1", "td-1") > 0); CHECK_STR(do_s(f, n + 1, "ref"), "td-1"); CHECK_STR(do_s(f, n + 1, "arg"), "科兴科学园 B1");
    CHECK(go(f, PNE_ACTION_TYPE_NAVIGATE, "ev-2", "tk-1") > 0); CHECK_STR(do_s(f, n, "ref"), "ev-2"); CHECK_INT(N_DO(f), n + 2);          /* 写明了是哪条日程：就是刚才那件，不再发 */
    CHECK(go(f, PNE_ACTION_TYPE_CALLBACK, "cl-7", "td-1") > 0); CHECK_STR(do_s(f, n + 2, "run"), "callback"); CHECK_STR(do_s(f, n + 2, "arg"), "cl-7");
    CHECK(go(f, PNE_ACTION_TYPE_OPEN_PHONE, "calls", NULL) > 0); CHECK_STR(do_s(f, n + 3, "run"), "open_phone"); CHECK(!cJSON_HasObjectItem(do_(f, n + 3), "ref"));
    CHECK_INT(go(f, PNE_ACTION_TYPE_BADGE, NULL, NULL), PN_OK); CHECK_INT(pn_page(f->c), PN_PG_SHOWCARD);
    CHECK(go(f, PNE_ACTION_TYPE_OPEN_REC, "r261126-1000-aaaa", NULL) > 0); CHECK_STR(do_s(f, n + 4, "arg"), "rec:r261126-1000-aaaa");
    memset(&f->sv.rec[0], 0, sizeof f->sv.rec[0]); PN_COPY(f->sv.rec[0].id, "r261126-1000-aaaa"); f->sv.n_rec = 1;
    CHECK_INT(go(f, PNE_ACTION_TYPE_OPEN_REC, "r261126-1000-aaaa", NULL), PN_OK); CHECK_INT(pn_page(f->c), PN_PG_RECORD); CHECK_STR(pn_page_arg(f->c), "r261126-1000-aaaa"); CHECK_INT(go(f, PNE_ACTION_TYPE_OPEN_REC, "../x", NULL), PN_E_NOTFOUND);
    CHECK_INT(go(f, PNE_ACTION_TYPE_OPEN_TODO, "td-1", NULL), PN_OK); CHECK_INT(pn_page(f->c), PN_PG_AGENDA); CHECK_INT(OV(f), PN_OV_ACT); CHECK_STR(pn_agenda_open(f->c), "td-1"); CHECK_INT(go(f, PNE_ACTION_TYPE_OPEN_TODO, NULL, NULL), PN_E_NOTFOUND);
    CHECK_INT(go(f, PNE_ACTION_TYPE_TODO_LATER, NULL, "td-1"), PN_OK); CHECK_INT(todo(f, "td-1")->snooze_until, AT(15, 5)); CHECK_INT(go(f, PNE_ACTION_TYPE_TODO_DONE, NULL, "td-1"), PN_OK); CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_DONE); CHECK_INT(go(f, PNE_ACTION_TYPE_TODO_DONE, NULL, "td-x"), PN_E_NOTFOUND);
    CHECK_INT(go(f, PNE_ACTION_TYPE_WIFI, NULL, NULL), PN_OK); CHECK_INT(pn_page(f->c), PN_PG_WIFI); CHECK_INT(go(f, PNE_ACTION_TYPE_OTA, NULL, NULL), PN_OK); CHECK_INT(pn_page(f->c), PN_PG_ABOUT);
    CHECK_INT(go(f, PNE_ACTION_TYPE_NONE, NULL, "td-1"), PN_E_ARG); CHECK_INT(go(f, 200, NULL, "td-1"), PN_E_ARG);
    f->epoch_ok = false; CHECK_INT(go(f, PNE_ACTION_TYPE_TODO_LATER, NULL, "td-1"), PN_E_STATE); f->epoch_ok = true;
    phone(f, false); CHECK_INT(go(f, PNE_ACTION_TYPE_RIDE, NULL, "ev-2"), PN_E_LINK); CHECK_INT(go(f, PNE_ACTION_TYPE_NAVIGATE, NULL, "ev-2"), PN_E_LINK); CHECK_INT(go(f, PNE_ACTION_TYPE_RECORD, NULL, "ev-2"), PN_OK);
    f->sv.has_ride = true; CHECK_INT(go(f, PNE_ACTION_TYPE_RIDE, NULL, "ev-2"), PN_OK);          /* 已经有一单：没连着也能看 */
    fake_push_clear(f);
    fake_free(f);
}

PN_TEST(ride_conditions)
{
    fake_t *f = with_meeting(); const int k = add_card(f, "cr-1", "ev-2"); const cJSON *a;
    f->sv.card[k].n_chips = 1; PN_COPY(f->sv.card[k].chips[0].key, "on_card"); f->sv.card[k].chips[0].sel = true;
    pn_act_do(f->c, PNE_RUN_RIDE_ESTIMATE, "cr-1", "ev-2", NULL, false); a = cJSON_GetObjectItem(do_(f, 0), "chips"); CHECK_INT(cJSON_GetArraySize(a), 1); CHECK_STR(cJSON_GetArrayItem(a, 0)->valuestring, "on_card"); CHECK(cJSON_IsFalse(cJSON_GetObjectItem(do_(f, 0), "confirmed")));
    g_chips = 2; pn_act_do(f->c, PNE_RUN_RIDE_ORDER, "cr-1", "ev-2", NULL, true); a = cJSON_GetObjectItem(do_(f, 1), "chips"); CHECK_INT(cJSON_GetArraySize(a), 2); CHECK_STR(cJSON_GetArrayItem(a, 0)->valuestring, "cheap");         /* 弹层开着：以弹层上选的为准 */
    g_chips = 0; pn_act_do(f->c, PNE_RUN_RIDE_CANCEL, "cr-1", "ev-2", NULL, true); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(do_(f, 2), "chips")), 0); CHECK(cJSON_HasObjectItem(do_(f, 2), "chips"));
    g_chips = 0; f->sv.card[k].n_chips = 0; pn_act_do(f->c, PNE_RUN_RIDE_ESTIMATE, "cr-1", "ev-2", NULL, true); CHECK(cJSON_IsArray(cJSON_GetObjectItem(do_(f, 3), "chips")));        /* 弹层上一个都没选，也要说清楚 */
    g_chips = 1; pn_act_do(f->c, PNE_RUN_RIDE_CHECK, "cr-1", "ev-2", NULL, true); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(do_(f, 4), "chips")), 1);
    g_chips = -1; pn_act_do(f->c, PNE_RUN_RIDE_CHECK, "cr-1", "ev-9", NULL, true); CHECK(!cJSON_HasObjectItem(do_(f, 5), "chips"));
    CHECK_INT(OV(f), PN_OV_NONE);                                            /* 叫车的弹层归叫车模块 */
    fake_free(f);
}

/* ==================== 先后颠倒、时快时慢 ==================== */

PN_TEST(out_of_order)
{
    fake_t *f = with_meeting(); int no = join(f);
    CHECK_STR(put_(f, no, "handed_off", ",\"title\":\"已在手机上打开钉钉\""), "ok");
    CHECK_STR(put_(f, no, "running", ",\"title\":\"旧的\""), "ok"); CHECK_STR(put_(f, no, "accepted", NULL), "ok"); CHECK_INT(A(f, no)->st, PNE_ACT_ST_HANDED_OFF); CHECK_STR(JOINV(f)->title, "已在手机上打开钉钉");
    CHECK_STR(put_(f, no, "failed", NULL), "ok"); CHECK_INT(A(f, no)->st, PNE_ACT_ST_FAILED);            /* 打开了又没进去：是新消息 */
    CHECK_STR(put_(f, no, "running", NULL), "ok"); CHECK_STR(put_(f, no, "accepted", NULL), "ok"); CHECK_INT(A(f, no)->st, PNE_ACT_ST_FAILED);
    CHECK_STR(put_(f, no, "unknown", NULL), "ok"); CHECK_STR(put_(f, no, "running", NULL), "ok"); CHECK_INT(A(f, no)->st, PNE_ACT_ST_UNKNOWN);
    CHECK_STR(put_(f, no, "success", NULL), "ok"); CHECK_INT(A(f, no)->st, PNE_ACT_ST_SUCCESS);
    /* 背夹自己判的不算数：手机说「还在办」就是还在办 */
    no = join(f); fake_push_ack(f, "act_do", 1, PN_OK); CHECK_STR(put_(f, no, "running", NULL), "ok"); fake_run(f, 90000); CHECK_INT(A(f, no)->st, PNE_ACT_ST_UNKNOWN);
    CHECK_STR(put_(f, no, "running", NULL), "ok"); CHECK_INT(A(f, no)->st, PNE_ACT_ST_RUNNING); CHECK_STR(JOINV(f)->hint, "关掉这张卡也会接着办");
    fake_free(f);
}

/* 15 秒从最后一次有消息算起；有了结果就不留定时器，别平白把机器叫醒 */
PN_TEST(timers_follow_progress)
{
    fake_t *f = with_meeting(); fake_run(f, 40000); screen(f, PN_SCR_OFF); phone(f, false); fake_run(f, 2000); CHECK_INT(pn_next_due(f->c), INT64_MAX);
    screen(f, PN_SCR_ON); phone(f, true); int no = join(f); fake_push_ack(f, "act_do", 0, PN_OK);
    fake_run(f, 8000); CHECK_STR(put_(f, no, "running", NULL), "ok");
    fake_run(f, 14999); CHECK_STR(JOINV(f)->hint, "关掉这张卡也会接着办"); fake_run(f, 1); CHECK_STR(JOINV(f)->hint, "等久了可以先去手机上看看");
    /* 断一下再连上：重新等 15 秒，慢不慢也重新算 */
    phone(f, false); fake_run(f, 5000); phone(f, true); CHECK_STR(JOINV(f)->hint, "关掉这张卡也会接着办"); fake_run(f, 15000); CHECK_INT(A(f, no)->st, PNE_ACT_ST_RUNNING); CHECK_STR(JOINV(f)->hint, "等久了可以先去手机上看看");
    CHECK_STR(put_(f, no, "handed_off", NULL), "ok"); fake_run(f, 12000); phone(f, false); screen(f, PN_SCR_OFF); fake_run(f, 2000);
    CHECK_INT(pn_next_due(f->c), INT64_MAX);                                 /* 断着：15 秒的、查进会的、催日历的都停了 */
    CHECK_INT(fake_push_n(f, "poke"), 1);
    fake_free(f);
}

/* 进会没有，每件只查三次；没打开成的不查 */
PN_TEST(checks_are_counted)
{
    fake_t *f = with_meeting(); int no = join(f);
    CHECK_STR(put_(f, no, "handed_off", NULL), "ok"); fake_run(f, 5000); CHECK_STR(put_(f, no, "handed_off", ",\"text\":\"还没看到你进会\""), "ok");        /* 同一个状态又说一遍，不从头数 */
    fake_run(f, 5000); CHECK_INT(fake_push_n(f, "poke"), 1); fake_run(f, 300000); CHECK_INT(fake_push_n(f, "poke"), 3);
    no = join(f); CHECK_STR(put_(f, no, "need_phone", NULL), "ok"); fake_run(f, 60000); CHECK_INT(fake_push_n(f, "poke"), 3);
    fake_free(f);
}

/* 在途的推送满了：当场说没发出去，什么都不留，再按一次是新的一件 */
PN_TEST(push_refused)
{
    fake_t *f = with_meeting(); g_push_err = PN_E_AGAIN;
    CHECK_INT(join(f), PN_E_AGAIN); fake_settle(f); CHECK_INT(OV(f), PN_OV_NONE); CHECK(!pn_act_get(f->c, 1)); CHECK_INT(f->sv.n_talk, 0);
    int t = last_trace(f, PN_T_JOIN_DO); REQUIRE(t >= 0); CHECK(!f->sv.trace[t].ok); CHECK_INT(f->sv.trace[t].a, PN_E_AGAIN);
    g_push_err = 0; fake_run(f, 2000); CHECK(!disk_has(f, "act", "ac-"));
    const int no = join(f); CHECK(no > 0); t = last_trace(f, PN_T_JOIN_DO); CHECK(f->sv.trace[t].ok);
    CHECK_STR(put_(f, no, "handed_off", NULL), "ok"); t = last_trace(f, PN_T_JOIN_SHOW); REQUIRE(t >= 0); CHECK(f->sv.trace[t].ok);
    fake_free(f);
}

/* 腾出来的格子：上一件的定时器、步骤、按钮都不能带到下一件上 */
PN_TEST(reused_slot)
{
    fake_t *f = with_meeting(); char arg[40]; const int old = join(f);
    CHECK_STR(put_(f, old, "handed_off", ",\"title\":\"已在手机上打开钉钉\",\"step\":1,\"steps\":[\"甲\",\"乙\"],\"yes\":{\"label\":\"丙\"}"), "ok"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    for (int i = 0; i < 11; i++) { snprintf(arg, sizeof arg, "去处 %d", i); CHECK(pn_act_do(f->c, PNE_RUN_NAV, NULL, NULL, arg, true) > 0); }
    const int no = pn_act_do(f->c, PNE_RUN_DING_JOIN, NULL, "ev-2", NULL, true); fake_settle(f); CHECK(no > 0); CHECK(!pn_act_get(f->c, old));
    CHECK_STR(JOINV(f)->kicker, "入会 · 19:00 晚饭"); CHECK_STR(JOINV(f)->title, "正在请手机打开会议…"); CHECK_STR(JOINV(f)->steps.s[0].label, "打开会议软件"); CHECK_INT(JOINV(f)->steps.s[0].st, PN_STEP_NOW);
    fake_run(f, 61000); CHECK_INT(fake_push_n(f, "poke"), 0);                /* 查上一件进会没有的那只定时器停了 */
    CHECK_STR(put_(f, no, "failed", NULL), "ok"); CHECK_STR(JOINV(f)->yes.label, "好"); CHECK(!JOINV(f)->no.on);
    fake_free(f);
}

/* ==================== 手机给的字和钮 ==================== */

PN_TEST(labels_are_one_line)
{
    fake_t *f = with_meeting(); const pn_join_vm_t *v = JOINV(f); const int no = join(f);
    CHECK_STR(put_(f, no, "running", ",\"yes\":{\"label\":\"先别按\"}"), "ok"); CHECK_STR(v->yes.label, "好"); CHECK(!v->yes.on); CHECK(!v->no.on);          /* 还在办：手机给了钮也不亮 */
    CHECK_STR(put_(f, no, "failed", ",\"text\":\"第一行\\n第二行\\t完\",\"steps\":[\"甲\\n乙\"],\"yes\":{\"label\":\"去\\n看\"},\"no\":{\"label\":\"不\\n看\"}"), "ok");
    CHECK_STR(v->body, "第一行\n第二行 完"); CHECK_STR(v->steps.s[0].label, "甲 乙"); CHECK_STR(v->yes.label, "去 看"); CHECK_STR(v->no.label, "不 看");
    CHECK_STR(put_(f, no, "success", NULL), "ok"); CHECK_STR(v->yes.label, "好"); CHECK(v->yes.on); CHECK(!v->no.on); CHECK_STR(v->no.label, "");        /* 没给钮：只有一颗「好」 */
    CHECK(LEFT(f)); CHECK_INT(f->sv.last_fx, PN_HAP_TICK);
    fake_free(f);
}

PN_TEST(second_button_does_its_own)
{
    fake_t *f = with_meeting(); const int no = join(f);
    CHECK_STR(put_(f, no, "need_confirm", ",\"yes\":{\"label\":\"回复参加\",\"run\":\"ding_accept\"},\"no\":{\"label\":\"回复不参加\",\"run\":\"ding_decline\"}"), "ok");
    fake_in(f, PN_IN_BTN, 0, 0, NULL); CHECK_INT(OV(f), PN_OV_JOIN); CHECK_INT(N_DO(f), 1);          /* 别的弹层的意图不接 */
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(N_DO(f), 2); CHECK_STR(do_s(f, 1, "run"), "ding_decline"); CHECK(cJSON_IsTrue(cJSON_GetObjectItem(do_(f, 1), "confirmed"))); CHECK_INT(OV(f), PN_OV_NONE);
    f->sv.last_fx = -1; fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT((int)f->sv.last_fx, -1); CHECK_INT(N_DO(f), 2);         /* 弹层没开着：不是给我的 */
    /* 回绝也会写回卡 */
    CHECK_STR(put_(f, no + 1, "success", ",\"title\":\"已回复「不参加」\""), "ok"); CHECK_STR(f->sv.result[f->sv.n_result - 1].text, "已回复「不参加」"); CHECK(f->sv.result[f->sv.n_result - 1].counted);
    fake_free(f);
}

/* 空串和没给是一回事；太长的不截短、直接不收 */
PN_TEST(empty_and_longest)
{
    fake_t *f = with_meeting(); char a[66]; memset(a, 'a', sizeof a); a[64] = 0;
    CHECK(pn_act_do(f->c, PNE_RUN_NAV, "", "", "", true) > 0); CHECK(!cJSON_HasObjectItem(do_(f, 0), "card_id")); CHECK(!cJSON_HasObjectItem(do_(f, 0), "ref")); CHECK(!cJSON_HasObjectItem(do_(f, 0), "arg"));
    CHECK(pn_act_do(f->c, PNE_RUN_NAV, NULL, NULL, a, true) > 0); CHECK_INT(strlen(do_s(f, 1, "arg")), 64); a[64] = 'a'; a[65] = 0; CHECK_INT(pn_act_do(f->c, PNE_RUN_NAV, NULL, NULL, a, true), PN_E_TOOBIG);
    CHECK(pn_act_do(f->c, PNE_RUN_REC_RETRY, "", "r261126-1000-aaaa", NULL, true) > 0); CHECK_STR(do_s(f, 2, "run"), "rec_retry");                     /* 最后一种也认 */
    /* 开机很久以后，连按两下照样认得出 */
    fake_run(f, 600000); const int no = pn_act_do(f->c, PNE_RUN_NAV, NULL, "ev-2", NULL, true); fake_run(f, 3000); CHECK_INT(pn_act_do(f->c, PNE_RUN_NAV, NULL, "ev-2", NULL, true), no);
    fake_free(f);
}

/* 日程上写了地点、又指明了去处：去指明的那个 */
PN_TEST(navigate_to_the_named_place)
{
    fake_t *f = with_meeting(); static pn_m_action_t a; a.type = PNE_ACTION_TYPE_NAVIGATE; PN_COPY(a.arg, "科兴科学园 B1");
    CHECK(pn_act_run(f->c, &a, "ev-2") > 0); CHECK_STR(do_s(f, 0, "ref"), "ev-2"); CHECK_STR(do_s(f, 0, "arg"), "科兴科学园 B1"); CHECK(cJSON_IsTrue(cJSON_GetObjectItem(do_(f, 0), "confirmed")));
    a.type = PNE_ACTION_TYPE_CALLBACK; PN_COPY(a.arg, "cl-7"); CHECK(pn_act_run(f->c, &a, "td-1") > 0); CHECK(cJSON_IsTrue(cJSON_GetObjectItem(do_(f, 1), "confirmed")));
    a.type = PNE_ACTION_TYPE_OPEN_PHONE; PN_COPY(a.arg, "calls"); CHECK(pn_act_run(f->c, &a, NULL) > 0); CHECK(cJSON_IsTrue(cJSON_GetObjectItem(do_(f, 2), "confirmed")));
    a.type = PNE_ACTION_TYPE_OPEN_REC; PN_COPY(a.arg, "r261126-1000-aaaa"); CHECK(pn_act_run(f->c, &a, NULL) > 0); CHECK(cJSON_IsTrue(cJSON_GetObjectItem(do_(f, 3), "confirmed")));
    fake_free(f);
}

/* ==================== 来回一百遍 ==================== */

PN_TEST(hundred_times)
{
    fake_t *f = up_counted();
    CHECK_STR(CAL(f, 1, ev_("ev-1", "评审", AT(14, 10), 60, "\"join\":true")), "ok"); fake_run(f, 31000);
    const int live = g_live;
    for (int i = 0; i < 100; i++) {
        const int no = pn_act_do(f->c, PNE_RUN_DING_JOIN, NULL, "ev-1", NULL, true); CHECK(no > 0); fake_settle(f);
        if (i % 4 != 3) fake_push_ack(f, "act_do", -1, i % 4 ? PN_OK : PN_E_TIMEOUT);
        if (i % 4 == 1) CHECK_STR(put_(f, no, "success", NULL), "ok");
        if (i % 4 == 3) { phone(f, false); fake_push_ack(f, "act_do", -1, PN_E_LINK); phone(f, true); }
        fake_run(f, 16000); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
        if (f->sv.n_push > 300) fake_push_clear(f);
    }
    fake_run(f, 31000);
    CHECK_INT(g_live, live); CHECK_INT(f->sv.n_settling, 0); CHECK_INT(OV(f), PN_OV_NONE);
    phone(f, false); screen(f, PN_SCR_OFF); fake_run(f, 31000); CHECK_INT(pn_next_due(f->c), INT64_MAX);
    fake_push_clear(f);
    fake_free(f);
}

PN_MAIN()
