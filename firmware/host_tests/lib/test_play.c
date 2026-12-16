/* 喇叭：手机发来的语音帧、别的模块给的包源、本机录音回放，还有从 Ogg 里取包 */
#include "lib_t.h"

#define A1 "r261126-1305-00a1"
#define A2 "r261125-0900-00a2"
#define D1 "rec/202611/" A1

static char g_q[1024];
#define Q(...) (PN_FMT(g_q, __VA_ARGS__), g_q)

/* 记下喂给喇叭的每一包。包里带着段号、包号（lib_t.h 的 t_pkt），丢的那包记 -1 */
static int g_fed[8192], g_n, g_live;
static int (*g_feed)(void *, uint8_t, const uint8_t *, uint16_t), (*g_eof)(void *, uint8_t); static bool g_deaf;
static int feed(void *ctx, uint8_t id, const uint8_t *p, uint16_t n)
{
    if (n && p[0] == 0xFF) return PN_E_ARG;                /* 假装这一包解不开 */
    int r = g_feed(ctx, id, p, n);
    if (r || g_n >= (int)PN_ARRAY_LEN(g_fed)) return r;
    int k = n ? p[2] | p[3] << 8 : 0;
    if (n) { CHECK_INT(n, 40 + k % 20); CHECK_INT(p[n - 1], 0xA5); }
    g_fed[g_n++] = n ? p[1] * 10000 + k : -1;
    return PN_OK;
}
static int eof(void *ctx, uint8_t id) { return g_deaf ? PN_OK : g_eof(ctx, id); }                 /* g_deaf：播放器没听见「没有了」，永远说不出「放完了」 */
static uint8_t *g_ring;                                    /* 放音模块那块 64 KB 的缓冲，清空后要看里面还有没有声音 */
static void *cnt_alloc(void *ctx, size_t n) { void *p = calloc(1, n ? n : 1); g_live++; if (n == 64 * 1024) g_ring = p; return p; }
static void cnt_free(void *ctx, void *p) { if (p) g_live--; free(p); }

static fake_t *p_boot(void)
{
    static pn_audio_port_t au; fake_t *f = fake_new(NULL);
    au = *f->port.audio; g_feed = au.play_feed; au.play_feed = feed; g_eof = au.play_eof; au.play_eof = eof; g_deaf = false; f->port.audio = &au; f->port.alloc = cnt_alloc; f->port.free = cnt_free; g_n = g_live = 0;
    fake_boot(f, PN_BOOT_POWER_ON); fake_cap(f, PN_CAP_SD, true); fake_run(f, 3000); fake_push_clear(f);
    return f;
}
static void raw(fake_t *f, int id, int seq, int flags, int total, const void *p, int n) { pn_fhdr_t h = { .magic = PN_MAGIC_VOICE, .ver = 1, .flags = (uint8_t)flags, .id = (uint8_t)id, .seq = (uint16_t)seq, .total = (uint16_t)total }; fake_bulk_in(f, PN_MAGIC_VOICE, &h, p, (uint16_t)n); }
/* 手机发来第 k 包，帧序号 seq */
static void fr(fake_t *f, int id, int seq, int k) { uint8_t p[64]; int n = t_pkt(p, 0, k); raw(f, id, seq, PN_F_FIRST | PN_F_LAST, n, p, n); }
/* 按 App 的节奏发 n 包：先攒 1.5 秒，然后一包一包跟着实时走 */
static void stream(fake_t *f, int id, int from, int n) { for (int i = 0; i < n; i++) { fr(f, id, from + i, from + i); if (i >= 25) fake_run(f, 60); } }
static void begin(fake_t *f, int id, const char *kind) { RPC_OK(f, "play_begin", Q("{\"play_id\":%d,\"kind\":\"%s\"}", id, kind)); }
static void end(fake_t *f, int id) { RPC_OK(f, "play_end", Q("{\"play_id\":%d}", id)); }
/* 推给手机的第 n 条 play_evt，写成「编号 状态 丢包数」 */
static const char *evt(fake_t *f, int nth)
{
    static char s[64]; const cJSON *p = fake_push(f, "play_evt", nth); int lost = (int)pn_jn(p, "lost", -1);
    if (!p) return "没有";
    if (lost < 0) PN_FMT(s, "%d %s", (int)pn_jn(p, "play_id", -1), pn_js(p, "st", "")); else PN_FMT(s, "%d %s %d", (int)pn_jn(p, "play_id", -1), pn_js(p, "st", ""), lost);
    return s;
}
static void seq_ok(int at, int seg, int k0, int k1, int line) { int bad = 0; for (int k = k0; k < k1; k++) bad += at + k - k0 >= g_n || g_fed[at + k - k0] != seg * 10000 + k; if (bad) { pn_fails++; printf("  第 %d 行：从第 %d 包起该是 %d 段 %d–%d，有 %d 包不对（头一包是 %d，一共 %d 包）\n", line, at, seg, k0, k1, bad, at < g_n ? g_fed[at] : -2, g_n); } }
#define SEQ(at, seg, k0, k1) seq_ok(at, seg, k0, k1, __LINE__)
static const pn_record_vm_t *vm(fake_t *f) { fake_settle(f); return &fake_m(f)->record; }
static void tap_play(fake_t *f, int on) { fake_in(f, PN_IN_REC_PLAY, on, 0, A1); }
static void clean(fake_t *f) { CHECK(!pn_playing(f->c)); CHECK(!f->play.on); CHECK_INT(f->sv.n_fast, 0); CHECK_INT(f->open_files, 0); }

/* ==================== 手机发来的 ==================== */

