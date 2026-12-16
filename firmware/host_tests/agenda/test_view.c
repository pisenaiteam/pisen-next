/* 「我的」页和操作面板：排得对不对，写的字对不对，点了办没办 */
#include "agenda_t.h"

/* 换掉假服务里那个总能录上的 */
static int g_rec_err;
int pn_rec_start(pn_core_t *c, const char *title, const char *event, uint8_t via)
{
    fake_sv_t *s = &fake_of(c)->sv; (void)via;
    if (g_rec_err) return g_rec_err;
    s->n_rec_start++; s->rec_on = true; PN_COPY(s->rec_id, "rc-fake"); PN_COPY(s->last_rec_title, title); PN_COPY(s->last_rec_event, event);
    pn_bus(c, PN_BUS_REC, 1, s->rec_id);
    return PN_OK;
}

static const cJSON *act_do(fake_t *f, int nth) { return fake_push(f, "act_do", nth); }

/* ==================== 一天 ==================== */

static fake_t *thursday(void)
{
    fake_t *f = up_page();
    CHECK_STR(CAL(f, 3, LIST(ev_("ev-1", "晨会", AT(9, 30), 15, ""), ev_("ev-2", "复盘", AT(14, 0), 60, "\"place\":\"3 楼 305\""), ev_("ev-3", "产品评审", AT(14, 30), 60, "\"join\":true,\"kind\":\"online\",\"who\":\"李娜\",\"people\":6"),
        ev_("ev-4", "晚饭", AT(19, 0), 120, "\"place\":\"鹿港小镇\",\"kind\":\"place\",\"ride\":true"), ev_("ev-5", "团建日", AT(0, 0), 1440, "\"all_day\":true"), ev_("ev-6", "对账", AT(16, 0), 30, "\"cancelled\":true"),
        ev_("ev-7", "供应商来访", AT(17, 0), 60, "\"resp\":\"declined\",\"join\":true"), ev_("ev-8", "明天的会", AT(10, 0) + DAY_S, 60, "\"join\":true"))), "ok");
    CHECK_STR(TODO(f, 3, LIST(td_("td-1", "发方案给王敏", "\"due\":1795669200,\"src\":{\"type\":\"dingtalk\",\"who\":\"王敏\"}"), td_("td-2", "交报销", "\"due\":1795600800"), td_("td-3", "写周报", "\"due\":1795622400,\"all_day\":true,\"repeat\":\"weekly\""),
        td_("td-4", "买咖啡豆", "\"src\":{\"type\":\"voice\"}"), td_("td-5", "明天的事", "\"due\":1795743000"), td_("td-6", "订蛋糕", "\"pri\":1"), td_("td-7", "回邮件", "\"state\":\"done\",\"done_at\":1795660000"))), "ok");
    return f;
}

PN_TEST(order_of_a_day)
{
    fake_t *f = thursday(); const pn_agenda_vm_t *v = PAGE(f);
    static const char *const WANT[] = { "td-2", "ev-5", "td-3", "ev-1", "td-1", "ev-2", "ev-3", "ev-6", "ev-7", "ev-4", "td-6", "td-4" };
    CHECK_INT(v->n, PN_ARRAY_LEN(WANT)); CHECK_INT(v->n_total, PN_ARRAY_LEN(WANT));
    for (int i = 0; i < v->n && i < (int)PN_ARRAY_LEN(WANT); i++) CHECK_STR(v->rows[i].id, WANT[i]);
    for (int i = 0; i < v->n; i++) CHECK_INT(v->rows[i].now_line_before, !strcmp(v->rows[i].id, "ev-3"));       /* 现在线：第一条还没到点的前面 */
    CHECK_STR(v->count, "5 件待办 · 6 个日程"); CHECK_STR(v->now_text, "现在 14:05"); CHECK_STR(v->synced, "");
    CHECK_STR(row(f, "td-2")->time, "昨天"); CHECK_INT(row(f, "td-2")->tone, PN_TONE_T3); CHECK_STR(row(f, "td-2")->late, "已过 20 小时"); CHECK(row(f, "td-2")->past);
    CHECK_STR(row(f, "ev-5")->time, "全天"); CHECK_INT(row(f, "ev-5")->tone, PN_TONE_T1); CHECK_STR(row(f, "ev-5")->late, "");
    CHECK_STR(row(f, "td-3")->time, "今天"); CHECK_STR(row(f, "td-3")->sub, "每周"); CHECK(!row(f, "td-3")->past);
    CHECK_STR(row(f, "ev-1")->time, "09:30"); CHECK_INT(row(f, "ev-1")->tone, PN_TONE_T3); CHECK(row(f, "ev-1")->past); CHECK_STR(row(f, "ev-1")->act, "");
    CHECK_STR(row(f, "td-1")->time, "13:00"); CHECK_STR(row(f, "td-1")->late, "已过 1 小时 5 分"); CHECK_STR(row(f, "td-1")->sub, "王敏在钉钉上发来的"); CHECK_STR(row(f, "td-1")->src, "钉钉");
    CHECK_INT(row(f, "ev-2")->tone, PN_TONE_ACCENT); CHECK_STR(row(f, "ev-2")->late, "进行中"); CHECK_STR(row(f, "ev-2")->sub, "3 楼 305"); CHECK_STR(row(f, "ev-2")->act, "听记");
    CHECK_STR(row(f, "ev-3")->sub, "线上会议 · 李娜发起 · 6 人"); CHECK_STR(row(f, "ev-3")->act, "入会"); CHECK_INT(row(f, "ev-3")->icon, PN_IC_VIDEO);
    CHECK_STR(row(f, "ev-6")->sub, "已取消"); CHECK_INT(row(f, "ev-6")->tone, PN_TONE_T3); CHECK_STR(row(f, "ev-6")->act, "");
    CHECK_HAS(row(f, "ev-7")->sub, "已回绝"); CHECK_STR(row(f, "ev-7")->act, "");                 /* 回绝了的，行上不催他入会 */
    CHECK_STR(row(f, "ev-4")->act, "叫车"); CHECK_INT(row(f, "ev-4")->icon, PN_IC_CAR);
    CHECK(row(f, "td-6")->important); CHECK_STR(row(f, "td-6")->time, "随时"); CHECK_STR(row(f, "td-4")->sub, "你说的，助理记下的"); CHECK_STR(row(f, "td-4")->src, "语音");
    CHECK(row(f, "td-4")->is_todo); CHECK(!row(f, "ev-4")->is_todo);
    CHECK_INT(v->n_done, 1); CHECK_STR(v->done[0].title, "回邮件");
    fake_free(f);
}

