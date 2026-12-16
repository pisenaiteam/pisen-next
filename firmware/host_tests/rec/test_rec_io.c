/* test_rec_io.c —— 盘忙、盘坏、盘满、关机、清空、录太久：声音一包都不能少，少了要说得清 */
#include "rec_test.h"

#define DT   PN_LIM_OPUS_FRAME_MS
#define M(f) fake_m(f)
#define SD   PN_VOL_SD

static char g_id[PN_S_ID];
static const char *start(fake_t *f) { CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_OK); fake_settle(f); PN_COPY(g_id, pn_rec_id(f->c)); return g_id; }
static const pn_m_rec_t *lib_find(fake_t *f, const char *id) { return pn_lib_find(f->c, id); }
static int trace_last(fake_t *f, uint16_t code) { for (int i = f->sv.n_trace - 1; i >= 0; i--) if (f->sv.trace[i].code == code) return i; return -1; }
static int trace_bad(fake_t *f, uint16_t code) { int k = 0; for (int i = 0; i < f->sv.n_trace; i++) k += f->sv.trace[i].code == code && !f->sv.trace[i].ok; return k; }
/* 在录音盘线程里动一下盘 */
static void sd_rm(fake_t *f, const char *path) { int lane = f->cur_lane; f->cur_lane = PN_LANE_SD; CHECK_INT(f->port.fs->unlink_(f->port.ctx, SD, path), PN_OK); f->cur_lane = lane; }
static const pn_m_card_t *card(fake_t *f) { return f->sv.n_card ? &f->sv.card[f->sv.n_card - 1] : NULL; }

/* 换掉假服务里的那一个：一样地存，顺手记下 rec 前后都说了些什么 */
static struct { uint8_t state; uint16_t segs; uint32_t dur_ms; } g_said[16]; static int g_n_said;
int pn_lib_put(pn_core_t *c, const pn_m_rec_t *r)
{
    fake_t *f = pn_port(c)->ctx; int i = 0;
    if (g_n_said < 16) { g_said[g_n_said].state = r->state; g_said[g_n_said].segs = r->segs; g_said[g_n_said++].dur_ms = r->dur_ms; }
    while (i < f->sv.n_rec && strcmp(f->sv.rec[i].id, r->id)) i++;
    if (i == 16) return PN_E_NOSPACE;
    f->sv.rec[i] = *r; f->sv.n_rec = PN_MAX(f->sv.n_rec, i + 1);
    pn_bus(c, PN_BUS_REC_CHANGED, 0, r->id);
    return PN_OK;
}

/* ==================== 盘忙 ==================== */

PN_TEST(lane_again)
{
    fake_t *f = rig();
    f->lane[PN_LANE_SD].again = 7;
    const char *id = start(f); fake_run(f, 5000);
    f->lane[PN_LANE_SD].again = 12; fake_run(f, 8000);
    const int n = mic_n(f); f->lane[PN_LANE_SD].again = 9;
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 4000);
    tape_ok(f, id, n); CHECK_INT(f->sv.n_sd_fault, 0);  /* 线程忙不算盘的错 */
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

