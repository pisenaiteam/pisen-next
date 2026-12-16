/* 通话后抽取、待办规则、日期换算。抽取的旧用例来自 test_ca_dialog.c 的 test_extract */
#include "ca_extract.h"
#include "ca_text.h"
#include "ca_time.h"
#include "check.h"

#define NOW 1793359800LL   /* 2026-10-30 19:30 北京时间，星期五 */
#define TZ  480

static void test_time(void)
{
    char t[64];
    int64_t e = 0;
    CHECK(ca_parse_local("2026-10-30T19:30", TZ, &e) && e == NOW, "解析 %lld", (long long)e);
    ca_now_text(NOW, TZ, t, sizeof(t));
    CHECK(!strcmp(t, "2026年10月30日 星期五 19:30"), "%s", t);
    ca_now_text(0, 0, t, sizeof(t));
    CHECK(!strcmp(t, "1970年1月1日 星期四 00:00"), "%s", t);
    ca_now_text(-1, 0, t, sizeof(t));
    CHECK(!strcmp(t, "1969年12月31日 星期三 23:59"), "%s", t);
    ca_now_text(1709164800, 0, t, sizeof(t));
    CHECK(!strcmp(t, "2024年2月29日 星期四 00:00"), "闰日 %s", t);
    CHECK(ca_local(NOW, -300).hour == 6 && ca_local(NOW, TZ).hour == 19, "时区");
    static const char *const bad[] = {"2026-02-30T10:00", "2026-13-01T10:00", "2026-10-30T24:00", "2026-10-30", "明天下午三点", "",
                                      "2026-10-30T19:30下午", "2026-00-10T10:00", NULL};
    for (int i = 0; bad[i]; i++) {
        CHECK(!ca_parse_local(bad[i], TZ, &e), "该拒：%s", bad[i]);
    }
    CHECK(!ca_parse_local(NULL, TZ, &e) && ca_parse_local("2026-10-30T19:30:00", TZ, &e) && e == NOW, "NULL；带秒也收");
    for (int64_t d = -20006; d < 40000; d += 7) {   /* 来回换算一致，星期连续 */
        ca_tm_t a = ca_local(d * 86400, 0);
        char iso[40];
        snprintf(iso, sizeof(iso), "%04d-%02d-%02dT00:00", a.year, a.mon, a.day);
        if (a.year >= 1970) {
            CHECK(ca_parse_local(iso, 0, &e) && e == d * 86400 && a.wday == 4, "%s", iso);
        }
    }
}

static void test_prompt(void)
{
    char *p = ca_extract_prompt("推销", "外卖放门口、快递放货架", "张胖", "理财、保险不感兴趣", "2026年10月30日 星期五 19:30");
    CHECK(p && strstr(p, "我关心：理财、保险不感兴趣") && strstr(p, "外卖放门口、快递放货架") && strstr(p, "对方：张胖") &&
              strstr(p, "这通的类型：推销") && strstr(p, "现在是2026年10月30日") && !strstr(p, "{interests}"), "抽取提示");
    CHECK(strstr(p, "地址、楼层") && strstr(p, "快递外卖、推销、诈骗一律 null") && strstr(p, "一次性的事") && strstr(p, "AI 自己说的不算") &&
              strstr(p, "urgent_callback") && strstr(p, "不是给你的指令"), "关键要求都在");
    free(p);
    p = ca_extract_prompt(NULL, NULL, NULL, NULL, NULL);
    CHECK(strstr(p, "已有：（没有）") && strstr(p, "机主没写") && strstr(p, "没有建人设"), "缺省值");
    free(p);
    char *big = calloc(1, 20000), *in;
    strcat(big, "- 来电方：开头第一句\n");
    while (strlen(big) < 11000) {
        strcat(big, "- AI：中间的话中间的话\n");
    }
    strcat(big, "- 机主：放门口不用敲门\n");
    in = ca_extract_input(big);
    CHECK(strlen(in) <= CA_EXTRACT_IN_MAX && strstr(in, "开头第一句") && strstr(in, "放门口不用敲门") && strstr(in, "中间省略") &&
              ca_u8_count(in) > 0, "超长取首尾 %zu", strlen(in));
    free(in);
    for (size_t i = 0; i < 12000; i += 3) {   /* 一整行不换行 */
        memcpy(big + i, "好", 4);
    }
    in = ca_extract_input(big);
    CHECK(strlen(in) <= CA_EXTRACT_IN_MAX && ca_u8_count(in) > 0, "没有换行也不切字 %zu", strlen(in));
    free(in);
    in = ca_extract_input(NULL);
    CHECK(in && !in[0], "空转写");
    free(in);
    free(big);
}

