/*
 * ca_turn 宿主测试（机主插话 / 模式时序，纯逻辑）：
 *   cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Icomponents/common/call_agent/src -I<cJSON 目录> \
 *      components/common/call_agent/src/ca_turn.c components/common/call_agent/src/ca_dialog.c <cJSON.o> \
 *      components/common/call_agent/test_host/test_ca_turn.c -o /tmp/t_turn && /tmp/t_turn
 */
#include <stdio.h>
#include <string.h>
#include "../src/ca_turn.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void test_resolve(void)
{
    CHECK(ca_turn_resolve_mode("typed", "listen", "auto") == CA_MODE_TYPED, "本通优先");
    CHECK(ca_turn_resolve_mode("", "listen", "auto") == CA_MODE_LISTEN, "其次人设");
    CHECK(ca_turn_resolve_mode(NULL, "bogus", "typed") == CA_MODE_TYPED, "最后默认");
    CHECK(ca_turn_resolve_mode(NULL, NULL, NULL) == CA_MODE_AUTO, "都没有 = auto");
    ca_turn_t t;
    ca_turn_reset(&t, CA_MODE_AUTO, 0);
    CHECK(t.typed_wait_ms == CA_TYPED_WAIT_S * 1000, "typed_wait 默认 15 s");
    ca_turn_reset(&t, CA_MODE_AUTO, 99);
    CHECK(t.typed_wait_ms == CA_TYPED_WAIT_S * 1000, "越界回默认");
}

static void test_auto_owner(void)
{
    ca_turn_t t;
    /* LISTEN：立即 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    CHECK(ca_turn_owner_say(&t, CT_LISTEN, false, 1000) == CT_OWNER_NOW && t.in_flight, "LISTEN 立即改写");
    CHECK(ca_turn_owner_say(&t, CT_LISTEN, false, 1001) == CT_NONE, "已有一句在路上不覆盖");
    /* THINK：立即（调用方作废本轮自答） */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    CHECK(ca_turn_owner_say(&t, CT_THINK, false, 1000) == CT_OWNER_NOW, "THINK 取消自答改走改写");
    /* SPEAK：排队，说完（LISTEN）才轮到 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    CHECK(ca_turn_owner_say(&t, CT_SPEAK, false, 1000) == CT_NONE && t.pending && !t.in_flight, "SPEAK 排队");
    CHECK(ca_turn_tick(&t, CT_SPEAK, 3000) == CT_NONE, "还在说");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 3100) == CT_OWNER_NOW, "说完就念");
    /* CAPTURE：对方这段 1.5 s 内说完（进 THINK）→ 立即；否则 1.5 s 打断 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    CHECK(ca_turn_owner_say(&t, CT_CAPTURE, false, 1000) == CT_NONE, "CAPTURE 先等");
    CHECK(ca_turn_tick(&t, CT_CAPTURE, 2499) == CT_NONE, "1.5 s 内继续等");
    CHECK(ca_turn_tick(&t, CT_CAPTURE, 2500) == CT_OWNER_NOW, "1.5 s 到了打断");
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    ca_turn_owner_say(&t, CT_CAPTURE, false, 1000);
    CHECK(ca_turn_tick(&t, CT_THINK, 1800) == CT_OWNER_NOW, "对方这段先说完");
    /* 机主那句在等时，对方 FINAL 不触发自答 */
    CHECK(!ca_turn_peer_done(&t, 1900), "机主优先");
    /* raw：不走改写，不超时 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    CHECK(ca_turn_owner_say(&t, CT_LISTEN, true, 0) == CT_OWNER_NOW && t.raw, "raw 原文");
    CHECK(ca_turn_tick(&t, CT_SPEAK, 99999) == CT_NONE, "raw 不进改写超时");
}

static void test_rewrite_timing(void)
{
    ca_turn_t t;
    /* 云端忙：每 200 ms 重试，3 s 还不空闲就原文念 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    ca_turn_owner_say(&t, CT_LISTEN, false, 1000);
    ca_turn_rewrite_busy(&t, 1000);
    CHECK(ca_turn_tick(&t, CT_LISTEN, 1100) == CT_NONE, "200 ms 内不重试");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 1200) == CT_OWNER_RETRY, "重试");
    ca_turn_rewrite_busy(&t, 1200);
    CHECK(ca_turn_tick(&t, CT_LISTEN, 3999) != CT_OWNER_RAW, "3 s 内不放弃");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 4000) == CT_OWNER_RAW, "忙 3 s → 原文念");
    ca_turn_owner_done(&t);
    CHECK(!t.pending && ca_turn_tick(&t, CT_LISTEN, 4100) == CT_NONE, "结束后清掉");
    /* 请求发出后 6 s 没回 → 原文念 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    ca_turn_owner_say(&t, CT_LISTEN, false, 0);
    ca_turn_rewrite_sent(&t, 100);
    CHECK(ca_turn_tick(&t, CT_LISTEN, 6099) == CT_NONE, "改写还在等");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 6100) == CT_OWNER_RAW, "改写超时 → 原文");
}

static void test_typed(void)
{
    ca_turn_t t;
    ca_turn_reset(&t, CA_MODE_TYPED, 15);
    CHECK(!ca_turn_peer_done(&t, 10000) && t.waiting, "typed 对方说完不自答、开始等机主");
    CHECK(ca_turn_quiet(&t), "等机主时不催「您还在听吗」");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 15999) == CT_NONE, "6 s 内不说");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 16000) == CT_HOLD, "6 s 念 hold");
    CHECK(ca_turn_tick(&t, CT_SPEAK, 17000) == CT_NONE && ca_turn_tick(&t, CT_LISTEN, 18000) == CT_NONE, "hold 只念一次");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 25000) == CT_FALLBACK && !t.waiting && t.fallbacks == 1, "15 s 退回自答");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 26000) == CT_NONE, "退回一次就停");
    /* 机主在 hold 前打字：不再 hold / 退回 */
    ca_turn_peer_done(&t, 30000);
    CHECK(ca_turn_owner_say(&t, CT_LISTEN, false, 32000) == CT_OWNER_NOW && !t.waiting, "机主回了就不等了");
    ca_turn_owner_done(&t);
    CHECK(ca_turn_tick(&t, CT_LISTEN, 50000) == CT_NONE, "不会再退回");
    /* typed_wait_s 自定义 */
    ca_turn_reset(&t, CA_MODE_TYPED, 8);
    ca_turn_peer_done(&t, 0);
    CHECK(ca_turn_tick(&t, CT_LISTEN, 6000) == CT_HOLD && ca_turn_tick(&t, CT_LISTEN, 8000) == CT_FALLBACK, "8 s 退回");
    /* 切回 auto 不再等 */
    ca_turn_peer_done(&t, 9000);
    ca_turn_set_mode(&t, CA_MODE_AUTO);
    CHECK(!t.waiting && ca_turn_tick(&t, CT_LISTEN, 30000) == CT_NONE && ca_turn_peer_done(&t, 30000), "切回 auto");
}

