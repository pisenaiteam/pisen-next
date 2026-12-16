/*
 * test_outbox.c —— 发件箱：断线、断电都不丢，按顺序补发，满了丢谁（docs/02 第 3 节、任务书）。
 */
#include "lk.h"

static int g_cb[128], g_cbn[128]; static void on_cb(pn_core_t *c, void *arg, int err) { int i = (int)(intptr_t)arg; g_cb[i] = err; g_cbn[i]++; }
static void cb_clear(void) { memset(g_cb, 0x7F, sizeof g_cb); memset(g_cbn, 0, sizeof g_cbn); }
/* 放一条进发件箱，带个序号认得出是哪条 */
static int put(fake_t *f, const char *type, int no, size_t pad)
{
    cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "type", type); cJSON_AddNumberToObject(o, "no", no);
    if (pad) { char *t = malloc(pad + 1); memset(t, 'x', pad); t[pad] = 0; cJSON_AddStringToObject(o, "pad", t); free(t); }
    return pn_push(f->c, o, PN_PUSH_ACK | PN_PUSH_KEEP, on_cb, (void *)(intptr_t)no);
}
static int no_at(const phone_t *p, int i) { return (int)pn_jn(p->push[i].j, "no", -1); }
static void state(fake_t *f) { lk_push(f, "state", 0, NULL, NULL); }
/* 开机前先放一份发件箱。带着校验头，所以坏的是内容，不是文件 */
static fake_t *with_file(const char *t) { fake_t *f = fake_new(NULL); f->port.fs->mkdirs(f, PN_VOL_DATA, "st"); CHECK_INT(pn_safe_write(&f->port, PN_VOL_DATA, "st/outbox.json", t, strlen(t)), 0); fake_boot(f, PN_BOOT_POWER_ON); return f; }
static bool join(phone_t *p) { return lk_enc(p) && !strcmp(phone_login(p), "ok"); }

PN_TEST(kept_while_away_then_sent_in_order)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); cb_clear();
    for (int i = 0; i < 5; i++) CHECK_INT(put(f, i % 2 ? "todo_op" : "rec_evt", i, 0), 0);
    CHECK_INT(pn_outbox_count(f->c), 5); fake_run(f, 2000); CHECK(fake_fs_has(f, PN_VOL_DATA, "st/outbox.json"));
    REQUIRE(join(p)); CHECK_INT(p->n_push, 0);                                             /* 先等 state */
    state(f); fake_settle(f); CHECK_INT(p->n_push, 6); CHECK_STR(pn_js(p->push[0].j, "type", ""), "state"); for (int i = 0; i < 5; i++) { CHECK_INT(no_at(p, i + 1), i); CHECK_INT(g_cb[i], 0); CHECK_INT(g_cbn[i], 1); }
    CHECK_INT(pn_outbox_count(f->c), 0); CHECK_INT(fake_trace_n(f, PN_T_SESS_OUTBOX), 1);
    fake_run(f, 2000); size_t n; const char *t = (const char *)fake_fs_get(f, PN_VOL_DATA, "st/outbox.json", &n); CHECK(t && n > 9 && !memcmp(t + n - 9, "{\"it\":[]}", 9));
    CHECK_INT(put(f, "rec_evt", 9, 0), 0); fake_settle(f); CHECK_INT(no_at(p, 6), 9); CHECK_INT(g_cb[9], 0);       /* 连着的时候也走这里，马上就发 */
    CHECK_INT(fake_trace_n(f, PN_T_SESS_OUTBOX), 1);                                       /* 「倒完了」一次会话只报一次 */
    /* 没人推 state，也不能一直等 */
    phone_away(p); put(f, "todo_op", 10, 0); REQUIRE(join(p)); fake_run(f, 2900); CHECK_INT(g_cbn[10], 0); fake_run(f, 200); CHECK_INT(g_cb[10], 0);
    lk_off(f);
}

PN_TEST(survives_power_cuts)
{
    for (int how = 0; how < 2; how++) {
        fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); cb_clear();
        for (int i = 0; i < 3; i++) put(f, "todo_op", i, 100);
        fake_run(f, 2000); put(f, "todo_op", 3, 100);                                       /* 第 4 条还没来得及写 */
        fake_power_cut(f, how ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); CHECK_INT(pn_outbox_count(f->c), 3);
        REQUIRE(join(p)); state(f); fake_settle(f); CHECK_INT(phone_push_n(p, "todo_op"), 3); for (int i = 0; i < 3; i++) { CHECK_INT(pn_jn(phone_push(p, "todo_op", i), "no", -1), i); CHECK_INT(strlen(pn_js(phone_push(p, "todo_op", i), "pad", "")), 100); }
        CHECK_INT(g_cbn[0], 0);                                                            /* 登记回调的人已经随着断电没了 */
        fake_run(f, 2000); fake_power_cut(f, how ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); CHECK_INT(pn_outbox_count(f->c), 0);
        lk_off(f);
    }
}

