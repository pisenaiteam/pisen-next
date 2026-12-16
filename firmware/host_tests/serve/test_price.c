/* 比机票：查询、三行方案、只看直飞、过期、选一个、在手机上打开 */
#include "serve_test.h"
#include "serve/pn_serve_i.h"
#include "pn_diag_gen.h"

#define V (&fake_m(f)->price)
/* 周五 11-27：东航 07:50→09:55 ¥620 推荐直飞；南航 08:30→10:50 赶不上；深航 06:00→次日 00:10 中转 */
#define D 1795737000LL      /* 2026-11-27 07:50 +08:00 */
#define MU "{\"id\":\"f1\",\"carrier\":\"东航\",\"no\":\"MU5331\",\"dep\":1795737000,\"arr\":1795744500,\"price_text\":\"¥620\",\"platform\":\"飞猪\",\"rec\":true,\"direct\":true,\"why\":\"直飞，09:55 到虹桥\"}"
#define CZ "{\"id\":\"f2\",\"carrier\":\"南航\",\"no\":\"CZ3501\",\"dep\":1795739400,\"arr\":1795747800,\"price_text\":\"¥540\",\"platform\":\"途牛\",\"direct\":true,\"late\":true}"
#define ZH "{\"id\":\"f3\",\"carrier\":\"深航\",\"no\":\"ZH9501\",\"dep\":1795730400,\"arr\":1795795800,\"price_text\":\"¥480\",\"platform\":\"同程\"}"

static void put(fake_t *f, const char *act, const char *ev, const char *st, int64_t at, const char *items, const char *more)
{
    static char j[4000];
    snprintf(j, sizeof j, "{\"price\":{\"act_id\":\"%s\",\"event_id\":\"%s\",\"st\":\"%s\",\"title\":\"周五去上海\",\"at\":%lld,\"items\":[%s]%s%s}}", act, ev, st, (long long)at, items, *more ? "," : "", more);
    RPC_OK(f, "price_put", j);
}
static int64_t now_s(fake_t *f) { return f->epoch / 1000; }
static void list(fake_t *f) { pn_price_open(f->c, "cp-1", "ev-9"); fake_settle(f); put(f, "ac-p1", "ev-9", "ready", now_s(f), MU "," CZ "," ZH, ""); fake_run(f, 1001); }

