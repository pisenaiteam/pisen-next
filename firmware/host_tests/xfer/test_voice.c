/* 上行语音：攒着、补发、断线、取消、存下来再补、麦打不开、和文件抢路 */
#include "rig.h"

#define TAIL 120                                                          /* 松手以后多录的（pn_voice.c） */

/* ---------- 手机那头：一个流收到的包 ---------- */
typedef struct { uint8_t id; int n, next; bool gap, cut; uint16_t len; uint8_t d[1300]; struct { uint16_t n; uint8_t d[256]; } p[1100]; } ear_t;
static ear_t g_ear[8]; static int g_seen, g_files;
static ear_t *ear(uint8_t id) { for (int i = 0; i < 8; i++) if (g_ear[i].id == id || !g_ear[i].id) { g_ear[i].id = id; return &g_ear[i]; } return &g_ear[7]; }
static void hear(fake_t *f)
{
    if (f->sv.n_bulk - g_seen > 64) fake_bad(f, "帧太多，没来得及看");
    for (; g_seen < f->sv.n_bulk; g_seen++) {
        const uint8_t *d = f->sv.bulk[g_seen % 64].d; const size_t n = f->sv.bulk[g_seen % 64].n; pn_fhdr_t h;
        if (!pn_fhdr_get(d, n, &h)) { fake_bad(f, "帧头不对"); continue; }
        if (h.magic == PN_MAGIC_FILE) { g_files++; continue; }
        ear_t *e = ear(h.id); const uint16_t k = (uint16_t)(n - PN_FRAME_HDR);
        if (h.flags & PN_F_FIRST) { e->len = 0; if (h.seq != (uint16_t)e->next) e->gap = true; }
        if (e->len + k > sizeof e->d) { fake_bad(f, "一包太长"); continue; }
        memcpy(e->d + e->len, d + PN_FRAME_HDR, k); e->len += k;
        if (!(h.flags & PN_F_LAST)) { e->cut = true; continue; }
        if (e->len != h.total) fake_bad(f, "包长对不上：%u，应为 %u", e->len, h.total);
        if (e->n < 1100) { e->p[e->n].n = e->len; memcpy(e->p[e->n].d, e->d, PN_MIN(e->len, 256)); }
        e->n++; e->next = h.seq + 1;
    }
}
static void run(fake_t *f, int64_t ms) { for (int64_t t = 0; t < ms; t += 20) { f->sv.room = PN_MAX(f->sv.room, 60); fake_run(f, PN_MIN(20, ms - t)); hear(f); } }
/* 这个流是不是从采集的第 from 包起、一包不缺的 n 包 */
static bool ear_ok(uint8_t id, int use, uint32_t from, int n)
{
    const ear_t *e = ear(id); uint8_t b[256];
    if (e->n != n || e->gap) { printf("    流 %u：%d 包，应为 %d%s\n", id, e->n, n, e->gap ? "，有断" : ""); return false; }
    for (int i = 0; i < n; i++) { size_t k = fake_pkt(from + (uint32_t)i, use, b); if (k != e->p[i].n || memcmp(b, e->p[i].d, k)) { printf("    流 %u 第 %d 包内容不对\n", id, i); return false; } }
    return true;
}

static fake_t *rig_v(void) { fake_t *f = rig(); fake_fs_put(f, PN_VOL_DATA, "ai/.keep", "", 0); memset(g_ear, 0, sizeof g_ear); g_seen = g_files = 0; f->sv.room = 60; return f; }
static void link_to(fake_t *f, bool on) { f->sv.linked = on; pn_bus(f->c, PN_BUS_SESSION, on, NULL); fake_settle(f); }
static pn_p_ai_begin_t beg(const char *req) { pn_p_ai_begin_t b = { .kind = PNE_VOICE_KIND_ASK }; PN_COPY(b.req_id, req); return b; }
#define QUIET(f) do { CLEAN(f); for (int u_ = 0; u_ < 4; u_++) CHECK(!(f)->mic[u_].on); } while (0)
static int g_done_n, g_done_err; static void *g_done_arg;
static void on_done(pn_core_t *c, void *arg, int err) { g_done_n++; g_done_err = err; g_done_arg = arg; }

