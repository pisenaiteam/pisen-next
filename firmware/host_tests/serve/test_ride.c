/* 叫车：估价、下单、找司机、上车、待付款、取消，以及没回音、断线、断电、清空 */
#include "serve_test.h"
#include "serve/pn_serve_i.h"

#define V (&fake_m(f)->ride)
#define CAR "\"product\":\"快车\",\"price_text\":\"约 ¥38\",\"dest\":\"鹿港小镇\",\"pickup\":\"公司南门\",\"route_s\":1500"
#define CHIPS "\"chips\":[{\"key\":\"later10\",\"label\":\"10 分钟后再提醒\"},{\"key\":\"lux\",\"label\":\"专车\"}]"
#define DRIVER "\"eta_min\":3,\"plate\":\"粤B·D2741\",\"car\":\"白色比亚迪秦\",\"driver\":\"李师傅\",\"cancel_fee\":\"可能要付取消费\""

static const char *put_at(fake_t *f, const char *act, const char *st, int64_t at, const char *more)
{
    static char j[3000];
    snprintf(j, sizeof j, "{\"ride\":{\"act_id\":\"%s\",\"st\":\"%s\",\"at\":%lld%s%s}}", act, st, (long long)at, *more ? "," : "", more);
    return j;
}
static void put(fake_t *f, const char *st, const char *more) { RPC_OK(f, "ride_put", put_at(f, "ac-1", st, f->epoch / 1000, more)); }
static void chip_card(fake_t *f, const char *id, bool lux)
{
    pn_m_card_t *k = calloc(1, sizeof *k);
    PN_COPY(k->id, id); k->kind = PNE_CARD_KIND_RIDE; k->n_chips = 1; PN_COPY(k->chips[0].key, "lux"); PN_COPY(k->chips[0].label, "专车"); k->chips[0].sel = lux;
    pn_card_put(f->c, k); fake_settle(f); free(k);
}
static void open_est(fake_t *f, const char *more)       /* 从卡上点叫车，估价回来，过了 1 秒保护 */
{
    pn_ride_open(f->c, "cr-1", "ev-1"); fake_settle(f);
    put(f, "estimate", more);
    fake_run(f, 1001);
}
static void order(fake_t *f) { open_est(f, CAR ",\"direct\":true," CHIPS); CHECK(fake_gesture(f, PN_G_LEFT, 0)); fake_run(f, 200); }
static bool line(fake_t *f, char *h, char *t, uint8_t *tone) { return pn_ride_line(f->c, h, PN_S_NAME, t, PN_S_HEAD, tone); }
#define LINE(want_h, want_t, want_tone) do { char h_[PN_S_NAME] = "", t_[PN_S_HEAD] = ""; uint8_t o_ = 99; CHECK(line(f, h_, t_, &o_)); CHECK_STR(h_, want_h); CHECK_STR(t_, want_t); CHECK_INT(o_, want_tone); } while (0)
static void no_line(fake_t *f) { char h[PN_S_NAME], t[PN_S_HEAD]; uint8_t o; CHECK(!line(f, h, t, &o)); }

/* 屏上任何地方都不许写成预约 */
static void no_appointment(fake_t *f)
{
    cJSON *d = fake_dump(f); char *s = cJSON_PrintUnformatted(d);
    CHECK(strstr(s, "出发") == NULL);
    cJSON_free(s); cJSON_Delete(d);
}

PN_TEST(full_trip)
{
    fake_t *f = up();
    pn_ride_open(f->c, "cr-1", "ev-1"); fake_settle(f);
    CHECK_INT(pn_ov(f->c), PN_OV_RIDE);
    pn_act_t *a = act_last(f, PNE_RUN_RIDE_ESTIMATE); REQUIRE(a);
    CHECK_STR(a->ref, "ev-1"); CHECK_STR(a->card_id, "cr-1"); CHECK(!act_ok(f, a));
    CHECK_STR(V->title, "正在估价"); CHECK(!V->yes.on); CHECK_STR(V->no.label, "先不叫"); CHECK(V->no.on);
    act_put(f, a, PNE_ACT_ST_RUNNING, true, "");
    CHECK_STR(V->title, "正在估价");

    put(f, "estimate", CAR ",\"direct\":true,\"depart\":1795688400," CHIPS);
    CHECK_STR(V->kicker, "叫车 · 滴滴估价"); CHECK_STR(V->title, "快车 · 约 ¥38");
    CHECK_STR(V->body, "确认后马上开始叫车，不是预约。");
    CHECK_STR(V->hint, "确认前不会下单、不会产生费用 · 估价几分钟内有效");
    CHECK_INT(V->n_cells, 3); CHECK_STR(V->cells[0].k, "去"); CHECK_STR(V->cells[0].v, "鹿港小镇"); CHECK_STR(V->cells[1].v, "25 分钟"); CHECK_STR(V->cells[2].v, "公司南门");
    CHECK_INT(V->n_chips, 2); CHECK_STR(V->chips[1].label, "专车"); CHECK(!V->chips[1].sel);
    CHECK_STR(V->yes.label, "确认叫车"); CHECK(V->yes.on); CHECK_INT(V->steps.n, 4); CHECK_INT(V->steps.s[0].st, PN_STEP_NOW);
    CHECK_INT(V->st, PNE_RIDE_ST_ESTIMATE);
    no_appointment(f); no_line(f); CHECK(pn_ride(f->c) == NULL);

    /* 价格刚出来的 1 秒里按左键不算 */
    fake_run(f, 900); CHECK(fake_gesture(f, PN_G_LEFT, 0)); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    fake_run(f, 101); CHECK(fake_gesture(f, PN_G_LEFT, 0));
    CHECK_STR(V->title, "正在下单"); CHECK(!V->yes.on); CHECK_STR(V->no.label, "");
    CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0);                 /* 先存盘 */
    fake_run(f, 100);
    size_t n; const char *doc = (const char *)fake_fs_get(f, PN_VOL_DATA, "st/ride.json", &n); REQUIRE(doc);
    CHECK(memmem(doc, n, "\"submit\"", 8) != NULL);
    a = act_last(f, PNE_RUN_RIDE_ORDER); REQUIRE(a);
    CHECK_STR(a->ref, "ac-1"); CHECK_STR(a->card_id, "cr-1"); CHECK(act_ok(f, a));
    LINE("正在下单", "滴滴回话之前别重复叫", PN_TONE_OK);
    for (int i = 0; i < 10; i++) fake_gesture(f, PN_G_LEFT, 0);
    fake_run(f, 1000); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1);

    act_put(f, a, PNE_ACT_ST_SUBMITTED, true, "");
    CHECK_STR(V->title, "正在找司机"); CHECK_STR(V->yes.label, "回主页等"); CHECK_STR(V->no.label, "取消"); CHECK(V->no.danger); CHECK_INT(V->steps.s[2].st, PN_STEP_NOW);
    CHECK_INT(f->sv.n_result, 1); CHECK_STR(f->sv.result[0].id, "cr-1"); CHECK_STR(f->sv.result[0].text, "已叫车"); CHECK(f->sv.result[0].counted);
    CHECK_INT(f->sv.n_talk, 0);                                                                                    /* 对话里那句由手机写 */
    LINE("正在叫车", "等司机接单", PN_TONE_OK); REQUIRE(pn_ride(f->c)); CHECK_STR(pn_ride(f->c)->act_id, "ac-1");
    put(f, "match", CAR); CHECK_INT(f->sv.n_result, 1);         /* 只报一次 */
    fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE);

    /* 接单：回到主页的人也要看见 */
    fake_run(f, 5000); int done = f->sv.fx[PN_HAP_DONE];
    put(f, "called", CAR "," DRIVER);
    CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK_INT(f->sv.fx[PN_HAP_DONE], done + 1);
    CHECK_STR(V->kicker, "司机已接单"); CHECK_STR(V->big, "3"); CHECK_STR(V->big_unit, "分钟后到"); CHECK_STR(V->car, "白色比亚迪秦 · 粤B·D2741");
    CHECK_STR(V->body, "上车点：公司南门"); CHECK_STR(V->yes.label, "好"); CHECK_STR(V->no.label, "取消行程"); CHECK_INT(V->tone, PN_TONE_OK);
    CHECK_STR(V->hint, "上车前能取消；上车后就不能在背夹上取消了"); CHECK_INT(V->steps.s[3].st, PN_STEP_DONE);
    LINE("车还有 3 分钟到", "粤B·D2741", PN_TONE_OK);
    put(f, "called", CAR ",\"eta_min\":0,\"plate\":\"粤B·D2741\""); LINE("车马上就到", "粤B·D2741", PN_TONE_OK); CHECK_STR(V->big, "马上"); CHECK_STR(V->big_unit, "就到");

    put(f, "arrived", CAR "," DRIVER);
    CHECK_STR(V->kicker, "司机到了"); CHECK_STR(V->title, "公司南门"); CHECK_STR(V->big, ""); LINE("司机到了", "公司南门 · 粤B·D2741", PN_TONE_OK);
    put(f, "trip", CAR "," DRIVER);
    CHECK_STR(V->kicker, "行程中"); CHECK_STR(V->title, "去鹿港小镇"); CHECK_STR(V->no.label, ""); LINE("行程中", "去鹿港小镇", PN_TONE_OK);
    fake_run(f, 1001); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(act_n(f, PNE_RUN_RIDE_CANCEL), 0);      /* 上车了不能取消 */
    put(f, "pay", CAR);
    CHECK_STR(V->kicker, "到了 · 待付款"); CHECK_STR(V->body, "付款不经过背夹，在滴滴 App 里付。"); CHECK_STR(V->yes.label, "在手机打开滴滴"); CHECK_STR(V->no.label, "稍后");
    CHECK(strstr(V->title, "¥") == NULL); LINE("到了 · 待付款", "在滴滴 App 里付", PN_TONE_WARN);
    fake_gesture(f, PN_G_LEFT, 0); a = act_last(f, PNE_RUN_RIDE_OPEN); REQUIRE(a); CHECK_STR(V->title, "正在手机上打开滴滴");
    act_put(f, a, PNE_ACT_ST_NEED_PHONE, true, ""); CHECK_STR(V->hint, "去手机上点一下通知，就能打开滴滴"); CHECK_STR(V->kicker, "到了 · 待付款");
    put(f, "none", "");
    CHECK_INT(pn_ov(f->c), PN_OV_NONE); no_line(f); CHECK(pn_ride(f->c) == NULL);
    CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1);
    fake_free(f);
}

