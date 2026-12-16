/*
 * test_phone.c —— 和别人真的模块合在一起走：真的按键、导航、屏、日程、叫车、录音、连接、配对，对面一台说真协议的假手机。
 * 只看接不接得上：按一下，手机收到什么、主页和弹层变成什么。各种边角在 test_card*.c、test_home.c 里，那边别的模块是假的。
 */
#include "home_util.h"
#include "fake_phone.h"

#define KEY_L(f) do { fake_press((f), PN_KEY_LEFT, 80); phone_run((f), 200); } while (0)
#define KEY_R(f) do { fake_press((f), PN_KEY_RIGHT, 80); phone_run((f), 200); } while (0)
#define PTO(f, h, m) phone_run((f), AT((h), (m)) * 1000 - (f)->epoch)
#define CALL_KEYS "\"pill\":\"李娜打来过\",\"title\":\"李娜打来过，回拨吗\",\"facts\":\"李娜 14:02 打来，没接到\",\"yes\":\"回拨\",\"no\":\"不用\",\"yes_run\":\"callback\""
#define CAL_JS "{\"rev\":1,\"full\":true,\"first\":true,\"more\":false,\"events\":[{\"id\":\"ev-1430\",\"title\":\"产品评审\",\"start\":1795674600,\"end\":1795678200,\"kind\":\"online\",\"who\":\"李娜\"}]}"

/* 绑好、回到主页、屏亮着 */
static fake_t *on(phone_t **p)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); fake_caps_all(f); fake_run(f, 3500);       /* 开机画面放完 */
    *p = phone_new(f, 0, PN_LINE_BLE); CHECK(phone_ready(*p)); fake_in(f, PN_IN_HOME, 0, 0, NULL); phone_run(f, 2000); phone_push_clear(*p);
    return f;
}
static void off(fake_t *f) { CHECK_INT(f->n_err, 0); phone_free(f); fake_free(f); }
static const char *ack_of(const phone_t *p, int nth, const char *id) { const cJSON *a = phone_push(p, "card_ack", nth); return !strcmp(pn_js(a, "id", ""), id) ? pn_js(a, "key", "") : "不是这张"; }
static void act_put(phone_t *p, const char *run, const char *st, const char *title)
{
    char b[400]; const cJSON *a = phone_push(p, "act_do", -1);
    PN_FMT(b, "{\"act_id\":\"%s\",\"run\":\"%s\",\"st\":\"%s\",\"title\":\"%s\",\"text\":\"\"}", pn_js(a, "act_id", ""), run, st, title); PHONE_OK(p, "act_put", b); phone_run(p->f, 200);
}

PN_TEST(join_from_card_to_phone_and_back)
{
    phone_t *p; fake_t *f = on(&p); const pn_home_vm_t *h = HOME(f); PHONE_OK(p, "cal_sync", CAL_JS);
    PHONE_OK(p, "card_put", card_js("c-join", "join", 0, AT(14, 25), AT(14, 40), 1, JOIN_KEYS)); CHECK_STR(h->info, "现在没事。到点我来：14:25 叫你入会");
    PTO(f, 14, 20); CHECK(pn_screen(f->c) < PN_SCR_DIM); PTO(f, 14, 25); phone_run(f, 1500);
    CHECK_INT(pn_screen(f->c), PN_SCR_ON); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(pn_sheet(f->c), PN_SHEET_MID); CHECK_STR(h->card_id, "c-join"); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    KEY_L(f); CHECK_INT(pn_ov(f->c), PN_OV_JOIN); CHECK_INT(phone_push_n(p, "card_ack"), 1); CHECK_STR(ack_of(p, 0, "c-join"), "yes"); REQUIRE(phone_push_n(p, "act_do") == 1);
    const cJSON *a = phone_push(p, "act_do", 0); CHECK_STR(pn_js(a, "card_id", ""), "c-join"); CHECK_STR(pn_js(a, "ref", ""), "ev-1430"); CHECK(pn_jb(a, "confirmed", false));
    /* 没等到手机说办好，就不说办好 */
    CHECK_STR(h->info, "正在手机上打开"); CHECK_INT(pn_card_done_today(f->c), 0); act_put(p, "ding_join", "running", "正在打开钉钉"); CHECK_INT(pn_card_done_today(f->c), 0);
    act_put(p, "ding_join", "handed_off", "已在钉钉打开"); CHECK_INT(pn_card_done_today(f->c), 1); CHECK_STR(h->info, "已在钉钉打开");
    KEY_R(f); CHECK_INT(pn_ov(f->c), PN_OV_NONE); phone_run(f, 6000); CHECK_STR(h->info, "办好了。下一件：14:30 产品评审"); CHECK_STR(h->meta, "今天替你办了 1 件 · 往上拉看今天的对话");
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); REQUIRE(BOX(f)->n == 1); CHECK_STR(BOX(f)->rows[0].sub, "已在钉钉打开"); CHECK_INT(phone_push_n(p, "card_ack"), 1);
    off(f);
}

