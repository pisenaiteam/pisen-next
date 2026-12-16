/* 按住说话：问、改卡、备注、结果卡、撤销、没连手机先记下 */
#include "serve_test.h"
#include "serve/pn_serve_i.h"
#include "pn_diag_gen.h"

#define V (&fake_m(f)->ai)
#define DOC "st/aisave.json"
#define OPEN (pn_ov(f->c) == PN_OV_AI)

static void down(fake_t *f) { pn_ai_key(f->c, PN_G_AI_DOWN, 0); fake_settle(f); }
static void arm(fake_t *f) { fake_run(f, 500); pn_ai_key(f->c, PN_G_AI_ARM, 0); fake_settle(f); }
static void let_go(fake_t *f, uint32_t ms) { pn_ai_key(f->c, PN_G_AI_UP, ms); fake_settle(f); }
static void say(fake_t *f, uint32_t ms) { down(f); arm(f); fake_run(f, (int64_t)ms - 500); let_go(f, ms); }
static const char *req(fake_t *f) { static char r[PN_S_ID]; PN_COPY(r, pn_js(fake_push(f, "ai_begin", -1), "req_id", "")); return r; }
static const char *put_of(const char *id, const char *phase, const char *more)
{
    static char j[2400];
    snprintf(j, sizeof j, "{\"req_id\":\"%s\",\"phase\":\"%s\"%s%s}", id, phase, *more ? "," : "", more);
    return j;
}
static void put(fake_t *f, const char *phase, const char *more) { RPC_OK(f, "ai_put", put_of(req(f), phase, more)); }
static void back(fake_t *f) { fake_gesture(f, PN_G_RIGHT, 0); }
static void card_is(fake_t *f, const char *kicker, const char *head, const char *body) { CHECK_INT(pn_ov(f->c), PN_OV_AI); CHECK_STR(V->kicker, kicker); CHECK_STR(V->head, head); CHECK_STR(V->body, body); }
static void btns_are(fake_t *f, const char *a, const char *b, const char *d) { CHECK_STR(V->btns[0].label, a); CHECK_STR(V->btns[1].label, b); CHECK_STR(V->btns[2].label, d); }
static int trace_a(fake_t *f, uint16_t code) { for (int i = f->sv.n_trace - 1; i >= 0; i--) if (f->sv.trace[i].code == code) return f->sv.trace[i].ok ? f->sv.trace[i].a : -1000 + f->sv.trace[i].a; return -9999; }
/* 谁也没占着屏、没占着关机、麦都关了、没有还在走的表 */
static void clean(fake_t *f)
{
    CHECK_INT(f->sv.n_keep_on, 0); CHECK_INT(f->sv.n_settling, 0); CHECK(!pn_ai_busy(f->c));
    for (int i = 0; i < 4; i++) CHECK(!f->sv.voice[i].on);
}
/* 没连手机时说一句。假的 voice 不写文件，替它放一个 */
static void say_off(fake_t *f, uint32_t ms) { say(f, ms); fake_fs_put(f, PN_VOL_DATA, f->sv.voice_path, "opus", 4); }
static bool file(fake_t *f, int i) { char p[16]; snprintf(p, sizeof p, "ai/%d.opus", i); return fake_fs_has(f, PN_VOL_DATA, p); }
static int doc_n(fake_t *f) { cJSON *j = doc_get(f, DOC); int n = cJSON_GetArraySize(cJSON_GetObjectItem(j, "v")); cJSON_Delete(j); return n; }
static const pn_m_card_t *resume(fake_t *f, int nth) { for (int i = 0; i < f->sv.n_card; i++) if (f->sv.card[i].kind == PNE_CARD_KIND_RESUME && !nth--) return &f->sv.card[i]; return NULL; }
/* 像 card 模块那样：先把卡收掉，再把回答交过来 */
static void answer(fake_t *f, bool yes) { char id[PN_S_ID] = ""; const pn_m_card_t *k = resume(f, 0); CHECK(k != NULL); if (k) PN_COPY(id, k->id); pn_card_drop(f->c, id); pn_ai_resume(f->c, id, yes); fake_settle(f); }
static pn_m_card_t *a_card(fake_t *f, const char *id, uint8_t kind, const char *ref)
{
    pn_m_card_t *k = &f->sv.card[f->sv.n_card++];
    memset(k, 0, sizeof *k); PN_COPY(k->id, id); k->kind = kind; PN_COPY(k->ref, ref); PN_COPY(k->title, "卡");
    return k;
}

/* ==================== 问一句 ==================== */

PN_TEST(ask_and_answer)
{
    fake_t *f = up(); down(f);
    CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK(f->sv.voice[PN_MIC_ASK].on); CHECK(pn_ai_busy(f->c)); CHECK_INT(f->sv.fx[PN_HAP_START], 0);      /* 先开麦，屏上还不动 */
    CHECK_INT(trace_a(f, PN_T_PTT_DOWN), 1); CHECK_INT(trace_a(f, PN_T_PTT_MIC), 0); CHECK_INT(fake_push_n(f, "ai_begin"), 0);
    arm(f); CHECK(OPEN); CHECK_INT(V->phase, PN_AI_LISTEN); CHECK_STR(V->title, "AI 在听…"); CHECK(!V->note); CHECK_INT(f->sv.fx[PN_HAP_START], 1); CHECK_INT(f->sv.n_keep_on, 1);
    const cJSON *b = fake_push(f, "ai_begin", -1); CHECK_STR(pn_js(b, "kind", ""), "ask"); CHECK_STR(pn_js(b, "page", ""), "HOME"); CHECK(pn_id_ok(req(f))); CHECK(!cJSON_GetObjectItem(b, "card_id"));
    CHECK_INT(trace_a(f, PN_T_PTT_BEGIN), 0);
    fake_run(f, 200); CHECK_INT(V->level, 40);
    put(f, "partial", "\"say\":\"下一场会\""); CHECK_STR(V->say, "下一场会"); CHECK_INT(V->phase, PN_AI_LISTEN);
    fake_gesture(f, PN_G_LEFT, 0); CHECK(OPEN);                                             /* 在听时左键没有能办的 */
    fake_run(f, 1300); let_go(f, 2000);
    CHECK_INT(V->phase, PN_AI_THINK); CHECK_STR(V->title, "正在理解…"); CHECK_STR(V->say, "下一场会"); CHECK_INT(f->sv.fx[PN_HAP_END], 1); CHECK(!f->sv.voice[PN_MIC_ASK].on);
    const cJSON *e = fake_push(f, "ai_end", -1); CHECK_INT(pn_jn(e, "ms", 0), 2000); CHECK(!pn_jb(e, "cancelled", false)); CHECK_STR(pn_js(e, "req_id", ""), req(f));
    put(f, "thinking", "\"say\":\"下一场会是什么时候\""); CHECK_STR(V->say, "下一场会是什么时候"); CHECK_STR(V->title, "正在理解…");
    fake_run(f, 8000); put(f, "thinking", "\"head\":\"还在想，再等一下\""); CHECK_STR(V->title, "还在想，再等一下"); CHECK_STR(V->say, "下一场会是什么时候");
    fake_run(f, 19000); CHECK_INT(V->phase, PN_AI_THINK);                                   /* 手机有动静就重新等 20 秒 */
    put(f, "result", "\"say\":\"下一场会是什么时候\",\"kicker\":\"日程\",\"head\":\"14:30 · 产品评审\",\"body\":\"钉钉会议，还有 25 分钟。\",\"link\":{\"label\":\"看日程\",\"run\":\"open_phone\",\"arg\":\"event:ev-1\"},\"record\":\"chat\"");
    card_is(f, "日程", "14:30 · 产品评审", "钉钉会议，还有 25 分钟。"); btns_are(f, "看日程", "好", ""); CHECK_STR(V->link, ""); CHECK_INT(V->phase, PN_AI_RESULT); CHECK_INT(V->tone, PN_TONE_ACCENT);
    CHECK(V->btns[0].on); CHECK(!V->can_undo); CHECK(V->left_permille > 990); CHECK_INT(f->sv.fx[PN_HAP_DONE], 1); CHECK_INT(trace_a(f, PN_T_PTT_SHOW), 27000);
    /* 问过的话留一条：标题是问的，正文是答的，和手机那份写法一样才合得成一条 */
    CHECK_INT(f->sv.n_rec, 1); CHECK_INT(f->sv.rec[0].kind, PNE_REC_KIND_CHAT); CHECK_STR(f->sv.rec[0].title, "下一场会是什么时候"); CHECK_STR(f->sv.lib_body, "14:30 · 产品评审。钉钉会议，还有 25 分钟。");
    CHECK_STR(f->sv.rec[0].line, f->sv.lib_body); CHECK_INT(f->sv.rec[0].start, pn_jn(fake_push(f, "ai_begin", -1), "at", 0)); CHECK_INT(f->sv.rec[0].dur_ms, 2000); CHECK_INT(f->sv.rec[0].state, PNE_REC_STATE_READY); CHECK_INT(f->sv.rec[0].audio, PNE_AUDIO_WHERE_NONE);
    fake_run(f, 3000); CHECK(V->left_permille > 450 && V->left_permille < 550);
    fake_run(f, 2900); CHECK(OPEN); fake_run(f, 200); CHECK(!OPEN); clean(f);                /* 6 秒自己收 */
    CHECK_INT(f->sv.n_talk, 0);                                                             /* 对话由手机写，背夹不重复 */
    fake_free(f);
}

PN_TEST(link_button_and_keys)
{
    fake_t *f = up(); say(f, 2000);
    put(f, "result", "\"kicker\":\"日程\",\"head\":\"下一场\",\"link\":{\"label\":\"看日程\",\"run\":\"open_phone\",\"arg\":\"event:ev-1\"}");
    fake_gesture(f, PN_G_LEFT, 0);                                                          /* 左键 = 第一颗 */
    pn_act_t *a = act_last(f, PNE_RUN_OPEN_PHONE); CHECK(a != NULL); CHECK_STR(act_arg(f, a), "event:ev-1"); CHECK_STR(V->body, "正在请手机办…"); CHECK(!V->btns[0].on); CHECK(V->btns[1].on); CHECK_INT(V->left_permille, 0);
    fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_OPEN_PHONE), 1);              /* 再按一下不会办两遍 */
    act_put(f, a, PNE_ACT_ST_RUNNING, true, ""); CHECK_STR(V->body, "正在请手机办…");
    act_put(f, a, PNE_ACT_ST_HANDED_OFF, true, "已在手机上打开"); card_is(f, "日程", "已在手机上打开", ""); btns_are(f, "好", "", "");
    fake_gesture(f, PN_G_LEFT, 0); CHECK(!OPEN); clean(f);

    /* 有别的按钮时，链接单独一行；链接也能点 */
    say(f, 2000); put(f, "result", "\"head\":\"现在就能加入\",\"btns\":[{\"label\":\"加入会议\",\"run\":\"ding_join\",\"arg\":\"ev-1\"}],\"link\":{\"label\":\"看日程\",\"run\":\"open_phone\",\"arg\":\"event:ev-1\"}");
    btns_are(f, "加入会议", "好", ""); CHECK_STR(V->link, "看日程");
    fake_in(f, PN_IN_LINK, 0, 0, NULL); CHECK_INT(act_n(f, PNE_RUN_OPEN_PHONE), 2); act_put(f, act_last(f, PNE_RUN_OPEN_PHONE), PNE_ACT_ST_FAILED, true, "这条日程没有了"); card_is(f, "", "没办成", "这条日程没有了"); CHECK_INT(V->phase, PN_AI_FAIL);
    back(f); CHECK(!OPEN); clean(f);

    say(f, 2000); put(f, "result", "\"head\":\"现在就能加入\",\"btns\":[{\"label\":\"加入会议\",\"run\":\"ding_join\",\"arg\":\"ev-1\"}]");
    fake_in(f, PN_IN_BTN, 0, 0, NULL); a = act_last(f, PNE_RUN_DING_JOIN); CHECK(a != NULL); CHECK_STR(a->ref, "ev-1"); CHECK_STR(a->card_id, ""); CHECK(act_ok(f, a));
    act_put(f, a, PNE_ACT_ST_UNKNOWN, false, "手机断开了，去手机上看看"); card_is(f, "", "没收到结果", "手机断开了，去手机上看看"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); fake_run(f, 6100); CHECK(!OPEN);

    say(f, 2000); put(f, "result", "\"head\":\"现在就能加入\",\"btns\":[{\"label\":\"加入会议\",\"run\":\"ding_join\",\"arg\":\"ev-1\"}]");
    f->sv.linked = false; fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(V->body, "手机没连上，连上以后再按一次。"); CHECK(V->btns[0].on); CHECK_INT(act_n(f, PNE_RUN_DING_JOIN), 1);
    f->sv.linked = true; f->sv.n_act = 32; fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(V->body, "没发出去，再按一次。");
    f->sv.n_act = 0; fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_DING_JOIN), PNE_ACT_ST_SUCCESS, true, "已经进去了"); card_is(f, "", "办好了", "已经进去了");
    fake_in(f, PN_IN_BTN, 5, 0, NULL); fake_in(f, PN_IN_BTN, -1, 0, NULL); fake_in(f, PN_IN_LINK, 0, 0, NULL); fake_in(f, PN_IN_UNDO, 0, 0, NULL); CHECK(OPEN); CHECK_STR(V->head, "办好了");      /* 没有的按钮 */
    fake_in(f, PN_IN_BTN, 0, 0, NULL); CHECK(!OPEN); fake_in(f, PN_IN_BTN, 0, 0, NULL); clean(f);
    fake_free(f);
}

