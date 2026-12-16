/* 发文件时会停下来的各种情况：没有盘、线程忙、线程卡住、断线、清空、关机、没电、断电；还有截图那种先放着等手机来取的 */
#include "rig.h"

#define END(f) fake_push((f), "xfer_end", -1)

/* 换掉假服务里的两个：盘挂不上（活不跑、done 照来，pn_sd_job 的约定），推送队列满 */
static int g_mount_fail, g_push_again;
int pn_sd_job(pn_core_t *c, void (*work)(void *), void (*done)(void *), void *arg)
{
    fake_t *f = fake_of(c); const uint8_t st = f->sv.fs.st;
    if (st == PNE_FS_STATE_NONE) return PN_E_UNSUPPORTED;
    if (st == PNE_FS_STATE_FAULT || st == PNE_FS_STATE_USB) return PN_E_STATE;
    if (g_mount_fail > 0) { g_mount_fail--; return pn_job(c, PN_LANE_SD, NULL, done, arg); }
    f->mounted[PN_VOL_SD] = true;
    return pn_job(c, PN_LANE_SD, work, done, arg);
}
int pn_push(pn_core_t *c, cJSON *b, int flags, pn_push_cb_t cb, void *arg)
{
    fake_sv_t *s = &fake_of(c)->sv;
    if (!s->linked || g_push_again > 0) { cJSON_Delete(b); if (!s->linked) return PN_E_LINK; g_push_again--; return PN_E_AGAIN; }
    s->push[s->n_push++ % 512] = (fake_push_t){ b, flags, cb, arg, false };
    return PN_OK;
}

static fake_t *rig_with(uint32_t n)
{
    fake_t *f = rig(); uint8_t *b = blob(n);
    g_mount_fail = g_push_again = 0;
    fake_fs_put(f, PN_VOL_SD, "rec/r1/a", b, n); fake_fs_put(f, PN_VOL_SD, "rec/r2/a", b, n); fake_fs_put(f, PN_VOL_DATA, "crash/c1", b, n);
    free(b);
    return f;
}
/* 调一个操作，不等它应答 */
static int raw(fake_t *f, pn_op_t op, const char *json)
{
    cJSON *q = cJSON_Parse(json); pn_rpc_t r = { .op = op, .req = q, .token = ++f->sv.next_token }; const uint32_t k = r.token % 16;
    f->sv.later[k].token = r.token; f->sv.later[k].used = true; f->sv.later[k].done = false; f->sv.later[k].rsp = NULL;
    int n = f->sv.op[op].fn(f->c, f->sv.op[op].st, &r);
    cJSON_Delete(q); cJSON_Delete(r.rsp);
    return n;
}
static void link_down(fake_t *f) { f->sv.linked = false; pn_bus(f->c, PN_BUS_SESSION, 0, NULL); fake_settle(f); }
static void link_up(fake_t *f) { f->sv.linked = true; pn_bus(f->c, PN_BUS_SESSION, 1, NULL); fake_settle(f); }