PN_TEST(sd_stuck_30s)
{
    fake_t *f = rig(); const char *id = start(f);
    fake_run(f, 10000); CHECK_STR(M(f)->rec.warn, "");
    f->lane[PN_LANE_SD].hold = true; fake_run(f, 30000);
    CHECK(pn_rec_on(f->c)); CHECK_STR(M(f)->rec.warn, "录音盘有点慢，先攒着");
    f->lane[PN_LANE_SD].hold = false; fake_run(f, 2000); CHECK_STR(M(f)->rec.warn, "");
    const int n = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000);
    tape_ok(f, id, n); CHECK(!f->sv.n_card);
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* 攒满 80 秒还写不进去：停下并说明。后来好了，攒着的一包不少 */
PN_TEST(sd_stuck_for_good)
{
    fake_t *f = rig(); const char *id = start(f);
    fake_run(f, 10000); f->lane[PN_LANE_SD].hold = true;
    fake_run(f, 70000); CHECK(pn_rec_on(f->c));
    fake_run(f, 15000); CHECK(!pn_rec_on(f->c)); CHECK(!mic_on_(f));
    CHECK_INT(M(f)->nav.page, PN_PG_MINUTES); CHECK_STR(M(f)->minutes.busy_text, "录音盘写不进去，前面的存好了"); CHECK(!M(f)->minutes.busy);
    CHECK_INT(f->sv.last_fx, PN_HAP_END);
    const int n = mic_n(f);
    fake_in(f, PN_IN_UNDO, 0, 0, NULL); CHECK(!pn_rec_on(f->c));               /* 不是人停的，没有撤销 */
    f->lane[PN_LANE_SD].hold = false; fake_run(f, 1000);
    tape_t *t = tape_ok(f, id, n); CHECK_INT(t->meta.end, PNE_REC_END_ERROR); CHECK(n * DT > 80000);
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* ==================== 盘出错 ==================== */

/* 每一种操作、各个时机错一两次：最后文件都得是全的 */
PN_TEST(every_op_fails)
{
    static const struct { fake_fop_t op; int err; bool silent; } HOW[] = {
        { FK_OPEN, PN_E_IO, false }, { FK_READ, PN_E_IO, false }, { FK_WRITE, PN_E_IO, false }, { FK_WRITE, 0, true }, { FK_SYNC, PN_E_IO, false }, { FK_SYNC, PN_E_TIMEOUT, false },
        { FK_CLOSE, PN_E_IO, false }, { FK_RENAME, PN_E_IO, false }, { FK_UNLINK, PN_E_IO, false }, { FK_MKDIR, PN_E_IO, false }, { FK_STAT, PN_E_IO, false },
    };
    for (size_t h = 0; h < PN_ARRAY_LEN(HOW); h++) for (int when = 0; when < 6; when++) for (int count = 1; count <= 2; count++) {
        fake_t *f = rig();
        if (when == 0) fake_fs_fail(f, SD, HOW[h].op, 0, count, HOW[h].err, HOW[h].silent);               /* 刚开始，建目录、写元数据 */
        const char *id = start(f);
        fake_run(f, 5000); if (when == 1) fake_fs_fail(f, SD, HOW[h].op, 0, count, HOW[h].err, HOW[h].silent);
        fake_run(f, 5000); if (when == 2) fake_fs_fail(f, SD, HOW[h].op, 1, count, HOW[h].err, HOW[h].silent);
        fake_run(f, 49600); if (when == 3) fake_fs_fail(f, SD, HOW[h].op, 0, count, HOW[h].err, HOW[h].silent);       /* 正要封口 */
        pn_rec_mark(f->c); fake_run(f, 900); if (when == 4) fake_fs_fail(f, SD, HOW[h].op, 2, count, HOW[h].err, HOW[h].silent);
        fake_run(f, 5000); const int n = mic_n(f);
        pn_rec_stop(f->c, PNE_REC_END_USER); if (when == 5) fake_fs_fail(f, SD, HOW[h].op, 1, count, HOW[h].err, HOW[h].silent);          /* 收尾 */
        fake_run(f, 4000);
        const int was = pn_fails;
        tape_t *t = tape_ok(f, id, n); CHECK_INT(t->n_seg, 2); CHECK_INT(t->n_mark, 1); CHECK(pn_rec_idle(f->c)); CHECK_INT(lib_find(f, id)->state, PNE_REC_STATE_SAVED);
        if (pn_fails != was) printf("    ↑ 操作 %d 时机 %d 次数 %d%s\n", (int)HOW[h].op, when, count, HOW[h].silent ? " 假成功" : "");
        memset(f->fault, 0, sizeof f->fault); fake_run(f, 70000); clean(f);
        fake_free(f);
    }
}

/* 一直写不进去：报给 fsman 让它重新挂盘，好了接着写 */
PN_TEST(writes_fail_10s)
{
    fake_t *f = rig(); const char *id = start(f); fake_run(f, 5000);
    const int ok = fake_trace_n(f, PN_T_REC_DISK);
    fake_fs_fail(f, SD, FK_WRITE, 0, 100000, PN_E_IO, false); fake_run(f, 10000);
    CHECK(f->sv.n_sd_fault >= 5); CHECK(!pn_rec_idle(f->c)); CHECK_INT(trace_bad(f, PN_T_REC_DISK), 1);       /* 一直错只记一条，不刷屏 */
    CHECK_STR(M(f)->rec.warn, "录音盘有点慢，先攒着");
    memset(f->fault, 0, sizeof f->fault); fake_run(f, 2000); CHECK_STR(M(f)->rec.warn, "");
    CHECK_INT(fake_trace_n(f, PN_T_REC_DISK), ok + 2); CHECK(f->sv.trace[trace_last(f, PN_T_REC_DISK)].ok);  /* 好了也记一条 */
    const int n = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000); tape_ok(f, id, n);
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* 停下时盘坏着，一分钟后好了：内存里的还在，照样存全 */
PN_TEST(stop_while_broken)
{
    fake_t *f = rig(); const char *id = start(f); fake_run(f, 10000);
    fake_fs_fail(f, SD, FK_SYNC, 0, 100000, PN_E_IO, false); fake_run(f, 5000);
    const int n = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 60000);
    CHECK(pn_rec_idle(f->c));                          /* 一直不行的时候，得让 fsman 能把盘拆下来重挂 */
    CHECK_INT(lib_find(f, id)->state, PNE_REC_STATE_RECORDING);                /* 还没存好，不能说存好了 */
    CHECK_INT(M(f)->nav.page, PN_PG_MINUTES); CHECK_STR(M(f)->minutes.busy_text, "录音盘写不进去，还在试着存"); CHECK(M(f)->minutes.busy);
    g_n_said = 0; memset(f->fault, 0, sizeof f->fault); bus(f, PN_BUS_FS, 0); fake_run(f, 1000);
    tape_ok(f, id, n); CHECK_INT(lib_find(f, id)->state, PNE_REC_STATE_SAVED);
    CHECK_INT(g_n_said, 1); CHECK_HAS(M(f)->minutes.busy_text, "整理");
    fake_run(f, 70000); clean(f); CHECK_INT(f->sv.n_card, 0);
    fake_free(f);
}

