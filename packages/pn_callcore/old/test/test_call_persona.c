/*
 * 人设存储宿主测试（call_persona.c + call_store_util.c，内存 io）：见 tools/backclip/host_tests.sh 的 call_persona 行。
 * 覆盖：schema / 字段校验、号码归一化与匹配、备注匹配、learned 只删不增、学习去重与 FIFO、
 *       call_them 只出草稿、内置模板与继承、提示段 ≤600 B 且整段截断、持久化往返、上限 64。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "call_persona.h"
#include "../../call_store/test_host/mem_io.h"

static int g_fail, g_n;
#define CHECK(cond, ...) do { g_n++; if (!(cond)) { g_fail++; printf("FAIL %s:%d ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

#define T0 1793000000LL
static mem_io_t g_m;
static call_store_io_t g_io;

static esp_err_t put(const char *req, char *id, char *err)
{
    cJSON *r = cJSON_Parse(req), *out = NULL;
    if (!r) {
        printf("测试 JSON 写错了：%s\n", req);
        exit(2);
    }
    esp_err_t e = call_persona_put(r, &out);
    if (id) id[0] = 0;
    if (err) err[0] = 0;
    const cJSON *p = cJSON_GetObjectItem(out, "persona"), *er = cJSON_GetObjectItem(out, "error");
    if (id && p) snprintf(id, 24, "%s", cJSON_GetObjectItem(p, "id")->valuestring);
    if (err && cJSON_IsString(er)) snprintf(err, 48, "%s", er->valuestring);
    cJSON_Delete(r);
    cJSON_Delete(out);
    return e;
}

static void test_normalize(void)
{
    char b[CALL_PERSONA_NUMBER_LEN];
    call_persona_normalize_number("+86 138-0000-1234", b, sizeof(b));
    CHECK(!strcmp(b, "13800001234"), "+86 空格横线：%s", b);
    call_persona_normalize_number("0086 (138) 0000.1234", b, sizeof(b));
    CHECK(!strcmp(b, "13800001234"), "0086 括号点：%s", b);
    call_persona_normalize_number("8613800001234", b, sizeof(b));
    CHECK(!strcmp(b, "13800001234"), "86 前缀手机号：%s", b);
    call_persona_normalize_number("010-8888 6666", b, sizeof(b));
    CHECK(!strcmp(b, "01088886666"), "座机保留区号：%s", b);
    call_persona_normalize_number("+1 650 555 0100", b, sizeof(b));
    CHECK(!strcmp(b, "+16505550100"), "外国号码保留 +：%s", b);
}

static void test_schema(void)
{
    char id[24], err[48];
    CHECK(put("{\"persona\":{\"schema\":\"backclip.persona/0.1\",\"name\":\"x\"}}", id, err) == ESP_ERR_INVALID_ARG &&
              !strcmp(err, "bad_schema"), "旧 schema：%s", err);
    CHECK(put("{\"persona\":{\"name\":\"x\",\"relation\":\"boss\"}}", id, err) == ESP_ERR_INVALID_ARG &&
              !strcmp(err, "bad_field:relation"), "relation：%s", err);
    CHECK(put("{\"persona\":{\"name\":\"x\",\"base\":\"angry\"}}", id, err) == ESP_ERR_INVALID_ARG &&
              !strcmp(err, "bad_field:base"), "base 不认识：%s", err);
    CHECK(put("{\"persona\":{\"name\":\"x\",\"answer\":{\"mode\":\"robot\"}}}", id, err) == ESP_ERR_INVALID_ARG &&
              !strcmp(err, "bad_field:answer.mode"), "answer.mode：%s", err);
    CHECK(put("{\"persona\":{\"name\":\"x\",\"answer\":{\"ring_sec\":99}}}", id, err) == ESP_ERR_INVALID_ARG,
          "ring_sec 越界");
    CHECK(put("{\"persona\":{\"name\":\"x\",\"match\":{\"numbers\":[\"12\"]}}}", id, err) == ESP_ERR_INVALID_ARG &&
              !strcmp(err, "bad_field:match.numbers"), "号码太短：%s", err);
    CHECK(put("{\"persona\":{\"id\":\"friend\",\"name\":\"x\"}}", id, err) == ESP_ERR_INVALID_ARG &&
              !strcmp(err, "bad_field:id"), "与内置模板重名：%s", err);
    CHECK(put("{\"persona\":{\"name\":\"x\",\"tone\":\"一二三四五六七八九十一二三四五六七八九十一二三四五六七八九十一二三四五六七八九十多\"}}", id,
              err) == ESP_ERR_INVALID_ARG && !strcmp(err, "too_long:tone"), "语气超 40 字：%s", err);
    CHECK(put("{\"persona\":{\"name\":\"x\",\"voice\":\"Che rry\"}}", id, err) == ESP_ERR_INVALID_ARG &&
              !strcmp(err, "bad_field:voice"), "音色名：%s", err);
    CHECK(put("{\"nope\":1}", id, err) == ESP_ERR_INVALID_ARG && !strcmp(err, "bad_field:persona"), "缺 persona");
    CHECK(call_persona_count() == 0, "校验失败不入表");
}

static void test_crud_match(void)
{
    char id[24], err[48];
    call_persona_t p;
    g_m.now = T0;
    CHECK(put("{\"persona\":{\"schema\":\"backclip.persona/0.2\",\"id\":\"p_zhang\",\"name\":\"老张\","
              "\"match\":{\"numbers\":[\"+86 138-0000-1234\",\"13800001234\"],\"notes\":[\"张建强\"]},"
              "\"relation\":\"friend\",\"base\":\"friend\",\"call_them\":\"张胖\",\"phrases\":[\"得嘞\"],"
              "\"learned\":[{\"text\":\"App 偷塞的\"}],\"answer\":{\"mode\":\"typed\",\"ring_sec\":3}}}", id, err) == ESP_OK,
          "新建老张：%s", err);
    CHECK(!strcmp(id, "p_zhang"), "保留 App 给的 id");
    CHECK(call_persona_match("138 0000 1234", NULL, &p) && !strcmp(p.id, "p_zhang"), "号码归一化命中");
    CHECK(p.n_numbers == 1, "号码去重：%u", p.n_numbers);
    CHECK(p.n_learned == 0, "新建时 learned 被忽略（App 不能增）");
    CHECK(p.updated == T0, "updated 由设备写");
    CHECK(call_persona_match("10086", "张建强", &p) && !strcmp(p.id, "p_zhang"), "号码不中时按备注命中");
    CHECK(!call_persona_match("10086", "张建", NULL), "备注要精确");
    CHECK(!call_persona_match("", NULL, NULL), "空号码不命中");
    CHECK(put("{\"persona\":{\"name\":\"王经理\",\"match\":{\"numbers\":[\"021-6666 8888\"]},\"base\":\"work\"}}", id, err) ==
              ESP_OK && !strcmp(id, "p1"), "自动 id=%s", id);
    CHECK(call_persona_match("02166668888", NULL, &p) && !strcmp(p.name, "王经理"), "座机命中");
    CHECK(call_persona_remove("friend") == ESP_ERR_NOT_FOUND, "内置模板不能删");
    CHECK(call_persona_remove("p1") == ESP_OK && !call_persona_match("02166668888", NULL, NULL), "删除");
}

static void test_learn(void)
{
    cJSON *ch = NULL, *h;
    call_persona_t p;
    g_m.now = T0 + 50;
    h = cJSON_Parse("{\"seq\":12,\"phrases\":[\"哈哈行\",\"得嘞\",\"哈哈行\",\"\"],\"call_them\":\"张胖\"}");
    CHECK(call_persona_learn("p_zhang", h, &ch) == ESP_OK && ch, "学习");
    cJSON_Delete(h);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(ch, "learned")) == 1, "去重：只新增哈哈行（得嘞已在 phrases）");
    CHECK(cJSON_IsNull(cJSON_GetObjectItem(ch, "draft")), "call_them 相同不出草稿");
    cJSON_Delete(ch);
    call_persona_match("13800001234", NULL, &p);
    CHECK(p.n_learned == 1 && !strcmp(p.learned[0].text, "哈哈行") && p.learned[0].from == 12 && p.learned[0].at == T0 + 50,
          "learned 条目带来源与时间");
    h = cJSON_Parse("{\"seq\":13,\"phrases\":[\"哈哈行\"],\"call_them\":\"老张\"}");
    CHECK(call_persona_learn("p_zhang", h, &ch) == ESP_OK && ch, "改称呼");
    cJSON_Delete(h);
    const cJSON *dj = cJSON_GetObjectItem(ch, "draft");
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(ch, "learned")) == 0 &&
              !strcmp(cJSON_GetObjectItem(dj, "call_them")->valuestring, "老张") &&
              !strcmp(cJSON_GetObjectItem(dj, "kind")->valuestring, "call_them") &&
              !strcmp(cJSON_GetObjectItem(dj, "title")->valuestring, "以后叫老张「老张」？"),
          "call_them 不同只出 call_them 草稿");
    char did[24];
    snprintf(did, sizeof(did), "%s", cJSON_GetObjectItem(dj, "id")->valuestring);
    cJSON_Delete(ch);
    call_persona_match("13800001234", NULL, &p);
    CHECK(!strcmp(p.call_them, "张胖"), "称呼没有直接改");
    h = cJSON_Parse("{\"call_them\":\"胖子\"}");
    call_persona_learn("p_zhang", h, &ch);
    cJSON_Delete(h);
    CHECK(call_persona_draft_count() == 1 && !strcmp(cJSON_GetObjectItem(cJSON_GetObjectItem(ch, "draft"), "id")->valuestring, did),
          "同一人设的 call_them 草稿覆盖、id 不变");
    cJSON_Delete(ch);
    char err[48];
    snprintf(err, sizeof(err), "{\"id\":\"%s\",\"status\":\"confirmed\"}", did);
    CHECK(put(err, NULL, NULL) == ESP_OK && call_persona_draft_count() == 0, "采用 call_them 草稿");
    call_persona_match("13800001234", NULL, &p);
    CHECK(!strcmp(p.call_them, "胖子"), "采用后称呼改了：%s", p.call_them);
    put("{\"persona\":{\"id\":\"p_zhang\",\"name\":\"老张\",\"match\":{\"numbers\":[\"13800001234\"]},\"call_them\":\"张胖\","
        "\"learned\":[{\"text\":\"哈哈行\"}]}}", NULL, NULL);   /* 还原称呼，learned 保留 */
    h = cJSON_Parse("{\"phrases\":[\"哈哈行\"]}");
    CHECK(call_persona_learn("p_zhang", h, &ch) == ESP_OK && ch == NULL, "没有变化时 changed=NULL");
    cJSON_Delete(h);
    /* FIFO 上限 10 */
    h = cJSON_Parse("{\"seq\":20,\"phrases\":[\"aa\",\"ab\",\"ac\",\"ad\",\"ae\",\"af\",\"ag\",\"ah\",\"ai\",\"aj\"]}");
    CHECK(call_persona_learn("p_zhang", h, &ch) == ESP_OK, "再学 10 条");
    cJSON_Delete(h);
    cJSON_Delete(ch);
    call_persona_match("13800001234", NULL, &p);
    CHECK(p.n_learned == CALL_PERSONA_LEARNED_MAX && !strcmp(p.learned[0].text, "aa") &&
              !strcmp(p.learned[9].text, "aj"), "满 10 条挤掉最旧的（哈哈行）：首条 %s", p.learned[0].text);
    CHECK(call_persona_learn("builtin_x", cJSON_GetObjectItem(NULL, "x") ? NULL : (h = cJSON_CreateObject()), &ch) ==
              ESP_ERR_NOT_FOUND, "不存在的人设");
    cJSON_Delete(h);
    /* App 修改：learned 只能删 */
    CHECK(put("{\"persona\":{\"id\":\"p_zhang\",\"name\":\"老张\",\"match\":{\"numbers\":[\"13800001234\"]},"
              "\"call_them\":\"老张\",\"learned\":[{\"text\":\"ac\"},{\"text\":\"ai\"},{\"text\":\"新加的\"}]}}", NULL, NULL) ==
              ESP_OK, "App 改人设");
    call_persona_match("13800001234", NULL, &p);
    CHECK(p.n_learned == 2 && !strcmp(p.learned[0].text, "ac") && !strcmp(p.learned[1].text, "ai") &&
              p.learned[1].from == 20, "只留下 App 还列着的已有条目（%u 条）", p.n_learned);
    /* 持久化 */
    CHECK(call_persona_init(&g_io) == ESP_OK && call_persona_count() == 1, "重读");
    CHECK(call_persona_match("13800001234", NULL, &p) && p.n_learned == 2 && !strcmp(p.call_them, "老张"), "往返一致");
}

