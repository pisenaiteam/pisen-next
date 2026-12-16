/* 待办：完成、推迟、删除、新建，五秒撤销，怎么告诉手机，重复的下一次，两边都改 */
#include "agenda_t.h"
#include "pn_diag_gen.h"

/* 发件箱里有几条。换掉假服务里那个永远是 0 的 */
static int g_box;
int pn_outbox_count(pn_core_t *c) { (void)c; return g_box; }

static pn_m_todo_t *mk(const char *title) { static pn_m_todo_t t; memset(&t, 0, sizeof t); PN_COPY(t.title, title); return &t; }

/* ==================== 五秒 ==================== */

PN_TEST(done_then_undo_at_4_9s)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"due\":1795683600,\"remind_at\":1795680000,\"rev\":4,\"g_state\":1795650000")), "ok");
    fake_run(f, 1000);
    const pn_m_todo_t was = *todo(f, "td-1");
    fake_in(f, PN_IN_TODO_TOGGLE, 0, 0, "td-1");
    CHECK_INT(f->sv.last_fx, PN_HAP_DONE);
    CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_DONE); CHECK_INT(todo(f, "td-1")->done_at, AT(14, 5) + 1);
    CHECK_STR(PAGE(f)->undo, "已完成「发方案」"); CHECK_INT(PAGE(f)->undo_permille, 1000);
    CHECK(row(f, "td-1")->done); CHECK_INT(PAGE(f)->n_done, 0);              /* 先留在原处，等撤销条收了再挪走 */
    fake_run(f, 2500);
    CHECK(PAGE(f)->undo_permille >= 450 && PAGE(f)->undo_permille <= 550);
    fake_run(f, 2400);
    CHECK_INT(N_OP(f), 0);                                                  /* 还没告诉手机 */
    fake_in(f, PN_IN_UNDO, 0, 0, NULL);
    CHECK_INT(f->sv.last_fx, PN_HAP_TICK);
    CHECK(!memcmp(&was, todo(f, "td-1"), sizeof was));                      /* 和没按过一模一样 */
    CHECK_STR(PAGE(f)->undo, ""); CHECK_INT(PAGE(f)->undo_permille, 0); CHECK(!row(f, "td-1")->done);
    fake_run(f, 10000);
    CHECK_INT(N_OP(f), 0);
    fake_in(f, PN_IN_UNDO, 0, 0, NULL); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);           /* 没有可撤的 */
    cJSON *d = disk(f, "todo00"), *it = cJSON_GetArrayItem(cJSON_GetObjectItem(d, "items"), 0);
    CHECK_STR(pn_js(cJSON_GetObjectItem(it, "t"), "state", ""), "open"); CHECK_INT(pn_jn(it, "x", 0) , 1);
    cJSON_Delete(d);
    fake_free(f);
}

PN_TEST(done_settles_at_5_1s)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"due\":1795683600")), "ok");
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK);
    fake_run(f, 5100);
    CHECK_STR(PAGE(f)->undo, "");
    CHECK_INT(at_row(f, "td-1"), -1); CHECK_INT(at_done(f, "td-1"), 0);
    CHECK_INT(N_OP(f), 1); OP_IS(f, 0, "done", "td-1");
    const cJSON *t = op_todo(f, 0);
    CHECK_STR(pn_js(t, "state", ""), "done"); CHECK_INT(pn_jn(t, "done_at", 0), AT(14, 5)); CHECK_INT(pn_jn(t, "g_state", 0), AT(14, 5)); CHECK_INT(pn_jn(t, "updated_at", 0), AT(14, 5));
    CHECK(!cJSON_HasObjectItem(t, "g_text"));                               /* 没动过的不盖时间戳 */
    fake_run(f, 3000);
    cJSON *d = disk(f, "todo00"); CHECK_INT(pn_jn(cJSON_GetArrayItem(cJSON_GetObjectItem(d, "items"), 0), "x", 0), 1 | 2 | AG_DONE << 2); cJSON_Delete(d);       /* 盘上记着手机还没确认 */
    fake_push_ack(f, "todo_op", 0, PN_OK);
    fake_run(f, 40000);
    d = disk(f, "todo00"); CHECK_INT(pn_jn(cJSON_GetArrayItem(cJSON_GetObjectItem(d, "items"), 0), "x", 0) , 1 | AG_DONE << 2); cJSON_Delete(d);
    CHECK_INT(N_OP(f), 1);
    /* 在「已完成」里还能点回来，这时没有撤销条，马上告诉手机 */
    fake_in(f, PN_IN_TODO_TOGGLE, 0, 0, "td-1");
    CHECK_INT(N_OP(f), 2); OP_IS(f, 1, "reopen", "td-1");
    CHECK_STR(pn_js(op_todo(f, 1), "state", ""), "open"); CHECK(!cJSON_HasObjectItem(op_todo(f, 1), "done_at"));
    CHECK_STR(PAGE(f)->undo, ""); CHECK(at_row(f, "td-1") >= 0);
    CHECK_INT(fake_trace_n(f, PN_T_TODO_EDIT), 2);
    fake_free(f);
}

/* 五秒内又点一下那个勾 = 撤销 */
PN_TEST(tick_again_is_undo)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "")), "ok");
    fake_in(f, PN_IN_TODO_TOGGLE, 0, 0, "td-1"); fake_run(f, 1000); fake_in(f, PN_IN_TODO_TOGGLE, 0, 0, "td-1");
    CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_OPEN);
    fake_run(f, 10000);
    CHECK_INT(N_OP(f), 0);
    fake_free(f);
}

