/* lanes.c —— 五条工作线程。行为和 P4 的 plat_jobs 一样：同一条先进先出，每条最多压 64 件（含正在做的），
 * done 投不进核心就一直等：丢一个，核心那边的状态机就永远停在「正在做」。 */
#include "sim.h"
#include <unistd.h>

#define CAP 64
typedef struct { void (*work)(void *); void (*done)(void *); void *arg; } job_t;
typedef struct {
    sim_loop_t loop;
    pthread_mutex_t mu;
    job_t q[CAP];
    unsigned h, t;
    pthread_t th;
} lane_t;

static const char *const NAME[PN_LANE_COUNT] = { "w_sd", "w_data", "w_cpu", "w_net", "w_diag" };
static lane_t s_lane[PN_LANE_COUNT];
static atomic_bool s_stop;

static void *run(void *arg)
{
    lane_t *l = arg;
    sim_role = (int)(l - s_lane);
    for (;;) {
        pthread_mutex_lock(&l->mu);
        bool any = l->h != l->t;
        job_t j = any ? l->q[l->t % CAP] : (job_t){ 0 };
        pthread_mutex_unlock(&l->mu);
        if (!any) {
            if (atomic_load(&s_stop)) return NULL;
            sim_loop_wait(&l->loop, NULL, 0, INT64_MAX);
            continue;
        }
        if (j.work) j.work(j.arg);
        pthread_mutex_lock(&l->mu);
        l->t++;
        pthread_mutex_unlock(&l->mu);
        if (j.done) {
            pn_ev_t ev = { .type = PN_EV_JOB_DONE };
            ev.u.job.done = j.done; ev.u.job.arg = j.arg;
            sim_post_must(&ev);
        }
    }
}

int sim_submit(void *ctx, pn_lane_t lane, void (*work)(void *), void (*done)(void *), void *arg)
{
    (void)ctx;
    if ((unsigned)lane >= PN_LANE_COUNT) return PN_E_ARG;
    lane_t *l = &s_lane[lane];
    pthread_mutex_lock(&l->mu);
    bool ok = l->h - l->t < CAP;
    if (ok) l->q[l->h++ % CAP] = (job_t){ work, done, arg };
    pthread_mutex_unlock(&l->mu);
    if (ok) sim_loop_kick(&l->loop);
    return ok ? PN_OK : PN_E_AGAIN;
}

sim_loop_t *sim_lane_loop(void) { return sim_role >= 0 ? &s_lane[sim_role].loop : NULL; }

void sim_lanes_start(void)
{
    for (int i = 0; i < PN_LANE_COUNT; i++) {
        pthread_mutex_init(&s_lane[i].mu, NULL);
        sim_loop_init(&s_lane[i].loop, NAME[i], false);
        s_lane[i].th = sim_thread(NAME[i], run, &s_lane[i]);
    }
}

void sim_lanes_stop(void)
{
    atomic_store(&s_stop, true);
    for (int i = 0; i < PN_LANE_COUNT; i++) sim_loop_kick(&s_lane[i].loop);
    for (int i = 0; i < PN_LANE_COUNT; i++) pthread_join(s_lane[i].th, NULL);
}
