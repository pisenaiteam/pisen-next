/* 到点提醒：什么时候出卡、出什么卡、什么时候不出；睡过头、关过机、时钟乱跳 */
#include "agenda_t.h"
#include "pn_diag_gen.h"

static bool timer_none(fake_t *f) { return pn_next_due(f->c) == INT64_MAX; }
static void card_clear(fake_t *f) { f->sv.n_card = 0; }

/* ==================== 待办 ==================== */

PN_TEST(todo_on_time)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"due\":1795674600,\"remind_at\":1795674300,\"note\":\"发给王敏\"")), "ok");       /* 14:30 的事，14:25 提醒 */
    fake_run(f, 2000);
    CHECK_INT(NEXT_S(f), AT(14, 25));                           /* 排的就是那一下，中间不醒 */
    TO(f, AT(14, 25) - 1); CHECK(card(f, "rm-td-1") == NULL);
    TO(f, AT(14, 25));
    const pn_m_card_t *k = card(f, "rm-td-1");
    REQUIRE(k != NULL);
    CHECK_INT(k->kind, PNE_CARD_KIND_TODO); CHECK_INT(k->show_at, AT(14, 25)); CHECK_INT(k->due_at, AT(14, 30)); CHECK(k->expire_at > AT(14, 25));
    CHECK_STR(k->title, "发方案"); CHECK_STR(k->body, "发给王敏"); CHECK_HAS(k->facts, "发方案"); CHECK_STR(k->yes, "完成"); CHECK_STR(k->no, "晚点再说"); CHECK_STR(k->ref, "td-1");
    CHECK_INT(N_OP(f), 1); OP_IS(f, 0, "reminded", "td-1"); CHECK_INT(pn_jn(op_todo(f, 0), "reminded_at", 0), AT(14, 25));        /* 手机就不再弹第二遍 */
    CHECK_INT(fake_trace_n(f, PN_T_ALARM_FIRE), 1);
    CHECK_INT(f->sv.trace[f->sv.n_trace - 1].b, 2); CHECK(f->sv.trace[f->sv.n_trace - 1].a < 100);
    card_clear(f); TO(f, AT(15, 0));
    CHECK_INT(f->sv.n_card, 0); CHECK_INT(N_OP(f), 1);          /* 只提醒一次 */
    fake_run(f, 2000); reboot(f); fake_run(f, 2000);
    CHECK_INT(f->sv.n_card, 0);                                 /* 重启也不再来一遍 */
    fake_free(f);
}

PN_TEST(todo_snoozed)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"due\":1795674600,\"remind_at\":1795674600")), "ok");
    CHECK_INT(pn_todo_snooze(f->c, "td-1", AT(15, 5)), PN_OK);
    TO(f, AT(15, 4)); CHECK_INT(f->sv.n_card, 0);               /* 推迟过的只看推迟到几点 */
    TO(f, AT(15, 5)); CHECK(card(f, "rm-td-1") != NULL); CHECK_INT(card(f, "rm-td-1")->show_at, AT(15, 5));
    /* 推迟正响着的这一条：卡收掉，到点再来 */
    CHECK_INT(pn_todo_snooze(f->c, "td-1", AT(16, 5)), PN_OK); CHECK_INT(f->sv.n_card, 0);
    TO(f, AT(16, 5)); CHECK(card(f, "rm-td-1") != NULL);
    fake_free(f);
}

/* 撤销推迟：原来那次提醒过就算提醒过 */
PN_TEST(todo_snooze_undone)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"remind_at\":1795674600")), "ok");
    TO(f, AT(14, 30)); CHECK_INT(f->sv.n_card, 1);
    fake_in(f, PN_IN_TODO_SNOOZE, PN_SNOOZE_1H, 0, "td-1"); CHECK_INT(f->sv.n_card, 0);
    fake_in(f, PN_IN_UNDO, 0, 0, NULL); fake_run(f, 600000);
    CHECK_INT(f->sv.n_card, 0);
    fake_free(f);
}