PN_TEST(phone_never_answers)
{
    phone_t *p; fake_t *f = on(&p); PHONE_OK(p, "card_put", card_js("c-call", "call", 1, AT(14, 0), 0, 1, CALL_KEYS)); phone_run(f, 1500); p->ack = false;
    KEY_L(f); CHECK_STR(HOME(f)->info, "交给手机去拨了"); int s = 0; while (!strstr(HOME(f)->info, "没回应") && s++ < 30) phone_run(f, 500);
    CHECK_STR(HOME(f)->info, "手机没回应，去手机上看看"); CHECK_INT(pn_card_done_today(f->c), 0); CHECK_INT(phone_push_n(p, "act_do"), 1);       /* 不自动再办一次 */
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); REQUIRE(BOX(f)->n == 1); CHECK_STR(BOX(f)->rows[0].sub, "手机没回应，去手机上看看");
    off(f);
}

/* 断线时按了不办、有一张过期，还断了一次电：连上以后手机都知道，而且各只知道一次 */
PN_TEST(decided_while_away)
{
    phone_t *p; fake_t *f = on(&p); PHONE_OK(p, "card_put", card_js("c-price", "price", 1, AT(9, 0), AT(20, 0), 1, PRICE_KEYS)); PHONE_OK(p, "card_put", card_js("c-x", "info", 2, AT(14, 0), AT(14, 7), 1, PLAIN_KEYS));
    phone_run(f, 1500); phone_away(p); phone_run(f, 1000); CHECK_STR(HOME(f)->card_id, "c-price"); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); PTO(f, 14, 8); CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(phone_push_n(p, "card_ack"), 0);
    fake_power_cut(f, FAKE_CUT_SYNCED); fake_caps_all(f); fake_run(f, 3500); REQUIRE(phone_ready(p)); phone_run(f, 3000);
    REQUIRE(phone_push_n(p, "card_ack") == 2); CHECK_STR(ack_of(p, 0, "c-price"), "no"); CHECK_STR(ack_of(p, 1, "c-x"), "expire"); CHECK_INT(pn_jn(phone_push(p, "card_ack", 0), "at", 0), AT(14, 5) + 8);
    PHONE_OK(p, "card_put", card_js("c-price", "price", 1, AT(9, 0), AT(20, 0), 1, PRICE_KEYS)); CHECK_INT(pn_card_count(f->c), 0);       /* 手机把旧卡又送一遍：不再冒出来 */
    phone_away(p); phone_run(f, 1000); REQUIRE(phone_ready(p)); phone_run(f, 3000); CHECK_INT(phone_push_n(p, "card_ack"), 2);
    off(f);
}

