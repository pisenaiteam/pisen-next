/* 索引和录音盘对账：开机补齐、坏了补回来、没对过时、写满、线程忙、清空、随机折腾 */
#include "lib_t.h"

#define A1 "r261126-1305-00a1"
#define A2 "r261125-0900-00a2"
#define A3 "r261124-0900-00a3"
#define A4 "r261123-0900-00a4"
#define DIR(id) "rec/202611/" id

static char g_q[512];
#define Q(...) (PN_FMT(g_q, __VA_ARGS__), g_q)
static const lib_rec_t *ent(fake_t *f, const char *id) { return lib_get(f->c, id); }
static bool sd(fake_t *f, const char *path) { return fake_fs_has(f, PN_VOL_SD, path); }
static void ack_all(fake_t *f, const char *id, int n) { for (int i = 1; i <= n; i++) RPC_OK(f, "rec_ack", Q("{\"id\":\"%s\",\"seg\":%d,\"crc32\":%u}", id, i, (unsigned)t_seg_crc(f, id, i))); }
static const cJSON *evt(fake_t *f, int nth) { const cJSON *p = fake_push(f, "rec_evt", nth); return p ? t_at(p, "rec") : NULL; }

typedef struct { int n; char name[64][PN_S_URL]; } ls_t;
static int ls_cb(void *u, const char *name, const pn_stat_t *st) { ls_t *v = u; (void)st; if (v->n < 64) PN_COPY(v->name[v->n++], name); return 0; }
static void ls(fake_t *f, const char *dir, ls_t *v)
{
    bool m = f->mounted[PN_VOL_SD]; v->n = 0;
    f->mounted[PN_VOL_SD] = true; f->cur_lane = PN_LANE_SD; f->port.fs->list(f, PN_VOL_SD, dir, ls_cb, v); f->cur_lane = -1; f->mounted[PN_VOL_SD] = m;
}
/* 这场的目录在哪：1 = rec/，2 = 最近删除，3 = 两边都有 */
static int where(fake_t *f, const char *id)
{
    char d[PN_S_URL]; ls_t v; int r = pn_rec_dir(d, id) && sd(f, d); ls(f, "trash", &v);
    for (int i = 0; i < v.n; i++) { const char *m = strchr(v.name[i], '_'); if (m && !strcmp(m + 1, id)) r |= 2; }
    return r;
}

/* ==================== 开机补齐 ==================== */

/* 片内什么都没有（换过主板、索引坏了）：盘上有什么就认出什么 */
PN_TEST(rebuild_from_disk)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON);
    t_rec(f, &(t_rec_t){ .id = A1, .segs = 2, .title = "产品评审", .marks = 3 }, NULL);
    t_rec(f, &(t_rec_t){ .id = A2, .segs = 3, .no_meta = true, .start = T0 - 90000 }, NULL);                                                      /* 两份元数据都没了 */
    t_rec(f, &(t_rec_t){ .id = A3, .segs = 1, .title = "删过的" }, "trash/1795600000_" A3);
    t_rec(f, &(t_rec_t){ .id = A4, .segs = 1, .title = "坏掉的" }, NULL); fake_fs_put(f, PN_VOL_SD, DIR(A4) "/meta.a.json", "PN1 1 00000000 3\nabc", 20); fake_fs_put(f, PN_VOL_SD, DIR(A4) "/meta.b.json", "", 0);
    t_safe_put(f, DIR(A1) "/sum.json", "{\"id\":\"" A1 "\",\"rev\":7,\"pages\":2,\"n_utt\":15,\"lines\":[\"定了三件事\"],\"todos\":[{\"idx\":0,\"title\":\"发报价\"}],\"who\":[\"张三\"]}", 1);
    fake_fs_put(f, PN_VOL_SD, "rec/202611/readme.txt", "x", 1); fake_fs_put(f, PN_VOL_SD, "rec/abc/x", "x", 1); fake_fs_put(f, PN_VOL_SD, "trash/junk/x", "x", 1); fake_fs_put(f, PN_VOL_SD, "trash/12345678901234_" A1 "/x", "x", 1);        /* 不是我们的，不碰也不出错 */
    fake_cap(f, PN_CAP_SD, true); fake_run(f, 4000);
    const pn_m_rec_t *r = pn_lib_find(f->c, A1); REQUIRE(r); CHECK_STR(r->title, "产品评审"); CHECK_INT(r->segs, 2); CHECK_INT(r->marks, 3); CHECK_INT(r->dur_ms, 12000); CHECK_STR(r->line, "定了三件事"); CHECK_INT(ent(f, A1)->n_utt, 15); CHECK_INT(ent(f, A1)->pages, 2); CHECK_INT(ent(f, A1)->mrev, 7);
    const pn_sum_t *s = pn_lib_sum(f->c, A1); REQUIRE(s); CHECK_STR(s->todos[0].title, "发报价"); CHECK_STR(lib_sum_e(lib(f->c), A1)->who[0], "张三");
    r = pn_lib_find(f->c, A2); REQUIRE(r); CHECK_INT(r->segs, 3); CHECK_INT(r->dur_ms, 18000); CHECK(r->recovered); CHECK_INT(r->end, PNE_REC_END_POWER_LOSS); CHECK(sd(f, DIR(A2) "/meta.a.json"));       /* 拼出来的写回盘上，下次不用再拼 */
    pn_tm_t t; pn_tm(r->start * 1000, 480, &t); CHECK_INT(t.day, 25); CHECK_INT(t.hour, 9); CHECK_INT(t.min, 0); CHECK_INT(pn_lib_find(f->c, A4)->segs, 1); CHECK(pn_lib_find(f->c, A4)->recovered);
    CHECK(!pn_lib_find(f->c, A3)); REQUIRE(ent(f, A3)); CHECK_INT(ent(f, A3)->del, 1795600000); CHECK_INT(ent(f, A3)->exp, 1795600000 + 7 * 86400); CHECK_STR(ent(f, A3)->r.title, "删过的");
    CHECK_INT(lib(f->c)->n, 3); CHECK_INT(lib(f->c)->n_tr, 1); CHECK_INT(fake_push_n(f, "rec_evt"), 0); CHECK(sd(f, "rec/202611/readme.txt")); CHECK(sd(f, "trash/junk/x"));
    /* 存进片内了：盘拿掉重启也在 */
    fake_run(f, 3000); fake_reboot(f); CHECK_STR(pn_lib_find(f->c, A1)->title, "产品评审"); REQUIRE(pn_lib_sum(f->c, A1)); CHECK_STR(pn_lib_sum(f->c, A1)->lines[0], "定了三件事");
    fake_free(f);
}

