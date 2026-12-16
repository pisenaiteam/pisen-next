/* 和真的录音模块（core/src/rec）一起走：录、传、放、删、断电、盘坏、连电脑、清空。
 * 别的测试里录音是假的，两边的约定对不对，要在这里才看得出来 */
#include "lib_t.h"

#define PK 60                                          /* 一包多少毫秒 */

static char g_q[512];
#define Q(...) (PN_FMT(g_q, __VA_ARGS__), g_q)
static char g_id[PN_S_ID];
static const char *start(fake_t *f, const char *title) { CHECK_INT(pn_rec_start(f->c, title, NULL, PNE_VIA_KEY), PN_OK); fake_settle(f); PN_COPY(g_id, pn_rec_id(f->c)); CHECK(g_id[0]); return g_id; }
static int mic_n(fake_t *f) { return (int)f->mic[PN_MIC_REC].n; }
static int stop(fake_t *f) { int n = mic_n(f); CHECK_INT(pn_rec_stop(f->c, PNE_REC_END_USER), PN_OK); return n; }
static const pn_m_rec_t *rec(fake_t *f, const char *id) { return pn_lib_find(f->c, id); }
static bool sd(fake_t *f, const char *path) { return fake_fs_has(f, PN_VOL_SD, path); }
/* 这场的状态告诉过手机几次「存好了」 */
static int told_saved(fake_t *f, const char *id) { int k = 0; const cJSON *p; for (int i = 0; (p = fake_push(f, "rec_evt", i)) != NULL; i++) { const cJSON *r = t_at(p, "rec"); k += !strcmp(pn_js(r, "id", ""), id) && !strcmp(pn_js(r, "state", ""), "saved"); } return k; }

/* 照手机那样把一场取下来：列段表、读文件、核对校验、拆出每一包，和麦克风给的比。返回一共几包 */
static int fetch(fake_t *f, const char *id, uint32_t seq, bool ack)
{
    cJSON *a = t_get(f, "rec_get", Q("{\"id\":\"%s\"}", id)); const cJSON *s; int n = 0, bad = 0; uint32_t at = 0; static ogg_rd_t o;
    cJSON_ArrayForEach(s, t_at(a, "segs")) {
        int k = (int)pn_jn(s, "n", 0); pn_xfer_file_t x; char name[16]; PN_FMT(name, "seg_%04d", k); CHECK_INT(fake_xfer_path(f, PNE_XFER_SRC_REC, id, name, &x), PN_OK);
        size_t z; const uint8_t *d = fake_fs_get(f, PN_VOL_SD, x.path, &z); if (!d) { PN_FAIL_("第 %d 段没有文件", k); continue; }
        CHECK_INT((int)pn_jn(s, "bytes", 0), (int)z); CHECK((uint32_t)pn_jn(s, "crc32", 0) == pn_crc32(0, d, z)); CHECK_INT((int)pn_jn(s, "t0_ms", -1), (int)at);
        uint8_t p[1500], w[256]; int g; ogg_open(&o, d, (uint32_t)z); while ((g = ogg_next(&o, p, sizeof p)) > 0) { size_t m = fake_pkt(seq + (uint32_t)n, PN_MIC_REC, w); bad += (size_t)g != m || memcmp(p, w, m); n++; at += (uint32_t)ogg_pkt_ms(p, g); }
        if (ack) RPC_OK(f, "rec_ack", Q("{\"id\":\"%s\",\"seg\":%d,\"crc32\":%u}", id, k, (unsigned)pn_crc32(0, d, z)));
    }
    cJSON_Delete(a); CHECK_INT(bad, 0); CHECK_INT((int)at, n * PK);
    return n;
}
static void tidy(fake_t *f) { fake_run(f, 70000); CHECK(!pn_rec_on(f->c)); CHECK(pn_rec_idle(f->c)); CHECK_INT(f->open_files, 0); CHECK_INT(f->sv.n_settling, 0); CHECK_INT(f->sv.n_no_sleep, 0); CHECK_INT(f->sv.n_fast, 0); CHECK(!f->mounted[PN_VOL_SD]); }

