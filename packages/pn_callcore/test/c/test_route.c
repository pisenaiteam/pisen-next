/* 来电分档：调研里的档位表逐行 */
#include "book_util.h"
#include "call_route.h"

static const char *const OWNERS[] = {"free", "busy", "dnd"};
static call_cfg_t CFG;

static void cfg(const char *json)
{
    cJSON *o = J(json);
    call_cfg_parse(o, &CFG);
    cJSON_Delete(o);
}

/* 期望：档位、空闲 / 忙 / 勿扰各响几秒（-1 = 不交给 AI）、人设 */
static void row(const char *what, const char *number, const char *name, bool contact, const char *tier, int f, int b, int d, const char *persona)
{
    const call_persona_t *p = call_persona_match(&B->personas, number, contact ? name : NULL);
    int want[] = {f, b, d};
    for (int i = 0; i < 3; i++) {
        call_route_t r = call_route(B, &CFG, number, name, contact, p, call_owner_parse(OWNERS[i]), NOW);
        int sec = r.wait_ms < 0 ? -1 : r.wait_ms / 1000;
        CHECK(!strcmp(call_tier_name(r.tier), tier) && sec == want[i] && !strcmp(r.persona, persona), "%s（%s）：%s %d 秒 %s", what, OWNERS[i],
              call_tier_name(r.tier), sec, r.persona);
        CHECK(r.transfer == (i != 2), "勿扰不请本人接：%s", what);
    }
}

static void person(const char *number, const char *tier)
{
    char b[100];
    snprintf(b, sizeof(b), "\"person\":{\"number\":\"%s\",\"tier\":\"%s\"}", number, tier);
    op("person_put", b);
}

