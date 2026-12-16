/* 同步：日程、待办、跟进怎么进来，半批怎么办，装不下怎么办，坏的怎么挡 */
#include "agenda_t.h"
#include "pn_diag_gen.h"

/* ==================== 日程 ==================== */

PN_TEST(cal_one_batch)
{
    fake_t *f = up_page();
    CHECK_STR(CAL(f, 7, LIST(ev_("ev-b", "产品评审", AT(14, 30), 60, "\"join\":true,\"who\":\"李娜\",\"people\":6"), ev_("ev-a", "晨会", AT(9, 0), 15, ""))), "ok");
    CHECK_INT(g_rev, 7); CHECK_INT(g_n, 2);
    CHECK_INT(pn_cal_rev(f->c), 7);
    CHECK(f->sv.n_state_dirty > 0);                             /* 版本变了，手机要知道 */
    REQUIRE(PAGE(f)->n == 2);
    CHECK_STR(PAGE(f)->rows[0].id, "ev-a");                     /* 按时间排，不按来的先后 */
    CHECK_STR(PAGE(f)->rows[1].title, "产品评审");
    const pn_m_event_t *e = pn_cal_find(f->c, "ev-b");
    REQUIRE(e != NULL);
    CHECK_INT(e->people, 6); CHECK(e->join);
    CHECK(pn_cal_find(f->c, "ev-x") == NULL); CHECK(pn_cal_find(f->c, "") == NULL); CHECK(pn_cal_find(f->c, NULL) == NULL);
    CHECK_INT(fake_trace_n(f, PN_T_CAL_STORE), 0);              /* 还没写进去 */
    fake_run(f, 1000);
    CHECK_INT(fake_trace_n(f, PN_T_CAL_STORE), 1);
    CHECK_INT(f->sv.trace[f->sv.n_trace - 1].a, 2);
    cJSON *d = disk(f, "cal");
    CHECK_INT(pn_jn(d, "rev", 0), 7); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(d, "items")), 2);
    cJSON_Delete(d);
    fake_free(f);
}

/* 没到最后一批，画面和旧数据都不动 */
PN_TEST(cal_batches_switch_at_the_end)
{
    fake_t *f = up_page();
    CHECK_STR(CAL(f, 1, ev_("ev-old", "旧的", AT(16, 0), 30, "")), "ok");
    CHECK_STR(CAL_PART(f, 2, true, true, true, ev_("ev-1", "一", AT(15, 0), 30, ""), NULL), "ok");
    CHECK_INT(g_rev, 1); CHECK_INT(g_n, 1);                     /* 回的是手上这一版 */
    CHECK_STR(CAL_PART(f, 2, true, false, true, ev_("ev-2", "二", AT(15, 30), 30, ""), NULL), "ok");
    CHECK_INT(PAGE(f)->n, 1); CHECK_STR(PAGE(f)->rows[0].id, "ev-old");
    CHECK_STR(CAL_PART(f, 2, true, false, false, ev_("ev-3", "三", AT(17, 0), 30, ""), NULL), "ok");
    CHECK_INT(g_rev, 2); CHECK_INT(g_n, 3);
    CHECK_INT(at_row(f, "ev-old"), -1); CHECK_INT(PAGE(f)->n, 3);
    /* 空的一整份 = 全清 */
    CHECK_STR(CAL(f, 3, ""), "ok");
    CHECK_INT(g_n, 0); CHECK_INT(PAGE(f)->n, 0);
    fake_free(f);
}

PN_TEST(cal_half_is_dropped)
{
    fake_t *f = up_page();
    CHECK_STR(CAL(f, 1, ev_("ev-old", "旧的", AT(16, 0), 30, "")), "ok");
    /* 发到一半断了 */
    CHECK_STR(CAL_PART(f, 2, true, true, true, ev_("ev-1", "一", AT(15, 0), 30, ""), NULL), "ok");
    phone(f, false); phone(f, true);
    CHECK_STR(CAL_PART(f, 2, true, false, false, ev_("ev-2", "二", AT(15, 30), 30, ""), NULL), "busy");
    CHECK_INT(pn_cal_rev(f->c), 1); CHECK_INT(PAGE(f)->n, 1); CHECK_STR(PAGE(f)->rows[0].id, "ev-old");
    /* 发到一半没有下文 */
    CHECK_STR(CAL_PART(f, 2, true, true, true, ev_("ev-1", "一", AT(15, 0), 30, ""), NULL), "ok");
    fake_run(f, 31000);
    CHECK_STR(CAL_PART(f, 2, true, false, false, ev_("ev-2", "二", AT(15, 30), 30, ""), NULL), "busy");
    /* 版本对不上、整份和增量混着来 */
    CHECK_STR(CAL_PART(f, 2, true, true, true, "", NULL), "ok");
    CHECK_STR(CAL_PART(f, 3, true, false, false, "", NULL), "busy");
    CHECK_STR(CAL_PART(f, 2, true, true, true, "", NULL), "ok");
    CHECK_STR(CAL_PART(f, 2, false, false, false, "", NULL), "busy");
    CHECK_INT(pn_cal_rev(f->c), 1); CHECK_INT(PAGE(f)->n, 1);
    /* 从头再来就好 */
    CHECK_STR(CAL(f, 4, ev_("ev-9", "新的", AT(18, 0), 30, "")), "ok");
    CHECK_STR(PAGE(f)->rows[0].id, "ev-9");
    fake_free(f);
}

