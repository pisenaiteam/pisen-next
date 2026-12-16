/* 跟对方说话这一段：轮到谁、问模型、打字代说、请本人接、断网。留置缺陷 3（地址闸门）、4、5、7 的回归在这里 */
#include "session_util.h"

static const cJSON *st(void) { return last("state"); }
static const char *say_text(void) { return str(last("say"), "text"); }
static const char *kind(void) { return str(last("say"), "kind"); }
static const char *sys(const char *k) { return msg(ask_of(k), 0); }
#define CMD(c, more) ev("\"ev\":\"cmd\",\"cmd\":\"" c "\"" more)
#define TYPE(text) CMD("say", ",\"arg\":\"" text "\"")

/* 第一句 */
static void greeting(void)
{
    const struct {
        const char *more, *want;
    } v[] = {
        {"", "喂，你好，哪位？"},
        {"\"number\":\"13900000001\"", "喂，您好，他现在不方便接，有什么事跟我说就行。"},
        {"\"cfg\":{\"disclose\":true}", "您好，他现在不方便接电话，我是他的 AI 助理，您是哪位？"},
        {"\"number\":\"13900000001\",\"cfg\":{\"disclose\":true}", "您好，他现在不方便接电话，我是他的 AI 助理，有什么事跟我说就行。"},
        {"\"cfg\":{\"disclose\":false,\"keep_audio\":true}", "您好，他现在不方便接电话，我是他的 AI 助理，您是哪位？这通电话会录音。"},
        {"\"settings\":{\"opener\":\"你好，他在忙，我帮他接的\"}", "你好，他在忙，我帮他接的"},
        {"\"settings\":{\"opener\":\"你好，他在忙。\"},\"cfg\":{\"disclose\":true}", "你好，他在忙。我是他的 AI 助理。"},
        {"\"settings\":{\"opener\":\"你好，他在忙\"},\"cfg\":{\"disclose\":true}", "你好，他在忙。我是他的 AI 助理。"},
        {"\"settings\":{\"opener\":\"喂，{caller}？\"}", "喂？"},
        {"\"settings\":{\"opener\":\"{caller}，你好呀\"}", "你好呀"},
        {"\"settings\":{\"opener\":\"喂，{caller}，我是他的助理。\"}", "喂，我是他的助理。"},
        {"\"settings\":{\"opener\":\"喂{caller}，请讲\"}", "喂，请讲"},
        {"\"settings\":{\"opener\":\"你好，我是 AI 助理。\"},\"cfg\":{\"disclose\":true}", "你好，我是 AI 助理。"},
        {"\"settings\":{\"owner_call\":\"林工\"},\"cfg\":{\"disclose\":true}", "您好，林工现在不方便接电话，我是他的 AI 助理，您是哪位？"},
        {"\"number\":\"13600000003\"", "喂，胖子？"},
        {"\"drop\":true", "他现在不方便接，稍后给您回电，再见。"},
        {"\"drop\":true,\"settings\":{\"owner_call\":\"林工\"},\"cfg\":{\"disclose\":true}", "您好，我是林工的 AI 助理。他现在不方便接，稍后给您回电，再见。"},
    };
    book("person_put", "\"person\":{\"number\":\"13900000001\",\"name\":\"妈妈\",\"tier\":\"vip\"}");
    book("persona_put", "\"persona\":{\"name\":\"老张\",\"match\":{\"numbers\":[\"13600000003\"]},\"base\":\"friend\",\"relation\":\"friend\","
                        "\"call_them\":\"胖子\",\"greeting\":\"喂，{caller}？\"}");
    for (size_t i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
        char t[512];
        snprintf(t, sizeof(t), "%s%s\"stage\":\"ai\"", v[i].more, v[i].more[0] ? "," : "");
        start(t);
        /* 1793000000 = 2026-10-26 晚上：「您好」会换成「晚上好」 */
        char want[256];
        ca_copy(want, sizeof(want), v[i].want);
        const char *got = say_text();
        if (!strncmp(want, "您好", 6) && strncmp(got, "您好", 6)) {
            got = strstr(got, "，");
            CHECK(got && IS(got, strstr(want, "，")), "第 %zu 种：%s", i, say_text());
        } else {
            CHECK(IS(got, want), "第 %zu 种：%s", i, got);
        }
    }
    stop();
}