/* 卡锁死：什么都打不开，只有断电重来才好（heal_at = 第几次重挂以后好）。文件接口要在开机前换 */
static pn_fs_port_t g_fs; static bool g_stuck; static int g_mounts, g_heal_at;
static pn_file_t *x_open(void *ctx, pn_vol_t v, const char *p, pn_omode_t m) { return g_stuck && v == PN_VOL_SD ? NULL : fake_fs_port.open(ctx, v, p, m); }
static int x_stat(void *ctx, pn_vol_t v, const char *p, pn_stat_t *st) { return g_stuck && v == PN_VOL_SD ? PN_E_IO : fake_fs_port.stat_(ctx, v, p, st); }
static int x_list(void *ctx, pn_vol_t v, const char *p, pn_dir_cb_t cb, void *u) { return g_stuck && v == PN_VOL_SD ? PN_E_IO : fake_fs_port.list(ctx, v, p, cb, u); }
static int x_rename(void *ctx, pn_vol_t v, const char *a, const char *b) { return g_stuck && v == PN_VOL_SD ? PN_E_IO : fake_fs_port.rename_(ctx, v, a, b); }
static int x_mount(void *ctx, pn_vol_t v) { if (v == PN_VOL_SD && ++g_mounts >= g_heal_at) g_stuck = false; return fake_fs_port.mount(ctx, v); }
static fake_t *x_boot(void) { g_fs = fake_fs_port; g_fs.open = x_open; g_fs.stat_ = x_stat; g_fs.list = x_list; g_fs.rename_ = x_rename; g_fs.mount = x_mount; g_stuck = false; g_mounts = 0; g_heal_at = 0; fake_t *f = t_boot_fs(&g_fs); fake_run(f, 2000); fake_push_clear(f); return f; }
static void jam(int heal_after) { g_stuck = true; g_mounts = 0; g_heal_at = heal_after; }

/* ==================== 平常的一场 ==================== */

PN_TEST(record_send_play_delete)
{
    fake_t *f = x_boot(); char id[PN_S_ID], d[PN_S_URL]; PN_COPY(id, start(f, "产品评审")); pn_rec_dir(d, id); fake_run(f, 90000); CHECK_INT(pn_rec_mark(f->c), PN_OK); fake_run(f, 35000);
    /* 录着的时候：已经在列表里，封好的段手机可以先取走 */
    const pn_m_rec_t *r = rec(f, id); REQUIRE(r); CHECK_INT(r->state, PNE_REC_STATE_RECORDING); CHECK_INT(r->segs, 2); CHECK_INT(fake_push_n(f, "rec_seg"), 2); CHECK_INT(fetch(f, id, 0, true), 2000); CHECK_INT(rec(f, id)->acked, 2);
    fake_in(f, PN_IN_GO, PN_PG_RECORDS, 0, NULL); fake_run(f, 100); CHECK_HAS(fake_m(f)->records.rows[0].sub, "录音中"); CHECK_INT(told_saved(f, id), 0); RPC_ERR(f, "rec_remove", Q("{\"id\":\"%s\"}", id), "recording");
    /* 停：存好了只说一次，时长、段数、标记都对 */
    const int n = stop(f); fake_run(f, 8000); r = rec(f, id); CHECK_INT(r->state, PNE_REC_STATE_SAVED); CHECK_INT(r->segs, 3); CHECK_INT(r->dur_ms, n * PK); CHECK_INT(r->marks, 1); CHECK_INT(r->end, PNE_REC_END_USER); CHECK_STR(r->title, "产品评审"); CHECK_INT(told_saved(f, id), 1); CHECK_INT(r->audio, PNE_AUDIO_WHERE_CLIP);
    CHECK_INT(fetch(f, id, 0, true), n); CHECK_INT(rec(f, id)->audio, PNE_AUDIO_WHERE_BOTH); cJSON *a = t_get(f, "rec_get", Q("{\"id\":\"%s\"}", id)); CHECK_INT(t_len(a, "marks"), 1); CHECK((int)pn_jn(t_i(a, "marks", 0), "ms", 0) >= 89000); cJSON_Delete(a);
    /* 在背夹上听：从头到尾一包不少 */
    fake_in(f, PN_IN_GO, PN_PG_RECORD, 0, id); fake_in(f, PN_IN_REC_PLAY, 1, 0, id); fake_run(f, 1000); CHECK(f->play.on); CHECK(fake_m(f)->record.playing); fake_run(f, n * PK + 1000); CHECK(!f->play.on); CHECK_INT(f->play.pkts, n); CHECK_INT(f->play.lost, 0);
    /* 重启、断着电：都还在 */
    fake_run(f, 40000); fake_push_clear(f); fake_reboot(f); fake_run(f, 8000); r = rec(f, id); REQUIRE(r); CHECK_INT(r->state, PNE_REC_STATE_SAVED); CHECK_INT(r->acked, 3); CHECK(!r->recovered); CHECK_INT(told_saved(f, id), 0); CHECK_INT(fetch(f, id, 0, false), n);
    /* 正放着又要录：先停下放音，录完再听 */
    fake_in(f, PN_IN_GO, PN_PG_RECORD, 0, id); fake_in(f, PN_IN_REC_PLAY, 1, 0, id); fake_run(f, 3000); CHECK(f->play.on); char id2[PN_S_ID]; PN_COPY(id2, start(f, NULL)); CHECK(!f->play.on); fake_run(f, 20000); const int n2 = stop(f); fake_run(f, 8000); CHECK_INT(fetch(f, id2, 0, false), n2);
    /* 删、还原、彻底删 */
    RPC_OK(f, "rec_remove", Q("{\"id\":\"%s\"}", id)); fake_run(f, 2000); CHECK(!rec(f, id)); CHECK(!sd(f, d)); CHECK_INT(lib_restore(f->c, id), PN_OK); fake_run(f, 2000); CHECK_INT(fetch(f, id, 0, false), n); RPC_OK(f, "rec_remove", Q("{\"id\":\"%s\",\"hard\":true}", id)); fake_run(f, 2000); CHECK(!sd(f, d)); CHECK_INT(fake_fs_count(f, PN_VOL_SD, "trash"), 0); CHECK(rec(f, id2));
    tidy(f); fake_free(f);
}

