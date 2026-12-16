/* 用真的 libopus 把整条上行、下行跑通：
 *   四颗麦的合成信号 → pau_mic → 60 ms 一包 → libopus → 三个出口 → 自己写的 Ogg → ffmpeg 解开再比
 *   16 kHz 的码流 → 直接解成 48 kHz → pau_player → pau_spk
 * 编码参数和固件里给 esp_audio_codec 的一致（16 kHz 单声道、60 ms、VOIP、24 kbps、可变码率、复杂度 0）。
 * 这里验的是参数和数据流，不是乐鑫那份库；乐鑫的库在 test_apps/audio 里跑。 */
#include "pn_test.h"
#include "opus/opus.h"
#include "pau_player.h"
#include "pau_spk.h"
#include "pau_uplink.h"
#include "sig.h"

static OpusEncoder *new_enc(void)
{
    int e;
    OpusEncoder *c = opus_encoder_create(16000, 1, OPUS_APPLICATION_VOIP, &e);
    opus_encoder_ctl(c, OPUS_SET_BITRATE(24000));
    opus_encoder_ctl(c, OPUS_SET_VBR(1));
    opus_encoder_ctl(c, OPUS_SET_COMPLEXITY(0));
    return c;
}

/* ---------- 最小的 Ogg Opus 写入（RFC 3533、RFC 7845），只给测试用 ---------- */
typedef struct { FILE *f; uint32_t seq; uint64_t gran; uint8_t seg[255]; int nseg; uint8_t body[65536]; int len; int pkts; } ogg_t;