static void test_listen(void)
{
    ca_turn_t t;
    ca_turn_reset(&t, CA_MODE_LISTEN, 15);
    CHECK(!ca_turn_peer_done(&t, 0) && !t.waiting && ca_turn_quiet(&t), "listen 只转写不开口");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 60000) == CT_NONE, "listen 不催不退回");
    CHECK(ca_turn_owner_say(&t, CT_LISTEN, true, 100) == CT_OWNER_NOW, "listen 下机主仍可让设备替说一句");
}

static void test_label(void)
{
    CHECK(ca_turn_label_speaker(10000, 1000) == 0, "下行大：对方");
    CHECK(ca_turn_label_speaker(1000, 10000) == 1, "上行大：机主");
    CHECK(ca_turn_label_speaker(5000, 4000) == -1, "差不多：分不清");
    CHECK(ca_turn_label_speaker(10, 20) == -1, "都很小：分不清");
    CHECK(ca_turn_label_speaker(3000, 0) == 0 && ca_turn_label_speaker(0, 3000) == 1, "一路静音");
}

/* ---- 2026-10-30 验收第 1 轮：机主消息队列、长度边界、结束语补一句、call_typing ---- */
static char g_buf[CA_MSGQ_MAX][CA_SAY_IN_MAX];

static void attach(ca_turn_t *t, ca_mode_t mode)
{
    char *bufs[CA_MSGQ_MAX] = {g_buf[0], g_buf[1], g_buf[2], g_buf[3]};
    ca_turn_reset(t, mode, 15);
    ca_turn_attach(t, bufs);
}

/* n 个同一个字（UTF-8 字节串 u）拼起来，可再接尾巴 */
static const char *rep(char *out, size_t cap, const char *u, int n, const char *tail)
{
    size_t o = 0;
    out[0] = 0;
    for (int i = 0; i < n && o + strlen(u) < cap; i++) {
        o += (size_t)snprintf(out + o, cap - o, "%s", u);
    }
    snprintf(out + o, cap - o, "%s", tail ? tail : "");
    return out;
}

