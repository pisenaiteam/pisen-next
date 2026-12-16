/*
 * main.c —— 把 C6 烧起来，顺便把 plat_c6flash 从头到尾走一遍。第一块板上的 C6 是空片，就用它。
 *
 *   像主工程那样每 2 秒问一次该不该救，直到 C6 报到（空片会自己烧好；固件没坏、只是链路不通的不动它，会说「问题不在固件」）
 *   → 自检那样对一次话 → 再烧一遍，应用不用重写 → C6 好着的时候自动救不动手
 *   → 像升级那样把暂存区重写一遍，引导件还在
 * 每一步打一行「[过]」或「[没过]」，最后打 C6FLASH-DONE。
 */
#include <stdio.h>
#include <string.h>
#include "bsp.h"
#include "esp_event.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "plat_c6flash.h"
#include "plat_crypto.h"
#include "plat_kv.h"
#include "plat_ota.h"
#include "plat_radio.h"
#include "plat_store.h"

#define C6_MAX 0x1E0000                 /* c6img 里给应用的那一段，后面是引导件 */

static int s_pass, s_fail;
#define OK(cond, fmt, ...) do { const bool ok_ = (cond); ok_ ? s_pass++ : s_fail++; \
    printf("[%s] " fmt "\n", ok_ ? "过" : "没过", ##__VA_ARGS__); } while (0)

static void on_pct(void *u, int pct)
{
    if (pct % 10 == 0) printf("  %d%%\n", pct);
}

static bool up_within(uint32_t ms)
{
    plat_radio_info_t r;
    for (const int64_t end = plat_now_ms() + ms; plat_radio_info(&r), !r.rl.up;) {
        if (plat_now_ms() > end) return false;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return true;
}

static void t_rescue(void)
{
    const plat_c6flash_ask_t ask = { .ext = true, .pct = -1 };
    plat_c6flash_state_t s;
    const int64_t t0 = plat_now_ms();
    if (!up_within(5000)) {
        printf("  C6 没起来，等着看该不该救\n");
        do {
            vTaskDelay(pdMS_TO_TICKS(2000));
            plat_c6flash_auto(&ask, on_pct, NULL);
            plat_c6flash_state(&s);
        } while (s.st == PLAT_C6F_IDLE && !up_within(0) && plat_now_ms() - t0 < 240000);
        const bool burned = s.st == PLAT_C6F_DONE && s.used, intact = s.st == PLAT_C6F_FAIL && s.err == PN_E_STATE && s.over && !s.wrote;
        OK(s.by_itself && (burned || intact), "自动救：%s。暂存的是 %s，烧过 %d 次，写了 %lu 字节，%lu bps，%lu ms", s.why, s.ver,
           s.used, (unsigned long)s.wrote, (unsigned long)s.bps, (unsigned long)s.ms);
    }
    const bool up = up_within(60000);
    plat_radio_info_t r;
    plat_radio_info(&r);
    OK(up, "C6 报到：%s，开机后 %lld ms", r.rl.fw, (long long)(plat_now_ms() - t0));
}

static void t_probe(void)
{
    plat_c6flash_chip_t c;
    const int64_t t0 = plat_now_ms();
    const int rc = plat_c6flash_probe(&c, 3500);
    const int64_t ms = plat_now_ms() - t0;
    OK(!rc && ms < 4000, "自检 c6.dl：%d，芯片 v%d.%d，%02x:%02x:%02x:%02x:%02x:%02x，来回 %lld ms", rc, c.rev / 100, c.rev % 100, c.mac[0], c.mac[1],
       c.mac[2], c.mac[3], c.mac[4], c.mac[5], (long long)ms);
}

/* 同一版再烧一遍：只擦 otadata 那 8 KB（C6 启动时自己往里记过一条），应用不重写 */
static void t_again(const char *when)
{
    plat_c6flash_state_t s;
    const int rc = plat_c6flash_run(NULL, NULL);
    plat_c6flash_state(&s);
    OK(!rc && s.st == PLAT_C6F_DONE && s.wrote == 0x2000 && s.pct == 100, "%s再烧一遍：%s，写了 %lu 字节，%lu ms", when, s.why, (unsigned long)s.wrote, (unsigned long)s.ms);
    OK(up_within(20000), "C6 又回来了");
}

static void t_leave_alone(void)
{
    const plat_c6flash_ask_t ask = { .ext = true, .pct = 100 };
    const int64_t t0 = plat_now_ms();
    const int rc = plat_c6flash_auto(&ask, NULL, NULL);
    OK(rc == PN_E_STATE && up_within(0) && plat_now_ms() - t0 < 100, "C6 好着，自动救不动手：%d", rc);
}

/* 升级 C6 时 plat_ota 会重写 c6img。后面的引导件要留着，不然下回就救不了 */
static void t_ota_keeps_kit(void)
{
    const pn_ota_port_t *o = plat_ota_port();
    const pn_crypto_port_t *c = plat_crypto_port();
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, NULL);
    uint8_t *img = plat_psram(C6_MAX), sha[32];
    uint32_t off = 0;
    OK(o->begin(NULL, 2, C6_MAX + 1, &off) == PN_E_TOOBIG, "比应用槽大的包不收");
    bool ok = img && esp_partition_read(p, 0, img, C6_MAX) == ESP_OK;
    void *h = c->sha256_new(NULL);
    ok = ok && h && !c->sha256_add(NULL, h, img, C6_MAX) && !c->sha256_end(NULL, h, sha);
    ok = ok && !o->begin(NULL, 2, C6_MAX, &off) && !off;
    for (; ok && off < C6_MAX; off += 8192) ok = !o->write(NULL, off, img + off, 8192);
    OK(ok && !o->finish(NULL, sha), "像升级那样把应用区写满");
    o->abort(NULL);
    plat_free(img);
    t_again("写满以后");
}

static void all(void *main_task)
{
    t_rescue();
    t_probe();
    t_again("");
    t_leave_alone();
    t_ota_keeps_kit();
    printf("C6FLASH-DONE 过 %d 没过 %d；工人线程的栈最少剩 %u / %d 字节\n", s_pass, s_fail, (unsigned)uxTaskGetStackHighWaterMark(NULL), PLAT_T_CPU_STACK);
    vTaskDelete(NULL);
}

void app_main(void)
{
#if !T_EMU                              /* 仿真器没有电池和 ADC，开机判定会当成没电 */
    bsp_early_run();
#endif
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        e = nvs_flash_init();
    }
    ESP_ERROR_CHECK(e);
#if !T_EMU
    bsp_gate_start();
    bsp_gate_wait();
    ESP_ERROR_CHECK_WITHOUT_ABORT(bsp_init());
#endif
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(plat_kv_init());         /* plat_ota 把断点记在这里 */
    ESP_ERROR_CHECK(plat_crypto_init());
    ESP_ERROR_CHECK(plat_store_init());
    ESP_ERROR_CHECK(plat_ota_init());
    ESP_ERROR_CHECK(plat_radio_init());
    ESP_ERROR_CHECK(plat_c6flash_init());
    /* 和主工程的 CPU 工人线程一样的栈和优先级 */
    xTaskCreatePinnedToCore(all, "cpu", PLAT_T_CPU_STACK, NULL, PLAT_T_CPU_PRIO, NULL, PLAT_T_CPU_CORE);
}