PN_TEST(cal_increment)
{
    fake_t *f = up_page();
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-1", "一", AT(15, 0), 30, ""), ev_("ev-2", "二", AT(16, 0), 30, ""), ev_("ev-3", "三", AT(17, 0), 30, ""))), "ok");
    CHECK_STR(CAL_ADD(f, 2, LIST(ev_("ev-2", "二改", AT(19, 0), 30, ""), ev_("ev-4", "四", AT(14, 30), 30, "")), "\"ev-1\",\"ev-nobody\""), "ok");
    CHECK_INT(g_n, 3); CHECK_INT(PAGE(f)->n, 3);
    CHECK_STR(PAGE(f)->rows[0].id, "ev-4"); CHECK_STR(PAGE(f)->rows[1].id, "ev-3"); CHECK_STR(PAGE(f)->rows[2].title, "二改");
    /* 同一批里先删再加：留着新的 */
    CHECK_STR(CAL_ADD(f, 3, ev_("ev-3", "三又回来", AT(17, 0), 30, ""), "\"ev-3\""), "ok");
    CHECK_STR(row(f, "ev-3")->title, "三又回来");
    /* 前一批加的，后一批又删了 */
    CHECK_STR(CAL_PART(f, 4, false, true, true, ev_("ev-5", "五", AT(20, 0), 30, ""), NULL), "ok");
    CHECK_STR(CAL_PART(f, 4, false, false, false, "", "\"ev-5\",\"ev-4\""), "ok");
    CHECK_INT(at_row(f, "ev-5"), -1); CHECK_INT(at_row(f, "ev-4"), -1); CHECK_INT(g_n, 2);
    /* 前一批删的，后一批又加了 */
    CHECK_STR(CAL_PART(f, 5, false, true, true, "", "\"ev-2\""), "ok");
    CHECK_STR(CAL_PART(f, 5, false, false, false, ev_("ev-2", "二还在", AT(19, 0), 30, ""), NULL), "ok");
    CHECK_STR(row(f, "ev-2")->title, "二还在"); CHECK_INT(g_n, 2);
    /* 同一轮里来了两遍：用后来的 */
    CHECK_STR(CAL_ADD(f, 6, LIST(ev_("ev-2", "甲", AT(19, 0), 30, ""), ev_("ev-2", "乙", AT(19, 0), 30, "")), NULL), "ok");
    CHECK_STR(row(f, "ev-2")->title, "乙"); CHECK_INT(g_n, 2);
    fake_free(f);
}

static const char *many_ev(int from, int n)
{
    static char b[20000]; size_t w = 0; char id[40];
    b[0] = 0;
    for (int i = 0; i < n; i++) { snprintf(id, sizeof id, "ev-%03d", from + i); w += (size_t)snprintf(b + w, sizeof b - w, "%s%s", i ? "," : "", ev_(id, "会", AT(15, 0) + (from + i) * 60, 30, "")); }
    return b;
}

PN_TEST(cal_limit)
{
    fake_t *f = up();
    for (int i = 0; i < 8; i++) CHECK_STR(CAL_PART(f, 5, true, i == 0, i < 7, many_ev(i * 12, 12), NULL), "ok");
    CHECK_INT(g_n, 96); CHECK_INT(pn_cal_rev(f->c), 5);
    /* 多一条：整轮不要，旧的还在 */
    CHECK_STR(CAL_ADD(f, 6, many_ev(96, 1), NULL), "no_space");
    CHECK_INT(pn_cal_rev(f->c), 5); CHECK(pn_cal_find(f->c, "ev-096") == NULL); CHECK(pn_cal_find(f->c, "ev-095") != NULL);
    /* 删一条再加一条就放得下 */
    CHECK_STR(CAL_ADD(f, 6, many_ev(96, 1), "\"ev-000\""), "ok");
    CHECK_INT(g_n, 96);
    /* 一轮里就超了 */
    for (int i = 0; i < 8; i++) CHECK_STR(CAL_PART(f, 7, true, i == 0, true, many_ev(i * 12, 12), NULL), "ok");
    CHECK_STR(CAL_PART(f, 7, true, false, false, many_ev(96, 1), NULL), "no_space");
    CHECK_INT(pn_cal_rev(f->c), 6);
    CHECK(f->step_ms_max < 1000);
    fake_free(f);
}