/* 一轮：对方说 → 问模型 → 说 → 挂 */
static void turn(void)
{
    talk("\"number\":\"13800004321\"");
    hear("喂你好，美团外卖，到楼下了放哪里");
    const cJSON *a = ask_of("reply");
    CHECK(a && IS(str(last("line"), "who"), "peer"), "没去问模型");
    CHECK(yes(a, "json") && num(a, "max_tokens") == 400 && IS(str(a, "tier"), "fast") && num(a, "timeout_ms") == 8000 && !yes(a, "backup"), "请求参数");
    CHECK(IS(msg(a, -1), "喂你好，美团外卖，到楼下了放哪里"), "%s", msg(a, -1));
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(a, "messages")) == 2, "第一轮没有历史");
    CHECK(HAS(sys("reply"), "外卖") && HAS(sys("reply"), "4321") && !HAS(sys("reply"), "13800004321"), "号码只给尾号");
    mark();
    model("好的，放门口就行，不用敲门。", "continue", "快递外卖", 0.9, "\"caller\":\"美团外卖\",\"purpose\":\"问外卖放哪\"");
    CHECK(IS(say_text(), "好的，放门口就行，不用敲门。") && IS(kind(), "reply") && IS(str(last("say"), "who"), "ai"), "%s", say_text());
    CHECK(IS(str(st(), "label"), "外卖"), "送外卖的别写成快递：%s", str(st(), "label"));
    hear("好的好的");                 /* 还在念，先记着 */
    CHECK(!ask_of("reply"), "正在说话就去问了");
    said();
    a = ask_of("reply");
    CHECK(a && IS(msg(a, -1), "好的好的"), "念完接着处理");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(a, "messages")) == 4, "带上一轮的历史");
    CHECK(strchr(msg(a, 2), '{') == msg(a, 2) && HAS(msg(a, 2), "放门口就行") && IS(str(cJSON_GetArrayItem(cJSON_GetObjectItem(a, "messages"), 2), "role"),
                                                                             "assistant"),
          "历史里我方的话也是 JSON");
    mark();
    model("辛苦了，再见。", "end", "快递外卖", 0.95, "");
    CHECK(IS(kind(), "bye"), "道别");
    said();
    CHECK(IS(str(last("phone"), "op"), "hangup") && num(st(), "can") == 0, "说完就挂");
    after(6000);
    CHECK(IS(str(last("tip"), "code"), "hangup_failed"), "挂断没回音");
    after(60000);
    CHECK(IS(str(st(), "phase"), "ended") && IS(str(last("summary"), "outcome"), "AI 挂断"), "总会收场");
}

/* 还在想，对方又说了一句：合在一起重新问 */
static void combine(void)
{
    talk("");
    hear("你好，我想问一下");
    int id = (int)num(ask_of("reply"), "id");
    mark();
    hear("他今天在不在");
    CHECK(num(last("cancel_ask"), "id") == id && IS(msg(ask_of("reply"), -1), "你好，我想问一下\n他今天在不在"), "%s", msg(ask_of("reply"), -1));
    mark();
    ev("\"ev\":\"model\",\"id\":%d,\"text\":\"{\\\"say\\\":\\\"旧的\\\"}\"", id);
    CHECK(count("say") == 0, "作废的答复还是念了");
    model("他这会儿走不开，我可以帮您转告。", "continue", "其他", 0.5, "");
    CHECK(count("say") == 1, "只念新的");
    /* 回声：我方刚念的话被收了回来 */
    said();
    mark();
    hear("他这会儿走不开我可以帮您转告");
    CHECK(count("line") == 0 && !ask_of("reply"), "把自己的话当成对方说的");
    hear("我是他同事小李");
    CHECK(ask_of("reply") != NULL, "真话要答");
}

/* 模型回得不对、不回 */
static void model_trouble(void)
{
    talk("");
    hear("喂");
    answer_ask("reply", "   \n ");
    CHECK(IS(kind(), "reply") && HAS(say_text(), "没听清"), "空白按没听清：%s", say_text());
    said();
    for (int i = 0; i < 3; i++) {
        mark();
        hear(i ? "在吗" : "你在听吗");
        answer_ask("reply", "{\"say\":\"放门口\",\"meta\":{");
        CHECK(!HAS(say_text(), "放门口") && !HAS(say_text(), "{"), "半截的 JSON 念了出去：%s", say_text());
        said();
    }
    CHECK(IS(str(latest("phone", NULL), "op"), "hangup"), "连着三次就别耗着了");

    talk("\"number\":\"13800004321\"");
    hear("你好，有个快递");
    ev("\"ev\":\"model_fail\",\"id\":%d", (int)num(ask_of("reply"), "id"));
    CHECK(IS(say_text(), "您稍等。") && IS(kind(), "wait") && yes(ask_of("reply"), "backup"), "先稳住对方，换备用的再问");
    model("放门口就行。", "continue", "快递外卖", 0.9, "");
    CHECK(count("say") == 1, "「您稍等」还没念完");
    said();
    CHECK(count("say") == 2 && IS(say_text(), "放门口就行。"), "接着念答复");
    said();
    mark();
    hear("好的，还有一个");
    after(9500);
    CHECK(count("cancel_ask") == 1 && IS(say_text(), "您稍等。") && yes(ask_of("reply"), "backup"), "没回音也一样");
    after(9500);
    said();
    CHECK(HAS(say_text(), "我先记下来") && IS(kind(), "bye"), "两次都不行：记下来，道别 %s", say_text());
    said();
    ev("\"ev\":\"ended\",\"reason\":\"local\"");
    ev("\"ev\":\"model_fail\",\"id\":%d", (int)num(ask_of("extract"), "id"));
    ev("\"ev\":\"model_fail\",\"id\":%d", (int)num(ask_of("extract"), "id"));
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(last("summary"), "todos")) == 1 && yes(last("summary"), "final"), "模型不行，待办还在");
}