PN_TEST(reply_from_start_to_end)
{
    fake_t *f = p_boot(); begin(f, 5, "reply");
    /* 说了要放、还没合成好：不占喇叭，也不说「开始了」 */
    CHECK(pn_playing(f->c)); CHECK_INT(f->sv.n_fast, 1); fake_run(f, 3000); CHECK(!f->play.on); CHECK_STR(evt(f, 0), "没有");
    stream(f, 5, 700, 100); CHECK(f->play.on); CHECK_STR(evt(f, 0), "5 started"); CHECK_INT(fake_push_n(f, "play_evt"), 1);
    end(f, 5); CHECK(pn_playing(f->c)); fake_run(f, 3000); CHECK_STR(evt(f, 1), "5 done 0"); CHECK_INT(fake_push_n(f, "play_evt"), 2); CHECK_INT(g_n, 100); SEQ(0, 0, 700, 800); clean(f);
    CHECK_INT(fake_trace_n(f, PN_T_SAY_PLAY), 1); CHECK_INT(fake_trace_n(f, PN_T_SAY_DONE), 1); CHECK_INT(fake_trace_n(f, PN_T_AUDIO_UNDERRUN), 0); int i = f->sv.n_trace - 1; CHECK_INT(f->sv.trace[i].code, PN_T_SAY_DONE); CHECK(f->sv.trace[i].ok); CHECK(f->sv.trace[i].a >= 5900 && f->sv.trace[i].a <= 6300);
    /* 一个字的短句：等尾巴的那 0.4 秒不算断音 */
    begin(f, 6, "reply"); fr(f, 6, 0, 0); end(f, 6); fake_run(f, 1000); CHECK_STR(evt(f, -1), "6 done 0"); CHECK_INT(fake_trace_n(f, PN_T_AUDIO_UNDERRUN), 0);
    /* 一包都没有就说完了 */
    begin(f, 7, "reply"); end(f, 7); fake_run(f, 1000); CHECK_STR(evt(f, -1), "7 done 0"); clean(f);
    /* 停：手机叫停、结束一个早就没了的 */
    begin(f, 8, "reply"); stream(f, 8, 0, 10); RPC_OK(f, "play_stop", "{}"); CHECK_STR(evt(f, -1), "8 stopped 0"); clean(f); int n = fake_push_n(f, "play_evt"); RPC_OK(f, "play_stop", "{}"); end(f, 8); end(f, 200); fr(f, 8, 10, 10); fake_run(f, 1000); CHECK_INT(fake_push_n(f, "play_evt"), n); CHECK(!f->play.on);
    fake_free(f);
}

PN_TEST(lost_and_strange_frames)
{
    uint8_t p[1400]; memset(p, 0xA5, sizeof p); p[0] = 0x58;
    fake_t *f = p_boot(); begin(f, 9, "reply");
    fr(f, 9, 65534, 0); fr(f, 9, 65535, 1); fr(f, 9, 0, 2);                         /* 从几开始都行，回绕不算丢 */
    fr(f, 9, 3, 5);                                                                  /* 少了 1、2 两包：不等，告诉播放器这里缺两包 */
    fr(f, 9, 3, 5); fr(f, 9, 1, 3); fr(f, 9, 65535, 1);                              /* 重复的、更旧的不要 */
    fr(f, 8, 4, 6);                                                                  /* 别的编号 */
    raw(f, 9, 4, PN_F_FIRST, 48, p, 48); raw(f, 9, 4, PN_F_LAST, 48, p, 48); raw(f, 9, 4, 0, 48, p, 48); raw(f, 9, 4, PN_F_FIRST | PN_F_LAST, 49, p, 48); raw(f, 9, 4, PN_F_FIRST | PN_F_LAST, 0, p, 0); raw(f, 9, 4, PN_F_FIRST | PN_F_LAST, 1276, p, 1276);      /* 不是一帧一包的、对不上长度的、空的、太大的 */
    fr(f, 9, 4, 6); CHECK_INT(g_n, 7); SEQ(0, 0, 0, 3); CHECK_INT(g_fed[3], -1); CHECK_INT(g_fed[4], -1); SEQ(5, 0, 5, 7); CHECK_INT(f->play.lost, 2);
    /* 一下子丢很多：最多补 16 包，不放一长段空白，丢了多少照实数 */
    fr(f, 9, 104, 106); fake_run(f, 2000); CHECK_INT(g_n, 7 + 16 + 1); CHECK_INT(g_fed[22], -1); CHECK_INT(g_fed[23], 106);
    /* 有一包解不开：跳过，后面的照放 */
    p[0] = 0xFF; raw(f, 9, 105, PN_F_FIRST | PN_F_LAST, 50, p, 50); fr(f, 9, 106, 108); fake_run(f, 100); CHECK_INT(g_fed[24], 108);
    end(f, 9); fake_run(f, 3000); CHECK_STR(evt(f, -1), "9 done 102"); clean(f);
    fake_free(f);
}

PN_TEST(burst_is_buffered)
{
    /* 短句常常一口气发完：平台的缓冲只有两秒多，装不下的先留在这里 */
    fake_t *f = p_boot(); begin(f, 1, "reply"); for (int i = 0; i < 300; i++) fr(f, 1, i, i);
    CHECK(g_n < 50); end(f, 1); fake_run(f, 10000); CHECK(pn_playing(f->c)); fake_run(f, 9000); CHECK_INT(g_n, 300); SEQ(0, 0, 0, 300); CHECK_STR(evt(f, -1), "1 done 0"); CHECK_INT(fake_trace_n(f, PN_T_AUDIO_UNDERRUN), 0);
    /* 真的装不下：前面的照放，丢后来的，数清楚 */
    g_n = 0; begin(f, 2, "reply"); for (int i = 0; i < 3000; i++) fr(f, 2, i, i); end(f, 2); fake_run(f, 200000);
    CHECK(g_n > 900 && g_n < 1300); SEQ(0, 0, 0, g_n); CHECK_STR(evt(f, -1), Q("2 done %d", 3000 - g_n)); clean(f);
    fake_free(f);
}

