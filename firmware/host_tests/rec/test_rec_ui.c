/* test_rec_ui.c —— 听记的三页、字幕、手机看音量、录音时来电话 */
#include "rec_test.h"

#define DT   PN_LIM_OPUS_FRAME_MS
#define M(f) fake_m(f)
#define UI(f) (rec_of((f)->c)->t_ui.on)

static char g_id[PN_S_ID];
static const char *start(fake_t *f) { CHECK_INT(pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY), PN_OK); fake_settle(f); PN_COPY(g_id, pn_rec_id(f->c)); return g_id; }
static void screen(fake_t *f, pn_screen_t m) { f->sv.screen = m; bus(f, PN_BUS_SCREEN, m); }
static void link_(fake_t *f, bool on) { f->sv.linked = on; bus(f, PN_BUS_SESSION, on); }

/* ==================== 入口 ==================== */

PN_TEST(meet)
{
    fake_t *f = rig();
    pn_go(f->c, PN_PG_MEET, NULL); fake_settle(f);
    CHECK_STR(M(f)->meet.left, "还能录约 31 小时"); CHECK(!M(f)->meet.low); CHECK(!M(f)->meet.blocked); CHECK_STR(M(f)->meet.why, ""); CHECK(!M(f)->meet.has_last); CHECK_STR(M(f)->meet.btn, "开始录音");
    f->sv.fs.free_min = 120; bus(f, PN_BUS_FS, 0); CHECK(!M(f)->meet.low); CHECK_STR(M(f)->meet.left, "还能录约 2 小时");
    f->sv.fs.free_min = 119; bus(f, PN_BUS_FS, 0); CHECK(M(f)->meet.low); CHECK_STR(M(f)->meet.left, "还能录约 1 小时 59 分");
    f->sv.fs.free_min = 4; bus(f, PN_BUS_FS, 0); CHECK(M(f)->meet.blocked); CHECK_STR(M(f)->meet.why, "存不下了"); CHECK_STR(M(f)->meet.left, "还能录约 4 分钟");
    f->sv.fs.st = PNE_FS_STATE_NONE; bus(f, PN_BUS_FS, 0); CHECK_STR(M(f)->meet.left, "录音盘不可用"); CHECK(M(f)->meet.blocked); CHECK(!M(f)->meet.low);
    f->sv.fs.st = PNE_FS_STATE_OK; f->sv.fs.free_min = 1860; bus(f, PN_BUS_FS, 0); CHECK(!M(f)->meet.blocked);
    f->sv.batt = 2; bus(f, PN_BUS_BATT, 2); CHECK_STR(M(f)->meet.why, "电量太低，先充一会儿再录"); f->sv.batt = 80; bus(f, PN_BUS_BATT, 80);
    /* 左键、点屏都能开；开了就去录音页 */
    CHECK(fake_gesture(f, PN_G_LEFT, 0)); CHECK(pn_rec_on(f->c)); CHECK_INT(M(f)->nav.page, PN_PG_REC); CHECK_INT(f->sv.trace[0].a, 1);
    fake_run(f, 75000);
    pn_go(f->c, PN_PG_MEET, NULL); fake_settle(f); CHECK_STR(M(f)->meet.btn, "回到录音"); CHECK(!M(f)->meet.blocked); CHECK(!M(f)->meet.has_last);          /* 正在录的不算「上一场」 */
    fake_in(f, PN_IN_REC_START, 0, 0, NULL); CHECK_INT(M(f)->nav.page, PN_PG_REC);
    fake_in(f, PN_IN_REC_STOP, 0, 0, NULL); CHECK(!pn_rec_on(f->c)); fake_run(f, 8000);
    pn_go(f->c, PN_PG_MEET, NULL); fake_settle(f); REQUIRE(M(f)->meet.has_last);
    const pn_row_vm_t *w = &M(f)->meet.last; CHECK_STR(w->title, "录音 11-26 14:05"); CHECK_STR(w->badge, "纪"); CHECK_HAS(w->sub, "14:05 · 1 分钟"); CHECK_STR(w->id, f->sv.rec[0].id); CHECK_INT(w->kind, PN_ROW_NAV);
    fake_in(f, PN_IN_REC_START, 0, 0, NULL); CHECK(pn_rec_on(f->c)); fake_in(f, PN_IN_REC_STOP, 0, 0, NULL);
    /* 没开成的原因，离开这一页就不再说 */
    pn_home(f->c, PN_SHEET_MID); f->mic_fail = 1; pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY); fake_settle(f); CHECK_STR(M(f)->meet.why, "麦克风打不开，再试一次"); CHECK(!M(f)->meet.blocked);
    pn_home(f->c, PN_SHEET_MID); fake_settle(f); pn_go(f->c, PN_PG_MEET, NULL); fake_settle(f); CHECK_STR(M(f)->meet.why, "");
    CHECK(!fake_gesture(f, PN_G_RIGHT, 0)); CHECK(!fake_gesture(f, PN_G_HOLD_LEFT, 1500));
    fake_free(f);
}

