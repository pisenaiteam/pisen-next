/* 主页三档、各种时候说什么、对话、总览 */
#include "home_util.h"

/* 假的叫车状态行：盖掉 stubs.c 里的弱符号 */
static const char *g_head, *g_text;
bool pn_ride_line(pn_core_t *c, char *h, size_t hc, char *t, size_t tc, uint8_t *tone) { if (!g_head) return false; pn_copy(h, g_head, hc); pn_copy(t, g_text, tc); *tone = PN_TONE_OK; return true; }

static pn_m_event_t *ev_add(fake_t *f, const char *id, const char *title, int64_t start, int64_t end, uint8_t kind, bool ride)
{
    pn_m_event_t *e = &f->sv.ev[f->sv.n_ev++]; PN_COPY(e->id, id); PN_COPY(e->title, title); e->start = start; e->end = end; e->kind = kind;
    e->ride = ride;
    pn_bus(f->c, PN_BUS_AGENDA, 0, NULL); fake_settle(f);
    return e;
}
static void note_bus(fake_t *f, pn_bus_id_t id, int n) { pn_bus(f->c, id, n, NULL); fake_settle(f); }

/* ==================== 没有要决定的事 ==================== */

PN_TEST(idle_says_what_is_next)
{
    fake_t *f = up(); const pn_home_vm_t *h = HOME(f);
    CHECK_STR(h->info, "今天没别的事了，有事我再叫你"); CHECK_STR(h->pill, "今天没别的事了"); CHECK_STR(h->meta, "往上拉看今天的对话");
    CHECK_STR(h->chat_head, "助理 · 连着你的手机"); CHECK_INT(h->chat_tone, PN_TONE_T2);
    CHECK(!h->has_card); CHECK_STR(h->card_id, ""); CHECK(!h->has_status); CHECK_INT(h->sheet, PN_SHEET_MIN); CHECK_STR(h->yes.label, "");
    ev_add(f, "ev-x", "明天的事", AT(10, 0) + 86400, AT(11, 0) + 86400, PNE_EVENT_KIND_ONLINE, false);
    CHECK_STR(h->info, "今天没别的事了，有事我再叫你");
    ev_add(f, "ev-c", "取消了的会", AT(14, 10), AT(15, 0), PNE_EVENT_KIND_ONLINE, false)->cancelled = true;
    ev_add(f, "ev-d", "全天出差", AT(14, 6), AT(24, 0), PNE_EVENT_KIND_TRAVEL, false)->all_day = true; note_bus(f, PN_BUS_AGENDA, 0);
    CHECK_STR(h->info, "今天没别的事了，有事我再叫你");
    ev_add(f, "ev-1900", "和 Alex 在鹿港小镇吃晚饭谈合作", AT(19, 0), AT(21, 0), PNE_EVENT_KIND_PLACE, true);
    CHECK_STR(h->info, "现在没事。下一件：19:00 和 Alex 在鹿港小镇…"); CHECK_STR(h->pill, "19:00 和 Alex 在鹿港小镇…");
    ev_add(f, "ev-1430", "产品评审", AT(14, 30), AT(15, 30), PNE_EVENT_KIND_ONLINE, false); CHECK_STR(h->info, "现在没事。下一件：14:30 产品评审");
    CHECK_STR(h->pill, "14:30 产品评审");
    PUT_RIDE(f); CHECK_STR(h->info, "现在没事。到点我来：18:10 提醒叫车"); PUT_JOIN(f);
    CHECK_STR(h->info, "现在没事。到点我来：14:25 叫你入会，18:10 提醒叫车"); CHECK_STR(h->pill, "14:30 产品评审");
    ev_add(f, "ev-0", "明天零点的事", AT(24, 0), AT(25, 0), PNE_EVENT_KIND_PLACE, false); RPC_OK(f, "card_del", "{\"id\":\"c-join\"}"); TO(f, 14, 30);
    CHECK_STR(h->info, "现在是「产品评审」，到 15:30。到点我来：18:10 提醒叫车"); CHECK_STR(h->pill, "产品评审 · 到 15:30");
    RPC_OK(f, "card_del", "{\"id\":\"c-ride\"}"); CHECK_STR(h->info, "现在是「产品评审」，到 15:30"); TO(f, 15, 30);
    CHECK_HAS(h->info, "现在没事。下一件：19:00");      /* 会一结束自己换过来 */
    ev_add(f, "ev-l", "长会", AT(15, 0), AT(17, 0), PNE_EVENT_KIND_ONLINE, false);
    ev_add(f, "ev-s", "短会", AT(15, 20), AT(16, 0), PNE_EVENT_KIND_ONLINE, false); CHECK_STR(h->info, "现在是「短会」，到 16:00"); TO(f, 16, 0);
    CHECK_STR(h->info, "现在是「长会」，到 17:00"); TO(f, 17, 0); CHECK_HAS(h->info, "现在没事。下一件：19:00");      /* 两件叠着：说后开始的 */
    PUT_PRICE(f); fake_run(f, 1000); pn_card_result(f->c, "c-price", NULL, true); fake_run(f, 6000); CHECK_HAS(h->info, "办好了。下一件：19:00");
    CHECK_STR(h->meta, "今天替你办了 1 件 · 往上拉看今天的对话");
    TO(f, 21, 1); CHECK_STR(h->info, "都办完了，有事我再叫你"); CHECK_STR(h->pill, "都办完了");
    fake_free(f);
}

PN_TEST(soon_is_sorted_and_today_only)
{
    fake_t *f = up(); PUT_PLAIN(f, "c-3", 1, AT(17, 0), 0); PUT_PLAIN(f, "c-1", 1, AT(15, 0), 0); PUT_PLAIN(f, "c-4", 1, AT(9, 0) + 86400, 0);
    PUT_PLAIN(f, "c-2", 1, AT(16, 0), 0);
    CHECK_STR(HOME(f)->info, "现在没事。到点我来：15:00 提醒你，16:00 提醒你");
    const pn_m_card_t *o[4]; CHECK_INT(pn_card_soon(f->c, o, 4), 3); CHECK_STR(o[0]->id, "c-1"); CHECK_STR(o[1]->id, "c-2");
    CHECK_STR(o[2]->id, "c-3"); o[1] = NULL; CHECK_INT(pn_card_soon(f->c, o, 1), 1); CHECK_STR(o[0]->id, "c-1"); CHECK(o[1] == NULL);      /* 说了只要一个，就不碰后面的 */
    f->epoch_ok = false; CHECK_INT(pn_card_soon(f->c, o, 4), 0);
    fake_free(f);
}