/* 做下一步之前，上一步就算定了：两条都要告诉手机，先后不乱 */
PN_TEST(next_step_settles_the_last)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "一", ""), td_("td-2", "二", ""), td_("td-3", "三", ""))), "ok");
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 1000);
    CHECK_INT(pn_todo_delete(f->c, "td-2"), PN_OK); fake_settle(f);
    CHECK_INT(N_OP(f), 1); OP_IS(f, 0, "done", "td-1");
    CHECK_STR(PAGE(f)->undo, "已删除「二」"); CHECK_INT(at_row(f, "td-2"), -1); CHECK(pn_todo_find(f->c, "td-2") == NULL);
    fake_run(f, 1000);
    CHECK_INT(pn_todo_snooze(f->c, "td-3", AT(20, 0)), PN_OK); fake_settle(f);
    CHECK_INT(N_OP(f), 2); OP_IS(f, 1, "del", "td-2"); CHECK_STR(pn_js(op_todo(f, 1), "state", ""), "deleted");
    CHECK_STR(PAGE(f)->undo, "已推迟到 20:00「三」");
    fake_in(f, PN_IN_UNDO, 0, 0, NULL);
    CHECK_INT(todo(f, "td-3")->snooze_until, 0); CHECK(!(todo(f, "td-3")->has & PN_M_TODO_HAS_SNOOZE_UNTIL));
    fake_run(f, 6000);
    CHECK_INT(N_OP(f), 2);
    /* 删掉的：手机确认了才真的拿走 */
    CHECK_INT(((agenda_t *)pn_state(f->c, &pn_mod_agenda))->n_td, 3);
    fake_push_ack(f, "todo_op", 1, PN_OK);
    CHECK_INT(((agenda_t *)pn_state(f->c, &pn_mod_agenda))->n_td, 2);
    fake_free(f);
}

PN_TEST(delete_then_undo)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, td_("td-1", "这个标题有点长，长到撤销条里一行放不下，要截一截", "\"state\":\"done\",\"done_at\":1795660000,\"g_state\":1795660000")), "ok");
    CHECK_INT(PAGE(f)->n_done, 1);
    fake_in(f, PN_IN_TODO_DELETE, 0, 0, "td-1");
    CHECK_HAS(PAGE(f)->undo, "已删除「这个标题有点长"); CHECK_HAS(PAGE(f)->undo, "…」"); CHECK_INT(PAGE(f)->n_done, 0);
    fake_in(f, PN_IN_UNDO, 0, 0, NULL);
    CHECK_INT(PAGE(f)->n_done, 1);                                          /* 原来是办完的，撤回来还是办完的 */
    CHECK_INT(todo(f, "td-1")->done_at, 1795660000); CHECK_INT(todo(f, "td-1")->g_state, 1795660000);
    fake_free(f);
}

/* ==================== 推迟 ==================== */

PN_TEST(snooze_times)
{
    const int tz = 480;
#define MS(d, h, m) ((AT(h, m) + (d) * DAY_S) * 1000)
    /* 周四 14:05 */
    CHECK_INT(ag_snooze_at(MS(0, 14, 5) + 30000, tz, PN_SNOOZE_1H), AT(15, 5));
    CHECK_INT(ag_snooze_at(MS(0, 14, 5), tz, PN_SNOOZE_TONIGHT), AT(20, 0));
    CHECK_INT(ag_snooze_at(MS(0, 14, 5), tz, PN_SNOOZE_TOMORROW), AT(9, 0) + DAY_S);
    CHECK_INT(ag_snooze_at(MS(0, 14, 5), tz, PN_SNOOZE_WEEK), AT(9, 0) + 4 * DAY_S);         /* 下周一 11-30 */
    /* 今晚已经过了：再过一小时 */
    CHECK_INT(ag_snooze_at(MS(0, 20, 0), tz, PN_SNOOZE_TONIGHT), AT(21, 0));
    CHECK_INT(ag_snooze_at(MS(0, 23, 30), tz, PN_SNOOZE_TONIGHT), AT(24, 30));
    CHECK_INT(ag_snooze_at(MS(0, 19, 59), tz, PN_SNOOZE_TONIGHT), AT(20, 0));
    /* 凌晨一点：还算前一天。「今晚」过了，「明早」是几小时以后 */
    CHECK_INT(ag_snooze_at(MS(1, 1, 0), tz, PN_SNOOZE_TONIGHT), AT(26, 0));
    CHECK_INT(ag_snooze_at(MS(1, 1, 0), tz, PN_SNOOZE_TOMORROW), AT(9, 0) + DAY_S);
    CHECK_INT(ag_snooze_at(MS(1, 5, 0), tz, PN_SNOOZE_TOMORROW), AT(9, 0) + 2 * DAY_S);
    /* 周日说「下周」= 明天；周一说 = 七天后；周一凌晨还算周日 */
    CHECK_INT(ag_snooze_at(MS(3, 22, 0), tz, PN_SNOOZE_WEEK), AT(9, 0) + 4 * DAY_S);
    CHECK_INT(ag_snooze_at(MS(4, 10, 0), tz, PN_SNOOZE_WEEK), AT(9, 0) + 11 * DAY_S);
    CHECK_INT(ag_snooze_at(MS(4, 1, 0), tz, PN_SNOOZE_WEEK), AT(9, 0) + 4 * DAY_S);
    /* 按当地时间算：北京凌晨三点是纽约的下午两点 */
    CHECK_INT(ag_snooze_at(MS(1, 3, 0), -300, PN_SNOOZE_TONIGHT), AT(9, 0) + DAY_S);
    for (int tzz = -720; tzz <= 840; tzz += 45) for (int h = 0; h < 48; h++) for (int k = 0; k <= PN_SNOOZE_WEEK; k++) {
        int64_t now = MS(0, h, 7), at = ag_snooze_at(now, tzz, k);
        if (at * 1000 <= now || at * 1000 > now + 8 * 86400000LL) PN_FAIL_("时区 %d 第 %d 小时 选项 %d：%lld", tzz, h, k, (long long)at);
    }
    CHECK(true);
}

