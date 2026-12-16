/* 调研 01 第 7 节的场景里和主页、推送卡有关的：10 11 13 14 15 17 28 29 30 34 35 36，以及自动演示第 6–13 步连着走一遍 */
#include "home_util.h"

static const char *g_head, *g_text; static uint8_t g_tone;
bool pn_ride_line(pn_core_t *c, char *h, size_t hc, char *t, size_t tc, uint8_t *tone) { if (!g_head) return false; pn_copy(h, g_head, hc); pn_copy(t, g_text, tc); *tone = g_tone; return true; }
static void ride_line(fake_t *f, const char *h, const char *t, uint8_t tone) { g_head = h; g_text = t; g_tone = tone; pn_touch_page(f->c, PN_PG_HOME); fake_settle(f); }

/* 手机同步完这一天以后的样子：三张卡都提前送到了，日程也在 */
static fake_t *day(void)
{
    fake_t *f = up(); PUT_JOIN(f); PUT_RIDE(f); PUT_PRICE(f);
    static const struct { const char *id, *title; int64_t a, b; uint8_t kind; bool ride; } E[] = {
        { "ev-1430", "产品评审", AT(14, 30), AT(15, 30), PNE_EVENT_KIND_ONLINE, false },
        { "ev-1900", "鹿港小镇晚饭", AT(19, 0), AT(21, 0), PNE_EVENT_KIND_PLACE, true },
    };
    for (int i = 0; i < 2; i++) {
        pn_m_event_t *e = &f->sv.ev[f->sv.n_ev++]; PN_COPY(e->id, E[i].id); PN_COPY(e->title, E[i].title); e->start = E[i].a; e->end = E[i].b;
        e->kind = E[i].kind; e->ride = E[i].ride;
    }
    pn_bus(f->c, PN_BUS_AGENDA, 0, NULL); fake_settle(f); fake_run(f, 2000);
    return f;
}

PN_TEST(s10_long_offline_stays_bound)
{
    fake_t *f = up(); phone(f, false); fake_run(f, 24 * 3600 * 1000LL);
    CHECK_STR(HOME(f)->info, "手机没连上，连上以后我再找你"); CHECK_STR(HOME(f)->pill, "手机没连上"); CHECK(pn_bound(f->c));
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 0);
    fake_free(f);
}

PN_TEST(s11_home)
{
    fake_t *f = day(); const pn_home_vm_t *h = HOME(f);
    CHECK(h->has_card); CHECK_STR(h->card_id, "c-price"); CHECK_STR(h->pill, "周五去上海还没订票");
    CHECK_STR(h->info, "周五 10:00 去上海见王敏，还没订票，我比了 3 个航班"); CHECK_STR(h->yes.label, "看 3 个方案");
    CHECK_STR(h->chat_note, "回答由 AI 生成，可能有错");
    CHECK(strcmp(h->say, h->info) != 0);
    fake_free(f);
}

PN_TEST(s13_join)
{
    fake_t *f = day(); int soft = f->sv.fx[PN_HAP_SOFT]; TO(f, 14, 25); CHECK_STR(HOME(f)->card_id, "c-join");
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], soft + 1);      /* 顶掉比价 */
    fake_run(f, 1000); LEFT(f); CHECK_INT(f->sv.n_act, 1); CHECK_INT(f->sv.act[0].run, PNE_RUN_DING_JOIN); CHECK_INT(f->sv.last_fx, PN_HAP_TICK);
    pn_card_result(f->c, "c-join", "会议已在钉钉打开", true); fake_settle(f); CHECK_STR(HOME(f)->card_id, "c-price");       /* 又变回比价 */
    fake_free(f);
}

PN_TEST(s14_price)
{
    fake_t *f = day(); TO(f, 14, 6); f->sv.sheet = PN_SHEET_MID; LEFT(f); CHECK_INT(OV(f), PN_OV_PRICE); CHECK_INT(f->sv.n_price_open, 1);
    CHECK_STR(f->sv.open_card, "c-price"); CHECK_INT(pn_card_count(f->c), 1); fake_free(f);
}

PN_TEST(s15_ride)
{
    fake_t *f = day(); pn_card_answer(f->c, "c-price", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL); TO(f, 18, 10); CHECK_STR(HOME(f)->card_id, "c-ride");
    CHECK_STR(HOME(f)->pill, "18:20 该出发去晚饭了"); fake_run(f, 1000);
    LEFT(f); CHECK_INT(OV(f), PN_OV_RIDE); CHECK_STR(f->sv.open_event, "ev-1900"); fake_free(f);
}

