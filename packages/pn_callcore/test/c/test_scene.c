/* 常备指令：由旧仓库 call_scene/test_host/test_call_scene.c 移植到 call_book 的操作上。
 * 和旧测试不一样的三处：①「偏好里带楼层」不再原样注入，整句挪去地址；② 索引行给偏好、不给名字；
 * ③ 意图确认后还要对方报出平台名或单号才给地址（判断在会话里，这里测 call_scene_peer_named）。
 * 写盘失败回滚在 Dart 的 CallBook 测试里。 */
#include "book_util.h"
#include "call_addr.h"

static int drafts(void)
{
    int n = 0;
    for (int i = 0; i < B->scenes.n; i++) {
        n += B->scenes.v[i].st == CALL_SCENE_DRAFT;
    }
    return n;
}

static const call_scene_t *get(const char *id)
{
    int i = call_scene_find(&B->scenes, id);
    static const call_scene_t none;
    return i < 0 ? &none : &B->scenes.v[i];
}

static const call_scene_t *match(const char *intent, const char *first) { return call_scene_match(&B->scenes, intent, first); }

static void test_schema(void)
{
    CHECK(!op("scene_put", "\"scene\":{\"intent\":\"天气\",\"instruction\":\"x\"}") && !strcmp(ERR, "bad_field:intent"), "坏意图：%s", ERR);
    CHECK(!op("scene_put", "\"scene\":{\"intent\":\"delivery\"}") && !strcmp(ERR, "bad_field:instruction"), "缺指令：%s", ERR);
    CHECK(!op("scene_put", "\"scene\":{\"intent\":\"delivery\",\"instruction\":7}") && !strcmp(ERR, "bad_field:instruction"), "指令非字符串：%s", ERR);
    char big[1024] = "\"scene\":{\"intent\":\"delivery\",\"instruction\":\"";
    for (int i = 0; i < 121; i++) {
        strcat(big, "放");
    }
    strcat(big, "\"}");
    CHECK(!op("scene_put", big) && !strcmp(ERR, "too_long:instruction"), "指令超长：%s", ERR);
    char far[1200] = "\"scene\":{\"intent\":\"delivery\",\"instruction\":\"x\",\"preference\":\"放南山路88号门口\",\"address\":\"";
    for (int i = 0; i < 241; i++) {
        strcat(far, "路");
    }
    strcat(far, "\"}");
    CHECK(!op("scene_put", far) && !strcmp(ERR, "too_long:address"), "偏好里有地址，并过去以后超长：%s", ERR);
    CHECK(!op("scene_put", "\"scene\":{\"intent\":\"delivery\",\"instruction\":\"x\",\"keywords\":[\"1\",\"2\",\"3\",\"4\",\"5\",\"6\",\"7\",\"8\",\"9\"]}") &&
              !strcmp(ERR, "too_long:keywords"),
          "关键词超 8 个：%s", ERR);
    CHECK(!op("scene_put", "\"scene\":{\"id\":\"a b\",\"intent\":\"delivery\",\"instruction\":\"x\"}") && !strcmp(ERR, "bad_field:id"), "id 含空格：%s", ERR);
    CHECK(!op("scene_put", "\"scene\":{\"intent\":\"delivery\",\"instruction\":\"x\",\"source\":{\"by\":\"hack\"}}") && !strcmp(ERR, "bad_field:source.by"),
          "source.by 不认识：%s", ERR);
    CHECK(!op("scene_put", "\"scene\":{\"intent\":\"delivery\",\"instruction\":\"x\",\"status\":\"on\"}") && !strcmp(ERR, "bad_field:status"), "status：%s", ERR);
    CHECK(!op("scene_put", "") && !strcmp(ERR, "bad_field:scene"), "空请求：%s", ERR);
    CHECK(B->scenes.n == 0, "校验失败不入表");
}