static void test_len(void)
{
    static char b[2048];
    ca_turn_t t;
    int err = 9;
    CHECK(ca_turn_check_text(rep(b, sizeof(b), "好", 63, NULL)) == 0, "63 个汉字可以");
    CHECK(ca_turn_check_text(rep(b, sizeof(b), "好", 64, NULL)) == 0, "64 个汉字可以（旧缓冲 192 字节只留得下 63 个）");
    CHECK(ca_turn_check_text(rep(b, sizeof(b), "好", 200, NULL)) == 0, "200 个汉字可以");
    CHECK(ca_turn_check_text(rep(b, sizeof(b), "好", 201, NULL)) == -2, "201 个汉字 too_long");
    CHECK(ca_turn_check_text(rep(b, sizeof(b), "\xF0\x9F\x98\x80", 200, NULL)) == 0, "200 个 emoji（800 字节）可以");
    CHECK(ca_turn_check_text("") == -1 && ca_turn_check_text(NULL) == -1, "空");
    CHECK(ca_turn_check_text("\xE5\xA5") == -3, "半个汉字：非法 UTF-8");
    /* 200 字、末尾是否定：整句进缓冲，一个字不少 */
    attach(&t, CA_MODE_AUTO);
    rep(b, sizeof(b), "好", 194, "不要敲门");
    CHECK(ca_turn_check_text(b) == 0, "198 字 + 否定");
    CHECK(ca_turn_enqueue(&t, CT_LISTEN, b, false, 7, 3, 1000, &err) == CT_OWNER_NOW && err == 0, "受理");
    ca_msg_t *h = ca_turn_head(&t);
    CHECK(h && h->id == 7 && h->call_seq == 3 && strcmp(h->text, b) == 0, "原文完整保存");
    CHECK(h && strlen(h->text) >= 4 && strcmp(h->text + strlen(h->text) - strlen("不要敲门"), "不要敲门") == 0,
          "末尾否定还在");
    /* emoji 混合 */
    attach(&t, CA_MODE_AUTO);
    rep(b, sizeof(b), "\xF0\x9F\x9A\xAA", 190, "别放丰巢");   /* 🚪×190 + 4 字 */
    CHECK(ca_turn_enqueue(&t, CT_LISTEN, b, true, 8, 3, 1000, &err) == CT_OWNER_NOW && err == 0 &&
              strcmp(ca_turn_head(&t)->text, b) == 0 && t.raw,
          "emoji 混合 + raw 完整保存");
    rep(b, sizeof(b), "好", 201, NULL);
    CHECK(ca_turn_enqueue(&t, CT_LISTEN, b, false, 9, 3, 1000, &err) == CT_NONE && err == -2 && ca_turn_queued(&t) == 1,
          "超长不入队、不截断");
}

