/*
 * test_phone.c —— 和别人真的模块合在一起走：真的按键、导航、主页、推送卡、请手机办事、录音、上行语音、连接、配对，对面一台说真协议的假手机。
 * 只看接不接得上：按一下，手机收到什么、屏上变成什么。各种边角在另外四个文件里，那边别的模块是假的。
 */
#include "fake_phone.h"

#define AT(h, m) (1795622400LL + (h) * 3600LL + (m) * 60LL)       /* 2026-11-26（周四）当地几点几分，Unix 秒。测试从 14:05 开始 */
#define HOME(f)  (&fake_m(f)->home)
#define AI(f)    (&fake_m(f)->ai)
#define RIDE(f)  (&fake_m(f)->ride)
#define PRICE(f) (&fake_m(f)->price)
#define OV(f)    pn_ov((f)->c)

/* 绑好、回到主页、屏亮着 */
static fake_t *on(phone_t **p)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); fake_caps_all(f); fake_run(f, 3500);       /* 开机画面放完 */
    *p = phone_new(f, 0, PN_LINE_BLE); CHECK(phone_ready(*p)); fake_in(f, PN_IN_HOME, 0, 0, NULL); phone_run(f, 2000); phone_push_clear(*p); phone_bulk_clear(*p);
    return f;
}
static void off(fake_t *f) { CHECK_INT(f->n_err, 0); phone_free(f); fake_free(f); }
static void key(fake_t *f, pn_key_t k) { fake_press(f, k, 80); phone_run(f, 300); }
static void talk(fake_t *f, int64_t ms) { fake_key(f, PN_KEY_AI, true); phone_run(f, ms); fake_key(f, PN_KEY_AI, false); phone_run(f, 500); }
static const cJSON *begin(const phone_t *p) { return phone_push(p, "ai_begin", -1); }
/* 手机收到的这一句：连续、一包不差，返回多少毫秒。缺了、乱了、内容不对返回 -1 */
static int heard(const phone_t *p)
{
    int n = 0, stream = (int)pn_jn(begin(p), "stream", -1);
    for (int i = 0; i < p->n_bulk; i++) {
        const phone_bulk_t *b = &p->bulk[i]; uint8_t want[256];
        if (b->magic != PN_MAGIC_VOICE || b->id != stream) continue;
        size_t k = fake_pkt((uint32_t)n, PN_MIC_ASK, want);
        if (b->at != (uint32_t)n || b->n != k || memcmp(b->d, want, k)) return -1;
        n++;
    }
    return n * PN_LIM_OPUS_FRAME_MS;
}
static const cJSON *mark(const phone_t *p) { return cJSON_GetObjectItem(phone_push(p, "rec_mark", -1), "mark"); }
static void ai_put(phone_t *p, const char *phase, const char *more)
{
    char b[1200]; snprintf(b, sizeof b, "{\"req_id\":\"%s\",\"phase\":\"%s\",%s}", pn_js(begin(p), "req_id", ""), phase, more); PHONE_OK(p, "ai_put", b); phone_run(p->f, 200);
}
static void card_put(phone_t *p, const char *id, const char *kind, const char *run, const char *ref)
{
    char b[900]; snprintf(b, sizeof b, "{\"card\":{\"id\":\"%s\",\"kind\":\"%s\",\"pri\":1,\"show_at\":%lld,\"expire_at\":%lld,\"rev\":1,\"pill\":\"有件事\",\"title\":\"有件事要办\",\"yes\":\"办\",\"no\":\"不用\",\"yes_run\":\"%s\",\"ref\":\"%s\"}}", id, kind, AT(14, 0), AT(20, 0), run, ref);
    PHONE_OK(p, "card_put", b); phone_run(p->f, 1500);
}
static const cJSON *asked(const phone_t *p) { return phone_push(p, "act_do", -1); }
static void act_put(phone_t *p, const char *st, const char *text)
{
    char b[500]; snprintf(b, sizeof b, "{\"act_id\":\"%s\",\"run\":\"%s\",\"st\":\"%s\",\"text\":\"%s\"}", pn_js(asked(p), "act_id", ""), pn_js(asked(p), "run", ""), st, text); PHONE_OK(p, "act_put", b); phone_run(p->f, 200);
}
static void ride_put(phone_t *p, const char *act, const char *st, const char *more)
{
    char b[900]; snprintf(b, sizeof b, "{\"ride\":{\"act_id\":\"%s\",\"st\":\"%s\",\"at\":%lld,\"product\":\"快车\",\"price_text\":\"约 ¥38\",\"dest\":\"鹿港小镇\"%s%s}}", act, st, (long long)(p->f->epoch / 1000), *more ? "," : "", more); PHONE_OK(p, "ride_put", b); phone_run(p->f, 200);
}