PN_TEST(snooze_by_intent)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"due\":1795674600,\"remind_at\":1795674600")), "ok");
    fake_in(f, PN_IN_TODO_SNOOZE, PN_SNOOZE_TONIGHT, 0, "td-1");
    CHECK_INT(todo(f, "td-1")->snooze_until, AT(20, 0)); CHECK_INT(todo(f, "td-1")->due, AT(14, 30));       /* 原来的时间不动 */
    CHECK_STR(row(f, "td-1")->time, "20:00"); CHECK_HAS(row(f, "td-1")->sub, "推迟过 · 原定 14:30");
    fake_run(f, 5100);
    OP_IS(f, 0, "later", "td-1"); CHECK_INT(pn_jn(op_todo(f, 0), "snooze_until", 0), AT(20, 0)); CHECK_INT(pn_jn(op_todo(f, 0), "g_time", 0), AT(14, 5));
    /* 推迟当前这条又推迟一次：后来的算 */
    fake_in(f, PN_IN_TODO_SNOOZE, PN_SNOOZE_TOMORROW, 0, "td-1");
    CHECK_INT(at_row(f, "td-1"), -1);                                       /* 明天的不在今天 */
    fake_run(f, 5100);
    CHECK_INT(pn_jn(op_todo(f, 1), "snooze_until", 0), AT(9, 0) + DAY_S);
    const int n = N_OP(f);
    fake_in(f, PN_IN_TODO_SNOOZE, 9, 0, "td-1"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    fake_in(f, PN_IN_TODO_SNOOZE, -1, 0, "td-1"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    fake_in(f, PN_IN_TODO_SNOOZE, 0, 0, "td-nobody"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    fake_in(f, PN_IN_TODO_TOGGLE, 0, 0, ""); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    fake_run(f, 6000); CHECK_INT(N_OP(f), n);
    CHECK_INT(pn_todo_snooze(f->c, "td-1", AT(14, 0)), PN_E_ARG); CHECK_INT(pn_todo_snooze(f->c, "td-1", 0), PN_E_ARG);
    CHECK_INT(pn_todo_snooze(f->c, "td-1", AT(14, 0) + 500 * DAY_S), PN_E_ARG); CHECK_INT(pn_todo_snooze(f->c, NULL, AT(16, 0)), PN_E_NOTFOUND);
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); CHECK_INT(pn_todo_snooze(f->c, "td-1", AT(16, 0)), PN_E_STATE);          /* 办完的不能推迟 */
    fake_free(f);
}

/* ==================== 新建 ==================== */

PN_TEST(add)
{
    fake_t *f = up_page(); pn_m_todo_t *t = mk("给王敏回电话\n今天");
    t->due = AT(17, 0);
    CHECK_INT(pn_todo_add(f->c, t), PN_OK); fake_settle(f);
    CHECK(!strncmp(t->id, "td-", 3) && strlen(t->id) == 19);
    CHECK_INT(N_OP(f), 1); OP_IS(f, 0, "add", t->id);                       /* 新建没有撤销条，马上告诉手机 */
    const cJSON *o = op_todo(f, 0);
    CHECK_STR(pn_js(o, "title", ""), "给王敏回电话 今天"); CHECK_STR(pn_js(o, "state", ""), "open"); CHECK_INT(pn_jn(o, "remind_at", 0), AT(17, 0));      /* 没说提醒就到点提醒 */
    CHECK_INT(pn_jn(o, "created_at", 0), AT(14, 5)); CHECK_INT(pn_jn(o, "g_text", 0), AT(14, 5)); CHECK_INT(pn_jn(o, "g_time", 0), AT(14, 5)); CHECK_INT(pn_jn(o, "g_state", 0), AT(14, 5));
    CHECK_STR(row(f, t->id)->time, "17:00");
    /* 同一个编号再加一遍：纪要里点了两次「转待办」 */
    pn_m_todo_t again = *t;
    CHECK_INT(pn_todo_add(f->c, &again), PN_E_EXIST); CHECK_INT(PAGE(f)->n, 1);
    /* 只有日子的：那天早上九点提醒；已经过去的不提醒 */
    t = mk("交报销"); t->due = AT(0, 0) + DAY_S; t->all_day = true; CHECK_INT(pn_todo_add(f->c, t), PN_OK); CHECK_INT(t->remind_at, AT(9, 0) + DAY_S);
    t = mk("今天的"); t->due = AT(0, 0); t->all_day = true; CHECK_INT(pn_todo_add(f->c, t), PN_OK); CHECK_INT(t->remind_at, 0); CHECK(!(t->has & PN_M_TODO_HAS_REMIND_AT));
    t = mk("早就过了"); t->due = AT(9, 0); CHECK_INT(pn_todo_add(f->c, t), PN_OK); CHECK_INT(t->remind_at, 0);
    t = mk("说好不提醒"); t->due = AT(18, 0); t->has = PN_M_TODO_HAS_REMIND_AT; CHECK_INT(pn_todo_add(f->c, t), PN_OK); CHECK_INT(t->remind_at, 0);
    /* 坏的 */
    CHECK_INT(pn_todo_add(f->c, NULL), PN_E_ARG); CHECK_INT(pn_todo_add(f->c, mk("")), PN_E_ARG); CHECK_INT(pn_todo_add(f->c, mk("  \n ")), PN_E_ARG);
    t = mk("x"); PN_COPY(t->id, "a b"); CHECK_INT(pn_todo_add(f->c, t), PN_E_ARG);
    t = mk("x"); t->due = -5; CHECK_INT(pn_todo_add(f->c, t), PN_E_ARG); t = mk("x"); t->due = AT(17, 0) * 1000; CHECK_INT(pn_todo_add(f->c, t), PN_E_ARG);
    fake_free(f);
}

/* 刚删掉又要加回来；删掉了手机还没确认，又用同一个编号加 */
PN_TEST(add_after_delete)
{
    fake_t *f = up_page(); pn_m_todo_t *t = mk("纪要里的一条");
    PN_COPY(t->id, "mt-261126-1405-aaaa-1"); t->src.type = PNE_SRC_TYPE_MINUTES; PN_COPY(t->src.ref, "meeting:r261126-1405-aaaa");
    CHECK_INT(pn_todo_add(f->c, t), PN_OK); ack_all(f, "todo_op");
    CHECK_INT(pn_todo_delete(f->c, t->id), PN_OK); fake_run(f, 1000);
    CHECK_INT(pn_todo_add(f->c, t), PN_OK); fake_settle(f);
    CHECK_INT(PAGE(f)->n, 1); fake_run(f, 6000); CHECK_INT(N_OP(f), 1);     /* 等于撤销了删除 */
    CHECK_INT(pn_todo_delete(f->c, "mt-261126-1405-aaaa-1"), PN_OK); fake_run(f, 6000);
    CHECK_INT(N_OP(f), 2); OP_IS(f, 1, "del", "mt-261126-1405-aaaa-1");
    t = mk("纪要里的一条"); PN_COPY(t->id, "mt-261126-1405-aaaa-1");
    CHECK_INT(pn_todo_add(f->c, t), PN_OK); fake_settle(f);
    OP_IS(f, 2, "add", "mt-261126-1405-aaaa-1"); CHECK_INT(PAGE(f)->n, 1);
    fake_push_ack(f, "todo_op", 1, PN_OK);                                  /* 删除的确认这时才到：不能把刚加回来的拿走 */
    CHECK_INT(PAGE(f)->n, 1);
    fake_push_ack(f, "todo_op", 2, PN_OK);
    CHECK_INT(PAGE(f)->n, 1); CHECK_INT(((agenda_t *)pn_state(f->c, &pn_mod_agenda))->n_td, 1);
    fake_free(f);
}

PN_TEST(add_when_full)
{
    fake_t *f = up(); char id[40], t[40]; static char b[20000];
    for (int i = 0; i < 300; i += 8) {
        size_t w = 0;
        for (int k = i; k < PN_MIN(i + 8, 300); k++) { snprintf(id, sizeof id, "td-%03d", k); snprintf(t, sizeof t, "第 %d 件", k); w += (size_t)snprintf(b + w, sizeof b - w, "%s%s", k > i ? "," : "", td_(id, t, "")); }
        CHECK_STR(TODO_PART(f, 5, true, i == 0, i + 8 < 300, b, NULL), "ok");
    }
    CHECK_INT(pn_todo_add(f->c, mk("第 301 件")), PN_E_NOSPACE); CHECK_INT(N_OP(f), 0);
    CHECK_INT(pn_todo_set_done(f->c, "td-005", true), PN_OK);
    CHECK_INT(pn_todo_add(f->c, mk("第 301 件")), PN_E_NOSPACE);            /* 办完了手机还不知道的，不能清 */
    fake_run(f, 5100); ack_all(f, "todo_op");
    CHECK_INT(pn_todo_add(f->c, mk("第 301 件")), PN_OK);
    CHECK(pn_todo_find(f->c, "td-005") == NULL);
    CHECK_INT(((agenda_t *)pn_state(f->c, &pn_mod_agenda))->n_td, 300);
    fake_free(f);
}

/* ==================== 没对过时 ==================== */

PN_TEST(no_clock)
{
    fake_t *f = fake_new(NULL); f->epoch_ok = false; f->sv.linked = false; fake_boot(f, PN_BOOT_POWER_ON);
    fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL);
    pn_m_todo_t *t = mk("路上想到的"); CHECK_INT(pn_todo_add(f->c, t), PN_OK); fake_settle(f);
    char id[40]; PN_COPY(id, t->id);
    CHECK_INT(todo(f, id)->created_at, 0); CHECK_INT(todo(f, id)->g_text, 0);
    CHECK_INT(PAGE(f)->n, 1); CHECK_STR(PAGE(f)->rows[0].time, "随时"); CHECK_STR(PAGE(f)->now_text, "");
    CHECK_INT(pn_todo_snooze(f->c, id, AT(16, 0)), PN_E_STATE);
    CHECK_INT(pn_todo_set_done(f->c, id, true), PN_OK); fake_run(f, 5100);
    CHECK_INT(todo(f, id)->done_at, 0); CHECK_INT(todo(f, id)->g_state, 0); CHECK_INT(PAGE(f)->n_done, 1);
    CHECK_INT(N_OP(f), 2); CHECK_INT(pn_jn(op_todo(f, 1), "updated_at", -1), 0);
    /* 对上时以后，再改就有时间戳了 */
    fake_time(f, 2026, 11, 26, 14, 5);
    CHECK_INT(pn_todo_set_done(f->c, id, false), PN_OK); CHECK_INT(todo(f, id)->g_state, AT(14, 5));
    fake_free(f);
}

