/* 机主插话 / 换模式的时序：由旧仓库 call_agent/test_host/test_ca_turn.c 移植。
 * 没搬的几组：跨任务受理计数（test_gate，行为改由会话测试覆盖）、合成结果判定（test_tts_verdict、test_done_lost，归宿主）、旁听分人（test_label） */
#include "ca_turn.h"
#include "check.h"

/* 没有特别内容的一条 */
static ct_act_t say(ca_turn_t *t, ct_st_t st, bool raw, int64_t now)
{
    int err;
    return ca_turn_enqueue(t, st, "好", raw, 0, now, &err);
}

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
    CHECK(say(&t, CT_LISTEN, false, 1000) == CT_OWNER_NOW && t.in_flight, "LISTEN 立即改写");
    CHECK(say(&t, CT_LISTEN, false, 1001) == CT_NONE, "已有一句在路上不覆盖");
    /* THINK：立即（调用方作废本轮自答） */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    CHECK(say(&t, CT_THINK, false, 1000) == CT_OWNER_NOW, "THINK 取消自答改走改写");
    /* SPEAK：排队，说完（LISTEN）才轮到 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    CHECK(say(&t, CT_SPEAK, false, 1000) == CT_NONE && t.n && !t.in_flight, "SPEAK 排队");
    CHECK(ca_turn_tick(&t, CT_SPEAK, 3000) == CT_NONE, "还在说");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 3100) == CT_OWNER_NOW, "说完就念");
    /* CAPTURE：对方这段 1.5 s 内说完（进 THINK）→ 立即；否则 1.5 s 打断 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    CHECK(say(&t, CT_CAPTURE, false, 1000) == CT_NONE, "CAPTURE 先等");
    CHECK(ca_turn_tick(&t, CT_CAPTURE, 2499) == CT_NONE, "1.5 s 内继续等");
    CHECK(ca_turn_tick(&t, CT_CAPTURE, 2500) == CT_OWNER_NOW, "1.5 s 到了打断");
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    say(&t, CT_CAPTURE, false, 1000);
    CHECK(ca_turn_tick(&t, CT_THINK, 1800) == CT_OWNER_NOW, "对方这段先说完");
    /* 机主那句在等时，对方 FINAL 不触发自答 */
    CHECK(!ca_turn_peer_done(&t, 1900), "机主优先");
    /* raw：不走改写，不超时 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    CHECK(say(&t, CT_LISTEN, true, 0) == CT_OWNER_NOW && ca_turn_head(&t)->raw, "raw 原文");
    CHECK(ca_turn_tick(&t, CT_SPEAK, 99999) == CT_NONE, "raw 不进改写超时");
}

static void test_rewrite_timing(void)
{
    ca_turn_t t;
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    say(&t, CT_LISTEN, false, 1000);
    ca_turn_owner_done(&t);
    CHECK(t.n == 0 && ca_turn_tick(&t, CT_LISTEN, 4100) == CT_NONE, "结束后清掉");
    /* 请求发出后 6 s 没回 → 原文念 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    say(&t, CT_LISTEN, false, 0);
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
    CHECK(say(&t, CT_LISTEN, false, 32000) == CT_OWNER_NOW && !t.waiting, "机主回了就不等了");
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
    CHECK(say(&t, CT_LISTEN, true, 100) == CT_OWNER_NOW, "listen 下机主仍可让设备替说一句");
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
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    rep(b, sizeof(b), "好", 194, "不要敲门");
    CHECK(ca_turn_check_text(b) == 0, "198 字 + 否定");
    CHECK(ca_turn_enqueue(&t, CT_LISTEN, b, false, 7, 1000, &err) == CT_OWNER_NOW && err == 0, "受理");
    const ca_msg_t *h = ca_turn_head(&t);
    CHECK(h && h->id == 7 && strcmp(h->text, b) == 0, "原文完整保存");
    CHECK(h && strlen(h->text) >= 4 && strcmp(h->text + strlen(h->text) - strlen("不要敲门"), "不要敲门") == 0,
          "末尾否定还在");
    /* emoji 混合 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    rep(b, sizeof(b), "\xF0\x9F\x9A\xAA", 190, "别放丰巢");   /* 🚪×190 + 4 字 */
    CHECK(ca_turn_enqueue(&t, CT_LISTEN, b, true, 8, 1000, &err) == CT_OWNER_NOW && err == 0 &&
              strcmp(ca_turn_head(&t)->text, b) == 0 && ca_turn_head(&t)->raw,
          "emoji 混合 + raw 完整保存");
    rep(b, sizeof(b), "好", 201, NULL);
    CHECK(ca_turn_enqueue(&t, CT_LISTEN, b, false, 9, 1000, &err) == CT_NONE && err == -2 && t.n == 1,
          "超长不入队、不截断");
}

