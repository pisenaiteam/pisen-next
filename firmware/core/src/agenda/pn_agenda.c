/*
 * pn_agenda.c —— 日程、待办、跟进：数据、同步、改动、撤销。
 *
 * 主库在手机，背夹有一份副本：日程和跟进只读，待办能完成、推迟、删除、新建。
 * 改一条待办：改内存 → 存盘 → 重排提醒 → 重画 → 推 todo_op。手机合并以后会用 todo_sync 送回来。
 * 手机确认之前又收到它那边的旧样子，也不会把改动盖掉（todo_commit）。
 */
#include "pn_agenda_i.h"
#include <string.h>

#define PN_TAG "agenda"
#define DOC_TRACK   "track"
#define HALF_MS     30000                           /* 分批同步，两批之间最多等多久。手机一条最多重发 9 秒，给三倍 */
#define EV_BATCH    12                              /* 一批最多几条（protocol.json） */
#define TD_BATCH    8
#define DEL_BATCH   40
#define KEEP_DONE_S (30 * AG_DAY_S)                 /* 完成的留 30 天（调研 03 §2.8） */
#define FAR_S       (400LL * AG_DAY_S)              /* 背夹上推迟最远到哪天 */
#define TIME_MAX    4102444800LL                    /* 2100-01-01，比它大的当成乱写的 */
#define BOX_LOW     8                               /* 补交没交出去的改动时，发件箱里最多占几条：别把别的消息挤掉 */
#define PULL_ROOM   (PN_LIM_CTL_MAX - 256)          /* todo_pull 一页最多多少字节，留一点给外面那层 */
/* 推迟的钟点，和手机上一样（pn_brain 的 todo/fields.dart），待样机定 */
enum { TONIGHT_H = 20, MORNING_H = 9, TURN_H = 5 /* 凌晨这个点以前还算前一天 */ };

static const char *const WHAT[AG_OPS] = { "add", "done", "reopen", "later", "del", "reminded" };

static agenda_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_agenda); }

/* ==================== 找 ==================== */

static uint32_t hash_of(const char *s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (unsigned char)*s++) * 16777619u; return h; }       /* FNV-1a */

int ag_find(const agenda_t *s, const char *id)
{
    if (!id || !*id) return -1;
    uint32_t h = hash_of(id);
    for (int i = 0; i < PN_MAX_TODOS; i++) if (s->td[i].t && s->td[i].hash == h && !strcmp(s->td[i].t->id, id)) return i;
    return -1;
}

/* 一口气要找三百条时先排个索引。逐格去找是几万次比较，P4 上要好几毫秒，核心线程一步不许超过 5 ms */
static void idx_build(agenda_t *s)
{
    memset(s->idx.slot, 0, sizeof s->idx.slot);                             /* 里面是格子号加一，0 = 空 */
    for (int i = 0; i < PN_MAX_TODOS; i++) if (s->td[i].t) {
        uint32_t h = s->td[i].hash;
        while (s->idx.slot[h % AG_IDX]) h++;
        s->idx.slot[h % AG_IDX] = (int16_t)(i + 1);
    }
}
static int idx_find(const agenda_t *s, const char *id)
{
    const uint32_t h0 = hash_of(id);
    for (uint32_t h = h0; s->idx.slot[h % AG_IDX]; h++) {
        int i = s->idx.slot[h % AG_IDX] - 1;
        if (s->td[i].hash == h0 && !strcmp(s->td[i].t->id, id)) return i;
    }
    return -1;
}

static int live(const agenda_t *s, const char *id) { int i = ag_find(s, id); return i >= 0 && s->td[i].t->state != PNE_TODO_STATE_DELETED ? i : -1; }
static int of_seq(const agenda_t *s, uint32_t seq) { for (int i = 0; i < PN_MAX_TODOS; i++) if (s->td[i].t && s->td[i].seq == seq) return i; return -1; }

static ag_ev_t *ev_find(const agenda_t *s, const char *id)
{
    if (id && *id) for (int i = 0; i < s->n_ev; i++) if (!strcmp(s->ev[i]->e.id, id)) return s->ev[i];
    return NULL;
}

/* ==================== 对外 ==================== */

const pn_m_event_t *pn_cal_find(pn_core_t *c, const char *id) { const ag_ev_t *e = ev_find(S(c), id); return e ? &e->e : NULL; }

/* 几场叠在一起时：没回绝的优先，其次刚开始的那场。取消了的不算 */
const pn_m_event_t *pn_cal_now(pn_core_t *c, int64_t at)
{
    const agenda_t *s = S(c); const pn_m_event_t *best = NULL;
    for (int i = 0; i < s->n_ev; i++) {
        const pn_m_event_t *e = &s->ev[i]->e;
        if (e->all_day || e->cancelled || e->start > at || ag_ev_end(e) <= at) continue;
        if (!best || e->resp != PNE_RESP_DECLINED || best->resp == PNE_RESP_DECLINED) best = e;        /* 按开始时间排的，后面的开始得晚 */
    }
    return best;
}

const pn_m_event_t *pn_cal_next(pn_core_t *c, int64_t after)
{
    const agenda_t *s = S(c);
    for (int i = 0; i < s->n_ev; i++) {
        const pn_m_event_t *e = &s->ev[i]->e;
        if (!e->all_day && !e->cancelled && e->start > after) return e;
    }
    return NULL;
}

int pn_cal_each(pn_core_t *c, int (*fn)(void *u, const pn_m_event_t *e), void *u)
{
    const agenda_t *s = S(c);
    for (int i = 0; i < s->n_ev; i++) { int r = fn(u, &s->ev[i]->e); if (r) return r; }
    return 0;
}

uint32_t pn_cal_rev(pn_core_t *c) { return S(c)->cal_rev; }
uint32_t pn_todo_rev(pn_core_t *c) { return S(c)->todo_rev; }
const pn_m_todo_t *pn_todo_find(pn_core_t *c, const char *id) { const agenda_t *s = S(c); int i = live(s, id); return i < 0 ? NULL : s->td[i].t; }

int64_t ag_todo_when(const pn_m_todo_t *t, bool *all_day)
{
    *all_day = !t->snooze_until && t->due && t->all_day;
    return t->snooze_until ? t->snooze_until : t->due ? t->due : t->remind_at;
}

