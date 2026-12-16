/* 收文件（升级包用）：顺序、重复、缺、越界、没确认就多发、确认和校验和、不要了、断线、清空 */
#include "rig.h"

#define END(f) fake_push((f), "xfer_end", -1)
#define ACK(f) fake_push((f), "xfer_ack", -1)

/* 收方的主人：记下来的东西 */
typedef struct { uint8_t *d; uint32_t size, got; int calls, gones, err; bool last; int fail_at; } own_t;
static int sink(pn_core_t *c, void *arg, uint32_t off, const uint8_t *d, uint16_t n, bool last)
{
    own_t *o = arg;
    o->calls++;
    if (o->fail_at && o->calls == o->fail_at) return PN_E_NOMEM;
    if (off != o->got || off + n > o->size) { PN_FAIL_("给得不连续：%u，应为 %u", off, o->got); return PN_E_ARG; }
    memcpy(o->d + off, d, n); o->got += n; o->last = last;
    return PN_OK;
}
static void gone(pn_core_t *c, void *arg, int err) { own_t *o = arg; o->gones++; o->err = err; }

static uint8_t g_id; static own_t g_o;
static fake_t *rig_rx(uint32_t size, uint32_t off)
{
    fake_t *f = rig();
    memset(&g_o, 0, sizeof g_o); g_o.size = size; g_o.got = off; g_o.d = calloc(1, size + 1u);
    CHECK_INT(pn_xfer_recv(f->c, size, off, sink, gone, &g_o, &g_id), PN_OK);
    return f;
}
static void done(fake_t *f) { free(g_o.d); fake_free(f); }
static void put(fake_t *f, uint8_t id, uint32_t off, uint32_t n)
{
    uint8_t b[4096]; pn_fhdr_t h = { .magic = PN_MAGIC_FILE, .id = id, .seq = (uint16_t)off, .total = (uint16_t)(off >> 16) };
    for (uint32_t i = 0; i < n; i++) b[i] = at(off + i);
    fake_bulk_in(f, PN_MAGIC_FILE, &h, b, (uint16_t)n);
}
static uint32_t crc_of(uint32_t from, uint32_t to) { uint8_t *b = blob(to); uint32_t k = pn_crc32(0, b + from, to - from); free(b); return k; }

PN_TEST(in_order_with_acks)
{
    fake_t *f = rig_rx(200000, 0);
    CHECK(g_id > 0); CHECK(pn_xfer_busy(f->c)); CHECK_INT(f->sv.n_fast, 1); CHECK_INT(f->sv.n_no_sleep, 1);
    for (uint32_t off = 0; off < 200000; off += 500) {
        put(f, g_id, off, PN_MIN(500, 200000 - off));
        if (off % 16000 == 0) pn_xfer_commit(f->c, g_id, off);             /* 写好一块确认一块 */
    }
    CHECK_INT(g_o.got, 200000); CHECK(g_o.last); CHECK(blob_ok(g_o.d, 0, 200000));
    /* 每写好半个窗口才说一次；还没写好的不确认 */
    const int n = fake_push_n(f, "xfer_ack");
    CHECK(n >= 4 && n <= 6); CHECK_INT(pn_jn(ACK(f), "off", 0), 192000); CHECK_INT(pn_jn(ACK(f), "xfer", 0), g_id);
    CHECK_INT(pn_jn(ACK(f), "crc32", 0), crc_of(0, 192000));
    pn_xfer_commit(f->c, g_id, 200000);
    CHECK_INT(pn_jn(ACK(f), "off", 0), 200000); CHECK_INT(pn_jn(ACK(f), "crc32", 0), crc_of(0, 200000));
    CHECK_INT(g_o.gones, 0); CHECK_INT(fake_push_n(f, "xfer_end"), 0);
    pn_xfer_recv_end(f->c, g_id);                                       /* 主人收好了 */
    CHECK_INT(g_o.gones, 0); CLEAN(f);
    put(f, g_id, 0, 500); CHECK_INT(g_o.got, 200000);                    /* 路上剩下的不理 */
    done(f);
}

PN_TEST(resume_counts_from_there)
{
    fake_t *f = rig_rx(100000, 30000);
    for (uint32_t off = 30000; off < 100000; off += 500) { put(f, g_id, off, 500); pn_xfer_commit(f->c, g_id, off + 500); }
    CHECK(blob_ok(g_o.d, 30000, 100000));
    CHECK_INT(pn_jn(ACK(f), "off", 0), 100000); CHECK_INT(pn_jn(ACK(f), "crc32", 0), crc_of(30000, 100000));
    pn_xfer_recv_end(f->c, g_id); CLEAN(f); done(f);
}

