/*
 * plat_jobs.h —— 五条工作线程（pn_lane_t）。
 *
 * plat_jobs_submit() 的形状和 pn_port_t.submit 一样，直接填进端口表。
 * 同一条线程先进先出；做完把 PN_EV_JOB_DONE 投回核心，由核心线程去调 done。
 * 核心的事件队列满了就一直等到投进去为止：丢一个 done，核心那边的状态机就永远停在「正在做」。
 */
#pragma once
#include "plat_common.h"
#include "jobs_book.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 每条线程最多压几件（含正在做的）。和宿主假平台一样大（host_tests/fake/fake_port.c 的 p_submit），
 * 核心在宿主上跑得过，到这里才不会多出「队列满」。够不够待样机定，看 max_pending。 */
#define PLAT_JOBS_CAP 64

typedef struct {
    jobs_book_t book;
    uint32_t stack_free;    /* 栈从来没用到过的字节数 */
} plat_jobs_stat_t;

esp_err_t plat_jobs_init(void);
int  plat_jobs_submit(void *ctx, pn_lane_t lane, void (*work)(void *arg), void (*done)(void *arg), void *arg);
void plat_jobs_stats(pn_lane_t lane, plat_jobs_stat_t *out);

#ifdef __cplusplus
}
#endif
