/*
 * 推送卡的边角：别的模块收没收到通知、按错了、几张连着来、条件还没回话时又出别的事、手机和背夹都出卡、
 * 说过「知道了」以后、时间的边界、存到一半断电。正常路径在 test_card.c。
 */
#include "home_util.h"

#define FX(f, h) ((f)->sv.fx[PN_HAP_##h])
#define DAY 86400
#define ASK(f, id, key) pn_card_answer((f)->c, (id), PNE_CARD_KEY_##key, PNE_VIA_TOUCH, NULL)

/* 占用日程模块的位置，听「卡变了」的通知 */
static int n_told; static char last_told[PN_S_ID];
static void spy(pn_core_t *c, void *st, const pn_bus_t *b) { if (b->id == PN_BUS_CARD) { n_told++; PN_COPY(last_told, b->s); } }
const pn_module_t pn_mod_agenda = { .name = "agenda", .on_bus = spy };

static int told(fake_t *f) { fake_settle(f); int n = n_told; n_told = 0; return n; }
static const pn_row_vm_t *app(fake_t *f, const char *id) { for (int i = 0; i < LIST(f)->n; i++) if (!strcmp(LIST(f)->rows[i].id, id)) return &LIST(f)->rows[i]; return NULL; }

/* ==================== 告诉别的模块 ==================== */

PN_TEST(others_are_told)
{
    fake_t *f = up(); told(f);
    PUT_PRICE(f); CHECK(told(f) > 0); CHECK_STR(last_told, "c-price");
    CHECK_INT(ASK(f, "c-price", LATER), PN_OK); CHECK_INT(told(f), 1);
    pn_card_result(f->c, "c-price", "已在飞猪打开", true); CHECK_INT(told(f), 1);
    pn_card_result(f->c, "c-price", "改成携程了", true); CHECK_INT(told(f), 1);
    /* 安静时到点：不提醒，但攒着几件、角标、总览都要马上跟着变 */
    PUT_JOIN(f); dnd(f, true); told(f);
    fake_run(f, AT(14, 25) * 1000 - f->epoch - 1); CHECK_INT(told(f), 0); CHECK_STR(HOME(f)->pill, "先不打扰");
    fake_run(f, 30); CHECK_INT(told(f), 1); CHECK_STR(HOME(f)->pill, "攒着 1 件"); CHECK_INT(FX(f, SOFT), 1); fake_run(f, 50000); CHECK_INT(told(f), 0);
    fake_free(f);
}

PN_TEST(overview_follows)
{
    fake_t *f = up(); fake_in(f, PN_IN_GO, PN_PG_APPS, 0, NULL); REQUIRE(app(f, "ride") != NULL); CHECK_STR(app(f, "ride")->sub, "滴滴 · 高德算路程");
    PUT_RIDE(f); CHECK_STR(app(f, "ride")->sub, "18:10 提醒你");
    RPC_OK(f, "card_del", "{\"id\":\"c-ride\"}"); CHECK_STR(app(f, "ride")->sub, "滴滴 · 高德算路程");
    fake_free(f);
}

/* ==================== 提醒 ==================== */

PN_TEST(dimmed_screen_still_counts_as_lit)
{
    fake_t *f = up(); PUT_JOIN(f); fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL); screen(f, PN_SCR_DIM);
    TO(f, 14, 25); CHECK_INT(pn_page(f->c), PN_PG_AGENDA); CHECK_INT(OV(f), PN_OV_CARD);
    screen(f, PN_SCR_DIM); CHECK_INT(OV(f), PN_OV_CARD);                             /* 变暗不算熄屏，弹层留着 */
    RIGHT(f); pn_ov_open(f->c, PN_OV_CC); PUT_PLAIN(f, "c-2", 0, AT(14, 0), 0); fake_run(f, 10000);
    CHECK_INT(FX(f, SOFT), 1); CHECK_INT(OV(f), PN_OV_CC);                          /* 有弹层就等，变暗也一样 */
    fake_free(f);
}

PN_TEST(leftover_overlay_is_closed_when_dark)
{
    fake_t *f = up(); PUT_JOIN(f); pn_ov_open(f->c, PN_OV_CC); screen(f, PN_SCR_OFF);
    TO(f, 14, 25); CHECK_INT(FX(f, SOFT), 1); CHECK_INT(OV(f), PN_OV_NONE); CHECK(HOME(f)->has_card);
    CHECK(f->sv.trace[f->sv.n_trace - 1].ok); CHECK_INT(f->sv.trace[f->sv.n_trace - 1].a, 1);      /* 1 = 亮屏 */
    /* 刚升起来的一秒内，按下去的多半是冲着黑屏去的 */
    LEFT(f); CHECK_INT(f->sv.n_act, 0); CHECK_INT(FX(f, EDGE), 1);
    fake_free(f);
}

PN_TEST(already_looking_at_it)
{
    fake_t *f = up(); PUT_JOIN(f); TO(f, 14, 24); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-join"); CHECK_HAS(CARD(f)->hint, "右键 × 关上");
    TO(f, 14, 25); CHECK_INT(FX(f, SOFT), 1); CHECK_INT(OV(f), PN_OV_CARD); CHECK_HAS(CARD(f)->hint, "右键 × 先放着");
    rec(f, true); CHECK_INT(OV(f), PN_OV_CARD); rec(f, false);                       /* 是他自己点开的，不替他收 */
    RIGHT(f); ACK_IS(f, 0, "c-join", "later", "key"); fake_run(f, 60000); CHECK_INT(FX(f, SOFT), 1);
    fake_free(f);
}

PN_TEST(opened_while_held)
{
    for (int how = 0; how < 2; how++) {
        fake_t *f = up(); rec(f, true); PUT_PRICE(f); fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); fake_run(f, 2000);
        if (how) { fake_in(f, PN_IN_CARD_YES, 0, 0, "c-price"); CHECK_INT(f->sv.n_price_open, 1); } else fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-price");
        fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); fake_run(f, 2000); fake_reboot(f);
        rec(f, false); fake_run(f, 30000); CHECK_INT(FX(f, SOFT), 0);               /* 攒着的时候他自己看过了，散会不再提醒；重启也记得 */
        fake_free(f);
    }
}

PN_TEST(held_then_moved)
{
    fake_t *f = up(); rec(f, true); PUT_PLAIN(f, "c-1", 1, AT(14, 10), 0); TO(f, 14, 20);
    PUT(f, "c-1", "info", 1, AT(14, 40), 0, 2, PLAIN_KEYS); TO(f, 14, 45); rec(f, false); fake_run(f, 5000);
    CHECK_INT(FX(f, SOFT), 1); const int late = f->sv.trace[f->sv.n_trace - 1].b;
    CHECK(late >= 300 && late <= 306);       /* 从 14:40 算起，不从 14:10 */
    fake_free(f);
}