PN_TEST(a_question)
{
    phone_t *p; fake_t *f = on(&p);
    fake_key(f, PN_KEY_AI, true); phone_run(f, 2000); CHECK_INT(OV(f), PN_OV_AI); CHECK_INT(AI(f)->phase, PN_AI_LISTEN); CHECK(f->mic[PN_MIC_ASK].on); CHECK(AI(f)->level > 0);
    REQUIRE(begin(p)); CHECK_STR(pn_js(begin(p), "kind", ""), "ask"); CHECK_INT(pn_jn(begin(p), "at", 0), f->epoch / 1000 - 2); CHECK(heard(p) >= 1800);        /* 一边说一边就在发 */
    ai_put(p, "partial", "\"say\":\"下一场会\""); CHECK_STR(AI(f)->say, "下一场会"); fake_key(f, PN_KEY_AI, false); phone_run(f, 500); CHECK_INT(AI(f)->phase, PN_AI_THINK); CHECK(!f->mic[PN_MIC_ASK].on);
    const cJSON *e = phone_push(p, "ai_end", -1); REQUIRE(e); CHECK(!pn_jb(e, "cancelled", false)); CHECK_STR(pn_js(e, "req_id", ""), pn_js(begin(p), "req_id", "x")); CHECK_INT(heard(p), pn_jn(e, "ms", 0)); CHECK(heard(p) >= 2200);
    ai_put(p, "result", "\"say\":\"下一场会几点\",\"kicker\":\"日程\",\"head\":\"14:30 产品评审\",\"body\":\"在钉钉，李娜发起\""); CHECK_INT(AI(f)->phase, PN_AI_RESULT); CHECK_STR(AI(f)->head, "14:30 产品评审"); CHECK_INT(phone_push_n(p, "ai_begin"), 1);
    key(f, PN_KEY_LEFT); CHECK_INT(OV(f), PN_OV_NONE); CHECK(!pn_ai_busy(f->c));
    /* 说到一半松得太早、按了一下就放：手机那边要么没听说，要么听说不算了 */
    talk(f, 900); CHECK_INT(AI(f)->phase, PN_AI_SHORT); CHECK(pn_jb(phone_push(p, "ai_end", -1), "cancelled", false)); key(f, PN_KEY_RIGHT); int n = phone_push_n(p, "ai_begin"); talk(f, 300); CHECK_INT(phone_push_n(p, "ai_begin"), n); CHECK_INT(OV(f), PN_OV_NONE);
    off(f);
}

/* 没连手机时说一句，断了电，再连上：问过才发，手机收到的声音一包不差，时间是当时的 */
PN_TEST(said_while_away)
{
    phone_t *p; fake_t *f = on(&p); phone_away(p); phone_run(f, 1000);
    int64_t at = f->epoch / 1000; talk(f, 3000); CHECK_INT(AI(f)->phase, PN_AI_OFFLINE); CHECK_STR(AI(f)->head, "连不上手机"); CHECK(fake_fs_has(f, PN_VOL_DATA, "ai/0.opus")); phone_run(f, 3000);
    fake_power_cut(f, FAKE_CUT_TORN); fake_caps_all(f); fake_run(f, 3500); fake_in(f, PN_IN_HOME, 0, 0, NULL); CHECK_INT(phone_push_n(p, "ai_begin"), 0); REQUIRE(phone_ready(p)); phone_run(f, 3000);
    CHECK_STR(HOME(f)->pill, "刚才那句，现在办吗"); CHECK_STR(HOME(f)->yes.label, "现在办"); CHECK_INT(phone_push_n(p, "ai_begin"), 0);
    key(f, PN_KEY_LEFT); phone_run(f, 500); REQUIRE(begin(p)); CHECK_INT(pn_jn(begin(p), "at", 0), at); CHECK_INT(heard(p), pn_jn(phone_push(p, "ai_end", -1), "ms", 0)); CHECK(heard(p) >= 3000); CHECK(!fake_fs_has(f, PN_VOL_DATA, "ai/0.opus")); CHECK_INT(AI(f)->phase, PN_AI_THINK);
    ai_put(p, "result", "\"say\":\"明天三点交报告\",\"kicker\":\"待办\",\"head\":\"已加待办\",\"undo\":true"); CHECK_STR(AI(f)->head, "已加待办"); CHECK(AI(f)->can_undo); key(f, PN_KEY_LEFT); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(pn_card_count(f->c), 0);
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); REQUIRE(fake_m(f)->inbox.n == 1); CHECK_STR(fake_m(f)->inbox.rows[0].sub, "已加待办");
    off(f);
}