PN_TEST(no_disk)
{
    static const uint8_t ST[] = { PNE_FS_STATE_NONE, PNE_FS_STATE_FAULT, PNE_FS_STATE_USB };
    fake_t *f = rig_with(100000); rcv_t r; const uint8_t ok = f->sv.fs.st;
    for (unsigned i = 0; i < PN_ARRAY_LEN(ST); i++) { f->sv.fs.st = ST[i]; CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "no_media"); bye(&r); CLEAN(f); }
    CHECK_STR(open_at(f, &r, "crash", "c1", "", -1), "ok"); CHECK(drain(f, &r, r.size)); bye(&r); CLEAN(f);      /* 片内的不受影响 */
    /* 答应了才发现挂不上 */
    f->sv.fs.st = ok; g_mount_fail = 1;
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "io"); bye(&r); CLEAN(f);
    /* 传到一半被电脑拿走 */
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); CHECK(drain(f, &r, 10000));
    f->sv.fs.st = PNE_FS_STATE_USB; drain(f, &r, r.size);
    CHECK_INT(r.got, r.size);                                  /* 已经读进来的照样传完（10 万字节都在环里） */
    bye(&r); CLEAN(f); fake_free(f);

    f = rig_with(300000);
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); CHECK(drain(f, &r, 10000));
    f->sv.fs.st = PNE_FS_STATE_USB; drain(f, &r, r.size);
    CHECK(r.got < r.size); REQUIRE(END(f)); CHECK_STR(pn_js(END(f), "err", ""), "no_media"); bye(&r); CLEAN(f);
    f->sv.fs.st = ok;
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); CHECK(drain(f, &r, 10000));
    g_mount_fail = 1; drain(f, &r, r.size);
    CHECK(r.got < r.size); CHECK_STR(pn_js(END(f), "err", ""), "no_media"); bye(&r); CLEAN(f);
    CHECK_INT(f->sv.n_sd_fault, 0);                            /* 挂载失败由管盘的人自己记，这里不再报一次 */
    fake_free(f);
}

PN_TEST(worker_busy)
{
    fake_t *f = rig_with(300000); rcv_t r;
    f->lane[PN_LANE_SD].again = 7;
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok");
    for (int i = 0; i < 400 && r.got < r.size; i++) { if (i % 9 == 0) f->lane[PN_LANE_SD].again = 3; drain(f, &r, PN_MIN(r.got + 4000, r.size)); }
    CHECK_INT(r.got, r.size); CHECK(blob_ok(r.d, 0, r.size)); CHECK(pn_jb(END(f), "ok", false)); bye(&r); CLEAN(f);
    /* 一直忙：8 秒答复，不能让手机白等框架的 10 秒 */
    f->lane[PN_LANE_SD].again = 100000; int64_t t = f->now;
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "busy"); CHECK(f->now - t >= 8000 && f->now - t < 9500);
    f->lane[PN_LANE_SD].again = 0; bye(&r); CLEAN(f); fake_free(f);
}

PN_TEST(worker_stuck)
{
    fake_t *f = rig_with(300000); rcv_t r;
    f->lane[PN_LANE_SD].hold = true;
    int64_t t = f->now;
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "timeout"); CHECK(f->now - t >= 8000 && f->now - t < 9500); bye(&r);
    CHECK(pn_xfer_busy(f->c)); CHECK_INT(f->sv.n_settling, 1);             /* 活还挂在外面：关机、拆盘都得等它 */
    CHECK_INT(f->sv.n_fast, 0); CHECK_INT(f->sv.n_no_sleep, 0);
    /* 片内的照样能传 */
    CHECK_STR(open_at(f, &r, "crash", "c1", "", -1), "ok"); CHECK(drain(f, &r, r.size)); bye(&r);
    /* 盘卡死时别一直往外分内存 */
    for (int i = 0; i < 3; i++) { CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "timeout"); bye(&r); }
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "busy"); bye(&r);
    f->lane[PN_LANE_SD].hold = false; fake_settle(f);                     /* 迟到的都回来了：没人要，收干净 */
    CLEAN(f); CHECK_INT(fake_push_n(f, "xfer_end"), 1);
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok");
    /* 传到一半卡一阵，好了接着传 */
    CHECK(drain(f, &r, 60000));
    f->lane[PN_LANE_SD].hold = true; drain(f, &r, r.size); CHECK(r.got < r.size);
    f->lane[PN_LANE_SD].hold = false; CHECK(drain(f, &r, r.size)); CHECK(blob_ok(r.d, 0, r.size)); bye(&r); CLEAN(f);
    /* 卡住的时候手机不要了，马上开另一个 */
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); CHECK(drain(f, &r, 1000));
    f->lane[PN_LANE_SD].hold = true; drain(f, &r, r.size);
    CHECK_STR(ask(f, "xfer_abort", "{\"xfer\":%u}", r.id), "ok"); bye(&r);
    CHECK_INT(f->sv.n_fast, 0); CHECK(pn_xfer_busy(f->c));
    f->lane[PN_LANE_SD].hold = false;
    CHECK_STR(open_at(f, &r, "rec", "r2", "a", -1), "ok"); CHECK(drain(f, &r, r.size)); CHECK(blob_ok(r.d, 0, r.size)); bye(&r);
    CLEAN(f); fake_free(f);
}