PN_TEST(gaps_between_reminders)
{
    /* 他动了手，下一张马上来 */
    static const struct { const char *keys; uint8_t key; int64_t wait; } T[] = {
        { PLAIN_KEYS, PNE_CARD_KEY_YES, 0 }, { PLAIN_KEYS, PNE_CARD_KEY_NO, 0 }, { PLAIN_KEYS, PNE_CARD_KEY_LATER, 0 },
        { PLAIN_KEYS ",\"yes_run\":\"open_phone\"", PNE_CARD_KEY_YES, 7900 },       /* 打开了别的画面：让他先看完 */
    };
    for (int i = 0; i < (int)PN_ARRAY_LEN(T); i++) {
        fake_t *f = up(); PUT(f, "c-a", "info", 0, AT(14, 10), 0, 1, T[i].keys); PUT_PLAIN(f, "c-b", 1, AT(14, 10), 0); TO(f, 14, 10);
        CHECK_INT(FX(f, SOFT), 1);
        fake_run(f, 2000); pn_card_answer(f->c, "c-a", T[i].key, PNE_VIA_TOUCH, NULL); fake_settle(f);
        if (T[i].wait) { CHECK_INT(FX(f, SOFT), 1); fake_run(f, T[i].wait); CHECK_INT(FX(f, SOFT), 1); fake_run(f, 200); }
        CHECK_INT(FX(f, SOFT), 2); fake_free(f);
    }
    /* 背夹自己的待办提醒也一样；熄了屏就隔一会儿再亮 */
    fake_t *f = up(); f->sv.n_todo = 1; PN_COPY(f->sv.todo[0].id, "td-1");
    pn_m_card_t m = own("rm-td-1", PNE_CARD_KIND_TODO, AT(14, 10), "td-1", "完成", "晚点再说"); m.pri = 0;
    pn_card_put(f->c, &m); PUT_PLAIN(f, "c-b", 1, AT(14, 10), 0); TO(f, 14, 10); fake_run(f, 2000); ASK(f, "rm-td-1", YES); fake_settle(f);
    CHECK_INT(FX(f, SOFT), 2);
    PUT_PLAIN(f, "c-d", 0, AT(14, 10), 0); fake_run(f, 7000); CHECK_INT(FX(f, SOFT), 2); screen(f, PN_SCR_OFF);
    fake_run(f, 7900); CHECK_INT(FX(f, SOFT), 2); fake_run(f, 200); CHECK_INT(FX(f, SOFT), 3);
    fake_free(f);
}

PN_TEST(list_moves_on_before_it_rings)
{
    /* 到了点，可刚提醒过别的、正开着弹层，还轮不到它响：消息页先把它挪上去，别还写着「今天 14:10 提醒你」 */
    fake_t *f = up(); PUT_PLAIN(f, "c-1", 1, AT(14, 10), 0); PUT_PLAIN(f, "c-2", 1, AT(14, 10) + 3, 0); fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL);
    TO(f, 14, 10); fake_run(f, 100); CHECK_INT(OV(f), PN_OV_CARD); CHECK_INT(FX(f, SOFT), 1); REQUIRE(BOX(f)->n == 2); CHECK_INT(row_of(f, "c-2")->sect, 1); told(f);
    fake_run(f, 3000); CHECK_INT(row_of(f, "c-2")->sect, 0); CHECK_INT(told(f), 1); CHECK_INT(FX(f, SOFT), 1); CHECK_STR(CARD(f)->id, "c-1"); CHECK_STR(CARD(f)->more, "还有 1 件");
    fake_free(f);
}

PN_TEST(more_urgent_one_shows_before_it_rings)
{
    fake_t *f = up(); PUT_PLAIN(f, "c-a", 1, AT(14, 10), 0); TO(f, 14, 10); fake_run(f, 2000); CHECK_STR(HOME(f)->card_id, "c-a");
    PUT(f, "c-b", "info", 0, AT(14, 10) + 4, 0, 1, PLAIN_KEYS); fake_run(f, 2100);
    CHECK_STR(HOME(f)->card_id, "c-b"); CHECK_INT(FX(f, SOFT), 1);                   /* 主页上马上换成更急的；振那一下还是隔开 */
    LEFT(f); CHECK_INT(pn_card_count(f->c), 2); fake_run(f, 4000); CHECK_INT(FX(f, SOFT), 2); CHECK_INT(OV(f), PN_OV_NONE);
    fake_free(f);
}

PN_TEST(guard_when_the_panel_comes_up)
{
    /* 散会 4 秒后才提醒。卡早就是眼前这张了，可面板刚升起来，这一下多半是冲着别的去的 */
    fake_t *f = up(); rec(f, true); PUT_JOIN(f); TO(f, 14, 26); rec(f, false); fake_run(f, 3900); CHECK_INT(FX(f, SOFT), 0); fake_run(f, 200);
    CHECK_INT(FX(f, SOFT), 1);
    int e = FX(f, EDGE); LEFT(f); CHECK_INT(f->sv.n_act, 0); CHECK_INT(FX(f, EDGE), e + 1); fake_run(f, 1000); LEFT(f); CHECK_INT(f->sv.n_act, 1);
    fake_free(f);
}

/* 没事的时候整机要睡得着：只排一个定时器，排到下一件事 */
PN_TEST(one_timer_to_the_next_thing)
{
    fake_t *f = up(); const card_t *s = pn_state(f->c, &pn_mod_card); CHECK(!s->t_pump.on);
    PUT_JOIN(f); CHECK(s->t_pump.on); CHECK_INT(s->t_pump.at - pn_now(f->c), 20 * 60000);
    PUT_PLAIN(f, "c-x", 1, AT(14, 30), AT(14, 35)); TO(f, 14, 33); fake_run(f, 20000); CHECK(OV(f) == PN_OV_CARD); RIGHT(f);
    CHECK_INT(s->t_pump.at - pn_now(f->c), AT(14, 35) * 1000 - f->epoch);          /* 接下来是 14:35 过期 */
    RPC_OK(f, "card_del", "{\"id\":\"c-join\"}"); RPC_OK(f, "card_del", "{\"id\":\"c-x\"}"); CHECK(!s->t_pump.on);
    fake_free(f);
}

/* ==================== 防误按 ==================== */

PN_TEST(guard_everywhere)
{
    fake_t *f = up(); PUT_PLAIN(f, "c-a", 0, AT(14, 0), 0); PUT_PLAIN(f, "c-b", 1, AT(14, 0), 0); fake_run(f, 20000); RIGHT(f);
    f->sv.sheet = PN_SHEET_MID; int e = FX(f, EDGE);
    /* 手机撤掉眼前这张，下一张顶上来 */
    RPC_OK(f, "card_del", "{\"id\":\"c-a\"}"); CHECK(LEFT(f)); CHECK_INT(pn_card_count(f->c), 1); CHECK_INT(FX(f, EDGE), e + 1);
    /* 背夹自己撤的也一样 */
    pn_m_card_t m = own("ck-1", PNE_CARD_KIND_STORAGE, 0, "", "去看看", ""); m.pri = 0; pn_card_put(f->c, &m); fake_run(f, 2000);
    pn_card_drop(f->c, "ck-1"); fake_settle(f);
    LEFT(f); CHECK_INT(pn_card_count(f->c), 1); CHECK_INT(FX(f, EDGE), e + 2);
    /* 弹层：自己弹出来的一秒内；两个键、条件都算 */
    fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL); PUT(f, "c-r", "ride", 0, AT(14, 0), 0, 1, RIDE_KEYS); fake_run(f, 8000);
    REQUIRE(OV(f) == PN_OV_CARD); CHECK_STR(CARD(f)->id, "c-r");
    fake_run(f, 2000); PUT(f, "c-r", "ride", 0, AT(14, 0), 0, 2, RIDE_KEYS); e = FX(f, EDGE); fake_push_clear(f);
    CHECK(LEFT(f)); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); fake_in(f, PN_IN_CHIP, 0, 0, NULL);
    CHECK_INT(FX(f, EDGE), e + 3); CHECK_INT(f->sv.n_ride_open, 0); CHECK_INT(pn_card_count(f->c), 2); CHECK_INT(fake_push_n(f, "card_ack"), 0);
    CHECK(!fake_gesture(f, PN_G_AI_DOWN, 0)); CHECK(!fake_gesture(f, PN_G_HOLD_LEFT, 1000));       /* 别的手势不归弹层管 */
    fake_free(f);
}