static void test_queue(void)
{
    ca_turn_t t;
    int err;
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    /* 连续两条，第二条 raw：各自保存 raw，前一条交给 TTS 后第二条才轮到 */
    CHECK(ca_turn_enqueue(&t, CT_LISTEN, "放门口", false, 1, 1000, &err) == CT_OWNER_NOW, "A 立即改写");
    CHECK(ca_turn_enqueue(&t, CT_LISTEN, "不用敲门", true, 2, 1100, &err) == CT_NONE && err == 0, "B 排队");
    CHECK(t.n == 2 && !ca_turn_head(&t)->raw, "队首仍是 A（改写）");
    ca_turn_rewrite_sent(&t, 1100);
    CHECK(ca_turn_tick(&t, CT_LISTEN, 2000) == CT_NONE, "A 改写在路上，B 不插队");
    ca_turn_owner_done(&t);   /* A 改写回来、交给 TTS */
    CHECK(ca_turn_owner_after(&t) == CA_AFTER_LISTEN, "没有暂存的挂断");
    const ca_msg_t *h = ca_turn_head(&t);
    CHECK(h && h->id == 2 && h->raw && strcmp(h->text, "不用敲门") == 0, "B 成了队首、raw 保留");
    CHECK(ca_turn_tick(&t, CT_SPEAK, 2100) == CT_NONE, "A 还在念");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 4000) == CT_OWNER_NOW, "A 念完 B 原文念");
    ca_turn_owner_done(&t);
    CHECK(t.n == 0, "队列空");
    /* 队满 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    for (int i = 0; i < CA_MSGQ_MAX; i++) {
        ca_turn_enqueue(&t, CT_SPEAK, "一句", false, (uint32_t)(10 + i), 1000, &err);
        CHECK(err == 0, "第 %d 条受理", i + 1);
    }
    CHECK(ca_turn_enqueue(&t, CT_SPEAK, "第五句", false, 99, 1000, &err) == CT_NONE && err == -1, "第 5 条 queue_full");
    uint32_t ids[CA_MSGQ_MAX];
    CHECK(ca_turn_drain(&t, ids) == 4 && ids[0] == 10 && ids[3] == 13 && t.n == 0,
          "通话结束：4 条全部 cancelled");
    /* 环形缓冲回绕 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    for (int r = 0; r < 6; r++) {
        ca_turn_enqueue(&t, CT_LISTEN, "甲", false, (uint32_t)(100 + 2 * r), 0, &err);
        ca_turn_enqueue(&t, CT_LISTEN, "乙", true, (uint32_t)(101 + 2 * r), 0, &err);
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
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    CHECK(ca_turn_enqueue(&t, CT_SPEAK, "不要放丰巢", false, 1, 1000, &err) == CT_NONE, "结束语 SPEAK 中：排队");
    CHECK(ca_turn_drain_end(&t, CA_AFTER_END) == CA_AFTER_LISTEN && t.end_hold == CA_AFTER_END, "结束语念完不挂断");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 3000) == CT_OWNER_NOW, "回到 LISTEN 念机主这句");
    ca_turn_rewrite_sent(&t, 3000);
    ca_turn_owner_done(&t);
    CHECK(ca_turn_owner_after(&t) == CA_AFTER_END && t.end_hold == 0, "机主这句之后再挂断");
    CHECK(ca_turn_drain_end(&t, CA_AFTER_END) == CA_AFTER_END, "队列空：照常挂断");
    /* 转接同理；两条都念完才转接 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    ca_turn_enqueue(&t, CT_SPEAK, "等一下", false, 1, 0, &err);
    ca_turn_enqueue(&t, CT_SPEAK, "我来接", true, 2, 0, &err);
    CHECK(ca_turn_drain_end(&t, CA_AFTER_OWNER) == CA_AFTER_LISTEN, "转接前先念");
    ca_turn_tick(&t, CT_LISTEN, 10);
    ca_turn_owner_done(&t);
    CHECK(ca_turn_owner_after(&t) == CA_AFTER_LISTEN, "还剩一条：先不转接");
    CHECK(ca_turn_tick(&t, CT_SPEAK, 20) == CT_NONE, "第一条还在念：第二条等");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 30) == CT_OWNER_NOW, "念完轮到第二条");
    ca_turn_owner_done(&t);
    CHECK(ca_turn_owner_after(&t) == CA_AFTER_OWNER, "都念完再转接");
    /* 通话结束清掉暂存 */
    ca_turn_reset(&t, CA_MODE_AUTO, 15);
    ca_turn_enqueue(&t, CT_SPEAK, "x", false, 1, 0, &err);
    ca_turn_drain_end(&t, CA_AFTER_END);
    uint32_t ids[CA_MSGQ_MAX];
    ca_turn_drain(&t, ids);
    CHECK(t.end_hold == 0, "drain 清掉 end_hold");
}

