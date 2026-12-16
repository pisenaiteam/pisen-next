/* 推送卡：收、排队、提醒、拍板、改条件、没连手机、过期、坏参数 */
#include "home_util.h"

/* ==================== 什么时候提醒、怎么提醒 ==================== */

PN_TEST(reminds_once_on_home)
{
    fake_t *f = up(); PUT_JOIN(f);
    CHECK_INT(pn_card_count(f->c), 0); CHECK(pn_card_top(f->c) == NULL); CHECK(!HOME(f)->has_card);
    CHECK_HAS(HOME(f)->info, "14:25 叫你入会");
    TO(f, 14, 24); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 0); CHECK_INT(f->sv.sheet, PN_SHEET_MIN);
    TO(f, 14, 25);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1); CHECK_INT(f->sv.sheet, PN_SHEET_MID); CHECK_INT(OV(f), PN_OV_NONE);
    CHECK_INT(pn_card_count(f->c), 1); CHECK_STR(pn_card_top(f->c)->id, "c-join");
    const pn_home_vm_t *h = HOME(f);
    CHECK(h->has_card); CHECK_STR(h->card_id, "c-join"); CHECK_STR(h->pill, "5 分钟后开会，加入吗");
    CHECK_STR(h->info, "14:30 产品评审，钉钉会议，李娜发起，6 个人");
    CHECK_STR(h->say, "现在加入：先回复「参加」，再打开钉钉"); CHECK_STR(h->yes.label, "加入会议"); CHECK(h->yes.on);
    CHECK_STR(h->no.label, "不加入"); CHECK(h->no.on);
    CHECK_INT(h->n_chips, 1); CHECK_STR(h->chips[0].label, "只回复「参加」"); CHECK_STR(h->meta, "");
    fake_run(f, 10 * 60000); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);                  /* 放着不管也只提醒一次 */
    CHECK_INT(fake_trace_n(f, PN_T_CARD_SHOW), 1); CHECK_INT(fake_trace_n(f, PN_T_CARD_RECV), 1);
    fake_free(f);
}

PN_TEST(reminds_when_screen_is_off)
{
    fake_t *f = up(); PUT_JOIN(f);
    fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL); screen(f, PN_SCR_OFF);
    int w = f->sv.n_wake;
    TO(f, 14, 25);
    CHECK_INT(f->sv.n_wake, w + 1); CHECK_INT(f->sv.screen, PN_SCR_ON); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(f->sv.sheet, PN_SHEET_MID);
    CHECK_INT(OV(f), PN_OV_NONE);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1); CHECK_STR(HOME(f)->card_id, "c-join");
    /* 常显也算熄着；留下的弹层没人在看，收掉 */
    PUT_PLAIN(f, "c-2", 0, AT(14, 30), 0); pn_ov_open(f->c, PN_OV_CC); screen(f, PN_SCR_AOD);
    TO(f, 14, 30); CHECK_INT(f->sv.n_wake, w + 2); CHECK_INT(OV(f), PN_OV_CARD);   /* 眼前这张还是入会，新的单独弹出来 */
    CHECK_STR(CARD(f)->id, "c-2");
    fake_free(f);
}

PN_TEST(pops_up_on_other_pages)
{
    fake_t *f = up(); PUT_JOIN(f); PUT_PRICE(f); fake_run(f, 2000);
    fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL);
    TO(f, 14, 25);
    CHECK_INT(OV(f), PN_OV_CARD); CHECK_INT(pn_page(f->c), PN_PG_AGENDA); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 2);
    const pn_card_vm_t *v = CARD(f);
    CHECK_STR(v->id, "c-join"); CHECK_STR(v->kicker, "助理 · 钉钉日历"); CHECK_STR(v->more, "还有 1 件");
    CHECK_STR(v->title, "产品评审 5 分钟后开始"); CHECK_HAS(v->body, "先回复「参加」，再在手机打开钉钉");
    CHECK_INT(v->icon, PN_IC_VIDEO); CHECK_INT(v->n_tl, 3); CHECK_STR(v->tl[0].t, "14:25"); CHECK_STR(v->tl[0].label, "现在");
    CHECK_STR(v->tl[2].t, "15:30"); CHECK_STR(v->tl[2].label, "结束");
    CHECK_INT(v->n_chips, 1); CHECK_STR(v->yes.label, "加入会议"); CHECK(v->yes.on); CHECK_STR(v->no.label, "不加入");
    CHECK_STR(v->hint, "左键 ✓ 加入会议 · 右键 × 先放着 · 按住 AI 键改一句");
    fake_free(f);
}

PN_TEST(waits_for_overlay_and_voice)
{
    fake_t *f = up(); PUT_JOIN(f); pn_ov_open(f->c, PN_OV_CC); fake_settle(f);
    TO(f, 14, 26); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 0); CHECK_INT(OV(f), PN_OV_CC);
    pn_ov_close(f->c); f->sv.ai_busy = true; fake_run(f, 2000); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 0);
    f->sv.ai_busy = false; fake_run(f, 600); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1); CHECK_INT(OV(f), PN_OV_NONE);
    /* 熄屏说着话：不许每半秒醒一次 */
    PUT_PLAIN(f, "c-2", 1, AT(14, 30), 0); screen(f, PN_SCR_OFF); f->sv.ai_busy = true; TO(f, 14, 30);
    CHECK(pn_next_due(f->c) - pn_now(f->c) >= 29000);
    f->sv.ai_busy = false; fake_run(f, 31000); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 2);
    fake_free(f);
}

PN_TEST(waits_while_popup_not_allowed)
{
    fake_t *f = up(); PUT_JOIN(f); f->sv.no_popup = true; fake_in(f, PN_IN_GO, PN_PG_SHOWCARD, 0, NULL);
    TO(f, 14, 26); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 0); CHECK_INT(OV(f), PN_OV_NONE);
    f->sv.no_popup = false; fake_in(f, PN_IN_HOME, 0, 0, NULL);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1); CHECK(HOME(f)->has_card);
    fake_free(f);
}

PN_TEST(quiet_holds_then_one_by_one)
{
    fake_t *f = up(); rec(f, true); CHECK_STR(HOME(f)->info, "开会中，先不打扰你"); CHECK_STR(HOME(f)->pill, "先不打扰");
    PUT_PLAIN(f, "c-a", 1, AT(14, 10), 0); PUT_PLAIN(f, "c-b", 0, AT(14, 12), 0); PUT_PLAIN(f, "c-c", 2, AT(14, 11), 0);
    int w = f->sv.n_wake;
    TO(f, 14, 20);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 0); CHECK_INT(f->sv.n_wake, w); CHECK_INT(OV(f), PN_OV_NONE); CHECK(!HOME(f)->has_card);
    CHECK_STR(HOME(f)->info, "开会中，攒着 3 件，结束再说"); CHECK_STR(HOME(f)->pill, "攒着 3 件"); CHECK_STR(HOME(f)->meta, "");
    rec(f, false);
    fake_run(f, 3900); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 0);
    fake_run(f, 200); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1); CHECK_STR(HOME(f)->card_id, "c-b");     /* 最急的先来 */
    const int32_t late = f->sv.trace[f->sv.n_trace - 1].b; CHECK(late >= 480 && late <= 490);        /* 14:12 到点，攒到 14:20 */
    fake_run(f, 7000); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);
    LEFT(f); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 2); CHECK_STR(HOME(f)->card_id, "c-a");               /* 拍了板，下一张马上补上 */
    fake_run(f, 8100); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 3); CHECK_INT(OV(f), PN_OV_CARD);
    CHECK_STR(CARD(f)->id, "c-c");     /* 没理它：过一会儿第三张自己弹出来 */
    fake_run(f, 60000); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 3);
    fake_free(f);
}

PN_TEST(quiet_starts_again_before_flush)
{
    fake_t *f = up(); rec(f, true); PUT_PLAIN(f, "c-a", 1, AT(14, 6), 0); TO(f, 14, 10);
    rec(f, false); fake_run(f, 2000); rec(f, true); fake_run(f, 60000); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 0);
    rec(f, false); fake_run(f, 4100); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);
    fake_free(f);
}

PN_TEST(loud_breaks_quiet_gently)
{
    fake_t *f = up(); rec(f, true); PUT_RIDE(f); PUT_PRICE(f); screen(f, PN_SCR_OFF); int w = f->sv.n_wake;
    TO(f, 18, 10);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1); CHECK_INT(f->sv.n_wake, w); CHECK_INT(OV(f), PN_OV_NONE);   /* 只振一下，不亮屏不弹层 */
    CHECK(!HOME(f)->has_card); CHECK_STR(HOME(f)->card_id, "c-ride"); CHECK_STR(HOME(f)->info, "18:20 该出发去晚饭了。点这里叫车");
    CHECK_STR(HOME(f)->pill, "18:20 该出发去晚饭了");
    fake_run(f, 10 * 60000); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);
    screen(f, PN_SCR_ON); f->sv.sheet = PN_SHEET_MID;
    CHECK(LEFT(f)); CHECK_INT(OV(f), PN_OV_CARD); CHECK_STR(CARD(f)->id, "c-ride");
    CHECK_INT(f->sv.n_ride_open, 0);     /* 主页上没画按钮，先打开再按 */
    LEFT(f); CHECK_INT(f->sv.n_ride_open, 1); CHECK_STR(f->sv.open_card, "c-ride"); CHECK_STR(f->sv.open_event, "ev-1900");
    pn_ov_close(f->c); rec(f, false); fake_run(f, 20000); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 2);        /* 叫车说过了，这一下是比价 */
    fake_free(f);
}