PN_TEST(say_a_sentence)
{
    fake_t *f = rig_v(); pn_p_ai_begin_t b = beg("r1");
    const int64_t began = f->epoch;
    int h = pn_voice_open(f->c, PN_MIC_ASK); REQUIRE(h > 0);
    CHECK(f->mic[PN_MIC_ASK].on); CHECK_INT(f->sv.n_fast, 1); CHECK_INT(f->sv.n_no_sleep, 1);
    run(f, 600); CHECK_INT(f->sv.n_bulk, 0);                             /* 还没说可以发 */
    CHECK_INT(pn_voice_ms(f->c, h), 600);
    CHECK_INT(pn_voice_send(f->c, h, &b), PN_OK);                        /* 成功必须正好是 0：字幕那边拿非 0 当失败 */
    CHECK(b.stream > 0); CHECK_INT(b.at, began / 1000);                  /* 说的是开口的时候，不是现在 */
    const cJSON *p = fake_push(f, "ai_begin", 0); REQUIRE(p);
    CHECK_STR(pn_js(p, "req_id", ""), "r1"); CHECK_INT(pn_jn(p, "stream", 0), b.stream); CHECK_INT(pn_jn(p, "at", 0), began / 1000); CHECK_STR(pn_js(p, "kind", ""), "ask");
    hear(f); CHECK(ear_ok(b.stream, PN_MIC_ASK, 0, 10));                 /* 攒着的 10 包一次补齐 */
    run(f, 600); CHECK(ear_ok(b.stream, PN_MIC_ASK, 0, 20));
    CHECK_INT(fake_push_n(f, "ai_end"), 0);
    CHECK_INT(pn_voice_end(f->c, h, false), PN_OK);
    CHECK_INT(pn_voice_ms(f->c, h), 0); CHECK_INT(pn_voice_level(f->c, h), 0);      /* 句柄到此为止 */
    CHECK_INT(pn_voice_end(f->c, h, false), PN_E_STATE);
    CHECK(f->mic[PN_MIC_ASK].on);                                        /* 松手以后再录一小会儿，最后一个字才完整 */
    run(f, 100); CHECK_INT(fake_push_n(f, "ai_end"), 0);
    run(f, 100);
    CHECK(!f->mic[PN_MIC_ASK].on); CHECK(ear_ok(b.stream, PN_MIC_ASK, 0, 22));
    p = fake_push(f, "ai_end", 0); REQUIRE(p);
    CHECK_STR(pn_js(p, "req_id", ""), "r1"); CHECK_INT(pn_jn(p, "ms", 0), 22 * 60); CHECK(!pn_jb(p, "cancelled", false));
    CHECK_INT(fake_push_n(f, "ai_end"), 1); CHECK_INT(fake_trace_n(f, PN_T_PTT_END), 1);
    QUIET(f); fake_free(f);
}

PN_TEST(no_time_yet)
{
    fake_t *f = rig_v(); pn_p_ai_begin_t b = beg("r1");
    f->epoch_ok = false;
    int h = pn_voice_open(f->c, PN_MIC_ASK); b.at = 123; run(f, 300);
    CHECK_INT(pn_voice_send(f->c, h, &b), PN_OK); CHECK_INT(b.at, 0); CHECK_INT(pn_jn(fake_push(f, "ai_begin", 0), "at", -1), 0);      /* 不知道几点就说 0，不许编一个 */
    pn_voice_end(f->c, h, false); run(f, 300); QUIET(f);
    /* 说话时手机把时间往回拨了一天：开口的时候跟着新的算 */
    f->epoch_ok = true; h = pn_voice_open(f->c, PN_MIC_ASK); run(f, 300); f->epoch -= 86400000;
    CHECK_INT(pn_voice_send(f->c, h, &b), PN_OK); CHECK_INT(b.at, (f->epoch - 300) / 1000);
    pn_voice_end(f->c, h, false); run(f, 300); CHECK(ear_ok(b.stream, PN_MIC_ASK, 0, 7)); QUIET(f); fake_free(f);
}

PN_TEST(dropped_and_back_restarts_from_the_first_word)
{
    fake_t *f = rig_v(); pn_p_ai_begin_t b = beg("r1");
    int h = pn_voice_open(f->c, PN_MIC_ASK); CHECK_INT(pn_voice_send(f->c, h, &b), PN_OK);
    const uint8_t s1 = b.stream; run(f, 900); CHECK(ear_ok(s1, PN_MIC_ASK, 0, 15));
    link_to(f, false); run(f, 600);                                      /* 断了还在说 */
    CHECK_INT(pn_voice_send(f->c, h, &b), PN_E_LINK); CHECK_INT(pn_voice_ms(f->c, h), 1500);
    link_to(f, true); run(f, 120); CHECK_INT(ear(s1)->n, 15);            /* 主人没说重发之前一包都不发 */
    CHECK_INT(pn_voice_send(f->c, h, &b), PN_OK); CHECK(b.stream != s1);
    run(f, 300); pn_voice_end(f->c, h, false); run(f, 300);
    CHECK(ear_ok(b.stream, PN_MIC_ASK, 0, 34));                          /* 1920 毫秒 + 120 */
    CHECK_INT(fake_push_n(f, "ai_begin"), 2); CHECK_INT(fake_push_n(f, "ai_end"), 1); CHECK_INT(pn_jn(fake_push(f, "ai_end", 0), "ms", 0), 34 * 60);
    QUIET(f); fake_free(f);
}

