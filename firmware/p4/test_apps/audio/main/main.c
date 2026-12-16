/* plat_audio 的实机 / 仿真器测试。每条结论一行 AUDIO-TEST PASS|FAIL，最后一行 AUDIO-TEST-DONE。
 * 仿真器里没有空气：喇叭到麦的回路、底噪那几行只打印，不算对错。
 * esp-emu 1.5.0 把四个 PDM 槽当成一个，收音数据只来四分之一，「四路收音的速度」那一行在它里面必然失败；
 * 后面的等待自动放长四倍，别的判断照旧。实机上那一行失败就是真问题。 */
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "t.h"

int t_fail;
static const pn_audio_port_t *A;
static QueueHandle_t s_evq;

static int on_ev(void *u, const pn_ev_t *ev) { return xQueueSend(s_evq, ev, 0) == pdTRUE ? PN_OK : PN_E_AGAIN; }

static int s_slow = 1;                                                  /* 收音比真实时间慢几倍，见文件头 */
static void wait_rx(int ms) { vTaskDelay(pdMS_TO_TICKS(ms * s_slow)); }

/* 等下一个放音事件；−1 = 没等到。at = 它发生的时刻（不是取到它的时刻） */
static int wait_play(uint8_t id, int ms, int64_t *at)
{
    pn_ev_t ev;
    const int64_t end = plat_now_ms() + ms;
    while (plat_now_ms() < end)
        if (xQueueReceive(s_evq, &ev, pdMS_TO_TICKS(20)) == pdTRUE && ev.type == PN_EV_PLAY && ev.u.play.id == id) {
            if (at) *at = ev.t_ms;
            return ev.u.play.st;
        }
    return -1;
}

/* ---------- 出口 ---------- */
typedef struct { volatile int n, bytes, silent, gaps; volatile uint32_t last; uint8_t *keep; int keep_n, used; } rx_t;
static void sink(void *u, const uint8_t *pkt, uint16_t n, uint32_t t_ms)
{
    rx_t *r = u;
    r->gaps += r->n ? t_ms != r->last + 60 : t_ms != 0;
    r->last = t_ms;
    r->n++;
    r->bytes += n;
    r->silent += n < 30;
    if (r->keep && r->n <= r->keep_n) {
        r->keep[r->used] = (uint8_t)n;
        r->keep[r->used + 1] = (uint8_t)(n >> 8);
        memcpy(r->keep + r->used + 2, pkt, n);
        r->used += n + 2;
    }
}

static void t_record(rx_t *rec)
{
    rx_t ask = { 0 };
    memset(rec, 0, sizeof *rec);
    rec->keep_n = 64;
    rec->keep = plat_psram((size_t)rec->keep_n * 402);
    T(A->mic_level(NULL) == -96, "没开麦时音量是 -96");
    T(A->mic_open(NULL, PN_MIC_REC, sink, rec) == PN_OK, "开麦（听记）");
    T(A->mic_open(NULL, PN_MIC_REC, sink, rec) == PN_E_STATE, "同一个用途不能开两次");
    vTaskDelay(pdMS_TO_TICKS(1000));
    const int first = rec->n;
    T(first >= 15 && first <= 17, "四路收音的速度：1 s 来了 %d 包（要 16）", first);
    if (first < 8) s_slow = 4;
    vTaskDelay(pdMS_TO_TICKS(2000 * s_slow - 1000));
    A->mic_open(NULL, PN_MIC_ASK, sink, &ask);
    wait_rx(1000);
    A->mic_close(NULL, PN_MIC_ASK);
    const int n = ask.n, lv = A->mic_level(NULL);
    wait_rx(1200);
    A->mic_close(NULL, PN_MIC_REC);
    const int total = rec->n;
    vTaskDelay(pdMS_TO_TICKS(200));
    plat_audio_stats_t s;
    plat_audio_stats(&s);
    T(total >= 66 && total <= 70 && rec->n == total && rec->gaps == 0, "听记 4.2 s：%d 包，时间轴跳了 %d 次，平均 %d 字节，音量 %d", total, rec->gaps, rec->bytes / (total ? total : 1), lv);
    T(n >= 15 && n <= 17 && ask.n == n && ask.gaps == 0, "录着音说一句 1 s：%d 包，关了以后又来 %d 包", n, ask.n - n);
    T(s.in_lost == 0 && s.pkt_dropped == 0, "丢了 %" PRIu32 " 个 10 ms、%" PRIu32 " 包", s.in_lost, s.pkt_dropped);
    T((int)s.enc_n <= total + 1, "两个出口只编一份：编了 %" PRIu32 " 次", s.enc_n);
}

