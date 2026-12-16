#include "plat_common.h"
#include <stdatomic.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"

static plat_post_fn s_post;
static void *s_post_u;
static atomic_uint s_caps;

void plat_set_post(plat_post_fn fn, void *u) { s_post_u = u; s_post = fn; }

int plat_post(const pn_ev_t *ev)
{
    plat_post_fn fn = s_post;
    return fn ? fn(s_post_u, ev) : PN_E_STATE;
}

int plat_post_n(pn_ev_type_t type, int32_t n)
{
    pn_ev_t ev = { .type = type, .t_ms = plat_now_ms() };
    ev.u.n = n;
    return plat_post(&ev);
}

void plat_cap(pn_cap_t cap, bool on)
{
    if (on) atomic_fetch_or(&s_caps, 1u << cap); else atomic_fetch_and(&s_caps, ~(1u << cap));
    pn_ev_t ev = { .type = PN_EV_CAP, .t_ms = plat_now_ms() };
    ev.u.cap.cap = cap;
    ev.u.cap.on = on;
    (void)plat_post(&ev);   /* 核心还没起来时由 main 在启动后补发 */
}

bool plat_cap_get(pn_cap_t cap) { return (atomic_load(&s_caps) >> cap) & 1u; }

int64_t plat_now_ms(void) { return esp_timer_get_time() / 1000; }
void *plat_psram(size_t n) { return heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
void *plat_internal(size_t n) { return heap_caps_calloc(1, n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }
void plat_free(void *p) { heap_caps_free(p); }