PN_TEST(week_strip)
{
    fake_t *f = thursday(); const pn_agenda_vm_t *v = PAGE(f);
    static const char *const WD[] = { "一", "二", "三", "四", "五", "六", "日" }, *const DD[] = { "23", "24", "25", "26", "27", "28", "29" };
    for (int i = 0; i < 7; i++) { CHECK_STR(v->week[i].wd, WD[i]); CHECK_STR(v->week[i].dd, DD[i]); CHECK_INT(v->week[i].off, i - 3); CHECK_INT(v->week[i].dot, i == 3 || i == 4); }
    fake_in(f, PN_IN_DAY, 1, 0, NULL);
    CHECK_INT(v->day, 1); CHECK_INT(v->n, 2); CHECK_STR(v->rows[0].id, "td-5"); CHECK_STR(v->rows[0].time, "09:30"); CHECK_STR(v->rows[1].id, "ev-8"); CHECK_STR(v->now_text, "");
    CHECK_STR(v->count, "1 件待办 · 1 个日程"); CHECK_INT(v->n_done, 0);
    for (int i = 0; i < v->n; i++) CHECK(!v->rows[i].now_line_before);
    fake_in(f, PN_IN_DAY, -1, 0, NULL); CHECK_INT(v->n, 1); CHECK_STR(v->rows[0].id, "td-2"); CHECK_STR(v->rows[0].time, "18:00"); CHECK_INT(v->rows[0].tone, PN_TONE_T3);      /* 昨天该办没办的：昨天那页在原来的钟点上，今天那页在最前面 */
    fake_in(f, PN_IN_DAY, -2, 0, NULL); CHECK_INT(v->n, 0); CHECK_STR(v->empty, "这天没有安排"); fake_in(f, PN_IN_DAY, -1, 0, NULL);
    fake_in(f, PN_IN_DAY, 4, 0, NULL); CHECK_INT(v->day, -1); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);   /* 出了这一周 */
    fake_in(f, PN_IN_DAY, -4, 0, NULL); CHECK_INT(v->day, -1);
    fake_in(f, PN_IN_DAY, 1 << 30, 0, NULL); CHECK_INT(v->day, -1);
    fake_free(f);
}

PN_TEST(minutes_go_by)
{
    fake_t *f = thursday();
    TO(f, AT(14, 31) + 1);
    CHECK(!row(f, "ev-3")->now_line_before); CHECK(row(f, "ev-6")->now_line_before); CHECK_STR(PAGE(f)->now_text, "现在 14:31");
    CHECK_STR(row(f, "ev-3")->late, "进行中"); CHECK_STR(row(f, "ev-3")->act, "入会");
    TO(f, AT(14, 41)); CHECK_STR(row(f, "ev-3")->act, "听记");               /* 开了十分钟，多半已经进去了 */
    TO(f, AT(19, 5)); CHECK(row(f, "td-6")->now_line_before); CHECK_STR(row(f, "ev-4")->act, "导航");         /* 到点了就不再叫车 */
    CHECK(row(f, "ev-3")->past); CHECK_STR(row(f, "ev-3")->act, "");
    /* 只剩办过的：线画在最后，哪一行前面都没有 */
    CHECK_STR(TODO(f, 4, ""), "ok");
    for (int i = 0; i < PAGE(f)->n; i++) CHECK(!PAGE(f)->rows[i].now_line_before);
    CHECK_STR(PAGE(f)->now_text, "现在 19:05");
    fake_free(f);
}

PN_TEST(midnight)
{
    fake_t *f = thursday();
    TO(f, AT(23, 58)); fake_in(f, PN_IN_DAY, 1, 0, NULL);
    fake_run(f, 180000);
    CHECK_INT(PAGE(f)->day, 0);                                              /* 正看着的「明天」就是今天了 */
    CHECK_STR(PAGE(f)->now_text, "现在 00:01"); CHECK_INT(PAGE(f)->week[4].off, 0); CHECK(at_row(f, "ev-8") >= 0); CHECK(at_row(f, "td-5") >= 0);
    CHECK_STR(row(f, "td-1")->time, "昨天"); CHECK_STR(row(f, "td-2")->time, "周三"); CHECK_STR(row(f, "td-3")->time, "昨天"); CHECK_STR(row(f, "td-3")->late, "已过 1 天");
    CHECK_INT(PAGE(f)->n_done, 0);
    fake_free(f);
}

/* 跨零点的、好几天的、一周前过期的 */
PN_TEST(edges_of_a_day)
{
    fake_t *f = up_page();
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-1", "红眼航班", AT(22, 0) - DAY_S, 300, "\"kind\":\"travel\""), ev_("ev-2", "展会", AT(9, 0) - DAY_S, 60 * 24 * 3, ""), ev_("ev-3", "昨晚的", AT(20, 0) - DAY_S, 240, ""))), "ok");
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "九天前", "\"due\":1794873600"), td_("td-2", "六天前", "\"due\":1795132800"))), "ok");
    CHECK_INT(at_row(f, "ev-3"), -1);                                       /* 正好零点散的不算今天 */
    CHECK_STR(row(f, "ev-1")->time, "00:00"); CHECK_HAS(row(f, "ev-1")->sub, "昨天 22:00 开始"); CHECK(row(f, "ev-1")->past); CHECK_INT(row(f, "ev-1")->icon, PN_IC_PLANE);
    CHECK_STR(row(f, "ev-2")->time, "全天"); CHECK_STR(row(f, "ev-2")->late, "");
    CHECK_STR(PAGE(f)->rows[0].id, "td-1"); CHECK_STR(row(f, "td-1")->time, "11/17"); CHECK_STR(row(f, "td-2")->time, "周五");
    fake_free(f);
}