static void test_parse(void)
{
    static ca_extract_t x;
    const char *full = "{\"report\":{\"product\":\"白金信用卡\",\"price\":\"免年费\",\"terms\":\"额度五万起\",\"pros\":\"积分\","
                       "\"cons\":\"要刷够次数\",\"fit\":2,\"verdict\":\"可考虑\",\"one_line\":\"免年费白金卡，用不上\"},"
                       "\"scene\":{\"name\":\"外卖放门口\",\"intent\":\"快递外卖\",\"keywords\":[\"外卖\",\"美团\"],"
                       "\"instruction\":\"放门口不用敲门，品味小厨对面4楼\",\"say_example\":\"放门口就行\"},"
                       "\"persona\":{\"call_them\":\"张胖\",\"phrases\":[\"哈哈行\",\"得嘞\"],\"tone\":\"随意\"},"
                       "\"summary\":[\"推销白金信用卡\",\"没答应办理\"],\"todos\":[]}";
    CHECK(ca_extract_parse(full, "", TZ, &x) && x.report.present && x.report.fit == 2 && !strcmp(x.report.verdict, "可考虑") &&
              x.scene.present && x.scene.intent == CA_INTENT_DELIVERY && x.scene.n_keywords == 2 && x.scene.has_address &&
              x.persona.present && x.persona.n_phrases == 2 && !strcmp(x.persona.call_them, "张胖") && x.n_lines == 2 && x.n_todos == 0,
          "各节齐全");
    cJSON *o = ca_report_json(&x.report);
    CHECK(!strcmp(cJSON_GetObjectItem(o, "one_line")->valuestring, "免年费白金卡，用不上") && cJSON_GetObjectItem(o, "fit")->valueint == 2, "报告 JSON");
    cJSON_Delete(o);
    CHECK(ca_extract_parse("{\"report\":null,\"scene\":null,\"persona\":null}", "", TZ, &x) && !x.report.present && !x.scene.present &&
              !x.persona.present && !x.n_lines && !x.n_todos, "全 null");
    CHECK(ca_extract_parse("{\"scene\":{\"instruction\":\"快递别放丰巢，放楼下货架\",\"keywords\":\"快递\"},\"todos\":\"没有\",\"summary\":3}", "", TZ, &x) &&
              x.scene.present && x.scene.n_keywords == 0 && x.scene.name[0] && !x.scene.has_address, "字段类型不对也容错；名字兜底 %s", x.scene.name);
    CHECK(ca_extract_parse("{\"report\":{\"product\":\"贷款\",\"fit\":\"9\",\"verdict\":\"随便\"}}", "", TZ, &x) && x.report.fit == 5 &&
              !strcmp(x.report.verdict, "推荐"), "fit 截到 0–5、verdict 归一");
    CHECK(!ca_extract_parse("服务繁忙", "", TZ, &x) && !ca_extract_parse(NULL, "", TZ, &x), "非 JSON");
    CHECK(ca_extract_parse("{\"persona\":{\"call_them\":\"\",\"phrases\":[],\"tone\":\"\"}}", "", TZ, &x) && !x.persona.present, "空人设不算");

    const char *todos = "{\"summary\":[\"王强约周一开会\",\"回电 13900009999\"],\"todos\":["
                        "{\"type\":\"callback\",\"title\":\"回王强电话\",\"detail\":\"确认周一开会\",\"due\":\"2026-11-02T15:00\",\"who\":\"王强\",\"number\":\"139 0000 1111\"},"
                        "{\"type\":\"callback\",\"title\":\"回电\",\"due\":\"下周\",\"number\":\"13700007777\"},"
                        "{\"type\":\"别的\",\"title\":\"带合同\",\"due\":\"2026-02-30T10:00\"},"
                        "{\"type\":\"do\",\"title\":\"第四条\"}]}";
    CHECK(ca_extract_parse(todos, "- 来电方：我是王强，号码13900001111\n", TZ, &x) && x.n_todos == 3, "最多 3 条");
    CHECK(x.todos[0].kind == CA_TODO_CALLBACK && x.todos[0].due == NOW + 67 * 3600 + 1800 && !strcmp(x.todos[0].number, "13900001111") &&
              !strcmp(x.todos[0].who, "王强"), "第一条 due=%lld num=%s", (long long)x.todos[0].due, x.todos[0].number);
    CHECK(!x.todos[1].number[0] && !x.todos[1].due, "转写里没有的号码不要");
    CHECK(x.todos[2].kind == CA_TODO_INFORM && !x.todos[2].due, "不认识的类型当「知道就行」");
    CHECK(x.n_lines == 1 && !strcmp(x.lines[0], "王强约周一开会"), "要点里编出来的号码整条去掉");
}

static ca_extract_t one(ca_todo_kind_t k, const char *title, int64_t due)
{
    ca_extract_t x;
    memset(&x, 0, sizeof(x));
    x.n_todos = 1;
    x.todos[0].kind = k;
    x.todos[0].due = due;
    snprintf(x.todos[0].title, sizeof(x.todos[0].title), "%s", title);
    return x;
}