/* 说到一半断开又连上：换个编号从头发，手机那边是完整的一句 */
PN_TEST(dropped_while_talking)
{
    phone_t *p; fake_t *f = on(&p); char one[PN_S_ID];
    fake_key(f, PN_KEY_AI, true); phone_run(f, 1500); PN_COPY(one, pn_js(begin(p), "req_id", "")); phone_ble_away(p); phone_run(f, 500); CHECK_INT(AI(f)->phase, PN_AI_LISTEN); CHECK_STR(AI(f)->title, "没连手机 · 先记下");
    REQUIRE(phone_ready(p)); phone_run(f, 1500); CHECK_STR(AI(f)->title, "AI 在听…"); CHECK(strcmp(one, pn_js(begin(p), "req_id", "")) != 0); fake_key(f, PN_KEY_AI, false); phone_run(f, 500);
    CHECK_INT(heard(p), pn_jn(phone_push(p, "ai_end", -1), "ms", 0)); CHECK(heard(p) >= 3500); ai_put(p, "result", "\"head\":\"听全了\""); CHECK_STR(AI(f)->head, "听全了"); key(f, PN_KEY_LEFT);
    /* 断了没回来：存下，等下次 */
    fake_key(f, PN_KEY_AI, true); phone_run(f, 1500); phone_away(p); phone_run(f, 1000); fake_key(f, PN_KEY_AI, false); phone_run(f, 500); CHECK_INT(AI(f)->phase, PN_AI_OFFLINE); CHECK(fake_fs_has(f, PN_VOL_DATA, "ai/0.opus")); phone_bulk_clear(p);
    REQUIRE(phone_ready(p)); phone_run(f, 7000); key(f, PN_KEY_LEFT); phone_run(f, 500); CHECK_INT(heard(p), pn_jn(phone_push(p, "ai_end", -1), "ms", 0)); CHECK(heard(p) >= 2400);
    off(f);
}

/* 录着音说一句：录音不停，备注挂在按下那一刻 */
PN_TEST(note_in_a_meeting)
{
    phone_t *p; fake_t *f = on(&p); fake_press(f, PN_KEY_LEFT, 1300); phone_run(f, 6000); REQUIRE(pn_rec_on(f->c)); uint32_t at = pn_rec_ms(f->c); char rec[PN_S_ID]; PN_COPY(rec, pn_rec_id(f->c));
    talk(f, 2000); CHECK_STR(pn_js(begin(p), "kind", ""), "note"); CHECK_STR(pn_js(begin(p), "rec_id", ""), rec); CHECK(abs((int)pn_jn(begin(p), "rec_ms", 0) - (int)at) <= 200); CHECK(pn_rec_on(f->c)); CHECK_INT(heard(p), pn_jn(phone_push(p, "ai_end", -1), "ms", 0));
    ai_put(p, "result", "\"say\":\"这里要补预算\",\"kicker\":\"私人备注\",\"head\":\"已挂到会议时间点\",\"body\":\"这里要补预算\""); CHECK_STR(AI(f)->body, "这里要补预算"); const cJSON *m = mark(p); REQUIRE(m);
    CHECK_STR(pn_js(m, "kind", ""), "note"); CHECK_STR(pn_js(m, "text", ""), "这里要补预算"); CHECK(abs((int)pn_jn(m, "ms", 0) - (int)at) <= 200); key(f, PN_KEY_RIGHT); CHECK_INT(pn_page(f->c), PN_PG_REC); CHECK(pn_rec_on(f->c));
    /* 没连手机：时间点先挂上；连回来自己把字补上，不问 */
    phone_away(p); phone_run(f, 1000); talk(f, 2000); CHECK_STR(AI(f)->head, "已挂到会议时间点"); phone_run(f, 7000); int n = phone_push_n(p, "ai_begin"); REQUIRE(phone_ready(p)); phone_run(f, 1500); CHECK_INT(phone_push_n(p, "ai_begin"), n + 1); CHECK_STR(pn_js(begin(p), "rec_id", ""), rec);
    ai_put(p, "result", "\"say\":\"供应商下周报价\",\"head\":\"已挂到会议时间点\""); CHECK_INT(OV(f), PN_OV_NONE); CHECK_STR(pn_js(mark(p), "text", ""), "供应商下周报价"); CHECK_INT(pn_card_count(f->c), 0); CHECK(pn_rec_on(f->c));
    fake_press(f, PN_KEY_LEFT, 1300); phone_run(f, 3000); CHECK(!pn_rec_on(f->c)); off(f);
}

