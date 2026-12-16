/*
 * pn_ai_save.c —— 没连手机时说的话。
 *
 *   命令（叫车、加待办）  记下来；连上以后每一句出一张「现在办吗」，按了才发给手机。隔了一阵子情况可能变了，不替他做主
 *   会上的备注            只是一句话，不办事：时间点当场就挂上，连上以后自己补发，字由手机写回来
 *
 * 声音在 ai/0.opus–ai/2.opus，哪一格装着什么写在 st/aisave.json。先有文件、后有索引；删的时候先去索引、后删文件：
 * 断电停在中间，多出来的只是没人认的文件，开机时清掉。
 */
#define PN_TAG "ai"
#include "pn_ai_i.h"
#include "pn_diag_gen.h"
#include <string.h>

#define DOC        "aisave"
#define DIR        "ai"
#define SWEEP_MS   1000                 /* 删文件没排上，过这么久再来 */
#define NOTE_TRIES 3                    /* 备注自己补发，不是断线却没成的，最多试几次。待样机定 */
#define MS_MAX     (PN_LATEST_S * 1000.0)

static const char *const PATH[AI_SAVES] = { DIR "/0.opus", DIR "/1.opus", DIR "/2.opus" };
static const char *path_of(const ai_t *s, const slot_t *v) { return PATH[v - s->slot]; }
static bool vacant(const slot_t *v) { return !v->used && !v->busy && !v->trash; }
static bool is_note(const slot_t *v) { return v->b.kind == PNE_VOICE_KIND_NOTE; }

static void offer(pn_core_t *c, ai_t *s);

/* ==================== 存盘 ==================== */

#define F(f, H) { #f, offsetof(pn_p_ai_begin_t, f), sizeof(((pn_p_ai_begin_t *)0)->f), PN_P_AI_BEGIN_HAS_##H }
static const struct { const char *k; size_t off, cap; uint64_t has; } FIELD[] = {
    F(page, PAGE), F(card_id, CARD_ID), F(event_id, EVENT_ID), F(todo_id, TODO_ID), F(act_id, ACT_ID), F(call_id, CALL_ID), F(rec_id, REC_ID),
};
#undef F

static cJSON *enc(pn_core_t *c, void *st)
{
    const ai_t *s = st;
    cJSON *j = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(j, "v");
    for (int i = 0; a && i < AI_SAVES; i++) {
        const slot_t *v = &s->slot[i];
        if (!v->used) continue;
        cJSON *o = cJSON_CreateObject();
        if (!cJSON_AddItemToArray(a, o)) { cJSON_Delete(o); a = NULL; break; }
        bool ok = cJSON_AddNumberToObject(o, "i", i) && cJSON_AddStringToObject(o, "kind", pn_enum_str(PN_EN_VOICE_KIND, v->b.kind))
            && cJSON_AddNumberToObject(o, "at", (double)v->at) && cJSON_AddNumberToObject(o, "to", (double)v->to)
            && cJSON_AddNumberToObject(o, "ms", v->ms) && cJSON_AddNumberToObject(o, "rec_ms", v->b.rec_ms)
            && cJSON_AddStringToObject(o, "ck", v->ck) && cJSON_AddNumberToObject(o, "rev", v->rev);
        for (size_t k = 0; ok && k < PN_ARRAY_LEN(FIELD); k++) if (v->b.has & FIELD[k].has) ok = cJSON_AddStringToObject(o, FIELD[k].k, (const char *)&v->b + FIELD[k].off);
        if (!ok) a = NULL;
    }
    if (a) return j;
    cJSON_Delete(j);                                            /* 内存不够：返回 NULL，store 过一会儿再来 */
    return NULL;
}

static double num(const cJSON *o, const char *k, double max) { double d = pn_jn(o, k, 0); return d > 0 && d <= max ? d : 0; }

static void load(slot_t *v, const cJSON *o)
{
    const char *kind = pn_js(o, "kind", "");
    v->b.kind = !strcmp(kind, "note") ? PNE_VOICE_KIND_NOTE : !strcmp(kind, "edit") ? PNE_VOICE_KIND_EDIT : PNE_VOICE_KIND_ASK;
    v->at = (int64_t)num(o, "at", MS_MAX); v->to = (int64_t)num(o, "to", MS_MAX);
    v->ms = (uint32_t)PN_MIN(num(o, "ms", MS_MAX), AI_LISTEN_MS); v->rev = (uint32_t)num(o, "rev", INT32_MAX);
    v->b.rec_ms = (uint32_t)num(o, "rec_ms", INT32_MAX);
    if (is_note(v)) v->b.has |= PN_P_AI_BEGIN_HAS_REC_MS;
    PN_COPY(v->ck, pn_js_id(o, "ck"));
    for (size_t k = 0; k < PN_ARRAY_LEN(FIELD); k++) {
        const char *t = pn_js_id(o, FIELD[k].k);
        if (!*t) continue;
        pn_copy((char *)&v->b + FIELD[k].off, t, FIELD[k].cap);
        v->b.has |= FIELD[k].has;
    }
    v->used = true;
}

