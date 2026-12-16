/* 和真的推送卡模块（home/）一起跑：提醒卡出来以后按「完成」「晚点再说」，入会卡按下去到有结果，背夹自己的提醒和手机的入会卡只留一张 */
#include "agenda_t.h"

#define BOX(f)  (&fake_m(f)->inbox)
#define CARDV(f) (&fake_m(f)->card)
#define JOIN_CARD "\"due_at\":1795674600,\"pill\":\"5 分钟后开会，加入吗\",\"title\":\"产品评审 5 分钟后开始\",\"src\":\"钉钉日历\",\"yes\":\"加入会议\",\"no\":\"不加入\",\"yes_run\":\"ding_join\",\"done_text\":\"会议已在钉钉打开\",\"ref\":\"ev-0123456789abcdef\""

static void put_join(fake_t *f, unsigned rev)
{
    char q[1200]; snprintf(q, sizeof q, "{\"card\":{\"id\":\"cj-0123456789abcdef\",\"kind\":\"join\",\"pri\":0,\"show_at\":%lld,\"expire_at\":%lld,\"rev\":%u,%s}}", AT(14, 25), AT(14, 40), rev, JOIN_CARD);
    RPC_OK(f, "card_put", q);
}
/* 「消息」「已处理」里的那一行。sect 见 pn_inbox_row_t */
static const pn_inbox_row_t *box(fake_t *f, pn_page_t page, const char *id)
{
    if (pn_page(f->c) != page) fake_in(f, PN_IN_GO, page, 0, NULL);
    for (int i = 0; i < BOX(f)->n; i++) if (!strcmp(BOX(f)->rows[i].id, id)) return &BOX(f)->rows[i];
    return NULL;
}

PN_TEST(reminder_done)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"remind_at\":1795674600,\"note\":\"发给王敏\"")), "ok");
    TO(f, AT(14, 30));
    CHECK_INT(OV(f), PN_OV_CARD); CHECK_STR(CARDV(f)->id, "rm-td-1"); CHECK_STR(CARDV(f)->title, "发方案"); CHECK_STR(CARDV(f)->yes.label, "完成"); CHECK_STR(CARDV(f)->no.label, "晚点再说"); CHECK(CARDV(f)->yes.on);
    fake_run(f, 2000); CHECK(LEFT(f)); fake_settle(f);
    CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_DONE); CHECK(!card(f, "rm-td-1")); CHECK_INT(OV(f), PN_OV_NONE); CHECK_STR(PAGE(f)->undo, "已完成「发方案」");
    fake_run(f, 5100);
    CHECK_INT(N_OP(f), 2); OP_IS(f, 0, "reminded", "td-1"); OP_IS(f, 1, "done", "td-1"); CHECK_INT(fake_push_n(f, "card_ack"), 0); CHECK_INT(N_OP(f), 2);
    CHECK(box(f, PN_PG_INBOX_DONE, "rm-td-1") != NULL);
    fake_push_clear(f);
    fake_free(f);
}

/* 在提醒卡上按了完成，又反悔：待办回来了，卡不再来一遍 */
PN_TEST(reminder_done_then_undone)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"remind_at\":1795674600")), "ok"); TO(f, AT(14, 30)); fake_run(f, 2000);
    CHECK_INT(pn_card_answer(f->c, "rm-td-1", PNE_CARD_KEY_YES, PNE_VIA_KEY, NULL), PN_OK); fake_settle(f);
    fake_in(f, PN_IN_UNDO, 0, 0, NULL);
    CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_OPEN); CHECK(row(f, "td-1")->title[0] != 0);
    fake_run(f, 3600000); CHECK(!card(f, "rm-td-1")); CHECK_INT(N_OP(f), 1);
    fake_push_clear(f);
    fake_free(f);
}

PN_TEST(reminder_later)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"remind_at\":1795674600")), "ok"); TO(f, AT(14, 30)); fake_run(f, 2000);
    CHECK_INT(pn_card_answer(f->c, "rm-td-1", PNE_CARD_KEY_NO, PNE_VIA_KEY, NULL), PN_OK); fake_settle(f);
    CHECK(!card(f, "rm-td-1")); CHECK_INT(todo(f, "td-1")->snooze_until / 60, AT(15, 30) / 60); CHECK_STR(PAGE(f)->undo, "已推迟到 15:30「发方案」");
    TO(f, AT(15, 29)); CHECK(!card(f, "rm-td-1")); TO(f, AT(15, 31)); CHECK(card(f, "rm-td-1") != NULL); CHECK_INT(OV(f), PN_OV_CARD);          /* 同一个编号，又是新的一次 */
    fake_run(f, 2000); CHECK_INT(pn_card_answer(f->c, "rm-td-1", PNE_CARD_KEY_NO, PNE_VIA_KEY, NULL), PN_OK); fake_settle(f);
    TO(f, AT(16, 32)); CHECK(card(f, "rm-td-1") != NULL);
    /* 这时在「我的」里把它推迟到明早：卡跟着收掉 */
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); fake_in(f, PN_IN_TODO_SNOOZE, PN_SNOOZE_TOMORROW, 0, "td-1"); CHECK(!card(f, "rm-td-1"));
    fake_push_clear(f);
    fake_free(f);
}

/* 关着机错过的：三十分钟内的照样提醒，更久的在「消息」的「错过的」里 */
PN_TEST(missed)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "二十分钟前的", "\"remind_at\":1795676400"), td_("td-2", "两小时前的", "\"remind_at\":1795674600"))), "ok"); fake_run(f, 2000);
    f->epoch = AT(15, 20) * 1000; f->sv.linked = false; reboot(f); fake_run(f, 1000);
    CHECK(pn_card_top(f->c) != NULL); CHECK_STR(pn_card_top(f->c)->id, "rm-td-1");
    const pn_inbox_row_t *r = box(f, PN_PG_INBOX, "rm-td-2"); REQUIRE(r != NULL); CHECK_INT(r->sect, 2); CHECK_STR(r->title, "两小时前的");
    r = box(f, PN_PG_INBOX, "rm-td-1"); REQUIRE(r != NULL); CHECK_INT(r->sect, 0);
    fake_push_clear(f);
    fake_free(f);
}