/* 从推送卡叫车，到上车、到下车 */
PN_TEST(ride_from_the_card)
{
    phone_t *p; fake_t *f = on(&p); card_put(p, "c-ride", "ride", "ride_estimate", "ev-1900"); CHECK_STR(HOME(f)->card_id, "c-ride");
    key(f, PN_KEY_LEFT); CHECK_INT(OV(f), PN_OV_RIDE); REQUIRE(asked(p)); CHECK_STR(pn_js(asked(p), "run", ""), "ride_estimate"); CHECK_STR(pn_js(asked(p), "ref", ""), "ev-1900"); CHECK_STR(pn_js(asked(p), "card_id", ""), "c-ride"); CHECK(!pn_jb(asked(p), "confirmed", false));
    char act[PN_S_ID]; PN_COPY(act, pn_js(asked(p), "act_id", "")); act_put(p, "running", ""); ride_put(p, act, "estimate", "\"direct\":true"); CHECK_STR(RIDE(f)->title, "快车 · 约 ¥38"); CHECK(RIDE(f)->yes.on);
    key(f, PN_KEY_LEFT); CHECK_INT(phone_push_n(p, "act_do"), 1); phone_run(f, 1000);                                                    /* 价格刚出来那一秒里的按键不算数 */
    key(f, PN_KEY_LEFT); REQUIRE(phone_push_n(p, "act_do") == 2); CHECK_STR(pn_js(asked(p), "run", ""), "ride_order"); CHECK_STR(pn_js(asked(p), "ref", ""), act); CHECK(pn_jb(asked(p), "confirmed", false)); for (int i = 0; i < 3; i++) key(f, PN_KEY_LEFT); CHECK_INT(phone_push_n(p, "act_do"), 2);
    act_put(p, "running", "正在下单"); ride_put(p, act, "match", ""); act_put(p, "success", "叫到车了"); CHECK_INT(RIDE(f)->st, PNE_RIDE_ST_MATCH); CHECK_INT(pn_card_count(f->c), 0);
    key(f, PN_KEY_RIGHT); CHECK_INT(OV(f), PN_OV_NONE); CHECK(HOME(f)->has_status); CHECK_STR(HOME(f)->status_head, "正在叫车"); CHECK_INT(phone_push_n(p, "act_do"), 2);
    /* 屏熄着，司机接单了：亮起来说 */
    phone_run(f, 60000); CHECK(pn_screen(f->c) < PN_SCR_DIM); CHECK(phone_push_n(p, "poke") > 0); ride_put(p, act, "called", "\"eta_min\":3,\"plate\":\"粤B·D2741\",\"driver\":\"李师傅\""); CHECK(pn_screen(f->c) >= PN_SCR_DIM); CHECK_INT(OV(f), PN_OV_RIDE); CHECK_INT(RIDE(f)->st, PNE_RIDE_ST_CALLED);
    /* 断线、断电都不会忘了这辆车 */
    phone_away(p); phone_run(f, 1000); CHECK(strstr(RIDE(f)->hint, "手机没连上") != NULL); phone_run(f, 2000); fake_power_cut(f, FAKE_CUT_SYNCED); fake_caps_all(f); fake_run(f, 3500); fake_in(f, PN_IN_HOME, 0, 0, NULL); CHECK(HOME(f)->has_status); CHECK(strstr(HOME(f)->status_text, "粤B·D2741") != NULL);
    REQUIRE(phone_ready(p)); phone_run(f, 2000); ride_put(p, act, "trip", "\"eta_min\":20"); ride_put(p, act, "none", ""); phone_run(f, 1000); CHECK(!HOME(f)->has_status); CHECK_INT(phone_push_n(p, "act_do"), 2);
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); REQUIRE(fake_m(f)->inbox.n == 1); CHECK_INT(pn_card_done_today(f->c), 1);
    off(f);
}

/* 说「叫个车」：手机先给出价格，要他按一下；这一下就是确认 */
PN_TEST(ride_by_voice)
{
    phone_t *p; fake_t *f = on(&p); talk(f, 1800); ride_put(p, "ac-v", "estimate", "\"direct\":true"); CHECK_INT(OV(f), PN_OV_AI);
    ai_put(p, "need_confirm", "\"say\":\"叫个车去鹿港小镇\",\"kicker\":\"叫车 · 滴滴估价\",\"head\":\"快车 · 约 ¥38\",\"keep\":true,\"btns\":[{\"label\":\"确认叫车\",\"run\":\"ride_order\",\"arg\":\"ac-v\"},{\"label\":\"先不叫\",\"run\":\"none\"}]");
    CHECK_INT(AI(f)->phase, PN_AI_RESULT); CHECK_STR(AI(f)->btns[0].label, "确认叫车"); key(f, PN_KEY_LEFT); CHECK_INT(phone_push_n(p, "act_do"), 0); phone_run(f, 1000); CHECK_INT(OV(f), PN_OV_AI);
    key(f, PN_KEY_LEFT); REQUIRE(asked(p)); CHECK_STR(pn_js(asked(p), "run", ""), "ride_order"); CHECK_STR(pn_js(asked(p), "ref", ""), "ac-v"); CHECK(pn_jb(asked(p), "confirmed", false)); CHECK_INT(OV(f), PN_OV_RIDE);
    /* 手机一直没回话：不说叫到了，也不自己再下一次 */
    p->ack = false; phone_run(f, 16000); CHECK_STR(RIDE(f)->title, "下单超时了"); CHECK_INT(phone_push_n(p, "act_do"), 2); CHECK_STR(pn_js(asked(p), "run", ""), "ride_check"); off(f);
}