PN_TEST(next_sentence_before_the_last_one_is_out)
{
    fake_t *f = rig_v(); pn_p_ai_begin_t a = beg("r1"), b = beg("r2");
    int h = pn_voice_open(f->c, PN_MIC_ASK); CHECK_INT(pn_voice_open(f->c, PN_MIC_ASK), PN_E_STATE);      /* 同一时刻只有一张嘴 */
    CHECK_INT(pn_voice_send(f->c, h, &a), PN_OK); fake_run(f, 600);
    f->sv.room = 0; f->sv.linked = true; fake_run(f, 300);               /* 堵住了 */
    CHECK_INT(pn_voice_end(f->c, h, false), PN_OK); fake_run(f, 60);
    int k = pn_voice_open(f->c, PN_MIC_ASK); REQUIRE(k > 0); CHECK(k != h);      /* 尾巴还没录完就又按下了 */
    CHECK_INT(pn_voice_ms(f->c, h), 0); CHECK_INT(pn_voice_level(f->c, h), 0); CHECK(pn_voice_level(f->c, k) > 0);
    CHECK_INT(pn_voice_send(f->c, k, &b), PN_OK); CHECK(b.stream != a.stream);
    hear(f); fake_bulk_room(f, 50); hear(f); run(f, 300);
    CHECK(ear_ok(a.stream, PN_MIC_ASK, 0, 16)); CHECK(ear_ok(b.stream, PN_MIC_ASK, 0, 5));
    pn_voice_end(f->c, k, false); run(f, 300);
    CHECK_INT(fake_push_n(f, "ai_end"), 2); CHECK_STR(pn_js(fake_push(f, "ai_end", 0), "req_id", ""), "r1"); CHECK_STR(pn_js(fake_push(f, "ai_end", 1), "req_id", ""), "r2");
    QUIET(f); fake_free(f);
}

PN_TEST(talk_while_recording)
{
    fake_t *f = rig_v(); pn_p_ai_begin_t a = beg("cap"), b = beg("ask");
    a.kind = PNE_VOICE_KIND_CAPTION;
    int l = pn_voice_open(f->c, PN_MIC_LISTEN); REQUIRE(l > 0);
    CHECK_INT(f->sv.n_fast, 0); CHECK_INT(f->sv.n_no_sleep, 1);          /* 字幕一开就是一两个小时，不占快档 */
    CHECK_INT(pn_voice_send(f->c, l, &a), PN_OK); run(f, 300);
    int h = pn_voice_open(f->c, PN_MIC_ASK); REQUIRE(h > 0); CHECK_INT(f->sv.n_fast, 1);
    CHECK_INT(pn_voice_send(f->c, h, &b), PN_OK); run(f, 600);
    pn_voice_end(f->c, h, false); run(f, 300); CHECK_INT(f->sv.n_fast, 0);
    CHECK(ear_ok(b.stream, PN_MIC_ASK, 0, 12)); CHECK(ear_ok(a.stream, PN_MIC_LISTEN, 0, 20));
    CHECK(f->mic[PN_MIC_LISTEN].on);
    /* 断线：字幕发过的不补，只补没发的 */
    link_to(f, false); run(f, 600); link_to(f, true);
    const uint8_t s1 = a.stream; CHECK_INT(pn_voice_send(f->c, l, &a), PN_OK); CHECK(a.stream != s1); run(f, 120);
    CHECK(ear_ok(a.stream, PN_MIC_LISTEN, 20, 12));
    CHECK_INT(pn_voice_end(f->c, l, false), PN_OK); run(f, 120);         /* 旁听没有尾巴 */
    CHECK(!f->mic[PN_MIC_LISTEN].on); CHECK_INT(fake_push_n(f, "ai_end"), 2); CHECK_INT(fake_trace_n(f, PN_T_PTT_END), 1);
    QUIET(f); fake_free(f);
}

PN_TEST(slide_to_cancel)
{
    fake_t *f = rig_v(); pn_p_ai_begin_t b = beg("r1");
    /* 还没发：悄悄收掉 */
    int h = pn_voice_open(f->c, PN_MIC_ASK); run(f, 300); CHECK_INT(pn_voice_end(f->c, h, true), PN_OK);
    QUIET(f); CHECK_INT(f->sv.n_push, 0);
    /* 发了一半：告诉手机不算 */
    h = pn_voice_open(f->c, PN_MIC_ASK); pn_voice_send(f->c, h, &b); run(f, 300); CHECK_INT(pn_voice_end(f->c, h, true), PN_OK);
    QUIET(f); CHECK(pn_jb(fake_push(f, "ai_end", -1), "cancelled", false)); CHECK_INT(fake_push_n(f, "ai_end"), 1);
    /* 断着线也能取消 */
    h = pn_voice_open(f->c, PN_MIC_ASK); pn_voice_send(f->c, h, &b); run(f, 300); link_to(f, false);
    CHECK_INT(pn_voice_end(f->c, h, true), PN_OK); QUIET(f); CHECK_INT(fake_push_n(f, "ai_end"), 1);
    CHECK_INT(fake_trace_n(f, PN_T_PTT_END), 0); fake_free(f);
}