/* 收尾拖久了，reclib 当它断过电，先按少一截的收掉并告诉了手机。等真的存好，要让它再说一次，不然手机一直以为只有 3 秒 */
PN_TEST(lib_closed_it_first)
{
    fake_t *f = rig(); char id[PN_S_ID]; PN_COPY(id, start(f)); fake_run(f, 70000);
    fake_fs_fail(f, SD, FK_WRITE, 0, 100000, PN_E_IO, false); fake_run(f, 5000);
    const int n = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 40000);
    pn_m_rec_t *r = &f->sv.rec[0]; CHECK_INT(r->state, PNE_REC_STATE_RECORDING);
    r->state = PNE_REC_STATE_SAVED; r->recovered = true; r->end = PNE_REC_END_POWER_LOSS;
    g_n_said = 0; memset(f->fault, 0, sizeof f->fault); bus(f, PN_BUS_FS, 0); fake_run(f, 1000);
    tape_ok(f, id, n); CHECK_INT(g_n_said, 2); CHECK_INT(g_said[0].state, PNE_REC_STATE_RECORDING); CHECK_INT(g_said[1].state, PNE_REC_STATE_SAVED); CHECK_INT(g_said[1].dur_ms, n * DT); CHECK_INT(g_said[1].segs, 2);
    CHECK_INT(r->state, PNE_REC_STATE_SAVED); CHECK(!r->recovered); CHECK_INT(r->end, PNE_REC_END_USER);
    /* 手机已经往后处理了，又补了一条备注：声音没变，不用从头再来 */
    r->state = PNE_REC_STATE_READY; g_n_said = 0; CHECK_INT(pn_rec_note(f->c, 1000, 0, "晚到的"), PN_OK); fake_run(f, 1000); CHECK_INT(g_n_said, 1); CHECK_INT(g_said[0].state, PNE_REC_STATE_SAVED);
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* 停下后两分钟都没好：放弃内存里的，说清楚；盘上有的等它好了再救 */
PN_TEST(broken_for_good)
{
    fake_t *f = rig(); char id[PN_S_ID]; PN_COPY(id, start(f)); fake_run(f, 30000);
    fake_fs_fail(f, SD, FK_OPEN, 0, 1000000, PN_E_IO, false); fake_run(f, 8000);
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 130000);
    REQUIRE(card(f)); CHECK_STR(card(f)->title, "刚才的录音没存全"); CHECK_STR(card(f)->ref, id); CHECK_HAS(card(f)->body, "保住了 2"); CHECK_INT(f->sv.n_card, 1);
    CHECK_INT(fake_trace_n(f, PN_T_REC_STOP), 1); CHECK_INT(trace_bad(f, PN_T_REC_STOP), 1);
    CHECK(!rec_of(f->c)->takes); CHECK_INT(lib_find(f, id)->end, PNE_REC_END_ERROR); CHECK(lib_find(f, id)->dur_ms > 27000 && lib_find(f, id)->dur_ms <= 30000); CHECK_INT(lib_find(f, id)->segs, 0);       /* 没写进去的不能算 */
    const int tries = f->sv.n_sd_fault; bus(f, PN_BUS_FS, 0); fake_run(f, 10000); CHECK_INT(f->sv.n_sd_fault, tries);           /* 刚放下，不急着再试 */
    memset(f->fault, 0, sizeof f->fault); fake_run(f, 120000);                 /* 盘悄悄好了，没人说：过一两分钟自己再试 */
    tape_t *t = tape_ok(f, id, -1); CHECK(t->n > 450 && t->n <= 500); same(t, 0, t->n, 0); CHECK(t->meta.recovered); CHECK_INT(t->meta.end, PNE_REC_END_ERROR);
    CHECK_INT(lib_find(f, id)->dur_ms, t->n * DT); CHECK(lib_find(f, id)->recovered); CHECK_INT(f->sv.n_card, 1);       /* 同一张卡，不说两遍 */
    clean(f);
    /* 从头就没写进去过 */
    fake_fs_fail(f, SD, FK_WRITE, 0, 1000000, PN_E_IO, false); PN_COPY(id, start(f)); fake_run(f, 20000); CHECK(lib_find(f, id));
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 130000); CHECK_INT(lib_find(f, id)->state, PNE_REC_STATE_DELETED); CHECK_HAS(card(f)->body, "录音盘写不进去。"); CHECK_STR(card(f)->ref, id);
    memset(f->fault, 0, sizeof f->fault); fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* 录着录着盘被拔了、给电脑拿去用了 */
