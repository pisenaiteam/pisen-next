/* test_rec.c —— 录音模块：开、停、撤销、标记、写盘、出错、各种收尾、手机的操作。画面在 test_rec_ui.c，断电在 test_crash.c */
#include "rec_test.h"

#define DT   PN_LIM_OPUS_FRAME_MS
#define M(f) fake_m(f)

static char g_id[PN_S_ID];
static const char *now_id(fake_t *f) { PN_COPY(g_id, pn_rec_id(f->c)); return g_id; }
static const pn_m_rec_t *lib_find(fake_t *f, const char *id) { return pn_lib_find(f->c, id); }
/* 最后一条某步的埋点 */
static int trace_last(fake_t *f, uint16_t code) { for (int i = f->sv.n_trace - 1; i >= 0; i--) if (f->sv.trace[i].code == code) return i; return -1; }
#define TRACE(f, code, want_ok, want_a, want_b) do { int i_ = trace_last(f, code); CHECK(i_ >= 0); if (i_ >= 0) { CHECK_INT((f)->sv.trace[i_].ok, want_ok); CHECK_INT((f)->sv.trace[i_].a, want_a); CHECK_INT((f)->sv.trace[i_].b, want_b); } } while (0)

/* ==================== 一场普通的录音 ==================== */

PN_TEST(one_take)
{
    fake_t *f = rig(); const pn_m_rec_t *r;
    CHECK(!pn_rec_on(f->c)); CHECK_STR(pn_rec_id(f->c), ""); CHECK_INT(pn_rec_ms(f->c), 0);
    CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_OK);
    CHECK(pn_rec_on(f->c)); CHECK(mic_on_(f)); CHECK(!pn_rec_idle(f->c));
    CHECK_INT(f->sv.led[PN_LED_REC], PN_LED_BREATH); CHECK_INT(f->sv.fx[PN_HAP_START], 1); CHECK_INT(f->sv.n_no_sleep, 1);
    fake_settle(f);
    CHECK_INT(M(f)->nav.page, PN_PG_REC);
    const char *id = now_id(f);
    CHECK(!strncmp(id, "r261126-1405-", 13)); CHECK_INT(strlen(id), 17);
    fake_run(f, 2500);
    CHECK(!lib_find(f, id));                           /* 满 3 秒才算有这一场 */
    fake_run(f, 7520);
    CHECK(pn_rec_ms(f->c) <= 10020 && pn_rec_ms(f->c) > 9950);                 /* 一包 60 毫秒，差不出一包 */
    r = lib_find(f, id); REQUIRE(r);
    CHECK_INT(r->state, PNE_REC_STATE_RECORDING); CHECK_STR(r->title, "录音 11-26 14:05"); CHECK_INT(r->start, 1795673103); CHECK(r->clock);
    CHECK_INT(pn_rec_mark(f->c), PN_OK);
    CHECK_INT(f->sv.last_fx, PN_HAP_TICK);
    const cJSON *p = fake_push(f, "rec_mark", 0); REQUIRE(p);
    CHECK_STR(jstr(p, "id"), id);
    CHECK_STR(jstr(cJSON_GetObjectItem(p, "mark"), "kind"), "mark");
    const int at = (int)jnum(cJSON_GetObjectItem(p, "mark"), "ms");
    CHECK_INT(at, 10020);
    fake_run(f, 2000);
    CHECK_INT(pn_rec_note(f->c, 10500, 1800, "王总说下周\"定\"价\\格"), PN_OK);
    fake_run(f, 3000);
    const int n = mic_n(f);                            /* 这时候麦一共给了多少包 */
    CHECK_INT(pn_rec_stop(f->c, PNE_REC_END_USER), PN_OK);
    CHECK(!mic_on_(f)); CHECK(!pn_rec_on(f->c));       /* 停了就是停了 */
    CHECK_INT(f->sv.led[PN_LED_REC], PN_LED_OFF); CHECK_INT(f->sv.n_no_sleep, 0); CHECK_INT(f->sv.fx[PN_HAP_DONE], 1);
    CHECK(!pn_rec_idle(f->c)); CHECK_STR(pn_rec_id(f->c), id);                 /* 文件还没收好，这时候说的是收尾的那场 */
    CHECK_INT(pn_rec_stop(f->c, PNE_REC_END_USER), PN_E_NOTFOUND); CHECK_INT(pn_rec_mark(f->c), PN_E_NOTFOUND);
    fake_run(f, 500);
    CHECK(pn_rec_idle(f->c)); CHECK_STR(pn_rec_id(f->c), "");
    tape_t *t = tape_ok(f, id, n);
    CHECK_INT(t->n_seg, 1); CHECK_INT(t->meta.end, PNE_REC_END_USER); CHECK(!t->meta.recovered); CHECK_INT(t->meta.marks, 1); CHECK_INT(t->meta.notes, 1);
    CHECK_STR(t->meta.title, "录音 11-26 14:05"); CHECK_INT(t->meta.kind, PNE_REC_KIND_MEETING);
    CHECK_INT(t->n_mark, 2); CHECK_INT(t->mark[0].ms, at); CHECK_INT(t->mark[0].kind, PNE_MARK_KIND_MARK);
    CHECK_INT(t->mark[1].ms, 10500); CHECK_INT(t->mark[1].kind, PNE_MARK_KIND_NOTE); CHECK_STR(t->mark[1].text, "王总说下周\"定\"价\\格"); CHECK_INT(t->mark_dur[1], 1800);
    r = lib_find(f, id); REQUIRE(r);
    CHECK_INT(r->state, PNE_REC_STATE_SAVED); CHECK_INT(r->dur_ms, n * DT); CHECK_INT(r->segs, 1); CHECK_INT(r->bytes, t->seg[0].bytes); CHECK_INT(r->end, PNE_REC_END_USER);
    CHECK_INT(f->sv.n_seg, 1); CHECK_STR(f->sv.seg[0].id, id); CHECK_INT(f->sv.seg[0].s.crc32, t->seg[0].crc32);
    CHECK_INT(fake_trace_n(f, PN_T_REC_STOP), 0);      /* 还能撤销，不算停稳 */
    TRACE(f, PN_T_REC_START, true, 1, 0); CHECK(f->sv.trace[trace_last(f, PN_T_REC_MIC)].ok); CHECK_INT(fake_trace_n(f, PN_T_REC_ENC), 1); CHECK_INT(fake_trace_n(f, PN_T_REC_DISK), 1);
    TRACE(f, PN_T_REC_SEAL, true, 1, (int)t->seg[0].bytes);
    fake_run(f, 6000);
    TRACE(f, PN_T_REC_STOP, true, n * DT / 1000, 1); TRACE(f, PN_T_AUDIO_DROP, true, 0, n * DT / 1000); CHECK_INT(fake_trace_n(f, PN_T_STORE_SYNC), 1);
    clean(f);
    fake_run(f, 60000);
    CHECK(!rec_of(f->c)->takes);                       /* 备注也不收了，内存都还掉 */
    CHECK_INT(f->sv.n_sd_fault, 0); CHECK_INT(f->n_err, 0);
    fake_free(f);
}