PN_TEST(popup_yields_to_recording)
{
    fake_t *f = up(); PUT_JOIN(f); fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL); TO(f, 14, 25); CHECK_INT(OV(f), PN_OV_CARD);
    rec(f, true); CHECK_INT(OV(f), PN_OV_NONE);                                    /* 自己弹的让开 */
    rec(f, false); fake_run(f, 20000); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);       /* 已经提醒过，不再弹一次 */
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-join"); rec(f, true); CHECK_INT(OV(f), PN_OV_CARD);      /* 用户自己点开的留着 */
    fake_free(f);
}

PN_TEST(two_due_together_on_home)
{
    fake_t *f = up(); PUT_PLAIN(f, "c-a", 0, AT(14, 10), 0); PUT_PLAIN(f, "c-b", 1, AT(14, 10), 0);
    TO(f, 14, 10); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1); CHECK_STR(HOME(f)->card_id, "c-a"); CHECK_INT(OV(f), PN_OV_NONE);
    fake_run(f, 7900); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);
    fake_run(f, 200); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 2); CHECK_INT(OV(f), PN_OV_CARD); CHECK_STR(CARD(f)->id, "c-b");
    RIGHT(f); CHECK_INT(OV(f), PN_OV_NONE); CHECK_STR(HOME(f)->card_id, "c-a");
    fake_free(f);
}

PN_TEST(screen_off_drops_popup_but_not_the_card)
{
    fake_t *f = up(); PUT_JOIN(f); fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL); TO(f, 14, 25); CHECK_INT(OV(f), PN_OV_CARD);
    screen(f, PN_SCR_OFF); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(fake_push_n(f, "card_ack"), 0);
    CHECK_STR(pn_card_top(f->c)->id, "c-join"); fake_run(f, 60000); CHECK_INT(f->sv.screen, PN_SCR_OFF);
    fake_free(f);
}

/* ==================== 排队和防误按 ==================== */

PN_TEST(order_by_priority_then_time)
{
    fake_t *f = up();
    PUT_PLAIN(f, "c-late", 1, AT(13, 0), 0); PUT_PLAIN(f, "c-early", 1, AT(12, 0), 0); PUT_PLAIN(f, "c-ref", 2, AT(8, 0), 0);
    PUT_PLAIN(f, "c-now", 0, AT(14, 0), 0);
    static const char *want[] = { "c-now", "c-early", "c-late", "c-ref" };
    for (int i = 0; i < 4; i++) {
        REQUIRE(pn_card_top(f->c) != NULL); CHECK_STR(pn_card_top(f->c)->id, want[i]); CHECK_INT(pn_card_count(f->c), 4 - i);
        CHECK_INT(pn_card_answer(f->c, want[i], PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL), PN_OK); fake_settle(f);
    }
    CHECK(pn_card_top(f->c) == NULL); CHECK_INT(pn_card_done_today(f->c), 0);
    fake_free(f);
}

PN_TEST(guard_after_front_changes)
{
    fake_t *f = up(); PUT_PLAIN(f, "c-a", 1, AT(14, 0), 0); f->sv.sheet = PN_SHEET_MID;
    LEFT(f); CHECK_INT(f->sv.fx[PN_HAP_EDGE], 1); CHECK_INT(pn_card_count(f->c), 1);
    fake_run(f, 900); LEFT(f); CHECK_INT(f->sv.fx[PN_HAP_EDGE], 2); CHECK_INT(pn_card_count(f->c), 1);
    fake_run(f, 100);
    PUT_PLAIN(f, "c-b", 0, AT(14, 0), 0);                                          /* 更急的顶上来：正要按下去的手指不算 */
    LEFT(f); CHECK_INT(f->sv.fx[PN_HAP_EDGE], 3); CHECK_INT(pn_card_count(f->c), 2); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL);
    CHECK_INT(pn_card_count(f->c), 2);
    fake_run(f, 1000); LEFT(f); CHECK_INT(pn_card_count(f->c), 1); CHECK(pn_card_find(f->c, "c-b") == NULL);
    LEFT(f); CHECK_INT(pn_card_count(f->c), 1);                                     /* 连点：第二下不会把下一张也办了 */
    fake_run(f, 1000); LEFT(f); CHECK_INT(pn_card_count(f->c), 0);
    f->sv.badge_ready = true; LEFT(f); CHECK_INT(pn_page(f->c), PN_PG_HOME);       /* 最后一张刚办掉，连点也不会亮出名片 */
    fake_run(f, 1000); LEFT(f); CHECK_INT(pn_page(f->c), PN_PG_SHOWCARD);
    fake_free(f);
}

PN_TEST(double_press_does_it_once)
{
    fake_t *f = up(); PUT_JOIN(f); TO(f, 14, 25); fake_run(f, 1000);
    LEFT(f); LEFT(f); LEFT(f);
    CHECK_INT(f->sv.n_act, 1); CHECK_INT(fake_push_n(f, "card_ack"), 1); CHECK_INT(pn_card_count(f->c), 0);
    CHECK_INT(pn_card_answer(f->c, "c-join", PNE_CARD_KEY_YES, PNE_VIA_KEY, NULL), PN_E_NOTFOUND);
    fake_free(f);
}

/* ==================== 三种结局 ==================== */

PN_TEST(yes_join)
{
    fake_t *f = up(); PUT_JOIN(f); TO(f, 14, 25); fake_run(f, 1000); fake_push_clear(f);
    CHECK(LEFT(f));
    CHECK_INT(f->sv.n_act, 1); CHECK_INT(f->sv.act[0].run, PNE_RUN_DING_JOIN); CHECK_STR(f->sv.act[0].card_id, "c-join");
    CHECK_STR(f->sv.act[0].ref, "ev-1430"); CHECK(f->sv.act_confirmed[0]);
    CHECK_INT(fake_push_n(f, "card_ack"), 1); ACK_IS(f, 0, "c-join", "yes", "key");
    const cJSON *p = fake_push(f, "card_ack", 0); CHECK_INT(pn_jn(p, "rev", 0), 1); CHECK_INT(pn_jn(p, "at", 0), AT(14, 25) + 1);
    CHECK_INT(f->sv.push[0].flags, PN_PUSH_ACK | PN_PUSH_KEEP);
    CHECK_INT(pn_card_count(f->c), 0); CHECK(!HOME(f)->has_card); CHECK_INT(pn_card_done_today(f->c), 0);            /* 才交给手机，不算办好 */
    CHECK_STR(HOME(f)->info, "正在手机上打开"); CHECK_STR(HOME(f)->meta, "往上拉看今天的对话");
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL);
    CHECK_INT(BOX(f)->n, 1); CHECK_STR(BOX(f)->rows[0].title, "产品评审 5 分钟后开始"); CHECK_STR(BOX(f)->rows[0].sub, "正在手机上打开");
    CHECK_INT(BOX(f)->rows[0].sect, 3);
    /* 手机回了话，换成实际的结果。同一个结果再报一次不多算 */
    pn_card_result(f->c, "c-join", "会议已在钉钉打开", true); pn_card_result(f->c, "c-join", NULL, true); fake_settle(f);
    CHECK_STR(BOX(f)->rows[0].sub, "会议已在钉钉打开"); CHECK_INT(pn_card_done_today(f->c), 1); CHECK_INT(fake_push_n(f, "card_ack"), 1);
    fake_in(f, PN_IN_HOME, 0, 0, NULL); CHECK_STR(HOME(f)->meta, "今天替你办了 1 件 · 往上拉看今天的对话");
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL);
    pn_card_result(f->c, "c-join", "没打开，去手机上看看", false); fake_settle(f);
    CHECK_STR(BOX(f)->rows[0].sub, "没打开，去手机上看看"); CHECK_INT(pn_card_done_today(f->c), 0);       /* 没办成就不算替你办了 */
    fake_free(f);
}

PN_TEST(no_and_not_again_today)
{
    fake_t *f = up(); PUT_JOIN(f); TO(f, 14, 25); fake_run(f, 1000);
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL);
    CHECK_INT(f->sv.n_act, 0); ACK_IS(f, 0, "c-join", "no", "touch"); CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(pn_card_done_today(f->c), 0);
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); CHECK_STR(BOX(f)->rows[0].sub, "不加入 · 会还在日历里");
    /* 手机重连补发、或者今天又推一次：都不再出来 */
    PUT_JOIN(f); PUT(f, "c-join", "join", 0, AT(14, 27), AT(14, 45), 2, JOIN_KEYS); fake_run(f, 300000); CHECK_INT(pn_card_count(f->c), 0);
    CHECK_INT(BOX(f)->n, 1);
    /* 明天那次是新的一次 */
    PUT(f, "c-join", "join", 0, AT(14, 25) + 86400, AT(14, 40) + 86400, 3, JOIN_KEYS); CHECK(pn_card_find(f->c, "c-join") != NULL);
    CHECK_INT(BOX(f)->n, 0);
    fake_free(f);
}