/* ==================== 录音中 ==================== */

PN_TEST(rec_page)
{
    fake_t *f = rig(); f->sv.set.caption = false;
    start(f); CHECK(UI(f)); CHECK_STR(M(f)->rec.title, "录音 11-26 14:05");
    for (int i = 0; i < PN_WAVE_N; i++) CHECK_INT(M(f)->rec.wave[i], 0);
    f->mic_db = -30; fake_run(f, 500); CHECK_INT(M(f)->rec.wave[PN_WAVE_N - 1], 62); CHECK_INT(M(f)->rec.wave[PN_WAVE_N - 5], 62); CHECK_INT(M(f)->rec.wave[PN_WAVE_N - 6], 0);       /* 100 毫秒一格，新的在右边 */
    f->mic_db = -80; fake_run(f, 100); CHECK_INT(M(f)->rec.wave[PN_WAVE_N - 1], 0); f->mic_db = -3; fake_run(f, 100); CHECK_INT(M(f)->rec.wave[PN_WAVE_N - 1], 100);
    fake_run(f, 9900 - 700); CHECK_STR(M(f)->rec.clock, "00:09"); fake_run(f, 300); CHECK_STR(M(f)->rec.clock, "00:10"); CHECK_STR(M(f)->rec.count, "0 处重点 · 0 条备注");
    fake_run(f, 20); CHECK(fake_gesture(f, PN_G_LEFT, 0)); CHECK_INT(M(f)->rec.n_dots, 1); const int ms = (int)rec_of(f->c)->cur->dot[0].ms; CHECK_INT(M(f)->rec.dots[0].permille, ms * 1000 / 60000); CHECK(!M(f)->rec.dots[0].note);
    fake_run(f, 1000); fake_in(f, PN_IN_REC_MARK, 0, 0, NULL); CHECK_INT(M(f)->rec.n_marks, 2); pn_rec_note(f->c, 5000, 0, "x"); fake_settle(f); CHECK_INT(M(f)->rec.n_notes, 1); CHECK_STR(M(f)->rec.count, "2 处重点 · 1 条备注"); CHECK(M(f)->rec.dots[2].note);
    fake_run(f, 100000 - 11100); const uint32_t now = pn_rec_ms(f->c); CHECK_INT(M(f)->rec.now_permille, 800); CHECK_INT(M(f)->rec.dots[0].permille, (uint64_t)ms * 1000 / (now + now / 4));  /* 右边总留四分之一空白 */
    for (int i = 0; i < 50; i++) { fake_run(f, 120); pn_rec_mark(f->c); } fake_settle(f); CHECK_INT(M(f)->rec.n_dots, 40); CHECK_INT(M(f)->rec.n_marks, 52); CHECK(M(f)->rec.dots[39].permille > 780);
    /* 没人看就不刷 */
    const uint32_t rev = M(f)->rec.rev; pn_home(f->c, PN_SHEET_MID); fake_settle(f); CHECK(!UI(f)); fake_run(f, 5000); CHECK_INT(M(f)->rec.rev, rev);
    pn_go(f->c, PN_PG_REC, NULL); fake_settle(f); CHECK(UI(f)); screen(f, PN_SCR_AOD); CHECK(!UI(f)); screen(f, PN_SCR_DIM); CHECK(UI(f)); screen(f, PN_SCR_OFF); CHECK(!UI(f)); screen(f, PN_SCR_ON); CHECK(UI(f));
    fake_run(f, 3600000 - 130000); CHECK_STR(M(f)->rec.warn, ""); CHECK_HAS(M(f)->rec.clock, "59:");
    fake_run(f, 60000); CHECK_HAS(M(f)->rec.clock, "1:00:");
    link_(f, false); CHECK_STR(M(f)->rec.caption, "离线录音中，连上后转写"); link_(f, true); CHECK_STR(M(f)->rec.caption, "");
    /* 录音中去听记页、从别处回来，都不影响录 */
    CHECK(pn_rec_on(f->c)); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 70000); clean(f); CHECK(!UI(f));
    /* 没在录的时候进录音页：去听记页 */
    pn_go(f->c, PN_PG_REC, NULL); fake_settle(f); CHECK_INT(M(f)->nav.page, PN_PG_MEET);
    fake_free(f);
}