/* 没听清、冷场 */
static void unclear(void)
{
    talk("");
    hear("");
    CHECK(count("say") == 0, "头一回多半是噪声");
    hear("");
    CHECK(HAS(say_text(), "没听清"), "%s", say_text());
    said();
    mark();
    hear("");
    CHECK(count("say") == 1, "已经请他再说一遍了，还听不清要马上应");
    hear("，。");
    said();
    hear("");
    hear("");
    CHECK(IS(kind(), "bye"), "连着三次：%s", say_text());
    said();
    CHECK(IS(str(last("phone"), "op"), "hangup"), "收尾");

    talk("");
    ev("\"ev\":\"hear\",\"text\":\"\",\"fail\":true");
    CHECK(HAS(say_text(), "没听清"), "识别出错马上请他再说一遍");

    talk("");
    after(12000);
    CHECK(count("say") == 1 && IS(kind(), "idle"), "12 秒没人说话问一句：%s", kind());
    said();
    after(12000);
    CHECK(IS(kind(), "bye"), "还是没人：%s", say_text());

    /* 识别一直给半句、「说完了」没来：20 秒后照样往下走 */
    talk("");
    ev("\"ev\":\"hear\",\"text\":\"我跟你讲\",\"partial\":true");
    CHECK(yes(last("line"), "partial") && num(last("line"), "seq") == 2, "半句也上屏");
    hear("我跟你讲个事");
    CHECK(num(last("line"), "seq") == 2 && !yes(last("line"), "partial"), "整句接着用同一个号");
    model("您说。", "continue", "其他", 0.3, "");
    said();
    ev("\"ev\":\"hear\",\"text\":\"嗯那个\",\"partial\":true");
    ev("\"ev\":\"hear\",\"text\":\"\"");
    CHECK(IS(str(last("line"), "text"), "") && num(last("line"), "seq") == 4, "没认出来就撤掉");
}

/* 回声：正在念、刚念完时收回来的不算；过几秒对方复述着问的要答 */
static void echo(void)
{
    talk("");
    hear("你好，顺丰快递，有个件要送过来");
    model("好嘞，顺丰的件。放门口还是驿站？", "continue", "快递外卖", 0.95, "");
    mark();
    hear("顺丰的件，放门口还是驿站");
    said();
    hear("放门口还是驿站");
    CHECK(!ask_of("reply") && count("line") == 0, "自己说的话又收了回来");
    T += 2500;
    hear("那我放门口还是驿站");
    CHECK(IS(msg(ask_of("reply"), -1), "那我放门口还是驿站"), "对方在问，不能当没听见");
}

/* 承诺边界：机主没松口的，AI 不替他答应；他自己说过的可以照说 */
static void promise(void)
{
    talk("\"mode\":\"typed\"");
    hear("方案今天能给我吗");
    ev("\"ev\":\"cmd\",\"cmd\":\"mode\",\"arg\":\"auto\"");
    model("可以，五点前给您。", "continue", "工作", 0.9, "");
    CHECK(IS(say_text(), "这事我转告他。"), "%s", say_text());
    said();
    ev("\"ev\":\"cmd\",\"cmd\":\"say\",\"arg\":\"五点前给他\"");
    said();
    ev("\"ev\":\"cmd\",\"cmd\":\"mode\",\"arg\":\"auto\"");
    mark();
    hear("几点来着");
    model("五点前给您。", "continue", "工作", 0.9, "\"purpose\":\"要他五点前给方案\"");
    CHECK(IS(say_text(), "五点前给您。"), "%s", say_text());
}

