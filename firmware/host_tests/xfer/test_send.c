/* 发文件：录音盘、片内闪存、内存里的，续传、确认、断线、盘出错、清空 */
#include "rig.h"

#define END(f) fake_push((f), "xfer_end", -1)

static void put(fake_t *f, pn_vol_t v, const char *path, uint32_t n) { uint8_t *b = blob(n); fake_fs_put(f, v, path, b, n); free(b); }

PN_TEST(sd_whole_file)
{
    fake_t *f = rig(); rcv_t r;
    put(f, PN_VOL_SD, "rec/r1/seg_0001", 300001);
    CHECK_STR(open_at(f, &r, "rec", "r1", "seg_0001", -1), "ok");
    CHECK_INT(r.size, 300001); CHECK(r.id > 0);
    CHECK(pn_xfer_busy(f->c)); CHECK_INT(f->sv.n_fast, 1); CHECK_INT(f->sv.n_no_sleep, 1);
    CHECK(drain(f, &r, r.size));
    CHECK(r.last); CHECK_INT(r.dup + r.gap, 0); CHECK(blob_ok(r.d, 0, r.size));
    /* 结束的话：大小和从打开处算起的校验和 */
    REQUIRE(END(f));
    CHECK(pn_jb(END(f), "ok", false)); CHECK_INT(pn_jn(END(f), "size", 0), 300001);
    CHECK_INT(pn_jn(END(f), "crc32", 0), pn_crc32(0, r.d, r.size)); CHECK_INT(pn_jn(END(f), "xfer", 0), r.id);
    CHECK_INT(fake_push_n(f, "xfer_end"), 1);
    CHECK_INT(fake_trace_n(f, PN_T_XFER_START), 1);
    CHECK_INT(f->sv.n_sd_fault, 0); CHECK_INT(f->open_files, 0);
    /* 一次读 32 KB，不是一包读一次 */
    CHECK(f->fs_ops[FK_OPEN] <= 11);
    CLEAN(f); bye(&r); fake_free(f);
}

PN_TEST(resume_offsets)
{
    fake_t *f = rig(); rcv_t r;
    put(f, PN_VOL_SD, "rec/r1/a", 100000);
    /* 从半截接着传：前面的不再发，校验和从这里算起 */
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", 50001), "ok");
    CHECK_INT(r.size, 100000); CHECK(drain(f, &r, r.size));
    CHECK(blob_ok(r.d, 50001, 100000)); CHECK_INT(r.dup + r.gap, 0);
    CHECK_INT(pn_jn(END(f), "crc32", 0), pn_crc32(0, r.d + 50001, 49999)); CHECK(pn_jb(END(f), "ok", false));
    bye(&r); CLEAN(f);
    /* 手机其实已经收齐了：一块都不用发，确认一下就完 */
    fake_push_clear(f);
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", 100000), "ok");
    CHECK_INT(r.size, 100000);
    fake_bulk_room(f, 32); pull(f, &r); CHECK_INT(r.frames, 0);
    CHECK_STR(ack(f, &r), "ok");
    REQUIRE(END(f)); CHECK(pn_jb(END(f), "ok", false)); CHECK_INT(pn_jn(END(f), "crc32", 9), 0);
    bye(&r); CLEAN(f);
    /* 手机记着的比文件还长（文件换过了）：照实说多大，它会从头来。同一个再开一次，旧的自动让位 */
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", 100001), "ok");
    CHECK_INT(r.size, 100000); uint8_t old = r.id; bye(&r);
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", 0), "ok");
    CHECK(r.id != old); CHECK(drain(f, &r, r.size)); CHECK(blob_ok(r.d, 0, r.size));
    bye(&r); CLEAN(f); fake_free(f);
}

PN_TEST(edge_sizes)
{
    /* 正好一帧、差一个字节、正好一次读的大小、跨过环的边界 */
    static const uint32_t N[] = { 1, 500, 501, 502, 32767, 32768, 32769, 65536, 131072, 131073, 262144 };
    for (unsigned i = 0; i < PN_ARRAY_LEN(N); i++) {
        fake_t *f = rig(); rcv_t r;
        put(f, PN_VOL_SD, "rec/r1/a", N[i]);
        CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok");
        CHECK_INT(r.size, N[i]); CHECK(drain(f, &r, r.size)); CHECK(blob_ok(r.d, 0, r.size));
        REQUIRE(END(f)); CHECK(pn_jb(END(f), "ok", false));
        CLEAN(f); bye(&r); fake_free(f);
    }
}