PN_TEST(order_without_answer)
{
    fake_t *f = up(); order(f);
    CHECK_STR(V->body, "正在发给滴滴。");
    fake_run(f, 3000); CHECK_STR(V->body, "还在等滴滴回话。别重复下单，我只发了这一次。");
    fake_run(f, 12000);
    CHECK_STR(V->kicker, "叫车结果没确认"); CHECK_STR(V->title, "下单超时了"); CHECK_HAS(V->body, "没收到结果，别重复下单，先去手机看看");
    CHECK_INT(V->steps.s[1].st, PN_STEP_WARN); CHECK_INT(V->tone, PN_TONE_WARN); CHECK_STR(V->yes.label, "去滴滴 App 看看"); CHECK_STR(V->no.label, "好");
    CHECK_INT(act_n(f, PNE_RUN_RIDE_CHECK), 1); CHECK_STR(act_last(f, PNE_RUN_RIDE_CHECK)->ref, "ac-1"); CHECK(!act_ok(f, act_last(f, PNE_RUN_RIDE_CHECK)));
    LINE("叫车没确认", "去手机滴滴看看，别重复叫", PN_TONE_WARN);
    CHECK_INT(f->sv.n_result, 0);                               /* 不知道的事不说成了 */

    /* 光说「没有单」不算数：可能只是手机 App 刚启动 */
    RPC_OK(f, "ride_put", "{\"ride\":{\"act_id\":\"\",\"st\":\"none\",\"at\":1795673120}}");
    CHECK_STR(V->title, "下单超时了");
    /* 估价更不算 */
    put(f, "estimate", CAR ",\"direct\":true"); CHECK_STR(V->title, "下单超时了");
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_RIDE_OPEN), 1);
    act_put(f, act_last(f, PNE_RUN_RIDE_OPEN), PNE_ACT_ST_HANDED_OFF, true, ""); CHECK_STR(V->hint, "已在手机上打开滴滴"); CHECK_STR(V->title, "下单超时了");

    /* 查完了，刚才那句「没有」才能信 */
    act_put(f, act_last(f, PNE_RUN_RIDE_CHECK), PNE_ACT_ST_RUNNING, true, ""); CHECK_STR(V->title, "下单超时了");
    act_put(f, act_last(f, PNE_RUN_RIDE_CHECK), PNE_ACT_ST_SUCCESS, true, "");
    CHECK_STR(V->title, "没有叫成"); CHECK_STR(V->body, "滴滴里没有这一单，刚才没有叫成"); CHECK_STR(V->yes.label, "重新估价");
    CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1);
    fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 1);        /* 刚换的画面，1 秒内不算 */
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0);
    CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 2); CHECK_STR(act_last(f, PNE_RUN_RIDE_ESTIMATE)->ref, "ev-1"); CHECK_STR(V->title, "正在估价");
    fake_free(f);
}

PN_TEST(unknown_is_found_later)
{
    fake_t *f = up(); order(f); fake_run(f, 15000);
    fake_gesture(f, PN_G_RIGHT, 0); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    act_put(f, act_last(f, PNE_RUN_RIDE_CHECK), PNE_ACT_ST_SUCCESS, true, "");
    put(f, "called", CAR "," DRIVER);                           /* 其实叫成了：手机认领回来 */
    CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK_STR(V->kicker, "司机已接单");
    CHECK_INT(f->sv.n_result, 1); CHECK_STR(f->sv.result[0].text, "已叫车"); CHECK(f->sv.result[0].counted);
    CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1);
    fake_free(f);
}

PN_TEST(named_none_is_trusted)
{
    fake_t *f = up(); order(f); fake_run(f, 15000);
    RPC_OK(f, "ride_put", put_at(f, "ac-0", "none", f->epoch / 1000, "")); CHECK_STR(V->title, "下单超时了");      /* 说的是更早的一单 */
    put(f, "none", "\"err\":\"你在滴滴还有没付的订单\"");
    CHECK_STR(V->title, "没有叫成"); CHECK_STR(V->body, "你在滴滴还有没付的订单");
    LINE("没有叫成", "点开看看", PN_TONE_WARN);
    fake_in(f, PN_IN_RIDE_OPEN, 0, 0, NULL); CHECK_STR(V->title, "没有叫成"); CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 1);      /* 点主页那行：先看到出了什么事 */
    fake_gesture(f, PN_G_RIGHT, 0); no_line(f);                 /* 看过就收 */
    fake_free(f);
}

PN_TEST(order_refused_and_not_delivered)
{
    fake_t *f = up(); order(f);
    act_put(f, act_last(f, PNE_RUN_RIDE_ORDER), PNE_ACT_ST_FAILED, true, "你在滴滴还有没付的订单");
    CHECK_STR(V->title, "没有叫成"); CHECK_STR(V->body, "你在滴滴还有没付的订单"); CHECK_INT(f->sv.n_result, 0);
    fake_run(f, 60000); CHECK_INT(act_n(f, PNE_RUN_RIDE_CHECK), 0);
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(pn_ov(f->c), PN_OV_NONE); no_line(f);

    /* 推送没人确认：可能办了、回执丢了，只能算不知道 */
    order(f);
    act_put(f, act_last(f, PNE_RUN_RIDE_ORDER), PNE_ACT_ST_FAILED, false, "");
    CHECK_STR(V->title, "下单超时了"); CHECK_INT(act_n(f, PNE_RUN_RIDE_CHECK), 1);
    /* 晚到的回话不再改它，要听 ride_put 的 */
    act_put(f, act_last(f, PNE_RUN_RIDE_ORDER), PNE_ACT_ST_SUBMITTED, true, ""); CHECK_STR(V->title, "下单超时了");
    put(f, "match", CAR); CHECK_STR(V->title, "正在找司机");
    CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 2);
    fake_free(f);
}

PN_TEST(price_expired_needs_second_yes)
{
    fake_t *f = up(); order(f);
    put(f, "expired", "\"product\":\"快车\",\"price_text\":\"约 ¥41\",\"direct\":true,\"note\":\"比刚才贵 ¥3\"");
    CHECK_STR(V->kicker, "价格变了"); CHECK_STR(V->title, "刚才的估价过期了"); CHECK_STR(V->body, "我重新估了一次：快车 · 约 ¥41，比刚才贵 ¥3。");
    CHECK_STR(V->yes.label, "按新价格叫车"); CHECK_STR(V->hint, "要你再确认一次，不会按旧价格下单"); CHECK_INT(V->tone, PN_TONE_WARN);
    act_put(f, act_last(f, PNE_RUN_RIDE_ORDER), PNE_ACT_ST_NEED_CONFIRM, true, "");         /* 这一次的回话晚了一步，不再理 */
    CHECK_STR(V->kicker, "价格变了");
    fake_run(f, 20000); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1);       /* 绝不自己下 */
    fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 200); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 2);
    /* 只回 need_confirm、没带新价：自己去要一份新估价，仍然不下单 */
    act_put(f, act_last(f, PNE_RUN_RIDE_ORDER), PNE_ACT_ST_NEED_CONFIRM, true, "");
    CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 2); CHECK_STR(V->title, "正在估价"); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 2);
    fake_free(f);
}

PN_TEST(old_estimate_is_not_orderable)
{
    fake_t *f = up(); open_est(f, CAR ",\"direct\":true");
    fake_run(f, 5 * 60 * 1000);
    CHECK_STR(V->kicker, "这个价放太久了"); CHECK_STR(V->yes.label, "重新估价"); CHECK_STR(V->body, "估价只管几分钟，重新估一次再叫。");
    fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 500);
    CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0); CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 2);
    CHECK_STR(V->title, "快车 · 约 ¥38"); CHECK(!V->yes.on); CHECK_STR(V->body, "正在重新估价，等新价格出来再确认。");
    fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0);
    put(f, "estimate", CAR ",\"direct\":true"); CHECK_STR(V->yes.label, "确认叫车"); CHECK(V->yes.on);
    /* 换个入口再来：还新鲜就直接看，不用再问一次手机 */
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); pn_ride_open(f->c, "cr-1", "ev-1"); fake_settle(f); CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 2);
    pn_ride_open(f->c, "cr-2", "ev-2"); fake_settle(f); CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 3); CHECK_STR(act_last(f, PNE_RUN_RIDE_ESTIMATE)->ref, "ev-2");
    fake_free(f);
}

PN_TEST(card_chips_changed_means_new_estimate)
{
    fake_t *f = up(); chip_card(f, "cr-1", false);
    open_est(f, CAR ",\"direct\":true," CHIPS); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    pn_ride_open(f->c, "cr-1", "ev-1"); fake_settle(f); CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 1);
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); chip_card(f, "cr-1", true);
    pn_ride_open(f->c, "cr-1", "ev-1"); fake_settle(f); CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 2);
    char k[PN_MAX_CHIPS][PN_S_SHORT]; CHECK_INT(pn_ride_chips(f->c, k), -1);       /* 弹层上还没有条件：由 act 去取卡上的 */
    fake_free(f);
}

PN_TEST(change_condition)
{
    fake_t *f = up(); open_est(f, CAR ",\"direct\":true," CHIPS);
    char k[PN_MAX_CHIPS][PN_S_SHORT]; CHECK_INT(pn_ride_chips(f->c, k), 0);
    fake_in(f, PN_IN_CHIP, 7, 0, NULL); fake_in(f, PN_IN_CHIP, -1, 0, NULL); CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 1);
    fake_in(f, PN_IN_CHIP, 1, 0, NULL);
    CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 2); CHECK(V->chips[1].sel); CHECK(!V->yes.on);
    CHECK_INT(pn_ride_chips(f->c, k), 1); CHECK_STR(k[0], "lux");
    fake_run(f, 1500); fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 300); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0);     /* 新价没来之前不能下单 */
    fake_in(f, PN_IN_CHIP, 0, 0, NULL); CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 2);
    put(f, "estimate", "\"product\":\"专车\",\"price_text\":\"约 ¥62\",\"direct\":true,\"chips\":[{\"key\":\"lux\",\"label\":\"专车\",\"sel\":true}]");
    CHECK_STR(V->title, "专车 · 约 ¥62"); CHECK_INT(V->n_chips, 1); CHECK(V->chips[0].sel); CHECK(V->yes.on);

    /* 没估成：条件还原，价格还是原来那个 */
    fake_in(f, PN_IN_CHIP, 0, 0, NULL); CHECK(!V->chips[0].sel);
    fake_run(f, 20000); CHECK(V->chips[0].sel); CHECK_STR(V->title, "专车 · 约 ¥62"); CHECK(V->yes.on); CHECK_STR(V->hint, "手机没回应，去手机上看看");
    fake_in(f, PN_IN_CHIP, 0, 0, NULL); act_put(f, act_last(f, PNE_RUN_RIDE_ESTIMATE), PNE_ACT_ST_FAILED, true, "高德没算出路程"); CHECK_STR(V->hint, "高德没算出路程"); CHECK(V->chips[0].sel);
    /* 等着的时候说先不叫 */
    fake_in(f, PN_IN_CHIP, 0, 0, NULL); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    fake_in(f, PN_IN_RIDE_OPEN, 0, 0, NULL); CHECK(V->chips[0].sel); CHECK(V->yes.on);
    /* 10 分钟后再提醒：手机把估价收掉，说一句 */
    fake_in(f, PN_IN_CHIP, 0, 0, NULL); put(f, "none", "\"note\":\"10 分钟后再提醒你\"");
    CHECK_STR(V->title, "先不叫"); CHECK_STR(V->body, "10 分钟后再提醒你"); CHECK_STR(V->yes.label, "好"); no_line(f);
    fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    fake_free(f);
}

