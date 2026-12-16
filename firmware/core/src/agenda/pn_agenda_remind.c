/*
 * pn_agenda_remind.c —— 到点提醒。
 *
 * 只有一个一次性定时器，排到最近的那一次；睡着也会按时醒（power 会把最早的定时器告诉平台）。
 * 每次都拿现在的时间从头算一遍，不另外记「排到哪了」：改了时间、睡过头、重启、时钟被拨回去，走的都是同一条路。
 * 「提醒过了」是事实，要记住：待办记在 reminded_at（也告诉手机），日程记在 told。
 *
 * 待办到点由背夹提醒。开会前的提醒归手机的入会卡，提前就发来了；手机没连着时背夹自己出一张顶上。
 * 两张卡的 ref 都是日程编号，pn_card 认得是同一个会，只留一张。
 */
#include "pn_agenda_i.h"
#include <string.h>

#define PN_TAG "agenda"
#define LATE_S      (30 * 60)                   /* 睡过头、关着机：晚这么久以内照样提醒，再久就放进「错过的」 */
#define MISSED_MAX  8                           /* 一次最多往「错过的」里放几张：卡一共才 24 张。待样机定 */
#define TODO_LIVE_S (4 * 3600)                  /* 提醒留多久。录音和通话时是攒着的，散会再拿出来不能已经过期了。待样机定 */
#define JOIN_LIVE_S 600                         /* 开会 10 分钟后就没用了（docs/08 的入会卡） */
#define BACK_S      600                         /* 「提醒过了」的时刻比现在还晚这么多：时钟被拨回来过，那次不算 */
#define AGAIN_S     60                          /* 卡放满了，过多久再试 */
#define WAIT_MAX_MS (7LL * AG_DAY_S * 1000)     /* 定时器一次最多排这么远，到时候再算 */

static bool same_day(pn_core_t *c, int64_t a, int64_t b) { return pn_day(a * 1000, pn_tz(c)) == pn_day(b * 1000, pn_tz(c)); }

/* 这条待办该什么时候提醒，0 = 不用。过了点还没提醒的，返回的是过去的时刻。推迟过的只看推迟到几点，和手机上一样 */
static int64_t todo_at(const pn_m_todo_t *t)
{
    int64_t at = t->snooze_until ? t->snooze_until : t->remind_at;
    return t->state == PNE_TODO_STATE_OPEN && t->reminded_at < at ? at : 0;
}

/* 要去外面的不在这里提醒：开会前五分钟才说就晚了，那是叫车的事。和手机上一样（pn_brain 的 join_text.dart） */
static int64_t ev_at(pn_core_t *c, const pn_m_event_t *m)
{
    if (m->all_day || m->cancelled || m->resp == PNE_RESP_DECLINED) return 0;
    if (!m->join && (m->ride || (m->people < 2 && !ag_meeting(m)))) return 0;
    return m->start - pn_set(c)->join_before_min * 60;
}

/* 什么时候就没用了。比十分钟还短的会，散了就算 */
static int64_t ev_gone(const pn_m_event_t *e) { return PN_MIN(e->start + JOIN_LIVE_S, ag_ev_end(e)); }

/* ==================== 两种卡 ==================== */

static void todo_card(char out[PN_S_ID], const char *id) { pn_fmt(out, PN_S_ID, "rm-%.24s", id); }                          /* docs/07 第 16 节 */
static void ev_card(char out[PN_S_ID], const char *id) { pn_fmt(out, PN_S_ID, "ck-%s", strncmp(id, "ev-", 3) ? id : id + 3); }

/* 只撤说的确实是这一条的：重复待办的几次，编号前 24 个字节可能一样 */
static void drop(pn_core_t *c, const char *card, const char *ref)
{
    const pn_m_card_t *k = pn_card_find(c, card);
    if (k && !strcmp(k->ref, ref)) pn_card_drop(c, card);
}
/* 没提醒过的没有卡，不去找：换上一整份时这里要来三百次 */
void ag_remind_drop_todo(pn_core_t *c, const pn_m_todo_t *t) { char k[PN_S_ID]; if (t->reminded_at) { todo_card(k, t->id); drop(c, k, t->id); } }
void ag_remind_drop_ev(pn_core_t *c, const ag_ev_t *e) { char k[PN_S_ID]; if (e->told) { ev_card(k, e->e.id); drop(c, k, e->e.id); } }