PN_TEST(guard_when_the_open_card_changes)
{
    /* 打开着的不是眼前那张，内容换了也要防 */
    fake_t *f = up(); PUT_PRICE(f); PUT_RIDE(f); fake_run(f, 2000); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-ride"); fake_run(f, 2000);
    PUT(f, "c-ride", "ride", 1, AT(18, 10), AT(19, 0), 2, RIDE_KEYS); int e = FX(f, EDGE);
    LEFT(f); CHECK_INT(f->sv.n_ride_open, 0); CHECK_INT(FX(f, EDGE), e + 1); fake_run(f, 1000); LEFT(f); CHECK_INT(f->sv.n_ride_open, 1);
    pn_ov_close(f->c);
    /* 换着看另一张：弹层没关过，字也要换 */
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-ride"); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-price"); CHECK_STR(CARD(f)->id, "c-price");
    /* 连上手机的那一刻，「知道了」变成「加入会议」 */
    RIGHT(f); PUT_JOIN(f); phone(f, false); TO(f, 14, 25); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-join"); fake_run(f, 2000);
    CHECK_STR(CARD(f)->yes.label, "知道了");
    phone(f, true); CHECK_STR(CARD(f)->yes.label, "加入会议"); e = FX(f, EDGE); LEFT(f); CHECK_INT(f->sv.n_act, 0); CHECK_INT(FX(f, EDGE), e + 1);
    /* 弹层开着，卡却没了（不该有，有也不能卡住） */
    fake_free(f); f = up(); pn_ov_open(f->c, PN_OV_CARD); CHECK(LEFT(f)); CHECK_INT(OV(f), PN_OV_NONE);
    pn_ov_open(f->c, PN_OV_CARD); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(OV(f), PN_OV_NONE);
    fake_free(f);
}

/* ==================== 拍板 ==================== */

PN_TEST(haptics_for_each_answer)
{
    fake_t *f = up(); f->sv.n_todo = 1; PN_COPY(f->sv.todo[0].id, "td-1");
    pn_m_card_t m = own("rm-td-1", PNE_CARD_KIND_TODO, AT(14, 0), "td-1", "完成", "晚点再说");
#define LAST(want) CHECK_INT(f->sv.last_fx, PN_HAP_##want)
    PUT_PLAIN(f, "c-1", 1, AT(14, 0), 0); ASK(f, "c-1", LATER); LAST(TICK); ASK(f, "c-1", YES); LAST(DONE);
    PUT_PLAIN(f, "c-2", 1, AT(14, 0), 0); fake_run(f, 9000); ASK(f, "c-2", NO); LAST(TICK);
    pn_card_put(f->c, &m); fake_run(f, 9000); ASK(f, "rm-td-1", NO); LAST(TICK); m.show_at = AT(14, 1); pn_card_put(f->c, &m); fake_run(f, 9000);
    ASK(f, "rm-td-1", YES); LAST(DONE);
    PUT_JOIN(f); TO(f, 14, 26); ASK(f, "c-join", YES); LAST(TICK);                  /* 交给手机了，还没办成 */
    PUT_RIDE(f); TO(f, 18, 11); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-ride"); fake_in(f, PN_IN_CHIP, 0, 0, NULL); f->sv.last_fx = PN_HAP_TICK;
    fake_in(f, PN_IN_CHIP, 1, 0, NULL); LAST(EDGE);
    f->sv.last_fx = PN_HAP_TICK; LEFT(f); LAST(EDGE);                                /* 条件没改好之前不办 */
    phone(f, false); f->sv.last_fx = PN_HAP_TICK; fake_run(f, 1000); fake_in(f, PN_IN_CHIP, 1, 0, NULL); LAST(EDGE);
    RIGHT(f); TO(f, 19, 1); f->sv.last_fx = PN_HAP_TICK; CHECK_INT(ASK(f, "c-ride", YES), PN_E_STATE); LAST(EDGE);       /* 过期了 */
    f->sv.last_fx = PN_HAP_TICK; fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-none"); LAST(EDGE);
    fake_free(f);
}

PN_TEST(words_left_behind)
{
    fake_t *f = up(); PUT_JOIN(f); TO(f, 14, 25); ASK(f, "c-join", YES); fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL);
    CHECK_INT(BOX(f)->rows[0].tone, PN_TONE_T2); CHECK_INT(BOX(f)->rows[0].icon, PN_IC_VIDEO);
    pn_card_result(f->c, "c-join", "", true); fake_settle(f); CHECK_STR(BOX(f)->rows[0].sub, "会议已在钉钉打开");        /* 没给话：用卡自带的 */
    pn_card_result(f->c, "c-join", "没打开", false); CHECK_INT(pn_card_done_today(f->c), 0); pn_card_result(f->c, "c-join", "又打开了", true);
    CHECK_INT(pn_card_done_today(f->c), 1);
    pn_card_result(f->c, "c-join", "又打开了", true); CHECK_INT(pn_card_done_today(f->c), 1);
    /* 提示卡的次钮写什么，留下的就是什么 */
    PUT(f, "c-i", "info", 2, AT(14, 0), 0, 1, "\"pill\":\"录音自己停了\",\"title\":\"录音自己停了\",\"yes\":\"看看\",\"no\":\"知道了\"");
    ASK(f, "c-i", NO); fake_settle(f);
    CHECK_STR(BOX(f)->rows[0].sub, "知道了"); CHECK_INT(BOX(f)->rows[0].tone, PN_TONE_T3);
    PUT(f, "c-j", "info", 2, AT(14, 0), 0, 1, "\"pill\":\"一\",\"title\":\"一\",\"yes\":\"好\""); ASK(f, "c-j", NO); fake_settle(f);
    CHECK_STR(BOX(f)->rows[0].sub, "不用了");
    /* 说了不叫车，又从「已处理」里叫了：算办了 */
    PUT_RIDE(f); TO(f, 18, 11); ASK(f, "c-ride", NO); fake_settle(f); CHECK_INT(BOX(f)->rows[0].tone, PN_TONE_T3);
    pn_card_result(f->c, "c-ride", NULL, true); fake_settle(f); CHECK_INT(BOX(f)->rows[0].tone, PN_TONE_T2);
    fake_free(f);
}

PN_TEST(ack_says_how_it_was_pressed)
{
    fake_t *f = up(); PUT_RIDE(f); TO(f, 18, 10); fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); fake_in(f, PN_IN_CARD_YES, 0, 0, "c-ride");
    CHECK_INT(f->sv.n_ride_open, 1);
    pn_card_result(f->c, "c-ride", "已叫车", true); ACK_IS(f, 0, "c-ride", "yes", "touch");
    PUT(f, "c-1", "join", 0, AT(18, 0), AT(18, 40), 1, JOIN_KEYS ",\"no_run\":\"ding_decline\"");
    pn_card_answer(f->c, "c-1", PNE_CARD_KEY_NO, PNE_VIA_KEY, NULL);
    CHECK_INT(f->sv.n_act, 1); CHECK_STR(f->sv.act[0].ref, "ev-1430"); CHECK_STR(f->sv.act[0].card_id, "c-1"); CHECK(f->sv.act_confirmed[0]);
    PUT(f, "c-2", "join", 0, AT(18, 0), AT(18, 40), 1, JOIN_KEYS ",\"no_run\":\"ding_decline\"");
    pn_card_answer(f->c, "c-2", PNE_CARD_KEY_NO, PNE_VIA_VOICE, NULL); CHECK(!f->sv.act_confirmed[1]);       /* 说话说的，不算按过确认 */
    fake_free(f);
}

PN_TEST(later_on_each_version)
{
    fake_t *f = up(); PUT_JOIN(f); TO(f, 14, 25); ASK(f, "c-join", LATER); ASK(f, "c-join", LATER); CHECK_INT(fake_push_n(f, "card_ack"), 1);
    PUT(f, "c-join", "join", 0, AT(14, 25), AT(14, 40), 2, JOIN_KEYS); ASK(f, "c-join", LATER); CHECK_INT(fake_push_n(f, "card_ack"), 2);
    CHECK_INT(pn_jn(fake_push(f, "card_ack", 1), "rev", 0), 2);
    fake_free(f);
}