/* 片内一片坏了：那一片里的记录从盘上补回来，其余不受影响 */
PN_TEST(broken_index_heals)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1, .title = "原来的名字" }); fake_run(f, 5000); RPC_OK(f, "rec_rename", "{\"id\":\"" A1 "\",\"title\":\"改过的名字\"}"); ack_all(f, A1, 1);
    pn_m_rec_t m = { .kind = PNE_REC_KIND_MEMO }; CHECK_INT(pn_lib_add(f->c, &m, "只在片内的闪记"), PN_OK); fake_run(f, 40000);                  /* 元数据也补到盘上了 */
    fake_fs_put(f, PN_VOL_DATA, "lib/i00.json", "坏", 3); fake_reboot(f); fake_run(f, 3000);
    const pn_m_rec_t *r = pn_lib_find(f->c, A1); REQUIRE(r); CHECK_STR(r->title, "改过的名字"); CHECK_INT(r->acked, 1); CHECK_INT(r->audio, PNE_AUDIO_WHERE_BOTH); CHECK(f->n_err > 0);
    CHECK(!pn_lib_find(f->c, m.id));                           /* 闪记只存在片内，坏了就没了；手机那边有 */
    /* JSON 里混进怪东西：不崩，能认的认 */
    t_safe_put(f, "x", "{\"v\":[5,{},{\"id\":\"../a\",\"at\":1},{\"id\":\"" A1 "\",\"at\":99},{\"at\":-1},null]}", 9); size_t n; const uint8_t *d = fake_fs_get(f, PN_VOL_SD, "x", &n); uint8_t *k = malloc(n); memcpy(k, d, n); fake_fs_put(f, PN_VOL_DATA, "lib/i00.json", k, n); free(k); fake_reboot(f); fake_run(f, 3000); CHECK_STR(pn_lib_find(f->c, A1)->title, "改过的名字"); CHECK_INT(lib(f->c)->n, 1);
    fake_free(f);
}

/* 连电脑时在电脑上删了、挪了 */
PN_TEST(dirs_changed_outside)
{
    fake_t *f = t_boot(); const char *const ID[] = { A1, A2, A3, A4 }; char tr[PN_S_URL];
    for (int i = 0; i < 4; i++) t_add(f, &(t_rec_t){ .id = ID[i], .segs = 1, .start = T0 - i * 86400 }); RPC_OK(f, "minutes_put", "{\"id\":\"" A1 "\",\"rev\":1,\"title\":\"\",\"lines\":[\"留着的三句话\"],\"todos\":[],\"pages\":0}"); ack_all(f, A2, 1); RPC_OK(f, "rec_remove", "{\"id\":\"" A3 "\"}"); RPC_OK(f, "rec_remove", "{\"id\":\"" A4 "\"}"); fake_run(f, 40000); PN_FMT(tr, "trash/%lld_" A4, (long long)ent(f, A4)->del);
    f->cur_lane = PN_LANE_SD; f->mounted[PN_VOL_SD] = true; f->port.fs->rmtree(f, PN_VOL_SD, DIR(A1)); f->port.fs->rmtree(f, PN_VOL_SD, DIR(A2)); CHECK_INT(f->port.fs->rename_(f, PN_VOL_SD, tr, DIR(A4)), PN_OK); PN_FMT(tr, "trash/%lld_" A3, (long long)ent(f, A3)->del); f->port.fs->rmtree(f, PN_VOL_SD, tr); f->cur_lane = -1; f->mounted[PN_VOL_SD] = false;
    lib_disk_up(f->c); fake_run(f, 5000);
    CHECK_INT(pn_lib_find(f->c, A1)->audio, PNE_AUDIO_WHERE_NONE); CHECK_STR(pn_lib_sum(f->c, A1)->lines[0], "留着的三句话"); CHECK_INT(pn_lib_find(f->c, A2)->audio, PNE_AUDIO_WHERE_PHONE); CHECK(!ent(f, A3));
    REQUIRE(ent(f, A4)); CHECK(ent(f, A4)->del != 0); CHECK_INT(where(f, A4), 2);                                  /* 索引说删了、目录却在原处：删赢，再挪一次 */
    /* 反过来：索引说没删，目录在最近删除里 */
    pn_m_rec_t r = t_rec(f, &(t_rec_t){ .id = A1, .segs = 1 }, "trash/1795670000_" A1); r.segs = 1; lib_disk_up(f->c); fake_run(f, 3000); CHECK(!pn_lib_find(f->c, A1)); CHECK_INT(ent(f, A1)->del, 1795670000); CHECK_INT(lib_restore(f->c, A1), PN_OK); fake_run(f, 3000); CHECK_INT(where(f, A1), 1);
    fake_free(f);
}