/* 打字代说 */
static void typed(void)
{
    talk("\"mode\":\"typed\",\"number\":\"13800004321\"");
    hear("晚上去打球不");
    CHECK(!ask_of("reply") && ask_of("suggest"), "先给候选，不自己答");
    const cJSON *o = last("options");
    CHECK(num(o, "deadline_ms") == 15000 && cJSON_GetArraySize(cJSON_GetObjectItem(o, "options")) == 0 && num(o, "turn") == 1, "候选还没来，先开始倒数");
    answer_ask("suggest", "{\"suggest\":[\"行，几点？\",\"今晚不行\"],\"hold\":\"稍等，我问一下他\"}");
    o = last("options");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(o, "options")) == 2 && num(o, "deadline_ms") == 14200 && num(o, "turn") == 1, "候选到了");
    mark();
    ev("\"ev\":\"typing\"");
    CHECK(count("options") == 0 && num(o, "deadline_ms") > 10000, "剩得多就不用续");
    after(5200);
    CHECK(count("say") == 1 && IS(kind(), "hold") && IS(say_text(), "稍等，我问一下他"), "6 秒没动静说一句稍等：%s", say_text());
    said();
    ev("\"ev\":\"typing\"");
    CHECK(num(last("options"), "deadline_ms") == 10000, "在打字就续到 10 秒：%g", num(last("options"), "deadline_ms"));

    /* 缺陷 5：「稍等」念完、倒数照走；本人回了就不再等 */
    mark();
    TYPE("行，七点老地方见");
    CHECK(yes(last("cmd_done"), "ok") && num(last("cmd_done"), "seq") > 0, "收下了");
    CHECK(IS(say_text(), "行，七点老地方见") && IS(str(last("say"), "who"), "owner") && IS(str(last("line"), "st"), "speaking"), "一字不改：%s", say_text());
    CHECK(num(last("options"), "deadline_ms") == 0, "不等了");
    said();
    CHECK(IS(str(last("line"), "st"), "spoken"), "%s", str(last("line"), "st"));
    mark();
    hear("得嘞");
    CHECK(num(last("options"), "turn") == 2, "下一轮");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(ask_of("suggest"), "messages")) == 2, "给候选不带历史");
    after(6000);
    said();
    after(9000);
    CHECK(ask_of("reply") && num(last("options"), "deadline_ms") == 0, "等够了 AI 自己答一次");
    CHECK(HAS(msg(ask_of("reply"), 1), "【机主打字】行，七点老地方见"), "历史里有本人打的：%s", msg(ask_of("reply"), 1));
    /* 本人在场，AI 不许自己挂 */
    model("好的，再见。", "end", "亲友", 0.9, "");
    CHECK(!HAS(say_text(), "再见") && count("phone") == 0 && IS(str(last("tip"), "code"), "can_end"), "替本人挂了电话");
    after(60000);
    CHECK(count("phone") == 0, "本人在场，冷场不催也不挂");
    after(61000);
    CHECK(IS(str(last("tip"), "code"), "silent") && IS(str(last("phone"), "op"), "hangup"), "两分钟都没动静才挂");
}

/* 缺陷 4：应答丢了、重发一遍，不能念两遍。排队上限、字数上限 */
static void queue(void)
{
    char t[1400], z[700] = "";
    talk("\"number\":\"13800004321\"");
    CMD("say", ",\"arg\":\"稍等一下\",\"cid\":\"m1\"");
    int seq = (int)num(last("cmd_done"), "seq");
    CHECK(IS(str(last("cmd_done"), "cid"), "m1") && count("say") == 1, "第一遍");
    CMD("say", ",\"arg\":\"稍等一下\",\"cid\":\"m1\"");
    CHECK(count("say") == 1 && count("cmd_done") == 2 && num(last("cmd_done"), "seq") == seq && yes(last("cmd_done"), "ok"), "重发的不念第二遍");
    said();
    CMD("say", ",\"arg\":\"稍等一下\",\"cid\":\"m1\"");
    CHECK(count("say") == 1, "念完了再重发也一样");
    after(61000);
    CMD("say", ",\"arg\":\"稍等一下\",\"cid\":\"m1\"");
    CHECK(count("say") == 2, "过了一分钟算新的");
    CHECK(IS(str(st(), "mode"), "typed"), "本人一开口就换成我来打字");
    /* 正在念一句，再排四句 */
    for (int i = 0; i < 4; i++) {
        mark();
        TYPE("再等等");
        CHECK(yes(last("cmd_done"), "ok") && IS(str(last("line"), "st"), "queued"), "第 %d 句", i);
    }
    TYPE("第五句");
    CHECK(IS(str(last("cmd_done"), "err"), "queue_full"), "%s", str(last("cmd_done"), "err"));
    for (int i = 0; i < 200; i++) {
        strcat(z, "字");
    }
    talk("");
    snprintf(t, sizeof(t), "\"ev\":\"cmd\",\"cmd\":\"say\",\"arg\":\"%s\"", z);
    ev("%s", t);
    CHECK(yes(last("cmd_done"), "ok") && IS(say_text(), z), "200 个字照念");
    snprintf(t, sizeof(t), "\"ev\":\"cmd\",\"cmd\":\"say\",\"arg\":\"%s字\"", z);
    ev("%s", t);
    CHECK(IS(str(last("cmd_done"), "err"), "too_long"), "201 个字：%s", str(last("cmd_done"), "err"));
    TYPE("  ");
    CHECK(IS(str(last("cmd_done"), "err"), "bad_arg"), "空的");
    /* 挂断时还没念的要有个交代，也不进纪要 */
    TYPE("这句来不及念");
    mark();
    CMD("hangup", "");
    CHECK(count("stop_say") == 1 && IS(str(last("line"), "st"), "cancelled") && count("line") == 2, "两句都标成没念");
    ev("\"ev\":\"op\",\"op\":\"hangup\",\"ok\":true");
    ev("\"ev\":\"ended\",\"reason\":\"local\"");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(last("summary"), "transcript")) == 1 && IS(str(last("summary"), "outcome"), "本人挂断"), "没念的不进记录");
}

