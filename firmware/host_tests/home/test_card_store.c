/* 推送卡和对话的存盘：重启、两种断电、工作线程忙和卡住、闪存写不进、坏文件、清空、关机、反复开关 */
#include "home_util.h"
#define F_CARDS "st/cards.json"
#define F_DONE  "st/cards_done.json"
#define F_TALK  "st/talk.json"

/* 断电和重启后假页面栈、面板还留着，归位。推送记录也留着：要在断电之前清，开机那一刻推的才看得见 */
static void back(fake_t *f) { f->sv.sheet = PN_SHEET_MIN; fake_in(f, PN_IN_HOME, 0, 0, NULL); }

/* 按存盘的格式（带校验）放一份内容进去，绕过「校验不对」那一关，专门试内容坏的 */
static void doc(fake_t *f, const char *path, const char *txt)
{
    int l = f->cur_lane; f->cur_lane = PN_LANE_DATA; f->port.fs->mkdirs(f, PN_VOL_DATA, "st");
    CHECK_INT(pn_safe_write(&f->port, PN_VOL_DATA, path, txt, strlen(txt)), PN_OK); f->cur_lane = l;
}

static void survive(int how)
{
    fake_t *f = up(); PUT_JOIN(f); PUT_RIDE(f); PUT_PRICE(f); PUT_PLAIN(f, "c-ref", 2, AT(14, 0), 0); PUT_PLAIN(f, "c-no", 2, AT(14, 0), 0);
    PUT_PLAIN(f, "c-miss", 1, AT(14, 0), AT(14, 20));
    TO(f, 14, 26); if (OV(f)) RIGHT(f);
    pn_card_answer(f->c, "c-no", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL); pn_card_answer(f->c, "c-ref", PNE_CARD_KEY_LATER, PNE_VIA_KEY, NULL);
    pn_card_answer(f->c, "c-join", PNE_CARD_KEY_YES, PNE_VIA_KEY, NULL);
    pn_card_result(f->c, "c-join", "会议已在钉钉打开", true); fake_run(f, 30000); if (OV(f)) RIGHT(f);
    CHECK_INT(pn_card_done_today(f->c), 1); fake_run(f, 2000); int soft = f->sv.fx[PN_HAP_SOFT];
    fake_push_clear(f);
    if (how < 0) fake_reboot(f); else fake_power_cut(f, (fake_cut_t)how);
    back(f); fake_run(f, 30000);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], soft);                                        /* 提醒过的重启后不再提醒 */
    CHECK_INT(pn_card_done_today(f->c), 1); CHECK_STR(HOME(f)->card_id, "c-price"); CHECK_INT(pn_card_count(f->c), 2);
    fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); REQUIRE(BOX(f)->n == 4); CHECK_STR(BOX(f)->rows[0].id, "c-price");
    CHECK_STR(BOX(f)->rows[1].id, "c-ref"); CHECK_STR(BOX(f)->rows[2].id, "c-ride"); CHECK_STR(BOX(f)->rows[3].id, "c-miss");
    CHECK_INT(BOX(f)->rows[3].sect, 2);
    CHECK_STR(BOX(f)->done_line, "处理过 2 条 · 可回看"); fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); REQUIRE(BOX(f)->n == 2);
    CHECK_STR(BOX(f)->rows[0].sub, "会议已在钉钉打开"); CHECK_STR(BOX(f)->rows[1].id, "c-no");
    PUT_JOIN(f); CHECK(pn_card_find(f->c, "c-join") == NULL);                      /* 手机重连补发：记得已经拍过板 */
    CHECK_INT(fake_push_n(f, "card_ack"), 0);                                      /* 过期的、先放着的都不重复回 */
    pn_card_answer(f->c, "c-ref", PNE_CARD_KEY_LATER, PNE_VIA_KEY, NULL); CHECK_INT(fake_push_n(f, "card_ack"), 0);
    const pn_m_card_t *m = pn_card_find(f->c, "c-ride"); REQUIRE(m != NULL); CHECK(m->loud); CHECK_INT(m->n_chips, 2);
    CHECK_STR(m->off_text, "手机没连上，叫不了车。连上以后再按一次"); CHECK_INT(m->expire_at, AT(19, 0));
    CHECK_INT(m->yes_run, PNE_RUN_RIDE_ESTIMATE);
    fake_in(f, PN_IN_HOME, 0, 0, NULL); f->sv.fx[PN_HAP_SOFT] = 0; TO(f, 18, 10);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);       /* 没到点的照样到点提醒 */
    fake_free(f);
}
PN_TEST(reboot) { survive(-1); }
PN_TEST(power_cut_synced) { survive(FAKE_CUT_SYNCED); }
PN_TEST(power_cut_torn) { survive(FAKE_CUT_TORN); }