/* 黑着屏开录：不点亮，也不换页；屏亮了再去录音页。黑着屏结束：点亮，让人看到存好了 */
PN_TEST(in_the_dark)
{
    fake_t *f = rig(); screen(f, PN_SCR_OFF); const int wake = f->sv.n_wake;
    start(f); fake_run(f, 10000); CHECK_INT(f->sv.n_wake, wake); CHECK_INT(M(f)->nav.page, f->sv.nav[f->sv.n_nav - 1].p); CHECK(M(f)->nav.page != PN_PG_REC); CHECK(!UI(f)); CHECK_INT(f->sv.led[PN_LED_REC], PN_LED_BREATH);
    screen(f, PN_SCR_ON); CHECK_INT(M(f)->nav.page, PN_PG_REC); CHECK(UI(f));
    screen(f, PN_SCR_AOD); pn_rec_stop(f->c, PNE_REC_END_USER); fake_settle(f); CHECK_INT(f->sv.n_wake, wake + 1); CHECK_INT(M(f)->nav.page, PN_PG_MINUTES);
    fake_run(f, 8000);
    /* 没等亮就停了：亮了以后不该再跳去录音页 */
    pn_home(f->c, PN_SHEET_MID); screen(f, PN_SCR_OFF); start(f); fake_run(f, 4000); RPC_OK(f, "rec_ctl", "{\"do\":\"stop\"}"); CHECK_INT(f->sv.n_wake, wake + 1); screen(f, PN_SCR_ON); CHECK_INT(M(f)->nav.page, PN_PG_HOME);
    /* 黑着屏没开成：亮起来说 */
    screen(f, PN_SCR_OFF); f->mic_fail = 1; pn_rec_start(f->c, NULL, NULL, PNE_VIA_KEY); fake_settle(f); CHECK_INT(f->sv.n_wake, wake + 2); CHECK_STR(M(f)->meet.why, "麦克风打不开，再试一次");
    /* 正被别的页占着（配对、亮名片）：照录，不抢屏 */
    screen(f, PN_SCR_ON); f->sv.no_popup = true; pn_go(f->c, PN_PG_SHOWCARD, NULL); start(f); CHECK(pn_rec_on(f->c)); CHECK_INT(M(f)->nav.page, PN_PG_SHOWCARD); fake_run(f, 4000); pn_rec_stop(f->c, PNE_REC_END_USER); fake_settle(f); CHECK_INT(M(f)->nav.page, PN_PG_SHOWCARD);
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* ==================== 刚录完 ==================== */

static void sum3(fake_t *f, int todos, int added)
{
    memset(&f->sv.sum, 0, sizeof f->sv.sum); f->sv.has_sum = true;
    f->sv.sum.n_lines = 3; PN_COPY(f->sv.sum.lines[0], "第一句"); PN_COPY(f->sv.sum.lines[1], "第二句"); PN_COPY(f->sv.sum.lines[2], "第三句");
    f->sv.sum.pages = 1; f->sv.sum.n_utt = 8; f->sv.sum.n_todos = (uint8_t)todos;
    for (int i = 0; i < todos; i++) { f->sv.sum.todos[i].idx = (uint8_t)i; f->sv.sum.todos[i].added = i < added; }
}
static void changed(fake_t *f, const char *id) { pn_bus(f->c, PN_BUS_REC_CHANGED, 0, id); fake_settle(f); }

PN_TEST(minutes)
{
    fake_t *f = rig(); const char *id = start(f); fake_run(f, 183060); pn_rec_mark(f->c); fake_run(f, 100); pn_rec_mark(f->c); fake_run(f, 200);
    fake_in(f, PN_IN_REC_STOP, 0, 0, NULL);
    const pn_minutes_vm_t *v = &M(f)->minutes;
    CHECK_INT(M(f)->nav.page, PN_PG_MINUTES); CHECK_STR(v->id, id); CHECK_STR(v->kicker, "纪要 · 03:03 · ★ 2"); CHECK_STR(v->title, "录音 11-26 14:05"); CHECK(v->busy); CHECK_STR(v->busy_text, "正在整理…");
    CHECK_INT(v->undo_permille, 1000); CHECK_STR(v->done.label, "完成"); CHECK(v->done.on); CHECK_STR(v->todos.label, ""); CHECK_STR(v->full, ""); CHECK(UI(f));
    fake_run(f, 2500); CHECK(v->undo_permille >= 500 && v->undo_permille < 520);           /* 一百毫秒刷一次，最多晚一格 */
    fake_run(f, 2600); CHECK_INT(v->undo_permille, 0); CHECK_STR(v->busy_text, "正在整理…");
    fake_run(f, 3100); CHECK_STR(v->busy_text, "整理好了会告诉你，先去忙"); CHECK(v->busy); fake_run(f, 200); CHECK(!UI(f));                         /* 没有在动的了，不再刷 */
    /* 来了：一句一句出 */
    sum3(f, 3, 0); changed(f, id); CHECK(UI(f)); CHECK(!v->busy); CHECK_STR(v->title, "录音 11-26 14:05 · 三句话"); CHECK_INT(v->n_lines, 1); CHECK_STR(v->lines[0], "第一句");
    fake_run(f, 500); CHECK_INT(v->n_lines, 2); fake_run(f, 400); CHECK_INT(v->n_lines, 3); CHECK_STR(v->lines[2], "第三句"); fake_run(f, 200); CHECK(!UI(f));
    CHECK_STR(v->full, "看全文 · 8 句"); CHECK_STR(v->todos.label, "转成待办 · 3"); CHECK(v->todos.on);
    changed(f, "别的"); changed(f, id); CHECK_INT(v->n_lines, 3);               /* 再来一次通知不会从头出 */
    f->sv.sum.todos[0].added = true; changed(f, id); CHECK_STR(v->todos.label, "转成待办 · 2");
    CHECK(fake_gesture(f, PN_G_LEFT, 0)); CHECK_INT(f->sv.n_todos_add, 1); CHECK_INT(M(f)->nav.page, PN_PG_AGENDA);
    fake_free(f);
}

PN_TEST(minutes_buttons)
{
    fake_t *f = rig(); const char *id = start(f); fake_run(f, 10000); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 9000); const pn_minutes_vm_t *v = &M(f)->minutes;
    CHECK_STR(v->kicker, "纪要 · 00:09");              /* 没标过重点，不写 ★ */
    sum3(f, 2, 0); changed(f, id); CHECK_INT(v->n_lines, 1);
    fake_in(f, PN_IN_TOUCH, 100, 100, NULL); CHECK_INT(v->n_lines, 3);         /* 点一下都出来 */
    sum3(f, 0, 0); changed(f, id); CHECK_STR(v->todos.label, "看全文"); CHECK(v->todos.on); fake_gesture(f, PN_G_LEFT, 0); CHECK_INT(M(f)->nav.page, PN_PG_TEXT); CHECK_STR(pn_page_arg(f->c), id); CHECK_INT(f->sv.n_todos_add, 0);
    pn_back(f->c); fake_settle(f); CHECK_INT(M(f)->nav.page, PN_PG_MINUTES); CHECK_INT(v->n_lines, 3);       /* 看完全文回来，不用重新出 */
    sum3(f, 2, 2); changed(f, id); CHECK_STR(v->todos.label, "看全文");        /* 都转过了 */
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(M(f)->nav.page, PN_PG_HOME);
    /* 从别处进来看一场旧的：中间看过别的，字重新一句句出 */
    pn_go(f->c, PN_PG_MINUTES, "r261126-0000-dead"); fake_settle(f); CHECK_STR(v->title, "这条记录不在了"); pn_home(f->c, PN_SHEET_MID);
    pn_go(f->c, PN_PG_MINUTES, id); fake_settle(f); CHECK_STR(v->id, id); CHECK_INT(v->undo_permille, 0); CHECK_INT(v->n_lines, 1); CHECK(fake_gesture(f, PN_G_LEFT, 0)); CHECK_INT(v->n_lines, 3); CHECK_INT(M(f)->nav.page, PN_PG_MINUTES);      /* 字没出完时，主按钮先把字出完 */
    f->sv.sum.pages = 0; f->sv.sum.n_utt = 0; changed(f, id); CHECK_STR(v->full, ""); CHECK(!v->todos.on);
    f->sv.sum.pages = 2; changed(f, id); CHECK_STR(v->full, "看全文");
    sum3(f, 2, 0); changed(f, id); fake_in(f, PN_IN_REC_TODOS, 0, 0, NULL); CHECK_INT(f->sv.n_todos_add, 1); CHECK_INT(M(f)->nav.page, PN_PG_AGENDA);
    /* 不在这一页、上面有弹层时，这些意图不归我 */
    const int adds = f->sv.n_todos_add; fake_in(f, PN_IN_REC_TODOS, 0, 0, NULL); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(f->sv.n_todos_add, adds); CHECK_INT(M(f)->nav.page, PN_PG_AGENDA);
    /* 编号没有这一条 */
    f->sv.has_sum = false; pn_go(f->c, PN_PG_MINUTES, "r261126-0000-dead"); fake_settle(f); CHECK_STR(v->title, "这条记录不在了"); CHECK_STR(v->id, ""); CHECK(v->done.on); CHECK(fake_gesture(f, PN_G_LEFT, 0)); CHECK_INT(M(f)->nav.page, PN_PG_HOME);
    fake_free(f);
}