PN_TEST(disk_gone)
{
    fake_t *f = rig(); const char *id = start(f); fake_run(f, 10000);
    f->sv.fs.st = PNE_FS_STATE_FAULT; bus(f, PN_BUS_FS, 0); fake_run(f, 20000); CHECK(pn_rec_on(f->c));
    f->sv.fs.st = PNE_FS_STATE_OK; bus(f, PN_BUS_FS, 0); fake_run(f, 2000);
    f->sv.fs.st = PNE_FS_STATE_NONE; bus(f, PN_BUS_CAP, PN_CAP_SD); fake_run(f, 20000); CHECK(pn_rec_on(f->c));
    f->sv.fs.st = PNE_FS_STATE_OK; bus(f, PN_BUS_CAP, PN_CAP_SD); fake_run(f, 2000);
    const int n = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000); tape_ok(f, id, n);
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* 正在录的这一段，前面写好的不见了或者坏了：后面的照录，收尾以后把还能要的救回来 */
PN_TEST(part_damaged)
{
    for (int how = 0; how < 3; how++) {
        fake_t *f = rig(); char id[PN_S_ID], dir[PN_S_URL], part[PN_S_URL]; size_t n; PN_COPY(id, start(f)); pn_rec_dir(dir, id); rec_seg_path(part, dir, 1, "part");
        fake_run(f, 30000);
        uint8_t *d = (uint8_t *)fake_fs_get(f, SD, part, &n); REQUIRE(d);
        if (how == 0) sd_rm(f, part); else if (how == 1) memset(d + n / 2, 0, 400); else { uint8_t *x = malloc(n); memcpy(x, d, n); fake_fs_put(f, SD, part, x, n / 3); free(x); }
        fake_run(f, 100000); CHECK(pn_rec_on(f->c));
        const int total = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 3000);
        tape_t *t; char p2[PN_S_URL]; rec_seg_path(p2, dir, 1, "part"); CHECK(!fake_fs_has(f, SD, p2));
        const pn_m_rec_t *r = lib_find(f, id); CHECK_INT(r->state, PNE_REC_STATE_SAVED); CHECK(r->recovered);
        /* 缺的是中间一块，位置不能挪：后面的声音还在原来的时刻上 */
        t = tape_read_(f, id, true);
        CHECK_INT(t->seg[t->n_seg - 1].t0_ms + t->seg[t->n_seg - 1].dur_ms, total * DT); CHECK_INT(t->meta.dur_ms, total * DT);
        const int tail = (int)(t->seg[t->n_seg - 1].dur_ms / DT); same(t, t->n - tail, tail, (uint32_t)(total - tail));
        if (how) { CHECK_INT(t->seg[0].n, 1); CHECK_INT(t->seg[0].t0_ms, 0); same(t, 0, (int)(t->seg[0].dur_ms / DT), 0); CHECK(t->seg[0].dur_ms >= (how == 1 ? 10000u : 7000u)); }
        REQUIRE(card(f)); CHECK_STR(card(f)->title, "刚才的录音没存全");
        fake_run(f, 70000); clean(f);
        fake_free(f);
    }
}