PN_TEST(power_cut_before_saving)
{
    for (int how = 0; how < 2; how++) {
        fake_t *f = up(); PUT_PRICE(f); fake_run(f, 2000); PUT_JOIN(f); pn_card_answer(f->c, "c-price", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL);
        fake_power_cut(f, (fake_cut_t)how); back(f);
        CHECK(pn_card_find(f->c, "c-join") == NULL); CHECK(pn_card_find(f->c, "c-price") != NULL);       /* 没来得及存的回到上一版，文件不坏 */
        PUT_JOIN(f); CHECK(pn_card_find(f->c, "c-join") != NULL); fake_run(f, 2000); CHECK(file_has(f, F_CARDS, "c-join"));
        fake_free(f);
    }
}

PN_TEST(due_while_powered_off)
{
    fake_t *f = up(); PUT_JOIN(f); fake_run(f, 2000); f->epoch = AT(14, 27) * 1000; fake_power_cut(f, FAKE_CUT_SYNCED); fake_run(f, 100);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1); CHECK(HOME(f)->has_card); fake_free(f);
    /* 关着的时候过期了：进错过的，告诉手机，不提醒 */
    f = up(); PUT_JOIN(f); fake_run(f, 2000); f->epoch = AT(14, 45) * 1000; fake_power_cut(f, FAKE_CUT_SYNCED); fake_run(f, 20000);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 0); ACK_IS(f, -1, "c-join", "expire", "auto"); CHECK_INT(pn_card_count(f->c), 0); fake_free(f);
    /* 关着过了零点：昨天的数清掉。没对上时之前先不清 */
    f = up(); PUT_PRICE(f); PUT_PLAIN(f, "c-m", 1, AT(14, 0), AT(14, 6)); pn_card_result(f->c, "c-price", NULL, true); TO(f, 14, 7);
    f->epoch = (AT(8, 0) + 86400) * 1000; f->epoch_ok = false; fake_power_cut(f, FAKE_CUT_SYNCED); fake_run(f, 5000);
    CHECK_INT(pn_card_done_today(f->c), 1); fake_time(f, 2026, 11, 27, 8, 1); CHECK_INT(pn_card_done_today(f->c), 0);
    CHECK(pn_card_find(f->c, "c-m") == NULL);
    fake_free(f);
    /* 昨天什么都没办、只错过了一件：第二天开机也不再列，但要告诉手机 */
    f = up(); PUT_JOIN(f); fake_run(f, 2000); f->epoch = (AT(8, 0) + 86400) * 1000; fake_power_cut(f, FAKE_CUT_SYNCED); fake_run(f, 100);
    CHECK(pn_card_find(f->c, "c-join") == NULL); CHECK_INT(fake_push_n(f, "card_ack"), 1); ACK_IS(f, 0, "c-join", "expire", "auto");
    /* 正好 0 点过期的，算前一天的 */
    PUT_PLAIN(f, "c-mid", 1, AT(20, 0) + 86400, AT(24, 0) + 86400); fake_time(f, 2026, 11, 27, 23, 59); CHECK(pn_card_find(f->c, "c-mid") != NULL);
    fake_run(f, 61000); CHECK(pn_card_find(f->c, "c-mid") == NULL);
    fake_free(f);
}