PN_TEST(minutes_waiting)
{
    fake_t *f = rig(); const char *id = start(f); fake_run(f, 10000); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000); const pn_minutes_vm_t *v = &M(f)->minutes; pn_m_rec_t *r = &f->sv.rec[0]; CHECK_STR(r->id, id);
    link_(f, false); CHECK_STR(v->busy_text, "连上手机后继续"); CHECK(!v->busy); link_(f, true); CHECK_STR(v->busy_text, "正在整理…"); CHECK(v->busy);
    f->sv.set.cloud_ok = false; bus(f, PN_BUS_SETTINGS, 0); CHECK_STR(v->busy_text, "等你在手机上同意把录音发去转写"); CHECK(!v->busy); f->sv.set.cloud_ok = true; bus(f, PN_BUS_SETTINGS, 0);
    r->state = PNE_REC_STATE_TRANSCRIBING; changed(f, id); CHECK_STR(v->busy_text, "正在整理…");
    r->state = PNE_REC_STATE_FAILED; changed(f, id); CHECK_STR(v->busy_text, "没整理成，原声在"); CHECK(!v->busy);
    PN_COPY(r->err, "notConfigured"); r->has |= PN_M_REC_HAS_ERR; changed(f, id); CHECK_STR(v->busy_text, "填好语音服务后能整理，原声已存好"); CHECK(!v->busy);
    f->sv.n_rec = 0; changed(f, id); CHECK_STR(v->title, "这条记录不在了");     /* 看着看着被手机删了 */
    fake_free(f);
}