/* ==================== 各种时候 ==================== */

PN_TEST(states_have_their_own_words)
{
    fake_t *f = up(); const pn_home_vm_t *h = HOME(f);
    phone(f, false); CHECK_STR(h->info, "手机没连上，连上以后我再找你"); CHECK_STR(h->pill, "手机没连上"); CHECK_STR(h->meta, "");
    CHECK_STR(h->chat_head, "助理 · 手机没连上"); CHECK_INT(h->chat_tone, PN_TONE_WARN);
    rec(f, true); CHECK_STR(h->info, "开会中，先不打扰你"); CHECK_STR(h->pill, "手机没连上"); CHECK_STR(h->chat_head, "助理 · 录音中");
    CHECK_INT(h->chat_tone, PN_TONE_DANGER); rec(f, false); phone(f, true); CHECK_STR(h->pill, "今天没别的事了");
    dnd(f, true); CHECK_STR(h->info, "勿扰中，先不打扰你"); CHECK_STR(h->pill, "先不打扰"); PUT_PRICE(f);
    CHECK_STR(h->info, "勿扰中，攒着 1 件，结束再说"); CHECK_STR(h->pill, "攒着 1 件"); CHECK(!h->has_card); dnd(f, false); CHECK(h->has_card);
    f->sv.night = true; note_bus(f, PN_BUS_QUIET, 1); CHECK_STR(h->info, "夜里，攒着 1 件，早上再说"); f->sv.night = false;
    note_bus(f, PN_BUS_QUIET, 0);
    f->sv.call_on = true; note_bus(f, PN_BUS_CALL, 1); CHECK_STR(h->info, "通话中，攒着 1 件，结束再说"); CHECK_STR(h->chat_head, "助理 · 通话中");
    CHECK_INT(h->chat_tone, PN_TONE_OK); f->sv.call_on = false; note_bus(f, PN_BUS_CALL, 0);
    pn_card_answer(f->c, "c-price", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL); fake_run(f, 6000);
    f->sv.batt = 12; note_bus(f, PN_BUS_BATT, 12); CHECK_STR(h->info, "电量只剩 12%，先充一会儿吧"); CHECK_STR(h->pill, "电量 12%");
    CHECK_STR(h->meta, "往上拉看今天的对话"); f->sv.ext_power = true; note_bus(f, PN_BUS_BATT, 12);
    CHECK_STR(h->info, "今天没别的事了，有事我再叫你");
    f->sv.ext_power = false; f->sv.batt = 15; note_bus(f, PN_BUS_BATT, 15); CHECK_STR(h->pill, "电量 15%"); f->sv.batt = -1;
    note_bus(f, PN_BUS_BATT, -1); CHECK_STR(h->info, "今天没别的事了，有事我再叫你"); f->sv.batt = 16; note_bus(f, PN_BUS_BATT, 16);
    CHECK_STR(h->pill, "今天没别的事了"); f->sv.batt = 0; note_bus(f, PN_BUS_BATT, 0); CHECK_STR(h->pill, "电量 0%");
    f->sv.bound = false; note_bus(f, PN_BUS_BOUND, 0); CHECK_STR(h->info, "还没绑定手机。打开手机 App，添加这台背夹"); CHECK_STR(h->pill, "还没绑定");
    fake_free(f);
}

PN_TEST(bubble_never_says_the_same_thing_twice)
{
    /* 上面一句事实，下面一句建议。手机给得不全时找一句不重样的顶上，不留空 */
    fake_t *f = up(); const pn_home_vm_t *h = HOME(f);
    PUT_PLAIN(f, "c-a", 1, AT(14, 0), 0); CHECK_STR(h->say, "有件事要说"); CHECK_STR(h->info, "有件事"); CHECK_STR(h->pill, "有件事");
    PUT(f, "c-a", "info", 1, AT(14, 0), 0, 2, "\"pill\":\"只有短句\",\"title\":\"\",\"yes\":\"好\""); CHECK_STR(h->say, "只有短句");
    CHECK_STR(h->info, "有件事要你定");
    PUT(f, "c-a", "info", 1, AT(14, 0), 0, 3, "\"pill\":\"短句\",\"title\":\"短句\",\"body\":\"长一点的说明\",\"yes\":\"好\"");
    CHECK_STR(h->say, "短句"); CHECK_STR(h->info, "长一点的说明");
    fake_free(f);
}

/* 刚拍过板的那件办得怎么样，在气泡里停几秒。不然交给手机的事没办成，要翻到「已处理」才知道 */
PN_TEST(bubble_tells_how_it_went)
{
    fake_t *f = up(); const pn_home_vm_t *h = HOME(f); f->sv.sheet = PN_SHEET_MID;
    PUT(f, "c-call", "call", 1, AT(14, 0), 0, 1, "\"pill\":\"李娜打来过\",\"title\":\"李娜打来过，回拨吗\",\"yes\":\"回拨\",\"no\":\"不用\",\"yes_run\":\"callback\"");
    fake_run(f, 1000); LEFT(f); CHECK_STR(h->info, "交给手机去拨了"); CHECK_STR(h->pill, "今天没别的事了"); CHECK_STR(h->meta, "往上拉看今天的对话");
    fake_run(f, 5900); CHECK_STR(h->info, "交给手机去拨了"); fake_run(f, 200); CHECK_STR(h->info, "今天没别的事了，有事我再叫你");
    pn_card_result(f->c, "c-call", "手机没回应，去手机上看看", false); fake_settle(f); CHECK_STR(h->info, "手机没回应，去手机上看看");
    phone(f, false); CHECK_STR(h->info, "手机没回应，去手机上看看"); rec(f, true); CHECK_STR(h->info, "手机没回应，去手机上看看"); rec(f, false);
    phone(f, true); fake_run(f, 6100); CHECK_STR(h->info, "今天没别的事了，有事我再叫你");
    /* 后来又办成了：这时才说办好了 */
    pn_card_result(f->c, "c-call", "已经拨出去了", true); fake_settle(f); CHECK_STR(h->info, "已经拨出去了"); CHECK_STR(h->meta, "今天替你办了 1 件 · 往上拉看今天的对话");
    /* 有下一张卡时让给卡，卡上的事实和按钮要对得上 */
    PUT_PRICE(f); CHECK_HAS(h->info, "周五 10:00 去上海见王敏"); fake_run(f, 1000); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_STR(h->info, "不比了 · 你自己订");
    fake_run(f, 6100); CHECK_STR(h->info, "都办完了，有事我再叫你");
    /* 卡上的说明不是结果：手机把卡撤了，说明跟着走 */
    PUT_PLAIN(f, "c-a", 1, AT(14, 0), 0); PUT_PRICE(f); phone(f, false); PUT(f, "c-ride", "ride", 0, AT(14, 0), AT(19, 0), 1, RIDE_KEYS); fake_run(f, 1000); LEFT(f);
    CHECK_STR(h->info, "手机没连上，叫不了车。连上以后再按一次"); RPC_OK(f, "card_del", "{\"id\":\"c-ride\"}"); RPC_OK(f, "card_del", "{\"id\":\"c-a\"}");
    CHECK(!h->has_card); CHECK_STR(h->info, "手机没连上，连上以后我再找你");
    fake_free(f);
}

