/*
 * pn_card_view.c —— 推送卡的画面：CARD 弹层、「消息」页、「已处理」页。只把 pn_card.c 的状态变成能直接上屏的字，不改状态。
 * 文案照调研 01 的 1.4.5、1.4.6、1.4.19，换词照 0.4 节。
 */
#include "pn_card_i.h"
#include <string.h>

static int64_t now_s(pn_core_t *c) { return pn_epoch(c) / 1000; }

uint8_t pn_card_icon(uint8_t kind)
{
    static const uint8_t IC[PNE_CARD_KIND__N] = {
        [PNE_CARD_KIND_INFO] = PN_IC_SPARK, [PNE_CARD_KIND_JOIN] = PN_IC_VIDEO, [PNE_CARD_KIND_RIDE] = PN_IC_CAR, [PNE_CARD_KIND_PRICE] = PN_IC_PLANE,
        [PNE_CARD_KIND_TODO] = PN_IC_CHECK, [PNE_CARD_KIND_CALL] = PN_IC_PHONE, [PNE_CARD_KIND_RESUME] = PN_IC_MIC, [PNE_CARD_KIND_OTA] = PN_IC_UPLOAD,
        [PNE_CARD_KIND_STORAGE] = PN_IC_DISK,
    };
    return kind < PNE_CARD_KIND__N ? IC[kind] : PN_IC_SPARK;
}

/* 主钮、次钮。主页、弹层、消息页用同一份，免得三处说法不一样 */
void pn_card_btns(pn_core_t *c, const pn_m_card_t *m, pn_btn_vm_t *yes, pn_btn_vm_t *no)
{
    const card_t *s = pn_state(c, &pn_mod_card);
    bool off = pn_card_offline_join(c, m);
    memset(yes, 0, sizeof *yes); memset(no, 0, sizeof *no);
    PN_COPY(yes->label, off || !m->yes[0] ? "知道了" : m->yes);
    yes->on = !(s->chip.on && !strcmp(s->chip.id, m->id));      /* 手机正在改条件的那几秒按不动 */
    if (!off) PN_COPY(no->label, m->no);                        /* 没连手机时「不加入」也说不出去，只留一颗 */
    no->on = true;
}

uint8_t pn_card_chips(const pn_m_card_t *m, pn_chip_vm_t *out)
{
    int n = PN_MIN(m->n_chips, PN_MAX_CHIPS);
    for (int i = 0; i < n; i++) { PN_COPY(out[i].label, m->chips[i].label); out[i].sel = m->chips[i].sel; }
    return (uint8_t)n;
}

/* ==================== 弹层 ==================== */

static void fill_card(pn_core_t *c, const card_t *s, pn_card_vm_t *v)
{
    HOME_BLANK(v);
    const pn_m_card_t *m = pn_card_find(c, s->open);
    if (!m) return;
    int64_t t = now_s(c);
    const card_slot_t *k = NULL;
    for (int i = 0; i < PN_MAX_CARDS; i++) if (&s->k[i].m == m) k = &s->k[i];
    bool due = k && pn_card_due(k, t);
    PN_COPY(v->id, m->id);
    v->icon = pn_card_icon(m->kind);
    if (m->src[0]) PN_FMT(v->kicker, "助理 · %s", m->src); else PN_COPY(v->kicker, "助理");
    int more = pn_card_count(c) - (k && pn_card_live(c, k, t) ? 1 : 0);
    if (more > 0) PN_FMT(v->more, "还有 %d 件", more);
    PN_COPY(v->title, m->title[0] ? m->title : m->pill);
    const char *note = pn_card_note(c, m->id);
    bool off = pn_card_offline_join(c, m);
    v->tone = note || off ? PN_TONE_WARN : PN_TONE_T2;
    if (!note && off) PN_FMT(v->body, "%s%s%s", m->facts, m->facts[0] ? "。" : "", CARD_OFFLINE_JOIN);
    else PN_COPY(v->body, note ? note : m->body[0] ? m->body : m->facts);
    for (int i = 0; i < m->n_tl && i < (int)PN_ARRAY_LEN(v->tl); i++) {
        if (m->tl[i].at > 0) pn_fmt_hm(v->tl[v->n_tl].t, sizeof v->tl[0].t, m->tl[i].at * 1000, pn_tz(c));
        PN_COPY(v->tl[v->n_tl].label, m->tl[i].label);
        v->n_tl++;
    }
    v->n_chips = pn_card_chips(m, v->chips);
    pn_card_btns(c, m, &v->yes, &v->no);
    if (!v->yes.on) PN_COPY(v->hint, "正在让手机改，稍等");
    else PN_FMT(v->hint, "左键 ✓ %s · 右键 × %s%s", v->yes.label, due ? "先放着" : "关上", k && !k->own && pn_linked(c) ? " · 按住 AI 键改一句" : "");
}