/* ==================== 花钱的、答应别人的 ==================== */

#define EST "\"act_id\":\"ac-1\",\"st\":\"estimate\",\"price_text\":\"约 ¥38\",\"product\":\"快车\",\"dest\":\"鹿港小镇\",\"direct\":true"
static void ride(fake_t *f, const char *st, const char *more)
{
    char j[500]; snprintf(j, sizeof j, "{\"ride\":{\"act_id\":\"ac-1\",\"st\":\"%s\",\"product\":\"快车\",\"dest\":\"鹿港小镇\",\"direct\":true,\"at\":%lld,%s}}", st, (long long)(f->epoch / 1000), more);
    RPC_OK(f, "ride_put", j);
}
#define ASK_RIDE "\"kicker\":\"打车 · 等你确认\",\"head\":\"快车 · 约 ¥38\",\"body\":\"去鹿港小镇\",\"keep\":true,\"btns\":[{\"label\":\"确认叫车\",\"run\":\"ride_order\",\"arg\":\"ac-1\"},{\"label\":\"先不叫\"}]"

PN_TEST(ride_needs_another_press)
{
    fake_t *f = up(); say(f, 2000); ride(f, "estimate", "\"price_text\":\"约 ¥38\""); put(f, "need_confirm", ASK_RIDE);
    card_is(f, "打车 · 等你确认", "快车 · 约 ¥38", "去鹿港小镇"); btns_are(f, "确认叫车", "先不叫", ""); CHECK_INT(V->left_permille, 0); CHECK_INT(f->sv.last_fx, PN_HAP_SOFT);
    fake_run(f, 900); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); CHECK(OPEN);      /* 卡刚出来，多半是手抖 */
    fake_run(f, 30000); CHECK(OPEN); CHECK_INT(f->sv.n_keep_on, 1);                          /* 不自己收 */
    fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 300); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK_STR(act_last(f, PNE_RUN_RIDE_ORDER)->ref, "ac-1"); clean(f);
    fake_free(f);

    f = up(); say(f, 2000); ride(f, "estimate", "\"price_text\":\"约 ¥38\""); put(f, "need_confirm", ASK_RIDE); fake_run(f, 2000);
    ride(f, "estimate", "\"price_text\":\"约 ¥66\""); fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 300);
    CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK_STR(fake_m(f)->ride.title, "快车 · 约 ¥66");      /* 价格后来变了：给他看新的，不下单 */
    back(f); say(f, 2000); put(f, "need_confirm", "\"head\":\"专车\",\"btns\":[{\"label\":\"确认叫车\",\"run\":\"ride_order\",\"arg\":\"ac-9\"}]"); btns_are(f, "确认叫车", "先不办", "");
    fake_run(f, 1100); fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 300); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0); CHECK_INT(pn_ov(f->c), PN_OV_RIDE);                             /* 说的不是现在这一单 */
    back(f); say(f, 2000); put(f, "need_confirm", ASK_RIDE); fake_run(f, 60500); CHECK(OPEN); CHECK_INT(f->sv.n_keep_on, 0);      /* 一分钟没人理：不再占着屏，到时候照常熄 */
    pn_sleep_now(f->c); fake_settle(f); clean(f);
    fake_free(f);
}

PN_TEST(two_quick_presses_buy_nothing)
{
    fake_t *f = up(); ride(f, "estimate", "\"price_text\":\"约 ¥38\""); pn_ride_open(f->c, NULL, NULL); fake_run(f, 5000); say(f, 2000); put(f, "result", "\"head\":\"路上大概 40 分钟\""); fake_run(f, 2000);
    fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); fake_run(f, 200); fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 300); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);      /* 「好」连按两下，第二下落到「确认叫车」上了 */
    fake_run(f, 1000); fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 300); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1); fake_free(f);

    f = up(); char j[500]; snprintf(j, sizeof j, "{\"price\":{\"act_id\":\"ac-5\",\"st\":\"ready\",\"title\":\"上海 → 杭州\",\"at\":%lld,\"items\":[{\"id\":\"fl-1\",\"carrier\":\"东航\",\"no\":\"MU5131\",\"dep\":%lld,\"arr\":%lld,\"price_text\":\"¥580\",\"platform\":\"携程\",\"direct\":true,\"rec\":true}]}}", (long long)T0, (long long)T0 + 36000, (long long)T0 + 43200);
    RPC_OK(f, "price_put", j); pn_price_open(f->c, NULL, NULL); fake_run(f, 5000); say(f, 2000); put(f, "result", "\"head\":\"行李 20 公斤\""); fake_run(f, 2000);
    fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_PRICE); fake_run(f, 200); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_PRICE_PICK), 0); fake_run(f, 1000); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_PRICE_PICK), 1); fake_free(f);
}

PN_TEST(not_now_and_open_didi)
{
    fake_t *f = up(); say(f, 2000); ride(f, "estimate", "\"price_text\":\"约 ¥38\""); put(f, "need_confirm", ASK_RIDE);
    fake_in(f, PN_IN_BTN, 1, 0, NULL); CHECK(!OPEN); CHECK_INT(f->sv.n_act, 0); clean(f);      /* 「先不叫」不用等一秒 */
    say(f, 2000); put(f, "need_confirm", "\"head\":\"快车\",\"btns\":[{\"label\":\"去手机滴滴确认\",\"run\":\"ride_open\",\"arg\":\"ac-1\"},{\"label\":\"先不叫\"}]");
    fake_run(f, 1100); fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 300); CHECK_INT(act_n(f, PNE_RUN_RIDE_OPEN), 1); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); clean(f);
    fake_free(f);
}

PN_TEST(cancel_puts_no_first)
{
    fake_t *f = up(); ride(f, "match", "\"price_text\":\"约 ¥38\""); fake_run(f, 2000); say(f, 2000);
    const char *Q = "\"kicker\":\"打车 · 等你确认\",\"head\":\"取消这趟车？\",\"btns\":[{\"label\":\"确认取消\",\"run\":\"ride_cancel\",\"arg\":\"ac-1\"},{\"label\":\"先不取消\"}]";
    put(f, "need_confirm", Q); btns_are(f, "先不取消", "确认取消", ""); CHECK(V->btns[1].danger); CHECK(!V->btns[0].danger);
    fake_run(f, 1100); fake_gesture(f, PN_G_LEFT, 0); CHECK(!OPEN); CHECK_INT(act_n(f, PNE_RUN_RIDE_CANCEL), 0);             /* 左键落在「先不取消」 */
    say(f, 2000); put(f, "need_confirm", Q); fake_in(f, PN_IN_BTN, 1, 0, NULL); CHECK_INT(act_n(f, PNE_RUN_RIDE_CANCEL), 0); CHECK(OPEN);      /* 一秒内不认 */
    fake_run(f, 1100); fake_in(f, PN_IN_BTN, 1, 0, NULL); CHECK_INT(act_n(f, PNE_RUN_RIDE_CANCEL), 1); CHECK_INT(pn_ov(f->c), PN_OV_RIDE);      /* 已经问过了，不再问第三遍 */
    act_put(f, act_last(f, PNE_RUN_RIDE_CANCEL), PNE_ACT_ST_FAILED, true, "没取消掉"); back(f); fake_run(f, 2000);
    /* 没问过就给了取消按钮：到叫车弹层里再问 */
    say(f, 2000); put(f, "result", "\"head\":\"还在找司机\",\"btns\":[{\"label\":\"取消叫车\",\"run\":\"ride_cancel\",\"arg\":\"ac-1\"}]"); btns_are(f, "好", "取消叫车", "");
    fake_run(f, 1100); fake_in(f, PN_IN_BTN, 1, 0, NULL); CHECK_INT(act_n(f, PNE_RUN_RIDE_CANCEL), 1); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK(fake_m(f)->ride.ask_cancel);
    back(f); back(f); say(f, 2000); put(f, "need_confirm", "\"head\":\"取消？\",\"btns\":[{\"label\":\"确认取消\",\"run\":\"ride_cancel\",\"arg\":\"ac-7\"}]"); fake_run(f, 1100); fake_in(f, PN_IN_BTN, 1, 0, NULL);
    CHECK_INT(act_n(f, PNE_RUN_RIDE_CANCEL), 1); CHECK_INT(pn_ov(f->c), PN_OV_RIDE);                    /* 说的是别的一单 */
    /* 三颗：不办的照样排到第一颗 */
    back(f); say(f, 2000); put(f, "need_confirm", "\"head\":\"两件\",\"btns\":[{\"label\":\"确认参加\",\"run\":\"ding_accept\",\"arg\":\"ev-1\"},{\"label\":\"确认取消\",\"run\":\"ride_cancel\",\"arg\":\"ac-1\"},{\"label\":\"都先不办\"}]"); btns_are(f, "都先不办", "确认参加", "确认取消");
    fake_free(f);
}

PN_TEST(reply_price_and_do)
{
    fake_t *f = up(); say(f, 2000); put(f, "need_confirm", "\"kicker\":\"会议 · 等你确认\",\"head\":\"参加产品评审？\",\"btns\":[{\"label\":\"确认参加\",\"run\":\"ding_accept\",\"arg\":\"ev-1\"},{\"label\":\"先不回复\"}]");
    fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_DING_ACCEPT), 0); fake_run(f, 1000); fake_gesture(f, PN_G_LEFT, 0);
    pn_act_t *a = act_last(f, PNE_RUN_DING_ACCEPT); CHECK(a != NULL); CHECK_STR(a->ref, "ev-1"); CHECK(act_ok(f, a)); act_put(f, a, PNE_ACT_ST_NEED_PHONE, true, "在钉钉里点参加"); card_is(f, "会议 · 等你确认", "去手机上点一下", "在钉钉里点参加");
    back(f); say(f, 2000); put(f, "need_confirm", "\"kicker\":\"会议 · 等你确认\",\"head\":\"不去了？\",\"btns\":[{\"label\":\"确认回绝\",\"run\":\"ding_decline\",\"arg\":\"ev-1\"},{\"label\":\"先不回复\"}]"); fake_run(f, 1000); fake_gesture(f, PN_G_LEFT, 0); a = act_last(f, PNE_RUN_DING_DECLINE);
    put(f, "need_confirm", "\"head\":\"又发了一遍\""); CHECK_STR(V->body, "正在请手机办…");             /* 已经按了：手机重发的不许把进展盖掉 */
    act_put(f, a, PNE_ACT_ST_SUBMITTED, true, "钉钉收到了，正在回复"); card_is(f, "会议 · 等你确认", "已经提交，等结果", "钉钉收到了，正在回复"); CHECK_INT(V->phase, PN_AI_RESULT);
    back(f); say(f, 2000); put(f, "result", "\"head\":\"回个电话\",\"btns\":[{\"label\":\"回电\",\"run\":\"callback\",\"arg\":\"cl-1\"}]"); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_CALLBACK), 0); fake_run(f, 1000); fake_gesture(f, PN_G_LEFT, 0);      /* 会打扰别人的也要等一秒 */
    act_put(f, act_last(f, PNE_RUN_CALLBACK), PNE_ACT_ST_NEED_CONFIRM, true, "号码要再核对一下"); card_is(f, "", "要你再确认一次", "号码要再核对一下");
    back(f); say(f, 2000); put(f, "result", "\"head\":\"东航 07:50\",\"btns\":[{\"label\":\"看 3 个方案\",\"run\":\"price_query\",\"arg\":\"ev-9\"}]"); fake_gesture(f, PN_G_LEFT, 0);
    CHECK_INT(pn_ov(f->c), PN_OV_PRICE); CHECK_STR(act_last(f, PNE_RUN_PRICE_QUERY)->ref, "ev-9"); clean(f);
    back(f); say(f, 2000); put(f, "result", "\"head\":\"该出发了\",\"btns\":[{\"label\":\"看看车\",\"run\":\"ride_estimate\",\"arg\":\"ev-9\"}]"); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK_STR(act_last(f, PNE_RUN_RIDE_ESTIMATE)->ref, "ev-9"); back(f);
    /* 动作：叫车、比价、名片在背夹上有自己的画面，别的交给 act */
    say(f, 2000); put(f, "result", "\"head\":\"x\",\"btns\":[{\"label\":\"叫车\",\"do\":{\"type\":\"ride\",\"arg\":\"ev-5\"}},{\"label\":\"比价\",\"do\":{\"type\":\"price\"},\"arg\":\"ev-6\"},{\"label\":\"打开\",\"do\":{\"type\":\"open_todo\",\"arg\":\"td-1\"}}]");
    btns_are(f, "叫车", "比价", "打开"); fake_in(f, PN_IN_BTN, 0, 0, NULL); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK_STR(act_last(f, PNE_RUN_RIDE_ESTIMATE)->ref, "ev-5"); back(f);
    say(f, 2000); put(f, "result", "\"head\":\"x\",\"btns\":[{\"label\":\"比价\",\"do\":{\"type\":\"price\"},\"arg\":\"ev-6\"}]"); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_PRICE); CHECK_STR(act_last(f, PNE_RUN_PRICE_QUERY)->ref, "ev-6"); back(f);
    say(f, 2000); put(f, "result", "\"head\":\"x\",\"btns\":[{\"label\":\"打开\",\"do\":{\"type\":\"open_todo\",\"arg\":\"td-1\"}}]"); fake_gesture(f, PN_G_LEFT, 0); a = act_last(f, PNE_RUN_OPEN_PHONE); CHECK(a && !strcmp(a->ref, "td-1")); back(f); clean(f);
    fake_free(f);
}

