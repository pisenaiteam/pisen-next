#include "pn_call_i.h"

bool pn_call_can_listen(pn_core_t *c)
{
    return pn_has(c,PN_CAP_MIC) && pn_linked(c) && !pn_batt_crit(c) && !pn_rec_on(c);
}
static int stream(pn_core_t *c,call_t *s,int h,uint8_t kind)
{
    pn_p_ai_begin_t b={.kind=kind,.has=PN_P_AI_BEGIN_HAS_CALL_ID};
    pn_new_id(c,b.req_id,"v-"); PN_COPY(b.call_id,s->cur.k.id); PN_COPY(b.page,"call");
    return pn_voice_send(c,h,&b);
}
void pn_call_listen_off(pn_core_t *c,call_t *s)
{
    pn_timer_stop(c,&s->t_lis);
    if(s->lis.on) { pn_voice_end(c,s->lis.h,false); s->lis.on=false; }
}
static void limit(pn_core_t *c,void *arg)
{
    call_t *s=arg;
    if(!pn_set(c)->cloud_ok || !pn_call_can_listen(c) || pn_now(c)-s->lis.t0>=LISTEN_MS) {
        pn_call_listen_off(c,s); pn_call_sync(c,s);
    }
}
void pn_call_listen(pn_core_t *c,call_t *s)
{
    if(s->lis.on) pn_call_listen_off(c,s);
    else if (s->st==CS_OWNER && pn_set(c)->cloud_ok && s->cur.k.via==PNE_CALL_BACKEND_PHONE &&
             (s->cur.k.can&CAN_LISTEN) && pn_call_can_listen(c) && !s->mic.on) {
        int h=pn_voice_open(c,PN_MIC_LISTEN);
        if (h<=0 || stream(c,s,h,PNE_VOICE_KIND_LISTEN)) {
            if(h>0) pn_voice_end(c,h,true);
            pn_call_say(c,s,PN_TONE_WARN,"未能打开麦克风"); return;
        }
        s->lis.h=h; s->lis.on=true; s->lis.t0=pn_now(c); s->cur.k.heard=true;
        pn_timer_every(c,&s->t_lis,1000,limit,s);
    }
    pn_call_sync(c,s);
}
void pn_call_mic_off(pn_core_t *c,call_t *s)
{
    if(s->mic.on) pn_voice_end(c,s->mic.h,true);
    memset(&s->mic,0,sizeof s->mic);
}
bool pn_call_ai_key(pn_core_t *c,call_t *s,pn_gesture_t g,uint32_t ms)
{
    if (g==PN_G_AI_DOWN) {
        if (s->lis.on || s->mic.on || !pn_call_can_listen(c) ||
            (s->st!=CS_END && !(s->st==CS_AI && (pn_call_can(c,s)&CAN_SAY)))) return true;
        int h=pn_voice_open(c,PN_MIC_ASK);
        if(h>0) { s->mic.on=true; s->mic.h=h; s->mic.note=s->st==CS_END; }
    } else if (g==PN_G_AI_ARM && s->mic.on && !s->mic.armed) {
        if(stream(c,s,s->mic.h,s->mic.note?PNE_VOICE_KIND_CALL_NOTE:PNE_VOICE_KIND_ASK)) pn_call_mic_off(c,s);
        else s->mic.armed=true;
    } else if (g==PN_G_AI_UP && s->mic.on && s->mic.armed) {
        pn_voice_end(c,s->mic.h,false); memset(&s->mic,0,sizeof s->mic);
    } else if(g==PN_G_AI_CANCEL || g==PN_G_AI_UP) pn_call_mic_off(c,s);
    else return false;
    pn_touch_page(c,PN_PG_CALL); return true;
}