/* ==================== 字幕 ==================== */

static void cap_put(fake_t *f, const char *id, const char *text, const char *final, const char *want)
{
    char j[1024]; PN_FMT(j, "{\"id\":\"%s\",\"text\":\"%s\",\"final\":%s}", id, text, final);
    const char *e; cJSON *r = fake_rpc(f, "caption_put", j, &e); CHECK_STR(e, want); cJSON_Delete(r);
}
#define CAP(f) ((f)->sv.voice[PN_MIC_LISTEN].on)

PN_TEST(caption)
{
    fake_t *f = rig(); cap_put(f, "r1", "x", "false", "not_found");
    const char *id = start(f); CHECK(CAP(f)); const cJSON *p = fake_push(f, "ai_begin", 0); REQUIRE(p); CHECK_STR(jstr(p, "kind"), "caption"); CHECK_STR(jstr(p, "rec_id"), id);
    CHECK_STR(M(f)->rec.caption, ""); cap_put(f, id, "大家好", "false", "ok"); CHECK_STR(M(f)->rec.caption, "大家好"); cap_put(f, id, "大家好，我们开始", "true", "ok"); CHECK_STR(M(f)->rec.caption, "大家好，我们开始");
    cap_put(f, "r261126-0000-dead", "别的场", "false", "not_found"); CHECK_STR(M(f)->rec.caption, "大家好，我们开始");
    fake_run(f, 7000); CHECK_STR(M(f)->rec.caption, "大家好，我们开始"); fake_run(f, 1400); CHECK_STR(M(f)->rec.caption, "");           /* 8 秒没新的就收掉 */
    RPC_ERR(f, "caption_put", "{\"id\":\"x\"}", "bad_field:text"); RPC_ERR(f, "caption_put", "{\"id\":\"x\",\"text\":\"a\"}", "bad_field:final"); RPC_ERR(f, "caption_put", "{\"text\":\"a\",\"final\":true}", "bad_field:id");
    char big[700]; memset(big, 'a', 600); big[600] = 0; cap_put(f, id, big, "false", "ok"); CHECK_INT(strlen(M(f)->rec.caption), PN_S_LINE - 1);          /* 太长的截住，不越界 */
    /* 断线就停，连上再开一次 */
    cap_put(f, id, "话说一半", "false", "ok"); link_(f, false); CHECK(!CAP(f)); CHECK(f->sv.voice_cancelled); CHECK_STR(M(f)->rec.caption, "离线录音中，连上后转写"); link_(f, true); CHECK(CAP(f)); CHECK_INT(fake_push_n(f, "ai_begin"), 2); CHECK_STR(M(f)->rec.caption, "");
    /* 设置关了、电量低了 */
    f->sv.set.caption = false; bus(f, PN_BUS_SETTINGS, 0); CHECK(!CAP(f)); f->sv.set.caption = true; bus(f, PN_BUS_SETTINGS, 0); CHECK(CAP(f));
    f->sv.set.cloud_ok = false; bus(f, PN_BUS_SETTINGS, 0); CHECK(!CAP(f)); cap_put(f, id, "还在路上的", "false", "ok"); CHECK_STR(M(f)->rec.caption, ""); f->sv.set.cloud_ok = true; bus(f, PN_BUS_SETTINGS, 0); CHECK(CAP(f));
    f->sv.batt = 9; bus(f, PN_BUS_BATT, 9); CHECK(!CAP(f)); CHECK_STR(M(f)->rec.warn, "电量 9%，字幕先关了"); f->sv.batt = 11; bus(f, PN_BUS_BATT, 11); CHECK(!CAP(f)); f->sv.batt = 12; bus(f, PN_BUS_BATT, 12); CHECK(CAP(f)); CHECK_STR(M(f)->rec.warn, "");
    f->sv.batt = 8; f->sv.ext_power = true; bus(f, PN_BUS_BATT, 8); CHECK(CAP(f)); f->sv.batt = 80; f->sv.ext_power = false;
    /* 手机没有边说边出字的服务：这一场不再开，下一场再试 */
    cap_put(f, id, "", "true", "ok"); CHECK(!CAP(f)); CHECK(f->sv.voice_cancelled); fake_run(f, 20000); link_(f, false); link_(f, true); CHECK(!CAP(f));
    pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000); fake_in(f, PN_IN_UNDO, 0, 0, NULL); CHECK(pn_rec_on(f->c)); CHECK(!CAP(f)); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 6000);   /* 撤销接着录还是这一场 */
    start(f); CHECK(CAP(f)); const int ends = f->sv.n_voice_end; pn_rec_stop(f->c, PNE_REC_END_USER); CHECK(!CAP(f)); CHECK_INT(f->sv.n_voice_end, ends + 1); fake_run(f, 2000);
    /* 没同意、没连：一声不吭，录音照录 */
    f->sv.set.cloud_ok = false; const int opens = f->sv.n_voice_open; start(f); fake_run(f, 12000); CHECK_INT(f->sv.n_voice_open, opens); CHECK(pn_rec_on(f->c)); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 2000); f->sv.set.cloud_ok = true;
    /* 那路麦被占着（正在听电话）：过 5 秒再试，录音不受影响 */
    f->sv.voice_fail = PN_E_STATE; start(f); fake_run(f, 3000); CHECK(!CAP(f)); f->sv.voice_fail = 0; fake_run(f, 2500); CHECK(CAP(f)); pn_rec_stop(f->c, PNE_REC_END_USER);
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* ==================== 手机在看：每秒报一次音量 ==================== */