PN_TEST(todo_card_goes_when_done)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "一", "\"remind_at\":1795674600"), td_("td-2", "二", "\"remind_at\":1795674600"), td_("td-3", "三", "\"remind_at\":1795674600"), td_("td-4", "四", "\"remind_at\":1795674600"))), "ok");
    TO(f, AT(14, 30)); CHECK_INT(f->sv.n_card, 4);
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); CHECK(card(f, "rm-td-1") == NULL);
    CHECK_INT(pn_todo_delete(f->c, "td-2"), PN_OK); CHECK(card(f, "rm-td-2") == NULL);
    CHECK_STR(TODO_ADD(f, 2, td_("td-3", "三", "\"state\":\"done\",\"g_state\":1795674700"), "\"td-4\""), "ok");      /* 手机上勾掉、删掉的也一样 */
    CHECK_INT(f->sv.n_card, 0);
    fake_free(f);
}

/* 卡上的每个字。前一张的说明、时间线不能带到下一张上 */
PN_TEST(words_on_the_cards)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-1", "产品评审", AT(14, 20), 60, "\"join\":true,\"who\":\"李娜\""), ev_("ev-2", "周会", AT(15, 30), 60, "\"people\":5"))), "ok");
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "发方案", "\"due\":1795676400,\"remind_at\":1795674600,\"note\":\"发给王敏\""), td_("td-2", "买咖啡豆", "\"remind_at\":1795676400"))), "ok");
    phone(f, false); TO(f, AT(15, 30));
    const pn_m_card_t *a = card(f, "ck-1"), *b = card(f, "ck-2"), *k = card(f, "rm-td-1"), *m = card(f, "rm-td-2"); REQUIRE(a && b && k && m);
    const uint32_t EV = PN_M_CARD_HAS_DUE_AT | PN_M_CARD_HAS_FACTS | PN_M_CARD_HAS_SAY | PN_M_CARD_HAS_TL | PN_M_CARD_HAS_SRC | PN_M_CARD_HAS_REF;
    const uint32_t TD = PN_M_CARD_HAS_FACTS | PN_M_CARD_HAS_SAY | PN_M_CARD_HAS_SRC | PN_M_CARD_HAS_NO | PN_M_CARD_HAS_REF;
    CHECK_STR(a->facts, "14:20 产品评审 · 李娜发起"); CHECK_STR(a->pill, "14:20 产品评审"); CHECK_STR(a->title, "产品评审"); CHECK_STR(a->src, "日历"); CHECK_STR(a->body, ""); CHECK_INT(a->has, EV);
    CHECK_STR(b->facts, "15:30 周会"); CHECK_STR(b->pill, "15:30 周会"); CHECK_INT(b->has, EV); CHECK_INT(b->rev, AT(15, 25));
    CHECK_INT(a->n_tl, 3); CHECK_INT(a->tl[0].at, AT(14, 15)); CHECK_STR(a->tl[0].label, "提醒"); CHECK_INT(a->tl[1].at, AT(14, 20)); CHECK_STR(a->tl[1].label, "开会"); CHECK_INT(a->tl[2].at, AT(15, 20)); CHECK_STR(a->tl[2].label, "结束");
    CHECK_STR(k->facts, "14:30 的待办：发方案"); CHECK_STR(k->pill, "发方案"); CHECK_STR(k->src, "待办"); CHECK_STR(k->body, "发给王敏"); CHECK_INT(k->due_at, AT(15, 0)); CHECK_INT(k->pri, 1); CHECK_INT(k->n_tl, 0); CHECK_INT(k->has, TD | PN_M_CARD_HAS_BODY | PN_M_CARD_HAS_DUE_AT);
    CHECK_STR(m->facts, "15:00 的待办：买咖啡豆"); CHECK_STR(m->body, ""); CHECK_INT(m->due_at, 0); CHECK_INT(m->n_tl, 0); CHECK_INT(m->has, TD); CHECK_INT(m->rev, AT(15, 0)); CHECK_INT(m->expire_at, AT(19, 0));
    for (int i = 0; i < f->sv.n_trace; i++) if (f->sv.trace[i].code == PN_T_ALARM_FIRE) CHECK(f->sv.trace[i].ok);
    fake_free(f);
}