/* 每样东西都记得：谁出的卡、先放着没有、报过过期没有，已处理的每一栏 */
PN_TEST(everything_is_remembered)
{
    fake_t *f = up(); pn_m_card_t m = own("ck-1", PNE_CARD_KIND_INFO, AT(14, 0), "", "看看", "知道了"); pn_card_put(f->c, &m);
    PUT_PLAIN(f, "c-a", 1, AT(14, 0), 0); PUT_PLAIN(f, "c-x", 1, AT(14, 0), AT(14, 6)); PUT_RIDE(f); PUT_JOIN(f); fake_run(f, 2000);
    pn_card_answer(f->c, "c-a", PNE_CARD_KEY_LATER, PNE_VIA_KEY, NULL); TO(f, 14, 25); fake_run(f, 2000);
    pn_card_answer(f->c, "c-ride", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL); pn_card_answer(f->c, "c-join", PNE_CARD_KEY_YES, PNE_VIA_KEY, NULL);
    fake_run(f, 2000);
    pn_card_result(f->c, "c-join", "正在等手机", true); fake_run(f, 2000);
    fake_push_clear(f); fake_power_cut(f, FAKE_CUT_SYNCED); back(f); fake_run(f, 2000); CHECK_INT(fake_push_n(f, "card_ack"), 0);
    /* 在办的 */
    const char *e; cJSON *r = fake_rpc(f, "card_list", NULL, &e); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(r, "ids")), 1);
    cJSON_Delete(r);      /* 背夹自己的不报给手机 */
    CHECK_STR(HOME(f)->card_id, "ck-1"); CHECK_INT(pn_card_count(f->c), 2);          /* c-a 先放着了，排在后面 */
    pn_card_answer(f->c, "ck-1", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL); CHECK_INT(fake_push_n(f, "card_ack"), 0);
    RPC_ERR(f, "card_put", card_js("ck-1", "info", 1, AT(14, 0), 0, 9, PLAIN_KEYS), "bad_field:card");
    /* 已处理的 */
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); REQUIRE(BOX(f)->n == 3); const pn_inbox_row_t *w = &BOX(f)->rows[1];
    CHECK_STR(w->id, "c-join"); CHECK_STR(w->title, "产品评审 5 分钟后开始"); CHECK_STR(w->sub, "正在等手机"); CHECK_INT(w->icon, PN_IC_VIDEO);
    CHECK_INT(w->tone, PN_TONE_T2); CHECK_INT(BOX(f)->rows[2].tone, PN_TONE_T3);
    pn_card_result(f->c, "c-join", NULL, true); fake_settle(f); CHECK_STR(w->sub, "会议已在钉钉打开"); CHECK_INT(pn_card_done_today(f->c), 1);
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-ride"); CHECK_INT(f->sv.n_ride_open, 1); CHECK_STR(f->sv.open_event, "ev-1900"); pn_ov_close(f->c);
    PUT(f, "c-join", "join", 0, AT(14, 25) + 86400, AT(14, 40) + 86400, 1, JOIN_KEYS);
    CHECK(pn_card_find(f->c, "c-join") == NULL);      /* 版本没变 */
    PUT(f, "c-ride", "ride", 1, AT(18, 30), AT(19, 0), 2, RIDE_KEYS);
    CHECK(pn_card_find(f->c, "c-ride") == NULL);                        /* 今天说过不用了 */
    m.show_at = AT(15, 0); CHECK_INT(pn_card_put(f->c, &m), PN_E_STATE);
    fake_free(f);
}

/* 没连手机时在背夹自己的入会卡上按过「知道了」，断了电，手机的卡才到：记得他按过，安静地放回去，不再响 */
PN_TEST(knew_it_before_the_power_cut)
{
    fake_t *f = up(); phone(f, false); pn_m_card_t m = own("ck-1430", PNE_CARD_KIND_JOIN, AT(14, 25), "ev-1430", "知道了", ""); m.expire_at = AT(14, 40);
    pn_card_put(f->c, &m); TO(f, 14, 25); fake_run(f, 1000); LEFT(f); CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1); fake_run(f, 2000);
    fake_power_cut(f, FAKE_CUT_SYNCED); back(f); phone(f, true); PUT_JOIN(f); fake_run(f, 10000);
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1); CHECK_STR(HOME(f)->card_id, "c-join"); CHECK_STR(HOME(f)->yes.label, "加入会议");
    fake_free(f);
}