PN_TEST(chips_change_the_card)
{
    phone_t *p; fake_t *f = on(&p); PHONE_OK(p, "card_put", card_js("c-ride", "ride", 1, AT(14, 0), AT(19, 0), 1, RIDE_KEYS)); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-ride"); phone_run(f, 1100);
    fake_in(f, PN_IN_CHIP, 1, 0, NULL); phone_run(f, 200); REQUIRE(phone_push_n(p, "card_ack") == 1); CHECK_STR(ack_of(p, 0, "c-ride"), "chip"); CHECK_STR(pn_js(phone_push(p, "card_ack", 0), "chip", ""), "lux"); CHECK(!CARD(f)->yes.on);
    PHONE_OK(p, "card_put", card_js("c-ride", "ride", 1, AT(14, 0), AT(19, 0), 2, "\"pill\":\"专车约 ¥88\",\"title\":\"换成专车，约 ¥88\",\"yes\":\"叫车\",\"no\":\"不用\",\"yes_run\":\"ride_estimate\",\"chips\":[{\"key\":\"later10\",\"label\":\"晚 10 分钟出发\"},{\"key\":\"lux\",\"label\":\"换成专车\",\"sel\":true}]"));
    phone_run(f, 3500); CHECK_STR(CARD(f)->title, "换成专车，约 ¥88"); CHECK(CARD(f)->chips[1].sel); CHECK(CARD(f)->yes.on);
    /* 这次手机没理：恢复原样，说一声。断线重连以后也不补发，那时卡早不是那张了 */
    p->ack = false; fake_in(f, PN_IN_CHIP, 0, 0, NULL); CHECK(CARD(f)->chips[0].sel); phone_run(f, 3100); CHECK(!CARD(f)->chips[0].sel); CHECK_STR(CARD(f)->body, "手机没回应，条件没改成");
    int n = phone_push_n(p, "card_ack"); p->ack = true; phone_away(p); phone_run(f, 1000); REQUIRE(phone_ready(p)); phone_run(f, 3000); CHECK_INT(phone_push_n(p, "card_ack"), n);
    off(f);
}

/* 叫车弹层里按右键退回来：手机收到「先放着」，主页换下一张 */
PN_TEST(backing_out_of_a_ride)
{
    phone_t *p; fake_t *f = on(&p); PHONE_OK(p, "card_put", card_js("c-ride", "ride", 1, AT(14, 0), AT(19, 0), 1, RIDE_KEYS)); PHONE_OK(p, "card_put", card_js("c-x", "info", 2, AT(14, 0), 0, 1, PLAIN_KEYS)); phone_run(f, 1500);
    CHECK_STR(HOME(f)->card_id, "c-ride"); KEY_L(f); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK_INT(phone_push_n(p, "card_ack"), 0); phone_run(f, 1500); KEY_R(f);
    CHECK_INT(pn_ov(f->c), PN_OV_NONE); REQUIRE(phone_push_n(p, "card_ack") == 1); CHECK_STR(ack_of(p, 0, "c-ride"), "later"); CHECK_STR(HOME(f)->card_id, "c-x"); CHECK_INT(pn_card_count(f->c), 2);
    off(f);
}

/* 手机不在，背夹照自己的日程提醒；手机回来以后接着用手机那张，不响第二遍 */
PN_TEST(own_reminder_gives_way)
{
    phone_t *p; fake_t *f = on(&p); PHONE_OK(p, "cal_sync", CAL_JS); phone_away(p); PTO(f, 14, 25); phone_run(f, 500); CHECK_STR(HOME(f)->card_id, "ck-1430"); CHECK_STR(HOME(f)->yes.label, "知道了");
    int rings = f->hap[PN_HAP_SOFT]; REQUIRE(phone_ready(p)); PHONE_OK(p, "card_put", card_js("c-join", "join", 0, AT(14, 25), AT(14, 40), 1, JOIN_KEYS)); phone_run(f, 1500);
    CHECK_STR(HOME(f)->card_id, "c-join"); CHECK_STR(HOME(f)->yes.label, "加入会议"); CHECK_INT(pn_card_count(f->c), 1); CHECK_INT(f->hap[PN_HAP_SOFT], rings);
    const char *e; cJSON *r = phone_call(p, "card_list", NULL, &e); CHECK_STR(e, "ok"); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(r, "ids")), 1); cJSON_Delete(r);
    off(f);
}