/* 没连手机时按「办」：看一眼就完的照样算办完；要手机接着办的说清楚、卡留着 */
PN_TEST(offline_by_kind)
{
    static const struct { const char *kind, *run, *btn; bool done; } T[] = {
        { "info", "", "好", true }, { "todo", "", "好", true }, { "call", "", "好", false }, { "ota", "", "好", false }, { "price", "", "好", false }, { "info", "callback", "好", false },
        { "join", "", "知道了", false }, { "info", "ding_join", "知道了", false }, { "info", "ding_accept", "知道了", false },
    };
    for (int i = 0; i < (int)PN_ARRAY_LEN(T); i++) {
        fake_t *f = up(); char keys[200];
        snprintf(keys, sizeof keys, PLAIN_KEYS "%s%s%s", *T[i].run ? ",\"yes_run\":\"" : "", T[i].run, *T[i].run ? "\"" : "");
        PUT(f, "c-1", T[i].kind, 1, AT(14, 0), 0, 1, keys); phone(f, false); fake_push_clear(f); CHECK_STR(HOME(f)->yes.label, T[i].btn);
        ASK(f, "c-1", YES); fake_settle(f); CHECK_INT(pn_card_count(f->c), T[i].done ? 0 : 1); CHECK_INT(f->sv.n_act, 0);
        if (!T[i].done && !strcmp(T[i].btn, "好")) { CHECK_HAS(HOME(f)->info, "手机没连上"); CHECK_INT(fake_push_n(f, "card_ack"), 0); }
        fake_free(f);
    }
}

PN_TEST(known_before_due_still_reminds)
{
    /* 没连手机，会还没到点就点开看、按了「知道了」：只是看过。到点照样提醒，主页上要有它，不能光响一声 */
    fake_t *f = up(); PUT_JOIN(f); phone(f, false); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-join"); fake_run(f, 1100); CHECK_STR(CARD(f)->yes.label, "知道了"); LEFT(f); CHECK_INT(OV(f), PN_OV_NONE);
    TO(f, 14, 25); fake_run(f, 100); CHECK_INT(FX(f, SOFT), 1); CHECK_STR(HOME(f)->card_id, "c-join"); CHECK_STR(HOME(f)->yes.label, "知道了");
    fake_run(f, 1100); LEFT(f); CHECK_STR(HOME(f)->card_id, "");                          /* 到点以后再按，才是真的知道了 */
    fake_free(f);
}

PN_TEST(known_stays_known)
{
    fake_t *f = up(); PUT_JOIN(f); phone(f, false); TO(f, 14, 25); fake_run(f, 1000); LEFT(f); CHECK(!HOME(f)->has_card);
    fake_run(f, 2000); fake_reboot(f); fake_run(f, 100); CHECK(!HOME(f)->has_card); CHECK_INT(pn_card_count(f->c), 1);        /* 重启也记得 */
    phone(f, true); CHECK(HOME(f)->has_card); phone(f, false); CHECK(!HOME(f)->has_card); phone(f, true);
    CHECK(HOME(f)->has_card);      /* 又断了也不再问一遍 */
    CHECK_INT(FX(f, SOFT), 1);
    /* 改期了是新的一次 */
    PUT(f, "c-join", "join", 0, AT(15, 25), AT(15, 40), 2, JOIN_KEYS); phone(f, false); TO(f, 15, 25); CHECK(HOME(f)->has_card);
    CHECK_INT(FX(f, SOFT), 2);
    fake_free(f);
}

/* ==================== 条件 ==================== */

#define LUX_ON "\"pill\":\"该出发了\",\"title\":\"该出发了\",\"facts\":\"19:00 晚饭\",\"yes\":\"叫车\",\"no\":\"不用\",\"yes_run\":\"ride_estimate\"," \
    "\"chips\":[{\"key\":\"later10\",\"label\":\"晚 10 分钟出发\"},{\"key\":\"lux\",\"label\":\"换成专车\",\"sel\":true}]"
#define NOT_CHANGED "手机没回应，条件没改成"

PN_TEST(chip_waits_for_its_own_card)
{
    fake_t *f = up(); PUT_PRICE(f); PUT(f, "c-ride", "ride", 1, AT(14, 0), AT(19, 0), 1, LUX_ON); fake_run(f, 10000);
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-ride"); fake_run(f, 1000);
    /* 原来选着的点掉，手机没回话：恢复成选着的。等的时候来的是别的卡，不算回话 */
    fake_in(f, PN_IN_CHIP, 1, 0, NULL); CHECK(!CARD(f)->chips[1].sel); PUT(f, "c-price", "price", 1, AT(9, 0), AT(20, 0), 2, PRICE_KEYS);
    CHECK(!CARD(f)->yes.on);
    fake_run(f, 3100); CHECK(CARD(f)->chips[1].sel); CHECK(!CARD(f)->chips[0].sel); CHECK_STR(CARD(f)->body, NOT_CHANGED);
    /* 改好了以后才断线：那是改成了，别说没改成 */
    fake_run(f, 7000); fake_in(f, PN_IN_CHIP, 1, 0, NULL); PUT(f, "c-ride", "ride", 1, AT(14, 0), AT(19, 0), 2, RIDE_KEYS);
    CHECK(!CARD(f)->chips[1].sel);
    phone(f, false); CHECK(!CARD(f)->chips[1].sel); CHECK_HAS(CARD(f)->body, "鹿港小镇"); phone(f, true); fake_run(f, 2000);
    /* 等着的时候这张被撤了：别的卡马上就能点 */
    fake_in(f, PN_IN_CHIP, 0, 0, NULL); RPC_OK(f, "card_del", "{\"id\":\"c-ride\"}"); CHECK_INT(OV(f), PN_OV_NONE);
    CHECK_INT(pn_card_answer(f->c, "c-price", PNE_CARD_KEY_CHIP, PNE_VIA_TOUCH, "direct"), PN_OK); fake_settle(f);
    ACK_IS(f, -1, "c-price", "chip", "touch"); CHECK(HOME(f)->chips[0].sel);
    fake_run(f, 3100); CHECK(!HOME(f)->chips[0].sel); CHECK_STR(HOME(f)->info, NOT_CHANGED);
    /* 等着的时候撤的是别的卡：还是要等，没等到照样恢复 */
    PUT_PLAIN(f, "c-x", 2, AT(14, 0), 0); fake_run(f, 8000); CHECK_STR(CARD(f)->id, "c-x"); RIGHT(f); fake_run(f, 1000);
    fake_in(f, PN_IN_CHIP, 0, 0, NULL); CHECK(HOME(f)->chips[0].sel); RPC_OK(f, "card_del", "{\"id\":\"c-x\"}"); fake_run(f, 3100);
    CHECK(!HOME(f)->chips[0].sel);
    /* 推不出去：马上恢复 */
    while (f->sv.n_push < (int)PN_ARRAY_LEN(f->sv.push)) pn_push(f->c, cJSON_CreateObject(), PN_PUSH_KEEP, NULL, NULL);
    int v = f->violations; CHECK(pn_card_answer(f->c, "c-price", PNE_CARD_KEY_CHIP, PNE_VIA_TOUCH, "direct") < 0); fake_settle(f);
    CHECK(!HOME(f)->chips[0].sel); CHECK(HOME(f)->yes.on); f->violations = v;
    fake_free(f);
}

