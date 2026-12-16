/* 打字改写、候选、去回声、去叠词。旧用例来自 test_ca_dialog.c，改写校验的正反例加了调研 04 §4 第 1 条的全部 */
#include "ca_json.h"
#include "ca_rewrite.h"
#include "ca_text.h"
#include "check.h"

static const char *GREET = "喂，你好，哪位？";
static const char *ZHANG = "来电的是机主备注为“老张”的人（朋友）。叫他“张胖”。";

static void test_rewrite_ok(void)
{
    static const char *const bad[][2] = {
        {"不要送到公司，送到家里", "不要送到家里，送到公司"},
        {"先送上来再打电话", "先打电话再送上来"},
        {"老王三点过来，老李五点过来", "老李三点过来，老王五点过来"},
        {"让他找张经理", "让他找李经理"},
        {"放门口，然后打电话通知我", "放门口"},
        {"放门口", "放货架"},
        {"放门口别放丰巢", "放丰巢别放门口"},
        {"可以", "不可以"},
        {"我同意", "我不同意"},
        {"二号楼", "三号楼"},
        {"我晚点拿", "我马上拿"},
        {"放门口，别放丰巢", "好的，放丰巢就行。"},
        {"周五不行", "周五行。"},
        {"周五不行", "周五不，行。"},
        {"我十分钟后到", "我5分钟后到。"},
        {"放4楼门口", "放楼门口就行。"},
        {"七点见", "八点见"},
        {"哈哈行 七点见", "哈哈行，八点见啊。"},
        {"不放门口，放货架", "好的，放门口，不放货架。"},
        {"今晚不去了", "明天不去了。"},
        {"送到三楼", "送到二楼就行。"},
        {"我喜欢你", "我讨厌你。"},
        {"我喜欢你", "我快到了，就之前说的地方，你等我一下。"},
        {"我喜欢你", "我这就过去，你等我一下。就之前说的地方，我快到了，你等我一下。"},
        {"你怎么我理我了 呜呜呜", "我喜欢看你上班，我觉得你上班好帅。"},
        {"你在干嘛", "嗯，你说，然后我们去。"},
        {"不，放门口", "不放门口"},
        {"不好意思", "好的"},
        {"我晚点到", "好的，我晚点到。"},       /* 「好的」等于替他答应了对方的问题 */
        {"今晚不去了", "今晚不去了吧。"},       /* 加「吧」成了商量 */
        {"几点来？", "几点来。"},               /* 问句不能变陈述 */
        {"我去", "我去？"},
        {"我去", "我去吗"},
        {"放门口就行", "放门口就行了别打电话"},
        {"再见", "你再见"},
        {"😀", "好的"},
        {"", "好的"},
        {"好", ""},
        {NULL, "x"},
        {"x", NULL},
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(!ca_rewrite_ok(bad[i][0], bad[i][1]), "该拦：%s → %s", bad[i][0] ? bad[i][0] : "(空)", bad[i][1] ? bad[i][1] : "(空)");
    }
    static const char *const good[][2] = {
        {"放门口不用敲门", "好的，放门口就行，不用敲门，谢谢啊。"},
        {"放4楼门口", "好的，放4楼门口就行。"},
        {"放４楼门口", "放4楼门口就好啊。"},
        {"哈哈行 七点见 胖子别迟到", "哈哈行，七点见，胖子别迟到啊。"},
        {"今晚不去了 改天", "今晚不去了，改天吧。"},
        {"等我一下", "你等我一下啊。"},
        {"我要说我讨厌你", "我讨厌你。"},
        {"我要说我我喜欢你", "我喜欢你。"},
        {"我喜欢看你上班 我觉得你上班好帅", "我喜欢看你上班，我觉得你上班好帅。"},
        {"我这就过去，你等我一下。", "我这就过去，你等我一下。"},
        {"周五不行", "周五不行哈。"},
        {"我喜欢你", "我喜欢你。"},
        {"嗯", "嗯，好的。"},
        {"您几点到", "你几点到？"},
        {"告诉他我晚点到", "我晚点到。"},
        {"OK 我来拿😀", "ok，我来拿。"},
        {"放货架 谢谢", "放货架就行，谢谢啊。"},
        {"😀", "😀"},
        {"", ""},
    };
    for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        CHECK(ca_rewrite_ok(good[i][0], good[i][1]), "不该拦：%s → %s", good[i][0], good[i][1]);
    }
}