PN_TEST(hand_to_phone)
{
    fake_t *f = up(); open_est(f, CAR);                         /* 没说能直接下单 = 不能 */
    CHECK_STR(V->yes.label, "去手机滴滴确认"); CHECK_STR(V->hint, "这台还不能直接下单，交给手机完成");
    fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 500);
    CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0); pn_act_t *a = act_last(f, PNE_RUN_RIDE_OPEN); REQUIRE(a); CHECK_STR(a->ref, "ac-1");
    act_put(f, a, PNE_ACT_ST_FAILED, true, "手机上没装滴滴"); CHECK_STR(V->hint, "手机上没装滴滴"); CHECK_STR(V->yes.label, "去手机滴滴确认");
    fake_gesture(f, PN_G_LEFT, 0); a = act_last(f, PNE_RUN_RIDE_OPEN); act_put(f, a, PNE_ACT_ST_NEED_PHONE, true, "目的地已经填好。在滴滴里点「呼叫」才会叫车。");
    CHECK_STR(V->kicker, "等你在手机上确认"); CHECK_STR(V->title, "去手机上点一下通知"); CHECK_STR(V->body, "目的地已经填好。在滴滴里点「呼叫」才会叫车。");
    CHECK_INT(f->sv.n_result, 1); CHECK_STR(f->sv.result[0].text, "发到手机滴滴了"); CHECK(!f->sv.result[0].counted);     /* 打开了不等于叫到了 */
    LINE("等你确认叫车", "在手机滴滴里点「呼叫」", PN_TONE_WARN);
    put(f, "phone", CAR); CHECK_STR(V->title, "去手机上点一下通知"); CHECK_STR(V->body, "目的地已经填好。在滴滴里点「呼叫」才会叫车。");
    put(f, "called", CAR "," DRIVER);
    CHECK_INT(f->sv.n_result, 2); CHECK_STR(f->sv.result[1].text, "已叫车"); CHECK(f->sv.result[1].counted);

    /* 在手机上没叫：不说成取消了一单 */
    put(f, "none", ""); open_est(f, CAR); fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_RIDE_OPEN), PNE_ACT_ST_HANDED_OFF, true, ""); CHECK_STR(V->title, "已在手机上打开滴滴"); CHECK_STR(V->body, "在滴滴里点「呼叫」才会叫车。");
    put(f, "cancelled", ""); CHECK_STR(f->sv.result[f->sv.n_result - 1].text, "没有叫车"); CHECK(!f->sv.result[f->sv.n_result - 1].counted);
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE); no_line(f);
    /* 不叫了：手机也别再等他。不带「确认过」：他要是刚点了「呼叫」，这不算同意取消 */
    open_est(f, CAR); fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_RIDE_OPEN), PNE_ACT_ST_HANDED_OFF, true, "");
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); no_line(f); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    a = act_last(f, PNE_RUN_RIDE_CANCEL); REQUIRE(a); CHECK_STR(a->ref, "ac-1"); CHECK(!act_ok(f, a));
    act_put(f, a, PNE_ACT_ST_SUCCESS, true, "好，先不叫了"); put(f, "none", ""); no_line(f); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    put(f, "called", CAR "," DRIVER); CHECK_STR(V->kicker, "司机已接单");                  /* 刚才其实点过「呼叫」：车来了要说 */
    fake_free(f);
}

PN_TEST(price_without_number_cannot_order)
{
    fake_t *f = up(); open_est(f, "\"product\":\"快车\",\"direct\":true");
    CHECK_STR(V->title, "快车"); CHECK_STR(V->yes.label, "去手机滴滴确认");
    fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 500); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0); CHECK_INT(act_n(f, PNE_RUN_RIDE_OPEN), 1);
    fake_free(f);
}

PN_TEST(cancel)
{
    fake_t *f = up(); order(f); act_put(f, act_last(f, PNE_RUN_RIDE_ORDER), PNE_ACT_ST_SUCCESS, true, "");
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL);
    CHECK(V->ask_cancel); CHECK_STR(V->title, "要取消叫车吗"); CHECK_STR(V->yes.label, "不取消"); CHECK_STR(V->no.label, "还是取消");
    fake_gesture(f, PN_G_LEFT, 0); CHECK(!V->ask_cancel); CHECK_STR(V->title, "正在找司机"); CHECK_INT(pn_ov(f->c), PN_OV_RIDE);     /* 左键落在「不取消」 */
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK(fake_gesture(f, PN_G_RIGHT, 0)); CHECK(!V->ask_cancel); CHECK_INT(pn_ov(f->c), PN_OV_RIDE);

    /* 正问着，司机接单了：话变了，先让他再看一眼 */
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); put(f, "called", CAR "," DRIVER);
    CHECK_STR(V->kicker, "司机已经接单"); CHECK_STR(V->title, "现在取消，可能要付取消费"); CHECK_HAS(V->body, "背夹上看不到具体金额");
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(act_n(f, PNE_RUN_RIDE_CANCEL), 0);
    fake_run(f, 1001); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL);
    pn_act_t *a = act_last(f, PNE_RUN_RIDE_CANCEL); REQUIRE(a); CHECK(act_ok(f, a)); CHECK_STR(a->ref, "ac-1"); CHECK_STR(V->title, "正在取消");
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_RIDE_CANCEL), 1);

    /* 取消不了：原样留着 */
    act_put(f, a, PNE_ACT_ST_FAILED, true, "现在不能取消了"); CHECK_STR(V->kicker, "司机已接单"); CHECK_STR(V->hint, "现在不能取消了");
    /* 要再确认：把手机的话摆出来再问 */
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); a = act_last(f, PNE_RUN_RIDE_CANCEL);
    act_put(f, a, PNE_ACT_ST_NEED_CONFIRM, true, "要付 5 元取消费"); CHECK(V->ask_cancel); CHECK_STR(V->hint, "要付 5 元取消费");
    fake_run(f, 1001); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(act_n(f, PNE_RUN_RIDE_CANCEL), 3);
    act_put(f, act_last(f, PNE_RUN_RIDE_CANCEL), PNE_ACT_ST_SUCCESS, true, "");
    CHECK_STR(V->title, "已取消"); no_line(f); CHECK(pn_ride(f->c) == NULL);
    CHECK_STR(f->sv.result[f->sv.n_result - 1].text, "叫了车，又取消了"); CHECK(!f->sv.result[f->sv.n_result - 1].counted);
    put(f, "called", CAR "," DRIVER); CHECK_STR(V->title, "已取消");      /* 取消前查到的，晚到了 */
    put(f, "cancelled", ""); CHECK_INT(f->sv.n_result, 2);
    fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    fake_free(f);
}

PN_TEST(cancel_without_answer_then_found_cancelled)
{
    fake_t *f = up(); order(f); put(f, "called", CAR "," DRIVER); fake_run(f, 1001);
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL);
    int p = pokes(f);
    act_put(f, act_last(f, PNE_RUN_RIDE_CANCEL), PNE_ACT_ST_FAILED, false, "");
    CHECK_STR(V->hint, "取消没收到回音，去手机滴滴看看"); CHECK_STR(V->kicker, "司机已接单"); CHECK_INT(pokes(f), p + 1);
    put(f, "cancelled", ""); CHECK_STR(V->title, "已取消");   /* 是自己取消的，不说司机取消 */
    /* 正在问的时候上了车 */
    put(f, "none", ""); fake_gesture(f, PN_G_LEFT, 0); order(f); put(f, "arrived", CAR); fake_run(f, 1001); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL);
    CHECK_STR(V->kicker, "司机已经到了"); CHECK_STR(V->title, "现在取消可能要付取消费");
    put(f, "trip", CAR); CHECK(!V->ask_cancel); CHECK_STR(V->kicker, "行程中");
    fake_free(f);
}

PN_TEST(driver_cancels)
{
    fake_t *f = up(); order(f); put(f, "called", CAR "," DRIVER); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    put(f, "cancelled", "\"note\":\"司机取消了\"");
    CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK_STR(V->title, "司机取消了"); CHECK_STR(V->body, "没有替你再叫。再叫一次吗？先看新的估价。"); CHECK_STR(V->yes.label, "重新估价"); CHECK_STR(V->no.label, "不叫了");
    LINE("司机取消了", "点开看看", PN_TONE_WARN); CHECK_STR(f->sv.result[f->sv.n_result - 1].text, "司机取消了"); CHECK(!f->sv.result[f->sv.n_result - 1].counted);
    put(f, "none", ""); CHECK_STR(V->title, "司机取消了");       /* 手机收掉了，他还没看到 */
    fake_run(f, 120000); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1); CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 1);       /* 绝不自己再叫 */
    fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 2); no_line(f);

    /* 从说好来的车退回到找司机：要说 */
    put(f, "estimate", CAR ",\"direct\":true"); fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 200);
    put(f, "called", CAR "," DRIVER); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    put(f, "match", CAR ",\"note\":\"司机取消了，滴滴在换一辆\""); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK_STR(V->body, "司机取消了，滴滴在换一辆");
    fake_free(f);
}

PN_TEST(nobody_takes_it)
{
    fake_t *f = up(); order(f); put(f, "match", CAR); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    for (int i = 0; i < 6; i++) { fake_run(f, 60000); put(f, "match", CAR); }
    CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK_STR(V->title, "还没找到司机"); CHECK_STR(V->body, "继续等，还是取消？"); CHECK_STR(V->yes.label, "继续等"); CHECK_INT(V->steps.s[2].st, PN_STEP_WARN);
    LINE("还没找到司机", "点开决定等还是取消", PN_TONE_WARN);
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE); LINE("正在叫车", "等司机接单", PN_TONE_OK);
    fake_run(f, 240000); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    fake_run(f, 120000); CHECK_INT(pn_ov(f->c), PN_OV_RIDE);
    fake_run(f, 1001); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK(V->ask_cancel);
    fake_free(f);
}