static uint32_t crc_ogg(uint32_t c, const uint8_t *d, int n)
{
    while (n--) { c ^= (uint32_t)*d++ << 24; for (int i = 0; i < 8; i++) c = c & 0x80000000u ? c << 1 ^ 0x04C11DB7u : c << 1; }
    return c;
}
static void page(ogg_t *o, int flags)
{
    uint8_t h[27 + 255] = { 'O', 'g', 'g', 'S', 0, (uint8_t)flags };
    for (int i = 0; i < 8; i++) h[6 + i] = (uint8_t)(o->gran >> (8 * i));
    h[14] = 0x50; h[15] = 0x4E;
    for (int i = 0; i < 4; i++) h[18 + i] = (uint8_t)(o->seq >> (8 * i));
    h[26] = (uint8_t)o->nseg;
    memcpy(h + 27, o->seg, (size_t)o->nseg);
    const uint32_t c = crc_ogg(crc_ogg(0, h, 27 + o->nseg), o->body, o->len);
    for (int i = 0; i < 4; i++) h[22 + i] = (uint8_t)(c >> (8 * i));
    fwrite(h, 1, 27 + (size_t)o->nseg, o->f);
    fwrite(o->body, 1, (size_t)o->len, o->f);
    o->seq++; o->nseg = o->len = o->pkts = 0;
}
static void put(ogg_t *o, const uint8_t *d, int n)
{
    memcpy(o->body + o->len, d, (size_t)n);
    o->len += n;
    for (; n >= 255; n -= 255) o->seg[o->nseg++] = 255;
    o->seg[o->nseg++] = (uint8_t)n;
    o->pkts++;
}
static void ogg_open(ogg_t *o, const char *path)
{
    memset(o, 0, sizeof *o);
    o->f = fopen(path, "wb");
    static const uint8_t head[19] = { 'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, 1, 0x38, 0x01 /* 312 点 */, 0x80, 0x3E, 0, 0 };
    static const uint8_t tags[20] = { 'O', 'p', 'u', 's', 'T', 'a', 'g', 's', 4, 0, 0, 0, 'p', 'i', 's', 'e' };
    put(o, head, 19); page(o, 2);
    put(o, tags, 20); page(o, 0);
}
static void ogg_packet(ogg_t *o, const uint8_t *d, int n) { put(o, d, n); o->gran += 2880; if (o->pkts == 16) page(o, 0); }
static void ogg_close(ogg_t *o) { page(o, 4); fclose(o->f); }

/* ---------- 出口 ---------- */
typedef struct { ogg_t ogg; bool to_file; int n, bytes, top, sil; uint32_t t; bool jump; uint8_t last[1500]; } out_t;
static int SIL_N;
static void sink(void *u, const uint8_t *pkt, uint16_t n, uint32_t t_ms)
{
    out_t *o = u;
    if (o->n && t_ms != o->t + 60) o->jump = true;
    o->t = t_ms;
    o->n++;
    o->bytes += n;
    if (n > o->top) o->top = n;
    if (n == SIL_N) o->sil++;
    if (o->to_file) ogg_packet(&o->ogg, pkt, n);
}

static double src(int m, double t) { return sig_speech(t) * sig_rms(-48) + sig_gauss() * sig_rms(-82); }

static int run_cmd(const char *c) { const int r = system(c); return r; }

PN_TEST(uplink_to_playable_ogg)
{
    static pau_mic_t mic;
    static pau_frame_t fr[8];
    static int16_t ref[16000 * 60];
    pau_fq_t q;
    pau_pack_t pk;
    static pau_fan_t fan;
    static out_t rec = { .to_file = true }, ask, lis;
    const char *path = OUT_DIR "/rec.opus";

    OpusEncoder *enc = new_enc();
    uint8_t pkt[1500];
    int16_t zero[PAU_FRAME_N] = { 0 };
    int n = 0;
    for (int i = 0; i < 3; i++) n = opus_encode(enc, zero, PAU_FRAME_N, pkt, sizeof pkt);
    CHECK(n > 0 && n <= (int)sizeof fan.sil);
    memcpy(fan.sil, pkt, (size_t)n);
    SIL_N = fan.sil_n = (uint16_t)n;
    opus_encoder_ctl(enc, OPUS_RESET_STATE);

    pau_mic_init(&mic);
    pau_fq_init(&q, fr, 8);
    pau_pack_init(&pk, &q);
    ogg_open(&rec.ogg, path);
    CHECK_INT(pau_fan_open(&fan, PN_MIC_REC, sink, &rec), PN_OK);
    CHECK_INT(pau_fan_open(&fan, PN_MIC_LISTEN, sink, &lis), PN_OK);
    pau_mic_uses(&mic, pau_fan_mask(&fan));
    int encodes = 0;
    for (int b = 0; b < 6000; b++) {                                   /* 60 s = 听记的一段 */
        int16_t raw[PAU_BLK * 4], blk[PAU_BLK];
        for (int i = 0; i < PAU_BLK; i++)
            for (int m = 0; m < 4; m++) raw[i * 4 + m] = sig_s16(src(m, (b * PAU_BLK + i) / 16000.0));
        if (b == 1234) pau_fan_open(&fan, PN_MIC_ASK, sink, &ask);
        if (b == 1734) pau_fan_close(&fan, PN_MIC_ASK);
        const bool talk = b >= 3000 && b < 3600;                       /* 中间 AI 说了 6 s */
        pau_mic_run(&mic, raw, blk, talk);
        memcpy(ref + b * PAU_BLK, blk, sizeof blk);
        pau_pack_push(&pk, blk, talk ? PAU_HOLD_LISTEN | PAU_HOLD_ASK : 0);
        const pau_frame_t *f;
        while ((f = pau_fq_peek(&q))) {
            n = 0;
            if (pau_fan_need(&fan, f)) { n = opus_encode(enc, f->pcm, PAU_FRAME_N, pkt, sizeof pkt); encodes++; }
            pau_fan_send(&fan, f, pkt, n);
            pau_fq_pop(&q);
        }
    }
    ogg_close(&rec.ogg);
    opus_encoder_destroy(enc);

    CHECK_INT(encodes, 1000);                                          /* 三个出口，只编了一份 */
    CHECK_INT(rec.n, 1000);
    CHECK_INT(lis.n, 1000);
    CHECK(ask.n >= 83 && ask.n <= 85);
    CHECK(!rec.jump && !lis.jump && !ask.jump);
    CHECK(lis.sil >= 100);
    printf("  60 s：平均 %d 字节/包（%.1f kbps），最大 %d；一包静音 %d 字节；一段 %d 字节\n",
           rec.bytes / rec.n, rec.bytes * 8 / 60000.0, rec.top, SIL_N, rec.bytes);
    CHECK(rec.bytes * 8 / 60000.0 > 18 && rec.bytes * 8 / 60000.0 < 26);
    CHECK(rec.top <= 480);

    if (!FFMPEG[0]) { printf("  没有 ffmpeg，跳过播放检查\n"); return; }
    CHECK_INT(run_cmd(FFMPEG " -v error -xerror -y -i '" OUT_DIR "/rec.opus' -ar 16000 -ac 1 -f s16le '" OUT_DIR "/rec.pcm'"), 0);
    FILE *f = fopen(OUT_DIR "/rec.pcm", "rb");
    REQUIRE(f != NULL);
    static int16_t dec[16000 * 61];
    const int got = (int)fread(dec, 2, 16000 * 61, f);
    fclose(f);
    CHECK(abs(got - 960000) < 400);                                    /* 时长对得上 60 s */
    /* 和编码前的声音比：对齐后每 1 s 的音量轮廓一致，波形明显相关 */
    double best = 0;
    for (int lag = -120; lag <= 120; lag++) {
        double ab = 0, aa = 0, bb = 0;
        for (int i = 200; i < 160000; i++) { const double a = ref[i], b = dec[i + lag]; ab += a * b; aa += a * a; bb += b * b; }
        best = fmax(best, ab / sqrt(aa * bb));
    }
    printf("  ffmpeg 解开 %d 点，和原声的相关 %.3f\n", got, best);
    CHECK(best > 0.9);
    for (int s = 2; s < 58; s++) CHECK(fabs(sig_db(sig_rms_of(dec + s * 16000, 1, 16000)) - sig_db(sig_rms_of(ref + s * 16000, 1, 16000))) < 2.0);
}

/* ---------- 下行 ---------- */
PN_TEST(duration_matches_libopus)
{
    for (int toc = 0; toc < 256; toc++)
        for (int b1 = 0; b1 < 256; b1 += 7) {
            const uint8_t p[2] = { (uint8_t)toc, (uint8_t)b1 };
            const int want = opus_packet_get_nb_samples(p, 2, 48000);
            CHECK_INT(pau_opus_dur(p, 2), want > 0 ? want : -1);
        }
}

/* 把 16 kHz 的单音编码，再直接解成 48 kHz：频率、音量对，8 kHz 以上没有镜像 */
PN_TEST(decode_16k_stream_at_48k)
{
    static const double F[] = { 500, 1000, 3000, 6000 };
    for (int k = 0; k < 4; k++) {
        int e;
        OpusEncoder *enc = new_enc();
        OpusDecoder *dec = opus_decoder_create(48000, 1, &e);
        static int16_t out[48000 * 3];
        int w = 0;
        for (int p = 0; p < 50; p++) {
            int16_t in[960];
            uint8_t pkt[1500];
            for (int i = 0; i < 960; i++) in[i] = sig_s16(0.3 * sin(2 * M_PI * F[k] * (p * 960 + i) / 16000));
            const int n = opus_encode(enc, in, 960, pkt, sizeof pkt);
            const int g = opus_decode(dec, pkt, n, out + w, 5760, 0);
            CHECK_INT(g, 2880);
            w += g;
        }
        const double a = 20 * log10(sig_tone(out + 48000, 1, 48000, F[k], 48000) / 0.3);
        const double img = 20 * log10(sig_tone(out + 48000, 1, 48000, 16000 - F[k], 48000) / 0.3 + 1e-9);
        printf("  %g Hz：%.2f dB，镜像 %.0f dB\n", F[k], a, img);
        CHECK(fabs(a) < 1.5);
        CHECK(img < -40);
        opus_encoder_destroy(enc);
        opus_decoder_destroy(dec);
    }
}

PN_TEST(downlink_end_to_end)
{
    static uint8_t pkbuf[32768];
    static int16_t pcm[240 * 48], out48[48000 * 8];
    static pau_player_t pl;
    static pau_spk_t spk;
    int e, w = 0, evn = 0;
    OpusEncoder *enc = new_enc();
    OpusDecoder *dec = opus_decoder_create(48000, 1, &e);
    pau_player_init(&pl, pkbuf, sizeof pkbuf, pcm, 240 * 48);
    pau_spk_init(&spk);
    pau_spk_volume(&spk, 70);
    pau_player_open(&pl, 9);
    pn_play_st_t st[4];
    int fed = 0;
    for (int b = 0; b < 600 && evn < 2; b++) {
        while (fed < 80) {
            int16_t in[960];
            uint8_t pkt[1500];
            for (int i = 0; i < 960; i++) in[i] = sig_s16(0.5 * sin(2 * M_PI * 1200 * (fed * 960 + i) / 16000));
            const int n = opus_encode(enc, in, 960, pkt, sizeof pkt);
            /* 第 40 包丢在路上 */
            if (pau_player_feed(&pl, 9, pkt, fed == 40 ? 0 : (uint32_t)n) != PN_OK) break;
            if (++fed == 80) pau_player_eof(&pl, 9);
        }
        uint8_t pkt[PAU_PKT_IN_MAX];
        uint32_t gen;
        int n;
        while ((n = pau_player_take(&pl, pkt, &gen)) >= 0) {
            static int16_t d[PAU_DEC_MAX];
            const int g = opus_decode(dec, n ? pkt : NULL, n, d, n ? PAU_DEC_MAX : 2880, 0);
            pau_player_put(&pl, gen, d, g);
        }
        int16_t mono[PAU_OUT_BLK], lr[PAU_OUT_BLK * 2];
        uint8_t id;
        pau_player_pull(&pl, mono, PAU_OUT_BLK);
        while (evn < 4 && pau_player_event(&pl, &id, &st[evn])) { CHECK_INT(id, 9); evn++; }
        pau_spk_run(&spk, mono, lr);
        for (int i = 0; i < PAU_OUT_BLK && w < 48000 * 8; i++) out48[w++] = lr[2 * i];
    }
    REQUIRE(evn == 2);
    CHECK(st[0] == PN_PLAY_STARTED && st[1] == PN_PLAY_DONE);
    CHECK(abs(w - 80 * 2880) <= PAU_OUT_BLK);
    const double want = 0.5 * pow(10, (pau_volume_db(70) + PAU_SPK_BOOST_DB) / 20);
    CHECK(fabs(20 * log10(sig_tone(out48 + 48000, 1, 48000, 1200, 48000) / want)) < 1.5);
    /* 丢掉的那 60 ms 有补偿，不是一段死寂 */
    CHECK(sig_rms_of(out48 + 40 * 2880 + 600, 1, 480) > 0.02);
    opus_encoder_destroy(enc);
    opus_decoder_destroy(dec);
}

PN_MAIN()
