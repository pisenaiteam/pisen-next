/* 设置（由旧仓库 call_companion/test_host/test_call_settings.c 移植，去掉局域网那几组）、名单、热词、整份读写 */
#include "book_util.h"

static void test_settings(void)
{
    const call_settings_t *s = &B->set;
    CHECK(!strcmp(s->sales_mode, "probe") && s->sales_max_turns == 6 && s->typed_wait_s == 15 && s->learn_my_calls && !strcmp(s->mode, "auto") &&
              !s->interests[0] && !s->voice[0] && !s->polish && !s->tell_address && !s->persona[0],
          "默认值");
    CHECK(op("settings_set", "\"settings\":{\"sales_mode\":\"block\",\"interests\":\"我关心：宽带、保险\"}") && !strcmp(s->sales_mode, "block") &&
              !strcmp(s->interests, "我关心：宽带、保险") && s->sales_max_turns == 6,
          "只改给出的字段");
    static const char *const bad[][2] = {
        {"{\"sales_max_turns\":13}", "bad_field:sales_max_turns"}, {"{\"sales_max_turns\":2.5}", "bad_field:sales_max_turns"},
        {"{\"typed_wait_s\":4}", "bad_field:typed_wait_s"},        {"{\"mode\":\"robot\",\"sales_mode\":\"probe\"}", "bad_field:mode"},
        {"{\"mode\":\"\"}", "bad_field:mode"},                     {"{\"learn_my_calls\":1}", "bad_field:learn_my_calls"},
        {"{\"voice\":\"bad voice!\"}", "bad_field:voice"},         {"{\"interests\":7}", "bad_field:interests"},
        {"{\"private\":[7]}", "bad_field:private"},              {"{\"persona\":\"nobody\"}", "bad_field:persona"},
        {"[1]", "bad_field:settings"},                             {"7", "bad_field:settings"},
    };
    char *before = call_book_json(B);
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        char b[200];
        snprintf(b, sizeof(b), "\"settings\":%s", bad[i][0]);
        CHECK(!op("settings_set", b) && !strcmp(ERR, bad[i][1]), "%s：%s", bad[i][0], ERR);
    }
    CHECK(!op("settings_set", "") && !strcmp(ERR, "bad_field:settings"), "没给");
    char *after = call_book_json(B);
    CHECK(!strcmp(before, after), "有一项错整体不改");
    free(before);
    free(after);
    CHECK(op("settings_set", "\"settings\":{\"mode\":\"typed\",\"typed_wait_s\":30,\"learn_my_calls\":false,\"voice\":\"Dylan\"}") && !strcmp(s->mode, "typed") &&
              s->typed_wait_s == 30 && !s->learn_my_calls && !strcmp(s->voice, "Dylan"),
          "几项一起改");
    CHECK(op("settings_set", "\"settings\":{\"voice\":\"\"}") && !s->voice[0], "空串清除音色");
    CHECK(op("settings_set", "\"settings\":{\"persona\":\"warm\"}") && !strcmp(s->persona, "warm"), "默认人设可以是内置模板");
    op("persona_put", "\"persona\":{\"name\":\"小助理\",\"base\":\"work\"}");
    char b[60], id[24];
    snprintf(id, sizeof(id), "%s", ID);
    snprintf(b, sizeof(b), "\"settings\":{\"persona\":\"%s\"}", id);
    CHECK(op("settings_set", b) && !strcmp(s->persona, id), "也可以是自己建的：%s", ERR);
    CHECK(!op("persona_remove", "\"id\":\"calm\"") && s->persona[0], "删不掉的不影响");
    snprintf(b, sizeof(b), "\"id\":\"%s\"", id);
    CHECK(op("persona_remove", b) && !s->persona[0], "人设删了，默认也跟着清");
    CHECK(op("settings_set", "\"settings\":{\"owner_call\":\"林工\",\"owner_name\":\"林建国\",\"private\":[\"学院路30号\",\"\",\"学院路30号\"]}") && s->n_secrets == 1, "隐私原文去空去重");
    char big[700] = "\"settings\":{\"interests\":\"";
    size_t head = strlen(big);
    for (int i = 0; i < 121; i++) {
        strcat(big, "字");
    }
    strcat(big, "\"}");
    CHECK(!op("settings_set", big) && !strcmp(ERR, "too_long:interests"), "关心超 120 字");
    big[head + 120 * 3] = 0;
    strcat(big, "\"}");
    CHECK(op("settings_set", big) && strlen(s->interests) == 360, "120 字正好放下（%zu 字节）", strlen(s->interests));
    before = call_book_json(B);
    reload();
    after = call_book_json(B);
    CHECK(!strcmp(before, after), "存盘往返一致");
    free(before);
    free(after);
}