PN_TEST(nothing_comes)
{
    fake_t *f = p_boot();
    /* 说了要放，10 秒都没来第一包 */
    begin(f, 1, "reply"); fake_run(f, 9800); CHECK(pn_playing(f->c)); fake_run(f, 400); CHECK_STR(evt(f, -1), "1 failed 0"); clean(f); CHECK_INT(f->sv.trace[f->sv.n_trace - 1].code, PN_T_SAY_PLAY); CHECK(!f->sv.trace[f->sv.n_trace - 1].ok);
    /* 发到一半没下文，也没说完：5 秒后当它发完了 */
    begin(f, 2, "reply"); stream(f, 2, 0, 20); fake_run(f, 4800); CHECK(pn_playing(f->c)); fake_run(f, 500); CHECK_STR(evt(f, -1), "2 done 0"); clean(f); CHECK_INT(fake_trace_n(f, PN_T_AUDIO_UNDERRUN), 1);
    /* 断 3 秒又来：接着放，算断过一次 */
    g_n = 0; begin(f, 3, "reply"); stream(f, 3, 0, 20); fake_run(f, 3000); stream(f, 3, 20, 20); end(f, 3); fake_run(f, 3000); CHECK_INT(g_n, 40); CHECK_STR(evt(f, -1), "3 done 0"); CHECK_INT(fake_trace_n(f, PN_T_AUDIO_UNDERRUN), 2); int i = f->sv.n_trace - 1; CHECK_INT(f->sv.trace[i].code, PN_T_AUDIO_UNDERRUN); CHECK_INT(f->sv.trace[i].a, 1); CHECK(f->sv.trace[i].b >= 1700 && f->sv.trace[i].b <= 2000);
    /* play_end 走另一条通道，比最后几包先到：等 0.4 秒再收口 */
    g_n = 0; begin(f, 4, "reply"); stream(f, 4, 0, 30); end(f, 4); fake_run(f, 200); fr(f, 4, 30, 30); fr(f, 4, 31, 31); fake_run(f, 400); fr(f, 4, 32, 32); fake_run(f, 4000); CHECK_INT(g_n, 32); SEQ(0, 0, 0, 32); CHECK_STR(evt(f, -1), "4 done 0");
    /* 播放器说不出「放完了」：不能永远占着 */
    g_deaf = true; begin(f, 5, "reply"); stream(f, 5, 0, 5); end(f, 5); fake_run(f, 8500); g_deaf = false; CHECK(pn_playing(f->c)); fake_run(f, 2500); CHECK_STR(evt(f, -1), "5 failed 0"); clean(f);
    /* 喇叭打不开；放到一半坏了 */
    f->play_fail = 1; begin(f, 6, "reply"); fr(f, 6, 0, 0); CHECK_STR(evt(f, -1), "6 failed 0"); clean(f);
    begin(f, 7, "reply"); stream(f, 7, 0, 5); pn_ev_t e = { .type = PN_EV_PLAY }; e.u.play.id = f->play.id; e.u.play.st = PN_PLAY_FAILED; f->play.on = false; fake_ev(f, e); fake_settle(f); CHECK_STR(evt(f, -1), "7 failed 0"); clean(f);
    fake_free(f);
}

PN_TEST(link_lost)
{
    fake_t *f = p_boot(); begin(f, 5, "reply"); stream(f, 5, 0, 30); CHECK_INT(fake_push_n(f, "play_evt"), 1);
    /* 断了：手上有的放完 */
    f->sv.linked = false; pn_bus(f->c, PN_BUS_SESSION, 0, NULL); fake_settle(f); CHECK(pn_playing(f->c)); fake_run(f, 3000); CHECK_INT(g_n, 30); clean(f);
    /* 还没来第一包就断了 */
    f->sv.linked = true; pn_bus(f->c, PN_BUS_SESSION, 1, NULL); begin(f, 6, "reply"); f->sv.linked = false; pn_bus(f->c, PN_BUS_SESSION, 0, NULL); fake_run(f, 300); clean(f);
    /* 连回来，同一个编号再来一次：原来的帧序号忘掉 */
    f->sv.linked = true; pn_bus(f->c, PN_BUS_SESSION, 1, NULL); g_n = 0; begin(f, 5, "reply"); stream(f, 5, 0, 30); end(f, 5); fake_run(f, 3000); CHECK_INT(g_n, 30); SEQ(0, 0, 0, 30); CHECK_STR(evt(f, -1), "5 done 0"); clean(f);
    /* 连着的时候来了「连上」的消息（换了通道）不影响正在放的 */
    g_n = 0; begin(f, 7, "reply"); stream(f, 7, 0, 10); pn_bus(f->c, PN_BUS_SESSION, 1, NULL); stream(f, 7, 10, 10); end(f, 7); fake_run(f, 2000); CHECK_INT(g_n, 20); CHECK_STR(evt(f, -1), "7 done 0");
    fake_free(f);
}

PN_TEST(who_comes_last_wins)
{
    fake_t *f = p_boot(); begin(f, 5, "reply"); stream(f, 5, 0, 20);
    /* 换一路：先告诉手机前一路停了；晚到的旧帧不混进来 */
    begin(f, 6, "reply"); CHECK_STR(evt(f, -1), "5 stopped 0"); CHECK_INT(f->sv.n_fast, 1); g_n = 0; fr(f, 5, 20, 20); CHECK_INT(g_n, 0); fr(f, 6, 0, 500); CHECK_INT(g_n, 1); CHECK_INT(g_fed[0], 500);
    /* 播放器那边晚到的「停了」「放完了」是前一路的，不能把新的这一路收掉 */
    for (int st = PN_PLAY_DONE; st <= PN_PLAY_FAILED; st++) { pn_ev_t e = { .type = PN_EV_PLAY }; e.u.play.id = (uint8_t)(f->play.id - 1); e.u.play.st = (pn_play_st_t)st; fake_ev(f, e); fake_settle(f); CHECK(pn_playing(f->c)); } CHECK_STR(evt(f, -1), "6 started");
    /* 同一个编号重新开始：不说「停了」，它会以为是新的这一路 */
    int n = fake_push_n(f, "play_evt"); begin(f, 6, "reply"); CHECK_INT(fake_push_n(f, "play_evt"), n); CHECK(!f->play.on); g_n = 0; stream(f, 6, 0, 5); end(f, 6); fake_run(f, 2000); CHECK_INT(g_n, 5); CHECK_STR(evt(f, -1), "6 done 0"); CHECK_INT(fake_push_n(f, "play_evt"), n + 2); clean(f);
    fake_free(f);
}