/* ==================== 撤销、自动做 ==================== */

#define TODO_ADDED "\"say\":\"明天三点交报告\",\"kicker\":\"待办\",\"head\":\"已加待办\",\"body\":\"交报告 · 明天 15:00\",\"undo\":true"
#define MEMO "\"say\":\"帮我记一下下周带样机\",\"kicker\":\"记好了\",\"head\":\"下周带样机\",\"body\":\"下周带样机\",\"undo\":true,\"record\":\"memo\""

PN_TEST(undo_waits_for_the_phone)
{
    fake_t *f = up(); say(f, 2000); put(f, "result", MEMO); CHECK(V->can_undo); CHECK_INT(f->sv.n_rec, 0);      /* 还能撤：先不留 */
    fake_run(f, 9900); CHECK(OPEN); CHECK(V->can_undo); fake_in(f, PN_IN_UNDO, 0, 0, NULL);
    const cJSON *u = fake_push(f, "ai_undo", -1); CHECK(u != NULL); CHECK_STR(pn_js(u, "req_id", ""), req(f)); CHECK_STR(V->body, "正在撤销…"); CHECK(!V->can_undo); CHECK_INT(V->left_permille, 0);
    fake_in(f, PN_IN_UNDO, 0, 0, NULL); CHECK_INT(fake_push_n(f, "ai_undo"), 1); fake_push_ack(f, "ai_undo", -1, 0); CHECK_STR(V->body, "正在撤销…");      /* 送到了不等于撤掉了 */
    put(f, "result", MEMO); CHECK_STR(V->body, "正在撤销…");                                 /* 撤之前发出来的那一份 */
    put(f, "result", "\"kicker\":\"已撤销\",\"head\":\"下周带样机\",\"body\":\"没有留下。\""); card_is(f, "已撤销", "下周带样机", "没有留下。"); CHECK_INT(f->sv.last_fx, PN_HAP_DONE); CHECK(!V->can_undo);
    fake_run(f, 6100); CHECK(!OPEN); CHECK_INT(f->sv.n_rec, 0); clean(f);

    say(f, 2000); put(f, "result", MEMO); fake_run(f, 10100); CHECK(!OPEN); CHECK_INT(f->sv.n_rec, 1); CHECK_INT(f->sv.rec[0].kind, PNE_REC_KIND_MEMO); CHECK_STR(f->sv.rec[0].title, "下周带样机"); CHECK_STR(f->sv.lib_body, "下周带样机");      /* 10 秒一过就没得撤，这时才留 */
    fake_in(f, PN_IN_UNDO, 0, 0, NULL); CHECK_INT(fake_push_n(f, "ai_undo"), 1); put(f, "result", MEMO); CHECK_INT(f->sv.n_rec, 1); clean(f);      /* 重发的不会多出一条 */
    say(f, 2000); put(f, "result", MEMO); back(f); CHECK_INT(f->sv.n_rec, 2);                /* 提前关掉也算不撤 */
    fake_free(f);
}

PN_TEST(undo_that_fails)
{
    fake_t *f = up(); say(f, 2000); put(f, "result", MEMO); fake_in(f, PN_IN_UNDO, 0, 0, NULL); fake_push_ack(f, "ai_undo", -1, PN_E_TIMEOUT);
    card_is(f, "撤销", "没撤掉", "没送到手机，去手机上撤。"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); CHECK_INT(f->sv.n_rec, 1); fake_run(f, 6100); CHECK(!OPEN); CHECK_INT(f->sv.n_rec, 1); clean(f);      /* 没撤掉的还是要留 */
    say(f, 2000); put(f, "result", TODO_ADDED); fake_in(f, PN_IN_UNDO, 0, 0, NULL); fake_push_ack(f, "ai_undo", -1, 0); put(f, "fail", "\"head\":\"没撤成\",\"body\":\"手机上已经没有这件事了。\",\"err\":\"undo\""); card_is(f, "没办成", "没撤成", "手机上已经没有这件事了。"); CHECK_INT(f->sv.n_talk, 0);
    back(f); say(f, 2000); put(f, "result", TODO_ADDED); f->sv.linked = false; fake_in(f, PN_IN_UNDO, 0, 0, NULL); card_is(f, "撤销", "没撤掉", "没送到手机，去手机上撤。"); f->sv.linked = true; back(f);
    say(f, 2000); put(f, "result", TODO_ADDED); fake_in(f, PN_IN_UNDO, 0, 0, NULL); fake_push_ack(f, "ai_undo", -1, 0); fake_run(f, 20100); card_is(f, "撤销", "不知道撤掉没有", "手机没回话，去手机上看看。");
    back(f); clean(f);
    /* 按完撤销就关了，后来手机说没撤成：他还以为撤掉了，得说一声 */
    say(f, 2000); put(f, "result", TODO_ADDED); fake_in(f, PN_IN_UNDO, 0, 0, NULL); back(f); CHECK(!OPEN); fake_push_ack(f, "ai_undo", -1, 0);
    put(f, "fail", "\"head\":\"没撤成\",\"body\":\"已经发出去了。\",\"err\":\"undo\""); CHECK(!OPEN); CHECK_INT(f->sv.n_talk, 1); CHECK_INT(f->sv.talk[0].who, PNE_TALK_WHO_SYS); CHECK_STR(f->sv.talk[0].head, "没撤成"); CHECK_STR(f->sv.talk[0].text, "已经发出去了。");
    /* 关了以后才知道根本没送到，也要说；手机已经说撤成了、只是回执丢了的，就别乱说 */
    say(f, 2000); put(f, "result", TODO_ADDED); fake_in(f, PN_IN_UNDO, 0, 0, NULL); back(f); fake_push_ack(f, "ai_undo", -1, PN_E_TIMEOUT); CHECK(!OPEN); CHECK_INT(f->sv.n_talk, 2); CHECK_STR(f->sv.talk[1].head, "没撤掉"); CHECK_STR(f->sv.talk[1].text, "刚才要撤销的那件没送到手机，去手机上撤。");
    say(f, 2000); put(f, "result", TODO_ADDED); fake_in(f, PN_IN_UNDO, 0, 0, NULL); back(f); put(f, "result", "\"kicker\":\"已撤销\",\"head\":\"交报告\""); fake_push_ack(f, "ai_undo", -1, PN_E_TIMEOUT); CHECK_INT(f->sv.n_talk, 2);
    say(f, 2000); put(f, "result", TODO_ADDED); fake_in(f, PN_IN_UNDO, 0, 0, NULL); f->sv.wiping = true; fake_push_ack(f, "ai_undo", -1, PN_E_LINK); CHECK_STR(V->body, "正在撤销…"); CHECK_INT(f->sv.n_talk, 2); f->sv.wiping = false; back(f);
    /* 上一次撤销的回执晚到，不能算到这一次头上 */
    say(f, 2000); put(f, "result", TODO_ADDED); fake_in(f, PN_IN_UNDO, 0, 0, NULL); back(f); say(f, 2000); put(f, "result", TODO_ADDED); fake_in(f, PN_IN_UNDO, 0, 0, NULL); fake_push_ack(f, "ai_undo", -2, PN_E_TIMEOUT); CHECK_STR(V->body, "正在撤销…");
    fake_free(f);
}

#define BADGE_OK "\"say\":\"亮出我的名片\",\"kicker\":\"名片\",\"head\":\"名片亮出来了\",\"body\":\"对方用手机扫码或碰一碰背夹，就能打开你的名片。\",\"auto\":{\"type\":\"badge\"}"

PN_TEST(auto_badge)
{
    fake_t *f = up(); RPC_OK(f, "badge_set", "{\"badge\":{\"rev\":1,\"ready\":true,\"name\":\"林先生\"}}");
    say(f, 2000); put(f, "result", BADGE_OK); card_is(f, "名片", "名片亮出来了", "对方用手机扫码或碰一碰背夹，就能打开你的名片。"); btns_are(f, "好", "", "");
    fake_run(f, 1500); CHECK(OPEN); CHECK_INT(pn_page(f->c), PN_PG_HOME); fake_run(f, 200); CHECK_INT(pn_page(f->c), PN_PG_BADGE); pn_ov_close(f->c); fake_run(f, 700); clean(f);      /* 真的 nav 换页会收掉弹层，假的不会 */
    pn_home(f->c, PN_SHEET_MIN); fake_settle(f);
    say(f, 2000); put(f, "result", BADGE_OK); back(f); fake_run(f, 3000); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK(!OPEN);                 /* 按了右键就不亮 */
    say(f, 2000); put(f, "result", BADGE_OK); fake_key(f, PN_KEY_LEFT, true); fake_run(f, 3000); CHECK_INT(pn_page(f->c), PN_PG_HOME); fake_key(f, PN_KEY_LEFT, false);      /* 按了别的键也算他有别的意思 */
    put(f, "result", BADGE_OK); fake_run(f, 3000); CHECK_INT(pn_page(f->c), PN_PG_HOME);                                                   /* 重发的不会又自动一次 */
    back(f); say(f, 2000); put(f, "result", BADGE_OK); fake_run(f, 1400); down(f); fake_run(f, 400); CHECK(OPEN); CHECK_INT(pn_page(f->c), PN_PG_HOME); let_go(f, 400); fake_run(f, 1000); CHECK(OPEN); CHECK_INT(pn_page(f->c), PN_PG_HOME);      /* 又按住想接着说：不从他手底下换页 */
    back(f); say(f, 2000); put(f, "result", "\"head\":\"叫车\",\"auto\":{\"type\":\"ride\",\"arg\":\"ev-1\"}"); fake_run(f, 3000); CHECK_INT(f->sv.n_act, 0); CHECK(OPEN);      /* 花钱的不许自动 */
    back(f); say(f, 2000); put(f, "need_confirm", "\"head\":\"x\",\"auto\":{\"type\":\"badge\"}"); fake_run(f, 3000); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    back(f); say(f, 2000); put(f, "result", "\"head\":\"打开了\",\"auto\":{\"type\":\"open_rec\",\"arg\":\"rc-1\"}"); fake_run(f, 1700); CHECK_INT(act_n(f, PNE_RUN_OPEN_PHONE), 1); CHECK_STR(act_last(f, PNE_RUN_OPEN_PHONE)->ref, "rc-1");
    back(f); clean(f); fake_free(f);
}

/* ==================== 太短、太长、太慢 ==================== */

PN_TEST(too_short)
{
    fake_t *f = up(); down(f); fake_run(f, 300); let_go(f, 300);
    CHECK(!OPEN); CHECK_INT(f->sv.n_push, 0); clean(f); int n = 0; for (int i = 0; i < PN_HAP_COUNT; i++) n += f->sv.fx[i]; CHECK_INT(n, 0); CHECK_INT(fake_trace_n(f, PN_T_PTT_SHORT), 0);      /* 碰了一下：振和亮屏归 keys */
    say(f, 1199); CHECK_INT(V->phase, PN_AI_SHORT); card_is(f, "太短了", "没听清，没存", "按住 AI 键再说一遍，说完再松开。"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); CHECK_INT(trace_a(f, PN_T_PTT_SHORT), 1199);
    CHECK(pn_jb(fake_push(f, "ai_end", -1), "cancelled", false)); put(f, "fail", "\"head\":\"没听清\""); CHECK_STR(V->head, "没听清，没存");      /* 手机晚到的也不理 */
    fake_run(f, 2900); CHECK(OPEN); fake_run(f, 200); CHECK(!OPEN); clean(f);
    say(f, 1200); CHECK_INT(V->phase, PN_AI_THINK); fake_free(f);
}

