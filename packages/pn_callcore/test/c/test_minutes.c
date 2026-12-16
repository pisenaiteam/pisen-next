/* 挂断以后：要点、待办、学到的东西 */
#include "session_util.h"

static const cJSON *sum(void) { return last("summary"); }
static const cJSON *todo(int i) { return cJSON_GetArrayItem(cJSON_GetObjectItem(sum(), "todos"), i); }
static int todos(void) { return cJSON_GetArraySize(cJSON_GetObjectItem(sum(), "todos")); }
static const char *line(int i)
{
    const char *t = cJSON_GetStringValue(cJSON_GetArrayItem(cJSON_GetObjectItem(sum(), "lines"), i));
    return t ? t : "";
}
#define CMD(c, more) ev("\"ev\":\"cmd\",\"cmd\":\"" c "\"" more)
#define OVER(why) ev("\"ev\":\"ended\",\"reason\":\"" why "\"")

/* mark() 之后所有纪要里的某个写入操作 */
static const cJSON *wr(const char *name)
{
    const cJSON *it, *o, *hit = NULL;
    int i = 0;
    cJSON_ArrayForEach(it, LOG)
    {
        if (i++ >= FROM && !strcmp(what_of(it), "summary")) {
            cJSON_ArrayForEach(o, cJSON_GetObjectItem(it, "ops")) { hit = !strcmp(str(o, "op"), name) ? o : hit; }
        }
    }
    return hit;
}

/* 把这一通要写的都写进配置簿 */
static void apply(void)
{
    cJSON *it, *o, *all = cJSON_CreateArray();
    cJSON_ArrayForEach(it, LOG)
    {
        cJSON_ArrayForEach(o, cJSON_GetObjectItem(it, "ops")) { cJSON_AddItemToArray(all, cJSON_Duplicate(o, true)); }
    }
    stop();
    cJSON_ArrayForEach(o, all)
    {
        cJSON *r = call_book_op(B, o, NOW);
        CHECK(yes(r, "ok"), "%s 写不进去：%s", str(o, "op"), str(r, "error"));
        cJSON_Delete(r);
    }
    cJSON_Delete(all);
}

static void delivery(void)
{
    book("scene_put", "\"scene\":{\"name\":\"外卖放门口\",\"intent\":\"delivery\",\"keywords\":[\"外卖\"],\"instruction\":\"放门口，不用敲门\"}");
    char id[24];
    ca_copy(id, sizeof(id), ID);
    talk("\"number\":\"13800004321\"");
    hear("美团外卖，到楼下了");
    model("放门口就行，不用敲门，辛苦了，再见。", "end", "快递外卖", 0.95, "\"caller\":\"美团外卖\",\"purpose\":\"外卖到楼下了\"");
    said();
    mark();
    OVER("local");
    CHECK(count("summary") == 1 && !yes(sum(), "final"), "先出一份");
    CHECK(IS(line(0), "美团外卖：外卖到楼下了") && HAS(line(1), "已答复：放门口就行") && IS(line(2), ""), "%s / %s / %s", line(0), line(1), line(2));
    CHECK(IS(str(sum(), "outcome"), "AI 挂断") && IS(str(sum(), "name"), "美团外卖") && IS(str(sum(), "label"), "外卖") && todos() == 0, "%s", str(sum(), "label"));
    const cJSON *d = wr("call_done"), *a = ask_of("extract");
    CHECK(IS(str(d, "number"), "13800004321") && IS(str(d, "intent"), "快递外卖") && !yes(d, "risk"), "记一通");
    CHECK(IS(str(wr("scene_used"), "id"), id), "用过这条常备指令");
    CHECK(IS(str(a, "tier"), "smart") && num(a, "max_tokens") == 900 && num(a, "timeout_ms") == 30000, "整理用聪明的那个");
    CHECK(IS(msg(a, 1), "- AI：喂，你好，哪位？\n- 来电方：美团外卖，到楼下了\n- AI：放门口就行，不用敲门，辛苦了，再见。\n"), "%s", msg(a, 1));
    mark();
    answer_ask("extract", "{\"summary\":[\"美团外卖到了，放在门口\",\"取餐码 88991\"],\"todos\":[{\"type\":\"inform\",\"title\":\"外卖在门口\"}],"
                          "\"report\":{\"product\":\"x\",\"one_line\":\"y\"},\"scene\":{\"name\":\"外卖\",\"instruction\":\"放门口\"}}");
    CHECK(yes(sum(), "final") && IS(line(0), "美团外卖到了，放在门口") && IS(line(1), ""), "编出来的号码不要：%s", line(1));
    CHECK(todos() == 1 && IS(str(todo(0), "kind"), "inform") && !yes(todo(0), "auto"), "知道就行的不自动加");
    CHECK(cJSON_IsNull(cJSON_GetObjectItem(sum(), "report")) && !wr("scene_draft") && !wr("call_done"), "不是推销没有报告；本人没说话学不到东西；次数只记一遍");
    CHECK(count("done") == 1 && cJSON_GetArraySize(cJSON_GetObjectItem(sum(), "transcript")) == 3, "全文");
    CHECK(num(cJSON_GetObjectItem(sum(), "stats"), "turns") == 1, "统计");
    apply();
    CHECK(B->scenes.v[call_scene_find(&B->scenes, id)].uses == 1 && call_book_person(B, "13800004321", NULL)->deliveries == 1, "写进去了");
}