/* 手机上改了时间、推迟、办完：原来那次的提醒卡收掉。只改了字的不动 */
PN_TEST(phone_change_takes_the_card)
{
    static const struct { const char *keys; bool gone; } X[] = {
        { "\"remind_at\":1795674600,\"note\":\"只改了字\",\"g_text\":1795674700", false }, { "\"remind_at\":1795674600,\"due\":1795690000,\"g_time\":1795674700", true },
        { "\"remind_at\":1795680000,\"g_time\":1795674700", true }, { "\"remind_at\":1795674600,\"snooze_until\":1795680000,\"g_time\":1795674700", true },
        { "\"remind_at\":1795674600,\"state\":\"dismissed\",\"g_state\":1795674700", true },
    };
    for (size_t i = 0; i < PN_ARRAY_LEN(X); i++) {
        fake_t *f = up(); CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"remind_at\":1795674600")), "ok");
        TO(f, AT(14, 30)); CHECK(card(f, "rm-td-1") != NULL); ack_all(f, "todo_op");
        CHECK_STR(TODO_ADD(f, 2, td_("td-1", "发方案", X[i].keys), NULL), "ok"); CHECK_INT(card(f, "rm-td-1") == NULL, X[i].gone);
        fake_free(f);
    }
}

/* 手机送来早就过了点的：不补提醒。三十分钟以内的补 */
PN_TEST(todo_synced_late)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "上午的", "\"remind_at\":1795654800"), td_("td-2", "十分钟前的", "\"remind_at\":1795672500"), td_("td-3", "没时间的", ""))), "ok");
    CHECK_INT(f->sv.n_card, 1); CHECK(card(f, "rm-td-2") != NULL);
    CHECK_INT(N_OP(f), 1); OP_IS(f, 0, "reminded", "td-2");
    fake_run(f, 5000); CHECK(timer_none(f) || NEXT_S(f) > AT(14, 6));
    const int64_t now = ag_now(f->c); char a[60], b[60]; snprintf(a, sizeof a, "\"remind_at\":%lld", (long long)now - 1800); snprintf(b, sizeof b, "\"remind_at\":%lld", (long long)now - 1801);
    CHECK_STR(TODO_ADD(f, 2, LIST(td_("td-4", "正好三十分钟", a), td_("td-5", "多一秒", b)), NULL), "ok"); CHECK(card(f, "rm-td-4") != NULL); CHECK(card(f, "rm-td-5") == NULL);
    fake_free(f);
}

/* 关着机错过的：30 分钟内照样提醒，再久的放进「错过的」 */
PN_TEST(todo_slept_through)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "二十分钟前该提醒的", "\"remind_at\":1795676400"), td_("td-2", "两小时前该提醒的", "\"remind_at\":1795674600"), td_("td-3", "明天的", "\"remind_at\":1795761000"))), "ok");       /* 15:00、14:30 */
    fake_run(f, 2000);
    f->epoch = AT(15, 20) * 1000; f->sv.linked = false; reboot(f);
    CHECK_INT(f->sv.n_card, 2);
    const pn_m_card_t *a = card(f, "rm-td-1"), *b = card(f, "rm-td-2");
    REQUIRE(a && b);
    CHECK(a->expire_at > AT(15, 20)); CHECK_INT(a->show_at, AT(15, 0));
    CHECK(b->expire_at <= AT(15, 20));                          /* 放进去就是过期的：推送卡模块直接归到「错过的」 */
    CHECK_INT(N_OP(f), 1); OP_IS(f, 0, "reminded", "td-1");     /* 没弹出来的不说「提醒过了」 */
    CHECK_INT(fake_trace_n(f, PN_T_ALARM_FIRE), 1); CHECK_INT(f->sv.trace[f->sv.n_trace - 1].a, 20 * 60000);
    card_clear(f); fake_run(f, 2000); f->sv.n_push = 0; reboot(f); CHECK_INT(f->sv.n_card, 0);
    /* 隔了一天的：连「错过的」也不放 */
    f->epoch = (AT(10, 0) + 3 * DAY_S) * 1000; reboot(f);
    CHECK_INT(f->sv.n_card, 0);
    CHECK_INT(todo(f, "td-3")->reminded_at, AT(10, 0) + 3 * DAY_S);
    fake_free(f);
}