PN_TEST(bad_handles)
{
    fake_t *f = rig_v(); pn_p_ai_begin_t b = beg("r1"); static const int H[] = { 0, -1, 1, 15, 16, 17, 0x7FFFFFFF, PN_E_LINK };
    for (unsigned i = 0; i < PN_ARRAY_LEN(H); i++) {
        CHECK_INT(pn_voice_ms(f->c, H[i]), 0); CHECK_INT(pn_voice_level(f->c, H[i]), 0);
        CHECK_INT(pn_voice_send(f->c, H[i], &b), PN_E_STATE); CHECK_INT(pn_voice_end(f->c, H[i], false), PN_E_STATE); CHECK_INT(pn_voice_end(f->c, H[i], true), PN_E_STATE);
        CHECK_INT(pn_voice_save(f->c, H[i], "ai/0.opus", on_done, NULL), PN_E_STATE);
    }
    CHECK_INT(pn_voice_open(f->c, PN_MIC_OFF), PN_E_ARG); CHECK_INT(pn_voice_open(f->c, PN_MIC_REC), PN_E_ARG);
    f->mic_fail = 1;                                                      /* 麦打不开 */
    CHECK(pn_voice_open(f->c, PN_MIC_ASK) < 0); QUIET(f);
    int h = pn_voice_open(f->c, PN_MIC_ASK); CHECK(h > 0);
    CHECK_INT(pn_voice_send(f->c, h, NULL), PN_E_ARG);
    f->mic_db = -60; CHECK_INT(pn_voice_level(f->c, h), 0); f->mic_db = -36; CHECK_INT(pn_voice_level(f->c, h), 50); f->mic_db = -3; CHECK_INT(pn_voice_level(f->c, h), 100); f->mic_db = -96; CHECK_INT(pn_voice_level(f->c, h), 0);
    pn_voice_end(f->c, h, true); QUIET(f); fake_free(f);
}

PN_TEST(at_most_sixty_seconds)
{
    fake_t *f = rig_v(); pn_p_ai_begin_t b = beg("cap");
    f->sv.linked = false;                                                 /* 断着线开了两分钟的字幕 */
    int h = pn_voice_open(f->c, PN_MIC_LISTEN); run(f, 120000);
    CHECK_INT(pn_voice_ms(f->c, h), 120000);
    f->sv.linked = true; CHECK_INT(pn_voice_send(f->c, h, &b), PN_OK);
    hear(f); run(f, 2000);
    const int n = ear(b.stream)->n; CHECK(n >= 1000);
    CHECK(ear_ok(b.stream, PN_MIC_LISTEN, 1000, n));                      /* 最近的 60 秒，旧的丢掉 */
    pn_voice_end(f->c, h, true); QUIET(f); fake_free(f);
}

PN_TEST(line_is_stuck)
{
    fake_t *f = rig_v(); pn_p_ai_begin_t b = beg("r1");
    int h = pn_voice_open(f->c, PN_MIC_ASK); pn_voice_send(f->c, h, &b); run(f, 300);
    f->sv.room = 0; fake_run(f, 600); CHECK_INT(pn_voice_end(f->c, h, false), PN_OK);
    fake_run(f, 9000); CHECK_INT(fake_push_n(f, "ai_end"), 0);
    fake_run(f, 3000);                                                    /* 只送到一半的不能当整句用 */
    CHECK(pn_jb(fake_push(f, "ai_end", 0), "cancelled", false)); CHECK_INT(pn_jn(fake_push(f, "ai_end", 0), "ms", 0), 300);
    QUIET(f); fake_free(f);
}