/* 过了多久，从一分钟到一天，每个拐点各看一眼 */
PN_TEST(how_late)
{
    static const struct { int min; const char *want; } X[] = { { 0, "" }, { 1, "已过 1 分" }, { 59, "已过 59 分" }, { 60, "已过 1 小时" }, { 61, "已过 1 小时 1 分" }, { 119, "已过 1 小时 59 分" }, { 120, "已过 2 小时" }, { 179, "已过 2 小时" }, { 1439, "已过 23 小时" }, { 1440, "已过 1 天" }, { 2880, "已过 2 天" } };
    fake_t *f = up_page(); char keys[60];
    for (size_t i = 0; i < PN_ARRAY_LEN(X); i++) {
        snprintf(keys, sizeof keys, "\"due\":%lld", (long long)ag_now(f->c) - X[i].min * 60); CHECK_STR(TODO(f, (unsigned)i + 1, td_("td-1", "该办的", keys)), "ok");
        CHECK_STR(row(f, "td-1")->late, X[i].want); CHECK(row(f, "td-1")->past); CHECK_INT(row(f, "td-1")->tone, PN_TONE_T3);
    }
    fake_free(f);
}

/* 同一个钟点：日程在前；都没写时间：重要的在前，其次新记的在前。正好这一分钟的，线画在它前面 */
PN_TEST(ties)
{
    fake_t *f = up_page(); const pn_agenda_vm_t *v = PAGE(f);
    CHECK_STR(TODO(f, 1, LIST(td_("td-a", "三点的事", "\"due\":1795676400"), td_("td-b", "早记的", "\"created_at\":1795600000"), td_("td-c", "晚记的", "\"created_at\":1795660000"), td_("td-d", "早记的、重要的", "\"created_at\":1795500000,\"pri\":1"), td_("td-e", "现在的事", "\"due\":1795673100"))), "ok");
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-z", "三点的会", AT(15, 0), 30, ""), ev_("ev-y", "三点的会二", AT(15, 0), 30, ""), ev_("ev-x", "整一天的", AT(0, 0), 1440, ""))), "ok");
    static const char *const WANT[] = { "ev-x", "td-e", "ev-y", "ev-z", "td-a", "td-d", "td-c", "td-b" };
    CHECK_INT(v->n, PN_ARRAY_LEN(WANT)); for (int i = 0; i < v->n && i < (int)PN_ARRAY_LEN(WANT); i++) CHECK_STR(v->rows[i].id, WANT[i]);
    CHECK(row(f, "td-e")->now_line_before); CHECK_STR(row(f, "ev-x")->time, "全天");            /* 没标「全天」、但从零点占到零点的也是 */
    fake_free(f);
}

/* 行上的小字和图标 */
PN_TEST(small_words)
{
    fake_t *f = up_page();
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-1", "自己的", AT(16, 0), 30, "\"people\":1,\"place\":\"工位\""), ev_("ev-2", "两个人", AT(16, 30), 30, "\"people\":2"), ev_("ev-3", "碰头会", AT(14, 0), 20, "\"people\":3"))), "ok");
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "手记的", "\"note\":\"第一行\\n第二行\""), td_("td-2", "回电话", "\"action\":{\"type\":\"callback\",\"arg\":\"cl-1\"}"), td_("td-3", "会上说的", "\"src\":{\"type\":\"minutes\",\"ref\":\"meeting:r261126-1000-aaaa\"}"))), "ok");
    CHECK_STR(row(f, "ev-1")->sub, "工位"); CHECK_STR(row(f, "ev-2")->sub, "2 人");
    CHECK_STR(row(f, "td-1")->sub, "第一行"); CHECK_INT(row(f, "td-1")->icon, PN_IC_CHECK); CHECK_INT(row(f, "td-2")->icon, PN_IC_PHONE); CHECK_STR(row(f, "td-2")->act, "回电"); CHECK_INT(row(f, "td-3")->icon, PN_IC_DOC);
    CHECK_STR(row(f, "td-3")->act, "");                         /* 「看纪要」在面板上给，行上只给要办的事 */
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "td-3"); CHECK_INT(f->sv.last_fx, PN_HAP_TICK); CHECK(btn_at(f, "看纪要") >= 0); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "td-nobody"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); CHECK_INT(OV(f), PN_OV_NONE);
    /* 到了散会那一刻就算过去了 */
    TO(f, AT(14, 19)); CHECK(!row(f, "ev-3")->past); CHECK_STR(row(f, "ev-3")->act, "听记"); TO(f, AT(14, 20)); CHECK(row(f, "ev-3")->past); CHECK_STR(row(f, "ev-3")->act, ""); CHECK_STR(row(f, "ev-3")->late, "");
    fake_free(f);
}

/* 半夜看第二天一早的：六小时以内的也能入会 */
PN_TEST(early_tomorrow)
{
    fake_t *f = up_page(); TO(f, AT(23, 0));
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-1", "五点前", AT(4, 59) + DAY_S, 30, "\"join\":true"), ev_("ev-2", "五点后", AT(5, 1) + DAY_S, 30, "\"join\":true"))), "ok");
    fake_in(f, PN_IN_DAY, 1, 0, NULL); CHECK_STR(row(f, "ev-1")->act, "入会"); CHECK_STR(row(f, "ev-2")->act, "");
    fake_free(f);
}

PN_TEST(forty_eight_rows)
{
    fake_t *f = up_page(); char id[40], keys[80]; const char *v[12]; unsigned rev = 1;
    for (int b = 0; b < 4; b++) { for (int i = 0; i < 12; i++) { snprintf(id, sizeof id, "ev-%d%02d", b, i); v[i] = ev_(id, "会", AT(9, 0) + (b * 12 + i) * 600, 10, ""); } CHECK_STR(CAL_PART(f, 1, true, b == 0, b < 3, join_(v, 12), NULL), "ok"); }
    for (int b = 0; b < 3; b++) { for (int i = 0; i < 8; i++) { snprintf(id, sizeof id, "td-%d%d", b, i); snprintf(keys, sizeof keys, "\"due\":%lld", AT(9, 0) - DAY_S + b * 800 + i * 60); v[i] = td_(id, "过期的", keys); } CHECK_STR(TODO_ADD(f, rev++, join_(v, 8), NULL), "ok"); }
    CHECK_INT(PAGE(f)->n, 48); CHECK_INT(PAGE(f)->n_total, 72);
    CHECK_STR(PAGE(f)->rows[0].id, "td-16"); CHECK_STR(PAGE(f)->rows[9].id, "td-27"); CHECK_STR(PAGE(f)->rows[10].id, "ev-000");       /* 24 条过期的只留最近的 10 条 */
    CHECK_STR(PAGE(f)->rows[47].id, "ev-301");
    CHECK_STR(PAGE(f)->count, "24 件待办 · 48 个日程");                      /* 数目是真的数目 */
    /* 正好 48 条：一条不藏 */
    CHECK_STR(TODO(f, 50, ""), "ok"); CHECK_INT(PAGE(f)->n, 48); CHECK_INT(PAGE(f)->n_total, 48);
    fake_free(f);
}