static void test_people(void)
{
    NOW = T0;
    fresh();
    CHECK(op("call_done", "\"number\":\"+86 138-0000-0001\",\"intent\":\"快递外卖\"") && B->n_people == 1, "记一通");
    const call_person_t *p = call_book_person(B, "13800000001", NULL);
    CHECK(p && p->calls == 1 && p->deliveries == 1 && p->streak == 1 && p->last == T0, "次数");
    NOW = T0 + 100;
    op("call_done", "\"number\":\"13800000001\",\"intent\":\"delivery\"");
    p = call_book_person(B, "13800000001", NULL);
    CHECK(p->deliveries == 2 && p->streak == 2, "3 分钟内又打来：连着第 2 次");
    NOW = T0 + 100 + CALL_REPEAT_S + 1;
    op("call_done", "\"number\":\"13800000001\",\"risk\":true");
    p = call_book_person(B, "13800000001", NULL);
    CHECK(p->streak == 1 && p->scams == 1 && p->calls == 3, "过了 3 分钟重新算；诈骗计数");
    CHECK(!op("call_done", "\"number\":\"\"") && !strcmp(ERR, "bad_field:number"), "隐藏号码不记：%s", ERR);
    CHECK(op("person_put", "\"person\":{\"number\":\"138 0000 0001\",\"name\":\"快递小哥\",\"tier\":\"known\",\"seen\":{\"calls\":99}}") && B->n_people == 1, "指定档位");
    p = call_book_person(B, "13800000001", NULL);
    CHECK(!strcmp(p->tier, "known") && p->scams == 0 && p->calls == 3 && !strcmp(p->name, "快递小哥"), "本人认定过，旧的诈骗计数清掉；次数不听入参的");
    CHECK(!op("person_put", "\"person\":{\"number\":\"13800000001\",\"tier\":\"boss\"}") && !strcmp(ERR, "bad_field:tier"), "档位不认识");
    CHECK(!op("person_put", "\"person\":{\"number\":\"1\"}") && !strcmp(ERR, "bad_field:number"), "号码太短");
    CHECK(!op("person_put", "") && !strcmp(ERR, "bad_field:person"), "没给");
    reload();
    p = call_book_person(B, "13800000001", NULL);
    CHECK(p && p->calls == 3 && p->deliveries == 2 && p->last == NOW && !strcmp(p->tier, "known"), "存盘往返");
    /* iPhone 对存过的人只给名字不给号码：名字也能当一条 */
    CHECK(op("person_put", "\"person\":{\"name\":\"妈妈\",\"tier\":\"vip\",\"note\":\"在老家\"}") && call_book_person(B, "", "妈妈"), "只有名字：%s", ERR);
    CHECK(op("call_done", "\"number\":\"\",\"name\":\"妈妈\"") && op("call_done", "\"name\":\"妈妈\"") && call_book_person(B, NULL, "妈妈")->streak == 2, "按名字记次数");
    CHECK(op("person_put", "\"person\":{\"number\":\"13600000001\",\"name\":\"妈妈\",\"tier\":\"vip\"}") && B->n_people == 2 &&
              call_book_person(B, "13600000001", NULL)->calls == 2,
          "后来补了号码：还是同一条");
    CHECK(op("person_put", "\"person\":{\"number\":\"13600000002\",\"name\":\"妈妈\",\"tier\":\"vip\"}") && B->n_people == 3, "换了个号码：另一条");
    CHECK(!call_book_person(B, "13900008888", NULL) && call_book_person(B, "13900008888", "妈妈"), "号码没见过，电话本说是妈妈");
    CHECK(!op("person_put", "\"person\":{\"tier\":\"vip\"}") && !strcmp(ERR, "bad_field:number"), "号码名字都没有");
    CHECK(op("person_remove", "\"name\":\"妈妈\"") && op("person_remove", "\"name\":\"妈妈\"") && !op("person_remove", "\"name\":\"妈妈\""), "按名字删");
    /* 满 500：挤掉最久没来电的陌生号，本人指定过的不动 */
    char b[80];
    for (int i = 1; i < CALL_PEOPLE_MAX + 1; i++) {
        NOW++;
        snprintf(b, sizeof(b), "\"number\":\"1390000%04d\"", i);
        CHECK(op("call_done", b), "记第 %d 个", i);
    }
    CHECK(B->n_people == CALL_PEOPLE_MAX && call_book_person(B, "13800000001", NULL) && !call_book_person(B, "13900000001", NULL) && call_book_person(B, "13900000002", NULL),
          "满了挤掉最旧的陌生号");
    CHECK(op("person_remove", "\"number\":\"13800000001\"") && !op("person_remove", "\"number\":\"13800000001\"") && !strcmp(ERR, "not_found"), "删");
}