static void test_queue(void)
{
    ca_turn_t t;
    int err;
    attach(&t, CA_MODE_AUTO);
    /* 连续两条，第二条 raw：各自保存 raw，前一条交给 TTS 后第二条才轮到 */
    CHECK(ca_turn_enqueue(&t, CT_LISTEN, "放门口", false, 1, 5, 1000, &err) == CT_OWNER_NOW, "A 立即改写");
    CHECK(ca_turn_enqueue(&t, CT_LISTEN, "不用敲门", true, 2, 5, 1100, &err) == CT_NONE && err == 0, "B 排队");
    CHECK(ca_turn_queued(&t) == 2 && !t.raw, "队首仍是 A（改写）");
    ca_turn_rewrite_sent(&t, 1100);
    CHECK(ca_turn_tick(&t, CT_LISTEN, 2000) == CT_NONE, "A 改写在路上，B 不插队");
    ca_turn_owner_done(&t);   /* A 改写回来、交给 TTS */
    CHECK(ca_turn_owner_after(&t) == CA_AFTER_LISTEN, "没有暂存的挂断");
    ca_msg_t *h = ca_turn_head(&t);
    CHECK(h && h->id == 2 && h->raw && t.raw && strcmp(h->text, "不用敲门") == 0, "B 成了队首、raw 保留");
    CHECK(ca_turn_tick(&t, CT_SPEAK, 2100) == CT_NONE, "A 还在念");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 4000) == CT_OWNER_NOW && t.raw, "A 念完 B 原文念");
    ca_turn_owner_done(&t);
    CHECK(!t.pending && ca_turn_queued(&t) == 0, "队列空");
    /* 队满 */
    attach(&t, CA_MODE_AUTO);
    for (int i = 0; i < CA_MSGQ_MAX; i++) {
        ca_turn_enqueue(&t, CT_SPEAK, "一句", false, (uint32_t)(10 + i), 5, 1000, &err);
        CHECK(err == 0, "第 %d 条受理", i + 1);
    }
    CHECK(ca_turn_enqueue(&t, CT_SPEAK, "第五句", false, 99, 5, 1000, &err) == CT_NONE && err == -1, "第 5 条 queue_full");
    uint32_t ids[8];
    CHECK(ca_turn_drain(&t, ids, 8) == 4 && ids[0] == 10 && ids[3] == 13 && !t.pending && ca_turn_queued(&t) == 0,
          "通话结束：4 条全部 cancelled");
    /* 环形缓冲回绕 */
    attach(&t, CA_MODE_AUTO);
    for (int r = 0; r < 6; r++) {
        ca_turn_enqueue(&t, CT_LISTEN, "甲", false, (uint32_t)(100 + 2 * r), 5, 0, &err);
        ca_turn_enqueue(&t, CT_LISTEN, "乙", true, (uint32_t)(101 + 2 * r), 5, 0, &err);
        ca_turn_owner_done(&t);
        CHECK(ca_turn_head(&t) && ca_turn_head(&t)->id == (uint32_t)(101 + 2 * r), "回绕第 %d 轮", r);
        ca_turn_owner_done(&t);
    }
}

static void test_end_hold(void)
{
    ca_turn_t t;
    int err;
    /* 结束语（AFTER_END）在念时机主补一句：念完结束语先念机主这句，再挂断 */
    attach(&t, CA_MODE_AUTO);
    CHECK(ca_turn_enqueue(&t, CT_SPEAK, "不要放丰巢", false, 1, 5, 1000, &err) == CT_NONE, "结束语 SPEAK 中：排队");
    CHECK(ca_turn_drain_end(&t, CA_AFTER_END) == CA_AFTER_LISTEN && t.end_hold == CA_AFTER_END, "结束语念完不挂断");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 3000) == CT_OWNER_NOW, "回到 LISTEN 念机主这句");
    ca_turn_rewrite_sent(&t, 3000);
    ca_turn_owner_done(&t);
    CHECK(ca_turn_owner_after(&t) == CA_AFTER_END && t.end_hold == 0, "机主这句之后再挂断");
    CHECK(ca_turn_drain_end(&t, CA_AFTER_END) == CA_AFTER_END, "队列空：照常挂断");
    /* 转接同理；两条都念完才转接 */
    attach(&t, CA_MODE_AUTO);
    ca_turn_enqueue(&t, CT_SPEAK, "等一下", false, 1, 5, 0, &err);
    ca_turn_enqueue(&t, CT_SPEAK, "我来接", true, 2, 5, 0, &err);
    CHECK(ca_turn_drain_end(&t, CA_AFTER_OWNER) == CA_AFTER_LISTEN, "转接前先念");
    ca_turn_tick(&t, CT_LISTEN, 10);
    ca_turn_owner_done(&t);
    CHECK(ca_turn_owner_after(&t) == CA_AFTER_LISTEN, "还剩一条：先不转接");
    CHECK(ca_turn_tick(&t, CT_SPEAK, 20) == CT_NONE, "第一条还在念：第二条等");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 30) == CT_OWNER_NOW, "念完轮到第二条");
    ca_turn_owner_done(&t);
    CHECK(ca_turn_owner_after(&t) == CA_AFTER_OWNER, "都念完再转接");
    /* 通话结束清掉暂存 */
    attach(&t, CA_MODE_AUTO);
    ca_turn_enqueue(&t, CT_SPEAK, "x", false, 1, 5, 0, &err);
    ca_turn_drain_end(&t, CA_AFTER_END);
    ca_turn_drain(&t, NULL, 0);
    CHECK(t.end_hold == 0, "drain 清掉 end_hold");
}