PN_TEST(no_clock)
{
    fake_t *f = fake_new(NULL); f->epoch_ok = false; fake_boot(f, PN_BOOT_POWER_ON); const pn_home_vm_t *h = HOME(f);
    CHECK_STR(h->info, "正在和手机对时间，稍等"); CHECK_STR(h->pill, "正在对时间"); phone(f, false);
    CHECK_STR(h->info, "手机没连上，时间也还没对上。连上手机就好"); CHECK_STR(h->pill, "手机没连上");
    ev_add(f, "ev-1", "产品评审", AT(14, 30), AT(15, 30), PNE_EVENT_KIND_ONLINE, false); CHECK(strstr(h->info, "产品评审") == NULL);
    pn_talk_add(f->c, PNE_TALK_WHO_ME, NULL, "记一下", NULL); fake_settle(f); REQUIRE(h->n_talk == 1); CHECK_STR(h->talk[0].at, "");
    phone(f, true); fake_time(f, 2026, 11, 26, 14, 5); CHECK_STR(h->info, "现在没事。下一件：14:30 产品评审"); CHECK_STR(h->talk[0].at, "");
    fake_free(f);
}

PN_TEST(ride_status_line)
{
    fake_t *f = up(); const pn_home_vm_t *h = HOME(f); g_head = "车还有 3 分钟到"; g_text = "粤B·D2741"; pn_touch_page(f->c, PN_PG_HOME);
    fake_settle(f);
    CHECK(h->has_status); CHECK_STR(h->status_head, "车还有 3 分钟到"); CHECK_STR(h->status_text, "粤B·D2741"); CHECK_INT(h->status_tone, PN_TONE_OK);
    CHECK_STR(h->pill, "车还有 3 分钟到"); CHECK_STR(h->info, "今天没别的事了，有事我再叫你"); CHECK_STR(h->chat_head, "助理 · 车还有 3 分钟到");
    CHECK_INT(h->chat_tone, PN_TONE_OK);
    PUT_PRICE(f); CHECK(h->has_card); CHECK_STR(h->pill, "车还有 3 分钟到"); rec(f, true); CHECK_STR(h->pill, "车还有 3 分钟到");
    CHECK_STR(h->info, "开会中，攒着 1 件，结束再说"); rec(f, false);
    fake_in(f, PN_IN_GO, PN_PG_APPS, 0, NULL); CHECK_STR(LIST(f)->rows[2].sub, "车还有 3 分钟到"); CHECK_INT(LIST(f)->rows[2].tone, PN_TONE_OK);
    g_head = NULL; fake_in(f, PN_IN_HOME, 0, 0, NULL); CHECK(!h->has_status); CHECK_STR(h->pill, "周五去上海还没订票");
    fake_free(f);
}

/* ==================== 按键 ==================== */

PN_TEST(left_key_by_sheet)
{
    fake_t *f = up(); PUT_PRICE(f); fake_run(f, 2000); f->sv.sheet = PN_SHEET_MIN;
    CHECK(LEFT(f)); CHECK_INT(f->sv.sheet, PN_SHEET_MID); CHECK_INT(HOME(f)->sheet, PN_SHEET_MID); CHECK_INT(f->sv.last_fx, PN_HAP_TICK);
    CHECK_INT(f->sv.n_price_open, 0);        /* 收起档看不见钮：只展开 */
    CHECK(LEFT(f)); CHECK_INT(f->sv.n_price_open, 1); pn_ov_close(f->c);
    PUT(f, "c-price", "price", 1, AT(9, 0), AT(20, 0), 2, PRICE_KEYS); int e = f->sv.fx[PN_HAP_EDGE]; CHECK(LEFT(f));
    CHECK_INT(f->sv.n_price_open, 1); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1);       /* 刚换过字：只振，也不再往下传 */
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(pn_card_count(f->c), 1); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 2); fake_run(f, 1100);
    f->sv.sheet = PN_SHEET_MAX; CHECK(LEFT(f)); CHECK_INT(f->sv.n_price_open, 2); CHECK_INT(f->sv.sheet, PN_SHEET_MAX); pn_ov_close(f->c);
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); fake_run(f, 1000); CHECK_INT(pn_card_count(f->c), 0);
    CHECK(LEFT(f)); CHECK_INT(f->sv.sheet, PN_SHEET_MID); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    CHECK(!LEFT(f));      /* 没卡、没做名片：没人要这一下 */
    f->sv.badge_ready = true; CHECK(LEFT(f)); CHECK_INT(pn_page(f->c), PN_PG_SHOWCARD);
    fake_in(f, PN_IN_HOME, 0, 0, NULL); f->sv.sheet = PN_SHEET_MAX; CHECK(LEFT(f)); CHECK_INT(f->sv.sheet, PN_SHEET_MID);
    CHECK_INT(pn_page(f->c), PN_PG_SHOWCARD);
    fake_free(f);
}