/* ==================== 消息 ==================== */

enum { SECT_NOW = 0, SECT_SOON, SECT_MISSED, SECT_DONE };       /* pn_inbox_row_t.sect */

/* 每段里怎么排：建议按截止时间（离现在越近越先处理），没到点的按提醒时间，错过的最近的在前 */
static int64_t sort_key(const card_slot_t *k, int sect)
{
    const pn_m_card_t *m = &k->m;
    if (sect == SECT_SOON) return m->show_at;
    if (sect == SECT_MISSED) return -m->expire_at;
    return m->due_at ? m->due_at : m->expire_at ? m->expire_at : INT64_MAX;
}

static void row_now(pn_core_t *c, const card_slot_t *k, pn_inbox_row_t *r)
{
    const pn_m_card_t *m = &k->m;
    pn_btn_vm_t yes, no;
    pn_card_btns(c, m, &yes, &no);
    PN_COPY(r->tag, m->pri == 0 ? "现在" : m->pri == 1 ? "今天" : "参考");
    r->tone = m->pri == 0 ? PN_TONE_ACCENT : m->pri == 1 ? PN_TONE_T2 : PN_TONE_T3;
    PN_COPY(r->title, m->pill[0] ? m->pill : m->title);
    PN_COPY(r->sub, m->src[0] ? m->src : m->facts);
    if (k->knew && !pn_linked(c)) return;                       /* 已经说过「知道了」，没连上之前再按也没用 */
    bool ride = m->yes_run == PNE_RUN_RIDE_ESTIMATE || m->yes_run == PNE_RUN_RIDE_ORDER, price = m->yes_run == PNE_RUN_PRICE_QUERY || m->yes_run == PNE_RUN_PRICE_PICK;
    PN_COPY(r->btn, ride ? "看估价" : price ? "看方案" : yes.label);        /* 按下去只是打开，别写成「叫车」 */
}

static void row_soon(pn_core_t *c, const card_slot_t *k, pn_inbox_row_t *r)
{
    const pn_m_card_t *m = &k->m;
    char w[PN_S_SHORT];
    PN_COPY(r->title, m->title[0] ? m->title : m->pill);
    r->tone = PN_TONE_T3;
    if (pn_rec_on(c) && !m->loud) { PN_COPY(r->sub, "开会中 · 散会后再提醒你"); return; }
    pn_fmt_when(w, sizeof w, m->show_at * 1000, pn_epoch(c), pn_tz(c));
    int before = m->kind == PNE_CARD_KIND_JOIN && m->due_at > m->show_at ? (int)((m->due_at - m->show_at) / 60) : 0;
    if (before > 0 && before < 60) PN_FMT(r->sub, "%s 提醒你 · 会前 %d 分钟", w, before);
    else PN_FMT(r->sub, "%s 提醒你%s", w, m->kind == PNE_CARD_KIND_RIDE ? " · 按路上时间算好出发点" : "");
}