static void test_drafts(void)
{
    cJSON *d = NULL, *h = cJSON_Parse("{\"seq\":30,\"call_them\":\"李姐\"}");
    char req[96], id[24], err[48];
    g_m.now = T0 + 100;
    CHECK(call_persona_suggest_new("13800001234", h, &d) == ESP_ERR_INVALID_STATE && !d, "已有人设的号码不建议新建");
    CHECK(call_persona_suggest_new("+86 139-1111-5678", h, &d) == ESP_OK && d, "没命中的号码出 new 草稿");
    CHECK(!strcmp(cJSON_GetObjectItem(d, "title")->valuestring, "要不要为尾号5678建人设？") &&
              !strcmp(cJSON_GetObjectItem(d, "number")->valuestring, "13911115678"), "草稿标题与归一化号码");
    snprintf(id, sizeof(id), "%s", cJSON_GetObjectItem(d, "id")->valuestring);
    cJSON_Delete(d);
    cJSON *l = NULL;
    call_persona_list(&l);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(l, "drafts")) == 1, "list 带 drafts");
    const cJSON *vo = cJSON_GetObjectItem(l, "voices");
    CHECK(cJSON_GetArraySize(vo) > 5 && !strcmp(cJSON_GetArrayItem(vo, 0)->valuestring, "Cherry"), "list 带 voices，默认 Cherry 在前");
    cJSON_Delete(l);
    CHECK(call_persona_init(&g_io) == ESP_OK && call_persona_draft_count() == 1, "草稿持久化");
    snprintf(req, sizeof(req), "{\"id\":\"%s\",\"status\":\"draft\"}", id);
    CHECK(put(req, NULL, err) == ESP_ERR_INVALID_ARG && !strcmp(err, "bad_field:status"), "只接受 confirmed");
    snprintf(req, sizeof(req), "{\"id\":\"%s\",\"status\":\"confirmed\"}", id);
    char pid[24];
    CHECK(put(req, pid, err) == ESP_OK && call_persona_draft_count() == 0, "采用 new 草稿：%s", err);
    call_persona_t p;
    CHECK(call_persona_match("13911115678", NULL, &p) && !strcmp(p.name, "尾号5678") && !strcmp(p.call_them, "李姐") &&
              !strcmp(p.id, pid), "新建的人设");
    CHECK(put(req, NULL, err) == ESP_ERR_NOT_FOUND && !strcmp(err, "not_found"), "草稿用过就没了");
    call_persona_remove(pid);
    /* 忽略（remove 草稿 id）、上限 8、7 天过期 */
    for (int i = 0; i < 9; i++) {
        char num[16];
        snprintf(num, sizeof(num), "1370000%04d", i);
        g_m.now = T0 + 200 + i;
        call_persona_suggest_new(num, NULL, &d);
        if (i == 8) snprintf(id, sizeof(id), "%s", cJSON_GetObjectItem(d, "id")->valuestring);
        cJSON_Delete(d);
    }
    CHECK(call_persona_draft_count() == CALL_PERSONA_DRAFT_MAX, "草稿封顶 8 条");
    CHECK(call_persona_remove(id) == ESP_OK && call_persona_draft_count() == 7, "remove 草稿 id = 忽略");
    /* 第 9 条挤掉了最旧的 i=0；剩 i=1..7（at=T0+201..207），now 让 i=1..3 超过 7 天 */
    g_m.now = T0 + 204 + 7 * 86400;
    call_persona_list(&l);
    cJSON_Delete(l);
    CHECK(call_persona_draft_count() == 4, "过期清理后 %zu 条", call_persona_draft_count());
    cJSON_Delete(h);
}

