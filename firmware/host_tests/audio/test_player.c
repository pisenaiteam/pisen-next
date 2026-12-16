#include "pn_test.h"
#include "pau_player.h"
#include "sig.h"

#define PCM_CAP (240 * PAU_OUT_MS)
#define PK_CAP  4096
static uint8_t PK[PK_CAP];
static int16_t PCM[PCM_CAP];
static pau_player_t P;

/* 假的 Opus 包：第一个字节照 RFC 6716 写（16 kHz SILK、60 ms、一帧），第二个字节是内容编号 */
#define PKT60 ((11 << 3) | 0)
#define LEVEL 10000                               /* 解出来是一段直流，哪里有跳变一眼就看得出 */

static struct { uint8_t id; pn_play_st_t st; long at; } EV[64];
static int EVN;
static long POS;                                  /* 已经放出去多少点 */
static long SOUND;                                /* 其中不是 0 的点数 */
static int JUMP;                                  /* 相邻两点最大的跳变 */
static int16_t PREV;

static void setup(void)
{
    pau_player_init(&P, PK, PK_CAP, PCM, PCM_CAP);
    EVN = 0; POS = SOUND = 0; JUMP = 0; PREV = 0;
}

static int feed(uint8_t id, int tag)
{
    uint8_t pkt[180] = { PKT60, (uint8_t)tag };
    return pau_player_feed(&P, id, pkt, sizeof pkt);
}

static bool decode_one(void)
{
    static int16_t out[PAU_DEC_MAX];
    uint8_t buf[PAU_PKT_IN_MAX];
    uint32_t gen;
    const int n = pau_player_take(&P, buf, &gen);
    if (n < 0) return false;
    for (int i = 0; i < 2880; i++) out[i] = LEVEL;
    pau_player_put(&P, gen, out, 2880);
    return true;
}

static void pull(int blocks, bool dec)
{
    int16_t b[PAU_OUT_BLK];
    for (int k = 0; k < blocks; k++) {
        while (dec && decode_one()) { }
        pau_player_pull(&P, b, PAU_OUT_BLK);
        for (int i = 0; i < PAU_OUT_BLK; i++) {
            const int d = abs(b[i] - PREV);
            if (d > JUMP) JUMP = d;
            SOUND += b[i] != 0;
            PREV = b[i];
        }
        POS += PAU_OUT_BLK;
        while (EVN < 64 && pau_player_event(&P, &EV[EVN].id, &EV[EVN].st)) EV[EVN++].at = POS;
    }
}

#define SMOOTH (LEVEL / 240 + 2)                  /* 5 ms 走完全程时每点的变化 */

PN_TEST(packet_duration)
{
    static const struct { uint8_t b0, b1; int n; int want; } K[] = {
        { 8 << 3, 0, 2, 480 }, { 11 << 3, 0, 2, 2880 }, { 12 << 3, 0, 2, 480 }, { 13 << 3, 0, 2, 960 },
        { 16 << 3, 0, 2, 120 }, { 19 << 3, 0, 2, 960 }, { (19 << 3) | 1, 0, 2, 1920 }, { (19 << 3) | 3, 3, 2, 2880 },
        { (11 << 3) | 2, 0, 2, 5760 }, { (11 << 3) | 3, 3, 2, -1 /* 180 ms，超了 */ }, { (19 << 3) | 3, 0, 2, -1 }, { (19 << 3) | 3, 0, 1, -1 } };
    for (size_t i = 0; i < sizeof K / sizeof K[0]; i++) {
        const uint8_t p[2] = { K[i].b0, K[i].b1 };
        CHECK_INT(pau_opus_dur(p, K[i].n), K[i].want);
    }
    CHECK_INT(pau_opus_dur(NULL, 0), -1);
}