static void row_missed(pn_core_t *c, const card_slot_t *k, pn_inbox_row_t *r)
{
    const pn_m_card_t *m = &k->m;
    char w[8];
    PN_COPY(r->title, m->title[0] ? m->title : m->pill);
    r->tone = PN_TONE_T3;
    if (m->kind == PNE_CARD_KIND_JOIN && m->due_at) {
        pn_fmt_hm(w, sizeof w, m->due_at * 1000, pn_tz(c));
        PN_FMT(r->sub, "%s 的会已经开始，没来得及处理", w);
    } else PN_COPY(r->sub, m->kind == PNE_CARD_KIND_JOIN ? "会已经开始，没来得及处理" : m->kind == PNE_CARD_KIND_RIDE ? "该出发的时间过了，没叫车" : "时间过了，没来得及处理");
}

static bool done_today(pn_core_t *c, const card_done_t *d)
{
    int64_t t = now_s(c); int tz = pn_tz(c);
    return !t || !d->at || pn_day(d->at * 1000, tz) == pn_day(t * 1000, tz);       /* 没对过时就不分哪天 */
}

static int done_n(pn_core_t *c, const card_t *s) { int n = 0; for (int i = 0; i < s->n_done; i++) n += done_today(c, &s->done[i]); return n; }

static void fill_inbox(pn_core_t *c, const card_t *s, pn_inbox_vm_t *v)
{
    static void (*const ROW[])(pn_core_t *, const card_slot_t *, pn_inbox_row_t *) = { row_now, row_soon, row_missed };
    int64_t t = now_s(c);
    v->n = 0;
    for (int sect = SECT_NOW; sect <= SECT_MISSED; sect++) {
        const card_slot_t *o[PN_MAX_CARDS]; int n = 0;
        for (int i = 0; i < PN_MAX_CARDS; i++) {
            const card_slot_t *k = &s->k[i];
            if (!k->used || !pn_card_kind_on(c, k->m.kind)) continue;
            if ((pn_card_expired(k, t) ? SECT_MISSED : pn_card_due(k, t) ? SECT_NOW : SECT_SOON) != sect) continue;
            int j = n++;
            while (j > 0 && sort_key(o[j - 1], sect) > sort_key(k, sect)) { o[j] = o[j - 1]; j--; }
            o[j] = k;
        }
        for (int i = 0; i < n; i++) {
            pn_inbox_row_t *r = &v->rows[v->n++];
            memset(r, 0, sizeof *r);
            PN_COPY(r->id, o[i]->m.id);
            r->sect = (uint8_t)sect; r->icon = pn_card_icon(o[i]->m.kind);
            ROW[sect](c, o[i], r);
        }
        if (sect == SECT_NOW) PN_COPY(v->empty, n ? "" : pn_linked(c) ? "现在没有要你决定的事" : "手机没连上，先不推建议");
    }
    int n = done_n(c, s);
    if (n) PN_FMT(v->done_line, "处理过 %d 条 · 可回看", n); else PN_COPY(v->done_line, "还没有处理过的");
}

static void fill_done(pn_core_t *c, const card_t *s, pn_inbox_vm_t *v)
{
    v->n = 0;
    for (int i = s->n_done - 1; i >= 0; i--) {                  /* 刚处理的在最上面 */
        const card_done_t *d = &s->done[i];
        if (!done_today(c, d)) continue;
        pn_inbox_row_t *r = &v->rows[v->n++];
        memset(r, 0, sizeof *r);
        PN_COPY(r->id, d->id); PN_COPY(r->title, d->title); PN_COPY(r->sub, d->text);
        r->sect = SECT_DONE; r->icon = pn_card_icon(d->kind); r->tone = d->key == PNE_CARD_KEY_YES ? PN_TONE_T2 : PN_TONE_T3;
    }
    PN_COPY(v->empty, v->n ? "" : "还没有处理过的消息");
    PN_COPY(v->done_line, "今天处理过的建议和消息");
}

void pn_card_fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov)
{
    const card_t *s = st;
    if (ov == PN_OV_CARD) fill_card(c, s, &m->card);
    else if (page == PN_PG_INBOX) fill_inbox(c, s, &m->inbox);
    else if (page == PN_PG_INBOX_DONE) fill_done(c, s, &m->inbox);
}