static int put_todo(pn_core_t *c, agenda_t *s, const pn_m_todo_t *t, int64_t at, int64_t now, bool late)
{
    pn_m_card_t *k = &s->card; char w[PN_S_SHORT];
    memset(k, 0, sizeof *k);
    todo_card(k->id, t->id);
    k->kind = PNE_CARD_KIND_TODO; k->pri = 1; k->rev = (uint32_t)now;
    k->show_at = at; k->expire_at = at + (late ? LATE_S : TODO_LIVE_S);      /* 太晚的：放进去就是过期的，直接进「错过的」 */
    if (t->due >= PN_EPOCH_MIN) { k->due_at = t->due; k->has |= PN_M_CARD_HAS_DUE_AT; }
    pn_fmt_when(w, sizeof w, at * 1000, now * 1000, pn_tz(c));
    PN_COPY(k->pill, t->title); PN_COPY(k->title, t->title);
    PN_FMT(k->facts, "%s 的待办：%s", w, t->title);
    PN_COPY(k->say, "做完了吗？还在忙就晚点再说");
    if (strlen(t->title) >= sizeof k->title) PN_FMT(k->body, "%s%s%s", t->title, t->note[0] ? "\n" : "", t->note); else PN_COPY(k->body, t->note);
    PN_COPY(k->src, "待办"); PN_COPY(k->yes, "完成"); PN_COPY(k->no, "晚点再说");
    PN_COPY(k->ref, t->id);
    k->has |= PN_M_CARD_HAS_FACTS | PN_M_CARD_HAS_SAY | PN_M_CARD_HAS_SRC | PN_M_CARD_HAS_NO | PN_M_CARD_HAS_REF | (k->body[0] ? PN_M_CARD_HAS_BODY : 0);
    return pn_card_put(c, k);
}

static int put_ev(pn_core_t *c, agenda_t *s, const pn_m_event_t *e, int64_t at, int64_t now)
{
    pn_m_card_t *k = &s->card; char w[8];
    memset(k, 0, sizeof *k);
    ev_card(k->id, e->id);
    k->kind = PNE_CARD_KIND_JOIN; k->pri = 0; k->rev = (uint32_t)now;
    k->show_at = at; k->due_at = e->start; k->expire_at = ev_gone(e);
    pn_fmt_hm(w, sizeof w, e->start * 1000, pn_tz(c));
    PN_FMT(k->pill, "%s %s", w, e->title); PN_COPY(k->title, e->title);
    PN_FMT(k->facts, "%s %s%s%s%s", w, e->title, e->who[0] ? " · " : "", e->who, e->who[0] ? "发起" : "");
    PN_COPY(k->say, "会快开始了，别误了时间");
    k->tl[0].at = at; PN_COPY(k->tl[0].label, "提醒");
    k->tl[1].at = e->start; PN_COPY(k->tl[1].label, "开会");
    k->tl[2].at = ag_ev_end(e); PN_COPY(k->tl[2].label, "结束");
    k->n_tl = 3;
    PN_COPY(k->src, "日历"); PN_COPY(k->yes, "知道了");
    PN_COPY(k->ref, e->id);
    k->has = PN_M_CARD_HAS_DUE_AT | PN_M_CARD_HAS_FACTS | PN_M_CARD_HAS_SAY | PN_M_CARD_HAS_TL | PN_M_CARD_HAS_SRC | PN_M_CARD_HAS_REF;
    return pn_card_put(c, k);
}

/* ==================== 到点了 ==================== */

/* 时钟拨快过、又拨回来了：记着的「提醒过了」是在错的时间响的，不算：卡收掉，真到点时再提醒 */
static void unring(pn_core_t *c, agenda_t *s, int64_t now)
{
    for (int i = 0; i < PN_MAX_TODOS; i++) {
        pn_m_todo_t *t = s->td[i].t;
        if (t && t->reminded_at > now + BACK_S) { ag_remind_drop_todo(c, t); t->reminded_at = 0; t->has &= ~PN_M_TODO_HAS_REMINDED_AT; ag_store_todo(c, s, i, false); }
    }
    for (int i = 0; i < s->n_ev; i++) {
        ag_ev_t *e = s->ev[i];
        if (e->told == e->e.start && ev_at(c, &e->e) > now + BACK_S) { ag_remind_drop_ev(c, e); e->told = 0; ag_store_dirty(c, s, AG_F_CAL, false); }
    }
}

