/* 记录的索引、录音盘上的记录、手机操作 */
#include "lib_t.h"
#include <time.h>

#define A1 "r261126-1305-00a1"
#define A2 "r261125-0900-00a2"
#define A3 "r261124-0900-00a3"
#define D1 "rec/202611/" A1

static char g_q[2048];
#define Q(...) (PN_FMT(g_q, __VA_ARGS__), g_q)
static const lib_rec_t *ent(fake_t *f, const char *id) { return lib_get(f->c, id); }
static bool sd(fake_t *f, const char *path) { return fake_fs_has(f, PN_VOL_SD, path); }
/* 盘上的元数据：两份里新的那份。用完 cJSON_Delete */
static cJSON *meta(fake_t *f, const char *dir)
{
    char p[PN_S_URL]; cJSON *best = NULL; int top = -1;
    for (char x = 'a'; x <= 'b'; x++) {
        size_t n; int seq; PN_FMT(p, "%s/meta.%c.json", dir, x);
        const uint8_t *d = fake_fs_get(f, PN_VOL_SD, p, &n); char h[32] = "";
        if (d) memcpy(h, d, PN_MIN(n, sizeof h - 1));
        if (sscanf(h, "PN1 %d", &seq) != 1 || seq <= top) continue;
        char *t = t_safe_get(f, PN_VOL_SD, p); cJSON_Delete(best); best = cJSON_Parse(t); free(t); top = seq;
    }
    return best;
}
static int ack(fake_t *f, const char *id, int seg, const char *want)
{
    const char *e; cJSON *r = fake_rpc(f, "rec_ack", Q("{\"id\":\"%s\",\"seg\":%d,\"crc32\":%u}", id, seg, (unsigned)t_seg_crc(f, id, seg)), &e); int n = (int)pn_jn(r, "acked", -1);
    CHECK_STR(e, want); cJSON_Delete(r);
    return n;
}
static int flags_of(fake_t *f, const char *type) { for (int i = f->sv.n_push; --i >= 0; ) if (!strcmp(pn_js(f->sv.push[i].body, "type", ""), type)) return f->sv.push[i].flags; return -1; }
static const cJSON *evt(fake_t *f, int nth) { const cJSON *p = fake_push(f, "rec_evt", nth); return p ? t_at(p, "rec") : NULL; }

/* ==================== 录音过程里来的更新 ==================== */

PN_TEST(live_then_saved)
{
    fake_t *f = t_boot(); pn_m_rec_t r = { .kind = PNE_REC_KIND_MEETING, .start = T0, .clock = true, .state = PNE_REC_STATE_RECORDING }; PN_COPY(r.id, A1); PN_COPY(r.title, "产品评审");
    f->sv.rec_on = true; f->sv.rec_idle = false; PN_COPY(f->sv.rec_id, A1);
    CHECK_INT(pn_lib_put(f->c, &r), PN_OK); fake_settle(f);
    const cJSON *e = evt(f, 0); REQUIRE(e); CHECK_STR(pn_js(e, "state", ""), "recording"); CHECK_STR(pn_js(e, "title", ""), "产品评审"); CHECK_INT(flags_of(f, "rec_evt"), PN_P_REC_EVT_FLAGS);
    fake_run(f, 1000); int writes = f->fs_ops[FK_WRITE];
    /* 一直在来时长：不为这个写盘，也不吵手机 */
    for (int i = 1; i <= 50; i++) { r.dur_ms = (uint32_t)i * 200; pn_lib_put(f->c, &r); fake_run(f, 200); }
    CHECK_INT(f->fs_ops[FK_WRITE], writes); CHECK_INT(fake_push_n(f, "rec_evt"), 1); CHECK_INT(pn_lib_find(f->c, A1)->dur_ms, 10000);
    /* 封好一段：推 rec_seg，索引落盘 */
    pn_m_segment_t s = { .n = 1, .t0_ms = 0, .dur_ms = 60000, .bytes = 181000, .crc32 = 0xDEADBEEF };
    CHECK_INT(pn_lib_seg(f->c, A1, &s), PN_OK); fake_run(f, 1500); const cJSON *g = fake_push(f, "rec_seg", 0); REQUIRE(g); CHECK_STR(pn_js(g, "id", ""), A1); CHECK_INT((int64_t)pn_jn(t_at(g, "seg"), "crc32", 0), 0xDEADBEEF); CHECK(f->fs_ops[FK_WRITE] > writes);
    CHECK_INT(pn_lib_find(f->c, A1)->segs, 1); CHECK_INT(pn_lib_find(f->c, A1)->bytes, 181000);
    CHECK_INT(pn_lib_seg(f->c, "r-none", &s), PN_E_NOTFOUND); s.n = 0; CHECK_INT(pn_lib_seg(f->c, A1, &s), PN_E_ARG); s.n = LIB_SEGS + 1; CHECK_INT(pn_lib_seg(f->c, A1, &s), PN_E_ARG);
    /* 停了：5 秒里还能撤销，先不告诉手机；撤销了就当没停过 */
    r.state = PNE_REC_STATE_SAVED; r.segs = 1; r.bytes = 181000; r.end = PNE_REC_END_USER; r.has = PN_M_REC_HAS_END; pn_lib_put(f->c, &r); f->sv.rec_on = false; f->sv.rec_idle = true; pn_bus(f->c, PN_BUS_REC, 0, A1);
    fake_run(f, 3000); CHECK_INT(fake_push_n(f, "rec_evt"), 1);
    r.state = PNE_REC_STATE_RECORDING; pn_lib_put(f->c, &r); fake_run(f, 10000); CHECK_INT(fake_push_n(f, "rec_evt"), 2); CHECK_STR(pn_js(evt(f, -1), "state", ""), "recording");
    r.state = PNE_REC_STATE_SAVED; pn_lib_put(f->c, &r); fake_run(f, 4900); CHECK_INT(fake_push_n(f, "rec_evt"), 2); fake_run(f, 200); CHECK_INT(fake_push_n(f, "rec_evt"), 3);
    e = evt(f, -1); CHECK_STR(pn_js(e, "state", ""), "saved"); CHECK_STR(pn_js(e, "end", ""), "user"); CHECK_INT((int)pn_jn(e, "segs", 0), 1); CHECK_STR(pn_js(e, "audio", ""), "clip");
    /* 5 秒没到就开始了下一场：上一场的先说掉 */
    pn_m_rec_t b = r; PN_COPY(b.id, A2); pn_lib_put(f->c, &b); fake_run(f, 1000); PN_COPY(b.id, A3); b.state = PNE_REC_STATE_SAVED; pn_lib_put(f->c, &b); fake_settle(f); CHECK_INT(fake_push_n(f, "rec_evt"), 4); CHECK_STR(pn_js(evt(f, -1), "id", ""), A2);
    fake_run(f, 6000); CHECK_STR(pn_js(evt(f, -1), "id", ""), A3);
    fake_free(f);
}

PN_TEST(recovered_dropped_offline)
{
    fake_t *f = t_boot(); pn_m_rec_t r = t_rec(f, &(t_rec_t){ .id = A1, .segs = 2 }, NULL);
    /* 断电恢复的没有撤销这回事，立刻说 */
    r.recovered = true; r.end = PNE_REC_END_POWER_LOSS; r.has |= PN_M_REC_HAS_RECOVERED; pn_lib_put(f->c, &r); fake_settle(f); CHECK_INT(fake_push_n(f, "rec_evt"), 1); CHECK(pn_jb(evt(f, 0), "recovered", false));
    /* 太短或取消：rec 说 DELETED，记录和目录都没了 */
    r = t_rec(f, &(t_rec_t){ .id = A2, .segs = 1 }, NULL); r.state = PNE_REC_STATE_RECORDING; pn_lib_put(f->c, &r); fake_settle(f); r.state = PNE_REC_STATE_DELETED; CHECK_INT(pn_lib_put(f->c, &r), PN_OK); fake_run(f, 3000);
    CHECK(!pn_lib_find(f->c, A2)); CHECK(!ent(f, A2)); CHECK(!sd(f, "rec/202611/" A2)); CHECK_INT(t_fs_n(f, "trash"), 0); CHECK_STR(pn_js(evt(f, -1), "state", ""), "deleted");
    /* 没连手机：「开始录了」不说；录完的留着补发（keep） */
    f->sv.linked = false; fake_push_clear(f); r = t_rec(f, &(t_rec_t){ .id = A3, .segs = 1 }, NULL); r.state = PNE_REC_STATE_RECORDING; pn_lib_put(f->c, &r); pn_m_segment_t s = { .n = 1, .dur_ms = 6000, .bytes = 100, .crc32 = 1 }; pn_lib_seg(f->c, A3, &s); fake_settle(f); CHECK_INT(f->sv.n_push, 0);
    r.state = PNE_REC_STATE_SAVED; pn_lib_put(f->c, &r); fake_run(f, 6000); CHECK_INT(f->sv.n_push, 1); CHECK(f->sv.push[0].flags & PN_PUSH_KEEP); CHECK_STR(pn_js(evt(f, 0), "state", ""), "saved");
    /* 坏参数 */
    r.kind = 99; CHECK_INT(pn_lib_put(f->c, &r), PN_E_ARG); r.kind = 0; r.state = 99; CHECK_INT(pn_lib_put(f->c, &r), PN_E_ARG); r.state = 1; PN_COPY(r.id, "../../x"); CHECK_INT(pn_lib_put(f->c, &r), PN_E_ARG);
    fake_free(f);
}

/* 停了马上关机：等不了那 5 秒，当场说，索引写完才放行 */
PN_TEST(power_off_right_after_stop)
{
    fake_t *f = t_boot(); pn_m_rec_t r = t_rec(f, &(t_rec_t){ .id = A1, .segs = 1 }, NULL); r.state = PNE_REC_STATE_RECORDING; pn_lib_put(f->c, &r); r.state = PNE_REC_STATE_SAVED; pn_lib_put(f->c, &r);
    f->lane[PN_LANE_DATA].hold = true; pn_power_off(f->c, PN_OFF_USER); fake_run(f, 1000); CHECK_STR(pn_js(evt(f, -1), "state", ""), "saved"); CHECK(f->sv.n_settling > 0);
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 1000); CHECK_INT(f->sv.n_settling, 0);
    fake_power_cut(f, FAKE_CUT_SYNCED); CHECK(pn_lib_find(f->c, A1)); CHECK_INT(pn_lib_find(f->c, A1)->state, PNE_REC_STATE_SAVED);
    fake_free(f);
}