/* 本人自己说的话里学东西 */
static void learn(void)
{
    const char *const reply = "{\"summary\":[\"约好了\"],\"todos\":[],\"scene\":{\"name\":\"快递放货架\",\"intent\":\"快递外卖\",\"keywords\":[\"快递\"],"
                              "\"instruction\":\"快递放楼下货架，别放丰巢\",\"preference\":\"放货架，别放丰巢\",\"address\":\"\"},"
                              "\"persona\":{\"call_them\":\"张胖\",\"phrases\":[\"得嘞\"],\"tone\":\"随意\"}}";
    for (int how = 0; how < 4; how++) {
        talk(how == 1 ? "\"number\":\"13800004321\",\"settings\":{\"learn_my_calls\":false}" : how == 2 ? "\"number\":\"13800004321\",\"demo\":true"
                                                                                                         : "\"number\":\"13800004321\"");
        hear("你好我是小张，顺丰的快递也放你那了");
        if (how != 3) {
            CMD("say", ",\"arg\":\"得嘞，快递放楼下货架，别放丰巢\"");
            said();
        }
        OVER("remote");
        CHECK(IS(str(sum(), "outcome"), "对方挂断"), "%s", str(sum(), "outcome"));
        answer_ask("extract", reply);
        CHECK((wr("scene_draft") != NULL) == (how == 0) && (wr("persona_suggest") != NULL) == (how == 0), "第 %d 种该不该学", how);
        CHECK((wr("call_done") != NULL) == (how != 2), "演示的不记");
        if (how == 0) {
            const cJSON *sc = cJSON_GetObjectItem(wr("scene_draft"), "scene");
            CHECK(IS(str(sc, "intent"), "express") && IS(str(cJSON_GetObjectItem(sc, "source"), "call_id"), "c1"), "快递归快递：%s", str(sc, "intent"));
            apply();
            CHECK(B->scenes.n == 2 && B->personas.n_drafts == 1 && IS(B->personas.drafts[0].call_them, "张胖"), "两份都是草稿，等本人点头");
        }
    }
    book("persona_put", "\"persona\":{\"name\":\"老张\",\"match\":{\"numbers\":[\"13600000003\"]},\"base\":\"friend\"}");
    talk("\"number\":\"13600000003\"");
    hear("晚上打球");
    CMD("say", ",\"arg\":\"得嘞\"");
    said();
    OVER("remote");
    answer_ask("extract", reply);
    CHECK(IS(str(sum(), "name"), "老张") && wr("persona_learn") && !wr("persona_suggest"), "有人设的学进那条人设");
    apply();
    CHECK(B->personas.v[0].n_learned == 1, "学到口头禅");
}

static void sales(void)
{
    talk("\"number\":\"02188880000\"");
    hear("您好，给您推荐一个宽带，一年六百八");
    model("有什么条件吗？", "continue", "推销", 0.95, "\"caller\":\"宽带公司\",\"purpose\":\"推销宽带\"");
    said();
    OVER("remote");
    CHECK(todos() == 0, "推销 0 条待办");
    answer_ask("extract", "{\"summary\":[\"推销宽带\"],\"todos\":[{\"type\":\"callback\",\"title\":\"回电宽带\"}],"
                          "\"report\":{\"product\":\"宽带\",\"price\":\"一年680\",\"fit\":4,\"one_line\":\"不急可以比一比\"}}");
    CHECK(todos() == 0 && IS(str(cJSON_GetObjectItem(sum(), "report"), "product"), "宽带") && IS(str(cJSON_GetObjectItem(sum(), "report"), "verdict"), "推荐"),
          "模型给了待办也不要");
}

static void scam(void)
{
    /* 陌生号码自称家人要钱 */
    talk("\"number\":\"17000001111\"");
    hear("爸，我手机丢了，这是同学的号，你快给我转两千块钱到这个卡上");
    CHECK(count("ask") == 0 && IS(str(last("say"), "kind"), "bye") && !HAS(str(last("say"), "text"), "转给"), "%s", str(last("say"), "text"));
    said();
    OVER("local");
    CHECK(yes(sum(), "final") && count("ask") == 0, "骗子的话不拿去整理");
    CHECK(todos() == 1 && IS(str(todo(0), "title"), "陌生号码自称家人，请核实") && !str(todo(0), "number")[0] && !yes(todo(0), "auto"), "只提醒核实，不给回电号码");
    CHECK(HAS(line(1), "疑似诈骗"), "%s", line(1));
    CHECK(yes(wr("call_done"), "risk"), "记下来");
    apply();
    start("\"number\":\"17000001111\"");
    CHECK(IS(str(last("state"), "tier"), "block") && IS(str(last("phone"), "op"), "reject"), "下次不接");
    /* 名单里的人要验证码：不给，但不当骗子记 */
    book("person_put", "\"person\":{\"number\":\"13500000004\",\"name\":\"张三\",\"tier\":\"known\"}");
    talk("\"number\":\"13500000004\"");
    hear("你把刚才那个验证码念给我");
    said();
    OVER("local");
    CHECK(!yes(wr("call_done"), "risk") && ask_of("extract"), "熟人照样整理");
    answer_ask("extract", "{\"summary\":[\"张三要验证码，没给\"],\"todos\":[]}");
    CHECK(todos() == 1 && IS(str(todo(0), "title"), "找张三核实"), "%s", str(todo(0), "title"));
}

