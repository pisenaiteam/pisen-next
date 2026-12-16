/* 和真的线路（link/、bind/）、真的推送卡（home/）一起跑，对面是一台说真协议的假手机：
 * 确认、重发、断线补发、断电、解绑，看手机那头到底收到什么 */
#include "agenda_t.h"
#include "fake_phone.h"

static phone_t *meet(fake_t *f)
{
    fake_boot(f, PN_BOOT_POWER_ON);
    phone_t *p = phone_new(f, 0, PN_LINE_BLE);
    if (!phone_ready(p)) PN_FAIL_("没连上");
    return p;
}
static const char *pack(const char *list, unsigned rev, const char *items)
{
    static char b[8000]; snprintf(b, sizeof b, "{\"rev\":%u,\"full\":true,\"first\":true,\"more\":false,\"%s\":[%s]}", rev, list, items); return b;
}
static const cJSON *op_at(const phone_t *p, int nth) { return cJSON_GetObjectItem(phone_push(p, "todo_op", nth), "todo"); }
/* 手机那头最后听说的这一条 */
static const cJSON *heard(const phone_t *p, const char *id)
{
    for (int i = phone_push_n(p, "todo_op") - 1; i >= 0; i--) if (!strcmp(pn_js(op_at(p, i), "id", ""), id)) return op_at(p, i);
    return NULL;
}
static const char *put_act(phone_t *p, const char *act, const char *st, const char *more)
{
    static const char *e; char b[700];
    snprintf(b, sizeof b, "{\"act_id\":\"%s\",\"run\":\"ding_join\",\"st\":\"%s\"%s}", act, st, more ? more : "");
    cJSON_Delete(phone_call(p, "act_put", b, &e));
    return e;
}

PN_TEST(told_once_and_never_again)
{
    fake_t *f = fake_new(NULL); phone_t *p = meet(f); REQUIRE(p->in);
    PHONE_OK(p, "cal_sync", pack("events", 3, LIST(ev_("ev-1", "产品评审", AT(16, 0), 60, "\"join\":true"), ev_("ev-2", "晚饭", AT(19, 0), 60, ""))));
    PHONE_OK(p, "todo_sync", pack("items", 4, LIST(td_("td-1", "发方案", ""), td_("td-2", "交报销", ""))));
    fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL); CHECK_INT(PAGE(f)->n, 4); CHECK_STR(PAGE(f)->synced, "");
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); phone_run(f, 4900); CHECK_INT(phone_push_n(p, "todo_op"), 0);          /* 还能撤销，先不说 */
    phone_run(f, 200); REQUIRE(phone_push_n(p, "todo_op") == 1); CHECK_STR(pn_js(phone_push(p, "todo_op", 0), "what", ""), "done"); CHECK_STR(pn_js(op_at(p, 0), "state", ""), "done"); CHECK(phone_push_at(p, "todo_op", 0)->acked);
    /* 确认丢在半路：同一条再来一次，不是两条 */
    p->lose_out = 1; CHECK_INT(pn_todo_set_done(f->c, "td-2", true), PN_OK); phone_run(f, 9000); CHECK_INT(phone_push_n(p, "todo_op"), 2); CHECK_INT(phone_push_at(p, "todo_op", 1)->again, 1);
    phone_run(f, 40000);
    fake_power_cut(f, FAKE_CUT_SYNCED); REQUIRE(phone_ready(p)); phone_run(f, 180000);
    CHECK_INT(phone_push_n(p, "todo_op"), 2); CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_DONE); CHECK_INT(pn_outbox_count(f->c), 0);       /* 手机确认过的，重启也不再说 */
    phone_free(f); fake_free(f);
}