/* 手机的钟快几分钟、背夹的钟被拨回去：这次改动的时间戳仍然比原来的大，合并时不会输 */
PN_TEST(stamp_always_grows)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, td_("td-1", "发方案", "\"g_state\":1795675000,\"g_time\":1795675000")), "ok");      /* 14:36，比现在晚半小时 */
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); CHECK_INT(todo(f, "td-1")->g_state, 1795675001);
    fake_run(f, 5100);
    fake_time(f, 2026, 11, 25, 10, 0);
    CHECK_INT(pn_todo_set_done(f->c, "td-1", false), PN_OK); CHECK_INT(todo(f, "td-1")->g_state, 1795675002);
    fake_free(f);
}

/* ==================== 告诉手机 ==================== */

/* 断线时照样改、照样存进发件箱；重启以后没确认的再说一遍 */
PN_TEST(offline_then_reboot)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "一", ""), td_("td-2", "二", ""), td_("td-3", "三", ""))), "ok");
    phone(f, false);
    CHECK_HAS(PAGE(f)->synced, "手机没连上 · 上次同步 14:05");
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 5100);
    CHECK_INT(pn_todo_delete(f->c, "td-2"), PN_OK); fake_run(f, 5100);
    CHECK_INT(pn_todo_add(f->c, mk("新的")), PN_OK);
    CHECK_INT(N_OP(f), 3);
    for (int i = 0; i < f->sv.n_push; i++) CHECK(f->sv.push[i].flags & PN_PUSH_KEEP);
    fake_run(f, 2000);
    reboot(f);                                                              /* 发件箱里的没有回音了：连上以后再说一遍，手机合并几次都一样 */
    CHECK_INT(N_OP(f), 0);
    phone(f, true);
    CHECK_INT(N_OP(f), 3); OP_IS(f, 0, "done", "td-1"); OP_IS(f, 1, "del", "td-2"); CHECK_STR(pn_js(fake_push(f, "todo_op", 2), "what", ""), "add");
    ack_all(f, "todo_op"); fake_run(f, 40000);
    CHECK(pn_todo_find(f->c, "td-2") == NULL); CHECK_INT(((agenda_t *)pn_state(f->c, &pn_mod_agenda))->n_td, 3);
    reboot(f); phone(f, false); phone(f, true);
    CHECK_INT(N_OP(f), 0);                                                  /* 都确认过了 */
    CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_DONE);
    fake_free(f);
}