PN_TEST(cal_bad)
{
    fake_t *f = up_page();
    CHECK_STR(CAL(f, 1, ev_("ev-old", "旧的", AT(16, 0), 30, "")), "ok");
    static const struct { const char *ev, *err; } BAD[] = {
        { "{\"title\":\"没编号\",\"start\":1795674600,\"end\":1795678200}", "bad_field:events" },
        { "{\"id\":\"\",\"title\":\"空编号\",\"start\":1795674600,\"end\":1795678200}", "bad_field:events" },
        { "{\"id\":\"ev 1\",\"title\":\"有空格\",\"start\":1795674600,\"end\":1795678200}", "bad_field:events" },
        { "{\"id\":\"../x\",\"title\":\"点开头\",\"start\":1795674600,\"end\":1795678200}", "bad_field:events" },
        { "{\"id\":\"ev-123456789012345678901234567890\",\"title\":\"编号 33 字节\",\"start\":1795674600,\"end\":1795678200}", "bad_field:events" },
        { "{\"id\":\"ev-1\",\"start\":1795674600,\"end\":1795678200}", "bad_field:events" },
        { "{\"id\":\"ev-1\",\"title\":\"没时间\"}", "bad_field:events" },
        { "{\"id\":\"ev-1\",\"title\":\"1970 年\",\"start\":0,\"end\":3600}", "bad_field:events" },
        { "{\"id\":\"ev-1\",\"title\":\"毫秒当秒\",\"start\":1795674600000,\"end\":1795678200000}", "bad_field:events" },
        { "{\"id\":\"ev-1\",\"title\":\"负的\",\"start\":-5,\"end\":1795678200}", "bad_field:events" },
        { "{\"id\":\"ev-1\",\"title\":\"结束是毫秒\",\"start\":1795674600,\"end\":1795678200000}", "bad_field:events" },
        { "{\"id\":\"ev-1\",\"title\":5,\"start\":1795674600,\"end\":1795678200}", "bad_field:events" },
        { "7", "bad_field:events" }, { "null", "bad_field:events" },
    };
    for (size_t i = 0; i < PN_ARRAY_LEN(BAD); i++) CHECK_STR(CAL(f, 2, BAD[i].ev), BAD[i].err);
    RPC_ERR(f, "cal_sync", "{\"rev\":2,\"full\":true,\"first\":true,\"more\":false}", "bad_field:events");
    RPC_ERR(f, "cal_sync", "{\"rev\":2,\"full\":true,\"first\":true,\"more\":false,\"events\":{}}", "bad_field:events");
    RPC_ERR(f, "cal_sync", "{\"full\":true,\"first\":true,\"more\":false,\"events\":[]}", "bad_field:rev");
    RPC_ERR(f, "cal_sync", "{\"rev\":-1,\"full\":true,\"first\":true,\"more\":false,\"events\":[]}", "bad_field:rev");
    CHECK_STR(CAL(f, 2, many_ev(0, 13)), "bad_field:events");   /* 一批最多 12 条，悄悄丢一条的话版本就是假的 */
    CHECK_STR(CAL_ADD(f, 2, "", "\"有空格 的\""), "bad_field:del");
    char del[700] = "";
    for (int i = 0; i < 41; i++) snprintf(del + strlen(del), sizeof del - strlen(del), "%s\"ev-%d\"", i ? "," : "", i);
    CHECK_STR(CAL_ADD(f, 2, "", del), "bad_field:del");
    CHECK_INT(pn_cal_rev(f->c), 1); CHECK_INT(PAGE(f)->n, 1); CHECK_STR(PAGE(f)->rows[0].id, "ev-old");
    /* 坏的那批之后，后面几批接不上，要从头来 */
    CHECK_STR(CAL_PART(f, 3, true, true, true, many_ev(0, 2), NULL), "ok");
    CHECK_STR(CAL_PART(f, 3, true, false, true, "7", NULL), "bad_field:events");
    CHECK_STR(CAL_PART(f, 3, true, false, false, many_ev(2, 2), NULL), "busy");
    /* 结束早于开始：当作没写多久；换行和不认识的种类不碍事 */
    CHECK_STR(CAL(f, 4, "{\"id\":\"ev-1\",\"title\":\"两\\n行\",\"start\":1795674600,\"end\":1795670000,\"kind\":\"party\",\"x\":1}"), "ok");
    CHECK_STR(row(f, "ev-1")->title, "两 行");
    CHECK(!row(f, "ev-1")->past);
    CHECK_STR(CAL(f, 5, ev_("ev-1", "甲\\n乙", AT(16, 0), 30, "\"place\":\"丙\\n丁\",\"who\":\"戊\\n己\",\"hint\":\"庚\\n辛\",\"met\":\"壬\\n癸\",\"act\":{\"type\":\"join\",\"label\":\"入\\n会\"}")), "ok");
    { const pn_m_event_t *e = pn_cal_find(f->c, "ev-1"); REQUIRE(e); CHECK_STR(e->title, "甲 乙"); CHECK_STR(e->place, "丙 丁"); CHECK_STR(e->who, "戊 己"); CHECK_STR(e->hint, "庚 辛"); CHECK_STR(e->met, "壬 癸"); CHECK_STR(e->act.label, "入 会"); }
    /* 删的正好 40 条：可以 */
    del[0] = 0; for (int i = 0; i < 40; i++) snprintf(del + strlen(del), sizeof del - strlen(del), "%s\"ev-%d\"", i ? "," : "", i);
    CHECK_STR(CAL_ADD(f, 6, "", del), "ok"); CHECK_INT(g_n, 0); CHECK_STR(TODO_ADD(f, 6, "", del), "ok");
    fake_free(f);
}