PN_TEST(right_key_and_badge)
{
    fake_t *f = up(); f->sv.badge_ready = true; fake_run(f, 2000);
    CHECK(RIGHT(f)); CHECK_INT(f->sv.sheet, PN_SHEET_MID); CHECK_INT(f->sv.last_fx, PN_HAP_TICK); CHECK(!RIGHT(f));
    CHECK_INT(pn_page(f->c), PN_PG_HOME);      /* 刚按过：连着的这一下不亮 */
    fake_run(f, 1400); CHECK(!RIGHT(f)); fake_run(f, 1600); CHECK(RIGHT(f)); CHECK_INT(pn_page(f->c), PN_PG_SHOWCARD);
    f->sv.sheet = PN_SHEET_MAX; fake_in(f, PN_IN_HOME, 0, 0, NULL); f->sv.sheet = PN_SHEET_MAX; fake_run(f, 2000); CHECK(RIGHT(f));
    CHECK_INT(f->sv.sheet, PN_SHEET_MID);
    /* 从别的页、别的弹层按右键回来的，也算刚按过 */
    fake_in(f, PN_IN_GO, PN_PG_APPS, 0, NULL); fake_run(f, 5000); CHECK(!RIGHT(f)); pn_back(f->c); fake_settle(f);
    CHECK_INT(pn_page(f->c), PN_PG_HOME); fake_run(f, 1000); CHECK(!RIGHT(f)); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    fake_run(f, 2000); fake_press(f, PN_KEY_RIGHT, 80); fake_run(f, 1000); CHECK(!RIGHT(f)); fake_run(f, 1600); fake_press(f, PN_KEY_LEFT, 80);
    CHECK(RIGHT(f)); fake_in(f, PN_IN_HOME, 0, 0, NULL);
    f->sv.badge_ready = false; fake_run(f, 3000); CHECK(!RIGHT(f));                /* 没做名片 */
    CHECK(!fake_gesture(f, PN_G_AI_DOWN, 0)); CHECK(!fake_gesture(f, PN_G_HOLD_LEFT, 1500));      /* 说话、录音不归主页 */
    fake_free(f);
}

PN_TEST(home_intents_only_when_mine)
{
    fake_t *f = up(); PUT_RIDE(f); TO(f, 18, 11); f->sv.sheet = PN_SHEET_MAX; CHECK_INT(HOME(f)->n_chips, 2);
    fake_in(f, PN_IN_CHIP, 1, 0, NULL); CHECK(HOME(f)->chips[1].sel); CHECK_STR(pn_js(fake_push(f, "card_ack", -1), "chip", ""), "lux");
    fake_run(f, 3100); CHECK(!HOME(f)->chips[1].sel); CHECK_STR(HOME(f)->info, "手机没回应，条件没改成");
    fake_in(f, PN_IN_CHIP, 9, 0, NULL); fake_in(f, PN_IN_CHIP, -1, 0, NULL); CHECK_INT(fake_push_n(f, "card_ack"), 1);
    pn_ov_open(f->c, PN_OV_CC); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(pn_card_count(f->c), 1);
    pn_ov_close(f->c);       /* 盖着别的弹层：不是给我的 */
    fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(pn_card_count(f->c), 1);
    fake_in(f, PN_IN_HOME, 0, 0, NULL);
    rec(f, true); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(pn_card_count(f->c), 1); rec(f, false); fake_run(f, 1000);
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(pn_card_count(f->c), 0);
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); fake_in(f, PN_IN_CHIP, 0, 0, NULL); fake_in(f, PN_IN_UNDO, 0, 0, NULL);
    fake_free(f);
}

/* ==================== 对话 ==================== */

static const char *talk_js(const char *id, long long at, const char *who, const char *text, const char *more)
{
    static char b[2048]; snprintf(b, sizeof b, "{\"items\":[{\"id\":\"%s\",\"at\":%lld,\"who\":\"%s\",\"text\":\"%s\"%s}]}", id, at, who, text, more); return b;
}
#define TALK(f, id, at, who, text, more) RPC_OK((f), "talk_put", talk_js((id), (at), (who), (text), (more)))

PN_TEST(talk_order_update_and_times)
{
    fake_t *f = up(); const pn_home_vm_t *h = HOME(f);
    TALK(f, "t-3", AT(14, 1), "ai", "三", ""); TALK(f, "t-1", AT(9, 0) - 2 * 86400, "me", "一", "");
    TALK(f, "t-2", AT(22, 0) - 86400, "ai", "二", ",\"head\":\"标题\""); TALK(f, "t-4", AT(14, 3), "sys", "四", "");
    TALK(f, "t-5", AT(14, 9), "me", "五", "");
    REQUIRE(h->n_talk == 5); CHECK_STR(h->talk[0].text, "一"); CHECK_STR(h->talk[0].at, "11-24"); CHECK_INT(h->talk[0].who, 1);
    CHECK_STR(h->talk[1].at, "昨天"); CHECK_STR(h->talk[1].head, "标题"); CHECK_INT(h->talk[1].who, 0);
    CHECK_STR(h->talk[2].at, "14:01"); CHECK_STR(h->talk[3].at, ""); CHECK_INT(h->talk[3].who, 2);
    CHECK_STR(h->talk[4].at, "14:09");      /* 隔了一会儿才再写时间 */
    TALK(f, "t-3", AT(14, 1), "ai", "三改", ",\"undone\":true,\"link\":{\"label\":\"看看\"}"); CHECK_INT(h->n_talk, 5);
    CHECK_STR(h->talk[2].text, "三改"); CHECK(h->talk[2].undone); CHECK_STR(h->talk[2].link, "");       /* 撤销了的不留按钮 */
    TALK(f, "t-3", AT(14, 5), "ai", "三又改", ""); CHECK_INT(h->n_talk, 5); CHECK_STR(h->talk[3].text, "三又改"); CHECK(!h->talk[3].undone);
    CHECK_STR(h->talk[4].text, "五");
    TALK(f, "t-3", 0, "ai", "没带时间的更新", ""); CHECK_STR(h->talk[3].text, "没带时间的更新"); CHECK_INT(h->n_talk, 5);
    /* 没带时间的还排在原来的时刻；改了时间的跟着挪 */
    TALK(f, "t-6", AT(14, 4), "me", "六", ""); CHECK_STR(h->talk[3].text, "六"); CHECK_STR(h->talk[4].text, "没带时间的更新");
    TALK(f, "t-6", AT(14, 8), "me", "六", ""); CHECK_STR(h->talk[4].text, "六"); CHECK_INT(h->n_talk, 6);
    TO(f, 24, 1); CHECK_STR(h->talk[2].at, "昨天"); CHECK_STR(h->talk[0].at, "11-24"); CHECK_STR(h->talk[1].at, "11-25");
    fake_free(f);
}