/* ==================== 闪记、对话、通话 ==================== */

PN_TEST(add_memo_chat_call)
{
    fake_t *f = t_boot(); pn_m_rec_t r; size_t n;
    static const struct { uint8_t kind; char letter; } K[] = { { PNE_REC_KIND_MEMO, 'm' }, { PNE_REC_KIND_CHAT, 'c' }, { PNE_REC_KIND_CALL, 'p' } };
    for (int i = 0; i < 3; i++) {
        memset(&r, 0, sizeof r); r.kind = K[i].kind; PN_COPY(r.title, "记一下");
        CHECK_INT(pn_lib_add(f->c, &r, "明天上午把报价发给王经理"), PN_OK); CHECK_INT(r.id[0], K[i].letter); CHECK(!strncmp(r.id + 1, "261126-1405-", 12)); CHECK_INT(strlen(r.id), 17);
        const lib_rec_t *e = ent(f, r.id); REQUIRE(e); CHECK_STR(e->body, "明天上午把报价发给王经理"); CHECK_STR(e->r.line, "明天上午把报价发给王经理"); CHECK_INT(e->r.audio, PNE_AUDIO_WHERE_NONE); CHECK(e->r.clock); CHECK(e->r.start >= T0);
        CHECK_STR(pn_js(evt(f, -1), "id", ""), r.id);
    }
    /* 再来一次同样的编号 = 更新，不多一条 */
    char id[PN_S_ID]; PN_COPY(id, r.id); PN_COPY(r.title, "王经理来电"); CHECK_INT(pn_lib_add(f->c, &r, "说好了下周二送货"), PN_OK); CHECK_STR(r.id, id); CHECK_STR(ent(f, id)->body, "说好了下周二送货"); CHECK_STR(pn_lib_find(f->c, id)->title, "王经理来电"); CHECK_INT(pn_lib_find(f->c, id)->rev, 2);
    cJSON *a = t_get(f, "rec_list", "{\"limit\":10}"); CHECK_INT(t_len(a, "items"), 3); cJSON_Delete(a);
    CHECK_STR(pn_lib_last(f->c, PNE_REC_KIND_CALL)->id, id); CHECK(!pn_lib_last(f->c, PNE_REC_KIND_MEETING)); CHECK(pn_lib_last(f->c, -1));
    /* 重启还在，正文也在 */
    fake_run(f, 2000); fake_reboot(f); CHECK_STR(ent(f, id)->body, "说好了下周二送货"); CHECK_STR(ent(f, id)->r.title, "王经理来电");
    /* 没有目录，rec_get 给空的段和标记；从内存发正文 */
    a = t_get(f, "rec_get", Q("{\"id\":\"%s\"}", id)); CHECK_INT(t_len(a, "segs"), 0); CHECK_INT(t_len(a, "marks"), 0); CHECK(!pn_jb(a, "more", true)); CHECK_STR(pn_js(t_at(a, "rec"), "kind", ""), "call"); cJSON_Delete(a);
    pn_xfer_file_t x; CHECK_INT(fake_xfer_path(f, PNE_XFER_SRC_CALL, id, "", &x), PN_OK); REQUIRE(x.mem); CHECK_INT(x.size, strlen("说好了下周二送货")); CHECK_MEM(x.mem, "说好了下周二送货", x.size); CHECK(fake_xfer_path(f, PNE_XFER_SRC_MEMO, id, "", &x) != PN_OK); CHECK(fake_xfer_path(f, PNE_XFER_SRC_REC, id, "index", &x) != PN_OK);
    /* 删掉以后，晚到的更新不能把它弄回来 */
    RPC_OK(f, "rec_remove", Q("{\"id\":\"%s\"}", id)); CHECK(!pn_lib_find(f->c, id)); memset(&r, 0, sizeof r); r.kind = PNE_REC_KIND_CALL; PN_COPY(r.id, id); CHECK_INT(pn_lib_add(f->c, &r, "晚到"), PN_E_STATE); CHECK(!pn_lib_find(f->c, id));
    CHECK_INT(lib_restore(f->c, id), PN_OK); CHECK_STR(ent(f, id)->body, "说好了下周二送货"); RPC_OK(f, "rec_remove", Q("{\"id\":\"%s\",\"hard\":true}", id)); CHECK(!ent(f, id)); CHECK_STR(pn_js(evt(f, -1), "state", ""), "deleted");
    /* 不该收的 */
    memset(&r, 0, sizeof r); r.kind = PNE_REC_KIND_MEETING; CHECK_INT(pn_lib_add(f->c, &r, "x"), PN_E_ARG); r.kind = 9; CHECK_INT(pn_lib_add(f->c, &r, "x"), PN_E_ARG); r.kind = PNE_REC_KIND_MEMO; PN_COPY(r.id, "r261126-1405-0001"); CHECK_INT(pn_lib_add(f->c, &r, "x"), PN_E_ARG); PN_COPY(r.id, "a/b"); CHECK_INT(pn_lib_add(f->c, &r, "x"), PN_E_ARG);
    fake_run(f, 2000); CHECK(fake_fs_get(f, PN_VOL_DATA, "lib/i00.json", &n));
    fake_free(f);
}

/* ==================== 列表和详情 ==================== */

PN_TEST(list_pages_in_order)
{
    fake_t *f = t_boot(); char id[PN_S_ID];
    for (int i = 0; i < 25; i++) { pn_m_rec_t r = { .start = T0 - i * 60, .clock = true, .kind = i % 2 ? PNE_REC_KIND_MEMO : PNE_REC_KIND_CALL }; PN_FMT(r.id, "%c261126-%04d-x", i % 2 ? 'm' : 'p', i); pn_lib_add(f->c, &r, "正文"); }
    /* 同一秒的按编号倒着排 */
    pn_m_rec_t r = { .start = T0, .clock = true, .kind = PNE_REC_KIND_MEMO }; PN_COPY(r.id, "m261126-zzz"); pn_lib_add(f->c, &r, "x"); fake_settle(f);
    int got = 0; char seen[30][PN_S_ID], cur[PN_S_ID] = ""; int64_t last = INT64_MAX;
    for (int page = 0; page < 5; page++) {
        cJSON *a = t_get(f, "rec_list", cur[0] ? Q("{\"limit\":10,\"cursor\":\"%s\"}", cur) : "{\"limit\":99}"); const cJSON *i; CHECK(t_len(a, "items") <= 10);
        cJSON_ArrayForEach(i, t_at(a, "items")) { PN_COPY(seen[got], pn_js(i, "id", "")); for (int k = 0; k < got; k++) CHECK(strcmp(seen[k], seen[got])); CHECK((int64_t)pn_jn(i, "start", 0) <= last); last = (int64_t)pn_jn(i, "start", 0); got++; }
        PN_COPY(cur, pn_js(a, "next", "")); cJSON_Delete(a); if (!cur[0]) break;
    }
    CHECK_INT(got, 26); CHECK_STR(seen[0], "p261126-0000-x"); CHECK_STR(seen[1], "m261126-zzz");
    cJSON *a = t_get(f, "rec_list", "{\"kind\":\"memo\",\"limit\":10}"); const cJSON *i; cJSON_ArrayForEach(i, t_at(a, "items")) CHECK_STR(pn_js(i, "kind", ""), "memo"); CHECK_INT(t_len(a, "items"), 10); PN_COPY(id, pn_js(a, "next", "")); cJSON_Delete(a);
    a = t_get(f, "rec_list", Q("{\"kind\":\"memo\",\"limit\":10,\"cursor\":\"%s\"}", id)); CHECK_INT(t_len(a, "items"), 3); CHECK(!t_at(a, "next")); cJSON_Delete(a);
    a = t_get(f, "rec_list", "{\"kind\":\"meeting\",\"limit\":10}"); CHECK_INT(t_len(a, "items"), 0); cJSON_Delete(a);
    RPC_ERR(f, "rec_list", "{\"limit\":0}", "bad_field:limit"); RPC_ERR(f, "rec_list", "{}", "bad_field:limit"); RPC_ERR(f, "rec_list", "{\"limit\":5,\"kind\":\"movie\"}", "bad_field:kind"); RPC_ERR(f, "rec_list", "{\"limit\":5,\"cursor\":\"gone\"}", "not_found"); RPC_ERR(f, "rec_list", "{\"limit\":5,\"cursor\":\"a/b\"}", "not_found"); RPC_ERR(f, "rec_list", "{\"limit\":\"5\"}", "bad_field:limit");
    fake_free(f);
}

