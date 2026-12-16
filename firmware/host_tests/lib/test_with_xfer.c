/* 和真的录音（rec/）、真的文件收发（xfer/）一起走：手机按 docs/02 §7 把声音、正文取走，中间断线、删记录、清空、盘坏 */
#include "lib_t.h"

static char g_q[512];
#define Q(...) (PN_FMT(g_q, __VA_ARGS__), g_q)

/* ---------- 手机这一头 ---------- */

typedef struct { int x, seen; uint32_t size, got, acked, crc; uint8_t *d; } dl_t;         /* seen：看到第几帧了 */
/* 打开一个文件，返回错误名，"ok" = 开了。d->d 里是已经收到的，接着传时留着 */
static const char *dl_open(fake_t *f, dl_t *d, const char *src, const char *id, const char *file, uint32_t off)
{
    const char *e; f->sv.room = 0; d->seen = f->sv.n_bulk; cJSON *r = fake_rpc(f, "file_open", Q("{\"src\":\"%s\",\"id\":\"%s\",\"file\":\"%s\",\"off\":%u}", src, id, file, (unsigned)off), &e);
    if (!strcmp(e, "ok")) { d->x = (int)pn_jn(r, "xfer", 0); d->size = (uint32_t)pn_jn(r, "size", 0); d->got = d->acked = off; d->crc = 0; d->d = realloc(d->d, d->size + 1); }
    cJSON_Delete(r); return e;
}
static void dl_free(dl_t *d) { free(d->d); memset(d, 0, sizeof *d); }
/* 收到 stop 为止。每收半个窗口确认一次。返回收齐了没有 */
static bool dl_run(fake_t *f, dl_t *d, uint32_t stop)
{
    const char *e;
    for (int idle = 0; d->got < PN_MIN(d->size, stop) && idle < 20; ) {
        int n0 = d->seen; fake_bulk_room(f, 60); fake_run(f, 5);          /* 一次最多 60 帧：假平台只记得住最近 64 帧 */
        for (; d->seen < f->sv.n_bulk; d->seen++) {
            pn_fhdr_t h; int i = d->seen % 64; const uint8_t *b = f->sv.bulk[i].d; uint32_t n = (uint32_t)f->sv.bulk[i].n - PN_FRAME_HDR;
            if (!pn_fhdr_get(b, n + PN_FRAME_HDR, &h) || h.magic != PN_MAGIC_FILE || h.id != d->x || (h.seq | (uint32_t)h.total << 16) != d->got || d->got + n > d->size) continue;
            memcpy(d->d + d->got, b + PN_FRAME_HDR, n); d->crc = pn_crc32(d->crc, b + PN_FRAME_HDR, n); d->got += n;
        }
        if (d->got - d->acked >= PN_LIM_XFER_WINDOW / 2 || d->got == d->size) { cJSON_Delete(fake_rpc(f, "xfer_ack", Q("{\"xfer\":%d,\"off\":%u,\"crc32\":%u}", d->x, (unsigned)d->got, (unsigned)d->crc), &e)); d->acked = d->got; }
        if (d->seen == n0) { idle++; fake_run(f, 100); } else idle = 0;
    }
    f->sv.room = 0; return d->got == d->size;
}
/* 整个取下来，和盘上的、内存里的逐字节比 */
static void grab(fake_t *f, const char *src, const char *id, const char *file, const void *want, size_t n)
{
    dl_t d = { 0 }; const char *e = dl_open(f, &d, src, id, file, 0); CHECK_STR(e, "ok");
    if (!strcmp(e, "ok")) { CHECK_INT(d.size, n); CHECK(dl_run(f, &d, UINT32_MAX)); CHECK_MEM(d.d, want, n); const cJSON *p = fake_push(f, "xfer_end", -1); CHECK(p && pn_jb(p, "ok", false)); }
    dl_free(&d);
}
static const void *file(fake_t *f, const char *id, const char *name, size_t *n) { char d[PN_S_URL], p[PN_S_URL * 2]; pn_rec_dir(d, id); PN_FMT(p, "%s/%s", d, name); const void *b = fake_fs_get(f, PN_VOL_SD, p, n); CHECK(b != NULL); if (!b) *n = 0; return b; }
/* 手机收到一段：取声音、核对段表里的校验、确认 */
static void take(fake_t *f, const char *id, int seg)
{
    char name[24]; size_t n; PN_FMT(name, "seg_%04d.opus", seg); const void *b = file(f, id, name, &n); PN_FMT(name, "seg_%04d", seg); grab(f, "rec", id, name, b, n);
    RPC_OK(f, "rec_ack", Q("{\"id\":\"%s\",\"seg\":%d,\"crc32\":%u}", id, seg, (unsigned)pn_crc32(0, b, n)));
}
static void clean(fake_t *f) { f->sv.room = 1000000; fake_run(f, 70000); CHECK(!pn_xfer_busy(f->c)); CHECK_INT(f->open_files, 0); CHECK_INT(f->sv.n_settling, 0); CHECK_INT(f->sv.n_no_sleep, 0); CHECK_INT(f->sv.n_fast, 0); CHECK(!f->mounted[PN_VOL_SD]); fake_free(f); }
static const pn_m_rec_t *rec(fake_t *f, const char *id) { return pn_lib_find(f->c, id); }
static void record(fake_t *f, char id[PN_S_ID], int ms) { CHECK_INT(pn_rec_start(f->c, "周会", NULL, PNE_VIA_KEY), PN_OK); fake_run(f, ms); pn_copy(id, pn_rec_id(f->c), PN_S_ID); }
static void stop(fake_t *f) { CHECK_INT(pn_rec_stop(f->c, PNE_REC_END_USER), PN_OK); fake_run(f, 8000); }

