/* 用真的 Opus 包封成文件，让别人的软件来认：ffprobe 报的格式和时长对，ffmpeg 解出来确实是那段声音。
 * 编码参数和固件一致：16 kHz 单声道、60 毫秒一包、24 kbps 可变码率。 */
#include "pn_test.h"
#include "pn_rec_ogg.h"
#include "opus/opus.h"
#include <math.h>

#define PKTS 84                        /* 5.04 秒：跨 5 页，末页不满 */

static uint8_t body[17 * PN_REC_OGG_PKT_MAX], out[300000];
static size_t n_out, at_last;

static void build(int pkts)
{
    int e; OpusEncoder *c = opus_encoder_create(16000, 1, OPUS_APPLICATION_VOIP, &e);
    opus_encoder_ctl(c, OPUS_SET_BITRATE(24000)); opus_encoder_ctl(c, OPUS_SET_VBR(1));
    pn_rec_ogg_t o; pn_rec_ogg_begin(&o, 0xC0FFEE01, 60, 17, body, sizeof body);
    n_out = pn_rec_ogg_head(&o, "PISEN Next", out);
    for (int i = 0; i < pkts; i++) {
        int16_t pcm[960]; uint8_t p[PN_REC_OGG_PKT_MAX];
        for (int k = 0; k < 960; k++) pcm[k] = (int16_t)(8000 * sin(2 * M_PI * 440 * (i * 960 + k) / 16000.0));
        int n = opus_encode(c, pcm, 960, p, sizeof p);
        CHECK(n > 2);
        if (!pn_rec_ogg_fits(&o, (size_t)n)) { at_last = n_out; n_out += pn_rec_ogg_page(&o, o.n, false, out + n_out); }
        pn_rec_ogg_add(&o, p, (size_t)n);
    }
    at_last = n_out; n_out += pn_rec_ogg_page(&o, o.n, true, out + n_out);
    opus_encoder_destroy(c);
}

static void save(const char *path, size_t n) { FILE *f = fopen(path, "wb"); fwrite(out, 1, n, f); fclose(f); }
static void ask(const char *cmd, char *buf, size_t cap) { FILE *p = popen(cmd, "r"); size_t n = p ? fread(buf, 1, cap - 1, p) : 0; buf[n] = 0; if (p) pclose(p); }

/* 解出来的 PCM：多长、440 Hz 的能量占多少 */
static void listen(const char *path, double *sec, double *share)
{
    char cmd[600]; snprintf(cmd, sizeof cmd, "%s -v error -i '%s' -f s16le -ac 1 -ar 16000 - 2>&1", FFMPEG, path);
    static int16_t pcm[200000];
    FILE *p = popen(cmd, "r"); size_t n = fread(pcm, 2, 200000, p); pclose(p);
    double re = 0, im = 0, all = 0; size_t from = 1600;             /* 头 0.1 秒让它稳下来 */
    for (size_t i = from; i < n; i++) { re += pcm[i] * cos(2 * M_PI * 440 * (double)i / 16000); im += pcm[i] * sin(2 * M_PI * 440 * (double)i / 16000); all += (double)pcm[i] * pcm[i]; }
    *sec = (double)n / 16000; *share = n > from && all > 0 ? 2 * (re * re + im * im) / ((double)(n - from) * all) : 0;
}

PN_TEST(probe_whole)
{
    build(PKTS);
    const char *path = OUT_DIR "/rec_whole.opus"; save(path, n_out);
    char cmd[600], a[2000];
    snprintf(cmd, sizeof cmd, "%s -v error -show_entries stream=codec_name,channels,sample_rate:format=format_name,duration -of default=nw=1 '%s' 2>&1", FFPROBE, path);
    ask(cmd, a, sizeof a);
    CHECK_HAS(a, "codec_name=opus"); CHECK_HAS(a, "channels=1"); CHECK_HAS(a, "sample_rate=48000"); CHECK_HAS(a, "format_name=ogg");
    const char *d = strstr(a, "duration="); REQUIRE(d);
    const double dur = atof(d + 9);
    CHECK(fabs(dur - PKTS * 0.06) < 0.02);                          /* 总长 = 包数 × 60 毫秒，开头 6.5 毫秒的前瞻不算 */
    double sec, share; listen(path, &sec, &share);
    CHECK(fabs(sec - PKTS * 0.06) < 0.02); CHECK(share > 0.95);
    printf("  ffprobe 时长 %.3f 秒，解码 %.3f 秒，440 Hz 占 %.1f%%\n", dur, sec, share * 100);
}

/* 断电：最后一页写了一半。扫出好的部分、补上结束标志以后照样能播 */
PN_TEST(probe_rescued)
{
    build(PKTS);
    size_t cut = at_last + (n_out - at_last) / 2;
    pn_rec_ogg_scan_t s; pn_rec_ogg_scan(out, cut, 0xC0FFEE01, 60, &s);
    CHECK_INT(s.pkts, PKTS / 17 * 17); CHECK(!s.eos);
    pn_rec_ogg_set_eos(out + s.last);
    const char *path = OUT_DIR "/rec_rescued.opus"; save(path, s.good);
    char cmd[600], a[2000];
    snprintf(cmd, sizeof cmd, "%s -v warning -show_entries format=duration -of default=nw=1:nk=1 '%s' 2>&1", FFPROBE, path);
    ask(cmd, a, sizeof a);
    CHECK(fabs(atof(a) - s.pkts * 0.06) < 0.02); CHECK(!strstr(a, "rror"));
    double sec, share; listen(path, &sec, &share);
    CHECK(fabs(sec - s.pkts * 0.06) < 0.02); CHECK(share > 0.95);
}

PN_MAIN()