PN_TEST(empty_file)
{
    fake_t *f = rig(); rcv_t r;
    fake_fs_put(f, PN_VOL_SD, "rec/r1/a", "", 0);
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok");
    CHECK_INT(r.size, 0); CHECK_STR(ack(f, &r), "ok");
    REQUIRE(END(f)); CHECK(pn_jb(END(f), "ok", false)); bye(&r);
    g_mem_n = 0;                                                          /* 一条没有字的闪记 */
    CHECK_STR(open_at(f, &r, "memo", "m1", "", -1), "ok");
    CHECK_INT(r.size, 0); CHECK_STR(ack(f, &r), "ok"); CHECK_INT(fake_push_n(f, "xfer_end"), 2);
    CLEAN(f); bye(&r); fake_free(f);
}

PN_TEST(window_and_room)
{
    fake_t *f = rig(); rcv_t r;
    put(f, PN_VOL_SD, "rec/r1/a", 400000);
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok");
    CHECK_INT(f->sv.n_bulk, 0);                                           /* 线上没空位：一帧都不硬塞 */
    for (int i = 0; i < 20; i++) { fake_bulk_room(f, 32); fake_run(f, 2); pull(f, &r); }
    CHECK(r.got <= PN_LIM_XFER_WINDOW); CHECK(r.got > PN_LIM_XFER_WINDOW - 600);      /* 不确认就停在一个窗口 */
    CHECK_STR(ack(f, &r), "ok");
    uint32_t was = r.got;
    for (int i = 0; i < 20; i++) { fake_bulk_room(f, 32); fake_run(f, 2); pull(f, &r); }
    CHECK(r.got - was <= PN_LIM_XFER_WINDOW); CHECK(r.got - was > PN_LIM_XFER_WINDOW - 600);
    CHECK(drain(f, &r, r.size)); CHECK(blob_ok(r.d, 0, r.size));
    CHECK(f->step_ms_max < 20);                                           /* 带内存检查会慢几倍，真机上是 5 毫秒以内 */
    CLEAN(f); bye(&r); fake_free(f);
}

PN_TEST(two_at_once)
{
    fake_t *f = rig(); rcv_t a, b, x;
    put(f, PN_VOL_SD, "rec/r1/a", 200000); put(f, PN_VOL_SD, "rec/r2/a", 60000); put(f, PN_VOL_SD, "rec/r3/a", 10);
    CHECK_STR(open_at(f, &a, "rec", "r1", "a", -1), "ok"); CHECK_STR(open_at(f, &b, "rec", "r2", "a", -1), "ok");
    CHECK(a.id != b.id);
    CHECK_STR(open_at(f, &x, "rec", "r3", "a", -1), "busy"); bye(&x);     /* 一次最多两个 */
    /* 两个轮着发，谁也不饿着 */
    fake_bulk_room(f, 32); pull(f, &a); b.seen = a.seen - 32; pull(f, &b);
    CHECK_INT(a.frames, 16); CHECK_INT(b.frames, 16);
    for (int i = 0; i < 500 && (a.got < a.size || b.got < b.size); i++) {
        fake_bulk_room(f, 32); fake_run(f, 2); pull(f, &a); pull(f, &b);
        if (a.acked < a.got && (a.got - a.acked >= 32768 || a.got == a.size)) CHECK_STR(ack(f, &a), "ok");
        if (b.acked < b.got && (b.got - b.acked >= 32768 || b.got == b.size)) CHECK_STR(ack(f, &b), "ok");
    }
    CHECK(blob_ok(a.d, 0, a.size)); CHECK(blob_ok(b.d, 0, b.size)); CHECK_INT(a.got, a.size); CHECK_INT(b.got, b.size);
    CHECK_INT(fake_push_n(f, "xfer_end"), 2);
    CHECK_STR(open_at(f, &x, "rec", "r3", "a", -1), "ok"); CHECK(drain(f, &x, 10));
    CLEAN(f); bye(&a); bye(&b); bye(&x); fake_free(f);
}