PN_TEST(too_long)
{
    fake_t *f = up(); say(f, 60000); CHECK_INT(V->phase, PN_AI_THINK); CHECK_INT(pn_jn(fake_push(f, "ai_end", -1), "ms", 0), 60000); back(f);      /* keys 满 60 秒替他松手 */
    down(f); arm(f); fake_run(f, 61400); CHECK_INT(V->phase, PN_AI_LISTEN); fake_run(f, 200); CHECK_INT(V->phase, PN_AI_THINK); CHECK(!f->sv.voice[PN_MIC_ASK].on);      /* 万一没人叫松手，麦也不会一直开着 */
    let_go(f, 70000); CHECK_INT(V->phase, PN_AI_THINK); CHECK_INT(fake_push_n(f, "ai_end"), 2);
    put(f, "result", "\"head\":\"好\""); CHECK_STR(V->head, "好"); fake_free(f);
}

PN_TEST(slow_phone)
{
    fake_t *f = up(); say(f, 2000); fake_run(f, 19900); CHECK_INT(V->phase, PN_AI_THINK); fake_run(f, 200);
    CHECK_INT(V->phase, PN_AI_FAIL); card_is(f, "还在等", "网络有点慢", "有了结果会留在主页的对话里。也可以再说一遍。"); CHECK_INT(V->tone, PN_TONE_WARN); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    put(f, "thinking", "\"head\":\"还在想\""); CHECK_STR(V->head, "网络有点慢");
    put(f, "result", "\"head\":\"终于好了\",\"record\":\"chat\""); card_is(f, "", "终于好了", ""); CHECK_INT(f->sv.n_rec, 1); CHECK_INT(f->sv.last_fx, PN_HAP_DONE); CHECK_INT(trace_a(f, PN_T_PTT_SHOW), 20100);      /* 卡还开着：换上去 */
    back(f); say(f, 2000); fake_run(f, 20100); fake_run(f, 6100); CHECK(!OPEN); int fx = f->sv.fx[PN_HAP_DONE];
    put(f, "result", "\"head\":\"太晚了\",\"record\":\"chat\""); CHECK(!OPEN); CHECK_INT(f->sv.fx[PN_HAP_DONE], fx); CHECK_INT(f->sv.n_rec, 2); CHECK_INT(f->sv.n_talk, 0); CHECK_INT(trace_a(f, PN_T_PTT_SHOW), -1000 + PN_E_CANCELLED); clean(f);      /* 走开了：只留记录，不弹 */
    fake_free(f);
}

PN_TEST(still_working_then_done)
{
    fake_t *f = up(); say(f, 2000); fake_run(f, 18000); put(f, "result", "\"say\":\"查机票\",\"head\":\"还在办，好了告诉你\",\"keep\":true");
    card_is(f, "", "还在办，好了告诉你", ""); CHECK_INT(V->left_permille, 0); CHECK_INT(f->sv.last_fx, PN_HAP_SOFT); CHECK_INT(f->sv.fx[PN_HAP_DONE], 0);
    fake_run(f, 15000); CHECK(OPEN); put(f, "result", MEMO); CHECK_STR(V->head, "下周带样机"); CHECK(V->can_undo); CHECK_INT(f->sv.last_fx, PN_HAP_DONE); CHECK_INT(fake_trace_n(f, PN_T_PTT_SHOW), 1);
    back(f); CHECK_INT(f->sv.n_rec, 1); clean(f); fake_free(f);
}

PN_TEST(next_one_wins)
{
    fake_t *f = up(); say(f, 2000); char one[PN_S_ID]; PN_COPY(one, req(f)); fake_run(f, 3000);
    down(f); CHECK_INT(V->phase, PN_AI_THINK); arm(f); CHECK_INT(V->phase, PN_AI_LISTEN); CHECK_STR(V->say, "");
    RPC_OK(f, "ai_put", put_of(one, "result", "\"head\":\"第一句的答案\",\"record\":\"chat\"")); CHECK_INT(V->phase, PN_AI_LISTEN); CHECK_STR(V->say, ""); CHECK_INT(f->sv.n_rec, 1);      /* 正说着下一句，旧结果不盖上来，只留记录 */
    RPC_OK(f, "ai_put", put_of(one, "partial", "\"say\":\"旧字\"")); CHECK_STR(V->say, "");
    fake_run(f, 1500); let_go(f, 2000); CHECK(strcmp(one, req(f)) != 0); put(f, "result", "\"head\":\"第二句的答案\""); CHECK_STR(V->head, "第二句的答案");
    /* 看着结果再按一下没说话：卡还在，到点照收 */
    fake_run(f, 5900); down(f); fake_run(f, 300); CHECK(OPEN); let_go(f, 300); CHECK(OPEN); fake_run(f, 400); CHECK(!OPEN); clean(f);
    for (int i = 0; i < 9; i++) { say(f, 1500); back(f); }                                   /* 只记得最近几句 */
    RPC_ERR(f, "ai_put", put_of(one, "result", "\"head\":\"太早了\""), "not_found"); clean(f);
    fake_free(f);
}

/* ==================== 在展开的对话里说 ==================== */

PN_TEST(inline_in_the_chat)
{
    fake_t *f = up(); pn_sheet_set(f->c, PN_SHEET_MAX); fake_settle(f); down(f); arm(f);
    CHECK(!OPEN); CHECK_INT(f->sv.talk_voice, 1); CHECK_STR(f->sv.talk_heard, ""); put(f, "partial", "\"say\":\"下一场\""); CHECK_STR(f->sv.talk_heard, "下一场"); CHECK(pn_ai_busy(f->c));
    fake_run(f, 1500); let_go(f, 2000); CHECK(!OPEN); CHECK_INT(f->sv.talk_voice, 2); CHECK_STR(f->sv.talk_heard, "下一场");
    put(f, "result", "\"head\":\"还在办，好了告诉你\",\"keep\":true"); CHECK(!OPEN); CHECK_INT(f->sv.talk_voice, 2);
    fake_run(f, 30000); CHECK_INT(f->sv.talk_voice, 2); put(f, "result", "\"say\":\"下一场会\",\"head\":\"14:30\",\"link\":{\"label\":\"看日程\",\"run\":\"open_phone\"},\"record\":\"chat\"");
    CHECK(!OPEN); CHECK_INT(f->sv.talk_voice, 0); CHECK_INT(f->sv.n_rec, 1); CHECK_INT(f->sv.n_talk, 0); CHECK_INT(f->sv.last_fx, PN_HAP_DONE); clean(f);      /* 答案由手机写进对话，不另弹卡 */
    say(f, 2000); put(f, "fail", "\"say\":\"嗯那个\",\"head\":\"没听懂\""); CHECK(!OPEN); CHECK_INT(f->sv.talk_voice, 0);
    say(f, 2000); put(f, "fail", "\"head\":\"没听清\""); CHECK(OPEN); CHECK_INT(f->sv.talk_voice, 0); back(f);             /* 对话里没有这一条，得在这里说 */
    say(f, 2000); put(f, "need_confirm", ASK_RIDE); CHECK(OPEN); btns_are(f, "确认叫车", "先不叫", ""); back(f); CHECK_INT(pn_ov(f->c), PN_OV_NONE);      /* 要按键的还是得出卡 */
    say(f, 2000); put(f, "result", TODO_ADDED); CHECK(OPEN); CHECK(V->can_undo); back(f);
    say(f, 900); CHECK_INT(V->phase, PN_AI_SHORT); CHECK(OPEN); CHECK_INT(f->sv.talk_voice, 0); back(f);
    down(f); arm(f); pn_sheet_set(f->c, PN_SHEET_MID); fake_run(f, 200); CHECK_INT(f->sv.talk_voice, 0); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); let_go(f, 900); clean(f);      /* 说着把对话收下去了 */
    fake_free(f);
}

/* ==================== 眼前是什么 ==================== */

static const cJSON *begin(fake_t *f) { return fake_push(f, "ai_begin", -1); }
#define HAS(k, v) CHECK_STR(pn_js(begin(f), k, ""), v)

PN_TEST(what_is_on_screen)
{
    fake_t *f = up(); pn_model_t *m = (pn_model_t *)(uintptr_t)fake_m(f);
    PN_COPY(f->sv.ev[0].id, "ev-1"); f->sv.n_ev = 1; PN_COPY(f->sv.todo[0].id, "td-1"); f->sv.n_todo = 1;
    a_card(f, "cd-1", PNE_CARD_KIND_RIDE, "ev-1"); say(f, 2000); HAS("kind", "ask"); HAS("card_id", "cd-1"); HAS("event_id", "ev-1"); back(f);      /* 主页最上面那张 */
    /* 推送卡开着：改这张。看完结果，卡还回去 */
    pn_ov_open(f->c, PN_OV_CARD); PN_COPY(m->card.id, "cd-1"); fake_settle(f); say(f, 2000); HAS("kind", "edit"); HAS("card_id", "cd-1"); HAS("page", "CARD"); HAS("event_id", "ev-1");
    put(f, "result", "\"kicker\":\"改提醒\",\"head\":\"改好了\""); say(f, 2000); HAS("kind", "edit"); HAS("card_id", "cd-1");      /* 看着结果接着说，还是说那张 */
    put(f, "result", "\"head\":\"又改好了\""); fake_run(f, 6100); CHECK_INT(pn_ov(f->c), PN_OV_CARD); clean(f);
    say(f, 2000); f->sv.n_card = 0; back(f); CHECK_INT(pn_ov(f->c), PN_OV_NONE);             /* 那张卡没了就不还 */
    a_card(f, "ck-9", PNE_CARD_KIND_TODO, "td-1"); pn_ov_open(f->c, PN_OV_CARD); PN_COPY(m->card.id, "ck-9"); fake_settle(f); say(f, 2000); HAS("todo_id", "td-1"); back(f); pn_ov_close(f->c); f->sv.n_card = 0;
    /* 叫车：从卡上进来的算改卡，自己打开的算问 */
    ride(f, "estimate", "\"price_text\":\"约 ¥38\""); pn_ride_open(f->c, NULL, NULL); fake_settle(f); say(f, 2000); HAS("kind", "ask"); HAS("act_id", "ac-1"); HAS("page", "RIDE"); put(f, "result", "\"head\":\"换了\""); back(f); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); back(f);
    a_card(f, "cd-2", PNE_CARD_KIND_RIDE, "ev-1"); pn_ride_open(f->c, "cd-2", "ev-1"); fake_settle(f); say(f, 2000); HAS("kind", "edit"); HAS("card_id", "cd-2"); back(f); pn_ov_close(f->c);
    pn_price_open(f->c, "cd-2", "ev-1"); fake_settle(f); say(f, 2000); HAS("kind", "ask"); HAS("event_id", "ev-1"); back(f); CHECK_INT(pn_ov(f->c), PN_OV_PRICE); back(f); f->sv.n_card = 0;
    /* 操作面板上的那条待办；改完多半变了，不盖回去 */
    PN_COPY(f->sv.agenda_open, "td-1"); pn_ov_open(f->c, PN_OV_ACT); fake_settle(f); say(f, 2000); HAS("todo_id", "td-1"); HAS("kind", "ask"); back(f); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    pn_go(f->c, PN_PG_RECORD, "rc-7"); fake_settle(f); say(f, 2000); HAS("rec_id", "rc-7"); HAS("page", "RECORD"); HAS("kind", "ask"); back(f);
    pn_go(f->c, PN_PG_TEXT, "rc-7"); fake_settle(f); say(f, 2000); HAS("rec_id", "rc-7"); HAS("page", "TEXT"); back(f); pn_go(f->c, PN_PG_MINUTES, NULL); fake_settle(f); say(f, 2000); CHECK(!cJSON_GetObjectItem(begin(f), "rec_id")); HAS("page", "MINUTES"); back(f);
    PN_COPY(f->sv.agenda_open, "zz-9"); pn_ov_open(f->c, PN_OV_ACT); fake_settle(f); say(f, 2000); CHECK(!cJSON_GetObjectItem(begin(f), "event_id") && !cJSON_GetObjectItem(begin(f), "todo_id")); back(f); fake_free(f);      /* 刚被删掉的那条：编号认不出是什么，就不带 */
}