PN_TEST(missed_are_few)
{
    fake_t *f = up(); char id[40], keys[80]; const char *v[8];
    for (int b = 0; b < 3; b++) {
        for (int i = 0; i < 8; i++) { snprintf(id, sizeof id, "td-%d%d", b, i); snprintf(keys, sizeof keys, "\"remind_at\":%lld", AT(14, 30) + b * 600 + i); v[i] = td_(id, "积了一堆", keys); }
        CHECK_STR(TODO_ADD(f, 1 + (unsigned)b, join_(v, 8), NULL), "ok");
    }
    fake_run(f, 2000);
    f->epoch = AT(18, 0) * 1000; reboot(f);
    CHECK_INT(f->sv.n_card, 8);                                 /* 24 条都错过了，也只放 8 张：卡一共才 24 张 */
    fake_free(f);
}

PN_TEST(push_todo_off)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"remind_at\":1795674600")), "ok");
    f->sv.set.push_todo = false; note(f, PN_BUS_SETTINGS, 0);
    TO(f, AT(14, 31)); CHECK_INT(f->sv.n_card, 0);
    f->sv.set.push_todo = true; note(f, PN_BUS_SETTINGS, 0); fake_run(f, 60000);
    CHECK_INT(f->sv.n_card, 0);                                 /* 关着的时候过了的，打开也不补 */
    fake_run(f, 40000); reboot(f); fake_run(f, 2000); CHECK_INT(f->sv.n_card, 0);          /* 重启也不补 */
    fake_free(f);
}

/* 卡放满了：过一分钟再试，不丢 */
PN_TEST(cards_full)
{
    fake_t *f = up();
    for (int i = 0; i < 24; i++) snprintf(f->sv.card[i].id, sizeof f->sv.card[i].id, "x-%d", i);
    f->sv.n_card = 24;
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"remind_at\":1795674600")), "ok");
    TO(f, AT(14, 30)); CHECK(card(f, "rm-td-1") == NULL); CHECK_INT(N_OP(f), 0);
    CHECK_INT(NEXT_S(f), AT(14, 31));
    f->sv.n_card = 10; TO(f, AT(14, 31));
    CHECK(card(f, "rm-td-1") != NULL); CHECK_INT(card(f, "rm-td-1")->show_at, AT(14, 30)); CHECK_INT(N_OP(f), 1);
    fake_free(f);
}

/* 会前提醒也一样。已经错过了的不用排队：放不下就算了 */
PN_TEST(cards_full_for_meetings)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-1", "评审", AT(14, 30), 60, "\"join\":true"), ev_("ev-2", "短会", AT(15, 0), 5, "\"join\":true"))), "ok"); fake_run(f, 2000); phone(f, false); fake_run(f, 2000);
    for (int i = 0; i < 24; i++) snprintf(f->sv.card[i].id, sizeof f->sv.card[i].id, "x-%d", i);
    f->sv.n_card = 24; TO(f, AT(14, 25)); CHECK_INT(NEXT_S(f), AT(14, 26));
    f->sv.n_card = 3; TO(f, AT(14, 26)); const pn_m_card_t *k = card(f, "ck-1"); REQUIRE(k); CHECK_INT(k->show_at, AT(14, 25)); CHECK_INT(fake_trace_n(f, PN_T_ALARM_FIRE), 1); CHECK(f->sv.trace[f->sv.n_trace - 1].ok);
    f->sv.n_card = 24; snprintf(f->sv.card[3].id, sizeof f->sv.card[3].id, "x-3"); TO(f, AT(15, 4) + 59); fake_run(f, 70000); CHECK(timer_none(f));
    f->sv.n_card = 3; fake_run(f, 600000); CHECK(card(f, "ck-2") == NULL); CHECK_INT(fake_trace_n(f, PN_T_ALARM_FIRE), 1);
    fake_free(f);
}