PN_TEST(done_list)
{
    fake_t *f = up_page(); char id[40], keys[120]; const char *v[8];
    for (int b = 0; b < 4; b++) { for (int i = 0; i < 8; i++) { const int k = (b * 8 + i) * 7 % 32; snprintf(id, sizeof id, "td-%02d", k); snprintf(keys, sizeof keys, "\"state\":\"done\",\"done_at\":%lld", AT(9, 0) + k * 60); v[i] = td_(id, "办完的", keys); } CHECK_STR(TODO_ADD(f, 1 + (unsigned)b, join_(v, 8), NULL), "ok"); }
    CHECK_INT(PAGE(f)->n_done, 24); CHECK_STR(PAGE(f)->done[0].id, "td-31"); CHECK_STR(PAGE(f)->done[23].id, "td-08");               /* 新办完的在前 */
    for (int i = 1; i < 24; i++) CHECK(strcmp(PAGE(f)->done[i - 1].id, PAGE(f)->done[i].id) > 0);
    CHECK_STR(PAGE(f)->empty, "今天的都办完了");
    fake_free(f);
}

PN_TEST(folds_and_leaving)
{
    fake_t *f = thursday();
    RPC_OK(f, "track_put", "{\"items\":[{\"id\":\"tk-1\",\"title\":\"周五去上海\",\"hint\":\"比了 3 个航班\",\"act\":{\"type\":\"price\",\"arg\":\"ev-8\"}}]}");
    CHECK_INT(PAGE(f)->n_track, 1); CHECK(!PAGE(f)->track_open); CHECK(!PAGE(f)->done_open);
    fake_in(f, PN_IN_FOLD, 0, 0, NULL); CHECK(PAGE(f)->track_open); CHECK(!PAGE(f)->done_open);
    fake_in(f, PN_IN_FOLD, 1, 0, NULL); CHECK(PAGE(f)->done_open);
    fake_in(f, PN_IN_DAY, 1, 0, NULL); CHECK_INT(PAGE(f)->n_track, 0);       /* 在跟进只在今天 */
    fake_in(f, PN_IN_GO, PN_PG_RECORD, 0, "rc-1"); fake_in(f, PN_IN_BACK, 0, 0, NULL);
    CHECK_INT(PAGE(f)->day, 1); CHECK(PAGE(f)->done_open);                   /* 去看一眼纪要再回来，还停在原处 */
    fake_in(f, PN_IN_HOME, 0, 0, NULL); fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL);
    CHECK_INT(PAGE(f)->day, 0); CHECK(!PAGE(f)->track_open); CHECK(!PAGE(f)->done_open);
    /* 不在这一页、没开着面板时，这些意图不归它 */
    fake_in(f, PN_IN_HOME, 0, 0, NULL); const int fx = f->sv.fx[PN_HAP_TICK] + f->sv.fx[PN_HAP_EDGE];
    fake_in(f, PN_IN_FOLD, 0, 0, NULL); fake_in(f, PN_IN_DAY, 1, 0, NULL); fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "td-1"); fake_in(f, PN_IN_ITEM_ACT, 0, 0, "td-1"); fake_in(f, PN_IN_BTN, 0, 0, NULL); fake_in(f, PN_IN_UNDO, 0, 0, NULL); fake_in(f, PN_IN_TODO_TOGGLE, 0, 0, "td-1");
    CHECK_INT(f->sv.fx[PN_HAP_TICK] + f->sv.fx[PN_HAP_EDGE], fx); CHECK_INT(OV(f), PN_OV_NONE);
    fake_free(f);
}

/* ==================== 没有东西、没连上、没对时 ==================== */

PN_TEST(empty_words)
{
    fake_t *f = up_page();
    CHECK_STR(PAGE(f)->empty, "连上钉钉日历，日程才会出现"); CHECK_STR(PAGE(f)->empty2, "在手机 App 里授权");
    CHECK_STR(batch(f, "cal_sync", "events", 2, true, true, false, "", NULL, ",\"from\":1795536000,\"to\":1795881600"), "ok");       /* 11-25 到 11-29（不含） */
    CHECK_STR(PAGE(f)->empty, "今天没有安排"); CHECK_STR(PAGE(f)->empty2, "按住 AI 键说一句，加一件事"); CHECK_STR(PAGE(f)->count, "");
    fake_in(f, PN_IN_DAY, 2, 0, NULL); CHECK_STR(PAGE(f)->empty, "这天没有安排");
    fake_in(f, PN_IN_DAY, 3, 0, NULL); CHECK_STR(PAGE(f)->empty, "这天的日程在手机上看");
    fake_in(f, PN_IN_DAY, -3, 0, NULL); CHECK_STR(PAGE(f)->empty, "这天的日程在手机上看");
    fake_free(f);
}

PN_TEST(offline_words)
{
    fake_t *f = fake_new(NULL); f->sv.linked = false; fake_boot(f, PN_BOOT_POWER_ON); fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL);
    CHECK_STR(PAGE(f)->synced, "手机没连上");
    phone(f, true); CHECK_STR(PAGE(f)->synced, ""); CHECK_STR(CAL(f, 1, ""), "ok");
    TO(f, AT(14, 20)); phone(f, false); CHECK_STR(PAGE(f)->synced, "手机没连上 · 上次同步 14:20");
    fake_run(f, 31000); reboot(f); fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL); CHECK_STR(PAGE(f)->synced, "手机没连上 · 上次同步 14:20");
    TO(f, AT(9, 0) + DAY_S); CHECK_STR(PAGE(f)->synced, "手机没连上 · 上次同步 昨天 14:20");
    fake_free(f);
}