PN_TEST(when_it_may_speak)
{
    static const char *const K[] = { "reply", "call", "rec", "tone" };
    /* 列：平常、夜间、勿扰、关了朗读、录音中、通话中、升级中、快没电。夜间自己点开听录音可以；通话是用户选了在背夹上听，什么时候都放 */
    static const char *const W[4][8] = { { "ok", "denied", "denied", "denied", "recording", "in_call", "busy", "low_batt" }, { "ok", "ok", "ok", "ok", "ok", "ok", "busy", "ok" }, { "ok", "ok", "denied", "ok", "recording", "in_call", "busy", "low_batt" }, { "ok", "denied", "denied", "ok", "recording", "in_call", "busy", "low_batt" } };
    fake_t *f = p_boot();
    for (int s = 0; s < 8; s++) {
        f->sv.batt = s == 7 ? 5 : 80; f->sv.night = s == 1; f->sv.set.dnd = s == 2; f->sv.set.say_reply = s != 3; f->sv.rec_on = s == 4; f->sv.call_on = s == 5; f->sv.ota_on = s == 6;
        for (int k = 0; k < 4; k++) {
            const char *e; cJSON_Delete(fake_rpc(f, "play_begin", Q("{\"play_id\":%d,\"kind\":\"%s\"}", k, K[k]), &e)); if (strcmp(e, W[k][s])) { pn_fails++; printf("  情况 %d 放 %s：%s，应为 %s\n", s, K[k], e, W[k][s]); }
            CHECK_INT(pn_playing(f->c), !strcmp(W[k][s], "ok")); pn_play_stop(f->c); fake_settle(f);
        }
    }
    f->sv.ota_on = false; f->sv.batt = 80;
    /* 不让放的那一次，不打断正在放的 */
    begin(f, 1, "call"); stream(f, 1, 0, 10); f->sv.rec_on = true; const char *e; cJSON_Delete(fake_rpc(f, "play_begin", "{\"play_id\":2,\"kind\":\"reply\"}", &e)); CHECK_STR(e, "recording"); CHECK(f->play.on); end(f, 1); fake_run(f, 2000); CHECK_STR(evt(f, -1), "1 done 0"); f->sv.rec_on = false;
    static const char *const B[] = { "{\"play_id\":1}", "{\"play_id\":1,\"kind\":\"song\"}", "{\"play_id\":1,\"kind\":3}", "{\"kind\":\"reply\"}", "{\"play_id\":256,\"kind\":\"reply\"}", "{\"play_id\":-1,\"kind\":\"reply\"}", "{\"play_id\":\"1\",\"kind\":\"reply\"}", "{}" };
    for (size_t i = 0; i < PN_ARRAY_LEN(B); i++) { cJSON_Delete(fake_rpc(f, "play_begin", B[i], &e)); if (strncmp(e, "bad_field:", 10)) { pn_fails++; printf("  %s：%s\n", B[i], e); } CHECK(!pn_playing(f->c)); }
    cJSON_Delete(fake_rpc(f, "play_end", "{}", &e)); CHECK_STR(e, "bad_field:play_id");
    fake_free(f);
}

PN_TEST(things_happen_while_speaking)
{
    fake_t *f = p_boot();
    for (int s = 0; s < 6; s++) for (int call = 0; call < 2; call++) {
        begin(f, 3, call ? "call" : "reply"); stream(f, 3, 0, 20); CHECK(f->play.on);
        switch (s) { case 0: f->sv.rec_on = true; pn_bus(f->c, PN_BUS_REC, 1, A1); break; case 1: f->sv.call_on = true; pn_bus(f->c, PN_BUS_CALL, 0, NULL); break; case 2: f->sv.set.dnd = true; pn_bus(f->c, PN_BUS_QUIET, 1, NULL); break; case 3: f->sv.set.say_reply = false; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); break; case 4: f->sv.batt = 5; pn_bus(f->c, PN_BUS_BATT, 5, NULL); break; default: f->sv.night = true; pn_bus(f->c, PN_BUS_QUIET, 1, NULL); }
        fake_settle(f); CHECK_INT(f->play.on, call); CHECK_INT(pn_playing(f->c), call); if (!call) { CHECK_STR(evt(f, -1), "3 stopped 0"); clean(f); } else { end(f, 3); fake_run(f, 2500); CHECK_STR(evt(f, -1), "3 done 0"); }
        f->sv.rec_on = f->sv.call_on = f->sv.set.dnd = f->sv.night = false; f->sv.set.say_reply = true; f->sv.batt = 80; fake_push_clear(f);
    }
    /* 关机：停下来，告诉手机 */
    begin(f, 4, "reply"); stream(f, 4, 0, 20); pn_power_off(f->c, PN_OFF_USER); fake_settle(f); CHECK_STR(evt(f, -1), "4 stopped 0"); clean(f);
    fake_free(f);
}

PN_TEST(volume_follows_settings)
{
    fake_t *f = p_boot(); f->vol = 99; begin(f, 1, "reply"); CHECK_INT(f->vol, 99); fr(f, 1, 0, 0); CHECK_INT(f->vol, 60);
    f->sv.set.vol = 35; f->sv.set.call_vol = 80; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); fake_settle(f); CHECK_INT(f->vol, 35);
    begin(f, 2, "call"); fr(f, 2, 0, 0); CHECK_INT(f->vol, 80); f->sv.set.call_vol = 90; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); fake_settle(f); CHECK_INT(f->vol, 90);
    pn_play_stop(f->c); fake_settle(f); f->vol = 99; f->sv.set.vol = 10; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); fake_settle(f); CHECK_INT(f->vol, 99);      /* 没在放就不去动喇叭 */
    fake_free(f);
}

/* ==================== 别的模块给的包源 ==================== */

typedef struct { int n, at, hold, err; } gen_t;
static int gen(pn_core_t *c, void *a, uint8_t *buf, size_t cap) { gen_t *g = a; (void)c; if (g->hold) { g->hold--; return PN_E_AGAIN; } if (g->at >= g->n) return g->err; CHECK(cap >= 1275); return t_pkt(buf, 0, g->at++); }