PN_TEST(memory_is_copied)
{
    fake_t *f = rig(); rcv_t r;
    for (uint32_t i = 0; i < sizeof g_mem; i++) g_mem[i] = (char)at(i);
    g_mem_n = sizeof g_mem;
    CHECK_STR(open_at(f, &r, "memo", "m1", "", -1), "ok");
    memset(g_mem, 0, sizeof g_mem);                                       /* 正文被改了、删了都不影响正在传的 */
    CHECK_INT(r.size, sizeof g_mem); CHECK(drain(f, &r, r.size)); CHECK(blob_ok(r.d, 0, r.size));
    CHECK(pn_jb(END(f), "ok", false)); bye(&r); CLEAN(f);
    /* 带 off 的 */
    for (uint32_t i = 0; i < sizeof g_mem; i++) g_mem[i] = (char)at(i);
    CHECK_STR(open_at(f, &r, "memo", "m1", "", 69990), "ok"); CHECK(drain(f, &r, r.size)); CHECK(blob_ok(r.d, 69990, r.size));
    CLEAN(f); bye(&r); fake_free(f);
}

PN_TEST(data_volume)
{
    fake_t *f = rig(); rcv_t r;
    put(f, PN_VOL_DATA, "crash/last.bin", 90000);
    CHECK_STR(open_at(f, &r, "crash", "last.bin", "", -1), "ok");
    CHECK(drain(f, &r, r.size)); CHECK(blob_ok(r.d, 0, r.size));
    CLEAN(f); bye(&r); fake_free(f);
}

PN_TEST(bad_requests)
{
    fake_t *f = rig(); rcv_t r;
    put(f, PN_VOL_SD, "rec/r1/a", 100);
    CHECK_STR(ask(f, "file_open", "{\"src\":\"nope\",\"id\":\"r1\",\"file\":\"a\"}"), "bad_field:src");
    CHECK_STR(ask(f, "file_open", "{\"id\":\"r1\",\"file\":\"a\"}"), "bad_field:src");
    CHECK_STR(ask(f, "file_open", "{\"src\":\"rec\",\"id\":\"../st\",\"file\":\"a\"}"), "bad_field:id");
    CHECK_STR(ask(f, "file_open", "{\"src\":\"rec\",\"id\":\"a/b\",\"file\":\"a\"}"), "bad_field:id");
    CHECK_STR(ask(f, "file_open", "{\"src\":\"rec\",\"id\":\"r1\",\"file\":\"..\\\\x\"}"), "bad_field:file");
    CHECK_STR(ask(f, "file_open", "{\"src\":\"rec\",\"id\":\"r1\",\"file\":\"a\\u0001\"}"), "bad_field:file");
    CHECK_HAS(ask(f, "file_open", "{\"src\":\"rec\",\"id\":\"r1\",\"file\":\"a\",\"off\":-1}"), "bad_field");
    CHECK_STR(ask(f, "file_open", "{\"src\":\"export\",\"id\":\"x\",\"file\":\"a\"}"), "not_supported");      /* 没人登记这个来源 */
    CHECK_STR(ask(f, "file_open", "{\"src\":\"rec\",\"id\":\"r1\",\"file\":\"没有\"}"), "bad_field");           /* 登记的人说名字不对 */
    CHECK_STR(ask(f, "file_open", "{\"src\":\"rec\",\"id\":\"r1\",\"file\":\"zzz\"}"), "not_found");
    g_res_err = PN_E_NOTFOUND; CHECK_STR(ask(f, "file_open", "{\"src\":\"rec\",\"id\":\"r1\",\"file\":\"a\"}"), "not_found"); g_res_err = 0;
    CHECK_STR(ask(f, "xfer_ack", "{\"xfer\":9,\"off\":0}"), "not_found");
    CHECK_HAS(ask(f, "xfer_ack", "{\"xfer\":9}"), "bad_field");
    CHECK_HAS(ask(f, "xfer_ack", "{\"xfer\":900,\"off\":0}"), "bad_field");
    CHECK_STR(ask(f, "xfer_abort", "{\"xfer\":9}"), "ok");                                                    /* 本来就没有：和停掉了一样 */
    CHECK_HAS(ask(f, "xfer_abort", "{}"), "bad_field");
    CHECK_INT(fake_push_n(f, "xfer_end"), 0); CLEAN(f);
    /* 确认的位置还没发到 */
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok");
    CHECK_STR(ask(f, "xfer_ack", "{\"xfer\":%u,\"off\":50}", r.id), "bad_field:off");
    CHECK_STR(ask(f, "xfer_ack", "{\"xfer\":%u,\"off\":4000000000}", r.id), "bad_field:off");
    CHECK(drain(f, &r, 100)); CLEAN(f);
    CHECK(fake_trace_n(f, PN_T_XFER_START) >= 10);                        /* 打不开也要记一笔，a 是原因 */
    bye(&r); fake_free(f);
}