/* ==================== 断电 ==================== */

PN_TEST(power_cut_while_recording)
{
    static const int AT[] = { 4000, 12345, 59900, 60300, 75000, 121000 };
    for (size_t i = 0; i < PN_ARRAY_LEN(AT); i++) for (int cut = 0; cut < 2; cut++) {
        fake_t *f = x_boot(); char id[PN_S_ID]; PN_COPY(id, start(f, "断在半路")); fake_run(f, AT[i]); const int n = mic_n(f), segs = AT[i] / 60000; if (segs) { fetch(f, id, 0, true); fake_run(f, 1000); }          /* 0.8 秒内断电，确认会忘掉：手机看见 acked 少了会再确认一次 */
        fake_push_clear(f); fake_power_cut(f, cut ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); fake_run(f, 10000);
        const pn_m_rec_t *r = rec(f, id);
        if (AT[i] < 5000) {                            /* 写进盘的还不到 3 秒：rec 不留，列表里、盘上都不该剩 */
            CHECK(!r); CHECK_INT(lib(f->c)->n + lib(f->c)->n_tr, 0); CHECK_INT(sd(f, "rec/202611") ? fake_fs_count(f, PN_VOL_SD, "rec/202611") : 0, 0); CHECK_INT(told_saved(f, id), 0); RPC_ERR(f, "rec_get", Q("{\"id\":\"%s\"}", id), "not_found");
            tidy(f); fake_free(f); continue;
        }
        REQUIRE(r);
        CHECK_INT(r->state, PNE_REC_STATE_SAVED); CHECK(r->recovered); CHECK_INT(r->end, PNE_REC_END_POWER_LOSS); CHECK_STR(r->title, "断在半路"); CHECK_INT(r->acked, segs); CHECK_INT(lib(f->c)->n, 1);
        int got = fetch(f, id, 0, false); if (got * PK < n * PK - 2600) { pn_fails++; printf("  断在 %d 毫秒：只剩 %d 毫秒\n", n * PK, got * PK); } CHECK_INT(r->dur_ms, got * PK); CHECK_INT(told_saved(f, id), 1);
        fake_run(f, 120000); CHECK_INT(told_saved(f, id), 1); CHECK_INT(rec(f, id)->dur_ms, got * PK);                        /* 一分钟后那道「没收好当断电」的保险不会再来一遍 */
        tidy(f); fake_free(f);
    }
}

/* ==================== 盘坏 ==================== */

/* 录着卡锁死，断电重来就好：录音不停，一包不丢 */
PN_TEST(card_jams_while_recording)
{
    for (int heal = 1; heal <= 3; heal++) {
        fake_t *f = x_boot(); char id[PN_S_ID]; PN_COPY(id, start(f, NULL)); fake_run(f, 30000); jam(heal); fake_run(f, 45000);
        CHECK(!g_stuck); CHECK(pn_rec_on(f->c)); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK); CHECK(fake_trace_n(f, PN_T_STORE_REMOUNT) >= 1); fake_run(f, 30000);
        const int n = stop(f); fake_run(f, 8000); CHECK_INT(rec(f, id)->state, PNE_REC_STATE_SAVED); CHECK_INT(fetch(f, id, 0, false), n); CHECK_INT(told_saved(f, id), 1); CHECK_INT(f->sv.n_card, 0);
        tidy(f); fake_free(f);
    }
}