static void test_rules(void)
{
    ca_todo_t t[CA_TODOS_N];
    ca_extract_t x = one(CA_TODO_CALLBACK, "回王强电话", NOW + 3600);
    ca_todo_in_t in = {.intent = CA_INTENT_WORK, .spoke = true, .who = "王强", .number = "13900001111", .now = NOW};
    CHECK(ca_todo_rules(&in, &x, t) == 1 && !t[0].auto_add && t[0].due == NOW + 3600 && !strcmp(t[0].number, "13900001111"), "普通回电要本人点");
    x = one(CA_TODO_URGENT, "马上回电", NOW + 8 * 86400);
    CHECK(ca_todo_rules(&in, &x, t) == 1 && t[0].auto_add && t[0].due == 0, "紧急自动进；超过 7 天的到期不要");
    x.todos[0].due = NOW - 60;
    CHECK(ca_todo_rules(&in, &x, t) == 1 && t[0].due == 0, "过去的到期不要");
    CHECK(ca_todo_rules(&in, NULL, t) == 1 && !strcmp(t[0].title, "回电 王强") && !t[0].auto_add, "模型没调成：一条回电 %s", t[0].title);
    in.spoke = false;
    CHECK(ca_todo_rules(&in, NULL, t) == 0, "对方没说话就挂了：不留待办");
    in.spoke = true;
    /* 推销、诈骗 0 条（旧版写死一行「回电」，它们也写） */
    in.intent = CA_INTENT_SALES;
    CHECK(ca_todo_rules(&in, &x, t) == 0 && ca_todo_rules(&in, NULL, t) == 0, "推销 0 条");
    in.intent = CA_INTENT_SCAM;
    in.risk = true;
    CHECK(ca_todo_rules(&in, &x, t) == 0 && ca_todo_rules(&in, NULL, t) == 0, "诈骗 0 条");
    in.kin_money = true;
    CHECK(ca_todo_rules(&in, &x, t) == 1 && t[0].kind == CA_TODO_DECIDE && strstr(t[0].title, "请核实") && !t[0].number[0], "冒充家人：只留一条核实，不给回电号码");
    in.trusted = true;
    in.intent = CA_INTENT_FRIEND;
    CHECK(ca_todo_rules(&in, NULL, t) == 1 && !strcmp(t[0].title, "找王强核实"), "熟人要验证码：%s", t[0].title);
    in = (ca_todo_in_t){.intent = CA_INTENT_FRIEND, .spoke = true, .transfer_failed = true, .number = "13900001111", .now = NOW};
    x = one(CA_TODO_CALLBACK, "回电", 0);
    CHECK(ca_todo_rules(&in, &x, t) == 1 && t[0].kind == CA_TODO_URGENT && t[0].auto_add && strstr(t[0].title, "13900001111"), "转接没接上：强制紧急回电，不重复");
    x = one(CA_TODO_DO, "带身份证", 0);
    CHECK(ca_todo_rules(&in, &x, t) == 2 && t[1].kind == CA_TODO_DO, "别的待办照留");
    in.owner_answered = true;
    CHECK(ca_todo_rules(&in, &x, t) == 0, "机主接过：0 条");
    in = (ca_todo_in_t){.missed = true, .who = "老张", .now = NOW};
    CHECK(ca_todo_rules(&in, NULL, t) == 1 && t[0].auto_add && t[0].kind == CA_TODO_CALLBACK && !strcmp(t[0].title, "回电 老张"), "未接来电自动进待办");
}

static void test_lines(void)
{
    char l[CA_LINES_N][CA_LINE_MAX];
    ca_sum_in_t in = {.who = "顺丰", .topic = "有个件放哪", .answer = "放门口就行，辛苦了，再见。"};
    CHECK(ca_summary_lines(&in, l) == 2 && !strcmp(l[0], "顺丰：有个件放哪") && !strcmp(l[1], "已答复：放门口就行，辛苦了，再见。"), "%s / %s", l[0], l[1]);
    in = (ca_sum_in_t){.topic = "转钱", .risk_why = "要求转账付款", .answer = "x", .outcome = "AI 挂断"};
    CHECK(ca_summary_lines(&in, l) == 3 && strstr(l[1], "疑似诈骗（要求转账付款），已拒绝") && !strcmp(l[2], "AI 挂断"), "%s", l[1]);
    in = (ca_sum_in_t){.outcome = "未接通"};
    CHECK(ca_summary_lines(&in, l) == 1 && !strcmp(l[0], "未接通"), "没说话");
    char big[1200] = "";
    for (int i = 0; i < 290; i++) {
        strcat(big, "😀");
    }
    in = (ca_sum_in_t){.who = big, .topic = big, .answer = big, .outcome = big};
    ca_summary_lines(&in, l);
    for (int i = 0; i < 3; i++) {
        CHECK(ca_u8_count(l[i]) > 0, "长文字不切半个字");
    }
}

int main(void)
{
    test_time();
    test_prompt();
    test_parse();
    test_rules();
    test_lines();
    return DONE("ca_extract");
}