static void test_crud_and_persist(void)
{
    CHECK(op("scene_put", "\"scene\":{\"intent\":\"快递外卖\",\"name\":\"外卖放门口\",\"keywords\":[\"外卖\",\"美团\",\"外卖\"],"
                          "\"instruction\":\"放门口就行，不用敲门\",\"say_example\":\"放门口就行，谢谢啊\"}"),
          "新建：%s", ERR);
    CHECK(!strcmp(ID, "s1"), "自动 id=%s", ID);
    CHECK(op("scene_put", "\"scene\":{\"intent\":\"express\",\"instruction\":\"快递不放丰巢，放楼下货架\",\"keywords\":[\"快递\",\"丰巢\"]}") && !strcmp(ID, "s2"),
          "第二条 id=%s", ID);
    const call_scene_t *s = match("delivery", "你好，美团外卖");
    CHECK(s && !strcmp(s->id, "s1") && !strcmp(s->name, "外卖放门口") && s->n_keywords == 2, "关键词命中 s1，关键词去重");
    s = match("快递外卖", "丰巢快递到了");
    CHECK(s && !strcmp(s->id, "s2") && !strcmp(s->name, "快递不放丰巢，放楼下"), "中文意图命中 s2；没名字取指令开头 10 个字：%s", s ? s->name : "");
    CHECK(!match("sales", "你好") && !match("天气", "你好") && !match(NULL, "你好"), "别的意图不命中");
    /* 外卖 / 快递分开存，对话里是一类「快递外卖」，两边都候选，第一句的说法定先后（哪怕关键词命中更少） */
    s = match("快递外卖", "您好，顺丰的");
    CHECK(s && !strcmp(s->id, "s2"), "顺丰 → 快递");
    s = match("快递外卖", "饿了么送餐");
    CHECK(s && !strcmp(s->id, "s1"), "饿了么 → 外卖");
    s = match("express", "您的外卖到了");
    CHECK(s && !strcmp(s->id, "s1"), "按 express 查也是两类候选");
    CHECK(!strcmp(call_scene_code("快递"), "express") && !strcmp(call_scene_code("外卖"), "delivery") && !strcmp(call_scene_label("express"), "快递") &&
              !strcmp(call_scene_label("x"), "其他") && !strcmp(call_scene_label(NULL), "其他"),
          "代码与中文名");
    /* 修改保留使用统计 */
    NOW = T0 + 100;
    CHECK(op("scene_used", "\"id\":\"s1\"") && !op("scene_used", "\"id\":\"zz\"") && !strcmp(ERR, "not_found"), "用过一次");
    CHECK(op("scene_put", "\"scene\":{\"id\":\"s1\",\"intent\":\"delivery\",\"name\":\"外卖\",\"instruction\":\"放门口\",\"uses\":99}"), "整条修改");
    CHECK(get("s1")->uses == 1 && get("s1")->last_used == T0 + 100 && !strcmp(get("s1")->name, "外卖") && !strcmp(get("s1")->by, "app") &&
              get("s1")->learned_at == T0,
          "修改后统计和来源保留、不听入参的：uses=%u", (unsigned)get("s1")->uses);
    s = match("delivery", "喂");
    CHECK(s && !strcmp(s->id, "s1"), "都没命中关键词：最近用过的优先");
    NOW = T0 + 200;
    op("scene_used", "\"id\":\"s2\"");
    s = match("delivery", "喂");
    CHECK(s && !strcmp(s->id, "s2"), "s2 更近用过");
    reload();
    CHECK(B->scenes.n == 2 && get("s1")->uses == 1 && !strcmp(get("s2")->preference, "快递不放丰巢，放楼下货架"), "存盘往返");
    CHECK(op("scene_remove", "\"id\":\"s2\"") && !op("scene_remove", "\"id\":\"s2\"") && !strcmp(ERR, "not_found"), "删除 / 再删");
    CHECK(!op("scene_put", "\"id\":\"zz\",\"status\":\"confirmed\"") && !strcmp(ERR, "not_found"), "采用不存在的草稿：%s", ERR);
    CHECK(!op("scene_put", "\"id\":\"s1\",\"status\":\"maybe\"") && !strcmp(ERR, "bad_field:status"), "状态不认识");
}