PN_TEST(get_segs_and_marks)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 130, .pk = 2, .marks = 90 }); int segs = 0, marks = 0, pages = 0; bool more = true;
    while (more && pages < 10) {
        cJSON *a = t_get(f, "rec_get", Q("{\"id\":\"" A1 "\",\"seg_from\":%d,\"mark_from\":%d}", segs + 1, marks)); const cJSON *i; pages++; more = pn_jb(a, "more", false);
        char *t = cJSON_PrintUnformatted(a); CHECK(strlen(t) < 8000); cJSON_free(t);
        cJSON_ArrayForEach(i, t_at(a, "segs")) { segs++; CHECK_INT((int)pn_jn(i, "n", 0), segs); CHECK_INT((int)pn_jn(i, "t0_ms", -1), (segs - 1) * 120); CHECK_INT((int64_t)pn_jn(i, "crc32", 0), t_seg_crc(f, A1, segs)); }
        cJSON_ArrayForEach(i, t_at(a, "marks")) { marks++; CHECK_INT((int)pn_jn(i, "ms", 0), marks * 1000); }
        if (pages == 1) { CHECK_INT(t_len(a, "segs"), 60); CHECK_INT(t_len(a, "marks"), 40); CHECK_STR(pn_js(t_at(a, "rec"), "title", ""), "周会"); CHECK_INT((int)pn_jn(t_at(a, "rec"), "marks", 0), 90); }
        cJSON_Delete(a);
    }
    CHECK_INT(segs, 130); CHECK_INT(marks, 90); CHECK_INT(pages, 3);
    cJSON *a = t_get(f, "rec_get", "{\"id\":\"" A1 "\",\"seg_from\":999,\"mark_from\":999}"); CHECK_INT(t_len(a, "segs"), 0); CHECK_INT(t_len(a, "marks"), 0); CHECK(!pn_jb(a, "more", true)); cJSON_Delete(a);
    RPC_ERR(f, "rec_get", "{}", "bad_field:id"); RPC_ERR(f, "rec_get", "{\"id\":\"r-none\"}", "not_found"); RPC_ERR(f, "rec_get", "{\"id\":\"..\"}", "not_found"); RPC_ERR(f, "rec_get", "{\"id\":\"" A1 "\",\"seg_from\":-1}", "bad_field:seg_from");
    /* 标记很多的一场（rec 一场最多存 500 个，来电、暂停、断开另算）：一个不少 */
    t_add(f, &(t_rec_t){ .id = A2, .segs = 1, .marks = 620, .start = T0 - 90000 }); marks = 0; more = true;
    for (int k = 0; more && k < 40; k++) { a = t_get(f, "rec_get", Q("{\"id\":\"" A2 "\",\"seg_from\":2,\"mark_from\":%d}", marks)); CHECK_INT((int)pn_jn(t_i(a, "marks", 0), "ms", 0), (marks + 1) * 1000); marks += t_len(a, "marks"); more = pn_jb(a, "more", false); cJSON_Delete(a); }
    CHECK_INT(marks, 620);
    /* 盘给电脑用着：说忙，不说没有 */
    fake_cap(f, PN_CAP_USB_DRIVE, true); f->usb_attached = true; RPC_OK(f, "usb_drive", "{\"on\":true}"); fake_answer(f, true); fake_run(f, 300); RPC_ERR(f, "rec_get", "{\"id\":\"" A1 "\"}", "busy"); RPC_ERR(f, "rec_ack", "{\"id\":\"" A1 "\",\"seg\":1,\"crc32\":1}", "bad_hash"); RPC_OK(f, "usb_drive", "{\"on\":false}");
    /* 读到一半盘出错：说 io，不给半份 */
    fake_run(f, 500); fake_fs_fail(f, PN_VOL_SD, FK_READ, 0, 1, PN_E_IO, false); RPC_ERR(f, "rec_get", "{\"id\":\"" A1 "\"}", "io"); a = t_get(f, "rec_get", "{\"id\":\"" A1 "\"}"); CHECK_INT(t_len(a, "segs"), 60); cJSON_Delete(a);
    fake_free(f);
}

/* 段表没了，中间还缺一段：后面的接着前面的结尾往后排，不从 0 重来（从 0 来，字和声音就全对不上了） */
PN_TEST(segs_around_a_hole)
{
    fake_t *f = t_boot(); pn_m_rec_t r = t_rec(f, &(t_rec_t){ .id = A1, .segs = 5, .no_index = true }, NULL); t_del(f, D1 "/seg_0002.opus"); t_del(f, D1 "/seg_0003.opus"); pn_lib_put(f->c, &r); fake_run(f, 2000);
    cJSON *a = t_get(f, "rec_get", "{\"id\":\"" A1 "\"}"); static const int N[] = { 1, 4, 5 }, AT[] = { 0, 6000, 12000 }; CHECK_INT(t_len(a, "segs"), 3);
    for (int i = 0; i < 3; i++) { CHECK_INT((int)pn_jn(t_i(a, "segs", i), "n", 0), N[i]); CHECK_INT((int)pn_jn(t_i(a, "segs", i), "t0_ms", -1), AT[i]); CHECK_INT((int)pn_jn(t_i(a, "segs", i), "dur_ms", 0), 6000); } cJSON_Delete(a);
    fake_free(f);
}

/* ==================== 手机确认 ==================== */

PN_TEST(ack_checks_crc)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 3 }); fake_run(f, 4000);
    RPC_ERR(f, "rec_ack", "{\"id\":\"" A1 "\",\"seg\":1,\"crc32\":12345}", "bad_hash"); RPC_ERR(f, "rec_ack", "{\"id\":\"" A1 "\",\"seg\":0,\"crc32\":1}", "bad_field:seg"); RPC_ERR(f, "rec_ack", "{\"id\":\"" A1 "\",\"seg\":4,\"crc32\":1}", "bad_field:seg"); RPC_ERR(f, "rec_ack", "{\"id\":\"r-x\",\"seg\":1,\"crc32\":1}", "not_found"); RPC_ERR(f, "rec_ack", "{\"id\":\"" A1 "\",\"seg\":1}", "bad_field:crc32");
    CHECK_INT(pn_lib_find(f->c, A1)->acked, 0);
    CHECK_INT(ack(f, A1, 2, "ok"), 1); CHECK_INT(ack(f, A1, 2, "ok"), 1); CHECK_INT(pn_lib_find(f->c, A1)->audio, PNE_AUDIO_WHERE_CLIP);      /* 重复确认不重复算 */
    CHECK_INT(pn_fs(f->c)->unsynced, 1); CHECK_INT(ack(f, A1, 1, "ok"), 2); CHECK_INT(ack(f, A1, 3, "ok"), 3); CHECK_INT(pn_lib_find(f->c, A1)->audio, PNE_AUDIO_WHERE_BOTH); fake_run(f, 3000); CHECK_INT(pn_fs(f->c)->unsynced, 0); CHECK(pn_fs(f->c)->cleanable > 0);
    /* 重启后确认还在；30 秒后盘上的元数据也写明 */
    fake_run(f, 35000); cJSON *m = meta(f, D1); CHECK_STR(pn_js(m, "audio", ""), "both"); CHECK_INT((int)pn_jn(m, "acked", 0), 3); CHECK_STR(pn_js(m, "schema", ""), "pisen.rec/1"); CHECK_STR(pn_js(m, "codec", ""), "ogg-opus"); cJSON_Delete(m);
    fake_reboot(f); fake_run(f, 3000); CHECK_INT(pn_lib_find(f->c, A1)->acked, 3); CHECK_INT(pn_lib_find(f->c, A1)->audio, PNE_AUDIO_WHERE_BOTH);
    /* 重新封过的那一段要重新确认 */
    pn_m_segment_t s = { .n = 2, .t0_ms = 6000, .dur_ms = 6000, .bytes = 10, .crc32 = 77 }; pn_lib_seg(f->c, A1, &s); CHECK_INT(pn_lib_find(f->c, A1)->acked, 2); CHECK_INT(pn_lib_find(f->c, A1)->audio, PNE_AUDIO_WHERE_CLIP);
    fake_free(f);
}

/* 段表不在内存里，几段一起来：一次读盘，各自应答；等的太多就说忙 */
PN_TEST(ack_many_at_once)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 12 }); fake_run(f, 2000); f->lane[PN_LANE_SD].hold = true;
    fake_sv_t *v = &f->sv; int k = pn_op_from("rec_ack"), later = 0, again = 0; uint32_t tk[12];
    for (int i = 1; i <= 10; i++) { cJSON *q = cJSON_Parse(Q("{\"id\":\"" A1 "\",\"seg\":%d,\"crc32\":%u}", i, i == 3 ? 1u : (unsigned)t_seg_crc(f, A1, i))); pn_rpc_t r = { .op = (pn_op_t)k, .req = q, .token = 100u + (uint32_t)i }; int s = (int)(r.token % 16); v->later[s].token = r.token; v->later[s].used = true; v->later[s].done = false;
        int x = v->op[k].fn(f->c, v->op[k].st, &r); if (x == PN_RPC_LATER) tk[later++] = r.token; else if (x == PN_E_AGAIN) again++; cJSON_Delete(q); }
    CHECK_INT(later, LIB_ACK_WAIT); CHECK_INT(again, 2); int rd = f->fs_ops[FK_READ]; f->lane[PN_LANE_SD].hold = false; fake_run(f, 500); CHECK(f->fs_ops[FK_READ] - rd <= 2);
    for (int i = 0; i < later; i++) { int s = (int)(tk[i] % 16); CHECK(v->later[s].done); CHECK_INT(v->later[s].err, i == 2 ? PN_E_CRC : PN_OK); cJSON_Delete(v->later[s].rsp); v->later[s].used = false; }
    CHECK_INT(pn_lib_find(f->c, A1)->acked, 7);
    fake_free(f);
}

/* ==================== 改名、删、还原 ==================== */