static int play_pcm(uint8_t id, const int16_t *pcm, int frames, int lose)
{
    void *e = t_enc_open(60, 0);
    int again = 0;
    for (int i = 0; i < frames; i++) {
        uint8_t p[400];
        const int n = t_enc(e, pcm + i * 960, 960, p, sizeof p);
        int r;
        while ((r = A->play_feed(NULL, id, p, i == lose ? 0 : (uint16_t)n)) == PN_E_AGAIN) { again++; vTaskDelay(pdMS_TO_TICKS(20)); }
        if (r != PN_OK) break;
    }
    t_enc_close(e);
    return again;
}

static void t_play(void)
{
    enum { F = 34 };                                                    /* 2.04 s */
    int16_t *tone = plat_psram(F * 960 * 2);
    for (int i = 0; i < F * 960; i++) {
        static const int16_t Q[16] = { 0, 3062, 5657, 7391, 8000, 7391, 5657, 3062, 0, -3062, -5657, -7391, -8000, -7391, -5657, -3062 };
        tone[i] = Q[i & 15];                                            /* 1 kHz，−12 dBFS */
    }
    xQueueReset(s_evq);
    A->volume(NULL, 50);                                                /* −11 dB，再加 6 dB 增强，喇叭上应是 −17.3 dBFS */
    int64_t t0 = plat_now_ms();
    T(A->play_open(NULL, 1) == PN_OK, "开始放 1 kHz 2.04 s");
    play_pcm(1, tone, F, 20);
    A->play_eof(NULL, 1);
    int64_t at1 = t0, at2 = t0;
    const int a = wait_play(1, 2000, &at1), b = wait_play(1, 4000, &at2);
    const int t1 = (int)(at1 - t0), t2 = (int)(at2 - t0);
    T(a == PN_PLAY_STARTED && b == PN_PLAY_DONE, "先报开始再报放完（%d、%d）", a, b);
    T(t2 - t1 >= 1990 && t2 - t1 <= 2080, "第一声在 %d ms，从开始到放完 %d ms", t1, t2 - t1);
    plat_audio_stats_t s;
    plat_audio_stats(&s);
    T(s.play_starved == 0 && s.out_late == 0 && s.play_lost == 1 && s.play_bad == 0,
      "断流 %" PRIu32 "，喇叭空 %" PRIu32 "，丢包 %" PRIu32 "，坏包 %" PRIu32, s.play_starved, s.out_late, s.play_lost, s.play_bad);

    /* 半双工：放音时旁听拿到的是静音，放完 200 ms 后恢复 */
    rx_t lis = { 0 }, rec = { 0 };
    A->mic_open(NULL, PN_MIC_REC, sink, &rec);
    A->mic_open(NULL, PN_MIC_LISTEN, sink, &lis);
    vTaskDelay(pdMS_TO_TICKS(500));
    T(plat_audio_mic_held(PN_MIC_LISTEN) == 0, "没放音时不压麦");
    const int s0 = lis.silent;
    A->play_open(NULL, 2);
    play_pcm(2, tone, 16, -1);
    A->play_eof(NULL, 2);
    wait_play(2, 2000, NULL);
    vTaskDelay(pdMS_TO_TICKS(300));
    const int h = plat_audio_mic_held(PN_MIC_LISTEN), hr = plat_audio_mic_held(PN_MIC_REC);
    T(h > 600 && h < 1200 && hr == 0, "放音中：旁听还要等 %d ms，听记 %d ms", h, hr);
    wait_play(2, 3000, NULL);
    t0 = plat_now_ms();
    while (plat_audio_mic_held(PN_MIC_LISTEN)) vTaskDelay(1);
    const int tail = (int)(plat_now_ms() - t0);
    T(tail >= 200 && tail <= 260, "放完再过 %d ms 才放开（缓冲 40 + 尾巴 200）", tail);
    vTaskDelay(pdMS_TO_TICKS(400));
    A->mic_close(NULL, PN_MIC_LISTEN);
    A->mic_close(NULL, PN_MIC_REC);
    const int want = 1200 / (60 * s_slow);
    T(lis.silent - s0 >= want - 2 && lis.silent - s0 <= want + 3 && lis.gaps == 0, "旁听收到 %d 包静音（约 %d），时间轴跳 %d 次", lis.silent - s0, want, lis.gaps);

    /* 喊停 */
    A->play_open(NULL, 3);
    play_pcm(3, tone, F, -1);
    wait_play(3, 2000, NULL);
    vTaskDelay(pdMS_TO_TICKS(300));
    t0 = plat_now_ms();
    A->play_stop(NULL);
    T(wait_play(3, 1000, NULL) == PN_PLAY_STOPPED && plat_now_ms() - t0 < 100, "喊停后 %d ms 报停", (int)(plat_now_ms() - t0));
    plat_free(tone);

    vTaskDelay(pdMS_TO_TICKS(400));
    A->volume(NULL, 100);
    T(A->tone(NULL, 2000, 120) == PN_OK && A->tone(NULL, 0, 60) == PN_OK && A->tone(NULL, 1500, 120) == PN_OK, "提示音排了三段");
    vTaskDelay(pdMS_TO_TICKS(800));
}