/* App 上一条规则只有「遇到什么、怎么说、开没开」 */
static void test_rules(void)
{
    static const char *const k[][2] = {{"快递到了", "express"}, {"外卖", "delivery"}, {"推销贷款", "sales"}, {"骗子", "scam"}, {"客户来电", "work"},
                                       {"同学聚会", "friend"}, {"房东", "other"}};
    fresh();
    while (B->scenes.n) {
        char b[40];
        snprintf(b, sizeof(b), "\"id\":\"%s\"", B->scenes.v[0].id);
        op("scene_remove", b);
    }
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        char b[200];
        snprintf(b, sizeof(b), "\"scene\":{\"name\":\"%s\",\"keywords\":[\"%s\"],\"instruction\":\"知道了\"}", k[i][0], k[i][0]);
        op("scene_put", b);
        CHECK(B->scenes.n == (int)i + 1 && !strcmp(B->scenes.v[call_scene_find(&B->scenes, ID)].intent, k[i][1]), "%s → %s", k[i][0], k[i][1]);
    }
    const call_scene_t *s = call_scene_match(&B->scenes, "other", "我是房东，房租该交了");
    CHECK(s && !strcmp(s->name, "房东"), "其他类按关键词");
    s = call_scene_match(&B->scenes, "friend", "我是你房东");
    CHECK(s && !strcmp(s->name, "房东"), "模型判成亲友也找得到");
    s = call_scene_match(&B->scenes, "friend", "晚上吃饭");
    CHECK(s && !strcmp(s->name, "同学聚会"), "没提房东就不是它");
    s = call_scene_match(&B->scenes, "scam", "我是你房东");
    CHECK(s && strcmp(s->name, "房东"), "判成诈骗的不拿它应付");
    char b[60];
    snprintf(b, sizeof(b), "\"id\":\"%s\",\"status\":\"off\"", call_scene_match(&B->scenes, "work", NULL)->id);
    CHECK(op("scene_put", b) && !call_scene_match(&B->scenes, "work", NULL), "关掉的不用");
    char idx[600];
    call_scene_index(&B->scenes, idx, sizeof(idx));
    CHECK(!strstr(idx, "工作"), "索引里也没有：%s", idx);
    NOW += 30 * 86400;
    reload();
    CHECK(B->scenes.n == 7 && op("scene_put", b), "关掉的不会像草稿那样过期");
    strcpy(strstr(b, "off"), "confirmed\"");
    CHECK(op("scene_put", b) && call_scene_match(&B->scenes, "work", NULL), "再打开");
}

static void test_drafts(void)
{
    NOW = T0;
    fresh();
    CHECK(op("scene_draft", "\"scene\":{\"intent\":\"delivery\",\"name\":\"外卖放门口\",\"instruction\":\"放门口，别敲门\",\"source\":{\"call_id\":\"c12\"}}") &&
              !strcmp(ID, "s1"),
          "抽取草稿");
    CHECK(!match("delivery", "外卖"), "草稿不参与匹配");
    CHECK(op("scene_draft", "\"scene\":{\"intent\":\"delivery\",\"name\":\"外卖放门口\",\"instruction\":\"另一种说法\"}") && !strcmp(ID, "s1") && B->scenes.n == 1,
          "同意图同名不重复建");
    CHECK(op("scene_put", "\"id\":\"s1\",\"status\":\"confirmed\""), "采用草稿");
    CHECK(match("delivery", "外卖") && !strcmp(get("s1")->call_id, "c12") && !strcmp(get("s1")->by, "extract"), "采用后生效，来源还在");
    char b[200];
    for (int i = 0; i < 9; i++) {
        NOW = T0 + 10 + i;
        snprintf(b, sizeof(b), "\"scene\":{\"intent\":\"work\",\"name\":\"会%d\",\"instruction\":\"指令%d\"}", i, i);
        CHECK(op("scene_draft", b), "草稿 %d", i);
    }
    CHECK(B->scenes.n == 9 && drafts() == 8, "草稿封顶 8 条（共 %d，草稿 %d）", B->scenes.n, drafts());
    char *t = call_book_json(B);
    CHECK(!strstr(t, "\"会0\"") && strstr(t, "\"会8\""), "挤掉最旧的草稿");
    CHECK(strstr(t, "\"status\":\"confirmed\"") < strstr(t, "\"status\":\"draft\""), "已采用在前");
    free(t);
    CHECK(!op("scene_put", "\"scene\":{\"intent\":\"work\",\"instruction\":\"手动草稿\",\"status\":\"draft\"}") && !strcmp(ERR, "drafts_full"),
          "手动建草稿不挤：%s", ERR);
    CHECK(!op("scene_put", "\"id\":\"s1\",\"status\":\"draft\"") && !strcmp(ERR, "drafts_full"), "退回草稿也要有位置：%s", ERR);
    /* 会1..会4 超 7 天，会5..会8 没到（learned_at = T0+15..18） */
    NOW = T0 + 10 + 7 * 86400 + 5;
    op("scene_used", "\"id\":\"s1\"");
    CHECK(B->scenes.n == 5 && drafts() == 4, "过期草稿清掉后剩 %d 条（草稿 %d）", B->scenes.n, drafts());
    NOW = T0 + 30 + 7 * 86400;
    reload();
    CHECK(B->scenes.n == 1 && match("delivery", NULL), "读回来时也清；已采用的不过期");
    for (int i = 0; i < 31; i++) {
        snprintf(b, sizeof(b), "\"scene\":{\"intent\":\"other\",\"instruction\":\"条%d\"}", i);
        op("scene_put", b);
    }
    CHECK(!op("scene_put", "\"scene\":{\"intent\":\"other\",\"instruction\":\"第33条\"}") && !strcmp(ERR, "full") && B->scenes.n == CALL_SCENE_MAX,
          "满 32 条：%s", ERR);
    CHECK(!op("scene_draft", "\"scene\":{\"intent\":\"work\",\"instruction\":\"又一条\"}") && !strcmp(ERR, "full"), "全是已采用的，草稿也进不来：%s", ERR);
}