/* 上次停在「录音中」：盘上写着录完了就听盘上的；盘上也没收好、rec 又没来救，一分钟后当断电处理 */
PN_TEST(stuck_in_recording)
{
    fake_t *f = t_boot(); pn_m_rec_t r = t_rec(f, &(t_rec_t){ .id = A1, .segs = 2 }, NULL); r.state = PNE_REC_STATE_RECORDING; r.segs = 1; r.dur_ms = 6000; pn_lib_put(f->c, &r);
    r = t_rec(f, &(t_rec_t){ .id = A2, .segs = 1 }, NULL); r.state = PNE_REC_STATE_RECORDING; pn_lib_put(f->c, &r); cJSON *o = pn_m_rec_enc(&r); char *t = cJSON_PrintUnformatted(o); t_safe_put(f, DIR(A2) "/meta.a.json", t, 1); cJSON_free(t); cJSON_Delete(o);
    fake_run(f, 2000); CHECK_INT(pn_lib_find(f->c, A1)->state, PNE_REC_STATE_RECORDING); fake_push_clear(f); fake_power_cut(f, FAKE_CUT_SYNCED); fake_run(f, 3000);
    CHECK_INT(pn_lib_find(f->c, A1)->state, PNE_REC_STATE_SAVED); CHECK_INT(pn_lib_find(f->c, A1)->segs, 2); CHECK_INT(pn_lib_find(f->c, A1)->dur_ms, 12000); REQUIRE(evt(f, 0)); CHECK_STR(pn_js(evt(f, 0), "id", ""), A1); CHECK_INT(pn_lib_find(f->c, A2)->state, PNE_REC_STATE_RECORDING);
    fake_run(f, 60000); CHECK_INT(pn_lib_find(f->c, A2)->state, PNE_REC_STATE_SAVED); CHECK_INT(pn_lib_find(f->c, A2)->end, PNE_REC_END_POWER_LOSS); CHECK(pn_lib_find(f->c, A2)->recovered); CHECK_STR(pn_js(evt(f, -1), "id", ""), A2);
    /* 真正在录的不许碰 */
    r.state = PNE_REC_STATE_RECORDING; PN_COPY(r.id, A3); f->sv.rec_on = true; PN_COPY(f->sv.rec_id, A3); pn_lib_put(f->c, &r); lib_disk_up(f->c); fake_run(f, 120000); CHECK_INT(pn_lib_find(f->c, A3)->state, PNE_REC_STATE_RECORDING); CHECK_INT(pn_lib_find(f->c, A3)->audio, PNE_AUDIO_WHERE_CLIP);
    f->sv.rec_on = false;
    /* 停了，可盘一直写不进去：rec 还在想办法，别抢着说它断过电、存好了 */
    f->sv.rec_tail = true; pn_bus(f->c, PN_BUS_REC, 0, A3); fake_push_clear(f); fake_run(f, 2000); lib_disk_up(f->c); fake_run(f, 120000); CHECK_INT(pn_lib_find(f->c, A3)->state, PNE_REC_STATE_RECORDING); CHECK_INT(fake_push_n(f, "rec_evt"), 0);
    /* rec 认输了（或者这场是以前留下的）：一分钟后当断电收掉 */
    f->sv.rec_tail = false; lib_disk_up(f->c); fake_run(f, 70000); CHECK_INT(pn_lib_find(f->c, A3)->state, PNE_REC_STATE_SAVED); CHECK_STR(pn_js(evt(f, -1), "id", ""), A3);
    fake_free(f);
}

/* 扫盘读到一半出错：过一分钟再来，别把没读到的当成没有；录着音时让路，通知不能一直压着 */
PN_TEST(scan_errors_and_yield)
{
    fake_t *f = t_boot();
    for (int i = 0; i < 12; i++) t_rec(f, &(t_rec_t){ .id = Q("r2611%02d-1000-0b%02d", 10 + i, i), .segs = 1, .pk = 2, .start = T0 - i * 86400 }, NULL);
    fake_fs_fail(f, PN_VOL_SD, FK_LIST, 0, 1, PN_E_IO, false); lib_disk_up(f->c); fake_run(f, 5000); CHECK_INT(lib(f->c)->n, 0); fake_run(f, 62000); CHECK_INT(lib(f->c)->n, 12);
    for (int i = 0; i < 12; i++) t_rec(f, &(t_rec_t){ .id = Q("r2610%02d-1000-0b%02d", 10 + i, i), .segs = 1, .pk = 2, .start = T0 - (30 + i) * 86400 }, NULL);
    f->sv.xfer_busy = true; lib_disk_up(f->c); fake_run(f, 30000); CHECK_INT(lib(f->c)->n, 12);                                                              /* 传文件时让路 */
    fake_in(f, PN_IN_GO, PN_PG_RECORDS, 0, NULL); int rev = fake_m(f)->records.rev; pn_m_rec_t m = { .kind = PNE_REC_KIND_MEMO }; pn_lib_add(f->c, &m, "x"); fake_settle(f); CHECK(fake_m(f)->records.rev != (uint32_t)rev); CHECK_INT(fake_m(f)->records.total, 13);
    f->sv.xfer_busy = false; fake_run(f, 8000); CHECK_INT(lib(f->c)->n, 25);
    /* 一条的元数据读不了：其余照收 */
    for (int i = 0; i < 3; i++) t_rec(f, &(t_rec_t){ .id = Q("r2609%02d-1000-0c%02d", 10 + i, i), .segs = 1, .pk = 2, .start = T0 - (60 + i) * 86400 }, NULL);
    fake_fs_put(f, PN_VOL_SD, "rec/202609/r260920-1000-0c09/marks.jsonl", "??", 2); lib_disk_up(f->c); fake_run(f, 5000); CHECK_INT(lib(f->c)->n, 28); CHECK(!pn_lib_find(f->c, "r260920-1000-0c09"));
    fake_free(f);
}

/* ==================== 没对过时、时间乱跳 ==================== */

PN_TEST(no_clock_then_set)
{
    fake_t *f = fake_new(NULL); f->epoch_ok = false; f->epoch = 0; fake_boot(f, PN_BOOT_POWER_ON); fake_cap(f, PN_CAP_SD, true); fake_run(f, 3000);
    pn_m_rec_t a = { .kind = PNE_REC_KIND_MEMO }, b = { .kind = PNE_REC_KIND_CALL }; CHECK_INT(pn_lib_add(f->c, &a, "先记的"), PN_OK); CHECK(!strncmp(a.id, "m0-", 3)); CHECK_INT(a.start, 0); CHECK(!a.clock); fake_run(f, 60000); pn_lib_add(f->c, &b, "后来的"); fake_run(f, 60000);
    pn_m_rec_t r = t_rec(f, &(t_rec_t){ .id = "r0-3-00a1", .segs = 1 }, NULL); r.start = 0; r.clock = false; CHECK_INT(pn_lib_put(f->c, &r), PN_OK); fake_run(f, 6000); CHECK(sd(f, "rec/000000/r0-3-00a1/seg_0001.opus"));
    cJSON *l = t_get(f, "rec_list", "{\"limit\":10}"); CHECK_STR(pn_js(t_i(l, "items", 0), "id", ""), "r0-3-00a1"); CHECK_STR(pn_js(t_i(l, "items", 1), "id", ""), b.id); CHECK_STR(pn_js(t_i(l, "items", 2), "id", ""), a.id); cJSON_Delete(l);      /* 不知道几点也排得对先后 */
    /* 没对时的时候删：目录名用 1，不编时间；也不会自己清掉 */
    pn_m_rec_t d = t_rec(f, &(t_rec_t){ .id = "r0-3-00a2", .segs = 1 }, NULL); d.start = 0; pn_lib_put(f->c, &d); fake_run(f, 6000); RPC_OK(f, "rec_remove", "{\"id\":\"r0-3-00a2\"}"); fake_run(f, 2000); CHECK(sd(f, "trash/1_r0-3-00a2")); CHECK_INT(ent(f, "r0-3-00a2")->exp, 0); fake_run(f, 86400000 * 2LL); CHECK(ent(f, "r0-3-00a2") != NULL);
    /* 重启一次再对时：上次开机建的补不出时间，留着「没记下时间」；这次建的补得出 */
    int64_t up = f->now; fake_time(f, 2026, 11, 26, 14, 5); fake_run(f, 2000); const pn_m_rec_t *x = pn_lib_find(f->c, a.id); int64_t now = f->epoch / 1000; CHECK(x->clock); CHECK(now - x->start > up / 1000 - 10 && now - x->start < up / 1000 + 10); CHECK_INT(pn_lib_find(f->c, b.id)->start - x->start, 60); CHECK_INT(ent(f, "r0-3-00a2")->exp / 60, (now + 7 * 86400) / 60);
    l = t_get(f, "rec_list", "{\"limit\":10}"); CHECK_STR(pn_js(t_i(l, "items", 0), "id", ""), "r0-3-00a1"); CHECK_STR(pn_js(t_i(l, "items", 2), "id", ""), a.id); cJSON_Delete(l);
    /* 还原没对时时删的 */
    CHECK_INT(lib_restore(f->c, "r0-3-00a2"), PN_OK); fake_run(f, 2000); CHECK_INT(where(f, "r0-3-00a2"), 1);
    fake_free(f);
    f = fake_new(NULL); f->epoch_ok = false; f->epoch = 0; fake_boot(f, PN_BOOT_POWER_ON); pn_lib_add(f->c, &(pn_m_rec_t){ .kind = PNE_REC_KIND_MEMO, .id = "m0-1-0001" }, "上次开机记的"); fake_run(f, 2000); fake_reboot(f); fake_time(f, 2026, 11, 26, 14, 5); fake_run(f, 1000); CHECK_INT(pn_lib_find(f->c, "m0-1-0001")->start, 0); CHECK(!pn_lib_find(f->c, "m0-1-0001")->clock);
    fake_free(f);
}