/* 两个文件不是同一刻写的，断电正好卡在中间，同一张卡两边都有 */
PN_TEST(files_out_of_step)
{
    static const struct { unsigned rev, done_rev; int show, done_show; bool waits; } T[] = {
        { 1, 1, 0, 0, false }, { 1, 2, 60, 0, false }, { 2, 1, 0, 0, true }, { 1, 1, 60, 0, true }, { 1, 1, 0, 60, false },
    };
    for (int n = 0; n < 2 * (int)PN_ARRAY_LEN(T); n++) {                          /* 排在「已处理」第一条、第二条各来一遍 */
        int i = n / 2; char buf[2000], one[300]; const char *card = card_js("c-1", "info", 1, AT(14, 0) + T[i].show, 0, T[i].rev, PLAIN_KEYS);
        static const char other[] = "{\"id\":\"c-0\",\"title\":\"别的\",\"text\":\"好\",\"kind\":\"info\",\"key\":\"yes\",\"rev\":1}";
        fake_t *f = fake_new(NULL); snprintf(buf, sizeof buf, "{\"cards\":[%.*s]}", (int)strlen(card) - 9, card + 8); doc(f, F_CARDS, buf);
        snprintf(one, sizeof one, "{\"id\":\"c-1\",\"title\":\"有件事\",\"text\":\"好\",\"kind\":\"info\",\"key\":\"yes\",\"rev\":%u,\"show_at\":%lld}", T[i].done_rev, AT(14, 0) + T[i].done_show);
        snprintf(buf, sizeof buf, "{\"done\":[%s,%s]}", n % 2 ? one : other, n % 2 ? other : one);
        doc(f, F_DONE, buf); fake_boot(f, PN_BOOT_POWER_ON);
        CHECK_INT(pn_card_count(f->c), T[i].waits); fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); CHECK_INT(BOX(f)->n, T[i].waits ? 1 : 2);
        CHECK_INT(f->n_err, 0);
        fake_free(f);
    }
}

PN_TEST(more_in_the_file_than_fits)
{
    static char a[60000], b[12000]; int n = snprintf(a, sizeof a, "{\"cards\":["), k = snprintf(b, sizeof b, "{\"done\":["); char id[16];
    for (int i = 0; i < 40; i++) {
        snprintf(id, sizeof id, "c-%02d", i); const char *card = card_js(id, "info", 1, AT(14, 0), 0, 1, PLAIN_KEYS);
        n += snprintf(a + n, sizeof a - (size_t)n, "%s%.*s", i ? "," : "", (int)strlen(card) - 9, card + 8);
        k += snprintf(b + k, sizeof b - (size_t)k, "%s{\"id\":\"d-%02d\",\"title\":\"x\",\"text\":\"好\",\"kind\":\"info\",\"key\":\"no\",\"rev\":1}", i ? "," : "", i);
    }
    snprintf(a + n, sizeof a - (size_t)n, "]}"); snprintf(b + k, sizeof b - (size_t)k, "]}");
    fake_t *f = fake_new(NULL); doc(f, F_CARDS, a); doc(f, F_DONE, b); fake_boot(f, PN_BOOT_POWER_ON); CHECK_INT(pn_card_count(f->c), PN_MAX_CARDS);
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); CHECK_INT(BOX(f)->n, CARD_DONE_MAX);
    pn_card_answer(f->c, "c-00", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL); fake_settle(f); CHECK_INT(BOX(f)->n, CARD_DONE_MAX);
    CHECK_STR(BOX(f)->rows[0].id, "c-00");
    fake_free(f);
}