/* ==================== 盘满 ==================== */

PN_TEST(storage_full)
{
    fake_t *f = rig(); f->cap[SD] = 10u << 20;
    const char *id = start(f); fake_run(f, 15000);
    CHECK_HAS(M(f)->rec.warn, "还能录 "); CHECK_HAS(M(f)->rec.warn, " 分钟");
    for (int i = 0; i < 60 && pn_rec_on(f->c); i++) fake_run(f, 30000);
    CHECK(!pn_rec_on(f->c)); CHECK(!mic_on_(f)); CHECK_INT(M(f)->nav.page, PN_PG_MINUTES); CHECK_STR(M(f)->minutes.busy_text, "录音盘满了，已经自动存好");
    const int n = mic_n(f); fake_run(f, 1000);
    tape_t *t = tape_ok(f, id, n); CHECK_INT(t->meta.end, PNE_REC_END_STORAGE_FULL); CHECK(t->n_seg > 5);
    CHECK_INT(f->sv.n_card, 0);                        /* 人正看着录音页，页上已经说了 */
    fake_run(f, 70000); clean(f);
    /* 人在别的页：出张卡 */
    f->cap[SD] += 3u << 20; id = start(f); fake_run(f, 4000); pn_home(f->c, PN_SHEET_MID);
    for (int i = 0; i < 60 && pn_rec_on(f->c); i++) fake_run(f, 30000);
    CHECK(!pn_rec_on(f->c)); CHECK_INT(M(f)->nav.page, PN_PG_HOME); REQUIRE(card(f)); CHECK_STR(card(f)->title, "录音自己停了"); CHECK_STR(card(f)->body, "录音盘满了，已经自动存好"); CHECK_STR(card(f)->ref, id); CHECK_INT(card(f)->kind, PNE_CARD_KIND_INFO);
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* 量出来的空间不准，写的时候才说满了：马上停，已经写进去的还在 */
PN_TEST(no_space_on_write)
{
    fake_t *f = rig(); const char *id = start(f); fake_run(f, 10000);
    fake_fs_fail(f, SD, FK_WRITE, 0, 3, PN_E_NOSPACE, false); fake_run(f, 3000);
    CHECK(!pn_rec_on(f->c)); CHECK_STR(M(f)->minutes.busy_text, "录音盘满了，已经自动存好");
    const int n = mic_n(f); fake_run(f, 3000);
    CHECK_INT(tape_ok(f, id, n)->meta.end, PNE_REC_END_STORAGE_FULL);
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* ==================== 各种收尾 ==================== */

PN_TEST(hot_and_low)
{
    fake_t *f = rig(); const char *id = start(f); fake_run(f, 10000);
    fake_ev(f, (pn_ev_t){ .type = PN_EV_THERMAL, .u.n = 0 }); CHECK(pn_rec_on(f->c));
    fake_ev(f, (pn_ev_t){ .type = PN_EV_THERMAL, .u.n = 1 }); CHECK(!pn_rec_on(f->c)); CHECK(!mic_on_(f));
    CHECK_STR(M(f)->minutes.busy_text, "有点热，先歇一会儿，录的都存好了");
    int n = mic_n(f); fake_run(f, 1000); CHECK_INT(tape_ok(f, id, n)->meta.end, PNE_REC_END_THERMAL);
    fake_run(f, 10000); id = start(f); fake_run(f, 10000);
    f->sv.batt = 4; bus(f, PN_BUS_BATT, 4); CHECK(pn_rec_on(f->c));
    f->sv.batt = 3; f->sv.ext_power = true; bus(f, PN_BUS_BATT, 3); CHECK(pn_rec_on(f->c));                   /* 插着电 */
    f->sv.batt = -1; bus(f, PN_BUS_BATT, -1); CHECK(pn_rec_on(f->c));
    f->sv.batt = 3; f->sv.ext_power = false; bus(f, PN_BUS_BATT, 3); CHECK(!pn_rec_on(f->c));
    n = mic_n(f); fake_run(f, 1000); CHECK_INT(tape_ok(f, id, n)->meta.end, PNE_REC_END_LOW_BATT); f->sv.batt = 80; CHECK_INT(f->sv.n_card, 0);        /* 太热和没电 power 会整屏说，不再出卡 */
    /* 刚开就热了 */
    start(f); fake_run(f, 1000); fake_ev(f, (pn_ev_t){ .type = PN_EV_THERMAL, .u.n = 1 }); CHECK(!pn_rec_on(f->c)); CHECK_INT(M(f)->nav.page, PN_PG_MEET); CHECK_STR(M(f)->meet.why, "有点热，先歇一会儿再录");
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

PN_TEST(power_off)
{
    static const struct { pn_off_why_t why; uint8_t end; } HOW[] = { { PN_OFF_USER, PNE_REC_END_POWER_OFF }, { PN_OFF_LOWBATT, PNE_REC_END_LOW_BATT }, { PN_OFF_THERMAL, PNE_REC_END_THERMAL }, { PN_OFF_FACTORY, PNE_REC_END_POWER_OFF } };
    for (size_t i = 0; i < PN_ARRAY_LEN(HOW); i++) {
        fake_t *f = rig(); const char *id = start(f); fake_run(f, 70000); const int page = M(f)->nav.page, fx = f->sv.fx[PN_HAP_DONE] + f->sv.fx[PN_HAP_END];
        f->lane[PN_LANE_SD].hold = true; const int n = mic_n(f);
        bus(f, PN_BUS_POWER_OFF, (int)HOW[i].why);
        CHECK(!mic_on_(f)); CHECK(!pn_rec_on(f->c)); CHECK_INT(f->sv.n_settling, 1); CHECK_INT(M(f)->nav.page, page); CHECK_INT(f->sv.fx[PN_HAP_DONE] + f->sv.fx[PN_HAP_END], fx);          /* 画面归 power */
        fake_run(f, 2000); CHECK_INT(f->sv.n_settling, 1); CHECK(!pn_rec_idle(f->c));
        bus(f, PN_BUS_POWER_OFF, (int)HOW[i].why); CHECK_INT(f->sv.n_settling, 1);                             /* power 可能重发 */
        f->lane[PN_LANE_SD].hold = false; fake_settle(f); CHECK_INT(f->sv.n_settling, 0); CHECK(pn_rec_idle(f->c));
        CHECK_INT(tape_ok(f, id, n)->meta.end, HOW[i].end);
        CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_E_STATE); fake_key(f, PN_KEY_LEFT, true); CHECK(!mic_on_(f)); fake_key(f, PN_KEY_LEFT, false);          /* 要关机了，不开新的 */
        CHECK_INT(fake_trace_n(f, PN_T_REC_STOP), 1);
        /* 重新开机：什么都不用救 */
        fake_reboot(f); fake_run(f, 4000); CHECK_INT(f->sv.n_card, 0); CHECK_INT(lib_find(f, id)->state, PNE_REC_STATE_SAVED); CHECK(!lib_find(f, id)->recovered); tape_ok(f, id, n); clean(f);
        fake_free(f);
    }
}

/* 停了还能撤销的时候关机：这一场就此定下来 */
PN_TEST(power_off_in_undo)
{
    fake_t *f = rig(); const char *id = start(f); fake_run(f, 10000); const int n = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000);
    CHECK_INT(fake_trace_n(f, PN_T_REC_STOP), 0);
    bus(f, PN_BUS_POWER_OFF, PN_OFF_USER); CHECK_INT(f->sv.n_settling, 0); CHECK_INT(fake_trace_n(f, PN_T_REC_STOP), 1);
    fake_in(f, PN_IN_REC_RESUME, 0, 0, NULL); CHECK(!pn_rec_on(f->c)); tape_ok(f, id, n);
    fake_free(f);
    /* 没录东西时关机，不耽误 */
    f = rig(); bus(f, PN_BUS_POWER_OFF, PN_OFF_USER); CHECK_INT(f->sv.n_settling, 0); CHECK(pn_rec_idle(f->c)); fake_free(f);
}

PN_TEST(unbind)
{
    fake_t *f = rig(); const char *id = start(f); fake_run(f, 10000); const int n = mic_n(f);
    CHECK_INT(pn_rec_stop(f->c, PNE_REC_END_UNBIND), PN_OK); CHECK(!mic_on_(f)); fake_settle(f); CHECK_INT(M(f)->nav.page, PN_PG_MEET); CHECK(pn_rec_idle(f->c)); CHECK_INT(f->sv.fx[PN_HAP_DONE] + f->sv.fx[PN_HAP_END], 0);
    CHECK_INT(tape_ok(f, id, n)->meta.end, PNE_REC_END_UNBIND);
    fake_free(f);
}

/* 清空：马上停手，内存里不留声音、标题、字幕，也不再写盘 */
PN_TEST(wipe)
{
    for (int how = 0; how < 4; how++) {
        fake_t *f = rig(); rec_t *s = rec_of(f->c);
        CHECK_INT(pn_rec_start(f->c, "绝密会议", NULL, PNE_VIA_KEY), PN_OK); fake_run(f, 10000); pn_rec_note(f->c, 1000, 0, "绝密备注");
        if (how == 1) { f->lane[PN_LANE_SD].hold = true; fake_run(f, 5000); }  /* 有一件写盘的活卡着 */
        if (how == 2) { pn_rec_stop(f->c, PNE_REC_END_USER); fake_settle(f); } /* 刚停 */
        if (how == 3) { pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 20000); fake_key(f, PN_KEY_LEFT, true); }            /* 攒着声音 */
        f->sv.wiping = true; bus(f, PN_BUS_WIPE, 0);
        CHECK(!mic_on_(f)); CHECK(!pn_rec_on(f->c)); CHECK(!s->takes); CHECK(!s->cur); CHECK(!s->last); CHECK_INT(f->sv.n_no_sleep, 0); CHECK_INT(f->sv.led[PN_LED_REC], PN_LED_OFF);
        int ops = 0; for (int i = 0; i < FK_OPS; i++) ops += f->fs_ops[i];
        f->lane[PN_LANE_SD].hold = false; fake_settle(f);
        int now = 0; for (int i = 0; i < FK_OPS; i++) now += f->fs_ops[i];
        if (how != 1) CHECK_INT(now, ops);
        fake_run(f, 10000); int later = 0; for (int i = 0; i < FK_OPS; i++) later += f->fs_ops[i];
        CHECK_INT(later, now); CHECK(pn_rec_idle(f->c)); CHECK_INT(f->sv.n_settling, 0); CHECK_INT(f->open_files, 0);
        bool zero = true; for (int i = 0; i < REC_RING_BYTES; i++) zero = zero && !s->ring_mem[i];
        CHECK(zero); CHECK_STR(s->cap.text, ""); CHECK_STR(s->min.id, ""); for (size_t i = 0; i < sizeof s->u; i++) zero = zero && !((uint8_t *)&s->u)[i]; CHECK(zero);
        CHECK(!s->t_pump.on && !s->t_undo.on && !s->t_late.on && !s->t_ui.on && !s->t_level.on && !s->t_retry.on && !s->t_arm.on && !s->fix.t.on);
        CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_E_STATE);
        fake_free(f);
    }
}