PN_TEST(watch)
{
    fake_t *f = rig(); RPC_ERR(f, "rec_watch", "{}", "bad_field:on"); RPC_ERR(f, "rec_watch", "{\"on\":\"yes\"}", "bad_field:on");
    RPC_OK(f, "rec_watch", "{\"on\":true}"); fake_run(f, 3000); CHECK_INT(fake_push_n(f, "rec_level"), 0);      /* 没在录 */
    const char *id = start(f); f->mic_db = -25; fake_run(f, 5000); CHECK_INT(fake_push_n(f, "rec_level"), 5);
    const cJSON *p = fake_push(f, "rec_level", -1); CHECK_STR(jstr(p, "id"), id); CHECK_INT(jnum(p, "db"), -25); CHECK(jnum(p, "ms") > 4900 && jnum(p, "ms") <= 5000);
    RPC_OK(f, "rec_watch", "{\"on\":false}"); fake_run(f, 3000); CHECK_INT(fake_push_n(f, "rec_level"), 5);
    RPC_OK(f, "rec_watch", "{\"on\":true}"); fake_run(f, 2000); CHECK_INT(fake_push_n(f, "rec_level"), 7);
    link_(f, false); fake_run(f, 2000); link_(f, true); fake_run(f, 3000); CHECK_INT(fake_push_n(f, "rec_level"), 7);                          /* 断过线，手机要重新说 */
    RPC_OK(f, "rec_watch", "{\"on\":true}"); fake_run(f, 1000); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 3000); CHECK_INT(fake_push_n(f, "rec_level"), 8); CHECK(!rec_of(f->c)->t_level.on);
    fake_free(f);
}