/* 没有要提醒的了，就不留定时器：熄着屏也会被它叫醒 */
PN_TEST(timer_goes_with_the_last_one)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"remind_at\":1795683600")), "ok"); phone(f, false); screen(f, PN_SCR_OFF); fake_run(f, 2000); CHECK_INT(NEXT_S(f), AT(17, 0));
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 10000); CHECK(timer_none(f));
    fake_push_clear(f);
    fake_free(f);
}

/* 一天七次：只有该响的时候才有定时器到 */
PN_TEST(no_polling)
{
    fake_t *f = up(); char id[40], keys[80]; const char *v[8];
    for (int i = 0; i < 7; i++) { snprintf(id, sizeof id, "td-%d", i); snprintf(keys, sizeof keys, "\"remind_at\":%lld", AT(15 + i, 0)); v[i] = td_(id, "整点的", keys); }
    screen(f, PN_SCR_OFF);
    CHECK_STR(TODO(f, 1, join_(v, 7)), "ok");
    fake_run(f, 35000); phone(f, false); fake_run(f, 35000);    /* 写完盘、不催日历 */
    for (int i = 0; i < 7; i++) { CHECK_INT(NEXT_S(f), AT(15 + i, 0)); TO(f, AT(15 + i, 0)); fake_run(f, 35000); CHECK_INT(f->sv.n_card, i + 1); }
    CHECK(timer_none(f));
    fake_push_clear(f);
    fake_free(f);
}

/* 重复待办的几次编号前 24 个字节一样：办完上一次，不能把下一次的卡收走 */
PN_TEST(repeat_cards_share_a_name)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, LIST(td_("td-0123456789abcdef-20261126", "写日报", "\"remind_at\":1795674600"), td_("td-0123456789abcdef-20261127", "写日报", "\"remind_at\":1795674660"))), "ok");
    TO(f, AT(14, 30)); CHECK_STR(card(f, "rm-td-0123456789abcdef-2026")->ref, "td-0123456789abcdef-20261126");
    TO(f, AT(14, 31)); CHECK_STR(card(f, "rm-td-0123456789abcdef-2026")->ref, "td-0123456789abcdef-20261127");
    CHECK_INT(pn_todo_set_done(f->c, "td-0123456789abcdef-20261126", true), PN_OK);
    CHECK(card(f, "rm-td-0123456789abcdef-2026") != NULL);
    CHECK_INT(pn_todo_set_done(f->c, "td-0123456789abcdef-20261127", true), PN_OK);
    CHECK(card(f, "rm-td-0123456789abcdef-2026") == NULL);
    fake_push_clear(f);
    fake_free(f);
}

PN_TEST(long_title)
{
    fake_t *f = up(); char t[121] = ""; for (int i = 0; i < 40; i++) strcat(t, "长");
    CHECK_STR(TODO(f, 1, td_("td-1", t, "\"remind_at\":1795674600,\"note\":\"说明\"")), "ok");
    TO(f, AT(14, 30));
    const pn_m_card_t *k = card(f, "rm-td-1");
    REQUIRE(k != NULL);
    CHECK_INT(strlen(k->title), 96); CHECK_HAS(k->body, t); CHECK_HAS(k->body, "\n说明");        /* 卡的标题放不下的，正文里有全的 */
    fake_free(f);
}

/* ==================== 时钟 ==================== */