PN_TEST(link_lost_and_back)
{
    fake_t *f = up(); f->sv.linked = false;
    pn_ride_open(f->c, "cr-1", "ev-1"); fake_settle(f);
    CHECK_STR(V->title, "没估出来"); CHECK_STR(V->body, "手机没连上，现在叫不了车。连上以后再试"); CHECK_STR(V->yes.label, "再试一次"); CHECK_INT(f->sv.n_act, 0);
    link_to(f, true); fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), 1);
    link_to(f, false); CHECK_STR(V->body, "手机断开了，没估出来。连上以后再试");
    link_to(f, true); order(f); put(f, "called", CAR "," DRIVER);
    link_to(f, false);
    CHECK_STR(V->hint, "手机没连上，状态可能不是最新"); CHECK_STR(V->kicker, "司机已接单"); CHECK_STR(V->big, "3");
    LINE("司机已接单", "粤B·D2741 · 状态可能不是最新", PN_TONE_OK);
    int p = pokes(f); fake_run(f, 180000); CHECK_INT(pokes(f), p);
    CHECK_STR(V->title, "司机在路上"); CHECK_STR(V->big, ""); LINE("司机已接单", "粤B·D2741 · 3 分钟前更新", PN_TONE_OK);      /* 旧了就不报还有几分钟 */
    fake_run(f, 1001); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_STR(V->hint, "手机没连上，取消不了。去手机滴滴里取消"); CHECK_INT(act_n(f, PNE_RUN_RIDE_CANCEL), 0);
    link_to(f, true); CHECK_INT(pokes(f), p + 1); CHECK_STR(pn_js(fake_push(f, "poke", -1), "act_id", ""), "ac-1");
    put(f, "called", CAR "," DRIVER); CHECK_STR(V->big, "3"); LINE("车还有 3 分钟到", "粤B·D2741", PN_TONE_OK);
    /* 断着线时按确认，不会记成下单 */
    put(f, "none", ""); open_est(f, CAR ",\"direct\":true"); link_to(f, false); CHECK_STR(V->hint, "手机没连上，连上以后才能叫车"); CHECK(!V->yes.on);
    fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 500); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1); no_line(f); CHECK_STR(V->hint, "手机没连上，现在叫不了车。连上以后再按一次");
    /* 按下去以后、发出去之前断了 */
    link_to(f, true); f->lane[PN_LANE_DATA].hold = true; fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(V->title, "正在下单"); link_to(f, false); fake_run(f, 2500);
    CHECK_STR(V->hint, "手机刚断开，没有下单。连上以后再按一次"); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1); no_line(f);
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 2000);
    fake_free(f);
}

PN_TEST(polling)
{
    fake_t *f = up(); order(f); put(f, "match", CAR); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    int p = pokes(f);
    fake_run(f, 29000); CHECK_INT(pokes(f), p); fake_run(f, 1001); CHECK_INT(pokes(f), p + 1);
    put(f, "arrived", CAR); p = pokes(f); fake_run(f, 59000); CHECK_INT(pokes(f), p); fake_run(f, 1001); CHECK_INT(pokes(f), p + 1);
    put(f, "arrived", CAR ",\"poll_s\":120"); p = pokes(f); fake_run(f, 119000); CHECK_INT(pokes(f), p); fake_run(f, 1001); CHECK_INT(pokes(f), p + 1);
    put(f, "called", CAR "," DRIVER ",\"poll_s\":1"); p = pokes(f); fake_run(f, 25000); CHECK_INT(pokes(f), p);         /* 要求更勤的不理：滴滴会限流 */
    /* 连着两次没人应：手机 App 没在跑 */
    fake_run(f, 70000); CHECK_STR(V->hint, "手机 App 没在运行，打开一次就能更新"); CHECK_STR(V->big, "");
    put(f, "called", CAR "," DRIVER); CHECK_STR(V->hint, "上车前能取消；上车后就不能在背夹上取消了"); CHECK_STR(V->big, "3");
    put(f, "pay", CAR); p = pokes(f); fake_run(f, 299000); CHECK_INT(pokes(f), p); fake_run(f, 1001); CHECK_INT(pokes(f), p + 1);
    put(f, "none", ""); p = pokes(f); fake_run(f, 900000); CHECK_INT(pokes(f), p);
    fake_free(f);
}

static void cut_while_ordering(fake_cut_t how)
{
    fake_t *f = up(); order(f); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1);
    f->sv.linked = false; fake_power_cut(f, how);
    LINE("叫车没确认", "去手机滴滴看看，别重复叫", PN_TONE_WARN);
    CHECK_INT(act_n(f, PNE_RUN_RIDE_CHECK), 0);
    fake_in(f, PN_IN_RIDE_OPEN, 0, 0, NULL); CHECK_STR(V->title, "下单超时了"); CHECK_STR(V->yes.label, "好"); CHECK_STR(V->hint, "手机没连上，状态可能不是最新");
    link_to(f, true); CHECK_INT(act_n(f, PNE_RUN_RIDE_CHECK), 1); CHECK_STR(act_last(f, PNE_RUN_RIDE_CHECK)->ref, "ac-1");
    act_put(f, act_last(f, PNE_RUN_RIDE_CHECK), PNE_ACT_ST_FAILED, false, "");       /* 没送到：下一轮再请 */
    fake_run(f, 30001); CHECK_INT(act_n(f, PNE_RUN_RIDE_CHECK), 2);
    put(f, "called", CAR "," DRIVER); CHECK_STR(V->kicker, "司机已接单");
    CHECK_STR(f->sv.result[f->sv.n_result - 1].id, "cr-1"); CHECK_STR(f->sv.result[f->sv.n_result - 1].text, "已叫车");     /* 还记得是从哪张卡叫的 */
    CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1);                 /* 重启多少次都不会再下一单 */
    fake_free(f);
}
PN_TEST(power_cut_while_ordering) { cut_while_ordering(FAKE_CUT_SYNCED); cut_while_ordering(FAKE_CUT_TORN); }

PN_TEST(power_cut_before_saved)
{
    fake_t *f = up(); open_est(f, CAR ",\"direct\":true");
    f->lane[PN_LANE_DATA].hold = true; fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 100); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0);
    fake_power_cut(f, FAKE_CUT_SYNCED); no_line(f); CHECK(pn_ride(f->c) == NULL);       /* 还没发出去，就当没这回事 */
    /* 盘一直不干活也不能卡住人：最多等 2 秒 */
    open_est(f, CAR ",\"direct\":true"); f->lane[PN_LANE_DATA].hold = true; fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 2100); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1);
    f->lane[PN_LANE_DATA].hold = false; fake_settle(f);
    fake_free(f);
}

PN_TEST(reboot_keeps_trip)
{
    fake_t *f = up(); order(f); act_put(f, act_last(f, PNE_RUN_RIDE_ORDER), PNE_ACT_ST_SUBMITTED, true, ""); put(f, "called", CAR "," DRIVER); fake_run(f, 2000);
    f->sv.linked = false; f->epoch += 240000; fake_power_cut(f, FAKE_CUT_SYNCED);
    LINE("司机已接单", "粤B·D2741 · 4 分钟前更新", PN_TONE_OK); REQUIRE(pn_ride(f->c)); CHECK_STR(pn_ride(f->c)->plate, "粤B·D2741");
    int n = f->sv.n_result; link_to(f, true); CHECK_INT(pokes(f) > 0, 1);
    put(f, "arrived", CAR "," DRIVER); CHECK_INT(f->sv.n_result, n);                  /* 「已叫车」重启前报过了 */
    LINE("司机到了", "公司南门 · 粤B·D2741", PN_TONE_OK);
    /* 没对过时：说不出多旧，就说可能不是最新 */
    fake_run(f, 2000); f->sv.linked = false; f->epoch_ok = false; fake_power_cut(f, FAKE_CUT_TORN);
    LINE("司机到了", "公司南门 · 粤B·D2741 · 状态可能不是最新", PN_TONE_OK);
    fake_run(f, 600000); CHECK(pn_ride(f->c) != NULL);
    /* 时间往回跳 */
    fake_time(f, 2025, 1, 1, 0, 0); CHECK(pn_ride(f->c) != NULL); fake_run(f, 120000); CHECK(pn_ride(f->c) != NULL);
    /* 没人管的单子三小时后自己收 */
    fake_run(f, 3 * 3600 * 1000); no_line(f);
    fake_run(f, 2000); size_t z; const char *d = (const char *)fake_fs_get(f, PN_VOL_DATA, "st/ride.json", &z); REQUIRE(d); CHECK(memmem(d, z, "粤B", 4) == NULL);
    fake_free(f);
}

PN_TEST(time_jumps)
{
    fake_t *f = up(); order(f); put(f, "match", CAR);
    RPC_OK(f, "ride_put", put_at(f, "ac-1", "called", f->epoch / 1000 - 30, CAR "," DRIVER)); CHECK_STR(V->title, "正在找司机");      /* 晚到的旧状态 */
    fake_time(f, 2026, 11, 25, 9, 0); put(f, "called", CAR "," DRIVER); CHECK_STR(V->kicker, "司机已接单"); LINE("车还有 3 分钟到", "粤B·D2741", PN_TONE_OK);      /* 差一天 = 手机改了时间，要认 */
    f->epoch_ok = false; fake_run(f, 180000); LINE("司机已接单", "粤B·D2741 · 3 分钟前更新", PN_TONE_OK);       /* 这次开机里的事不靠墙上时间 */
    fake_time(f, 2030, 1, 1, 0, 0); LINE("司机已接单", "粤B·D2741 · 3 分钟前更新", PN_TONE_OK);
    /* 手机一直连着，可滴滴不回话：手机把旧的那份再发一遍，不能当成新的 */
    put(f, "called", CAR "," DRIVER); int64_t at = f->epoch / 1000; LINE("车还有 3 分钟到", "粤B·D2741", PN_TONE_OK);
    for (int i = 0; i < 6; i++) { fake_run(f, 30000); RPC_OK(f, "ride_put", put_at(f, "ac-1", "called", at, CAR "," DRIVER)); }
    LINE("司机已接单", "粤B·D2741 · 3 分钟前更新", PN_TONE_OK); CHECK_STR(V->hint, "3 分钟前更新"); CHECK_STR(V->title, "司机在路上");
    RPC_OK(f, "ride_put", put_at(f, "ac-1", "called", f->epoch / 1000 + 7200, CAR "," DRIVER)); LINE("车还有 3 分钟到", "粤B·D2741", PN_TONE_OK);      /* 比现在还晚：当刚才的 */
    fake_free(f);
}