PN_TEST(time_jumps)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); t_add(f, &(t_rec_t){ .id = A2, .segs = 1 }); fake_run(f, 5000); RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\"}"); fake_run(f, 2000);
    /* 往回跳一年：不能因此多留一年 */
    fake_time(f, 2025, 11, 26, 14, 5); fake_run(f, 2000); CHECK_INT(ent(f, A1)->exp / 100, (f->epoch / 1000 + 7 * 86400) / 100); CHECK_INT(pn_lib_find(f->c, A2)->start, T0 - 3600);
    /* 往前跳十天：过期的当场清，没删的不动 */
    fake_time(f, 2025, 12, 6, 14, 5); fake_run(f, 4000); CHECK(!ent(f, A1)); CHECK_INT(where(f, A1), 0); CHECK_INT(where(f, A2), 1); CHECK(pn_lib_find(f->c, A2));
    fake_free(f);
}

/* ==================== 索引写满 ==================== */

PN_TEST(index_full)
{
    fake_t *f = t_boot(); f->sv.linked = false; pn_m_rec_t r; char why[PN_S_HEAD], old[PN_S_ID];
    for (int i = 0; i < PN_MAX_RECS; i++) { memset(&r, 0, sizeof r); r.kind = PNE_REC_KIND_MEMO; r.start = T0 - 100000 + i; PN_FMT(r.id, "m%05d", i); CHECK_INT(pn_lib_add(f->c, &r, "x"), PN_OK); if (i % 50 == 0) { fake_run(f, 50); fake_push_clear(f); } } fake_run(f, 10000); fake_push_clear(f);
    CHECK_INT(lib(f->c)->n, PN_MAX_RECS); CHECK(pn_fs_can_rec(f->c, why, sizeof why));
    /* 再来一条：最旧的让位 */
    memset(&r, 0, sizeof r); r.kind = PNE_REC_KIND_MEMO; CHECK_INT(pn_lib_add(f->c, &r, "新的"), PN_OK); CHECK(!pn_lib_find(f->c, "m00000")); CHECK(pn_lib_find(f->c, "m00001")); CHECK_INT(lib(f->c)->n, PN_MAX_RECS);
    /* 最近删除里的先让位，比旧的先走 */
    RPC_OK(f, "rec_remove", "{\"id\":\"m00300\"}"); RPC_OK(f, "rec_remove", "{\"id\":\"m00400\"}"); CHECK_INT(lib(f->c)->n_tr, 2); memset(&r, 0, sizeof r); r.kind = PNE_REC_KIND_MEMO; pn_lib_add(f->c, &r, "又一条"); PN_COPY(old, r.id); CHECK_INT(lib(f->c)->n_tr, 1); CHECK(!ent(f, "m00300")); CHECK(ent(f, "m00400")); CHECK(pn_lib_find(f->c, "m00001")); CHECK(pn_lib_find(f->c, old));
    /* 全是手机还没有的录音：谁也不能丢，说明白录不了 */
    lib_batch(lib(f->c), true); for (int i = 0; i < PN_MAX_RECS; i++) { lib_rec_t *e = &lib(f->c)->e[i]; if (!e->r.id[0]) continue; lib_drop(lib(f->c), e); } lib_batch(lib(f->c), false);
    for (int i = 0; i < PN_MAX_RECS; i++) { memset(&r, 0, sizeof r); r.start = T0 - 100000 + i; r.segs = 1; r.bytes = 1000; r.state = PNE_REC_STATE_SAVED; PN_FMT(r.id, "r261101-0000-%04x", i); CHECK_INT(pn_lib_put(f->c, &r), PN_OK); if (i % 50 == 0) { fake_settle(f); fake_push_clear(f); } }
    CHECK(!pn_fs_can_rec(f->c, why, sizeof why)); CHECK_STR(why, "记录存满了，先删掉一些旧的"); PN_COPY(r.id, "r261102-0000-ffff"); CHECK_INT(pn_lib_put(f->c, &r), PN_E_NOSPACE); CHECK(!pn_lib_find(f->c, r.id)); memset(&r, 0, sizeof r); r.kind = PNE_REC_KIND_MEMO; CHECK_INT(pn_lib_add(f->c, &r, "x"), PN_E_NOSPACE); CHECK_INT(lib(f->c)->n, PN_MAX_RECS);
    fake_free(f);
}

/* 挪目录挪到一半断电，两边都有同一场：FAT 上它们是同一个目录的两个名字。平时当没看见，彻底删的时候要一起删——
 * 只删一个，另一个就指着已经腾出来的地方；而且下次开机会把删掉的录音又认回来 */
