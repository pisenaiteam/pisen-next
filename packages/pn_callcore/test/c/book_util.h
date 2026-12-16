/* 配置簿测试共用：发一个操作、取回 id 和错误码 */
#pragma once
#include "ca_json.h"
#include "call_book.h"
#include "ca_guard.h"
#include "check.h"

#define T0 1793000000LL
static call_book_t *B;
static int64_t NOW = T0;
static char ID[24], ERR[48];

static cJSON *J(const char *text)
{
    cJSON *j = cJSON_Parse(text);
    if (!j) {
        printf("测试 JSON 写错了：%s\n", text);
        exit(2);
    }
    return j;
}

/* 操作名 + 其余字段（不带花括号），返回 ok；ID = 回来的场景 / 人设 id，ERR = 错误码 */
static bool op(const char *name, const char *body)
{
    size_t cap = strlen(body) + 64;
    char *t = malloc(cap);
    snprintf(t, cap, "{\"op\":\"%s\"%s%s}", name, body[0] ? "," : "", body);
    cJSON *q = J(t), *r = call_book_op(B, q, NOW);
    const cJSON *sc = cJSON_GetObjectItem(r, "scene"), *pe = cJSON_GetObjectItem(r, "persona");
    ca_json_str(sc ? sc : pe, "id", ID, sizeof(ID));
    ca_json_str(r, "error", ERR, sizeof(ERR));
    bool ok = cJSON_IsTrue(cJSON_GetObjectItem(r, "ok"));
    CHECK(ok == !ERR[0], "ok 和 error 对不上：%s", t);
    cJSON_Delete(q);
    cJSON_Delete(r);
    free(t);
    return ok;
}

/* 换成空的一份（没有默认常备指令） */
static inline void fresh(void)
{
    call_book_free(B);
    B = call_book_new("{\"schema\":\"pisen.call/1\"}", NOW, NULL);
}

/* 存盘再读回来 */
static inline void reload(void)
{
    char *t = call_book_json(B);
    call_book_free(B);
    ca_err_t e;
    B = call_book_new(t, NOW, &e);
    CHECK(B != NULL && B->dropped == 0, "自己写的自己读不回来");
    free(t);
}