void pn_ai_save_init(pn_core_t *c, ai_t *s)
{
    const pn_port_t *p = pn_port(c);
    pn_stat_t st;
    int e = p->fs->mkdirs(p->ctx, PN_VOL_DATA, DIR);
    if (e && e != PN_E_EXIST) PN_LOGE(c, "建不了 " DIR "：%s", pn_err_name(e));
    cJSON *j = pn_store_read(c, DOC);
    const cJSON *o;
    cJSON_ArrayForEach(o, cJSON_GetObjectItemCaseSensitive(j, "v")) {
        double i = pn_jn(o, "i", -1);
        if (i >= 0 && i < AI_SAVES && !s->slot[(int)i].used) load(&s->slot[(int)i], o);
    }
    cJSON_Delete(j);
    pn_store_bind(c, DOC, enc, s);
    for (int i = 0; i < AI_SAVES; i++) {
        bool there = !p->fs->stat_(p->ctx, PN_VOL_DATA, PATH[i], &st) && st.size;
        if (there == s->slot[i].used) continue;
        if (s->slot[i].used) { memset(&s->slot[i], 0, sizeof s->slot[i]); pn_store_dirty(c, DOC); }       /* 声音没了，问了也没法办 */
        else p->fs->unlink_(p->ctx, PN_VOL_DATA, PATH[i]);                                              /* 没人认的 */
    }
}

/* ==================== 删文件 ==================== */

/* 正在往闪存写、有文件等着删：关机、清空都等一等 */
static void hold(pn_core_t *c, ai_t *s)
{
    bool on = false;
    for (int i = 0; i < AI_SAVES; i++) on |= s->slot[i].trash || (s->slot[i].busy && !s->slot[i].used);
    if (on == s->settling) return;
    s->settling = on;
    pn_settling(c, "ai", on);
}

typedef struct { pn_core_t *c; const pn_port_t *p; bool del[AI_SAVES]; int err; } sweep_t;

static void sweep(pn_core_t *c, ai_t *s);

static void sweep_work(void *arg)
{
    sweep_t *w = arg;
    for (int i = 0; i < AI_SAVES; i++) {
        int e = w->del[i] ? w->p->fs->unlink_(w->p->ctx, PN_VOL_DATA, PATH[i]) : PN_OK;
        if (e && e != PN_E_NOTFOUND) w->err = e;
    }
}

static void sweep_done(void *arg)
{
    sweep_t *w = arg;
    pn_core_t *c = w->c; ai_t *s = pn_ai(c);
    if (w->err) PN_LOGE(c, "存着的话没删掉：%s", pn_err_name(w->err));           /* 索引里已经没有它了，开机时会再删一次 */
    s->sweeping = false;
    for (int i = 0; i < AI_SAVES; i++) if (w->del[i]) s->slot[i].trash = false;
    pn_del(c, w);
    sweep(c, s);
}

static void on_sweep(pn_core_t *c, void *arg) { sweep(c, arg); }

/* voice 还在读写的先放着，等它说完事了（saved、sent）再来 */
static void sweep(pn_core_t *c, ai_t *s)
{
    sweep_t *w = NULL;
    bool any = false;
    for (int i = 0; i < AI_SAVES; i++) any |= s->slot[i].trash && !s->slot[i].busy;
    hold(c, s);
    if (!any || s->sweeping) return;
    if ((w = pn_new(c, sizeof *w)) != NULL) {
        w->c = c; w->p = pn_port(c);
        for (int i = 0; i < AI_SAVES; i++) w->del[i] = s->slot[i].trash && !s->slot[i].busy;
        s->sweeping = true;
        if (pn_job(c, PN_LANE_DATA, sweep_work, sweep_done, w) >= 0) return;
        s->sweeping = false;
        pn_del(c, w);
    }
    pn_timer_start(c, &s->t_sweep, SWEEP_MS, on_sweep, s);
}

static void drop(pn_core_t *c, ai_t *s, slot_t *v)
{
    v->used = false; v->trash = true;
    pn_store_dirty(c, DOC);
    sweep(c, s);
}

/* ==================== 记下 ==================== */

bool pn_ai_save_full(const ai_t *s)
{
    for (int i = 0; i < AI_SAVES; i++) if (vacant(&s->slot[i])) return false;
    return true;
}