PN_TEST(talk_keeps_last_thirty)
{
    fake_t *f = up(); char id[16]; const pn_home_vm_t *h = HOME(f);
    for (int i = 0; i < 40; i++) { snprintf(id, sizeof id, "t-%d", i); TALK(f, id, AT(8, 0) + i * 60, "ai", id, ""); }
    CHECK_INT(h->n_talk, PN_MAX_TALK); CHECK_STR(h->talk[0].text, "t-10"); CHECK_STR(h->talk[29].text, "t-39");
    TALK(f, "t-old", AT(7, 0), "ai", "比留着的都旧", ""); CHECK_INT(h->n_talk, PN_MAX_TALK); CHECK_STR(h->talk[0].text, "t-10");
    TALK(f, "t-mid", AT(8, 20) + 30, "ai", "插中间", ""); CHECK_STR(h->talk[0].text, "t-11"); CHECK_STR(h->talk[9].text, "t-20");
    CHECK_STR(h->talk[10].text, "插中间"); CHECK_STR(h->talk[11].text, "t-21");
    for (int i = 0; i < 35; i++) pn_talk_add(f->c, PNE_TALK_WHO_SYS, NULL, "背夹说的", NULL);
    fake_settle(f); CHECK_INT(h->n_talk, PN_MAX_TALK); CHECK_STR(h->talk[0].text, "背夹说的"); CHECK_INT(h->talk[29].who, 2);
    fake_free(f);
}

PN_TEST(talk_bad_input)
{
    fake_t *f = up(); TALK(f, "t-1", AT(14, 0), "ai", "好的", "");
    RPC_ERR(f, "talk_put", "{}", "bad_field:items"); RPC_ERR(f, "talk_put", "{\"items\":3}", "bad_field:items");
    RPC_OK(f, "talk_put", "{\"items\":[]}");
    static const char *B[] = { "{\"items\":[7]}",
        "{\"items\":[{\"id\":\"t-2\",\"at\":0,\"who\":\"ai\",\"text\":\"好的在前\"},{\"id\":\"a b\",\"at\":0,\"who\":\"ai\",\"text\":\"x\"}]}",
        "{\"items\":[{\"id\":\"t-2\",\"at\":0,\"who\":\"ai\"}]}", "{\"items\":[{\"id\":\"t-2\",\"at\":0,\"who\":\"ai\",\"text\":\"\"}]}",
        "{\"items\":[{\"id\":\"t-2\",\"at\":5,\"who\":\"ai\",\"text\":\"x\"}]}",
        "{\"items\":[{\"id\":\"t-2\",\"at\":-1,\"who\":\"ai\",\"text\":\"x\"}]}",
        "{\"items\":[{\"id\":\"t-2\",\"at\":1795773100,\"who\":\"ai\",\"text\":\"x\"}]}",
        "{\"items\":[{\"id\":\"0123456789012345678901234567890123456789\",\"at\":0,\"who\":\"ai\",\"text\":\"x\"}]}",
        "{\"items\":[{\"id\":\"t-2\",\"at\":0,\"who\":7,\"text\":\"x\"}]}" };
    for (int i = 0; i < (int)PN_ARRAY_LEN(B); i++) { RPC_ERR(f, "talk_put", B[i], "bad_field:items"); CHECK_INT(HOME(f)->n_talk, 1); }      /* 一条坏就整批不要，不留半批 */
    char big[4000] = "{\"items\":[";
    for (int i = 0; i < 12; i++) {
        char one[160];
        snprintf(one, sizeof one, "%s{\"id\":\"b-%d\",\"at\":0,\"who\":\"alien\",\"text\":\"第 %d 条\",\"extra\":null,\"head\":null}", i ? "," : "", i, i);
        strcat(big, one);
    }
    strcat(big, "]}");
    RPC_OK(f, "talk_put", big); CHECK_INT(HOME(f)->n_talk, 9); CHECK_STR(HOME(f)->talk[8].id, "b-7");
    CHECK_INT(HOME(f)->talk[8].who, 0);      /* 一次最多 8 条；不认识的说话人当助理 */
    pn_talk_add(f->c, 9, NULL, "谁说的", NULL); pn_talk_add(f->c, 0, NULL, NULL, NULL); pn_talk_add(f->c, 0, "", "", NULL); fake_settle(f);
    CHECK_INT(HOME(f)->n_talk, 10); CHECK_INT(HOME(f)->talk[9].who, 2);
    fake_free(f);
}

PN_TEST(talk_survives)
{
    for (int how = -1; how < 2; how++) {
        fake_t *f = up(); pn_m_btn_t l = { .run = PNE_RUN_NAV, .has = PN_M_BTN_HAS_RUN }; PN_COPY(l.label, "导航过去");
        TALK(f, "t-1", AT(14, 0), "me", "帮我叫车", ""); fake_run(f, 2000); pn_talk_add(f->c, PNE_TALK_WHO_AI, "已叫车", "车还有 3 分钟到", &l);
        fake_run(f, 2000); TALK(f, "t-2", AT(14, 1), "ai", "没来得及存", "");
        if (how < 0) fake_reboot(f); else fake_power_cut(f, (fake_cut_t)how);
        fake_settle(f); const pn_home_vm_t *h = HOME(f); REQUIRE(h->n_talk == 2); CHECK_STR(h->talk[0].text, "帮我叫车");
        CHECK_STR(h->talk[1].head, "已叫车"); CHECK_STR(h->talk[1].link, "导航过去"); CHECK(!strncmp(h->talk[1].id, "tk-", 3));
        CHECK_INT(h->voice, 0);
        fake_in(f, PN_IN_LINK, 0, 0, h->talk[1].id); CHECK_INT(f->sv.n_act, 1); CHECK_INT(f->sv.act[0].run, PNE_RUN_NAV);
        fake_free(f);
    }
}