PN_TEST(no_run_tells_the_other_side)
{
    fake_t *f = up(); PUT(f, "c-1", "join", 0, AT(14, 0), AT(14, 40), 1, JOIN_KEYS ",\"no_run\":\"ding_decline\""); fake_run(f, 1000);
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(f->sv.n_act, 1); CHECK_INT(f->sv.act[0].run, PNE_RUN_DING_DECLINE);
    CHECK(f->sv.act_confirmed[0]);
    pn_card_result(f->c, "c-1", "已回复不参加", true); CHECK_INT(pn_card_done_today(f->c), 0);                /* 回绝不算「替你办了」 */
    /* 没说出去要讲明白 */
    PUT(f, "c-2", "join", 0, AT(14, 0), AT(14, 40), 1, JOIN_KEYS ",\"no_run\":\"ding_decline\""); fake_run(f, 1000); phone(f, false);
    CHECK_INT(pn_card_answer(f->c, "c-2", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL), PN_OK); fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL);
    CHECK_STR(BOX(f)->rows[0].sub, "不加入 · 没替你回绝，去手机上说一声"); CHECK_STR(BOX(f)->rows[1].sub, "已回复不参加"); CHECK_INT(f->sv.n_act, 1);
    fake_free(f);
}

PN_TEST(later_stays)
{
    fake_t *f = up(); PUT_JOIN(f); fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL); TO(f, 14, 25);
    RIGHT(f); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(fake_push_n(f, "card_ack"), 1); ACK_IS(f, 0, "c-join", "later", "key");
    CHECK_INT(pn_card_count(f->c), 1); fake_in(f, PN_IN_HOME, 0, 0, NULL); CHECK_STR(HOME(f)->card_id, "c-join");      /* 没有别的，主页上还是它 */
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-join"); CHECK_STR(CARD(f)->id, "c-join"); RIGHT(f);
    CHECK_INT(fake_push_n(f, "card_ack"), 1);      /* 同一版不重复报 */
    PUT_PLAIN(f, "c-ref", 2, AT(14, 0), 0); CHECK_STR(HOME(f)->card_id, "c-ref");        /* 没看过的排到它前面 */
    fake_run(f, 1000); LEFT(f); CHECK_STR(HOME(f)->card_id, "c-join"); fake_run(f, 1000); LEFT(f);
    CHECK_INT(f->sv.n_act, 1);      /* 放着的以后还能办 */
    fake_free(f);
}

PN_TEST(peek_before_due_is_not_later)
{
    fake_t *f = up(); PUT_JOIN(f);
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-join"); CHECK_INT(OV(f), PN_OV_CARD);
    CHECK_STR(CARD(f)->hint, "左键 ✓ 加入会议 · 右键 × 关上 · 按住 AI 键改一句");
    RIGHT(f); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(fake_push_n(f, "card_ack"), 0);
    TO(f, 14, 25); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);                            /* 提前看过不耽误到点提醒 */
    fake_free(f);
}

/* ==================== 按「办」走哪条路 ==================== */

PN_TEST(ride_and_price_only_open)
{
    fake_t *f = up(); PUT_RIDE(f); TO(f, 18, 10); fake_run(f, 1000);
    LEFT(f); CHECK_INT(f->sv.n_ride_open, 1); CHECK_STR(f->sv.open_card, "c-ride"); CHECK_STR(f->sv.open_event, "ev-1900");
    CHECK_INT(OV(f), PN_OV_RIDE);
    CHECK_INT(fake_push_n(f, "card_ack"), 0); CHECK_INT(pn_card_count(f->c), 1); CHECK_INT(f->sv.n_act, 0);
    CHECK_INT(pn_card_done_today(f->c), 0);       /* 还不算拍板 */
    CHECK_INT(pn_card_answer(f->c, "c-ride", PNE_CARD_KEY_LATER, PNE_VIA_TOUCH, NULL), PN_OK); ACK_IS(f, -1, "c-ride", "later", "touch");
    CHECK_INT(OV(f), PN_OV_RIDE);      /* 先不叫 */
    pn_ov_close(f->c); fake_run(f, 1000); LEFT(f); CHECK_INT(f->sv.n_ride_open, 2);
    pn_card_result(f->c, "c-ride", "已叫车", true); fake_settle(f);
    CHECK_INT(fake_push_n(f, "card_ack"), 2); ACK_IS(f, -1, "c-ride", "yes", "key"); CHECK_INT(pn_card_count(f->c), 0);
    CHECK_INT(pn_card_done_today(f->c), 1);
    /* 比价同样；从「已处理」点回去还能看 */
    PUT_PRICE(f); pn_ov_close(f->c); fake_run(f, 1000); LEFT(f); CHECK_INT(f->sv.n_price_open, 1); CHECK_STR(f->sv.open_event, "ev-sh");
    pn_card_result(f->c, "c-price", "已在飞猪打开", true); pn_ov_close(f->c);
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); CHECK_INT(BOX(f)->n, 2); CHECK_STR(BOX(f)->rows[0].sub, "已在飞猪打开");
    CHECK_STR(BOX(f)->rows[1].sub, "已叫车"); CHECK_STR(BOX(f)->done_line, "今天处理过的建议和消息");
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-price"); CHECK_INT(f->sv.n_price_open, 2); pn_ov_close(f->c); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-ride");
    CHECK_INT(f->sv.n_ride_open, 3); CHECK_STR(f->sv.open_card, "c-ride");
    fake_free(f);
}

PN_TEST(declined_ride_done_after_all)
{
    fake_t *f = up(); PUT_RIDE(f); TO(f, 18, 10); fake_run(f, 1000); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); ACK_IS(f, 0, "c-ride", "no", "touch");
    pn_card_result(f->c, "c-ride", "已叫车", true); fake_settle(f);               /* 说了不用，又从「已处理」里点开叫了 */
    ACK_IS(f, -1, "c-ride", "yes", "touch"); CHECK_INT(pn_card_done_today(f->c), 1);
    pn_card_result(f->c, "c-nobody", "没有这张", true); CHECK_INT(pn_card_done_today(f->c), 1);
    fake_free(f);
}

PN_TEST(ride_order_run_still_asks_first)
{
    fake_t *f = up(); PUT(f, "c-x", "ride", 1, AT(14, 0), AT(19, 0), 1, PLAIN_KEYS ",\"yes_run\":\"ride_order\""); fake_run(f, 1000);
    f->sv.sheet = PN_SHEET_MID;
    LEFT(f); CHECK_INT(f->sv.n_act, 0); CHECK_INT(f->sv.n_ride_open, 1); CHECK_STR(f->sv.open_event, "");      /* 卡上写了下单也不直接下单 */
    fake_free(f);
}

PN_TEST(info_opens_the_record)
{
    fake_t *f = up(); f->sv.n_rec = 1; PN_COPY(f->sv.rec[0].id, "r261126-1100-ab12");
    PUT(f, "c-rec", "info", 1, AT(14, 0), 0, 1, "\"pill\":\"供应链周会整理好了\",\"title\":\"供应链周会整理好了\",\"yes\":\"看看\",\"ref\":\"r261126-1100-ab12\"");
    PUT(f, "c-old", "info", 2, AT(14, 0), 0, 1, "\"pill\":\"另一场\",\"title\":\"另一场\",\"yes\":\"看看\",\"ref\":\"r261120-1100-ab12\",\"done_text\":\"看过了\"");
    phone(f, false); fake_run(f, 1000); f->sv.sheet = PN_SHEET_MID;                                       /* 不用等手机 */
    LEFT(f); CHECK_INT(pn_page(f->c), PN_PG_RECORD); CHECK_STR(pn_page_arg(f->c), "r261126-1100-ab12"); ACK_IS(f, 0, "c-rec", "yes", "key");
    CHECK_INT(pn_card_done_today(f->c), 0);
    fake_in(f, PN_IN_HOME, 0, 0, NULL); fake_run(f, 1000); LEFT(f); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    ACK_IS(f, 1, "c-old", "yes", "key");      /* 那条已经删了：算看过 */
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); CHECK_INT(BOX(f)->n, 2); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-rec");
    CHECK_INT(pn_page(f->c), PN_PG_RECORD);
    fake_free(f);
}

PN_TEST(own_todo_card)
{
    fake_t *f = up(); f->sv.n_todo = 1; PN_COPY(f->sv.todo[0].id, "td-1"); f->sv.sheet = PN_SHEET_MID; phone(f, false);
    pn_m_card_t m = own("rm-td-1", PNE_CARD_KIND_TODO, AT(14, 6), "td-1", "完成", "晚点再说"); 
    CHECK_INT(pn_card_put(f->c, &m), PN_OK); fake_settle(f); TO(f, 14, 6); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1); CHECK_STR(HOME(f)->yes.label, "完成");
    CHECK_STR(HOME(f)->no.label, "晚点再说");
    fake_run(f, 1000); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL);
    CHECK_INT(f->sv.todo[0].snooze_until, AT(15, 6) + 1); CHECK_INT(pn_card_count(f->c), 0);
    CHECK_INT(fake_push_n(f, "card_ack"), 0);       /* 背夹自己的卡不用告诉手机 */
    /* 到了推迟的时刻，待办模块再放一张同编号的 */
    m.show_at = AT(15, 6); CHECK_INT(pn_card_put(f->c, &m), PN_OK); TO(f, 15, 7); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 2); fake_run(f, 1000);
    LEFT(f); CHECK_INT(f->sv.todo[0].state, PNE_TODO_STATE_DONE); CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(pn_card_done_today(f->c), 0);
    CHECK_INT(fake_push_n(f, "card_ack"), 0);
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); CHECK_INT(BOX(f)->n, 1); CHECK_STR(BOX(f)->rows[0].sub, "完成了");
    /* 待办在别处删了：提醒跟着撤 */
    m.show_at = AT(16, 0); pn_card_put(f->c, &m); CHECK(pn_card_find(f->c, "rm-td-1") != NULL); pn_card_drop(f->c, "rm-td-1");
    CHECK(pn_card_find(f->c, "rm-td-1") == NULL); pn_card_drop(f->c, "rm-td-1");
    TO(f, 16, 5); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 2);
    fake_free(f);
}