/* ==================== 录很久、反复录 ==================== */

/* 满 4 小时自动接第二份，中间不断 */
PN_TEST(four_hours)
{
    fake_t *f = rig(); char a[PN_S_ID], b[PN_S_ID]; f->cap[SD] = 4ull << 30; f->sv.set.caption = false;
    CHECK_INT(pn_rec_start(f->c, "周会", NULL, PNE_VIA_KEY), PN_OK); PN_COPY(a, pn_rec_id(f->c)); fake_settle(f); f->sv.screen = PN_SCR_OFF; bus(f, PN_BUS_SCREEN, PN_SCR_OFF);
    for (int i = 0; i < 241; i++) { fake_run(f, 60000); fake_push_clear(f); }
    CHECK(pn_rec_on(f->c)); PN_COPY(b, pn_rec_id(f->c)); CHECK(strcmp(a, b)); CHECK(pn_rec_ms(f->c) < 70000);
    tape_t *t = tape_ok(f, a, REC_LIMIT_PKTS); CHECK_INT(t->n_seg, 240); CHECK_INT(t->meta.end, PNE_REC_END_LIMIT); CHECK_INT(t->meta.dur_ms, 4 * 3600000);
    CHECK_INT(lib_find(f, a)->state, PNE_REC_STATE_SAVED); CHECK_INT(lib_find(f, b)->state, PNE_REC_STATE_RECORDING); CHECK_STR(lib_find(f, b)->title, "周会 (2)"); CHECK_INT(lib_find(f, b)->start, lib_find(f, a)->start + 4 * 3600);
    CHECK_INT(f->sv.led[PN_LED_REC], PN_LED_BREATH); CHECK_INT(f->sv.n_no_sleep, 1);
    const int n = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000);
    t = tape_read(f, b); CHECK_INT(t->n, n - REC_LIMIT_PKTS); same(t, 0, t->n, REC_LIMIT_PKTS);                /* 接得严丝合缝 */
    CHECK_INT(fake_trace_n(f, PN_T_REC_START), 2); CHECK_INT(fake_trace_n(f, PN_T_REC_ENC), 1);
    fake_run(f, 70000); CHECK_INT(fake_trace_n(f, PN_T_REC_STOP), 2); clean(f);
    fake_free(f);
}