/* 五秒里断电：那一步留着，只是手机还不知道 */
PN_TEST(cut_during_undo)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, td_("td-1", "一", "")), "ok"); fake_run(f, 2000);
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 2000);
    cut(f, FAKE_CUT_SYNCED);
    CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_DONE);
    phone(f, true);
    CHECK_INT(N_OP(f), 1); OP_IS(f, 0, "done", "td-1");
    fake_push_clear(f);
    fake_free(f);
}

PN_TEST(power_off_settles)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, td_("td-1", "一", "")), "ok"); fake_run(f, 2000);
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK);
    CHECK_INT(f->sv.n_settling, 1);
    note(f, PN_BUS_POWER_OFF, 0);
    CHECK_INT(N_OP(f), 1); CHECK_INT(f->sv.n_settling, 0);                  /* 不用再等，马上写完 */
    CHECK(disk_has(f, "todo00", "\"done\""));
    fake_free(f);
}

/* 手机不认：它会用 todo_sync 送来它那份，不再纠缠。被发件箱挤掉的：等一会儿再交 */
PN_TEST(refused_and_squeezed)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "一", ""), td_("td-2", "二", ""))), "ok");
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 5100);
    fake_push_ack(f, "todo_op", 0, PN_E_STATE); fake_run(f, 130000);
    CHECK_INT(N_OP(f), 1);
    CHECK_INT(pn_todo_set_done(f->c, "td-2", true), PN_OK); fake_run(f, 5100);
    fake_push_ack(f, "todo_op", 1, PN_E_NOSPACE);
    CHECK_INT(N_OP(f), 2);
    fake_run(f, 61000);
    CHECK_INT(N_OP(f), 3); OP_IS(f, 2, "done", "td-2");
    /* 别的推送挤着时不去凑热闹 */
    fake_push_ack(f, "todo_op", 2, PN_E_NOSPACE);
    g_box = 8; fake_run(f, 130000); CHECK_INT(N_OP(f), 3);
    g_box = 7; fake_run(f, 61000); CHECK_INT(N_OP(f), 4);
    g_box = 0;
    fake_push_ack(f, "todo_op", 3, PN_OK); fake_run(f, 130000); CHECK_INT(N_OP(f), 4);
    fake_free(f);
}

/* 连着办完两件：第一件当场就算定了，告诉手机，不等五秒 */
PN_TEST(done_one_after_another)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "一", ""), td_("td-2", "二", ""))), "ok");
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); CHECK_INT(N_OP(f), 0);
    CHECK_INT(pn_todo_set_done(f->c, "td-2", true), PN_OK); CHECK_INT(N_OP(f), 1); OP_IS(f, 0, "done", "td-1"); fake_settle(f); CHECK_STR(PAGE(f)->undo, "已完成「二」");
    fake_run(f, 5100); CHECK_INT(N_OP(f), 2); OP_IS(f, 1, "done", "td-2");
    fake_push_clear(f);
    fake_free(f);
}