PN_TEST(own_resume_and_storage)
{
    fake_t *f = up(); f->sv.sheet = PN_SHEET_MID;
    pn_m_card_t m = own("ck-1", PNE_CARD_KIND_RESUME, 0, "", "现在办", "不办了"); pn_card_put(f->c, &m); fake_run(f, 1000);
    LEFT(f); CHECK_INT(f->sv.n_ai_resume, 1); CHECK(f->sv.ai_resume_yes); CHECK_INT(pn_card_count(f->c), 0);
    pn_card_result(f->c, "ck-1", "记好了：明天 9 点给王敏回电话", true); CHECK_INT(pn_card_done_today(f->c), 1);
    m = own("ck-2", PNE_CARD_KIND_RESUME, 0, "", "现在办", "不办了"); pn_card_put(f->c, &m); fake_run(f, 1000);
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(f->sv.n_ai_resume, 2); CHECK(!f->sv.ai_resume_yes);
    m = own("ck-3", PNE_CARD_KIND_STORAGE, 0, "", "去看看", ""); pn_card_put(f->c, &m); fake_run(f, 1000); CHECK_STR(HOME(f)->no.label, "");
    LEFT(f); CHECK_INT(pn_page(f->c), PN_PG_STORAGE); CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(pn_card_done_today(f->c), 1);
    CHECK_INT(fake_push_n(f, "card_ack"), 0);
    fake_free(f);
}

/* 存储快满：看过、或者说了先不管，今天都不再弹；条件还在的话明天再说一次 */
PN_TEST(own_storage_card_does_not_nag)
{
    for (int key = PNE_CARD_KEY_YES; key <= PNE_CARD_KEY_NO; key++) {
        fake_t *f = up(); pn_m_card_t m = own("ck-storage", PNE_CARD_KIND_STORAGE, AT(14, 5), "", "去看看", "先不管");
        CHECK_INT(pn_card_put(f->c, &m), PN_OK); CHECK_INT(pn_card_count(f->c), 1); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);
        pn_card_answer(f->c, "ck-storage", (uint8_t)key, PNE_VIA_TOUCH, NULL); fake_in(f, PN_IN_HOME, 0, 0, NULL); fake_run(f, 60000);
        m.show_at = AT(14, 6); CHECK_INT(pn_card_put(f->c, &m), PN_E_STATE); fake_run(f, 20000);
        CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);
        fake_time(f, 2026, 11, 27, 9, 0); m.show_at = AT(9, 0) + 86400; CHECK_INT(pn_card_put(f->c, &m), PN_OK); CHECK_INT(pn_card_count(f->c), 1);
        fake_free(f);
    }
}

/* 同一个会，手机和背夹各出了一张入会卡 */
PN_TEST(two_cards_for_one_meeting)
{
    pn_m_card_t m = own("ck-1430", PNE_CARD_KIND_JOIN, AT(14, 25), "ev-1430", "加入会议", "不加入"); m.yes_run = PNE_RUN_DING_JOIN;
    m.expire_at = AT(14, 40);
    /* 背夹先出的提醒过了，手机的才到：换成手机那张，不再响；正开着的弹层直接换字 */
    fake_t *f = up(); CHECK_INT(pn_card_put(f->c, &m), PN_OK); TO(f, 14, 25); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, "ck-1430"); fake_run(f, 2000);
    PUT_JOIN(f); fake_run(f, 20000); CHECK_INT(pn_card_count(f->c), 1); CHECK(pn_card_find(f->c, "ck-1430") == NULL);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1); CHECK_INT(OV(f), PN_OV_CARD); CHECK_STR(CARD(f)->id, "c-join");
    CHECK_STR(CARD(f)->kicker, "助理 · 钉钉日历");
    CHECK_INT(pn_card_put(f->c, &m), PN_E_STATE); CHECK_INT(pn_card_count(f->c), 1);                          /* 手机出过了，背夹不再出 */
    LEFT(f); CHECK_INT(f->sv.n_act, 1); CHECK_STR(f->sv.act[0].card_id, "c-join"); CHECK_INT(pn_card_put(f->c, &m), PN_E_STATE); fake_free(f);
    /* 背夹那张上说了不加入：手机的到了也不再问。改到明天的是新的一次 */
    f = up(); pn_card_put(f->c, &m); TO(f, 14, 25); pn_card_answer(f->c, "ck-1430", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL); PUT_JOIN(f);
    fake_run(f, 20000); CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);
    PUT(f, "c-join", "join", 0, AT(14, 25) + 86400, AT(14, 40) + 86400, 2, JOIN_KEYS); CHECK(pn_card_find(f->c, "c-join") != NULL);
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); CHECK_INT(BOX(f)->n, 1); fake_free(f);
    /* 还没提醒过：手机的到点照样提醒一次 */
    f = up(); pn_card_put(f->c, &m); PUT_JOIN(f); CHECK(pn_card_find(f->c, "ck-1430") == NULL); TO(f, 14, 26); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);
    fake_free(f);
    /* 提醒过以后改期了：新时刻要再提醒 */
    f = up(); pn_card_put(f->c, &m); TO(f, 14, 26); PUT(f, "c-join", "join", 0, AT(15, 25), AT(15, 40), 1, JOIN_KEYS);
    CHECK_INT(pn_card_count(f->c), 0); TO(f, 15, 26); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 2); fake_free(f);
    /* 别的会不受影响 */
    f = up(); pn_card_put(f->c, &m); PN_COPY(m.id, "ck-1600"); PN_COPY(m.ref, "ev-1600"); m.show_at = AT(15, 55); m.expire_at = AT(16, 10);
    PUT_JOIN(f); CHECK_INT(pn_card_put(f->c, &m), PN_OK); TO(f, 15, 56); CHECK(pn_card_find(f->c, "ck-1600") != NULL);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 2);
    fake_free(f);
}

PN_TEST(own_todo_gone_meanwhile)
{
    fake_t *f = up(); f->sv.sheet = PN_SHEET_MID; pn_m_card_t m = own("rm-td-9", PNE_CARD_KIND_TODO, AT(14, 5), "td-9", "完成", "晚点再说");
    for (int no = 0; no < 2; no++) {
        m.rev++; pn_card_put(f->c, &m); fake_run(f, 1000); int e = f->sv.fx[PN_HAP_EDGE];
        if (no) fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); else LEFT(f);
        CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1); CHECK_INT(pn_card_count(f->c), 0); const pn_home_vm_t *h = HOME(f);
        CHECK_STR(h->talk[h->n_talk - 1].text, "没改成，去「我的」里看看");
        fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); CHECK_INT(BOX(f)->n, 1); CHECK_STR(BOX(f)->rows[0].sub, "没改成，去「我的」里看看");
        fake_in(f, PN_IN_HOME, 0, 0, NULL);
    }
    fake_free(f);
}

PN_TEST(own_card_updates_in_place)
{
    fake_t *f = up(); pn_m_card_t m = own("ck-9", PNE_CARD_KIND_STORAGE, 0, "", "去看看", "");
    pn_card_put(f->c, &m); fake_run(f, 100); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);
    PN_COPY(m.title, "换了一句"); pn_card_put(f->c, &m); fake_run(f, 20000); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1); CHECK_STR(HOME(f)->say, "换了一句");
    CHECK_INT(pn_card_count(f->c), 1);
    uint32_t r = HOME(f)->rev; pn_card_put(f->c, &m); fake_settle(f); CHECK_INT(HOME(f)->rev, r);       /* 一模一样的不重画 */
    m.id[0] = 0; CHECK_INT(pn_card_put(f->c, &m), PN_E_ARG);
    fake_free(f);
}

PN_TEST(voice_answer_is_not_a_confirmation)
{
    fake_t *f = up(); PUT_JOIN(f); TO(f, 14, 25);
    CHECK_INT(pn_card_answer(f->c, "c-join", PNE_CARD_KEY_YES, PNE_VIA_VOICE, NULL), PN_OK); CHECK(!f->sv.act_confirmed[0]);
    ACK_IS(f, 0, "c-join", "yes", "voice");
    CHECK_INT(pn_card_answer(f->c, "c-join", PNE_CARD_KEY_EXPIRE, PNE_VIA_VOICE, NULL), PN_E_NOTFOUND); PUT_PRICE(f);
    CHECK_INT(pn_card_answer(f->c, "c-price", PNE_CARD_KEY_EXPIRE, PNE_VIA_VOICE, NULL), PN_E_ARG);
    CHECK_INT(pn_card_answer(f->c, NULL, PNE_CARD_KEY_YES, PNE_VIA_VOICE, NULL), PN_E_NOTFOUND);
    fake_free(f);
}

