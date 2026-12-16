/* 来电人设：由旧仓库 call_persona/test_host/test_call_persona.c 移植，另并入 test_ca_dialog.c 的人设渲染检查（test_persona_scenes）。
 * 来源从纪要序号改成通话号；可选音色名单不在这个包里了（归合成服务）；写盘失败回滚在 Dart 的 CallBook 测试里。 */
#include "book_util.h"

static const call_persona_t *get(const char *number)
{
    static const call_persona_t none;
    const call_persona_t *p = call_persona_match(&B->personas, number, NULL);
    return p ? p : &none;
}

static const call_persona_draft_t *draft(const char *kind)
{
    static const call_persona_draft_t none;
    for (int i = 0; i < B->personas.n_drafts; i++) {
        if (!strcmp(B->personas.drafts[i].kind, kind)) {
            return &B->personas.drafts[i];
        }
    }
    return &none;
}

static bool accept(const char *id)
{
    char b[80];
    snprintf(b, sizeof(b), "\"id\":\"%s\",\"status\":\"confirmed\"", id);
    return op("persona_put", b);
}

static void test_normalize(void)
{
    static const char *const k[][2] = {{"+86 138-0000-1234", "13800001234"}, {"0086 (138) 0000.1234", "13800001234"}, {"8613800001234", "13800001234"},
                                       {"010-8888 6666", "01088886666"},     {"+1 650 555 0100", "+16505550100"},     {"", ""},
                                       {"机主", ""}};
    char b[CALL_NUMBER_LEN];
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        CHECK(call_number(k[i][0], b, sizeof(b)) == strlen(k[i][1]) && !strcmp(b, k[i][1]), "%s → %s", k[i][0], b);
    }
    CHECK(call_number(NULL, b, sizeof(b)) == 0, "NULL");
}

static void test_schema(void)
{
    static const char *const bad[][2] = {
        {"{\"name\":\"x\",\"relation\":\"boss\"}", "bad_field:relation"},
        {"{\"name\":\"x\",\"base\":\"angry\"}", "bad_field:base"},
        {"{\"name\":\"x\",\"answer\":{\"mode\":\"robot\"}}", "bad_field:answer.mode"},
        {"{\"name\":\"x\",\"answer\":{\"ring_sec\":99}}", "bad_field:answer.ring_sec"},
        {"{\"name\":\"x\",\"answer\":7}", "bad_field:answer"},
        {"{\"name\":\"x\",\"match\":7}", "bad_field:match"},
        {"{\"name\":\"x\",\"match\":{\"numbers\":[\"12\"]}}", "bad_field:match.numbers"},
        {"{\"id\":\"friend\",\"name\":\"x\"}", "bad_field:id"},
        {"{\"name\":\"x\",\"tone\":\"一二三四五六七八九十一二三四五六七八九十一二三四五六七八九十一二三四五六七八九十多\"}", "too_long:tone"},
        {"{\"name\":\"x\",\"voice\":\"Che rry\"}", "bad_field:voice"},
        {"{\"name\":\"x\",\"disclose\":\"all\"}", "bad_field:disclose"},
        {"{\"name\":\"x\",\"phrases\":[1]}", "bad_field:phrases"},
        {"7", "bad_field:persona"},
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        char b[400];
        snprintf(b, sizeof(b), "\"persona\":%s", bad[i][0]);
        CHECK(!op("persona_put", b) && !strcmp(ERR, bad[i][1]), "%s：%s", bad[i][0], ERR);
    }
    CHECK(!op("persona_put", "\"nope\":1") && !strcmp(ERR, "bad_field:persona"), "缺 persona：%s", ERR);
    CHECK(B->personas.n == 0, "校验失败不入表");
}