PN_TEST(from_the_dark)
{
    fake_t *f = up(); RPC_OK(f, "badge_set", "{\"badge\":{\"rev\":1,\"ready\":true,\"name\":\"林先生\"}}"); a_card(f, "cd-1", PNE_CARD_KIND_RIDE, "ev-1");
    pn_badge_show(f->c, true); fake_settle(f); pn_sleep_now(f->c); fake_settle(f); int shown = fake_push_n(f, "badge_show");
    down(f); CHECK_INT(f->sv.screen, PN_SCR_OFF); arm(f); CHECK(OPEN); CHECK_INT(f->sv.screen, PN_SCR_ON); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(fake_push_n(f, "badge_show"), shown);      /* 名片不会跟着亮给别人看 */
    CHECK(!cJSON_GetObjectItem(begin(f), "card_id")); CHECK(!cJSON_GetObjectItem(begin(f), "page")); HAS("kind", "ask");      /* 熄着屏，他没在看什么 */
    fake_run(f, 1000); let_go(f, 1500); put(f, "result", "\"head\":\"好\""); pn_sleep_now(f->c); fake_settle(f); fake_run(f, 600); clean(f);
    put(f, "result", "\"head\":\"又来\""); CHECK_INT(f->sv.screen, PN_SCR_OFF); fake_free(f);
}

/* ==================== 录音中的备注 ==================== */

static void rec(fake_t *f, bool on, const char *id, uint32_t ms) { f->sv.rec_on = on; f->sv.rec_ms = ms; PN_COPY(f->sv.rec_id, id); pn_bus(f->c, PN_BUS_REC, on, id); fake_settle(f); }

PN_TEST(note_in_a_meeting)
{
    fake_t *f = up(); rec(f, true, "r261126-1405-1a2b", 759000); down(f); arm(f); CHECK(V->note); CHECK_STR(V->title, "会议备注 · 录音不停"); HAS("kind", "note"); HAS("rec_id", "r261126-1405-1a2b"); CHECK_INT(pn_jn(begin(f), "rec_ms", 0), 759000); CHECK(!cJSON_GetObjectItem(begin(f), "page"));
    fake_run(f, 2000); let_go(f, 2500); put(f, "result", "\"say\":\"这里要补预算\",\"kicker\":\"私人备注\",\"head\":\"已挂到会议时间点\",\"body\":\"这里要补预算\"");
    CHECK_INT(f->sv.n_note, 1); CHECK_INT(f->sv.note[0].at, 759000); CHECK_INT(f->sv.note[0].dur, 2500); CHECK_STR(f->sv.note[0].text, "这里要补预算"); CHECK(f->sv.rec_on); card_is(f, "私人备注", "已挂到会议时间点", "这里要补预算"); CHECK(V->note);
    put(f, "result", "\"say\":\"这里要补预算\",\"head\":\"已挂到会议时间点\""); CHECK_INT(f->sv.n_note, 1); back(f); CHECK_INT(f->sv.n_rec, 0);      /* 重发的不再挂 */
    /* 20 秒没回：时间点先挂上；后来听出来了再把字补上 */
    say(f, 2000); fake_run(f, 20100); CHECK_INT(f->sv.n_note, 2); CHECK_STR(f->sv.note[1].text, ""); card_is(f, "会议备注", "已挂到会议时间点", "手机还没听出来，先记了时间点。录音里有这句。"); fake_run(f, 6100);
    rec(f, true, "r261126-1405-1a2b", 900000); put(f, "result", "\"say\":\"晚到的字\""); CHECK(!OPEN); CHECK_INT(f->sv.n_note, 3); CHECK_INT(f->sv.note[2].at, 759000); CHECK_STR(f->sv.note[2].text, "晚到的字");
    /* 没听清：时间点照样留着 */
    say(f, 2000); put(f, "fail", "\"head\":\"没听清\""); CHECK_INT(f->sv.n_note, 4); CHECK_STR(f->sv.note[3].text, ""); CHECK_INT(V->phase, PN_AI_FAIL); back(f);
    f->sv.note_err = PN_E_NOSPACE; say(f, 2000); put(f, "result", "\"say\":\"满了\",\"head\":\"已挂到会议时间点\""); card_is(f, "会议备注", "标记满了，没挂上", "录音里有这句，整理出来的文字里找得到。"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); back(f);
    f->sv.note_err = PN_E_NOTFOUND; say(f, 2000); put(f, "result", "\"say\":\"没了\",\"head\":\"已挂到会议时间点\""); CHECK_STR(V->head, "没挂上"); back(f); f->sv.note_err = 0;
    /* 换了一场：不能挂到别的会上，手机会写回来 */
    int n = f->sv.n_note; say(f, 2000); rec(f, false, "r261126-1405-1a2b", 0); rec(f, true, "r261126-1500-ffff", 1000); put(f, "result", "\"say\":\"上一场的\",\"head\":\"已挂到会议时间点\""); CHECK_INT(f->sv.n_note, n); CHECK_STR(V->head, "已挂到会议时间点");
    back(f); clean(f); fake_free(f);
}

PN_TEST(note_after_the_meeting_stopped)
{
    fake_t *f = up(); rec(f, true, "rc-1", 5000); say(f, 2000); rec(f, false, "rc-1", 0); f->sv.rec_on = false;
    f->sv.rec_on = true; PN_COPY(f->sv.rec_id, "rc-1");                                     /* 假的 pn_rec_note 只在录着时收；真的对刚停的那场也收 */
    put(f, "result", "\"say\":\"收尾的话\",\"head\":\"已挂到会议时间点\""); CHECK_INT(f->sv.n_note, 1); CHECK_STR(f->sv.note[0].text, "收尾的话");
    fake_free(f);
}

PN_TEST(note_without_the_phone)
{
    fake_t *f = up(); link_to(f, false); rec(f, true, "rc-1", 60000); say_off(f, 2000);
    CHECK_INT(f->sv.n_note, 1); CHECK_INT(f->sv.note[0].at, 60000); CHECK_STR(f->sv.note[0].text, ""); card_is(f, "会议备注", "已挂到会议时间点", "手机没连上，字等连上后补。"); CHECK_INT(trace_a(f, PN_T_PTT_SAVE), 1); CHECK_INT(f->sv.n_voice_save, 1);
    fake_run(f, 7000); CHECK(!OPEN); int at = (int)(f->epoch / 1000) - 9; rec(f, true, "rc-1", 90000);
    link_to(f, true); CHECK_INT(f->sv.n_card, 0); CHECK_INT(f->sv.n_voice_replay, 1); CHECK(!OPEN); HAS("kind", "note"); HAS("rec_id", "rc-1"); CHECK_INT(pn_jn(begin(f), "rec_ms", 0), 60000); CHECK_INT(pn_jn(begin(f), "at", 0), at);      /* 只是一句话，自己补发，不用问 */
    fake_run(f, 100); CHECK(!file(f, 0)); put(f, "result", "\"say\":\"预算再确认\",\"head\":\"已挂到会议时间点\""); CHECK(!OPEN); CHECK_INT(f->sv.n_note, 2); CHECK_INT(f->sv.note[1].at, 60000); CHECK_STR(f->sv.note[1].text, "预算再确认"); CHECK_INT(fake_trace_n(f, PN_T_PTT_SHOW), 0); clean(f);
    /* 三句都补，一句发完再发下一句 */
    link_to(f, false); say_off(f, 2000); say_off(f, 2000); say_off(f, 2000); say(f, 2000); CHECK_STR(V->body, "手机没连上，只记了时间点。录音里有这句。"); CHECK_INT(trace_a(f, PN_T_PTT_SAVE), -1000 + PN_E_NOSPACE); CHECK_INT(f->sv.n_note, 6);
    f->sv.voice_async = true; link_to(f, true); CHECK_INT(f->sv.n_voice_replay, 2); fake_voice_done(f, 0); CHECK_INT(f->sv.n_voice_replay, 3); fake_voice_done(f, 0); fake_voice_done(f, 0); CHECK_INT(f->sv.n_voice_replay, 4); fake_run(f, 100); CHECK(!file(f, 0) && !file(f, 1) && !file(f, 2)); back(f); clean(f);
    fake_free(f);
}

PN_TEST(note_file_is_broken)
{
    fake_t *f = up(); link_to(f, false); rec(f, true, "rc-1", 60000); say_off(f, 2000); f->sv.voice_replay_err = PN_E_IO; link_to(f, true); CHECK_INT(f->sv.n_voice_replay, 1); fake_run(f, 7000);
    fake_run(f, 180000); CHECK_INT(f->sv.n_voice_replay, 3); CHECK(!file(f, 0)); CHECK_INT(doc_n(f), 0); CHECK_INT(f->sv.n_note, 1); clean(f);      /* 一分钟一次，三次不成就算了 */
    f->sv.voice_replay_err = PN_E_LINK; link_to(f, false); say_off(f, 2000); for (int i = 0; i < 6; i++) { link_to(f, true); link_to(f, false); } fake_run(f, 1000); CHECK(file(f, 0)); CHECK_INT(doc_n(f), 1);      /* 断线不算它坏 */
    back(f); fake_free(f);
}

/* ==================== 没连手机 ==================== */

PN_TEST(offline_saves_then_asks)
{
    fake_t *f = up(); link_to(f, false); down(f); CHECK_INT(trace_a(f, PN_T_PTT_DOWN), 0); arm(f); CHECK_STR(V->title, "没连手机 · 先记下"); CHECK_INT(fake_push_n(f, "ai_begin"), 0);
    fake_run(f, 7500); let_go(f, 8000); fake_fs_put(f, PN_VOL_DATA, f->sv.voice_path, "opus", 4); CHECK_STR(f->sv.voice_path, "ai/0.opus");
    CHECK_INT(V->phase, PN_AI_OFFLINE); card_is(f, "没连上", "连不上手机", "这句话先记下，连上后问过你再办。"); btns_are(f, "好", "", ""); CHECK_INT(V->tone, PN_TONE_WARN); CHECK_INT(trace_a(f, PN_T_PTT_SAVE), 1); fake_run(f, 6100); CHECK(!OPEN); clean(f);
    say_off(f, 2000); CHECK_STR(f->sv.voice_path, "ai/1.opus"); say_off(f, 2000); CHECK_INT(trace_a(f, PN_T_PTT_SAVE), 3); back(f); fake_run(f, 1000); CHECK_INT(doc_n(f), 3); CHECK_INT(f->sv.n_card, 0);
    down(f); arm(f); card_is(f, "没连上", "已经记了 3 句", "先连上手机，把前面几句办了再说新的。"); CHECK(!f->sv.voice[PN_MIC_ASK].on); let_go(f, 3000); CHECK_INT(f->sv.n_voice_save, 3); back(f); clean(f);      /* 第 4 句：一开口就说记不下 */

    fake_run(f, 60000); link_to(f, true); CHECK_INT(f->sv.n_card, 3); CHECK_INT(f->sv.n_voice_replay, 0);      /* 先问，不自己办 */
    const pn_m_card_t *k = resume(f, 0); CHECK(!strncmp(k->id, "ck-", 3)); CHECK_STR(k->title, "刚才没网时你说了一句，现在办吗"); CHECK_STR(k->body, "14:05 说的，8 秒。按了就发给手机去办。"); CHECK_STR(k->yes, "现在办"); CHECK_STR(k->no, "不办了"); CHECK_INT(k->yes_run, PNE_RUN_RESUME_DO); CHECK_INT(k->expire_at, T0 + 86400);
    link_to(f, false); link_to(f, true); CHECK_INT(f->sv.n_card, 3);                         /* 又断又连不会问两遍 */
    char ck[PN_S_ID]; PN_COPY(ck, k->id); answer(f, true);
    CHECK_INT(f->sv.n_voice_replay, 1); CHECK_STR(f->sv.voice_path, "ai/0.opus"); CHECK(OPEN); CHECK_INT(V->phase, PN_AI_THINK); HAS("kind", "ask"); HAS("page", "HOME"); CHECK_INT(pn_jn(begin(f), "at", 0), T0);      /* 时间是当时的：「明天」才算得对 */
    fake_run(f, 100); CHECK(!file(f, 0)); CHECK(file(f, 1)); fake_run(f, 1000); CHECK_INT(doc_n(f), 2);
    put(f, "result", TODO_ADDED); CHECK_STR(V->head, "已加待办"); CHECK_INT(f->sv.n_result, 1); CHECK_STR(f->sv.result[0].id, ck); CHECK_STR(f->sv.result[0].text, "已加待办"); CHECK(f->sv.result[0].counted); back(f);
    answer(f, false); fake_run(f, 1000); CHECK_INT(doc_n(f), 1); CHECK_INT(f->sv.n_voice_replay, 1); clean(f);      /* 不办了：声音一起删 */
    int left = 0; for (int i = 0; i < 3; i++) left += file(f, i); CHECK_INT(left, 1);
    pn_ai_resume(f->c, "ck-none", true); pn_ai_resume(f->c, "", true); pn_ai_resume(f->c, NULL, false); fake_settle(f); CHECK_INT(f->sv.n_voice_replay, 1);
    fake_free(f);
}