/* 几次改动并成一次说：手机没见过的还是「新建」；改动还没说、又响过了的，说的是那次改动 */
PN_TEST(merged_into_one_op)
{
    fake_t *f = up(); pn_m_todo_t *t = mk("新的"); char id[40];
    CHECK_INT(pn_todo_add(f->c, t), PN_OK); PN_COPY(id, t->id); fake_push_ack(f, "todo_op", 0, PN_E_NOSPACE);          /* 被发件箱挤掉了 */
    CHECK_INT(pn_todo_set_done(f->c, id, true), PN_OK); fake_run(f, 5100);
    CHECK_INT(N_OP(f), 2); OP_IS(f, 1, "add", id); CHECK_STR(pn_js(op_todo(f, 1), "state", ""), "done"); CHECK_INT(pn_jn(op_todo(f, 1), "g_state", 0), AT(14, 5) + 1);        /* 同一秒里改的，时刻也要比新建时大 */
    CHECK_STR(TODO_ADD(f, 1, td_("td-1", "一", ""), NULL), "ok"); const int64_t now = ag_now(f->c);
    CHECK_INT(pn_todo_snooze(f->c, "td-1", now + 2), PN_OK); fake_run(f, 2100);
    CHECK(card(f, "rm-td-1") != NULL); CHECK_INT(N_OP(f), 3); OP_IS(f, 2, "later", "td-1"); CHECK_INT(pn_jn(op_todo(f, 2), "reminded_at", 0), now + 2); CHECK_INT(pn_jn(op_todo(f, 2), "snooze_until", 0), now + 2);
    fake_push_clear(f);
    fake_free(f);
}

/* 每种动作都盖上自己那一组的时刻：手机就靠它比新旧 */
PN_TEST(every_op_is_stamped)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "一", "\"g_text\":5,\"g_time\":5,\"g_state\":5"), td_("td-2", "二", ""), td_("td-3", "三", "\"state\":\"done\",\"done_at\":1795660000"))), "ok");
    CHECK_INT(pn_todo_snooze(f->c, "td-1", AT(20, 0)), PN_OK); fake_run(f, 60000); CHECK_INT(pn_jn(op_todo(f, 0), "g_time", 0), AT(14, 5)); CHECK_INT(pn_jn(op_todo(f, 0), "g_state", 0), 5); CHECK_INT(pn_jn(op_todo(f, 0), "g_text", 0), 5);
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 60000); CHECK_INT(pn_jn(op_todo(f, 1), "g_state", 0), AT(14, 6)); CHECK_INT(pn_jn(op_todo(f, 1), "done_at", 0), AT(14, 6));
    CHECK_INT(pn_todo_delete(f->c, "td-2"), PN_OK); fake_run(f, 60000); OP_IS(f, 2, "del", "td-2"); CHECK_STR(pn_js(op_todo(f, 2), "state", ""), "deleted"); CHECK_INT(pn_jn(op_todo(f, 2), "g_state", 0), AT(14, 7)); CHECK_INT(pn_jn(op_todo(f, 2), "updated_at", 0), AT(14, 7));
    CHECK_INT(pn_todo_set_done(f->c, "td-3", false), PN_OK); OP_IS(f, 3, "reopen", "td-3"); CHECK_INT(pn_jn(op_todo(f, 3), "g_state", 0), AT(14, 8)); CHECK(!cJSON_HasObjectItem(op_todo(f, 3), "done_at"));
    fake_push_clear(f);
    fake_free(f);
}

/* 从来没告诉过手机的新建，删掉就当没有过 */
PN_TEST(add_unsent_then_delete)
{
    fake_t *f = up(); pn_m_todo_t *t = mk("新的"); char id[40];
    CHECK_INT(pn_todo_add(f->c, t), PN_OK); PN_COPY(id, t->id);
    fake_push_ack(f, "todo_op", 0, PN_E_NOSPACE);                           /* 没交出去 */
    g_box = 60;
    CHECK_INT(pn_todo_delete(f->c, id), PN_OK); fake_run(f, 5100);
    CHECK_INT(N_OP(f), 1); CHECK_INT(((agenda_t *)pn_state(f->c, &pn_mod_agenda))->n_td, 0);
    g_box = 0; fake_run(f, 61000); CHECK_INT(N_OP(f), 1);
    fake_free(f);
}

/* 改了又改：只认最后一次的回音 */
PN_TEST(late_ack_of_an_older_edit)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, td_("td-1", "一", "")), "ok");
    CHECK_INT(pn_todo_snooze(f->c, "td-1", AT(20, 0)), PN_OK); fake_run(f, 5100);
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 1000);
    fake_push_ack(f, "todo_op", 0, PN_OK);                                  /* 推迟的回音，这时「完成」还能撤 */
    fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL); fake_in(f, PN_IN_UNDO, 0, 0, NULL);
    CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_OPEN); CHECK_INT(todo(f, "td-1")->snooze_until, AT(20, 0));
    fake_run(f, 70000); CHECK_INT(N_OP(f), 1);                              /* 推迟已经确认过，完成已经撤了：没有要说的 */
    CHECK_INT(pn_todo_snooze(f->c, "td-1", AT(21, 0)), PN_OK); fake_run(f, 5100);
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 5100);
    CHECK_INT(N_OP(f), 3);
    fake_push_ack(f, "todo_op", 1, PN_OK); fake_run(f, 1500);
    cJSON *d = disk(f, "todo00"); CHECK(((int)pn_jn(cJSON_GetArrayItem(cJSON_GetObjectItem(d, "items"), 0), "x", 0) & 2) != 0); cJSON_Delete(d);
    fake_push_clear(f);
    fake_free(f);
}

/* ==================== 两边都改 ==================== */