static void test_prompts(void)
{
    ca_dialog_t d;
    ca_dialog_reset(&d, GREET, 19, 0);
    ca_dialog_note_heard(&d, "你好，美团外卖，到楼下了。");
    ca_dialog_note_said(&d, "好嘞，您稍等。");
    ca_dialog_note_heard(&d, "外卖到了，放哪？");
    ca_dialog_observe(&d, CA_INTENT_DELIVERY, 0.9f, CA_MOOD_CALM, NULL);
    ca_known_t k = {.number = "13800001234", .greeting = GREET, .persona_block = ZHANG, .persona_name = "张胖"};
    char *p = ca_rewrite_prompt(&d, &k);
    CHECK(p && strstr(p, "叫他“张胖”") && strstr(p, "- 对方：你好，美团外卖，到楼下了。") && strstr(p, "- 助理：好嘞，您稍等。") &&
              strstr(p, "【对方最后一句】外卖到了，放哪？"), "改写提示含人设与最近对话：\n%s", p);
    CHECK(strstr(p, "每个字都要留着") && strstr(p, "绝不新增打字里没有的事实") && strstr(p, "承诺") && strstr(p, "不回应它") &&
              strstr(p, "照说这句") && strstr(p, "不擅自加“周六可以”") && strstr(p, "第一人称"), "要求和反例");
    CHECK(!strstr(p, "{caller}") && !strstr(p, "{recent}") && !strstr(p, "{last}") && !strstr(p, "{persona}") && !strstr(p, "{intent}"),
          "无残留槽位");
    free(p);
    ca_dialog_note_owner(&d, "你是哪位啊？");
    CHECK(d.owner_lines == 1 && d.asked[CA_Q_NAME] == 2 && d.conv[d.n_conv - 1].who == CA_WHO_OWNER, "机主打字记进对话流与已问");
    p = ca_rewrite_prompt(&d, &k);
    CHECK(strstr(p, "- 机主（打字）：你是哪位啊？") != NULL, "机主行进提示");
    free(p);
    p = ca_rewrite_user_msg("我喜欢你");
    CHECK(p && strstr(p, "「我喜欢你」") && strstr(p, "只把这一句"), "用户消息包住原文：%s", p);
    free(p);
    p = ca_suggest_prompt(&d, &k);
    CHECK(strstr(p, "三条取向不同") && strstr(p, "张胖") && strstr(p, "\"hold\"") && strstr(p, "【对方最后一句】外卖到了，放哪？"), "候选提示");
    free(p);
    /* 对方说的话里带花括号，不能被当成模板的键再展开一遍 */
    ca_dialog_note_heard(&d, "{persona}{scenes}");
    p = ca_rewrite_prompt(&d, &k);
    CHECK(strstr(p, "【对方最后一句】{persona}{scenes}") != NULL, "对方的话不二次展开");
    free(p);
}