static call_scene_t scene(const char *json)
{
    call_scene_t s;
    ca_err_t e;
    cJSON *j = J(json);
    CHECK(call_scene_parse(j, &s, false, &e), "解析：%s", json);
    cJSON_Delete(j);
    return s;
}

static void test_prompt(void)
{
    char buf[2048];
    call_scene_index(&B->scenes, buf, sizeof(buf));
    CHECK(!strncmp(buf, "已有常备指令：外卖（放门口，别敲门）", strlen("已有常备指令：外卖（放门口，别敲门）")), "用过的排前、给偏好：%s", buf);
    CHECK(ca_count_sub(buf, "；") == 5, "索引最多 6 条：%s", buf);
    fresh();
    op("scene_put", "\"scene\":{\"intent\":\"delivery\",\"name\":\"外卖\",\"instruction\":\"放门口就行不用敲门也别打电话谢谢外卖小哥辛苦了下雨天慢点骑注意安全\"}");
    call_scene_index(&B->scenes, buf, sizeof(buf));
    CHECK(strstr(buf, "放门口就行") && !strstr(buf, "注意安全"), "每条截到 30 字：%s", buf);
    char small[40];
    call_scene_index(&B->scenes, small, sizeof(small));
    CHECK(strlen(small) < sizeof(small) && ca_u8_count(small) > 0, "小缓冲不切半个字：%s", small);
    fresh();
    call_scene_index(&B->scenes, buf, sizeof(buf));
    CHECK(!buf[0], "没有常备指令时索引为空");

    call_scene_t s = scene("{\"name\":\"外卖放门口\",\"intent\":\"delivery\",\"instruction\":\"我在品味小厨对面，进门右转上4楼，放门口就行，不用敲门，也别打电话\","
                           "\"preference\":\"放门口就行，不用敲门，也别打电话\",\"address\":\"品味小厨对面，进门右转上4楼\",\"say_example\":\"放门口就行，不用敲门，谢谢啊\"}");
    size_t n = call_scene_block(&s, true, buf, sizeof(buf));
    CHECK(n == strlen(buf) && strstr(buf, "【常备指令·外卖放门口】放门口就行，不用敲门，也别打电话；地址：品味小厨对面，进门右转上4楼。可以这样说：「放门口就行，不用敲门，谢谢啊」。"
                                          "对方是外卖时直接按此答复并道别，不要再问放哪。") == buf,
          "给地址的一段：%s", buf);
    call_scene_block(&s, false, buf, sizeof(buf));
    CHECK(strstr(buf, "【常备指令·外卖】放门口就行，不用敲门，也别打电话。可以这样说：「放门口就行，不用敲门，谢谢啊」。") == buf && !strstr(buf, "4楼") &&
              !strstr(buf, "品味小厨"),
          "没弄清对方是谁：只有偏好：%s", buf);
    n = call_scene_block(&s, true, small, sizeof(small));
    CHECK(n == strlen(small) && n < sizeof(small) && ca_u8_count(small) > 0, "截断不越界、不切半个字：%zu", n);
    s = scene("{\"intent\":\"work\",\"instruction\":\"会议都改天！\"}");
    call_scene_block(&s, false, buf, sizeof(buf));
    CHECK(strstr(buf, "【常备指令·工作】会议都改天！对方是工作时直接按此答复并道别，不要再重复追问这件事。") == buf, "自带句末标点不再补：%s", buf);
}