PN_TEST(resume_goes_wrong)
{
    fake_t *f = up(); link_to(f, false); say_off(f, 2000); back(f); link_to(f, true); char ck[PN_S_ID]; PN_COPY(ck, resume(f, 0)->id); uint32_t rev = resume(f, 0)->rev;
    f->sv.voice_replay_err = PN_E_IO; answer(f, true); card_is(f, "没连上", "没发出去", "这句还留着，过会儿再问你。"); CHECK_STR(f->sv.result[0].text, "没发出去，过会儿再问你"); CHECK_INT(f->sv.n_card, 0); put(f, "fail", "\"head\":\"只听到半句\""); CHECK_STR(V->head, "没发出去");
    fake_run(f, 61000); CHECK_INT(f->sv.n_card, 1); CHECK_STR(resume(f, 0)->id, ck); CHECK(resume(f, 0)->rev > rev); CHECK(file(f, 0));      /* 拍过板的卡要换新的才放得进去 */
    f->sv.voice_async = true; answer(f, true); CHECK_INT(V->phase, PN_AI_THINK); fake_run(f, 30000); CHECK_INT(V->phase, PN_AI_THINK); link_to(f, false); CHECK_STR(V->title, "手机断开了，等它连回来…"); fake_voice_done(f, PN_E_LINK); CHECK_STR(V->head, "没发出去"); back(f);
    fake_run(f, 61000); CHECK_INT(f->sv.n_card, 0); link_to(f, true); CHECK_INT(f->sv.n_card, 1);
    f->sv.voice_replay_err = 0; answer(f, true); fake_run(f, 5000); fake_voice_done(f, 0); fake_run(f, 19900); CHECK_INT(V->phase, PN_AI_THINK); fake_run(f, 200); CHECK_STR(V->head, "网络有点慢"); CHECK_STR(f->sv.result[f->sv.n_result - 1].text, "手机没回话，去手机上看看"); back(f);      /* 发完才开始算 20 秒 */
    put(f, "result", "\"say\":\"几点开会\",\"head\":\"14:30\",\"record\":\"chat\""); CHECK(!OPEN); CHECK_STR(f->sv.result[f->sv.n_result - 1].text, "14:30"); CHECK(!f->sv.result[f->sv.n_result - 1].counted); CHECK_INT(f->sv.n_rec, 1); clean(f);      /* 晚到也补上；问一句话不算办了一件 */
    fake_free(f);
}

PN_TEST(resume_then_cut_off)
{
    fake_t *f = up(); link_to(f, false); say_off(f, 2000); back(f); link_to(f, true); answer(f, true); fake_run(f, 1000); link_to(f, false); fake_run(f, 20100); card_is(f, "没连上", "手机断开了", "刚才那句不一定送到了。连上后还没动静，就再说一遍。"); CHECK_STR(f->sv.result[0].text, "说给手机以后断开了，去手机上看看"); CHECK(!f->sv.result[0].counted); back(f);
    link_to(f, false); say_off(f, 2000); back(f); link_to(f, true); answer(f, true); put(f, "result", TODO_ADDED); fake_in(f, PN_IN_UNDO, 0, 0, NULL); fake_push_ack(f, "ai_undo", -1, PN_E_TIMEOUT); CHECK_STR(f->sv.result[f->sv.n_result - 1].text, "没撤掉"); CHECK(f->sv.result[f->sv.n_result - 1].counted);      /* 没撤掉 = 还是办了 */
    back(f); clean(f); fake_free(f);
}

PN_TEST(resume_that_needs_a_yes)
{
    fake_t *f = up(); link_to(f, false); say_off(f, 2000); back(f); link_to(f, true); answer(f, true); put(f, "need_confirm", "\"head\":\"参加产品评审？\",\"btns\":[{\"label\":\"确认参加\",\"run\":\"ding_accept\",\"arg\":\"ev-1\"},{\"label\":\"先不回复\"}]");
    CHECK_STR(f->sv.result[0].text, "在等你确认"); CHECK(!f->sv.result[0].counted); char ck[PN_S_ID]; PN_COPY(ck, f->sv.result[0].id); fake_run(f, 1100); fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(f->sv.result[1].text, "按了「确认参加」"); CHECK(!f->sv.result[1].counted); CHECK_STR(act_last(f, PNE_RUN_DING_ACCEPT)->card_id, ck); back(f); CHECK_INT(f->sv.n_result, 2);
    link_to(f, false); say_off(f, 2000); back(f); link_to(f, true); answer(f, true); put(f, "need_confirm", ASK_RIDE); back(f); CHECK_STR(f->sv.result[3].text, "没确认，没办"); CHECK(!f->sv.result[3].counted); clean(f);
    link_to(f, false); say_off(f, 2000); back(f); link_to(f, true); answer(f, true); put(f, "result", TODO_ADDED); fake_in(f, PN_IN_UNDO, 0, 0, NULL); put(f, "result", "\"kicker\":\"已撤销\",\"head\":\"交报告\""); CHECK_STR(f->sv.result[f->sv.n_result - 1].text, "已撤销");
    fake_free(f);
}

PN_TEST(resume_while_talking)
{
    fake_t *f = up(); link_to(f, false); say_off(f, 2000); back(f); link_to(f, true); down(f); arm(f); char now[PN_S_ID]; PN_COPY(now, req(f));
    answer(f, true); CHECK_INT(V->phase, PN_AI_LISTEN); CHECK(f->sv.voice[PN_MIC_ASK].on); CHECK(strcmp(now, req(f)) != 0); put(f, "result", TODO_ADDED); CHECK_INT(V->phase, PN_AI_LISTEN); CHECK_STR(f->sv.result[0].text, "已加待办");      /* 正说着下一句：后台办 */
    fake_run(f, 1000); let_go(f, 1500); RPC_OK(f, "ai_put", put_of(now, "result", "\"head\":\"这一句\"")); CHECK_STR(V->head, "这一句"); fake_free(f);
}

PN_TEST(saved_too_long_ago)
{
    fake_t *f = up(); link_to(f, false); say_off(f, 2000); back(f); link_to(f, true); CHECK_INT(f->sv.n_card, 1); fake_time(f, 2026, 11, 27, 14, 3); fake_run(f, 60000); CHECK_INT(f->sv.n_card, 1);
    fake_run(f, 60000); CHECK_INT(f->sv.n_card, 0); fake_run(f, 1000); CHECK(!file(f, 0)); CHECK_INT(doc_n(f), 0); clean(f);      /* 满一天 */
    /* 时间往回跳：不会因此删掉 */
    link_to(f, false); say_off(f, 2000); back(f); fake_time(f, 2026, 11, 20, 8, 0); fake_run(f, 60000); link_to(f, true); CHECK_INT(f->sv.n_card, 1); CHECK(file(f, 0)); fake_free(f);
}

PN_TEST(no_clock)
{
    fake_t *f = up(); f->epoch_ok = false; link_to(f, false); say_off(f, 2000); back(f); fake_run(f, 120000); CHECK(file(f, 0)); link_to(f, true);
    CHECK_STR(resume(f, 0)->body, "说了 2 秒。按了就发给手机去办。"); CHECK_INT(resume(f, 0)->expire_at, 0); answer(f, true); CHECK_INT(pn_jn(begin(f), "at", 0), 0); put(f, "result", "\"head\":\"好\",\"record\":\"chat\""); CHECK_INT(f->sv.n_rec, 1); CHECK_INT(f->sv.rec[0].start, 0); back(f);
    link_to(f, false); say_off(f, 2000); back(f); fake_time(f, 2026, 11, 26, 14, 5); fake_run(f, 61000); fake_run(f, 1000); cJSON *j = doc_get(f, DOC); REQUIRE(j); int64_t to = (int64_t)pn_jn(cJSON_GetArrayItem(cJSON_GetObjectItem(j, "v"), 0), "to", 0) / 1000; CHECK(to >= T0 + 86400 && to <= T0 + 86400 + 61); cJSON_Delete(j);      /* 对上时间了，从现在起算一天 */
    fake_free(f);
}

PN_TEST(save_fails)
{
    fake_t *f = up(); link_to(f, false); f->sv.voice_save_err = PN_E_NOSPACE; say(f, 2000); card_is(f, "没连上", "这句没记下来", "连上手机以后再说一遍。"); CHECK_INT(V->phase, PN_AI_FAIL); CHECK_INT(trace_a(f, PN_T_PTT_SAVE), -1000 + PN_E_NOSPACE); fake_run(f, 7000); clean(f); link_to(f, true); CHECK_INT(f->sv.n_card, 0); link_to(f, false);
    f->sv.voice_save_err = 0; f->sv.voice_async = true; say(f, 2000); CHECK_INT(V->phase, PN_AI_THINK); CHECK_STR(V->title, "正在记下…"); CHECK_INT(f->sv.n_settling, 1);      /* 存到一半不许断电 */
    link_to(f, true); CHECK_INT(f->sv.n_card, 0); CHECK_STR(V->title, "正在记下…"); fake_voice_done(f, 0); CHECK_INT(f->sv.n_card, 1); CHECK_INT(f->sv.n_settling, 0);                     /* 写的时候连上了：写完就问 */
    back(f); link_to(f, false); say(f, 2000); back(f); CHECK_INT(f->sv.n_settling, 1); fake_voice_done(f, 0); CHECK(!OPEN); CHECK_INT(trace_a(f, PN_T_PTT_SAVE), 2); clean(f);
    say(f, 2000); fake_run(f, 20100); CHECK(!OPEN); fake_voice_done(f, PN_E_IO); clean(f); fake_free(f);
}

PN_TEST(link_drops_while_talking)
{
    fake_t *f = up(); down(f); arm(f); char one[PN_S_ID]; PN_COPY(one, req(f)); fake_run(f, 1000); link_to(f, false); CHECK_INT(V->phase, PN_AI_LISTEN); CHECK_STR(V->title, "没连手机 · 先记下"); fake_run(f, 1000); let_go(f, 2500);
    CHECK_INT(V->phase, PN_AI_OFFLINE); CHECK_INT(f->sv.n_voice_save, 1); back(f); fake_fs_put(f, PN_VOL_DATA, "ai/0.opus", "opus", 4); link_to(f, true); CHECK_INT(f->sv.n_card, 1); answer(f, false); fake_run(f, 100);
    RPC_ERR(f, "ai_put", put_of(one, "fail", "\"head\":\"没收全\""), "not_found");             /* 手机那边断在半句，换了编号就不会算到这句头上 */
    down(f); arm(f); PN_COPY(one, req(f)); fake_run(f, 1000); link_to(f, false); link_to(f, true); CHECK_STR(V->title, "AI 在听…"); CHECK(strcmp(one, req(f)) != 0); fake_run(f, 1000); let_go(f, 2500); CHECK_INT(V->phase, PN_AI_THINK); CHECK_INT(f->sv.n_voice_save, 1);      /* 说着又连上：从头重发 */
    back(f); link_to(f, false); down(f); arm(f); fake_run(f, 1000); CHECK_INT(fake_push_n(f, "ai_begin"), 3); link_to(f, true); CHECK_INT(fake_push_n(f, "ai_begin"), 4); CHECK_STR(V->title, "AI 在听…"); let_go(f, 1500); CHECK_INT(V->phase, PN_AI_THINK); back(f);
    /* 存满三句以后，说到一半断了 */
    link_to(f, false); for (int i = 0; i < 3; i++) say_off(f, 2000); link_to(f, true); down(f); arm(f); fake_run(f, 1000); link_to(f, false); let_go(f, 1500); card_is(f, "没连上", "这句没记下来", "已经记着 3 句了。连上手机以后再说一遍。"); back(f); clean(f); fake_free(f);
}

PN_TEST(link_drops_while_waiting)
{
    fake_t *f = up(); say(f, 2000); fake_run(f, 10000); link_to(f, false); CHECK_INT(V->phase, PN_AI_THINK); CHECK_STR(V->title, "手机断开了，等它连回来…"); fake_run(f, 3000); link_to(f, true); CHECK_STR(V->title, "正在理解…"); fake_run(f, 15000); put(f, "result", "\"head\":\"补送的\""); CHECK_STR(V->head, "补送的"); back(f);
    say(f, 2000); link_to(f, false); fake_run(f, 20100); CHECK_INT(V->phase, PN_AI_OFFLINE); card_is(f, "没连上", "手机断开了", "刚才那句不一定送到了。连上后还没动静，就再说一遍。"); fake_run(f, 6100); clean(f);
    link_to(f, true); put(f, "result", "\"head\":\"晚到的\",\"record\":\"chat\""); CHECK(!OPEN); CHECK_INT(f->sv.n_rec, 1); fake_free(f);
}

/* ==================== 被打断、麦坏了 ==================== */

