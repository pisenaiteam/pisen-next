/*
 * 场景存储宿主测试（call_scene.c + call_store_util.c，内存 io）：
 *   见 tools/backclip/host_tests.sh 的 call_scene 行（ASan + UBSan）。
 * 覆盖：schema 校验、字段上限、id 生成、状态采用、条数与草稿上限、草稿 7 天过期、匹配优先级、
 *       索引行与常备指令段的长度、持久化往返、草稿去重。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "call_scene.h"
#include "call_addr.h"
#include "../../call_store/test_host/mem_io.h"

static int g_fail, g_n;
#define CHECK(cond, ...) do { g_n++; if (!(cond)) { g_fail++; printf("FAIL %s:%d ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

#define T0 1793000000LL

static mem_io_t g_m;
static call_store_io_t g_io;

static cJSON *J(const char *text)
{
    cJSON *j = cJSON_Parse(text);
    if (!j) {
        printf("测试 JSON 写错了：%s\n", text);
        exit(2);
    }
    return j;
}

/* put 一次，返回错误码，err 拷出 error 字段，id 拷出新 id */
static esp_err_t put(const char *req, char *id, char *err)
{
    cJSON *r = J(req), *out = NULL;
    esp_err_t e = call_scene_put(r, &out);
    if (id) id[0] = 0;
    if (err) err[0] = 0;
    const cJSON *sc = cJSON_GetObjectItem(out, "scene");
    if (id && sc) snprintf(id, 16, "%s", cJSON_GetObjectItem(sc, "id")->valuestring);
    const cJSON *er = cJSON_GetObjectItem(out, "error");
    if (err && cJSON_IsString(er)) snprintf(err, 48, "%s", er->valuestring);
    cJSON_Delete(r);
    cJSON_Delete(out);
    return e;
}

static esp_err_t draft(const char *req, char *id, bool *dup)
{
    cJSON *r = J(req), *out = NULL;
    esp_err_t e = call_scene_add_draft(r, &out);
    const cJSON *sc = cJSON_GetObjectItem(out, "scene");
    if (id) id[0] = 0;
    if (id && sc) snprintf(id, 16, "%s", cJSON_GetObjectItem(sc, "id")->valuestring);
    if (dup) *dup = cJSON_IsTrue(cJSON_GetObjectItem(out, "dup"));
    cJSON_Delete(r);
    cJSON_Delete(out);
    return e;
}

static void test_schema(void)
{
    char id[16], err[48];
    CHECK(put("{\"scene\":{\"schema\":\"backclip.scene/9\",\"intent\":\"delivery\",\"instruction\":\"x\"}}", id, err) ==
              ESP_ERR_INVALID_ARG && !strcmp(err, "bad_schema"), "错 schema：%s", err);
    CHECK(put("{\"scene\":{\"intent\":\"天气\",\"instruction\":\"x\"}}", id, err) == ESP_ERR_INVALID_ARG &&
              !strcmp(err, "bad_field:intent"), "坏意图：%s", err);
    CHECK(put("{\"scene\":{\"intent\":\"delivery\"}}", id, err) == ESP_ERR_INVALID_ARG &&
              !strcmp(err, "bad_field:instruction"), "缺指令：%s", err);
    CHECK(put("{\"scene\":{\"intent\":\"delivery\",\"instruction\":7}}", id, err) == ESP_ERR_INVALID_ARG &&
              !strcmp(err, "bad_field:instruction"), "指令非字符串：%s", err);
    /* 121 个汉字 */
    char big[1024] = "{\"scene\":{\"intent\":\"delivery\",\"instruction\":\"";
    for (int i = 0; i < 121; i++) strcat(big, "放");
    strcat(big, "\"}}");
    CHECK(put(big, id, err) == ESP_ERR_INVALID_ARG && !strcmp(err, "too_long:instruction"), "指令超长：%s", err);
    CHECK(put("{\"scene\":{\"intent\":\"delivery\",\"instruction\":\"x\",\"keywords\":[\"1\",\"2\",\"3\",\"4\",\"5\",\"6\",\"7\",\"8\",\"9\"]}}",
              id, err) == ESP_ERR_INVALID_ARG && !strcmp(err, "too_long:keywords"), "关键词超 8 个：%s", err);
    CHECK(put("{\"scene\":{\"id\":\"a b\",\"intent\":\"delivery\",\"instruction\":\"x\"}}", id, err) == ESP_ERR_INVALID_ARG &&
              !strcmp(err, "bad_field:id"), "id 含空格：%s", err);
    CHECK(put("{\"scene\":{\"intent\":\"delivery\",\"instruction\":\"x\",\"source\":{\"by\":\"hack\"}}}", id, err) ==
              ESP_ERR_INVALID_ARG, "source.by 不认识");
    CHECK(put("{}", id, err) == ESP_ERR_INVALID_ARG && !strcmp(err, "bad_field:scene"), "空请求：%s", err);
    CHECK(call_scene_count(NULL) == 0, "校验失败不入表");
}