PN_TEST(phone_too_busy_to_take_it)
{
    fake_t *f = up(); PUT_JOIN(f); TO(f, 14, 25); fake_run(f, 1000); f->sv.n_act = 32;       /* 假 act 满了 → PN_E_AGAIN */
    LEFT(f); CHECK_INT(pn_card_count(f->c), 1); CHECK_INT(fake_push_n(f, "card_ack"), 0); CHECK_STR(HOME(f)->info, "没发出去，再按一次");
    CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    f->sv.n_act = 0; fake_run(f, 6100); CHECK_STR(HOME(f)->info, "14:30 产品评审，钉钉会议，李娜发起，6 个人"); LEFT(f); CHECK_INT(f->sv.n_act, 1);
    CHECK_INT(pn_card_count(f->c), 0);
    fake_free(f);
}

/* ==================== 条件 ==================== */

static fake_t *chips_up(void) { fake_t *f = up(); PUT_RIDE(f); TO(f, 18, 11); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-ride"); fake_push_clear(f); return f; }

PN_TEST(chip_phone_updates_card)
{
    fake_t *f = chips_up(); CHECK_INT(CARD(f)->n_chips, 2); CHECK(!CARD(f)->chips[1].sel);
    fake_in(f, PN_IN_CHIP, 1, 0, NULL);
    CHECK_INT(fake_push_n(f, "card_ack"), 1); ACK_IS(f, 0, "c-ride", "chip", "touch");
    CHECK_STR(pn_js(fake_push(f, "card_ack", 0), "chip", ""), "lux"); CHECK_INT(f->sv.push[0].flags, PN_PUSH_ACK);
    CHECK(CARD(f)->chips[1].sel); CHECK(!CARD(f)->yes.on); CHECK_STR(CARD(f)->hint, "正在让手机改，稍等"); CHECK(!HOME(f)->yes.on);
    LEFT(f); CHECK_INT(f->sv.n_ride_open, 0); fake_in(f, PN_IN_CHIP, 0, 0, NULL);
    CHECK_INT(fake_push_n(f, "card_ack"), 1);       /* 改好之前不办、也不再改 */
    fake_push_ack(f, "card_ack", 0, 0); fake_run(f, 1000);
    PUT(f, "c-ride", "ride", 1, AT(18, 10), AT(19, 0), 2, "\"pill\":\"18:20 该出发去晚饭了\",\"title\":\"18:20 出发去晚饭，要叫车吗\","
        "\"say\":\"叫一辆专车，约 ¥72\",\"yes\":\"叫车\",\"no\":\"不用\",\"yes_run\":\"ride_estimate\","
        "\"chips\":[{\"key\":\"later10\",\"label\":\"晚 10 分钟出发\"},{\"key\":\"lux\",\"label\":\"换成专车\",\"sel\":true}]");
    CHECK_INT(OV(f), PN_OV_CARD); CHECK(CARD(f)->chips[1].sel); CHECK(CARD(f)->yes.on);
    CHECK_STR(pn_card_find(f->c, "c-ride")->say, "叫一辆专车，约 ¥72");
    LEFT(f); CHECK_INT(f->sv.n_ride_open, 0);                                      /* 字刚换，1 秒内不算 */
    fake_run(f, 5000); CHECK_STR(CARD(f)->body, ""); CHECK(CARD(f)->chips[1].sel); LEFT(f); CHECK_INT(f->sv.n_ride_open, 1);     /* 没有「没改成」 */
    fake_free(f);
}

PN_TEST(chip_restored_when_phone_does_not_answer)
{
    fake_t *f = chips_up(); int e = f->sv.fx[PN_HAP_EDGE];
    fake_in(f, PN_IN_CHIP, 0, 0, NULL); fake_push_ack(f, "card_ack", 0, 0); fake_run(f, 2900); CHECK(CARD(f)->chips[0].sel);
    fake_run(f, 200); CHECK(!CARD(f)->chips[0].sel); CHECK_STR(CARD(f)->body, "手机没回应，条件没改成"); CHECK_INT(CARD(f)->tone, PN_TONE_WARN);
    CHECK(CARD(f)->yes.on); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1);
    fake_run(f, 6000); CHECK_STR(CARD(f)->body, "19:00 鹿港小镇晚饭，相距 9.6 公里，路上 25 分钟"); CHECK_INT(CARD(f)->tone, PN_TONE_T2);
    /* 没送到：马上恢复；晚到的那次「没送到」不影响后来的 */
    fake_in(f, PN_IN_CHIP, 1, 0, NULL); fake_push_ack(f, "card_ack", 1, PN_E_TIMEOUT); CHECK(!CARD(f)->chips[1].sel);
    CHECK_STR(CARD(f)->body, "手机没回应，条件没改成");
    fake_in(f, PN_IN_CHIP, 1, 0, NULL); fake_run(f, 3100); fake_in(f, PN_IN_CHIP, 0, 0, NULL); fake_push_ack(f, "card_ack", 2, PN_E_LINK);
    CHECK(CARD(f)->chips[0].sel);
    /* 断线：恢复 */
    phone(f, false); CHECK(!CARD(f)->chips[0].sel); int n = fake_push_n(f, "card_ack");
    fake_in(f, PN_IN_CHIP, 0, 0, NULL); fake_run(f, 1100); fake_in(f, PN_IN_CHIP, 0, 0, NULL); CHECK_INT(fake_push_n(f, "card_ack"), n);
    CHECK(!CARD(f)->chips[0].sel); CHECK_STR(CARD(f)->body, "手机没连上，条件改不了");
    CHECK_INT(pn_card_answer(f->c, "c-ride", PNE_CARD_KEY_CHIP, PNE_VIA_TOUCH, "nope"), PN_E_NOTFOUND);
    CHECK_INT(pn_card_answer(f->c, "c-ride", PNE_CARD_KEY_CHIP, PNE_VIA_TOUCH, NULL), PN_E_NOTFOUND);
    fake_in(f, PN_IN_CHIP, 7, 0, NULL); fake_in(f, PN_IN_CHIP, -1, 0, NULL); CHECK_INT(fake_push_n(f, "card_ack"), n);
    fake_free(f);
}

PN_TEST(chip_reaches_act_do)
{
    fake_t *f = up(); PUT_JOIN(f); TO(f, 14, 25); f->sv.sheet = PN_SHEET_MAX; fake_run(f, 1000);
    fake_in(f, PN_IN_CHIP, 0, 0, NULL); CHECK(HOME(f)->chips[0].sel); CHECK(!HOME(f)->yes.on);
    PUT(f, "c-join", "join", 0, AT(14, 25), AT(14, 40), 2, "\"pill\":\"5 分钟后开会\",\"title\":\"产品评审\",\"yes\":\"只回复参加\","
        "\"yes_run\":\"ding_join\",\"chips\":[{\"key\":\"accept_only\",\"label\":\"只回复「参加」\",\"sel\":true}]");
    CHECK(pn_card_find(f->c, "c-join")->chips[0].sel); CHECK_STR(HOME(f)->yes.label, "只回复参加"); fake_run(f, 1000); LEFT(f);
    CHECK_INT(f->sv.n_act, 1);
    fake_free(f);
}

/* ==================== 没连手机、断了再连 ==================== */

PN_TEST(offline_join_is_just_a_reminder)
{
    fake_t *f = up(); PUT_JOIN(f); phone(f, false); TO(f, 14, 25);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1); CHECK(HOME(f)->has_card); CHECK_STR(HOME(f)->yes.label, "知道了"); CHECK_STR(HOME(f)->no.label, "");
    CHECK_STR(HOME(f)->say, CARD_OFFLINE_JOIN); CHECK_STR(HOME(f)->info, "14:30 产品评审，钉钉会议，李娜发起，6 个人");
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-join"); CHECK_STR(CARD(f)->hint, "左键 ✓ 知道了 · 右键 × 先放着"); CHECK_HAS(CARD(f)->body, "别误了时间");
    CHECK_INT(CARD(f)->tone, PN_TONE_WARN); RIGHT(f);
    CHECK(HOME(f)->has_card); fake_run(f, 1000); LEFT(f);
    CHECK_INT(f->sv.n_act, 0); CHECK(!HOME(f)->has_card); CHECK_STR(HOME(f)->info, "手机没连上，连上以后我再找你"); CHECK_INT(pn_card_count(f->c), 1);
    CHECK_INT(pn_card_done_today(f->c), 0);
    fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); REQUIRE(row_of(f, "c-join") != NULL); CHECK_STR(row_of(f, "c-join")->btn, "");
    fake_in(f, PN_IN_HOME, 0, 0, NULL);
    /* 连上了：还没开完会，重新给他办的机会，但不自动办 */
    phone(f, true); CHECK(HOME(f)->has_card); CHECK_STR(HOME(f)->yes.label, "加入会议"); CHECK_INT(f->sv.n_act, 0);
    LEFT(f); CHECK_INT(f->sv.n_act, 0); fake_run(f, 1000); LEFT(f); CHECK_INT(f->sv.n_act, 1);        /* 钮上的字刚换，1 秒内不算 */
    fake_free(f);
}