PN_TEST(notes_do_not_outlive_the_card)
{
    fake_t *f = up(); PUT(f, "c-ride", "ride", 1, AT(14, 0), AT(19, 0), 1, RIDE_KEYS); phone(f, false);
    ASK(f, "c-ride", YES); fake_settle(f); CHECK_HAS(HOME(f)->info, "叫不了车");
    PUT(f, "c-ride", "ride", 1, AT(14, 0), AT(19, 0), 2, RIDE_KEYS); CHECK_HAS(HOME(f)->info, "鹿港小镇");      /* 手机更新了：说明是说旧内容的 */
    ASK(f, "c-ride", YES); fake_settle(f); CHECK_HAS(HOME(f)->info, "叫不了车"); RPC_OK(f, "card_del", "{\"id\":\"c-ride\"}");
    PUT(f, "c-ride", "ride", 1, AT(14, 0), AT(19, 0), 3, RIDE_KEYS); CHECK_HAS(HOME(f)->info, "鹿港小镇");      /* 撤了又来：不带着上次的 */
    fake_free(f);
}

/* ==================== 收卡：哪些算新的一次 ==================== */

PN_TEST(rearm_only_for_a_later_future_time)
{
    fake_t *f = up(); PUT_PLAIN(f, "c-1", 1, AT(14, 0), 0); fake_run(f, 10000); CHECK_INT(FX(f, SOFT), 1);
    PUT(f, "c-1", "info", 1, AT(13, 0), 0, 2, PLAIN_KEYS); fake_run(f, 10000); CHECK_INT(FX(f, SOFT), 1);       /* 往前挪 */
    PUT(f, "c-1", "info", 1, AT(14, 4), 0, 3, PLAIN_KEYS); fake_run(f, 10000); CHECK_INT(FX(f, SOFT), 1);       /* 往后挪，可是也已经过了 */
    PUT(f, "c-1", "info", 1, AT(14, 20), 0, 4, PLAIN_KEYS); CHECK_INT(pn_card_count(f->c), 0); TO(f, 14, 20); CHECK_INT(FX(f, SOFT), 2);
    fake_free(f);
}

PN_TEST(answered_then_sent_again)
{
    fake_t *f = up(); PUT_JOIN(f); TO(f, 14, 25); fake_run(f, 5000); ASK(f, "c-join", YES);
#define AGAIN(rev, show, want) do { PUT(f, "c-join", "join", 0, (show), (show) + 900, (rev), JOIN_KEYS); CHECK_INT(pn_card_find(f->c, "c-join") != NULL, (want)); } while (0)
    AGAIN(1, AT(14, 25) + DAY, 0);                                                   /* 版本没变：还是那一张，别管时间写的什么 */
    AGAIN(2, AT(14, 25) + 5, 0);                                                     /* 正好是拍板的那一秒 */
    AGAIN(2, AT(16, 0), 1);                                                          /* 办过了、今天又有一次：是新的 */
    fake_free(f);
}

PN_TEST(expired_then_extended)
{
    fake_t *f = up(); PUT_PLAIN(f, "c-1", 1, AT(14, 0), AT(14, 10)); TO(f, 14, 11); CHECK_INT(fake_push_n(f, "card_ack"), 1);
    CHECK_INT(pn_card_count(f->c), 0);
    PUT(f, "c-1", "info", 1, AT(14, 0), AT(14, 20), 2, PLAIN_KEYS); CHECK_INT(pn_card_count(f->c), 1);
    TO(f, 14, 21); CHECK_INT(fake_push_n(f, "card_ack"), 2); ACK_IS(f, 1, "c-1", "expire", "auto");
    CHECK_INT(pn_jn(fake_push(f, "card_ack", 1), "rev", 0), 2);
    fake_free(f);
}

PN_TEST(done_list_after_one_comes_back)
{
    fake_t *f = up(); for (char i = 'a'; i <= 'c'; i++) { char id[4] = { 'c', '-', i, 0 }; PUT_PLAIN(f, id, 1, AT(14, 0), 0); ASK(f, id, NO); }
    PUT(f, "c-b", "info", 1, AT(9, 0) + DAY, 0, 2, PLAIN_KEYS); fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL);
    REQUIRE(BOX(f)->n == 2); CHECK_STR(BOX(f)->rows[0].id, "c-c"); CHECK_STR(BOX(f)->rows[1].id, "c-a");
    fake_free(f);
}

PN_TEST(limits_of_what_is_accepted)
{
    fake_t *f = up(); const long long now = f->epoch / 1000; char keys[64]; unsigned rev = 0;
#define TRY(show, keys, want) do { const char *e_; cJSON *r_ = fake_rpc(f, "card_put", card_js("c-1", "info", 1, (show), 0, ++rev, (keys)), &e_); CHECK_STR(e_, (want)); cJSON_Delete(r_); } while (0)
    TRY(PN_EPOCH_MIN, PLAIN_KEYS, "ok"); TRY(PN_EPOCH_MIN - 1, PLAIN_KEYS, "bad_field:card");
    TRY(now + 400LL * DAY, PLAIN_KEYS, "ok"); TRY(now + 400LL * DAY + 1, PLAIN_KEYS, "bad_field:card");
    snprintf(keys, sizeof keys, "\"pill\":\"\",\"title\":\"有标题\",\"yes\":\"好\""); TRY(AT(14, 0), keys, "ok"); CHECK_STR(HOME(f)->pill, "有标题");
    snprintf(keys, sizeof keys, "\"pill\":\"有短句\",\"title\":\"\",\"yes\":\"好\""); TRY(AT(14, 0), keys, "ok"); CHECK_STR(HOME(f)->say, "有短句");
    /* 同一个会手机发两张不同编号的：听手机的 */
    PUT(f, "cj-1", "join", 0, AT(14, 0), 0, 1, JOIN_KEYS); PUT(f, "cj-2", "join", 0, AT(14, 0), 0, 1, JOIN_KEYS); CHECK_INT(pn_card_count(f->c), 3);
    fake_free(f);
    f = fake_new(NULL); f->epoch_ok = false; fake_boot(f, PN_BOOT_POWER_ON); rev = 0; TRY(4102444800LL, PLAIN_KEYS, "ok");
    TRY(4102444801LL, PLAIN_KEYS, "bad_field:card");
    fake_free(f);
}

PN_TEST(received_trace_and_list)
{
    fake_t *f = up(); PUT_PLAIN(f, "c-1", 1, AT(14, 0), AT(14, 10)); CHECK_INT(f->sv.trace[f->sv.n_trace - 2].code, PN_T_CARD_RECV);
    CHECK_INT(f->sv.trace[f->sv.n_trace - 2].a, 1);
    TO(f, 14, 11); PUT_RIDE(f); CHECK_INT(f->sv.trace[f->sv.n_trace - 1].a, 1); PUT_JOIN(f); CHECK_INT(f->sv.trace[f->sv.n_trace - 1].a, 2);
    CHECK(f->sv.trace[f->sv.n_trace - 1].ok);      /* 过期的不算 */
    for (int want = 2; want >= 1; want--) {
        const char *e; cJSON *r = fake_rpc(f, "card_list", NULL, &e); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(r, "ids")), want);
        cJSON_Delete(r);
        RPC_OK(f, "card_del", "{\"id\":\"c-join\"}");
    }
    fake_free(f);
}

/* ==================== 背夹自己的卡 ==================== */

/* 照日程模块出的那张：没连手机，只有一颗「知道了」 */
static pn_m_card_t own_join(void)
{
    pn_m_card_t m = own("ck-1430", PNE_CARD_KIND_JOIN, AT(14, 25), "ev-1430", "知道了", "");
    m.pri = 0; m.due_at = AT(14, 30); m.expire_at = AT(14, 40);
    return m;
}
static fake_t *join_up(void) { fake_t *f = up(); pn_m_card_t m = own_join(); phone(f, false); pn_card_put(f->c, &m); TO(f, 14, 25); fake_run(f, 2000); return f; }