PN_TEST(no_clock_words)
{
    fake_t *f = thursday(); fake_run(f, 2000);
    f->epoch_ok = false; reboot(f); fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL); const pn_agenda_vm_t *v = PAGE(f);
    CHECK_STR(v->synced, "正在和手机对时"); CHECK_STR(v->now_text, ""); CHECK_STR(v->count, "6 件待办");
    CHECK_INT(v->n, 6); CHECK_INT(at_row(f, "ev-3"), -1);                    /* 不知道今天是哪天：日程先不列 */
    CHECK_STR(row(f, "td-1")->time, "11/26"); CHECK_HAS(row(f, "td-1")->sub, "13:00 · "); CHECK_STR(row(f, "td-1")->late, ""); CHECK_STR(row(f, "td-3")->time, "11/26"); CHECK_STR(row(f, "td-3")->sub, "每周");
    CHECK_STR(v->week[0].dd, ""); CHECK_INT(v->n_done, 0);
    fake_in(f, PN_IN_DAY, 1, 0, NULL); CHECK_INT(v->day, 0); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "td-1"); CHECK_STR(PANEL(f)->kicker, "11/26 13:00 · 钉钉"); CHECK(!PANEL(f)->btns[btn_at(f, "推迟")].b.on); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    phone(f, false); CHECK_STR(v->synced, "时间没对上，连上手机后自动对");
    CHECK_STR(TODO(f, 9, ""), "ok"); CHECK_STR(v->empty, "时间还没对上，日程先不显示"); CHECK_STR(v->empty2, "连上手机后自动对时");
    fake_time(f, 2026, 11, 26, 14, 5); CHECK(at_row(f, "ev-3") >= 0);
    fake_free(f);
}

/* ==================== 行上的胶囊：七种各按一次（验收 TODO-12） ==================== */

PN_TEST(seven_chips)
{
    fake_t *f = up_page();
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-join", "产品评审", AT(14, 30), 60, "\"join\":true"), ev_("ev-rec", "部门周会", AT(15, 30), 60, "\"place\":\"3 楼\""), ev_("ev-ride", "晚饭", AT(19, 0), 60, "\"ride\":true,\"place\":\"鹿港小镇\""),
        ev_("ev-price", "去上海", AT(20, 0), 60, "\"kind\":\"travel\",\"act\":{\"type\":\"price\",\"label\":\"看 3 个方案\"}"), ev_("ev-nav", "取车", AT(21, 0), 30, "\"kind\":\"place\",\"place\":\"4S 店\""))), "ok");
    CHECK_STR(TODO(f, 1, LIST(td_("td-phone", "交电费", "\"src\":{\"type\":\"reminder\"}"), td_("td-call", "回电 王敏", "\"src\":{\"type\":\"call\",\"who\":\"王敏\"},\"action\":{\"type\":\"callback\",\"arg\":\"cl-7\"}"), td_("td-plain", "买咖啡豆", ""))), "ok");
    CHECK_STR(row(f, "ev-join")->act, "入会"); CHECK_STR(row(f, "ev-rec")->act, "听记"); CHECK_STR(row(f, "ev-ride")->act, "叫车"); CHECK_STR(row(f, "ev-price")->act, "看 3 个方案");
    CHECK_STR(row(f, "ev-nav")->act, "导航"); CHECK_STR(row(f, "td-phone")->act, "发到手机"); CHECK_STR(row(f, "td-call")->act, "回电"); CHECK_STR(row(f, "td-plain")->act, "");

    fake_in(f, PN_IN_ITEM_ACT, 0, 0, "ev-join");
    CHECK_INT(OV(f), PN_OV_JOIN); CHECK_STR(pn_js(act_do(f, 0), "run", ""), "ding_join"); CHECK_STR(pn_js(act_do(f, 0), "ref", ""), "ev-join"); CHECK(cJSON_IsTrue(cJSON_GetObjectItem(act_do(f, 0), "confirmed")));
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_ACT, 0, 0, "ev-nav");
    CHECK_STR(pn_js(act_do(f, 1), "run", ""), "nav"); CHECK_STR(pn_js(act_do(f, 1), "ref", ""), "ev-nav"); CHECK(!cJSON_HasObjectItem(act_do(f, 1), "arg"));
    CHECK_INT(OV(f), PN_OV_ACT); CHECK_STR(PANEL(f)->title, "取车"); CHECK_STR(PANEL(f)->state, "已交给手机，等它回话");        /* 办得怎么样写在面板上 */
    fake_push_ack(f, "act_do", 1, PN_OK);
    char q[300]; snprintf(q, sizeof q, "{\"act_id\":\"%s\",\"run\":\"nav\",\"st\":\"handed_off\",\"title\":\"已在手机上打开地图\",\"text\":\"去4S 店\"}", pn_js(act_do(f, 1), "act_id", ""));
    RPC_OK(f, "act_put", q); CHECK_STR(PANEL(f)->state, "去4S 店");
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_ACT, 0, 0, "td-phone"); CHECK_STR(pn_js(act_do(f, 2), "run", ""), "open_phone"); CHECK_STR(pn_js(act_do(f, 2), "arg", ""), "todo:td-phone"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_ACT, 0, 0, "td-call"); CHECK_STR(pn_js(act_do(f, 3), "run", ""), "callback"); CHECK_STR(pn_js(act_do(f, 3), "ref", ""), "td-call"); CHECK_STR(pn_js(act_do(f, 3), "arg", ""), "cl-7"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_ACT, 0, 0, "ev-ride"); CHECK_INT(f->sv.n_ride_open, 1); CHECK_STR(f->sv.open_event, "ev-ride"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_ACT, 0, 0, "ev-price"); CHECK_INT(f->sv.n_price_open, 1); CHECK_STR(f->sv.open_event, "ev-price"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_ACT, 0, 0, "ev-rec"); CHECK_INT(f->sv.n_rec_start, 1); CHECK_STR(f->sv.last_rec_title, "部门周会"); CHECK_STR(f->sv.last_rec_event, "ev-rec");
    CHECK_INT(fake_push_n(f, "act_do"), 4);
    fake_in(f, PN_IN_ITEM_ACT, 0, 0, "td-plain"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); fake_in(f, PN_IN_ITEM_ACT, 0, 0, "td-nobody"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); fake_in(f, PN_IN_ITEM_ACT, 0, 0, NULL); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    fake_push_clear(f);
    fake_free(f);
}