PN_TEST(two_names_one_recording)
{
    static const char TW[] = "trash/1795670000_" A1;
    for (int how = 0; how < 5; how++) {
        fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 2, .title = "两个名字" }); t_add(f, &(t_rec_t){ .id = A2, .segs = 1 }); fake_run(f, 2000);
        if (how == 1) { RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\"}"); fake_run(f, 2000); CHECK_INT(where(f, A1), 2); t_rec(f, &(t_rec_t){ .id = A1, .segs = 2, .title = "两个名字" }, NULL); }       /* 断在挪进最近删除 */
        else { t_rec(f, &(t_rec_t){ .id = A1, .segs = 2, .title = "两个名字" }, TW); if (how == 4) { fake_run(f, 2000); for (int i = 0; i < 2; i++) fake_fs_put(f, PN_VOL_DATA, i ? "lib/s00.json" : "lib/i00.json", "坏", 3); } }
        fake_reboot(f); fake_run(f, 5000); CHECK_INT(where(f, A1), 3);
        const lib_rec_t *e = ent(f, A1); REQUIRE(e); CHECK_INT(e->del != 0, how == 1);                     /* 索引怎么说就怎么算；索引也没了的，先当留着 */
        if (how != 1) { CHECK_STR(pn_lib_find(f->c, A1)->title, "两个名字"); cJSON *a = t_get(f, "rec_get", "{\"id\":\"" A1 "\"}"); CHECK_INT(t_len(a, "segs"), 2); cJSON_Delete(a); }
        if (how == 1) { CHECK_INT(lib_restore(f->c, A1), PN_OK); fake_run(f, 3000); CHECK(pn_lib_find(f->c, A1)); CHECK(sd(f, DIR(A1) "/seg_0001.opus")); }      /* 还原：原地那份就是它 */
        if (how == 2) { RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\"}"); fake_run(f, 3000); CHECK(!pn_lib_find(f->c, A1)); CHECK_INT(where(f, A1), 2); }            /* 再删一次：最近删除里有它的两个名字 */
        if (how == 3) { fake_reboot(f); fake_run(f, 3000); }                                            /* 记在索引里，重启后不用再认 */
        RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\",\"hard\":true}"); fake_run(f, 3000); CHECK_INT(where(f, A1), 0); CHECK(!ent(f, A1));
        fake_reboot(f); fake_run(f, 5000); CHECK(!ent(f, A1)); CHECK_INT(where(f, A2), 1); CHECK(pn_lib_find(f->c, A2));        /* 不会自己回来，别的也没动 */
        fake_free(f);
    }
}

/* 索引满了以后被挤掉的旧目录：不缺地方时留着，缺了就清，手机还没有的一直留着 */
PN_TEST(evicted_dirs)
{
    static const char OLD_A[] = "r260101-0900-00a1", OLD_B[] = "r260102-0900-00b1", OLD_T[] = "r260103-0900-00c1", OLD_R[] = "r260104-0900-00d1", OLD_BAD[] = "r260105-0900-00e1";
    fake_t *f = t_boot(); f->sv.linked = false; pn_m_rec_t r; char d[PN_S_URL], p[PN_S_URL];
    for (int i = 0; i < PN_MAX_RECS; i++) { memset(&r, 0, sizeof r); r.kind = PNE_REC_KIND_MEMO; r.start = T0 - 100000 + i; PN_FMT(r.id, "m%05d", i); pn_lib_add(f->c, &r, "x"); if (i % 50 == 0) { fake_run(f, 50); fake_push_clear(f); } }
    fake_run(f, 10000); fake_push_clear(f); fake_reboot(f); fake_run(f, 5000); f->fs_ops[FK_READ] = 0; fake_reboot(f); int base = f->fs_ops[FK_READ];       /* 只读片内索引要几次 */
    static const char *const ID[] = { OLD_A, OLD_B, OLD_R };
    for (int i = 0; i < 3; i++) {                      /* 手机都有的、只有一段的、断在录音中的 */
        r = t_rec(f, &(t_rec_t){ .id = ID[i], .segs = 2, .start = T0 - 20000000, .no_meta = true }, NULL); if (i == 0) r.acked = 2; if (i == 1) r.acked = 1; if (i == 2) { r.acked = 2; r.state = PNE_REC_STATE_RECORDING; } r.has |= PN_M_REC_HAS_ACKED;
        cJSON *j = pn_m_rec_enc(&r); char *s = cJSON_PrintUnformatted(j); t_dir(ID[i], d); PN_FMT(p, "%s/meta.a.json", d); t_safe_put(f, p, s, 1); cJSON_free(s); cJSON_Delete(j);
    }
    t_rec(f, &(t_rec_t){ .id = OLD_T, .segs = 1 }, "trash/1795000000_r260103-0900-00c1"); t_rec(f, &(t_rec_t){ .id = OLD_BAD, .segs = 1, .no_meta = true }, NULL);
    t_rec(f, &(t_rec_t){ .id = OLD_B, .segs = 2 }, "trash/1795000001_r260102-0900-00b1"); t_rec(f, &(t_rec_t){ .id = OLD_A, .segs = 2 }, "trash/1795000002_r260101-0900-00a1");       /* 两个名字的：手机还没有的那场不能因为最近删除里有它就删 */
    /* 地方够：一个都不动，也不去读它们 */
    fake_run(f, 5000); f->fs_ops[FK_READ] = 0; fake_reboot(f); CHECK_INT(f->fs_ops[FK_READ], base); CHECK(!lib(f->c)->scan.on);
    CHECK(sd(f, "rec/202601/r260101-0900-00a1")); CHECK(sd(f, "rec/202601/r260102-0900-00b1")); CHECK(sd(f, "trash/1795000000_r260103-0900-00c1")); CHECK_INT(lib(f->c)->n, PN_MAX_RECS);
    /* 快满了，但用户关了自动清理：不动 */
    f->sv.set.auto_clean = false; f->cap[PN_VOL_SD] = 90u << 20; fake_reboot(f); fake_run(f, 5000); CHECK(sd(f, "rec/202601/r260101-0900-00a1"));
    /* 打开自动清理：手机都有的和最近删除里的清掉，别的留着 */
    f->sv.set.auto_clean = true; fake_reboot(f); fake_run(f, 5000);
    CHECK(!sd(f, "rec/202601/r260101-0900-00a1")); CHECK(!sd(f, "trash/1795000000_r260103-0900-00c1")); CHECK(!sd(f, "trash/1795000002_r260101-0900-00a1")); CHECK(sd(f, "trash/1795000001_r260102-0900-00b1/seg_0002.opus"));
    CHECK(sd(f, "rec/202601/r260102-0900-00b1")); CHECK(sd(f, "rec/202601/r260104-0900-00d1")); CHECK(sd(f, "rec/202601/r260105-0900-00e1/seg_0001.opus")); CHECK_INT(lib(f->c)->n, PN_MAX_RECS);
    fake_free(f);
}