/* 改写：过不了校验就念原文 */
static void rewrite(void)
{
    const struct {
        const char *typed, *reply, *want;
    } v[] = {
        {"不要敲门", "{\"say\":\"不要敲门哈，谢谢。\"}", "不要敲门哈，谢谢。"},
        {"不要敲门", "{\"say\":\"麻烦您敲门哈。\"}", "不要敲门"},
        {"不要送公司，送家里", "{\"say\":\"不要送家里，送公司。\"}", "不要送公司，送家里"},
        {"七点见", "{\"say\":\"好的，八点见。\"}", "七点见"},
        {"七点见", "{\"say\":\"七点", "七点见"},
        {"七点见", "", "七点见"},
    };
    for (int i = 0; i < 6; i++) {
        talk("\"settings\":{\"polish\":true}");
        cJSON *a = cJSON_CreateString(v[i].typed);
        char *q = cJSON_PrintUnformatted(a);
        ev("\"ev\":\"cmd\",\"cmd\":\"say\",\"arg\":%s", q);
        free(q);
        cJSON_Delete(a);
        CHECK(count("say") == 0 && IS(str(last("line"), "st"), "rewriting") && num(ask_of("rewrite"), "max_tokens") == 120, "先去改写");
        answer_ask("rewrite", v[i].reply);
        CHECK(IS(say_text(), v[i].want) && IS(str(last("line"), "text"), v[i].want), "「%s」念成了「%s」", v[i].typed, say_text());
    }
    talk("\"settings\":{\"polish\":true}");
    TYPE("放门口");
    after(6000);
    CHECK(IS(say_text(), "放门口") && count("cancel_ask") == 1, "6 秒没改好就念原文");
    talk("\"settings\":{\"polish\":true}");
    CMD("say", ",\"arg\":\"放门口\",\"raw\":true");
    CHECK(IS(say_text(), "放门口") && count("ask") == 0, "点名原话转述");
}

/* 对方正说着，本人插话；AI 正道别，本人插话 */
static void interject(void)
{
    talk("");
    ev("\"ev\":\"talking\",\"on\":true");
    TYPE("我马上下来");
    CHECK(count("say") == 0, "对方在说，先等等");
    after(1500);
    CHECK(count("say") == 1, "最多等 1.5 秒");
    said();
    ev("\"ev\":\"talking\",\"on\":false");

    talk("");
    hear("那没事了");
    model("好的，再见。", "end", "其他", 0.9, "");
    TYPE("等一下，还有件事");
    CHECK(count("say") == 1, "道别还没念完");
    said();
    CHECK(count("say") == 2 && IS(say_text(), "等一下，还有件事"), "接着念本人的");
    said();
    CHECK(count("phone") == 0, "本人接手了就不挂");
    mark();
    CMD("mode", ",\"arg\":\"auto\"");
    hear("什么事");
    CHECK(ask_of("reply") != NULL, "换回自动就自己答");

    /* 判了诈骗的照样挂 */
    talk("\"number\":\"17000000001\"");
    hear("把你刚收到的验证码念给我");
    CHECK(IS(kind(), "bye") && count("ask") == 0 && HAS(str(st(), "risk"), "索要验证码"), "不用问模型：%s %s", say_text(), str(st(), "risk"));
    TYPE("别打来了");
    said();
    CHECK(IS(say_text(), "别打来了"), "先念本人的");
    said();
    CHECK(IS(str(last("phone"), "op"), "hangup"), "念完还是挂");
    CMD("say", ",\"arg\":\"喂\"");
    CHECK(IS(str(last("cmd_done"), "err"), "call_ending"), "挂了就不收了");
}

/* 缺陷 7：念完的消息丢了 */
static void lost_said(void)
{
    talk("");
    hear("你好");
    model("您好，您是哪位？", "continue", "未知", 0.2, "");
    hear("我姓王");
    CHECK(count("ask") == 1, "还在念");
    after(8000 + 300 * 12);
    CHECK(count("ask") == 2 && count("stop_say") == 1, "按字数等够了就当念完，不能卡着；万一还在念就叫停");
    /* 没念成：再念一次；还不行就挂，别让对方对着空气说话 */
    model("王先生您好，什么事？", "continue", "其他", 0.5, "");
    int id = (int)num(last("say"), "id");
    ev("\"ev\":\"said\",\"id\":%d,\"ok\":false", id);
    CHECK(count("say") == 3 && IS(say_text(), "王先生您好，什么事？") && num(last("say"), "id") != id, "再念一次");
    ev("\"ev\":\"said\",\"id\":%d", id);
    hear("在吗");
    CHECK(count("ask") == 2, "迟到的不算");
    ev("\"ev\":\"said\",\"id\":%d,\"ok\":false", (int)num(last("say"), "id"));
    CHECK(IS(str(last("phone"), "op"), "hangup") && IS(str(last("tip"), "code"), "tts_failed"), "合成坏了");
    /* 本人打的没念成：标出来，通话继续 */
    talk("");
    TYPE("放门口");
    ev("\"ev\":\"said\",\"id\":%d,\"ok\":false", (int)num(last("say"), "id"));
    CHECK(IS(str(last("line"), "st"), "failed") && count("phone") == 0, "标成没念出去");
}