PN_TEST(bad_file)
{
    static const char *const T[] = { "", "{", "[]", "{\"it\":5}", "{\"it\":[1,\"x\",{},{\"type\":7},null]}" };
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) { fake_t *f = with_file(T[i]); CHECK_INT(pn_outbox_count(f->c), 0); CHECK_INT(put(f, "todo_op", 1, 0), 0); lk_off(f); }
    char *t = malloc(40000); pn_fmt(t, 40000, "{\"it\":["); for (int i = 0; i < 200; i++) { size_t n = strlen(t); pn_fmt(t + n, 40000 - n, "%s{\"type\":\"todo_op\",\"no\":%d}", i ? "," : "", i); } size_t end = strlen(t); pn_fmt(t + end, 40000 - end, "]}");
    fake_t *f = with_file(t); CHECK_INT(pn_outbox_count(f->c), 64); lk_off(f); free(t);
}

PN_TEST(one_at_a_time)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); cb_clear(); REQUIRE(join(p)); state(f); fake_settle(f); p->ack = false;
    for (int i = 0; i < 3; i++) put(f, "rec_evt", i, 0);
    CHECK_INT(phone_push_n(p, "rec_evt"), 1); phone_ack(p, "rec_evt", 0, true); CHECK_INT(phone_push_n(p, "rec_evt"), 2); CHECK_INT(g_cb[0], 0);       /* 确认一条走一条，顺序才不会乱 */
    phone_ack(p, "rec_evt", 1, false); CHECK_INT(g_cb[1], PN_E_STATE); CHECK_INT(phone_push_n(p, "rec_evt"), 3); CHECK_INT(pn_outbox_count(f->c), 1);       /* 手机说不行的也拿走，不然永远堵着 */
    /* 手机一直不应答：重发完就停下，不反复烦它；它一说话就接着来 */
    fake_run(f, 60000); CHECK_INT(phone_push_at(p, "rec_evt", 2)->again, 2); CHECK_INT(pn_outbox_count(f->c), 1); CHECK_INT(g_cbn[2], 0);
    p->ack = true; PHONE_ERR(p, "locate", NULL, "not_supported"); fake_settle(f); CHECK_INT(pn_outbox_count(f->c), 0); CHECK_INT(g_cb[2], 0); CHECK_INT(phone_push_n(p, "rec_evt"), 4);
    /* 发到一半断了：留着，连回来再发 */
    p->ack = false; put(f, "rec_evt", 5, 0); put(f, "rec_evt", 6, 0); phone_away(p); CHECK_INT(g_cbn[5], 0); CHECK_INT(pn_outbox_count(f->c), 2); p->ack = true; REQUIRE(join(p)); state(f); fake_settle(f); CHECK_INT(g_cb[5], 0); CHECK_INT(g_cb[6], 0); CHECK_INT(no_at(p, p->n_push - 1), 6); CHECK_INT(no_at(p, p->n_push - 2), 5);
    lk_off(f);
}

PN_TEST(full_drops_the_oldest_that_is_not_a_todo)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); cb_clear();
    put(f, "todo_op", 0, 0); put(f, "mtodo_add", 1, 0); for (int i = 2; i < 64; i++) CHECK_INT(put(f, i == 3 ? "todo_op" : "rec_evt", i, 0), 0);
    CHECK_INT(pn_outbox_count(f->c), 64); CHECK_INT(put(f, "rec_evt", 64, 0), 0); CHECK_INT(pn_outbox_count(f->c), 64); CHECK_INT(g_cb[2], PN_E_NOSPACE); CHECK_INT(g_cbn[2], 1); CHECK_INT(g_cbn[0], 0);
    CHECK_INT(put(f, "todo_op", 65, 0), 0); CHECK_INT(g_cb[4], PN_E_NOSPACE);
    REQUIRE(join(p)); state(f); fake_settle(f); int k = 0; CHECK_INT(p->n_push, 65); for (int i = 0; i <= 65; i++) { if (i == 2 || i == 4) continue; CHECK_INT(no_at(p, 1 + k), i); k++; }
    /* 全是待办：新的别的进不来；新的待办挤掉最旧的待办 */
    phone_away(p); cb_clear(); for (int i = 0; i < 64; i++) put(f, "todo_op", i, 0);
    CHECK_INT(put(f, "rec_evt", 70, 0), PN_E_NOSPACE); CHECK_INT(g_cbn[70], 0); CHECK_INT(put(f, "todo_op", 71, 0), 0); CHECK_INT(g_cb[0], PN_E_NOSPACE); CHECK_INT(pn_outbox_count(f->c), 64);
    lk_off(f);
}

