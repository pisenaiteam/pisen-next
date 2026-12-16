#include "pn_test.h"
#include "pau_uplink.h"
#include "sig.h"

#define QN 8
static pau_frame_t FR[QN];
static pau_fq_t Q;
static pau_pack_t P;
static pau_fan_t FAN;
static int16_t SEQ;                               /* 每块填一个递增的数，好认 */

typedef struct { int n; uint32_t t[400]; int tag[400]; } rx_t;   /* tag：−1 = 静音包，否则 = 包里第一块的数 */
static void sink(void *u, const uint8_t *pkt, uint16_t n, uint32_t t_ms)
{
    rx_t *r = u;
    if (r->n == 400) return;
    r->t[r->n] = t_ms;
    r->tag[r->n++] = n == 3 ? -1 : pkt[1] | pkt[2] << 8;
}

static void setup(void)
{
    memset(&FAN, 0, sizeof FAN);
    FAN.sil_n = 3;
    pau_fq_init(&Q, FR, QN);
    pau_pack_init(&P, &Q);
    SEQ = 0;
}

static void push(int blocks, uint8_t held)
{
    int16_t b[PAU_BLK];
    for (int i = 0; i < blocks; i++, SEQ++) {
        for (int k = 0; k < PAU_BLK; k++) b[k] = SEQ;
        pau_pack_push(&P, b, held);
    }
}

static int ENC;                                   /* 编了几次 */
static void drain(void)
{
    const pau_frame_t *f;
    while ((f = pau_fq_peek(&Q))) {
        uint8_t pkt[4] = { 9, (uint8_t)f->pcm[0], (uint8_t)(f->pcm[0] >> 8), 0 };
        int n = 0;
        if (pau_fan_need(&FAN, f)) { ENC++; n = 4; }
        pau_fan_send(&FAN, f, pkt, n);
        pau_fq_pop(&Q);
    }
}

static void check_time(const rx_t *r) { for (int i = 0; i < r->n; i++) CHECK_INT(r->t[i], i * 60); }

PN_TEST(one_encode_many_outlets)
{
    setup();
    rx_t rec = { 0 }, ask = { 0 };
    ENC = 0;
    CHECK_INT(pau_fan_open(&FAN, PN_MIC_REC, sink, &rec), PN_OK);
    for (int i = 0; i < 20; i++) { push(1, 0); drain(); }          /* 3 包多一点 */
    CHECK_INT(pau_fan_open(&FAN, PN_MIC_ASK, sink, &ask), PN_OK);  /* 录着音按 AI 键 */
    for (int i = 0; i < 40; i++) { push(1, 0); drain(); }
    CHECK_INT(rec.n, 10);
    CHECK_INT(ask.n, 7);
    CHECK_INT(ENC, 10);
    check_time(&rec);
    check_time(&ask);
    CHECK_INT(ask.tag[0], 18);                                     /* 从正在攒的那一包开始，不丢开头 */
    CHECK_INT(ask.tag[6], rec.tag[9]);                             /* 两边是同一包 */
    for (int i = 0; i < 10; i++) CHECK_INT(rec.tag[i], i * 6);
}

PN_TEST(lost_dma_blocks_become_silence)
{
    setup();
    rx_t rec = { 0 };
    pau_fan_open(&FAN, PN_MIC_REC, sink, &rec);
    push(2, 0);
    for (int i = 0; i < 3; i++) pau_pack_push(&P, NULL, 0);        /* 驱动来不及收，丢了 30 ms */
    push(1, 0);
    const pau_frame_t *f = pau_fq_peek(&Q);
    REQUIRE(f != NULL);
    CHECK_INT(f->pcm[PAU_BLK], 1);
    for (int i = 2 * PAU_BLK; i < 5 * PAU_BLK; i++) CHECK_INT(f->pcm[i], 0);
    CHECK_INT(f->pcm[5 * PAU_BLK], 2);
    drain();
    push(12, 0);
    drain();
    CHECK_INT(rec.n, 3);
    check_time(&rec);
}

PN_TEST(full_queue_keeps_the_clock)
{
    setup();
    rx_t rec = { 0 };
    pau_fan_open(&FAN, PN_MIC_REC, sink, &rec);
    push(6, 0);
    drain();
    push(6 * (QN + 5), 0);                                          /* 编码任务卡住，多出 5 包放不下 */
    CHECK_INT(P.dropped, 5);
    drain();
    push(12, 0);
    drain();
    CHECK_INT(rec.n, 1 + QN + 5 + 2);
    check_time(&rec);
    for (int i = 1 + QN; i < 1 + QN + 5; i++) CHECK_INT(rec.tag[i], -1);   /* 丢的那几包是静音 */
    CHECK_INT(rec.tag[1 + QN + 5], (1 + QN + 5) * 6);                      /* 后面的声音还在原来的时刻 */
}

