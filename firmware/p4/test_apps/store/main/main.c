/*
 * 存储测试工程。顺序跑完所有项目，中间自己重启 5 次（断电恢复、续传、试运行、回退、确认）。
 * 走到第几步记在 NVS 里，跑完清掉，再复位就重新来一遍。最后一行是 STORE-ALL-PASS 或 STORE-FAIL。
 * 会清空小数据（绑定、密钥、设置），改写 c6img、assets 和另一个应用槽；录音盘没有文件系统时会格式化，有的话两个盘都只动 _t 目录。
 */
#include "bsp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "plat_crypto.h"
#include "plat_http.h"
#include "plat_jobs.h"
#include "plat_kv.h"
#include "plat_ota.h"
#include "plat_store.h"
#include "t.h"

int t_fails;
static QueueHandle_t s_q;

static int post(void *u, const pn_ev_t *ev) { return xQueueSend(s_q, ev, 0) == pdTRUE ? PN_OK : PN_E_AGAIN; }

bool t_pump(uint32_t ms)               /* 主任务扮演核心：收一个事件 */
{
    static pn_ev_t ev;
    if (xQueueReceive(s_q, &ev, pdMS_TO_TICKS(ms)) != pdTRUE) return false;
    if (ev.type == PN_EV_JOB_DONE) ev.u.job.done(ev.u.job.arg);
    return true;
}

typedef struct { void (*fn)(void *); void *arg; bool over; } job_t;
static void j_work(void *a) { job_t *j = a; j->fn(j->arg); }
static void j_done(void *a) { ((job_t *)a)->over = true; }

static void run(const char *name, pn_lane_t lane, void (*fn)(void *), void *arg)
{
    int f0 = t_fails;
    int64_t t0 = plat_now_ms();
    static job_t j;
    j = (job_t){ fn, arg, false };
    printf("== %s\n", name);
    T_EQ(plat_jobs_submit(NULL, lane, j_work, j_done, &j), PN_OK);
    while (!j.over) t_pump(1000);
    printf("== %s：%s，%lld ms\n", name, t_fails == f0 ? "过" : "没过", (long long)(plat_now_ms() - t0));
}

static void verdict(void) { if (t_fails) printf("STORE-FAIL %d\n", t_fails); else printf("STORE-ALL-PASS\n"); }

static void step_set(uint32_t n, uint32_t fails) { uint32_t v[2] = { n, fails }; plat_kv_port()->set(NULL, "t_step", v, sizeof v); }

static void lanes(void)
{
    static const char *const LN[PN_LANE_COUNT] = { "SD", "DATA", "CPU", "NET", "DIAG" };
    for (int i = 0; i < PN_LANE_COUNT; i++) {
        plat_jobs_stat_t s;
        plat_jobs_stats((pn_lane_t)i, &s);
        if (s.book.done) printf("   线程 %s：做完 %lu 件，最久 %lu ms，栈剩 %lu\n", LN[i], (unsigned long)s.book.done, (unsigned long)s.book.max_run_ms, (unsigned long)s.stack_free);
    }
}

static __attribute__((noreturn)) void restart(uint32_t next)
{
    lanes();
    step_set(next, (uint32_t)t_fails);
    printf("-- 重启，接着做第 %lu 步\n", (unsigned long)next);
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(50));
#if T_EMU
    esp_restart();                         /* 没人拉着的键在仿真器里读出来是按下，bsp_reboot() 会改成关机 */
#else
    bsp_reboot("存储测试");
#endif
}

void app_main(void)
{
#if !T_EMU                                 /* 仿真器里没有电池，它会当成没电，直接关机 */
    bsp_early_run();
#endif
    s_q = xQueueCreate(8, sizeof(pn_ev_t));
    plat_set_post(post, NULL);
    int64_t t0 = plat_now_ms();
    ESP_ERROR_CHECK(plat_kv_init());
    ESP_ERROR_CHECK(plat_crypto_init());
    ESP_ERROR_CHECK(plat_store_init());
    ESP_ERROR_CHECK(plat_jobs_init());
    ESP_ERROR_CHECK(plat_http_init());
    ESP_ERROR_CHECK(plat_ota_init());
    int64_t t1 = plat_now_ms();
#if T_NET
    T(t_net_up());
    run("HTTP", PN_LANE_NET, t_http, NULL);
    verdict();
    return;
#endif

    uint32_t v[2] = { 0, 0 };
    size_t n = sizeof v;
    plat_kv_port()->get(NULL, "t_step", v, &n);
    t_fails = (int)v[1];
    const char *slot = esp_ota_get_running_partition()->label;
    bool trial = plat_ota_port()->on_trial(NULL);
    printf("-- 第 %lu 步，跑在 %s%s，初始化 %lld ms，内部内存剩 %u，最大一块 %u\n", (unsigned long)v[0], slot, trial ? "（试运行）" : "", (long long)(t1 - t0),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));

    switch (v[0]) {
    case 0:
        t_jobs();
        run("小数据", PN_LANE_DATA, t_kv, NULL);
        run("密码学", PN_LANE_CPU, t_crypto, NULL);
        run("数据区文件", PN_LANE_DATA, t_fs, (void *)PN_VOL_DATA);
        run("录音盘文件", PN_LANE_SD, t_fs, (void *)PN_VOL_SD);
        run("录音盘速度", PN_LANE_SD, t_sd_speed, NULL);
        run("录音盘假故障", PN_LANE_SD, t_sd_fault, NULL);
        run("录音盘写满", PN_LANE_SD, t_sd_full, NULL);
        run("升级写一半", PN_LANE_CPU, t_ota_half, NULL);
        run("写一半断电", PN_LANE_SD, t_crash_make, NULL);
        restart(1);
    case 1:
        run("断电后检查", PN_LANE_SD, t_crash_check, NULL);
        run("升级续传", PN_LANE_CPU, t_ota_rest, NULL);
        run("抄到另一个槽", PN_LANE_CPU, t_ota_self, NULL);
        restart(2);
    case 2:
        T(!strcmp(slot, "ota_1")); T(trial);
        run("试运行中", PN_LANE_CPU, t_ota_trial, NULL);
        restart(3);                        /* 不确认就重启，引导应该退回去 */
    case 3:
        T(!strcmp(slot, "ota_0")); T(!trial);
        run("再抄一次", PN_LANE_CPU, t_ota_self, NULL);
        restart(4);
    case 4:
        T(!strcmp(slot, "ota_1")); T(trial);
        T_EQ(plat_ota_port()->confirm(NULL), PN_OK);
        T(!plat_ota_port()->on_trial(NULL));
        restart(5);
    case 5:
        T(!strcmp(slot, "ota_1")); T(!trial);
    }

    step_set(0, 0);
    verdict();
}