PN_TEST(packets_from_a_module)
{
    fake_t *f = p_boot(); gen_t g = { .n = 50, .hold = 5 };
    int id = pn_play(f->c, PNE_PLAY_KIND_TONE, gen, &g); CHECK(id >= 0); CHECK(pn_playing(f->c)); fake_run(f, 5000); CHECK_INT(g_n, 50); SEQ(0, 0, 0, 50); clean(f); CHECK_INT(fake_push_n(f, "play_evt"), 0);      /* 不是手机要放的，不告诉手机 */
    /* 源坏了、给的长度离谱：停下 */
    g = (gen_t){ .n = 3, .err = PN_E_IO }; pn_play(f->c, PNE_PLAY_KIND_TONE, gen, &g); fake_run(f, 1000); clean(f); g = (gen_t){ .n = 0, .err = 1276 }; pn_play(f->c, PNE_PLAY_KIND_TONE, gen, &g); fake_run(f, 100); clean(f);
    g = (gen_t){ .n = 0 }; pn_play(f->c, PNE_PLAY_KIND_TONE, gen, &g); fake_run(f, 100); clean(f);                                                                       /* 一包都没有 */
    /* 不让放、参数不对 */
    f->sv.quiet = true; CHECK_INT(pn_play(f->c, PNE_PLAY_KIND_TONE, gen, &g), PN_E_STATE); f->sv.quiet = false; CHECK_INT(pn_play(f->c, PNE_PLAY_KIND_TONE, NULL, NULL), PN_E_ARG); CHECK_INT(pn_play(f->c, PNE_PLAY_KIND__N, gen, &g), PN_E_ARG); clean(f);
    /* 手机要说话，顶掉它；反过来也一样 */
    g = (gen_t){ .n = 500 }; pn_play(f->c, PNE_PLAY_KIND_TONE, gen, &g); fake_run(f, 500); int at = g.at; begin(f, 1, "reply"); fake_run(f, 1000); CHECK_INT(g.at, at); CHECK(pn_playing(f->c)); g.at = 0; pn_play(f->c, PNE_PLAY_KIND_TONE, gen, &g); CHECK_INT(f->sv.n_fast, 0); fake_settle(f); CHECK_STR(evt(f, -1), "1 stopped 0"); pn_play_stop(f->c); fake_settle(f); clean(f); at = g.at; fake_run(f, 1000); CHECK_INT(g.at, at);      /* 停了就不再去要 */
    fake_free(f);
}

/* ==================== 本机录音 ==================== */

static fake_t *r_boot(int segs, int pk) { fake_t *f = p_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = segs, .pk = pk }); fake_run(f, 15000); fake_in(f, PN_IN_GO, PN_PG_RECORD, 0, A1); fake_settle(f); CHECK(!f->mounted[PN_VOL_SD]); return f; }

PN_TEST(recording_plays_through)
{
    fake_t *f = r_boot(3, 100); CHECK(vm(f)->can_play); CHECK_STR(vm(f)->dur_text, "00:18");
    f->lane[PN_LANE_SD].hold = true; tap_play(f, 1); CHECK(vm(f)->playing); CHECK_STR(vm(f)->pos_text, "00:00"); CHECK(!f->play.on); f->lane[PN_LANE_SD].hold = false; fake_settle(f); CHECK(f->play.on); CHECK_INT(f->vol, 60);      /* 录音盘要先上电，按下去马上有反应 */
    /* 进度跟着走，跨过段不断音 */
    for (int s = 1; s <= 17; s++) { fake_run(f, 1000); CHECK_STR(vm(f)->pos_text, Q("00:%02d", s)); CHECK(vm(f)->pos_ms <= (uint32_t)s * 1000 && vm(f)->pos_ms + 700 > (uint32_t)s * 1000); }
    fake_run(f, 2000); CHECK_INT(g_n, 300); SEQ(0, 1, 0, 100); SEQ(100, 2, 0, 100); SEQ(200, 3, 0, 100); CHECK(!vm(f)->playing); CHECK_STR(vm(f)->pos_text, "00:00"); CHECK_INT(fake_trace_n(f, PN_T_AUDIO_UNDERRUN), 0); CHECK_INT(fake_push_n(f, "play_evt"), 0);
    /* 放完 10 秒后录音盘照样断电 */
    fake_run(f, 11000); CHECK(!f->mounted[PN_VOL_SD]); clean(f);
    /* 下一段早就读好了：录音盘忙上几秒也不断音 */
    g_n = 0; tap_play(f, 1); fake_run(f, 1000); f->lane[PN_LANE_SD].hold = true; fake_run(f, 8000); CHECK_STR(vm(f)->pos_text, "00:09"); f->lane[PN_LANE_SD].hold = false; fake_run(f, 10000); CHECK_INT(g_n, 300); SEQ(100, 2, 0, 100); SEQ(200, 3, 0, 100); CHECK_INT(fake_trace_n(f, PN_T_AUDIO_UNDERRUN), 0); clean(f);
    fake_free(f);
}