/* 60 秒一段，首尾相接；录着的时候只有一个 .part */
PN_TEST(segments)
{
    fake_t *f = rig(); char dir[PN_S_URL], path[PN_S_URL];
    CHECK_INT(pn_rec_start(f->c, "周会", NULL, PNE_VIA_TOUCH), PN_OK);
    const char *id = now_id(f); pn_rec_dir(dir, id);
    fake_run(f, 65000);
    rec_seg_path(path, dir, 1, "opus"); CHECK(fake_fs_has(f, PN_VOL_SD, path)); rec_seg_path(path, dir, 1, "part"); CHECK(!fake_fs_has(f, PN_VOL_SD, path));
    rec_seg_path(path, dir, 2, "part"); CHECK(fake_fs_has(f, PN_VOL_SD, path));
    CHECK_INT(f->sv.n_seg, 1);                         /* 封好一段就交给 reclib，不用等停 */
    fake_run(f, 85000);
    const int n = mic_n(f);
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000);
    tape_t *t = tape_ok(f, id, n);
    CHECK_INT(t->n_seg, 3); CHECK_INT(t->seg[0].dur_ms, 60000); CHECK_INT(t->seg[1].t0_ms, 60000); CHECK_INT(t->seg[1].dur_ms, 60000); CHECK_INT(t->seg[2].t0_ms, 120000); CHECK_INT(t->seg[2].dur_ms, (n - 2000) * DT);
    CHECK_STR(t->meta.title, "周会"); CHECK_INT(f->sv.n_seg, 3); TRACE(f, PN_T_REC_START, true, 2, 0);
    clean(f);
    fake_free(f);
}

/* 正好在换段的地方停 */
PN_TEST(stop_on_edge)
{
    fake_t *f = rig();
    pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY); const char *id = now_id(f);
    fake_run(f, 60000);
    CHECK_INT(mic_n(f), 1000);
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000);
    tape_t *t = tape_ok(f, id, 1000);
    CHECK_INT(t->n_seg, 1);                            /* 不多出一个空段 */
    clean(f);
    fake_free(f);
}

/* ==================== 按下左键就开始攒 ==================== */

PN_TEST(prebuffer)
{
    fake_t *f = rig();
    fake_run(f, 500);
    const int64_t down = f->now, wall = f->epoch;
    fake_key(f, PN_KEY_LEFT, true);
    CHECK(mic_on_(f)); CHECK(!pn_rec_on(f->c)); CHECK_INT(f->sv.led[PN_LED_REC], PN_LED_OFF);
    fake_run(f, 1300);
    CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_OK);             /* 松手，keys 叫开始 */
    fake_key(f, PN_KEY_LEFT, false);
    CHECK(pn_rec_ms(f->c) >= 1200);                    /* 计时从按下那刻起 */
    const char *id = now_id(f);
    fake_run(f, 8000);
    const int n = mic_n(f);
    CHECK_INT(n, (f->now - down) / DT);                /* 麦一直没关过 */
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000);
    tape_t *t = tape_ok(f, id, n);
    CHECK_INT(t->meta.start, wall / 1000);
    fake_free(f);
}