static int32_t late_ms(pn_core_t *c, int64_t at) { return (int32_t)PN_CLAMP(pn_epoch(c) - at * 1000, 0, INT32_MAX); }

/* 返回 false = 卡放满了，过一会儿再试 */
static bool fire_todo(pn_core_t *c, agenda_t *s, int i, int64_t at, int64_t now, int *missed)
{
    pn_m_todo_t *t = s->td[i].t; bool late = now - at > LATE_S, shown = false;
    if (pn_set(c)->push_todo && (!late || (same_day(c, at, now) && ++*missed <= MISSED_MAX))) {
        int r = put_todo(c, s, t, at, now, late);
        if (r == PN_E_NOSPACE && !late) return false;
        if (r && r != PN_E_STATE) PN_LOGW(c, "待办提醒没放进去：%s", pn_err_name(r));
        shown = !r && !late;
    }
    t->reminded_at = now; t->has |= PN_M_TODO_HAS_REMINDED_AT;
    if (shown) { pn_trace(c, PN_T_ALARM_FIRE, true, late_ms(c, at), 2); ag_push(c, s, i, AG_REMINDED); }      /* 手机知道提醒过了，就不再弹第二遍 */
    else ag_store_todo(c, s, i, false);
    return true;
}

static bool fire_ev(pn_core_t *c, agenda_t *s, ag_ev_t *e, int64_t at, int64_t now, int *missed)
{
    bool late = now >= ev_gone(&e->e);
    if (!pn_linked(c) && pn_set(c)->push_join && (!late || (same_day(c, e->e.start, now) && ++*missed <= MISSED_MAX))) {
        int r = put_ev(c, s, &e->e, at, now);
        if (r == PN_E_NOSPACE && !late) return false;
        if (r && r != PN_E_STATE) PN_LOGW(c, "会前提醒没放进去：%s", pn_err_name(r));       /* STATE = 手机的那张已经在了，或者今天拍过板 */
        if (!r && !late) pn_trace(c, PN_T_ALARM_FIRE, true, late_ms(c, at), 1);
    }
    e->told = e->e.start;
    ag_store_dirty(c, s, AG_F_CAL, false);
    return true;
}

void ag_remind_hush(pn_m_todo_t *t, int64_t now)
{
    int64_t at = todo_at(t);
    if (now && at && now - at > LATE_S) { t->reminded_at = now; t->has |= PN_M_TODO_HAS_REMINDED_AT; }
}

static void on_timer(pn_core_t *c, void *arg) { ag_remind(c, arg); }

void ag_remind(pn_core_t *c, agenda_t *s)
{
    int64_t now = ag_now(c), next = INT64_MAX, at; int missed = 0;
    pn_timer_stop(c, &s->t_rem);
    s->next_at = 0;
    if (!now || ag_closed(c)) return;           /* 没对过时：不提醒（docs/07 第 12 节）。对上以后 PN_BUS_TIME_SET 会再来 */
    unring(c, s, now);
    for (int i = 0; i < s->n_ev; i++) {
        at = s->ev[i]->told == s->ev[i]->e.start ? 0 : ev_at(c, &s->ev[i]->e);
        if (at && at <= now) at = fire_ev(c, s, s->ev[i], at, now, &missed) ? 0 : now + AGAIN_S;
        if (at) next = PN_MIN(next, at);
    }
    for (int i = 0; i < PN_MAX_TODOS; i++) {
        if (!s->td[i].t) continue;
        at = todo_at(s->td[i].t);
        if (at && at <= now) at = fire_todo(c, s, i, at, now, &missed) ? 0 : now + AGAIN_S;
        if (at) next = PN_MIN(next, at);
    }
    if (next == INT64_MAX) return;
    s->next_at = next;
    pn_timer_start(c, &s->t_rem, (uint32_t)PN_CLAMP(next * 1000 - pn_epoch(c), 20, WAIT_MAX_MS), on_timer, s);
}