PN_TEST(hundred_times)
{
    fake_t *f = rig(); int kept = 0;
    for (int i = 0; i < 100; i++) {
        CHECK_INT(pn_rec_start(f->c, NULL, NULL, i % 2 ? PNE_VIA_KEY : PNE_VIA_TOUCH), PN_OK);
        fake_run(f, i % 7 * 900 + 100); kept += mic_n(f) >= REC_MIN_PKTS;
        if (i % 3 == 0) pn_rec_mark(f->c);
        pn_rec_stop(f->c, PNE_REC_END_USER);
        if (i % 5 == 0) { fake_in(f, PN_IN_REC_RESUME, 0, 0, NULL); if (pn_rec_on(f->c)) { fake_run(f, 500); pn_rec_stop(f->c, PNE_REC_END_USER); } }
        if (i % 4 == 0) fake_run(f, 7000);
        f->sv.n_trace = 0; fake_push_clear(f); if (f->sv.n_rec > 12) f->sv.n_rec = 0;
    }
    fake_run(f, 70000); clean(f); CHECK(!rec_of(f->c)->takes);
    CHECK_INT(fake_fs_count(f, SD, "rec/202611"), kept); CHECK(kept > 30);      /* 太短的都没留下 */
    CHECK_INT(f->n_err, 0); CHECK_INT(f->sv.n_sd_fault, 0);
    fake_free(f);
}