PN_TEST(prebuffer_dropped)
{
    fake_t *f = rig();
    /* 短按：松手就丢 */
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 300); fake_key(f, PN_KEY_LEFT, false);
    CHECK(mic_on_(f)); fake_run(f, 100); CHECK(!mic_on_(f));
    /* 按太久：满 3 秒算取消 */
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 3050); CHECK(mic_on_(f)); fake_run(f, 100); CHECK(!mic_on_(f)); fake_key(f, PN_KEY_LEFT, false); fake_run(f, 200); CHECK(!mic_on_(f));
    /* 又按了右键：是要关机，不是要录音 */
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 100); fake_key(f, PN_KEY_RIGHT, true); CHECK(!mic_on_(f)); fake_key(f, PN_KEY_RIGHT, false); fake_key(f, PN_KEY_LEFT, false);
    /* 右键不攒 */
    fake_key(f, PN_KEY_RIGHT, true); CHECK(!mic_on_(f)); fake_key(f, PN_KEY_RIGHT, false);
    /* 不能录的时候一下都不开 */
    f->sv.bound = false; fake_key(f, PN_KEY_LEFT, true); CHECK(!mic_on_(f)); fake_key(f, PN_KEY_LEFT, false); f->sv.bound = true;
    f->sv.call_on = true; fake_key(f, PN_KEY_LEFT, true); CHECK(!mic_on_(f)); fake_key(f, PN_KEY_LEFT, false); f->sv.call_on = false;
    f->sv.fs.st = PNE_FS_STATE_NONE; fake_key(f, PN_KEY_LEFT, true); CHECK(!mic_on_(f)); fake_key(f, PN_KEY_LEFT, false); f->sv.fs.st = PNE_FS_STATE_OK;
    /* 熄着屏也攒 */
    f->sv.screen = PN_SCR_OFF; fake_key(f, PN_KEY_LEFT, true); CHECK(mic_on_(f)); fake_run(f, 4000); CHECK(!mic_on_(f)); fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(f->sv.n_rec, 0); CHECK_INT(fake_fs_count(f, PN_VOL_SD, "rec"), 0);
    /* 录着的时候按左键，麦不受影响 */
    f->sv.screen = PN_SCR_ON;
    pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY); fake_run(f, 2000);
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 4000); fake_key(f, PN_KEY_LEFT, false); fake_run(f, 600);
    CHECK(mic_on_(f)); CHECK(pn_rec_on(f->c)); CHECK_INT(pn_rec_ms(f->c), 6600);
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 70000);
    clean(f);
    fake_free(f);
}

/* ==================== 不让开始 ==================== */

static void no_start(fake_t *f, int want, const char *wire, const char *why)
{
    int n = f->sv.n_trace, edge = f->sv.fx[PN_HAP_EDGE];
    CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), want); fake_settle(f);
    CHECK(!pn_rec_on(f->c)); CHECK(!mic_on_(f)); CHECK_INT(f->sv.led[PN_LED_REC], PN_LED_OFF);
    CHECK_INT(f->sv.fx[PN_HAP_EDGE], edge + 1);
    CHECK_INT(f->sv.trace[n].code, PN_T_REC_START); CHECK(!f->sv.trace[n].ok); CHECK_INT(f->sv.trace[n].a, want);
    if (why) { CHECK_INT(M(f)->nav.page, PN_PG_MEET); CHECK(M(f)->meet.blocked); CHECK_STR(M(f)->meet.why, why); }
    RPC_ERR(f, "rec_ctl", "{\"do\":\"start\"}", wire);
    CHECK_INT(f->sv.fx[PN_HAP_EDGE], edge + 1);        /* 手机叫的，背夹不振、不换页 */
    pn_home(f->c, PN_SHEET_MID); fake_settle(f);
}