PN_TEST(rename_everywhere)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1, .title = "录音 11-26 13:05" }); fake_run(f, 5000); int n = fake_push_n(f, "rec_evt"), bus = pn_lib_find(f->c, A1)->rev;
    RPC_OK(f, "rec_rename", "{\"id\":\"" A1 "\",\"title\":\"  渠道周会\"}"); CHECK_STR(pn_lib_find(f->c, A1)->title, "渠道周会"); CHECK_INT(fake_push_n(f, "rec_evt"), n + 1); CHECK_STR(pn_js(evt(f, -1), "title", ""), "渠道周会"); CHECK_INT(pn_lib_find(f->c, A1)->rev, bus + 1);
    RPC_OK(f, "rec_rename", "{\"id\":\"" A1 "\",\"title\":\"渠道周会\"}"); CHECK_INT(fake_push_n(f, "rec_evt"), n + 1);      /* 没变就不吵 */
    RPC_ERR(f, "rec_rename", "{\"id\":\"" A1 "\",\"title\":\"   \"}", "bad_field:title"); RPC_ERR(f, "rec_rename", "{\"id\":\"" A1 "\"}", "bad_field:title"); RPC_ERR(f, "rec_rename", "{\"id\":\"nope\",\"title\":\"a\"}", "not_found");
    fake_run(f, 35000); cJSON *m = meta(f, D1); CHECK_STR(pn_js(m, "title", ""), "渠道周会"); cJSON_Delete(m);
    /* 录着的时候在手机上改名：rec 那边还拿着旧名字来更新，不能盖回去；停了以后补到盘上 */
    pn_m_rec_t r = t_rec(f, &(t_rec_t){ .id = A2, .segs = 1, .title = "录音 11-25 09:00" }, NULL); r.state = PNE_REC_STATE_RECORDING; f->sv.rec_on = true; PN_COPY(f->sv.rec_id, A2); pn_lib_put(f->c, &r); RPC_OK(f, "rec_rename", "{\"id\":\"" A2 "\",\"title\":\"新名字\"}");
    r.dur_ms += 1000; pn_lib_put(f->c, &r); CHECK_STR(pn_lib_find(f->c, A2)->title, "新名字"); fake_run(f, 40000); m = meta(f, "rec/202611/" A2); CHECK_STR(pn_js(m, "title", ""), "录音 11-25 09:00"); cJSON_Delete(m);      /* 正在录的，盘上的元数据归 rec 写 */
    r.state = PNE_REC_STATE_SAVED; pn_lib_put(f->c, &r); f->sv.rec_on = false; pn_bus(f->c, PN_BUS_REC, 0, A2); fake_run(f, 45000); m = meta(f, "rec/202611/" A2); CHECK_STR(pn_js(m, "title", ""), "新名字"); cJSON_Delete(m);
    /* 刚改完就断电：盘上还是旧名字，以索引为准，再补上 */
    RPC_OK(f, "rec_rename", "{\"id\":\"" A1 "\",\"title\":\"最终名\"}"); fake_run(f, 1500); fake_power_cut(f, FAKE_CUT_SYNCED); fake_run(f, 40000); CHECK_STR(pn_lib_find(f->c, A1)->title, "最终名"); m = meta(f, D1); CHECK_STR(pn_js(m, "title", ""), "最终名"); cJSON_Delete(m);
    fake_free(f);
}

PN_TEST(remove_restore_purge)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 2 }); t_add(f, &(t_rec_t){ .id = A2, .segs = 1 }); fake_run(f, 5000); char tr[PN_S_URL];
    RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\"}"); CHECK(!pn_lib_find(f->c, A1)); CHECK_STR(pn_js(evt(f, -1), "state", ""), "trashed"); CHECK_STR(pn_js(evt(f, -1), "id", ""), A1); fake_run(f, 1500);
    const lib_rec_t *e = ent(f, A1); REQUIRE(e); PN_FMT(tr, "trash/%lld_" A1, (long long)e->del); CHECK(e->del >= T0 && e->del < T0 + 100); CHECK(sd(f, tr)); CHECK(!sd(f, D1)); PN_FMT(g_q, "%s/seg_0002.opus", tr); CHECK(sd(f, g_q)); CHECK_INT(e->r.state, PNE_REC_STATE_SAVED);
    RPC_ERR(f, "rec_get", "{\"id\":\"" A1 "\"}", "not_found"); RPC_ERR(f, "rec_remove", "{\"id\":\"" A1 "\"}", "not_found"); cJSON *a = t_get(f, "rec_list", "{\"limit\":10}"); CHECK_INT(t_len(a, "items"), 1); cJSON_Delete(a);
    /* 回收站里的还能整段拿走（手机上「先听听再决定」），但只认这几个文件 */
    pn_xfer_file_t x; char want[PN_S_URL]; PN_FMT(want, "%s/seg_0001.opus", tr); CHECK_INT(fake_xfer_path(f, PNE_XFER_SRC_TRASH, A1, "seg_0001", &x), PN_OK); CHECK_STR(x.path, want); CHECK(fake_xfer_path(f, PNE_XFER_SRC_TRASH, A2, "seg_0001", &x) != PN_OK); CHECK(fake_xfer_path(f, PNE_XFER_SRC_REC, A1, "seg_0001", &x) != PN_OK); CHECK(fake_xfer_path(f, PNE_XFER_SRC_TRASH, "../x", "index", &x) != PN_OK);
    CHECK_INT(lib_restore(f->c, A1), PN_OK); CHECK_STR(pn_js(evt(f, -1), "state", ""), "saved"); fake_run(f, 1500); CHECK(sd(f, D1 "/seg_0001.opus")); CHECK(!sd(f, tr)); CHECK_INT(ent(f, A1)->del, 0); CHECK_INT(ent(f, A1)->exp, 0); CHECK_INT(lib_restore(f->c, A1), PN_E_NOTFOUND);
    /* 删了马上还原，目录还没来得及挪 */
    f->lane[PN_LANE_SD].hold = true; RPC_OK(f, "rec_remove", "{\"id\":\"" A2 "\"}"); lib_restore(f->c, A2); fake_run(f, 100); f->lane[PN_LANE_SD].hold = false; fake_run(f, 3000); CHECK(sd(f, "rec/202611/" A2 "/seg_0001.opus")); CHECK_INT(t_fs_n(f, "trash"), 0); CHECK(pn_lib_find(f->c, A2)); CHECK_INT(ent(f, A2)->flags & LF_OWED & ~LF_META, 0);
    /* 彻底删 */
    RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\",\"hard\":true}"); CHECK_STR(pn_js(evt(f, -1), "state", ""), "deleted"); fake_run(f, 2000); CHECK(!ent(f, A1)); CHECK(!sd(f, D1)); CHECK_INT(t_fs_n(f, "trash"), 0);
    f->sv.rec_on = true; PN_COPY(f->sv.rec_id, A2); RPC_ERR(f, "rec_remove", "{\"id\":\"" A2 "\"}", "recording"); f->sv.rec_on = false; RPC_ERR(f, "rec_remove", "{\"id\":\"a b\"}", "not_found"); RPC_ERR(f, "rec_remove", "{\"id\":7}", "bad_field:id"); RPC_ERR(f, "rec_remove", "{\"id\":\"none\"}", "not_found");
    fake_reboot(f); fake_run(f, 3000); CHECK(!ent(f, A1)); CHECK(pn_lib_find(f->c, A2));
    fake_free(f);
}

/* 删、还原、彻底删做到每一步时断电：开机后都能接着做完，不会删掉不该删的，也不会留一半 */
PN_TEST(power_cut_at_every_step)
{
    for (int how = 0; how < 2; how++) for (int step = 0; step < 8; step++) for (int act = 0; act < 3; act++) {
        fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 2 }); t_add(f, &(t_rec_t){ .id = A2, .segs = 1 }); fake_run(f, 5000);
        if (act == 1) { RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\"}"); fake_run(f, 3000); }
        /* 放开 step 件活以后停住 */
        f->lane[PN_LANE_SD].hold = f->lane[PN_LANE_DATA].hold = true;
        if (act == 0) RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\"}"); else if (act == 1) CHECK_INT(lib_restore(f->c, A1), PN_OK); else RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\",\"hard\":true}");
        for (int i = 0; i < step; i++) { f->lane[i % 2 ? PN_LANE_SD : PN_LANE_DATA].hold = false; fake_run(f, 900); f->lane[i % 2 ? PN_LANE_SD : PN_LANE_DATA].hold = true; }
        bool told = fake_fs_get(f, PN_VOL_DATA, "lib/i00.json", NULL) != NULL; CHECK(told);
        fake_power_cut(f, how ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); fake_run(f, 70000);
        const lib_rec_t *e = ent(f, A1); bool in_rec = sd(f, D1), in_trash = t_fs_n(f, "trash") > 0;
        CHECK(sd(f, "rec/202611/" A2 "/seg_0001.opus")); CHECK(pn_lib_find(f->c, A2));
        CHECK(!(in_rec && in_trash));                            /* 只在一处 */
        if (e) { CHECK_INT(e->del != 0, in_trash); CHECK_INT(e->flags & LF_OWED, 0); CHECK(in_rec || in_trash); CHECK(lib_has_audio(e)); } else { CHECK_INT(act, 2); CHECK(!in_rec && !in_trash); }
        fake_free(f);
    }
}

/* ==================== 手机告诉背夹整理到哪了 ==================== */

PN_TEST(state_put)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); fake_run(f, 6000);
    RPC_OK(f, "rec_state_put", "{\"id\":\"" A1 "\",\"state\":\"uploading\",\"pct\":40}"); CHECK_INT(pn_lib_find(f->c, A1)->state, PNE_REC_STATE_UPLOADING); CHECK_INT(ent(f, A1)->pct, 40); fake_run(f, 15000);                   /* 等录音盘歇下来，空间数字也存过了 */
    int w = f->fs_ops[FK_WRITE]; for (int i = 41; i < 100; i++) RPC_OK(f, "rec_state_put", Q("{\"id\":\"" A1 "\",\"state\":\"uploading\",\"pct\":%d}", i)); fake_run(f, 2000); CHECK_INT(f->fs_ops[FK_WRITE], w); CHECK_INT(ent(f, A1)->pct, 99);      /* 只是百分比动：不写盘 */
    RPC_OK(f, "rec_state_put", "{\"id\":\"" A1 "\",\"state\":\"failed\",\"err\":\"额度用完了\"}"); CHECK_STR(pn_lib_find(f->c, A1)->err, "额度用完了"); CHECK_INT(ent(f, A1)->pct, 0);
    RPC_OK(f, "rec_state_put", "{\"id\":\"" A1 "\",\"state\":\"ready\",\"err\":\"不该留\"}"); CHECK_STR(pn_lib_find(f->c, A1)->err, "");
    static const char *const BAD[] = { "recording", "trashed", "deleted", "flying" }; for (int i = 0; i < 4; i++) RPC_ERR(f, "rec_state_put", Q("{\"id\":\"" A1 "\",\"state\":\"%s\"}", BAD[i]), "bad_field:state"); RPC_ERR(f, "rec_state_put", "{\"id\":\"" A1 "\",\"state\":\"uploading\",\"pct\":101}", "bad_field:pct"); RPC_ERR(f, "rec_state_put", "{\"id\":\"" A1 "\"}", "bad_field:state"); RPC_ERR(f, "rec_state_put", "{\"id\":\"zz\",\"state\":\"ready\"}", "not_found");
    /* 边录边传：收下，屏上还是「录音中」 */
    pn_m_rec_t r = t_rec(f, &(t_rec_t){ .id = A2, .segs = 1 }, NULL); r.state = PNE_REC_STATE_RECORDING; pn_lib_put(f->c, &r); RPC_OK(f, "rec_state_put", "{\"id\":\"" A2 "\",\"state\":\"transcribing\"}"); CHECK_INT(pn_lib_find(f->c, A2)->state, PNE_REC_STATE_RECORDING);
    /* 手机已经往后处理了，rec 晚到的「存好了」不往回退 */
    r.state = PNE_REC_STATE_SAVED; pn_lib_put(f->c, &r); RPC_OK(f, "rec_state_put", "{\"id\":\"" A2 "\",\"state\":\"summarizing\"}"); pn_lib_put(f->c, &r); CHECK_INT(pn_lib_find(f->c, A2)->state, PNE_REC_STATE_SUMMARIZING);
    fake_run(f, 1000); fake_reboot(f); fake_run(f, 3000); CHECK_INT(pn_lib_find(f->c, A1)->state, PNE_REC_STATE_READY);
    fake_free(f);
}