PN_TEST(phone_card_takes_over)
{
    /* 还没理它：换成手机的，不再响；字换了，一秒内不认键 */
    fake_t *f = join_up(); CHECK_INT(FX(f, SOFT), 1); CHECK_STR(HOME(f)->yes.label, "知道了"); CHECK_STR(HOME(f)->no.label, "");
    phone(f, true); CHECK_STR(HOME(f)->yes.label, "知道了"); fake_run(f, 2000); PUT_JOIN(f); CHECK_STR(HOME(f)->card_id, "c-join");
    CHECK_STR(HOME(f)->yes.label, "加入会议");
    LEFT(f); CHECK_INT(f->sv.n_act, 0); fake_run(f, 20000); CHECK_INT(FX(f, SOFT), 1); CHECK_INT(OV(f), PN_OV_NONE); LEFT(f);
    CHECK_INT(f->sv.n_act, 1); fake_free(f);
    /* 弹层里正看着 */
    f = join_up(); phone(f, true); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "ck-1430"); fake_run(f, 2000); PUT_JOIN(f); CHECK_STR(CARD(f)->id, "c-join");
    LEFT(f); CHECK_INT(f->sv.n_act, 0); fake_free(f);
    /* 先放着的，换过来还是先放着：没看过的排它前面 */
    f = join_up(); ASK(f, "ck-1430", LATER); PUT_PLAIN(f, "c-ref", 2, AT(14, 0), 0); phone(f, true); PUT_JOIN(f);
    CHECK_STR(HOME(f)->card_id, "c-ref"); CHECK_INT(pn_card_count(f->c), 2);
    fake_free(f);
}

PN_TEST(known_then_phone_card)
{
    /* 没连手机时按了「知道了」，那不是不去。连上以后安静地放回去，还能加入 */
    fake_t *f = join_up(); LEFT(f); CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(fake_push_n(f, "card_ack"), 0);
    CHECK_INT(pn_card_done_today(f->c), 0);
    phone(f, true); PUT_JOIN(f); CHECK_STR(HOME(f)->card_id, "c-join"); CHECK_STR(HOME(f)->yes.label, "加入会议"); fake_run(f, 20000);
    CHECK_INT(FX(f, SOFT), 1); CHECK_INT(OV(f), PN_OV_NONE);
    LEFT(f); CHECK_INT(f->sv.n_act, 1); fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); REQUIRE(BOX(f)->n == 2);
    CHECK_STR(BOX(f)->rows[0].sub, "正在手机上打开"); CHECK_STR(BOX(f)->rows[1].sub, "知道了");
    PUT_JOIN(f); CHECK_INT(pn_card_count(f->c), 0); fake_free(f);
    /* 会都过了才连上：不翻旧账 */
    f = join_up(); LEFT(f); TO(f, 14, 41); phone(f, true); PUT_JOIN(f); fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); CHECK_INT(BOX(f)->n, 0);
    CHECK_INT(fake_push_n(f, "card_ack"), 0); fake_free(f);
    /* 改到晚一点：是新的一次，照常提醒 */
    f = join_up(); LEFT(f); phone(f, true); PUT(f, "c-join", "join", 0, AT(15, 25), AT(15, 40), 1, JOIN_KEYS); TO(f, 15, 25);
    CHECK_INT(FX(f, SOFT), 2);
    fake_free(f);
}

PN_TEST(old_version_does_not_slip_back)
{
    /* 手机那张拍过板；后来改期，背夹先照日程出了一张，也按过了。这时手机补发最早那一版：两张都处理过，不能又冒出来 */
    fake_t *f = up(); PUT(f, "c-join", "join", 0, AT(14, 0), AT(14, 40), 1, JOIN_KEYS); ASK(f, "c-join", YES); fake_run(f, 60000);
    pn_m_card_t m = own("ck-1", PNE_CARD_KIND_JOIN, f->epoch / 1000 + 60, "ev-1430", "知道了", ""); CHECK_INT(pn_card_put(f->c, &m), PN_OK); fake_run(f, 70000); ASK(f, "ck-1", YES);
    PUT(f, "c-join", "join", 0, AT(14, 0), AT(14, 40), 1, JOIN_KEYS); CHECK_INT(pn_card_count(f->c), 0); fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); CHECK_INT(BOX(f)->n, 2);
    /* 手机送来改期后的新一版：收下，「已处理」里旧的那条拿掉，一张卡不同时在两处 */
    PUT(f, "c-join", "join", 0, AT(14, 20), AT(14, 40), 2, JOIN_KEYS); CHECK_INT(BOX(f)->n, 1); CHECK_STR(BOX(f)->rows[0].id, "ck-1"); TO(f, 14, 20); fake_run(f, 100); CHECK_INT(pn_card_count(f->c), 1);
    fake_free(f);
}

PN_TEST(own_card_already_too_late)
{
    /* 关机睡过头的待办提醒：放进来就是过期的，直接进「错过的」，不响 */
    fake_t *f = up(); pn_m_card_t m = own("rm-td-1", PNE_CARD_KIND_TODO, AT(13, 0), "td-1", "完成", "晚点再说"); m.expire_at = AT(13, 30);
    CHECK_INT(pn_card_put(f->c, &m), PN_OK); fake_run(f, 20000); CHECK_INT(FX(f, SOFT), 0); CHECK_INT(fake_push_n(f, "card_ack"), 0);
    fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); REQUIRE(BOX(f)->n == 1); CHECK_INT(BOX(f)->rows[0].sect, 2);
    CHECK_STR(BOX(f)->rows[0].sub, "时间过了，没来得及处理");
    fake_free(f);
}

PN_TEST(own_cards_put_again)
{
    fake_t *f = up(); f->sv.n_todo = 1; PN_COPY(f->sv.todo[0].id, "td-1");
    pn_m_card_t m = own("rm-td-1", PNE_CARD_KIND_TODO, AT(14, 5), "td-1", "完成", "晚点再说");
    pn_card_put(f->c, &m); fake_run(f, 1000); CHECK_INT(FX(f, SOFT), 1); ASK(f, "rm-td-1", NO); fake_settle(f);
    CHECK_INT(pn_card_put(f->c, &m), PN_E_STATE); CHECK_INT(pn_card_count(f->c), 0);                     /* 还是那一刻的那一次 */
    m.show_at = AT(14, 6); CHECK_INT(pn_card_put(f->c, &m), PN_OK); TO(f, 14, 7); CHECK_INT(FX(f, SOFT), 2);
    m.show_at = AT(14, 8); CHECK_INT(pn_card_put(f->c, &m), PN_OK); TO(f, 14, 9); CHECK_INT(FX(f, SOFT), 3);
    ASK(f, "rm-td-1", YES);       /* 没理它，待办改了时间：再提醒 */
    /* 入会卡说过「知道了」，会改到今天晚些时候：是新的一次 */
    m = own("ck-9", PNE_CARD_KIND_JOIN, AT(14, 9), "ev-9", "知道了", ""); pn_card_put(f->c, &m); ASK(f, "ck-9", YES);
    m.show_at = AT(16, 0); CHECK_INT(pn_card_put(f->c, &m), PN_OK); CHECK(pn_card_find(f->c, "ck-9") != NULL); pn_card_drop(f->c, "ck-9");
    /* 快满了、没存好：事情一直在，换个时刻再放也不再响；看过了今天就不再提 */
    for (int i = 0; i < 2; i++) {
        int n = FX(f, SOFT);
        m = own(i ? "ck-11112222" : "ck-storage", i ? PNE_CARD_KIND_INFO : PNE_CARD_KIND_STORAGE, f->epoch / 1000, "", "看看", "先不管");
        fake_run(f, 10000);
        CHECK_INT(pn_card_put(f->c, &m), PN_OK); fake_run(f, 60000); CHECK_INT(FX(f, SOFT), n + 1);
        m.show_at = f->epoch / 1000; CHECK_INT(pn_card_put(f->c, &m), PN_OK); fake_run(f, 60000); CHECK_INT(FX(f, SOFT), n + 1);
        CHECK_INT(pn_card_count(f->c), 1);
        ASK(f, m.id, YES); fake_in(f, PN_IN_HOME, 0, 0, NULL); m.show_at = f->epoch / 1000 + 1; CHECK_INT(pn_card_put(f->c, &m), PN_E_STATE);
        CHECK_INT(pn_card_count(f->c), 0);
    }
    fake_free(f);
}