static void t_diag(void)
{
    /* 数据来得慢的时候录短一点，别撞上录音自己的超时（时长 + 0.5 s） */
    const bool slow = s_slow > 1;
    const int ms = slow ? 100 : 1000, cap = slow ? 100 : 600, shot = slow ? 100 : 300;
    int16_t *raw = plat_psram((size_t)ms * 16 * 4 * 2), *ref = plat_psram(16000 * 2);
    pau_mics_rep_t m;
    int r = plat_audio_diag_capture(NULL, (uint32_t)ms, raw);
    T(r == PN_OK, "录 %d ms 原始数据，返回 %d", ms, r);
    int64_t t0 = esp_timer_get_time();
    pau_meas_mics(raw, ms * 16, &PAU_MIC_LIM, &m);
    printf("算四颗麦的结论用了 %d us\n", (int)(esp_timer_get_time() - t0));
    for (int i = 0; i < 4; i++) {
        float hz = 0;
        pau_meas_peak(raw + i, 4, 1600, 100, 6000, 10, &hz);
        printf("麦%d 直流 %.4f 音量 %.1f 底噪 %.1f 削顶 %.4f 最强 %.0f Hz 结论 %d\n", i + 1, m.mic[i].dc, m.mic[i].rms_db, m.mic[i].dba, m.mic[i].clip, hz, m.mic[i].st);
    }
    printf("麦1-2 相减 %.2f LSB，麦3-4 %.2f LSB，最响最轻差 %.1f dB\n", m.diff_lsb[0], m.diff_lsb[1], m.spread_db);

    const pau_stim_t sweep = { .f0 = 800, .f1 = 7000, .ms = slow ? 50 : 300, .dbfs = -12 };
    r = plat_audio_diag_capture(&sweep, (uint32_t)cap, raw);
    T(r == PN_OK, "放扫频同时录 %d ms，返回 %d", cap, r);
    pau_loop_rep_t l;
    t0 = esp_timer_get_time();
    pau_meas_loop(raw, cap * 16, &sweep, &PAU_LOOP_LIM, ref, &l);
    printf("算扫频回路用了 %d us\n", (int)(esp_timer_get_time() - t0));
    printf("扫频回路：听见的麦 0x%X，相关 %.2f %.2f %.2f %.2f，延时 %.1f %.1f %.1f %.1f ms\n", l.heard,
           l.corr[0], l.corr[1], l.corr[2], l.corr[3], l.lag_ms[0], l.lag_ms[1], l.lag_ms[2], l.lag_ms[3]);
    /* 紧接着再放三次，上一次的功放收尾不该把它挡住 */
    const pau_stim_t one = { .f0 = 1000, .ms = 200, .dbfs = -20 }, left = { .f0 = 1000, .ms = 200, .dbfs = -20, .left_only = true };
    const int r1 = plat_audio_diag_capture(&one, (uint32_t)shot, raw), r2 = plat_audio_diag_capture(&left, (uint32_t)shot, raw);
    T(r1 == PN_OK && r2 == PN_OK, "连着两次自检录音（%d、%d）", r1, r2);
    const pau_stim_t loud = { .f0 = 1000, .ms = 50, .dbfs = -6 };
    rx_t busy = { 0 };
    plat_audio_set_ceiling(-9);                                         /* 电量第 3 档、屏亮着时就是 −9 */
    const int r3 = plat_audio_diag_capture(&loud, 100, raw);
    plat_audio_set_ceiling(-3);
    A->mic_open(NULL, PN_MIC_REC, sink, &busy);
    const int r4 = plat_audio_diag_capture(NULL, 100, raw);
    A->mic_close(NULL, PN_MIC_REC);
    T(r3 == PN_E_STATE && r4 == PN_E_AGAIN, "供电不许这么响回 %d，麦在用回 %d", r3, r4);
    plat_free(raw);
    plat_free(ref);
}

