/*
 * 电话助手设置编解码宿主测试（call_settings_codec.c）：见 tools/backclip/host_tests.sh 的 call_settings 行。
 */
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "call_companion.h"

static int g_fail, g_n;
#define CHECK(cond, ...) do { g_n++; if (!(cond)) { g_fail++; printf("FAIL %s:%d ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

static esp_err_t apply(const char *patch, call_settings_t *s, const char **err)
{
    cJSON *j = cJSON_Parse(patch);
    esp_err_t e = call_settings_apply_json(j, s, err);
    cJSON_Delete(j);
    return e;
}

/* 第 3 轮 N9：超时与完成同时发生——两个线程各 CAS 一次，恰好一方拥有并释放；ASan 下反复跑查释放后访问 */
typedef struct {
    atomic_int state;
    atomic_int given;   /* 模拟 xSemaphoreGive */
    unsigned id;
    char op[16];
} fake_work_t;

static atomic_int g_frees, g_worker_owned, g_handler_owned;
static int g_spin_w, g_spin_h;

static void spin(int n)
{
    for (volatile int i = 0; i < n; i++) {
    }
}

static void *worker(void *arg)
{
    fake_work_t *w = arg;
    spin(g_spin_w);
    if (call_lan_handoff_complete(&w->state)) {
        atomic_store(&w->given, 1);   /* 交回 handler；此后不再碰 w */
        return NULL;
    }
    unsigned id = w->id;   /* handler 已放弃：本线程拥有，推 op_done 后释放 */
    (void)id;
    atomic_fetch_add(&g_worker_owned, 1);
    atomic_fetch_add(&g_frees, 1);
    free(w);
    return NULL;
}

static void *handler(void *arg)
{
    fake_work_t *w = arg;
    spin(g_spin_h);
    char op[16];
    snprintf(op, sizeof(op), "%s", w->op);   /* 交出前拷好回包字段 */
    unsigned id = w->id;
    (void)id;
    if (call_lan_handoff_abandon(&w->state)) {
        return NULL;   /* 工作任务接管：不再碰 w */
    }
    while (!atomic_load(&w->given)) {
        sched_yield();
    }
    atomic_fetch_add(&g_handler_owned, 1);
    atomic_fetch_add(&g_frees, 1);
    free(w);
    return NULL;
}

static void test_handoff_race(void)
{
    const int N = 3000;
    for (int i = 0; i < N; i++) {
        fake_work_t *w = calloc(1, sizeof(*w));
        atomic_init(&w->state, CALL_LAN_OP_WAITING);
        w->id = (unsigned)i;
        snprintf(w->op, sizeof(w->op), "scene_put");
        g_spin_w = rand() % 2000;
        g_spin_h = rand() % 2000;
        pthread_t a, b;
        pthread_create(&a, NULL, worker, w);
        pthread_create(&b, NULL, handler, w);
        pthread_join(a, NULL);
        pthread_join(b, NULL);
    }
    CHECK(atomic_load(&g_frees) == N, "每单恰好释放一次：%d / %d", atomic_load(&g_frees), N);
    CHECK(atomic_load(&g_worker_owned) > 0 && atomic_load(&g_handler_owned) > 0,
          "两种先后都跑到（工作任务接管 %d、handler 收回 %d）", atomic_load(&g_worker_owned),
          atomic_load(&g_handler_owned));
    atomic_int st;
    atomic_init(&st, CALL_LAN_OP_WAITING);
    CHECK(call_lan_handoff_complete(&st) && !call_lan_handoff_abandon(&st), "先完成：handler 放弃失败、照常回包");
    atomic_init(&st, CALL_LAN_OP_WAITING);
    CHECK(call_lan_handoff_abandon(&st) && !call_lan_handoff_complete(&st), "先超时：工作任务接管");
}