PN_TEST(resume_counts_only_when_done)
{
    fake_t *f = up(); pn_m_card_t m = own("ck-1", PNE_CARD_KIND_RESUME, 0, "", "现在办", "不办了"); pn_card_put(f->c, &m); ASK(f, "ck-1", YES);
    CHECK_INT(pn_card_done_today(f->c), 0);
    pn_card_result(f->c, "ck-1", "记好了", true); CHECK_INT(pn_card_done_today(f->c), 1);
    /* 待办没改成：也不算 */
    m = own("rm-td-9", PNE_CARD_KIND_TODO, AT(14, 0), "td-9", "完成", "晚点再说"); pn_card_put(f->c, &m); ASK(f, "rm-td-9", YES);
    CHECK_INT(pn_card_done_today(f->c), 1);
    fake_free(f);
}

/* ==================== 给主页和总览挑卡 ==================== */

PN_TEST(picks_for_home_and_overview)
{
    fake_t *f = up(); const pn_m_card_t *o[3]; bool live = true; const pn_m_card_t *k;
    PUT_PLAIN(f, "c-3", 1, AT(16, 0), 0); PUT_PLAIN(f, "c-1", 1, AT(14, 30), 0); PUT_PLAIN(f, "c-2", 1, AT(15, 0), 0);
    PUT_PLAIN(f, "c-4", 1, AT(9, 0) + DAY, 0); PUT_PLAIN(f, "c-0", 1, AT(14, 0), 0);
    CHECK_INT(pn_card_soon(f->c, o, 3), 3); CHECK_STR(o[0]->id, "c-1"); CHECK_STR(o[1]->id, "c-2"); CHECK_STR(o[2]->id, "c-3");
    CHECK_INT(pn_card_soon(f->c, o, 2), 2); CHECK_STR(o[0]->id, "c-1"); CHECK_STR(o[1]->id, "c-2"); CHECK_INT(pn_card_soon(f->c, o, 1), 1);
    CHECK_STR(o[0]->id, "c-1");
    CHECK(pn_card_kind(f->c, PNE_CARD_KIND_RIDE, &live) == NULL); CHECK(!live);
#define RIDE_IS(id_, live_) do { k = pn_card_kind(f->c, PNE_CARD_KIND_RIDE, &live); CHECK(k != NULL); CHECK_STR(k ? k->id : "", id_); CHECK_INT(live, live_); } while (0)
    PUT(f, "r-1", "ride", 1, AT(17, 0), 0, 1, RIDE_KEYS); PUT(f, "r-2", "ride", 1, AT(16, 30), 0, 1, RIDE_KEYS);
    RIDE_IS("r-2", false);      /* 都没到点：先到的 */
    PUT(f, "r-3", "ride", 2, AT(14, 0), 0, 1, RIDE_KEYS); RIDE_IS("r-3", true); PUT(f, "r-4", "ride", 1, AT(16, 40), 0, 1, RIDE_KEYS);
    RIDE_IS("r-3", true);      /* 到点的优先 */
    PUT(f, "r-5", "ride", 1, AT(14, 2), 0, 1, RIDE_KEYS); RIDE_IS("r-5", true); PUT(f, "r-6", "ride", 3, AT(13, 0), 0, 1, RIDE_KEYS);
    RIDE_IS("r-5", true);       /* 都到了：急的优先 */
    f->sv.set.push_ride = false; CHECK(pn_card_kind(f->c, PNE_CARD_KIND_RIDE, &live) == NULL); CHECK_INT(pn_card_soon(f->c, o, 3), 3);
    CHECK_STR(o[2]->id, "c-3");      /* 关掉的不提 */
    fake_free(f);
}

/* ==================== 弹层和消息页的字 ==================== */

PN_TEST(more_count_and_timeline)
{
    fake_t *f = up();
    PUT(f, "c-1", "info", 1, AT(14, 0), 0, 1, PLAIN_KEYS ",\"tl\":[{\"at\":0,\"label\":\"随时\"},{\"at\":1795674600,\"label\":\"开始\"}]");
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-1");
    CHECK_STR(CARD(f)->more, ""); REQUIRE(CARD(f)->n_tl == 2); CHECK_STR(CARD(f)->tl[0].t, ""); CHECK_STR(CARD(f)->tl[0].label, "随时");
    CHECK_STR(CARD(f)->tl[1].t, "14:30"); RIGHT(f);
    PUT_JOIN(f); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-join"); CHECK_STR(CARD(f)->more, "还有 1 件");        /* 看的是没到点的：等着的那张还是一件 */
    fake_free(f);
}

PN_TEST(expiring_is_a_change_of_its_own)
{
    /* 过期的不是眼前那张：主页不动，可消息页要马上换段，也要马上存下，断了电不再报第二遍 */
    fake_t *f = up(); PUT_PLAIN(f, "c-top", 0, AT(14, 0), 0); PUT_PLAIN(f, "c-x", 1, AT(14, 0), AT(14, 10) + 20); fake_run(f, 3000);
    fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); CHECK_INT(row_of(f, "c-x")->sect, 0); TO(f, 14, 10); CHECK_INT(row_of(f, "c-x")->sect, 0);
    fake_run(f, 20100); CHECK_INT(row_of(f, "c-x")->sect, 2); CHECK_STR(BOX(f)->rows[0].id, "c-top"); REQUIRE(fake_push_n(f, "card_ack") == 1);
    ACK_IS(f, 0, "c-x", "expire", "auto"); fake_run(f, 1000); fake_push_clear(f); fake_power_cut(f, FAKE_CUT_SYNCED); fake_run(f, 3000);
    CHECK_INT(fake_push_n(f, "card_ack"), 0);
    fake_free(f);
}

PN_TEST(words_when_nobody_gives_any)
{
    /* 办完了写什么：办事的人给了就用他的，没给用卡自带的，都没有才写「办好了」。不留空白 */
    fake_t *f = up(); PUT_PRICE(f); pn_card_result(f->c, "c-price", NULL, true); PUT_RIDE(f); TO(f, 18, 11); pn_card_result(f->c, "c-ride", "", true);
    PUT(f, "c-call", "call", 1, AT(18, 0), 0, 1, "\"pill\":\"回个电话\",\"title\":\"回个电话\",\"yes\":\"好\",\"done_text\":\"记下了，手机上能看到\""); ASK(f, "c-call", YES);
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); REQUIRE(BOX(f)->n == 3);
    CHECK_STR(BOX(f)->rows[0].sub, "记下了，手机上能看到"); CHECK_STR(BOX(f)->rows[1].sub, "办好了"); CHECK_STR(BOX(f)->rows[2].sub, "办好了");
    fake_free(f);
}

PN_TEST(two_reports_are_one_thing)
{
    /* 先说「已叫车」，司机接单了又报一次：还是一件。后来取消了要减回去 */
    fake_t *f = up(); PUT(f, "c-ride", "ride", 1, AT(14, 0), AT(19, 0), 1, RIDE_KEYS); ASK(f, "c-ride", YES); CHECK_INT(pn_card_done_today(f->c), 0);
    pn_card_result(f->c, "c-ride", "已叫车", true); pn_card_result(f->c, "c-ride", "司机接单了", true); CHECK_INT(pn_card_done_today(f->c), 1);
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); REQUIRE(BOX(f)->n == 1); CHECK_STR(BOX(f)->rows[0].sub, "司机接单了"); CHECK_INT(fake_push_n(f, "card_ack"), 1);
    pn_card_result(f->c, "c-ride", "已取消", false); CHECK_INT(pn_card_done_today(f->c), 0);
    fake_free(f);
}