/* 走远了办的几件，中间还断了电：回来全都说到，说完就安静 */
PN_TEST(away_then_power_cut)
{
    for (int how = FAKE_CUT_SYNCED; how <= FAKE_CUT_TORN; how++) {
        fake_t *f = fake_new(NULL); phone_t *p = meet(f); REQUIRE(p->in); static pn_m_todo_t t; char id[40];
        PHONE_OK(p, "todo_sync", pack("items", 4, LIST(td_("td-1", "发方案", ""), td_("td-2", "交报销", ""), td_("td-3", "订蛋糕", "")))); phone_run(f, 2000);
        phone_away(p);
        CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); phone_run(f, 6000); CHECK_INT(pn_todo_snooze(f->c, "td-2", AT(20, 0)), PN_OK); phone_run(f, 6000); CHECK_INT(pn_todo_delete(f->c, "td-3"), PN_OK); phone_run(f, 6000);
        memset(&t, 0, sizeof t); PN_COPY(t.title, "路上想起来的"); CHECK_INT(pn_todo_add(f->c, &t), PN_OK); PN_COPY(id, t.id); CHECK_INT(phone_push_n(p, "todo_op"), 0);
        phone_run(f, 3000); fake_power_cut(f, (fake_cut_t)how);
        REQUIRE(phone_ready(p)); phone_run(f, 10000);
        const int n = phone_push_n(p, "todo_op"); CHECK(n >= 4 && n <= 8);                                   /* 发件箱里的先来；背夹不知道哪些送到了，各再说一遍也可以 */
        const cJSON *a = heard(p, "td-1"), *b = heard(p, "td-2"), *c = heard(p, "td-3"), *d = heard(p, id); REQUIRE(a && b && c && d);
        CHECK_STR(pn_js(a, "state", ""), "done"); CHECK_INT(pn_jn(b, "snooze_until", 0), AT(20, 0)); CHECK_STR(pn_js(c, "state", ""), "deleted"); CHECK_STR(pn_js(d, "title", ""), "路上想起来的");
        CHECK_STR(pn_js(phone_push(p, "todo_op", -1), "what", ""), "add");                                   /* 说到第二遍也还是「新建」 */
        phone_run(f, 300000); CHECK_INT(phone_push_n(p, "todo_op"), n); CHECK_INT(pn_outbox_count(f->c), 0);
        /* 删掉的那条，手机听到了才真的拿掉 */
        CHECK_INT(((agenda_t *)pn_state(f->c, &pn_mod_agenda))->n_td, 3); fake_power_cut(f, FAKE_CUT_SYNCED); REQUIRE(phone_ready(p)); phone_run(f, 180000); CHECK_INT(phone_push_n(p, "todo_op"), n);
        phone_free(f); fake_free(f);
    }
}

PN_TEST(join_for_real)
{
    fake_t *f = fake_new(NULL); phone_t *p = meet(f); REQUIRE(p->in); char id[40];
    PHONE_OK(p, "cal_sync", pack("events", 3, ev_("ev-1", "产品评审", AT(14, 10), 60, "\"join\":true")));
    int no = pn_act_do(f->c, PNE_RUN_DING_JOIN, NULL, "ev-1", NULL, true); CHECK(no > 0); phone_run(f, 100);
    const cJSON *q = phone_push(p, "act_do", -1); REQUIRE(q); PN_COPY(id, pn_js(q, "act_id", "")); CHECK_STR(id, pn_act_get(f->c, no)->act_id); CHECK_STR(pn_js(q, "run", ""), "ding_join"); CHECK_STR(pn_js(q, "ref", ""), "ev-1");
    CHECK_INT(OV(f), PN_OV_JOIN); CHECK_STR(put_act(p, id, "accepted", NULL), "ok"); CHECK_STR(put_act(p, id, "running", ",\"title\":\"正在打开钉钉\""), "ok"); CHECK_STR(JOINV(f)->title, "正在打开钉钉");
    CHECK_STR(put_act(p, id, "handed_off", ",\"title\":\"已在手机上打开钉钉\""), "ok"); CHECK_STR(JOINV(f)->title, "已在手机上打开钉钉"); CHECK_INT(phone_push_n(p, "poke"), 0); phone_run(f, 10100); CHECK_INT(phone_push_n(p, "poke"), 1); CHECK_STR(pn_js(phone_push(p, "poke", 0), "why", ""), "meeting_check");
    CHECK_STR(put_act(p, id, "success", ",\"title\":\"已入会\""), "ok"); CHECK_STR(JOINV(f)->title, "已入会"); phone_run(f, 60000); CHECK_INT(phone_push_n(p, "poke"), 1);
    /* 半路丢了：同一条再发，手机只当一件 */
    p->lose_in = 1; no = pn_act_do(f->c, PNE_RUN_NAV, NULL, NULL, "科兴科学园", true); phone_run(f, 3200); CHECK_INT(phone_push_n(p, "act_do"), 2); CHECK_INT(pn_act_get(f->c, no)->st, PNE_ACT_ST_ACCEPTED);
    /* 手机一直不吭声：发三遍就算了，再也不发。后来它说办成了，就是办成了 */
    p->ack = false; no = pn_act_do(f->c, PNE_RUN_DING_JOIN, NULL, "ev-1", NULL, true); phone_run(f, 100); PN_COPY(id, pn_act_get(f->c, no)->act_id); phone_run(f, 9500);
    CHECK_INT(phone_push_at(p, "act_do", 2)->again, 2); CHECK_INT(pn_act_get(f->c, no)->st, PNE_ACT_ST_FAILED); phone_run(f, 120000); CHECK_INT(phone_push_n(p, "act_do"), 3); CHECK_INT(phone_push_at(p, "act_do", 2)->again, 2);
    CHECK_STR(put_act(p, id, "success", NULL), "ok"); CHECK_INT(pn_act_get(f->c, no)->st, PNE_ACT_ST_SUCCESS);
    /* 没等到确认就走远了：不知道办没办，去手机上看；回来也不重发 */
    no = pn_act_do(f->c, PNE_RUN_CALLBACK, NULL, NULL, "cl-1", true); phone_run(f, 1000); CHECK_INT(phone_push_n(p, "act_do"), 4); phone_away(p); phone_run(f, 100); CHECK_INT(pn_act_get(f->c, no)->st, PNE_ACT_ST_UNKNOWN);
    CHECK_INT(pn_act_do(f->c, PNE_RUN_CALLBACK, NULL, NULL, "cl-2", true), PN_E_LINK);
    p->ack = true; REQUIRE(phone_ready(p)); phone_run(f, 120000); CHECK_INT(phone_push_n(p, "act_do"), 4);
    phone_free(f); fake_free(f);
}