/* 存或者发到一半清空了：不再说话、不再问，只管删。清空的消息先到 voice 那里，所以这时 trash 可能还没标上 */
static bool given_up(pn_core_t *c, ai_t *s, slot_t *v)
{
    if (pn_wiping(c)) { v->used = false; v->trash = true; }
    if (v->trash) sweep(c, s);
    return v->trash;
}

static void saved(pn_core_t *c, void *arg, int err)
{
    ai_t *s = pn_ai(c); slot_t *v = arg;
    bool here = s->saving == v && s->st == AI_THINK;
    int n = 0;
    v->busy = false;
    if (given_up(c, s, v)) return;
    v->used = !err; v->trash = err != 0;
    for (int i = 0; i < AI_SAVES; i++) n += s->slot[i].used;
    if (err) PN_LOGE(c, "这句话没存下：%s", pn_err_name(err)); else pn_store_dirty(c, DOC);
    pn_trace(c, PN_T_PTT_SAVE, !err, err ? err : n, 0);
    if (here && err) { pn_ai_say(c, s, PN_AI_FAIL, AI_CARD_MS, "没连上", "这句没记下来", "连上手机以后再说一遍。"); pn_fx(c, PN_HAP_EDGE); }
    else if (here) pn_ai_say(c, s, PN_AI_OFFLINE, AI_CARD_MS, "没连上", "连不上手机", "这句话先记下，连上后问过你再办。");
    sweep(c, s);
    offer(c, s);                                                /* 写的时候正好连上了 */
}

bool pn_ai_save(pn_core_t *c, ai_t *s)
{
    ask_t *a = s->cur; slot_t *v = NULL;
    int h = s->h;
    s->h = 0;
    a->dead = true;                                             /* 手机没听全这一句；补发时是新的一句 */
    for (int i = 0; i < AI_SAVES && !v; i++) if (vacant(&s->slot[i])) v = &s->slot[i];
    if (!v) {                                                   /* 说到一半断的，而前面已经存满了 */
        pn_voice_end(c, h, true);
        pn_trace(c, PN_T_PTT_SAVE, false, PN_E_NOSPACE, 0);
        if (a->b.kind == PNE_VOICE_KIND_NOTE) return false;
        pn_ai_say(c, s, PN_AI_OFFLINE, AI_CARD_MS, "没连上", "这句没记下来", "已经记着 3 句了。连上手机以后再说一遍。");
        pn_fx(c, PN_HAP_EDGE);
        return false;
    }
    memset(v, 0, sizeof *v);
    v->busy = true; v->b = a->b; v->ms = a->ms; v->rev = 1;
    v->at = a->at; v->to = a->at ? a->at + AI_SAVE_KEEP_MS : 0;
    if (!is_note(v)) { s->saving = v; pn_ai_think(c, s, AI_THINK_MS); }
    hold(c, s);
    int r = pn_voice_save(c, h, path_of(s, v), saved, v);       /* saved 可能当场就回来 */
    if (r < 0) { pn_voice_end(c, h, true); saved(c, v, r); }
    return v->busy || v->used;
}

/* ==================== 补发 ==================== */

static void sent(pn_core_t *c, void *arg, int err)
{
    ai_t *s = pn_ai(c); slot_t *v = arg;
    v->busy = false;
    if (given_up(c, s, v)) return;
    ask_t *a = pn_ai_find(s, v->req);
    bool here = s->st == AI_THINK && a && a == s->cur;
    if (!err) {
        drop(c, s, v);
        if (a) a->up_at = pn_now(c);
        if (here && !a->done) pn_ai_think(c, s, AI_THINK_MS);
        offer(c, s);                                            /* 后面还有备注没补 */
        return;
    }
    PN_LOGW(c, "存着的话没发出去：%s", pn_err_name(err));
    if (a) a->dead = true;                                      /* 手机只听到半句，它回什么都不算 */
    v->wait = true;
    if (is_note(v)) {
        if (err != PN_E_LINK && err != PN_E_AGAIN && err != PN_E_STATE && ++v->tries >= NOTE_TRIES) drop(c, s, v);     /* 多半是文件坏了，别一直试 */
        return;
    }
    pn_card_result(c, v->ck, "没发出去，过会儿再问你", false);
    if (!here) return;
    pn_ai_say(c, s, PN_AI_OFFLINE, AI_CARD_MS, "没连上", "没发出去", "这句还留着，过会儿再问你。");
    pn_fx(c, PN_HAP_EDGE);
}