PN_TEST(query_and_pick)
{
    fake_t *f = up(); pn_price_open(f->c, "cp-1", "ev-9"); fake_settle(f);
    CHECK_INT(pn_ov(f->c), PN_OV_PRICE); pn_act_t *a = act_last(f, PNE_RUN_PRICE_QUERY); REQUIRE(a);
    CHECK_STR(a->ref, "ev-9"); CHECK_STR(a->card_id, "cp-1"); CHECK(!act_ok(f, a));
    CHECK(V->busy); CHECK_STR(V->title, "正在查机票"); CHECK_INT(V->n, 0); CHECK(!V->yes.on); CHECK_INT(V->steps.s[0].st, PN_STEP_NOW);
    act_put(f, a, PNE_ACT_ST_RUNNING, true, ""); put(f, "ac-p1", "ev-9", "querying", now_s(f), "", ""); CHECK(V->busy); CHECK_INT(fake_trace_n(f, PN_T_PRICE_SHOW), 0);
    fake_run(f, 15000); put(f, "ac-p1", "ev-9", "querying", now_s(f), "", ""); fake_run(f, 15000); CHECK(V->busy);      /* 手机说还在查就接着等 */

    put(f, "ac-p1", "ev-9", "ready", now_s(f), MU "," CZ "," ZH, "");
    CHECK_STR(V->kicker, "周五去上海 · 3 个方案 · 14:05 查的"); CHECK(!V->busy); CHECK_INT(V->n, 3); CHECK_STR(V->title, "");
    CHECK_STR(V->rows[0].head, "东航 MU5331"); CHECK_STR(V->rows[0].sub, "07:50 → 09:55 · 飞猪"); CHECK_STR(V->rows[0].price, "¥620"); CHECK(V->rows[0].rec); CHECK(!V->rows[0].late);
    CHECK_STR(V->rows[1].sub, "08:30 → 10:50 · 途牛 · 赶不上"); CHECK(V->rows[1].late); CHECK(!V->rows[1].rec);
    CHECK_STR(V->rows[2].sub, "06:00 → 次日 00:10 · 中转 · 同程");
    CHECK_STR(V->body, "直飞，09:55 到虹桥"); CHECK_STR(V->hint, "左键选推荐的 · 点一行选别的 · 只查询，下单在平台官方页面"); CHECK_STR(V->yes.label, "选推荐的"); CHECK(V->yes.on);
    CHECK_INT(fake_trace_n(f, PN_T_PRICE_SHOW), 1);

    fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_PRICE_PICK), 0);      /* 刚出来的 1 秒里不算 */
    fake_run(f, 1001); fake_in(f, PN_IN_PRICE_PICK, 1, 0, NULL); CHECK_INT(act_n(f, PNE_RUN_PRICE_PICK), 0); CHECK_STR(V->hint, "这一班赶不上。真要选它，去手机上看");
    fake_gesture(f, PN_G_LEFT, 0); a = act_last(f, PNE_RUN_PRICE_PICK); REQUIRE(a);
    CHECK_STR(a->ref, "ac-p1"); CHECK_STR(act_arg(f, a), "f1"); CHECK_STR(a->card_id, "cp-1"); CHECK(act_ok(f, a));
    CHECK(V->busy); CHECK_STR(V->yes.label, "正在打开"); CHECK_STR(V->body, "正在手机上打开，稍等一下。");
    for (int i = 0; i < 5; i++) { fake_gesture(f, PN_G_LEFT, 0); fake_in(f, PN_IN_PRICE_PICK, 2, 0, NULL); } CHECK_INT(act_n(f, PNE_RUN_PRICE_PICK), 1);
    act_put(f, a, PNE_ACT_ST_HANDED_OFF, true, "");
    CHECK(V->handed); CHECK_STR(V->kicker, "已在手机上打开飞猪"); CHECK_STR(V->title, "东航 MU5331 · ¥620"); CHECK_STR(V->body, "在手机上打开了飞猪，价格以那里为准。还没下单。");
    CHECK_INT(V->steps.s[2].st, PN_STEP_DONE); CHECK_INT(V->steps.s[3].st, PN_STEP_NOW); CHECK_STR(V->yes.label, "好");
    CHECK_INT(f->sv.n_result, 1); CHECK_STR(f->sv.result[0].id, "cp-1"); CHECK_STR(f->sv.result[0].text, "已在手机上打开飞猪"); CHECK(f->sv.result[0].counted);
    CHECK_INT(f->sv.n_talk, 0);
    put(f, "ac-p1", "ev-9", "handed", now_s(f), "", "\"pick\":\"f1\""); CHECK_INT(f->sv.n_result, 1); CHECK_STR(V->title, "东航 MU5331 · ¥620");      /* 手机再说一遍，不重复记 */
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(act_n(f, PNE_RUN_PRICE_PICK), 1);

    /* 以后从那件事点进来还能回看；从总览点进来、价格又早过期了，是想再查 */
    fake_run(f, 3600000); pn_price_open(f->c, "cp-1", "ev-9"); fake_settle(f); CHECK(V->handed); CHECK_INT(act_n(f, PNE_RUN_PRICE_QUERY), 1);
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); pn_price_open(f->c, NULL, NULL); fake_settle(f); CHECK_INT(act_n(f, PNE_RUN_PRICE_QUERY), 2);
    CHECK_INT(fake_trace_n(f, PN_T_PRICE_SHOW), 1);
    fake_free(f);
}

PN_TEST(pick_other_and_phone_in_background)
{
    fake_t *f = up(); list(f);
    fake_in(f, PN_IN_PRICE_PICK, 9, 0, NULL); fake_in(f, PN_IN_PRICE_PICK, -1, 0, NULL); CHECK_INT(act_n(f, PNE_RUN_PRICE_PICK), 0);
    fake_in(f, PN_IN_PRICE_PICK, 2, 0, NULL); pn_act_t *a = act_last(f, PNE_RUN_PRICE_PICK); REQUIRE(a); CHECK_STR(act_arg(f, a), "f3");
    act_put(f, a, PNE_ACT_ST_NEED_PHONE, true, "");
    CHECK_STR(V->kicker, "去手机上点一下通知"); CHECK_STR(V->title, "深航 ZH9501 · ¥480"); CHECK_STR(V->body, "点了通知就会打开同程，价格以那里为准。还没下单。"); CHECK_STR(f->sv.result[0].text, "发到手机上了");
    /* 打不开 */
    list(f); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); pn_price_open(f->c, "cp-2", "ev-8"); fake_settle(f); put(f, "ac-p2", "ev-8", "ready", now_s(f), MU, ""); fake_run(f, 1001);
    fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_PRICE_PICK), PNE_ACT_ST_FAILED, true, "手机上没装飞猪"); CHECK_STR(V->hint, "手机上没装飞猪"); CHECK(!V->handed); CHECK_STR(V->yes.label, "选推荐的");
    fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 20000); CHECK_STR(V->hint, "手机没回应，去手机上看看"); CHECK_INT(f->sv.n_result, 1);
    put(f, "ac-p2", "ev-8", "handed", now_s(f), "", "\"pick\":\"f1\""); CHECK_INT(f->sv.n_result, 2); CHECK_STR(f->sv.result[1].id, "cp-2"); CHECK(V->handed);       /* 晚一点才说打开了 */
    fake_free(f);
}