bool ag_meeting(const pn_m_event_t *e)
{
    static const char *const W[] = { "会", "评审", "复盘", "讨论", "面试" };   /* 调研 03 §2.2 */
    if (e->join || e->kind == PNE_EVENT_KIND_ONLINE) return true;
    for (size_t i = 0; i < PN_ARRAY_LEN(W); i++) if (strstr(e->title, W[i])) return true;
    return false;
}

const char *pn_agenda_open(pn_core_t *c) { return pn_ov(c) == PN_OV_ACT ? S(c)->act_id : ""; }

/* ==================== 格子 ==================== */

void ag_td_set(agenda_t *s, int i, pn_m_todo_t *t)
{
    memset(&s->td[i], 0, sizeof s->td[i]);
    s->td[i].t = t; s->td[i].hash = hash_of(t->id);
    s->n_td++;
}

static int td_put(agenda_t *s, pn_m_todo_t *t)
{
    for (int i = 0; i < PN_MAX_TODOS; i++) if (!s->td[i].t) { ag_td_set(s, i, t); return i; }
    return -1;
}

static void td_del(pn_core_t *c, agenda_t *s, int i, bool urgent)
{
    ag_remind_drop_todo(c, s->td[i].t);
    pn_del(c, s->td[i].t);
    memset(&s->td[i], 0, sizeof s->td[i]);
    s->n_td--;
    ag_store_todo(c, s, i, urgent);
}

/* 能不能清掉腾地方：已经了结、手机也知道了的。skip = 这一轮同步里提到的不动 */
static bool spare(const ag_td_t *d, uint32_t skip)
{
    return d->t && d->chg == AG_CLEAN && d->t->state != PNE_TODO_STATE_OPEN && !(skip && d->mark == skip);
}
static int spares(const agenda_t *s, uint32_t skip) { int n = 0; for (int i = 0; i < PN_MAX_TODOS; i++) n += spare(&s->td[i], skip); return n; }
static bool make_room(pn_core_t *c, agenda_t *s, int need, uint32_t skip)
{
    if (need > spares(s, skip)) return false;
    for (; need > 0; need--) {                      /* 先清最早完成的 */
        int k = -1;
        for (int i = 0; i < PN_MAX_TODOS; i++) if (spare(&s->td[i], skip) && (k < 0 || s->td[i].t->done_at < s->td[k].t->done_at)) k = i;
        td_del(c, s, k, false);
    }
    return true;
}

/* ==================== 变了以后 ==================== */

static bool have(const agenda_t *s, const char *id)
{
    for (int i = 0; i < s->n_track; i++) if (!strcmp(s->track[i].id, id)) return true;
    return live(s, id) >= 0 || ev_find(s, id);
}
static void show(pn_core_t *c, agenda_t *s, const char *id)
{
    if (pn_ov(c) == PN_OV_ACT && s->act_id[0] && !have(s, s->act_id)) pn_ov_close(c);       /* 面板上那一条没了 */
    pn_touch_page(c, PN_PG_AGENDA); pn_touch_ov(c, PN_OV_ACT);
    pn_bus(c, PN_BUS_AGENDA, 0, id);
}
static void changed(pn_core_t *c, agenda_t *s, const char *id) { ag_remind(c, s); show(c, s, id); }

/* ==================== 推给手机 ==================== */

static void push_more(pn_core_t *c, agenda_t *s);
static void spawn(pn_core_t *c, agenda_t *s, const pn_m_todo_t *done);

static void on_ack(pn_core_t *c, void *arg, int err)
{
    agenda_t *s = S(c); uint32_t seq = (uint32_t)(uintptr_t)arg;
    bool got = err == PN_OK || err == PN_E_STATE;   /* 手机说不行：再发也一样，它会用 todo_sync 送来它认的样子 */
    if (s->undo.on && s->undo.seq == seq && s->undo.chg == AG_SENT) {       /* 上一次改动的回音，而这一条正在撤销期里 */
        int i = ag_find(s, s->undo.id);
        s->undo.chg = got ? AG_CLEAN : err == PN_E_NOSPACE ? AG_EDIT : AG_SENT;
        if (got && i >= 0) s->td[i].known = true;
        return;
    }
    int i = of_seq(s, seq);
    if (i < 0) return;                              /* 后来又改过：等后面那次的回音 */
    ag_td_t *d = &s->td[i];
    if (got) {
        d->chg = AG_CLEAN; d->known = true;
        d->fresh = s->in_todo.on ? s->in_todo.mark : 0;
        if (d->t->state == PNE_TODO_STATE_DELETED) td_del(c, s, i, false); else ag_store_todo(c, s, i, false);
        push_more(c, s);
    } else if (err == PN_E_NOSPACE) d->chg = AG_EDIT;                        /* 被发件箱挤掉了，等它倒空一些再交 */
    /* 别的情况它还在发件箱里，连上后会接着发 */
}

static bool push_one(pn_core_t *c, agenda_t *s, int i)
{
    ag_td_t *d = &s->td[i]; pn_p_todo_op_t *p = &s->op; uint32_t seq = d->seq;
    memset(p, 0, sizeof *p);
    pn_new_id(c, p->op_id, "op-");
    p->todo = *d->t;
    PN_COPY(p->what, WHAT[d->t->state == PNE_TODO_STATE_DELETED ? AG_DEL : d->op]);
    d->chg = AG_SENT;                               /* 先记上：回音可能在 pn_push 返回之前就来 */
    int r = pn_push(c, pn_p_todo_op_enc(p), PN_P_TODO_OP_FLAGS, on_ack, (void *)(uintptr_t)seq);
    if (r) {
        PN_LOGW(c, "改动没交出去：%s", pn_err_name(r));
        d->chg = AG_EDIT;                           /* 下一分钟再试 */
        return false;
    }
    if (d->t && d->seq == seq && d->t->state == PNE_TODO_STATE_DONE) spawn(c, s, d->t);
    return true;
}

static bool undoing(const agenda_t *s, int i) { return s->undo.on && !strcmp(s->undo.id, s->td[i].t->id); }

/* 还没交出去的接着交 */
static void push_more(pn_core_t *c, agenda_t *s)
{
    if (ag_closed(c) || !pn_linked(c)) return;
    int room = BOX_LOW - pn_outbox_count(c);
    for (int i = 0; i < PN_MAX_TODOS && room > 0; i++) {
        if (!s->td[i].t || s->td[i].chg != AG_EDIT || undoing(s, i)) continue;
        if (!push_one(c, s, i)) return;
        room--;
    }
}