PN_TEST(bad_input)
{
    fake_t *f = up();
    RPC_ERR(f, "ride_put", "{}", "bad_field:ride"); RPC_ERR(f, "ride_put", "{\"ride\":5}", "bad_field:ride");
    RPC_ERR(f, "ride_put", "{\"ride\":{\"act_id\":\"ac-1\",\"st\":\"flying\",\"at\":1}}", "bad_field:st");
    RPC_ERR(f, "ride_put", "{\"ride\":{\"act_id\":\"../../x\",\"st\":\"match\",\"at\":1}}", "bad_field:act_id");
    RPC_ERR(f, "ride_put", "{\"ride\":{\"act_id\":\"\",\"st\":\"match\",\"at\":1}}", "bad_field:act_id");
    RPC_ERR(f, "ride_put", "{\"ride\":{\"act_id\":\"ac-1\",\"event_id\":\"a b\",\"st\":\"match\",\"at\":1}}", "bad_field:event_id");
    RPC_ERR(f, "ride_put", "{\"ride\":{\"act_id\":\"ac-1\",\"st\":\"match\",\"at\":-5}}", "bad_field:at");
    RPC_ERR(f, "ride_put", "{\"ride\":{\"act_id\":\"ac-1\",\"st\":\"match\",\"at\":99999999999999}}", "bad_field:at");
    RPC_ERR(f, "ride_put", "{\"ride\":{\"act_id\":\"ac-1\",\"st\":\"match\",\"at\":1,\"eta_min\":-1}}", "bad_field:ride");
    CHECK(pn_ride(f->c) == NULL);
    put(f, "cancelled", ""); put(f, "none", ""); no_line(f);    /* 手上没有单 */
    put(f, "called", "\"eta_min\":65535,\"plate\":\"\""); LINE("司机已接单", "在来的路上", PN_TONE_OK); CHECK_STR(V->title, "司机在路上");
    put(f, "estimate", "\"price_text\":\"约 ¥38\""); LINE("司机已接单", "在来的路上", PN_TONE_OK);          /* 有单在外面，估价不理 */
    put(f, "none", "");
    put(f, "estimate", CAR ",\"direct\":true,\"chips\":[{\"key\":\"\",\"label\":\"坏的\"},{\"key\":\"lux\",\"label\":\"\"},{\"key\":\"x\",\"label\":\"好的\"}]");
    fake_in(f, PN_IN_RIDE_OPEN, 0, 0, NULL); CHECK_INT(V->n_chips, 1); CHECK_STR(V->chips[0].label, "好的");
    /* 很长的字截在整字上 */
    char big[400] = ""; for (int i = 0; i < 100; i++) strcat(big, "站"); char m[1000]; snprintf(m, sizeof m, "\"pickup\":\"%s\",\"dest\":\"%s\"", big, big);
    put(f, "called", m); CHECK(pn_utf8_valid(V->body, strlen(V->body))); CHECK(pn_utf8_valid(V->cells[0].v, strlen(V->cells[0].v)));
    fake_free(f);
}

PN_TEST(quiet_and_screen_off)
{
    fake_t *f = up(); order(f); put(f, "match", CAR); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); f->sv.quiet = true;
    int s = f->sv.fx[PN_HAP_SOFT], d = f->sv.fx[PN_HAP_DONE];
    put(f, "called", CAR "," DRIVER); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(f->sv.fx[PN_HAP_SOFT], s + 1); CHECK_INT(f->sv.fx[PN_HAP_DONE], d);
    LINE("车还有 3 分钟到", "粤B·D2741", PN_TONE_OK);
    f->sv.quiet = false; fake_in(f, PN_IN_GO, PN_PG_RECORDS, 0, NULL); pn_ov_open(f->c, PN_OV_CARD); pn_sleep_now(f->c); fake_settle(f);
    int w = f->sv.n_wake; put(f, "arrived", CAR); CHECK_INT(f->sv.n_wake, w + 1); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(pn_ov(f->c), PN_OV_RIDE);      /* 熄屏前的页面没人在看 */
    /* 亮着、正看别的弹层：不抢 */
    put(f, "called", CAR "," DRIVER); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); pn_ov_open(f->c, PN_OV_CARD); fake_settle(f); put(f, "arrived", CAR); CHECK_INT(pn_ov(f->c), PN_OV_CARD);
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); f->sv.no_popup = true; put(f, "called", CAR "," DRIVER); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    fake_free(f);
}

PN_TEST(order_from_phone_is_not_ours)
{
    fake_t *f = up(); put(f, "match", CAR); put(f, "called", CAR "," DRIVER);
    CHECK_INT(f->sv.n_result, 0);                               /* 不是在背夹上按的 */
    LINE("车还有 3 分钟到", "粤B·D2741", PN_TONE_OK); CHECK_INT(pn_ov(f->c), PN_OV_RIDE);
    put(f, "none", "");
    /* 手机同时也在下单：背夹这次就不发了 */
    open_est(f, CAR ",\"direct\":true"); f->lane[PN_LANE_DATA].hold = true; fake_gesture(f, PN_G_LEFT, 0); put(f, "submit", CAR); f->lane[PN_LANE_DATA].hold = false; fake_run(f, 3000);
    CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0); CHECK_STR(V->title, "正在下单");
    fake_run(f, 13000); CHECK_STR(V->title, "下单超时了");
    fake_free(f);
}

PN_TEST(voice_card_buttons)
{
    fake_t *f = up(); put(f, "estimate", CAR ",\"direct\":true"); int64_t seen = pn_now(f->c); fake_run(f, 2000);
    pn_ride_go(f->c, "", seen, true); fake_run(f, 200); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1); CHECK_INT(pn_ov(f->c), PN_OV_RIDE);       /* 他看到的就是这个价 */
    act_put(f, act_last(f, PNE_RUN_RIDE_ORDER), PNE_ACT_ST_FAILED, true, "没成"); fake_gesture(f, PN_G_RIGHT, 0);
    put(f, "estimate", CAR ",\"direct\":true"); seen = pn_now(f->c); fake_run(f, 2000); put(f, "estimate", "\"price_text\":\"约 ¥99\",\"direct\":true"); fake_run(f, 2000);
    pn_ride_go(f->c, "", seen, true); fake_run(f, 200); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1); CHECK_STR(V->title, "约 ¥99"); CHECK_STR(V->yes.label, "确认叫车");      /* 价格后来变了：只给他看 */
    fake_run(f, 400000); pn_ride_go(f->c, "", pn_now(f->c), true); fake_run(f, 200); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1);               /* 放太久了也不行 */
    fake_run(f, 1001); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL);
    put(f, "called", CAR "," DRIVER); pn_ride_go(f->c, "", pn_now(f->c), true); fake_run(f, 200); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1); CHECK_STR(V->kicker, "司机已接单");
    pn_serve_ctx_t x = pn_ride_ctx(f->c); CHECK_STR(x.act_id, "ac-1");
    put(f, "pay", CAR); pn_ride_cancel(f->c, pn_now(f->c)); fake_settle(f); CHECK(!V->ask_cancel); CHECK_INT(act_n(f, PNE_RUN_RIDE_CANCEL), 0);     /* 已经坐完了，没得取消 */
    fake_free(f);
}

PN_TEST(voice_card_cancels)
{
    fake_t *f = up(); put(f, "match", CAR); fake_run(f, 3000);
    pn_ride_cancel(f->c, 0); fake_settle(f); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK(V->ask_cancel); CHECK_INT(act_n(f, PNE_RUN_RIDE_CANCEL), 0);     /* 那张卡没问过：在这里问 */
    fake_gesture(f, PN_G_RIGHT, 0); CHECK(!V->ask_cancel); fake_gesture(f, PN_G_RIGHT, 0);
    int64_t seen = pn_now(f->c); fake_run(f, 2000); put(f, "called", CAR "," DRIVER); fake_run(f, 500);
    pn_ride_cancel(f->c, seen); fake_settle(f); CHECK(V->ask_cancel); CHECK_INT(act_n(f, PNE_RUN_RIDE_CANCEL), 0);      /* 问完以后司机接单了，现在取消可能要付钱：再问一次 */
    fake_gesture(f, PN_G_RIGHT, 0); fake_gesture(f, PN_G_RIGHT, 0); fake_run(f, 2000); seen = pn_now(f->c); fake_run(f, 1500);
    pn_ride_cancel(f->c, seen); fake_settle(f); CHECK_INT(act_n(f, PNE_RUN_RIDE_CANCEL), 1); CHECK(act_ok(f, act_last(f, PNE_RUN_RIDE_CANCEL))); CHECK_INT(pn_ov(f->c), PN_OV_RIDE);
    act_put(f, act_last(f, PNE_RUN_RIDE_CANCEL), PNE_ACT_ST_SUCCESS, true, ""); CHECK_STR(V->title, "已取消");
    fake_free(f);
}

PN_TEST(voice_card_opens_didi)
{
    fake_t *f = up(); put(f, "estimate", CAR ",\"direct\":true"); int64_t seen = pn_now(f->c); fake_run(f, 2000);
    pn_ride_go(f->c, "", seen, false); fake_run(f, 200);            /* 按的是「去手机滴滴确认」：就算这会儿能在背夹上下单，也不替他下 */
    CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 0); CHECK_INT(act_n(f, PNE_RUN_RIDE_OPEN), 1); CHECK_INT(pn_ov(f->c), PN_OV_RIDE);
    fake_free(f);
}

PN_TEST(lane_and_queue_busy)
{
    fake_t *f = up(); open_est(f, CAR ",\"direct\":true"); f->lane[PN_LANE_DATA].again = 1;
    fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 2100); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1);      /* 存盘没排上也最多等 2 秒 */
    act_put(f, act_last(f, PNE_RUN_RIDE_ORDER), PNE_ACT_ST_FAILED, true, ""); CHECK_STR(V->body, "没有叫成，去手机上看看"); fake_gesture(f, PN_G_RIGHT, 0);
    open_est(f, CAR ",\"direct\":true"); int n = f->sv.n_act; f->sv.n_act = 32;        /* 办的事太多，排不上 */
    fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 1000); CHECK_STR(V->title, "正在下单"); f->sv.n_act = n; fake_run(f, 400); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 2);
    act_put(f, act_last(f, PNE_RUN_RIDE_ORDER), PNE_ACT_ST_FAILED, true, ""); fake_gesture(f, PN_G_RIGHT, 0);
    open_est(f, CAR ",\"direct\":true"); n = f->sv.n_act; f->sv.n_act = 32; fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 5000);
    CHECK_STR(V->hint, "手机正忙，没有下单。过一会儿再按一次"); CHECK_STR(V->yes.label, "确认叫车"); no_line(f); f->sv.n_act = n;
    fake_run(f, 1000); size_t z; const char *d = (const char *)fake_fs_get(f, PN_VOL_DATA, "st/ride.json", &z); REQUIRE(d); CHECK(memmem(d, z, "submit", 6) == NULL);      /* 盘上也改回来了 */
    fake_free(f);
}