PN_TEST(seek_and_pause)
{
    fake_t *f = r_boot(3, 100); fake_in(f, PN_IN_REC_SEEK, 7000, 0, A1); fake_settle(f); CHECK(vm(f)->playing); CHECK_STR(vm(f)->pos_text, "00:07"); REQUIRE(g_n > 0); SEQ(0, 2, 16, 40);      /* 第 2 段从 6 秒开始，一包 60 毫秒：跨过 7 秒的那一包是第 16 包 */
    fake_run(f, 1600); CHECK_STR(vm(f)->pos_text, "00:08");
    /* 手上这一段里跳：不再读录音盘 */
    fake_run(f, 500); int rd = f->fs_ops[FK_READ]; g_n = 0; fake_in(f, PN_IN_REC_SEEK, 6000, 0, A1); fake_settle(f); CHECK_INT(f->fs_ops[FK_READ], rd); CHECK_STR(vm(f)->pos_text, "00:06"); SEQ(0, 2, 0, 20);
    /* 往前跳一段、往后跳一段 */
    g_n = 0; fake_in(f, PN_IN_REC_SEEK, 0, 0, A1); fake_settle(f); SEQ(0, 1, 0, 20); g_n = 0; fake_in(f, PN_IN_REC_SEEK, 17000, 0, A1); fake_settle(f); CHECK_INT(g_n, 100 - 83); SEQ(0, 3, 83, 100); fake_run(f, 1500); CHECK(!vm(f)->playing); CHECK_STR(vm(f)->pos_text, "00:00");
    /* 超过总长、负的 */
    g_n = 0; fake_in(f, PN_IN_REC_SEEK, 999999, 0, A1); fake_settle(f); SEQ(0, 1, 0, 20); tap_play(f, 0); fake_in(f, PN_IN_REC_SEEK, -5, 0, A1); fake_settle(f); CHECK(!vm(f)->playing);
    /* 停在哪，从哪接着放 */
    fake_in(f, PN_IN_REC_SEEK, 0, 0, A1); fake_run(f, 3100); tap_play(f, 0); fake_settle(f); CHECK(!f->play.on); CHECK(!vm(f)->playing); CHECK_STR(vm(f)->pos_text, "00:03"); uint32_t pos = vm(f)->pos_ms; fake_run(f, 20000); CHECK_STR(vm(f)->pos_text, "00:03"); g_n = 0; tap_play(f, 1); fake_settle(f); REQUIRE(g_n > 0); CHECK_INT(g_fed[0], 10000 + (int)pos / 60); CHECK(vm(f)->pos_ms >= pos);
    /* 连着拖十几下：只认最后一下 */
    for (int i = 0; i < 15; i++) fake_in(f, PN_IN_REC_SEEK, i * 1100, 0, A1); g_n = 0; fake_in(f, PN_IN_REC_SEEK, 13000, 0, A1); fake_settle(f); CHECK_STR(vm(f)->pos_text, "00:13"); REQUIRE(g_n > 0); SEQ(0, 3, 16, 40); fake_run(f, 6000); CHECK(!vm(f)->playing); CHECK_INT(g_n, 100 - 16); clean(f);
    /* 离开这一页：停，回来从头 */
    tap_play(f, 1); fake_run(f, 2000); fake_in(f, PN_IN_BACK, 0, 0, ""); fake_settle(f); clean(f); fake_in(f, PN_IN_GO, PN_PG_RECORD, 0, A1); CHECK_STR(vm(f)->pos_text, "00:00");
    fake_free(f);
}

/* 换一条放：前一条还在读的那一段，读好了也不能当成这一条的 */
PN_TEST(switch_recording_while_reading)
{
    fake_t *f = r_boot(1, 100); t_add(f, &(t_rec_t){ .id = A2, .segs = 1, .pk = 37, .start = T0 - 90000 });
    tap_play(f, 1); fake_run(f, 100); fake_in(f, PN_IN_GO, PN_PG_RECORD, 0, A2); fake_in(f, PN_IN_REC_PLAY, 1, 0, A2); fake_run(f, 100); tap_play(f, 0);      /* 两条的段表都进了内存 */
    fake_in(f, PN_IN_GO, PN_PG_RECORD, 0, A1); f->lane[PN_LANE_SD].hold = true; tap_play(f, 1); fake_settle(f); fake_in(f, PN_IN_GO, PN_PG_RECORD, 0, A2); fake_in(f, PN_IN_REC_PLAY, 1, 0, A2); fake_settle(f); CHECK(vm(f)->playing); g_n = 0;
    f->lane[PN_LANE_SD].hold = false; fake_run(f, 8000); CHECK_INT(g_n, 37); SEQ(0, 1, 0, 37); CHECK(!vm(f)->playing); clean(f);
    fake_free(f);
}

/* 一段 60 秒、上千包：跳到段尾要跳过很多包，分几次做，不占住核心线程 */
PN_TEST(seek_near_the_end_of_a_long_segment)
{
    fake_t *f = r_boot(2, 1000); CHECK_STR(vm(f)->dur_text, "02:00"); f->step_ms_max = 0; fake_in(f, PN_IN_REC_SEEK, 59000, 0, A1); fake_run(f, 100); REQUIRE(g_n > 0); SEQ(0, 1, 983, 1000); fake_run(f, 2500); SEQ(17, 2, 0, 10); CHECK_STR(vm(f)->pos_text, "01:01"); printf("  跳到段尾，核心线程一步最久 %.2f ms（宿主，带内存检查）\n", f->step_ms_max); CHECK_INT(fake_trace_n(f, PN_T_AUDIO_UNDERRUN), 0);
    fake_free(f);
}

PN_TEST(broken_segments)
{
    fake_t *f = r_boot(4, 50);
    /* 第 2 段不见了、第 3 段中间坏了一个字节：能放的照放 */
    size_t n; uint8_t *d = t_seg(3, 50, &n); d[n / 2] ^= 0x40; fake_fs_put(f, PN_VOL_SD, D1 "/seg_0003.opus", d, n); free(d); t_del(f, D1 "/seg_0002.opus"); CHECK(!fake_fs_has(f, PN_VOL_SD, D1 "/seg_0002.opus"));
    tap_play(f, 1); fake_run(f, 15000); SEQ(0, 1, 0, 50); CHECK(g_n >= 50 + 16 + 50 && g_n < 150); SEQ(50, 3, 0, 16); SEQ(g_n - 50, 4, 0, 50); CHECK(!vm(f)->playing); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OFF);
    /* 段表坏了：从段文件重新算出来 */
    g_n = 0; fake_reboot(f); fake_run(f, 3000); fake_fs_put(f, PN_VOL_SD, D1 "/index.jsonl", "乱七八糟\n", 13); fake_in(f, PN_IN_GO, PN_PG_RECORD, 0, A1); tap_play(f, 1); fake_run(f, 1000); CHECK(vm(f)->playing); SEQ(0, 1, 0, 20); tap_play(f, 0);
    /* 整场都读不出来：说一声，不停在「正在放」 */
    fake_run(f, 15000); fake_in(f, PN_IN_HOME, 0, 0, ""); fake_in(f, PN_IN_GO, PN_PG_RECORD, 0, A1); t_del(f, D1 "/seg_0001.opus"); t_del(f, D1 "/seg_0003.opus"); t_del(f, D1 "/seg_0004.opus"); g_n = 0; tap_play(f, 1); fake_run(f, 2000); CHECK_INT(g_n, 0); CHECK(!vm(f)->playing); CHECK_STR(vm(f)->foot, "这段声音放不出来"); clean(f);
    fake_free(f);
}