PN_TEST(join_card)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, ev_("ev-0123456789abcdef", "产品评审", AT(14, 30), 60, "\"join\":true")), "ok"); put_join(f, 1);
    TO(f, AT(14, 25)); fake_run(f, 2000); CHECK_STR(pn_card_top(f->c)->id, "cj-0123456789abcdef");
    CHECK_INT(pn_card_answer(f->c, "cj-0123456789abcdef", PNE_CARD_KEY_YES, PNE_VIA_KEY, NULL), PN_OK); fake_settle(f);
    CHECK_INT(OV(f), PN_OV_JOIN); CHECK_INT(fake_push_n(f, "act_do"), 1); CHECK_STR(JOINV(f)->kicker, "入会 · 14:30 产品评审");
    char q[400]; snprintf(q, sizeof q, "{\"act_id\":\"%s\",\"run\":\"ding_join\",\"st\":\"handed_off\",\"title\":\"已在手机上打开钉钉\"}", pn_js(fake_push(f, "act_do", 0), "act_id", "")); RPC_OK(f, "act_put", q);
    CHECK_STR(JOINV(f)->title, "已在手机上打开钉钉"); CHECK_INT(pn_card_done_today(f->c), 1);
    const pn_inbox_row_t *r = box(f, PN_PG_INBOX_DONE, "cj-0123456789abcdef"); REQUIRE(r != NULL); CHECK_HAS(r->sub, "已在手机上打开钉钉");
    fake_push_clear(f);
    fake_free(f);
}

/* 卡还摆着，从日程那一行按的「入会」：卡一起了结。没办成的，卡留着给他再按 */
PN_TEST(join_from_the_row)
{
    fake_t *f = up_page();
    CHECK_STR(CAL(f, 1, ev_("ev-0123456789abcdef", "产品评审", AT(14, 30), 60, "\"join\":true")), "ok"); put_join(f, 1); TO(f, AT(14, 25)); fake_run(f, 2000);
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); fake_in(f, PN_IN_ITEM_ACT, 0, 0, "ev-0123456789abcdef"); CHECK_INT(OV(f), PN_OV_JOIN);
    fake_push_ack(f, "act_do", 0, PN_E_TIMEOUT); CHECK_STR(JOINV(f)->body, "手机没回应，去手机上看看"); CHECK(card(f, "cj-0123456789abcdef") != NULL); CHECK_INT(pn_card_done_today(f->c), 0);
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); fake_in(f, PN_IN_ITEM_ACT, 0, 0, "ev-0123456789abcdef"); CHECK_INT(fake_push_n(f, "act_do"), 2);
    char q[400]; snprintf(q, sizeof q, "{\"act_id\":\"%s\",\"run\":\"ding_join\",\"st\":\"handed_off\",\"title\":\"已在手机上打开钉钉\"}", pn_js(fake_push(f, "act_do", 1), "act_id", "")); RPC_OK(f, "act_put", q);
    CHECK(!card(f, "cj-0123456789abcdef")); CHECK_INT(pn_card_done_today(f->c), 1); CHECK_INT(fake_push_n(f, "card_ack"), 1); CHECK_STR(pn_js(fake_push(f, "card_ack", 0), "key", ""), "yes");
    fake_push_clear(f);
    fake_free(f);
}

/* 同一个会：手机的卡已经在背夹上了，断线后背夹不再自己出；背夹自己出了，手机连上再发来的那张不重复提醒 */
PN_TEST(one_meeting_one_card)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, ev_("ev-0123456789abcdef", "产品评审", AT(14, 30), 60, "\"join\":true")), "ok"); put_join(f, 1); phone(f, false);
    TO(f, AT(14, 26)); CHECK(card(f, "cj-0123456789abcdef") != NULL); CHECK(!card(f, "ck-0123456789abcdef")); CHECK_INT(pn_card_count(f->c), 1);
    fake_free(f);

    f = up();
    CHECK_STR(CAL(f, 1, ev_("ev-0123456789abcdef", "产品评审", AT(14, 30), 60, "\"join\":true")), "ok"); phone(f, false);
    TO(f, AT(14, 25)); fake_run(f, 2000); CHECK_STR(pn_card_top(f->c)->id, "ck-0123456789abcdef"); CHECK_STR(pn_card_top(f->c)->yes, "知道了");
    phone(f, true); put_join(f, 1); CHECK_INT(pn_card_count(f->c), 1); CHECK(card(f, "cj-0123456789abcdef") != NULL); CHECK(!card(f, "ck-0123456789abcdef"));
    fake_free(f);
}

/* 按了「知道了」：收掉，不去找手机办 */
PN_TEST(got_it)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, ev_("ev-0123456789abcdef", "产品评审", AT(14, 30), 60, "\"join\":true")), "ok"); phone(f, false); TO(f, AT(14, 25)); fake_run(f, 2000);
    CHECK_INT(pn_card_answer(f->c, "ck-0123456789abcdef", PNE_CARD_KEY_YES, PNE_VIA_KEY, NULL), PN_OK); fake_settle(f);
    CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(fake_push_n(f, "act_do"), 0); CHECK_INT(pn_card_done_today(f->c), 0);
    TO(f, AT(14, 39)); CHECK_INT(pn_card_count(f->c), 0);
    fake_free(f);
}

PN_MAIN()