PN_TEST(not_allowed)
{
    fake_t *f = rig();
    f->sv.bound = false; no_start(f, PN_E_STATE, "not_bound", "先绑定手机，才能录音"); f->sv.bound = true;
    f->sv.wiping = true; no_start(f, PN_E_STATE, "busy", NULL); f->sv.wiping = false;
    f->sv.onboarding = true; no_start(f, PN_E_STATE, "busy", "先把设置走完再录"); f->sv.onboarding = false;
    f->sv.ota_on = true; no_start(f, PN_E_STATE, "busy", "正在升级，升完再录"); f->sv.ota_on = false;
    f->sv.diag_on = true; no_start(f, PN_E_STATE, "busy", "正在自检，做完再录"); f->sv.diag_on = false;
    f->sv.call_on = true; no_start(f, PN_E_STATE, "in_call", "正在通话，挂了再录"); f->sv.call_on = false;
    f->sv.batt = 4; no_start(f, PN_E_STATE, "low_batt", "电量太低，先充一会儿再录");
    f->sv.ext_power = true; CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_OK); fake_run(f, 1000); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000); f->sv.ext_power = false;       /* 插着电就能录 */
    f->sv.batt = 5; CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_OK); fake_run(f, 1000); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000);
    f->sv.batt = -1; CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_OK); fake_run(f, 1000); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000); f->sv.batt = 80;                     /* 没测到电量不算低 */
    f->sv.fs.st = PNE_FS_STATE_NONE; no_start(f, PN_E_UNSUPPORTED, "no_media", "存不下了");
    f->sv.fs.st = PNE_FS_STATE_FAULT; no_start(f, PN_E_UNSUPPORTED, "no_media", "存不下了");
    f->sv.fs.st = PNE_FS_STATE_USB; no_start(f, PN_E_STATE, "busy", "存不下了");
    f->sv.fs.st = PNE_FS_STATE_OK; f->sv.fs.free_min = 3; no_start(f, PN_E_NOSPACE, "no_space", "存不下了"); f->sv.fs.free_min = 1860;
    CHECK_INT(f->sv.n_rec, 0);
    /* 在配对页上 */
    pn_go(f->c, PN_PG_PAIR, NULL); fake_settle(f);
    CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_E_STATE); CHECK_INT(M(f)->nav.page, PN_PG_PAIR); pn_home(f->c, PN_SHEET_MID);
    /* 已经在录 */
    CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_OK); fake_run(f, 4000); const char *id = now_id(f);
    CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_E_STATE); CHECK_STR(pn_rec_id(f->c), id); CHECK(pn_rec_on(f->c));
    RPC_ERR(f, "rec_ctl", "{\"do\":\"start\"}", "recording");
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 70000);
    clean(f);
    fake_free(f);
}

/* 麦打不开、开了没声音 */
PN_TEST(mic_trouble)
{
    fake_t *f = rig();
    f->mic_fail = 1;
    CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_E_IO); fake_settle(f);
    CHECK(!pn_rec_on(f->c)); CHECK_STR(M(f)->meet.why, "麦克风打不开，再试一次"); TRACE(f, PN_T_REC_MIC, false, PN_E_IO, 0);
    CHECK(!rec_of(f->c)->takes); CHECK_INT(fake_fs_count(f, PN_VOL_SD, "rec"), 0);
    f->mic_fail = 1; fake_key(f, PN_KEY_LEFT, true); CHECK(!mic_on_(f)); fake_run(f, 1200);        /* 攒的时候没开成，松手时再开一次 */
    CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_OK); fake_key(f, PN_KEY_LEFT, false); fake_run(f, 5000); CHECK(pn_rec_on(f->c));
    /* 录到一半没声音了：重开一次，留个 gap */
    f->mic_auto = false; fake_run(f, 3300); CHECK(pn_rec_on(f->c)); CHECK(mic_on_(f)); CHECK_INT(mic_n(f), 0);
    f->mic[PN_MIC_REC].t0 = f->now; f->mic_auto = true; fake_run(f, 5000); CHECK(pn_rec_on(f->c));
    const char *id = now_id(f); const int n2 = mic_n(f);
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000);
    tape_t *t = tape_ok(f, id, -1); CHECK_INT(t->n_mark, 1); CHECK_INT(t->mark[0].kind, PNE_MARK_KIND_GAP); same(t, t->n - n2, n2, 0); same(t, 0, t->n - n2, 0); CHECK_INT(t->mark[0].ms, (t->n - n2) * DT);
    fake_run(f, 6000);
    /* 一直没声音：停下来说清楚 */
    f->mic_auto = false; CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_OK); fake_run(f, 7000);
    CHECK(!pn_rec_on(f->c)); CHECK(!mic_on_(f)); CHECK_INT(M(f)->nav.page, PN_PG_MEET); CHECK_STR(M(f)->meet.why, "麦克风没有声音，没录成"); CHECK_INT(f->sv.n_rec, 1);
    TRACE(f, PN_T_REC_ENC, false, PN_E_TIMEOUT, 0);
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* ==================== 叫什么、几点开始 ==================== */