/* 推送卡开着时说一句：改的是这张。看完结果卡还回来；手机把卡换了新版，还回来的就是新版 */
PN_TEST(change_the_card)
{
    phone_t *p; fake_t *f = on(&p); card_put(p, "c-ride", "ride", "ride_estimate", "ev-1900"); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-ride"); phone_run(f, 1200); CHECK_INT(OV(f), PN_OV_CARD);
    talk(f, 1500); CHECK_STR(pn_js(begin(p), "kind", ""), "edit"); CHECK_STR(pn_js(begin(p), "card_id", ""), "c-ride"); CHECK_STR(pn_js(begin(p), "page", ""), "CARD");
    PHONE_OK(p, "card_put", "{\"card\":{\"id\":\"c-ride\",\"kind\":\"ride\",\"pri\":1,\"show_at\":1795672800,\"expire_at\":1795694400,\"rev\":2,\"pill\":\"有件事\",\"title\":\"换成专车了\",\"yes\":\"办\",\"no\":\"不用\",\"yes_run\":\"ride_estimate\",\"ref\":\"ev-1900\"}}");
    ai_put(p, "result", "\"say\":\"换成专车\",\"head\":\"换成专车了\""); CHECK_INT(OV(f), PN_OV_AI); key(f, PN_KEY_LEFT); CHECK_INT(OV(f), PN_OV_CARD); CHECK_STR(fake_m(f)->card.id, "c-ride"); CHECK_STR(fake_m(f)->card.title, "换成专车了"); CHECK_INT(phone_push_n(p, "act_do"), 0);
    /* 说话的时候卡被手机收走了：看完就回主页 */
    talk(f, 1500); PHONE_OK(p, "card_del", "{\"id\":\"c-ride\"}"); ai_put(p, "result", "\"say\":\"不去了\",\"head\":\"好，不叫了\""); key(f, PN_KEY_LEFT); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    off(f);
}

/* 正说着、正看结果的时候来了一张卡：等他办完再出来 */
PN_TEST(card_waits_until_done)
{
    phone_t *p; fake_t *f = on(&p); fake_key(f, PN_KEY_AI, true); phone_run(f, 1000); card_put(p, "c-x", "info", "none", ""); CHECK_INT(OV(f), PN_OV_AI); CHECK_INT(AI(f)->phase, PN_AI_LISTEN); fake_key(f, PN_KEY_AI, false); phone_run(f, 500);
    ai_put(p, "result", "\"head\":\"14:30 产品评审\""); phone_run(f, 2000); CHECK_INT(OV(f), PN_OV_AI); CHECK_STR(AI(f)->head, "14:30 产品评审"); key(f, PN_KEY_LEFT); phone_run(f, 2000); CHECK_INT(OV(f), PN_OV_NONE); CHECK_STR(HOME(f)->card_id, "c-x"); CHECK_INT(phone_push_n(p, "card_ack"), 0);
    off(f);
}

/* 屏熄着按住就说：亮起来听，看完自己收，屏照常熄 */
PN_TEST(from_the_dark)
{
    phone_t *p; fake_t *f = on(&p); phone_run(f, 60000); CHECK(pn_screen(f->c) < PN_SCR_DIM); CHECK(!f->mic[PN_MIC_ASK].on);
    fake_key(f, PN_KEY_AI, true); phone_run(f, 300); CHECK(f->mic[PN_MIC_ASK].on); phone_run(f, 1700); CHECK(pn_screen(f->c) >= PN_SCR_DIM); CHECK_INT(OV(f), PN_OV_AI); CHECK(!cJSON_GetObjectItem(begin(p), "page")); fake_key(f, PN_KEY_AI, false); phone_run(f, 500); CHECK_INT(heard(p), pn_jn(phone_push(p, "ai_end", -1), "ms", 0));
    ai_put(p, "result", "\"head\":\"明天 12 到 19 度\""); phone_run(f, 5000); CHECK_INT(OV(f), PN_OV_AI); CHECK_INT(pn_screen(f->c), PN_SCR_ON); phone_run(f, 1500); CHECK_INT(OV(f), PN_OV_NONE); phone_run(f, 60000); CHECK(pn_screen(f->c) < PN_SCR_DIM); CHECK(!pn_ai_busy(f->c));
    /* 熄着屏碰一下：只是点亮，不算说话 */
    int n = phone_push_n(p, "ai_begin"); fake_press(f, PN_KEY_AI, 200); phone_run(f, 300); CHECK(pn_screen(f->c) >= PN_SCR_DIM); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(phone_push_n(p, "ai_begin"), n); CHECK(!f->mic[PN_MIC_ASK].on);
    off(f);
}