/* 记下「改过了」。上一次改动要是还没交出去，就并成一次：手机没见过的还是「新建」 */
static void mark(pn_core_t *c, agenda_t *s, int i, ag_op_t op)
{
    ag_td_t *d = &s->td[i];
    if (!(d->chg == AG_EDIT && (d->op == AG_ADD || op == AG_REMINDED))) d->op = op;
    d->chg = AG_EDIT;
    d->seq = ++s->seq ? s->seq : ++s->seq;
    ag_store_todo(c, s, i, true);
}

void ag_push(pn_core_t *c, agenda_t *s, int i, ag_op_t op) { mark(c, s, i, op); push_one(c, s, i); }

/* 重复的：由完成的这一边生成下一次（docs/02 §11）。等撤销期过了、真要告诉手机时才生成，不然撤销还得再收回来 */
static void spawn(pn_core_t *c, agenda_t *s, const pn_m_todo_t *done)
{
    if (!pn_todo_next(&s->tmp, done, done->done_at, pn_tz(c)) || ag_find(s, s->tmp.id) >= 0) return;
    pn_m_todo_t *n = s->n_td < PN_MAX_TODOS || make_room(c, s, 1, 0) ? pn_new(c, sizeof *n) : NULL;
    if (!n) { PN_LOGE(c, "放不下重复待办的下一次"); return; }
    *n = s->tmp;
    ag_push(c, s, td_put(s, n), AG_ADD);
    changed(c, s, n->id);
}

/* ==================== 撤销 ==================== */

static void undo_end(pn_core_t *c, agenda_t *s)
{
    s->undo.on = false;
    pn_timer_stop(c, &s->undo.t); pn_timer_stop(c, &s->undo.tick);
    pn_touch_page(c, PN_PG_AGENDA);
}

/* 五秒过了，或者要做下一步了：这一步算定了，告诉手机 */
static void undo_settle(pn_core_t *c, agenda_t *s)
{
    if (!s->undo.on) return;
    int i = ag_find(s, s->undo.id);
    undo_end(c, s);
    if (i < 0) return;
    ag_td_t *d = &s->td[i];
    if (d->t->state == PNE_TODO_STATE_DELETED && d->op == AG_ADD && !d->known) { td_del(c, s, i, true); return; }      /* 手机从来不知道有这一条 */
    push_one(c, s, i);
}
static void on_undo_end(pn_core_t *c, void *arg) { undo_settle(c, arg); }
static void on_undo_tick(pn_core_t *c, void *arg) { (void)arg; pn_touch_page(c, PN_PG_AGENDA); }

static void undo_begin(pn_core_t *c, agenda_t *s, int i, ag_op_t op)
{
    ag_undo_t *u = &s->undo; const ag_td_t *d = &s->td[i];
    u->on = true; u->op = op; u->chg = d->chg; u->was_op = d->op; u->seq = d->seq;
    u->was = *d->t;
    PN_COPY(u->id, d->t->id);
    u->end = pn_now(c) + AG_UNDO_MS;
    pn_timer_start(c, &u->t, AG_UNDO_MS, on_undo_end, s);
    pn_timer_every(c, &u->tick, 500, on_undo_tick, s);                      /* 倒计时那条线。只活五秒，不碍睡眠 */
}

void ag_undo(pn_core_t *c, agenda_t *s)
{
    int i = s->undo.on ? ag_find(s, s->undo.id) : -1;
    if (i < 0) { pn_fx(c, PN_HAP_EDGE); return; }
    ag_undo_t *u = &s->undo; ag_td_t *d = &s->td[i]; pn_m_todo_t *t = d->t;
    undo_end(c, s);
    /* 只把这一步动过的放回去：这五秒里手机可能送来了别的改动 */
#define BACK(f, BIT) (t->f = u->was.f, t->has = (t->has & ~BIT) | (u->was.has & BIT))
    if (u->op == AG_LATER) { BACK(snooze_until, PN_M_TODO_HAS_SNOOZE_UNTIL); BACK(g_time, PN_M_TODO_HAS_G_TIME); }
    else { t->state = u->was.state; BACK(done_at, PN_M_TODO_HAS_DONE_AT); BACK(g_state, PN_M_TODO_HAS_G_STATE); }
#undef BACK
    t->updated_at = u->was.updated_at;
    d->chg = u->chg; d->op = u->was_op; d->seq = u->seq;                    /* 还没告诉过手机，就当没发生 */
    ag_store_todo(c, s, i, true);
    pn_fx(c, PN_HAP_TICK);
    changed(c, s, t->id);
}

/* ==================== 改 ==================== */

static void tidy(char *s) { for (; *s; s++) if ((unsigned char)*s < 0x20 || *s == 0x7F) *s = ' '; }       /* 换行和控制符在一行字里画不出来 */
static bool time_ok(int64_t v) { return v >= 0 && v < TIME_MAX; }
/* 改了一组：时间戳要比原来的大，手机的钟比背夹快几秒时也认得出「改过」。没对过时盖 0，合并时按 docs/02 §11 规则 4 */
static void stamp(pn_m_todo_t *t, int64_t now, int64_t *g, uint32_t bit)
{
    *g = now ? PN_MAX(now, *g + 1) : 0;
    t->updated_at = now ? PN_MAX(now, t->updated_at) : 0;
    t->has |= bit;
}
/* 什么时候提醒：没写就到点提醒，只有日子的那天早上提醒，已经过去的不提醒。和手机上新建时一样 */
static void set_bell(pn_core_t *c, pn_m_todo_t *t, int64_t now)
{
    if (t->has & PN_M_TODO_HAS_REMIND_AT || !t->due) return;
    int64_t at = t->all_day ? pn_day_start(t->due * 1000, pn_tz(c)) / 1000 + MORNING_H * 3600 : t->due;
    if (now && at <= now) return;
    t->remind_at = at; t->has |= PN_M_TODO_HAS_REMIND_AT;
}

