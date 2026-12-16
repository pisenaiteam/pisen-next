#include "pn_call_i.h"

bool pn_call_on(pn_core_t *c)
{
    call_t *s=pn_state(c,&pn_mod_call);
    return s && pn_call_live(s);
}
static int put(pn_core_t *c,call_t *s,pn_q_call_put_t *q)
{
    if (!pn_id_ok(q->call_id)||q->phase>=PNE_CALL_PHASE__N || q->backend==PNE_CALL_BACKEND_NONE ||
        q->backend>=PNE_CALL_BACKEND__N) return PN_E_ARG;
    one_t *k=&s->cur.k;
    if(!pn_call_is(k,q->call_id)) {
        for(int i=0;i<PAST_N;i++) if(pn_call_is(&s->past[i],q->call_id)) return PN_OK;
        if(q->phase==PNE_CALL_PHASE_ENDED || q->phase==PNE_CALL_PHASE_IDLE) return PN_OK;
        if(pn_call_live(s)) return PN_E_AGAIN;
        slot_t *a=&s->tmp; memset(a,0,sizeof *a);
        pn_call_new(c,&a->k,pn_now(c)); PN_COPY(a->k.id,q->call_id);
        a->k.via=q->backend; a->k.demo=q->demo||q->backend==PNE_CALL_BACKEND_SIM;
        a->k.told=true; a->k.can=q->can;
        PN_COPY(a->k.name,q->name); PN_COPY(a->k.no,q->number);
        if(q->phase==PNE_CALL_PHASE_RINGING) pn_call_ring(c,s,a,pn_now(c));
        else pn_call_begin(c,s,a);
    }
    if (!pn_call_is(k,q->call_id) || s->st==CS_END) return PN_OK;
    if(k->via!=q->backend) return PN_E_STATE;
    if(*q->name) PN_COPY(k->name,q->name);
    if(*q->number) PN_COPY(k->no,q->number);
    if(*q->label) PN_COPY(k->label,q->label);
    k->can=q->can;
    if(s->lis.on && !(k->can&CAN_LISTEN)) pn_call_listen_off(c,s);
    switch(q->phase) {
    case PNE_CALL_PHASE_RINGING:
        if (s->st==CS_RING && q->handoff_ms) pn_call_count(c,s,q->handoff_ms);
        break;
    case PNE_CALL_PHASE_HANDOFF: if(s->st!=CS_AI && s->st!=CS_OWNER) pn_call_handing(c,s);break;
    case PNE_CALL_PHASE_AI: pn_call_ai(c,s,q->started);break;
    case PNE_CALL_PHASE_OWNER:
        pn_call_owner(c,s,q->started);
        if((q->can & CAN_LISTEN) && pn_page(c)!=PN_PG_CALL) pn_call_show(c,s);
        break;
    case PNE_CALL_PHASE_IDLE:
    case PNE_CALL_PHASE_ENDED:
        pn_call_end(c,s,q->reason==PNE_CALL_REASON_MISSED?OUT_MISSED:
            q->reason==PNE_CALL_REASON_REJECTED?OUT_REJECT:s->st==CS_AI?OUT_AI:
            s->st==CS_OWNER?OUT_OWNER:OUT_BLANK,q->dur_ms);break;
    }
    pn_call_sync(c,s); return PN_OK;
}
static int rpc(pn_core_t *c,void *arg,pn_rpc_t *r)
{
    call_t *s=arg;
    if(!pn_call_ready(c)) return PN_E_STATE;
    if(r->op==PN_OP_CALL_PUT) { PN_DEC(r,call_put,&s->q.put); return put(c,s,&s->q.put); }
    const char *id=pn_js(r->req,"call_id","");
    if (r->op==PN_OP_CALL_SUMMARY) {
        PN_DEC(r,call_summary,&s->q.sum);
        one_t *k=pn_call_is(&s->cur.k,id)?&s->cur.k:NULL;
        for(int i=0;!k && i<PAST_N;i++) if(pn_call_is(&s->past[i],id)) k=&s->past[i];
        if(!k) return PN_E_NOTFOUND;
        pn_call_summary(c,s,k,&s->q.sum);return PN_OK;
    }
    if(!pn_call_is(&s->cur.k,id)) return PN_E_NOTFOUND;
    switch(r->op) {
    case PN_OP_CALL_CMD_DONE:
        PN_DEC(r,call_cmd_done,&s->q.done); pn_call_cmd_done(c,s,&s->q.done); break;
    case PN_OP_CALL_LINE: {
        pn_q_call_line_t *q=&s->q.line; PN_DEC(r,call_line,q);
        if(s->n_line && q->seq<s->line[s->n_line-1].seq) return PN_OK;
        if (s->n_line && q->seq==s->line[s->n_line-1].seq) {
            if(!s->line[s->n_line-1].partial) return PN_OK;
            s->n_line--;
        }
        if(s->n_line==PN_MAX_CALL_LINES) { s->n_line--; memmove(s->line,s->line+1,s->n_line*sizeof(line_t)); }
        line_t *l=&s->line[s->n_line++]; l->seq=q->seq;l->partial=q->partial;l->who=q->who;
        PN_COPY(l->text,q->text);
        if(s->st==CS_AI) pn_call_ai(c,s,0);
        break;
    }
    case PN_OP_CALL_OPTIONS:
        PN_DEC(r,call_options,&s->q.opts); s->n_opts=s->q.opts.n_options;
        memcpy(s->opts,s->q.opts.options,sizeof s->opts);
        s->opts_all=s->q.opts.deadline_ms; s->opts_end=pn_now(c)+s->opts_all;break;
    case PN_OP_CALL_ALERT:
        PN_DEC(r,call_alert,&s->q.alert); PN_COPY(s->reason,s->q.alert.reason);
        s->alert_all=s->q.alert.deadline_ms; s->alert_end=pn_now(c)+s->alert_all;break;
    default:return PN_E_UNSUPPORTED;
    }
    pn_call_sync(c,s); return PN_OK;
}
static int init(pn_core_t *c,void *arg)
{
    for(int i=PN_OP_CALL_PUT;i<=PN_OP_CALL_CMD_DONE;i++) pn_rpc_on(c,i,rpc,arg);
    return PN_OK;
}
static void event(pn_core_t *c,void *arg,const pn_ev_t *e)
{
    call_t *s=arg;
    switch(e->type) {
    case PN_EV_BOOT: pn_call_ancs_switch(c,s);break;
    case PN_EV_ANCS_STATE: pn_call_ancs_state(c,s,e->u.n);break;
    case PN_EV_ANCS_NOTIF: pn_call_notif(c,s,e);break;
    case PN_EV_ANCS_ATTR: pn_call_attr(c,s,e);break;
    case PN_EV_ANCS_RESULT:
        if (pn_call_ask_ancs(s) && e->u.ancs_rsp.uid==(s->xfer?s->wait.n.uid:s->cur.n.uid)) {
            if(e->u.ancs_rsp.err) pn_call_refused(c,s,e->u.ancs_rsp.err); else pn_call_acted(c,s);
        }
        break;
    default:break;
    }
}
static void bus(pn_core_t *c,void *arg,const pn_bus_t *b)
{
    call_t *s=arg;
    switch(b->id) {
    case PN_BUS_WIPE:case PN_BUS_POWER_OFF:pn_call_drop_all(c,s);break;
    case PN_BUS_CAP:case PN_BUS_BOUND:pn_call_ancs_switch(c,s);break;
    case PN_BUS_SESSION:
        if(!b->n) { pn_call_mic_off(c,s); pn_call_listen_off(c,s);
            if(pn_call_live(s)&&s->cur.k.via!=PNE_CALL_BACKEND_ANCS) pn_call_end(c,s,OUT_LOST,0);
        } break;
    case PN_BUS_PAGE:s->up=b->n==PN_PG_CALL;if(s->want) pn_call_show(c,s);break;
    default:break;
    }
}
static bool intent(pn_core_t *c,void *arg,const pn_intent_t *in)
{
    if(in->type<PN_IN_CALL_ANSWER || in->type>PN_IN_CALL_DISMISS || pn_page(c)!=PN_PG_CALL) return false;
    pn_call_press(c,arg,in);return true;
}
static bool key(pn_core_t *c,void *arg,pn_gesture_t g,uint32_t ms)
{
    call_t *s=arg;
    if(pn_page(c)!=PN_PG_CALL) return false;
    if(g==PN_G_LEFT || g==PN_G_RIGHT) {
        pn_intent_t in={.type=PN_IN_CALL_DISMISS};
        if(s->st==CS_RING && g==PN_G_LEFT) { s->hush=true;pn_call_sync(c,s);return true; }
        if(s->st==CS_END) pn_call_press(c,s,&in);
        return true;
    }
    return pn_call_ai_key(c,s,g,ms);
}
static void fill(pn_core_t *c,void *arg,pn_model_t *m,pn_page_t pg,pn_overlay_t ov)
{
    call_t *s=arg; pn_call_vm_t *v=&m->call;
    static const char *states[]={"没有通话","来电","确认中","正在转接","AI 接听中","通话中","通话结束"};
    static const uint8_t screens[]={PN_CS_NONE,PN_CS_INCOMING,PN_CS_INCOMING,PN_CS_HANDOFF,PN_CS_AI,PN_CS_TALKING,PN_CS_SUMMARY};
    CALL_BLANK(v); v->scr=screens[s->st]; v->demo=s->cur.k.demo;
    pn_call_who(&s->cur.k,v->name,sizeof v->name,true);
    PN_COPY(v->state,*s->said?s->said:states[s->st]); PN_COPY(v->label,s->cur.k.label);
    v->can=pn_call_can(c,s);
    v->n_lines=PN_MIN(s->n_line,4);
    for (int i=0;i<v->n_lines;i++) {
        line_t *l=&s->line[s->n_line-v->n_lines+i];
        v->lines[i].who=l->who;v->lines[i].partial=l->partial;PN_COPY(v->lines[i].text,l->text);
    }
    if(s->has_sum) {v->n_sum=s->sum.n_lines;memcpy(v->sum,s->sum.lines,sizeof v->sum);}
    if(s->opts_end>pn_now(c)) { v->n_opts=s->n_opts;memcpy(v->opts,s->opts,sizeof v->opts); }
    if(s->alert_end>pn_now(c)) {v->scr=PN_CS_ALERT;PN_COPY(v->label,s->reason);}
    if(s->lis.on) v->scr=PN_CS_LISTEN;
    if(s->st==CS_RING) {
        v->i1=PN_IN_CALL_ANSWER-PN_IN_CALL_ANSWER;v->b1.on=(v->can&CAN_ANSWER)!=0; PN_COPY(v->b1.label,"接听");
        v->i2=PN_IN_CALL_REJECT-PN_IN_CALL_ANSWER;v->b2.on=(v->can&CAN_REJECT)!=0; PN_COPY(v->b2.label,"拒接");
        v->i3=PN_IN_CALL_HANDOFF-PN_IN_CALL_ANSWER;v->b3.on=(v->can&CAN_HAND)!=0; PN_COPY(v->b3.label,"转给 AI");
    } else if(s->st==CS_END) {
        v->i1=PN_IN_CALL_DISMISS-PN_IN_CALL_ANSWER;v->b1.on=true;PN_COPY(v->b1.label,"完成");
        if(pn_call_todo_left(s)){v->i2=PN_IN_CALL_TODO-PN_IN_CALL_ANSWER;v->b2.on=true;PN_COPY(v->b2.label,"加入待办");}
    } else {
        if(v->can&CAN_HANGUP){v->i1=PN_IN_CALL_HANGUP-PN_IN_CALL_ANSWER;v->b1.on=true;PN_COPY(v->b1.label,"挂断");}
        if(s->lis.on || (s->cur.k.via==PNE_CALL_BACKEND_PHONE && (v->can&CAN_LISTEN))){
            v->i3=PN_IN_CALL_LISTEN-PN_IN_CALL_ANSWER;v->b3.on=true;
            PN_COPY(v->b3.label,s->lis.on?"停止旁听":"已获同意，开始旁听");
        }
        if(v->can&CAN_TAKEOVER){v->i2=PN_IN_CALL_TAKEOVER-PN_IN_CALL_ANSWER;v->b2.on=true;PN_COPY(v->b2.label,"我来接");}
    }
}
const pn_module_t pn_mod_call={.name="call",.state_size=sizeof(call_t),.init=init,.on_ev=event,.on_bus=bus,
    .on_key=key,.on_intent=intent,.pages=1ULL<<PN_PG_CALL,.fill=fill};