PN_TEST(just_seen_leaves_no_line)
{
    /* 只是看过：对话里不添一句，主页也不说「知道了」 */
    fake_t *f = up(); PUT(f, "c-i", "info", 2, AT(14, 0), 0, 1, "\"pill\":\"一\",\"title\":\"一\",\"yes\":\"好\",\"done_text\":\"看过了\""); ASK(f, "c-i", YES); fake_settle(f);
    CHECK_INT(HOME(f)->n_talk, 0); CHECK_STR(HOME(f)->info, "今天没别的事了，有事我再叫你");
    PUT(f, "c-b", "call", 1, AT(14, 0), 0, 1, "\"pill\":\"回个电话\",\"title\":\"回个电话\",\"yes\":\"好\""); ASK(f, "c-b", YES); fake_settle(f);
    CHECK_INT(HOME(f)->n_talk, 0); CHECK_STR(HOME(f)->info, "都办完了，有事我再叫你");
    fake_free(f);
}

PN_TEST(no_id_no_harm)
{
    fake_t *f = up(); PUT_PRICE(f); CHECK(pn_card_find(f->c, NULL) == NULL); CHECK(pn_card_find(f->c, "") == NULL); CHECK_INT(ASK(f, NULL, YES), PN_E_NOTFOUND); CHECK_INT(ASK(f, "", YES), PN_E_NOTFOUND);
    pn_card_drop(f->c, NULL); pn_card_result(f->c, NULL, "办好了", true); pn_card_result(f->c, "", "办好了", true); CHECK_INT(pn_card_count(f->c), 1); CHECK_INT(pn_card_done_today(f->c), 0);
    fake_free(f);
}

PN_TEST(backing_out_means_later)
{
    /* 叫车、比价点开又退回来 = 先放着：主页换成另一张，两张都还在；都看过了再从头轮 */
    fake_t *f = up(); PUT_PRICE(f); PUT_RIDE(f); TO(f, 18, 11); fake_run(f, 10000); if (OV(f)) pn_ov_close(f->c);
    f->sv.sheet = PN_SHEET_MID; fake_run(f, 2000); CHECK_STR(HOME(f)->card_id, "c-price"); CHECK_INT(FX(f, SOFT), 2);
    LEFT(f); CHECK_INT(f->sv.n_price_open, 1); pn_ov_close(f->c); fake_run(f, 2000); CHECK_STR(HOME(f)->card_id, "c-ride");
    CHECK_INT(pn_card_count(f->c), 2);
    LEFT(f); CHECK_INT(f->sv.n_ride_open, 1); pn_ov_close(f->c); fake_run(f, 2000); CHECK_STR(HOME(f)->card_id, "c-price");
    CHECK_INT(pn_card_count(f->c), 2); CHECK_INT(FX(f, SOFT), 2);
    fake_power_cut(f, FAKE_CUT_SYNCED); fake_run(f, 2000); CHECK_STR(HOME(f)->card_id, "c-price"); CHECK_INT(fake_push_n(f, "card_ack"), 0);
    fake_free(f);
}

PN_TEST(user_opened_card_survives_a_meeting)
{
    /* 消息页按小钮没办成，卡弹出来说为什么。这是他要看的，开始录音也不收 */
    fake_t *f = up(); PUT_PRICE(f); fake_run(f, 2000); phone(f, false); fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL);
    fake_in(f, PN_IN_CARD_YES, 0, 0, "c-price"); CHECK_INT(OV(f), PN_OV_CARD);
    rec(f, true); CHECK_INT(OV(f), PN_OV_CARD);
    fake_free(f);
}

PN_TEST(a_new_card_in_an_old_slot_still_rings)
{
    fake_t *f = up(); char id[16]; PUT_PLAIN(f, "c-old", 1, AT(14, 0), AT(14, 6)); fake_run(f, 1000); CHECK_INT(FX(f, SOFT), 1);
    for (int i = 1; i < PN_MAX_CARDS; i++) { snprintf(id, sizeof id, "c-%02d", i); PUT_PLAIN(f, id, 1, AT(20, 0), 0); }
    TO(f, 14, 7); PUT_PLAIN(f, "c-new", 1, AT(14, 7), 0); CHECK(pn_card_find(f->c, "c-old") == NULL); CHECK_INT(FX(f, SOFT), 2);
    CHECK_INT(fake_push_n(f, "card_ack"), 1);
    fake_free(f);
}

PN_TEST(inbox_rows_do_not_leak)
{
    fake_t *f = up(); phone(f, false); PUT_JOIN(f); TO(f, 14, 25); fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); REQUIRE(BOX(f)->n == 1);
    CHECK_STR(BOX(f)->rows[0].btn, "知道了"); CHECK_STR(BOX(f)->rows[0].tag, "现在");
    PUT_PLAIN(f, "c-t", 1, AT(14, 0), AT(14, 35)); PUT_PLAIN(f, "c-r", 2, AT(14, 0), AT(14, 50)); REQUIRE(BOX(f)->n == 3);
    CHECK_INT(row_of(f, "c-join")->tone, PN_TONE_ACCENT); CHECK_INT(row_of(f, "c-t")->tone, PN_TONE_T2); CHECK_STR(row_of(f, "c-t")->tag, "今天");
    CHECK_INT(row_of(f, "c-r")->tone, PN_TONE_T3); CHECK_STR(row_of(f, "c-r")->tag, "参考");
    RPC_OK(f, "card_del", "{\"id\":\"c-t\"}"); RPC_OK(f, "card_del", "{\"id\":\"c-r\"}"); TO(f, 14, 40);
    REQUIRE(BOX(f)->n == 1); CHECK_INT(BOX(f)->rows[0].sect, 2); CHECK_STR(BOX(f)->rows[0].btn, ""); CHECK_STR(BOX(f)->rows[0].tag, "");
    CHECK_INT(BOX(f)->rows[0].tone, PN_TONE_T3); CHECK_STR(BOX(f)->rows[0].title, "产品评审 5 分钟后开始");
    PUT_PLAIN(f, "c-d", 1, AT(14, 0), 0); CHECK_STR(BOX(f)->rows[0].btn, "好"); ASK(f, "c-d", NO); fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL);
    REQUIRE(BOX(f)->n == 1); CHECK_STR(BOX(f)->rows[0].btn, ""); CHECK_STR(BOX(f)->rows[0].tag, "");
    fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); PUT(f, "c-s", "info", 1, AT(14, 50), 0, 1, "\"pill\":\"只有短句\",\"title\":\"\",\"yes\":\"好\"");
    CHECK_STR(row_of(f, "c-s")->title, "只有短句"); CHECK_INT(row_of(f, "c-s")->tone, PN_TONE_T3); CHECK_STR(row_of(f, "c-s")->sub, "14:50 提醒你");
    /* 没写开会时间的入会卡：不说「会前几分钟」，也不编一个钟点 */
    PUT(f, "c-n", "join", 0, AT(15, 0), AT(15, 10), 1, PLAIN_KEYS); CHECK_STR(row_of(f, "c-n")->sub, "15:00 提醒你"); TO(f, 15, 11);
    CHECK_STR(row_of(f, "c-n")->sub, "会已经开始，没来得及处理");
    /* 提前一小时以上提醒的，「会前 60 分钟」不像人话，只写几点 */
    PUT(f, "c-h", "join", 0, AT(16, 0), AT(17, 30), 1, PLAIN_KEYS ",\"due_at\":1795683600"); CHECK_STR(row_of(f, "c-h")->sub, "16:00 提醒你");
    PUT(f, "c-h", "join", 0, AT(16, 1), AT(17, 30), 2, PLAIN_KEYS ",\"due_at\":1795683600"); CHECK_STR(row_of(f, "c-h")->sub, "16:01 提醒你 · 会前 59 分钟");
    fake_free(f);
}
PN_MAIN()
