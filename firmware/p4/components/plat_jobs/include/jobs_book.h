/* jobs_book.h —— 一条工作线程的记账。纯 C，宿主测试直接编；加锁由调用方负责。 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t done;          /* 做完几件 */
    uint32_t rejected;      /* 队列满，退回去几件 */
    uint16_t pending;       /* 现在压着几件，含正在做的 */
    uint16_t max_pending;   /* 最高压过几件 */
    uint32_t max_run_ms;    /* 单件做得最久的 */
    uint32_t max_wait_ms;   /* 派出去到开始做，等得最久的 */
    int64_t  busy_since;    /* 正在做的这件几时开始（开机后毫秒），0 = 闲着 */
} jobs_book_t;

bool jobs_book_admit(jobs_book_t *b, unsigned cap);                     /* 还收得下吗。收下就记一笔 */
void jobs_book_start(jobs_book_t *b, int64_t queued_ms, int64_t now_ms);
void jobs_book_finish(jobs_book_t *b, int64_t now_ms);

#ifdef __cplusplus
}
#endif
