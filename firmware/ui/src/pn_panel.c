#include "pn_panel.h"
#include <stdio.h>
#include <string.h>

enum { NOTE, LINK, CTA, RISK, DISABLED, STANDARD, QR, CODE };
static int height(void *u,int i) { return ((panel_t *)u)->items[i].height; }
static uint8_t style(void *u,int i) { return ((panel_t *)u)->items[i].style; }
static lv_obj_t *make(lv_obj_t *list,uint8_t t,void *u)
{
    (void)u;
    if(t==STANDARD) return pn_row(list);
    lv_obj_t *o=pn_fill(list,t==CTA?PN_C_WHITE:t==RISK?PN_C_REC_BG:PN_C_C2,22);
    if(t==QR) {
        lv_obj_t *q=pn_qr(o,220,PN_C_BLACK,PN_C_WHITE);
        pn_pos(q,(PN_ROW_W-220)/2,12);
    } else {
        pn_label(o,t==NOTE?PN_T_SUB_P:t==CODE?PN_T_T1_B:PN_T_BODY_B,
            t==CTA?PN_C_BLACK:t==RISK?PN_C_DANGER:t==DISABLED?PN_C_T3:t==CODE?PN_C_OR:PN_C_T1);
        pn_label(o,PN_T_SUB,PN_C_T2);
    }
    return o;
}
static void bind_item(lv_obj_t *o,int i,void *u)
{
    panel_item_t *r=&((panel_t *)u)->items[i];
    if(r->row) { pn_row_set(o,r->row,r->action); return; }
    lv_obj_set_size(o,DP(PN_ROW_W),DP(r->height));
    lv_obj_t *a=lv_obj_get_child(o,0);
    if(r->style==QR) { pn_qr_set(a,r->text); return; }
    lv_obj_t *b=lv_obj_get_child(o,1);
    bool two=r->detail && *r->detail;
    pn_set_w(a,r->text,DP(PN_ROW_W-40),r->style==NOTE?64:1);
    pn_mid(a,20,two?28:r->height/2,-1);
    pn_show(b,two);
    if(two) { pn_set_w(b,r->detail,DP(PN_ROW_W-40),1); pn_mid(b,20,58,-1); }
    if(r->action) pn_on_tap(o,r->action,r->arg,r->id); else pn_off_tap(o);
}
static const pn_vlist_ops_t OPS={.height=height,.type=style,.make=make,.bind=bind_item};
void pn_panel_create(pn_view_t *v)
{
    panel_t *p=v->st;
    lv_obj_t *base=pn_fill(v->root,PN_C_BG,0);
    pn_at(base,0,0,PN_W,PN_H);
    p->title=pn_label(base,PN_T_T2_B,PN_C_WHITE);
    p->measure=pn_label(base,PN_T_SUB_P,PN_C_T2);
    pn_show(p->measure,false);
    p->list=pn_vlist(base,&OPS,p,PN_GAP);
    pn_at(p->list,PN_LIST_X,88,PN_ROW_W,PN_H-88-((v->def->flags&PN_VF_TABBAR)?92:0));
}
static void add(panel_t *p,panel_item_t x)
{
    if(p->n >= (int)(sizeof(p->items)/sizeof(p->items[0]))) return;
    if(!x.row && (!x.text || !*x.text)) return;
    if(x.row) { x.style=STANDARD; x.height=pn_row_h(x.row); }
    else if(x.style==NOTE) {
        int n=pn_set_w(p->measure,x.text,DP(PN_ROW_W-40),64);
        x.height=LP(pn_label_h(p->measure,n))+32;
    } else x.height=x.style==QR?244:x.style==CODE?92:x.detail&&*x.detail?86:68;
    p->items[p->n++]=x;
}
static void button(panel_t *p,const pn_btn_vm_t *b,pn_intent_type_t act,int a)
{
    add(p,(panel_item_t){.text=b->label,.style=!b->on?DISABLED:b->danger?RISK:CTA,.action=b->on?act:PN_IN_NONE,.arg=a});
}
#define IS(tag) (!strcmp(v->def->name,"pn_" #tag))
#define VM(tag) const pn_##tag##_vm_t *m=v->vm
#define NOTE_TXT(t) add(p,(panel_item_t){.text=(t)})
#define ITEM(t,d,f,a,s) add(p,(panel_item_t){.text=(t),.detail=(d),.action=(f),.arg=(a),.id=(s),.style=LINK})
#define ACT(t,f,a) ITEM(t,NULL,f,a,NULL)
#define BTN(b,f) button(p,&m->b,f,0)
#define ROW(r,f) add(p,(panel_item_t){.row=&(r),.action=(f)})
#define EACH(k) for(int i=0;i<(int)m->k;i++)
#define HEAD(s) do { if(*(s)) title=(s); } while(0)
void pn_panel_update(pn_view_t *v,uint32_t why,const char *title)
{
    panel_t *p=v->st;
    if(!(why&(PN_WHY_FIRST|PN_WHY_VM)) && !IS(ov_cc)) return;
    p->n=0;
    bool keep=!(why&PN_WHY_FIRST);
    if(IS(pg_boot)) { NOTE_TXT("正在启动…"); }
    else if(IS(pg_down)) { NOTE_TXT("正在保存，请稍候"); }
    else if(IS(pg_onboard)) {
        VM(onboard); HEAD(m->title); NOTE_TXT(m->body); NOTE_TXT(m->tip);
        ACT(m->btn,PN_IN_PRIMARY,0); if(m->can_skip) ACT("跳过这一步",PN_IN_SECONDARY,0);
    } else if(IS(pg_pair)) {
        VM(pair); HEAD(m->title); NOTE_TXT(m->body);
        add(p,(panel_item_t){.text=m->code,.style=CODE});
        BTN(yes,PN_IN_PRIMARY); BTN(no,PN_IN_SECONDARY);
        if(!*m->code) add(p,(panel_item_t){.text=m->qr,.style=QR});
        NOTE_TXT(m->foot); NOTE_TXT(m->device_id);
    } else if(IS(pg_inbox)||IS(pg_inbox_done)) {
        VM(inbox); if(!m->n) NOTE_TXT(m->empty);
        EACH(n) { const pn_inbox_row_t *r=&m->rows[i];
            ITEM(r->title,r->sub,PN_IN_CARD_OPEN,0,r->id);
            ITEM(r->btn,NULL,PN_IN_CARD_YES,0,r->id);
        }
        if(IS(pg_inbox)) ACT(m->done_line,PN_IN_GO,PN_PG_INBOX_DONE);
    } else if(IS(pg_agenda)) {
        VM(agenda); HEAD(m->count); ACT(m->undo,PN_IN_UNDO,0);
        if(!m->n) { NOTE_TXT(m->empty); NOTE_TXT(m->empty2); }
        EACH(n) { const pn_agenda_row_t *r=&m->rows[i];
            ITEM(r->title,*r->time?r->time:r->sub,PN_IN_ITEM_OPEN,0,r->id);
            ITEM(r->act,NULL,PN_IN_ITEM_ACT,0,r->id);
        }
        if(m->n_track) ACT("跟进中",PN_IN_FOLD,0);
        if(m->track_open) EACH(n_track) ITEM(m->track[i].title,m->track[i].hint,PN_IN_ITEM_OPEN,0,m->track[i].id);
        if(m->n_done) ACT("已完成",PN_IN_FOLD,1);
        if(m->done_open) EACH(n_done) ITEM(m->done[i].title,"重新打开",PN_IN_TODO_TOGGLE,0,m->done[i].id);
        ACT("前一天",PN_IN_DAY,m->day-1); ACT("今天",PN_IN_DAY,0); ACT("后一天",PN_IN_DAY,m->day+1);
        NOTE_TXT(m->synced);
    } else if(IS(pg_records)) {
        VM(records); ACT("开始会议听记",PN_IN_GO,PN_PG_MEET);
        if(!m->n) NOTE_TXT(m->empty);
        EACH(n) ITEM(m->rows[i].title,m->rows[i].sub,PN_IN_REC_OPEN,0,m->rows[i].id);
        if(m->more) ACT("更多记录",PN_IN_SCROLL_END,PN_PG_RECORDS);
    } else if(IS(pg_meet)) {
        VM(meet); NOTE_TXT(m->left); NOTE_TXT(m->why);
        if(!m->blocked) ACT(m->btn,PN_IN_REC_START,0);
        if(m->has_last) ITEM(m->last.title,m->last.sub,PN_IN_REC_OPEN,0,m->last.id);
    } else if(IS(pg_rec)) {
        VM(rec); HEAD(m->title); add(p,(panel_item_t){.text=m->clock,.style=CODE});
        NOTE_TXT(m->warn); ITEM("标记此处",m->count,PN_IN_REC_MARK,0,NULL);
        ACT("结束录音",PN_IN_REC_STOP,0); NOTE_TXT(m->caption);
    } else if(IS(pg_minutes)) {
        VM(minutes); HEAD(m->title); if(m->busy) NOTE_TXT(m->busy_text);
        if(m->undo_permille) ACT("撤销 · 继续录",PN_IN_REC_RESUME,0);
        EACH(n_lines) NOTE_TXT(m->lines[i]);
        ITEM(m->full,NULL,PN_IN_REC_TEXT,0,m->id);
        BTN(todos,PN_IN_REC_TODOS); BTN(done,PN_IN_PRIMARY);
    } else if(IS(pg_record)) {
        VM(record); HEAD(m->title); NOTE_TXT(m->state);
        if(m->can_play) ITEM(m->playing?"暂停":"播放",m->pos_text,PN_IN_REC_PLAY,!m->playing,m->id);
        EACH(n_lines) NOTE_TXT(m->lines[i]);
        NOTE_TXT(m->body); BTN(main,PN_IN_PRIMARY); BTN(alt,PN_IN_SECONDARY);
        NOTE_TXT(m->foot); ITEM("删除记录",NULL,PN_IN_REC_DELETE,0,m->id);
    } else if(IS(pg_text)) {
        VM(text); HEAD(m->title); NOTE_TXT(m->note);
        if(m->page>0) ACT("上一页",PN_IN_REC_TEXT_PAGE,m->page-1);
        EACH(n) { NOTE_TXT(m->rows[i].who); NOTE_TXT(m->rows[i].text); }
        if(m->page+1<m->pages) ACT("下一页",PN_IN_REC_TEXT_PAGE,m->page+1);
    } else if(IS(pg_storage)) {
        VM(storage); NOTE_TXT(m->left); NOTE_TXT(m->err); NOTE_TXT(m->unsynced);
        if(m->busy) NOTE_TXT(m->busy_text);
        EACH(n) ROW(m->rows[i],PN_IN_NONE);
    } else if(IS(pg_diag)) {
        VM(diag); HEAD(m->title);
        snprintf(p->status,sizeof p->status,"%u / %u   通过 %u   失败 %u   缺失 %u   跳过 %u",m->done,m->total,m->pass,m->fail,m->absent,m->skip);
        NOTE_TXT(p->status); NOTE_TXT(m->now);
        if(m->ask) { NOTE_TXT(m->ask_text); ACT("符合预期",PN_IN_DIAG_HUMAN,1); ACT("不符合",PN_IN_DIAG_HUMAN,0); }
        BTN(main,m->running?PN_IN_DIAG_STOP:PN_IN_DIAG_START);
        if(!m->running) ACT("完整自检",PN_IN_DIAG_START,1);
        EACH(n) ROW(m->rows[i],PN_IN_NONE);
    } else if(IS(pg_ota)) {
        VM(ota); HEAD(m->title); snprintf(p->status,sizeof p->status,"%u%%",m->pct);
        NOTE_TXT(p->status); NOTE_TXT(m->sub); BTN(main,PN_IN_PRIMARY);
    } else if(IS(pg_notice)) {
        VM(notice); HEAD(m->title); NOTE_TXT(m->body); BTN(main,PN_IN_PRIMARY);
    } else if(IS(pg_badge)) {
        VM(badge); HEAD(m->name); NOTE_TXT(m->org); NOTE_TXT(m->title); NOTE_TXT(m->hint);
        if(m->ready) add(p,(panel_item_t){.text=m->url,.style=QR});
        NOTE_TXT(m->strip_head); NOTE_TXT(m->strip_sub); NOTE_TXT(m->foot);
    } else if(IS(pg_showcard)) {
        VM(showcard); HEAD(m->big); NOTE_TXT(m->clock); NOTE_TXT(m->sub); ACT("收起",PN_IN_SHOWCARD,0);
    } else if(IS(pg_call)) {
        VM(call); HEAD(m->name); ITEM(m->state,m->demo?"模拟来电":m->label,PN_IN_NONE,0,NULL);
        NOTE_TXT(m->clock);
        button(p,&m->b1,(pn_intent_type_t)(PN_IN_CALL_ANSWER+m->i1),0);
        button(p,&m->b2,(pn_intent_type_t)(PN_IN_CALL_ANSWER+m->i2),0);
        button(p,&m->b3,(pn_intent_type_t)(PN_IN_CALL_ANSWER+m->i3),0);
        EACH(n_lines) NOTE_TXT(m->lines[i].text);
        EACH(n_opts) ACT(m->opts[i],PN_IN_CALL_SAY,i);
        EACH(n_sum) NOTE_TXT(m->sum[i]);
        NOTE_TXT(m->tip);
    } else if(IS(ov_act)) {
        VM(act); HEAD(m->title); NOTE_TXT(m->state); NOTE_TXT(m->hint);
        EACH(n) button(p,&m->btns[i].b,PN_IN_BTN,i);
        ACT("关闭",PN_IN_OV_CLOSE,0);
    } else if(IS(ov_confirm)||IS(ov_reject)) {
        VM(confirm); HEAD(m->title); NOTE_TXT(m->body); NOTE_TXT(m->hint);
        if(m->hold) NOTE_TXT(*m->hold_text?m->hold_text:"请长按左键确认");
        else BTN(yes,PN_IN_PRIMARY);
        BTN(no,PN_IN_SECONDARY);
    } else if(IS(ov_cc)) {
        VM(cc);
        if(m->sub==PN_CC_MAIN) {
            ITEM("无线网络",m->wifi,PN_IN_CC_SUB,PN_CC_WIFI,NULL);
            ITEM("手机连接",m->phone,PN_IN_CC_SUB,PN_CC_PHONE,NULL);
            ACT(pn_sys()->dnd?"关闭勿扰":"开启勿扰",PN_IN_SET_TOGGLE,PN_SET_DND);
            ACT("设置",PN_IN_GO,PN_PG_SETTINGS); ACT("总览",PN_IN_GO,PN_PG_APPS);
            ACT("关闭",PN_IN_CC,0);
        } else {
            ACT("返回控制中心",PN_IN_CC_SUB,PN_CC_MAIN);
            if(m->sub==PN_CC_WIFI) { ACT("重新扫描",PN_IN_WIFI_SCAN,0); EACH(n) ROW(m->rows[i],PN_IN_WIFI_JOIN); }
            else { NOTE_TXT(m->phone); NOTE_TXT(m->phone_sub); }
        }
    } else if(IS(ov_join)) {
        VM(join); HEAD(m->title); NOTE_TXT(m->body); NOTE_TXT(m->hint);
        BTN(yes,PN_IN_PRIMARY); BTN(no,PN_IN_SECONDARY);
    } else if(IS(ov_ride)) {
        VM(ride); HEAD(m->title); ITEM(m->big,m->big_unit,PN_IN_NONE,0,NULL);
        NOTE_TXT(m->body); NOTE_TXT(m->car); NOTE_TXT(m->hint);
        EACH(n_cells) ITEM(m->cells[i].k,m->cells[i].v,PN_IN_NONE,0,NULL);
        EACH(n_chips) ACT(m->chips[i].label,PN_IN_CHIP,i);
        BTN(yes,PN_IN_PRIMARY); BTN(no,PN_IN_SECONDARY);
    } else if(IS(ov_price)) {
        VM(price); HEAD(m->title); NOTE_TXT(m->body); NOTE_TXT(m->hint);
        ACT(m->direct_only?"显示全部航班":"只看直飞",PN_IN_PRICE_DIRECT,0);
        EACH(n) ITEM(m->rows[i].head,m->rows[i].price,PN_IN_PRICE_PICK,i,NULL);
        BTN(yes,PN_IN_PRIMARY);
    } else if(IS(ov_ai)) {
        VM(ai); HEAD(m->title); NOTE_TXT(m->say); NOTE_TXT(m->head); NOTE_TXT(m->body);
        ACT(m->link,PN_IN_LINK,0);
        for(int i=0;i<PN_MAX_BTNS;i++) button(p,&m->btns[i],PN_IN_BTN,i);
        if(m->can_undo) ACT("撤销",PN_IN_UNDO,0);
        ACT("关闭",PN_IN_OV_CLOSE,0);
    } else {
        VM(list); HEAD(m->title); NOTE_TXT(m->sub);
        EACH(n) ROW(m->rows[i],IS(pg_wifi)?PN_IN_WIFI_JOIN:PN_IN_NONE);
        NOTE_TXT(m->foot); BTN(main,PN_IN_PRIMARY);
        if(IS(pg_files)) pn_vlist_on_end(p->list,PN_PG_FILES);
    }
    pn_set_w(p->title,title,DP(PN_ROW_W),1);
    pn_mid(p->title,PN_LIST_X,49,-1);
    pn_vlist_set(p->list,p->n,0,28,keep);
}