PN_TEST(link_lost)
{
    fake_t *f = rig_with(300000); rcv_t r;
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); CHECK(drain(f, &r, 100000));
    const uint32_t have = r.got; uint8_t *keep = malloc(r.size); memcpy(keep, r.d, have);
    link_down(f);
    CLEAN(f); CHECK_INT(fake_push_n(f, "xfer_end"), 0);                  /* 手机都不在了，不用说 */
    bye(&r);
    /* 没对过时、时间往回跳都不碍事：传输只看开机时间 */
    f->epoch -= 86400000; f->epoch_ok = false;
    link_up(f);
    CHECK_STR(ask(f, "xfer_ack", "{\"xfer\":%u,\"off\":%u}", r.id, (unsigned)have), "not_found");        /* 老编号不认 */
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", have), "ok"); CHECK(drain(f, &r, r.size));
    memcpy(r.d, keep, have); CHECK(blob_ok(r.d, 0, r.size)); CHECK(pn_jb(END(f), "ok", false));
    free(keep); bye(&r); CLEAN(f);
    /* 正在打开的时候断了 */
    f->lane[PN_LANE_SD].hold = true;
    CHECK_INT(raw(f, PN_OP_FILE_OPEN, "{\"src\":\"rec\",\"id\":\"r1\",\"file\":\"a\"}"), PN_RPC_LATER);
    link_down(f); CHECK_INT(f->sv.n_fast, 0);
    f->lane[PN_LANE_SD].hold = false; fake_settle(f); CLEAN(f);
    /* 版本太旧的 App：没有会话，只有线路断开的事件 */
    link_up(f);
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); CHECK(drain(f, &r, 1000)); bye(&r);
    f->sv.linked = false; pn_ev_t e = { .type = PN_EV_LINK_DOWN }; fake_ev(f, e);
    CLEAN(f); fake_free(f);
}

PN_TEST(nobody_answers)
{
    fake_t *f = rig_with(300000); rcv_t r;
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); CHECK(drain(f, &r, 40000)); bye(&r);
    fake_run(f, 25000); CHECK(pn_xfer_busy(f->c));
    fake_run(f, 8000);                                                  /* 一直不确认：不能占着快档不睡 */
    CHECK_STR(pn_js(END(f), "err", ""), "timeout"); CLEAN(f);
    fake_free(f);
}

PN_TEST(stopped_from_inside)
{
    fake_t *f = rig_with(300000); rcv_t a, b;
    /* 把盘交给电脑之前：停干净 */
    CHECK_STR(open_at(f, &a, "rec", "r1", "a", -1), "ok"); CHECK_STR(open_at(f, &b, "rec", "r2", "a", -1), "ok");
    pn_xfer_stop_all(f->c); fake_settle(f);
    CHECK_INT(fake_push_n(f, "xfer_end"), 2); CHECK_STR(pn_js(END(f), "err", ""), "cancelled"); CLEAN(f); bye(&a); bye(&b);
    pn_xfer_stop_all(f->c); CHECK_INT(fake_push_n(f, "xfer_end"), 2);
    /* 没电了：只保录音 */
    CHECK_STR(open_at(f, &a, "rec", "r1", "a", -1), "ok"); bye(&a);
    f->sv.batt = 4; pn_bus(f->c, PN_BUS_BATT, 4, NULL); fake_settle(f);
    CHECK_STR(pn_js(END(f), "err", ""), "low_batt"); CLEAN(f);
    CHECK_STR(open_at(f, &a, "rec", "r1", "a", -1), "low_batt"); bye(&a);
    f->sv.ext_power = true; CHECK_STR(open_at(f, &a, "rec", "r1", "a", -1), "ok"); CHECK(drain(f, &a, a.size)); bye(&a); CLEAN(f);
    fake_free(f);
}