static void test_crud_match(void)
{
    NOW = T0;
    CHECK(op("persona_put", "\"persona\":{\"id\":\"p_zhang\",\"name\":\"老张\",\"match\":{\"numbers\":[\"+86 138-0000-1234\",\"13800001234\"],"
                            "\"notes\":[\"张建强\"]},\"relation\":\"friend\",\"base\":\"friend\",\"call_them\":\"张胖\",\"phrases\":[\"得嘞\"],"
                            "\"learned\":[{\"text\":\"App 偷塞的\"}],\"answer\":{\"mode\":\"typed\",\"ring_sec\":3}}"),
          "新建老张：%s", ERR);
    CHECK(!strcmp(ID, "p_zhang"), "保留给的 id");
    const call_persona_t *p = get("138 0000 1234");
    CHECK(!strcmp(p->id, "p_zhang") && p->n_numbers == 1 && p->n_learned == 0 && p->updated == T0, "号码归一化命中、去重；learned 不能自己塞；updated 自己写");
    CHECK(!strcmp(p->mode, "typed") && p->ring_sec == 3, "接听方式");
    p = call_persona_match(&B->personas, "10086", "张建强");
    CHECK(p && !strcmp(p->id, "p_zhang"), "号码不中时按电话本名字");
    CHECK(!call_persona_match(&B->personas, "10086", "张建") && !call_persona_match(&B->personas, "", NULL) && !call_persona_match(&B->personas, NULL, NULL),
          "名字要一字不差；空号码不命中");
    CHECK(op("persona_put", "\"persona\":{\"name\":\"王经理\",\"match\":{\"numbers\":[\"021-6666 8888\"]},\"base\":\"work\"}") && !strcmp(ID, "p1"), "自动 id=%s", ID);
    CHECK(!strcmp(get("02166668888")->name, "王经理"), "座机命中");
    CHECK(!op("persona_remove", "\"id\":\"friend\"") && !strcmp(ERR, "not_found"), "内置模板不能删");
    CHECK(op("persona_remove", "\"id\":\"p1\"") && !get("02166668888")->id[0], "删除");
}

static void test_learn(void)
{
    NOW = T0 + 50;
    CHECK(op("persona_learn", "\"id\":\"p_zhang\",\"hints\":{\"call_id\":\"c12\",\"phrases\":[\"哈哈行\",\"得嘞\",\"哈哈行\",\"\"],\"call_them\":\"张胖\"}"), "学习");
    const call_persona_t *p = get("13800001234");
    CHECK(p->n_learned == 1 && !strcmp(p->learned[0].text, "哈哈行") && !strcmp(p->learned[0].call_id, "c12") && p->learned[0].at == T0 + 50,
          "只新增哈哈行（得嘞已经在口头禅里），带来源和时间");
    CHECK(B->personas.n_drafts == 0, "称呼没变不出草稿");
    CHECK(op("persona_learn", "\"id\":\"p_zhang\",\"hints\":{\"call_id\":\"c13\",\"phrases\":[\"哈哈行\"],\"call_them\":\"老张\"}"), "称呼不一样");
    char did[24];
    ca_copy(did, sizeof(did), draft("call_them")->id);
    CHECK(!strcmp(draft("call_them")->call_them, "老张") && !strcmp(get("13800001234")->call_them, "张胖"), "只出草稿、没直接改");
    op("persona_learn", "\"id\":\"p_zhang\",\"hints\":{\"call_them\":\"胖子\"}");
    CHECK(B->personas.n_drafts == 1 && !strcmp(draft("call_them")->id, did) && !strcmp(draft("call_them")->call_them, "胖子"), "同一种草稿覆盖、编号不变");
    CHECK(accept(did) && B->personas.n_drafts == 0 && !strcmp(get("13800001234")->call_them, "胖子"), "采用后称呼改了");
    op("persona_put", "\"persona\":{\"id\":\"p_zhang\",\"name\":\"老张\",\"match\":{\"numbers\":[\"13800001234\"]},\"call_them\":\"张胖\",\"learned\":[{\"text\":\"哈哈行\"}]}");
    CHECK(!op("persona_learn", "\"id\":\"p_zhang\",\"hints\":{\"phrases\":[\"哈哈行\"]}") && !strcmp(ERR, "no_change"), "没有变化：%s", ERR);
    op("persona_learn", "\"id\":\"p_zhang\",\"hints\":{\"call_id\":\"c20\",\"phrases\":[\"aa\",\"ab\",\"ac\",\"ad\",\"ae\",\"af\",\"ag\",\"ah\"]}");
    op("persona_learn", "\"id\":\"p_zhang\",\"hints\":{\"call_id\":\"c20\",\"phrases\":[\"ai\",\"aj\"]}");
    p = get("13800001234");
    CHECK(p->n_learned == CALL_PERSONA_LEARNED_MAX && !strcmp(p->learned[0].text, "aa") && !strcmp(p->learned[9].text, "aj"), "满 10 条挤掉最旧的：首条 %s",
          p->learned[0].text);
    CHECK(!op("persona_learn", "\"id\":\"warm\",\"hints\":{}") && !strcmp(ERR, "not_found"), "内置模板不学");
    CHECK(!op("persona_learn", "\"id\":\"p_zhang\",\"hints\":7") && !strcmp(ERR, "bad_field:hints"), "hints 类型不对");
    CHECK(op("persona_put", "\"persona\":{\"id\":\"p_zhang\",\"name\":\"老张\",\"match\":{\"numbers\":[\"13800001234\"]},\"call_them\":\"老张\","
                            "\"learned\":[{\"text\":\"ac\"},{\"text\":\"ai\"},{\"text\":\"新加的\"}]}"),
          "改人设");
    p = get("13800001234");
    CHECK(p->n_learned == 2 && !strcmp(p->learned[0].text, "ac") && !strcmp(p->learned[1].text, "ai") && !strcmp(p->learned[1].call_id, "c20"),
          "learned 只能删不能加（%d 条）", p->n_learned);
    reload();
    p = get("13800001234");
    CHECK(B->personas.n == 1 && p->n_learned == 2 && !strcmp(p->call_them, "老张"), "存盘往返");
}