PN_TEST(direct_only)
{
    fake_t *f = up(); list(f);
    fake_in(f, PN_IN_PRICE_DIRECT, 0, 0, NULL); CHECK(V->direct_only); CHECK_INT(V->n, 2); CHECK_STR(V->kicker, "周五去上海 · 2 个方案 · 14:05 查的");
    fake_in(f, PN_IN_PRICE_PICK, 2, 0, NULL); CHECK_INT(act_n(f, PNE_RUN_PRICE_PICK), 0);       /* 收掉的那行点不到 */
    fake_in(f, PN_IN_PRICE_DIRECT, 0, 0, NULL); CHECK_INT(V->n, 3); CHECK_INT(act_n(f, PNE_RUN_PRICE_QUERY), 1);      /* 不重新查 */
    put(f, "ac-p1", "ev-9", "ready", now_s(f) + 1, ZH, "\"direct_only\":true"); CHECK_INT(V->n, 0); CHECK_STR(V->title, "没有直飞的"); CHECK_STR(V->body, "查到的 1 个都要中转。"); CHECK_STR(V->yes.label, "看全部");
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(V->n, 1); CHECK(!V->direct_only); CHECK_STR(V->yes.label, "选第一个");
    fake_in(f, PN_IN_PRICE_DIRECT, 0, 0, NULL); put(f, "ac-p1", "ev-9", "ready", now_s(f) + 2, MU "," ZH, ""); CHECK(V->direct_only); CHECK_INT(V->n, 1);        /* 手机没提，就留着用户点过的 */
    fake_free(f);
}

PN_TEST(partial_empty_and_all_late)
{
    fake_t *f = up(); pn_price_open(f->c, "cp-1", "ev-9"); fake_settle(f);
    put(f, "ac-p1", "ev-9", "partial", now_s(f), MU "," CZ, "\"note\":\"途牛没查到\""); CHECK_INT(V->n, 2); CHECK_STR(V->body, "途牛没查到 · 直飞，09:55 到虹桥");
    put(f, "ac-p1", "ev-9", "empty", now_s(f) + 1, "", ""); CHECK_STR(V->kicker, "周五去上海"); CHECK_STR(V->title, "没查到合适的航班"); CHECK_STR(V->body, "几家都没查到，去手机看看。"); CHECK_STR(V->yes.label, "去手机看看");
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); pn_act_t *a = act_last(f, PNE_RUN_OPEN_PHONE); REQUIRE(a); CHECK_STR(act_arg(f, a), "event:ev-9"); CHECK_INT(act_n(f, PNE_RUN_PRICE_PICK), 0);
    act_put(f, a, PNE_ACT_ST_HANDED_OFF, true, ""); CHECK_STR(V->hint, "已在手机上打开"); CHECK_INT(f->sv.n_result, 0);
    put(f, "ac-p1", "ev-9", "ready", now_s(f) + 2, CZ, ""); CHECK_STR(V->title, "这几班都赶不上"); CHECK_STR(V->yes.label, "去手机看看"); CHECK_INT(V->n, 1);
    fake_run(f, 1001); fake_in(f, PN_IN_PRICE_PICK, 0, 0, NULL); CHECK_INT(act_n(f, PNE_RUN_PRICE_PICK), 0);
    fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_OPEN_PHONE), 2); act_put(f, act_last(f, PNE_RUN_OPEN_PHONE), PNE_ACT_ST_NEED_PHONE, true, ""); CHECK_STR(V->hint, "去手机上点一下通知");
    fake_free(f);
}