PN_TEST(cal_lookup)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-day", "整天", AT(0, 0), 1440, "\"all_day\":true"), ev_("ev-a", "长会", AT(13, 0), 180, ""), ev_("ev-b", "短会", AT(14, 0), 30, ""),
        ev_("ev-no", "回绝了的", AT(14, 1), 30, "\"resp\":\"declined\""), ev_("ev-off", "取消的", AT(14, 2), 30, "\"cancelled\":true"), ev_("ev-c", "下一场", AT(15, 0), 0, ""))), "ok");
    const pn_m_event_t *e = pn_cal_now(f->c, AT(14, 5));
    REQUIRE(e != NULL); CHECK_STR(e->id, "ev-b");               /* 没回绝的里刚开始的那场 */
    e = pn_cal_now(f->c, AT(13, 30)); REQUIRE(e != NULL); CHECK_STR(e->id, "ev-a");
    CHECK(pn_cal_now(f->c, AT(12, 59)) == NULL);
    e = pn_cal_now(f->c, AT(15, 59)); REQUIRE(e != NULL); CHECK_STR(e->id, "ev-c");      /* 没写多久的按一小时 */
    CHECK_STR(CAL(f, 2, LIST(ev_("ev-no", "回绝了的", AT(14, 1), 30, "\"resp\":\"declined\""))), "ok");
    e = pn_cal_now(f->c, AT(14, 5)); REQUIRE(e != NULL); CHECK_STR(e->id, "ev-no");      /* 只有它，也算 */
    CHECK_STR(CAL(f, 3, LIST(ev_("ev-day", "整天", AT(0, 0) + DAY_S, 1440, "\"all_day\":true"), ev_("ev-off", "取消的", AT(16, 0), 30, "\"cancelled\":true"), ev_("ev-c", "下一场", AT(17, 0), 30, ""))), "ok");
    e = pn_cal_next(f->c, AT(14, 5)); REQUIRE(e != NULL); CHECK_STR(e->id, "ev-c");
    CHECK(pn_cal_next(f->c, AT(17, 0)) == NULL);
    fake_free(f);
}

static int never(void *u, const pn_m_event_t *e) { (void)e; ++*(int *)u; return 0; }
static int count(void *u, const pn_m_event_t *e) { int *n = u; (*n)++; return !strcmp(e->id, "ev-001") ? 42 : 0; }
PN_TEST(cal_each_stops)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, many_ev(0, 5)), "ok");
    int n = 0;
    CHECK_INT(pn_cal_each(f->c, count, &n), 42); CHECK_INT(n, 2);
    CHECK_INT(pn_cal_each(f->c, never, &n), 0); CHECK_INT(n, 7);
    fake_free(f);
}

/* ==================== 待办 ==================== */

PN_TEST(todo_full_and_increment)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 11, LIST(td_("td-1", "发方案", "\"due\":1795683600"), td_("td-2", "买咖啡豆", ""), td_("td-3", "办完的", "\"state\":\"done\",\"done_at\":1795660000"))), "ok");
    CHECK_INT(g_rev, 11); CHECK_INT(g_n, 3); CHECK_INT(pn_todo_rev(f->c), 11);
    CHECK_INT(PAGE(f)->n, 2); CHECK_STR(PAGE(f)->rows[0].id, "td-1"); CHECK_STR(PAGE(f)->rows[1].id, "td-2");
    CHECK_INT(PAGE(f)->n_done, 1); CHECK_STR(PAGE(f)->done[0].id, "td-3");
    CHECK_INT(N_OP(f), 0);                                      /* 手机给的，不用再告诉它 */
    CHECK_STR(TODO_ADD(f, 12, LIST(td_("td-2", "买两包咖啡豆", "\"g_text\":1795670000"), td_("td-4", "新的", "")), "\"td-1\""), "ok");
    CHECK_INT(g_n, 3); CHECK(pn_todo_find(f->c, "td-1") == NULL); CHECK_STR(todo(f, "td-2")->title, "买两包咖啡豆");
    CHECK_STR(TODO(f, 13, td_("td-4", "新的", "")), "ok");      /* 整份：没提到的都没了 */
    CHECK_INT(g_n, 1); CHECK_INT(PAGE(f)->n, 1); CHECK_INT(PAGE(f)->n_done, 0);
    /* 手机说删掉的：以「删除」的样子来，或者在 del 里 */
    CHECK_STR(TODO_ADD(f, 14, td_("td-4", "新的", "\"state\":\"deleted\",\"g_state\":1795670000"), NULL), "ok");
    CHECK_INT(g_n, 0); CHECK(pn_todo_find(f->c, "td-4") == NULL);
    CHECK_STR(TODO_ADD(f, 15, td_("td-5", "从来没见过、来时就是删掉的", "\"state\":\"deleted\""), NULL), "ok");
    CHECK_INT(g_n, 0);
    fake_free(f);
}