PN_TEST(no_clock_no_reminder)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "14:30 的", "\"remind_at\":1795674600"), td_("td-2", "15:00 的", "\"remind_at\":1795676400"))), "ok");
    CHECK_STR(CAL(f, 1, ev_("ev-1", "评审", AT(15, 10), 30, "\"join\":true")), "ok");
    fake_run(f, 2000);
    f->epoch_ok = false; f->sv.linked = false; reboot(f);
    CHECK(timer_none(f)); fake_run(f, 3600000); CHECK_INT(f->sv.n_card, 0);
    fake_time(f, 2026, 11, 26, 14, 50);                         /* 对上时以后两秒内恢复 */
    fake_run(f, 2000);
    CHECK_INT(f->sv.n_card, 1); CHECK(card(f, "rm-td-1") != NULL);
    CHECK_INT(NEXT_S(f), AT(15, 0));
    TO(f, AT(15, 6)); CHECK_INT(f->sv.n_card, 3);
    fake_push_clear(f);
    fake_free(f);
}

/* 时钟拨错了又拨回来：到点还是会提醒；已经提醒过的不重来 */
PN_TEST(clock_jumps)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "14:30 的", "\"remind_at\":1795674600"), td_("td-2", "明天的", "\"remind_at\":1795761000"))), "ok");
    TO(f, AT(14, 30)); CHECK_INT(f->sv.n_card, 1); card_clear(f);
    fake_time(f, 2026, 11, 26, 14, 28); TO(f, AT(14, 31)); CHECK_INT(f->sv.n_card, 0);        /* 校了两分钟：不算 */
    fake_time(f, 2026, 11, 27, 14, 29); TO(f, AT(14, 30) + DAY_S); CHECK(card(f, "rm-td-2") != NULL);         /* 跳到明天 */
    fake_time(f, 2026, 11, 26, 14, 32); fake_settle(f); CHECK(!card(f, "rm-td-2"));      /* 原来是拨错了，拨回来：那张卡是在错的时间出的，收掉 */
    CHECK_INT(todo(f, "td-2")->state, PNE_TODO_STATE_OPEN);
    TO(f, AT(14, 29) + DAY_S); CHECK_INT(f->sv.n_card, 0);
    CHECK(card(f, "rm-td-2") == NULL); reboot(f);                            /* 中间重启过也一样 */
    TO(f, AT(14, 30) + DAY_S); CHECK(card(f, "rm-td-2") != NULL);          /* 上次那声是在错的时间响的，真到点时照样提醒 */
    fake_push_clear(f);
    fake_free(f);
}

PN_TEST(clock_jumps_meeting)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, ev_("ev-1", "评审", AT(16, 0), 30, "\"join\":true")), "ok"); phone(f, false);
    fake_time(f, 2026, 11, 26, 15, 56); fake_run(f, 1000); CHECK(card(f, "ck-1") != NULL);
    fake_run(f, 31000); fake_time(f, 2026, 11, 26, 14, 10); fake_settle(f); CHECK(!card(f, "ck-1")); fake_run(f, 31000); f->sv.linked = false; reboot(f); CHECK(!card(f, "ck-1"));
    TO(f, AT(15, 54)); CHECK(!card(f, "ck-1")); TO(f, AT(15, 55)); CHECK(card(f, "ck-1") != NULL);
    fake_push_clear(f);
    fake_free(f);
}

PN_TEST(far_away)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, td_("td-1", "两个月后的", "\"remind_at\":1800943500")), "ok");      /* 61 天后 */
    for (int i = 0; i < 60; i++) { fake_run(f, 86400000); CHECK_INT(f->sv.n_card, 0); }
    fake_run(f, 86400000 + 1000); CHECK_INT(f->sv.n_card, 1);
    fake_push_clear(f);
    fake_free(f);
}

/* ==================== 开会前 ==================== */

PN_TEST(event_linked_is_the_phones)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, ev_("ev-1", "评审", AT(14, 30), 60, "\"join\":true")), "ok");
    TO(f, AT(14, 40)); CHECK_INT(f->sv.n_card, 0);              /* 连着：手机的入会卡早就发来了 */
    phone(f, false); fake_run(f, 60000); CHECK_INT(f->sv.n_card, 0);
    fake_free(f);
}