PN_TEST(offline_then_saved_then_replayed)
{
    fake_t *f = rig_v(); pn_p_ai_begin_t b = beg("r1");
    f->sv.linked = false; g_done_n = 0;
    int h = pn_voice_open(f->c, PN_MIC_ASK); run(f, 1200);
    CHECK_INT(pn_voice_send(f->c, h, &b), PN_E_LINK);
    CHECK_INT(pn_voice_end(f->c, h, false), PN_E_LINK);                   /* 声音和句柄都还在 */
    CHECK_INT(pn_voice_ms(f->c, h), 1200);
    CHECK_INT(pn_voice_save(f->c, h, "", on_done, f), PN_E_ARG); CHECK_INT(g_done_n, 0); CHECK_INT(pn_voice_ms(f->c, h), 1200);
    CHECK_INT(pn_voice_save(f->c, h, "ai/0.opus", on_done, f), PN_OK);
    CHECK_INT(f->sv.n_settling, 1); CHECK_INT(g_done_n, 0);
    run(f, TAIL + 100);
    CHECK_INT(g_done_n, 1); CHECK_INT(g_done_err, 0); CHECK(g_done_arg == f); CHECK(fake_fs_has(f, PN_VOL_DATA, "ai/0.opus")); QUIET(f);
    CHECK_INT(pn_voice_end(f->c, h, true), PN_E_STATE);
    /* 断电重启，手机连上了：补发，用当时说话的时间 */
    fake_power_cut(f, FAKE_CUT_TORN); memset(g_ear, 0, sizeof g_ear); g_seen = f->sv.n_bulk; fake_push_clear(f); f->sv.room = 60;
    CHECK_INT(pn_voice_replay(f->c, "ai/0.opus", &b, on_done, f), PN_E_LINK); CHECK_INT(g_done_n, 1);
    f->sv.linked = true; b.at = 1790000000; b.kind = PNE_VOICE_KIND_MEMO;
    CHECK_INT(pn_voice_replay(f->c, "ai/0.opus", &b, on_done, f), PN_OK); CHECK_INT(b.at, 1790000000);
    run(f, 300);
    const cJSON *p = fake_push(f, "ai_begin", 0); REQUIRE(p); const uint8_t st = (uint8_t)pn_jn(p, "stream", 0);
    CHECK_INT(pn_jn(p, "at", 0), 1790000000); CHECK_STR(pn_js(p, "kind", ""), "memo"); CHECK(st > 0);
    CHECK(ear_ok(st, PN_MIC_ASK, 0, 22)); CHECK_INT(pn_jn(fake_push(f, "ai_end", 0), "ms", 0), 22 * 60);
    CHECK_INT(g_done_n, 1); CHECK(!f->mic[PN_MIC_ASK].on);                /* 手机还没确认：文件先别删 */
    fake_push_ack(f, "ai_begin", 0, 0); fake_settle(f); CHECK_INT(g_done_n, 1);
    fake_push_ack(f, "ai_end", 0, 0); fake_settle(f); CHECK_INT(g_done_n, 2); CHECK_INT(g_done_err, 0);
    QUIET(f); fake_free(f);
}

static void saved(fake_t *f, int ms, const char *path)
{
    int h = pn_voice_open(f->c, PN_MIC_ASK); g_done_n = 0; g_done_err = 1;
    run(f, ms); CHECK_INT(pn_voice_save(f->c, h, path, on_done, NULL), PN_OK); run(f, 300); CHECK_INT(g_done_n, 1); CHECK_INT(g_done_err, 0);
    g_done_n = 0;
}

PN_TEST(replay_goes_wrong)
{
    fake_t *f = rig_v(); pn_p_ai_begin_t b = beg("r1"); size_t n; const uint8_t *d;
    saved(f, 3000, "ai/0.opus");
    CHECK_INT(pn_voice_replay(f->c, "ai/9.opus", &b, on_done, NULL), PN_OK); run(f, 100); CHECK_INT(g_done_n, 1); CHECK_INT(g_done_err, PN_E_NOTFOUND); CHECK_INT(f->sv.n_push, 0); QUIET(f);
    CHECK_INT(pn_voice_replay(f->c, "", &b, on_done, NULL), PN_E_ARG); CHECK_INT(pn_voice_replay(f->c, "ai/0.opus", NULL, on_done, NULL), PN_E_ARG);
    /* 手机没确认、确认前断了 */
    CHECK_INT(pn_voice_replay(f->c, "ai/0.opus", &b, on_done, NULL), PN_OK); run(f, 300);
    fake_push_ack(f, "ai_begin", 0, 0); fake_push_ack(f, "ai_end", 0, PN_E_TIMEOUT); fake_settle(f); CHECK_INT(g_done_n, 2); CHECK_INT(g_done_err, PN_E_TIMEOUT); QUIET(f);
    CHECK_INT(pn_voice_replay(f->c, "ai/0.opus", &b, on_done, NULL), PN_OK); f->sv.room = 3; fake_run(f, 100); link_to(f, false);
    CHECK_INT(g_done_n, 3); CHECK_INT(g_done_err, PN_E_LINK); QUIET(f);
    fake_push_ack(f, "ai_begin", -1, PN_E_LINK); fake_settle(f); CHECK_INT(g_done_n, 3);      /* 迟到的确认不许再说一次 */
    link_to(f, true);
    /* 堵着发不出去：不能说送到了 */
    CHECK_INT(pn_voice_replay(f->c, "ai/0.opus", &b, on_done, NULL), PN_OK); f->sv.room = 3; fake_run(f, 13000);
    CHECK_INT(g_done_n, 4); CHECK_INT(g_done_err, PN_E_TIMEOUT); QUIET(f);
    /* 读文件的时候断了 */
    f->lane[PN_LANE_DATA].hold = true; CHECK_INT(pn_voice_replay(f->c, "ai/0.opus", &b, on_done, NULL), PN_OK); link_to(f, false);
    CHECK_INT(g_done_n, 5); CHECK_INT(g_done_err, PN_E_LINK); CHECK_INT(f->sv.n_settling, 1); f->lane[PN_LANE_DATA].hold = false; fake_settle(f); CHECK_INT(g_done_n, 5); QUIET(f); link_to(f, true);
    /* 文件坏了：截短的、改过一个字节的、不是我们写的 */
    d = fake_fs_get(f, PN_VOL_DATA, "ai/0.opus", &n); REQUIRE(d && n > 3000); uint8_t *k = malloc(n); memcpy(k, d, n);
    for (int i = 0; i < 4; i++) {
        uint8_t *m = malloc(n); memcpy(m, k, n); size_t z = n;
        if (i == 0) z = n / 2; else if (i == 1) m[n / 2] ^= 1; else if (i == 2) memset(m, 'x', n); else z = 0;
        fake_fs_put(f, PN_VOL_DATA, "ai/1.opus", m, z); free(m);
        g_done_n = 0; const int was = fake_push_n(f, "ai_begin");
        CHECK_INT(pn_voice_replay(f->c, "ai/1.opus", &b, on_done, NULL), PN_OK); run(f, 200);
        CHECK_INT(g_done_n, 1); CHECK(g_done_err < 0 && g_done_err != PN_E_LINK && g_done_err != PN_E_AGAIN && g_done_err != PN_E_STATE); CHECK_INT(fake_push_n(f, "ai_begin"), was); QUIET(f);
    }
    free(k); fake_free(f);
}