PN_TEST(todo_half_is_dropped)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, td_("td-1", "旧的", "")), "ok");
    CHECK_STR(TODO_PART(f, 2, true, true, true, td_("td-2", "二", ""), NULL), "ok");
    phone(f, false);
    CHECK_INT(g_rev, 1); CHECK_INT(PAGE(f)->n, 1);
    phone(f, true);
    CHECK_STR(TODO_PART(f, 2, true, false, false, td_("td-3", "三", ""), NULL), "busy");
    CHECK_INT(pn_todo_rev(f->c), 1); CHECK(pn_todo_find(f->c, "td-1") != NULL); CHECK(pn_todo_find(f->c, "td-2") == NULL);
    CHECK_STR(TODO_PART(f, 2, true, true, true, td_("td-2", "二", ""), NULL), "ok");
    fake_run(f, 31000);
    CHECK_STR(TODO_PART(f, 2, true, false, false, "", NULL), "busy");
    CHECK_STR(TODO_PART(f, 2, true, true, true, td_("td-2", "二", ""), NULL), "ok");
    CHECK_STR(TODO_PART(f, 2, true, false, false, td_("td-3", "三", ""), NULL), "ok");
    CHECK_INT(g_n, 2); CHECK(pn_todo_find(f->c, "td-1") == NULL);
    fake_free(f);
}

static const char *many_td(int from, int n, const char *keys)
{
    static char b[20000]; size_t w = 0; char id[40], t[40];
    b[0] = 0;
    for (int i = 0; i < n; i++) { snprintf(id, sizeof id, "td-%03d", from + i); snprintf(t, sizeof t, "第 %d 件", from + i); w += (size_t)snprintf(b + w, sizeof b - w, "%s%s", i ? "," : "", td_(id, t, keys)); }
    return b;
}
/* 从 from 起 n 条，一批 8 条发完一整份 */
static const char *fill(fake_t *f, unsigned rev, bool full, int from, int n, const char *keys)
{
    const char *e = "ok";
    for (int i = 0; i < n && !strcmp(e, "ok"); i += 8) e = TODO_PART(f, rev, full, i == 0, i + 8 < n, many_td(from + i, PN_MIN(8, n - i), keys), NULL);
    return e;
}

PN_TEST(todo_limit)
{
    fake_t *f = up();
    CHECK_STR(fill(f, 5, true, 0, 300, ""), "ok");
    CHECK_INT(g_n, 300);
    CHECK_STR(TODO_ADD(f, 6, many_td(300, 1, ""), NULL), "no_space");
    CHECK_INT(pn_todo_rev(f->c), 5); CHECK(pn_todo_find(f->c, "td-300") == NULL);
    CHECK_STR(TODO_ADD(f, 6, many_td(300, 1, ""), "\"td-000\""), "ok");
    CHECK_INT(g_n, 300);
    /* 有办完的就腾地方：先清最早完成的。这一轮提到的不清 */
    CHECK_STR(TODO_ADD(f, 7, LIST(td_("td-001", "一", "\"state\":\"done\",\"done_at\":1795660000,\"g_state\":1795660000"), td_("td-002", "二", "\"state\":\"done\",\"done_at\":1795650000,\"g_state\":1795660000")), NULL), "ok");
    CHECK_STR(TODO_ADD(f, 8, many_td(400, 1, ""), NULL), "ok");
    CHECK_INT(g_n, 300); CHECK(pn_todo_find(f->c, "td-002") == NULL); CHECK(pn_todo_find(f->c, "td-001") != NULL);
    CHECK_STR(TODO_ADD(f, 9, LIST(many_td(401, 1, ""), td_("td-001", "一又提到", "\"state\":\"done\",\"done_at\":1795660000,\"g_state\":1795660000,\"g_text\":1795661000")), NULL), "no_space");
    CHECK_STR(todo(f, "td-001")->title, "一");                  /* 放不下就整轮不要 */
    CHECK_INT(pn_todo_rev(f->c), 8);
    fake_run(f, 2000);
    CHECK_INT(f->sv.n_settling, 0);
    fake_free(f);
}