/* ==================== 取声音 ==================== */

PN_TEST(phone_takes_a_meeting)
{
    fake_t *f = t_boot(); char id[PN_S_ID]; size_t n; record(f, id, 70000);
    /* 录着的时候就取：一边写第二段一边读第一段 */
    REQUIRE(fake_push_n(f, "rec_seg") == 1); take(f, id, 1); CHECK_INT(rec(f, id)->acked, 1); CHECK(pn_rec_on(f->c)); pn_rec_mark(f->c); fake_run(f, 60000); take(f, id, 2); fake_run(f, 5000); stop(f);
    CHECK_INT(rec(f, id)->segs, 3); take(f, id, 3); CHECK_INT(rec(f, id)->audio, PNE_AUDIO_WHERE_BOTH);
    const void *b = file(f, id, "index.jsonl", &n); grab(f, "rec", id, "index", b, n); b = file(f, id, "marks.jsonl", &n); grab(f, "rec", id, "marks", b, n);
    /* 放进最近删除以后照样能取（手机上点「恢复」之前想听一下） */
    size_t k; const void *s1 = file(f, id, "seg_0001.opus", &k); uint8_t *keep = malloc(k); memcpy(keep, s1, k); RPC_OK(f, "rec_remove", Q("{\"id\":\"%s\"}", id)); fake_run(f, 2000); grab(f, "trash", id, "seg_0001", keep, k); free(keep);
    dl_t d = { 0 }; CHECK_STR(dl_open(f, &d, "rec", id, "seg_0001", 0), "not_found"); CHECK_STR(dl_open(f, &d, "trash", id, "seg_0009", 0), "not_found"); CHECK_STR(dl_open(f, &d, "trash", id, "../../sys/vol.json", 0), "bad_field:file"); dl_free(&d);
    clean(f);
}

PN_TEST(memo_and_call_text)
{
    fake_t *f = t_boot(); pn_m_rec_t m = { .kind = PNE_REC_KIND_MEMO, .start = T0, .clock = true }, p = { .kind = PNE_REC_KIND_CALL, .start = T0 - 60, .clock = true }; static const char A[] = "周五前把报价发给王经理", B[] = "对方说下周二上午送货，要先打电话。";
    CHECK_INT(pn_lib_add(f->c, &m, A), PN_OK); CHECK_INT(pn_lib_add(f->c, &p, B), PN_OK); fake_run(f, 2000); grab(f, "memo", m.id, "", A, strlen(A)); grab(f, "call", p.id, "", B, strlen(B));
    dl_t d = { 0 }; CHECK_STR(dl_open(f, &d, "memo", "m-none", "", 0), "not_found"); CHECK_STR(dl_open(f, &d, "rec", m.id, "seg_0001", 0), "not_found"); dl_free(&d);
    clean(f);
}

/* 断了线，连回来从断的地方接着要 */
PN_TEST(resume_after_drop)
{
    fake_t *f = t_boot(); char id[PN_S_ID]; size_t n; record(f, id, 70000); stop(f); const void *b = file(f, id, "seg_0001.opus", &n); CHECK(n > 120000);
    dl_t d = { 0 }; CHECK_STR(dl_open(f, &d, "rec", id, "seg_0001", 0), "ok"); CHECK(!dl_run(f, &d, 90000)); CHECK(pn_xfer_busy(f->c)); uint32_t at = d.got;
    f->sv.linked = false; pn_bus(f->c, PN_BUS_SESSION, 0, NULL); fake_run(f, 2000); CHECK(!pn_xfer_busy(f->c)); f->sv.linked = true; pn_bus(f->c, PN_BUS_SESSION, 1, NULL); fake_run(f, 1000);
    CHECK_STR(dl_open(f, &d, "rec", id, "seg_0001", at), "ok"); CHECK_INT(d.size, n); CHECK(dl_run(f, &d, UINT32_MAX)); CHECK_MEM(d.d, b, n); dl_free(&d); clean(f);
}

/* ==================== 传到一半 ==================== */