PN_TEST(expires_in_ten_minutes)
{
    fake_t *f = up(); list(f); fake_run(f, 10 * 60 * 1000 - 2000); CHECK_STR(V->yes.label, "选推荐的");
    fake_run(f, 2000); CHECK_STR(V->title, "价格可能变了"); CHECK_STR(V->yes.label, "重新查一次"); CHECK_INT(V->n, 3);
    fake_in(f, PN_IN_PRICE_PICK, 0, 0, NULL); CHECK_INT(act_n(f, PNE_RUN_PRICE_PICK), 0); CHECK_INT(act_n(f, PNE_RUN_PRICE_QUERY), 2); CHECK(V->busy);       /* 过期时点哪一行都是先重新查 */
    fake_run(f, 20000); CHECK_STR(V->hint, "手机没回应，去手机上看看"); CHECK_INT(V->n, 3);                        /* 没查成：旧的还能看 */
    fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_PRICE_QUERY), 3);
    put(f, "ac-p3", "ev-9", "ready", now_s(f) - 300, MU, ""); CHECK_STR(V->yes.label, "选推荐的"); fake_run(f, 299000); CHECK_STR(V->yes.label, "选推荐的"); fake_run(f, 2000); CHECK_STR(V->yes.label, "重新查一次");     /* 按手机查的时刻算，不按收到的时刻 */
    put(f, "ac-p3", "ev-9", "expired", now_s(f), MU, ""); CHECK_STR(V->yes.label, "重新查一次");
    CHECK_INT(fake_trace_n(f, PN_T_PRICE_SHOW), 2);
    fake_free(f);
}

PN_TEST(phone_away)
{
    fake_t *f = up(); f->sv.linked = false; pn_price_open(f->c, NULL, "ev-9"); fake_settle(f);
    CHECK_STR(V->title, "没查到"); CHECK_STR(V->body, "手机没连上，现在查不了价。连上以后再试"); CHECK_STR(V->yes.label, "再查一次");
    link_to(f, true); fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_PRICE_QUERY), 1); CHECK_STR(act_last(f, PNE_RUN_PRICE_QUERY)->ref, "ev-9");
    link_to(f, false); CHECK_STR(V->body, "手机断开了，没查完。连上以后再试");
    link_to(f, true); list(f); link_to(f, false); CHECK_STR(V->hint, "手机没连上，连上以后才能查、才能选"); CHECK(!V->yes.on);
    fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(V->hint, "手机没连上，连上以后再按一次"); CHECK_INT(act_n(f, PNE_RUN_PRICE_PICK), 0); CHECK(!V->busy);
    link_to(f, true); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_PRICE_PICK), 1);
    f->sv.n_act = 32; put(f, "ac-p5", "ev-9", "ready", now_s(f) + 5, MU, ""); fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(V->hint, "手机正忙，过一会儿再按一次"); CHECK(!V->busy);      /* 办的事太多，排不上：能再按 */
    fake_free(f);
}

PN_TEST(bad_input_and_stale)
{
    fake_t *f = up();
    RPC_ERR(f, "price_put", "{}", "bad_field:price");
    RPC_ERR(f, "price_put", "{\"price\":{\"act_id\":\"ac-1\",\"st\":\"weird\",\"title\":\"\",\"at\":1,\"items\":[]}}", "bad_field:st");
    RPC_ERR(f, "price_put", "{\"price\":{\"act_id\":\"a/b\",\"st\":\"ready\",\"title\":\"\",\"at\":1,\"items\":[]}}", "bad_field:act_id");
    RPC_ERR(f, "price_put", "{\"price\":{\"act_id\":\"ac-1\",\"event_id\":\"..\\/x\",\"st\":\"ready\",\"title\":\"\",\"at\":1,\"items\":[]}}", "bad_field:event_id");
    RPC_ERR(f, "price_put", "{\"price\":{\"act_id\":\"ac-1\",\"st\":\"ready\",\"title\":\"\",\"at\":-1,\"items\":[]}}", "bad_field:at");
    put(f, "ac-p1", "ev-9", "querying", now_s(f), "", ""); put(f, "ac-p1", "ev-9", "none", now_s(f), "", "");
    pn_price_open(f->c, NULL, "ev-9"); fake_settle(f);
    put(f, "ac-x", "ev-other", "ready", now_s(f), MU, ""); CHECK(V->busy);                              /* 等着看的不是这一件 */
    /* 坏的航班不要：没编号、到达早于起飞、时间离谱 */
    put(f, "ac-p1", "ev-9", "ready", now_s(f), "{\"id\":\"\",\"carrier\":\"A\",\"no\":\"1\",\"dep\":1795737000,\"arr\":1795744500,\"price_text\":\"1\",\"platform\":\"p\"},{\"id\":\"b\",\"carrier\":\"B\",\"no\":\"2\",\"dep\":1795744500,\"arr\":1795737000,\"price_text\":\"1\",\"platform\":\"p\"}," MU, "");
    CHECK_INT(V->n, 1); CHECK_STR(V->rows[0].head, "东航 MU5331");
    put(f, "ac-p1", "ev-9", "ready", now_s(f) - 60, ZH, ""); CHECK_STR(V->rows[0].head, "东航 MU5331");   /* 晚到的旧结果 */
    put(f, "ac-old", "ev-9", "none", now_s(f), "", ""); CHECK_INT(V->n, 1);                               /* 说的是更早的一次 */
    put(f, "ac-p1", "ev-9", "none", now_s(f), "", ""); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    pn_price_open(f->c, NULL, "ev-9"); fake_settle(f); put(f, "ac-p7", "ev-9", "none", now_s(f), "", "\"note\":\"还没接上比价\""); CHECK_STR(V->title, "没查到"); CHECK_STR(V->body, "还没接上比价");
    fake_run(f, 1001); f->sv.n_act = 0; fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_PRICE_QUERY), PNE_ACT_ST_FAILED, true, "先说从哪个城市出发"); CHECK_STR(V->body, "先说从哪个城市出发");
    fake_free(f);
}