static pn_m_event_t *ev(fake_t *f, const char *id, const char *title, int from_min, int to_min)
{
    pn_m_event_t *e = &f->sv.ev[f->sv.n_ev++];
    memset(e, 0, sizeof *e);
    PN_COPY(e->id, id); PN_COPY(e->title, title); e->start = f->epoch / 1000 + from_min * 60; e->end = f->epoch / 1000 + to_min * 60;
    return e;
}
static void titled(fake_t *f, const char *title, const char *event, const char *want, const char *want_ev)
{
    CHECK_INT(pn_rec_start(f->c, title, event, PNE_VIA_KEY), PN_OK); fake_run(f, 3500);
    const pn_m_rec_t *r = lib_find(f, pn_rec_id(f->c));
    CHECK(r != NULL);
    if (r) { CHECK_STR(r->title, want); CHECK_STR(r->event_id, want_ev); CHECK_INT(!!(r->has & PN_M_REC_HAS_EVENT_ID), want_ev[0] != 0); }
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 200); f->sv.n_ev = 0; f->sv.n_rec = 0;
}

PN_TEST(titles)
{
    fake_t *f = rig();
    titled(f, NULL, NULL, "录音 11-26 14:05", "");
    titled(f, "", "", "录音 11-26 14:05", "");
    ev(f, "e1", "产品评审", -5, 30); titled(f, NULL, NULL, "产品评审", "e1");                      /* 刚开始的 */
    ev(f, "e1", "产品评审", -50, 10); ev(f, "e2", "周会", 8, 60); titled(f, NULL, NULL, "周会", "e2");   /* 上一个开了很久，下一个马上开始 */
    ev(f, "e1", "产品评审", -50, 10); ev(f, "e2", "周会", 11, 60); titled(f, NULL, NULL, "产品评审", "e1");
    ev(f, "e1", "产品评审", -3, 10); ev(f, "e2", "周会", 2, 60); titled(f, NULL, NULL, "产品评审", "e1");
    ev(f, "e2", "周会", 11, 60); titled(f, NULL, NULL, "录音 11-26 14:05", "");                    /* 11 分钟以后的不算 */
    ev(f, "e1", "产品评审", -5, 30)->cancelled = true; titled(f, NULL, NULL, "录音 11-26 14:05", "");
    ev(f, "e1", "", -5, 30); titled(f, NULL, NULL, "录音 11-26 14:05", "");
    ev(f, "e1", "产品评审", 100, 130); titled(f, NULL, "e1", "产品评审", "e1");                    /* 指名是哪个会 */
    ev(f, "e1", "产品评审", -5, 30); titled(f, "我起的名字", "e1", "我起的名字", "e1");
    ev(f, "e1", "产品评审", -5, 30); titled(f, "我起的名字", NULL, "我起的名字", "");
    ev(f, "e1", "产品评审", -5, 30); titled(f, NULL, "e9", "产品评审", "e1");                      /* 指的会已经没了 */
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* 没对过时：也能录，编号用开机序号；录着的时候对上了，倒推出几点开始的 */
PN_TEST(no_clock)
{
    fake_t *f = fake_new(NULL); char dir[PN_S_URL];
    f->epoch_ok = false; fake_boot(f, PN_BOOT_POWER_ON); fake_run(f, 3000);
    CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_OK); fake_run(f, 5000);
    const char *id = now_id(f); CHECK(!strncmp(id, "r0-7-", 5)); pn_rec_dir(dir, id); CHECK(!strncmp(dir, "rec/000000/", 11));
    const pn_m_rec_t *r = lib_find(f, id); REQUIRE(r); CHECK_STR(r->title, "录音"); CHECK_INT(r->start, 0); CHECK(!r->clock);
    f->epoch_ok = true; fake_time(f, 2026, 12, 16, 9, 30); fake_run(f, 2000);
    r = lib_find(f, id); REQUIRE(r); CHECK_STR(r->title, "录音 12-16 09:29"); CHECK(r->clock); CHECK_STR(pn_rec_id(f->c), id);
    const int64_t want = r->start; CHECK_INT((f->epoch / 1000) - want, 7);
    const int n = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 6000);
    tape_t *t = tape_ok(f, id, n); CHECK_INT(t->meta.start, want); CHECK(t->meta.clock); CHECK_STR(t->meta.title, "录音 12-16 09:29");
    /* 一直没对上的 */
    f->epoch_ok = false; CHECK_INT(pn_rec_start(f->c, "周会", NULL, PNE_VIA_KEY), PN_OK); id = now_id(f); CHECK(!strncmp(id, "r0-7-", 5)); fake_run(f, 5000);
    const int n2 = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 6000);
    t = tape_ok(f, id, n2); CHECK_INT(t->meta.start, 0); CHECK(!t->meta.clock); CHECK_STR(t->meta.title, "周会");
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

PN_TEST(clock_jumps_back)
{
    fake_t *f = rig();
    pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY); const char *id = now_id(f); fake_run(f, 5000);
    const int64_t start = lib_find(f, id)->start;
    fake_time(f, 2026, 11, 24, 3, 0); fake_run(f, 5200);
    CHECK_INT(pn_rec_ms(f->c), 10200); CHECK_INT(M(f)->rec.now_permille, 10200 * 1000 / 60000); CHECK_STR(M(f)->rec.clock, "00:10");
    const int n = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000);
    tape_t *t = tape_ok(f, id, n); CHECK_INT(t->meta.start, start); CHECK_STR(t->meta.title, "录音 11-26 14:05");
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* ==================== 撤销、太短、取消 ==================== */