PN_TEST(duplicates_and_overlaps)
{
    fake_t *f = rig_rx(10000, 0);
    put(f, g_id, 0, 500); put(f, g_id, 0, 500); put(f, g_id, 500, 500); put(f, g_id, 0, 1000);
    CHECK_INT(g_o.got, 1000); CHECK_INT(g_o.calls, 2);
    put(f, g_id, 800, 500); CHECK_INT(g_o.got, 1300);                   /* 换了线以后边界不一样：接上新的那一截 */
    put(f, (uint8_t)(g_id + 1), 1300, 500); CHECK_INT(g_o.got, 1300);    /* 别人的编号 */
    put(f, g_id, 1300, 0); CHECK_INT(g_o.calls, 3);
    for (uint32_t off = 1300; off < 10000; off += 100) put(f, g_id, off, 100);
    CHECK(g_o.last); CHECK(blob_ok(g_o.d, 0, 10000)); CHECK_INT(g_o.gones, 0);
    pn_xfer_recv_end(f->c, g_id); CLEAN(f); done(f);
}

PN_TEST(gap_beyond_and_flood)
{
    /* 缺了一块 */
    fake_t *f = rig_rx(200000, 0);
    put(f, g_id, 0, 500); put(f, g_id, 1000, 500);
    CHECK_INT(g_o.gones, 1); CHECK_INT(g_o.err, PN_E_IO); CHECK_STR(pn_js(END(f), "err", ""), "io"); CHECK(!pn_jb(END(f), "ok", true)); CLEAN(f);
    put(f, g_id, 500, 500); CHECK_INT(g_o.got, 500); CHECK_INT(g_o.gones, 1); done(f);
    /* 比说好的长 */
    f = rig_rx(1000, 0);
    put(f, g_id, 0, 500); put(f, g_id, 500, 501);
    CHECK_INT(g_o.gones, 1); CHECK_INT(g_o.got, 500); CHECK_STR(pn_js(END(f), "err", ""), "bad_hash"); CLEAN(f); done(f);
    /* 位置离谱：不许回绕成小的 */
    f = rig_rx(1000, 0);
    put(f, g_id, 0xFFFFFF00u, 500);
    CHECK_INT(g_o.gones, 1); CHECK_INT(g_o.got, 0); CLEAN(f); done(f);
    /* 没等确认就一直发 */
    f = rig_rx(200000, 0);
    uint32_t off = 0;
    for (; off < 100000 && !g_o.gones; off += 500) put(f, g_id, off, 500);
    CHECK(g_o.got <= PN_LIM_XFER_WINDOW); CHECK(g_o.got > PN_LIM_XFER_WINDOW - 500); CHECK_INT(g_o.gones, 1); CHECK_STR(pn_js(END(f), "err", ""), "io"); CLEAN(f); done(f);
}

PN_TEST(commit_is_checked)
{
    fake_t *f = rig_rx(100000, 0);
    for (uint32_t off = 0; off < 40000; off += 500) put(f, g_id, off, 500);
    pn_xfer_commit(f->c, g_id, 40001);                                   /* 还没收到的：不信 */
    pn_xfer_commit(f->c, (uint8_t)(g_id + 1), 40000);
    CHECK_INT(fake_push_n(f, "xfer_ack"), 0);
    pn_xfer_commit(f->c, g_id, 40000); CHECK_INT(fake_push_n(f, "xfer_ack"), 1);
    pn_xfer_commit(f->c, g_id, 40000); pn_xfer_commit(f->c, g_id, 10); CHECK_INT(fake_push_n(f, "xfer_ack"), 1);
    pn_xfer_recv_end(f->c, (uint8_t)(g_id + 1)); CHECK(pn_xfer_busy(f->c));
    pn_xfer_recv_end(f->c, g_id); CLEAN(f); done(f);
}

PN_TEST(owner_says_no)
{
    fake_t *f = rig_rx(10000, 0);
    g_o.fail_at = 3;
    for (uint32_t off = 0; off < 3000; off += 500) put(f, g_id, off, 500);
    CHECK_INT(g_o.calls, 3); CHECK_INT(g_o.gones, 1); CHECK_INT(g_o.err, PN_E_NOMEM); CHECK_INT(fake_push_n(f, "xfer_end"), 1); CLEAN(f);
    done(f);
}