PN_TEST(talk_links)
{
    fake_t *f = up();
    TALK(f, "t-1", AT(14, 0), "ai", "a", ",\"link\":{\"label\":\"看录音\",\"do\":{\"type\":\"open_phone\",\"arg\":\"rec:r261126\"}}");
    CHECK_STR(HOME(f)->talk[0].link, "看录音");
    fake_in(f, PN_IN_LINK, 0, 0, "t-1"); CHECK_INT(f->sv.n_act, 1); CHECK_STR(f->sv.act_arg[0], "rec:r261126");
    TALK(f, "t-2", AT(14, 1), "ai", "b", ",\"link\":{\"label\":\"回复参加\",\"run\":\"ding_accept\",\"arg\":\"ev-1430\"}");
    fake_in(f, PN_IN_LINK, 0, 0, "t-2"); CHECK_INT(f->sv.act[1].run, PNE_RUN_DING_ACCEPT); CHECK_STR(f->sv.act[1].ref, "ev-1430");
    CHECK(f->sv.act_confirmed[1]);
    TALK(f, "t-3", AT(14, 2), "ai", "c", ",\"link\":{\"label\":\"叫车\",\"run\":\"ride_order\",\"arg\":\"ev-1900\"}");
    fake_in(f, PN_IN_LINK, 0, 0, "t-3"); CHECK_INT(f->sv.n_act, 2); CHECK_INT(f->sv.n_ride_open, 1); CHECK_STR(f->sv.open_event, "ev-1900");
    CHECK_INT(f->sv.fx[PN_HAP_EDGE], 0); pn_ov_close(f->c);      /* 花钱的只打开，不从旧对话里直接下单 */
    TALK(f, "t-4", AT(14, 3), "ai", "d", ",\"link\":{\"label\":\"比价\",\"run\":\"price_query\"}"); fake_in(f, PN_IN_LINK, 0, 0, "t-4");
    CHECK_INT(f->sv.n_price_open, 1); pn_ov_close(f->c);
    TALK(f, "t-5", AT(14, 4), "ai", "没有按钮的一句", ""); int e = f->sv.fx[PN_HAP_EDGE]; fake_in(f, PN_IN_LINK, 0, 0, "t-5");
    CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1);
    phone(f, false); e = f->sv.fx[PN_HAP_EDGE]; fake_in(f, PN_IN_LINK, 0, 0, "t-2"); CHECK_INT(f->sv.n_act, 2);
    CHECK_STR(HOME(f)->info, "手机没连上，连上以后再点"); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 1); fake_run(f, 6100);
    CHECK_STR(HOME(f)->info, "手机没连上，连上以后我再找你");
    fake_in(f, PN_IN_LINK, 0, 0, "t-3"); CHECK_INT(f->sv.n_ride_open, 1); f->sv.has_ride = true; fake_in(f, PN_IN_LINK, 0, 0, "t-3");
    CHECK_INT(f->sv.n_ride_open, 2); pn_ov_close(f->c);      /* 已经有单：没连手机也能看 */
    fake_in(f, PN_IN_LINK, 0, 0, "t-4"); CHECK_INT(f->sv.n_price_open, 1); phone(f, true);
    TALK(f, "t-2", AT(14, 1), "ai", "b", ",\"undone\":true,\"link\":{\"label\":\"回复参加\",\"run\":\"ding_accept\"}"); int n = f->sv.n_act;
    e = f->sv.fx[PN_HAP_EDGE]; fake_in(f, PN_IN_LINK, 0, 0, "t-2"); fake_in(f, PN_IN_LINK, 0, 0, "没有这条"); fake_in(f, PN_IN_LINK, 0, 0, NULL);
    CHECK_INT(f->sv.n_act, n); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 3);
    f->sv.n_act = 32; fake_in(f, PN_IN_LINK, 0, 0, "t-1"); CHECK_STR(HOME(f)->info, "没办成，再点一次");
    fake_free(f);
}

PN_TEST(own_line_starts_clean)
{
    /* 手机刚发来一条带标题、带按钮、撤销了的，背夹自己再说一句：不能沾上它的 */
    fake_t *f = up(); TALK(f, "t-1", AT(14, 0), "me", "帮我叫车", ",\"head\":\"标题\",\"undone\":true,\"link\":{\"label\":\"看看\",\"run\":\"nav\"}");
    pn_talk_add(f->c, PNE_TALK_WHO_SYS, NULL, "录音存好了", NULL); fake_settle(f); const pn_talk_vm_t *t = &HOME(f)->talk[1]; REQUIRE(HOME(f)->n_talk == 2);
    CHECK_STR(t->text, "录音存好了"); CHECK_STR(t->head, ""); CHECK_STR(t->link, ""); CHECK(!t->undone);
    fake_free(f);
}

PN_TEST(voice_in_the_chat)
{
    fake_t *f = up(); pn_talk_voice(f->c, 1, "帮我叫个"); fake_settle(f); CHECK_INT(HOME(f)->voice, 1); CHECK_STR(HOME(f)->heard, "帮我叫个");
    pn_talk_voice(f->c, 2, "帮我叫个车"); fake_settle(f); CHECK_INT(HOME(f)->voice, 2); CHECK_STR(HOME(f)->heard, "帮我叫个车");
    pn_talk_voice(f->c, 0, "帮我叫个车"); fake_settle(f); CHECK_INT(HOME(f)->voice, 0); CHECK_STR(HOME(f)->heard, ""); pn_talk_voice(f->c, 200, "x");
    fake_settle(f); CHECK_INT(HOME(f)->voice, 0); pn_talk_voice(f->c, 1, NULL); fake_settle(f); CHECK_INT(HOME(f)->voice, 1);
    CHECK_STR(HOME(f)->heard, "");
    fake_free(f);
}

PN_TEST(decisions_show_up_in_the_chat)
{
    fake_t *f = up(); PUT_JOIN(f); PUT_PRICE(f); TO(f, 14, 25); fake_run(f, 1000); const pn_home_vm_t *h = HOME(f);
    fake_in(f, PN_IN_CARD_YES, 0, 0, "c-join"); REQUIRE(h->n_talk == 1); CHECK_STR(h->talk[0].at, "14:25");
    CHECK_STR(h->talk[0].text, "14:30 产品评审，钉钉会议，李娜发起，6 个人"); CHECK_INT(h->talk[0].who, 0);      /* 结果那一行由办事的模块补 */
    pn_card_answer(f->c, "c-price", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL); fake_settle(f); REQUIRE(h->n_talk == 3);
    CHECK_STR(h->talk[2].text, "不比了 · 你自己订"); CHECK_INT(h->talk[2].who, 2);
    CHECK_STR(h->talk[1].text, "周五 10:00 去上海见王敏，还没订票，我比了 3 个航班");
    fake_free(f);
}

/* ==================== 总览 ==================== */

static const pn_row_vm_t *app(fake_t *f, const char *id)
{
    for (int i = 0; i < LIST(f)->n; i++) if (!strcmp(LIST(f)->rows[i].id, id)) return &LIST(f)->rows[i]; static const pn_row_vm_t none; CHECK(false);
    return &none;
}
static void tap(fake_t *f, const char *id) { const pn_row_vm_t *r = app(f, id); if (r->arg > 0) fake_in(f, PN_IN_GO, r->arg, 0, NULL); else fake_in(f, PN_IN_BTN, 0, 0, id); }