PN_TEST(todo_bad)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, td_("td-1", "旧的", "")), "ok");
    static const char *const BAD[] = {
        "{\"title\":\"没编号\",\"state\":\"open\",\"created_at\":1795660000,\"updated_at\":1795660000}",
        "{\"id\":\"td/1\",\"title\":\"x\",\"state\":\"open\",\"created_at\":1795660000,\"updated_at\":1795660000}",
        "{\"id\":\"td-123456789012345678901234567890\",\"title\":\"33 字节\",\"state\":\"open\",\"created_at\":1795660000,\"updated_at\":1795660000}",
        "{\"id\":\"td-2\",\"state\":\"open\",\"created_at\":1795660000,\"updated_at\":1795660000}",
        "{\"id\":\"td-2\",\"title\":\"没状态\",\"created_at\":1795660000,\"updated_at\":1795660000}",
        "{\"id\":\"td-2\",\"title\":\"没时间\",\"state\":\"open\"}",
        "{\"id\":\"td-2\",\"title\":\"毫秒\",\"state\":\"open\",\"created_at\":1795660000,\"updated_at\":1795660000,\"due\":1795683600000}",
        "{\"id\":\"td-2\",\"title\":\"负的\",\"state\":\"open\",\"created_at\":1795660000,\"updated_at\":1795660000,\"remind_at\":-1}",
        "{\"id\":\"td-2\",\"title\":\"推迟到很远\",\"state\":\"open\",\"created_at\":1795660000,\"updated_at\":1795660000,\"snooze_until\":9999999999}",
        "[]", "\"td-2\"",
    };
    for (size_t i = 0; i < PN_ARRAY_LEN(BAD); i++) CHECK_STR(TODO(f, 2, BAD[i]), "bad_field:items");
    CHECK_STR(TODO(f, 2, many_td(0, 9, "")), "bad_field:items");
    CHECK_STR(TODO_ADD(f, 2, "", "\"\""), "bad_field:del");
    CHECK_STR(TODO_ADD(f, 2, "", "5"), "bad_field:del");
    RPC_ERR(f, "todo_sync", "{\"rev\":2,\"full\":true,\"first\":true,\"more\":false}", "bad_field:items");
    RPC_ERR(f, "todo_sync", "{\"rev\":2,\"full\":1,\"first\":true,\"more\":false,\"items\":[]}", "bad_field:full");
    CHECK_INT(pn_todo_rev(f->c), 1); CHECK_INT(PAGE(f)->n, 1);
    /* 看不懂的状态当「没做」，不当「已删」 */
    CHECK_STR(TODO(f, 2, td_("td-7", "以后的状态", "\"state\":\"later_maybe\"")), "ok");
    CHECK_INT(PAGE(f)->n, 1);
    /* 换行画不进一行字里：标题、人名、按钮上的都换成空格。说明是正文，留着 */
    CHECK_STR(TODO(f, 2, td_("td-7", "甲\\n乙", "\"assignee\":\"丙\\n丁\",\"src\":{\"type\":\"call\",\"who\":\"戊\\t己\"},\"action\":{\"type\":\"callback\",\"label\":\"回\\n电\"},\"note\":\"一\\n二\"")), "ok");
    { const pn_m_todo_t *t = todo(f, "td-7"); CHECK_STR(t->title, "甲 乙"); CHECK_STR(t->assignee, "丙 丁"); CHECK_STR(t->src.who, "戊 己"); CHECK_STR(t->action.label, "回 电"); CHECK_STR(t->note, "一\n二"); }
    /* 很长的标题截到整字 */
    char t[200] = ""; for (int i = 0; i < 45; i++) strcat(t, "长");
    CHECK_STR(TODO(f, 3, td_("td-8", t, "")), "ok");
    CHECK_INT(strlen(todo(f, "td-8")->title), 120);
    fake_free(f);
}

/* 手机要一整份。一页一页翻，不漏不重，一页不超过 8 条、不超过一条消息 */
PN_TEST(todo_pull_pages)
{
    fake_t *f = up(); static char long_[1200]; char cur[40] = ""; int n = 0, pages = 0, seen[300] = { 0 };
    char note[361]; memset(note, 'n', 360); note[360] = 0;
    snprintf(long_, sizeof long_, "\"note\":\"%s\",\"assignee\":\"张三\"", note);
    CHECK_STR(fill(f, 5, true, 0, 297, long_), "ok");
    CHECK_STR(TODO_ADD(f, 6, LIST(td_("td-297", "有引号 \\\" 的", long_), td_("td-298", "办完的", "\"state\":\"done\""), td_("td-299", "最后", "")), NULL), "ok");
    for (; pages < 100; pages++) {
        char q[80]; const char *e; snprintf(q, sizeof q, cur[0] ? "{\"limit\":8,\"cursor\":\"%s\"}" : "{\"limit\":8}", cur);
        cJSON *r = fake_rpc(f, "todo_pull", q, &e), *it = cJSON_GetObjectItem(r, "items"), *j;
        CHECK_STR(e, "ok");
        char *txt = cJSON_PrintUnformatted(r); CHECK(strlen(txt) <= PN_LIM_CTL_MAX - 128); free(txt);
        CHECK(cJSON_GetArraySize(it) >= 1 && cJSON_GetArraySize(it) <= 8);
        cJSON_ArrayForEach(j, it) { int k = atoi(pn_js(j, "id", "td-999") + 3); if (k < 300) seen[k]++; n++; }
        PN_COPY(cur, pn_js(r, "next", ""));
        bool more = cur[0];
        cJSON_Delete(r);
        if (!more) break;
        if (pages == 3) CHECK_INT(pn_todo_delete(f->c, "td-298"), PN_OK);         /* 翻到一半有变化 */
    }
    CHECK_INT(n, 300);
    for (int i = 0; i < 300; i++) if (seen[i] != 1) PN_FAIL_("td-%03d 来了 %d 次", i, seen[i]);
    const char *e; cJSON *r = fake_rpc(f, "todo_pull", "{\"limit\":2}", &e);
    CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(r, "items")), 2); CHECK_STR(pn_js(r, "next", ""), "td-001"); cJSON_Delete(r);
    r = fake_rpc(f, "todo_pull", "{\"limit\":0}", &e); CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(r, "items")) > 0); cJSON_Delete(r);
    r = fake_rpc(f, "todo_pull", "{\"limit\":200}", &e); CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(r, "items")) <= 8); cJSON_Delete(r);
    r = fake_rpc(f, "todo_pull", "{\"limit\":8,\"cursor\":\"td-zzz\"}", &e); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(r, "items")), 0); CHECK(!cJSON_HasObjectItem(r, "next")); cJSON_Delete(r);
    RPC_ERR(f, "todo_pull", "{\"limit\":8,\"cursor\":\"a b\"}", "bad_field:cursor");
    RPC_ERR(f, "todo_pull", "{}", "bad_field:limit");
    fake_push_clear(f);
    fake_free(f);
}