static void test_typing(void)
{
    ca_turn_t t;
    attach(&t, CA_MODE_TYPED);
    CHECK(ca_turn_typing(&t, 0) == 0 && ca_turn_typed_remaining(&t, 0) == -1, "没在等：不续期");
    ca_turn_peer_done(&t, 10000);
    CHECK(ca_turn_typed_remaining(&t, 10000) == 15000, "截止 = 对方说完 + 15 s");
    CHECK(ca_turn_typing(&t, 12000) == 13000, "早期打字：截止不提前（仍 25 s）");
    CHECK(ca_turn_typing(&t, 20000) == 10000, "20 s 打字：延到 30 s");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 25000) == CT_HOLD, "原 15 s 回退不触发（只念过一次 hold）");
    CHECK(ca_turn_typing(&t, 35000) == 5000, "上限 = 对方说完 + 30 s（40 s）");
    CHECK(ca_turn_typing(&t, 39000) == 1000, "不再超过上限");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 39999) == CT_NONE && ca_turn_tick(&t, CT_LISTEN, 40000) == CT_FALLBACK,
          "40 s 才回退");
    CHECK(ca_turn_typed_remaining(&t, 40000) == -1 && ca_turn_typing(&t, 40001) == 0, "回退后不再续期");
    /* 14–16 s 边界：14.9 s 打字续期，16 s 不回退；16 s 提交则不回退 */
    attach(&t, CA_MODE_TYPED);
    ca_turn_peer_done(&t, 0);
    ca_turn_typing(&t, 14900);
    CHECK(ca_turn_tick(&t, CT_LISTEN, 16000) != CT_FALLBACK && ca_turn_tick(&t, CT_LISTEN, 16010) == CT_NONE,
          "14.9 s 还在打字：16 s 不自答");
    int err;
    CHECK(ca_turn_enqueue(&t, CT_LISTEN, "马上到", false, 3, 1, 16000, &err) == CT_OWNER_NOW, "16 s 提交");
    CHECK(ca_turn_typed_remaining(&t, 16000) == -1 && ca_turn_tick(&t, CT_LISTEN, 30000) != CT_FALLBACK, "提交后不回退");
    /* typed_wait 60 s：上限不比原截止早 */
    ca_turn_reset(&t, CA_MODE_TYPED, 60);
    ca_turn_peer_done(&t, 0);
    CHECK(ca_turn_typing(&t, 1000) == 59000, "原截止 60 s 不被 30 s 上限缩短");
    /* 回退前机主消息已在队：tick 先给机主（不自答） */
    attach(&t, CA_MODE_TYPED);
    ca_turn_peer_done(&t, 0);
    ca_turn_enqueue(&t, CT_SPEAK, "好的", false, 4, 1, 14000, &err);
    CHECK(ca_turn_tick(&t, CT_LISTEN, 15000) == CT_OWNER_NOW, "队列非空：机主优先，不回退");
    CHECK(t.fallbacks == 0, "没有退回自答");
}

/* 第 2 轮 N1：受理（预占、还在任务队列里）与结束语排空时的挂断判断交错 */
static void test_gate(void)
{
    ca_turn_t t;
    ca_gate_t g = {0};
    int err;
    attach(&t, CA_MODE_AUTO);
    /* ① 结束语在念；HTTP 任务受理了一条（预占），call_agent 任务还没搬进 ca_turn */
    CHECK(ca_gate_accept(&g) == 0 && g.reserved == 1 && ca_turn_queued(&t) == 0, "受理：预占 1、业务队列还空");
    /* ② tick：结束语排空，要挂断 → 看到预占，不挂 */
    CHECK(ca_gate_end_decision(&g, &t, CA_AFTER_END) == CA_AFTER_LISTEN && t.end_hold == CA_AFTER_END && !g.closing,
          "预占未搬入也算待处理：不挂断");
    /* ③ 消息搬入并轮到它 */
    CHECK(ca_turn_enqueue(&t, CT_LISTEN, "不要放丰巢", false, 1, 9, 100, &err) == CT_OWNER_NOW, "搬入后立即处理");
    ca_turn_owner_done(&t);
    ca_gate_release(&g, 1);
    int after = ca_turn_owner_after(&t);
    CHECK(after == CA_AFTER_END, "念机主这句时带上暂存的挂断");
    /* ④ 这句念的时候又受理了一条 */
    CHECK(ca_gate_accept(&g) == 0, "又受理一条");
    CHECK(ca_gate_end_decision(&g, &t, after) == CA_AFTER_LISTEN && !g.closing, "排空时还有预占：继续不挂");
    ca_turn_enqueue(&t, CT_LISTEN, "谢谢", true, 2, 9, 200, &err);
    ca_turn_owner_done(&t);
    ca_gate_release(&g, 1);
    after = ca_turn_owner_after(&t);
    CHECK(ca_gate_end_decision(&g, &t, after) == CA_AFTER_END && g.closing, "都念完：挂断并关门");
    CHECK(ca_gate_accept(&g) == -2 && g.reserved == 0, "关门后 call_say = call_ending");
    /* 队满 */
    ca_gate_t g2 = {0};
    for (int i = 0; i < CA_MSGQ_MAX; i++) ca_gate_accept(&g2);
    CHECK(ca_gate_accept(&g2) == -1, "预占满 4：queue_full");
    CHECK(ca_gate_end_decision(&g2, &t, CA_AFTER_LISTEN) == CA_AFTER_LISTEN && !g2.closing, "普通 LISTEN 不关门");
}