PN_TEST(reboot_and_time)
{
    fake_t *f = up(); list(f); fake_run(f, 2000); fake_power_cut(f, FAKE_CUT_SYNCED);
    pn_price_open(f->c, "cp-1", "ev-9"); fake_settle(f); CHECK_INT(act_n(f, PNE_RUN_PRICE_QUERY), 1); CHECK_INT(V->n, 3); CHECK_STR(V->yes.label, "选推荐的");        /* 还新鲜 */
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_PRICE_PICK), PNE_ACT_ST_NEED_PHONE, true, ""); fake_run(f, 2000);
    f->epoch_ok = false; fake_power_cut(f, FAKE_CUT_TORN);
    pn_price_open(f->c, "cp-1", "ev-9"); fake_settle(f); CHECK(V->handed); CHECK_STR(V->kicker, "去手机上点一下通知"); CHECK_STR(V->title, "东航 MU5331 · ¥620");
    /* 没对过时的列表一律当过期，对上时间再算 */
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); put(f, "ac-p8", "ev-9", "ready", 1795673200, MU, ""); fake_run(f, 2000); f->epoch_ok = false; fake_power_cut(f, FAKE_CUT_SYNCED); f->sv.linked = false;
    pn_price_open(f->c, "cp-1", "ev-9"); fake_settle(f); CHECK_STR(V->title, "价格可能变了"); CHECK_STR(V->hint, "手机没连上，现在查不了价。连上以后再试");
    fake_time(f, 2026, 11, 26, 14, 9); CHECK_STR(V->yes.label, "选推荐的");
    fake_time(f, 2020, 1, 1, 0, 0); CHECK_STR(V->yes.label, "选推荐的"); CHECK_INT(V->n, 1);           /* 时间往回跳，不影响已经算好的 */
    fake_run(f, 600000); CHECK_STR(V->yes.label, "重新查一次");
    fake_free(f);
}

PN_TEST(backing_out_puts_the_card_off)
{
    fake_t *f = up(); pn_m_card_t *k = &f->sv.card[f->sv.n_card++]; PN_COPY(k->id, "cd-9"); k->kind = PNE_CARD_KIND_PRICE;
    pn_price_open(f->c, "cd-9", "ev-9"); fake_settle(f); fake_gesture(f, PN_G_RIGHT, 0);
    CHECK_INT(pn_ov(f->c), PN_OV_NONE); REQUIRE(f->sv.n_answer == 1); CHECK_STR(f->sv.answer[0].id, "cd-9"); CHECK_INT(f->sv.answer[0].key, PNE_CARD_KEY_LATER);
    f->sv.n_card = 0; pn_price_open(f->c, NULL, NULL); fake_settle(f); CHECK(!fake_gesture(f, PN_G_RIGHT, 0)); CHECK_INT(f->sv.n_answer, 1);      /* 卡已经拍过板了：nav 照平常关 */
    fake_free(f);
}