PN_TEST(offline_explains_and_keeps)
{
    fake_t *f = up(); PUT_RIDE(f); PUT_PRICE(f); phone(f, false); TO(f, 18, 10); fake_run(f, 10000);
    REQUIRE(OV(f) == PN_OV_CARD); CHECK_STR(CARD(f)->id, "c-ride"); CHECK_STR(CARD(f)->yes.label, "叫车");
    CHECK_STR(CARD(f)->hint, "左键 ✓ 叫车 · 右键 × 先放着");       /* 比价先到，主页上是它；该出发了单独弹 */
    LEFT(f); CHECK_INT(f->sv.n_ride_open, 0); CHECK_INT(OV(f), PN_OV_CARD); CHECK_STR(CARD(f)->body, "手机没连上，叫不了车。连上以后再按一次");
    CHECK_INT(CARD(f)->tone, PN_TONE_WARN); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    CHECK_INT(pn_card_count(f->c), 2); CHECK_INT(fake_push_n(f, "card_ack"), 0);
    fake_run(f, 6100); CHECK_HAS(CARD(f)->body, "鹿港小镇"); RIGHT(f);
    /* 主页上同样；卡没带说明就用背夹自己的话 */
    CHECK_STR(HOME(f)->card_id, "c-price"); LEFT(f); CHECK_STR(HOME(f)->info, "手机没连上，现在查不了价。连上以后再按一次");
    CHECK_INT(f->sv.n_price_open, 0);
    phone(f, true); fake_run(f, 30000); CHECK_INT(f->sv.n_price_open, 0); CHECK_INT(f->sv.n_ride_open, 0);
    CHECK_INT(f->sv.n_act, 0);       /* 连上以后不自动补办 */
    LEFT(f); CHECK_INT(f->sv.n_price_open, 1);
    fake_free(f);
}

PN_TEST(offline_outcomes_are_kept_for_later)
{
    fake_t *f = up(); PUT_JOIN(f); PUT_RIDE(f); PUT_PRICE(f); TO(f, 14, 25); phone(f, false); fake_push_clear(f);
    pn_card_answer(f->c, "c-price", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL); pn_card_answer(f->c, "c-join", PNE_CARD_KEY_LATER, PNE_VIA_KEY, NULL);
    TO(f, 14, 41);
    CHECK_INT(fake_push_n(f, "card_ack"), 3); ACK_IS(f, 0, "c-price", "no", "touch"); ACK_IS(f, 1, "c-join", "later", "key");
    ACK_IS(f, 2, "c-join", "expire", "auto");
    for (int i = 0; i < f->sv.n_push; i++) CHECK(f->sv.push[i].flags & PN_PUSH_KEEP);
    fake_free(f);
}

/* ==================== 手机改卡、撤卡 ==================== */

PN_TEST(update_while_open)
{
    fake_t *f = up(); PUT_JOIN(f); TO(f, 14, 25); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-join"); fake_run(f, 5000);
    PUT(f, "c-join", "join", 0, AT(14, 25), AT(14, 50), 5, "\"due_at\":1795675200,\"pill\":\"改到 14:40\",\"title\":\"产品评审改到 14:40\",\"yes\":\"加入会议\",\"yes_run\":\"ding_join\"");
    CHECK_INT(OV(f), PN_OV_CARD); CHECK_STR(CARD(f)->title, "产品评审改到 14:40"); CHECK_INT(CARD(f)->n_tl, 0); CHECK_INT(CARD(f)->n_chips, 0);
    CHECK_STR(CARD(f)->kicker, "助理"); CHECK_STR(CARD(f)->no.label, "");
    LEFT(f); CHECK_INT(f->sv.n_act, 0); fake_run(f, 1000); LEFT(f); CHECK_INT(f->sv.n_act, 1); ACK_IS(f, -1, "c-join", "yes", "key");
    CHECK_INT(pn_jn(fake_push(f, "card_ack", -1), "rev", 0), 5); CHECK_INT(OV(f), PN_OV_NONE);
    fake_free(f);
}

PN_TEST(withdraw)
{
    fake_t *f = up(); PUT_JOIN(f); PUT_PRICE(f); TO(f, 14, 25); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-join");
    RPC_OK(f, "card_del", "{\"id\":\"c-join\",\"why\":\"moved\"}"); CHECK_INT(OV(f), PN_OV_NONE); CHECK(pn_card_find(f->c, "c-join") == NULL);
    CHECK_INT(fake_push_n(f, "card_ack"), 0);
    RPC_OK(f, "card_del", "{\"id\":\"c-join\"}"); RPC_OK(f, "card_del", "{\"id\":\"c-never\"}");
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); CHECK_INT(BOX(f)->n, 0); CHECK_STR(BOX(f)->empty, "还没有处理过的消息");
    RPC_OK(f, "card_del", "{\"id\":\"c-price\",\"why\":\"done_on_phone\"}"); CHECK_INT(BOX(f)->n, 1); CHECK_STR(BOX(f)->rows[0].sub, "在手机上办了");
    CHECK_INT(pn_card_done_today(f->c), 0); CHECK_INT(fake_push_n(f, "card_ack"), 0);
    PUT_PRICE(f); CHECK_INT(pn_card_count(f->c), 0);                               /* 办过的不再出来 */
    PUT_JOIN(f); CHECK_INT(pn_card_count(f->c), 1);                                /* 撤掉的可以再推 */
    fake_free(f);
}

PN_TEST(postponed_meeting_reminds_again)
{
    fake_t *f = up(); PUT_JOIN(f); TO(f, 14, 25); fake_run(f, 2000); pn_card_answer(f->c, "c-join", PNE_CARD_KEY_LATER, PNE_VIA_KEY, NULL);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);
    PUT(f, "c-join", "join", 0, AT(15, 25), AT(15, 40), 2, JOIN_KEYS); CHECK_INT(pn_card_count(f->c), 0); CHECK(!HOME(f)->has_card);
    TO(f, 15, 25); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 2); CHECK(HOME(f)->has_card);
    PUT(f, "c-join", "join", 0, AT(15, 26), AT(15, 50), 3, JOIN_KEYS); PUT(f, "c-join", "join", 0, AT(15, 20), AT(15, 50), 4, JOIN_KEYS);
    fake_run(f, 120000); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 3);     /* 往后挪了算新的一次，往前挪不算 */
    fake_free(f);
}

PN_TEST(stale_and_duplicate_revisions)
{
    fake_t *f = up(); PUT(f, "c-1", "info", 1, AT(14, 0), 0, 5, "\"pill\":\"五\",\"title\":\"五\",\"yes\":\"好\""); int n = f->sv.fx[PN_HAP_SOFT];
    PUT(f, "c-1", "info", 1, AT(14, 0), 0, 4, "\"pill\":\"四\",\"title\":\"四\",\"yes\":\"好\""); CHECK_STR(pn_card_find(f->c, "c-1")->pill, "五");
    PUT(f, "c-1", "info", 1, AT(14, 0), 0, 5, "\"pill\":\"又五\",\"title\":\"又五\",\"yes\":\"好\"");
    CHECK_STR(pn_card_find(f->c, "c-1")->pill, "五");
    PUT(f, "c-1", "info", 1, AT(14, 0), 0, 6, "\"pill\":\"六\",\"title\":\"六\",\"yes\":\"好\""); CHECK_STR(pn_card_find(f->c, "c-1")->pill, "六");
    CHECK_STR(HOME(f)->pill, "六"); fake_run(f, 20000); CHECK_INT(f->sv.fx[PN_HAP_SOFT], n);
    const char *e; cJSON *r = fake_rpc(f, "card_list", NULL, &e); CHECK_STR(e, "ok"); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(r, "ids")), 1);
    cJSON_Delete(r);
    fake_free(f);
}

/* ==================== 过期、跨天、时间往回跳 ==================== */

PN_TEST(expires_into_missed)
{
    fake_t *f = up(); PUT_JOIN(f); PUT_RIDE(f); TO(f, 14, 39); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-join"); CHECK_INT(OV(f), PN_OV_CARD);
    TO(f, 14, 40); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(fake_push_n(f, "card_ack"), 1);
    ACK_IS(f, 0, "c-join", "expire", "auto");
    fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); REQUIRE(BOX(f)->n == 2); CHECK_INT(BOX(f)->rows[0].sect, 1); CHECK_STR(BOX(f)->rows[1].id, "c-join");
    CHECK_INT(BOX(f)->rows[1].sect, 2); CHECK_STR(BOX(f)->rows[1].sub, "14:30 的会已经开始，没来得及处理"); CHECK_STR(BOX(f)->rows[1].btn, "");
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-join"); CHECK_INT(OV(f), PN_OV_NONE); fake_in(f, PN_IN_CARD_YES, 0, 0, "c-join"); CHECK_INT(f->sv.n_act, 0);
    CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(pn_card_answer(f->c, "c-join", PNE_CARD_KEY_YES, PNE_VIA_VOICE, NULL), PN_E_STATE);
    fake_run(f, 3600000); CHECK_INT(fake_push_n(f, "card_ack"), 1);                                      /* 只告诉手机一次 */
    TO(f, 19, 20); CHECK_INT(BOX(f)->n, 2); CHECK_STR(BOX(f)->rows[0].id, "c-ride"); CHECK_STR(BOX(f)->rows[0].sub, "该出发的时间过了，没叫车");
    CHECK_INT(BOX(f)->rows[0].sect, 2); CHECK_STR(BOX(f)->empty, "现在没有要你决定的事");
    fake_run(f, (AT(24, 0) - AT(19, 20) + 1) * 1000); CHECK_INT(BOX(f)->n, 0); CHECK(pn_card_find(f->c, "c-join") == NULL);      /* 过了零点不再列 */
    fake_free(f);
}