int pn_todo_add(pn_core_t *c, pn_m_todo_t *t)
{
    agenda_t *s = S(c); int64_t now = ag_now(c);
    if (!t || (t->id[0] && !pn_id_ok(t->id)) || !time_ok(t->due) || !time_ok(t->remind_at)) return PN_E_ARG;
    if (ag_closed(c)) return PN_E_STATE;
    tidy(t->title);
    if (!t->title[strspn(t->title, " ")]) return PN_E_ARG;
    if (!t->id[0]) pn_new_id(c, t->id, "td-");
    if (s->undo.on && !strcmp(s->undo.id, t->id) && s->undo.op == AG_DEL) { ag_undo(c, s); return PN_OK; }       /* 刚删掉又要加回来 */
    int i = ag_find(s, t->id);
    if (i >= 0 && s->td[i].t->state != PNE_TODO_STATE_DELETED) return PN_E_EXIST;

    t->state = PNE_TODO_STATE_OPEN;
    t->done_at = t->snooze_until = t->reminded_at = 0; t->rev = 0;
    t->has &= ~(PN_M_TODO_HAS_DONE_AT | PN_M_TODO_HAS_SNOOZE_UNTIL | PN_M_TODO_HAS_REMINDED_AT | PN_M_TODO_HAS_REV);
    t->has |= (t->note[0] ? PN_M_TODO_HAS_NOTE : 0) | (t->due ? PN_M_TODO_HAS_DUE : 0) | (t->all_day ? PN_M_TODO_HAS_ALL_DAY : 0) | (t->remind_at ? PN_M_TODO_HAS_REMIND_AT : 0);
    set_bell(c, t, now);
    t->created_at = now; t->updated_at = t->g_text = t->g_time = t->g_state = 0;
    stamp(t, now, &t->g_text, PN_M_TODO_HAS_G_TEXT); stamp(t, now, &t->g_time, PN_M_TODO_HAS_G_TIME); stamp(t, now, &t->g_state, PN_M_TODO_HAS_G_STATE);
    if (i < 0) {
        if (s->n_td >= PN_MAX_TODOS && !make_room(c, s, 1, 0)) return PN_E_NOSPACE;
        pn_m_todo_t *n = pn_new(c, sizeof *n);
        if (!n) return PN_E_NOMEM;
        PN_COPY(n->id, t->id);
        i = td_put(s, n);
    }
    *s->td[i].t = *t;                               /* 已经有这个编号的，只可能是删掉了还没告诉手机：接着用那一格 */
    s->file.edited = true;
    pn_trace(c, PN_T_TODO_EDIT, true, 3, 0);
    ag_push(c, s, i, AG_ADD);
    changed(c, s, t->id);
    return PN_OK;
}

static int edit(pn_core_t *c, agenda_t *s, int i, ag_op_t op, int code)
{
    s->file.edited = true;
    pn_trace(c, PN_T_TODO_EDIT, true, code, 0);
    if (op == AG_REOPEN) ag_push(c, s, i, op); else mark(c, s, i, op);      /* 能撤销的，等五秒再告诉手机 */
    ag_remind_drop_todo(c, s->td[i].t);
    changed(c, s, s->td[i].t->id);
    return PN_OK;
}

int pn_todo_set_done(pn_core_t *c, const char *id, bool done)
{
    agenda_t *s = S(c); int64_t now = ag_now(c);
    if (ag_closed(c)) return PN_E_STATE;
    int i = live(s, id);
    if (i < 0) return PN_E_NOTFOUND;
    if (done == (s->td[i].t->state == PNE_TODO_STATE_DONE)) return PN_OK;
    if (!done && undoing(s, i) && s->undo.op == AG_DONE) { ag_undo(c, s); return PN_OK; }      /* 五秒内又点一下 = 撤销 */
    undo_settle(c, s);                              /* 里面可能加了一条重复的、清掉一条旧的，格子要重新找 */
    if ((i = live(s, id)) < 0) return PN_E_NOTFOUND;
    pn_m_todo_t *t = s->td[i].t;
    if (done) undo_begin(c, s, i, AG_DONE);
    t->state = done ? PNE_TODO_STATE_DONE : PNE_TODO_STATE_OPEN;
    t->done_at = done ? now : 0;
    t->has = done && now ? t->has | PN_M_TODO_HAS_DONE_AT : t->has & ~PN_M_TODO_HAS_DONE_AT;
    stamp(t, now, &t->g_state, PN_M_TODO_HAS_G_STATE);
    return edit(c, s, i, done ? AG_DONE : AG_REOPEN, 1);
}

int pn_todo_snooze(pn_core_t *c, const char *id, int64_t until)
{
    agenda_t *s = S(c); int64_t now = ag_now(c);
    if (ag_closed(c) || !now) return PN_E_STATE;    /* 没对过时，「一小时后」说不出是几点 */
    if (until <= now || until > now + FAR_S) return PN_E_ARG;
    int i = live(s, id);
    if (i < 0) return PN_E_NOTFOUND;
    if (s->td[i].t->state != PNE_TODO_STATE_OPEN) return PN_E_STATE;
    undo_settle(c, s);
    if ((i = live(s, id)) < 0) return PN_E_NOTFOUND;
    pn_m_todo_t *t = s->td[i].t;
    undo_begin(c, s, i, AG_LATER);
    t->snooze_until = until; t->has |= PN_M_TODO_HAS_SNOOZE_UNTIL;
    stamp(t, now, &t->g_time, PN_M_TODO_HAS_G_TIME);
    return edit(c, s, i, AG_LATER, 2);
}

int pn_todo_delete(pn_core_t *c, const char *id)
{
    agenda_t *s = S(c);
    if (ag_closed(c)) return PN_E_STATE;
    if (live(s, id) < 0) return PN_E_NOTFOUND;
    undo_settle(c, s);
    int i = live(s, id);
    if (i < 0) return PN_E_NOTFOUND;
    pn_m_todo_t *t = s->td[i].t;
    undo_begin(c, s, i, AG_DEL);
    t->state = PNE_TODO_STATE_DELETED;              /* 先留着这一格：手机确认了才真的拿掉 */
    stamp(t, ag_now(c), &t->g_state, PN_M_TODO_HAS_G_STATE);
    return edit(c, s, i, AG_DEL, 4);
}