PN_TEST(todo_pull_empty)
{
    fake_t *f = up(); const char *e; cJSON *r = fake_rpc(f, "todo_pull", "{\"limit\":8}", &e);
    CHECK_STR(e, "ok"); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItem(r, "items")), 0); CHECK(!cJSON_HasObjectItem(r, "next"));
    cJSON_Delete(r);
    fake_free(f);
}

/* ==================== 在跟进 ==================== */

#define TR(id) "{\"id\":\"" id "\",\"title\":\"周五去上海\",\"hint\":\"比了 3 个航班，等你定\",\"act\":{\"type\":\"price\",\"label\":\"看方案\",\"arg\":\"ev-sh\"}}"
PN_TEST(track)
{
    fake_t *f = up_page();
    RPC_OK(f, "track_put", "{\"items\":[" TR("tk-1") "," TR("tk-2") "," TR("tk-3") "," TR("tk-4") "," TR("tk-5") "," TR("tk-6") "]}");
    CHECK_INT(PAGE(f)->n_track, 6); CHECK_STR(PAGE(f)->track[5].id, "tk-6"); CHECK_STR(PAGE(f)->track[0].hint, "比了 3 个航班，等你定");
    RPC_ERR(f, "track_put", "{\"items\":[" TR("tk-1") "," TR("tk-2") "," TR("tk-3") "," TR("tk-4") "," TR("tk-5") "," TR("tk-6") "," TR("tk-7") "]}", "bad_field:items");
    RPC_ERR(f, "track_put", "{\"items\":[" TR("tk 1") "]}", "bad_field:items");
    RPC_ERR(f, "track_put", "{\"items\":[{\"id\":\"tk-1\"}]}", "bad_field:items");
    RPC_ERR(f, "track_put", "{\"items\":[3]}", "bad_field:items");
    RPC_ERR(f, "track_put", "{}", "bad_field:items");
    CHECK_INT(PAGE(f)->n_track, 6);                             /* 坏的不动原来的 */
    RPC_OK(f, "track_put", "{\"items\":[" TR("tk-9") "]}");
    CHECK_INT(PAGE(f)->n_track, 1); CHECK_STR(PAGE(f)->track[0].id, "tk-9");
    phone(f, false); CHECK_INT(PAGE(f)->n_track, 0);            /* 没连着时助理没在跑 */
    fake_run(f, 2000);
    reboot(f);
    phone(f, true);
    fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL);
    CHECK_INT(PAGE(f)->n_track, 1);
    RPC_OK(f, "track_put", "{\"items\":[]}");
    CHECK_INT(PAGE(f)->n_track, 0);
    fake_free(f);
}

/* ==================== 没有主人 ==================== */

PN_TEST(nobody_home)
{
    fake_t *f = up();
    CHECK_STR(CAL(f, 1, many_ev(0, 2)), "ok"); CHECK_STR(TODO(f, 1, many_td(0, 2, "")), "ok");
    f->sv.bound = false;
    for (int k = 0; k < 2; k++) {
        CHECK_STR(CAL(f, 2, many_ev(0, 1)), "not_bound"); CHECK_STR(TODO(f, 2, many_td(0, 1, "")), "not_bound");
        RPC_ERR(f, "todo_pull", "{\"limit\":8}", "not_bound"); RPC_ERR(f, "track_put", "{\"items\":[]}", "not_bound");
        static pn_m_todo_t t; memset(&t, 0, sizeof t); PN_COPY(t.title, "x");
        CHECK_INT(pn_todo_add(f->c, &t), PN_E_STATE); CHECK_INT(pn_todo_set_done(f->c, "td-000", true), PN_E_STATE);
        CHECK_INT(pn_todo_snooze(f->c, "td-000", AT(16, 0)), PN_E_STATE); CHECK_INT(pn_todo_delete(f->c, "td-000"), PN_E_STATE);
        f->sv.bound = true; f->sv.wiping = true;                /* 第二圈：正在清空 */
    }
    CHECK_INT(pn_cal_rev(f->c), 1); CHECK_INT(N_OP(f), 0);
    fake_free(f);
}