/* 从推送卡点进来，没叫就退出去：算先放着，卡和手机都得知道 */
PN_TEST(backing_out_puts_the_card_off)
{
    fake_t *f = up(); pn_m_card_t *k = &f->sv.card[f->sv.n_card++]; PN_COPY(k->id, "cd-9"); k->kind = PNE_CARD_KIND_RIDE;
    pn_ride_open(f->c, "cd-9", "ev-1"); fake_settle(f); fake_gesture(f, PN_G_RIGHT, 0);                                             /* 还在估价 */
    CHECK_INT(pn_ov(f->c), PN_OV_NONE); REQUIRE(f->sv.n_answer == 1); CHECK_STR(f->sv.answer[0].id, "cd-9"); CHECK_INT(f->sv.answer[0].key, PNE_CARD_KEY_LATER); CHECK_INT(f->sv.answer[0].via, PNE_VIA_KEY);
    pn_ride_open(f->c, "cd-9", "ev-1"); fake_settle(f); put(f, "estimate", CAR ",\"direct\":true"); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(f->sv.n_answer, 2); CHECK_INT(f->sv.answer[1].via, PNE_VIA_TOUCH);
    /* 叫了就不算放着。关弹层只是关弹层 */
    pn_ride_open(f->c, "cd-9", "ev-1"); fake_run(f, 1100); fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 300); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1); CHECK(!fake_gesture(f, PN_G_RIGHT, 0)); CHECK_INT(f->sv.n_answer, 2);       /* 返回 false，nav 照平常关 */
    fake_free(f);
    f = up(); pn_ride_open(f->c, NULL, "ev-1"); fake_settle(f); CHECK(!fake_gesture(f, PN_G_RIGHT, 0)); CHECK_INT(f->sv.n_answer, 0); fake_free(f);      /* 不是从卡上来的 */
}

/* 盘上的东西离谱也不能把开机带倒 */
PN_TEST(odd_file)
{
    const char *bad[] = { "[]", "{\"ride\":5}", "{\"ride\":{}}", "{\"ride\":{\"act_id\":\"../x\",\"st\":\"trip\"}}", "{\"ride\":{\"act_id\":\"ac-1\",\"st\":\"zzz\"},\"x\":1e300,\"asof\":-1e300}",
        "{\"ride\":{\"act_id\":\"ac-1\",\"st\":\"trip\",\"at\":1e300},\"x\":-1e300,\"asof\":1e300,\"card\":\"../../x\",\"event\":7}", "{\"ride\":{\"act_id\":\"ac-1\",\"st\":\"called\"},\"x\":\"7\",\"asof\":null}" };
    fake_t *f = up();
    for (size_t i = 0; i < PN_ARRAY_LEN(bad); i++) {
        doc_put(f, "st/ride.json", bad[i]); fake_reboot(f); pn_ride_open(f->c, NULL, NULL); fake_run(f, 61000);
        pn_serve_ctx_t x = pn_ride_ctx(f->c); CHECK(!x.act_id[0] || pn_id_ok(x.act_id)); CHECK(!x.card_id[0] || pn_id_ok(x.card_id)); CHECK(!x.event_id[0] || pn_id_ok(x.event_id));
        fake_gesture(f, PN_G_RIGHT, 0); fake_gesture(f, PN_G_RIGHT, 0); f->sv.n_act = 0; fake_push_clear(f);
    }
    fake_free(f);
}

PN_TEST(unbound)
{
    fake_t *f = up(); f->sv.bound = false;
    pn_ride_open(f->c, NULL, NULL); fake_settle(f); CHECK_STR(V->title, "没估出来"); CHECK_INT(f->sv.n_act, 0);
    fake_free(f);
}

PN_TEST(wipe_leaves_nothing)
{
    fake_t *f = up(); order(f); put(f, "called", CAR "," DRIVER); fake_run(f, 2000);
    int acts = f->sv.n_act, p = pokes(f);
    pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f);
    no_line(f); CHECK(pn_ride(f->c) == NULL); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    pn_serve_ctx_t x = pn_ride_ctx(f->c); CHECK_STR(x.act_id, ""); CHECK_STR(x.card_id, ""); CHECK_STR(x.event_id, "");
    f->sv.linked = false; fake_run(f, 600000); CHECK_INT(f->sv.n_act, acts); CHECK_INT(pokes(f), p);
    /* 正在下单时清空 */
    f->sv.linked = true; order(f); pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); fake_run(f, 30000); no_line(f); CHECK_INT(act_n(f, PNE_RUN_RIDE_CHECK), 0);
    fake_free(f);
}

PN_TEST(hundred_times)
{
    fake_t *f = up();
    for (int i = 0; i < 100; i++) {
        f->sv.n_act = f->sv.n_result = 0; fake_push_clear(f);
        order(f); act_put(f, act_last(f, PNE_RUN_RIDE_ORDER), PNE_ACT_ST_SUBMITTED, true, ""); put(f, "called", CAR "," DRIVER);
        fake_run(f, 1001); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL);
        act_put(f, act_last(f, PNE_RUN_RIDE_CANCEL), PNE_ACT_ST_SUCCESS, true, ""); CHECK_STR(V->title, "已取消");
        fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE); no_line(f);
    }
    f->sv.n_act = 0; fake_push_clear(f); fake_run(f, 1200000);
    CHECK_INT(f->sv.n_act, 0); CHECK_INT(pokes(f), 0); CHECK_INT(f->sv.n_settling, 0);
    fake_free(f);
}

/* ==================== 手机回话的各种样子 ==================== */

PN_TEST(order_is_slow_but_alive)
{
    fake_t *f = up(); order(f); pn_act_t *a = act_last(f, PNE_RUN_RIDE_ORDER);
    for (int i = 0; i < 4; i++) { fake_run(f, 10000); act_put(f, a, i ? PNE_ACT_ST_RUNNING : PNE_ACT_ST_ACCEPTED, true, ""); CHECK_STR(V->title, "正在下单"); }        /* 手机隔十秒说一声还在办 */
    fake_run(f, 14900); CHECK_STR(V->title, "正在下单"); fake_run(f, 200); CHECK_STR(V->title, "下单超时了"); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1);
    fake_free(f);
    /* 按的是「确认叫车」，手机说这次得去滴滴里点 */
    f = up(); order(f); act_put(f, act_last(f, PNE_RUN_RIDE_ORDER), PNE_ACT_ST_HANDED_OFF, true, "目的地没填上，进去以后自己填「鹿港小镇」。在滴滴里点「呼叫」才会叫车。");
    CHECK_STR(V->kicker, "等你在手机上确认"); CHECK_STR(V->title, "已在手机上打开滴滴"); CHECK_STR(V->body, "目的地没填上，进去以后自己填「鹿港小镇」。在滴滴里点「呼叫」才会叫车。");       /* 填没填上只有手机知道，照它说的写 */
    CHECK_STR(f->sv.result[0].text, "发到手机滴滴了"); CHECK(!f->sv.result[0].counted);
    put(f, "phone", CAR); CHECK_HAS(V->body, "目的地没填上"); fake_run(f, 60000); CHECK_STR(V->title, "已在手机上打开滴滴"); CHECK_INT(act_n(f, PNE_RUN_RIDE_CHECK), 0);
    fake_free(f);
    f = up(); order(f); act_put(f, act_last(f, PNE_RUN_RIDE_ORDER), PNE_ACT_ST_UNKNOWN, true, "滴滴一直没回音"); CHECK_STR(V->title, "下单超时了"); CHECK_INT(act_n(f, PNE_RUN_RIDE_CHECK), 1);
    fake_free(f);
}

PN_TEST(estimate_is_slow_but_alive)
{
    fake_t *f = up(); pn_ride_open(f->c, "cr-1", "ev-1"); fake_settle(f); pn_act_t *a = act_last(f, PNE_RUN_RIDE_ESTIMATE);
    for (int i = 0; i < 4; i++) { fake_run(f, 10000); act_put(f, a, PNE_ACT_ST_RUNNING, true, ""); CHECK_STR(V->title, "正在估价"); }
    fake_run(f, 19900); CHECK_STR(V->title, "正在估价"); fake_run(f, 200); CHECK_STR(V->title, "没估出来"); CHECK_STR(V->body, "手机没回应，去手机上看看");
    put(f, "estimate", CAR); CHECK_STR(V->title, "快车 · 约 ¥38");                         /* 晚到的价照样能用 */
    fake_free(f);
    /* 动作太多排不上；手机说要在手机上接着办 */
    f = up(); f->sv.n_act = 32; pn_ride_open(f->c, "cr-1", "ev-1"); fake_settle(f); CHECK_STR(V->title, "没估出来"); CHECK_STR(V->body, "手机正忙，过一会儿再试");
    f->sv.n_act = 0; fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_RIDE_ESTIMATE), PNE_ACT_ST_NEED_PHONE, true, ""); CHECK_STR(V->body, "要在手机上接着办，去手机上看看"); CHECK_STR(V->yes.label, "再试一次");
    fake_free(f);
}

PN_TEST(cancel_is_slow_but_alive)
{
    fake_t *f = up(); order(f); put(f, "called", CAR "," DRIVER); fake_run(f, 1001); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL);
    int n = f->sv.n_act; f->sv.n_act = 32; fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); f->sv.n_act = n; CHECK_STR(V->hint, "手机正忙，没有取消。再按一次"); CHECK_STR(V->kicker, "司机已接单");
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); pn_act_t *a = act_last(f, PNE_RUN_RIDE_CANCEL); REQUIRE(a);
    for (int i = 0; i < 4; i++) { fake_run(f, 10000); act_put(f, a, PNE_ACT_ST_RUNNING, true, ""); CHECK_STR(V->title, "正在取消"); }
    act_put(f, a, PNE_ACT_ST_SUCCESS, true, ""); CHECK_STR(V->title, "已取消"); CHECK_STR(f->sv.result[f->sv.n_result - 1].text, "叫了车，又取消了");
    /* 取消成了十秒以后还说有车，那就是真有车来：要认，卡上也改回来 */
    fake_run(f, 10001); put(f, "called", CAR "," DRIVER); CHECK_STR(V->kicker, "司机已接单"); CHECK_STR(f->sv.result[f->sv.n_result - 1].text, "已叫车"); CHECK(f->sv.result[f->sv.n_result - 1].counted);
    /* 正在取消，车已经接上人了：没得取消。之后手机再怎么回话都不改 */
    fake_run(f, 1001); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); a = act_last(f, PNE_RUN_RIDE_CANCEL); CHECK_STR(V->title, "正在取消");
    put(f, "trip", CAR "," DRIVER); CHECK_STR(V->kicker, "行程中"); act_put(f, a, PNE_ACT_ST_SUCCESS, true, ""); CHECK_STR(V->kicker, "行程中");
    fake_free(f);
}