/* 默认音色（10-30）：读写往返、空串 = 用背夹默认、非法名拒绝且不改原值 */
static void test_voice(void)
{
    call_settings_t st;
    call_settings_defaults(&st);
    CHECK(st.voice[0] == '\0', "默认没有音色");
    const char *err = NULL;
    cJSON *p = cJSON_Parse("{\"voice\":\"Dylan\"}");
    CHECK(call_settings_apply_json(p, &st, &err) == ESP_OK && !strcmp(st.voice, "Dylan"), "写入 Dylan");
    cJSON_Delete(p);
    cJSON *j = call_settings_to_json(&st);
    const cJSON *v = cJSON_GetObjectItem(j, "voice");
    CHECK(cJSON_IsString(v) && !strcmp(v->valuestring, "Dylan"), "读回带 voice");
    cJSON_Delete(j);
    p = cJSON_Parse("{\"voice\":\"bad voice!\"}");
    CHECK(call_settings_apply_json(p, &st, &err) == ESP_ERR_INVALID_ARG && err && !strcmp(err, "bad_field:voice") &&
              !strcmp(st.voice, "Dylan"), "非法名拒绝且不改原值");
    cJSON_Delete(p);
    p = cJSON_Parse("{\"voice\":\"\"}");
    CHECK(call_settings_apply_json(p, &st, &err) == ESP_OK && st.voice[0] == '\0', "空串清除");
    cJSON_Delete(p);
}

int main(void)
{
    test_voice();
    test_handoff_race();
    call_settings_t s;
    const char *err;
    call_settings_defaults(&s);
    CHECK(!strcmp(s.sales_mode, "probe") && s.sales_max_turns == 6 && s.typed_wait_s == 15 && s.learn_my_calls &&
              !strcmp(s.mode, "auto") && !s.interests[0], "默认值");
    CHECK(apply("{\"sales_mode\":\"block\",\"interests\":\"我关心：宽带、保险\"}", &s, &err) == ESP_OK &&
              !strcmp(s.sales_mode, "block") && !strcmp(s.interests, "我关心：宽带、保险") && s.sales_max_turns == 6,
          "部分更新只改给出的字段");
    CHECK(apply("{\"sales_max_turns\":13}", &s, &err) == ESP_ERR_INVALID_ARG && !strcmp(err, "bad_field:sales_max_turns"),
          "轮数越界");
    CHECK(apply("{\"sales_max_turns\":2.5}", &s, &err) == ESP_ERR_INVALID_ARG, "轮数非整数");
    CHECK(apply("{\"typed_wait_s\":4}", &s, &err) == ESP_ERR_INVALID_ARG, "等待过短");
    CHECK(apply("{\"mode\":\"typed\",\"typed_wait_s\":30,\"learn_my_calls\":false}", &s, &err) == ESP_OK &&
              !strcmp(s.mode, "typed") && s.typed_wait_s == 30 && !s.learn_my_calls, "三项一起改");
    CHECK(apply("{\"mode\":\"robot\",\"sales_mode\":\"probe\"}", &s, &err) == ESP_ERR_INVALID_ARG &&
              !strcmp(s.sales_mode, "block"), "有一项错整体不改");
    CHECK(apply("{\"learn_my_calls\":1}", &s, &err) == ESP_ERR_INVALID_ARG, "布尔要真布尔");
    char big[600] = "{\"interests\":\"";
    for (int i = 0; i < 121; i++) strcat(big, "字");
    strcat(big, "\"}");
    CHECK(apply(big, &s, &err) == ESP_ERR_INVALID_ARG && !strcmp(err, "too_long:interests"), "关心超 120 字");
    big[strlen(big) - 5] = 0;   /* 去掉一个字 = 120 字 */
    strcat(big, "\"}");
    CHECK(apply(big, &s, &err) == ESP_OK && strlen(s.interests) == 360, "120 字正好放下（%zu 字节）", strlen(s.interests));
    CHECK(apply("[1]", &s, &err) == ESP_ERR_INVALID_ARG, "非对象");
    cJSON *j = call_settings_to_json(&s);
    call_settings_t r;
    call_settings_defaults(&r);
    CHECK(call_settings_apply_json(j, &r, &err) == ESP_OK && !memcmp(&r, &s, sizeof(r)), "to_json 往返一致");
    cJSON_Delete(j);
    printf("call_settings：%d 项检查，%d 项失败\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