PN_TEST(overview_rows)
{
    fake_t *f = up(); f->sv.fs.st = PNE_FS_STATE_OK; f->sv.fs.free_min = 1860; f->sv.fs.unsynced = 0; fake_in(f, PN_IN_GO, PN_PG_APPS, 0, NULL);
    const pn_list_vm_t *l = LIST(f);
    static const char *want[] = { "助理能办的事", "钉钉会议", "叫车", "比价", "背夹自己的", "会议纪要", "名片", "AI 助理", "来电助理", "存储", "更多", "设置", "硬件自检" };
    CHECK_STR(l->title, "总览"); CHECK_STR(l->foot, "右键单按 · 回主页"); REQUIRE(l->n == (int)PN_ARRAY_LEN(want));
    for (int i = 0; i < l->n; i++) {
        CHECK_STR(l->rows[i].title, want[i]); CHECK_INT(l->rows[i].kind, i == 0 || i == 4 || i == 10 ? PN_ROW_HEADER : PN_ROW_NAV);
        if (l->rows[i].kind == PN_ROW_NAV) { CHECK(l->rows[i].sub[0]); CHECK(l->rows[i].icon != 0); }
    }
    CHECK_STR(app(f, "ding")->sub, "钉钉日历 · 会前 5 分钟叫你"); CHECK_STR(app(f, "ride")->sub, "滴滴 · 高德算路程");
    CHECK_STR(app(f, "price")->sub, "飞猪 · 途牛 · 同程"); CHECK_STR(app(f, "meet")->sub, "按住左键就能录");
    CHECK_STR(app(f, "badge")->sub, "先在手机 App 里做一张"); CHECK_STR(app(f, "ai")->sub, "按住侧边 AI 键说");
    CHECK_STR(app(f, "fs")->sub, "还能录约 31 小时"); CHECK_STR(app(f, "set")->sub, "设备与账号 · 勿扰 · 关机");
    CHECK_STR(app(f, "diag")->sub, "查一遍屏、声音、按键和连接");
    CHECK(!LEFT(f)); CHECK(!RIGHT(f));
    fake_free(f);
}

PN_TEST(overview_is_live)
{
    fake_t *f = up(); fake_in(f, PN_IN_GO, PN_PG_APPS, 0, NULL);
    ev_add(f, "ev-1430", "产品评审", AT(14, 30), AT(15, 30), PNE_EVENT_KIND_ONLINE, false);
    ev_add(f, "ev-1900", "鹿港小镇晚饭", AT(19, 0), AT(21, 0), PNE_EVENT_KIND_PLACE, true); CHECK_STR(app(f, "ding")->sub, "14:30 产品评审");
    CHECK_STR(app(f, "ride")->sub, "19:00 鹿港小镇晚饭");
    PUT_JOIN(f); PUT_RIDE(f); CHECK_STR(app(f, "ding")->sub, "14:25 提醒你"); CHECK_STR(app(f, "ride")->sub, "18:10 提醒你");
    CHECK_INT(app(f, "ding")->tone, PN_TONE_T2); TO(f, 14, 25); CHECK_STR(app(f, "ding")->sub, "有一件等你决定");
    CHECK_INT(app(f, "ding")->tone, PN_TONE_ACCENT); RIGHT(f);
    f->sv.set.push_join = false; note_bus(f, PN_BUS_SETTINGS, 0); CHECK_STR(app(f, "ding")->sub, "入会提醒关着"); f->sv.set.push_join = true;
    rec(f, true); CHECK_STR(app(f, "meet")->sub, "正在录音"); CHECK_INT(app(f, "meet")->tone, PN_TONE_DANGER);
    CHECK_INT(app(f, "meet")->arg, PN_PG_REC); rec(f, false); CHECK_INT(app(f, "meet")->arg, PN_PG_MEET);
    f->sv.fs.st = PNE_FS_STATE_OK; f->sv.fs.free_min = 3; note_bus(f, PN_BUS_FS, 0); CHECK_STR(app(f, "meet")->sub, "存不下了");
    CHECK_INT(app(f, "meet")->tone, PN_TONE_WARN);
    f->sv.badge_ready = true; dnd(f, true); CHECK_STR(app(f, "badge")->sub, "见面时亮出来 · 主页按右键"); CHECK_STR(app(f, "set")->sub, "勿扰开着");
    dnd(f, false);
    f->sv.fs.st = PNE_FS_STATE_OK; f->sv.fs.free_min = 25; f->sv.fs.unsynced = 2; note_bus(f, PN_BUS_FS, 0);
    CHECK_STR(app(f, "fs")->sub, "还能录约 25 分钟 · 2 场没回传");
    f->sv.fs.st = PNE_FS_STATE_NONE; note_bus(f, PN_BUS_FS, 0); CHECK_STR(app(f, "fs")->sub, "没找到录音盘");
    CHECK_INT(app(f, "fs")->tone, PN_TONE_WARN); f->sv.fs.st = PNE_FS_STATE_FAULT; note_bus(f, PN_BUS_FS, 0);
    CHECK_STR(app(f, "fs")->sub, "录音盘有问题，点开看看"); CHECK_INT(app(f, "fs")->tone, PN_TONE_WARN); f->sv.fs.st = PNE_FS_STATE_USB;
    note_bus(f, PN_BUS_FS, 0); CHECK_STR(app(f, "fs")->sub, "正连着电脑");
    f->sv.call.popup = false; note_bus(f, PN_BUS_SETTINGS, 0); CHECK_STR(app(f, "call")->sub, "来电弹屏关着"); f->sv.call.popup = true;
    f->sv.call.handoff_ok = false; f->sv.call.answer_when = PNE_CALL_WHEN_ALWAYS; note_bus(f, PN_BUS_SETTINGS, 0);
    CHECK_STR(app(f, "call")->sub, "来电弹出来给你看");       /* 转接没验证过，不说会替你接 */
    f->sv.call.handoff_ok = true; note_bus(f, PN_BUS_SETTINGS, 0); CHECK_STR(app(f, "call")->sub, "来电都先替你接");
    f->sv.call.answer_when = PNE_CALL_WHEN_BUSY; note_bus(f, PN_BUS_SETTINGS, 0); CHECK_STR(app(f, "call")->sub, "你没空时替你接");
    f->sv.diag_on = true; note_bus(f, PN_BUS_TICK_MIN, 0); CHECK_STR(app(f, "diag")->sub, "正在自检");
    RPC_OK(f, "card_del", "{\"id\":\"c-ride\"}"); phone(f, false); CHECK_STR(app(f, "ride")->sub, "手机没连上");
    CHECK_STR(app(f, "price")->sub, "手机没连上");
    fake_free(f);
}