PN_TEST(odd_file)
{
    const char *bad[] = { "[]", "{\"price\":5}", "{\"price\":{}}", "{\"price\":{\"act_id\":\"../x\",\"st\":\"ok\",\"items\":[{\"id\":\"a\"}]}}",
        "{\"price\":{\"act_id\":\"ac-1\",\"st\":\"ok\",\"at\":1e300,\"items\":[{\"id\":\"../a\",\"dep\":-1e300,\"arr\":1e300,\"price_text\":\"x\"}]},\"card\":\"../../x\",\"event\":7,\"tap\":9}" };
    fake_t *f = up();
    for (size_t i = 0; i < PN_ARRAY_LEN(bad); i++) {
        doc_put(f, "st/price.json", bad[i]); fake_reboot(f); pn_price_open(f->c, NULL, NULL); fake_run(f, 61000); fake_in(f, PN_IN_PRICE_PICK, 0, 0, NULL); fake_gesture(f, PN_G_LEFT, 0);
        pn_serve_ctx_t x = pn_price_ctx(f->c); CHECK(!x.act_id[0] || pn_id_ok(x.act_id)); CHECK(!x.card_id[0] || pn_id_ok(x.card_id)); CHECK(!x.event_id[0] || pn_id_ok(x.event_id));
        f->sv.n_act = 0; fake_push_clear(f);
    }
    fake_free(f);
}

PN_TEST(wipe_and_hundred_times)
{
    fake_t *f = up(); list(f); fake_run(f, 2000); pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f);
    CHECK_INT(pn_ov(f->c), PN_OV_NONE); pn_serve_ctx_t x = pn_price_ctx(f->c); CHECK_STR(x.act_id, ""); CHECK_STR(x.card_id, ""); CHECK_STR(x.event_id, "");
    pn_ov_open(f->c, PN_OV_PRICE); fake_settle(f); CHECK_INT(V->n, 0); CHECK_STR(V->title, "还没查过机票"); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    for (int i = 0; i < 100; i++) {
        f->sv.n_act = f->sv.n_result = 0; char id[16]; snprintf(id, sizeof id, "ac-q%d", i);
        pn_price_open(f->c, "cp-1", i & 1 ? "ev-1" : "ev-2"); fake_settle(f); put(f, id, i & 1 ? "ev-1" : "ev-2", "ready", now_s(f), MU "," ZH, ""); fake_run(f, 1001);
        fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_PRICE_PICK), PNE_ACT_ST_SUCCESS, true, ""); CHECK(V->handed); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    }
    f->sv.n_act = 0; fake_run(f, 1800000); CHECK_INT(f->sv.n_act, 0);
    fake_free(f);
}

/* ==================== 手机回话的各种样子 ==================== */

PN_TEST(slow_but_alive)
{
    fake_t *f = up(); pn_price_open(f->c, "cp-1", "ev-9"); fake_settle(f); pn_act_t *a = act_last(f, PNE_RUN_PRICE_QUERY);
    for (int i = 0; i < 4; i++) { fake_run(f, 10000); act_put(f, a, PNE_ACT_ST_RUNNING, true, ""); CHECK(V->busy); }           /* 手机隔十秒说一声还在办 */
    act_put(f, a, PNE_ACT_ST_HANDED_OFF, true, "先在手机上选出发城市"); CHECK_STR(V->title, "没查到"); CHECK_STR(V->body, "先在手机上选出发城市"); CHECK_STR(V->yes.label, "再查一次");
    /* 没有推荐的：左键选第一个赶得上的 */
    put(f, "ac-p1", "ev-9", "ready", now_s(f), CZ "," ZH, ""); CHECK_STR(V->yes.label, "选第一个"); CHECK_STR(V->hint, "左键选第一个赶得上的 · 点一行选别的 · 只查询，不下单"); CHECK_STR(V->body, "");
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); a = act_last(f, PNE_RUN_PRICE_PICK); REQUIRE(a); CHECK_STR(act_arg(f, a), "f3");
    for (int i = 0; i < 4; i++) { fake_run(f, 10000); act_put(f, a, PNE_ACT_ST_RUNNING, true, ""); CHECK(V->busy); }
    put(f, "ac-p1", "ev-9", "ready", now_s(f), MU, ""); CHECK(V->busy); CHECK_INT(V->n, 2);       /* 正在打开，这时换一份列表只会添乱 */
    CHECK(!fake_gesture(f, PN_G_RIGHT, 0)); CHECK(!fake_gesture(f, PN_G_AI_DOWN, 0));              /* 右键照平常关弹层；AI 键归说话 */
    act_put(f, a, PNE_ACT_ST_UNKNOWN, false, ""); CHECK(!V->busy); CHECK_STR(V->hint, "手机没回应，去手机上看看"); CHECK_INT(f->sv.n_result, 0);
    put(f, "ac-p1", "ev-9", "handed", now_s(f), "", "\"pick\":\"f3\""); CHECK(V->handed); CHECK_INT(f->sv.n_result, 1); CHECK_STR(f->sv.result[0].text, "已在手机上打开同程");      /* 晚一点才说打开了 */
    fake_free(f);
}