/* ==================== 线程忙、写不进去 ==================== */

PN_TEST(data_lane_busy)
{
    fake_t *f = t_boot(); pn_m_rec_t r = { .kind = PNE_REC_KIND_MEMO };
    f->lane[PN_LANE_DATA].again = 3; CHECK_INT(pn_lib_add(f->c, &r, "忙的时候记的"), PN_OK); fake_run(f, 6000); CHECK(fake_fs_has(f, PN_VOL_DATA, "lib/i00.json"));
    /* 写失败：隔一阵再写，直到成；中间又改的也在 */
    fake_fs_fail(f, PN_VOL_DATA, FK_WRITE, 0, 3, PN_E_NOSPACE, false); PN_COPY(r.title, "第二版"); pn_lib_add(f->c, &r, "第二版"); fake_run(f, 2000); PN_COPY(r.title, "第三版"); pn_lib_add(f->c, &r, "第三版"); fake_run(f, 60000); fake_reboot(f); CHECK_STR(pn_lib_find(f->c, r.id)->title, "第三版"); CHECK_STR(ent(f, r.id)->body, "第三版");
    /* 卡住的时候来的改动一条不丢 */
    f->lane[PN_LANE_DATA].hold = true; for (int i = 0; i < 60; i++) { pn_m_rec_t m = { .kind = PNE_REC_KIND_MEMO, .start = T0 + i }; PN_FMT(m.id, "m-h%02d", i); pn_lib_add(f->c, &m, "x"); fake_run(f, 300); } f->lane[PN_LANE_DATA].hold = false; fake_run(f, 5000); fake_reboot(f); for (int i = 0; i < 60; i++) CHECK(pn_lib_find(f->c, Q("m-h%02d", i)) != NULL);
    /* 手机发来的三句话存不进去：不说「收到了」 */
    t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); fake_run(f, 3000); static const char M[] = "{\"id\":\"" A1 "\",\"rev\":1,\"title\":\"\",\"lines\":[\"一句\"],\"todos\":[],\"pages\":0}"; fake_fs_fail(f, PN_VOL_DATA, FK_WRITE, 0, 2, PN_E_NOSPACE, false); RPC_ERR(f, "minutes_put", M, "no_space"); RPC_OK(f, "minutes_put", M); fake_settle(f); fake_power_cut(f, FAKE_CUT_SYNCED); REQUIRE(pn_lib_sum(f->c, A1)); CHECK_STR(pn_lib_sum(f->c, A1)->lines[0], "一句");
    fake_free(f);
}

/* 录音盘那条线程忙、卡住：欠着的事后来都办完 */
PN_TEST(sd_lane_busy)
{
    fake_t *f = t_boot(); for (int i = 0; i < 6; i++) t_add(f, &(t_rec_t){ .id = Q("r26112%d-0900-00a%d", i, i), .segs = 2, .pk = 4, .start = T0 - (6 - i) * 86400 }); fake_run(f, 5000); ack_all(f, "r261125-0900-00a5", 2);
    f->lane[PN_LANE_SD].hold = true; RPC_OK(f, "rec_remove", "{\"id\":\"r261120-0900-00a0\"}"); RPC_OK(f, "rec_remove", "{\"id\":\"r261121-0900-00a1\",\"hard\":true}"); RPC_OK(f, "rec_rename", "{\"id\":\"r261122-0900-00a2\",\"title\":\"等着改\"}"); lib_drop_audio(f->c, true, 0, NULL); fake_run(f, 3000);
    f->lane[PN_LANE_SD].hold = false; f->lane[PN_LANE_SD].again = 4; fake_run(f, 45000);
    CHECK_INT(where(f, "r261120-0900-00a0"), 2); CHECK_INT(where(f, "r261121-0900-00a1"), 0); CHECK(!ent(f, "r261121-0900-00a1")); CHECK(!sd(f, "rec/202611/r261125-0900-00a5/seg_0001.opus")); CHECK_INT(pn_lib_find(f->c, "r261125-0900-00a5")->audio, PNE_AUDIO_WHERE_PHONE); CHECK_INT(lib_owed(f->c, LF_OWED), 0);
    char *t = t_safe_get(f, PN_VOL_SD, "rec/202611/r261122-0900-00a2/meta.b.json"); REQUIRE(t); CHECK_HAS(t, "等着改"); free(t);
    /* 录着音的时候删别的：先记下，停了再挪 */
    f->sv.rec_on = true; f->sv.rec_idle = false; PN_COPY(f->sv.rec_id, "r-now"); RPC_OK(f, "rec_remove", "{\"id\":\"r261123-0900-00a3\"}"); fake_run(f, 20000); CHECK_INT(where(f, "r261123-0900-00a3"), 1); CHECK(!pn_lib_find(f->c, "r261123-0900-00a3")); f->sv.rec_on = false; f->sv.rec_idle = true; pn_bus(f->c, PN_BUS_REC, 0, "r-now"); fake_run(f, 3000); CHECK_INT(where(f, "r261123-0900-00a3"), 2);
    fake_free(f);
}

/* ==================== 清空 ==================== */