PN_TEST(undo)
{
    fake_t *f = rig();
    pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY); const char *id = now_id(f);
    fake_run(f, 10200); const int n1 = mic_n(f);
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 3000);
    CHECK_INT(M(f)->nav.page, PN_PG_MINUTES); CHECK(M(f)->minutes.undo_permille > 0 && M(f)->minutes.undo_permille <= 400);
    CHECK_INT(lib_find(f, id)->state, PNE_REC_STATE_SAVED);
    fake_in(f, PN_IN_UNDO, 0, 0, NULL);
    CHECK(pn_rec_on(f->c)); CHECK_STR(pn_rec_id(f->c), id); CHECK_INT(M(f)->nav.page, PN_PG_REC); CHECK_INT(f->sv.led[PN_LED_REC], PN_LED_BREATH);
    const pn_m_rec_t *r = lib_find(f, id); CHECK_INT(r->state, PNE_REC_STATE_RECORDING); CHECK(!(r->has & PN_M_REC_HAS_END));
    CHECK_STR(M(f)->rec.clock, "00:10");               /* 接着走，不从头 */
    CHECK_STR(jstr(cJSON_GetObjectItem(fake_push(f, "rec_mark", 0), "mark"), "kind"), "gap");
    fake_run(f, 8000); const int n2 = mic_n(f);
    pn_rec_stop(f->c, PNE_REC_END_USER);
    /* 文件还没收好就又撤销 */
    fake_in(f, PN_IN_REC_RESUME, 0, 0, NULL); CHECK(pn_rec_on(f->c)); fake_run(f, 4000); const int n3 = mic_n(f);
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 5500);
    fake_in(f, PN_IN_UNDO, 0, 0, NULL); fake_in(f, PN_IN_REC_RESUME, 0, 0, NULL);
    CHECK(!pn_rec_on(f->c)); CHECK_INT(M(f)->minutes.undo_permille, 0);        /* 过了 5 秒 */
    tape_t *t = tape_ok(f, id, -1);
    CHECK_INT(t->n, n1 + n2 + n3); same(t, 0, n1, 0); same(t, n1, n2, 0); same(t, n1 + n2, n3, 0);
    CHECK_INT(t->n_seg, 3); CHECK_INT(t->n_mark, 2); CHECK_INT(t->mark[0].kind, PNE_MARK_KIND_GAP); CHECK_INT(t->mark[0].ms, n1 * DT); CHECK_INT(t->mark[1].ms, (n1 + n2) * DT);
    CHECK_INT(t->meta.marks, 0);                       /* gap 不算标记 */
    CHECK_INT(fake_trace_n(f, PN_T_REC_STOP), 1); TRACE(f, PN_T_REC_STOP, true, t->n * DT / 1000, 3); CHECK_INT(fake_trace_n(f, PN_T_REC_START), 1);
    CHECK_INT(f->sv.n_rec, 1); CHECK_INT(lib_find(f, id)->state, PNE_REC_STATE_SAVED);
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* 撤销期里又开了新的一场：旧的就此定下来 */
PN_TEST(undo_then_new)
{
    fake_t *f = rig(); char a[PN_S_ID], b[PN_S_ID];
    pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY); PN_COPY(a, pn_rec_id(f->c)); fake_run(f, 10000); const int na = mic_n(f);
    pn_rec_stop(f->c, PNE_REC_END_USER);
    CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_OK); PN_COPY(b, pn_rec_id(f->c)); CHECK(strcmp(a, b)); fake_run(f, 10000); const int nb = mic_n(f);
    CHECK_INT(fake_trace_n(f, PN_T_REC_STOP), 1);
    fake_in(f, PN_IN_REC_RESUME, 0, 0, NULL); CHECK_STR(pn_rec_id(f->c), b);
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000);
    tape_ok(f, a, na); tape_ok(f, b, nb);
    /* 撤销时不能录了：说为什么，不丢已经存好的 */
    f->sv.call_on = true; fake_in(f, PN_IN_UNDO, 0, 0, NULL); CHECK(!pn_rec_on(f->c)); CHECK_INT(M(f)->nav.page, PN_PG_MEET); CHECK_STR(M(f)->meet.why, "正在通话，挂了再录"); f->sv.call_on = false;
    f->mic_fail = 1; fake_in(f, PN_IN_REC_RESUME, 0, 0, NULL); CHECK(!pn_rec_on(f->c)); CHECK_INT(f->mic_fail, 0); CHECK_STR(M(f)->meet.why, "麦克风打不开，再试一次");
    tape_ok(f, b, nb);
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