PN_TEST(event_offline)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-0123456789abcdef", "产品评审", AT(14, 30), 60, "\"join\":true,\"who\":\"李娜\""), ev_("ev-2", "周会", AT(15, 30), 60, "\"people\":5,\"place\":\"3 楼\""),
        ev_("ev-3", "一对一", AT(16, 0), 30, "\"people\":2"), ev_("ev-4", "写材料", AT(16, 30), 30, ""), ev_("ev-5", "见客户", AT(17, 0), 30, "\"ride\":true,\"people\":4,\"place\":\"科兴\""))), "ok");
    phone(f, false);
    TO(f, AT(14, 25));
    const pn_m_card_t *k = card(f, "ck-0123456789abcdef");
    REQUIRE(k != NULL);
    CHECK_INT(k->kind, PNE_CARD_KIND_JOIN); CHECK_INT(k->pri, 0); CHECK_INT(k->due_at, AT(14, 30)); CHECK_INT(k->expire_at, AT(14, 40)); CHECK_STR(k->yes, "知道了"); CHECK_STR(k->no, ""); CHECK_INT(k->yes_run, PNE_RUN_NONE);
    CHECK_STR(k->ref, "ev-0123456789abcdef"); CHECK_HAS(k->pill, "14:30 产品评审"); CHECK_HAS(k->facts, "李娜发起"); CHECK_INT(k->n_tl, 3);
    CHECK_INT(fake_trace_n(f, PN_T_ALARM_FIRE), 1); CHECK_INT(f->sv.trace[f->sv.n_trace - 1].b, 1);
    card_clear(f); TO(f, AT(17, 0));
    CHECK_INT(f->sv.n_card, 2); CHECK(card(f, "ck-2") != NULL); CHECK(card(f, "ck-3") != NULL);   /* 写材料不是会；要出门的归叫车 */
    fake_free(f);
}

PN_TEST(event_not_for_me)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-1", "回绝了", AT(14, 30), 60, "\"join\":true,\"resp\":\"declined\""), ev_("ev-2", "取消了", AT(14, 30), 60, "\"join\":true,\"cancelled\":true"), ev_("ev-3", "整天的会", AT(0, 0), 1440, "\"join\":true,\"all_day\":true"))), "ok");
    phone(f, false); TO(f, AT(15, 0)); CHECK_INT(f->sv.n_card, 0);
    /* 没连着手机的时候开机，也一样不提醒；不是会的、要出门的也不提醒 */
    CHECK_STR(CAL(f, 2, LIST(ev_("ev-1", "回绝了", AT(15, 30), 60, "\"join\":true,\"resp\":\"declined\""), ev_("ev-2", "取消了", AT(15, 30), 60, "\"join\":true,\"cancelled\":true"), ev_("ev-3", "整天的会", AT(0, 0), 1440, "\"join\":true,\"all_day\":true"),
        ev_("ev-5", "写材料", AT(15, 30), 60, ""), ev_("ev-6", "见客户", AT(15, 30), 60, "\"ride\":true,\"people\":4"))), "ok"); fake_run(f, 2000);
    f->sv.linked = false; reboot(f); CHECK(timer_none(f)); TO(f, AT(15, 31)); CHECK_INT(f->sv.n_card, 0);
    f->sv.set.push_join = false;
    CHECK_STR(CAL(f, 3, ev_("ev-4", "评审", AT(15, 30), 60, "\"join\":true")), "ok"); TO(f, AT(15, 40)); CHECK_INT(f->sv.n_card, 0);
    fake_free(f);
}