static bool has_text(const void *p, size_t n, const char *t) { const char *b = p; size_t k = strlen(t); for (size_t i = 0; i + k <= n; i++) if (b[i] == t[0] && !memcmp(b + i, t, k)) return true; return false; }
PN_TEST(wipe_leaves_nothing)
{
    static const char S[] = "绝密项目代号海豚";
    for (int how = 0; how < 4; how++) {
        fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 3, .title = S }); pn_m_rec_t m = { .kind = PNE_REC_KIND_MEMO }; PN_COPY(m.title, S); pn_lib_add(f->c, &m, S);
        RPC_OK(f, "minutes_put", Q("{\"id\":\"" A1 "\",\"rev\":1,\"title\":\"\",\"lines\":[\"%s\"],\"todos\":[{\"idx\":0,\"title\":\"%s\"}],\"pages\":2,\"spks\":[{\"n\":1,\"name\":\"%s\"}]}", S, S, S)); RPC_OK(f, "text_put", Q("{\"id\":\"" A1 "\",\"rev\":1,\"page\":0,\"pages\":2,\"items\":[{\"i\":0,\"t0_ms\":0,\"spk\":1,\"text\":\"%s\"}]}", S));
        fake_in(f, PN_IN_GO, PN_PG_TEXT, 0, A1); fake_run(f, 500); CHECK_STR(fake_m(f)->text.rows[0].text, S); CHECK(has_text(lib(f->c), sizeof(reclib_t), S));
        if (how == 1) { f->lane[PN_LANE_DATA].hold = true; RPC_OK(f, "rec_rename", Q("{\"id\":\"" A1 "\",\"title\":\"%s2\"}", S)); fake_run(f, 1000); }        /* 正在写索引 */
        if (how == 2) { f->lane[PN_LANE_SD].hold = true; lib_segs(f->c, A1); lib_disk_up(f->c); fake_run(f, 100); }                                          /* 正在读盘、扫盘 */
        if (how == 3) { f->lane[PN_LANE_DATA].again = 6; fake_fs_fail(f, PN_VOL_DATA, FK_UNLINK, 0, 2, PN_E_IO, false); }                                  /* 删不动，多试几次 */
        f->sv.wiping = true; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); CHECK(!has_text(lib(f->c), sizeof(reclib_t), S)); CHECK(f->sv.n_settling > 0 || how == 0); CHECK_INT(pn_lib_add(f->c, &m, S), PN_E_STATE); pn_m_rec_t late = { .start = T0, .state = PNE_REC_STATE_SAVED }; PN_COPY(late.id, A1); CHECK_INT(pn_lib_put(f->c, &late), PN_E_STATE);
        fake_run(f, 2000); f->lane[PN_LANE_DATA].hold = f->lane[PN_LANE_SD].hold = false; fake_run(f, 40000); CHECK_INT(f->sv.n_settling, 0); f->sv.wiping = false;
        CHECK(!has_text(lib(f->c), sizeof(reclib_t), S)); CHECK_INT(lib(f->c)->n + lib(f->c)->n_tr, 0); CHECK(!fake_fs_has(f, PN_VOL_DATA, "lib/i00.json")); CHECK(!fake_fs_has(f, PN_VOL_DATA, "lib/s00.json")); CHECK_INT(where(f, A1), 0);
        fake_run(f, 100000); CHECK(!fake_fs_has(f, PN_VOL_DATA, "lib/i00.json"));        /* 过后也没有人再写回去 */
        /* 清完马上能接着用 */
        memset(&m, 0, sizeof m); m.kind = PNE_REC_KIND_MEMO; CHECK_INT(pn_lib_add(f->c, &m, "新主人的"), PN_OK); t_add(f, &(t_rec_t){ .id = A2, .segs = 1 }); fake_run(f, 5000); fake_reboot(f); fake_run(f, 3000); CHECK_INT(lib(f->c)->n, 2); CHECK_STR(ent(f, m.id)->body, "新主人的");
        fake_free(f);
    }
}

/* 等着答复的操作，清空时都有个说法 */
PN_TEST(wipe_answers_waiting)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 3 }); fake_run(f, 3000); f->lane[PN_LANE_SD].hold = true; fake_sv_t *v = &f->sv;
    const struct { const char *op, *json; } R[] = { { "rec_ack", "{\"id\":\"" A1 "\",\"seg\":1,\"crc32\":1}" }, { "rec_get", "{\"id\":\"" A1 "\"}" }, { "minutes_put", "{\"id\":\"" A1 "\",\"rev\":1,\"title\":\"\",\"lines\":[\"a\"],\"todos\":[],\"pages\":0}" }, { "mark_put", "{\"id\":\"" A1 "\",\"ms\":1,\"kind\":\"mark\",\"text\":\"\"}" } };
    f->lane[PN_LANE_DATA].hold = true;
    for (uint32_t i = 0; i < 4; i++) { int k = pn_op_from(R[i].op); cJSON *q = cJSON_Parse(R[i].json); pn_rpc_t r = { .op = (pn_op_t)k, .req = q, .token = 1 + i }; v->later[1 + i].token = 1 + i; v->later[1 + i].used = true; v->later[1 + i].done = false; CHECK_INT(v->op[k].fn(f->c, v->op[k].st, &r), PN_RPC_LATER); cJSON_Delete(q); }
    fake_run(f, 100); pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); CHECK(v->later[1].done); CHECK_INT(v->later[1].err, PN_E_CANCELLED); CHECK(v->later[3].done); CHECK_INT(v->later[3].err, PN_E_CANCELLED);
    f->lane[PN_LANE_SD].hold = f->lane[PN_LANE_DATA].hold = false; fake_run(f, 5000); for (int i = 1; i <= 4; i++) { CHECK(v->later[i].done); cJSON_Delete(v->later[i].rsp); v->later[i].used = false; }
    CHECK_INT(lib(f->c)->n, 0); fake_free(f);
}

/* ==================== 随机折腾 ==================== */