PN_TEST(minutes)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1, .title = "录音 11-26 13:05" }); fake_run(f, 5000); CHECK(!pn_lib_sum(f->c, A1));
    static const char M[] = "{\"id\":\"" A1 "\",\"rev\":%d,\"title\":\"渠道周会\",\"lines\":[\"定了三件事\",\"华东先试\",\"%s\"],\"todos\":[{\"idx\":0,\"title\":\"发报价\",\"due\":1795800000,\"who\":\"小李\"},{\"idx\":1,\"title\":\"约场地\"}],\"pages\":2,\"n_utt\":18,\"spks\":[{\"n\":1,\"name\":\"张三\"},{\"n\":2,\"name\":\"李四\"},{\"n\":99,\"name\":\"谁\"}]}";
    RPC_OK(f, "minutes_put", Q(M, 3, "下周复盘")); const pn_sum_t *s = pn_lib_sum(f->c, A1); REQUIRE(s); CHECK_INT(s->n_lines, 3); CHECK_STR(s->lines[2], "下周复盘"); CHECK_INT(s->n_todos, 2); CHECK_STR(s->todos[0].who, "小李"); CHECK_INT(s->pages, 2); CHECK_INT(s->n_utt, 18); CHECK_STR(pn_lib_find(f->c, A1)->title, "渠道周会"); CHECK_STR(pn_lib_find(f->c, A1)->line, "定了三件事");
    /* 旧的那一版晚到：不收，也不算错（别让手机一直重发） */
    RPC_OK(f, "minutes_put", Q(M, 2, "旧的")); CHECK_STR(pn_lib_sum(f->c, A1)->lines[2], "下周复盘");
    /* 片内和录音盘各有一份 */
    fake_run(f, 3000); char *t = t_safe_get(f, PN_VOL_SD, D1 "/sum.json"); REQUIRE(t); CHECK_HAS(t, "下周复盘"); CHECK_HAS(t, "李四"); free(t); t = t_safe_get(f, PN_VOL_DATA, "lib/s00.json"); REQUIRE(t); CHECK_HAS(t, "下周复盘"); free(t);
    /* 重启还在 */
    fake_reboot(f); fake_run(f, 3000); REQUIRE(pn_lib_sum(f->c, A1)); CHECK_STR(pn_lib_sum(f->c, A1)->lines[0], "定了三件事"); CHECK_INT(pn_lib_sum(f->c, A1)->n_utt, 18);
    /* 转过待办的，重新整理后还是转过；标题变了的算新的 */
    CHECK_INT(pn_lib_todos_add(f->c, A1), 2); RPC_OK(f, "minutes_put", "{\"id\":\"" A1 "\",\"rev\":4,\"title\":\"\",\"lines\":[\"改过的\"],\"todos\":[{\"idx\":0,\"title\":\"发报价\"},{\"idx\":1,\"title\":\"订会议室\"}],\"pages\":2}"); s = pn_lib_sum(f->c, A1); CHECK(s->todos[0].added); CHECK(!s->todos[1].added); CHECK_INT(s->n_lines, 1); CHECK_INT(s->n_utt, 0); CHECK_STR(pn_lib_find(f->c, A1)->title, "渠道周会");
    RPC_ERR(f, "minutes_put", "{\"id\":\"" A1 "\",\"rev\":5,\"title\":\"\",\"lines\":[],\"todos\":[],\"pages\":1000}", "bad_field:pages"); RPC_ERR(f, "minutes_put", "{\"id\":\"x\",\"rev\":5,\"title\":\"\",\"lines\":[],\"todos\":[],\"pages\":1}", "not_found"); RPC_ERR(f, "minutes_put", "{\"id\":\"" A1 "\",\"title\":\"\",\"lines\":[],\"todos\":[],\"pages\":1}", "bad_field:rev"); RPC_OK(f, "minutes_put", "{\"id\":\"" A1 "\",\"rev\":5,\"title\":\"\",\"lines\":[\"1\",\"2\",\"3\",\"4\"],\"todos\":[],\"pages\":1}"); CHECK_INT(pn_lib_sum(f->c, A1)->n_lines, 3); RPC_ERR(f, "minutes_put", "{\"id\":\"" A1 "\",\"rev\":5,\"title\":\"\",\"lines\":[7],\"todos\":[],\"pages\":1}", "bad_field:lines");
    fake_free(f);
}

/* 片内只留最近 100 场的三句话；更早的去盘上读，读到发通知 */
PN_TEST(older_minutes_from_disk)
{
    fake_t *f = t_boot(); char id[PN_S_ID]; fake_push_clear(f);
    for (int i = 0; i < 103; i++) { PN_FMT(id, "r2610%02d-%02d00-%04d", 1 + i / 24, i % 24, i); t_add(f, &(t_rec_t){ .id = id, .segs = 1, .pk = 1, .start = T0 - 86400 * 40 + i * 3600 }); RPC_OK(f, "minutes_put", Q("{\"id\":\"%s\",\"rev\":1,\"title\":\"\",\"lines\":[\"第 %d 场\"],\"todos\":[],\"pages\":1}", id, i)); fake_run(f, 1500); fake_push_clear(f); }
    int n = 0; for (int i = 0; i < LIB_SUMS; i++) n += lib(f->c)->sum[i].id[0] != 0; CHECK_INT(n, LIB_SUMS);
    CHECK(!pn_lib_sum(f->c, "r261001-0000-0000")); fake_run(f, 500); const pn_sum_t *s = pn_lib_sum(f->c, "r261001-0000-0000"); REQUIRE(s); CHECK_STR(s->lines[0], "第 0 场"); REQUIRE(pn_lib_sum(f->c, "r261005-0600-0102")); CHECK_STR(pn_lib_sum(f->c, "r261005-0600-0102")->lines[0], "第 102 场");
    /* 盘上那份坏了：记住没有，不要每画一次去读一次 */
    fake_fs_put(f, PN_VOL_SD, "rec/202610/r261001-0100-0001/sum.json", "坏", 3); CHECK(!pn_lib_sum(f->c, "r261001-0100-0001")); fake_run(f, 500); int rd = f->fs_ops[FK_OPEN]; for (int i = 0; i < 20; i++) { CHECK(!pn_lib_sum(f->c, "r261001-0100-0001")); fake_settle(f); } CHECK_INT(f->fs_ops[FK_OPEN], rd);
    fake_free(f);
}

/* ==================== 全文和标记 ==================== */

static const char TP[] = "{\"id\":\"" A1 "\",\"rev\":%d,\"page\":%d,\"pages\":3,\"items\":[{\"i\":%d,\"t0_ms\":1000,\"spk\":1,\"text\":\"%s\",\"mark\":true},{\"i\":%d,\"t0_ms\":4000,\"spk\":2,\"text\":\"好的\"}]}";
PN_TEST(text_pages)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); fake_run(f, 5000); RPC_OK(f, "minutes_put", "{\"id\":\"" A1 "\",\"rev\":2,\"title\":\"\",\"lines\":[\"a\"],\"todos\":[],\"pages\":3}");
    RPC_OK(f, "text_put", Q(TP, 2, 0, 0, "先说渠道", 1)); RPC_OK(f, "text_put", Q(TP, 2, 2, 24, "最后一页", 25)); char *t = t_safe_get(f, PN_VOL_SD, D1 "/text_000.json"); REQUIRE(t); cJSON *j = cJSON_Parse(t); CHECK_INT((int)pn_jn(j, "rev", 0), 2); CHECK_INT((int)pn_jn(j, "pages", 0), 3); CHECK_STR(pn_js(t_i(j, "items", 0), "text", ""), "先说渠道"); CHECK(pn_jb(t_i(j, "items", 0), "mark", false)); CHECK_INT(t_len(j, "items"), 2); cJSON_Delete(j); free(t); CHECK(sd(f, D1 "/text_002.json")); CHECK(!sd(f, D1 "/text_001.json")); CHECK(!sd(f, D1 "/text_000.json.tmp"));
    RPC_OK(f, "text_put", Q(TP, 1, 0, 0, "旧的一版", 1)); t = t_safe_get(f, PN_VOL_SD, D1 "/text_000.json"); CHECK_HAS(t, "先说渠道"); free(t);
    RPC_ERR(f, "text_put", "{\"id\":\"" A1 "\",\"rev\":2,\"page\":3,\"pages\":3,\"items\":[]}", "bad_field:page"); RPC_ERR(f, "text_put", "{\"id\":\"" A1 "\",\"rev\":2,\"page\":0,\"pages\":0,\"items\":[]}", "bad_field:pages"); RPC_ERR(f, "text_put", "{\"id\":\"" A1 "\",\"rev\":2,\"page\":0,\"pages\":1000,\"items\":[]}", "bad_field:pages"); RPC_ERR(f, "text_put", "{\"id\":\"q\",\"rev\":2,\"page\":0,\"pages\":1,\"items\":[]}", "not_found"); RPC_ERR(f, "text_put", "{\"id\":\"" A1 "\",\"rev\":2,\"page\":0,\"pages\":1,\"items\":[5]}", "bad_field:items");
    char big[1600] = ""; for (int i = 0; i < 13; i++) { strcat(big, i ? ",{" : "{"); strcat(big, "\"i\":1,\"t0_ms\":1,\"spk\":1,\"text\":\"x\"}"); } RPC_ERR(f, "text_put", Q("{\"id\":\"" A1 "\",\"rev\":2,\"page\":0,\"pages\":1,\"items\":[%s]}", big), "bad_field:items");
    /* 没有盘可存：收下，看的时候再向手机要 */
    fake_cap(f, PN_CAP_USB_DRIVE, true); f->usb_attached = true; RPC_OK(f, "usb_drive", "{\"on\":true}"); fake_answer(f, true); fake_run(f, 300); RPC_OK(f, "text_put", Q(TP, 2, 1, 12, "盘不在手上", 13)); RPC_OK(f, "usb_drive", "{\"on\":false}"); fake_run(f, 500); CHECK(!sd(f, D1 "/text_001.json"));
    fake_free(f);
}