/* 在手机上解绑：正等着确认的、正攒在发件箱里的、盘上的、画面里的，一样都不剩；清空时不往对话里写话 */
PN_TEST(unbound_by_the_phone)
{
    fake_t *f = fake_new(NULL); phone_t *p = meet(f); REQUIRE(p->in);
    PHONE_OK(p, "cal_sync", pack("events", 3, ev_("ev-1", "机密评审", AT(16, 0), 60, "\"join\":true"))); PHONE_OK(p, "todo_sync", pack("items", 4, LIST(td_("td-1", "机密方案", "\"remind_at\":1795676400"), td_("td-2", "机密报销", ""))));
    fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL); phone_run(f, 40000); CHECK(disk_has(f, "todo00", "机密")); CHECK(mem_has(fake_m(f), sizeof(pn_model_t), "机密"));
    p->ack = false; CHECK(pn_act_do(f->c, PNE_RUN_DING_JOIN, NULL, "ev-1", NULL, true) > 0); CHECK_INT(pn_todo_set_done(f->c, "td-2", true), PN_OK); phone_run(f, 5500);
    const int talks = f->sv.n_talk; CHECK_INT(pn_outbox_count(f->c), 1);
    CHECK_STR(phone_unbind(p), "OK"); phone_run(f, 10000);
    CHECK(!pn_bound(f->c)); CHECK_INT(f->sv.n_talk, talks); CHECK_INT(pn_outbox_count(f->c), 0); CHECK(!pn_todo_find(f->c, "td-1")); CHECK(!pn_cal_find(f->c, "ev-1")); CHECK(!pn_act_get(f->c, 1));
    CHECK(!disk_has(f, "todo00", "机密")); CHECK(!disk_has(f, "cal", "机密")); CHECK(!disk_has(f, "act", "ac-")); CHECK(!disk_has(f, "outbox", "机密"));
    CHECK(!mem_has(pn_state(f->c, &pn_mod_agenda), pn_mod_agenda.state_size, "机密")); CHECK(!mem_has(pn_state(f->c, &pn_mod_act), pn_mod_act.state_size, "ev-1")); CHECK(!mem_has(&fake_m(f)->agenda, sizeof fake_m(f)->agenda, "机密")); CHECK(!mem_has(&fake_m(f)->join, sizeof fake_m(f)->join, "机密"));
    TO(f, AT(15, 0)); phone_run(f, 60000); CHECK_INT(pn_card_count(f->c), 0);
    /* 再绑上：从头来 */
    p->ack = true; REQUIRE(phone_ready(p)); phone_push_clear(p); PHONE_OK(p, "todo_sync", pack("items", 1, td_("td-1", "新的", ""))); phone_run(f, 60000);
    CHECK_STR(todo(f, "td-1")->title, "新的"); CHECK_INT(phone_push_n(p, "todo_op"), 0); CHECK_INT(phone_push_n(p, "act_do"), 0); CHECK(disk_has(f, "todo00", "新的"));
    phone_free(f); fake_free(f);
}

PN_MAIN()