PN_TEST(count_resets_at_midnight)
{
    fake_t *f = up(); PUT_PRICE(f); fake_run(f, 1000); f->sv.sheet = PN_SHEET_MID; pn_card_result(f->c, "c-price", "已在飞猪打开", true);
    fake_settle(f); CHECK_INT(pn_card_done_today(f->c), 1);
    fake_run(f, (AT(23, 59) - AT(14, 5)) * 1000); CHECK_INT(pn_card_done_today(f->c), 1); fake_run(f, 61000); CHECK_INT(pn_card_done_today(f->c), 0);
    CHECK_HAS(HOME(f)->meta, "往上拉看今天的对话"); CHECK(strstr(HOME(f)->meta, "办了") == NULL);
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); CHECK_INT(BOX(f)->n, 0);
    pn_card_result(f->c, "c-price", "没打开", false); CHECK_INT(pn_card_done_today(f->c), 0);              /* 昨天的事今天才有结果：不动今天的数 */
    fake_free(f);
}

PN_TEST(clock_set_back)
{
    fake_t *f = up(); PUT_JOIN(f); PUT_PRICE(f); TO(f, 14, 25); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 2);
    fake_time(f, 2026, 11, 26, 14, 10); CHECK_INT(pn_card_count(f->c), 1);                               /* 又没到点了：收回去 */
    fake_run(f, 16 * 60000); CHECK_INT(pn_card_count(f->c), 2); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 2);      /* 再到点也不重复提醒 */
    fake_time(f, 2026, 11, 26, 14, 41); CHECK_INT(fake_push_n(f, "card_ack"), 1); fake_time(f, 2026, 11, 26, 14, 30);
    CHECK_INT(pn_card_count(f->c), 2); fake_time(f, 2026, 11, 26, 14, 42); CHECK_INT(fake_push_n(f, "card_ack"), 1);      /* 来回跳也只报一次过期 */
    pn_card_result(f->c, "c-price", NULL, true); CHECK_INT(pn_card_done_today(f->c), 1);
    fake_time(f, 2026, 11, 25, 14, 0); CHECK_INT(pn_card_done_today(f->c), 0);
    CHECK(pn_card_find(f->c, "c-join") != NULL);      /* 换到昨天：今天的数不作数 */
    fake_free(f);
}

PN_TEST(no_clock_no_reminder)
{
    fake_t *f = fake_new(NULL); f->epoch_ok = false; fake_boot(f, PN_BOOT_POWER_ON);
    PUT_JOIN(f); PUT_PLAIN(f, "c-any", 1, 0, 0); CHECK_INT(pn_card_count(f->c), 1);
    CHECK_STR(pn_card_top(f->c)->id, "c-any");       /* 不挑时间的照出 */
    int n = f->sv.fx[PN_HAP_SOFT]; fake_run(f, 3600000); CHECK_INT(f->sv.fx[PN_HAP_SOFT], n); CHECK_INT(fake_push_n(f, "card_ack"), 0);
    f->sv.sheet = PN_SHEET_MID; LEFT(f); ACK_IS(f, 0, "c-any", "yes", "key"); CHECK_INT(pn_jn(fake_push(f, "card_ack", 0), "at", -1), 0);
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); CHECK_INT(BOX(f)->n, 1); fake_in(f, PN_IN_HOME, 0, 0, NULL);
    PUT_PRICE(f); pn_card_result(f->c, "c-price", NULL, true); CHECK_INT(pn_card_done_today(f->c), 1); fake_run(f, 10000);
    fake_time(f, 2026, 11, 26, 14, 26); CHECK_INT(f->sv.fx[PN_HAP_SOFT], n + 1); CHECK_STR(HOME(f)->card_id, "c-join");
    CHECK_INT(pn_card_done_today(f->c), 1);       /* 对上时了：该提醒的马上提醒，办过的不清 */
    fake_free(f);
}

/* ==================== 设置、绑定 ==================== */

PN_TEST(switched_off_kind_stays_out)
{
    fake_t *f = up(); f->sv.set.push_join = false; PUT_JOIN(f); TO(f, 14, 26); CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 0);
    fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); CHECK_INT(BOX(f)->n, 0); fake_in(f, PN_IN_HOME, 0, 0, NULL);
    f->sv.set.push_join = true; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); fake_settle(f); CHECK_INT(pn_card_count(f->c), 1);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);
    f->sv.set.push_join = false; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); fake_settle(f); CHECK(!HOME(f)->has_card);
    for (int i = 0; i < 3; i++) {
        f->sv.set.push_ride = f->sv.set.push_price = f->sv.set.push_todo = i & 1; CHECK_INT(pn_card_kind_on(f->c, PNE_CARD_KIND_RIDE), i & 1);
        CHECK_INT(pn_card_kind_on(f->c, PNE_CARD_KIND_PRICE), i & 1); CHECK_INT(pn_card_kind_on(f->c, PNE_CARD_KIND_TODO), i & 1);
        CHECK(pn_card_kind_on(f->c, PNE_CARD_KIND_INFO));
    }
    fake_free(f);
}

PN_TEST(unbound_is_silent)
{
    fake_t *f = up(); f->sv.bound = false; pn_bus(f->c, PN_BUS_BOUND, 0, NULL); PUT_JOIN(f); TO(f, 14, 26); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 0);
    CHECK_INT(OV(f), PN_OV_NONE); CHECK(!HOME(f)->has_card); CHECK_HAS(HOME(f)->info, "还没绑定手机");
    fake_free(f);
}

/* ==================== 消息页 ==================== */

PN_TEST(inbox_sections)
{
    fake_t *f = up(); TO(f, 14, 6); PUT_JOIN(f); PUT_RIDE(f); PUT_PRICE(f); fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL);
    const pn_inbox_vm_t *b = BOX(f); REQUIRE(b->n == 3);
    CHECK_STR(b->rows[0].id, "c-price"); CHECK_INT(b->rows[0].sect, 0); CHECK_STR(b->rows[0].tag, "今天");
    CHECK_STR(b->rows[0].title, "周五去上海还没订票"); CHECK_STR(b->rows[0].sub, "飞猪 · 途牛 · 同程"); CHECK_STR(b->rows[0].btn, "看方案");
    CHECK_INT(b->rows[0].icon, PN_IC_PLANE);
    CHECK_STR(b->rows[1].id, "c-join"); CHECK_INT(b->rows[1].sect, 1); CHECK_STR(b->rows[1].sub, "14:25 提醒你 · 会前 5 分钟");
    CHECK_STR(b->rows[2].id, "c-ride"); CHECK_STR(b->rows[2].sub, "18:10 提醒你 · 按路上时间算好出发点"); CHECK_STR(b->rows[2].btn, "");
    CHECK_STR(b->empty, ""); CHECK_STR(b->done_line, "还没有处理过的");
    CHECK(!LEFT(f)); CHECK(!RIGHT(f));                                             /* 这一页没有主按钮 */
    rec(f, true); CHECK_STR(row_of(f, "c-join")->sub, "开会中 · 散会后再提醒你");
    CHECK_STR(row_of(f, "c-ride")->sub, "18:10 提醒你 · 按路上时间算好出发点"); rec(f, false);
    /* 到点的排前面：按截止时间，离现在近的先 */
    TO(f, 18, 11); CHECK_STR(b->rows[0].id, "c-ride"); CHECK_STR(b->rows[0].btn, "看估价"); CHECK_STR(b->rows[1].id, "c-price");
    CHECK_STR(b->rows[2].id, "c-join"); CHECK_INT(b->rows[2].sect, 2);
    /* 行尾小钮直接办；点行只是打开 */
    if (OV(f)) RIGHT(f);
    fake_in(f, PN_IN_CARD_YES, 0, 0, "c-ride"); CHECK_INT(f->sv.n_ride_open, 1); pn_ov_close(f->c); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-price");
    CHECK_STR(CARD(f)->id, "c-price"); CHECK_INT(f->sv.n_price_open, 0); RIGHT(f);
    pn_card_answer(f->c, "c-price", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL); fake_settle(f); CHECK_STR(b->done_line, "处理过 1 条 · 可回看");
    /* 没连手机时按小钮：把卡打开，说清楚为什么 */
    phone(f, false); fake_in(f, PN_IN_CARD_YES, 0, 0, "c-ride"); CHECK_INT(OV(f), PN_OV_CARD);
    CHECK_STR(CARD(f)->body, "手机没连上，叫不了车。连上以后再按一次"); RIGHT(f);
    TO(f, 19, 0); CHECK_STR(b->empty, "手机没连上，先不推建议"); fake_in(f, PN_IN_CARD_YES, 0, 0, "c-gone"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, ""); CHECK_INT(OV(f), PN_OV_NONE);
    fake_free(f);
}

PN_TEST(inbox_join_button_does_it)
{
    fake_t *f = up(); PUT_JOIN(f); TO(f, 14, 25); fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); CHECK_STR(BOX(f)->rows[0].tag, "现在");
    CHECK_STR(BOX(f)->rows[0].btn, "加入会议"); CHECK_INT(BOX(f)->rows[0].tone, PN_TONE_ACCENT);
    fake_in(f, PN_IN_CARD_YES, 0, 0, "c-join"); CHECK_INT(f->sv.n_act, 1); CHECK_INT(BOX(f)->n, 0); ACK_IS(f, 0, "c-join", "yes", "touch");
    fake_free(f);
}

/* ==================== 坏参数 ==================== */