PN_TEST(saving_goes_wrong)
{
    fake_t *f = rig_v(); g_done_n = 0;
    /* 一包都没录到 */
    f->mic_auto = false;
    int h = pn_voice_open(f->c, PN_MIC_ASK); CHECK_INT(pn_voice_save(f->c, h, "ai/0.opus", on_done, NULL), PN_OK); run(f, 300);
    CHECK_INT(g_done_n, 1); CHECK_INT(g_done_err, PN_E_NOTFOUND); CHECK(!fake_fs_has(f, PN_VOL_DATA, "ai/0.opus")); QUIET(f); f->mic_auto = true;
    /* 写不进去 */
    h = pn_voice_open(f->c, PN_MIC_ASK); run(f, 600); fake_fs_fail(f, PN_VOL_DATA, FK_WRITE, 0, 5, PN_E_NOSPACE, false);
    CHECK_INT(pn_voice_save(f->c, h, "ai/0.opus", on_done, NULL), PN_OK); run(f, 300); CHECK_INT(g_done_n, 2); CHECK(g_done_err < 0); QUIET(f);
    fake_fs_fail(f, PN_VOL_DATA, FK_WRITE, 0, 0, 0, false);
    /* 线程忙：过一会儿再存，不丢 */
    h = pn_voice_open(f->c, PN_MIC_ASK); run(f, 600); f->lane[PN_LANE_DATA].again = 20;
    CHECK_INT(pn_voice_save(f->c, h, "ai/2.opus", on_done, NULL), PN_OK); run(f, 800); CHECK_INT(g_done_n, 2); run(f, 2000); CHECK_INT(g_done_n, 3); CHECK_INT(g_done_err, 0); CHECK(fake_fs_has(f, PN_VOL_DATA, "ai/2.opus")); QUIET(f);
    /* 线程卡住：占着收尾，不说存好了；正说着的下一句不受影响 */
    h = pn_voice_open(f->c, PN_MIC_ASK); run(f, 600); f->lane[PN_LANE_DATA].hold = true;
    CHECK_INT(pn_voice_save(f->c, h, "ai/1.opus", on_done, NULL), PN_OK); run(f, 5000); CHECK_INT(g_done_n, 3); CHECK_INT(f->sv.n_settling, 1);
    h = pn_voice_open(f->c, PN_MIC_ASK); CHECK(h > 0); run(f, 300); CHECK_INT(pn_voice_ms(f->c, h), 300); pn_voice_end(f->c, h, true);
    f->lane[PN_LANE_DATA].hold = false; run(f, 100); CHECK_INT(g_done_n, 4); CHECK_INT(g_done_err, 0); QUIET(f);
    /* 断着线松了手，又没人来存：几秒以后丢掉，不占着内存 */
    f->sv.linked = false; h = pn_voice_open(f->c, PN_MIC_ASK); run(f, 600); CHECK_INT(pn_voice_end(f->c, h, false), PN_E_LINK); run(f, 4000); CHECK_INT(pn_voice_ms(f->c, h), 720); run(f, 2000); CHECK_INT(pn_voice_ms(f->c, h), 0); QUIET(f);
    fake_free(f);
}