/* 第 2 轮 N2：TTS 结果判定 */
static void test_tts_verdict(void)
{
    CHECK(ca_turn_tts_verdict(true, 0, 48000, 48000, false, false, false) == NULL, "完整生成 + 入缓冲：成功");
    CHECK(!strcmp(ca_turn_tts_verdict(false, 0, 0, 0, false, false, false), "tts"), "一段都没有：tts");
    CHECK(!strcmp(ca_turn_tts_verdict(true, -1, 12000, 0, false, false, false), "tts_partial"), "首包后失败：tts_partial");
    CHECK(!strcmp(ca_turn_tts_verdict(true, 0, 30000, 48000, false, false, false), "tts_partial"), "样本数对不上：tts_partial");
    CHECK(!strcmp(ca_turn_tts_verdict(true, 0, 48000, 48000, true, false, false), "tts_partial"), "块被丢：tts_partial");
    CHECK(!strcmp(ca_turn_tts_verdict(true, 0, 48000, 48000, false, true, false), "ul_overflow"), "上行少写：ul_overflow");
    CHECK(ca_turn_tts_verdict(true, 0, 48000, 0, false, false, false) == NULL, "合成没报总数：只看错误");
}

/* 第 3 轮 N11：DONE 丢了（有首包 / 无首包）也有终态，后面排队的句子照常继续 */
static void test_done_lost(void)
{
    ca_turn_t t;
    int err;
    attach(&t, CA_MODE_AUTO);
    /* 有首包：A 在念，B 排队；A 的 DONE 丢了 */
    ca_turn_enqueue(&t, CT_LISTEN, "放门口", true, 1, 9, 0, &err);
    ca_turn_enqueue(&t, CT_LISTEN, "不用敲门", true, 2, 9, 0, &err);
    ca_turn_owner_done(&t);                  /* A 交给 TTS */
    bool streaming = true;
    int64_t last_chunk = 1000;               /* 首包在 1 s */
    CHECK(!ca_turn_tts_overdue(streaming, last_chunk, 8999), "8 s 内还在等 DONE");
    CHECK(ca_turn_tts_overdue(streaming, last_chunk, 9000), "上一块之后 8 s 没 DONE：收尾");
    streaming = false;
    const char *why = ca_turn_tts_verdict(true, 0, 12000, 0, false, false, true);
    CHECK(why && !strcmp(why, "tts_done_lost"), "A 终态 failed：tts_done_lost");
    CHECK(ca_turn_tick(&t, CT_SPEAK, 9100) == CT_NONE && ca_turn_tick(&t, CT_LISTEN, 9500) == CT_OWNER_NOW &&
              ca_turn_head(&t)->id == 2,
          "排空后 B 继续");
    ca_turn_owner_done(&t);
    /* 无首包：DONE 投递失败（重投 3 次仍失败）→ 立即收尾；或请求后 8 s 一块都没来 */
    CHECK(ca_turn_tts_overdue(true, 20000, 28000), "无首包：请求后 8 s 收尾");
    why = ca_turn_tts_verdict(false, 0, 0, 0, false, false, true);
    CHECK(why && !strcmp(why, "tts_done_lost"), "无首包丢 DONE：tts_done_lost");
    CHECK(!ca_turn_tts_overdue(false, 0, 999999), "不在 streaming：不触发");
    CHECK(!t.pending && ca_turn_queued(&t) == 0, "都有终态，队列空");
}

int main(void)
{
    test_done_lost();
    test_gate();
    test_tts_verdict();
    test_len();
    test_queue();
    test_end_hold();
    test_typing();
    test_label();
    test_resolve();
    test_auto_owner();
    test_rewrite_timing();
    test_typed();
    test_listen();
    printf("ca_turn: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