/* ==================== 录音时来电话 ==================== */

PN_TEST(call_not_answered)
{
    fake_t *f = rig(); const char *id = start(f); fake_run(f, 10020);
    f->sv.call_on = true; bus(f, PN_BUS_CALL, 1); CHECK(pn_rec_on(f->c)); CHECK(mic_on_(f)); fake_run(f, 2000); bus(f, PN_BUS_CALL, 1); fake_run(f, 8000); f->sv.call_on = false; bus(f, PN_BUS_CALL, 0);          /* 同一通只记一笔 */
    fake_run(f, 5000); f->sv.call_on = true; bus(f, PN_BUS_CALL, 1); fake_run(f, 5000); f->sv.call_on = false; bus(f, PN_BUS_CALL, 0);
    const int n = mic_n(f); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000);
    tape_t *t = tape_ok(f, id, n); CHECK_INT(t->n_mark, 2); CHECK_INT(t->mark[0].kind, PNE_MARK_KIND_CALL); CHECK_INT(t->mark[0].ms, 10020); CHECK_INT(t->meta.marks, 0); CHECK_INT(t->n_seg, 1);
    CHECK_STR(jstr(cJSON_GetObjectItem(fake_push(f, "rec_mark", 0), "mark"), "kind"), "call");
    fake_run(f, 70000); clean(f);
    fake_free(f);
}