/* 展开的对话里说：不盖弹层，字出在对话里，答案由手机写进来 */
PN_TEST(in_the_chat)
{
    phone_t *p; fake_t *f = on(&p); fake_in(f, PN_IN_SHEET, PN_SHEET_MAX, 0, NULL); phone_run(f, 300); CHECK_INT(pn_sheet(f->c), PN_SHEET_MAX); int had = HOME(f)->n_talk;
    fake_key(f, PN_KEY_AI, true); phone_run(f, 1500); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(HOME(f)->voice, 1); ai_put(p, "partial", "\"say\":\"明天天气\""); CHECK_STR(HOME(f)->heard, "明天天气"); fake_key(f, PN_KEY_AI, false); phone_run(f, 500); CHECK_INT(HOME(f)->voice, 2);
    PHONE_OK(p, "talk_put", "{\"items\":[{\"id\":\"t-1\",\"at\":1795673110,\"who\":\"me\",\"text\":\"明天天气怎么样\"},{\"id\":\"t-2\",\"at\":1795673112,\"who\":\"ai\",\"text\":\"明天 12 到 19 度\"}]}"); ai_put(p, "result", "\"say\":\"明天天气怎么样\",\"head\":\"明天 12 到 19 度\"");
    CHECK_INT(HOME(f)->voice, 0); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(HOME(f)->n_talk, had + 2); CHECK_STR(HOME(f)->talk[HOME(f)->n_talk - 1].text, "明天 12 到 19 度"); CHECK_INT(pn_sheet(f->c), PN_SHEET_MAX);
    off(f);
}

/* 记了一条，又反悔：手机撤了才算撤。没反悔的那条进「记录」 */
PN_TEST(note_to_self_and_undo)
{
    phone_t *p; fake_t *f = on(&p); const char *memo = "\"say\":\"帮我记一下下周带样机\",\"kicker\":\"记好了\",\"head\":\"下周带样机\",\"body\":\"下周带样机\",\"undo\":true,\"record\":\"memo\"";
    talk(f, 2000); ai_put(p, "result", memo); CHECK(AI(f)->can_undo); fake_in(f, PN_IN_UNDO, 0, 0, NULL); phone_run(f, 200); REQUIRE(phone_push(p, "ai_undo", -1)); CHECK_STR(pn_js(phone_push(p, "ai_undo", -1), "req_id", ""), pn_js(begin(p), "req_id", "x"));
    ai_put(p, "result", "\"head\":\"撤掉了\""); CHECK_STR(AI(f)->head, "撤掉了"); CHECK(!AI(f)->can_undo); key(f, PN_KEY_LEFT); CHECK(!pn_lib_last(f->c, PNE_REC_KIND_MEMO));
    talk(f, 2000); ai_put(p, "result", memo); phone_run(f, 11000); CHECK_INT(OV(f), PN_OV_NONE); const pn_m_rec_t *r = pn_lib_last(f->c, PNE_REC_KIND_MEMO); REQUIRE(r); CHECK_STR(r->title, "下周带样机");
    off(f);
}

/* 说「亮出名片」：看一眼就自己亮出来。说到一半两颗正面键一起按（要关机）：这句不算 */
PN_TEST(badge_by_voice_and_both_keys)
{
    phone_t *p; fake_t *f = on(&p); PHONE_OK(p, "badge_set", "{\"badge\":{\"rev\":1,\"ready\":true,\"name\":\"林先生\",\"url\":\"https://pisen.cc/c/7kq2m9\",\"nfc\":true}}");
    talk(f, 1500); ai_put(p, "result", "\"say\":\"亮出我的名片\",\"kicker\":\"名片\",\"head\":\"名片亮出来了\",\"auto\":{\"type\":\"badge\"}"); CHECK_INT(OV(f), PN_OV_AI); CHECK_STR(f->nfc, ""); phone_run(f, 1700); CHECK_INT(pn_page(f->c), PN_PG_BADGE); CHECK_INT(OV(f), PN_OV_NONE); CHECK_STR(f->nfc, "https://pisen.cc/c/7kq2m9"); CHECK(!pn_ai_busy(f->c));
    key(f, PN_KEY_RIGHT); CHECK_INT(pn_page(f->c), PN_PG_HOME); fake_key(f, PN_KEY_AI, true); phone_run(f, 1000); CHECK_INT(OV(f), PN_OV_AI); fake_key(f, PN_KEY_LEFT, true); fake_key(f, PN_KEY_RIGHT, true); phone_run(f, 500); CHECK_INT(OV(f), PN_OV_NONE); CHECK(pn_jb(phone_push(p, "ai_end", -1), "cancelled", false)); CHECK(!f->mic[PN_MIC_ASK].on); CHECK(!pn_ai_busy(f->c));
    fake_key(f, PN_KEY_LEFT, false); fake_key(f, PN_KEY_RIGHT, false); phone_run(f, 300); fake_key(f, PN_KEY_AI, false); phone_run(f, 500); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(phone_push_n(p, "ai_begin"), 2);
    off(f);
}