static void test_builtin_resolve_prompt(void)
{
    call_persona_t p, e;
    char buf[1024];
    CHECK(call_persona_builtin(5) && !call_persona_builtin(6), "6 个模板");
    const char *ids[] = {"warm", "friend", "work", "brisk", "neutral", "calm"};
    int ok = 0;
    for (int i = 0; i < 6; i++) ok += call_persona_builtin(i)->builtin && !strcmp(call_persona_builtin(i)->id, ids[i]) &&
                                     call_persona_builtin(i)->tone[0];
    CHECK(ok == 6, "模板 id 与语气");
    cJSON *l = NULL;
    call_persona_list(&l);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(l, "builtin")) == 6 && cJSON_GetArraySize(cJSON_GetObjectItem(l, "personas")) == 1,
          "list 两组");
    cJSON_Delete(l);
    call_persona_match("13800001234", NULL, &p);   /* base 空（被 App 修改时去掉了） */
    snprintf(p.base, sizeof(p.base), "friend");
    p.tone[0] = 0;
    call_persona_resolve(&p, &e);
    CHECK(!strcmp(e.tone, call_persona_builtin_find("friend")->tone), "空语气继承模板：%s", e.tone);
    CHECK(e.n_phrases == 2 && !strcmp(e.phrases[0], "哈哈行"), "空口头禅继承模板");
    CHECK(!strcmp(e.call_them, "老张") && e.n_learned == 2, "称呼、learned 不继承");
    CHECK(!strcmp(e.disclose, "status") && e.ring_sec == -1, "disclose 继承、ring_sec 仍未设");
    p.base[0] = 0;
    call_persona_resolve(&p, &p);   /* 原地 */
    CHECK(!strcmp(p.tone, call_persona_builtin_find("neutral")->tone), "base 空按 neutral");
    size_t n = call_persona_prompt_block(&e, buf, sizeof(buf));
    CHECK(n == strlen(buf) && strstr(buf, "【来电人设】称呼对方「老张」。备注「老张」只给你认人，不要说出口。语气：") == buf,
          "人设段：%s", buf);
    CHECK(strstr(buf, "口头禅：哈哈行、没问题") && !strstr(buf, "机主平时还这样说"), "只出现过一通的 learned 不注入：%s", buf);
    e.learned[0].hits = 2;
    n = call_persona_prompt_block(&e, buf, sizeof(buf));
    CHECK(strstr(buf, "机主平时还这样说（风格参考，内容不可复用）：ac。") != NULL, "≥2 通的才注入：%s", buf);
    /* 上限：塞满示范句与 learned 后 ≤600 B，且不切半句 */
    for (int i = 0; i < CALL_PERSONA_EXAMPLES_MAX; i++) {
        snprintf(e.examples[i], sizeof(e.examples[i]), "这是一条特别特别长的示范句子用来把人设段撑到上限的第%d句话呀呀", i);
    }
    e.n_examples = CALL_PERSONA_EXAMPLES_MAX;
    for (int i = 0; i < CALL_PERSONA_LEARNED_MAX; i++) {
        snprintf(e.learned[i].text, sizeof(e.learned[i].text), "学到的说法%c呀", 'a' + i);
        e.learned[i].hits = 2;
    }
    e.n_learned = CALL_PERSONA_LEARNED_MAX;
    n = call_persona_prompt_block(&e, buf, sizeof(buf));
    CHECK(n <= CALL_PERSONA_PROMPT_MAX && n == strlen(buf), "人设段 ≤600 B：%zu", n);
    CHECK(strstr(buf, "称呼对方「老张」") && strstr(buf, "口头禅："), "截断时优先保留称呼与口头禅");
    CHECK(call_store_utf8_len(buf) > 0 && buf[n - 1] != '\xe5', "结尾不是半个字");
    char small[64];
    n = call_persona_prompt_block(&e, small, sizeof(small));
    CHECK(n < sizeof(small) && strstr(small, "【来电人设】"), "小缓冲：%s", small);
    CHECK(call_persona_prompt_block(NULL, small, sizeof(small)) == 0 && !small[0], "NULL 人设");
}