/* 2026-10-30 验收问题 9 / 10：一次性约定不学、≥2 通才算口头禅、称呼语气分开出草稿、建人设时消费草稿 */
static void test_learn_hits(void)
{
    static const char *const no[] = {"七点见", "胖子别迟到", "明天给你", "3号楼", "今晚吃啥", "", "。"};
    for (size_t i = 0; i < sizeof(no) / sizeof(no[0]); i++) {
        CHECK(!call_persona_phrase_ok(no[i]), "不算口头禅：%s", no[i]);
    }
    CHECK(call_persona_phrase_ok("哈哈行") && call_persona_phrase_ok("得嘞"), "算口头禅");
    op("persona_put", "\"persona\":{\"id\":\"p_li\",\"name\":\"李四备注\",\"match\":{\"numbers\":[\"13900009999\"]}}");
    op("persona_learn", "\"id\":\"p_li\",\"hints\":{\"call_id\":\"c30\",\"phrases\":[\"七点见\",\"胖子别迟到\",\"妥了\"],\"call_them\":\"李哥\",\"tone\":\"随和\"}");
    const call_persona_t *p = get("13900009999");
    CHECK(p->n_learned == 1 && !strcmp(p->learned[0].text, "妥了") && p->learned[0].hits == 1, "只学到「妥了」");
    CHECK(!strcmp(draft("call_them")->call_them, "李哥") && !draft("call_them")->tone[0] && !strcmp(draft("tone")->tone, "随和") && !draft("tone")->call_them[0],
          "称呼、语气各一条草稿");
    char b[CALL_PERSONA_BLOCK_MAX + 1];
    call_persona_t e;
    call_persona_resolve(p, &e);
    call_persona_block(&e, b, sizeof(b));
    CHECK(!strstr(b, "妥了") && strstr(b, "不要用备注名称呼对方"), "一通的不进提示词：%s", b);
    op("persona_learn", "\"id\":\"p_li\",\"hints\":{\"call_id\":\"c30\",\"phrases\":[\"妥了\"]}");
    CHECK(get("13900009999")->learned[0].hits == 1, "同一通重复不算两次");
    op("persona_learn", "\"id\":\"p_li\",\"hints\":{\"call_id\":\"c31\",\"phrases\":[\"妥了\"]}");
    CHECK(get("13900009999")->learned[0].hits == 2, "另一通又出现");
    call_persona_resolve(get("13900009999"), &e);
    call_persona_block(&e, b, sizeof(b));
    CHECK(strstr(b, "机主平时还这样说（风格参考，内容不可复用）：妥了。") && strstr(b, "备注「李四备注」只给你认人，不要说出口。"), "两通都有才进提示词：%s", b);
    CHECK(accept(draft("tone")->id) && !strcmp(get("13900009999")->tone, "随和") && !get("13900009999")->call_them[0], "只改语气、称呼不动");
    op("persona_remove", "\"id\":\"p_li\"");
    CHECK(B->personas.n_drafts == 0, "人设删了，指着它的草稿一起清掉");
    op("persona_suggest", "\"number\":\"13700007777\",\"hints\":{\"call_id\":\"c32\",\"call_them\":\"王总\"}");
    char t[200];
    snprintf(t, sizeof(t), "\"persona\":{\"name\":\"王总\",\"match\":{\"numbers\":[\"13700007777\"]},\"call_them\":\"王总\"},\"from_draft\":\"%s\"", draft("new")->id);
    CHECK(op("persona_put", t) && B->personas.n_drafts == 0, "从草稿建人设，草稿一并消费");
    snprintf(t, sizeof(t), "\"id\":\"%s\"", ID);
    CHECK(op("persona_remove", t), "清理");
}