PN_TEST(bad_cards)
{
    fake_t *f = up(); static const struct { const char *js, *err; } T[] = {
        { "{}", "bad_field:card" }, { "{\"card\":7}", "bad_field:card" }, { "{\"card\":{}}", "bad_field:card" }, { "{\"card\":null}", "bad_field:card" },
    };
    for (int i = 0; i < (int)PN_ARRAY_LEN(T); i++) RPC_ERR(f, "card_put", T[i].js, T[i].err);
    static const struct { const char *id, *kind; long long show, expire; const char *keys; } B[] = {
        { "", "info", AT(14, 0), 0, PLAIN_KEYS }, { "a/b", "info", AT(14, 0), 0, PLAIN_KEYS }, { "../x", "info", AT(14, 0), 0, PLAIN_KEYS },
        { "0123456789012345678901234567890123456789", "info", AT(14, 0), 0, PLAIN_KEYS },
        { "ck-1", "info", AT(14, 0), 0, PLAIN_KEYS }, { "rm-td-1", "todo", AT(14, 0), 0, PLAIN_KEYS },                             /* 背夹自己的编号不许冒用 */
        { "c-1", "info", -5, 0, PLAIN_KEYS }, { "c-1", "info", 12345, 0, PLAIN_KEYS }, { "c-1", "info", AT(14, 0) * 1000, 0, PLAIN_KEYS }, { "c-1", "info", AT(14, 0) + 500 * 86400LL, 0, PLAIN_KEYS },
        { "c-1", "info", AT(14, 0), AT(14, 0), PLAIN_KEYS }, { "c-1", "info", AT(14, 0), AT(13, 0), PLAIN_KEYS }, { "c-1", "info", 0, -1, PLAIN_KEYS },
        { "c-1", "info", AT(14, 0), 0, "\"due_at\":99,\"pill\":\"x\",\"title\":\"x\",\"yes\":\"x\"" },
        { "c-1", "info", AT(14, 0), 0, "\"pill\":\"\",\"title\":\"\",\"yes\":\"x\"" },
        { "c-1", "info", AT(14, 0), 0, "\"pill\":\"x\",\"title\":\"x\"" },
        { "c-1", "info", AT(14, 0), 0, PLAIN_KEYS ",\"ref\":\"../../etc\"" }, { "c-1", "info", AT(14, 0), 0, "\"pill\":7,\"title\":\"x\",\"yes\":\"x\"" },
    };
    for (int i = 0; i < (int)PN_ARRAY_LEN(B); i++) {
        RPC_ERR(f, "card_put", card_js(B[i].id, B[i].kind, 1, B[i].show, B[i].expire, 1, B[i].keys), "bad_field:card");
        if (pn_card_count(f->c)) { printf("  第 %d 条坏卡收进来了\n", i); CHECK(false); break; }
    }
    CHECK_INT(fake_trace_n(f, PN_T_CARD_RECV), (int)(PN_ARRAY_LEN(T) + PN_ARRAY_LEN(B)));
    for (int i = 0; i < f->sv.n_trace; i++) if (f->sv.trace[i].code == PN_T_CARD_RECV) { CHECK(!f->sv.trace[i].ok); CHECK_INT(f->sv.trace[i].a, PN_E_ARG); }
    RPC_ERR(f, "card_del", "{}", "bad_field:id"); RPC_ERR(f, "card_del", "{\"id\":\"a b\"}", "bad_field:id");
    RPC_ERR(f, "card_del", "{\"id\":\"\"}", "bad_field:id");
    RPC_ERR(f, "card_del", "{\"id\":\"0123456789012345678901234567890123456789\"}", "bad_field:id");
    pn_m_card_t m = own("ck-1", PNE_CARD_KIND_STORAGE, 0, "", "去看看", ""); pn_card_put(f->c, &m);
    RPC_ERR(f, "card_del", "{\"id\":\"ck-1\"}", "bad_field:id"); CHECK(pn_card_find(f->c, "ck-1") != NULL);
    const char *e; cJSON *r = fake_rpc(f, "card_list", NULL, &e); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(r, "ids")), 0);
    cJSON_Delete(r);       /* 背夹自己的不报给手机 */
    RPC_ERR(f, "card_put", card_js("ck-1", "storage", 1, 0, 0, 99, PLAIN_KEYS), "bad_field:card");
    fake_free(f);
}

PN_TEST(lenient_where_it_should_be)
{
    fake_t *f = up();
    PUT(f, "c-1", "hologram", 1, 0, 0, 1, PLAIN_KEYS ",\"new_field\":{\"a\":[1,2]}"); REQUIRE(pn_card_find(f->c, "c-1") != NULL);
    CHECK_INT(pn_card_find(f->c, "c-1")->kind, PNE_CARD_KIND_INFO);      /* 新版 App 的新种类、新字段：当普通提示 */
    PUT(f, "c-2", "ride", 1, 0, 0, 1, PLAIN_KEYS ",\"chips\":null,\"facts\":null,\"tl\":null"); CHECK_INT(pn_card_find(f->c, "c-2")->n_chips, 0);
    PUT(f, "c-3", "price", 1, 0, 0, 1, PLAIN_KEYS ",\"tl\":[{\"at\":1,\"label\":\"a\"},{\"at\":2,\"label\":\"b\"},{\"at\":3,\"label\":\"c\"},{\"at\":4,\"label\":\"d\"}],"
        "\"chips\":[{\"key\":\"a\",\"label\":\"a\"},{\"key\":\"b\",\"label\":\"b\"},{\"key\":\"c\",\"label\":\"c\"},{\"key\":\"d\",\"label\":\"d\"},{\"key\":\"e\",\"label\":\"e\"}]");
    CHECK_INT(pn_card_find(f->c, "c-3")->n_tl, 3); CHECK_INT(pn_card_find(f->c, "c-3")->n_chips, 4); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-3");
    CHECK_INT(CARD(f)->n_tl, 3); CHECK_INT(CARD(f)->n_chips, 4);
    /* 又长又全是汉字的标题：截到整字 */
    char keys[2600] = "\"yes\":\"好\",\"pill\":\""; for (int i = 0; i < 200; i++) strcat(keys, "字"); strcat(keys, "\",\"title\":\"");
    for (int i = 0; i < 200; i++) strcat(keys, "题"); strcat(keys, "\"");
    PUT(f, "c-4", "info", 0, 0, 0, 1, keys); CHECK_INT(strlen(pn_card_find(f->c, "c-4")->pill) % 3, 0);
    CHECK(strlen(pn_card_find(f->c, "c-4")->title) >= 93);
    fake_free(f);
}

PN_TEST(full_house)
{
    fake_t *f = up(); char id[16]; PUT_PLAIN(f, "c-done", 1, AT(14, 0), 0); pn_card_answer(f->c, "c-done", PNE_CARD_KEY_YES, PNE_VIA_KEY, NULL);
    for (int i = 0; i < PN_MAX_CARDS; i++) { snprintf(id, sizeof id, "c-%02d", i); PUT_PLAIN(f, id, 1, AT(20, 0), AT(21, 0) + i * 60); }
    /* 处理过的又来新的一版，可是满了收不下：「已处理」里那条还在 */
    RPC_ERR(f, "card_put", card_js("c-done", "info", 1, AT(15, 0), 0, 2, PLAIN_KEYS), "no_space"); fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); REQUIRE(BOX(f)->n == 1); CHECK_STR(BOX(f)->rows[0].id, "c-done");
    RPC_ERR(f, "card_put", card_js("c-more", "info", 0, AT(14, 0), 0, 1, PLAIN_KEYS), "no_space"); CHECK_INT(pn_card_count(f->c), 0);
    PUT(f, "c-03", "info", 0, AT(14, 0), AT(21, 0), 2, PLAIN_KEYS); CHECK_INT(pn_card_count(f->c), 1);      /* 满了也能更新已有的 */
    const char *e; cJSON *r = fake_rpc(f, "card_list", NULL, &e); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(r, "ids")), PN_MAX_CARDS);
    cJSON_Delete(r);
    fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); CHECK_INT(BOX(f)->n, PN_MAX_CARDS);
    TO(f, 21, 5); PUT_PLAIN(f, "c-more", 1, AT(21, 5), 0); CHECK(pn_card_find(f->c, "c-more") != NULL); CHECK(pn_card_find(f->c, "c-00") == NULL);
    CHECK(pn_card_find(f->c, "c-01") != NULL); CHECK_INT(BOX(f)->n, PN_MAX_CARDS);      /* 先挤掉最早错过的 */
    /* 已处理的也有上限，留最近的 */
    for (int i = 0; i < 40; i++) {
        snprintf(id, sizeof id, "d-%02d", i); RPC_OK(f, "card_del", "{\"id\":\"c-more\"}"); PUT_PLAIN(f, "c-more", 1, AT(21, 5), 0);
        pn_card_answer(f->c, "c-more", PNE_CARD_KEY_YES, PNE_VIA_KEY, NULL); fake_run(f, 10); PUT_PLAIN(f, id, 1, AT(21, 5), 0);
        pn_card_answer(f->c, id, PNE_CARD_KEY_YES, PNE_VIA_KEY, NULL); fake_settle(f);
    }
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); CHECK_INT(BOX(f)->n, CARD_DONE_MAX); CHECK_STR(BOX(f)->rows[0].id, "d-39");
    fake_free(f);
}
PN_MAIN()