PN_TEST(half_duplex_hold)
{
    setup();
    rx_t rec = { 0 }, ask = { 0 }, lis = { 0 };
    pau_fan_open(&FAN, PN_MIC_LISTEN, sink, &lis);
    pau_fan_open(&FAN, PN_MIC_ASK, sink, &ask);
    ENC = 0;
    push(6, 0); drain();
    push(3, 0); push(3, PAU_HOLD_ASK | PAU_HOLD_LISTEN); drain();          /* 半包里开始放音：整包作废 */
    push(12, PAU_HOLD_ASK | PAU_HOLD_LISTEN); drain();
    CHECK_INT(ENC, 1);                                                     /* 没人要真声音时不编，省电 */
    push(6, PAU_HOLD_LISTEN); drain();                                     /* 说一句先放开 */
    push(6, 0); drain();
    CHECK_INT(ask.n, 6);
    CHECK_INT(lis.n, 6);
    check_time(&ask);
    check_time(&lis);
    static const int A[] = { 0, -1, -1, -1, 24, 30 }, L[] = { 0, -1, -1, -1, -1, 30 };
    for (int i = 0; i < 6; i++) { CHECK_INT(ask.tag[i], A[i]); CHECK_INT(lis.tag[i], L[i]); }

    pau_fan_open(&FAN, PN_MIC_REC, sink, &rec);                            /* 听记不受影响，同时旁听仍是静音 */
    push(12, PAU_HOLD_ASK | PAU_HOLD_LISTEN); drain();
    CHECK_INT(rec.n, 2);
    CHECK_INT(rec.tag[0], 36);
    CHECK_INT(lis.tag[6], -1);
}

PN_TEST(close_and_reopen)
{
    setup();
    rx_t a = { 0 }, b = { 0 };
    pau_fan_open(&FAN, PN_MIC_ASK, sink, &a);
    push(15, 0);
    drain();
    pau_fan_close(&FAN, PN_MIC_ASK);
    CHECK_INT(pau_fan_mask(&FAN), 0);
    push(3, 0);
    drain();
    CHECK_INT(a.n, 2);                                                     /* 关了以后一包都不来 */
    pau_pack_start(&P);                                                    /* 停麦再开麦 */
    pau_fan_open(&FAN, PN_MIC_ASK, sink, &b);
    push(12, 0);
    drain();
    CHECK_INT(b.n, 2);
    check_time(&b);
    CHECK_INT(b.tag[0], 18);
}

PN_TEST(bad_args)
{
    setup();
    rx_t r = { 0 };
    CHECK_INT(pau_fan_open(&FAN, PN_MIC_OFF, sink, &r), PN_E_ARG);
    CHECK_INT(pau_fan_open(&FAN, PN_MIC_REC, NULL, &r), PN_E_ARG);
    CHECK_INT(pau_fan_open(&FAN, PN_MIC_REC, sink, &r), PN_OK);
    CHECK_INT(pau_fan_open(&FAN, PN_MIC_REC, sink, &r), PN_E_STATE);
}

/* 随机的丢块、卡顿、放音、开关，跑相当于 20 分钟：时间轴一步都不许跳 */
typedef struct { uint32_t want; long n; bool bad; } clk_t;
static void clk(void *u, const uint8_t *pkt, uint16_t n, uint32_t t_ms)
{
    clk_t *c = u;
    if (t_ms != c->want) c->bad = true;
    c->want = t_ms + 60;
    c->n++;
}

PN_TEST(soak)
{
    setup();
    clk_t rec = { 0 }, ask = { 0 };
    pau_fan_open(&FAN, PN_MIC_REC, clk, &rec);
    bool asking = false;
    for (int i = 0; i < 120000; i++) {
        const double r = sig_uni();
        if (r < 0.01) pau_pack_push(&P, NULL, 0); else push(1, r < 0.2 ? PAU_HOLD_ASK : 0);
        if (sig_uni() < 0.002) {
            if (asking) pau_fan_close(&FAN, PN_MIC_ASK);
            else { ask.want = 0; pau_fan_open(&FAN, PN_MIC_ASK, clk, &ask); }
            asking = !asking;
        }
        if (sig_uni() < 0.04) drain();                                     /* 平均 250 ms 才轮到一次，偶尔会满 */
    }
    drain();
    CHECK(!rec.bad);
    CHECK(!ask.bad);
    CHECK(P.dropped > 0);
    CHECK(rec.n >= 120000 / 6 - QN && rec.n <= 120000 / 6);
}

PN_MAIN()