static void listen_mode(void)
{
    talk("");
    hear("你好，请问是林先生吗");
    CMD("listen", "");
    CHECK(count("cancel_ask") == 1 && IS(str(st(), "mode"), "listen") && yes(last("cmd_done"), "ok"), "旁听：不答了");
    hear("喂？");
    after(50000);
    CHECK(count("say") == 0 && count("ask") == 1, "只记不说");
    TYPE("我在，您说");
    CHECK(IS(say_text(), "我在，您说"), "打字还是能替说");
    said();
    CMD("mode", ",\"arg\":\"auto\"");
    CHECK(count("ask") == 1, "都答过了，没有新的要答");
    hear("那我直说了");
    CHECK(count("ask") == 2, "换回自动");
    CMD("mode", ",\"arg\":\"loud\"");
    CHECK(IS(str(last("cmd_done"), "err"), "bad_arg"), "没有这种方式");
    talk("\"backend\":\"relay\"");
    CMD("listen", "");
    CHECK(IS(str(last("cmd_done"), "err"), "bad_arg"), "云端代接没有旁听");
    /* 切到旁听时还有没答的，切回来要答 */
    talk("");
    hear("他在吗");
    CMD("mode", ",\"arg\":\"listen\"");
    CMD("mode", ",\"arg\":\"auto\"");
    CHECK(count("ask") == 2, "没答的那句补上");
}

/* 请本人来接 */
static void transfer(void)
{
    const char *const vip = "\"number\":\"13900000001\"";
    talk(vip);
    hear("你爸摔了，你赶紧让他接电话");
    model("您别急，我马上请他接。", "transfer", "亲友", 0.9, "\"purpose\":\"他爸摔了\",\"urgency\":\"急\"");
    CHECK(count("alert") == 0, "先把话说完");
    said();
    CHECK(num(last("alert"), "deadline_ms") == 15000 && HAS(str(last("alert"), "reason"), "摔了"), "叫本人：%s", str(last("alert"), "reason"));
    CMD("takeover", "");
    CHECK(IS(str(last("phone"), "op"), "takeover") && num(last("alert"), "deadline_ms") == 0, "来接");
    ev("\"ev\":\"op\",\"op\":\"takeover\",\"ok\":true");
    ev("\"ev\":\"active\",\"by\":\"owner\"");
    CHECK(IS(str(st(), "phase"), "owner") && yes(last("cmd_done"), "ok"), "接过去了");
    T += 30000;
    ev("\"ev\":\"ended\",\"reason\":\"remote\"");
    CHECK(IS(str(last("summary"), "outcome"), "转给本人") && num(st(), "dur_ms") > 30000, "%s", str(last("summary"), "outcome"));

    /* 没人来：15 秒 */
    for (int how = 0; how < 3; how++) {
        talk(vip);
        hear("你爸摔了，你赶紧让他接电话");
        model("您别急，我马上请他接。", "transfer", "亲友", 0.9, "\"purpose\":\"他爸摔了\",\"urgency\":\"急\"");
        said();
        if (how == 0) {
            after(15000);
        } else if (how == 1) {
            CMD("dismiss", "");
        } else {
            CMD("takeover", "");
            ev("\"ev\":\"op\",\"op\":\"takeover\",\"ok\":false,\"err\":\"busy\"");
            CHECK(IS(str(last("cmd_done"), "err"), "busy"), "没接过来");
        }
        CHECK(HAS(say_text(), "他这会儿走不开") && IS(kind(), "bye"), "第 %d 种：%s", how, say_text());
        said();
        ev("\"ev\":\"ended\",\"reason\":\"local\"");
        const cJSON *t = cJSON_GetArrayItem(cJSON_GetObjectItem(last("summary"), "todos"), 0);
        CHECK(IS(str(t, "kind"), "urgent_callback") && yes(t, "auto") && IS(str(t, "number"), "13900000001"), "第 %d 种要记急事", how);
    }
    /* 勿扰、没有这个能力：不叫，直接说明 */
    const char *const no[] = {"\"number\":\"13900000001\",\"owner\":\"dnd\"", "\"number\":\"13900000001\",\"can\":0"};
    for (int i = 0; i < 2; i++) {
        talk(no[i]);
        hear("让他接电话，急事");
        model("我去叫他。", "transfer", "亲友", 0.9, "");
        said();
        CHECK(count("alert") == 0 && HAS(say_text(), "他这会儿走不开"), "第 %d 种", i);
    }
    /* 本人自己要接 */
    talk("\"settings\":{\"owner_call\":\"林工\"}");
    hear("你好");
    CMD("takeover", "");
    CHECK(count("cancel_ask") == 1 && IS(say_text(), "您稍等，林工马上来接。") && count("cmd_done") == 0, "%s", say_text());
    said();
    CHECK(IS(str(last("phone"), "op"), "takeover"), "去接");
    after(25000);
    CHECK(IS(str(last("cmd_done"), "err"), "timeout") && HAS(say_text(), "走不开"), "25 秒没接上");
    /* 手机说转了，本人那头一直没接起来：命令已经回过成功，不再回第二次 */
    talk("");
    CMD("takeover", "");
    said();
    ev("\"ev\":\"op\",\"op\":\"takeover\",\"ok\":true");
    after(25000);
    CHECK(count("cmd_done") == 1 && HAS(say_text(), "走不开"), "%d", count("cmd_done"));
    /* 「您稍等」还没念完对方就挂了 */
    talk("");
    CMD("takeover", "");
    ev("\"ev\":\"ended\",\"reason\":\"remote\"");
    CHECK(count("cmd_done") == 1 && IS(str(last("cmd_done"), "err"), "call_ended"), "按了总要有个结果");
}