PN_TEST(normal_speech)
{
    setup();
    pau_player_open(&P, 7);
    CHECK(pau_player_busy(&P) && !pau_player_speaking(&P));
    for (int i = 0; i < 20; i++) CHECK_INT(feed(7, i), PN_OK);
    CHECK_INT(pau_player_buffered_ms(&P), 1200);
    CHECK_INT(pau_player_eof(&P, 7), PN_OK);
    pull(60, true);
    CHECK(pau_player_speaking(&P));
    pull(70, true);
    CHECK_INT(EVN, 2);
    CHECK_INT(EV[0].st, PN_PLAY_STARTED);
    CHECK_INT(EV[0].id, 7);
    CHECK_INT(EV[0].at, PAU_OUT_BLK);             /* 数据早就够了，第一块就开口 */
    CHECK_INT(EV[1].st, PN_PLAY_DONE);
    CHECK_INT(EV[1].at, 20 * 2880);               /* 一点不多一点不少 */
    CHECK(SOUND >= 20 * 2880 - 4 && SOUND <= 20 * 2880);
    CHECK(JUMP <= SMOOTH);
    CHECK(!pau_player_busy(&P));
    CHECK_INT(pau_player_buffered_ms(&P), 0);
}

PN_TEST(waits_until_300_ms_ahead)
{
    setup();
    pau_player_open(&P, 1);
    for (int i = 0; i < 4; i++) feed(1, i);
    pull(50, true);
    CHECK_INT(EVN, 0);
    CHECK_INT(SOUND, 0);
    feed(1, 4);
    pull(2, true);
    CHECK_INT(EVN, 1);
    CHECK_INT(EV[0].st, PN_PLAY_STARTED);
}

PN_TEST(short_and_empty)
{
    for (int n = 0; n <= 5; n++) {                /* 0–300 ms 的短句，含「比解码缓冲长、比预存短」那一档 */
        setup();
        pau_player_open(&P, 2);
        for (int i = 0; i < n; i++) feed(2, i);
        pau_player_eof(&P, 2);
        pull(50, true);
        CHECK_INT(EVN, n ? 2 : 1);
        CHECK_INT(EV[EVN - 1].st, PN_PLAY_DONE);
        CHECK(SOUND >= n * 2880 - 4);
    }
}

PN_TEST(network_gap_is_silent_and_smooth)
{
    setup();
    pau_player_open(&P, 3);
    for (int i = 0; i < 6; i++) feed(3, i);
    pull(60, true);                               /* 放完 360 ms 后断了 */
    CHECK_INT(P.starves, 1);
    CHECK(pau_player_speaking(&P));               /* 还没说完，仍然算在说 */
    CHECK_INT(P.ahead, (PAU_PLAY_AHEAD_MS + PAU_PLAY_AHEAD_STEP) * PAU_OUT_MS);
    for (int i = 0; i < 7; i++) feed(3, i);
    pull(3, true);
    CHECK_INT(P.st, 1);                           /* 断过一次，要多攒 150 ms */
    feed(3, 8);
    pull(10, true);
    pau_player_eof(&P, 3);
    pull(100, true);
    CHECK_INT(EVN, 2);                            /* STARTED 只报一次 */
    CHECK_INT(EV[1].st, PN_PLAY_DONE);
    CHECK(SOUND > 14 * 2880 - 1500);              /* 除了渐弱的尾巴，断流前剩下的声音没丢 */
    CHECK(JUMP <= SMOOTH);
}

PN_TEST(stop_fades_out)
{
    setup();
    pau_player_open(&P, 4);
    for (int i = 0; i < 20; i++) feed(4, i);
    pull(30, true);
    pau_player_stop(&P);
    CHECK_INT(feed(4, 9), PN_E_STATE);
    const long at = POS;
    pull(5, true);
    CHECK_INT(EVN, 2);
    CHECK_INT(EV[1].st, PN_PLAY_STOPPED);
    CHECK(EV[1].at - at <= (PAU_FADE_STOP_MS + 10) * PAU_OUT_MS);
    CHECK(JUMP <= SMOOTH);
    CHECK(!pau_player_busy(&P));
    pau_player_stop(&P);                          /* 没在放时喊停：什么也不发生 */
    pull(2, true);
    CHECK_INT(EVN, 2);
    pau_player_open(&P, 5);                       /* 还没开口就喊停 */
    feed(5, 0);
    pau_player_stop(&P);
    pull(1, true);
    CHECK_INT(EVN, 3);
    CHECK_INT(EV[2].st, PN_PLAY_STOPPED);
    CHECK_INT(EV[2].id, 5);
}