/* 断着线说了两句：连上以后一张一张问，各办各的 */
PN_TEST(two_said_while_away)
{
    phone_t *p; fake_t *f = on(&p); phone_away(p); phone_run(f, 1000); talk(f, 1500); int64_t first = f->epoch; phone_run(f, 7000); talk(f, 4000); phone_run(f, 7000); CHECK(fake_fs_has(f, PN_VOL_DATA, "ai/0.opus")); CHECK(fake_fs_has(f, PN_VOL_DATA, "ai/1.opus"));
    REQUIRE(phone_ready(p)); phone_run(f, 3000); CHECK_INT(pn_card_count(f->c), 2); key(f, PN_KEY_LEFT); phone_run(f, 500); int one = heard(p); CHECK(one > 0); CHECK_INT(one, pn_jn(phone_push(p, "ai_end", -1), "ms", 0)); bool early = pn_jn(begin(p), "at", 0) * 1000 < (double)first; CHECK(early ? one < 2000 : one >= 4000);
    ai_put(p, "result", "\"head\":\"第一件\""); key(f, PN_KEY_LEFT); phone_run(f, 2500); CHECK_INT(pn_card_count(f->c), 1); CHECK_STR(HOME(f)->pill, "刚才那句，现在办吗"); phone_run(f, 1500); key(f, PN_KEY_LEFT); phone_run(f, 500); int two = heard(p); CHECK(two > 0 && two != one); CHECK_INT(two, pn_jn(phone_push(p, "ai_end", -1), "ms", 0)); ai_put(p, "result", "\"head\":\"第二件\"");
    key(f, PN_KEY_LEFT); CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(phone_push_n(p, "ai_begin"), 2); CHECK(!fake_fs_has(f, PN_VOL_DATA, "ai/0.opus")); CHECK(!fake_fs_has(f, PN_VOL_DATA, "ai/1.opus"));
    off(f);
}

PN_TEST(price_from_the_card)
{
    phone_t *p; fake_t *f = on(&p); card_put(p, "c-price", "price", "price_query", "ev-sh"); key(f, PN_KEY_LEFT); CHECK_INT(OV(f), PN_OV_PRICE); REQUIRE(asked(p)); CHECK_STR(pn_js(asked(p), "run", ""), "price_query"); CHECK_STR(pn_js(asked(p), "ref", ""), "ev-sh");
    char act[PN_S_ID], b[900]; PN_COPY(act, pn_js(asked(p), "act_id", "")); act_put(p, "running", "");
    PN_FMT(b, "{\"price\":{\"act_id\":\"%s\",\"event_id\":\"ev-sh\",\"st\":\"ready\",\"title\":\"周五去上海\",\"at\":%lld,\"items\":[{\"id\":\"f1\",\"carrier\":\"东航\",\"no\":\"MU5331\",\"dep\":1795737000,\"arr\":1795744500,\"price_text\":\"¥620\",\"platform\":\"飞猪\",\"rec\":true,\"direct\":true}]}}", act, (long long)(f->epoch / 1000));
    PHONE_OK(p, "price_put", b); phone_run(f, 1200); CHECK_INT(PRICE(f)->n, 1); CHECK_STR(PRICE(f)->rows[0].head, "东航 MU5331"); key(f, PN_KEY_LEFT);
    CHECK_STR(pn_js(asked(p), "run", ""), "price_pick"); CHECK_STR(pn_js(asked(p), "ref", ""), act); CHECK_STR(pn_js(asked(p), "arg", ""), "f1"); CHECK(pn_jb(asked(p), "confirmed", false));
    act_put(p, "handed_off", "已在飞猪打开"); CHECK(PRICE(f)->handed); CHECK_STR(PRICE(f)->body, "在手机上打开了飞猪，价格以那里为准。还没下单。"); phone_run(f, 1000); key(f, PN_KEY_LEFT); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(pn_card_done_today(f->c), 1);
    off(f);
}