PN_TEST(didi_will_not_open)
{
    fake_t *f = up(); open_est(f, CAR); link_to(f, false); fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(V->hint, "手机没连上，现在叫不了车。连上以后再按一次"); CHECK_INT(act_n(f, PNE_RUN_RIDE_OPEN), 0);
    link_to(f, true); int n = f->sv.n_act; f->sv.n_act = 32; fake_gesture(f, PN_G_LEFT, 0); f->sv.n_act = n; CHECK_STR(V->hint, "手机正忙，过一会儿再按一次"); CHECK_STR(V->yes.label, "去手机滴滴确认");
    fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_RIDE_OPEN), PNE_ACT_ST_UNKNOWN, false, ""); CHECK_STR(V->hint, "手机没回应，去手机上看看"); CHECK_STR(V->title, "快车 · 约 ¥38"); CHECK_INT(f->sv.n_result, 0);
    /* 其实打开了，只是回话丢了：他在滴滴里点了「呼叫」，卡上照样要写 */
    put(f, "called", CAR "," DRIVER); CHECK_INT(f->sv.n_result, 1); CHECK_STR(f->sv.result[0].text, "已叫车"); CHECK(f->sv.result[0].counted);
    /* 待付款，去滴滴付 */
    put(f, "pay", CAR); fake_run(f, 1001); link_to(f, false); CHECK(!V->yes.on); fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(V->hint, "手机没连上，连上以后再按一次");
    link_to(f, true); fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(V->title, "正在手机上打开滴滴"); act_put(f, act_last(f, PNE_RUN_RIDE_OPEN), PNE_ACT_ST_SUCCESS, true, ""); CHECK_STR(V->hint, "已在手机上打开滴滴"); CHECK_STR(V->kicker, "到了 · 待付款"); CHECK_INT(f->sv.n_result, 1);
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(pn_ov(f->c), PN_OV_NONE); LINE("到了 · 待付款", "在滴滴 App 里付", PN_TONE_WARN);       /* 稍后：单子还在 */
    fake_free(f);
}

/* 账号没填、过期了：再试多少次都一样，左键带他去手机上填 */
PN_TEST(account_not_set_up)
{
    fake_t *f = up(); pn_ride_open(f->c, "cr-1", "ev-1"); fake_settle(f);
    act_bad(f, act_last(f, PNE_RUN_RIDE_ESTIMATE), "network", "网络不通"); CHECK_STR(V->yes.label, "再试一次"); fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0);
    act_bad(f, act_last(f, PNE_RUN_RIDE_ESTIMATE), "notConfigured", "还没填滴滴的 Key");
    CHECK_STR(V->title, "没估出来"); CHECK_STR(V->body, "还没填滴滴的 Key"); CHECK_STR(V->yes.label, "去手机上填"); CHECK_STR(V->no.label, "先不叫");
    fake_gesture(f, PN_G_LEFT, 0); pn_act_t *a = act_last(f, PNE_RUN_OPEN_PHONE); REQUIRE(a); CHECK_STR(act_arg(f, a), "setup:"); CHECK_STR(V->title, "正在手机上打开"); CHECK(!V->yes.on); CHECK_STR(V->no.label, "");
    act_put(f, a, PNE_ACT_ST_FAILED, false, ""); CHECK_STR(V->body, "还没填滴滴的 Key"); CHECK_STR(V->hint, "手机没回应，去手机上看看"); CHECK_STR(V->yes.label, "去手机上填");       /* 没打开：原因还在，能再按 */
    fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(V->hint, ""); fake_run(f, 20001); CHECK_STR(V->hint, "手机没回应，去手机上看看"); CHECK_STR(V->yes.label, "去手机上填");
    link_to(f, false); fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(V->hint, "手机没连上，连上以后再按一次"); CHECK_STR(V->body, "还没填滴滴的 Key"); link_to(f, true);
    fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_OPEN_PHONE), PNE_ACT_ST_NEED_PHONE, true, ""); CHECK_STR(V->body, "去手机上点一下通知，填好以后再试一次。"); CHECK_STR(V->yes.label, "再试一次"); CHECK_STR(V->hint, "");
    int n = act_n(f, PNE_RUN_RIDE_ESTIMATE); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), n + 1); CHECK_STR(V->title, "正在估价");
    /* 下单时才发现登录过期 */
    put(f, "estimate", CAR ",\"direct\":true"); fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 200);
    act_bad(f, act_last(f, PNE_RUN_RIDE_ORDER), "auth", "滴滴的登录过期了"); CHECK_STR(V->title, "没有叫成"); CHECK_STR(V->body, "滴滴的登录过期了"); CHECK_STR(V->yes.label, "去手机上填");
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_OPEN_PHONE), PNE_ACT_ST_HANDED_OFF, true, ""); CHECK_STR(V->body, "已在手机上打开，填好以后再试一次。"); CHECK_STR(V->yes.label, "重新估价");
    /* 正打开着，他在手机上叫到了车：看车 */
    act_bad(f, (fake_gesture(f, PN_G_LEFT, 0), act_last(f, PNE_RUN_RIDE_ESTIMATE)), "quota", "今天的额度用完了"); fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(V->title, "正在手机上打开");
    put(f, "called", CAR "," DRIVER); CHECK_STR(V->kicker, "司机已接单"); act_put(f, act_last(f, PNE_RUN_OPEN_PHONE), PNE_ACT_ST_HANDED_OFF, true, ""); CHECK_STR(V->kicker, "司机已接单"); CHECK_STR(V->body, "上车点：公司南门");
    fake_free(f);
}

/* ==================== 手机自己说的 ==================== */

/* 叫到过的车，滴滴里后来查不到了：不说成「下单超时」，也不说成「没叫成」 */
PN_TEST(car_that_vanishes)
{
    fake_t *f = up(); order(f); put(f, "called", CAR "," DRIVER); fake_run(f, 1001); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK(V->ask_cancel);
    RPC_OK(f, "ride_put", put_at(f, "ac-7", "unknown", f->epoch / 1000, "")); CHECK(V->ask_cancel);       /* 说的不是这一单 */
    put(f, "unknown", ""); CHECK(!V->ask_cancel);
    CHECK_STR(V->kicker, "叫车 · 滴滴"); CHECK_STR(V->title, "滴滴里查不到这一单了"); CHECK_STR(V->body, "可能已经取消了，也可能坐完了。先去手机滴滴看看，别急着再叫。"); CHECK_INT(V->steps.n, 0); CHECK_STR(V->yes.label, "去滴滴 App 看看");
    CHECK_INT(act_n(f, PNE_RUN_RIDE_CHECK), 0); LINE("查不到这辆车了", "去手机滴滴看看，别重复叫", PN_TONE_WARN);      /* 手机自己在查，不用再请 */
    fake_run(f, 2000); f->sv.linked = false; fake_power_cut(f, FAKE_CUT_SYNCED); LINE("查不到这辆车了", "去手机滴滴看看，别重复叫", PN_TONE_WARN);      /* 断电重启后还是这句 */
    link_to(f, true); CHECK_INT(act_n(f, PNE_RUN_RIDE_CHECK), 1); put(f, "called", CAR "," DRIVER); CHECK_STR(V->kicker, "司机已接单");                    /* 又查到了 */
    put(f, "unknown", ""); put(f, "none", ""); CHECK_INT(pn_ov(f->c), PN_OV_NONE); no_line(f);      /* 手机也不记着它了：收掉 */
    /* 光说「没有单」的，要等手机查完才算 */
    order(f); put(f, "called", CAR "," DRIVER); put(f, "unknown", ""); link_to(f, false); link_to(f, true); pn_act_t *a = act_last(f, PNE_RUN_RIDE_CHECK); REQUIRE(a);
    RPC_OK(f, "ride_put", put_at(f, "", "none", f->epoch / 1000, "")); CHECK_STR(V->title, "滴滴里查不到这一单了"); act_put(f, a, PNE_ACT_ST_SUCCESS, true, ""); CHECK_INT(pn_ov(f->c), PN_OV_NONE); no_line(f);
    fake_free(f);
}

PN_TEST(none_while_ordering)
{
    fake_t *f = up(); order(f); put(f, "none", ""); CHECK_STR(V->title, "正在下单");             /* 多半是按下之前发的 */
    fake_run(f, 15000); CHECK_STR(V->title, "下单超时了");
    act_put(f, act_last(f, PNE_RUN_RIDE_CHECK), PNE_ACT_ST_SUCCESS, true, ""); CHECK_STR(V->title, "没有叫成"); CHECK_INT(act_n(f, PNE_RUN_RIDE_ORDER), 1);
    fake_free(f);
}

PN_TEST(cancelled_on_the_phone)
{
    fake_t *f = up(); order(f); put(f, "called", CAR "," DRIVER); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); int d = f->sv.fx[PN_HAP_DONE], e = f->sv.fx[PN_HAP_EDGE];
    put(f, "cancelled", "\"by_me\":true,\"note\":\"有没有取消费，以滴滴里写的为准。\"");
    CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(f->sv.fx[PN_HAP_DONE], d); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e); no_line(f);      /* 他正看着手机，不弹也不振 */
    CHECK_STR(f->sv.result[f->sv.n_result - 1].text, "叫了车，又取消了"); CHECK(!f->sv.result[f->sv.n_result - 1].counted);
    fake_free(f);
    f = up(); order(f); put(f, "match", CAR); put(f, "cancelled", "\"by_me\":true,\"note\":\"没有司机接单，不用付钱。\""); CHECK_STR(V->title, "已取消"); CHECK_STR(V->body, "没有司机接单，不用付钱。"); CHECK_STR(V->yes.label, "好"); CHECK_STR(V->no.label, "");
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE);       /* 这种画面没有第二颗钮 */
    fake_free(f);
    /* 没说是谁取消的，也没说原因；不是从背夹上叫的，没有卡要写 */
    f = up(); put(f, "match", CAR); put(f, "cancelled", ""); CHECK_STR(V->title, "这一单取消了"); LINE("这一单取消了", "点开看看", PN_TONE_WARN); CHECK_INT(f->sv.n_result, 0);
    link_to(f, false); CHECK(!V->yes.on); CHECK_STR(V->hint, "手机没连上，连上以后才能叫车"); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(pn_ov(f->c), PN_OV_NONE); no_line(f);
    fake_free(f);
}