/* docs/06 第 9.1 节的表，从背夹这头走一遍 */
PN_TEST(both_sides)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, LIST(td_("td-a", "A", "\"due\":1795683600"), td_("td-b", "B", "\"due\":1795683600"), td_("td-c", "C", ""), td_("td-d", "D", "\"due\":1795683600"), td_("td-f", "F", "\"due\":1795683600"))), "ok");
    fake_run(f, 1000); phone(f, false);
    CHECK_INT(pn_todo_set_done(f->c, "td-a", true), PN_OK); fake_run(f, 5100);
    TO(f, AT(14, 20)); CHECK_INT(pn_todo_snooze(f->c, "td-b", AT(18, 0)), PN_OK); fake_run(f, 5100);
    CHECK_INT(pn_todo_delete(f->c, "td-c"), PN_OK); fake_run(f, 5100);
    CHECK_INT(pn_todo_set_done(f->c, "td-d", true), PN_OK); fake_run(f, 5100);
    pn_m_todo_t *e = mk("E 背夹上加的"); CHECK_INT(pn_todo_add(f->c, e), PN_OK); char eid[40]; PN_COPY(eid, e->id);
    phone(f, true);
    /* 手机合并完送回来之前，先发来它那边改过的样子 */
    CHECK_STR(TODO_ADD(f, 2, LIST(td_("td-a", "A 改了字", "\"due\":1795683600,\"g_text\":1795673400"), td_("td-b", "B", "\"due\":1795683600,\"snooze_until\":1795683600,\"g_time\":1795673400"),
        td_("td-c", "C 改了字", "\"g_text\":1795673400"), td_("td-d", "D", "\"due\":1795683600,\"snooze_until\":1795690800,\"g_time\":1795674500")), NULL), "ok");
    CHECK_INT(todo(f, "td-a")->state, PNE_TODO_STATE_DONE); CHECK_STR(todo(f, "td-a")->title, "A 改了字");
    CHECK_INT(todo(f, "td-b")->snooze_until, AT(18, 0));                    /* 背夹 14:20 改的，比手机 14:10 晚 */
    CHECK(pn_todo_find(f->c, "td-c") == NULL);
    CHECK_INT(todo(f, "td-d")->state, PNE_TODO_STATE_DONE);                 /* 一边完成、一边推迟：算完成 */
    CHECK(pn_todo_find(f->c, eid) != NULL);
    /* 手机发来一整份，里面没有 E（它还没收到）：E 留着 */
    CHECK_STR(TODO(f, 3, LIST(td_("td-a", "A 改了字", "\"due\":1795683600,\"g_text\":1795673400"), td_("td-f", "F", ""))), "ok");
    CHECK(pn_todo_find(f->c, eid) != NULL); CHECK(pn_todo_find(f->c, "td-b") == NULL);
    CHECK_INT(todo(f, "td-a")->state, PNE_TODO_STATE_DONE);
    fake_push_clear(f);
    fake_free(f);
}

/* 手机确认 E 收到了，可那份整的是在它收到之前拍的：也不能拿走 */
PN_TEST(full_sync_races_with_add)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, td_("td-1", "一", "")), "ok");
    CHECK_STR(TODO_PART(f, 2, true, true, true, td_("td-1", "一", ""), NULL), "ok");
    pn_m_todo_t *t = mk("刚加的"); CHECK_INT(pn_todo_add(f->c, t), PN_OK); char id[40]; PN_COPY(id, t->id);
    fake_push_ack(f, "todo_op", 0, PN_OK);
    CHECK_STR(TODO_PART(f, 2, true, false, false, td_("td-2", "二", ""), NULL), "ok");
    CHECK(pn_todo_find(f->c, id) != NULL); CHECK_INT(g_n, 3);
    CHECK_STR(TODO(f, 3, LIST(td_("td-1", "一", ""), td_("td-2", "二", ""))), "ok");          /* 下一份整的里还是没有：真没了 */
    CHECK(pn_todo_find(f->c, id) == NULL);
    fake_free(f);
}

/* 正在撤销期里，手机那边也改了同一条：这一步就算定了，撤不回去，也不会盖掉手机的改动 */
PN_TEST(phone_edits_during_undo)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "一", ""), td_("td-2", "二", ""))), "ok");
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 1000);
    CHECK_STR(TODO_ADD(f, 2, td_("td-2", "二改", "\"g_text\":1795673000"), NULL), "ok");      /* 别的一条：不碍事 */
    CHECK_STR(PAGE(f)->undo, "已完成「一」");
    CHECK_STR(TODO_ADD(f, 3, td_("td-1", "一", ""), NULL), "ok");                             /* 同一条，但手机没改过：也不碍事 */
    CHECK_STR(PAGE(f)->undo, "已完成「一」"); CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_DONE);
    CHECK_STR(TODO_ADD(f, 4, td_("td-1", "一改", "\"g_text\":1795673000"), NULL), "ok");
    CHECK_STR(PAGE(f)->undo, ""); CHECK_INT(N_OP(f), 1);
    CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_DONE); CHECK_STR(todo(f, "td-1")->title, "一改");
    fake_in(f, PN_IN_UNDO, 0, 0, NULL); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
    /* 正在撤销期里，手机把它删了 */
    CHECK_INT(pn_todo_set_done(f->c, "td-2", true), PN_OK); fake_run(f, 500);
    CHECK_STR(TODO_ADD(f, 5, "", "\"td-2\""), "ok");
    CHECK_STR(PAGE(f)->undo, ""); CHECK(pn_todo_find(f->c, "td-2") == NULL);
    fake_run(f, 6000); CHECK_INT(N_OP(f), 1);
    fake_free(f);
}

/* 手机合并好送回来的就是背夹现在的样子：不再多说一遍 */
PN_TEST(echo_settles)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, td_("td-1", "一", "")), "ok");
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 5100);
    cJSON *t = cJSON_Duplicate(op_todo(f, 0), 1); cJSON_AddNumberToObject(t, "rev", 9); char *s = cJSON_PrintUnformatted(t);
    CHECK_STR(TODO_ADD(f, 2, s, NULL), "ok");                               /* 先收到它送回来的，确认还在路上 */
    CHECK_INT(todo(f, "td-1")->rev, 9); CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_DONE);
    phone(f, false); phone(f, true); fake_run(f, 61000);
    CHECK_INT(N_OP(f), 1);
    fake_push_ack(f, "todo_op", 0, PN_OK);
    for (int i = 0; i < 3; i++) CHECK_STR(TODO_ADD(f, 3 + (unsigned)i, s, NULL), "ok");       /* 同一份再来三遍 */
    CHECK_INT(((agenda_t *)pn_state(f->c, &pn_mod_agenda))->n_td, 1); CHECK_INT(N_OP(f), 1);
    cJSON_Delete(t); free(s);
    fake_free(f);
}