PN_TEST(badge_and_sign)
{
    phone_t *p; fake_t *f = on(&p); PHONE_OK(p, "badge_set", "{\"badge\":{\"rev\":1,\"ready\":true,\"name\":\"林先生\",\"org\":\"PISEN 品胜\",\"title\":\"产品经理\",\"url\":\"https://pisen.cc/c/7kq2m9\",\"nfc\":true}}"); CHECK_STR(f->nfc, "");
    key(f, PN_KEY_RIGHT); CHECK_INT(pn_page(f->c), PN_PG_BADGE); CHECK_STR(f->nfc, "https://pisen.cc/c/7kq2m9"); CHECK(pn_jb(phone_push(p, "badge_show", -1), "on", false)); pn_ev_t e = { .type = PN_EV_NFC_FIELD }; e.u.n = 1; fake_ev(f, e); phone_run(f, 200); CHECK(pn_jb(phone_push(p, "badge_show", -1), "tapped", false));
    PHONE_OK(p, "badge_evt", "{\"peer\":{\"id\":\"p1\",\"name\":\"王敏\",\"org\":\"阿里\",\"at\":1795673100}}"); CHECK_STR(fake_m(f)->badge.strip_head, "王敏 回递了名片");
    key(f, PN_KEY_LEFT); CHECK_INT(pn_page(f->c), PN_PG_SHOWCARD); CHECK_STR(fake_m(f)->showcard.big, "林先生"); CHECK(fake_m(f)->nav.touch_lock);       /* 给对方看的时候，对方摸屏没用 */
    int n = phone_push_n(p, "ai_begin"); talk(f, 1500); CHECK_INT(phone_push_n(p, "ai_begin"), n); CHECK_INT(OV(f), PN_OV_NONE); key(f, PN_KEY_RIGHT); CHECK_INT(pn_page(f->c), PN_PG_BADGE); key(f, PN_KEY_RIGHT); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_STR(f->nfc, ""); CHECK(!pn_jb(phone_push(p, "badge_show", -1), "on", true));
    /* 录音告知牌：停了自己收 */
    fake_press(f, PN_KEY_LEFT, 1300); phone_run(f, 3000); REQUIRE(pn_rec_on(f->c)); fake_in(f, PN_IN_SHOWCARD, PN_SHOW_REC, 0, NULL); CHECK_INT(pn_page(f->c), PN_PG_SHOWCARD); CHECK_STR(fake_m(f)->showcard.sub, "正在录音 · Recording"); PHONE_OK(p, "rec_ctl", "{\"do\":\"stop\"}"); phone_run(f, 500); CHECK(!pn_rec_on(f->c)); CHECK(pn_page(f->c) != PN_PG_SHOWCARD);
    off(f);
}

/* 手机上解绑：没办的、存着的、标签里的，都不剩 */
PN_TEST(unbound_by_the_phone)
{
    phone_t *p; fake_t *f = on(&p); PHONE_OK(p, "badge_set", "{\"badge\":{\"rev\":1,\"ready\":true,\"name\":\"林先生\",\"url\":\"https://pisen.cc/c/7kq2m9\",\"nfc\":true,\"nfc_keep\":true}}"); CHECK_STR(f->nfc, "https://pisen.cc/c/7kq2m9");
    phone_away(p); phone_run(f, 1000); talk(f, 2000); phone_run(f, 1000); CHECK(fake_fs_has(f, PN_VOL_DATA, "ai/0.opus")); REQUIRE(phone_ready(p)); phone_run(f, 1000); ride_put(p, "ac-9", "called", "\"plate\":\"粤B·D2741\""); phone_run(f, 2000); CHECK(fake_fs_has(f, PN_VOL_DATA, "st/ride.json"));
    CHECK_STR(phone_unbind(p), "OK"); phone_run(f, 10000); CHECK(!pn_bound(f->c)); CHECK_STR(f->nfc, ""); CHECK(!fake_fs_has(f, PN_VOL_DATA, "ai/0.opus")); CHECK(!fake_fs_has(f, PN_VOL_DATA, "st/ride.json")); CHECK(!pn_ride(f->c)); CHECK(!pn_badge_ready(f->c)); CHECK(!pn_ai_busy(f->c)); CHECK_INT(pn_card_count(f->c), 0);
    int n = phone_push_n(p, "ai_begin"); talk(f, 1500); CHECK_INT(phone_push_n(p, "ai_begin"), n);                                        /* 没有主人不听 */
    REQUIRE(phone_ready(p)); fake_in(f, PN_IN_HOME, 0, 0, NULL); phone_run(f, 3000); CHECK_INT(pn_card_count(f->c), 0); CHECK(!HOME(f)->has_status); talk(f, 1500); CHECK_INT(heard(p), pn_jn(phone_push(p, "ai_end", -1), "ms", 0)); off(f);
}
PN_MAIN()