/* 改期：按新的时间再提醒一次；提前几分钟改了：照新的 */
PN_TEST(event_moved)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, ev_("ev-1", "评审", AT(14, 30), 60, "\"join\":true")), "ok"); phone(f, false);
    TO(f, AT(14, 25)); CHECK(card(f, "ck-1") != NULL);
    phone(f, true); CHECK_STR(CAL(f, 2, ev_("ev-1", "评审", AT(16, 0), 60, "\"join\":true")), "ok"); CHECK(card(f, "ck-1") == NULL);
    phone(f, false); TO(f, AT(15, 54)); CHECK(card(f, "ck-1") == NULL); TO(f, AT(15, 55)); CHECK(card(f, "ck-1") != NULL);
    phone(f, true); CHECK_STR(CAL_ADD(f, 3, "", "\"ev-1\""), "ok"); CHECK(card(f, "ck-1") == NULL);                /* 会没了，卡也没了 */
    CHECK_STR(CAL(f, 4, ev_("ev-2", "晚会", AT(18, 0), 60, "\"join\":true")), "ok"); phone(f, false);
    f->sv.set.join_before_min = 10; note(f, PN_BUS_SETTINGS, 0); TO(f, AT(17, 50)); CHECK(card(f, "ck-2") != NULL);
    /* 没改时间、只改了字的，提醒过就不再来 */
    card_clear(f); phone(f, true); CHECK_STR(CAL(f, 5, ev_("ev-2", "晚会改名", AT(18, 0), 60, "\"join\":true")), "ok"); phone(f, false); TO(f, AT(18, 5)); CHECK_INT(f->sv.n_card, 0);
    fake_free(f);
}

PN_TEST(event_slept_through)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-1", "已经开了 5 分钟", AT(15, 0), 60, "\"join\":true"), ev_("ev-2", "早散了", AT(14, 20), 30, "\"join\":true"), ev_("ev-3", "短会，散了", AT(15, 0), 4, "\"join\":true"))), "ok");
    fake_run(f, 2000); f->sv.linked = false; f->epoch = AT(15, 5) * 1000; reboot(f);
    CHECK_INT(f->sv.n_card, 3);
    CHECK(card(f, "ck-1")->expire_at > AT(15, 5)); CHECK(card(f, "ck-2")->expire_at < AT(15, 5)); CHECK(card(f, "ck-3")->expire_at < AT(15, 5));
    CHECK_INT(fake_trace_n(f, PN_T_ALARM_FIRE), 1);
    card_clear(f); fake_run(f, 31000); reboot(f); CHECK_INT(f->sv.n_card, 0);
    f->epoch = (AT(10, 0) + DAY_S) * 1000; reboot(f); CHECK_INT(f->sv.n_card, 0);
    /* 昨天的会，关着机过去的：隔了一天，连「错过的」也不放。开了正好十分钟的：算错过 */
    CHECK_STR(CAL(f, 2, LIST(ev_("ev-4", "昨晚的", AT(20, 0) + DAY_S, 60, "\"join\":true"), ev_("ev-5", "早上的", AT(9, 0) + 2 * DAY_S, 60, "\"join\":true"))), "ok"); fake_run(f, 2000);
    f->epoch = (AT(9, 10) + 2 * DAY_S) * 1000; const int rang = fake_trace_n(f, PN_T_ALARM_FIRE); reboot(f); CHECK_INT(f->sv.n_card, 1); CHECK(card(f, "ck-5") != NULL); CHECK_INT(fake_trace_n(f, PN_T_ALARM_FIRE), rang);
    fake_free(f);
}

/* ==================== 清空 ==================== */

PN_TEST(wipe_stops_everything)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"remind_at\":1795674600")), "ok");
    CHECK_STR(CAL(f, 1, ev_("ev-1", "评审", AT(14, 40), 60, "\"join\":true")), "ok");
    f->sv.linked = false; f->sv.wiping = true; note(f, PN_BUS_WIPE, 0);
    CHECK(timer_none(f)); CHECK_INT(PAGE(f)->n, 0); CHECK(pn_todo_find(f->c, "td-1") == NULL); CHECK(pn_cal_find(f->c, "ev-1") == NULL);
    TO(f, AT(15, 0)); CHECK_INT(f->sv.n_card, 0);
    fake_free(f);
}

PN_MAIN()