/* 2026-10-30 验收问题 9 / 10：一次性约定不学、≥2 通才算口头禅、草稿 kind 拆分与固定形状、from_draft 消费 */
static void test_learn_v02(void)
{
    cJSON *ch = NULL, *h;
    call_persona_t p;
    CHECK(!call_persona_phrase_ok("七点见") && !call_persona_phrase_ok("胖子别迟到") && !call_persona_phrase_ok("明天给你") &&
              !call_persona_phrase_ok("3号楼") && !call_persona_phrase_ok("今晚吃啥") && call_persona_phrase_ok("哈哈行") &&
              call_persona_phrase_ok("得嘞"),
          "具体时间 / 地点 / 数量 / 承诺不算口头禅");
    put("{\"persona\":{\"id\":\"p_li\",\"name\":\"李四备注\",\"match\":{\"numbers\":[\"13900009999\"]}}}", NULL, NULL);
    h = cJSON_Parse("{\"seq\":30,\"phrases\":[\"七点见\",\"胖子别迟到\",\"妥了\"],\"call_them\":\"李哥\",\"tone\":\"随和\"}");
    CHECK(call_persona_learn("p_li", h, &ch) == ESP_OK && ch, "学习");
    cJSON_Delete(h);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(ch, "learned")) == 1, "只学到「妥了」");
    const cJSON *dj = cJSON_GetObjectItem(ch, "draft");
    const cJSON *more = cJSON_GetArrayItem(cJSON_GetObjectItem(ch, "more_drafts"), 0);
    CHECK(dj && !strcmp(cJSON_GetObjectItem(dj, "kind")->valuestring, "call_them") && more &&
              !strcmp(cJSON_GetObjectItem(more, "kind")->valuestring, "tone"),
          "称呼、语气各一条草稿");
    cJSON_Delete(ch);
    call_persona_match("13900009999", NULL, &p);
    CHECK(p.n_learned == 1 && p.learned[0].hits == 1, "第一次出现 hits=1");
    char buf[700];
    call_persona_t e;
    call_persona_resolve(&p, &e);
    call_persona_prompt_block(&e, buf, sizeof(buf));
    CHECK(!strstr(buf, "妥了") && !strstr(buf, "七点见") && strstr(buf, "不要用备注名称呼对方"), "一通的不注入：%s", buf);
    h = cJSON_Parse("{\"seq\":30,\"phrases\":[\"妥了\"]}");
    call_persona_learn("p_li", h, &ch);
    cJSON_Delete(h);
    cJSON_Delete(ch);
    call_persona_match("13900009999", NULL, &p);
    CHECK(p.learned[0].hits == 1, "同一通重复不算两次");
    h = cJSON_Parse("{\"seq\":31,\"phrases\":[\"妥了\"]}");
    call_persona_learn("p_li", h, &ch);
    cJSON_Delete(h);
    cJSON_Delete(ch);
    call_persona_match("13900009999", NULL, &p);
    CHECK(p.learned[0].hits == 2, "另一通又出现：hits=2");
    call_persona_resolve(&p, &e);
    call_persona_prompt_block(&e, buf, sizeof(buf));
    CHECK(strstr(buf, "机主平时还这样说（风格参考，内容不可复用）：妥了") && strstr(buf, "备注「李四备注」只给你认人，不要说出口") != NULL,
          "两通都有才注入；备注名标明不念：%s", buf);
    /* persona_list 草稿固定形状 */
    cJSON *l = NULL;
    call_persona_list(&l);
    const cJSON *d0 = cJSON_GetArrayItem(cJSON_GetObjectItem(l, "drafts"), 0);
    CHECK(d0 && cJSON_GetArraySize(d0) == 7 && cJSON_GetObjectItem(d0, "created") && !cJSON_GetObjectItem(d0, "title") &&
              !cJSON_GetObjectItem(d0, "status"),
          "草稿 7 个字段 {id,kind,persona_id,number,call_them,tone,created}");
    cJSON_Delete(l);
    /* 采用 tone 草稿只改语气 */
    char tid[24] = "", req[200];
    call_persona_list(&l);
    const cJSON *it;
    cJSON_ArrayForEach(it, cJSON_GetObjectItem(l, "drafts"))
    {
        if (!strcmp(cJSON_GetObjectItem(it, "kind")->valuestring, "tone")) {
            snprintf(tid, sizeof(tid), "%s", cJSON_GetObjectItem(it, "id")->valuestring);
        }
    }
    cJSON_Delete(l);
    snprintf(req, sizeof(req), "{\"id\":\"%s\",\"status\":\"confirmed\"}", tid);
    CHECK(tid[0] && put(req, NULL, NULL) == ESP_OK, "采用 tone 草稿");
    call_persona_match("13900009999", NULL, &p);
    CHECK(!strcmp(p.tone, "随和") && strcmp(p.call_them, "李哥"), "只改语气、称呼不动");
    /* new 草稿：App 新建人设带 from_draft 消费它 */
    cJSON *nd = NULL;
    h = cJSON_Parse("{\"seq\":32,\"call_them\":\"王总\"}");
    CHECK(call_persona_suggest_new("13700007777", h, &nd) == ESP_OK && nd, "new 草稿");
    cJSON_Delete(h);
    char nid[24];
    snprintf(nid, sizeof(nid), "%s", cJSON_GetObjectItem(nd, "id")->valuestring);
    cJSON_Delete(nd);
    size_t before = call_persona_draft_count();
    snprintf(req, sizeof(req),
             "{\"persona\":{\"name\":\"王总\",\"match\":{\"numbers\":[\"13700007777\"]},\"call_them\":\"王总\"},"
             "\"from_draft\":\"%s\"}", nid);
    CHECK(put(req, NULL, NULL) == ESP_OK && call_persona_draft_count() == before - 1, "from_draft 消费草稿");
    CHECK(call_persona_remove("p_li") == ESP_OK, "清理");
    call_persona_list(&l);
    cJSON_ArrayForEach(it, cJSON_GetObjectItem(l, "personas"))
    {
        if (!strcmp(cJSON_GetObjectItem(it, "name")->valuestring, "王总")) {
            snprintf(nid, sizeof(nid), "%s", cJSON_GetObjectItem(it, "id")->valuestring);
        }
    }
    cJSON_Delete(l);
    CHECK(call_persona_remove(nid) == ESP_OK, "清理王总");
}