PN_TEST(wipe_and_power_off)
{
    fake_t *f = rig_with(300000); rcv_t r; uint8_t x;
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); CHECK(drain(f, &r, 40000)); bye(&r);
    void *m = pn_new(f->c, 100); CHECK_INT(pn_xfer_send_mem(f->c, m, 100, &x), PN_OK);
    f->lane[PN_LANE_SD].hold = true; g_push_again = 1;                    /* 还欠着一条没推出去，也不许带到清空以后 */
    f->sv.wiping = true; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f);
    CHECK_INT(f->sv.n_fast, 0); CHECK_INT(f->sv.n_no_sleep, 0);
    f->lane[PN_LANE_SD].hold = false; fake_run(f, 100); CLEAN(f);
    const int n = f->sv.n_push; fake_run(f, 60000); CHECK_INT(f->sv.n_push, n);
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "busy"); bye(&r);
    m = pn_new(f->c, 100); CHECK_INT(pn_xfer_send_mem(f->c, m, 100, &x), PN_E_AGAIN);
    f->sv.wiping = false;
    /* 清空完（没重启的话）照样能用 */
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); CHECK(drain(f, &r, 40000)); bye(&r);
    /* 关机：停下，放开，不再接新的 */
    f->lane[PN_LANE_SD].hold = true;
    CHECK_INT(raw(f, PN_OP_FILE_OPEN, "{\"src\":\"rec\",\"id\":\"r2\",\"file\":\"a\"}"), PN_RPC_LATER);
    pn_bus(f->c, PN_BUS_POWER_OFF, PN_OFF_USER, NULL); fake_settle(f);
    CHECK_INT(f->sv.n_settling, 1); CHECK_INT(f->sv.n_fast, 0);           /* 工人还在读盘，等它关好文件 */
    f->lane[PN_LANE_SD].hold = false; fake_settle(f); CLEAN(f); CHECK_INT(f->open_files, 0);
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "busy"); bye(&r);
    fake_free(f);
}

PN_TEST(push_queue_full)
{
    fake_t *f = rig_with(1000); rcv_t r;
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok");
    fake_bulk_room(f, 32); pull(f, &r);
    g_push_again = 3;
    CHECK_STR(ack(f, &r), "ok"); CHECK_INT(fake_push_n(f, "xfer_end"), 0);
    fake_run(f, 400);                                                     /* 先欠着，排得上了再推 */
    CHECK_INT(fake_push_n(f, "xfer_end"), 1); CHECK(pn_jb(END(f), "ok", false)); bye(&r);
    /* 欠得太多：留最近的几条 */
    g_push_again = 1000;
    for (int i = 0; i < 6; i++) { CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); fake_bulk_room(f, 32); pull(f, &r); CHECK_STR(ack(f, &r), "ok"); bye(&r); }
    fake_push_clear(f); g_push_again = 0; fake_run(f, 400);
    CHECK_INT(fake_push_n(f, "xfer_end"), 4); CHECK_INT(pn_jn(END(f), "xfer", 0), r.id);
    CLEAN(f); fake_free(f);
}