/* 打字那句还在改写，AI 又开了口：两句不许叠在一起，也不许当着本人的面道别（随机测试撞出来的） */
static void collide(void)
{
    const char *const polish = "\"settings\":{\"polish\":true}";
    for (int how = 0; how < 3; how++) {
        talk(polish);
        TYPE("两分钟就到");
        CMD("takeover", "");
        CHECK(count("say") == 1 && HAS(say_text(), "马上来接"), "%s", say_text());
        if (how == 0) {
            answer_ask("rewrite", "{\"say\":\"两分钟就到哈。\"}");
        } else if (how == 1) {
            ev("\"ev\":\"model_fail\",\"id\":%d", (int)num(ask_of("rewrite"), "id"));
        } else {
            after(6000);
        }
        CHECK(count("say") == 1, "第 %d 种：「您稍等」还没念完", how);
        said();
        CHECK(count("say") == 2 && IS(say_text(), how ? "两分钟就到" : "两分钟就到哈。") && count("phone") == 0, "第 %d 种：念完轮到打的字：%s", how, say_text());
        said();
        CHECK(IS(str(last("phone"), "op"), "takeover"), "第 %d 种：说完再去接", how);
    }

    /* 没接过来：本人打着字呢，不替他道别、不替他挂 */
    talk(polish);
    hear("你到哪了");
    CMD("takeover", "");
    said();
    TYPE("堵路上了");
    after(3000);
    ev("\"ev\":\"op\",\"op\":\"takeover\",\"ok\":false,\"err\":\"busy\"");
    CHECK(count("say") == 1, "打的字还在改，先不吭声：%s", say_text());
    answer_ask("rewrite", "{\"say\":\"堵路上了哈。\"}");
    CHECK(count("say") == 2 && IS(say_text(), "堵路上了哈。"), "%s", say_text());
    said();
    mark();
    CMD("takeover", "");
    said();
    hear("那你快点");
    after(25000);
    CHECK(IS(str(last("cmd_done"), "err"), "timeout") && HAS(say_text(), "接不过来") && !HAS(say_text(), "再见"), "圆一句，不挂：%s", say_text());
    said();
    CHECK(count("phone") == 1 && num(last("options"), "deadline_ms") == 15000, "接着等本人打字");

    /* 连着答不上来也一样 */
    talk("\"mode\":\"typed\"");
    TYPE("喂");
    said();
    for (int i = 0; i < 3; i++) {
        mark();
        hear("几点开始");
        after(6000);
        said();
        after(9000);
        answer_ask("reply", "我不知道");
        if (i < 2) {
            said();
        }
    }
    CHECK(count("say") == 1 && IS(str(last("tip"), "code"), "model_failed") && count("phone") == 0, "交给本人：%s", say_text());

    /* 合成坏了要挂：还在问的不问了，回来晚了也不再开口 */
    talk("");
    hear("你好");
    after(9500);
    int id = (int)num(last("say"), "id");
    CHECK(IS(say_text(), "您稍等。") && count("ask") == 2, "%s", say_text());
    ev("\"ev\":\"said\",\"id\":%d,\"ok\":false", id);
    ev("\"ev\":\"said\",\"id\":%d,\"ok\":false", (int)num(last("say"), "id"));
    CHECK(IS(str(last("phone"), "op"), "hangup") && count("cancel_ask") == 2, "%d", count("cancel_ask"));
    mark();
    model("您好，您是哪位？", "continue", "未知", 0.2, "");
    after(20000);
    CHECK(count("say") == 0, "都挂了还在说：%s", say_text());

    /* 对方一直没动静，本人刚打了一句：还没改好就到两分钟，不能当没人 */
    talk(polish);
    TYPE("在吗");
    after(6000);
    said();
    after(118000);
    TYPE("喂喂");
    after(4000);
    CHECK(count("phone") == 0, "本人在打字");
}

static void link(void)
{
    /* 正在问模型时断了 8 秒：回来重新问，别的计时不算这段 */
    talk("");
    hear("你好，我找他有点事");
    ev("\"ev\":\"link\",\"up\":false");
    after(8000);
    CHECK(count("say") == 0 && count("ask") == 1, "断着网不折腾");
    ev("\"ev\":\"link\",\"up\":true");
    CHECK(count("ask") == 2 && count("cancel_ask") == 1, "重新问");
    model("什么事您说。", "continue", "其他", 0.4, "");
    CHECK(IS(say_text(), "什么事您说。"), "%s", say_text());
    said();
    after(11000);
    ev("\"ev\":\"link\",\"up\":false");
    after(20000);
    ev("\"ev\":\"link\",\"up\":true");
    CHECK(IS(say_text(), "不好意思，刚才断了一下，您接着说。"), "%s", say_text());
    /* 正在念的时候断：当念完了 */
    ev("\"ev\":\"link\",\"up\":false");
    after(1000);
    ev("\"ev\":\"link\",\"up\":true");
    hear("我是小李");
    CHECK(count("ask") == 3, "接着聊");
    /* 断太久 */
    ev("\"ev\":\"link\",\"up\":false");
    mark();
    after(30000);
    CHECK(IS(str(st(), "phase"), "ended") && IS(str(st(), "reason"), "lost") && IS(str(last("summary"), "outcome"), "通话断了"), "30 秒放弃 %s",
          str(st(), "reason"));
}