/* 推迟到什么时候，规则和手机上一样。「今晚」已经过了，就当再过一小时；凌晨说的「明早」是几个小时以后，不是再隔一天 */
int64_t ag_snooze_at(int64_t now_ms, int tz, int kind)
{
    int64_t now = now_ms / 1000, hour = now / 60 * 60 + 3600, eve = now_ms - TURN_H * 3600000LL;
    int64_t day = pn_day_start(eve, tz) / 1000, tonight = day + TONIGHT_H * 3600;
    pn_tm_t w; pn_tm(eve, tz, &w);
    switch (kind) {
    case PN_SNOOZE_TONIGHT:  return tonight > now ? tonight : hour;
    case PN_SNOOZE_TOMORROW: return day + AG_DAY_S + MORNING_H * 3600;
    case PN_SNOOZE_WEEK:     return day + (7 - (w.wday + 6) % 7) * AG_DAY_S + MORNING_H * 3600;
    default:                 return hour;
    }
}

/* ==================== 同步 ==================== */

static bool raw_id(const cJSON *j) { const char *v = pn_js(j, "id", ""); return strlen(v) <= PN_LIM_ID_MAX && pn_id_ok(v); }      /* 太长的编号解码时会截短，截短了就不是它了 */
static const cJSON *raw_del(const pn_rpc_t *r) { return cJSON_GetObjectItemCaseSensitive(r->req, "del"); }

static void cal_drop(pn_core_t *c, agenda_t *s)
{
    for (int i = 0; i < s->in_cal.n; i++) pn_del(c, s->cal_new[i]);
    pn_timer_stop(c, &s->in_cal.t);
    s->in_cal.n = 0; s->in_cal.on = false;
}
static void todo_drop(pn_core_t *c, agenda_t *s)
{
    for (int i = 0; i < s->in_todo.n; i++) pn_del(c, s->todo_new[i]);
    pn_timer_stop(c, &s->in_todo.t);
    s->in_todo.n = 0; s->in_todo.on = false;
}
static void on_cal_late(pn_core_t *c, void *arg) { PN_LOGW(c, "日程同步到一半没有下文，丢掉"); cal_drop(c, arg); }
static void on_todo_late(pn_core_t *c, void *arg) { PN_LOGW(c, "待办同步到一半没有下文，丢掉"); todo_drop(c, arg); }

/* 一批到了。第一批开一轮新的；后面的要接得上。接不上回 busy，手机会从头来；回 bad_field 的话，它会以为是这一批里哪条写坏了，一条条去试 */
static int in_open(agenda_t *s, ag_in_t *in, bool first, bool full, uint32_t rev)
{
    if (first) { in->on = true; in->full = full; in->rev = rev; in->mark = ++s->round; in->from = in->to = 0; }
    return in->on && in->rev == rev && in->full == full ? PN_OK : PN_E_STATE;
}

static bool ev_ok(const cJSON *j, pn_m_event_t *e)
{
    if (!raw_id(j) || e->start < PN_EPOCH_MIN || !time_ok(e->start) || !time_ok(e->end)) return false;
    if (e->end < e->start) e->end = e->start;       /* 当作没写多久，见 ag_ev_end */
    tidy(e->title); tidy(e->place); tidy(e->who); tidy(e->hint); tidy(e->met); tidy(e->act.label);
    return true;
}

static int cal_take(pn_core_t *c, agenda_t *s, pn_rpc_t *r)
{
    const pn_q_cal_sync_t *q = &s->q.cal; ag_in_t *in = &s->in_cal; const cJSON *j;
    r->field = "del";
    if (cJSON_GetArraySize(raw_del(r)) > DEL_BATCH) return PN_E_ARG;
    for (int k = 0; k < q->n_del; k++) {
        ag_ev_t *o = ev_find(s, q->del[k]);
        if (!pn_id_ok(q->del[k])) return PN_E_ARG;
        if (o) o->mark = in->mark;
        for (int i = 0; i < in->n; i++) if (!strcmp(s->cal_new[i]->e.id, q->del[k])) { pn_del(c, s->cal_new[i]); s->cal_new[i] = s->cal_new[--in->n]; break; }
    }
    r->field = "events";
    if (cJSON_GetArraySize(q->events) > EV_BATCH) return PN_E_ARG;          /* 悄悄丢几条，版本号就成了假的 */
    cJSON_ArrayForEach(j, q->events) {
        ag_ev_t *n = pn_new(c, sizeof *n); int i = 0;
        if (!n) return PN_E_NOMEM;
        if (pn_m_event_dec(j, &n->e) || !ev_ok(j, &n->e)) { pn_del(c, n); return PN_E_ARG; }
        while (i < in->n && strcmp(s->cal_new[i]->e.id, n->e.id)) i++;      /* 同一轮里来了两遍：用后来的 */
        if (i >= PN_MAX_EVENTS) { pn_del(c, n); return PN_E_NOSPACE; }
        if (i < in->n) pn_del(c, s->cal_new[i]); else in->n++;
        s->cal_new[i] = n;
        ag_ev_t *o = ev_find(s, n->e.id);
        if (o) o->mark = 0;
    }
    return PN_OK;
}

static int cal_commit(pn_core_t *c, agenda_t *s)
{
    ag_in_t *in = &s->in_cal; uint32_t seen = ++s->round; int keep = 0, n = 0;
    for (int i = 0; i < in->n; i++) { ag_ev_t *o = ev_find(s, s->cal_new[i]->e.id); if (o) { o->mark = seen; o->pair = (int16_t)i; } }
    for (int i = 0; i < s->n_ev; i++) keep += !in->full && s->ev[i]->mark != seen && s->ev[i]->mark != in->mark;
    if (keep + in->n > PN_MAX_EVENTS) return PN_E_NOSPACE;
    /* 从这里起不会再失败 */
    for (int i = 0; i < s->n_ev; i++) {
        ag_ev_t *o = s->ev[i], *now = o->mark == seen ? s->cal_new[o->pair] : NULL;
        if (!in->full && !now && o->mark != in->mark) { s->ev[n++] = o; continue; }
        if (now && now->e.start == o->e.start) now->told = o->told;         /* 没改时间的，提醒过就算提醒过 */
        if (!now || now->e.start != o->e.start || now->e.cancelled || now->e.resp == PNE_RESP_DECLINED) ag_remind_drop_ev(c, o);
        pn_del(c, o);
    }
    for (int k = 0; k < in->n; k++) s->ev[n++] = s->cal_new[k];
    s->n_ev = n; in->n = 0;
    for (int i = 1; i < n; i++) {                   /* 按开始时间排；手机送来时多半已经排好，插入排序最省 */
        ag_ev_t *e = s->ev[i]; int k = i;
        for (; k > 0 && (s->ev[k - 1]->e.start > e->e.start || (s->ev[k - 1]->e.start == e->e.start && strcmp(s->ev[k - 1]->e.id, e->e.id) > 0)); k--) s->ev[k] = s->ev[k - 1];
        s->ev[k] = e;
    }
    s->cal_rev = in->rev; s->cal_from = in->from; s->cal_to = in->to;
    return PN_OK;
}