static void test_drafts(void)
{
    NOW = T0 + 100;
    CHECK(!op("persona_suggest", "\"number\":\"13800001234\"") && !strcmp(ERR, "exists"), "已有人设的号码不建议新建：%s", ERR);
    CHECK(!op("persona_suggest", "\"number\":\"\"") && !strcmp(ERR, "bad_field:number"), "隐藏号码没法建议：%s", ERR);
    CHECK(op("persona_suggest", "\"number\":\"+86 139-1111-5678\",\"hints\":{\"call_id\":\"c30\",\"call_them\":\"李姐\"}") && !strcmp(draft("new")->number, "13911115678"),
          "没见过的号码出 new 草稿");
    char id[24];
    ca_copy(id, sizeof(id), draft("new")->id);
    reload();
    CHECK(B->personas.n_drafts == 1 && !strcmp(draft("new")->call_them, "李姐"), "草稿存盘往返");
    char b[120];
    snprintf(b, sizeof(b), "\"id\":\"%s\",\"status\":\"draft\"", id);
    CHECK(!op("persona_put", b) && !strcmp(ERR, "bad_field:status"), "只接受 confirmed");
    CHECK(accept(id) && B->personas.n_drafts == 0, "采用 new 草稿：%s", ERR);
    CHECK(!strcmp(get("13911115678")->name, "尾号5678") && !strcmp(get("13911115678")->call_them, "李姐") && !strcmp(get("13911115678")->id, ID), "新建的人设");
    snprintf(b, sizeof(b), "\"id\":\"%s\"", ID);
    CHECK(op("persona_remove", b) && !accept(id) && !strcmp(ERR, "not_found"), "草稿用过就没了");
    for (int i = 0; i < 9; i++) {
        NOW = T0 + 200 + i;
        snprintf(b, sizeof(b), "\"number\":\"1370000%04d\"", i);
        op("persona_suggest", b);
    }
    CHECK(B->personas.n_drafts == CALL_PERSONA_DRAFT_MAX && strcmp(B->personas.drafts[0].number, "13700000000"), "封顶 8 条，挤掉最旧的");
    snprintf(b, sizeof(b), "\"id\":\"%s\"", B->personas.drafts[7].id);
    CHECK(op("persona_remove", b) && B->personas.n_drafts == 7, "删草稿 = 忽略这条建议");
    /* 剩 i=1..7（T0+201..207），now 让 i=1..3 超过 7 天 */
    NOW = T0 + 204 + 7 * 86400;
    op("hotwords_set", "\"hotwords\":[]");
    CHECK(B->personas.n_drafts == 4, "过期清理后 %d 条", B->personas.n_drafts);
}