PN_TEST(storage_in_trouble)
{
    fake_t *f = r_boot(2, 100);
    /* 录音盘线程一直忙：12 秒后说放不出来，不一直转圈 */
    f->lane[PN_LANE_SD].hold = true; tap_play(f, 1); fake_run(f, 11500); CHECK(vm(f)->playing); fake_run(f, 800); CHECK(!vm(f)->playing); CHECK_STR(vm(f)->foot, "这段声音放不出来"); f->lane[PN_LANE_SD].hold = false; fake_run(f, 1000); clean(f);
    /* 排不进去：过一会儿再排，不丢 */
    f->lane[PN_LANE_SD].again = 3; g_n = 0; tap_play(f, 1); fake_run(f, 4000); CHECK(vm(f)->playing); SEQ(0, 1, 0, 30); tap_play(f, 0); f->lane[PN_LANE_SD].again = 0;
    /* 等段表的时候手机一直在推进度：不能当成读了好几次都读不出来 */
    fake_reboot(f); fake_run(f, 15000); fake_in(f, PN_IN_GO, PN_PG_RECORD, 0, A1); f->lane[PN_LANE_SD].hold = true; tap_play(f, 1); for (int i = 1; i <= 8; i++) RPC_OK(f, "rec_state_put", Q("{\"id\":\"" A1 "\",\"state\":\"uploading\",\"pct\":%d}", i * 10)); fake_run(f, 500); CHECK(vm(f)->playing); CHECK_STR(vm(f)->state, "正在传 80%"); g_n = 0; f->lane[PN_LANE_SD].hold = false; fake_run(f, 500); CHECK(f->play.on); SEQ(0, 1, 0, 30); tap_play(f, 0);
    /* 段表真的读不出来：试几次就说，不无休止地试 */
    fake_reboot(f); fake_run(f, 3000); fake_in(f, PN_IN_GO, PN_PG_RECORD, 0, A1); fake_settle(f); int ops = f->fs_ops[FK_OPEN]; fake_fs_fail(f, PN_VOL_SD, FK_OPEN, 0, 99, PN_E_IO, false); tap_play(f, 1); fake_run(f, 3000); CHECK(!vm(f)->playing); CHECK(f->fs_ops[FK_OPEN] - ops < 30); clean(f);
    fake_free(f);
}

PN_TEST(interrupted_playback)
{
    static const struct { const char *foot; int why; } W[] = { { "正在录音，录完再听", 0 }, { "正在通话，打完再听", 1 }, { "勿扰开着，不出声", 2 }, { "电量太低，先接电源再听", 3 } };
    fake_t *f = r_boot(3, 100);
    for (int i = 0; i < 4; i++) {
        fake_in(f, PN_IN_REC_SEEK, 2000, 0, A1); fake_run(f, 1100); CHECK(f->play.on);
        if (W[i].why == 0) { f->sv.rec_on = true; pn_bus(f->c, PN_BUS_REC, 1, A2); } else if (W[i].why == 1) { f->sv.call_on = true; pn_bus(f->c, PN_BUS_CALL, 0, NULL); } else if (W[i].why == 2) { f->sv.set.dnd = true; pn_bus(f->c, PN_BUS_QUIET, 1, NULL); } else { f->sv.batt = 5; pn_bus(f->c, PN_BUS_BATT, 5, NULL); }
        fake_settle(f); clean(f); CHECK_STR(vm(f)->foot, W[i].foot); CHECK_STR(vm(f)->pos_text, "00:03");
        tap_play(f, 1); CHECK(!vm(f)->playing); CHECK_STR(vm(f)->foot, W[i].foot); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE);
        f->sv.rec_on = f->sv.call_on = f->sv.set.dnd = false; f->sv.batt = 80;
        tap_play(f, 1); fake_run(f, 100); CHECK(vm(f)->playing); CHECK_STR(vm(f)->pos_text, "00:03"); tap_play(f, 0);                               /* 事情完了，从刚才的地方接着放 */
    }
    f->sv.ota_on = true; tap_play(f, 1); CHECK_STR(vm(f)->foot, "现在不能放，等一会儿"); f->sv.ota_on = false;
    f->sv.night = true; tap_play(f, 1); CHECK(vm(f)->playing); fake_run(f, 100); CHECK(f->play.on); f->sv.night = false;                            /* 夜里自己点开的，放 */
    /* 手机要朗读回复：顶掉，手机放完不会自己接着放 */
    begin(f, 1, "reply"); stream(f, 1, 0, 5); CHECK(!vm(f)->playing); end(f, 1); fake_run(f, 3000); CHECK(!vm(f)->playing); clean(f);
    /* 正放着，手机把它删了 */
    tap_play(f, 1); fake_run(f, 500); RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\"}"); clean(f); CHECK_STR(vm(f)->title, "这条记录不在了");
    fake_free(f);
}

/* ==================== Ogg ==================== */

static cJSON *samples(void) { static char b[200000]; FILE *h = fopen("protocol/fixtures/ogg.json", "rb"); size_t n = h ? fread(b, 1, sizeof b - 1, h) : 0; if (h) fclose(h); b[n] = 0; return cJSON_Parse(b); }
static uint8_t *hex(const char *s, size_t *n) { *n = strlen(s) / 2; uint8_t *d = malloc(*n + 1); for (size_t i = 0; i < *n; i++) { unsigned x; sscanf(s + 2 * i, "%2x", &x); d[i] = (uint8_t)x; } return d; }