/* 手机确认过的那份，就是两边上次一致时的样子。手机的钟慢、盖的时刻比原来还早，也认得出是手机改的 */
PN_TEST(phone_change_with_an_older_stamp)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, td_("td-1", "原来的", "\"due\":1795683600,\"g_text\":1795670000,\"g_time\":1795670000")), "ok");
    CHECK_STR(TODO_ADD(f, 2, td_("td-1", "手机改过", "\"due\":1795687200,\"g_text\":1795660000,\"g_time\":1795660000"), NULL), "ok");
    CHECK_STR(row(f, "td-1")->title, "手机改过"); CHECK_STR(row(f, "td-1")->time, "18:00"); CHECK_INT(N_OP(f), 0);
    fake_free(f);
}

/* 手机正一批一批地发，这时才收到背夹刚办完的那一下。它这一轮的内容是早先备好的，不能拿旧的盖回来 */
PN_TEST(acked_between_batches)
{
    fake_t *f = up_page();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "一", ""), td_("td-2", "二", ""))), "ok");
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 5100); CHECK_INT(N_OP(f), 1);
    CHECK_STR(TODO_PART(f, 2, true, true, true, td_("td-1", "一", ""), NULL), "ok");
    fake_push_ack(f, "todo_op", 0, PN_OK);
    CHECK_STR(TODO_PART(f, 2, true, false, false, td_("td-2", "二", ""), NULL), "ok");
    CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_DONE); CHECK_INT(at_row(f, "td-1"), -1); CHECK(at_row(f, "td-2") >= 0);
    fake_run(f, 130000); CHECK_INT(N_OP(f), 1);                  /* 手机已经知道了，不用再说 */
    fake_free(f);
}

/* 发到一半、撤销期里、有一份正在写：这时清空，一块内存都不留 */
PN_TEST(wipe_frees_everything)
{
    fake_t *f = up_counted(); const int live = g_live, js = g_js;
    CHECK_STR(CAL(f, 1, many_ev(0, 10)), "ok"); CHECK_STR(fill(f, 1, true, 0, 40, ""), "ok");
    CHECK_STR(CAL_PART(f, 2, true, true, true, many_ev(0, 12), NULL), "ok"); CHECK_STR(TODO_PART(f, 2, true, true, true, many_td(0, 8, ""), NULL), "ok");
    CHECK_INT(pn_todo_set_done(f->c, "td-001", true), PN_OK); CHECK(g_live > live);
    f->sv.wiping = true; f->sv.linked = false; note(f, PN_BUS_WIPE, 0); fake_run(f, 2000);
    CHECK_INT(g_live, live); CHECK_INT(g_js, js);
    fake_free(f);
}

/* 什么都来一百遍：内存不涨，结果一样 */
PN_TEST(hundred_rounds)
{
    fake_t *f = up_counted();
    CHECK_STR(CAL(f, 1, many_ev(0, 10)), "ok"); CHECK_STR(fill(f, 1, true, 0, 40, ""), "ok");
    fake_run(f, 2000);
    const int live = g_live, js = g_js; const char *e;
    for (unsigned i = 2; i < 102; i++) {
        cJSON_Delete(fake_rpc(f, "todo_pull", "{\"limit\":8}", &e)); CHECK_STR(e, "ok");
        CHECK_STR(CAL(f, i, LIST(many_ev(0, 3), "{}")), "bad_field:events"); CHECK_STR(TODO(f, i, LIST(many_td(0, 3, ""), "{}")), "bad_field:items"); CHECK_STR(CAL_ADD(f, i, many_ev(0, 1), "\"a b\""), "bad_field:del");
        CHECK_STR(CAL_PART(f, i, true, true, true, many_ev(0, 5), NULL), "ok");
        if (i % 3 == 0) { phone(f, false); phone(f, true); continue; }              /* 半路断 */
        CHECK_STR(CAL_PART(f, i, true, false, false, many_ev(5, 5), NULL), "ok");
        CHECK_STR(i % 2 ? fill(f, i, true, 0, 40, "") : TODO_ADD(f, i, many_td(3, 2, ""), NULL), "ok");
    }
    fake_run(f, 40000);
    CHECK_INT(g_live, live); CHECK_INT(g_js, js);
    CHECK_INT(f->sv.n_settling, 0); CHECK_INT(N_OP(f), 0);
    CHECK_INT(g_n, 40);
    fake_free(f);
}

PN_MAIN()