PN_TEST(overview_taps)
{
    fake_t *f = up();
    static const struct { const char *id; int page; } G[] = { { "meet", PN_PG_MEET }, { "badge", PN_PG_BADGE }, { "call", PN_PG_CALL_SET },
        { "fs", PN_PG_STORAGE }, { "set", PN_PG_SETTINGS }, { "diag", PN_PG_DIAG }, { "ding", PN_PG_AGENDA } };
    for (int i = 0; i < (int)PN_ARRAY_LEN(G); i++) {
        fake_in(f, PN_IN_GO, PN_PG_APPS, 0, NULL); tap(f, G[i].id); CHECK_INT(pn_page(f->c), G[i].page);
        fake_in(f, PN_IN_HOME, 0, 0, NULL); fake_in(f, PN_IN_GO, PN_PG_APPS, 0, NULL); fake_in(f, PN_IN_BTN, 0, 0, G[i].id);
        CHECK_INT(pn_page(f->c), G[i].page); fake_in(f, PN_IN_HOME, 0, 0, NULL);      /* 界面一律发 BTN 也行 */
    }
    fake_in(f, PN_IN_GO, PN_PG_APPS, 0, NULL); tap(f, "ride"); CHECK_INT(f->sv.n_ride_open, 1); CHECK_STR(f->sv.open_card, "");
    CHECK_STR(f->sv.open_event, ""); pn_ov_close(f->c); ev_add(f, "ev-1900", "晚饭", AT(19, 0), AT(21, 0), PNE_EVENT_KIND_PLACE, true);
    tap(f, "ride"); CHECK_STR(f->sv.open_event, "ev-1900"); pn_ov_close(f->c);
    PUT_RIDE(f); PUT_JOIN(f); tap(f, "ride"); CHECK_STR(f->sv.open_card, "c-ride"); pn_ov_close(f->c); tap(f, "ding"); CHECK_INT(OV(f), PN_OV_CARD);
    CHECK_STR(CARD(f)->id, "c-join"); RIGHT(f); tap(f, "price"); CHECK_INT(f->sv.n_price_open, 1); pn_ov_close(f->c); PUT_PRICE(f); fake_run(f, 100);
    if (OV(f)) RIGHT(f); tap(f, "price"); CHECK_STR(f->sv.open_card, "c-price"); pn_ov_close(f->c);
    int k = f->sv.fx[PN_HAP_TICK]; tap(f, "ai"); CHECK_STR(LIST(f)->foot, "按住侧边的 AI 键，说完松开"); CHECK_INT(f->sv.fx[PN_HAP_TICK], k + 1);
    fake_run(f, 6100); CHECK_STR(LIST(f)->foot, "右键单按 · 回主页");
    int nr = f->sv.n_ride_open, np = f->sv.n_price_open; phone(f, false); tap(f, "ride"); CHECK_INT(f->sv.n_ride_open, nr);
    CHECK_STR(LIST(f)->foot, "手机没连上，现在叫不了车"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); tap(f, "price"); CHECK_INT(f->sv.n_price_open, np);
    CHECK_STR(LIST(f)->foot, "手机没连上，现在查不了价");
    f->sv.has_ride = true; tap(f, "ride"); CHECK_INT(f->sv.n_ride_open, nr + 1); CHECK_STR(f->sv.open_card, "");
    pn_ov_close(f->c);       /* 有单在跑：没连也能看 */
    fake_in(f, PN_IN_HOME, 0, 0, NULL); CHECK(strstr(HOME(f)->info, "查不了价") == NULL);      /* 在总览说的话不带到主页 */
    fake_in(f, PN_IN_GO, PN_PG_APPS, 0, NULL); int pg = pn_page(f->c); fake_in(f, PN_IN_BTN, 3, 0, NULL); fake_in(f, PN_IN_BTN, 0, 0, "nope");
    CHECK_INT(pn_page(f->c), pg);
    fake_free(f);
}

/* 假的设置页：总览和它共用一份列表 */
static void fill_set(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov) { HOME_BLANK(&m->list); PN_COPY(m->list.title, "设置"); m->list.n = 1; }
const pn_module_t pn_mod_settings = { .name = "settings", .pages = 1ULL << PN_PG_SETTINGS, .fill = fill_set };

static int n_rang;
static void ring(pn_core_t *c, void *arg) { n_rang++; }

PN_TEST(wipe_while_saying_something)
{
    /* 总览上正说着「现在叫不了车」时清空：话收掉；自己的定时器要先停再清，不然会把别人的也弄丢 */
    fake_t *f = up(); pn_timer_t a = { 0 }, b = { 0 }; n_rang = 0; phone(f, false); fake_in(f, PN_IN_GO, PN_PG_APPS, 0, NULL); pn_timer_start(f->c, &a, 10000, ring, NULL);
    tap(f, "ride"); CHECK_STR(LIST(f)->foot, "手机没连上，现在叫不了车"); pn_timer_start(f->c, &b, 10000, ring, NULL);
    f->sv.bound = false; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); CHECK_STR(LIST(f)->foot, "右键单按 · 回主页"); fake_run(f, 10100); CHECK_INT(n_rang, 2);
    /* 清空时开着的是别人的页，用的也是这份列表：要让它重新填，不能留一张白页 */
    fake_in(f, PN_IN_GO, PN_PG_SETTINGS, 0, NULL); CHECK_STR(LIST(f)->title, "设置"); pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); CHECK_STR(LIST(f)->title, "设置"); CHECK_INT(LIST(f)->n, 1);
    fake_free(f);
}

PN_TEST(view_revisions_only_grow)
{
    fake_t *f = up(); uint32_t h = HOME(f)->rev; PUT_PRICE(f); CHECK(HOME(f)->rev > h); h = HOME(f)->rev; fake_run(f, 3000); CHECK(HOME(f)->rev >= h);
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-price"); uint32_t k = CARD(f)->rev; CHECK(k > 0);
    PUT(f, "c-price", "price", 1, AT(9, 0), AT(20, 0), 2, PRICE_KEYS); CHECK(CARD(f)->rev > k); fake_in(f, PN_IN_GO, PN_PG_APPS, 0, NULL);
    uint32_t l = LIST(f)->rev; phone(f, false); CHECK(LIST(f)->rev > l);
    fake_free(f);
}
PN_MAIN()