static void test_hotwords(void)
{
    CHECK(op("hotwords_set", "\"hotwords\":[\"品胜\",\"磁吸背夹\",\"品胜\",\" \"]") && B->n_hotwords == 2, "去重去空");
    CHECK(!op("hotwords_set", "\"hotwords\":[\"一二三四五六七八九十多\"]") && !strcmp(ERR, "too_long:hotwords") && B->n_hotwords == 2, "超 10 字不收、原来的不动：%s", ERR);
    CHECK(!op("hotwords_set", "\"hotwords\":\"品胜\"") && !strcmp(ERR, "bad_field:hotwords"), "类型不对");
    CHECK(!op("hotwords_set", "") && !strcmp(ERR, "bad_field:hotwords"), "没给");
    reload();
    CHECK(B->n_hotwords == 2 && !strcmp(B->hotwords[1], "磁吸背夹"), "存盘往返");
}

/* 旧问题 8 的一半：读不出来就说读不出来，不当成空的（空的一存，坏文件就再也找不回来了） */
static void test_load(void)
{
    static const char *const bad[][2] = {
        {"", "bad_json"}, {"{oops", "bad_json"}, {"[]", "bad_json"}, {"{}", "bad_schema"}, {"{\"schema\":\"pisen.call/9\"}", "bad_schema"},
        {"{\"schema\":\"pisen.call/1\",\"settings\":{\"mode\":\"typed\"", "bad_json"}};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        ca_err_t e = {""};
        CHECK(!call_book_new(bad[i][0], T0, &e) && !strcmp(e.code, bad[i][1]), "%s：%s", bad[i][0], e.code);
    }
    ca_err_t e;
    call_book_t *b = call_book_new("{\"schema\":\"pisen.call/1\",\"settings\":{\"polish\":true,\"mode\":\"telepathy\",\"typed_wait_s\":20,\"future\":1},"
                                   "\"scenes\":[{\"id\":\"s1\",\"intent\":\"work\",\"instruction\":\"改天\"},{\"id\":\"s1\",\"intent\":\"work\",\"instruction\":\"重号\"},7,"
                                   "{\"id\":\"s2\",\"intent\":\"火星\",\"instruction\":\"x\"}],"
                                   "\"personas\":[{\"id\":\"p1\",\"name\":\"好\"},{\"name\":\"没编号\"}],\"persona_drafts\":[{\"id\":\"d1\",\"kind\":\"new\",\"number\":\"13800001111\"},{}],"
                                   "\"people\":[{\"number\":\"13800001111\",\"tier\":\"vip\"},{\"number\":\"1\"}],\"hotwords\":\"坏\"}",
                                   T0, &e);
    CHECK(b && b->scenes.n == 1 && b->personas.n == 1 && b->personas.n_drafts == 1 && b->n_people == 1 && b->n_hotwords == 0, "坏的几条不要，好的留下");
    CHECK(b && b->dropped == 7, "丢了几条说得出来：%d", b ? b->dropped : -1);
    CHECK(b && b->set.typed_wait_s == 20 && !strcmp(b->set.mode, "auto") && b->set.polish, "设置逐项读，坏的那项用默认值");
    call_book_free(b);
    b = call_book_new("{\"schema\":\"pisen.call/1\",\"hotwords\":[\"\xff\xfe\",\"品胜\",\"\xe5?\"]}", T0, &e);
    CHECK(b && b->n_hotwords == 1 && !strcmp(b->hotwords[0], "品胜"), "坏字节去掉以后什么都不剩的不收：%d", b ? b->n_hotwords : -1);
    call_book_free(b);
    /* 新装：四条默认常备指令，说的都是谁来电都能说的话 */
    b = call_book_new(NULL, T0, &e);
    CHECK(b && b->scenes.n == 4, "默认四条");
    for (int i = 0; b && i < b->scenes.n; i++) {
        const call_scene_t *s = &b->scenes.v[i];
        char line[400];
        ca_copy(line, sizeof(line), s->say_example);
        ca_say_ctx_t c = {.heard = "", .given = s->preference};
        CHECK(s->st == CALL_SCENE_ON && s->preference[0] && !s->address[0] && !ca_guard_say(line, sizeof(line), &c), "默认指令的示范句自己过得了出口检查：%s → %s", s->say_example, line);
    }
    call_book_free(b);
}

static void test_refs(void)
{
    call_book_t *held = call_book_keep(B);
    CHECK(!op("hotwords_set", "\"hotwords\":[]") && !strcmp(ERR, "busy"), "有通话拿着的时候不许改：%s", ERR);
    call_book_free(held);
    CHECK(op("hotwords_set", "\"hotwords\":[]"), "放掉就能改");
    CHECK(!op("nope", "") && !strcmp(ERR, "bad_op"), "不认识的操作：%s", ERR);
    cJSON *r = call_book_op(B, NULL, NOW);
    CHECK(cJSON_IsFalse(cJSON_GetObjectItem(r, "ok")), "空操作");
    cJSON_Delete(r);
}

int main(void)
{
    fresh();
    test_settings();
    test_people();
    test_hotwords();
    test_load();
    test_refs();
    call_book_free(B);
    return DONE("call_book");
}