PN_TEST(busy_and_stuck_worker)
{
    fake_t *f = up(); f->lane[PN_LANE_DATA].again = 3; PUT_JOIN(f);
    RPC_OK(f, "talk_put", "{\"items\":[{\"id\":\"t-1\",\"at\":0,\"who\":\"ai\",\"text\":\"你好\"}]}"); fake_run(f, 60000);
    CHECK(file_has(f, F_CARDS, "c-join")); CHECK(file_has(f, F_TALK, "你好"));
    f->lane[PN_LANE_DATA].hold = true; PUT_PRICE(f); fake_run(f, 5000); PUT_RIDE(f); TO(f, 14, 25); fake_run(f, 1000);
    CHECK(!file_has(f, F_CARDS, "c-ride")); CHECK_INT(pn_card_count(f->c), 2); CHECK(HOME(f)->has_card);      /* 存不进去不影响用 */
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 10000); CHECK(file_has(f, F_CARDS, "c-ride")); CHECK(file_has(f, F_CARDS, "c-price"));
    fake_free(f);
}

PN_TEST(flash_write_fails)
{
    fake_t *f = up(); fake_fs_fail(f, PN_VOL_DATA, FK_WRITE, 0, 2, PN_E_IO, false); PUT_JOIN(f); fake_run(f, 60000);
    CHECK(file_has(f, F_CARDS, "c-join"));
    fake_reboot(f); CHECK(pn_card_find(f->c, "c-join") != NULL);
    fake_free(f);
}

PN_TEST(garbage_files)
{
    static const char *G[] = { "", "{", "null", "[]", "{\"cards\":7,\"done\":\"x\",\"items\":{}}",
        "{\"cards\":[1,null,{},{\"id\":\"x\"}],\"done\":[1,null,{}],\"items\":[1,null,{}],\"count\":-5,\"day\":\"x\"}",
        "{\"count\":1e300,\"day\":1e300}" };
    for (int i = 0; i < (int)PN_ARRAY_LEN(G); i++) {
        fake_t *f = fake_new(NULL); doc(f, F_CARDS, G[i]); doc(f, F_DONE, G[i]); doc(f, F_TALK, G[i]);
        fake_boot(f, PN_BOOT_POWER_ON); CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(pn_card_done_today(f->c), 0); CHECK_INT(HOME(f)->n_talk, 0);
        PUT_PRICE(f); CHECK_INT(pn_card_count(f->c), 1); fake_run(f, 2000); CHECK(file_has(f, F_CARDS, "c-price")); fake_free(f);
    }
    /* 好的留下，坏的、重复的丢掉。对话也一样 */
    const char *card = card_js("c-1", "info", 1, AT(14, 0), 0, 1, PLAIN_KEYS); char buf[6000]; int n = (int)strlen(card) - 1;
    snprintf(buf, sizeof buf, "{\"cards\":[%.*s,%.*s,{\"id\":\"a/b\",\"kind\":\"info\",\"pri\":1,\"show_at\":0,\"expire_at\":0,\"rev\":1,%s}]}", n - 8, card + 8, n - 8, card + 8, PLAIN_KEYS);
    fake_t *f = fake_new(NULL); doc(f, F_CARDS, buf);
    doc(f, F_TALK, "{\"items\":[{\"id\":\"a b\",\"at\":0,\"who\":\"ai\",\"text\":\"编号不对\"},{\"id\":\"t-1\",\"at\":0,\"who\":\"ai\",\"text\":\"好的\"},{\"id\":\"t-2\",\"who\":\"ai\"}]}");
    fake_boot(f, PN_BOOT_POWER_ON); CHECK_INT(pn_card_count(f->c), 1); CHECK_INT(HOME(f)->n_talk, 1); CHECK_STR(HOME(f)->talk[0].text, "好的");
    REQUIRE(pn_card_top(f->c) != NULL); CHECK_STR(pn_card_top(f->c)->id, "c-1");
    fake_free(f);
    /* 校验不对的整份不要，照常开机 */
    f = fake_new(NULL); fake_fs_put(f, PN_VOL_DATA, F_CARDS, buf, strlen(buf)); fake_boot(f, PN_BOOT_POWER_ON); CHECK_INT(pn_card_count(f->c), 0);
    CHECK_INT(f->n_err, 1);
    fake_free(f);
}