static void test_crud_and_persist(void)
{
    char id[16], err[48];
    CHECK(put("{\"scene\":{\"schema\":\"backclip.scene/0.1\",\"intent\":\"快递外卖\",\"name\":\"外卖放门口\","
              "\"keywords\":[\"外卖\",\"美团\",\"外卖\"],\"instruction\":\"放门口就行，不用敲门\",\"say_example\":\"放门口就行，谢谢啊\"}}",
              id, err) == ESP_OK, "新建：%s", err);
    CHECK(!strcmp(id, "s1"), "自动 id=%s", id);
    CHECK(put("{\"scene\":{\"intent\":\"express\",\"instruction\":\"快递不放丰巢，放楼下货架\",\"keywords\":[\"快递\",\"丰巢\"]}}",
              id, err) == ESP_OK && !strcmp(id, "s2"), "第二条 id=%s", id);
    call_scene_t s;
    CHECK(call_scene_match("delivery", "你好，美团外卖", &s) && !strcmp(s.id, "s1"), "关键词命中 s1");
    CHECK(!strcmp(s.name, "外卖放门口") && s.n_keywords == 2, "关键词去重：%u", s.n_keywords);
    CHECK(call_scene_match("快递外卖", "丰巢快递到了", &s) && !strcmp(s.id, "s2"), "中文意图 + 两个关键词命中 s2");
    CHECK(!strncmp(s.name, "快递不放丰巢", strlen("快递不放丰巢")), "无名字时取指令开头：%s", s.name);
    CHECK(!call_scene_match("sales", "你好", NULL), "别的意图不命中");
    /* 外卖 / 快递分开存，固件「快递外卖」一类两边都候选，第一句的说法定先后（哪怕关键词命中更少） */
    CHECK(call_scene_match("快递外卖", "您好，顺丰的", &s) && !strcmp(s.id, "s2"), "顺丰 → 快递场景");
    CHECK(call_scene_match("快递外卖", "饿了么送餐", &s) && !strcmp(s.id, "s1"), "饿了么 → 外卖场景");
    CHECK(call_scene_match("express", "您的外卖到了", &s) && !strcmp(s.id, "s1"), "App 写 express 查询也两类候选");
    CHECK(!strcmp(call_scene_intent_code("快递"), "express") && !strcmp(call_scene_intent_code("外卖"), "delivery") &&
              !strcmp(call_scene_intent_label("express"), "快递"), "快递 / 外卖代码与中文名");
    /* 修改保留使用统计 */
    g_m.now = T0 + 100;
    CHECK(call_scene_mark_used("s1") == ESP_OK, "mark_used");
    CHECK(put("{\"scene\":{\"id\":\"s1\",\"intent\":\"delivery\",\"name\":\"外卖\",\"instruction\":\"放门口\"}}", id, err) ==
              ESP_OK, "整条修改");
    CHECK(call_scene_match("delivery", "外卖", &s) && s.uses == 1 && s.last_used == T0 + 100 && !strcmp(s.name, "外卖"),
          "修改后 uses=%u last_used 保留", s.uses);
    /* 关键词打平时按 last_used */
    CHECK(call_scene_match("delivery", "喂", &s) && !strcmp(s.id, "s1"), "都没命中关键词：最近用过的 s1 优先");
    g_m.now = T0 + 200;
    CHECK(call_scene_mark_used("s2") == ESP_OK, "mark s2");
    CHECK(call_scene_match("delivery", "喂", &s) && !strcmp(s.id, "s2"), "s2 更近用过");
    /* 持久化往返 */
    int w = g_m.writes;
    CHECK(w >= 4, "每次改动都写盘（%d）", w);
    CHECK(strstr(mem_io_get(&g_m, CALL_SCENE_FILE), "\"schema\":\"backclip.scene/0.1\"") != NULL, "文件带 schema");
    CHECK(call_scene_init(&g_io) == ESP_OK && call_scene_count(NULL) == 2, "重读后 2 条");
    CHECK(call_scene_match("delivery", "外卖", &s) && s.uses == 1, "重读后统计还在");
    CHECK(call_scene_remove("s2") == ESP_OK && call_scene_remove("s2") == ESP_ERR_NOT_FOUND, "删除 / 再删 not_found");
    CHECK(put("{\"id\":\"zz\",\"status\":\"confirmed\"}", id, err) == ESP_ERR_NOT_FOUND && !strcmp(err, "not_found"),
          "采用不存在的草稿：%s", err);
    /* 写盘失败要报出来 */
    g_m.fail_write = true;
    CHECK(put("{\"scene\":{\"intent\":\"work\",\"instruction\":\"会议改天\"}}", id, err) == ESP_FAIL &&
              !strcmp(err, "save_failed"), "写盘失败：%s", err);
    g_m.fail_write = false;
}