int main(void)
{
    fresh();
    call_cfg_parse(NULL, &CFG);
    CHECK(CFG.when == CALL_WHEN_NEVER && CFG.answer_sec == 6 && CFG.vip_sec == 25 && CFG.disclose && !CFG.keep_audio && CFG.missed_todo && !CFG.relay_no[0],
          "默认值和背夹固件一样");
    cfg("{\"answer_when\":\"sometimes\",\"answer_sec\":0,\"vip_sec\":\"x\",\"relay_no\":\"+86 10 8888 6666\",\"rev\":3}");
    CHECK(CFG.when == CALL_WHEN_NEVER && CFG.answer_sec == 6 && CFG.vip_sec == 25 && !strcmp(CFG.relay_no, "1088886666"), "不对的用默认值：%s", CFG.relay_no);
    cfg("{\"answer_when\":\"always\"}");
    person("13800000001", "vip");
    person("13800000002", "known");
    person("13800000003", "service");
    person("13800000004", "block");
    op("call_done", "\"number\":\"13800000005\",\"intent\":\"delivery\"");
    op("call_done", "\"number\":\"13800000005\",\"intent\":\"delivery\"");
    op("call_done", "\"number\":\"13800000006\",\"risk\":true");
    op("call_done", "\"number\":\"13800000007\",\"intent\":\"delivery\"");
    NOW += 3600;
    /*   情形              号码           名字     电话本  档位       空闲 忙 勿扰 人设 */
    row("陌生", "13900000000", "", false, "stranger", 6, 6, 6, "neutral");
    row("隐藏号码", "", "", false, "stranger", 6, 6, 6, "neutral");
    row("自称的名字不算", "13900000000", "妈妈", false, "stranger", 6, 6, 6, "neutral");
    row("VIP", "13800000001", "", false, "vip", 25, 25, 25, "warm");
    row("熟人", "13800000002", "", false, "known", 12, 6, 6, "friend");
    row("电话本里的人", "13900000000", "张建强", true, "known", 12, 6, 6, "friend");
    row("电话本·工作", "13900000000", "王总", true, "known", 12, 6, 6, "work");
    row("电话本·家人", "13900000000", "妈妈", true, "vip", 25, 25, 25, "warm");
    row("电话本·快递", "13900000000", "快递小李", true, "service", 4, 4, 4, "brisk");
    row("服务", "13800000003", "", false, "service", 4, 4, 4, "brisk");
    row("送过两次的号码", "13800000005", "", false, "service", 4, 4, 4, "brisk");
    row("只送过一次", "13800000007", "", false, "stranger", 6, 6, 6, "neutral");
    op("person_put", "\"person\":{\"name\":\"房东\",\"tier\":\"vip\"}");
    row("只记了名字的 VIP", "", "房东", true, "vip", 25, 25, 25, "warm");
    row("名字是自称的，不算", "", "房东", false, "stranger", 6, 6, 6, "neutral");
    row("拉黑", "13800000004", "", false, "block", -1, -1, -1, "calm");
    row("判过诈骗", "13800000006", "", false, "block", -1, -1, -1, "calm");
    row("判过诈骗、但在电话本里", "13800000006", "张建强", true, "known", 12, 6, 6, "friend");
    CHECK(call_route(B, &CFG, "13800000003", NULL, false, NULL, CALL_OWNER_FREE, NOW).from_number && !call_route(B, &CFG, "13900000000", NULL, false, NULL, CALL_OWNER_FREE, NOW).from_number,
          "服务档从号码到的时刻算");

    /* 人设：按号码命中的算熟人，关系定档；单独定过响几秒的听它的 */
    op("persona_put", "\"persona\":{\"name\":\"老婆\",\"match\":{\"numbers\":[\"13700000001\"]},\"relation\":\"family\"}");
    op("persona_put", "\"persona\":{\"name\":\"骑手\",\"match\":{\"numbers\":[\"13700000002\"]},\"relation\":\"service\"}");
    op("persona_put", "\"persona\":{\"name\":\"老张\",\"match\":{\"numbers\":[\"13700000003\"]},\"answer\":{\"ring_sec\":3}}");
    op("persona_put", "\"persona\":{\"name\":\"推销的\",\"match\":{\"numbers\":[\"13700000004\"]},\"relation\":\"stranger\"}");
    row("人设·家人", "13700000001", "", false, "vip", 25, 25, 25, "warm");
    row("人设·服务", "13700000002", "", false, "service", 4, 4, 4, "brisk");
    row("人设·单独定 3 秒", "13700000003", "", false, "known", 3, 3, 3, "friend");
    row("人设·陌生", "13700000004", "", false, "stranger", 6, 6, 6, "neutral");

    /* 3 分钟内又打来：响铃升一档，信任不升 */
    op("call_done", "\"number\":\"13900000000\"");
    op("call_done", "\"number\":\"13800000002\"");
    op("call_done", "\"number\":\"13800000003\"");
    NOW += 60;
    row("陌生连着打", "13900000000", "", false, "stranger", 12, 12, 12, "neutral");
    row("熟人连着打", "13800000002", "", false, "known", 25, 25, 25, "friend");
    row("服务连着打", "13800000003", "", false, "service", 12, 12, 12, "brisk");
    CHECK(call_route(B, &CFG, "13900000000", NULL, false, NULL, CALL_OWNER_FREE, NOW).repeat == 2, "第 2 次");
    NOW += CALL_REPEAT_S;
    row("过了 3 分钟", "13900000000", "", false, "stranger", 6, 6, 6, "neutral");

    /* 设置 */
    cfg("{\"answer_when\":\"always\",\"answer_sec\":3}");
    row("陌生 3 秒", "13911111111", "", false, "stranger", 3, 3, 3, "neutral");
    row("服务跟着短", "13800000003", "", false, "service", 3, 3, 3, "brisk");
    row("熟人 6 秒", "13800000002", "", false, "known", 6, 3, 3, "friend");
    cfg("{\"answer_when\":\"always\",\"answer_sec\":20}");
    row("熟人不会比 VIP 还久", "13800000002", "", false, "known", 25, 20, 20, "friend");
    cfg("{\"answer_when\":\"always\",\"vip_sec\":0}");
    row("VIP 永远不交给 AI", "13800000001", "", false, "vip", -1, -1, -1, "warm");
    cfg("{\"answer_when\":\"busy\"}");
    row("只在忙的时候", "13911111111", "", false, "stranger", -1, 6, 6, "neutral");
    cfg("{\"answer_when\":\"never\"}");
    row("从不", "13911111111", "", false, "stranger", -1, -1, -1, "neutral");
    CHECK(!call_name_relation("张建强") && !call_name_relation("") && !call_name_relation(NULL), "看不出关系");
    call_book_free(B);
    return DONE("call_route");
}
