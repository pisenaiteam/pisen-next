#include "plat_jobs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

typedef struct { void (*work)(void *); void (*done)(void *); void *arg; int64_t t_ms; } job_t;

typedef struct {
    const char *name; uint8_t prio, core; uint16_t stack;
    QueueHandle_t q; TaskHandle_t task; jobs_book_t book;
} lane_t;

static lane_t s_lane[PN_LANE_COUNT] = {
    [PN_LANE_SD]   = { "w_sd",   PLAT_T_SD_PRIO,   PLAT_T_SD_CORE,   PLAT_T_SD_STACK },
    [PN_LANE_DATA] = { "w_data", PLAT_T_DATA_PRIO, PLAT_T_DATA_CORE, PLAT_T_DATA_STACK },
    [PN_LANE_CPU]  = { "w_cpu",  PLAT_T_CPU_PRIO,  PLAT_T_CPU_CORE,  PLAT_T_CPU_STACK },
    [PN_LANE_NET]  = { "w_net",  PLAT_T_NET_PRIO,  PLAT_T_NET_CORE,  PLAT_T_NET_STACK },
    [PN_LANE_DIAG] = { "w_diag", PLAT_T_DIAG_PRIO, PLAT_T_DIAG_CORE, PLAT_T_DIAG_STACK },
};
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static void lane_task(void *arg)
{
    lane_t *l = arg;
    job_t j;
    for (;;) {
        xQueueReceive(l->q, &j, portMAX_DELAY);
        int64_t t = plat_now_ms();
        portENTER_CRITICAL(&s_mux); jobs_book_start(&l->book, j.t_ms, t); portEXIT_CRITICAL(&s_mux);
        if (j.work) j.work(j.arg);
        t = plat_now_ms();
        portENTER_CRITICAL(&s_mux); jobs_book_finish(&l->book, t); portEXIT_CRITICAL(&s_mux);
        if (!j.done) continue;
        pn_ev_t ev = { .type = PN_EV_JOB_DONE, .t_ms = t };
        ev.u.job.done = j.done;
        ev.u.job.arg = j.arg;
        while (plat_post(&ev) != PN_OK) vTaskDelay(1);
    }
}

esp_err_t plat_jobs_init(void)
{
    for (int i = 0; i < PN_LANE_COUNT; i++) {
        lane_t *l = &s_lane[i];
        l->q = xQueueCreate(PLAT_JOBS_CAP, sizeof(job_t));
        if (!l->q || xTaskCreatePinnedToCore(lane_task, l->name, l->stack, l, l->prio, &l->task, l->core) != pdPASS) return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

int plat_jobs_submit(void *ctx, pn_lane_t lane, void (*work)(void *), void (*done)(void *), void *arg)
{
    (void)ctx;
    if ((unsigned)lane >= PN_LANE_COUNT) return PN_E_ARG;
    lane_t *l = &s_lane[lane];
    if (!l->q) return PN_E_STATE;
    portENTER_CRITICAL(&s_mux);
    bool ok = jobs_book_admit(&l->book, PLAT_JOBS_CAP);
    portEXIT_CRITICAL(&s_mux);
    if (!ok) return PN_E_AGAIN;
    job_t j = { work, done, arg, plat_now_ms() };
    xQueueSend(l->q, &j, portMAX_DELAY);    /* 记账已经保证有空位，这里不会等 */
    return PN_OK;
}

void plat_jobs_stats(pn_lane_t lane, plat_jobs_stat_t *out)
{
    *out = (plat_jobs_stat_t){ 0 };
    if ((unsigned)lane >= PN_LANE_COUNT || !s_lane[lane].task) return;
    portENTER_CRITICAL(&s_mux); out->book = s_lane[lane].book; portEXIT_CRITICAL(&s_mux);
    out->stack_free = uxTaskGetStackHighWaterMark(s_lane[lane].task);
}