static void test_drafts(void)
{
    char id[16], err[48];
    bool dup;
    call_scene_t s;
    call_scene_deinit();
    mem_io_free(&g_m);
    g_m.now = T0;
    g_io = mem_io_make(&g_m);
    CHECK(call_scene_init(&g_io) == ESP_OK && call_scene_count(NULL) == 0, "空文件起");
    CHECK(draft("{\"intent\":\"delivery\",\"name\":\"外卖放门口\",\"instruction\":\"放门口，别敲门\",\"source\":{\"seq\":12}}",
                id, &dup) == ESP_OK && !dup, "抽取草稿");
    CHECK(!call_scene_match("delivery", "外卖", NULL), "草稿不参与匹配");
    CHECK(draft("{\"intent\":\"delivery\",\"name\":\"外卖放门口\",\"instruction\":\"另一种说法\"}", NULL, &dup) == ESP_OK && dup,
          "同意图同名不重复建");
    CHECK(put("{\"id\":\"s1\",\"status\":\"confirmed\"}", NULL, err) == ESP_OK, "采用草稿");
    CHECK(call_scene_match("delivery", "外卖", &s) && s.src_seq == 12 && !strcmp(s.src_by, "extract"),
          "采用后生效，来源 seq=%u by=%s", s.src_seq, s.src_by);
    /* 草稿上限 8：再加 9 条，最旧的被挤掉 */
    for (int i = 0; i < 9; i++) {
        char req[160];
        g_m.now = T0 + 10 + i;
        snprintf(req, sizeof(req), "{\"intent\":\"work\",\"name\":\"会%d\",\"instruction\":\"指令%d\"}", i, i);
        CHECK(draft(req, id, NULL) == ESP_OK, "草稿 %d", i);
    }
    size_t d = 0;
    CHECK(call_scene_count(&d) == 9 && d == 8, "草稿封顶 8 条（共 %zu，草稿 %zu）", call_scene_count(NULL), d);
    cJSON *l = NULL;
    call_scene_list(&l);
    char *txt = cJSON_PrintUnformatted(l);
    CHECK(strstr(txt, "\"会0\"") == NULL && strstr(txt, "\"会8\"") != NULL, "挤掉最旧的草稿");
    CHECK(strstr(txt, "\"status\":\"confirmed\"") < strstr(txt, "\"status\":\"draft\""), "列表已采用在前");
    cJSON_free(txt);
    cJSON_Delete(l);
    CHECK(put("{\"scene\":{\"intent\":\"work\",\"instruction\":\"手动草稿\",\"status\":\"draft\"}}", NULL, err) ==
              ESP_ERR_NO_MEM && !strcmp(err, "drafts_full"), "App 手动建草稿不挤：%s", err);
    /* 7 天过期 */
    g_m.now = T0 + 10 + 7 * 86400 + 5;   /* 会1..会4 超 7 天，会5..会8 没到（learned_at = T0+15..18） */
    call_scene_list(&l);
    cJSON_Delete(l);
    CHECK(call_scene_count(&d) == 5 && d == 4, "过期草稿清理后 %zu 条（草稿 %zu）", call_scene_count(NULL), d);
    g_m.now = T0 + 30 + 7 * 86400;
    CHECK(call_scene_init(&g_io) == ESP_OK && call_scene_count(&d) == 1 && d == 0, "重读时也清理：%zu", d);
    CHECK(call_scene_match("delivery", NULL, NULL), "已采用的不过期");
    /* 总数上限 32 */
    for (int i = 0; i < 31; i++) {
        char req[160];
        snprintf(req, sizeof(req), "{\"scene\":{\"intent\":\"other\",\"instruction\":\"条%d\"}}", i);
        put(req, NULL, NULL);
    }
    CHECK(put("{\"scene\":{\"intent\":\"other\",\"instruction\":\"第33条\"}}", NULL, err) == ESP_ERR_NO_MEM &&
              !strcmp(err, "full"), "满 32 条：%s", err);
    CHECK(call_scene_count(NULL) == CALL_SCENE_MAX, "共 32 条");
}