/* 单份的文件（全文、三句话）：写、改、断电、写失败，任何时候都读得到一份完整的 */
static int g_ren;
static int count_rename(void *ctx, pn_vol_t v, const char *a, const char *b) { g_ren++; return fake_fs_port.rename_(ctx, v, a, b); }
static const char *g_lose;                             /* 往这个文件写的全丢了，驱动还说写好了（调研 07 §3.1） */
static pn_file_t *open_lose(void *ctx, pn_vol_t v, const char *path, pn_omode_t m) { return fake_fs_port.open(ctx, v, g_lose && m == PN_O_WRITE && !strcmp(path, g_lose) ? "lost" : path, m); }
PN_TEST(text_write_is_safe)
{
    static pn_fs_port_t fs; fs = fake_fs_port; fs.rename_ = count_rename; g_ren = 0;
    static const struct { fake_fop_t op; int skip; int err; bool silent; const char *rsp; } F[] = { { FK_WRITE, 0, PN_E_IO, false, "io" }, { FK_WRITE, 1, PN_E_NOSPACE, false, "no_space" }, { FK_WRITE, 1, 0, true, "io" }, { FK_SYNC, 0, PN_E_IO, false, "io" }, { FK_CLOSE, 0, PN_E_IO, false, "io" },
        { FK_WRITE, 2, PN_E_IO, false, "io" }, { FK_WRITE, 3, PN_E_NOSPACE, false, "no_space" }, { FK_WRITE, 3, 0, true, "io" }, { FK_SYNC, 1, PN_E_IO, false, "io" }, { FK_CLOSE, 2, PN_E_IO, false, "io" }, { FK_UNLINK, 0, PN_E_IO, false, "ok" } };      /* 上一行断在写 .tmp，这一行断在写正式的、删 .tmp */
    for (size_t k = 0; k < PN_ARRAY_LEN(F); k++) for (int cut = 0; cut < 3; cut++) {
        fake_t *f = t_boot_fs(&fs); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); fake_run(f, 40000); RPC_OK(f, "minutes_put", "{\"id\":\"" A1 "\",\"rev\":1,\"title\":\"\",\"lines\":[\"刚到\"],\"todos\":[],\"pages\":3}"); fake_settle(f); RPC_OK(f, "text_put", Q(TP, 1, 0, 0, "第一版", 1)); fake_fs_fail(f, PN_VOL_SD, F[k].op, F[k].skip, 1, F[k].err, F[k].silent); RPC_ERR(f, "text_put", Q(TP, 2, 0, 0, "第二版", 1), F[k].rsp);
        if (cut) { fake_power_cut(f, cut == 1 ? FAKE_CUT_SYNCED : FAKE_CUT_TORN); fake_run(f, 3000); }
        REQUIRE(pn_lib_sum(f->c, A1)); CHECK_STR(pn_lib_sum(f->c, A1)->lines[0], "刚到");        /* 应答过的三句话，马上断电也还在 */
        /* 打开全文页，看读出来的是哪一版：第一版或第二版，不许是坏的、空的 */
        f->sv.linked = false; fake_in(f, PN_IN_GO, PN_PG_TEXT, 0, A1); fake_run(f, 500); const pn_text_vm_t *v = &fake_m(f)->text; CHECK_INT(v->n, 2); CHECK(!strcmp(v->rows[0].text, "第一版") || !strcmp(v->rows[0].text, "第二版")); f->sv.linked = true;
        /* 故障过去后再发就好 */
        RPC_OK(f, "text_put", Q(TP, 3, 0, 0, "第三版", 1)); char *t = t_safe_get(f, PN_VOL_SD, D1 "/text_000.json"); REQUIRE(t); CHECK_HAS(t, "第三版"); free(t); CHECK(!sd(f, D1 "/text_000.json.tmp"));
        fake_free(f);
    }
    /* 写的全丢了、旧的原样还在：读回来是一份好好的旧的。不能当写成了 */
    fs.open = open_lose; fake_t *f = t_boot_fs(&fs); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); fake_run(f, 2000); RPC_OK(f, "text_put", Q(TP, 1, 0, 0, "第一版", 1));
    g_lose = D1 "/text_000.json"; RPC_ERR(f, "text_put", Q(TP, 2, 0, 0, "第二版", 1), "io"); g_lose = NULL; RPC_OK(f, "text_put", Q(TP, 2, 0, 0, "第二版", 1)); char *t = t_safe_get(f, PN_VOL_SD, D1 "/text_000.json"); REQUIRE(t); CHECK_HAS(t, "第二版"); free(t); fake_free(f);
    CHECK_INT(g_ren, 0);                                                                           /* FAT 改名断在中间，两个名字会指着同一份内容，以后写哪个都会毁掉另一个 */
}

PN_TEST(mark_put)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 3, .marks = 2 }); size_t n, n2; fake_run(f, 5000); CHECK_INT(pn_lib_find(f->c, A1)->marks, 2);
    /* 给已有的标记补上文字：追加一行，不多一个标记 */
    fake_fs_get(f, PN_VOL_SD, D1 "/marks.jsonl", &n); RPC_OK(f, "mark_put", "{\"id\":\"" A1 "\",\"ms\":1000,\"kind\":\"mark\",\"text\":\"价格要再谈 #重点\"}"); fake_fs_get(f, PN_VOL_SD, D1 "/marks.jsonl", &n2); CHECK(n2 > n); CHECK_INT(pn_lib_find(f->c, A1)->marks, 2);
    cJSON *a = t_get(f, "rec_get", "{\"id\":\"" A1 "\"}"); CHECK_INT(t_len(a, "marks"), 2); CHECK_STR(pn_js(t_i(a, "marks", 0), "text", ""), "价格要再谈 #重点"); CHECK_STR(pn_js(t_i(a, "marks", 1), "text", ""), ""); cJSON_Delete(a);
    /* 找不到就补一个；备注单独数 */
    RPC_OK(f, "mark_put", "{\"id\":\"" A1 "\",\"ms\":1500,\"kind\":\"note\",\"text\":\"私下说\"}"); CHECK_INT(pn_lib_find(f->c, A1)->notes, 1); CHECK_INT(pn_lib_find(f->c, A1)->marks, 2); a = t_get(f, "rec_get", "{\"id\":\"" A1 "\",\"mark_from\":2}"); CHECK_INT(t_len(a, "marks"), 1); CHECK_STR(pn_js(t_i(a, "marks", 0), "kind", ""), "note"); cJSON_Delete(a);
    RPC_ERR(f, "mark_put", "{\"id\":\"" A1 "\",\"ms\":999999,\"kind\":\"mark\",\"text\":\"\"}", "bad_field:ms"); RPC_ERR(f, "mark_put", "{\"id\":\"" A1 "\",\"ms\":1,\"kind\":\"star\",\"text\":\"\"}", "bad_field:kind"); RPC_ERR(f, "mark_put", "{\"id\":\"no\",\"ms\":1,\"kind\":\"mark\",\"text\":\"\"}", "not_found");
    /* 断电留下半行：新的一行不受牵连，前面的也都在 */
    const uint8_t *b = fake_fs_get(f, PN_VOL_SD, D1 "/marks.jsonl", &n); char *h = malloc(n + 20); memcpy(h, b, n); memcpy(h + n, "{\"ms\":2100,\"ki", 14); fake_fs_put(f, PN_VOL_SD, D1 "/marks.jsonl", h, n + 14); free(h);
    RPC_OK(f, "mark_put", "{\"id\":\"" A1 "\",\"ms\":3000,\"kind\":\"mark\",\"text\":\"后来的\"}"); a = t_get(f, "rec_get", "{\"id\":\"" A1 "\"}"); CHECK_INT(t_len(a, "marks"), 4); CHECK_STR(pn_js(t_i(a, "marks", 3), "text", ""), "后来的"); CHECK_STR(pn_js(t_i(a, "marks", 0), "text", ""), "价格要再谈 #重点"); cJSON_Delete(a);
    /* 正在录的这场也能写，不受时长限制 */
    pn_m_rec_t r = t_rec(f, &(t_rec_t){ .id = A2, .segs = 0 }, NULL); r.state = PNE_REC_STATE_RECORDING; pn_lib_put(f->c, &r); RPC_OK(f, "mark_put", "{\"id\":\"" A2 "\",\"ms\":50000,\"kind\":\"note\",\"text\":\"录着\"}"); CHECK(sd(f, "rec/202611/" A2 "/marks.jsonl"));
    fake_free(f);
}