static void synced(pn_core_t *c, agenda_t *s)
{
    s->sync_at = ag_now(c);
    ag_store_dirty(c, s, AG_F_META, false);
    pn_state_dirty(c);
    changed(c, s, NULL);
}

static int on_cal_sync(pn_core_t *c, void *st, pn_rpc_t *r)
{
    agenda_t *s = st; pn_q_cal_sync_t *q = &s->q.cal; ag_in_t *in = &s->in_cal;
    if (ag_closed(c)) { r->err = PN_ERR_NOT_BOUND; return PN_E_STATE; }
    PN_DEC(r, cal_sync, q);
    if (q->first) cal_drop(c, s);
    int e = in_open(s, in, q->first, q->full, q->rev);
    if (!e && q->from && q->to > q->from) { in->from = q->from; in->to = q->to; }
    if (!e) e = cal_take(c, s, r);
    if (!e && !q->more) e = cal_commit(c, s);
    if (e) { cal_drop(c, s); return e; }
    if (q->more) pn_timer_start(c, &in->t, HALF_MS, on_cal_late, s);
    else {
        cal_drop(c, s);
        s->file.synced = true;
        ag_store_dirty(c, s, AG_F_CAL, true);
        synced(c, s);
        PN_LOGI(c, "日程第 %u 版，%d 条", (unsigned)s->cal_rev, s->n_ev);
    }
    r->rsp = pn_r_cal_sync_enc(&(pn_r_cal_sync_t){ .rev = s->cal_rev, .n = (uint16_t)s->n_ev });      /* 没发完时回的是手上这一版 */
    return PN_OK;
}

static bool todo_ok(const cJSON *j, pn_m_todo_t *t)
{
    const int64_t v[] = { t->due, t->remind_at, t->snooze_until, t->done_at, t->created_at, t->updated_at, t->reminded_at, t->g_text, t->g_time, t->g_state };
    if (!raw_id(j)) return false;
    for (size_t i = 0; i < PN_ARRAY_LEN(v); i++) if (!time_ok(v[i])) return false;
    tidy(t->title); tidy(t->assignee); tidy(t->src.who); tidy(t->action.label);
    return true;
}

static int todo_take(pn_core_t *c, agenda_t *s, pn_rpc_t *r)
{
    const pn_q_todo_sync_t *q = &s->q.todo; ag_in_t *in = &s->in_todo; const cJSON *j;
    r->field = "del";
    if (cJSON_GetArraySize(raw_del(r)) > DEL_BATCH) return PN_E_ARG;
    for (int k = 0; k < q->n_del; k++) {
        if (!pn_id_ok(q->del[k])) return PN_E_ARG;
        int o = ag_find(s, q->del[k]);
        if (o >= 0) s->td[o].mark = in->mark;
        for (int i = 0; i < in->n; i++) if (!strcmp(s->todo_new[i]->id, q->del[k])) { pn_del(c, s->todo_new[i]); s->todo_new[i] = s->todo_new[--in->n]; break; }
    }
    r->field = "items";
    if (cJSON_GetArraySize(q->items) > TD_BATCH) return PN_E_ARG;
    cJSON_ArrayForEach(j, q->items) {
        pn_m_todo_t *n = pn_new(c, sizeof *n); int i = 0;
        if (!n) return PN_E_NOMEM;
        if (pn_m_todo_dec(j, n) || !todo_ok(j, n)) { pn_del(c, n); return PN_E_ARG; }
        while (i < in->n && strcmp(s->todo_new[i]->id, n->id)) i++;
        if (i >= PN_MAX_TODOS) { pn_del(c, n); return PN_E_NOSPACE; }
        if (i < in->n) pn_del(c, s->todo_new[i]); else in->n++;
        s->todo_new[i] = n;
        int o = ag_find(s, n->id);
        if (o >= 0) s->td[o].mark = 0;
    }
    return PN_OK;
}

/* 这一轮之后，这一格要不要拿掉。全量里手机没提到的：它还不知道、或者刚刚才知道的，留着 */
static bool gone(const ag_in_t *in, const ag_td_t *d, uint32_t seen)
{
    if (!d->t || d->mark == seen) return false;
    return d->mark == in->mark || (in->full && d->fresh != in->mark && (d->known || d->chg == AG_CLEAN));
}

/* 两边都有的一条：按 docs/02 §11 合起来。p 用完就释放 */
static void todo_meet(pn_core_t *c, agenda_t *s, int k, pn_m_todo_t *p, int64_t now)
{
    ag_td_t *d = &s->td[k]; pn_m_todo_t *old = d->t;
    d->known = true;
    /* 手上这份手机还没确认过：不知道两边上次一致时什么样，按改动时间比。确认过的，手上这份就是上次一致的样子 */
    bool mine = d->chg != AG_CLEAN || d->fresh == s->in_todo.mark;
    if (!mine && pn_todo_same(p, old)) {                                     /* 整份重发时大多是这种 */
        if (old->rev != p->rev) { old->rev = p->rev; old->has |= PN_M_TODO_HAS_REV; ag_store_todo(c, s, k, false); }
        pn_del(c, p);
        return;
    }
    if (mine) s->tmp = *p;
    pn_todo_merge(p, mine ? NULL : old, old, p);                             /* 就合在手机那份上，整条换过去，不来回搬 */
    if (mine && pn_todo_same(p, &s->tmp) && !undoing(s, k)) d->chg = AG_CLEAN;       /* 手机那份已经是合好的样子，不用再告诉它 */
    if (p->state != old->state || p->due != old->due || p->remind_at != old->remind_at || p->snooze_until != old->snooze_until) {
        ag_remind_drop_todo(c, old);
        ag_remind_hush(p, now);
    }
    d->t = p;
    pn_del(c, old);
    ag_store_todo(c, s, k, true);
    if (p->state == PNE_TODO_STATE_DELETED && d->chg == AG_CLEAN) td_del(c, s, k, true);
}