#define RN 10
typedef struct { uint32_t x; } rnd_t;
static uint32_t rnd(rnd_t *r, uint32_t n) { r->x ^= r->x << 13; r->x ^= r->x >> 17; r->x ^= r->x << 5; return r->x % n; }
/* 索引和盘上处处对得上，没有欠着的事 */
static void same(fake_t *f, uint32_t seed)
{
    int v0 = pn_fails; ls_t v;
    CHECK_INT(lib_owed(f->c, LF_OWED & ~LF_META), 0); CHECK(!lib(f->c)->jan.busy); CHECK_INT(f->open_files, 0);
    for (int i = 0; i < PN_MAX_RECS; i++) { const lib_rec_t *e = &lib(f->c)->e[i]; if (!e->r.id[0]) continue; char d[PN_S_URL]; CHECK(lib_path(d, e)); CHECK(sd(f, d)); CHECK_INT(where(f, e->r.id), e->del ? 2 : 1); if (lib_has_audio(e)) CHECK(sd(f, Q("%s/seg_0001.opus", d))); else CHECK(!sd(f, Q("%s/seg_0001.opus", d))); }
    ls(f, "rec/202611", &v); for (int i = 0; i < v.n; i++) CHECK(ent(f, v.name[i]) && !ent(f, v.name[i])->del);
    ls(f, "trash", &v); for (int i = 0; i < v.n; i++) { const char *m = strchr(v.name[i], '_'); CHECK(m && ent(f, m + 1) && ent(f, m + 1)->del); }
    if (pn_fails != v0) printf("   种子 %u\n", seed);
}
PN_TEST(random_torture)
{
    enum { NO, LIVE, TRASH, GONE };
    for (uint32_t seed = 1; seed <= 200; seed++) {
        bool cuts = seed % 2 == 0; rnd_t r = { seed * 2654435761u | 1 }; fake_t *f = t_boot(); int st[RN] = { 0 }, name[RN] = { 0 }; bool cut = false; char id[RN][PN_S_ID];
        for (int i = 0; i < RN; i++) PN_FMT(id[i], "r2611%02d-0900-00%02d", 10 + i, i);
        for (int k = 0; k < 120; k++) {
            int i = (int)rnd(&r, RN); const char *e;
            switch (rnd(&r, 14)) {
            case 0: case 1: if (st[i] == NO) { t_rec_t o = { .id = id[i], .segs = 2, .pk = 2, .start = T0 - i * 86400 }; pn_m_rec_t m = t_rec(f, &o, NULL); CHECK_INT(pn_lib_put(f->c, &m), PN_OK); st[i] = LIVE; } break;
            case 2: case 3: if (st[i] == LIVE) { CHECK_INT(lib_delete(f->c, id[i], false), PN_OK); st[i] = TRASH; } break;
            case 4: case 5: if (st[i] == TRASH) { CHECK_INT(lib_restore(f->c, id[i]), PN_OK); st[i] = LIVE; } break;
            case 6: if ((st[i] == LIVE || st[i] == TRASH) && !rnd(&r, 3)) { CHECK_INT(lib_delete(f->c, id[i], true), PN_OK); st[i] = GONE; } break;
            case 7: if (st[i] == LIVE) { name[i] = k; cJSON_Delete(fake_rpc(f, "rec_rename", Q("{\"id\":\"%s\",\"title\":\"名%d\"}", id[i], k), &e)); CHECK_STR(e, "ok"); } break;
            case 8: f->lane[PN_LANE_SD].hold = rnd(&r, 2); break;
            case 9: f->lane[PN_LANE_DATA].hold = rnd(&r, 2); break;
            case 10: f->lane[rnd(&r, 2) ? PN_LANE_SD : PN_LANE_DATA].again = (int)rnd(&r, 3); break;
            case 11: lib_disk_up(f->c); break;
            case 12: f->sv.xfer_busy = !rnd(&r, 3); break;
            default: if (cuts && !rnd(&r, 4)) { fake_power_cut(f, rnd(&r, 2) ? FAKE_CUT_SYNCED : FAKE_CUT_TORN); cut = true; f->sv.xfer_busy = false; fake_run(f, 8000); for (int x = 0; x < RN; x++) if (st[x] != NO) st[x] = -1;        /* 断电前一刻的改动可能存住、也可能没有：以开机后看到的为准，从这里起要处处对得上 */
                    for (int x = 0; x < RN; x++) if (st[x] < 0) { const lib_rec_t *q = ent(f, id[x]); st[x] = !q || (q->flags & LF_PURGE) ? GONE : q->del ? TRASH : LIVE; name[x] = 0; } } break;
            }
            static const uint16_t W[] = { 0, 10, 300, 900, 3000 }; fake_run(f, W[rnd(&r, 5)]);
        }
        for (int l = 0; l < PN_LANE_COUNT; l++) { f->lane[l].hold = false; f->lane[l].again = 0; }
        f->sv.xfer_busy = false;
        fake_run(f, 100000); int b = pn_fails; same(f, seed);
        for (int i = 0; i < RN; i++) {
            const lib_rec_t *q = ent(f, id[i]);
            if (st[i] == LIVE) { CHECK(q && !q->del); if (q && name[i]) CHECK_STR(q->r.title, Q("名%d", name[i])); } else if (st[i] == TRASH) CHECK(q && q->del); else CHECK(!q);
        }
        /* 重启一次、再扫一遍，什么都不变 */
        fake_reboot(f); fake_run(f, 70000); same(f, seed); for (int i = 0; i < RN; i++) { const lib_rec_t *q = ent(f, id[i]); CHECK_INT(q ? q->del ? TRASH : LIVE : GONE, st[i] == NO ? GONE : st[i]); }
        if (pn_fails != b) { printf("   种子 %u，断过电 %d\n", seed, cut); fake_free(f); return; }
        fake_free(f);
    }
}

/* 增删改一百轮：内存、文件、占着的东西都回到原样 */
PN_TEST(hundred_rounds)
{
    fake_t *f = t_boot(); pn_m_rec_t m; const char *e; fake_run(f, 20000); int nodes = fake_fs_count(f, PN_VOL_SD, "trash"), ns = f->sv.n_no_sleep;
    for (int k = 0; k < 100; k++) {
        t_add(f, &(t_rec_t){ .id = A1, .segs = 1, .pk = 2 }); cJSON_Delete(fake_rpc(f, "rec_get", "{\"id\":\"" A1 "\"}", &e)); CHECK_STR(e, "ok"); ack_all(f, A1, 1); CHECK_INT(lib_delete(f->c, A1, false), PN_OK); fake_run(f, 500); CHECK_INT(lib_restore(f->c, A1), PN_OK); fake_run(f, 500); CHECK_INT(lib_delete(f->c, A1, true), PN_OK); fake_run(f, 1500); CHECK(!ent(f, A1)); CHECK_INT(where(f, A1), 0);
        memset(&m, 0, sizeof m); m.kind = PNE_REC_KIND_MEMO; CHECK_INT(pn_lib_add(f->c, &m, "一条"), PN_OK); CHECK_INT(lib_delete(f->c, m.id, true), PN_OK); fake_push_clear(f);
    }
    fake_run(f, 70000); CHECK_INT(lib(f->c)->n + lib(f->c)->n_tr, 0); CHECK_INT(lib_owed(f->c, 0xFFFF), 0); CHECK_INT(f->sv.n_no_sleep, ns); CHECK_INT(f->sv.n_settling, 0); CHECK_INT(f->open_files, 0); CHECK_INT(fake_fs_count(f, PN_VOL_SD, "trash"), nodes); CHECK(!lib(f->c)->t_save.on); CHECK(!lib(f->c)->jan.t.on); CHECK(!lib(f->c)->scan.on);
    fake_free(f);
}

PN_MAIN()