/* 停下时卡锁死着，过一阵才好：没存好之前不说存好了，也不当它断过电；好了以后一包不少、只说一次 */
PN_TEST(stopped_while_card_is_jammed)
{
    fake_t *f = x_boot(); char id[PN_S_ID]; PN_COPY(id, start(f, NULL)); fake_run(f, 70000); jam(1000); fake_run(f, 5000); const int n = stop(f); fake_run(f, 20000);
    for (int i = 0; i < 5; i++) { fake_run(f, 10000); CHECK_INT(rec(f, id)->state, PNE_REC_STATE_RECORDING); CHECK_INT(told_saved(f, id), 0); }
    CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_FAULT); g_heal_at = 0; fake_run(f, 35000);             /* 停了 70 秒。rec 满两分钟就放弃内存里的，fsman 得赶在前面再试 */
 CHECK(!g_stuck); CHECK_INT(rec(f, id)->state, PNE_REC_STATE_SAVED); CHECK_INT(rec(f, id)->dur_ms, n * PK); CHECK_INT(fetch(f, id, 0, false), n); CHECK_INT(told_saved(f, id), 1); CHECK_INT(pn_fs(f->c)->err[0], 0);
    tidy(f); fake_free(f);
}

/* ==================== 抢盘 ==================== */

PN_TEST(one_at_a_time)
{
    fake_t *f = x_boot(); fake_cap(f, PN_CAP_USB_DRIVE, true); f->usb_attached = true; char id[PN_S_ID]; PN_COPY(id, start(f, NULL)); fake_run(f, 10000);
    RPC_ERR(f, "usb_drive", "{\"on\":true}", "recording"); RPC_ERR(f, "fs_format", "{}", "recording"); RPC_ERR(f, "fs_check", "{\"repair\":true}", "recording"); CHECK(!f->sv.confirm_on); const int n = stop(f); fake_run(f, 8000); CHECK_INT(fetch(f, id, 0, false), n);
    /* 交给电脑以后不让录，说清楚为什么；收回来马上能录 */
    RPC_OK(f, "usb_drive", "{\"on\":true}"); fake_answer(f, true); fake_run(f, 3000); CHECK(f->usb_drive); CHECK(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY) < 0); CHECK(!f->mic[PN_MIC_REC].on); char why[PN_S_HEAD]; CHECK(!pn_fs_can_rec(f->c, why, sizeof why)); CHECK_HAS(why, "电脑");
    RPC_OK(f, "usb_drive", "{\"on\":false}"); fake_run(f, 1000); CHECK(!f->usb_drive); PN_COPY(id, start(f, NULL)); fake_run(f, 10000); const int k = stop(f); fake_run(f, 8000); CHECK_INT(fetch(f, id, 0, false), k);
    tidy(f); fake_free(f);
}

/* 录着的时候清空（解绑、恢复出厂）：两边都收手，盘上、片内什么都不留，之后照常能用 */
PN_TEST(wiped_while_recording)
{
    for (int how = 0; how < 3; how++) {
        fake_t *f = x_boot(); start(f, "绝密"); fake_run(f, 70000); if (how == 1) f->lane[PN_LANE_SD].hold = true; if (how == 2) { stop(f); fake_settle(f); }
        f->sv.wiping = true; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_run(f, 2000); CHECK(!pn_rec_on(f->c)); f->lane[PN_LANE_SD].hold = false; fake_run(f, 20000); CHECK_INT(f->sv.n_settling, 0); f->sv.wiping = false;
        CHECK_INT(lib(f->c)->n + lib(f->c)->n_tr, 0); CHECK_INT(sd(f, "rec") ? fake_fs_count(f, PN_VOL_SD, "rec") : 0, 0); CHECK(!fake_fs_has(f, PN_VOL_DATA, "lib/i00.json"));
        char id[PN_S_ID]; PN_COPY(id, start(f, NULL)); fake_run(f, 10000); const int n = stop(f); fake_run(f, 8000); CHECK_INT(lib(f->c)->n, 1); CHECK_INT(fetch(f, id, 0, false), n);
        tidy(f); fake_free(f);
    }
}

PN_TEST(fifty_takes)
{
    fake_t *f = x_boot();
    for (int i = 0; i < 50; i++) { start(f, NULL); fake_run(f, 4000 + i * 131); stop(f); fake_run(f, i % 3 ? 300 : 7000); if (i % 5 == 0) RPC_OK(f, "rec_remove", Q("{\"id\":\"%s\"}", g_id)); fake_push_clear(f); }
    tidy(f); CHECK_INT(lib(f->c)->n, 40); CHECK_INT(lib(f->c)->n_tr, 10); CHECK_INT(fake_fs_count(f, PN_VOL_SD, "rec/202611"), 40); CHECK_INT(fake_fs_count(f, PN_VOL_SD, "trash"), 10);
    fake_reboot(f); fake_run(f, 8000); CHECK_INT(lib(f->c)->n, 40); for (int i = 0; i < lib(f->c)->n; i++) { const pn_m_rec_t *r = &lib(f->c)->e[lib(f->c)->ord[i]].r; CHECK_INT(r->state, PNE_REC_STATE_SAVED); CHECK(!r->recovered); }
    fake_free(f);
}

PN_MAIN()