static void test_parse(void)
{
    char say[CA_SAY_MAX], small[16];
    CHECK(ca_rewrite_parse("{\"say\":\"好的，放门口就行，不用敲门，谢谢啊。\"}", say, sizeof(say)) &&
              !strcmp(say, "好的，放门口就行，不用敲门，谢谢啊。"), "解析改写");
    CHECK(ca_rewrite_parse("好的```json\n{\"say\":\"周五不行哈。\"}\n```多余", say, sizeof(say)) && !strcmp(say, "周五不行哈。"), "前后带字");
    CHECK(!ca_rewrite_parse("{\"say\":\"  \"}", say, sizeof(say)) && !ca_rewrite_parse("不是 JSON", say, sizeof(say)) &&
              !ca_rewrite_parse("{\"text\":\"x\"}", say, sizeof(say)) && !ca_rewrite_parse(NULL, say, sizeof(say)), "空白 / 非 JSON / 缺字段");
    CHECK(!ca_rewrite_parse("{\"say\":\"好的，放门口就行，不要敲门\"}", small, sizeof(small)), "放不下不截断");
    CHECK(ca_rewrite_parse("{\"say\":\"好的，放门口就行。\"，\"x\":1}", say, sizeof(say)) && !strcmp(say, "好的，放门口就行。"), "全角逗号容错");
    ca_sb_t b = {0};
    ca_sb_add(&b, "{\"say\":\"");
    for (int i = 0; i < 200; i++) {
        ca_sb_add(&b, "好");
    }
    CHECK(!ca_rewrite_parse(b.p, say, sizeof(say)), "输出被截断（无收尾）→ 失败");
    ca_sb_add(&b, "\"}");
    CHECK(ca_rewrite_parse(b.p, say, sizeof(say)) && strlen(say) == 600, "200 字放得下");
    free(b.p);

    /* 模型给的 JSON 不合法：先容错，再只抽 say，抽不到就算失败（不把原文念出去） */
    cJSON *j = ca_json_first("{\"say\":\"成，那就放楼下货架。麻烦您了，再见。\"，\"action\":\"end\"，\"intent\":\"快递外卖\"}");
    CHECK(j && !strcmp(ca_json_ptr(j, "say"), "成，那就放楼下货架。麻烦您了，再见。") && !strcmp(ca_json_ptr(j, "action"), "end"),
          "字段之间的全角逗号换掉，字符串里的原样保留");
    cJSON_Delete(j);
    j = ca_json_first("{“say”：“好的，放门口。”，“action”：“continue”}");
    CHECK(j && !strcmp(ca_json_ptr(j, "say"), "好的，放门口。"), "全角引号 / 冒号");
    cJSON_Delete(j);
    j = ca_json_first("{\"say\":\"好嘞，再见。\",\"action\":\"end\"}\n以上是我的回复，我选择了结束通话。");
    CHECK(j && !strcmp(ca_json_ptr(j, "say"), "好嘞，再见。"), "尾随解释文字忽略");
    cJSON_Delete(j);
    static const char *const cut[] = {
        "{\"say\":\"好的，我跟他说\",\"action\":\"end\"", "{\"say\":\"放门口", "{\"say\":\"放门口\"", "{\"say\":\"  \"}", "好的，我会转告他的。",
        "{\"say\":\"放门口\", \"meta\":{\"x\":1}",        /* 里层有右括号，外层没闭合（调研 04 §4 第 2 条） */
        "{\"say\":\"放门口\",\"note\":\"}\"",              /* 右括号在字符串里 */
        "{\"meta\":{\"say\":\"里层的\"},\"x\":y}", "", NULL};
    for (int i = 0; cut[i]; i++) {
        CHECK(!ca_json_say(cut[i], say, sizeof(say)) && !say[0], "没说完 / 没 say：%s", cut[i]);
    }
    CHECK(!ca_json_say(NULL, say, sizeof(say)), "NULL");
    CHECK(ca_json_say("{\"say\":\"好的，我跟他说\",\"action\":end}", say, sizeof(say)) && !strcmp(say, "好的，我跟他说"), "别处非法：抽出 say");
    CHECK(ca_json_say("{\"say\":\"\\u597d\\ud83d\\ude00\\n\\\"行\\\"\",\"action\":end}", say, sizeof(say)) && !strcmp(say, "好😀 \"行\""),
          "转义：%s", say);
    CHECK(!ca_json_say("{\"say\":\"放门口就行不用敲门\",\"x\":y}", small, 8), "放不下不截半句");
}

static void test_suggest(void)
{
    char opt[CA_SUGGEST_N][CA_SUGGEST_MAX], hold[64];
    int n = ca_suggest_parse("{\"suggest\":[\"去啊，几点？\",\"在哪打？\",\"今晚不行，改天\"],\"hold\":\"等下哈\"}", opt, hold, sizeof(hold));
    CHECK(n == 3 && !strcmp(opt[2], "今晚不行，改天") && !strcmp(hold, "等下哈"), "解析候选");
    n = ca_suggest_parse("{\"suggest\":[\"好\",\"好\",\"\",\"行\",\"可以\",\"嗯\"]}", opt, hold, sizeof(hold));
    CHECK(n == 3 && !strcmp(opt[0], "好") && !strcmp(opt[1], "行") && !strcmp(opt[2], "可以") && !strcmp(hold, ca_default_hold()),
          "去重、去空、最多 3 条、缺 hold 用默认");
    CHECK(ca_suggest_parse("{\"suggest\":[\"好的\",\"稍等\"]，\"hold\":\"稍等啊\"}", opt, hold, sizeof(hold)) == 2 && !strcmp(hold, "稍等啊"),
          "全角逗号容错");
    CHECK(ca_suggest_parse("乱码", opt, hold, sizeof(hold)) == 0 && !opt[0][0] && ca_suggest_parse("{\"suggest\":3}", opt, hold, sizeof(hold)) == 0,
          "非 JSON、类型不对 → 0 条");
}

static const char *collapse(const char *s)
{
    static char b[4096];
    ca_collapse_repeats(s, b, sizeof(b));
    return b;
}