/* ==================== 收音 ==================== */

/* 采集那头丢了几帧、给了坏包：数得出来，别的照录 */
PN_TEST(dropped_frames)
{
    fake_t *f = rig(); uint8_t p[2000] = { 0x58 }; f->mic_auto = false; const char *id = start(f);
    pn_opus_sink_t fn = f->mic[PN_MIC_REC].fn; void *u = f->mic[PN_MIC_REC].u; int sent = 0;
    for (int i = 0; i < 200; i++) {
        fake_run(f, 60);
        if (i >= 50 && i < 57) continue;               /* 丢 7 帧 */
        f->cur_lane = 90; size_t n = fake_pkt((uint32_t)sent, PN_MIC_REC, p); fn(u, p, i == 100 ? 0 : i == 120 ? 1400 : (uint16_t)n, (uint32_t)i * 60); f->cur_lane = -1;        /* 空包；比一帧 Opus 能有的还大 */
        if (i != 100 && i != 120) sent++;
    }
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 7000);
    tape_ok(f, id, sent); int i = trace_last(f, PN_T_AUDIO_DROP); CHECK_INT(f->sv.trace[i].a, 9); CHECK_INT(f->sv.trace[i].b, sent * DT / 1000);
    clean(f);
    fake_free(f);
}

PN_MAIN()