/* 缺陷 3：地址要本人许了、类型确认了、对方报得出平台名或单号才给 */
static void address_gate(void)
{
    book("scene_put", "\"scene\":{\"name\":\"外卖放门口\",\"intent\":\"delivery\",\"keywords\":[\"外卖\"],"
                      "\"instruction\":\"放门口，不用敲门。地址是进门右转上4楼402。\",\"preference\":\"放门口，不用敲门\","
                      "\"address\":\"进门右转上4楼402\"}");
    talk("\"number\":\"13800004321\"");
    hear("你好，美团外卖，单号尾号6688，送到几楼");
    model("您放门口就行，您是哪一单？", "continue", "快递外卖", 0.95, "");
    said();
    hear("就是刚才那单，到底几楼");
    CHECK(!HAS(sys("reply"), "402") && HAS(sys("reply"), "不用敲门"), "默认谁都不告诉");
    model("上4楼402，放门口就行。", "continue", "快递外卖", 0.95, "");
    CHECK(!HAS(say_text(), "402"), "漏了地址：%s", say_text());
    book("settings_set", "\"settings\":{\"tell_address\":true}");
    talk("\"number\":\"13800004321\"");
    hear("你好，外卖到了，放哪里");
    CHECK(!HAS(sys("reply"), "402") && !HAS(sys("reply"), "4楼") && HAS(sys("reply"), "不用敲门"), "还不知道是谁，先只给偏好");
    model("放门口就行，您是哪个平台的？", "continue", "快递外卖", 0.9, "");
    ev("\"ev\":\"talking\",\"on\":true");
    said();
    ev("\"ev\":\"talking\",\"on\":false");
    mark();
    hear("就是送外卖的，几楼啊");
    CHECK(!HAS(sys("reply"), "402"), "光说自己是送外卖的不够");
    hear("美团的，单号尾号6688");
    CHECK(HAS(sys("reply"), "402"), "说得清了才给地址");
    model("进门右转上4楼402，放门口就行，辛苦了，再见。", "end", "快递外卖", 0.95, "");
    CHECK(HAS(say_text(), "402") && IS(kind(), "bye"), "给过的可以说：%s", say_text());
    /* 还没给的，模型自己编也不许说 */
    talk("\"number\":\"13800004321\"");
    hear("你好，有东西放哪");
    model("上4楼402门口就行。", "continue", "快递外卖", 0.7, "");
    CHECK(!HAS(say_text(), "402"), "漏了地址：%s", say_text());
}

/* 名单外的人问不到本人在哪、在干嘛；熟人知道在忙，重要的人知道原因 */
static void owner_note(void)
{
    const char *const base = ",\"owner\":\"busy\",\"owner_note\":\"在谈合同\",\"free_at\":1793001800";
    const struct {
        const char *num;
        bool busy, why;
    } v[] = {{"13800004321", false, false}, {"13500000004", true, false}, {"13900000001", true, true}};
    book("person_put", "\"person\":{\"number\":\"13500000004\",\"name\":\"张三\",\"tier\":\"known\",\"note\":\"爱开玩笑\"}");
    for (int i = 0; i < 3; i++) {
        char t[256];
        snprintf(t, sizeof(t), "\"number\":\"%s\"%s", v[i].num, base);
        talk(t);
        hear("他在吗");
        CHECK(HAS(sys("reply"), "谈合同") == v[i].why, "第 %d 档说没说原因", i);
        CHECK(HAS(sys("reply"), "后有空") == v[i].busy, "第 %d 档说没说几点有空", i);
        model("他在谈合同，请稍后再打。", "continue", "其他", 0.4, "");
        CHECK(HAS(say_text(), "谈合同") == v[i].why, "第 %d 档：%s", i, say_text());
    }
    talk("\"number\":\"13500000004\"");
    hear("在吗");
    CHECK(HAS(sys("reply"), "名单里写的是「张三，爱开玩笑」") && HAS(sys("reply"), "不要盘问"), "名单的备注只给 AI 认人");
}

int main(void)
{
    fresh();
    greeting();
    turn();
    combine();
    model_trouble();
    unclear();
    echo();
    promise();
    typed();
    queue();
    rewrite();
    interject();
    lost_said();
    listen_mode();
    transfer();
    collide();
    link();
    stop();
    fresh();
    book("person_put", "\"person\":{\"number\":\"13900000001\",\"name\":\"妈妈\",\"tier\":\"vip\"}");
    address_gate();
    owner_note();
    stop();
    call_book_free(B);
    return DONE("call_talk");
}