PN_TEST(s17_inbox)
{
    fake_t *f = day(); TO(f, 14, 6); fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); const pn_inbox_vm_t *b = BOX(f); int n[4] = { 0 };
    for (int i = 0; i < b->n; i++) n[b->rows[i].sect]++;
    CHECK_INT(n[0], 1); CHECK_INT(n[1], 2); CHECK_INT(n[2], 0); CHECK_STR(b->rows[0].tag, "今天"); CHECK_STR(b->rows[0].id, "c-price");
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-ride"); CHECK_STR(CARD(f)->title, "18:20 出发去晚饭，要叫车吗"); RIGHT(f); TO(f, 18, 10);
    CHECK_INT(OV(f), PN_OV_CARD);      /* 提前看过，到点照样提醒 */
    fake_free(f);
}

PN_TEST(s28_offline)
{
    fake_t *f = day(); phone(f, false); CHECK(HOME(f)->has_card); pn_card_answer(f->c, "c-price", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL);
    fake_run(f, 6000); CHECK_STR(HOME(f)->info, "手机没连上，连上以后我再找你"); fake_free(f);
}

PN_TEST(s29_low_battery)
{
    fake_t *f = up(); f->sv.batt = 12; pn_bus(f->c, PN_BUS_BATT, 12, NULL); fake_settle(f); CHECK_STR(HOME(f)->pill, "电量 12%");
    CHECK_STR(HOME(f)->info, "电量只剩 12%，先充一会儿吧"); fake_free(f);
}

PN_TEST(s30_recording_holds_the_join_card)
{
    fake_t *f = day(); pn_card_answer(f->c, "c-price", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL); fake_settle(f); int soft = f->sv.fx[PN_HAP_SOFT];
    TO(f, 14, 13); rec(f, true); TO(f, 14, 26);
    CHECK_STR(HOME(f)->info, "开会中，先不打扰你"); CHECK(!HOME(f)->has_card); CHECK_INT(f->sv.fx[PN_HAP_SOFT], soft); CHECK_INT(OV(f), PN_OV_NONE);
    rec(f, false); pn_go(f->c, PN_PG_MINUTES, NULL); fake_run(f, 2000);
    fake_in(f, PN_IN_HOME, 0, 0, NULL);                        /* 结束先看三句话，再回主页 */
    CHECK(HOME(f)->has_card); CHECK_STR(HOME(f)->card_id, "c-join"); fake_run(f, 2100); CHECK_INT(f->sv.fx[PN_HAP_SOFT], soft + 1);
    CHECK_INT(OV(f), PN_OV_NONE);
    fake_free(f);
}

PN_TEST(s30b_recording_past_the_meeting)
{
    fake_t *f = day(); rec(f, true); TO(f, 14, 41); rec(f, false); fake_run(f, 10000); CHECK(pn_card_find(f->c, "c-join") != NULL);
    CHECK_STR(HOME(f)->card_id, "c-price");       /* 会早过了：不再补入会卡 */
    ACK_IS(f, -1, "c-join", "expire", "auto"); fake_free(f);
}

PN_TEST(s34_handed_to_phone)
{
    fake_t *f = day(); TO(f, 18, 11); if (OV(f)) RIGHT(f);
    pn_card_result(f->c, "c-ride", "发到手机滴滴了", false); ride_line(f, "去手机滴滴确认叫车", "18:20 出发", PN_TONE_WARN);
    CHECK(HOME(f)->has_status); CHECK_STR(HOME(f)->status_head, "去手机滴滴确认叫车"); CHECK_INT(HOME(f)->status_tone, PN_TONE_WARN);
    CHECK_INT(pn_card_done_today(f->c), 0);      /* 只是交给手机了，不算办好 */
    pn_card_result(f->c, "c-ride", "已叫车", true); CHECK_INT(pn_card_done_today(f->c), 1); g_head = NULL; fake_free(f);
}