PN_TEST(too_short)
{
    fake_t *f = rig(); char dir[PN_S_URL];
    pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY); pn_rec_dir(dir, pn_rec_id(f->c));
    fake_run(f, 2900);
    CHECK(fake_fs_count(f, PN_VOL_SD, dir) > 0);       /* 已经在写盘了 */
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000);
    CHECK_INT(M(f)->nav.page, PN_PG_MINUTES); CHECK_STR(M(f)->minutes.title, "太短，没存"); CHECK_INT(M(f)->minutes.undo_permille, 0); CHECK(M(f)->minutes.done.on);
    CHECK_INT(fake_fs_count(f, PN_VOL_SD, "rec/202611"), 0);                   /* 目录也不留 */
    CHECK_INT(f->sv.n_rec, 0); TRACE(f, PN_T_REC_CANCEL, true, 0, 0); CHECK_INT(fake_trace_n(f, PN_T_REC_STOP), 0); CHECK_INT(f->sv.fx[PN_HAP_END], 1);
    fake_in(f, PN_IN_UNDO, 0, 0, NULL); CHECK(!pn_rec_on(f->c));
    clean(f);
    /* 一开就停，一包都没有 */
    pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000); clean(f); CHECK_INT(fake_fs_count(f, PN_VOL_SD, "rec/202611"), 0);
    fake_free(f);
}

/* ==================== 手机的操作 ==================== */