PN_TEST(something_to_say_about_the_same_car)
{
#define OFF "\"note\":\"日程取消了，这辆车还叫着。不坐了记得取消\""
    fake_t *f = up(); order(f); put(f, "called", CAR "," DRIVER); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); int s = f->sv.fx[PN_HAP_SOFT];
    put(f, "called", CAR "," DRIVER "," OFF); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK_INT(f->sv.fx[PN_HAP_SOFT], s + 1); CHECK_STR(V->body, "日程取消了，这辆车还叫着。不坐了记得取消"); CHECK_STR(V->big, "3"); CHECK_STR(V->no.label, "取消行程");
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); put(f, "called", CAR "," DRIVER "," OFF); CHECK_INT(pn_ov(f->c), PN_OV_NONE);            /* 同一句不说第二遍 */
    put(f, "arrived", CAR "," DRIVER "," OFF); CHECK_STR(V->title, "公司南门"); CHECK_STR(V->body, "日程取消了，这辆车还叫着。不坐了记得取消");
    /* 换了一辆车来接：他可能正盯着原来那辆 */
    put(f, "called", CAR "," DRIVER); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); put(f, "called", CAR ",\"eta_min\":6,\"plate\":\"粤B·F0001\",\"car\":\"黑色别克\""); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK_STR(V->car, "黑色别克 · 粤B·F0001"); LINE("车还有 6 分钟到", "粤B·F0001", PN_TONE_OK);
    /* 到了又走了，滴滴在重新找 */
    put(f, "arrived", CAR); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); put(f, "match", CAR ",\"note\":\"原来的司机不来了，正在重新找车。\""); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK_STR(V->body, "原来的司机不来了，正在重新找车。"); LINE("正在叫车", "等司机接单", PN_TONE_OK);
    fake_free(f);
#undef OFF
}

static void gone(fake_t *f, const char *more) { RPC_OK(f, "ride_put", put_at(f, "", "none", f->epoch / 1000, more)); }     /* 只是个价格的，手机收掉时不点名 */

PN_TEST(price_taken_back)
{
    fake_t *f = up(); open_est(f, CAR ",\"direct\":true"); gone(f, "\"note\":\"日程取消了，这个价格不算数了。\"");
    CHECK_STR(V->title, "先不叫"); CHECK_STR(V->body, "日程取消了，这个价格不算数了。"); CHECK_STR(V->yes.label, "好"); CHECK_STR(V->no.label, ""); fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    pn_ride_open(f->c, "cr-1", "ev-1"); fake_settle(f); gone(f, "\"note\":\"还不知道你从哪儿走\",\"err\":\"还不知道你从哪儿走\""); CHECK_STR(V->title, "没估出来"); CHECK_STR(V->body, "还不知道你从哪儿走"); CHECK_STR(V->yes.label, "再试一次");
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); put(f, "none", ""); CHECK_STR(V->title, "正在估价"); gone(f, ""); CHECK_STR(V->body, "没估出来，去手机上看看");      /* 点了名的说的是旧单 */
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); put(f, "estimate", CAR); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); gone(f, "\"note\":\"日程取消了，这个价格不算数了。\""); CHECK_INT(pn_ov(f->c), PN_OV_NONE); no_line(f);      /* 没在看：悄悄收掉 */
    fake_free(f);
}

PN_TEST(price_for_something_else)
{
    fake_t *f = up(); open_est(f, CAR); fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_RIDE_OPEN), PNE_ACT_ST_HANDED_OFF, true, "目的地已经填好。在滴滴里点「呼叫」才会叫车。");
    RPC_OK(f, "ride_put", put_at(f, "ac-2", "estimate", f->epoch / 1000, "\"event_id\":\"ev-1\",\"product\":\"专车\",\"price_text\":\"约 ¥62\"")); CHECK_STR(V->title, "专车 · 约 ¥62"); CHECK_STR(pn_ride_ctx(f->c).card_id, "cr-1");      /* 等他点「呼叫」时又估了一次，还是这件事 */
    RPC_OK(f, "ride_put", put_at(f, "ac-3", "estimate", f->epoch / 1000, "\"event_id\":\"ev-5\",\"price_text\":\"约 ¥9\"")); CHECK_STR(pn_ride_ctx(f->c).card_id, ""); CHECK_STR(pn_ride_ctx(f->c).event_id, "ev-5");            /* 另一件事的，和那张卡没关系了 */
    fake_free(f);
}

PN_TEST(phone_starts_it)
{
    fake_t *f = up(); pn_ride_open(f->c, "cr-1", "ev-1"); fake_settle(f); act_put(f, act_last(f, PNE_RUN_RIDE_ESTIMATE), PNE_ACT_ST_FAILED, true, "高德没算出路程"); CHECK_STR(V->body, "高德没算出路程");
    put(f, "phone", CAR); CHECK_STR(V->title, "已在手机上打开滴滴"); CHECK_STR(V->body, "在滴滴里点「呼叫」才会叫车。");          /* 在手机上按的：别把上一句失败的原因带过来 */
    put(f, "none", ""); put(f, "unknown", ""); CHECK_STR(V->title, "下单超时了"); CHECK_INT(act_n(f, PNE_RUN_RIDE_CHECK), 0); LINE("叫车没确认", "去手机滴滴看看，别重复叫", PN_TONE_WARN);
    put(f, "none", ""); fake_run(f, 1001); fake_gesture(f, PN_G_RIGHT, 0); pn_ride_open(f->c, "cr-1", "ev-1"); fake_settle(f); put(f, "called", CAR "," DRIVER); CHECK_STR(V->kicker, "司机已接单");                         /* 正等估价，原来在手机上已经叫了 */
    act_put(f, act_last(f, PNE_RUN_RIDE_ESTIMATE), PNE_ACT_ST_FAILED, true, "已经叫了一辆车"); CHECK_STR(V->kicker, "司机已接单"); CHECK_STR(V->body, "上车点：公司南门");
    fake_free(f);
}

/* ==================== 只差付款的不挡着下一趟 ==================== */

PN_TEST(unpaid_trip_and_the_next_one)
{
    fake_t *f = up(); order(f); put(f, "pay", CAR); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    pn_ride_open(f->c, NULL, NULL); fake_settle(f); CHECK_STR(V->kicker, "到了 · 待付款"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);                  /* 从主页那行、从同一件事点进来：看没付的这一趟 */
    pn_ride_open(f->c, "cr-1", "ev-1"); fake_settle(f); CHECK_STR(V->kicker, "到了 · 待付款"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    pn_ride_open(f->c, "cr-2", "ev-2"); fake_settle(f); CHECK_STR(V->title, "正在估价"); CHECK_STR(act_last(f, PNE_RUN_RIDE_ESTIMATE)->ref, "ev-2");
    put(f, "pay", CAR); CHECK_STR(V->title, "正在估价"); put(f, "none", ""); CHECK_STR(V->title, "正在估价");                                        /* 上一趟的消息、手机说上一趟换掉了：都别打断 */
    RPC_OK(f, "ride_put", put_at(f, "ac-2", "estimate", f->epoch / 1000, "\"event_id\":\"ev-2\"," CAR ",\"direct\":true")); CHECK_STR(V->title, "快车 · 约 ¥38"); CHECK_STR(pn_ride_ctx(f->c).card_id, "cr-2");
    /* 车还在路上：从哪儿点进来都先看它，不许又叫一辆 */
    RPC_OK(f, "ride_put", put_at(f, "ac-2", "called", f->epoch / 1000 + 1, CAR "," DRIVER)); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); int n = act_n(f, PNE_RUN_RIDE_ESTIMATE);
    pn_ride_open(f->c, "cr-3", "ev-3"); fake_settle(f); CHECK_STR(V->kicker, "司机已接单"); CHECK_INT(act_n(f, PNE_RUN_RIDE_ESTIMATE), n);
    fake_free(f);
}

/* ==================== 键和手指 ==================== */

PN_TEST(keys_that_do_nothing_here)
{
    fake_t *f = up(); CHECK(!fake_gesture(f, PN_G_LEFT, 0)); open_est(f, CAR ",\"direct\":true," CHIPS);
    CHECK(!fake_gesture(f, PN_G_AI_DOWN, 0)); fake_in(f, PN_IN_UNDO, 0, 0, NULL); CHECK_STR(V->title, "快车 · 约 ¥38");         /* AI 键归说话；别的意图不认 */
    link_to(f, false); fake_in(f, PN_IN_CHIP, 1, 0, NULL); CHECK_STR(V->hint, "手机没连上，条件改不了"); CHECK(!V->chips[1].sel);
    fake_run(f, 300000); CHECK_STR(V->kicker, "这个价放太久了"); CHECK(!V->yes.on); link_to(f, true); CHECK(V->yes.on);
    fake_gesture(f, PN_G_LEFT, 0); put(f, "estimate", CAR ",\"direct\":true"); fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0);
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); fake_in(f, PN_IN_CHIP, 0, 0, NULL); CHECK_STR(V->title, "正在下单"); fake_run(f, 15200);                                 /* 正在下单：没有第二颗钮 */
    CHECK_STR(V->title, "下单超时了"); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(pn_ov(f->c), PN_OV_NONE); LINE("叫车没确认", "去手机滴滴看看，别重复叫", PN_TONE_WARN);      /* 关掉不等于没事了 */
    link_to(f, false); fake_in(f, PN_IN_RIDE_OPEN, 0, 0, NULL); CHECK_STR(V->no.label, ""); fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(act_n(f, PNE_RUN_RIDE_OPEN), 0);
    fake_free(f);
}

PN_TEST(saved_without_a_clock)
{
    fake_t *f = up(); f->epoch_ok = false; order(f); put(f, "called", CAR "," DRIVER); fake_run(f, 2000); f->sv.linked = false; f->epoch += 300000; fake_power_cut(f, FAKE_CUT_SYNCED);
    LINE("司机已接单", "粤B·D2741 · 状态可能不是最新", PN_TONE_OK);                              /* 说不出多旧，就不说 */
    fake_run(f, 2000); fake_power_cut(f, FAKE_CUT_SYNCED); LINE("司机已接单", "粤B·D2741 · 状态可能不是最新", PN_TONE_OK);
    f->epoch_ok = true; pn_bus(f->c, PN_BUS_TIME_SET, 0, NULL); fake_settle(f); LINE("司机已接单", "粤B·D2741 · 5 分钟前更新", PN_TONE_OK);       /* 对上时间，就算得出来了 */
    fake_free(f);
}

PN_MAIN()