PN_TEST(todo_done_from_the_card)
{
    phone_t *p; fake_t *f = on(&p);
    PHONE_OK(p, "todo_sync", "{\"rev\":3,\"full\":true,\"first\":true,\"more\":false,\"items\":[{\"id\":\"td-1\",\"rev\":1,\"title\":\"给王敏发报价\",\"state\":\"open\",\"from\":\"me\",\"remind_at\":1795673400,\"created_at\":1795670000,\"updated_at\":1795670000}]}");
    PTO(f, 14, 10); phone_run(f, 1500); CHECK_STR(HOME(f)->card_id, "rm-td-1"); CHECK_STR(HOME(f)->no.label, "晚点再说"); phone_push_clear(p); KEY_L(f);
    CHECK_STR(HOME(f)->info, "完成了"); const pn_m_todo_t *t = pn_todo_find(f->c, "td-1"); CHECK(t && t->state == PNE_TODO_STATE_DONE); CHECK_INT(phone_push_n(p, "card_ack"), 0);
    phone_run(f, 6000); CHECK_INT(phone_push_n(p, "todo_op"), 1);              /* 五秒里还能撤销，过了才告诉手机 */
    off(f);
}

/* 录着音来了一张：攒着。停了 4 秒后在纪要页上弹出来，右键退回，主页上还是它 */
PN_TEST(held_while_recording)
{
    phone_t *p; fake_t *f = on(&p); fake_press(f, PN_KEY_LEFT, 1300); phone_run(f, 1000); REQUIRE(pn_rec_on(f->c)); int rings = f->hap[PN_HAP_SOFT];
    PHONE_OK(p, "card_put", card_js("c-price", "price", 1, AT(9, 0), AT(20, 0), 1, PRICE_KEYS)); phone_run(f, 1000); fake_in(f, PN_IN_HOME, 0, 0, NULL); phone_run(f, 200);
    CHECK_STR(HOME(f)->info, "开会中，攒着 1 件，结束再说"); CHECK_INT(f->hap[PN_HAP_SOFT], rings); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    fake_press(f, PN_KEY_LEFT, 1300); phone_run(f, 3500); CHECK_INT(pn_ov(f->c), PN_OV_NONE); phone_run(f, 1500); CHECK_INT(pn_page(f->c), PN_PG_MINUTES); CHECK_INT(pn_ov(f->c), PN_OV_CARD); CHECK_STR(CARD(f)->id, "c-price");
    CHECK_INT(f->hap[PN_HAP_SOFT], rings + 1); KEY_R(f); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_STR(ack_of(p, 0, "c-price"), "later"); fake_in(f, PN_IN_HOME, 0, 0, NULL); phone_run(f, 200); CHECK_STR(HOME(f)->card_id, "c-price");
    off(f);
}

/* 到 15% 说没电了；在 15、16 之间来回跳时不跟着换话，充到 18% 或者插上线才算好 */
PN_TEST(low_battery_does_not_flicker)
{
    phone_t *p; fake_t *f = on(&p); static const struct { uint8_t pct; bool ext; const char *pill; } T[] = {
        { 16, false, "今天没别的事了" }, { 15, false, "电量 15%" }, { 16, false, "电量 16%" }, { 15, false, "电量 15%" }, { 17, false, "电量 17%" }, { 18, false, "今天没别的事了" },
        { 16, false, "今天没别的事了" }, { 14, false, "电量 14%" }, { 14, true, "今天没别的事了" }, { 14, false, "电量 14%" } };
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) {
        pn_ev_t e = { .type = PN_EV_BATT }; e.u.batt.pct = T[i].pct; e.u.batt.mv = 3600; e.u.batt.ext = T[i].ext; e.u.batt.temp_c = 31; fake_ev(f, e); phone_run(f, 100);
        CHECK_STR(HOME(f)->pill, T[i].pill);
    }
    off(f);
}
PN_MAIN()