/* 剩下的声音不够渐弱 30 ms、或者最后一截不满 10 ms，也不许硬断 */
PN_TEST(endings_are_smooth_whatever_is_left)
{
    for (int extra = 0; extra < 4; extra++)
        for (int stop = 0; stop < 2; stop++) {
            setup();
            pau_player_open(&P, 1);
            for (int i = 0; i < 6; i++) feed(1, i);
            const uint8_t tiny[40] = { 16 << 3 };                  /* 2.5 ms 一包 */
            static int16_t out[2880];
            for (int i = 0; i < extra; i++) pau_player_feed(&P, 1, tiny, sizeof tiny);
            pau_player_eof(&P, 1);
            for (int i = 0; i < 2880; i++) out[i] = LEVEL;
            for (int b = 0; b < 60; b++) {
                uint8_t buf[PAU_PKT_IN_MAX];
                uint32_t gen;
                int n;
                while ((n = pau_player_take(&P, buf, &gen)) >= 0) pau_player_put(&P, gen, out, n == 40 ? 120 : 2880);
                if (stop && b == 35) pau_player_stop(&P);          /* 只剩 10 ms 多一点 */
                pull(1, false);
            }
            CHECK_INT(EVN, 2);
            CHECK_INT(EV[1].st, stop ? PN_PLAY_STOPPED : PN_PLAY_DONE);
            CHECK(JUMP <= SMOOTH);
        }
}

PN_TEST(decoder_failure_mid_sentence_is_smooth)
{
    setup();
    pau_player_open(&P, 1);
    for (int i = 0; i < 20; i++) feed(1, i);
    pull(20, true);
    uint8_t buf[PAU_PKT_IN_MAX];
    uint32_t gen;
    for (int k = 0; k < PAU_PLAY_BAD_MAX; ) {
        if (pau_player_take(&P, buf, &gen) >= 0) { pau_player_put(&P, gen, NULL, -1); k++; } else pull(1, false);
    }
    pull(2, false);
    CHECK_INT(EV[EVN - 1].st, PN_PLAY_FAILED);
    CHECK(JUMP <= SMOOTH);
}

PN_TEST(new_reply_replaces_old)
{
    setup();
    pau_player_open(&P, 1);
    for (int i = 0; i < 20; i++) feed(1, i);
    pull(30, true);
    uint8_t buf[PAU_PKT_IN_MAX];
    uint32_t gen;
    static int16_t stale[2880];
    while (pau_player_take(&P, buf, &gen) < 0) pull(1, false);     /* 解码任务手里正拿着旧的一包 */
    pau_player_open(&P, 2);
    for (int i = 0; i < 2880; i++) stale[i] = -20000;
    pau_player_put(&P, gen, stale, 2880);
    CHECK_INT(P.pcm_used, 0);                                      /* 旧声音不许混进新的一段 */
    for (int i = 0; i < 6; i++) feed(2, i);
    pau_player_eof(&P, 2);
    pull(60, true);
    CHECK_INT(EVN, 4);
    CHECK(EV[1].st == PN_PLAY_STOPPED && EV[1].id == 1);
    CHECK(EV[2].st == PN_PLAY_STARTED && EV[2].id == 2);
    CHECK(EV[3].st == PN_PLAY_DONE && EV[3].id == 2);
    CHECK(JUMP <= SMOOTH);
}

PN_TEST(full_queue_then_wraps_cleanly)
{
    setup();
    pau_player_open(&P, 1);
    int sent = 0, r;
    while ((r = feed(1, sent)) == PN_OK) sent++;
    CHECK_INT(r, PN_E_AGAIN);
    CHECK_INT(sent, PK_CAP / 184);
    int want = 0;
    for (int round = 0; round < 500; round++) {
        uint8_t buf[PAU_PKT_IN_MAX];
        uint32_t gen;
        const int n = pau_player_take(&P, buf, &gen);
        if (n > 0) {
            CHECK_INT(n, 180);
            CHECK_INT(buf[0], PKT60);
            CHECK_INT(buf[1], want & 0xFF);
            want++;
            static int16_t out[2880];
            pau_player_put(&P, gen, out, 2880);
        }
        while (feed(1, sent) == PN_OK) sent++;
        pull(6, false);
    }
    CHECK(want > 400);
}