/* 把录到的 Opus 包打出来，电脑上用 libopus 解开听 */
static void t_dump(const rx_t *r)
{
    char line[700];
    for (int i = 0, at = 0; i < r->keep_n && i < r->n; i++) {
        const int n = r->keep[at] | r->keep[at + 1] << 8;
        size_t o;
        mbedtls_base64_encode((unsigned char *)line, sizeof line, &o, r->keep + at + 2, (size_t)n);
        printf("OPUS %d %s\n", i * 60, line);
        at += n + 2;
    }
}

static void mem(const char *what, size_t *in0, size_t *ps0)
{
    const size_t in = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), ps = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    printf("%s：片内剩 %u（用了 %d），PSRAM 剩 %u（用了 %d）\n", what, (unsigned)in, (int)(*in0 - in), (unsigned)ps, (int)(*ps0 - ps));
    *in0 = in;
    *ps0 = ps;
}

static _Atomic int s_spk_on;
static void on_spk(bool on) { s_spk_on += on ? 1 : 1000; }              /* 开的次数 + 1000 × 关的次数 */

static void run(void *arg)
{
    size_t in = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), ps = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    s_evq = xQueueCreate(16, sizeof(pn_ev_t));
    plat_set_post(on_ev, NULL);
    mem("启动", &in, &ps);
    T(plat_audio_init() == ESP_OK && plat_cap_get(PN_CAP_MIC) && plat_cap_get(PN_CAP_SPK), "初始化，麦 %d 喇叭 %d", plat_cap_get(PN_CAP_MIC), plat_cap_get(PN_CAP_SPK));
    mem("plat_audio", &in, &ps);
    plat_audio_on_speaker(on_spk);
    plat_audio_set_ceiling(-3);
    A = plat_audio_port();

    t_codec_bench();
    rx_t rec;
    t_record(&rec);
    t_play();
    t_diag();
    t_dump(&rec);

    vTaskDelay(pdMS_TO_TICKS(400));
    T(s_spk_on > 0 && s_spk_on % 1000 == s_spk_on / 1000, "功放开 %d 次、关 %d 次", s_spk_on % 1000, s_spk_on / 1000);
    rx_t x = { 0 };
    A->mic_open(NULL, PN_MIC_REC, sink, &x);
    A->tone(NULL, 1000, 2000);
    vTaskDelay(pdMS_TO_TICKS(200));
    const int64_t t0 = plat_now_ms();
    plat_audio_quiet(NULL);
    const int ms = (int)(plat_now_ms() - t0), n = x.n;
    vTaskDelay(pdMS_TO_TICKS(200));
    T(ms < 150 && x.n == n && A->mic_open(NULL, PN_MIC_ASK, sink, &x) == PN_E_STATE && A->play_open(NULL, 9) == PN_E_STATE, "关机收尾用了 %d ms，之后不再接活", ms);

    plat_audio_stats_t s;
    plat_audio_stats(&s);
    printf("统计：丢 %" PRIu32 " 块 %" PRIu32 " 包，断流 %" PRIu32 "，喇叭空 %" PRIu32 "，好麦 0x%X，选中 %d，增益 %d dB\n",
           s.in_lost, s.pkt_dropped, s.play_starved, s.out_late, s.mic_ok, s.mic_pick, s.gain_db);
    printf("耗时：编 %" PRIu32 "/%" PRIu32 " us，解 %" PRIu32 "/%" PRIu32 " us（平均/最长，60 ms 一包）；收音一块最长 %" PRIu32 " us，放音一块最长 %" PRIu32 " us（10 ms 一块）\n",
           s.enc_us_avg, s.enc_us_max, s.dec_us_avg, s.dec_us_max, s.in_us_max, s.out_us_max);
    static const char *const N[] = { "aud_in", "aud_out", "aud_opus" };
    for (int i = 0; i < 3; i++) {
        const TaskHandle_t h = xTaskGetHandle(N[i]);
        printf("任务 %s 栈最少还剩 %u 字节\n", N[i], h ? (unsigned)uxTaskGetStackHighWaterMark(h) : 0);
    }
    printf("AUDIO-TEST-DONE fail=%d\n", t_fail);
    vTaskDelete(NULL);
}

void app_main(void)
{
    /* 编码要 40 KB 栈；优先级和核都照核心线程的来 */
    if (xTaskCreatePinnedToCoreWithCaps(run, "test", 49152, NULL, PLAT_T_CORE_PRIO, NULL, PLAT_T_CORE_CORE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
        printf("AUDIO-TEST-DONE fail=1（测试任务建不起来，PSRAM 没开？）\n");
}
