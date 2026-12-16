/* Explicit self tests. Measurements run on PN_LANE_DIAG, all state transitions on the core. */
#include "pn_internal.h"
#include "pn_diag_gen.h"
#include <math.h>
#include <string.h>

typedef struct {
    pn_core_t *c;
    const pn_port_t *p;
    pn_timer_t timer;
    uint32_t serial;
    int64_t started, at, tick;
    uint8_t order[PN_MAX_DIAG], status[PN_DIAG_N];
    pn_m_diag_item_t items[PN_MAX_DIAG];
    int n, pos, job_id, err;
    bool running, waiting, pending;
    pn_diag_raw_t raw;
    pn_p_diag_done_t counts;
} diag_t;

bool pn_diag_on(pn_core_t *c) { diag_t *s=pn_state(c,&pn_mod_diag); return s && s->running; }

static void complete(diag_t *s)
{
    if (!s->running) return;
    s->running=s->waiting=false;
    pn_timer_stop(s->c,&s->timer);
    s->counts.ms=(uint32_t)(pn_now(s->c)-s->started);
    pn_push(s->c,pn_p_diag_done_enc(&s->counts),PN_P_DIAG_DONE_FLAGS,NULL,NULL);
    pn_keep_on(s->c,"diag",false);
    pn_no_sleep(s->c,"diag",false);
    pn_touch_page(s->c,PN_PG_DIAG);
}
static void cancel(diag_t *s)
{
    if (s->pending && s->p->diag && s->p->diag->cancel) s->p->diag->cancel(s->p->ctx);
    complete(s);
}
static void advance(pn_core_t *c, void *arg);
static void report(diag_t *s, uint8_t st)
{
    int idx=s->order[s->pos];
    pn_m_diag_item_t *v=&s->items[s->pos];
    const pn_diag_def_t *d=&PN_DIAG[idx];
    v->st=st; v->ms=(uint32_t)(pn_now(s->c)-s->tick);
    if (st==PNE_DIAG_ST_FAIL || st==PNE_DIAG_ST_ABSENT) {
        v->has|=PN_M_DIAG_ITEM_HAS_WHY; PN_COPY(v->why,d->why);
    }
    pn_p_diag_item_t msg={.run=s->serial,.i=s->pos+1,.n=s->n,.item=*v};
    pn_push(s->c,pn_p_diag_item_enc(&msg),PN_P_DIAG_ITEM_FLAGS,NULL,NULL);
    pn_touch_page(s->c,PN_PG_DIAG);
    if (st==PNE_DIAG_ST_HUMAN) { s->waiting=true; return; }
    s->waiting=false;
    s->status[idx]=st;
    switch(st) {
    case PNE_DIAG_ST_PASS: s->counts.pass++;break;
    case PNE_DIAG_ST_FAIL: s->counts.fail++;break;
    case PNE_DIAG_ST_ABSENT:s->counts.absent++;break;
    default:s->counts.skip++;break;
    }
    if (++s->pos==s->n) complete(s);
    else pn_timer_start(s->c,&s->timer,20,advance,s);
}
static void measure(void *arg)
{
    diag_t *s=arg;
    s->err=s->p->diag->run(s->p->ctx,PN_DIAG[s->job_id].id,&s->raw);
}
static void measured(void *arg)
{
    diag_t *s=arg;
    s->pending=false;
    if (!s->running) return;
    if (s->err) { report(s,s->err==PN_E_UNSUPPORTED ? PNE_DIAG_ST_SKIP : PNE_DIAG_ST_FAIL); return; }
    pn_m_diag_item_t *v=&s->items[s->pos];
    if (isfinite(s->raw.val)) { v->has|=PN_M_DIAG_ITEM_HAS_VAL; v->val=s->raw.val; }
    if (*s->raw.extra) { v->has|=PN_M_DIAG_ITEM_HAS_EXTRA; PN_COPY(v->extra,s->raw.extra); }
    int st=pn_diag_judge(s->job_id,s->raw.st,s->raw.val);
    report(s,st>=PNE_DIAG_ST_PASS && st<=PNE_DIAG_ST_HUMAN ? st : PNE_DIAG_ST_FAIL);
}
static void advance(pn_core_t *c,void *arg)
{
    diag_t *s=arg;
    if (!s->running || s->pending || s->waiting) return;
    if (pn_call_on(c)||pn_wiping(c)||pn_rec_on(c)||pn_ota_on(c)||pn_batt_crit(c)) { cancel(s); return; }
    s->tick=pn_now(c);
    int idx=s->order[s->pos];
    const pn_diag_def_t *d=&PN_DIAG[idx];
    pn_m_diag_item_t *v=&s->items[s->pos];
    v->has=PN_M_DIAG_ITEM_HAS_MS|PN_M_DIAG_ITEM_HAS_LAYER; v->layer=d->layer;
    PN_COPY(v->id,d->id);
    if (*d->unit) { v->has|=PN_M_DIAG_ITEM_HAS_UNIT; PN_COPY(v->unit,d->unit); }
    if (isfinite(d->lo)) { v->has|=PN_M_DIAG_ITEM_HAS_LO; v->lo=d->lo; }
    if (isfinite(d->hi)) { v->has|=PN_M_DIAG_ITEM_HAS_HI; v->hi=d->hi; }
    if (d->ask) { v->has|=PN_M_DIAG_ITEM_HAS_ASK; PN_COPY(v->ask,d->ask); }
    pn_touch_page(c,PN_PG_DIAG);
    if (pn_diag_blocked_by(idx,s->status)>=0 || idx==PN_D_PWR_KILL || idx==PN_D_PWR_RESTART || idx==PN_D_C6_DL) {
        report(s,PNE_DIAG_ST_SKIP); return;
    }
    if (idx==PN_D_CONN_BOUND || idx==PN_D_CONN_SESSION) {
        v->has|=PN_M_DIAG_ITEM_HAS_VAL;
        v->val=idx==PN_D_CONN_BOUND?pn_bound(c):pn_linked(c);
        report(s,v->val?PNE_DIAG_ST_PASS:PNE_DIAG_ST_FAIL);
        return;
    }
    if (d->by==PN_DIAG_BY_HUMAN) { report(s,PNE_DIAG_ST_HUMAN); return; }
    if (!s->p->diag || !s->p->diag->run) { report(s,PNE_DIAG_ST_ABSENT); return; }
    s->pending=true; s->job_id=idx; memset(&s->raw,0,sizeof s->raw);
    int err=pn_job(c,PN_LANE_DIAG,measure,measured,s);
    if (err) { s->pending=false; report(s,PNE_DIAG_ST_SKIP); }
}
static int start(diag_t *s,pn_q_diag_start_t *q)
{
    pn_core_t *c=s->c;
    if (s->running || s->pending || pn_call_on(c)||pn_rec_on(c)||pn_ota_on(c)||pn_wiping(c)||pn_batt_crit(c)||pn_xfer_busy(c)) return PN_E_STATE;
    if (q->suite>=PNE_DIAG_SUITE__N || (q->has & PN_Q_DIAG_START_HAS_IDS && !q->n_ids) ||
        (q->n_ids && q->has & PN_Q_DIAG_START_HAS_SUITE)) return PN_E_ARG;
    for(int i=0;i<q->n_ids;i++) if(pn_diag_find(q->ids[i])<0) return PN_E_ARG;
    int n=q->n_ids ? pn_diag_pick(q->ids,q->n_ids,s->order,PN_MAX_DIAG) : pn_diag_suite(q->suite,s->order,PN_MAX_DIAG);
    if (n<=0) return PN_E_ARG;
    memset(s->items,0,sizeof s->items); memset(s->status,0,sizeof s->status);
    s->counts=(pn_p_diag_done_t){.run=++s->serial};
    s->started=pn_now(c); s->at=pn_epoch(c)/1000;
    s->running=true; s->n=n; s->pos=0;
    pn_no_sleep(c,"diag",true); pn_keep_on(c,"diag",true);
    pn_touch_page(c,PN_PG_DIAG);
    pn_timer_start(c,&s->timer,40,advance,s);
    return PN_OK;
}
static int rpc(pn_core_t *c,void *arg,pn_rpc_t *r)
{
    diag_t *s=arg;
    switch(r->op) {
    case PN_OP_DIAG_START: {
        pn_q_diag_start_t q; PN_DEC(r,diag_start,&q);
        int err=start(s,&q); if(err) return err;
        pn_r_diag_start_t o={.run=s->serial,.n=s->n};
        r->rsp=pn_r_diag_start_enc(&o); break;
    }
    case PN_OP_DIAG_STOP: cancel(s); return PN_OK;
    case PN_OP_DIAG_HUMAN: {
        pn_q_diag_human_t q; PN_DEC(r,diag_human,&q);
        if (!s->waiting || strcmp(s->items[s->pos].id,q.id)) return PN_E_STATE;
        report(s,q.ok?PNE_DIAG_ST_PASS:PNE_DIAG_ST_FAIL); return PN_OK;
    }
    case PN_OP_DIAG_LAST: {
        pn_q_diag_last_t q; PN_DEC(r,diag_last,&q);
        int n=s->pos+s->waiting, end=PN_MIN(n,q.from+12);
        cJSON *items=cJSON_CreateArray(); if(!items)return PN_E_NOMEM;
        for (int i=q.from;i<end;i++) cJSON_AddItemToArray(items,pn_m_diag_item_enc(&s->items[i]));
        pn_r_diag_last_t o={.at=s->at,.items=items,.more=end<n};
        r->rsp=pn_r_diag_last_enc(&o); break;
    }
    case PN_OP_CRASH_GET: {
        if (!s->p->diag || !s->p->diag->crash) return PN_E_UNSUPPORTED;
        pn_crash_t x={0}; int e=s->p->diag->crash(s->p->ctx,&x);
        if (e && e!=PN_E_NOTFOUND) return e;
        pn_r_crash_get_t o={.found=!e,.at=x.at,.size=x.size};
        if (!e) { o.has=63; PN_COPY(o.why,x.why); PN_COPY(o.task,x.task); PN_COPY(o.pc,x.pc); PN_COPY(o.ver,x.ver); }
        r->rsp=pn_r_crash_get_enc(&o); break;
    }
    default:return PN_E_UNSUPPORTED;
    }
    return r->rsp ? PN_OK : PN_E_NOMEM;
}
static int init(pn_core_t *c,void *arg)
{
    diag_t *s=arg; s->c=c; s->p=pn_port(c);
    for(int i=PN_OP_DIAG_START;i<=PN_OP_CRASH_GET;i++) if(i!=PN_OP_EVT_PULL) pn_rpc_on(c,i,rpc,s);
    return PN_OK;
}
static void bus(pn_core_t *c,void *arg,const pn_bus_t *b)
{
    diag_t *s=arg;
    if (b->id==PN_BUS_WIPE || b->id==PN_BUS_POWER_OFF) cancel(s);
    if (b->id==PN_BUS_WIPE) { s->n=s->pos=0; s->at=0; memset(s->items,0,sizeof s->items); s->counts=(pn_p_diag_done_t){0}; }
}
static bool intent(pn_core_t *c,void *arg,const pn_intent_t *in)
{
    diag_t *s=arg;
    if(in->type==PN_IN_DIAG_START) { pn_q_diag_start_t q={.suite=in->a}; start(s,&q); }
    else if(in->type==PN_IN_DIAG_STOP) cancel(s);
    else if(in->type==PN_IN_DIAG_HUMAN && s->waiting) report(s,in->a?PNE_DIAG_ST_PASS:PNE_DIAG_ST_FAIL);
    else return false;
    return true;
}
static void fill(pn_core_t *c,void *arg,pn_model_t *m,pn_page_t pg,pn_overlay_t ov)
{
    diag_t *s=arg; pn_diag_vm_t *v=&m->diag;
    uint32_t rev=v->rev;
    memset(v,0,sizeof *v);
    v->rev=rev; v->running=s->running; v->done=s->pos; v->total=s->n;
    v->pass=s->counts.pass; v->fail=s->counts.fail; v->absent=s->counts.absent;
    v->skip=s->counts.skip; v->ask=s->waiting; v->human=s->waiting; v->n=s->pos;
    PN_COPY(v->title,"硬件自检");
    if (s->running) {
        const pn_diag_def_t *d=&PN_DIAG[s->order[s->pos]];
        PN_COPY(v->now,d->name); v->ask_kind=d->ask_kind;
        if (d->ask) PN_COPY(v->ask_text,d->ask);
    }
    for(int i=0;i<s->pos;i++) {
        PN_COPY(v->rows[i].title,PN_DIAG[s->order[i]].name);
        PN_COPY(v->rows[i].value,pn_enum_str(PN_EN_DIAG_ST,s->items[i].st));
        PN_COPY(v->rows[i].sub,s->items[i].why);
    }
    v->main.on=true; PN_COPY(v->main.label,s->running?"停止":"快速自检");
}
const pn_module_t pn_mod_diag = {.name="diag",.state_size=sizeof(diag_t),.init=init,.on_bus=bus,
    .on_intent=intent,.pages=1ULL<<PN_PG_DIAG,.fill=fill};