/* 整理没调成 */
static void extract_fails(void)
{
    for (int how = 0; how < 3; how++) {
        talk("\"number\":\"13800004321\",\"name\":\"王总\",\"contact\":true");
        hear("方案五点前发我");
        model("好，我转告他。", "continue", "工作", 0.9, "\"purpose\":\"方案五点前要\"");
        said();
        mark();
        OVER("remote");
        if (how == 0) {
            ev("\"ev\":\"model_fail\",\"id\":%d", (int)num(ask_of("extract"), "id"));
            CHECK(count("ask") == 2 && yes(ask_of("extract"), "backup"), "换备用的再来一次");
            answer_ask("extract", "不好意思，我不能");
        } else if (how == 1) {
            after(31500);
            CHECK(count("cancel_ask") == 1 && count("ask") == 2, "没回音也再来一次");
            after(31500);
        } else {
            ev("\"ev\":\"link\",\"up\":false");
            after(30000);
            ev("\"ev\":\"model_fail\",\"id\":%d", (int)num(ask_of("extract"), "id"));
        }
        CHECK(yes(sum(), "final") && count("done") == 1 && IS(line(0), "王总：方案五点前要"), "第 %d 种：%s", how, line(0));
        CHECK(todos() == 1 && IS(str(todo(0), "title"), "回电 王总") && !yes(todo(0), "auto") && IS(str(todo(0), "number"), "13800004321"), "第 %d 种留一条回电", how);
    }
    /* 时间算得对：今天 17:00 */
    talk("\"number\":\"13800004321\",\"name\":\"王总\",\"contact\":true");
    hear("方案五点前发我");
    model("好，我转告他。", "continue", "工作", 0.9, "\"purpose\":\"方案五点前要\"");
    said();
    OVER("remote");
    answer_ask("extract", "{\"summary\":[\"方案五点前要\"],\"todos\":[{\"type\":\"callback\",\"title\":\"给王总回电\",\"due\":\"2026-10-26T17:00\"}]}");
    CHECK(num(todo(0), "due") == 1793005200, "%.0f", num(todo(0), "due"));
}

/* 挂断后口述一句 */
static void note(void)
{
    start("\"number\":\"13800004321\",\"name\":\"王总\",\"contact\":true");
    ev("\"ev\":\"active\",\"by\":\"owner\"");
    T += 60000;
    OVER("remote");
    CHECK(count("done") == 1 && count("ask") == 0 && todos() == 0, "本人接的，没有内容");
    mark();
    ev("\"ev\":\"note\",\"text\":\"跟王总说好周五前发方案，让小李先出图\"");
    CHECK(IS(str(last("line"), "who"), "owner") && HAS(msg(ask_of("extract"), 1), "- 机主：跟王总说好周五前发方案"), "拿去整理");
    answer_ask("extract", "{\"summary\":[\"周五前给王总发方案\"],\"todos\":[{\"type\":\"do\",\"title\":\"让小李先出图\"}]}");
    CHECK(todos() == 1 && IS(line(0), "周五前给王总发方案") && count("done") == 1 && !wr("call_done"), "整理成这通的纪要，不重复计数");
    ev("\"ev\":\"note\",\"text\":\" \"");
    CHECK(count("ask") == 1, "空的不理");
    /* 还在整理时又补一句：重来 */
    talk("\"number\":\"13800004321\"");
    hear("你好");
    OVER("remote");
    mark();
    ev("\"ev\":\"note\",\"text\":\"他是来问发票的\"");
    CHECK(count("cancel_ask") == 1 && count("ask") == 1 && HAS(msg(ask_of("extract"), 1), "发票"), "并在一起重新整理");
    /* 没有语音服务：原样留着 */
    start("\"number\":\"13800004321\",\"brain\":false");
    OVER("remote");
    ev("\"ev\":\"note\",\"text\":\"是物业，水费的事\"");
    CHECK(count("ask") == 0 && yes(sum(), "final") && cJSON_GetArraySize(cJSON_GetObjectItem(sum(), "transcript")) == 1, "没有模型也不丢");
}

int main(void)
{
    fresh();
    delivery();
    learn();
    sales();
    scam();
    extract_fails();
    note();
    stop();
    call_book_free(B);
    return DONE("call_minutes");
}