PN_TEST(wipe_leaves_nothing)
{
    fake_t *f = up(); PUT_JOIN(f); PUT_PRICE(f); PUT_RIDE(f); fake_run(f, 1000);
    RPC_OK(f, "talk_put", "{\"items\":[{\"id\":\"t-1\",\"at\":1795673100,\"who\":\"ai\",\"text\":\"明天 10 点见王敏\"}]}");
    pn_card_result(f->c, "c-price", "已在飞猪打开", true); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-ride"); fake_in(f, PN_IN_CHIP, 0, 0, NULL); CHECK_INT(OV(f), PN_OV_CARD);
    pn_talk_voice(f->c, 1, "帮我"); fake_run(f, 2000); CHECK(file_has(f, F_TALK, "王敏"));
    PUT_PLAIN(f, "c-last", 1, AT(14, 0), 0);                                       /* 正等着存 */
    f->sv.bound = false; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); pn_store_wipe(f->c); fake_run(f, 5000);
    card_t *s = pn_state(f->c, &pn_mod_card); s->chip.gen = 0; static const card_t zero; CHECK(!memcmp(s, &zero, sizeof zero)); CHECK_INT(OV(f), PN_OV_NONE);
    CHECK_INT(HOME(f)->n_talk, 0); CHECK_INT(HOME(f)->voice, 0); CHECK_STR(HOME(f)->heard, ""); CHECK(!HOME(f)->has_card);
    CHECK_HAS(HOME(f)->info, "还没绑定手机");
    CHECK_INT(fake_push_n(f, "card_ack"), 1); fake_push_ack(f, "card_ack", 0, PN_E_LINK);      /* 清空前推出去的条件，晚到的回话不起作用 */
    fake_time(f, 2026, 11, 27, 9, 0); fake_run(f, 3600000);
    CHECK(!fake_fs_has(f, PN_VOL_DATA, F_CARDS)); CHECK(!fake_fs_has(f, PN_VOL_DATA, F_DONE)); CHECK(!fake_fs_has(f, PN_VOL_DATA, F_TALK));
    CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);
    /* 换个人绑上，从头来 */
    f->sv.bound = true; pn_bus(f->c, PN_BUS_BOUND, 1, NULL); fake_settle(f); CHECK_INT(pn_card_done_today(f->c), 0);
    CHECK_STR(HOME(f)->meta, "往上拉看今天的对话");
    PUT(f, "c-price", "price", 1, AT(9, 0) + 86400, 0, 1, PRICE_KEYS); CHECK_INT(pn_card_count(f->c), 1); fake_run(f, 2000);
    CHECK(file_has(f, F_CARDS, "c-price"));
    pn_card_result(f->c, "c-price", NULL, true); CHECK_INT(pn_card_done_today(f->c), 1); fake_time(f, 2026, 11, 28, 0, 1);
    CHECK_INT(pn_card_done_today(f->c), 0);      /* 清空以后也记得今天是哪天 */
    fake_free(f);
}

static bool model_has(fake_t *f, const char *what)                                /* 整块画面数据的内存里还有没有这几个字 */
{
    const char *m = (const char *)pn_model(f->c); size_t k = strlen(what);
    for (size_t i = 0; i + k <= sizeof(pn_model_t); i++) if (!memcmp(m + i, what, k)) return true;
    return false;
}