/* ==================== 重复的 ==================== */

PN_TEST(repeat_next)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, LIST(td_("td-0123456789abcdef", "写日报", "\"repeat\":\"workday\",\"due\":1795683600,\"remind_at\":1795683000"), td_("td-2", "别的", ""))), "ok");
    CHECK_INT(pn_todo_set_done(f->c, "td-0123456789abcdef", true), PN_OK); fake_settle(f);
    CHECK_INT(((agenda_t *)pn_state(f->c, &pn_mod_agenda))->n_td, 2);       /* 还能撤，先不生成 */
    fake_run(f, 5100);
    CHECK_INT(N_OP(f), 2); OP_IS(f, 0, "done", "td-0123456789abcdef");
    const cJSON *n = op_todo(f, 1);
    OP_IS(f, 1, "add", "td-0123456789abcdef-20261127");
    CHECK_INT(pn_jn(n, "due", 0), AT(17, 0) + DAY_S); CHECK_INT(pn_jn(n, "remind_at", 0), AT(16, 50) + DAY_S); CHECK_STR(pn_js(n, "state", ""), "open"); CHECK_STR(pn_js(n, "repeat", ""), "workday");
    /* 又点回来再勾一次：下一次已经有了，不重复生成 */
    ack_all(f, "todo_op");
    CHECK_INT(pn_todo_set_done(f->c, "td-0123456789abcdef", false), PN_OK); CHECK_INT(pn_todo_set_done(f->c, "td-0123456789abcdef", true), PN_OK); fake_run(f, 5100);
    CHECK_INT(((agenda_t *)pn_state(f->c, &pn_mod_agenda))->n_td, 3); CHECK_INT(N_OP(f), 4);
    /* 手机上勾掉的由手机生成，背夹不掺和 */
    CHECK_STR(TODO_ADD(f, 2, td_("td-9", "每天", "\"repeat\":\"daily\",\"due\":1795683600,\"state\":\"done\",\"done_at\":1795673000,\"g_state\":1795673000"), NULL), "ok");
    fake_run(f, 6000); CHECK_INT(((agenda_t *)pn_state(f->c, &pn_mod_agenda))->n_td, 4); CHECK_INT(N_OP(f), 4);
    fake_push_clear(f);
    fake_free(f);
}

PN_TEST(repeat_undone)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, td_("td-1", "写日报", "\"repeat\":\"daily\",\"due\":1795683600")), "ok");
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 4900);
    fake_in(f, PN_IN_UNDO, 0, 0, NULL); fake_run(f, 10000);
    CHECK_INT(((agenda_t *)pn_state(f->c, &pn_mod_agenda))->n_td, 1); CHECK_INT(N_OP(f), 0);
    fake_free(f);
}

/* 勾掉以后五秒内断电：重启连上再交出去时，下一次也一起生成，只有一条 */
PN_TEST(repeat_after_cut)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, td_("td-1", "写日报", "\"repeat\":\"daily\",\"due\":1795683600")), "ok"); fake_run(f, 2000);
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 2000);
    cut(f, FAKE_CUT_TORN); phone(f, true);
    CHECK_INT(N_OP(f), 2); OP_IS(f, 0, "done", "td-1"); OP_IS(f, 1, "add", "td-1-20261127");
    fake_run(f, 2000); reboot(f); phone(f, true);
    CHECK_INT(((agenda_t *)pn_state(f->c, &pn_mod_agenda))->n_td, 2);
    fake_push_clear(f);
    fake_free(f);
}

/* ==================== 收尾 ==================== */

PN_TEST(done_are_kept_30_days)
{
    fake_t *f = up();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "昨天办完的", "\"state\":\"done\",\"done_at\":1795590000"), td_("td-2", "没办完的", ""))), "ok");
    for (int d = 1; d <= 29; d++) { fake_run(f, 86400000); CHECK(pn_todo_find(f->c, "td-1") != NULL); }
    fake_run(f, 2 * 86400000LL);
    CHECK(pn_todo_find(f->c, "td-1") == NULL); CHECK(pn_todo_find(f->c, "td-2") != NULL);
    CHECK_INT(N_OP(f), 0);                                                  /* 手机那边也是 30 天，不用互相通知 */
    fake_free(f);
}

PN_TEST(hundred_times)
{
    fake_t *f = up_counted(); char id[40];
    CHECK_STR(TODO(f, 1, td_("td-1", "一", "")), "ok"); fake_run(f, 2000);
    const int live = g_live;
    for (int i = 0; i < 100; i++) {
        CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, i % 7 * 900);
        CHECK_INT(pn_todo_set_done(f->c, "td-1", false), PN_OK); fake_settle(f);
        pn_m_todo_t *t = mk("临时的"); CHECK_INT(pn_todo_add(f->c, t), PN_OK); PN_COPY(id, t->id); ack_all(f, "todo_op");
        CHECK_INT(pn_todo_delete(f->c, id), PN_OK); fake_run(f, 5100); ack_all(f, "todo_op");
        if (f->sv.n_push > 300) fake_push_clear(f);
    }
    fake_run(f, 40000);
    CHECK_INT(((agenda_t *)pn_state(f->c, &pn_mod_agenda))->n_td, 1); CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_OPEN);
    CHECK_INT(g_live, live); CHECK_INT(f->sv.n_settling, 0);
    fake_free(f);
}

PN_MAIN()