PN_TEST(interrupted)
{
    fake_t *f = up(); down(f); arm(f); fake_run(f, 1000); pn_ov_close(f->c); f->sv.call_on = true; pn_go(f->c, PN_PG_CALL, NULL); fake_settle(f);      /* 来电：整页换掉了 */
    CHECK(!f->sv.voice[PN_MIC_ASK].on); CHECK(pn_jb(fake_push(f, "ai_end", -1), "cancelled", false)); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); let_go(f, 2000); CHECK_INT(pn_page(f->c), PN_PG_CALL); CHECK_INT(pn_ov(f->c), PN_OV_NONE); put(f, "fail", "\"head\":\"断了\""); CHECK(!OPEN); clean(f);
    pn_home(f->c, PN_SHEET_MIN); fake_settle(f); down(f); arm(f); pn_ai_key(f->c, PN_G_AI_CANCEL, 0); fake_settle(f); CHECK(!OPEN); CHECK(f->sv.voice_cancelled); clean(f);      /* 变成双键了 */
    down(f); pn_ai_key(f->c, PN_G_AI_CANCEL, 0); fake_settle(f); clean(f); let_go(f, 800); CHECK(!OPEN);
    down(f); arm(f); back(f); CHECK(!OPEN); let_go(f, 2000); CHECK(!OPEN); CHECK_INT(f->sv.n_voice_save, 0); clean(f);                  /* 听着按右键 = 不说了 */
    down(f); arm(f); pn_sleep_now(f->c); fake_settle(f); let_go(f, 2000); clean(f); f->sv.screen = PN_SCR_ON;
    say(f, 2000); pn_ov_open(f->c, PN_OV_CONFIRM); fake_run(f, 600); put(f, "result", MEMO); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM); CHECK_INT(f->sv.n_rec, 1); clean(f);      /* 想着的时候弹层被换掉：结果不抢回来 */
    pn_ov_close(f->c); say(f, 2000); put(f, "result", MEMO); pn_ov_open(f->c, PN_OV_CONFIRM); fake_run(f, 600); CHECK_INT(f->sv.n_rec, 2); clean(f);
    pn_ov_close(f->c); f->sv.playing = true; down(f); CHECK(!f->sv.playing); let_go(f, 200);              /* 它还在念：停下听他说 */
    down(f); arm(f); down(f); CHECK(f->sv.voice[PN_MIC_ASK].on); arm(f); fake_run(f, 1000); let_go(f, 1500); CHECK_INT(V->phase, PN_AI_THINK); back(f); clean(f);      /* 上一次松开没等到 */
    pn_ai_key(f->c, PN_G_AI_UP, 2000); pn_ai_key(f->c, PN_G_AI_ARM, 0); pn_ai_key(f->c, PN_G_LEFT, 0); fake_settle(f); CHECK(!OPEN); clean(f); fake_free(f);
}

PN_TEST(early_verdict)
{
    fake_t *f = up(); down(f); arm(f); put(f, "fail", "\"kicker\":\"还没设置\",\"head\":\"还没填语音识别的 key\",\"btns\":[{\"label\":\"去手机上填\",\"run\":\"open_phone\",\"arg\":\"setup:asr\"}]");      /* 还没说完就有定论 */
    card_is(f, "还没设置", "还没填语音识别的 key", ""); btns_are(f, "去手机上填", "好", ""); CHECK(!f->sv.voice[PN_MIC_ASK].on); CHECK_INT(trace_a(f, PN_T_PTT_SHOW), 0); fake_run(f, 2000); let_go(f, 2500); CHECK_STR(V->head, "还没填语音识别的 key"); fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(act_arg(f, act_last(f, PNE_RUN_OPEN_PHONE)), "setup:asr"); fake_free(f);
}

PN_TEST(not_ours_to_listen)
{
    fake_t *f = up(); f->sv.bound = false; say(f, 2000); CHECK(!OPEN); CHECK_INT(f->sv.n_voice_open, 0); CHECK_INT(fake_trace_n(f, PN_T_PTT_DOWN), 0); clean(f); f->sv.bound = true;      /* 没有主人不听 */
    /* 电量到 5%：剩下的电留着录音 */
    f->sv.batt = 5; say(f, 2000); CHECK_INT(V->phase, PN_AI_FAIL); card_is(f, "电量太低", "先接电源再说话", "剩下的电留着录音。"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); CHECK_INT(fake_push_n(f, "ai_begin"), 0); fake_run(f, 6100); clean(f);
    f->sv.ext_power = true; say(f, 1500); CHECK_INT(V->phase, PN_AI_THINK); back(f); f->sv.ext_power = false;
    f->sv.batt = 6; say(f, 1500); CHECK_INT(V->phase, PN_AI_THINK); back(f); f->sv.batt = -1; say(f, 1500); CHECK_INT(V->phase, PN_AI_THINK); back(f);      /* 还没测到不等于没电 */
    f->sv.batt = 4; f->sv.rec_on = true; PN_COPY(f->sv.rec_id, "rc-1"); say(f, 1500); CHECK_INT(V->phase, PN_AI_THINK); CHECK(V->note); back(f); clean(f); fake_free(f);      /* 会上的备注算录音的一部分 */
}

PN_TEST(mic_will_not_open)
{
    fake_t *f = up(); f->sv.voice_fail = PN_E_IO; down(f); CHECK_INT(trace_a(f, PN_T_PTT_MIC), -1000 + PN_E_IO); arm(f); CHECK_INT(V->phase, PN_AI_FAIL); card_is(f, "没听到", "麦克风没打开", "再按一次试试。还是不行，就关机再开一次。"); CHECK_INT(fake_push_n(f, "ai_begin"), 0); fake_run(f, 8000); CHECK(OPEN); let_go(f, 8500); fake_run(f, 400); CHECK(!OPEN); clean(f);
    down(f); f->sv.voice_fail = 0; arm(f); CHECK_INT(V->phase, PN_AI_LISTEN); CHECK_INT(trace_a(f, PN_T_PTT_MIC), 0); CHECK_INT(fake_push_n(f, "ai_begin"), 1); fake_run(f, 1000); let_go(f, 1500); CHECK_INT(V->phase, PN_AI_THINK); fake_free(f);      /* 刚才是放音还没让开 */
}

/* ==================== 坏数据 ==================== */

PN_TEST(bad_data)
{
    fake_t *f = up(); say(f, 2000);
    RPC_ERR(f, "ai_put", "{}", "bad_field:req_id"); RPC_ERR(f, "ai_put", "{\"req_id\":\"../x\",\"phase\":\"result\"}", "bad_field:req_id"); RPC_ERR(f, "ai_put", "{\"req_id\":\"\",\"phase\":\"result\"}", "bad_field:req_id");
    RPC_ERR(f, "ai_put", put_of(req(f), "done", ""), "bad_field:phase"); RPC_ERR(f, "ai_put", put_of("rq-none", "result", ""), "not_found"); CHECK_INT(V->phase, PN_AI_THINK);
    put(f, "result", "\"head\":\"\",\"btns\":[{\"label\":\"\"},{\"label\":\"做点新的\",\"run\":\"fly_to_moon\"},{\"label\":\"好\"},{\"label\":\"第四颗\"}],\"record\":\"podcast\",\"auto\":{\"type\":\"self_destruct\"}");
    card_is(f, "", "办好了", ""); CHECK_STR(V->btns[0].label, "做点新的"); CHECK_INT(f->sv.n_rec, 0); fake_run(f, 2000); CHECK(OPEN); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(f->sv.n_act, 0); CHECK(!OPEN);      /* 不认识的按了只是收起，不乱办 */
    say(f, 2000); put(f, "fail", ""); card_is(f, "没办成", "没听清", "可以说：叫车、比价、亮出名片、问日程。"); btns_are(f, "好", "", ""); back(f);
    say(f, 2000); put(f, "need_confirm", ""); card_is(f, "等你确认", "要办吗", ""); btns_are(f, "先不办", "", ""); back(f);
    say(f, 2000); put(f, "result", "\"head\":\"x\",\"record\":\"meeting\""); CHECK_INT(f->sv.n_rec, 0); back(f); say(f, 2000); put(f, "result", "\"head\":\"x\",\"record\":\"call\""); CHECK_INT(f->sv.n_rec, 0); back(f);
    static char big[1600]; size_t n = 0;
    n += (size_t)snprintf(big + n, sizeof big - n, "\"head\":\""); for (int i = 0; i < 200; i++) n += (size_t)snprintf(big + n, sizeof big - n, "长");
    n += (size_t)snprintf(big + n, sizeof big - n, "\",\"body\":\""); for (int i = 0; i < 200; i++) n += (size_t)snprintf(big + n, sizeof big - n, "长");
    snprintf(big + n, sizeof big - n, "\"");
    say(f, 2000); put(f, "result", big); CHECK(pn_utf8_valid(V->head, strlen(V->head))); CHECK(strlen(V->head) >= 93); CHECK(pn_utf8_valid(V->body, strlen(V->body))); back(f); clean(f); fake_free(f);
}

/* ==================== 重启、断电、清空、忙 ==================== */

PN_TEST(survives_power_cut)
{
    fake_t *f = up(); pn_model_t *m = (pn_model_t *)(uintptr_t)fake_m(f); a_card(f, "cd-1", PNE_CARD_KIND_RIDE, "ev-1"); PN_COPY(f->sv.ev[0].id, "ev-1"); f->sv.n_ev = 1; pn_ov_open(f->c, PN_OV_CARD); PN_COPY(m->card.id, "cd-1"); fake_settle(f);
    link_to(f, false); say_off(f, 8000); fake_run(f, 2000); pn_home(f->c, PN_SHEET_MIN); pn_ov_close(f->c); fake_settle(f); f->sv.n_card = 0; f->epoch += 600000; fake_power_cut(f, FAKE_CUT_TORN); f->sv.linked = false;
    CHECK(file(f, 0)); link_to(f, true); CHECK_INT(f->sv.n_card, 1); CHECK_STR(resume(f, 0)->body, "14:05 说的，8 秒。按了就发给手机去办。"); answer(f, true); HAS("kind", "edit"); HAS("card_id", "cd-1"); HAS("event_id", "ev-1"); HAS("page", "CARD"); CHECK_INT(pn_jn(begin(f), "at", 0), T0);
    /* 补发到一半断电：回来再问，不能以为办过了 */
    link_to(f, false); say_off(f, 2000); link_to(f, true); fake_run(f, 1500); char ck[PN_S_ID]; PN_COPY(ck, resume(f, 0)->id); uint32_t rev = resume(f, 0)->rev; f->sv.voice_async = true; answer(f, true); fake_run(f, 1500); f->sv.voice_async = false; f->sv.voice_done = NULL; fake_power_cut(f, FAKE_CUT_SYNCED); pn_ov_close(f->c);
    link_to(f, true); CHECK_INT(f->sv.n_card, 1); CHECK_STR(resume(f, 0)->id, ck); CHECK(resume(f, 0)->rev > rev); answer(f, false); fake_run(f, 1000); CHECK_INT(doc_n(f), 0); clean(f); fake_free(f);
}

/* 会上说的备注存了盘，没连上就断电了：再开机连上，照样补到那一场的那个时间点，不问 */
PN_TEST(note_survives_power_cut)
{
    fake_t *f = up(); link_to(f, false); rec(f, true, "rc-1", 60000); int at = (int)(f->epoch / 1000); say_off(f, 2500); fake_run(f, 8000); CHECK_INT(f->sv.n_note, 1); CHECK_INT(doc_n(f), 1);
    fake_power_cut(f, FAKE_CUT_TORN); f->sv.rec_on = false; pn_ov_close(f->c); fake_settle(f); CHECK(file(f, 0)); int n = fake_push_n(f, "ai_begin");
    link_to(f, true); CHECK_INT(f->sv.n_card, 0); CHECK(!OPEN); CHECK_INT(fake_push_n(f, "ai_begin"), n + 1); HAS("kind", "note"); HAS("rec_id", "rc-1"); CHECK_INT(pn_jn(begin(f), "rec_ms", 0), 60000); CHECK_INT(pn_jn(begin(f), "at", 0), at); CHECK_STR(f->sv.voice_path, "ai/0.opus");
    fake_run(f, 1000); CHECK(!file(f, 0)); CHECK_INT(doc_n(f), 0); put(f, "result", "\"say\":\"预算再确认\",\"head\":\"已挂到会议时间点\""); CHECK(!OPEN); CHECK_INT(f->sv.n_note, 1);      /* 那一场早停了，字由手机写回来 */
    clean(f); fake_free(f);
}

