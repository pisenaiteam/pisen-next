#include "pn_call_i.h"

void pn_call_who(const one_t *k,char *out,size_t cap,bool whole)
{
    pn_copy(out,*k->name?k->name:whole && *k->no?k->no:"未知来电",cap);
}
uint32_t pn_call_stay(const one_t *k) { return k->summed || k->heard || k->out==OUT_AI ? SUM_MS:OVER_MS; }

void pn_call_tell(pn_core_t *c,const one_t *k,uint8_t phase,uint8_t reason)
{
    if (!k->seen || k->demo || !pn_linked(c)) return;
    pn_p_call_evt_t p={.backend=k->via,.phase=phase,.reason=reason,.at=k->start,.dur_ms=k->ms,
        .has=PN_P_CALL_EVT_HAS_REASON|PN_P_CALL_EVT_HAS_DUR_MS};
    PN_COPY(p.call_id,k->id);
    if (*k->name) { PN_COPY(p.name,k->name); p.has|=PN_P_CALL_EVT_HAS_NAME; }
    if (*k->app) { PN_COPY(p.app,k->app); p.has|=PN_P_CALL_EVT_HAS_APP; }
    pn_push(c,pn_p_call_evt_enc(&p),PN_P_CALL_EVT_FLAGS,NULL,NULL);
}

void pn_call_save(pn_core_t *c,call_t *s,one_t *k,const pn_q_call_summary_t *q)
{
    if (k->demo || pn_wiping(c) || (!q && k->summed)) return;
    pn_m_rec_t *r=&s->rec;
    memset(r,0,sizeof *r);
    r->kind=PNE_REC_KIND_CALL; r->state=PNE_REC_STATE_READY; r->dur_ms=k->ms; r->start=k->start;
    if (*k->rec) PN_COPY(r->id,k->rec);
    else if (k->id[0]=='p' && pn_id_ok(k->id) && !pn_lib_find(c,k->id)) PN_COPY(r->id,k->id);
    char name[PN_S_NAME]; pn_call_who(k,name,sizeof name,false);
    PN_FMT(r->title,"%s · %s", k->out==OUT_MISSED?"未接来电":"通话",name);
    s->body[0]=0;
    if (q && q->n_lines) {
        PN_COPY(r->line,q->lines[0]); r->has|=PN_M_REC_HAS_LINE;
        PN_FMT(s->body,"%s%s%s%s%s",q->lines[0],q->n_lines>1?"\n":"",q->lines[1],q->n_lines>2?"\n":"",q->lines[2]);
    }
    if (!pn_lib_add(c,r,s->body)) PN_COPY(k->rec,r->id);
    else pn_call_say(c,s,PN_TONE_WARN,"通话记录未保存");
}
void pn_call_settle(pn_core_t *c,call_t *s,one_t *k,bool last)
{
    if (last || k->demo || pn_wiping(c)) return;
    pn_call_tell(c,k,PNE_CALL_PHASE_ENDED,k->out==OUT_MISSED?PNE_CALL_REASON_MISSED:
        k->out==OUT_REJECT?PNE_CALL_REASON_REJECTED:PNE_CALL_REASON_REMOTE);
    pn_call_save(c,s,k,NULL);
    if(k->out==OUT_MISSED && pn_set_call(c)->missed_todo && !*k->todo) {
        memset(&s->todo,0,sizeof s->todo);
        PN_FMT(s->todo.title,"回拨 · %s",*k->name?k->name:"未接来电");
        if(!pn_todo_add(c,&s->todo)) PN_COPY(k->todo,s->todo.id);
    }
}
void pn_call_summary(pn_core_t *c,call_t *s,one_t *k,pn_q_call_summary_t *q)
{
    if (k->summed) return;
    if (q->dur_ms) k->ms=PN_MIN(q->dur_ms,LONG_MS);
    pn_call_save(c,s,k,q);
    k->summed=true;
    if (k!=&s->cur.k) return;
    s->sum=*q; s->has_sum=true; s->thinking=false;
    if(s->st==CS_END) pn_call_linger(c,s);
    pn_call_sync(c,s);
}
bool pn_call_todo_left(const call_t *s)
{
    if (s->has_sum && !s->cur.k.demo)
        for(int i=0;i<s->sum.n_todos;i++) if(!s->sum.todos[i].added) return true;
    return false;
}
void pn_call_todos(pn_core_t *c,call_t *s)
{
    if(!pn_call_todo_left(s)) return;
    for(int i=0;i<s->sum.n_todos;i++) {
        pn_m_ctodo_t *t=&s->sum.todos[i]; if(t->added || !*t->title) continue;
        memset(&s->todo,0,sizeof s->todo);
        PN_COPY(s->todo.title,t->title);
        if (*t->detail) { PN_COPY(s->todo.note,t->detail); s->todo.has|=PN_M_TODO_HAS_NOTE; }
        if (t->due>0) { s->todo.due=t->due;s->todo.has|=PN_M_TODO_HAS_DUE; }
        if (!pn_todo_add(c,&s->todo)) t->added=true;
    }
    bool left=pn_call_todo_left(s);
    pn_call_say(c,s,left?PN_TONE_WARN:PN_TONE_OK,left?"还有待办未添加":"已加入待办");
}
void pn_call_back(pn_core_t *c,call_t *s)
{
    if (s->st==CS_END && !s->cur.k.demo && pn_call_cmd(c,&s->cur.k,PNE_CALL_CMD_CALLBACK,NULL))
        pn_call_say(c,s,PN_TONE_WARN,"请在手机上回拨");
}