PN_TEST(arguments_and_one_at_a_time)
{
    fake_t *f = rig_rx(10000, 0); uint8_t x = 0;
    CHECK_INT(pn_xfer_recv(f->c, 500, 0, sink, gone, &g_o, &x), PN_E_AGAIN);
    pn_xfer_recv_end(f->c, g_id);
    CHECK_INT(pn_xfer_recv(f->c, 0, 0, sink, gone, &g_o, &x), PN_E_ARG); CHECK_INT(pn_xfer_recv(f->c, 500, 501, sink, gone, &g_o, &x), PN_E_ARG);
    CHECK_INT(pn_xfer_recv(f->c, 500, 0, NULL, gone, &g_o, &x), PN_E_ARG); CHECK_INT(pn_xfer_recv(f->c, 500, 0, sink, NULL, &g_o, &x), PN_E_ARG);
    CHECK_INT(pn_xfer_recv(f->c, 500, 500, sink, gone, &g_o, &x), PN_OK);  /* 已经收齐了也要给个编号，手机会直接说收完了 */
    CHECK(x != g_id); pn_xfer_recv_end(f->c, x); CLEAN(f); done(f);
}

PN_TEST(phone_gives_up_or_goes_away)
{
    fake_t *f = rig_rx(10000, 0); rcv_t r;
    put(f, g_id, 0, 500);
    CHECK_STR(ask(f, "xfer_abort", "{\"xfer\":%u}", g_id), "ok");
    CHECK_INT(g_o.gones, 1); CHECK_INT(g_o.err, PN_E_CANCELLED); CHECK_INT(fake_push_n(f, "xfer_end"), 0); CLEAN(f); done(f);

    f = rig_rx(10000, 0); put(f, g_id, 0, 500);
    f->sv.linked = false; pn_bus(f->c, PN_BUS_SESSION, 0, NULL); fake_settle(f);
    CHECK_INT(g_o.gones, 1); CHECK_INT(g_o.err, PN_E_LINK); CLEAN(f); done(f);

    /* 一直没动静 */
    f = rig_rx(10000, 0); put(f, g_id, 0, 500); fake_run(f, 25000); CHECK_INT(g_o.gones, 0);
    put(f, g_id, 500, 500); fake_run(f, 25000); CHECK_INT(g_o.gones, 0); fake_run(f, 6000);
    CHECK_INT(g_o.gones, 1); CHECK_INT(g_o.err, PN_E_TIMEOUT); CHECK_STR(pn_js(END(f), "err", ""), "timeout"); CLEAN(f); done(f);

    /* 清空、关机、没电、主人叫停 */
    f = rig_rx(10000, 0); f->sv.wiping = true; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); CHECK_INT(g_o.gones, 1); CLEAN(f);
    uint8_t x; CHECK_INT(pn_xfer_recv(f->c, 500, 0, sink, gone, &g_o, &x), PN_E_AGAIN); done(f);
    f = rig_rx(10000, 0); pn_bus(f->c, PN_BUS_POWER_OFF, PN_OFF_USER, NULL); fake_settle(f); CHECK_INT(g_o.gones, 1); CLEAN(f);
    CHECK_INT(pn_xfer_recv(f->c, 500, 0, sink, gone, &g_o, &x), PN_E_AGAIN); done(f);
    f = rig_rx(10000, 0); f->sv.batt = 3; pn_bus(f->c, PN_BUS_BATT, 3, NULL); fake_settle(f); CHECK_INT(g_o.gones, 1); CHECK_STR(pn_js(END(f), "err", ""), "low_batt"); CLEAN(f); done(f);
    f = rig_rx(10000, 0); pn_xfer_stop_all(f->c); CHECK_INT(g_o.gones, 1); CHECK_INT(g_o.err, PN_E_CANCELLED); CLEAN(f); done(f);

    /* 一边收一边发，互不影响 */
    f = rig_rx(50000, 0);
    uint8_t *b = blob(50000); fake_fs_put(f, PN_VOL_SD, "rec/r1/a", b, 50000); free(b);
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); CHECK(r.id != g_id);
    for (uint32_t off = 0; off < 50000; off += 500) { put(f, g_id, off, 500); pn_xfer_commit(f->c, g_id, off + 500); }
    CHECK(drain(f, &r, r.size)); CHECK(blob_ok(r.d, 0, r.size)); CHECK(blob_ok(g_o.d, 0, 50000)); bye(&r);
    pn_xfer_recv_end(f->c, g_id); CLEAN(f); done(f);
}

PN_TEST(hundred_times)
{
    fake_t *f = rig_rx(100000, 0);
    for (int i = 0; i < 100; i++) {
        put(f, g_id, 0, 500); put(f, g_id, 500, 500);
        if (i & 1) pn_xfer_recv_end(f->c, g_id); else put(f, g_id, 5000, 500);
        CLEAN(f); g_o.got = 0; fake_push_clear(f);
        CHECK_INT(pn_xfer_recv(f->c, 100000, 0, sink, gone, &g_o, &g_id), PN_OK);
    }
    CHECK_INT(g_o.gones, 50); pn_xfer_recv_end(f->c, g_id); CLEAN(f); done(f);
}
PN_MAIN()