PN_TEST(s35_time_to_leave_in_a_meeting)
{
    fake_t *f = day(); pn_card_answer(f->c, "c-price", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL); TO(f, 17, 30); rec(f, true);
    int soft = f->sv.fx[PN_HAP_SOFT]; TO(f, 18, 10);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], soft + 1); CHECK_STR(HOME(f)->info, "18:20 该出发去晚饭了。点这里叫车"); CHECK_INT(OV(f), PN_OV_NONE);
    TO(f, 18, 30); CHECK_INT(f->sv.fx[PN_HAP_SOFT], soft + 1);
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, HOME(f)->card_id); CHECK_STR(CARD(f)->id, "c-ride"); LEFT(f); CHECK_INT(f->sv.n_ride_open, 1);
    CHECK(pn_rec_on(f->c));        /* 点那句话打开，录音不停 */
    fake_free(f);
}

PN_TEST(s36_missed)
{
    fake_t *f = day(); phone(f, false); TO(f, 19, 20); if (OV(f)) RIGHT(f);
    fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); int n = 0;
    for (int i = 0; i < BOX(f)->n; i++) if (BOX(f)->rows[i].sect == 2) { n++; CHECK_INT(BOX(f)->rows[i].tone, PN_TONE_T3); CHECK_STR(BOX(f)->rows[i].btn, ""); } CHECK_INT(n, 2);
    CHECK_STR(row_of(f, "c-join")->title, "产品评审 5 分钟后开始"); CHECK_STR(row_of(f, "c-ride")->sub, "该出发的时间过了，没叫车");
    fake_free(f);
}

/* 自动演示第 6–13 步：同一台设备从 14:05 走到 18:45 */
PN_TEST(demo_day)
{
    fake_t *f = day(); const pn_home_vm_t *h = HOME(f);
    CHECK_STR(h->card_id, "c-price");                                                                          /* 6 */
    TO(f, 14, 25); CHECK_STR(h->card_id, "c-join"); CHECK_INT(f->sv.sheet, PN_SHEET_MID); fake_run(f, 2600); LEFT(f);
    pn_card_result(f->c, "c-join", "会议已在钉钉打开", true); pn_talk_add(f->c, PNE_TALK_WHO_AI, "已入会 · 产品评审", NULL, NULL); fake_settle(f);
    CHECK_STR(h->card_id, "c-price"); CHECK_STR(h->talk[h->n_talk - 1].head, "已入会 · 产品评审");
    CHECK_STR(h->talk[h->n_talk - 1].text, "");      /* 7 */
    TO(f, 14, 31); rec(f, true); CHECK_STR(h->info, "开会中，攒着 1 件，结束再说"); CHECK_STR(h->chat_head, "助理 · 录音中"); TO(f, 14, 32);
    rec(f, false); fake_run(f, 5000);                       /* 8、9 */
    TO(f, 15, 32); int soft = f->sv.fx[PN_HAP_SOFT]; LEFT(f); CHECK_INT(f->sv.n_price_open, 1); pn_card_result(f->c, "c-price", "已在飞猪打开", true);
    pn_ov_close(f->c); fake_settle(f); CHECK(!h->has_card); CHECK_STR(h->info, "已在飞猪打开"); fake_run(f, 6000);
    CHECK_STR(h->info, "办好了。到点我来：18:10 提醒叫车");
    CHECK_STR(h->meta, "今天替你办了 2 件 · 往上拉看今天的对话");      /* 10 */
    TO(f, 18, 10); CHECK_INT(f->sv.fx[PN_HAP_SOFT], soft + 1); CHECK_STR(h->card_id, "c-ride"); fake_run(f, 1000); LEFT(f);
    CHECK_INT(f->sv.n_ride_open, 1); pn_card_result(f->c, "c-ride", "已叫车", true); ride_line(f, "车还有 3 分钟到", "粤B·D2741", PN_TONE_OK);
    pn_ov_close(f->c); fake_settle(f); CHECK_STR(h->status_head, "车还有 3 分钟到"); CHECK_STR(h->pill, "车还有 3 分钟到");
    CHECK(!h->has_card);      /* 11 */
    TO(f, 18, 45); ride_line(f, NULL, NULL, 0); CHECK_STR(h->info, "办好了。下一件：19:00 鹿港小镇晚饭");
    CHECK_INT(pn_card_done_today(f->c), 3);        /* 13 */
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); CHECK_INT(BOX(f)->n, 3); CHECK_STR(BOX(f)->rows[0].id, "c-ride");
    CHECK_STR(BOX(f)->rows[1].id, "c-price"); CHECK_STR(BOX(f)->rows[2].id, "c-join");
    CHECK_INT(f->sv.n_act, 1); CHECK_INT(fake_push_n(f, "card_ack"), 3);
    fake_free(f);
}
PN_MAIN()