/* 按存着的样子重说一遍。编号换新的；时间是当时的：他说的「明天」是那天的明天 */
static void redo(pn_core_t *c, ai_t *s, slot_t *v, bool here)
{
    ask_t *a = pn_ai_ask(s);
    a->b = v->b; a->ms = v->ms; a->at = v->at; a->redo = true;
    a->b.at = v->at / 1000;
    pn_new_id(c, a->b.req_id, "rq-");
    PN_COPY(a->ck, v->ck); PN_COPY(v->req, a->b.req_id);
    v->busy = true;
    v->rev++;                                                   /* 没发成、发到一半断电，再问时得是一张新的：原来那张已经拍过板了 */
    pn_store_dirty(c, DOC);
    if (here) {
        pn_ai_leave(c, s);
        s->cur = a; s->heard[0] = 0; s->under = PN_OV_NONE;
        pn_ai_think(c, s, AI_SEND_MS);
    }
    int r = pn_voice_replay(c, path_of(s, v), &a->b, sent, v);
    if (r < 0) sent(c, v, r);
}

void pn_ai_resume(pn_core_t *c, const char *card_id, bool yes)
{
    ai_t *s = pn_ai(c); slot_t *v = NULL;
    for (int i = 0; i < AI_SAVES; i++) if (s->slot[i].used && card_id && *card_id && !strcmp(s->slot[i].ck, card_id)) v = &s->slot[i];
    if (!v || v->busy) return;
    if (!yes) { drop(c, s, v); return; }
    pn_ai_tidy(c, s);
    redo(c, s, v, !s->held && s->st != AI_LISTEN && pn_screen(c) >= PN_SCR_DIM);      /* 他正说着下一句：后台办，不抢屏 */
}

/* ==================== 问「现在办吗」 ==================== */

static void ask_card(pn_core_t *c, ai_t *s, slot_t *v)
{
    pn_m_card_t *k = &s->u.card;
    int64_t e = pn_epoch(c);
    char when[PN_S_SHORT] = "";
    if (v->ck[0] && pn_card_find(c, v->ck)) return;             /* 正在问 */
    if (!v->ck[0]) { pn_new_id(c, v->ck, "ck-"); pn_store_dirty(c, DOC); }
    memset(k, 0, sizeof *k);
    PN_COPY(k->id, v->ck); k->rev = v->rev;
    k->kind = PNE_CARD_KIND_RESUME; k->pri = 1;
    k->expire_at = v->to / 1000;
    PN_COPY(k->pill, "刚才那句，现在办吗");
    PN_COPY(k->title, "刚才没网时你说了一句，现在办吗");
    if (v->at && e) pn_fmt_when(when, sizeof when, v->at, e, pn_tz(c));
    PN_FMT(k->body, "%s%s%u 秒。按了就发给手机去办。", when, when[0] ? " 说的，" : "说了 ", (unsigned)((v->ms + 500) / 1000));
    PN_COPY(k->src, "按住说话"); PN_COPY(k->yes, "现在办"); PN_COPY(k->no, "不办了");
    k->yes_run = PNE_RUN_RESUME_DO; k->no_run = PNE_RUN_RESUME_DROP;
    k->has = PN_M_CARD_HAS_BODY | PN_M_CARD_HAS_SRC | PN_M_CARD_HAS_NO | PN_M_CARD_HAS_YES_RUN | PN_M_CARD_HAS_NO_RUN;
    int r = pn_card_put(c, k);
    if (r < 0) PN_LOGW(c, "「现在办吗」没放进去：%s", pn_err_name(r));          /* 卡都占满了：过一分钟再来 */
}

static void offer(pn_core_t *c, ai_t *s)
{
    bool sending = false;
    if (!pn_linked(c) || s->off) return;
    for (int i = 0; i < AI_SAVES; i++) sending |= s->slot[i].used && s->slot[i].busy;
    for (int i = 0; i < AI_SAVES; i++) {
        slot_t *v = &s->slot[i];
        if (!v->used || v->busy || v->wait) continue;
        if (!is_note(v)) { ask_card(c, s, v); continue; }
        if (!sending) { sending = true; redo(c, s, v, false); }         /* 一句一句来，发完一句 sent 会再叫这里 */
    }
}

void pn_ai_save_tick(pn_core_t *c, ai_t *s)
{
    int64_t e = pn_epoch(c);
    for (int i = 0; i < AI_SAVES; i++) {
        slot_t *v = &s->slot[i];
        if (!v->used || v->busy) continue;
        v->wait = false;
        if (e && !v->to) { v->to = e + AI_SAVE_KEEP_MS; pn_store_dirty(c, DOC); }       /* 说的时候还没对过时：从现在起算一天 */
        if (!e || e < v->to) continue;
        pn_card_drop(c, v->ck);
        drop(c, s, v);
    }
    offer(c, s);
}

void pn_ai_save_wipe(pn_core_t *c, ai_t *s)
{
    for (int i = 0; i < AI_SAVES; i++) {
        bool busy = s->slot[i].busy;
        memset(&s->slot[i], 0, sizeof s->slot[i]);
        s->slot[i].busy = busy; s->slot[i].trash = true;
    }
    sweep(c, s);
}