PN_TEST(chips_follow_the_state)
{
    fake_t *f = up_page();
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-1", "部门周会", AT(14, 0), 60, "\"join\":true"), ev_("ev-2", "晚饭", AT(19, 0), 60, "\"ride\":true,\"place\":\"鹿港小镇\""), ev_("ev-3", "已散的会", AT(10, 0), 60, "\"join\":true,\"act\":{\"type\":\"open_rec\",\"arg\":\"r261126-1000-aaaa\"}"),
        ev_("ev-4", "合同评审", AT(15, 30), 60, ""))), "ok");
    CHECK_STR(row(f, "ev-1")->act, "入会"); CHECK_STR(row(f, "ev-3")->act, "看纪要"); CHECK_STR(row(f, "ev-4")->act, "听记");
    f->sv.rec_on = true; PN_COPY(f->sv.rec_id, "r261126-1405-bbbb"); note(f, PN_BUS_REC, 1);
    CHECK_STR(row(f, "ev-1")->act, "回到录音"); CHECK_STR(row(f, "ev-4")->act, "");             /* 正录着一场，不能再开一场 */
    fake_in(f, PN_IN_ITEM_ACT, 0, 0, "ev-1"); CHECK_INT(pn_page(f->c), PN_PG_REC); CHECK_INT(f->sv.n_rec_start, 0); fake_in(f, PN_IN_BACK, 0, 0, NULL);
    /* 录的是另一场 */
    memset(&f->sv.rec[0], 0, sizeof f->sv.rec[0]); PN_COPY(f->sv.rec[0].id, "r261126-1405-bbbb"); PN_COPY(f->sv.rec[0].event_id, "ev-4"); f->sv.n_rec = 1; note(f, PN_BUS_REC, 1);
    CHECK_STR(row(f, "ev-4")->act, "回到录音"); CHECK_STR(row(f, "ev-1")->act, "入会");
    f->sv.rec_on = false; note(f, PN_BUS_REC, 0);
    /* 叫着车 */
    static const struct { uint8_t st; const char *w; } R[] = { { PNE_RIDE_ST_SUBMIT, "正在叫车" }, { PNE_RIDE_ST_MATCH, "正在叫车" }, { PNE_RIDE_ST_CALLED, "车在路上" }, { PNE_RIDE_ST_ARRIVED, "车到了" }, { PNE_RIDE_ST_TRIP, "行程中" }, { PNE_RIDE_ST_PHONE, "去手机确认" } };
    f->sv.has_ride = true; PN_COPY(f->sv.ride.act_id, "ac-1"); PN_COPY(f->sv.ride.event_id, "ev-2");
    for (size_t i = 0; i < PN_ARRAY_LEN(R); i++) { f->sv.ride.st = R[i].st; note(f, PN_BUS_ACT, 0); CHECK_STR(row(f, "ev-2")->act, R[i].w); }
    fake_free(f);
}

/* ==================== 操作面板 ==================== */

PN_TEST(event_panel)
{
    fake_t *f = thursday(); const pn_act_vm_t *v = PANEL(f);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "ev-3");
    CHECK_INT(OV(f), PN_OV_ACT); CHECK_STR(pn_agenda_open(f->c), "ev-3"); CHECK_STR(v->id, "ev-3");
    CHECK_STR(v->kicker, "14:30 · 日历"); CHECK_STR(v->title, "产品评审"); CHECK_STR(v->state, "线上会议 · 李娜发起 · 6 人"); CHECK_STR(v->hint, "想改？按住 AI 键说一句");
    CHECK_INT(v->n, 3); CHECK_STR(v->btns[0].b.label, "入会"); CHECK_STR(v->btns[1].b.label, "听记"); CHECK_STR(v->btns[2].b.label, "交给手机");
    for (int i = 0; i < v->n; i++) CHECK(v->btns[i].b.on);
    fake_in(f, PN_IN_BTN, 2, 0, NULL); CHECK_STR(pn_js(act_do(f, 0), "arg", ""), "event:ev-3"); CHECK_INT(OV(f), PN_OV_ACT);
    fake_in(f, PN_IN_BTN, 5, 0, NULL); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); fake_in(f, PN_IN_BTN, -1, 0, NULL); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    CHECK(LEFT(f)); CHECK_INT(OV(f), PN_OV_JOIN); CHECK_STR(pn_js(act_do(f, 1), "run", ""), "ding_join");         /* 左键 = 第一颗 */
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); CHECK_STR(pn_agenda_open(f->c), "");
    /* 地点、叫车、回绝了的、散了的、整天的 */
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "ev-4"); CHECK_INT(v->n, 3); CHECK_STR(v->btns[0].b.label, "叫车"); CHECK_STR(v->btns[1].b.label, "导航"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "ev-7"); CHECK_STR(v->btns[0].b.label, "入会"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);      /* 回绝了又改主意：面板里还能进 */
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "ev-6"); CHECK_INT(v->n, 1); CHECK_STR(v->state, "已取消"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "ev-5"); CHECK_STR(v->kicker, "今天 · 全天 · 日历"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "ev-nobody"); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    fake_push_clear(f);
    fake_free(f);
}

PN_TEST(todo_panel)
{
    fake_t *f = thursday(); const pn_act_vm_t *v = PANEL(f);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "td-1");
    CHECK_STR(v->kicker, "13:00 · 钉钉"); CHECK_STR(v->title, "发方案给王敏"); CHECK_INT(v->n, 4);
    CHECK_STR(v->btns[0].b.label, "完成"); CHECK_STR(v->btns[1].b.label, "推迟"); CHECK_STR(v->btns[2].b.label, "删除"); CHECK(v->btns[2].b.danger); CHECK_STR(v->btns[3].b.label, "交给手机");
    /* 推迟：先选时候，右键回上一步，再右键才关 */
    fake_in(f, PN_IN_BTN, 1, 0, NULL);
    CHECK_INT(v->n, 4); CHECK_STR(v->state, "推迟到什么时候？"); CHECK_STR(v->btns[0].b.label, "1 小时后 15:05"); CHECK_STR(v->btns[1].b.label, "今晚 20:00"); CHECK_STR(v->btns[2].b.label, "明早 09:00"); CHECK_STR(v->btns[3].b.label, "下周一 09:00");
    CHECK(RIGHT(f)); CHECK_INT(OV(f), PN_OV_ACT); CHECK_STR(v->btns[0].b.label, "完成"); CHECK(!RIGHT(f));
    fake_in(f, PN_IN_BTN, 1, 0, NULL); fake_run(f, 180000);
    fake_in(f, PN_IN_BTN, 0, 0, NULL);
    CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(todo(f, "td-1")->snooze_until, AT(15, 8));        /* 三分钟后按的：画面上也跟着变成 15:08 了 */
    CHECK_STR(PAGE(f)->undo, "已推迟到 15:08「发方案给王敏」");
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "td-4"); CHECK_STR(v->kicker, "随时 · 语音"); CHECK(LEFT(f)); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(todo(f, "td-4")->state, PNE_TODO_STATE_DONE); CHECK_INT(f->sv.last_fx, PN_HAP_DONE);
    fake_run(f, 5100);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "td-4"); CHECK_INT(v->n, 3); CHECK_STR(v->btns[0].b.label, "改回没做"); CHECK(LEFT(f)); CHECK_INT(todo(f, "td-4")->state, PNE_TODO_STATE_OPEN);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "td-4"); fake_in(f, PN_IN_BTN, 2, 0, NULL); CHECK(pn_todo_find(f->c, "td-4") == NULL); CHECK_HAS(PAGE(f)->undo, "已删除");
    fake_push_clear(f);
    fake_free(f);
}

