/* clock.c —— 时钟、等待、拨快。 */
#include "sim.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define SETTLE_MS 300       /* 拨快时每一步最多等别人忙这么久。还没忙完的（比如正在下载）先不等它，等它歇下来了再算上 */

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER, s_adv = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_idle = PTHREAD_COND_INITIALIZER;        /* 有线程停下来等了 */
static int64_t s_t0, s_skip;
static int64_t s_epoch_off;                                     /* Unix 毫秒 − 开机毫秒 */
static bool s_epoch_ok;
static sim_loop_t *s_loops;

int64_t sim_real(void) { return (int64_t)(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000); }
static int64_t now_(void) { return sim_real() - s_t0 + s_skip; }

void sim_clock_init(int64_t now_ms) { s_t0 = sim_real() - now_ms; }

int64_t sim_now(void)
{
    pthread_mutex_lock(&s_mu);
    int64_t n = now_();
    pthread_mutex_unlock(&s_mu);
    return n;
}

int64_t sim_epoch(bool *ok)
{
    pthread_mutex_lock(&s_mu);
    int64_t e = now_() + s_epoch_off;                           /* 没对过时也在走，从 1970 年算起，和真机一样 */
    if (ok) *ok = s_epoch_ok;
    pthread_mutex_unlock(&s_mu);
    return e;
}

void sim_epoch_set(int64_t epoch_ms)
{
    pthread_mutex_lock(&s_mu);
    s_epoch_ok = epoch_ms != 0;
    s_epoch_off = epoch_ms ? epoch_ms - now_() : 0;
    pthread_mutex_unlock(&s_mu);
    sim_touch();
}

void sim_cv_wait(pthread_cond_t *cv, pthread_mutex_t *mu, int ms)
{
    struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000 };
    pthread_cond_timedwait_relative_np(cv, mu, &t);
}

/* ==================== 等待 ==================== */

void sim_loop_init(sim_loop_t *l, const char *name, bool soft)
{
    int p[2];
    if (pipe(p)) { perror("pipe"); exit(1); }
    for (int i = 0; i < 2; i++) { fcntl(p[i], F_SETFL, O_NONBLOCK); fcntl(p[i], F_SETFD, FD_CLOEXEC); }
    l->name = name; l->soft = soft; l->rfd = p[0]; l->wfd = p[1]; l->until = 0; l->waiting = false;
    atomic_init(&l->kicked, false);
    pthread_mutex_lock(&s_mu);
    l->next = s_loops; s_loops = l;
    pthread_mutex_unlock(&s_mu);
}

void sim_loop_kick(sim_loop_t *l)
{
    if (!atomic_exchange(&l->kicked, true)) (void)!write(l->wfd, "", 1);
}

void sim_loop_wait(sim_loop_t *l, struct pollfd *fds, int n, int64_t until)
{
    struct pollfd p[8];
    if (n > 7) n = 7;
    p[0] = (struct pollfd){ .fd = l->rfd, .events = POLLIN };
    for (int i = 0; i < n; i++) p[i + 1] = fds[i];

    pthread_mutex_lock(&s_mu);
    int64_t left = until - now_();
    l->until = until; l->waiting = true;
    pthread_cond_broadcast(&s_idle);
    pthread_mutex_unlock(&s_mu);

    poll(p, (nfds_t)n + 1, atomic_load(&l->kicked) || left <= 0 ? 0 : left > 3600000 ? 3600000 : (int)left);

    pthread_mutex_lock(&s_mu);
    l->waiting = false;
    pthread_mutex_unlock(&s_mu);
    /* 先清标记再清管道：清完以后才来的踢会重新写一个字节 */
    atomic_store(&l->kicked, false);
    char b[16];
    while (read(l->rfd, b, sizeof b) > 0) {}
    for (int i = 0; i < n; i++) fds[i].revents = p[i + 1].revents;
}

void sim_nap(sim_loop_t *l, int64_t ms)
{
    int64_t end = sim_now() + ms;
    bool kicked = false;
    while (sim_now() < end) {
        sim_loop_wait(l, NULL, 0, end);
        if (sim_now() < end) kicked = true;
    }
    if (kicked) sim_loop_kick(l);
}

/* ==================== 拨快 ==================== */

/* 等所有人把手上的事做完 */
static void settle(void)
{
    int64_t end = sim_real() + SETTLE_MS;
    for (;;) {
        sim_loop_t *busy = NULL;
        for (sim_loop_t *l = s_loops; l && !busy; l = l->next) {
            if (l->waiting && !atomic_load(&l->kicked)) l->slow = false; else if (!l->slow) busy = l;
        }
        if (!busy) return;
        int64_t left = end - sim_real();
        if (left <= 0) { busy->slow = true; end = sim_real() + SETTLE_MS; continue; }
        sim_cv_wait(&s_idle, &s_mu, (int)left);
    }
}

int64_t sim_advance(int64_t ms, int max_ms, bool *jumped)
{
    int64_t steps = 0, real_end = sim_real() + max_ms;
    *jumped = false;
    pthread_mutex_lock(&s_adv);
    pthread_mutex_lock(&s_mu);
    for (sim_loop_t *l = s_loops; l; l = l->next) l->slow = false;
    int64_t target = now_() + ms;
    for (;;) {
        settle();
        int64_t now = now_(), next = target;
        if (now >= target) break;
        if (sim_real() < real_end) {
            for (sim_loop_t *l = s_loops; l; l = l->next) if (!l->soft && l->waiting && l->until < next) next = l->until;
        } else *jumped = true;
        if (next <= now) next = now + 1;
        s_skip += next - now;
        steps++;
        for (sim_loop_t *l = s_loops; l; l = l->next) if (l->until <= next) sim_loop_kick(l);
    }
    pthread_mutex_unlock(&s_mu);
    pthread_mutex_unlock(&s_adv);
    sim_touch();
    return steps;
}