PN_TEST(ogg_samples)
{
    cJSON *j = samples(); REQUIRE(j); const cJSON *c, *p; static uint8_t buf[1275]; ogg_rd_t o; size_t n, m; int seen = 0;
    cJSON_ArrayForEach(c, t_at(j, "crc")) { uint8_t *d = hex(pn_js(c, "hex", ""), &n); CHECK_INT((int64_t)t_ogg_crc(d, n), (int64_t)pn_jn(c, "crc", -1)); free(d); }
    /* 一包不少，内容一样 */
    cJSON_ArrayForEach(c, t_at(j, "cases")) {
        uint8_t *d = hex(pn_js(c, "ogg", ""), &n); ogg_open(&o, d, (uint32_t)n);
        cJSON_ArrayForEach(p, t_at(c, "packets")) { uint8_t *w = hex(p->valuestring, &m); if (m) { int k = ogg_next(&o, buf, sizeof buf); CHECK_INT(k, (int)m); if (k == (int)m) CHECK_MEM(buf, w, m); seen++; } free(w); }
        CHECK_INT(ogg_next(&o, buf, sizeof buf), 0); CHECK_INT(ogg_next(&o, buf, sizeof buf), 0); free(d);
    }
    CHECK(seen > 60);
    /* 一包多长，看包头（RFC 6716 §3.1）：固件录的 60 毫秒；20、10 毫秒；一包两帧、三帧；CELT 2.5 毫秒两帧 */
    static const struct { uint8_t p[2]; int ms; } T[] = { { { 0x58 }, 60 }, { { 0x48 }, 20 }, { { 0x40 }, 10 }, { { 0x49 }, 40 }, { { 0x4B, 3 }, 60 }, { { 0x78 }, 20 }, { { 0x70 }, 10 }, { { 0x81 }, 5 }, { { 0xF8 }, 20 } }; for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) CHECK_INT(ogg_pkt_ms(T[i].p, 2), T[i].ms); CHECK_INT(ogg_pkt_ms(T[0].p, 0), 0);
    /* 坏了的：读到坏页就停，前面的好页照样算数 */
    cJSON_ArrayForEach(c, t_at(j, "broken")) { uint8_t *d = hex(pn_js(c, "ogg", ""), &n); int k = 0; ogg_open(&o, d, (uint32_t)n); while (ogg_next(&o, buf, sizeof buf) > 0) k++; if (k != (int)pn_jn(c, "n_packets", -1)) { pn_fails++; printf("  %s：取出 %d 包，应为 %d\n", pn_js(c, "why", ""), k, (int)pn_jn(c, "n_packets", -1)); } free(d); }
    /* 在每个字节上截断、翻一位：不越界（有地址检查），取出来的包不会比原来多 */
    uint8_t *d = t_seg(1, 40, &n);
    for (size_t k = 0; k <= n; k++) { uint8_t *x = malloc(k + 1); memcpy(x, d, k); ogg_open(&o, x, (uint32_t)k); int q = 0; while (ogg_next(&o, buf, sizeof buf) > 0) q++; CHECK(q <= 40); free(x); }
    for (size_t k = 0; k < n; k++) { d[k] ^= (uint8_t)(1u << (k % 8)); ogg_open(&o, d, (uint32_t)n); int q = 0; while (ogg_next(&o, buf, sizeof buf) > 0) q++; CHECK(q < 40 || k >= n); d[k] ^= (uint8_t)(1u << (k % 8)); }
    /* 放不下的包跳过，不写出界 */
    ogg_open(&o, d, (uint32_t)n); int q = 0, r; while ((r = ogg_next(&o, buf, 50)) > 0) { CHECK(r <= 50); q++; } CHECK(q > 0 && q < 40);
    free(d); cJSON_Delete(j);
}

/* ==================== 收尾 ==================== */

PN_TEST(wipe_leaves_nothing)
{
    fake_t *f = r_boot(2, 100); tap_play(f, 1); fake_run(f, 1000); CHECK(f->play.on); pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); clean(f); play_rec_t p; play_rec_get(f->c, &p); CHECK_STR(p.id, ""); CHECK(!p.on && !p.paused);
    fake_free(f);
    f = p_boot(); begin(f, 1, "reply"); for (int i = 0; i < 100; i++) fr(f, 1, i, i); int n = fake_push_n(f, "play_evt"), live = g_live, left = 0; for (int i = 0; i < 64 * 1024; i++) left += g_ring[i] != 0; CHECK(left > 4000); pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); clean(f); left = 0; for (int i = 0; i < 64 * 1024; i++) left += g_ring[i] != 0; CHECK_INT(left, 0); CHECK_INT(fake_push_n(f, "play_evt"), n + 1); CHECK_STR(evt(f, -1), "1 stopped 0"); CHECK(g_live <= live);
    fake_run(f, 10000); CHECK(!pn_playing(f->c));
    fake_free(f);
}

PN_TEST(hundred_rounds)
{
    fake_t *f = r_boot(3, 100); gen_t g = { .n = 1 << 30 }; tap_play(f, 1); fake_run(f, 1000); tap_play(f, 0); fake_run(f, 1000); int live = g_live;
    for (int i = 0; i < 100; i++) {
        switch (i % 5) {
        case 0: tap_play(f, 1); fake_run(f, (i * 37) % 900); if (i & 1) tap_play(f, 0); break;
        case 1: begin(f, i & 255, "reply"); stream(f, i & 255, 0, i % 40); if (i % 3) end(f, i & 255); fake_run(f, (i * 53) % 700); break;
        case 2: g.at = 0; pn_play(f->c, PNE_PLAY_KIND_TONE, gen, &g); fake_run(f, (i * 29) % 400); break;
        case 3: fake_in(f, PN_IN_REC_SEEK, (i * 997) % 18000, 0, A1); fake_run(f, (i * 71) % 300); fake_in(f, PN_IN_REC_SEEK, (i * 1997) % 18000, 0, A1); break;
        default: f->lane[PN_LANE_SD].hold = true; tap_play(f, 1); fake_run(f, 50); pn_play_stop(f->c); f->lane[PN_LANE_SD].hold = false; fake_run(f, 50);
        }
        if (i % 7 == 0) { f->sv.linked = !f->sv.linked; pn_bus(f->c, PN_BUS_SESSION, f->sv.linked, NULL); if (!f->sv.linked) { fake_settle(f); f->sv.linked = true; } }
        fake_push_clear(f);
    }
    pn_play_stop(f->c); fake_run(f, 1000); clean(f); CHECK_INT(g_live, live);
    g_n = 0; tap_play(f, 1); fake_run(f, 500); CHECK(vm(f)->playing); CHECK(g_n > 10);
    fake_free(f);
}

PN_MAIN()