static void test_resolve_block(void)
{
    static const char *const ids[] = {"warm", "friend", "work", "brisk", "neutral", "calm"};
    CHECK(call_persona_builtin_count() == 6 && !call_persona_builtin(6) && !call_persona_builtin(-1), "6 个模板");
    for (int i = 0; i < 6; i++) {
        CHECK(!strcmp(call_persona_builtin(i)->id, ids[i]) && call_persona_builtin(i)->tone[0], "模板 %s", ids[i]);
    }
    call_persona_t p = *get("13800001234"), e;   /* base 空：前面改的时候去掉了 */
    char buf[1024];
    snprintf(p.base, sizeof(p.base), "friend");
    p.tone[0] = 0;
    call_persona_resolve(&p, &e);
    CHECK(!strcmp(e.tone, call_persona_builtin_find("friend")->tone) && e.n_phrases == 2 && !strcmp(e.phrases[0], "哈哈行"), "空的从模板来：%s", e.tone);
    CHECK(!strcmp(e.call_them, "老张") && e.n_learned == 2 && !strcmp(e.disclose, "status") && e.ring_sec == -1, "称呼、learned 不继承；ring_sec 仍没设");
    p.base[0] = 0;
    call_persona_resolve(&p, &p);
    CHECK(!strcmp(p.tone, call_persona_builtin_find("neutral")->tone), "base 空按 neutral，可以原地");
    size_t n = call_persona_block(&e, buf, sizeof(buf));
    CHECK(n == strlen(buf) && strstr(buf, "【来电人设】称呼对方「老张」。备注「老张」只给你认人，不要说出口。语气：") == buf, "人设段：%s", buf);
    CHECK(strstr(buf, "口头禅：哈哈行、没问题（自然带出，别每句都用）。") && !strstr(buf, "机主平时还这样说"), "只出现过一通的 learned 不进：%s", buf);
    e.learned[0].hits = 2;
    call_persona_block(&e, buf, sizeof(buf));
    CHECK(strstr(buf, "机主平时还这样说（风格参考，内容不可复用）：ac。") != NULL, "≥2 通的才进：%s", buf);
    for (int i = 0; i < 4; i++) {
        snprintf(e.examples[i], sizeof(e.examples[i]), "这是一条特别特别长的示范句子用来把人设段撑到上限的第%d句话呀呀", i);
    }
    e.n_examples = 4;
    for (int i = 0; i < CALL_PERSONA_LEARNED_MAX; i++) {
        snprintf(e.learned[i].text, sizeof(e.learned[i].text), "学到的说法%c呀", 'a' + i);
        e.learned[i].hits = 2;
    }
    e.n_learned = CALL_PERSONA_LEARNED_MAX;
    n = call_persona_block(&e, buf, sizeof(buf));
    CHECK(n <= CALL_PERSONA_BLOCK_MAX && n == strlen(buf) && ca_u8_count(buf) > 0, "人设段 ≤600 字节、没有半个字：%zu", n);
    CHECK(strstr(buf, "称呼对方「老张」") && strstr(buf, "口头禅："), "放不下时先保称呼和口头禅");
    /* 口头禅 8 条都写满：原来拼到 320 字节的临时缓冲里会切出半个字 */
    for (int i = 0; i < 8; i++) {
        snprintf(e.phrases[i], sizeof(e.phrases[i]), "一二三四五六七八九十十%d", i);
    }
    e.n_phrases = 8;
    call_persona_block(&e, buf, sizeof(buf));
    CHECK(ca_u8_count(buf) > 0 && strstr(buf, "一二三四五六七八九十十7（自然带出，别每句都用）。"), "口头禅写满也是整句：%s", buf);
    char small[64];
    n = call_persona_block(&e, small, sizeof(small));
    CHECK(n < sizeof(small) && strstr(small, "【来电人设】") && ca_u8_count(small) > 0, "小缓冲：%s", small);
}

/* 旧 test_ca_dialog.c 的人设渲染：备注名不说出口、对外称呼、口头禅、示范句和学到的说法只作风格参考 */
static void test_render(void)
{
    char b[CALL_PERSONA_BLOCK_MAX + 1];
    call_persona_t z = {.name = "老张", .relation = "friend", .call_them = "张胖", .tone = "随意，爱开玩笑，一次一两句", .phrases = {"哈哈行", "得嘞"}, .n_phrases = 2,
                        .examples = {"哈哈行，晚上七点体育馆见。"}, .n_examples = 1, .learned = {{.text = "妥妥的", .hits = 3}}, .n_learned = 1, .ring_sec = -1};
    call_persona_block(&z, b, sizeof(b));
    CHECK(strstr(b, "备注「老张」只给你认人，不要说出口") && strstr(b, "称呼对方「张胖」") && strstr(b, "哈哈行、得嘞") && strstr(b, "随意") &&
              strstr(b, "示范句（风格参考，内容不可复用）：「哈哈行，晚上七点体育馆见。」") && strstr(b, "妥妥的"),
          "人设渲染：%s", b);
    z.call_them[0] = 0;
    call_persona_block(&z, b, sizeof(b));
    CHECK(strstr(b, "不要用备注名称呼对方") && !strstr(b, "称呼对方「"), "没有对外称呼：不许用备注名叫：%s", b);
}

static void test_limit(void)
{
    char b[200];
    int ok = 0;
    for (int i = 0; i < CALL_PERSONA_MAX; i++) {
        snprintf(b, sizeof(b), "\"persona\":{\"name\":\"人%d\",\"match\":{\"numbers\":[\"1390000%04d\"]}}", i, i);
        ok += op("persona_put", b);
    }
    CHECK(ok == CALL_PERSONA_MAX - 1 && B->personas.n == CALL_PERSONA_MAX, "填满 64（新增 %d）", ok);
    CHECK(!op("persona_put", "\"persona\":{\"name\":\"多一个\"}") && !strcmp(ERR, "full"), "满了：%s", ERR);
}

int main(void)
{
    fresh();
    test_normalize();
    test_schema();
    test_crud_match();
    test_learn();
    test_learn_hits();
    test_drafts();
    test_resolve_block();
    test_render();
    test_limit();
    call_book_free(B);
    return DONE("call_persona");
}