PN_TEST(later_choices_at_night)
{
    fake_t *f = thursday(); const pn_act_vm_t *v = PANEL(f);
    TO(f, AT(20, 30) + 3 * DAY_S);                                          /* 周日晚上 */
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "td-6"); fake_in(f, PN_IN_BTN, 1, 0, NULL);
    CHECK_INT(v->n, 2); CHECK_STR(v->btns[0].b.label, "1 小时后 21:30"); CHECK_STR(v->btns[1].b.label, "明早 09:00");       /* 「今晚」过了、「下周一」就是明早：一样的只留一颗 */
    fake_push_clear(f);
    fake_free(f);
}

/* 会后待办：能办的、看纪要、完成、推迟、删除、交给手机，正好六颗 */
PN_TEST(six_buttons)
{
    fake_t *f = up_page(); const pn_act_vm_t *v = PANEL(f);
    CHECK_STR(TODO(f, 1, LIST(td_("mt-1", "回电话", "\"src\":{\"type\":\"minutes\",\"ref\":\"meeting:r261126-1000-aaaa\"},\"action\":{\"type\":\"callback\",\"arg\":\"cl-1\"},\"assignee\":\"张三\""), td_("mt-2", "改合同", "\"src\":{\"type\":\"minutes\",\"ref\":\"meeting:r261126-1000-aaaa\"},\"action\":{\"type\":\"open_rec\",\"arg\":\"r261126-1000-aaaa\"}"))), "ok");
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "mt-1");
    static const char *const W[] = { "回电", "看纪要", "完成", "推迟", "删除", "交给手机" };
    CHECK_INT(v->n, 6); for (int i = 0; i < 6; i++) CHECK_STR(v->btns[i].b.label, W[i]);
    CHECK_STR(v->state, "张三负责 · 来自会议纪要");
    fake_in(f, PN_IN_BTN, 1, 0, NULL); CHECK_STR(pn_js(act_do(f, 0), "arg", ""), "rec:r261126-1000-aaaa");         /* 背夹上没有这条记录：请手机打开 */
    memset(&f->sv.rec[0], 0, sizeof f->sv.rec[0]); PN_COPY(f->sv.rec[0].id, "r261126-1000-aaaa"); f->sv.n_rec = 1;
    fake_in(f, PN_IN_BTN, 1, 0, NULL); CHECK_INT(pn_page(f->c), PN_PG_RECORD); CHECK_STR(pn_page_arg(f->c), "r261126-1000-aaaa"); CHECK_INT(OV(f), PN_OV_NONE);
    fake_in(f, PN_IN_BACK, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "mt-2"); CHECK_INT(v->n, 5); CHECK_STR(v->btns[0].b.label, "看纪要"); CHECK_STR(v->btns[1].b.label, "完成");         /* 一样的只有一颗 */
    fake_push_clear(f);
    fake_free(f);
}

PN_TEST(offline_panel)
{
    fake_t *f = thursday(); const pn_act_vm_t *v = PANEL(f);
    phone(f, false);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "ev-3"); CHECK(!v->btns[0].b.on); CHECK(v->btns[1].b.on); CHECK(!v->btns[2].b.on); CHECK_STR(v->hint, "手机没连上，灰的要连上才能办");
    CHECK(LEFT(f)); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); CHECK_INT(fake_push_n(f, "act_do"), 0);
    phone(f, true); CHECK(v->btns[0].b.on);                                 /* 开着面板时连上了，马上就亮 */
    phone(f, false); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_ACT, 0, 0, "ev-3"); CHECK_INT(OV(f), PN_OV_ACT); CHECK_STR(v->state, "手机没连上，连上以后再按一次"); CHECK_INT(fake_push_n(f, "act_do"), 0);        /* 不留着补办 */
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "td-1"); CHECK(v->btns[0].b.on); CHECK(v->btns[1].b.on); CHECK(v->btns[2].b.on); CHECK(!v->btns[3].b.on);             /* 待办不要手机也能改 */
    fake_free(f);
}

/* 录不上：说为什么，面板留着 */
PN_TEST(record_from_panel)
{
    fake_t *f = thursday(); const pn_act_vm_t *v = PANEL(f);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "ev-2"); CHECK_STR(v->btns[0].b.label, "听记");
    g_rec_err = PN_E_NOSPACE; f->sv.fs.free_min = 1;
    fake_in(f, PN_IN_BTN, 0, 0, NULL); CHECK_INT(OV(f), PN_OV_ACT); CHECK_STR(v->state, "存不下了"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    g_rec_err = PN_E_IO; f->sv.fs.free_min = 900;
    fake_in(f, PN_IN_BTN, 0, 0, NULL); CHECK_STR(v->state, "没录上，再按一次");
    g_rec_err = 0;
    fake_in(f, PN_IN_BTN, 0, 0, NULL); CHECK_INT(f->sv.n_rec_start, 1); CHECK_STR(f->sv.last_rec_event, "ev-2"); CHECK_INT(OV(f), PN_OV_NONE);
    fake_free(f);
}