PN_TEST(voice_goes_before_files)
{
    fake_t *f = rig_v(); pn_p_ai_begin_t b = beg("r1"); rcv_t r; uint8_t *d = blob(200000);
    fake_fs_put(f, PN_VOL_SD, "rec/r1/a", d, 200000); free(d); f->sv.room = 0;
    CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok");
    int h = pn_voice_open(f->c, PN_MIC_ASK); fake_run(f, 1200); CHECK_INT(pn_voice_send(f->c, h, &b), PN_OK);
    g_seen = f->sv.n_bulk; g_files = 0;
    fake_bulk_room(f, 10); hear(f); CHECK_INT(ear(b.stream)->n, 10); CHECK_INT(g_files, 0);      /* 只有 10 个空位：全给说话的 */
    fake_bulk_room(f, 10); hear(f); CHECK_INT(ear(b.stream)->n, 20); CHECK_INT(g_files, 0);
    fake_bulk_room(f, 10); hear(f); CHECK_INT(g_files, 10);                                        /* 说完了才轮到文件 */
    fake_bulk_room(f, 0); fake_run(f, 600);
    fake_bulk_room(f, 30); hear(f); CHECK_INT(ear(b.stream)->n, 30); CHECK_INT(g_files, 30);       /* 先补 10 包说话的，剩下 20 个给文件 */
    pn_voice_end(f->c, h, true); CHECK_STR(ask(f, "xfer_abort", "{\"xfer\":%u}", r.id), "ok"); bye(&r); QUIET(f);
    /* 堵着的那句不要了：文件不能跟着一直等 */
    f->sv.room = 0; CHECK_STR(open_at(f, &r, "rec", "r1", "a", -1), "ok"); h = pn_voice_open(f->c, PN_MIC_ASK); fake_run(f, 300); pn_voice_send(f->c, h, &b);
    f->sv.room = 5; pn_voice_end(f->c, h, true); fake_run(f, 10); CHECK_INT(f->sv.room, 0);
    ask(f, "xfer_abort", "{\"xfer\":%u}", r.id); bye(&r); QUIET(f); fake_free(f);
}

PN_TEST(big_packets_are_cut)
{
    /* 一包比一帧长（码率调高的时候）：切开发，手机拼得回来 */
    fake_t *f = rig_v(); pn_p_ai_begin_t b = beg("r1"); uint8_t p[1275]; f->mic_auto = false;
    int h = pn_voice_open(f->c, PN_MIC_ASK);
    for (int i = 0; i < 5; i++) { memset(p, i + 1, sizeof p); f->mic[PN_MIC_ASK].fn(f->mic[PN_MIC_ASK].u, p, (uint16_t)(i == 4 ? 1275 : 600 + i), (uint32_t)i * 60); }
    f->sv.room = 4; CHECK_INT(pn_voice_ms(f->c, h), 300); CHECK_INT(pn_voice_send(f->c, h, &b), PN_OK); hear(f);
    CHECK_INT(ear(b.stream)->n, 2);
    fake_bulk_room(f, 1); hear(f); fake_bulk_room(f, 60); hear(f);         /* 一包切到一半堵住，接着从断的地方发 */
    const ear_t *e = ear(b.stream); CHECK_INT(e->n, 5); CHECK(e->cut && !e->gap);
    for (int i = 0; i < 5; i++) { CHECK_INT(e->p[i].n, i == 4 ? 1275 : 600 + i); CHECK_INT(e->p[i].d[200], i + 1); }
    pn_voice_end(f->c, h, true); QUIET(f); fake_free(f);
}