PN_TEST(crc_mismatch_and_stale_ack)
{
    fake_t *f = rig(); rcv_t r;
    put(f, PN_VOL_SD, "rec/r1/a", 200000);
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok");
    CHECK(drain(f, &r, 70000));
    CHECK_STR(ask(f, "xfer_ack", "{\"xfer\":%u,\"off\":1,\"crc32\":5}", r.id), "ok");          /* 迟到的旧确认：不看 */
    CHECK_INT(fake_push_n(f, "xfer_end"), 0);
    fake_bulk_room(f, 32); pull(f, &r);
    r.crc ^= 1;
    CHECK_STR(ack(f, &r), "ok");
    REQUIRE(END(f)); CHECK(!pn_jb(END(f), "ok", true)); CHECK_STR(pn_js(END(f), "err", ""), "bad_hash");
    CHECK_STR(ack(f, &r), "not_found");
    CLEAN(f); bye(&r); fake_free(f);
}

PN_TEST(abort_stops_it)
{
    fake_t *f = rig(); rcv_t r;
    put(f, PN_VOL_SD, "rec/r1/a", 200000);
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); CHECK(drain(f, &r, 10000));
    CHECK_STR(ask(f, "xfer_abort", "{\"xfer\":%u}", r.id), "ok");
    int n = f->sv.n_bulk;
    fake_bulk_room(f, 32); fake_run(f, 100);
    CHECK_INT(f->sv.n_bulk, n); CHECK_INT(fake_push_n(f, "xfer_end"), 0);                        /* 它自己要停的，不用再告诉它 */
    CLEAN(f); bye(&r); fake_free(f);
}

PN_TEST(sd_read_errors)
{
    fake_t *f = rig(); rcv_t r;
    put(f, PN_VOL_SD, "rec/r1/a", 300000);
    /* 第一块就读不出来 */
    fake_fs_fail(f, PN_VOL_SD, FK_READ, 0, 1, PN_E_IO, false);
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "io"); bye(&r);
    CHECK_INT(f->sv.n_sd_fault, 1); CLEAN(f);
    /* 读到一半坏了 */
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok");
    fake_fs_fail(f, PN_VOL_SD, FK_READ, 2, 1, PN_E_IO, false);
    drain(f, &r, r.size);
    CHECK(r.got < r.size); CHECK(blob_ok(r.d, 0, r.got));
    REQUIRE(END(f)); CHECK_STR(pn_js(END(f), "err", ""), "io"); CHECK_INT(f->sv.n_sd_fault, 2);
    CLEAN(f); bye(&r);
    /* 盘好了：重新打开就能传 */
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); CHECK(drain(f, &r, r.size)); CHECK(blob_ok(r.d, 0, r.size));
    bye(&r); CLEAN(f); fake_free(f);
}

PN_TEST(deleted_or_cut_short_half_way)
{
    fake_t *f = rig(); rcv_t r;
    put(f, PN_VOL_SD, "rec/r1/a", 300000);
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); drain(f, &r, 1000);
    fake_fs_rm_all(f, PN_VOL_SD);                                         /* 传到一半在背夹上删了 */
    drain(f, &r, r.size);
    REQUIRE(END(f)); CHECK_STR(pn_js(END(f), "err", ""), "not_found");
    CHECK_INT(f->sv.n_sd_fault, 0);                                       /* 不是盘坏了，别去重挂 */
    CLEAN(f); bye(&r);
    /* 文件比登记的人说的短：照盘上的来；比它长（还在录）：照说的来 */
    put(f, PN_VOL_SD, "rec/r1/b", 1000);
    g_say_size = 5000; CHECK_STR(open_at(f, &r, "rec", "r1", "b", -1), "ok"); CHECK_INT(r.size, 1000); CHECK(drain(f, &r, 1000)); bye(&r);
    g_say_size = 700; CHECK_STR(open_at(f, &r, "rec", "r1", "b", -1), "ok"); CHECK_INT(r.size, 700); CHECK(drain(f, &r, 700)); bye(&r);
    g_say_size = 0; CLEAN(f);
    /* 打开以后文件还在变长：按打开时的大小传完 */
    put(f, PN_VOL_SD, "rec/r1/c", 100000);
    CHECK_STR(open_at(f, &r, "rec", "r1", "c", -1), "ok"); drain(f, &r, 1000);
    put(f, PN_VOL_SD, "rec/r1/c", 150000);
    CHECK(drain(f, &r, r.size)); CHECK_INT(r.got, 100000); CHECK(blob_ok(r.d, 0, 100000)); CHECK(pn_jb(END(f), "ok", false));
    CLEAN(f); bye(&r); fake_free(f);
}
PN_MAIN()