PN_TEST(screenshot_waits_to_be_fetched)
{
    fake_t *f = rig_with(1000); uint8_t x = 0, y = 0, z = 0; uint8_t *m = pn_new(f->c, 5000);
    CHECK_INT(pn_xfer_send_mem(f->c, NULL, 100, &x), PN_E_ARG);
    CHECK_INT(pn_xfer_send_mem(f->c, pn_new(f->c, 8), 0, &x), PN_E_ARG);      /* 没收下的也由这里释放，调的人不用管 */
    for (uint32_t i = 0; i < 5000; i++) m[i] = at(i);
    CHECK_INT(pn_xfer_send_mem(f->c, m, 5000, &x), PN_OK); CHECK(x > 0);
    fake_bulk_room(f, 32); fake_run(f, 100);
    CHECK_INT(f->sv.n_bulk, 0);                                           /* 手机还不知道编号，先不发 */
    CHECK_INT(pn_xfer_send_mem(f->c, pn_new(f->c, 8), 8, &y), PN_OK); CHECK(y != x);
    CHECK_INT(pn_xfer_send_mem(f->c, pn_new(f->c, 8), 8, &z), PN_E_AGAIN);
    rcv_t r = { .id = x, .size = 5000, .d = calloc(1, 5000) };
    CHECK_STR(ask(f, "xfer_ack", "{\"xfer\":%u,\"off\":0}", x), "ok");
    CHECK(drain(f, &r, 5000)); CHECK(blob_ok(r.d, 0, 5000)); CHECK(pn_jb(END(f), "ok", false)); bye(&r);
    fake_run(f, 31000);                                                   /* 另一张一直没人来取：丢掉 */
    CHECK_STR(pn_js(END(f), "err", ""), "timeout"); CLEAN(f);
    CHECK_INT(pn_xfer_send_mem(f->c, pn_new(f->c, 8), 8, &y), PN_OK);
    CHECK_STR(ask(f, "xfer_abort", "{\"xfer\":%u}", y), "ok"); CLEAN(f);
    /* 对方断了 */
    CHECK_INT(pn_xfer_send_mem(f->c, pn_new(f->c, 8), 8, &y), PN_OK); link_down(f); CLEAN(f);
    fake_free(f);
}

PN_TEST(power_cut_half_way)
{
    for (int how = 0; how < 2; how++) {
        fake_t *f = rig_with(300000); rcv_t r;
        CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); CHECK(drain(f, &r, 100000));
        const uint32_t have = r.got; uint8_t *keep = malloc(r.size); memcpy(keep, r.d, have); bye(&r);
        fake_power_cut(f, how ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); sources(f); f->sv.room = 0;
        CHECK(!pn_xfer_busy(f->c));
        CHECK_STR(open_at(f, &r, "rec", "r1", "a", have), "ok"); CHECK(drain(f, &r, r.size));
        memcpy(r.d, keep, have); CHECK(blob_ok(r.d, 0, r.size));
        free(keep); bye(&r); CLEAN(f); fake_free(f);
    }
}

PN_TEST(hundred_times)
{
    fake_t *f = rig_with(70000); rcv_t r; bool seen[256] = { 0 }; int dup = 0;
    for (int i = 0; i < 300; i++) {
        CHECK_STR(open_at(f, &r, i & 1 ? "rec" : "crash", i & 1 ? "r1" : "c1", i & 1 ? "a" : "", -1), "ok");
        if (!r.id) PN_FAIL_("编号是 0");
        if (i < 255) { dup += seen[r.id]; seen[r.id] = true; }
        drain(f, &r, i % 3 * 20000u);
        switch (i % 5) {
        case 0: ask(f, "xfer_abort", "{\"xfer\":%u}", r.id); break;
        case 1: link_down(f); link_up(f); break;
        case 2: pn_xfer_stop_all(f->c); fake_settle(f); break;
        case 3: drain(f, &r, r.size); break;
        default: r.crc ^= 1; fake_bulk_room(f, 4); pull(f, &r); ack(f, &r); break;
        }
        bye(&r); fake_push_clear(f);
        CLEAN(f);
    }
    CHECK_INT(dup, 0);                                                    /* 编号转一圈才重用：路上剩下的旧帧不会当成新的 */
    CHECK_INT(f->open_files, 0); fake_free(f);
}
PN_MAIN()