PN_TEST(lost_packet_is_concealed)
{
    setup();
    pau_player_open(&P, 1);
    for (int i = 0; i < 10; i++) CHECK_INT(i == 4 ? pau_player_feed(&P, 1, NULL, 0) : feed(1, i), PN_OK);
    pau_player_eof(&P, 1);
    CHECK_INT(pau_player_buffered_ms(&P), 600);
    pull(80, true);
    CHECK_INT(EVN, 2);
    CHECK_INT(EV[1].at, 10 * 2880);               /* 时长不变 */
    CHECK_INT(P.lost, 1);
}

PN_TEST(garbage_fails_after_half_a_second)
{
    setup();
    pau_player_open(&P, 1);
    for (int i = 0; i < 20; i++) feed(1, i);
    uint8_t buf[PAU_PKT_IN_MAX];
    uint32_t gen;
    int n = 0;
    while (pau_player_take(&P, buf, &gen) >= 0) { pau_player_put(&P, gen, NULL, -1); n++; }
    CHECK_INT(n, PAU_PLAY_BAD_MAX);
    pull(1, false);
    CHECK_INT(EVN, 1);
    CHECK_INT(EV[0].st, PN_PLAY_FAILED);
    /* 偶尔坏一包不算失败 */
    pau_player_open(&P, 2);
    for (int i = 0; i < 20; i++) feed(2, i);
    pau_player_eof(&P, 2);
    CHECK(pau_player_take(&P, buf, &gen) > 0);
    pau_player_put(&P, gen, NULL, -1);
    pull(150, true);
    CHECK_INT(EV[EVN - 1].st, PN_PLAY_DONE);
}

PN_TEST(gives_up_when_nothing_arrives)
{
    setup();
    pau_player_open(&P, 1);
    pull(PAU_PLAY_WAIT_MS / 10 - 1, true);
    CHECK_INT(EVN, 0);
    pull(2, true);
    CHECK_INT(EVN, 1);
    CHECK_INT(EV[0].st, PN_PLAY_FAILED);
}

PN_TEST(wrong_id_and_bad_args)
{
    setup();
    CHECK_INT(feed(1, 0), PN_E_STATE);
    CHECK_INT(pau_player_eof(&P, 1), PN_E_STATE);
    pau_player_open(&P, 1);
    CHECK_INT(feed(2, 0), PN_E_STATE);
    CHECK_INT(pau_player_eof(&P, 2), PN_E_STATE);
    const uint8_t bad[2] = { (19 << 3) | 3, 0 };
    CHECK_INT(pau_player_feed(&P, 1, bad, 2), PN_E_ARG);
    static uint8_t big[PAU_PKT_IN_MAX + 1] = { PKT60 };
    CHECK_INT(pau_player_feed(&P, 1, big, sizeof big), PN_E_TOOBIG);
    pau_player_eof(&P, 1);
    CHECK_INT(feed(1, 0), PN_E_STATE);
}

/* 乱序地开、喂、停、切、卡顿：每一段恰好有一个结局，声音始终没有跳变 */
PN_TEST(soak)
{
    setup();
    int opened = 0, ended = 0, started = 0;
    uint8_t id = 0;
    for (int i = 0; i < 60000; i++) {
        const double r = sig_uni();
        if (r < 0.004 || !pau_player_busy(&P)) { pau_player_open(&P, ++id); opened++; }
        else if (r < 0.006) pau_player_stop(&P);
        else if (r < 0.010) pau_player_eof(&P, id);
        else if (r < 0.175) { if (sig_uni() < 0.05) pau_player_feed(&P, id, NULL, 0); else feed(id, i); }
        if (sig_uni() < 0.5) decode_one();
        pull(1, false);
        for (int k = 0; k < EVN; k++) { if (EV[k].st == PN_PLAY_STARTED) started++; else ended++; }
        EVN = 0;
        CHECK(P.pk_used <= P.pk_cap && P.pcm_used <= P.pcm_cap);
    }
    CHECK(opened - ended <= 1);
    CHECK(started > 50 && started <= opened);
    CHECK(P.starves > 50);
    CHECK(JUMP <= SMOOTH);
    printf("  开了 %d 段，出声 %d 段，断流 %u 次\n", opened, started, (unsigned)P.starves);
}

PN_MAIN()