static void test_typing(void)
{
    ca_turn_t t;
    ca_turn_reset(&t, CA_MODE_TYPED, 15);
    CHECK(ca_turn_typing(&t, 0) == 0 && !t.waiting, "没在等：不续期");
    ca_turn_peer_done(&t, 10000);
    CHECK(t.waiting && t.deadline_ms == 25000, "截止 = 对方说完 + 15 s");
    CHECK(ca_turn_typing(&t, 12000) == 13000, "早期打字：截止不提前（仍 25 s）");
    CHECK(ca_turn_typing(&t, 20000) == 10000, "20 s 打字：延到 30 s");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 25000) == CT_HOLD, "原 15 s 回退不触发（只念过一次 hold）");
    CHECK(ca_turn_typing(&t, 35000) == 5000, "上限 = 对方说完 + 30 s（40 s）");
    CHECK(ca_turn_typing(&t, 39000) == 1000, "不再超过上限");
    CHECK(ca_turn_tick(&t, CT_LISTEN, 39999) == CT_NONE && ca_turn_tick(&t, CT_LISTEN, 40000) == CT_FALLBACK,
          "40 s 才回退");
    CHECK(!t.waiting && ca_turn_typing(&t, 40001) == 0, "回退后不再续期");
    /* 14–16 s 边界：14.9 s 打字续期，16 s 不回退；16 s 提交则不回退 */
    ca_turn_reset(&t, CA_MODE_TYPED, 15);
    ca_turn_peer_done(&t, 0);
    ca_turn_typing(&t, 14900);
    CHECK(ca_turn_tick(&t, CT_LISTEN, 16000) != CT_FALLBACK && ca_turn_tick(&t, CT_LISTEN, 16010) == CT_NONE,
          "14.9 s 还在打字：16 s 不自答");
    int err;
    CHECK(ca_turn_enqueue(&t, CT_LISTEN, "马上到", false, 3, 16000, &err) == CT_OWNER_NOW, "16 s 提交");
    CHECK(!t.waiting && ca_turn_tick(&t, CT_LISTEN, 30000) != CT_FALLBACK, "提交后不回退");
    /* typed_wait 60 s：上限不比原截止早 */
    ca_turn_reset(&t, CA_MODE_TYPED, 60);
    ca_turn_peer_done(&t, 0);
    CHECK(ca_turn_typing(&t, 1000) == 59000, "原截止 60 s 不被 30 s 上限缩短");
    /* 回退前机主消息已在队：tick 先给机主（不自答） */
    ca_turn_reset(&t, CA_MODE_TYPED, 15);
    ca_turn_peer_done(&t, 0);
    ca_turn_enqueue(&t, CT_SPEAK, "好的", false, 4, 14000, &err);
    CHECK(ca_turn_tick(&t, CT_LISTEN, 15000) == CT_OWNER_NOW, "队列非空：机主优先，不回退");
    CHECK(t.fallbacks == 0, "没有退回自答");
}

/* 宿主按 ca_turn_next 定闹钟：该有动作的时刻一个都不能漏 */
static void test_next(void)
{
    ca_turn_t t;
    int err;
    ca_turn_reset(&t, CA_MODE_TYPED, 15);
    CHECK(ca_turn_next(&t, CT_LISTEN) == INT64_MAX, "没事");
    ca_turn_peer_done(&t, 1000);
    CHECK(ca_turn_next(&t, CT_LISTEN) == 7000 && ca_turn_tick(&t, CT_LISTEN, 7000) == CT_HOLD, "先 hold");
    CHECK(ca_turn_next(&t, CT_LISTEN) == 16000 && ca_turn_next(&t, CT_SPEAK) == INT64_MAX && ca_turn_tick(&t, CT_LISTEN, 16000) == CT_FALLBACK, "再退回");
    ca_turn_enqueue(&t, CT_CAPTURE, "等下", false, 1, 20000, &err);
    CHECK(ca_turn_next(&t, CT_CAPTURE) == 21500 && ca_turn_tick(&t, CT_CAPTURE, 21500) == CT_OWNER_NOW, "插话");
    ca_turn_rewrite_sent(&t, 21700);
    CHECK(ca_turn_next(&t, CT_LISTEN) == 27700 && ca_turn_tick(&t, CT_LISTEN, 27700) == CT_OWNER_RAW, "改写超时");
}

/* 断网的那段不算数：各个时刻一起往后挪 */
static void test_shift(void)
{
    ca_turn_t t;
    ca_turn_reset(&t, CA_MODE_TYPED, 15);
    ca_turn_shift(&t, 5000);
    CHECK(ca_turn_next(&t, CT_LISTEN) == INT64_MAX, "没在等就没什么可挪");
    ca_turn_peer_done(&t, 1000);
    ca_turn_shift(&t, 5000);
    CHECK(ca_turn_next(&t, CT_LISTEN) == 12000 && ca_turn_tick(&t, CT_LISTEN, 11999) == CT_NONE && ca_turn_tick(&t, CT_LISTEN, 12000) == CT_HOLD,
          "该念稍等的时刻");
    ca_turn_shift(&t, 1000);
    CHECK(ca_turn_next(&t, CT_LISTEN) == 22000 && ca_turn_tick(&t, CT_LISTEN, 22000) == CT_FALLBACK, "退回自答的时刻");
}

int main(void)
{
    test_resolve();
    test_auto_owner();
    test_rewrite_timing();
    test_typed();
    test_listen();
    test_len();
    test_queue();
    test_end_hold();
    test_typing();
    test_next();
    test_shift();
    return DONE("ca_turn");
}