/* 没开着的页也不能还留着上一位的标题、姓名、说过的话：内存里有，截屏和导出诊断时就可能带出去 */
PN_TEST(wipe_clears_the_screens_too)
{
    static const char *const MINE[] = { "产品评审", "鹿港小镇", "王敏", "明天 10 点见", "帮我叫", "已在飞猪打开" };
    fake_t *f = up(); pn_m_event_t *e = &f->sv.ev[0]; f->sv.n_ev = 1;
    PN_COPY(e->id, "ev-1430"); PN_COPY(e->title, "产品评审"); e->start = AT(14, 30); e->end = AT(15, 30); e->kind = PNE_EVENT_KIND_ONLINE;
    RPC_OK(f, "talk_put", "{\"items\":[{\"id\":\"t-1\",\"at\":1795673100,\"who\":\"ai\",\"text\":\"明天 10 点见\"}]}"); pn_talk_voice(f->c, 1, "帮我叫");
    PUT_PRICE(f); pn_card_result(f->c, "c-price", "已在飞猪打开", true); PUT_JOIN(f); PUT(f, "c-ride", "ride", 1, AT(14, 0), AT(19, 0), 1, RIDE_KEYS); fake_run(f, 1000);
    fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-ride"); fake_run(f, 200); pn_ov_close(f->c); fake_in(f, PN_IN_GO, PN_PG_APPS, 0, NULL); fake_run(f, 200);
    fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); fake_run(f, 200); CHECK_INT(BOX(f)->n, 2);
    fake_in(f, PN_IN_GO, PN_PG_INBOX_DONE, 0, NULL); fake_run(f, 200); CHECK_INT(BOX(f)->n, 1); CHECK(LIST(f)->n > 0); CHECK_STR(CARD(f)->id, "c-ride");
    for (size_t i = 0; i < PN_ARRAY_LEN(MINE); i++) if (!model_has(f, MINE[i])) fake_bad(f, "清空前就没有：%s", MINE[i]);       /* 先确认真的都在，不然后面白查 */
    fake_in(f, PN_IN_GO, PN_PG_SETTINGS, 0, NULL); f->sv.bound = false; f->sv.n_ev = 0; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f);
    for (size_t i = 0; i < PN_ARRAY_LEN(MINE); i++) if (model_has(f, MINE[i])) fake_bad(f, "清空后还留着：%s", MINE[i]);
    CHECK_INT(LIST(f)->n, 0); CHECK_INT(BOX(f)->n, 0); CHECK_STR(CARD(f)->id, "");
    fake_free(f);
}

/* 清空要走好几步，别的模块收尾时晚到的一张卡、一句话，也不能留给下一位 */
PN_TEST(nothing_new_during_a_wipe)
{
    fake_t *f = up(); f->sv.wiping = true; f->sv.bound = false; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f);
    pn_m_card_t m = own("rm-td-1", PNE_CARD_KIND_TODO, AT(14, 0), "td-1", "完成", "晚点再说"); CHECK_INT(pn_card_put(f->c, &m), PN_E_STATE);
    pn_talk_add(f->c, PNE_TALK_WHO_SYS, NULL, "明天 10 点见王敏", NULL); pn_talk_voice(f->c, 2, "帮我叫"); fake_run(f, 2000);
    CHECK(!fake_fs_has(f, PN_VOL_DATA, F_CARDS)); CHECK(!fake_fs_has(f, PN_VOL_DATA, F_TALK));
    f->sv.wiping = false; f->sv.bound = true; pn_bus(f->c, PN_BUS_BOUND, 1, NULL); fake_run(f, 2000);
    CHECK_INT(pn_card_count(f->c), 0); CHECK_INT(HOME(f)->n_talk, 0); CHECK_INT(HOME(f)->voice, 0); CHECK_STR(HOME(f)->heard, "");
    CHECK_INT(pn_card_put(f->c, &m), PN_OK); pn_talk_add(f->c, PNE_TALK_WHO_SYS, NULL, "绑好了", NULL); fake_settle(f); CHECK_INT(HOME(f)->n_talk, 1); CHECK_INT(pn_card_count(f->c), 1);
    fake_free(f);
}

/* 清空时正等着手机改条件、正显示着一句说明：定时器要停干净，晚到的回话不能算到下一位用户头上 */
PN_TEST(wipe_while_waiting)
{
    fake_t *f = up(); PUT_RIDE(f); PUT_PRICE(f); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-ride"); fake_run(f, 2000); phone(f, false);
    pn_card_answer(f->c, "c-price", PNE_CARD_KEY_YES, PNE_VIA_TOUCH, NULL); phone(f, true);
    const card_t *s = pn_state(f->c, &pn_mod_card); fake_run(f, 1000); fake_in(f, PN_IN_CHIP, 0, 0, NULL); CHECK(s->t_chip.on); CHECK(s->t_note.on);
    CHECK(s->t_pump.on); int n = fake_push_n(f, "card_ack");
    pn_ov_close(f->c); fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); CHECK(BOX(f)->n > 0);
    pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); pn_store_wipe(f->c); CHECK_INT(BOX(f)->n, 0); CHECK_STR(BOX(f)->empty, "现在没有要你决定的事"); CHECK(!s->t_chip.on); CHECK(!s->t_note.on);
    CHECK(!s->t_pump.on);
    fake_in(f, PN_IN_HOME, 0, 0, NULL); PUT_RIDE(f); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-ride"); fake_run(f, 1000);
    fake_in(f, PN_IN_CHIP, 1, 0, NULL); CHECK(CARD(f)->chips[1].sel);
    fake_push_ack(f, "card_ack", n - 1, PN_E_LINK); CHECK(CARD(f)->chips[1].sel); fake_run(f, 3100); CHECK(!CARD(f)->chips[1].sel);
    fake_free(f);
}

