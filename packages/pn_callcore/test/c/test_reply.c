/* 模型一轮回复的解析，和它记进历史的样子 */
#include "ca_json.h"
#include "ca_reply.h"
#include "check.h"

static ca_model_t M;
#define PARSE(t) ca_reply_parse(t, &M)

int main(void)
{
    CHECK(PARSE("{\"say\":\"好的，放门口。\",\"action\":\"end\",\"intent\":\"快递外卖\",\"confidence\":0.9,\"caller_mood\":\"着急\",\"next\":\"none\","
                "\"notes\":{\"caller\":\"美团\",\"purpose\":\"送外卖\",\"urgency\":\"急\",\"category\":\"快递外卖\",\"sales\":{\"product\":\"卡\",\"price\":99}},"
                "\"risk\":true}") == CA_REPLY_OK,
          "正常的");
    CHECK(!strcmp(M.say, "好的，放门口。") && M.act == CA_ACT_END && M.confidence > 0.89f && M.risk && !strcmp(M.caller, "美团") &&
              !strcmp(M.purpose, "送外卖") && !strcmp(M.urgency, "急") && !strcmp(M.sales[0], "卡") && !strcmp(M.sales[1], "99"),
          "各个字段");
    ca_reply_t r = ca_reply_view(&M);
    CHECK(r.say == M.say && r.act == CA_ACT_END && r.sales[0] == M.sales[0] && r.risk, "给规则用的那份");
    CHECK(PARSE("好的：{\"say\":\"行\",\"action\":\"transfer\",\"confidence\":\"0.8\"} 以上") == CA_REPLY_OK && M.act == CA_ACT_TRANSFER && M.confidence > 0.79f,
          "前后带字、把握写成了文字");
    CHECK(PARSE("{\"say\":\"行\",\"action\":\"sing\",\"confidence\":7}") == CA_REPLY_OK && M.act == CA_ACT_LISTEN && M.confidence == 1, "动作不认识就接着听");
    CHECK(PARSE("{\"say\":\"行\"}") == CA_REPLY_OK && M.confidence == -1 && !M.intent[0], "缺的字段");
    CHECK(PARSE("") == CA_REPLY_BLANK && PARSE(" \n\t ") == CA_REPLY_BLANK && PARSE(NULL) == CA_REPLY_BLANK, "空白");
    const char *const bad[] = {"好的，我明白了。", "{\"say\":\"放门口", "{\"say\":\"放门口\",\"notes\":{\"a\":1}", "{\"say\":\"\",\"action\":\"continue\"}",
                               "{\"action\":\"continue\"}", "[1,2]", "{\"say\":[\"a\"]}"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(PARSE(bad[i]) == CA_REPLY_BAD, "不该拿来念：%s", bad[i]);
    }
    CHECK(PARSE("{\"say\":\"\",\"action\":\"end\"}") == CA_REPLY_OK && M.act == CA_ACT_END, "没话说但要挂：规则那边会补一句道别");
    CHECK(PARSE("{\"say\":\"放门口\",\"notes\":{a:1}}") == CA_REPLY_OK && !strcmp(M.say, "放门口"), "别处写错了，话还能用");

    /* 历史：我方这一侧必须是 JSON，而且是真正念出去的那句 */
    char *h = ca_reply_history("{\"say\":\"旧的\",\"action\":\"continue\",\"intent\":\"工作\"}", "新的，再见。", CA_ACT_END);
    CHECK(!strcmp(h, "{\"say\":\"新的，再见。\",\"action\":\"end\",\"intent\":\"工作\"}"), "%s", h);
    free(h);
    h = ca_reply_history("坏的", "新的", CA_ACT_LISTEN);
    CHECK(!strcmp(h, "{\"say\":\"新的\",\"action\":\"continue\"}"), "%s", h);
    free(h);
    h = ca_reply_history(NULL, "x", CA_ACT_TRANSFER);
    CHECK(!strcmp(h, "{\"say\":\"x\",\"action\":\"transfer\"}"), "%s", h);
    free(h);
    h = ca_owner_history("好的，放门口就行，\"不用\"敲门。");
    CHECK(!strcmp(h, "{\"say\":\"好的，放门口就行，\\\"不用\\\"敲门。\",\"action\":\"continue\",\"by\":\"owner\"}"), "本人打的那句：%s", h);
    free(h);
    return DONE("ca_reply");
}