PN_TEST(files_and_index_disagree)
{
    fake_t *f = up(); fake_fs_put(f, PN_VOL_DATA, "ai/1.opus", "x", 1); fake_reboot(f); CHECK(!file(f, 1));      /* 没人认的声音 */
    link_to(f, false); say(f, 2000); back(f); fake_run(f, 1000); CHECK_INT(doc_n(f), 1); fake_reboot(f); fake_run(f, 1000); CHECK_INT(doc_n(f), 0); link_to(f, true); CHECK_INT(f->sv.n_card, 0);      /* 声音没了 */
    const char *bad[] = { "[]", "{\"v\":5}", "{\"v\":[5,null,{\"i\":9},{\"i\":-1},{\"i\":0.5}]}", "{\"v\":[{\"i\":0,\"at\":1e300,\"to\":-1e300,\"ms\":1e99,\"rev\":-5,\"kind\":\"zzz\",\"card_id\":\"../../x\",\"ck\":\"a b\"}]}", "not json" };
    for (size_t i = 0; i < PN_ARRAY_LEN(bad); i++) { doc_put(f, DOC, bad[i]); fake_fs_put(f, PN_VOL_DATA, "ai/0.opus", "opus", 4); fake_reboot(f); link_to(f, true); fake_run(f, 2000); if (resume(f, 0)) { CHECK(pn_id_ok(resume(f, 0)->id)); answer(f, true); CHECK(!cJSON_GetObjectItem(begin(f), "card_id")); back(f); } f->sv.n_card = 0; }
    clean(f); fake_free(f);
}

PN_TEST(lane_is_busy)
{
    fake_t *f = up(); link_to(f, false); say_off(f, 2000); back(f); link_to(f, true); fake_run(f, 2000); f->lane[PN_LANE_DATA].again = 2; answer(f, false); CHECK(file(f, 0)); CHECK_INT(f->sv.n_settling, 1); fake_run(f, 3100); CHECK(!file(f, 0)); clean(f);      /* 没排上就过一秒再来 */
    link_to(f, false); say_off(f, 2000); back(f); link_to(f, true); fake_run(f, 2000); f->lane[PN_LANE_DATA].hold = true; answer(f, false); fake_run(f, 5000); CHECK(file(f, 0)); CHECK_INT(f->sv.n_settling, 1);
    link_to(f, false); say_off(f, 2000); CHECK_STR(f->sv.voice_path, "ai/1.opus"); back(f);                       /* 还没删掉的那一格不能拿来用 */
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 2000); CHECK(!file(f, 0)); CHECK(file(f, 1)); clean(f);
    fake_fs_fail(f, PN_VOL_DATA, FK_UNLINK, 0, 1, PN_E_IO, false); link_to(f, true); answer(f, false); fake_run(f, 1000); CHECK(file(f, 1)); CHECK_INT(doc_n(f), 0); clean(f); fake_reboot(f); CHECK(!file(f, 1)); fake_free(f);      /* 删不掉：开机再删 */
}

static void wiped(fake_t *f)
{
    f->sv.wiping = true; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f);
}

PN_TEST(wipe_leaves_nothing)
{
    fake_t *f = up(); link_to(f, false); say_off(f, 2000); say_off(f, 2000); back(f); link_to(f, true); say(f, 2000); put(f, "result", MEMO); int recs = f->sv.n_rec, res = f->sv.n_result;
    wiped(f); CHECK(!OPEN); CHECK_INT(f->sv.n_rec, recs); CHECK_INT(f->sv.n_result, res); fake_run(f, 100); CHECK(!file(f, 0) && !file(f, 1)); clean(f);      /* 能撤销的那条也不许这时补进「记录」 */
    CHECK_STR(V->say, ""); RPC_ERR(f, "ai_put", put_of(req(f), "result", "\"head\":\"晚到\""), "not_found"); down(f); CHECK(!f->sv.voice[PN_MIC_ASK].on); CHECK(!pn_ai_busy(f->c)); int writes = f->fs_ops[FK_RENAME]; fake_run(f, 70000); CHECK_INT(f->fs_ops[FK_RENAME], writes); fake_free(f);

    f = up(); link_to(f, false); f->sv.voice_async = true; say(f, 2000); wiped(f); CHECK_INT(f->sv.n_settling, 1); fake_fs_put(f, PN_VOL_DATA, "ai/0.opus", "opus", 4); fake_voice_done(f, PN_E_CANCELLED); fake_run(f, 100); CHECK(!file(f, 0)); clean(f); fake_free(f);      /* 存到一半：等它放手再删 */
    f = up(); link_to(f, false); say_off(f, 2000); back(f); link_to(f, true); f->sv.voice_async = true; answer(f, true); wiped(f); CHECK_INT(f->sv.n_settling, 1); fake_voice_done(f, 0); fake_run(f, 100); CHECK(!file(f, 0)); clean(f); fake_free(f);      /* 补发到一半 */
    f = up(); down(f); arm(f); wiped(f); CHECK(!f->sv.voice[PN_MIC_ASK].on); let_go(f, 2000); CHECK(!OPEN); clean(f); fake_free(f);
}

PN_TEST(power_off)
{
    fake_t *f = up(); down(f); arm(f); pn_bus(f->c, PN_BUS_POWER_OFF, 0, NULL); fake_settle(f); CHECK(!f->sv.voice[PN_MIC_ASK].on); clean(f); let_go(f, 2000); down(f); CHECK(!f->sv.voice[PN_MIC_ASK].on); fake_free(f);
    f = up(); say(f, 2000); put(f, "result", MEMO); pn_bus(f->c, PN_BUS_POWER_OFF, 0, NULL); fake_settle(f); CHECK_INT(f->sv.n_rec, 1); fake_free(f);      /* 还没来得及撤：留着 */
    f = up(); link_to(f, false); f->sv.voice_async = true; say(f, 2000); pn_bus(f->c, PN_BUS_POWER_OFF, 0, NULL); fake_settle(f); CHECK_INT(f->sv.n_settling, 1); f->sv.linked = true; fake_voice_done(f, 0); CHECK_INT(f->sv.n_settling, 0); CHECK_INT(f->sv.n_card, 0); fake_free(f);
}

PN_TEST(a_hundred_times)
{
    fake_t *f = up();
    for (int i = 0; i < 100; i++) {
        fake_push_clear(f); f->sv.n_act = f->sv.n_rec = f->sv.n_result = f->sv.n_trace = 0;
        if (i % 7 == 3) pn_sheet_set(f->c, PN_SHEET_MAX); else pn_sheet_set(f->c, PN_SHEET_MIN);
        say(f, i % 5 == 0 ? 900 : 1500);
        if (i % 5) put(f, i % 3 ? "result" : "fail", i % 2 ? MEMO : "\"say\":\"x\",\"head\":\"y\"");
        if (i % 4 == 1) fake_in(f, PN_IN_UNDO, 0, 0, NULL);
        if (i % 2) back(f); else fake_run(f, 30000);
        if (pn_ov(f->c)) back(f);
        clean(f);
    }
    CHECK(fake_settle(f) - f->now > 20000);                 /* 没有还在空转的表 */
    fake_free(f);
}

/* 补发的那句：「还在办」不算办好；要他确认的，后来在手机上按了、放着过期了，「已处理」里都要跟着改 */
#define LAST f->sv.result[f->sv.n_result - 1]
static void resumed(fake_t *f) { link_to(f, false); say_off(f, 2000); back(f); link_to(f, true); answer(f, true); }

PN_TEST(resume_is_not_done_yet)
{
    fake_t *f = up(); resumed(f); put(f, "result", "\"keep\":true,\"head\":\"还在办，好了告诉你\""); CHECK_STR(LAST.text, "还在办，好了告诉你"); CHECK(!LAST.counted); CHECK_STR(V->head, "还在办，好了告诉你");
    put(f, "result", TODO_ADDED); CHECK_STR(LAST.text, "已加待办"); CHECK(LAST.counted); CHECK_STR(V->head, "已加待办"); back(f); clean(f);
    fake_free(f);
}

PN_TEST(resume_answered_on_the_phone)
{
#define PRESSED "\"kicker\":\"打车\",\"head\":\"快车 · 约 ¥38\",\"body\":\"按了「确认叫车」。有司机接单会告诉你。\""
#define PASSED  "\"kicker\":\"打车\",\"head\":\"快车 · 约 ¥38\",\"body\":\"没确认，没有办。\""
    /* 卡还开着，他在手机上按了 */
    fake_t *f = up(); resumed(f); put(f, "need_confirm", ASK_RIDE); CHECK_STR(LAST.text, "在等你确认"); fake_run(f, 3000); int d = f->sv.fx[PN_HAP_DONE];
    put(f, "result", PRESSED); CHECK_STR(LAST.text, "按了「确认叫车」。有司机接单会告诉你。"); CHECK(!LAST.counted); card_is(f, "打车", "快车 · 约 ¥38", "按了「确认叫车」。有司机接单会告诉你。"); btns_are(f, "好", "", ""); CHECK_INT(f->sv.fx[PN_HAP_DONE], d);
    int n = f->sv.n_result; fake_run(f, 6100); CHECK(!OPEN); CHECK_INT(f->sv.n_result, n); clean(f);                         /* 收起来时不许再写成「没确认，没办」 */
    put(f, "result", PRESSED); CHECK_INT(f->sv.n_result, n);                                                                /* 又来一遍：不理 */
    /* 卡已经关了，过一会儿才在手机上按 */
    resumed(f); put(f, "need_confirm", ASK_RIDE); back(f); CHECK_STR(LAST.text, "没确认，没办"); put(f, "result", PRESSED); CHECK_STR(LAST.text, "按了「确认叫车」。有司机接单会告诉你。"); CHECK(!LAST.counted); CHECK(!OPEN);
    /* 一直没人按，过期了 */
    resumed(f); put(f, "need_confirm", ASK_RIDE); put(f, "result", PASSED); CHECK_STR(LAST.text, "没确认，没有办。"); CHECK(!LAST.counted); CHECK_STR(V->body, "没确认，没有办。"); back(f); clean(f);
    /* 在背夹上按过了：手机没对上号，过期了又来说「没有办」，别信 */
    resumed(f); put(f, "need_confirm", "\"head\":\"参加产品评审？\",\"btns\":[{\"label\":\"确认参加\",\"run\":\"ding_accept\",\"arg\":\"ev-1\"},{\"label\":\"先不回复\"}]"); fake_run(f, 1100); fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(LAST.text, "按了「确认参加」"); n = f->sv.n_result;
    put(f, "result", PASSED); CHECK_INT(f->sv.n_result, n); CHECK_STR(V->body, "正在请手机办…"); back(f); put(f, "result", PASSED); CHECK_INT(f->sv.n_result, n);
    fake_free(f);
#undef PRESSED
#undef PASSED
}

/* 补发的那句叫了车：叫没叫成由叫车写回「现在办吗」那张卡，叫到了才算办了一件 */
PN_TEST(resume_orders_a_car)
{
    fake_t *f = up(); resumed(f); char ck[PN_S_ID]; ride(f, "estimate", "\"price_text\":\"约 ¥38\""); put(f, "need_confirm", ASK_RIDE); PN_COPY(ck, LAST.id); fake_run(f, 1100); fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 300);
    CHECK_STR(LAST.text, "按了「确认叫车」"); CHECK(!LAST.counted); REQUIRE(act_last(f, PNE_RUN_RIDE_ORDER)); act_put(f, act_last(f, PNE_RUN_RIDE_ORDER), PNE_ACT_ST_SUBMITTED, true, "");
    CHECK_STR(LAST.id, ck); CHECK_STR(LAST.text, "已叫车"); CHECK(LAST.counted);
    fake_free(f);
}

/* 按了确认，可手机正好断开、没发出去：不许写成「按了」，还是在等他按 */
PN_TEST(resume_yes_that_never_left)
{
#define JOIN "\"head\":\"参加产品评审？\",\"btns\":[{\"label\":\"确认参加\",\"run\":\"ding_accept\",\"arg\":\"ev-1\"},{\"label\":\"先不回复\"}]"
    fake_t *f = up(); resumed(f); put(f, "need_confirm", JOIN); fake_run(f, 1100); f->sv.linked = false; fake_gesture(f, PN_G_LEFT, 0);
    CHECK_STR(V->body, "手机没连上，连上以后再按一次。"); CHECK(V->btns[0].on); CHECK_STR(LAST.text, "在等你确认"); CHECK_INT(act_n(f, PNE_RUN_DING_ACCEPT), 0);
    f->sv.linked = true; fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_DING_ACCEPT), 1); CHECK_STR(LAST.text, "按了「确认参加」"); CHECK(!LAST.counted); back(f); CHECK_STR(LAST.text, "按了「确认参加」");
    resumed(f); put(f, "need_confirm", JOIN); fake_run(f, 1100); int n = f->sv.n_act; f->sv.n_act = 32; fake_gesture(f, PN_G_LEFT, 0); f->sv.n_act = n; CHECK_STR(V->body, "没发出去，再按一次。"); back(f); CHECK_STR(LAST.text, "没确认，没办"); clean(f);
    fake_free(f);
#undef JOIN
}

PN_MAIN()