PN_TEST(wiped_and_powered_off)
{
    fake_t *f = rig_v(); pn_p_ai_begin_t b = beg("r1"); g_done_n = 0;
    int h = pn_voice_open(f->c, PN_MIC_ASK), l = pn_voice_open(f->c, PN_MIC_LISTEN); CHECK(h > 0 && l > 0); pn_voice_send(f->c, h, &b); run(f, 600);
    f->sv.wiping = true; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f);
    QUIET(f); CHECK_INT(pn_voice_ms(f->c, h), 0); CHECK_INT(pn_voice_open(f->c, PN_MIC_ASK), PN_E_STATE); CHECK_INT(pn_voice_replay(f->c, "ai/0.opus", &b, on_done, NULL), PN_E_STATE);
    const int n = f->sv.n_bulk; run(f, 2000); CHECK_INT(f->sv.n_bulk, n); f->sv.wiping = false;
    /* 正在存的时候清空：告诉主人没存成，等工人写完才让清 */
    h = pn_voice_open(f->c, PN_MIC_ASK); run(f, 600); f->lane[PN_LANE_DATA].hold = true; pn_voice_save(f->c, h, "ai/0.opus", on_done, NULL); run(f, 200);
    pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); CHECK_INT(g_done_n, 1); CHECK_INT(g_done_err, PN_E_CANCELLED); CHECK_INT(f->sv.n_settling, 1);
    f->lane[PN_LANE_DATA].hold = false; fake_settle(f); CHECK_INT(g_done_n, 1); QUIET(f);
    /* 关机：正在存的存完，不接新的 */
    h = pn_voice_open(f->c, PN_MIC_ASK); run(f, 600); pn_voice_save(f->c, h, "ai/0.opus", on_done, NULL);
    pn_bus(f->c, PN_BUS_POWER_OFF, PN_OFF_USER, NULL); CHECK_INT(f->sv.n_settling, 1); run(f, 300); CHECK_INT(g_done_n, 2); CHECK_INT(g_done_err, 0); QUIET(f);
    CHECK_INT(pn_voice_open(f->c, PN_MIC_ASK), PN_E_STATE); CHECK_INT(pn_voice_replay(f->c, "ai/0.opus", &b, on_done, NULL), PN_E_STATE);
    fake_free(f);
}

PN_TEST(power_cut_while_saving)
{
    /* 存到一半断电：要么是整份，要么当没有，不许补发出半截 */
    for (int k = 0; k < 24; k++) {
        fake_t *f = rig_v(); pn_p_ai_begin_t b = beg("r1");
        saved(f, 600, "ai/0.opus");                                       /* 原来那份 12 包 */
        int h = pn_voice_open(f->c, PN_MIC_ASK); run(f, 1200);
        static const fake_fop_t OP[] = { FK_OPEN, FK_WRITE, FK_SYNC, FK_RENAME };
        fake_fs_fail(f, PN_VOL_DATA, OP[k / 2 % 4], k / 8, 99, PN_E_IO, false);
        pn_voice_save(f->c, h, "ai/0.opus", on_done, NULL); run(f, 200);
        fake_power_cut(f, k & 1 ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); memset(g_ear, 0, sizeof g_ear); g_seen = f->sv.n_bulk; fake_push_clear(f); f->sv.room = 60; g_done_n = 0;
        CHECK_INT(pn_voice_replay(f->c, "ai/0.opus", &b, on_done, NULL), PN_OK); run(f, 300);
        const cJSON *p = fake_push(f, "ai_begin", 0);
        if (p) { const uint8_t s = (uint8_t)pn_jn(p, "stream", 0); CHECK(ear(s)->n == 12 || ear(s)->n == 22); CHECK(ear_ok(s, PN_MIC_ASK, 0, ear(s)->n)); }
        else { CHECK_INT(g_done_n, 1); CHECK(g_done_err < 0); }
        fake_free(f);
    }
}

PN_TEST(hundred_times)
{
    fake_t *f = rig_v(); pn_p_ai_begin_t b = beg("r1"); int bad = 0;
    for (int i = 0; i < 200; i++) {
        int h = pn_voice_open(f->c, i % 7 == 6 ? PN_MIC_LISTEN : PN_MIC_ASK);
        if (h <= 0) { bad++; continue; }
        f->sv.room = 60; fake_run(f, 120 + i % 5 * 60);
        if (i % 3) bad += pn_voice_send(f->c, h, &b) != PN_OK;
        switch (i % 4) {
        case 0: pn_voice_end(f->c, h, true); break;
        case 1: if (pn_voice_end(f->c, h, false) == PN_E_LINK) pn_voice_end(f->c, h, true); break;
        case 2: pn_voice_save(f->c, h, "ai/0.opus", NULL, NULL); break;
        default: link_to(f, false); if (pn_voice_end(f->c, h, false) != PN_E_LINK) bad++; pn_voice_end(f->c, h, true); link_to(f, true); break;
        }
        if (i % 10 == 9) { f->sv.room = 60; fake_run(f, 500); QUIET(f); fake_push_clear(f); }
    }
    CHECK_INT(bad, 0); f->sv.room = 60; fake_run(f, 500); QUIET(f);
    /* 最多同时几路：占满了要老实说忙 */
    f->sv.linked = true; f->sv.room = 0; int n = 0, h;
    while (n < 20 && (h = pn_voice_open(f->c, PN_MIC_ASK)) > 0) { fake_run(f, 60); pn_voice_send(f->c, h, &b); pn_voice_end(f->c, h, false); n++; }
    CHECK_INT(n, 8); CHECK_INT(h, PN_E_AGAIN); fake_run(f, 15000); QUIET(f); CHECK(pn_voice_open(f->c, PN_MIC_ASK) > 0);
    fake_free(f);
}
PN_MAIN()