PN_TEST(gone_while_open)
{
    fake_t *f = thursday();
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "td-1");
    CHECK_STR(TODO_ADD(f, 4, "", "\"td-1\""), "ok"); CHECK_INT(OV(f), PN_OV_NONE);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "ev-3");
    CHECK_STR(CAL_ADD(f, 4, "", "\"ev-3\""), "ok"); CHECK_INT(OV(f), PN_OV_NONE);
    /* 正选着推迟到几点，手机那边把它办完了 */
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "td-6"); fake_in(f, PN_IN_BTN, 1, 0, NULL);
    CHECK_STR(TODO_ADD(f, 5, td_("td-6", "订蛋糕", "\"pri\":1,\"state\":\"done\",\"done_at\":1795673100,\"g_state\":1795673100"), NULL), "ok");
    CHECK_INT(OV(f), PN_OV_ACT); CHECK_STR(PANEL(f)->btns[0].b.label, "改回没做"); CHECK(!PANEL(f)->btns[0].b.danger); CHECK(PANEL(f)->btns[btn_at(f, "删除")].b.danger);
    fake_free(f);
}

PN_TEST(track_panel)
{
    fake_t *f = thursday(); const pn_act_vm_t *v = PANEL(f);
    RPC_OK(f, "track_put", "{\"items\":[{\"id\":\"tk-1\",\"title\":\"周五去上海\",\"hint\":\"比了 3 个航班，等你定\",\"act\":{\"type\":\"price\",\"arg\":\"ev-8\"}},{\"id\":\"tk-2\",\"title\":\"等李娜回话\",\"hint\":\"昨天发的\"}]}");
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "tk-1"); CHECK_STR(v->kicker, "助理在跟进"); CHECK_STR(v->state, "比了 3 个航班，等你定"); CHECK_INT(v->n, 1); CHECK_STR(v->btns[0].b.label, "看方案");
    CHECK(LEFT(f)); CHECK_INT(f->sv.n_price_open, 1); CHECK_STR(f->sv.open_event, "ev-8"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "tk-2"); CHECK_STR(v->btns[0].b.label, "在手机上看"); CHECK(LEFT(f)); CHECK_STR(pn_js(act_do(f, 0), "run", ""), "open_phone");
    /* 办过一件、写着办得怎么样，再去看别的：不能还写着上一件的话 */
    fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "td-4"); CHECK_STR(v->state, "你说的，助理记下的"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
    fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "tk-2"); RPC_OK(f, "track_put", "{\"items\":[{\"id\":\"tk-2\",\"title\":\"等李娜回话\",\"hint\":\"今天又催了\"}]}"); CHECK_INT(OV(f), PN_OV_ACT); CHECK_STR(v->state, "今天又催了");          /* 还在的不收 */
    RPC_OK(f, "track_put", "{\"items\":[]}"); CHECK_INT(OV(f), PN_OV_NONE);
    fake_push_clear(f);
    fake_free(f);
}

/* 从别处指名来看某一条 */
PN_TEST(opened_by_name)
{
    fake_t *f = thursday();
    fake_in(f, PN_IN_HOME, 0, 0, NULL); fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, "td-1");
    CHECK_INT(OV(f), PN_OV_ACT); CHECK_STR(pn_agenda_open(f->c), "td-1");
    fake_in(f, PN_IN_HOME, 0, 0, NULL); fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, "td-nobody"); CHECK_INT(pn_page(f->c), PN_PG_AGENDA);
    fake_free(f);
}

/* 清空以后面板收掉，什么都不剩；换了主人从头来。清空前打开过、现在没开着的那几页也不能留着旧字 */
PN_TEST(wiped)
{
    fake_t *f = thursday();
    fake_in(f, PN_IN_HOME, 0, 0, NULL); CHECK(mem_has(fake_m(f), sizeof(pn_model_t), "评审"));
    note(f, PN_BUS_WIPE, 0); CHECK(!mem_has(fake_m(f), sizeof(pn_model_t), "评审"));
    fake_free(f);

    f = thursday();
    fake_in(f, PN_IN_FOLD, 0, 0, NULL); fake_in(f, PN_IN_FOLD, 1, 0, NULL); CHECK(PAGE(f)->track_open && PAGE(f)->done_open);
    fake_in(f, PN_IN_DAY, 1, 0, NULL); fake_in(f, PN_IN_ITEM_OPEN, 0, 0, "ev-8");
    note(f, PN_BUS_WIPE, 0); CHECK(!PAGE(f)->track_open && !PAGE(f)->done_open);
    CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(PAGE(f)->n, 0); CHECK_INT(PAGE(f)->day, 0); CHECK_INT(PAGE(f)->n_track, 0); CHECK_INT(PAGE(f)->n_done, 0);
    static const char *const SECRET[] = { "评审", "王敏", "鹿港", "李娜", "报销" };
    for (size_t i = 0; i < PN_ARRAY_LEN(SECRET); i++) {
        CHECK(!mem_has(pn_state(f->c, &pn_mod_agenda), sizeof(agenda_t), SECRET[i])); CHECK(!mem_has(fake_m(f), sizeof(pn_model_t), SECRET[i]));
    }
    CHECK_STR(CAL(f, 1, ev_("ev-9", "新主人的会", AT(16, 0), 60, "")), "ok"); CHECK_INT(PAGE(f)->n, 1);
    fake_free(f);
}

/* 开关一百次：内存不涨、状态干净，回来还是原样 */
PN_TEST(open_close_hundred_times)
{
    fake_t *f = up_counted(); fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL);
    CHECK_STR(CAL(f, 1, ev_("ev-3", "产品评审", AT(14, 30), 60, "\"join\":true")), "ok"); CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "")), "ok"); fake_run(f, 2000);
    const int live = g_live; static pn_agenda_vm_t was; was = *PAGE(f);
    for (int i = 0; i < 100; i++) {
        fake_in(f, PN_IN_ITEM_OPEN, 0, 0, i & 1 ? "ev-3" : "td-1");
        if (!(i & 1)) { fake_in(f, PN_IN_BTN, 1, 0, NULL); RIGHT(f); }
        fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL);
        fake_in(f, PN_IN_DAY, i % 3 - 1, 0, NULL); fake_in(f, PN_IN_HOME, 0, 0, NULL); fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL);
    }
    was.rev = PAGE(f)->rev;
    CHECK(!memcmp(&was, PAGE(f), sizeof was)); CHECK_INT(g_live, live); CHECK_INT(OV(f), PN_OV_NONE); CHECK_INT(N_OP(f), 0);
    fake_free(f);
}

PN_MAIN()