/* ==================== 传文件时给的路径 ==================== */

PN_TEST(xfer_paths)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 2, .marks = 1 }); fake_run(f, 3000); pn_xfer_file_t x;
    CHECK_INT(fake_xfer_path(f, PNE_XFER_SRC_REC, A1, "seg_0002", &x), PN_OK); CHECK_STR(x.path, D1 "/seg_0002.opus"); CHECK_INT(x.vol, PN_VOL_SD); CHECK(!x.mem);
    CHECK_INT(fake_xfer_path(f, PNE_XFER_SRC_REC, A1, "index", &x), PN_OK); CHECK_STR(x.path, D1 "/index.jsonl"); CHECK_INT(fake_xfer_path(f, PNE_XFER_SRC_REC, A1, "marks", &x), PN_OK); CHECK_STR(x.path, D1 "/marks.jsonl");
    /* 文件名、编号都来自手机：一个字符不对就不给，更不能拼出别的目录 */
    static const char *const F[] = { "", "..", "seg_", "seg_1", "seg_00001", "seg_0000", "seg_0003", "seg_000a", "seg_-001", "seg_0001.opus", "seg_0001/..", "seg_0001/../../sys/vol.json", "meta.a.json", "sum.json", "index.jsonl", "../index", "seg_ 001" };
    for (size_t i = 0; i < PN_ARRAY_LEN(F); i++) { int r = fake_xfer_path(f, PNE_XFER_SRC_REC, A1, F[i], &x); if (!r) printf("   放行了 %s\n", F[i]); CHECK(r < 0); CHECK_STR(x.path, ""); CHECK(fake_xfer_path(f, PNE_XFER_SRC_TRASH, A1, F[i], &x) < 0); }
    static const char *const I[] = { "", ".", "..", "../..", "r261126-1305-00a1/..", "r261126-1305-00A1", "R261126-1305-00a1", "r261126", "x", "rec", "a b", "r261126-1305-00a1 ", "r0-1-ffff" };
    for (size_t i = 0; i < PN_ARRAY_LEN(I); i++) for (int s = 0; s < 4; s++) { static const uint8_t S[] = { PNE_XFER_SRC_REC, PNE_XFER_SRC_TRASH, PNE_XFER_SRC_MEMO, PNE_XFER_SRC_CALL }; CHECK(fake_xfer_path(f, S[s], I[i], s < 2 ? "seg_0001" : "", &x) < 0); CHECK_STR(x.path, ""); }
    CHECK(fake_xfer_path(f, PNE_XFER_SRC_REC, A1, NULL, &x) < 0);
    /* 声音清掉以后，段不给了，标记还能拿 */
    for (int i = 1; i <= 2; i++) ack(f, A1, i, "ok"); lib_drop_audio(f->c, true, 0, NULL); fake_run(f, 4000); CHECK_INT(fake_xfer_path(f, PNE_XFER_SRC_REC, A1, "seg_0001", &x), PN_E_NOTFOUND); CHECK_INT(fake_xfer_path(f, PNE_XFER_SRC_REC, A1, "marks", &x), PN_OK); CHECK(!sd(f, D1 "/seg_0001.opus")); CHECK(sd(f, D1 "/marks.jsonl")); CHECK_INT(pn_lib_find(f->c, A1)->audio, PNE_AUDIO_WHERE_PHONE);
    fake_free(f);
}

/* ==================== 用 Wi-Fi 直传 ==================== */

static struct { int status, err; char head[200]; uint32_t crc; int n; } g_h;
static int h_put(fake_t *f, const pn_http_req_t *q, pn_http_rsp_t *r)
{
    CHECK_STR(q->method, "PUT"); CHECK(!q->path); PN_COPY(g_h.head, q->headers ? q->headers : "-"); g_h.crc = pn_crc32(0, q->body, q->body_len); g_h.n++;
    r->status = g_h.status; r->body = strdup("好"); r->len = 3; (void)f;
    return g_h.err;
}
#define TK(seg, url) Q("{\"id\":\"" A1 "\",\"seg\":%d,\"url\":\"%s\",\"expire\":%lld}", seg, url, T0 + 600)
#define DONE(nth, s, good, cd) do { const cJSON *p_ = fake_push(f, "upload_done", nth); REQUIRE(p_); CHECK_STR(pn_js(p_, "id", ""), A1); CHECK_INT((int)pn_jn(p_, "seg", 0), s); CHECK_INT(pn_jb(p_, "ok", !(good)), good); CHECK_INT((int)pn_jn(p_, "code", 12345), cd); } while (0)
#define AWAKE(f, n) do { fake_run(f, 15000); CHECK_INT((f)->sv.n_no_sleep, n); } while (0)       /* 等录音盘歇下来，就只剩直传占着 */
static fake_t *up_boot(void) { memset(&g_h, 0, sizeof g_h); g_h.status = 200; fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 12 }); fake_run(f, 6000); f->sv.net.st = PNE_WIFI_ST_UP; f->sv.set.cloud_ok = true; f->http = h_put; fake_push_clear(f); return f; }

PN_TEST(upload_puts_segment)
{
    fake_t *f = up_boot(); static const char U[] = "https://oss.example.com/a/b?sign=SECRET";
    RPC_OK(f, "upload_ticket", TK(2, U)); fake_run(f, 500); CHECK_INT(g_h.n, 1); CHECK_STR(f->http_url, U); CHECK_STR(g_h.head, "-"); CHECK_INT((int64_t)g_h.crc, t_seg_crc(f, A1, 2)); DONE(0, 2, true, 200); AWAKE(f, 0); CHECK_INT(pn_lib_find(f->c, A1)->acked, 0);      /* 传成了不等于手机有了 */
    RPC_OK(f, "upload_ticket", Q("{\"id\":\"" A1 "\",\"seg\":3,\"url\":\"%s\",\"ctype\":\"audio/ogg\",\"expire\":%lld}", U, T0 + 600)); fake_run(f, 500); CHECK_STR(g_h.head, "Content-Type: audio/ogg\n"); DONE(1, 3, true, 200);
    /* 对方不收、网断了：都说出来，不自己重试 */
    g_h.status = 403; RPC_OK(f, "upload_ticket", TK(4, U)); fake_run(f, 500); DONE(2, 4, false, 403); g_h.err = PN_E_TIMEOUT; g_h.status = 0; RPC_OK(f, "upload_ticket", TK(5, U)); fake_run(f, 30000); DONE(3, 5, false, PN_E_TIMEOUT); CHECK_INT(g_h.n, 4); CHECK_INT(flags_of(f, "upload_done"), PN_P_UPLOAD_DONE_FLAGS);
    /* 盘上这一段坏了：别传 */
    g_h.err = 0; g_h.status = 200; fake_fs_put(f, PN_VOL_SD, D1 "/seg_0006.opus", "坏的", 6); RPC_OK(f, "upload_ticket", TK(6, U)); fake_run(f, 500); DONE(4, 6, false, PN_E_CRC); CHECK_INT(g_h.n, 4);
    /* 地址没进任何文件、日志，内存里也清了 */
    const uint8_t *b = (const uint8_t *)lib(f->c)->up; (void)b; CHECK(!strstr(f->last_err, "SECRET")); size_t n; const uint8_t *d = fake_fs_get(f, PN_VOL_DATA, "lib/i00.json", &n); REQUIRE(d); char *t = calloc(1, n + 1); memcpy(t, d, n); CHECK(!strstr(t, "SECRET")); free(t);
    CHECK(!strstr((const char *)&lib(f->c)->q, "SECRET"));
    fake_free(f);
}

PN_TEST(upload_refusals)
{
    fake_t *f = up_boot(); static const char U[] = "https://x.cn/p";
    RPC_ERR(f, "upload_ticket", TK(1, "http://x.cn/p"), "bad_field:url"); RPC_ERR(f, "upload_ticket", TK(1, "https://"), "bad_field:url"); RPC_ERR(f, "upload_ticket", TK(1, "https://x.cn/a b"), "bad_field:url"); RPC_ERR(f, "upload_ticket", TK(1, "https://x.cn/a\\r\\nHost: y"), "bad_field:url"); RPC_ERR(f, "upload_ticket", TK(1, "file:///etc"), "bad_field:url");
    RPC_ERR(f, "upload_ticket", Q("{\"id\":\"" A1 "\",\"seg\":1,\"url\":\"%s\",\"ctype\":\"a\\r\\nX-Evil: 1\",\"expire\":%lld}", U, T0 + 600), "bad_field:ctype");
    RPC_ERR(f, "upload_ticket", TK(0, U), "bad_field:seg"); RPC_ERR(f, "upload_ticket", TK(13, U), "bad_field:seg"); RPC_ERR(f, "upload_ticket", Q("{\"id\":\"r-x\",\"seg\":1,\"url\":\"%s\",\"expire\":%lld}", U, T0 + 600), "not_found"); RPC_ERR(f, "upload_ticket", Q("{\"id\":\"" A1 "\",\"seg\":1,\"url\":\"%s\",\"expire\":%lld}", U, T0 - 5), "expired"); RPC_ERR(f, "upload_ticket", Q("{\"id\":\"" A1 "\",\"seg\":1,\"url\":\"%s\"}", U), "bad_field:expire");
    f->sv.set.cloud_ok = false; RPC_ERR(f, "upload_ticket", TK(1, U), "denied"); f->sv.set.cloud_ok = true; f->sv.net.st = PNE_WIFI_ST_IDLE; RPC_ERR(f, "upload_ticket", TK(1, U), "busy"); f->sv.net.st = PNE_WIFI_ST_UP; f->sv.batt = 5; RPC_ERR(f, "upload_ticket", TK(1, U), "low_batt"); f->sv.batt = 80;
    /* 排满了说忙；同一段再来一张就换成新的，不占位置 */
    f->lane[PN_LANE_SD].hold = true; for (int i = 1; i <= 8; i++) RPC_OK(f, "upload_ticket", TK(i, U)); RPC_ERR(f, "upload_ticket", TK(9, U), "busy"); RPC_OK(f, "upload_ticket", TK(8, "https://x.cn/new")); CHECK(f->sv.n_no_sleep > 0);
    /* 等着的时候用户关掉了「录音上云」：没开始的都作废 */
    f->sv.set.cloud_ok = false; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); fake_settle(f); CHECK_INT(fake_push_n(f, "upload_done"), 7); DONE(0, 8, false, PN_E_CANCELLED); f->sv.set.cloud_ok = true; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL);
    f->lane[PN_LANE_SD].hold = false; fake_run(f, 1000); DONE(7, 1, true, 200); CHECK_INT(g_h.n, 1); AWAKE(f, 0);
    /* 等着的时候快没电了：剩下的电只留给录音 */
    f->lane[PN_LANE_SD].hold = true; for (int i = 1; i <= 3; i++) RPC_OK(f, "upload_ticket", TK(i, U)); f->sv.batt = 5; pn_bus(f->c, PN_BUS_BATT, 5, NULL); fake_settle(f); DONE(8, 3, false, PN_E_CANCELLED); DONE(9, 2, false, PN_E_CANCELLED); CHECK_INT(fake_push_n(f, "upload_done"), 10);
    f->lane[PN_LANE_SD].hold = false; fake_run(f, 1000); f->sv.batt = 80; DONE(10, 1, true, 200); CHECK_INT(g_h.n, 2); AWAKE(f, 0);
    /* 排着队过期了 */
    f->lane[PN_LANE_SD].hold = true; RPC_OK(f, "upload_ticket", TK(1, U)); RPC_OK(f, "upload_ticket", Q("{\"id\":\"" A1 "\",\"seg\":2,\"url\":\"%s\",\"expire\":%lld}", U, T0 + 60)); fake_run(f, 60000); f->lane[PN_LANE_SD].hold = false; fake_run(f, 1000); DONE(11, 1, true, 200); DONE(12, 2, false, PN_E_TIMEOUT);
    /* 声音清掉了、记录删了 */
    for (int i = 1; i <= 12; i++) ack(f, A1, i, "ok"); lib_drop_audio(f->c, true, 0, NULL); RPC_ERR(f, "upload_ticket", TK(1, U), "not_found"); RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\"}"); RPC_ERR(f, "upload_ticket", TK(1, U), "not_found");
    fake_free(f);
}