/* 手机上已经没有这份结果了：再选多少次都一样，左键换成「重新查一次」 */
PN_TEST(phone_forgot_the_list)
{
    fake_t *f = up(); list(f); fake_gesture(f, PN_G_LEFT, 0); act_bad(f, act_last(f, PNE_RUN_PRICE_PICK), "stale", "这份方案已经过时了，重新查一次。");
    CHECK_STR(V->title, "价格可能变了"); CHECK_STR(V->hint, "这份方案已经过时了，重新查一次。"); CHECK_STR(V->yes.label, "重新查一次"); CHECK_INT(V->n, 3); CHECK_INT(f->sv.n_result, 0);
    fake_run(f, 2000); fake_power_cut(f, FAKE_CUT_SYNCED); pn_price_open(f->c, "cp-1", "ev-9"); fake_settle(f); CHECK(V->busy); CHECK_INT(act_n(f, PNE_RUN_PRICE_QUERY), 2);      /* 重启后也记得，再点开就是重新查 */
    fake_free(f);
}

PN_TEST(account_not_set_up)
{
    fake_t *f = up(); list(f); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); pn_price_open(f->c, "cp-2", "ev-8"); fake_settle(f);
    act_bad(f, act_last(f, PNE_RUN_PRICE_QUERY), "notConfigured", "还没填飞猪的 Key"); CHECK_STR(V->title, "没查到"); CHECK_STR(V->body, "还没填飞猪的 Key"); CHECK_STR(V->yes.label, "去手机上填");
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); pn_act_t *a = act_last(f, PNE_RUN_OPEN_PHONE); REQUIRE(a); CHECK_STR(act_arg(f, a), "setup:"); CHECK_STR(V->title, "正在手机上打开"); CHECK_INT(V->n, 0); CHECK(V->busy);      /* 上一份列表已经丢掉了，别带出来 */
    act_put(f, a, PNE_ACT_ST_FAILED, false, ""); CHECK_STR(V->body, "还没填飞猪的 Key"); CHECK_STR(V->hint, "手机没回应，去手机上看看"); CHECK_STR(V->yes.label, "去手机上填");
    fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_OPEN_PHONE), PNE_ACT_ST_HANDED_OFF, true, ""); CHECK_STR(V->body, "已在手机上打开，填好以后再查一次。"); CHECK_STR(V->yes.label, "再查一次"); CHECK_STR(V->hint, "");
    int n = act_n(f, PNE_RUN_PRICE_QUERY); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(act_n(f, PNE_RUN_PRICE_QUERY), n + 1);
    act_bad(f, act_last(f, PNE_RUN_PRICE_QUERY), "quota", "今天的额度用完了"); fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_OPEN_PHONE), PNE_ACT_ST_NEED_PHONE, true, ""); CHECK_STR(V->body, "去手机上点一下通知，填好以后再查一次。");
    fake_gesture(f, PN_G_LEFT, 0); act_bad(f, act_last(f, PNE_RUN_PRICE_QUERY), "timeout", "几家都没回话"); CHECK_STR(V->yes.label, "再查一次");       /* 别的原因：再试就是了 */
    fake_free(f);
}

PN_TEST(opened_then_said_more)
{
    fake_t *f = up(); list(f); fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_PRICE_PICK), PNE_ACT_ST_NEED_PHONE, true, ""); int d = f->sv.fx[PN_HAP_DONE];
    put(f, "ac-p1", "ev-9", "handed", now_s(f), "", "\"pick\":\"f1\",\"note\":\"航班号已复制，进去粘贴就能搜到\"");
    CHECK_STR(V->kicker, "去手机上点一下通知"); CHECK_STR(V->hint, "航班号已复制，进去粘贴就能搜到"); CHECK_INT(f->sv.fx[PN_HAP_DONE], d); CHECK_INT(f->sv.n_result, 1);       /* 他还没点通知：那句话不能冲掉，也不再振 */
    fake_free(f);
    /* 在手机上选的：照实显示，不振，不算背夹办的 */
    f = up(); list(f); d = f->sv.fx[PN_HAP_DONE]; put(f, "ac-p1", "ev-9", "handed", now_s(f), "", "\"pick\":\"f2\""); CHECK_STR(V->kicker, "已在手机上打开途牛"); CHECK_INT(f->sv.fx[PN_HAP_DONE], d); CHECK_INT(f->sv.n_result, 0);
    fake_in(f, PN_IN_PRICE_DIRECT, 0, 0, NULL); fake_in(f, PN_IN_PRICE_PICK, 0, 0, NULL); CHECK(!V->direct_only); CHECK_INT(act_n(f, PNE_RUN_PRICE_PICK), 0);      /* 已经打开了，没什么可筛、可选的 */
    CHECK(!fake_gesture(f, PN_G_RIGHT, 0)); CHECK_INT(f->sv.n_answer, 0);
    put(f, "ac-p1", "ev-9", "handed", now_s(f), "", "\"pick\":\"../x\""); CHECK_STR(V->title, "南航 CZ3501 · ¥540");                                           /* 坏的编号不认，还是原来选的 */
    fake_free(f);
}