static void test_prompt(void)
{
    char buf[1024];
    size_t n = call_scene_index_line(buf, sizeof(buf));
    CHECK(n > 0 && !strncmp(buf, "已有常备指令：", strlen("已有常备指令：")), "索引行：%s", buf);
    /* ≤6 条：分号数 ≤5 */
    int semi = 0;
    for (const char *p = buf; (p = strstr(p, "；")); p += 3) semi++;
    CHECK(semi == 5, "索引 6 条（分号 %d）", semi);
    CHECK(strstr(buf, "外卖（外卖放门口）") != NULL, "用过的场景排前：%s", buf);
    /* 每条 ≤30 字：拿一条名字超长的（20 字）+ 中文意图 */
    call_scene_t s = {0};
    snprintf(s.name, sizeof(s.name), "外卖放门口");
    snprintf(s.intent, sizeof(s.intent), "delivery");
    snprintf(s.instruction, sizeof(s.instruction), "我在品味小厨对面，进门右转上4楼，放门口就行，不用敲门");
    snprintf(s.say_example, sizeof(s.say_example), "放门口就行，不用敲门，谢谢啊");
    n = call_scene_prompt_block(&s, buf, sizeof(buf));
    CHECK(strstr(buf, "【常备指令·外卖放门口】我在品味小厨对面") == buf && strstr(buf, "不要再问放哪。"), "常备指令段：%s", buf);
    CHECK(strstr(buf, "不用敲门。可以这样说：「放门口就行") != NULL, "补句号再接示范句");
    char small[40];
    n = call_scene_prompt_block(&s, small, sizeof(small));
    CHECK(n < sizeof(small) && strlen(small) == n && call_store_utf8_len(small) * 3 >= n - 3, "截断不越界、不切半个字：%zu", n);
    CHECK(call_scene_index_line(small, 4) <= 3, "小缓冲索引行");
    /* 空表 */
    call_scene_deinit();
    CHECK(call_scene_index_line(buf, sizeof(buf)) == 0 && buf[0] == 0, "没有场景时索引为空");
}