/* 线程忙、卡住、半路清空、关机 */
PN_TEST(upload_busy_and_wipe)
{
    fake_t *f = up_boot(); static const char U[] = "https://x.cn/p";
    f->lane[PN_LANE_SD].again = 2; f->lane[PN_LANE_NET].again = 2; RPC_OK(f, "upload_ticket", TK(1, U)); fake_run(f, 4000); CHECK_INT(g_h.n, 1); DONE(0, 1, true, 200); AWAKE(f, 0);
    /* 网络那边卡住时清空：回来的结果不算数，也不再报 */
    f->lane[PN_LANE_NET].hold = true; RPC_OK(f, "upload_ticket", TK(2, U)); RPC_OK(f, "upload_ticket", TK(3, U)); AWAKE(f, 1); f->sv.wiping = true; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); AWAKE(f, 0); f->lane[PN_LANE_NET].hold = false; fake_run(f, 5000); CHECK_INT(fake_push_n(f, "upload_done"), 1); CHECK_INT(f->sv.n_settling, 0); f->sv.wiping = false;
    fake_free(f);
    f = up_boot(); f->lane[PN_LANE_NET].hold = true; RPC_OK(f, "upload_ticket", TK(2, U)); RPC_OK(f, "upload_ticket", TK(3, U)); fake_run(f, 500); pn_power_off(f->c, PN_OFF_USER); fake_run(f, 2000); CHECK_INT(f->sv.n_no_sleep, 0); CHECK_INT(f->sv.n_settling, 0); f->lane[PN_LANE_NET].hold = false; fake_run(f, 2000); CHECK_INT(g_h.n, 1);      /* 正在传的那张传完，后面的不传了 */
    fake_free(f);
}

/* 500 条写满时，核心线程一步最久多少（宿主实测，打印出来） */
static void fill500(fake_t *f)
{
    char id[PN_S_ID], body[PN_S_BODY];
    for (int i = 0; i < (int)sizeof body - 4; i += 3) memcpy(body + i, "字", 3); body[PN_S_BODY - 1] = 0; body[357] = 0;
    for (int i = 0; i < PN_MAX_RECS; i++) {
        int64_t at = T0 - 86400 * 30 + i * 3600; pn_m_rec_t r = { .start = at, .clock = true, .dur_ms = 60000, .kind = (uint8_t)(i % 5 < 3 ? PNE_REC_KIND_MEETING : i % 5 == 3 ? PNE_REC_KIND_MEMO : PNE_REC_KIND_CALL) };
        if (r.kind == PNE_REC_KIND_MEETING) { PN_FMT(id, "r2610%02d-%02d00-%04x", 1 + i / 24, i % 24, i); r = t_rec(f, &(t_rec_t){ .id = id, .segs = 1, .pk = 2, .start = at, .title = "季度经营分析会暨下半年重点项目推进情况汇报（含供应链、渠道与售后专题）" }, NULL); CHECK_INT(pn_lib_put(f->c, &r), PN_OK); }
        else { PN_FMT(r.id, "%c2610%02d-%02d00-%04x", r.kind == PNE_REC_KIND_MEMO ? 'm' : 'p', 1 + i / 24, i % 24, i); PN_COPY(r.title, "给王经理回电话，确认下周二的送货时间和数量"); CHECK_INT(pn_lib_add(f->c, &r, body), PN_OK); }
        if (i % 20 == 19) { fake_run(f, 100); fake_push_clear(f); }
    }
    fake_run(f, 20000); fake_push_clear(f);
}
/* 处理器时间，带内存检查。规矩是一步不超过 5 毫秒；P4 比这台电脑慢得多，这里先按 2 毫秒卡 */
#define STEP(what, code) do { f->step_ms_max = 0; code; printf("    %-28s 核心线程一步最久 %.2f 毫秒\n", what, f->step_ms_max); CHECK(f->step_ms_max < 2); } while (0)
/* 手机的操作由假平台直接叫，不经过核心的循环，自己掐表。测试这边编码、解码应答也算在里面，是往多里说 */
static double cpu_ms(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }
#define OP(what, code) do { double t_ = cpu_ms(); code; t_ = cpu_ms() - t_; printf("    %-28s 一次 %.2f 毫秒\n", what, t_); CHECK(t_ < 2); } while (0)

PN_TEST(five_hundred_timing)
{
    fake_t *f = t_boot(); f->sv.linked = false;
    STEP("写进 500 条", fill500(f));
    int n = 0; const lib_rec_t *e; for (int at = 0; (at = lib_walk(f->c, at, false, 0xFF, &e)) >= 0; ) n++; CHECK_INT(n, PN_MAX_RECS);
    STEP("改一条名字并存盘", { RPC_OK(f, "rec_rename", "{\"id\":\"r261001-0000-0000\",\"title\":\"改名\"}"); fake_run(f, 2000); });
    char cur[PN_S_ID] = "";
    OP("rec_list 第一页", { cJSON *r = t_get(f, "rec_list", "{\"limit\":10}"); CHECK(t_len(r, "items") >= 5); PN_COPY(cur, pn_js(r, "next", "")); cJSON_Delete(r); });
    for (int i = 0; i < 200 && cur[0]; i++) { char q[96]; PN_FMT(q, "{\"limit\":10,\"cursor\":\"%s\"}", cur); cJSON *r = t_get(f, "rec_list", q); char nx[PN_S_ID]; PN_COPY(nx, pn_js(r, "next", "")); cJSON_Delete(r); if (!nx[0]) break; PN_COPY(cur, nx); }
    OP("rec_list 最后一页", { char q[96]; PN_FMT(q, "{\"limit\":10,\"cursor\":\"%s\"}", cur); cJSON *r = t_get(f, "rec_list", q); CHECK(t_len(r, "items") > 0); CHECK_STR(pn_js(r, "next", ""), ""); cJSON_Delete(r); });
    STEP("打开记录页、滑到底", { fake_in(f, PN_IN_GO, PN_PG_RECORDS, 0, NULL); for (int i = 0; i < 30; i++) { fake_in(f, PN_IN_SCROLL_END, PN_PG_RECORDS, 0, ""); fake_run(f, 20); } });
    STEP("打开存储页", { fake_in(f, PN_IN_GO, PN_PG_STORAGE, 0, NULL); fake_run(f, 3000); });
    STEP("每天校准一次", { lib_disk_up(f->c); fake_run(f, 5000); });
    STEP("跨一天", fake_run(f, 86400000));
    clock_t t0 = clock(); fake_reboot(f); printf("    %-28s 开机连读索引共 %.1f 毫秒\n", "重启", (double)(clock() - t0) * 1e3 / CLOCKS_PER_SEC); f->sv.linked = false;
    STEP("重启后扫盘", fake_run(f, 10000));
    CHECK(pn_lib_find(f->c, "r261001-0000-0000") != NULL); CHECK_STR(pn_lib_find(f->c, "r261001-0000-0000")->title, "改名");
    STEP("格式化后 300 条一起改", { f->sv.linked = true; RPC_OK(f, "fs_format", "{}"); fake_answer(f, true); fake_run(f, 30000); });
    size_t b = 0, bs; for (int k = 0; k < LIB_SHARDS; k++) { char p[PN_S_URL]; PN_FMT(p, "lib/i%02d.json", k); if (fake_fs_get(f, PN_VOL_DATA, p, &bs)) b += bs; } printf("    索引一共占片内 %zu KB（%d 个文件）\n", b / 1024, LIB_SHARDS);
    printf("    一条 %zu 字节，一片 %zu 字节，整个 reclib 状态 %zu KB\n", sizeof(lib_rec_t), sizeof(lib_rec_t) * LIB_SHARD, sizeof(reclib_t) / 1024);
    fake_free(f);
}

PN_MAIN()