PN_TEST(full_by_size)
{
    fake_t *f = lk_on(); cb_clear();
    for (int i = 0; i < 12; i++) CHECK_INT(put(f, "rec_evt", i, 7000), 0);
    CHECK_INT(pn_outbox_count(f->c), 9); CHECK_INT(g_cb[0], PN_E_NOSPACE); CHECK_INT(g_cb[2], PN_E_NOSPACE); CHECK_INT(g_cbn[3], 0);       /* 64 KB */
    fake_run(f, 2000); fake_reboot(f); CHECK_INT(pn_outbox_count(f->c), 9);
    lk_off(f);
}

/* 正在等确认的那条不许被挤掉，不然确认回来时对不上 */
PN_TEST(the_one_in_flight_stays)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); cb_clear(); REQUIRE(join(p)); state(f); fake_settle(f); p->ack = false;
    for (int i = 0; i < 66; i++) CHECK_INT(put(f, "rec_evt", i, 0), 0);
    CHECK_INT(g_cbn[0], 0); CHECK_INT(g_cb[1], PN_E_NOSPACE); CHECK_INT(g_cb[2], PN_E_NOSPACE); CHECK_INT(g_cbn[3], 0);
    p->ack = true; phone_ack(p, "rec_evt", 0, true); fake_settle(f); CHECK_INT(g_cb[0], 0); CHECK_INT(g_cb[65], 0); CHECK_INT(pn_outbox_count(f->c), 0); CHECK_INT(no_at(p, 2), 3);
    lk_off(f);
}

PN_TEST(no_owner_no_outbox)
{
    fake_t *f = lk_on(); cb_clear(); f->sv.bound = false; CHECK_INT(put(f, "todo_op", 1, 0), PN_E_LINK); CHECK_INT(pn_outbox_count(f->c), 0); f->sv.bound = true; f->sv.wiping = true; CHECK_INT(put(f, "todo_op", 2, 0), PN_E_LINK); CHECK_INT(g_cbn[1] + g_cbn[2], 0);
    lk_off(f);
}

PN_TEST(wipe_empties_it)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); cb_clear(); for (int i = 0; i < 3; i++) put(f, "todo_op", i, 0); fake_run(f, 2000); REQUIRE(join(p)); p->ack = false; state(f); fake_settle(f);
    int ops = f->fs_ops[FK_WRITE]; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); CHECK_INT(pn_outbox_count(f->c), 0); for (int i = 0; i < 3; i++) CHECK_INT(g_cbn[i], 1); CHECK_INT(g_cb[1], PN_E_CANCELLED);
    fake_run(f, 10000); CHECK_INT(f->fs_ops[FK_WRITE], ops); CHECK_INT(p->n_push, 2);       /* 不再写盘，也不再往外发 */
    lk_off(f);
}

/* 写盘的线程忙着、卡住了：内存里的照样能发，写盘晚一点 */
PN_TEST(disk_is_slow)
{
    fake_t *f = lk_on(); phone_t *p = lk_phone(f, 0, PN_LINE_BLE); cb_clear(); f->lane[PN_LANE_DATA].again = 2; put(f, "todo_op", 1, 0); fake_run(f, 20000); CHECK(fake_fs_has(f, PN_VOL_DATA, "st/outbox.json"));
    f->lane[PN_LANE_DATA].hold = true; put(f, "todo_op", 2, 0); REQUIRE(join(p)); state(f); fake_run(f, 1000); CHECK_INT(phone_push_n(p, "todo_op"), 2); CHECK_INT(pn_outbox_count(f->c), 0);
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 10000); fake_power_cut(f, FAKE_CUT_SYNCED); CHECK_INT(pn_outbox_count(f->c), 0);
    lk_off(f);
}

PN_MAIN()