/* 在手机上办的，背夹没见过列表：也要说得通，不能冒出空白的平台名 */
PN_TEST(opened_without_a_list)
{
    fake_t *f = up(); put(f, "ac-p1", "ev-9", "handed", now_s(f), "", "\"note\":\"选好了在那边下单\""); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    pn_price_open(f->c, "cp-1", "ev-9"); fake_settle(f); CHECK_INT(act_n(f, PNE_RUN_PRICE_QUERY), 0); CHECK(V->handed); CHECK(!V->busy); CHECK_INT(V->n, 0);
    CHECK_STR(V->kicker, "已在手机上打开"); CHECK_STR(V->title, "周五去上海"); CHECK_STR(V->body, "在手机上打开了那个平台，价格以那里为准。还没下单。"); CHECK_STR(V->hint, "选好了在那边下单"); CHECK_STR(V->yes.label, "好");
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(f->sv.n_act, 0); fake_free(f);
}

PN_TEST(not_about_this_card)
{
    fake_t *f = up(); list(f); CHECK_STR(pn_price_ctx(f->c).card_id, "cp-1"); put(f, "ac-p9", "ev-7", "ready", now_s(f), MU, ""); CHECK_STR(pn_price_ctx(f->c).card_id, ""); CHECK_STR(pn_price_ctx(f->c).event_id, "ev-7");
    fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_PRICE_PICK), PNE_ACT_ST_HANDED_OFF, true, ""); CHECK(V->handed); CHECK_INT(f->sv.n_result, 0);      /* 另一件事的结果，不写到原来那张卡上 */
    fake_free(f);
    /* 不是为哪条日程查的：打开手机时不带编号 */
    f = up(); fake_in(f, PN_IN_PRICE_DIRECT, 0, 0, NULL); pn_price_open(f->c, NULL, NULL); fake_settle(f); fake_in(f, PN_IN_PRICE_DIRECT, 0, 0, NULL); CHECK(!V->direct_only); CHECK_STR(act_last(f, PNE_RUN_PRICE_QUERY)->ref, "");
    put(f, "ac-p1", "", "empty", now_s(f), "", "\"note\":\"要等两分钟再查一次\""); CHECK_STR(V->body, "要等两分钟再查一次"); fake_run(f, 1001); fake_gesture(f, PN_G_LEFT, 0); REQUIRE(act_last(f, PNE_RUN_OPEN_PHONE)); CHECK_STR(act_arg(f, act_last(f, PNE_RUN_OPEN_PHONE)), "");
    fake_free(f);
}

PN_TEST(how_old_is_it)
{
    fake_t *f = up(); pn_price_open(f->c, "cp-1", "ev-9"); fake_settle(f); put(f, "ac-p1", "ev-9", "ready", now_s(f) - 3600, MU, ""); CHECK_STR(V->yes.label, "重新查一次");              /* 一小时前查的 */
    put(f, "ac-p2", "ev-9", "ready", now_s(f) + 7200, MU, ""); CHECK_STR(V->yes.label, "选推荐的"); fake_run(f, 601000); CHECK_STR(V->yes.label, "重新查一次");                             /* 手机的钟快：当刚才的 */
    f->epoch_ok = false; put(f, "ac-p3", "ev-9", "ready", 1795600000, MU, ""); CHECK_STR(V->yes.label, "选推荐的"); fake_run(f, 601000); CHECK_STR(V->yes.label, "重新查一次");            /* 没对过时：从收到算起 */
    fake_free(f);
}

PN_MAIN()