PN_TEST(power_off_stops_timers)
{
    fake_t *f = up(); PUT_JOIN(f); PUT_PRICE(f); pn_card_answer(f->c, "c-price", PNE_CARD_KEY_LATER, PNE_VIA_KEY, NULL); fake_settle(f);
    pn_bus(f->c, PN_BUS_POWER_OFF, 0, NULL); fake_settle(f); CHECK(file_has(f, F_CARDS, "c-join"));      /* 没等 800 ms 就关：也存下了 */
    const card_t *s = pn_state(f->c, &pn_mod_card); CHECK(!s->t_pump.on); CHECK(!s->t_chip.on); CHECK(!s->t_note.on); CHECK_INT(f->sv.n_settling, 0);
    fake_free(f);
}

PN_TEST(hundred_rounds)
{
    fake_t *f = up(); f->sv.sheet = PN_SHEET_MID; fake_run(f, 2000);
    for (int i = 0; i < 100; i++) {
        PUT(f, "c-loop", "ride", 1, 0, 0, (unsigned)(i * 3 + 1), RIDE_KEYS); fake_run(f, 1000); fake_in(f, PN_IN_CARD_OPEN, 0, 0, "c-loop");
        fake_in(f, PN_IN_CHIP, i & 1, 0, NULL);
        if (i % 3 == 0) phone(f, false); else if (i % 3 == 1) fake_run(f, 3100); else PUT(f, "c-loop", "ride", 1, 0, 0, (unsigned)(i * 3 + 2), RIDE_KEYS);
        phone(f, true); fake_run(f, 1000); RIGHT(f); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(pn_card_count(f->c), 1);
        fake_in(f, PN_IN_GO, PN_PG_INBOX, 0, NULL); fake_in(f, PN_IN_HOME, 0, 0, NULL);
        RPC_OK(f, "card_del", "{\"id\":\"c-loop\"}"); CHECK_INT(pn_card_count(f->c), 0); fake_push_clear(f); f->sv.n_trace = 0; f->sv.n_act = 0;
    }
    fake_run(f, 10000);
    const card_t *s = pn_state(f->c, &pn_mod_card); CHECK(!s->t_pump.on); CHECK(!s->t_chip.on); CHECK(!s->t_note.on); CHECK(!s->chip.on);
    CHECK_INT(s->n_done, 0);
    for (int i = 0; i < PN_MAX_CARDS; i++) CHECK(!s->k[i].used);
    CHECK_INT(f->n_err, 0); CHECK_INT(f->open_files, 0); CHECK_STR(HOME(f)->info, "今天没别的事了，有事我再叫你");
    CHECK(pn_next_due(f->c) - pn_now(f->c) > 10000);      /* 只剩每分钟那一下 */
    fake_free(f);
}

PN_TEST(ack_cannot_be_kept)
{
    fake_t *f = up(); PUT_PRICE(f);
    while (f->sv.n_push < (int)PN_ARRAY_LEN(f->sv.push)) pn_push(f->c, cJSON_CreateObject(), PN_PUSH_KEEP, NULL, NULL);
    int v = f->violations; pn_card_answer(f->c, "c-price", PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL); fake_settle(f); CHECK_INT(f->n_err, 1);
    f->violations = v;      /* 发件箱满了：记一笔错误日志，该办的照办 */
    CHECK_INT(pn_card_count(f->c), 0); CHECK(strstr(f->last_err, "周五") == NULL);
    fake_free(f);
}
PN_MAIN()