/* 旧问题 3：地址能从「偏好」绕进没弄清对方是谁时的提示词 */
static void test_address(void)
{
    char b[2048];
    CHECK(call_addr_has("我在品味小厨对面，进门右转上4楼") && !call_addr_has("放门口就行，不用敲门"), "地址判断");
    CHECK(call_addr_has("放3号柜") && call_addr_has("碧桂园小区东门") && !call_addr_has("别放丰巢"), "门牌 / 小区 / 偏好");
    CHECK(!call_addr_has("放楼下货架上就行") && call_addr_has("送到五楼") && call_addr_has("2号楼"), "单独的「楼下」是偏好；五楼 / 2号楼 是地址");
    /* 调研 04 §4.2 的四行实跑结果 */
    static const char *const leak[] = {"放星河苑保安亭", "放西门保安亭旁边", "送到万达三楼", "放楼下货架不用上4楼", "送到科技园", "老地方放着"};
    for (size_t i = 0; i < sizeof(leak) / sizeof(leak[0]); i++) {
        char j[400];
        snprintf(j, sizeof(j), "{\"name\":\"外卖\",\"intent\":\"delivery\",\"instruction\":\"%s\",\"preference\":\"%s\"}", leak[i], leak[i]);
        call_scene_t s = scene(j);
        CHECK(!s.preference[0] && !strcmp(s.address, leak[i]), "偏好里有地址，挪过去：%s", s.preference);
        CHECK(call_scene_block(&s, false, b, sizeof(b)) == 0 && !b[0], "没弄清对方是谁：一个字都不给：%s", b);
        CHECK(call_scene_block(&s, true, b, sizeof(b)) && strstr(b, leak[i]), "弄清了才给：%s", b);
    }
    call_scene_t s = scene("{\"intent\":\"delivery\",\"instruction\":\"x\",\"preference\":\"放门口\",\"address\":\"学院路30号\"}");
    CHECK(call_scene_block(&s, false, b, sizeof(b)) && strstr(b, "放门口") && !strstr(b, "学院路"), "分开写的只给偏好：%s", b);
    s = scene("{\"intent\":\"delivery\",\"instruction\":\"x\",\"preference\":\"送到五楼\",\"address\":\"学院路30号\"}");
    CHECK(!s.preference[0] && !strcmp(s.address, "学院路30号，送到五楼"), "两处地址拼起来：%s", s.address);
    /* 只写了一整句、没分字段：有地址就整句算地址 */
    s = scene("{\"intent\":\"delivery\",\"instruction\":\"品味小厨，二楼，放楼下货架\"}");
    CHECK(!s.preference[0] && call_scene_block(&s, false, b, sizeof(b)) == 0, "整句含地址：不按小句剥，怕剩下店名");
    s = scene("{\"intent\":\"delivery\",\"instruction\":\"放门口，不用敲门\"}");
    CHECK(!strcmp(s.preference, "放门口，不用敲门") && !s.address[0], "整句没地址：就是偏好");
    /* 名字、示范句里的地址：词表认不出的店名，跟已知地址对得上也不给 */
    s = scene("{\"intent\":\"delivery\",\"name\":\"送到5栋\",\"instruction\":\"x\",\"preference\":\"放门口\",\"address\":\"品味小厨二楼\",\"say_example\":\"到品味小厨那边放门口\"}");
    call_scene_block(&s, false, b, sizeof(b));
    CHECK(strstr(b, "放门口") && !strstr(b, "5栋") && !strstr(b, "品味小厨"), "名字和示范句不漏：%s", b);
    call_scene_block(&s, true, b, sizeof(b));
    CHECK(strstr(b, "5栋") && strstr(b, "到品味小厨那边放门口"), "弄清了都给：%s", b);
    fresh();
    op("scene_put", "\"scene\":{\"name\":\"送到5栋\",\"intent\":\"express\",\"instruction\":\"放门口\",\"preference\":\"放门口\",\"address\":\"5栋2单元\"}");
    op("scene_put", "\"scene\":{\"name\":\"星河湾\",\"intent\":\"delivery\",\"instruction\":\"星河湾，送到二楼\"}");
    call_scene_index(&B->scenes, b, sizeof(b));
    CHECK(strstr(b, "快递（放门口）") && !strstr(b, "5栋") && !strstr(b, "星河湾"), "索引不带名字、不带地址：%s", b);
    reload();
    const call_scene_t *x = match("express", "快递");
    CHECK(x && !strcmp(x->preference, "放门口") && !strcmp(x->address, "5栋2单元"), "分字段存盘往返");
    /* 报了平台名或单号才给地址 */
    CHECK(call_scene_peer_named("你好，美团外卖") && call_scene_peer_named("尾号8872的件") && call_scene_peer_named("取件码幺二三四"), "报了");
    CHECK(!call_scene_peer_named("您好，您的快递到了") && !call_scene_peer_named("我在12楼") && !call_scene_peer_named("") && !call_scene_peer_named(NULL), "没报");
}

int main(void)
{
    fresh();
    test_schema();
    test_crud_and_persist();
    test_drafts();
    test_prompt();
    test_address();
    test_rules();
    call_book_free(B);
    return DONE("call_scene");
}