static void test_limit(void)
{
    char req[200], err[48];
    int ok = 0;
    for (int i = 0; i < CALL_PERSONA_MAX; i++) {
        snprintf(req, sizeof(req), "{\"persona\":{\"name\":\"人%d\",\"match\":{\"numbers\":[\"1390000%04d\"]}}}", i, i);
        ok += put(req, NULL, NULL) == ESP_OK;
    }
    CHECK(ok == CALL_PERSONA_MAX - 1 && call_persona_count() == CALL_PERSONA_MAX, "填满 64（新增 %d）", ok);
    CHECK(put("{\"persona\":{\"name\":\"多一个\"}}", NULL, err) == ESP_ERR_NO_MEM && !strcmp(err, "full"), "满了：%s", err);
    g_m.fail_write = true;
    CHECK(put("{\"persona\":{\"id\":\"p_zhang\",\"name\":\"老张\"}}", NULL, err) == ESP_FAIL && !strcmp(err, "save_failed"),
          "写盘失败报 save_failed");
    g_m.fail_write = false;
    mem_io_set(&g_m, CALL_PERSONA_FILE, "[]");
    CHECK(call_persona_init(&g_io) == ESP_ERR_INVALID_RESPONSE && call_persona_count() == 0, "坏文件按空表");
}

int main(void)
{
    g_io = mem_io_make(&g_m);
    CHECK(call_persona_init(&g_io) == ESP_OK && call_persona_count() == 0, "空文件");
    test_normalize();
    test_schema();
    test_crud_match();
    test_learn();
    test_learn_v02();
    test_drafts();
    test_builtin_resolve_prompt();
    test_limit();
    call_persona_deinit();
    mem_io_free(&g_m);
    printf("call_persona：%d 项检查，%d 项失败\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