static int todo_commit(pn_core_t *c, agenda_t *s)
{
    ag_in_t *in = &s->in_todo; uint32_t seen = ++s->round; int64_t now = ag_now(c); int keep = 0, more = 0, idle = 0;
    /* 正在撤销期里的那条，手机也改了：撤销回去会盖掉手机的改动，所以这一步就算定了。它可能生成重复待办的下一次，要赶在数格子之前 */
    for (int i = 0; i < in->n && s->undo.on; i++)
        if (!strcmp(s->todo_new[i]->id, s->undo.id) && !pn_todo_same(s->todo_new[i], &s->undo.was)) undo_settle(c, s);
    idx_build(s);
    for (int i = 0; i < in->n; i++) {
        int k = idx_find(s, s->todo_new[i]->id);
        s->idx.at[i] = (int16_t)k;
        if (k >= 0) s->td[k].mark = seen; else more += s->todo_new[i]->state != PNE_TODO_STATE_DELETED;
    }
    for (int i = 0; i < PN_MAX_TODOS; i++) {
        const ag_td_t *d = &s->td[i];
        if (!d->t || gone(in, d, seen)) continue;
        keep++; idle += spare(d, seen);
    }
    if (keep + more - idle > PN_MAX_TODOS) return PN_E_NOSPACE;
    /* 从这里起不会再失败 */
    for (int i = 0; i < PN_MAX_TODOS; i++) if (gone(in, &s->td[i], seen)) {
        if (undoing(s, i)) undo_end(c, s);
        td_del(c, s, i, true);
    }
    make_room(c, s, keep + more - PN_MAX_TODOS, seen);
    for (int i = 0, free = 0; i < in->n; i++) {     /* 提到过的那几格一直没人动，at 还对得上 */
        pn_m_todo_t *p = s->todo_new[i]; int k = s->idx.at[i];
        s->todo_new[i] = NULL;
        if (k >= 0) { todo_meet(c, s, k, p, now); continue; }
        if (p->state == PNE_TODO_STATE_DELETED) { pn_del(c, p); continue; }
        ag_remind_hush(p, now);
        while (s->td[free].t) free++;               /* 上面算过，放得下 */
        ag_td_set(s, free, p);
        s->td[free].known = true;
        ag_store_todo(c, s, free, true);
    }
    in->n = 0;
    s->todo_rev = in->rev;
    return PN_OK;
}

static int on_todo_sync(pn_core_t *c, void *st, pn_rpc_t *r)
{
    agenda_t *s = st; pn_q_todo_sync_t *q = &s->q.todo; ag_in_t *in = &s->in_todo;
    if (ag_closed(c)) { r->err = PN_ERR_NOT_BOUND; return PN_E_STATE; }
    PN_DEC(r, todo_sync, q);
    if (q->first) todo_drop(c, s);
    int e = in_open(s, in, q->first, q->full, q->rev);
    if (!e) e = todo_take(c, s, r);
    if (!e && !q->more) e = todo_commit(c, s);
    if (e) { todo_drop(c, s); return e; }
    if (q->more) pn_timer_start(c, &in->t, HALF_MS, on_todo_late, s);
    else {
        todo_drop(c, s);
        synced(c, s);
        push_more(c, s);
        PN_LOGI(c, "待办第 %u 版，%d 条", (unsigned)s->todo_rev, s->n_td);
    }
    r->rsp = pn_r_todo_sync_enc(&(pn_r_todo_sync_t){ .rev = s->todo_rev, .n = (uint16_t)s->n_td });
    return PN_OK;
}

/* 手机来要一整份（换手机、重装）。按编号排着翻页，cursor = 上一页最后一条：翻到一半有增有减也不会漏、不会重 */
static int on_todo_pull(pn_core_t *c, void *st, pn_rpc_t *r)
{
    agenda_t *s = st; pn_q_todo_pull_t *q = &s->q.pull;
    if (ag_closed(c)) { r->err = PN_ERR_NOT_BOUND; return PN_E_STATE; }
    PN_DEC(r, todo_pull, q);
    if (q->cursor[0] && !pn_id_ok(q->cursor)) { r->field = "cursor"; return PN_E_ARG; }
    int cap = q->limit ? PN_MIN(q->limit, TD_BATCH) : TD_BATCH, n = 0; size_t size = 0;
    const char *last = q->cursor; cJSON *items = cJSON_CreateArray();
    pn_r_todo_pull_t o = { .items = items };
    for (;;) {
        const pn_m_todo_t *t = NULL;
        for (int i = 0; i < PN_MAX_TODOS; i++) if (s->td[i].t && strcmp(s->td[i].t->id, last) > 0 && (!t || strcmp(s->td[i].t->id, t->id) < 0)) t = s->td[i].t;
        if (!t) break;
        cJSON *j = n < cap ? pn_m_todo_enc(t) : NULL; char *txt = j ? cJSON_PrintUnformatted(j) : NULL;
        size_t k = txt ? strlen(txt) + 1 : 0;
        cJSON_free(txt);
        if (!k && !n) { cJSON_Delete(j); cJSON_Delete(items); return PN_E_NOMEM; }                    /* 一条都没放进去：回「还有下一页」的话，手机会一直要同一页 */
        if (!k || (n && size + k > PULL_ROOM)) { cJSON_Delete(j); o.has |= PN_R_TODO_PULL_HAS_NEXT; PN_COPY(o.next, last); break; }
        cJSON_AddItemToArray(items, j);
        size += k; n++; last = t->id;
    }
    r->rsp = pn_r_todo_pull_enc(&o);
    return PN_OK;
}

static cJSON *enc_track(pn_core_t *c, void *st)
{
    (void)c;
    const agenda_t *s = st; cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "items");
    for (int i = 0; i < s->n_track; i++) cJSON_AddItemToArray(a, pn_m_track_enc(&s->track[i]));
    return o;
}