PN_TEST(rec_ctl)
{
    fake_t *f = rig(); const char *e; cJSON *r; char dir[PN_S_URL];
    RPC_ERR(f, "rec_ctl", "{}", "bad_field:do"); RPC_ERR(f, "rec_ctl", "{\"do\":\"fly\"}", "bad_field:do"); RPC_ERR(f, "rec_ctl", "{\"do\":7}", "bad_field:do");
    RPC_ERR(f, "rec_ctl", "{\"do\":\"start\",\"title\":9}", "bad_field:title"); RPC_ERR(f, "rec_ctl", "{\"do\":\"start\",\"event_id\":\"../../etc\"}", "bad_field:event_id");
    RPC_ERR(f, "rec_ctl", "{\"do\":\"stop\"}", "not_found"); RPC_ERR(f, "rec_ctl", "{\"do\":\"mark\"}", "not_found"); RPC_ERR(f, "rec_ctl", "{\"do\":\"cancel\"}", "not_found");
    CHECK(!pn_rec_on(f->c));
    const int wake = f->sv.n_wake;
    ev(f, "e1", "产品评审", 100, 130);
    r = fake_rpc(f, "rec_ctl", "{\"do\":\"start\",\"title\":\"和李总过合同\",\"event_id\":\"e1\"}", &e); CHECK_STR(e, "ok"); CHECK_STR(jstr(r, "id"), pn_rec_id(f->c)); CHECK_STR(jstr(r, "state"), "recording"); cJSON_Delete(r);
    const char *id = now_id(f); CHECK_INT(M(f)->nav.page, PN_PG_REC); fake_run(f, 8000);
    CHECK_STR(lib_find(f, id)->title, "和李总过合同"); CHECK_STR(lib_find(f, id)->event_id, "e1"); TRACE(f, PN_T_REC_START, true, 3, 0);
    r = fake_rpc(f, "rec_ctl", "{\"do\":\"mark\"}", &e); CHECK_STR(e, "ok"); CHECK_STR(jstr(r, "id"), id); CHECK_STR(jstr(r, "state"), "recording"); cJSON_Delete(r);
    CHECK_INT(M(f)->rec.n_marks, 1);
    const int n = mic_n(f);
    r = fake_rpc(f, "rec_ctl", "{\"do\":\"stop\"}", &e); CHECK_STR(e, "ok"); CHECK_STR(jstr(r, "id"), id); CHECK_STR(jstr(r, "state"), "saved"); cJSON_Delete(r);
    CHECK(!mic_on_(f)); CHECK_INT(M(f)->nav.page, PN_PG_MINUTES); fake_run(f, 1000); tape_ok(f, id, n);
    CHECK_INT(f->sv.n_wake, wake);                     /* 手机叫停的，不点亮背夹 */
    /* 手机叫停时人在别的页：不拉过去 */
    fake_run(f, 6000); pn_home(f->c, PN_SHEET_MID); RPC_OK(f, "rec_ctl", "{\"do\":\"start\"}"); fake_run(f, 4000); pn_home(f->c, PN_SHEET_MID); RPC_OK(f, "rec_ctl", "{\"do\":\"stop\"}"); CHECK_INT(M(f)->nav.page, PN_PG_HOME);
    fake_run(f, 6000);
    /* 不要了 */
    RPC_OK(f, "rec_ctl", "{\"do\":\"start\"}"); id = now_id(f); pn_rec_dir(dir, id); fake_run(f, 70000); CHECK(fake_fs_count(f, PN_VOL_SD, dir) > 0); CHECK(lib_find(f, id));
    r = fake_rpc(f, "rec_ctl", "{\"do\":\"cancel\"}", &e); CHECK_STR(e, "ok"); CHECK_STR(jstr(r, "id"), id); CHECK_STR(jstr(r, "state"), "deleted"); cJSON_Delete(r);
    CHECK(!mic_on_(f)); fake_run(f, 1000); CHECK(!fake_fs_has(f, PN_VOL_SD, dir)); CHECK_INT(lib_find(f, id)->state, PNE_REC_STATE_DELETED); TRACE(f, PN_T_REC_CANCEL, true, 0, 0);
    fake_in(f, PN_IN_REC_RESUME, 0, 0, NULL); CHECK(!pn_rec_on(f->c));         /* 取消了的找不回来 */
    /* 太短就叫停 */
    RPC_OK(f, "rec_ctl", "{\"do\":\"start\"}"); fake_run(f, 1000); r = fake_rpc(f, "rec_ctl", "{\"do\":\"stop\"}", &e); CHECK_STR(e, "ok"); CHECK_STR(jstr(r, "state"), "deleted"); cJSON_Delete(r); CHECK(M(f)->nav.page != PN_PG_REC);
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* ==================== 标记和备注 ==================== */

PN_TEST(marks)
{
    fake_t *f = rig(); char big[PN_S_LINE * 2];
    pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY); const char *id = now_id(f);
    f->sv.linked = false; bus(f, PN_BUS_SESSION, 0);
    for (int i = 0; i < 250; i++) { fake_run(f, 100); CHECK_INT(pn_rec_mark(f->c), PN_OK); }
    CHECK_INT(fake_push_n(f, "rec_mark"), 0);          /* 没连手机：连上以后 rec_get 会带过去 */
    f->sv.linked = true; bus(f, PN_BUS_SESSION, 1);
    CHECK_INT(rec_of(f->c)->cur->n_dots, PN_MAX_MARKS); CHECK_INT(M(f)->rec.n_marks, 250);
    memset(big, 'a', sizeof big); big[sizeof big - 1] = 0;
    CHECK_INT(pn_rec_note(f->c, 99999999, 0, big), PN_OK);                     /* 离谱的时刻、太长的文字 */
    for (int i = 0; i < 5; i++) pn_rec_mark(f->c);
    fake_settle(f); CHECK_INT(M(f)->rec.n_marks, 250); /* 同一刻按几下算一个 */
    for (int i = 0; i < 300; i++) { fake_run(f, 60); pn_rec_mark(f->c); }
    CHECK_INT(pn_rec_note(f->c, 0, 0, "x"), PN_E_NOSPACE);
    const int edge = f->sv.fx[PN_HAP_TICK]; CHECK_INT(pn_rec_mark(f->c), PN_OK); CHECK_INT(f->sv.fx[PN_HAP_TICK], edge + 1);     /* 满了只振不记 */
    fake_run(f, 3000); const int n = mic_n(f);
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 3000);
    tape_t *t = tape_ok(f, id, n);
    CHECK_INT(t->n_mark, REC_MARKS_MAX); CHECK_INT(t->meta.marks, REC_MARKS_MAX - 1); CHECK_INT(t->meta.notes, 1);
    for (int i = 0; i < t->n_mark; i++) CHECK(t->mark[i].ms <= t->meta.dur_ms);
    CHECK_INT(strlen(t->mark[250].text), PN_S_LINE - 1);
    /* 停了以后一分钟内还收得进备注：说完一句，手机转成字要几秒 */
    fake_run(f, 10000); CHECK(pn_rec_idle(f->c)); CHECK_INT(pn_rec_note(f->c, 1000, 0, "x"), PN_E_NOSPACE);
    fake_run(f, 70000); CHECK_INT(pn_rec_note(f->c, 1000, 0, "x"), PN_E_NOTFOUND); clean(f);
    fake_free(f);
}

PN_TEST(late_note)
{
    fake_t *f = rig();
    pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY); const char *id = now_id(f); fake_run(f, 10000); const int n = mic_n(f);
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 8000); CHECK(pn_rec_idle(f->c)); CHECK_INT(lib_find(f, id)->notes, 0);
    const int stops = fake_trace_n(f, PN_T_REC_STOP);
    CHECK_INT(pn_rec_note(f->c, 9000, 1500, "记得发纪要"), PN_OK); fake_run(f, 1000);
    tape_t *t = tape_ok(f, id, n); CHECK_INT(t->n_mark, 1); CHECK_STR(t->mark[0].text, "记得发纪要"); CHECK_INT(t->meta.notes, 1);
    CHECK_INT(lib_find(f, id)->notes, 1); CHECK_INT(fake_trace_n(f, PN_T_REC_STOP), stops);       /* 停只算一次 */
    CHECK_STR(jstr(cJSON_GetObjectItem(fake_push(f, "rec_mark", -1), "mark"), "text"), "记得发纪要");
    fake_run(f, 60000); clean(f); CHECK(!rec_of(f->c)->takes);
    fake_free(f);
}

PN_MAIN()