/* xfer 会往前多读 128 KB，一段 170 KB：只收第一口，后面还有没读的 */
#define FIRST 1
/* 传到一半把这条删了、彻底删了：列表里马上没有，盘上的等传完再动，所以正在传的那个不会断在半路 */
PN_TEST(removed_while_sending)
{
    for (int hard = 0; hard < 2; hard++) {
        fake_t *f = t_boot(); char id[PN_S_ID], id2[PN_S_ID]; record(f, id, 70000); stop(f); record(f, id2, 20000); stop(f); dl_t d = { 0 };
        CHECK_STR(dl_open(f, &d, "rec", id, "seg_0001", 0), "ok"); CHECK(!dl_run(f, &d, FIRST)); RPC_OK(f, "rec_remove", Q("{\"id\":\"%s\",\"hard\":%s}", id, hard ? "true" : "false")); fake_run(f, 2000); CHECK(!rec(f, id)); CHECK(dl_run(f, &d, UINT32_MAX));
        const cJSON *p = fake_push(f, "xfer_end", -1); REQUIRE(p); CHECK(pn_jb(p, "ok", false)); fake_run(f, 35000); char dir[PN_S_URL]; pn_rec_dir(dir, id); CHECK(!fake_fs_has(f, PN_VOL_SD, dir)); CHECK_INT(t_fs_n(f, "trash"), !hard);
        CHECK_STR(dl_open(f, &d, "rec", id, "seg_0001", 0), "not_found"); dl_free(&d); CHECK_INT(fake_trace_n(f, PN_T_STORE_ERR), 0); take(f, id2, 1); clean(f);
    }
}

/* 正在传的时候不许清空录音盘、连电脑；问用户的时候才开始传的，用户点了清空就停掉 */
PN_TEST(format_and_sending)
{
    fake_t *f = t_boot(); fake_cap(f, PN_CAP_USB_DRIVE, true); f->usb_attached = true; char id[PN_S_ID]; record(f, id, 70000); stop(f); dl_t d = { 0 }; CHECK_STR(dl_open(f, &d, "rec", id, "seg_0001", 0), "ok"); CHECK(!dl_run(f, &d, FIRST));
    RPC_ERR(f, "fs_format", "{}", "busy"); RPC_ERR(f, "usb_drive", "{\"on\":true}", "busy"); RPC_ERR(f, "fs_check", "{\"repair\":true}", "busy"); CHECK(!f->sv.confirm_on); CHECK(dl_run(f, &d, UINT32_MAX)); fake_run(f, 1000);
    RPC_OK(f, "fs_format", "{}"); CHECK(f->sv.confirm_on); CHECK_STR(dl_open(f, &d, "rec", id, "seg_0002", 0), "ok"); f->sv.room = 2; fake_answer(f, true); fake_run(f, 3000);
    const cJSON *p = fake_push(f, "xfer_end", -1); REQUIRE(p); CHECK(!pn_jb(p, "ok", true)); CHECK_STR(pn_js(p, "err", ""), "cancelled"); p = fake_push(f, "op_done", -1); REQUIRE(p); CHECK_STR(pn_js(p, "op", ""), "fs_format"); CHECK(pn_jb(p, "ok", false));
    CHECK(!pn_xfer_busy(f->c)); CHECK(!fake_fs_has(f, PN_VOL_SD, "rec")); CHECK_INT(rec(f, id)->audio, PNE_AUDIO_WHERE_NONE); CHECK_STR(dl_open(f, &d, "rec", id, "seg_0001", 0), "not_found"); dl_free(&d); clean(f);
}

/* 传着的时候卡锁死：读三次不成就断电重来，手机从断的地方接着要，一个字节不差 */
static pn_fs_port_t g_fs; static bool g_stuck;
static pn_file_t *x_open(void *ctx, pn_vol_t v, const char *p, pn_omode_t m) { return g_stuck && v == PN_VOL_SD ? NULL : fake_fs_port.open(ctx, v, p, m); }
static int x_stat(void *ctx, pn_vol_t v, const char *p, pn_stat_t *st) { return g_stuck && v == PN_VOL_SD ? PN_E_IO : fake_fs_port.stat_(ctx, v, p, st); }
static int x_mount(void *ctx, pn_vol_t v) { if (v == PN_VOL_SD) g_stuck = false; return fake_fs_port.mount(ctx, v); }
PN_TEST(card_jams_while_sending)
{
    g_fs = fake_fs_port; g_fs.open = x_open; g_fs.stat_ = x_stat; g_fs.mount = x_mount; g_stuck = false;
    fake_t *f = t_boot_fs(&g_fs); char id[PN_S_ID]; size_t n; record(f, id, 70000); stop(f); const void *b = file(f, id, "seg_0001.opus", &n); dl_t d = { 0 }; CHECK_STR(dl_open(f, &d, "rec", id, "seg_0001", 0), "ok"); CHECK(!dl_run(f, &d, FIRST)); g_stuck = true;
    int tries = 0; for (bool done = dl_run(f, &d, UINT32_MAX); !done && tries < 8; tries++) { fake_run(f, 1000); uint32_t at = d.got; if (!strcmp(dl_open(f, &d, "rec", id, "seg_0001", at), "ok")) done = dl_run(f, &d, UINT32_MAX); }
    CHECK(tries <= 4); CHECK(!g_stuck); CHECK_INT(d.got, n); CHECK_MEM(d.d, b, n); CHECK_INT(fake_trace_n(f, PN_T_STORE_REMOUNT), 1); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); dl_free(&d); clean(f);
}

PN_MAIN()