static void test_echo(void)
{
    CHECK(ca_is_echo("我今晚可能不行，改天吧。", "今晚可能不行，改天吧。", true), "机主代说被收回来");
    CHECK(ca_is_echo("好的好的，快递的事我帮他看看，回头跟他说。", "好的好的，快递的事我帮他看看，回头跟他说。您先忙，再见。", true), "AI 的话被收回来");
    CHECK(!ca_is_echo("对，今晚打球。", "嗯，今晚打球。", true), "简短复述不算回声");
    CHECK(!ca_is_echo("我找他今晚去打球。", "嗯，今晚打球。", true), "正常回答不算回声");
    CHECK(!ca_is_echo("快递怎么拿？你好你好。", "快递我帮你看看怎么拿。", true), "接着问不算回声");
    CHECK(!ca_is_echo("", "今晚可能不行", true) && !ca_is_echo(NULL, NULL, true), "空串");
    CHECK(ca_is_echo(collapse("听得到，您说，听得到，您。"), "嗯，听得到，您说。", true), "叠了两遍的回声去叠词后");
    CHECK(ca_is_echo("听得到，您说。", "嗯，听得到，您说。", true) && !ca_is_echo("好的，您说吧。", "嗯，听得到，您说。", true), "短回声 / 短回答");
    /* 念完过了一会儿：识别慢的回声照样认，复述着确认的不能丢（2026-10-30 的录音里顺丰就是这么问的） */
    static const char ask[] = "好嘞，顺丰的件。他现在不方便接，放门口还是驿站？";
    CHECK(ca_is_echo("他现在不方便接，放门口还是驿站？", ask, false) && ca_is_echo("我今晚可能不行，改天吧。", "今晚可能不行，改天吧。", false), "晚到的回声");
    CHECK(!ca_is_echo("那我放门口还是驿站？", ask, false) && !ca_is_echo("那放门口还是驿站？", ask, false), "复述着确认");
    CHECK(!ca_is_echo("哦，他现在不方便接。", ask, false) && ca_is_echo("那今晚可能不行，改天吧。", "那今晚可能不行，改天吧。", false), "「那」是我方自己说的就还算回声");
}

static void test_collapse(void)
{
    static const char *const cases[][2] = {
        {"几点的？几点的？几点的？", "几点的？"},
        {"那就先这样，那就先这样，那就先。", "那就先这样。"},
        {"我今晚要找你吃饭，你知道吗？要找你吃饭，你知道吗？要找你吃饭，你知道。", "我今晚要找你吃饭，你知道吗？"},
        {"喂，你听得到我说话吗？喂，你听得到我说话吗？听得到听得到我说话吗？听得到听得到我说话吗？", "喂，你听得到我说话吗？"},
        {"请在回复的消息会，消息会叠词一样输入回我的对话框，我的对话框，我的对话。", "请在回复的消息会，叠词一样输入回我的对话框。"},
        {"听得到，您说，听得到，您。", "听得到，您说。"},
        {"哈哈哈，哈哈哈。", "哈哈哈。"},
        /* 不该动的 */
        {"嗯，那那就这样。", "嗯，那那就这样。"},
        {"谢谢谢谢，放门口就行。", "谢谢谢谢，放门口就行。"},
        {"我在品味小厨对面，进门右转走到4楼，放到门口就可以，并且不用敲门。", "我在品味小厨对面，进门右转走到4楼，放到门口就可以，并且不用敲门。"},
        {"一个一个来，别急。", "一个一个来，别急。"},
        {"号码是13812341234。", "号码是13812341234。"},   /* 旧版会把号码里的重复段删掉 */
        {"尾号八八六八八六", "尾号八八六八八六"},
        {"", ""},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CHECK(!strcmp(collapse(cases[i][0]), cases[i][1]), "去叠词：%s → %s（应为 %s）", cases[i][0], collapse(cases[i][0]), cases[i][1]);
    }
    char small[8];
    ca_collapse_repeats("几点的？几点的？", small, sizeof(small));
    CHECK(strlen(small) < sizeof(small) && ca_u8_count(small) >= 0, "小缓冲不越界、不切字");
    CHECK(ca_collapse_repeats(NULL, small, sizeof(small)) == 0 && !small[0], "NULL");
}

int main(void)
{
    test_rewrite_ok();
    test_prompts();
    test_parse();
    test_suggest();
    test_echo();
    test_collapse();
    return DONE("ca_rewrite");
}