/* 助理在跟进的几件。每次给一整份 */
static int track_read(agenda_t *s, const cJSON *items)
{
    int n = 0; const cJSON *j;
    if (cJSON_GetArraySize(items) > PN_MAX_TRACKS) return PN_E_ARG;
    cJSON_ArrayForEach(j, items) {
        pn_m_track_t *t = &s->track_new[n];
        if (pn_m_track_dec(j, t) || !raw_id(j)) return PN_E_ARG;
        tidy(t->title); tidy(t->hint); tidy(t->act.label);
        n++;
    }
    memcpy(s->track, s->track_new, sizeof s->track[0] * (size_t)n);
    s->n_track = n;
    return PN_OK;
}

static int on_track_put(pn_core_t *c, void *st, pn_rpc_t *r)
{
    agenda_t *s = st;
    if (ag_closed(c)) { r->err = PN_ERR_NOT_BOUND; return PN_E_STATE; }
    PN_DEC(r, track_put, &s->q.track);
    if (track_read(s, s->q.track.items)) { r->field = "items"; return PN_E_ARG; }
    pn_store_dirty(c, DOC_TRACK);
    show(c, s, NULL);
    return PN_OK;
}

/* ==================== 模块 ==================== */

static void forget(pn_core_t *c, agenda_t *s)
{
    cal_drop(c, s); todo_drop(c, s);
    undo_end(c, s);
    memset(&s->undo.was, 0, sizeof s->undo.was); s->undo.id[0] = 0;
    pn_timer_stop(c, &s->t_rem);
    for (int i = 0; i < s->n_ev; i++) pn_del(c, s->ev[i]);
    for (int i = 0; i < PN_MAX_TODOS; i++) { pn_del(c, s->td[i].t); memset(&s->td[i], 0, sizeof s->td[i]); }
    memset(s->track, 0, sizeof s->track); memset(&s->tmp, 0, sizeof s->tmp); memset(&s->op, 0, sizeof s->op); memset(&s->card, 0, sizeof s->card);
    memset(s->track_new, 0, sizeof s->track_new); memset(&s->q, 0, sizeof s->q);
    s->n_ev = s->n_td = s->n_track = 0;
    s->cal_rev = s->todo_rev = 0; s->cal_from = s->cal_to = s->sync_at = 0;
    ag_view_reset(s);
}

/* 换了一天：完成满 30 天的清掉。手机那边也是 30 天（docs/02 §11），不用互相通知 */
static void sweep(pn_core_t *c, agenda_t *s)
{
    int64_t now = ag_now(c);
    for (int i = 0; now && i < PN_MAX_TODOS; i++) {
        const ag_td_t *d = &s->td[i];
        if (spare(d, 0) && now - PN_MAX(d->t->done_at, d->t->updated_at) > KEEP_DONE_S) td_del(c, s, i, false);
    }
}

static int init(pn_core_t *c, void *st)
{
    agenda_t *s = st;
    s->c = c;
    pn_rpc_on(c, PN_OP_CAL_SYNC, on_cal_sync, s);
    pn_rpc_on(c, PN_OP_TODO_SYNC, on_todo_sync, s);
    pn_rpc_on(c, PN_OP_TODO_PULL, on_todo_pull, s);
    pn_rpc_on(c, PN_OP_TRACK_PUT, on_track_put, s);
    pn_store_bind(c, DOC_TRACK, enc_track, s);
    if (ag_closed(c)) return PN_OK;                 /* 没有主人：就算盘上还有上一个人的，也不读 */
    ag_store_load(c, s);
    cJSON *o = pn_store_read(c, DOC_TRACK);
    if (o && track_read(s, cJSON_GetObjectItemCaseSensitive(o, "items"))) s->n_track = 0;
    cJSON_Delete(o);
    return PN_OK;
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    if (ev->type != PN_EV_BOOT && ev->type != PN_EV_TIME && ev->type != PN_EV_WAKE) return;
    if (ev->type == PN_EV_BOOT) ag_store_now(c, st);
    ag_remind(c, st);
    pn_touch_page(c, PN_PG_AGENDA); pn_touch_ov(c, PN_OV_ACT);
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    agenda_t *s = st;
    switch (b->id) {
    case PN_BUS_WIPE:
        ag_store_drop(c, s);
        forget(c, s);
        if (pn_ov(c) == PN_OV_ACT) pn_ov_close(c);
        AG_BLANK(&pn_model(c)->agenda); AG_BLANK(&pn_model(c)->act);
        break;
    case PN_BUS_BOUND:
        ag_store_all(c, s);                         /* 换了主人：把空的写下去，盖掉可能没删干净的 */
        break;
    case PN_BUS_SESSION:
        cal_drop(c, s); todo_drop(c, s);            /* 发到一半断了的不要；刚连上的会从头发 */
        if (b->n) push_more(c, s);                  /* 发件箱里的先走，这些排在后面 */
        else if (s->cal_rev || s->todo_rev) { s->sync_at = ag_now(c); ag_store_dirty(c, s, AG_F_META, false); }
        break;
    case PN_BUS_TICK_MIN: push_more(c, s); ag_store_now(c, s); break;
    case PN_BUS_SCREEN: if (b->n < PN_SCR_DIM) ag_store_now(c, s); return;  /* 屏熄了就要睡，攒着的别再等 */
    case PN_BUS_DAY: s->day = 0; sweep(c, s); ag_remind(c, s); break;
    case PN_BUS_TIME_SET: s->day = 0; ag_remind(c, s); break;
    case PN_BUS_SETTINGS: ag_remind(c, s); return;
    case PN_BUS_POWER_OFF: undo_settle(c, s); ag_store_now(c, s); return;
    case PN_BUS_PAGE: ag_view_page(c, s, b->n); return;
    case PN_BUS_REC: case PN_BUS_ACT: break;        /* 「开录」变成「回到录音」；面板上写着办得怎么样 */
    default: return;
    }
    pn_touch_page(c, PN_PG_AGENDA); pn_touch_ov(c, PN_OV_ACT);
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in) { return ag_view_intent(c, st, in); }
static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms) { (void)ms; return ag_view_key(c, st, g); }
static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov) { ag_view_fill(c, st, m, page, ov); }

const pn_module_t pn_mod_agenda = {
    .name = "agenda", .state_size = sizeof(agenda_t), .pages = 1ULL << PN_PG_AGENDA, .ovs = 1u << PN_OV_ACT,
    .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = fill,
};