/* 本人接了（安卓才知道）：停下，挂了接着录，还是同一场 */
PN_TEST(call_answered)
{
    fake_t *f = rig(); const char *id = start(f); fake_run(f, 10000);
    f->sv.call_on = true; bus(f, PN_BUS_CALL, 1); fake_run(f, 3000); const int n1 = mic_n(f); bus(f, PN_BUS_CALL_TALK, 1);
    CHECK(pn_rec_on(f->c)); CHECK(!mic_on_(f)); CHECK(!CAP(f)); CHECK_STR(M(f)->rec.warn, "正在通话，先停着，挂了接着录"); const uint32_t ms = pn_rec_ms(f->c); CHECK_INT(ms, n1 * DT); fake_run(f, 60000); CHECK_INT(pn_rec_ms(f->c), ms); CHECK_INT(M(f)->rec.wave[PN_WAVE_N - 1], 0); CHECK(!rec_of(f->c)->t_pump.on);
    pn_rec_mark(f->c); CHECK(!mic_on_(f));
    bus(f, PN_BUS_CALL_TALK, 0); CHECK(mic_on_(f)); CHECK(CAP(f)); CHECK_STR(M(f)->rec.warn, ""); bus(f, PN_BUS_CALL_TALK, 0); f->sv.call_on = false; bus(f, PN_BUS_CALL, 0); CHECK(pn_rec_ms(f->c) >= ms);
    fake_run(f, 8000); const int n2 = mic_n(f);
    /* 第二通：挂断的消息没来，只说没有通话了，也得接着录 */
    f->sv.call_on = true; bus(f, PN_BUS_CALL, 1); bus(f, PN_BUS_CALL_TALK, 1); CHECK(!mic_on_(f)); fake_run(f, 5000); f->sv.call_on = false; bus(f, PN_BUS_CALL, 0); CHECK(mic_on_(f)); fake_run(f, 6000); const int n3 = mic_n(f);
    /* 第三通：没挂就停了录音 */
    f->sv.call_on = true; bus(f, PN_BUS_CALL, 1); bus(f, PN_BUS_CALL_TALK, 1); fake_run(f, 2000); pn_rec_stop(f->c, PNE_REC_END_USER); fake_run(f, 1000); bus(f, PN_BUS_CALL_TALK, 0); CHECK(!mic_on_(f));
    tape_t *t = tape_ok(f, id, -1); CHECK_INT(t->n, n1 + n2 + n3); same(t, 0, n1, 0); same(t, n1, n2, 0); same(t, n1 + n2, n3, 0); CHECK_INT(t->n_seg, 3);
    static const uint8_t WANT[] = { PNE_MARK_KIND_CALL, PNE_MARK_KIND_PAUSE, PNE_MARK_KIND_MARK, PNE_MARK_KIND_RESUME, PNE_MARK_KIND_CALL, PNE_MARK_KIND_PAUSE, PNE_MARK_KIND_RESUME, PNE_MARK_KIND_CALL, PNE_MARK_KIND_PAUSE };
    CHECK_INT(t->n_mark, PN_ARRAY_LEN(WANT)); for (int i = 0; i < t->n_mark && i < (int)PN_ARRAY_LEN(WANT); i++) CHECK_INT(t->mark[i].kind, WANT[i]);
    f->sv.call_on = false; fake_run(f, 70000); clean(f);
    fake_free(f);
}

PN_MAIN()