/* 2026-10-30 验收问题 7：地址门——猜测阶段只注入偏好部分，确认后整条；has_address 与规则取或 */
static void test_address(void)
{
    char b[512];
    CHECK(call_addr_has("我在品味小厨对面，进门右转上4楼") && !call_addr_has("放门口就行，不用敲门"), "地址判断");
    CHECK(call_addr_has("放3号柜") && call_addr_has("碧桂园小区东门") && !call_addr_has("别放丰巢"), "门牌 / 小区 / 偏好");
    CHECK(!call_addr_has("放楼下货架上就行") && call_addr_has("送到五楼") && call_addr_has("2号楼"),
          "单独的「楼下」是偏好；五楼 / 2号楼 是地址");
    call_scene_t s = {0};
    snprintf(s.name, sizeof(s.name), "外卖放门口");
    snprintf(s.intent, sizeof(s.intent), "delivery");
    snprintf(s.instruction, sizeof(s.instruction), "我在品味小厨对面，进门右转上4楼，放门口就行，不用敲门");
    snprintf(s.say_example, sizeof(s.say_example), "上4楼放门口就行");
    /* 第 2 轮 N5：旧数据（只有 instruction）且含地址：猜测阶段一律不注入；确认后整条 */
    s.has_address = true;
    size_t n = call_scene_prompt_block_ex(&s, false, b, sizeof(b));
    CHECK(n == 0 && b[0] == 0, "旧数据含地址：猜测阶段不注入");
    n = call_scene_prompt_block_ex(&s, true, b, sizeof(b));
    CHECK(strstr(b, "进门右转上4楼") && strstr(b, "上4楼放门口就行"), "确认后：整条含地址：%s", b);
    /* 分字段：偏好原样（不按关键词剥），地址只在确认后 */
    call_scene_t f = s;
    snprintf(f.instruction, sizeof(f.instruction), "放楼下货架不用上4楼");
    snprintf(f.preference, sizeof(f.preference), "放楼下货架不用上4楼");
    f.address[0] = 0;
    f.has_address = false;
    f.say_example[0] = 0;
    call_scene_prompt_block_ex(&f, false, b, sizeof(b));
    CHECK(strstr(b, "放楼下货架不用上4楼") != NULL, "「放楼下货架不用上4楼」偏好不丢：%s", b);
    call_scene_t g = s;
    snprintf(g.instruction, sizeof(g.instruction), "品味小厨，二楼，放楼下货架");
    g.preference[0] = g.address[0] = 0;
    g.say_example[0] = 0;
    g.has_address = call_addr_has(g.instruction);
    CHECK(g.has_address && call_scene_prompt_block_ex(&g, false, b, sizeof(b)) == 0 && !strstr(b, "品味小厨"),
          "旧数据「品味小厨，二楼，放楼下货架」：猜测阶段不含品味小厨");
    snprintf(g.preference, sizeof(g.preference), "放楼下货架");
    snprintf(g.address, sizeof(g.address), "品味小厨二楼");
    g.has_address = true;
    call_scene_prompt_block_ex(&g, false, b, sizeof(b));
    CHECK(strstr(b, "放楼下货架") && !strstr(b, "品味小厨") && !strstr(b, "二楼"), "分字段猜测阶段只有偏好：%s", b);
    call_scene_prompt_block_ex(&g, true, b, sizeof(b));
    CHECK(strstr(b, "放楼下货架；地址：品味小厨二楼") != NULL, "确认后加地址：%s", b);
    g.preference[0] = 0;
    CHECK(call_scene_prompt_block_ex(&g, false, b, sizeof(b)) == 0, "只有地址：猜测阶段不注入");
    snprintf(s.instruction, sizeof(s.instruction), "海淀区学院路30号");
    /* has_address：put / 草稿 JSON 往返 */
    call_scene_deinit();
    mem_io_set(&g_m, CALL_SCENE_FILE, "{\"schema\":\"backclip.scene/0.1\",\"scenes\":[]}");
    CHECK(call_scene_init(&g_io) == ESP_OK, "重新 init");
    char id[16], err[48];
    CHECK(put("{\"scene\":{\"name\":\"外卖\",\"intent\":\"delivery\",\"instruction\":\"放门口，不用敲门\"}}", id, err) == ESP_OK,
          "无地址场景");
    cJSON *l = NULL;
    call_scene_list(&l);
    const cJSON *it = cJSON_GetArrayItem(cJSON_GetObjectItem(l, "scenes"), 0);
    CHECK(cJSON_IsFalse(cJSON_GetObjectItem(it, "has_address")), "has_address=false");
    cJSON_Delete(l);
    CHECK(put("{\"scene\":{\"name\":\"外卖\",\"intent\":\"delivery\",\"instruction\":\"放门口\",\"has_address\":\"x\"}}",
              id, err) == ESP_ERR_INVALID_ARG && !strcmp(err, "bad_field:has_address"), "has_address 类型不对：%s", err);
    bool dup = false;
    CHECK(draft("{\"name\":\"外卖地址\",\"intent\":\"delivery\",\"instruction\":\"送到5栋2单元门口\",\"has_address\":false}",
                id, &dup) == ESP_OK, "含地址草稿");
    call_scene_list(&l);
    bool found = false;
    const cJSON *arr = cJSON_GetObjectItem(l, "scenes");
    cJSON_ArrayForEach(it, arr)
    {
        if (!strcmp(cJSON_GetObjectItem(it, "id")->valuestring, id)) {
            found = cJSON_IsTrue(cJSON_GetObjectItem(it, "has_address"));
        }
    }
    CHECK(found, "模型给 false、规则判有地址：取或为 true");
    cJSON_Delete(l);
    CHECK(put("{\"scene\":{\"name\":\"外卖分字段\",\"intent\":\"delivery\",\"instruction\":\"品味小厨二楼，放门口\","
              "\"preference\":\"放门口\",\"address\":\"品味小厨二楼\"}}", id, err) == ESP_OK, "分字段场景");
    call_scene_list(&l);
    found = false;
    cJSON_ArrayForEach(it, cJSON_GetObjectItem(l, "scenes"))
    {
        if (!strcmp(cJSON_GetObjectItem(it, "id")->valuestring, id)) {
            found = !strcmp(cJSON_GetObjectItem(it, "preference")->valuestring, "放门口") &&
                    !strcmp(cJSON_GetObjectItem(it, "address")->valuestring, "品味小厨二楼") &&
                    cJSON_IsTrue(cJSON_GetObjectItem(it, "has_address"));
        }
    }
    CHECK(found, "preference / address 往返，address 非空即 has_address");
    cJSON_Delete(l);
    /* 索引行里名字含地址的只给意图 */
    CHECK(put("{\"scene\":{\"name\":\"送到5栋\",\"intent\":\"express\",\"instruction\":\"放门口\"}}", id, err) == ESP_OK,
          "名字含地址");
    call_scene_index_line(b, sizeof(b));
    CHECK(!strstr(b, "5栋") && strstr(b, "快递"), "索引不带名字里的地址：%s", b);
    call_scene_deinit();
}

static void test_utf8(void)
{
    char b[8];
    CHECK(call_store_utf8_copy(b, sizeof(b), "放门口了", 10) == 2 && !strcmp(b, "放门"), "8 字节放两个汉字：%s", b);
    CHECK(call_store_utf8_len("a放b") == 3, "混合计数");
    CHECK(call_store_id_ok("s_1-x", 16) && !call_store_id_ok("", 16) && !call_store_id_ok("0123456789abcdef", 16),
          "id 校验");
}

int main(void)
{
    g_m.now = T0;
    g_io = mem_io_make(&g_m);
    CHECK(call_scene_init(&g_io) == ESP_OK, "init 空");
    test_schema();
    test_crud_and_persist();
    test_drafts();
    test_prompt();
    test_utf8();
    test_address();
    /* 坏文件按空表起 */
    mem_io_set(&g_m, CALL_SCENE_FILE, "{oops");
    CHECK(call_scene_init(&g_io) == ESP_ERR_INVALID_RESPONSE && call_scene_count(NULL) == 0, "坏文件按空表");
    call_scene_deinit();
    mem_io_free(&g_m);
    printf("call_scene：%d 项检查，%d 项失败\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
