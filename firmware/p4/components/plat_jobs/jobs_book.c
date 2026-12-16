#include "jobs_book.h"

bool jobs_book_admit(jobs_book_t *b, unsigned cap)
{
    if (b->pending >= cap) { b->rejected++; return false; }
    if (++b->pending > b->max_pending) b->max_pending = b->pending;
    return true;
}

void jobs_book_start(jobs_book_t *b, int64_t queued_ms, int64_t now_ms)
{
    uint32_t w = (uint32_t)(now_ms - queued_ms);
    if (w > b->max_wait_ms) b->max_wait_ms = w;
    b->busy_since = now_ms ? now_ms : 1;        /* 0 留给「闲着」 */
}

void jobs_book_finish(jobs_book_t *b, int64_t now_ms)
{
    uint32_t r = (uint32_t)(now_ms - b->busy_since);
    if (r > b->max_run_ms) b->max_run_ms = r;
    b->busy_since = 0;
    b->pending--;
    b->done++;
}
