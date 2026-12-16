#include "pn_internal.h"
#include "pn_diag_gen.h"
#include <string.h>

/* Only numeric fields cross the diagnostic boundary. The cursor counts writes, not reads. */
#define N_TRACE 512
typedef struct { int64_t t; uint32_t up; int32_t a,b; uint16_t code; bool ok; } entry_t;
typedef struct { uint32_t next; entry_t entries[N_TRACE]; } trace_t;

void pn_trace(pn_core_t *c, uint16_t code, bool ok, int32_t a, int32_t b)
{
    trace_t *s = pn_state(c, &pn_mod_trace);
    if (!s || code >= PN_T__N) return;
    s->entries[s->next++ % N_TRACE] = (entry_t){pn_epoch(c),(uint32_t)pn_now(c),a,b,code,ok};
}

static int pull(pn_core_t *c, void *st, pn_rpc_t *r)
{
    trace_t *s = st;
    pn_q_evt_pull_t q; PN_DEC(r, evt_pull, &q);
    if (!q.limit || q.limit > 30) return PN_E_ARG;
    uint32_t first = s->next > N_TRACE ? s->next - N_TRACE : 0;
    uint32_t from = q.since > s->next ? 0 : q.since;
    pn_r_evt_pull_t res = { .next = PN_MAX(first,from), .lost = first > from ? first-from : 0 };
    cJSON *arr = cJSON_CreateArray();
    if (!arr) return PN_E_NOMEM;
    for (unsigned i = 0; i < q.limit && res.next < s->next; i++,res.next++) {
        entry_t *e = &s->entries[res.next % N_TRACE];
        pn_m_evt_t v = { .has = PN_M_EVT_HAS_LAYER|PN_M_EVT_HAS_OK|PN_M_EVT_HAS_A|PN_M_EVT_HAS_B,
            .t=e->t,.up=e->up,.layer=PN_TRACES[e->code].layer,.ok=e->ok,.a=e->a,.b=e->b };
        PN_COPY(v.n, PN_TRACES[e->code].name);
        if (!cJSON_AddItemToArray(arr,pn_m_evt_enc(&v))) { cJSON_Delete(arr); return PN_E_NOMEM; }
    }
    res.items = arr;
    r->rsp = pn_r_evt_pull_enc(&res);
    if (!r->rsp) { cJSON_Delete(arr); return PN_E_NOMEM; }
    return PN_OK;
}
static int init(pn_core_t *c, void *st) { pn_rpc_on(c,PN_OP_EVT_PULL,pull,st); return PN_OK; }
static void bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    if (b->id == PN_BUS_WIPE) memset(st,0,sizeof(trace_t));
}
const pn_module_t pn_mod_trace = { .name="trace", .state_size=sizeof(trace_t), .init=init,.on_bus=bus };
