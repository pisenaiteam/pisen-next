/*
 * pn_home.c —— 主页（三档面板）和展开档里的对话。
 *
 * 主页一次只说一件事，按要紧程度挑：没绑定 → 要你决定的卡 → 安静（攒着几件）→ 手机没连上 → 没对时 → 快没电了 → 接下来有什么。
 * 胶囊（收起档）和气泡（平时档）说的是同一件事；有车时胶囊让给车。刚拍过板、又没有下一张卡时，气泡先说几秒那件办得怎么样。
 * 文案照调研 01 的 1.4.4、2.5。
 *
 * 对话存最近 30 条：手机发来的（talk_put）和背夹自己加的（拍板、办事结果）按时间混在一起，同一个编号再来就是更新。
 */
#define PN_TAG "home"
#include "pn_home_i.h"
#include <string.h>

#define RIGHT_GAP_MS 1500                /* 离上一下右键不到这么久，多半是连着按回来的，不亮名片（调研 01 第 2.9 节第 3 条） */
#define NOTE_MS      6000                /* 临时说明停多久，同 pn_card.c */
#define TALK_PUT_MAX 8                   /* talk_put 一次最多几条（docs/02a） */
#define TALK_GAP_S   300                 /* 对话里隔了这么久才再写一次时间。待样机定 */
#define TALK_AHEAD_S 86400               /* 说过的话不可能比现在晚；留一天给两边时钟的误差 */
#define DOC_TALK     "talk"

typedef struct {
    pn_m_talk_t talk[PN_MAX_TALK];       /* 旧的在前 */
    int         n;
    uint8_t     voice; char heard[PN_S_LINE];
    int64_t     right_at;                /* 上一下右键，或者回到主页的时刻（pn_now） */
    char        note[PN_S_HINT]; uint8_t note_page;
    pn_timer_t  t_note;
    pn_m_talk_t tmp;                     /* 解码和新加一条时用，0.8 KB，不放栈上 */
} home_t;

static home_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_home); }

/* ==================== 对话 ==================== */

static bool talk_ok(pn_core_t *c, const pn_m_talk_t *t)
{
    int64_t now = pn_epoch(c) / 1000;
    if (!pn_id_ok(t->id) || (!t->text[0] && !t->head[0])) return false;
    return !t->at || (t->at >= PN_EPOCH_MIN && (!now || t->at <= now + TALK_AHEAD_S));
}

/* 放进去：同一个编号就是更新；新的按时间插，没对过时的（at = 0）排在来的时候的位置。满了丢最旧的 */
static void talk_set(home_t *s, const pn_m_talk_t *t)
{
    int64_t at = t->at;
    for (int i = 0; i < s->n; i++) {
        if (strcmp(s->talk[i].id, t->id)) continue;
        if (!at || at == s->talk[i].at) { at = s->talk[i].at; s->talk[i] = *t; s->talk[i].at = at; return; }
        memmove(&s->talk[i], &s->talk[i + 1], sizeof *t * (size_t)(s->n - 1 - i));
        s->n--;
        break;
    }
    int p = s->n;
    while (p > 0 && at && s->talk[p - 1].at > at) p--;
    if (s->n >= PN_MAX_TALK) {
        if (!p) return;                                         /* 比留着的都旧 */
        memmove(&s->talk[0], &s->talk[1], sizeof *t * (size_t)(s->n - 1));
        s->n--; p--;
    }
    memmove(&s->talk[p + 1], &s->talk[p], sizeof *t * (size_t)(s->n - p));
    s->talk[p] = *t;
    s->n++;
}

static int on_talk_put(pn_core_t *c, void *st, pn_rpc_t *r)
{
    home_t *s = st; pn_q_talk_put_t q; const cJSON *e;
    PN_DEC(r, talk_put, &q);
    /* 先全查一遍再放：一条坏的就整批退回，不留半批 */
    int n = 0;
    cJSON_ArrayForEach(e, q.items) {
        if (n++ >= TALK_PUT_MAX) break;
        if (pn_m_talk_dec(e, &s->tmp) || !talk_ok(c, &s->tmp) || !pn_id_ok(pn_js(e, "id", ""))) { r->field = "items"; return PN_E_ARG; }
    }
    if (!n) return PN_OK;
    n = 0;
    cJSON_ArrayForEach(e, q.items) {
        if (n++ >= TALK_PUT_MAX) break;
        pn_m_talk_dec(e, &s->tmp);
        talk_set(s, &s->tmp);
    }
    pn_store_dirty(c, DOC_TALK);
    pn_touch_page(c, PN_PG_HOME);
    return PN_OK;
}

void pn_talk_add(pn_core_t *c, uint8_t who, const char *head, const char *text, const pn_m_btn_t *link)
{
    home_t *s = S(c);
    if ((!(head && *head) && !(text && *text)) || pn_wiping(c)) return;     /* 正在清空：晚到的话不留给下一位 */
    memset(&s->tmp, 0, sizeof s->tmp);
    pn_new_id(c, s->tmp.id, "tk-");
    s->tmp.who = who < PNE_TALK_WHO__N ? who : PNE_TALK_WHO_SYS;
    s->tmp.at = pn_epoch(c) / 1000;
    if (head && *head) { PN_COPY(s->tmp.head, head); s->tmp.has |= PN_M_TALK_HAS_HEAD; }
    PN_COPY(s->tmp.text, text);
    if (link && link->label[0]) { s->tmp.link = *link; s->tmp.has |= PN_M_TALK_HAS_LINK; }
    talk_set(s, &s->tmp);
    pn_store_dirty(c, DOC_TALK);
    pn_touch_page(c, PN_PG_HOME);
}

void pn_talk_voice(pn_core_t *c, uint8_t voice, const char *heard)
{
    home_t *s = S(c);
    s->voice = voice > 2 || pn_wiping(c) ? 0 : voice;
    PN_COPY(s->heard, s->voice ? heard : "");
    pn_touch_page(c, PN_PG_HOME);
}

/* 时间只在隔了一会儿、或换了一天时写，不然每句上面都有一行。今天写几点，昨天写「昨天」，更早写日期 */
static void fill_talk(pn_core_t *c, const home_t *s, pn_home_vm_t *v)
{
    int64_t e = pn_epoch(c), last = 0;
    int tz = pn_tz(c), today = e ? pn_day(e, tz) : 0;
    for (int i = 0; i < s->n; i++) {
        const pn_m_talk_t *t = &s->talk[i];
        pn_talk_vm_t *o = &v->talk[v->n_talk++];
        PN_COPY(o->id, t->id); PN_COPY(o->head, t->head); PN_COPY(o->text, t->text);
        o->who = t->who; o->undone = t->undone;
        if ((t->has & PN_M_TALK_HAS_LINK) && !t->undone) PN_COPY(o->link, t->link.label);
        if (!t->at || !e) continue;
        int d = pn_day(t->at * 1000, tz);
        if (last && d == pn_day(last * 1000, tz) && (d != today || t->at - last < TALK_GAP_S)) continue;
        last = t->at;
        pn_tm_t w; pn_tm(t->at * 1000, tz, &w);
        if (d == today) PN_FMT(o->at, "%02d:%02d", w.hour, w.min);
        else if (d == today - 1) PN_COPY(o->at, "昨天");
        else PN_FMT(o->at, "%02d-%02d", w.mon, w.day);
    }
}

/* 对话里的按钮 */
static void talk_link(pn_core_t *c, const home_t *s, const char *id)
{
    int i = 0;
    while (i < s->n && strcmp(s->talk[i].id, id)) i++;
    if (i >= s->n || !(s->talk[i].has & PN_M_TALK_HAS_LINK) || s->talk[i].undone) { pn_fx(c, PN_HAP_EDGE); return; }
    pn_m_btn_t b = s->talk[i].link;                             /* 抄一份：办事的模块会往对话里加话，原来那条会挪位置 */
    const char *ref = pn_id_ok(b.arg) ? b.arg : NULL;           /* 按钮只有一个 arg：是编号就当对象（哪个会、哪条记录），不是就只当说明 */
    int r = PN_OK;
    if (b.has & PN_M_BTN_HAS_DO) r = pn_act_run(c, &b.do_, ref);
    else switch (b.run) {
        case PNE_RUN_NONE: break;
        /* 花钱的只打开那张卡，不从一句旧对话里直接下单、取消 */
        case PNE_RUN_RIDE_ESTIMATE: case PNE_RUN_RIDE_ORDER: case PNE_RUN_RIDE_CANCEL:
            if (pn_linked(c) || pn_ride(c)) pn_ride_open(c, NULL, ref); else r = PN_E_LINK;
            break;
        case PNE_RUN_PRICE_QUERY: case PNE_RUN_PRICE_PICK:
            if (pn_linked(c)) pn_price_open(c, NULL, ref); else r = PN_E_LINK;
            break;
        default: r = pn_act_do(c, b.run, NULL, ref, b.arg, true);
    }
    if (r >= 0) return;
    pn_home_say(c, PN_PG_HOME, r == PN_E_LINK ? "手机没连上，连上以后再点" : "没办成，再点一次");
    pn_fx(c, PN_HAP_EDGE);
}

/* ==================== 主页说什么 ==================== */

static void note_end(pn_core_t *c, void *arg)
{
    ((home_t *)arg)->note[0] = 0;
    pn_touch_page(c, PN_PG_HOME); pn_touch_page(c, PN_PG_APPS);
}

void pn_home_say(pn_core_t *c, pn_page_t page, const char *text)
{
    home_t *s = S(c);
    PN_COPY(s->note, text); s->note_page = (uint8_t)page;
    pn_timer_start(c, &s->t_note, NOTE_MS, note_end, s);
    pn_touch_page(c, page);
}

void pn_home_brief(char *dst, size_t cap, const char *title)
{
    size_t n = 0;
    for (int k = 0; k < 12 && title[n]; k++) { n++; while (((unsigned char)title[n] & 0xC0) == 0x80) n++; }
    pn_fmt(dst, cap, "%.*s%s", (int)n, title, title[n] ? "…" : "");
}

static void come_at(pn_core_t *c, char *dst, size_t cap, const pn_m_card_t *m)
{
    char w[8];
    pn_fmt_hm(w, sizeof w, m->show_at * 1000, pn_tz(c));
    const char *what = "提醒你";
    switch (m->kind) {
    case PNE_CARD_KIND_JOIN:  what = "叫你入会"; break;
    case PNE_CARD_KIND_RIDE:  what = "提醒叫车"; break;
    case PNE_CARD_KIND_PRICE: what = "提醒订票"; break;
    case PNE_CARD_KIND_CALL:  what = "提醒回电话"; break;
    default: break;
    }
    pn_fmt(dst, cap, "%s %s", w, what);
}

/* 没有要决定的事：说接下来有什么。只说今天的 */
static void idle(pn_core_t *c, pn_home_vm_t *v)
{
    int tz = pn_tz(c), done = pn_card_done_today(c);
    const pn_m_card_t *soon[2];
    int n = pn_card_soon(c, soon, 2);
    const pn_m_event_t *on = pn_home_event(c, HOME_EV_NOW), *next = pn_home_event(c, HOME_EV_ANY);
    char w[8] = "", name[PN_S_NAME] = "", lead[PN_S_HEAD], come[PN_S_HEAD] = "";
    if (on || next) {
        pn_fmt_hm(w, sizeof w, (on ? on->end : next->start) * 1000, tz);
        pn_home_brief(name, sizeof name, on ? on->title : next->title);
    }
    if (on) PN_FMT(v->pill, "%s · 到 %s", name, w);
    else if (next) PN_FMT(v->pill, "%s %s", w, name);
    else PN_COPY(v->pill, done ? "都办完了" : "今天没别的事了");

    if (n) {
        char a[PN_S_NAME], b[PN_S_NAME] = "";
        come_at(c, a, sizeof a, soon[0]);
        if (n > 1) come_at(c, b, sizeof b, soon[1]);
        PN_FMT(come, "到点我来：%s%s%s", a, n > 1 ? "，" : "", b);
    }
    if (on) PN_FMT(lead, "现在是「%s」，到 %s", name, w); else PN_COPY(lead, done ? "办好了" : "现在没事");
    if (n) PN_FMT(v->info, "%s。%s", lead, come);
    else if (on) PN_COPY(v->info, lead);
    else if (next) PN_FMT(v->info, "%s。下一件：%s %s", lead, w, name);
    else PN_COPY(v->info, done ? "都办完了，有事我再叫你" : "今天没别的事了，有事我再叫你");
}

/* 安静的时候说原因。几样同时有，说最要紧的那个 */
static void quiet_line(pn_core_t *c, pn_home_vm_t *v)
{
    int n = pn_card_held(c);
    bool night = !pn_rec_on(c) && !pn_call_on(c) && !pn_set(c)->dnd;
    const char *why = pn_rec_on(c) ? "开会中" : pn_call_on(c) ? "通话中" : night ? "夜里" : "勿扰中";
    if (n) {
        PN_FMT(v->info, "%s，攒着 %d 件，%s", why, n, night ? "早上再说" : "结束再说");
        PN_FMT(v->pill, "攒着 %d 件", n);
    } else {
        PN_FMT(v->info, "%s，先不打扰你", why);
        PN_COPY(v->pill, "先不打扰");
    }
    if (!pn_linked(c)) PN_COPY(v->pill, "手机没连上");            /* 胶囊只有一句话的地方，这个更要紧 */
}

static void card_lines(pn_core_t *c, const pn_m_card_t *m, pn_home_vm_t *v)
{
    v->has_card = true;
    PN_COPY(v->card_id, m->id);
    PN_COPY(v->pill, m->pill[0] ? m->pill : m->title);
    PN_COPY(v->say, pn_card_offline_join(c, m) ? CARD_OFFLINE_JOIN : m->say[0] ? m->say : m->title[0] ? m->title : m->pill);
    /* 上面那句说事实，下面那句说建议。手机没给事实时，找一句和建议不一样的 */
    const char *fact[] = { m->facts, m->pill, m->title, m->body }, *info = "有件事要你定";
    for (int i = 0; i < (int)PN_ARRAY_LEN(fact); i++) if (fact[i][0] && strcmp(fact[i], v->say)) { info = fact[i]; break; }
    const char *note = pn_card_note(c, m->id);
    PN_COPY(v->info, note ? note : info);
    pn_card_btns(c, m, &v->yes, &v->no);
    v->n_chips = pn_card_chips(m, v->chips);
}

static void fill_home(pn_core_t *c, const home_t *s, pn_home_vm_t *v)
{
    HOME_BLANK(v);
    const pn_m_card_t *k = pn_card_top(c);
    bool quiet = pn_quiet(c), linked = pn_linked(c);
    int done = pn_card_done_today(c);
    v->sheet = (uint8_t)pn_sheet(c);
    v->has_status = pn_ride_line(c, v->status_head, sizeof v->status_head, v->status_text, sizeof v->status_text, &v->status_tone);

    bool meta = false;
    if (!pn_bound(c)) {
        PN_COPY(v->info, "还没绑定手机。打开手机 App，添加这台背夹");
        PN_COPY(v->pill, "还没绑定");
    } else if (k && !quiet) card_lines(c, k, v);
    else if (k) {                                               /* 安静时只有「该出发了」会到这里：不出建议卡，点气泡再打开 */
        pn_btn_vm_t yes, no;
        pn_card_btns(c, k, &yes, &no);
        PN_COPY(v->card_id, k->id);
        PN_COPY(v->pill, k->pill[0] ? k->pill : k->title);
        PN_FMT(v->info, "%s。点这里%s", v->pill, yes.label);
    } else if (quiet) quiet_line(c, v);
    else if (!linked) {
        PN_COPY(v->info, pn_epoch(c) ? "手机没连上，连上以后我再找你" : "手机没连上，时间也还没对上。连上手机就好");
        PN_COPY(v->pill, "手机没连上");
    } else if (!pn_epoch(c)) {
        PN_COPY(v->info, "正在和手机对时间，稍等");
        PN_COPY(v->pill, "正在对时间");
    } else if (pn_batt_low(c)) {
        PN_FMT(v->info, "电量只剩 %d%%，先充一会儿吧", pn_batt(c));
        PN_FMT(v->pill, "电量 %d%%", pn_batt(c));
        meta = true;
    } else { idle(c, v); meta = true; }
    if (meta) { if (done) PN_FMT(v->meta, "今天替你办了 %d 件 · 往上拉看今天的对话", done); else PN_COPY(v->meta, "往上拉看今天的对话"); }
    const char *echo = pn_bound(c) && !k ? pn_card_echo(c) : NULL;
    if (echo) PN_COPY(v->info, echo);                           /* 刚按的那下办得怎么样，比「现在没事」「手机没连上」要紧；有下一张卡时让给卡 */
    if (v->has_status) PN_COPY(v->pill, v->status_head);
    if (s->note[0] && s->note_page == PN_PG_HOME) PN_COPY(v->info, s->note);

    const char *head = v->has_status ? v->status_head : pn_rec_on(c) ? "录音中" : pn_call_on(c) ? "通话中" : linked ? "连着你的手机" : "手机没连上";
    PN_FMT(v->chat_head, "助理 · %s", head);
    v->chat_tone = v->has_status ? v->status_tone : pn_rec_on(c) ? PN_TONE_DANGER : pn_call_on(c) ? PN_TONE_OK : linked ? PN_TONE_T2 : PN_TONE_WARN;
    fill_talk(c, s, v);
    v->voice = s->voice;
    PN_COPY(v->heard, s->heard);
    PN_COPY(v->chat_note, "回答由 AI 生成，可能有错");
}

static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov)
{
    const home_t *s = st;
    if (page == PN_PG_HOME) fill_home(c, s, &m->home);
    else if (page == PN_PG_APPS) pn_apps_fill(c, &m->list, s->note_page == PN_PG_APPS ? s->note : "");
}

/* ==================== 按键和触摸 ==================== */

static bool show_badge(pn_core_t *c) { if (!pn_badge_ready(c)) return false; pn_badge_show(c, true); return true; }

static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms)
{
    home_t *s = st;
    if (pn_page(c) != PN_PG_HOME) return false;                 /* 总览没有主按钮 */
    pn_sheet_t sh = pn_sheet(c);
    if (g == PN_G_LEFT) {
        /* 收起档看不见按钮，第一下只展开（docs/01 的 D23） */
        if (sh == PN_SHEET_MIN) { pn_sheet_set(c, PN_SHEET_MID); pn_fx(c, PN_HAP_TICK); return true; }
        if (pn_card_guarded(c)) { pn_fx(c, PN_HAP_EDGE); return true; }
        const pn_m_card_t *k = pn_card_top(c);
        if (k && pn_quiet(c)) { pn_card_open(c, k->id); return true; }          /* 安静时主页上没画按钮，先打开看清楚再按 */
        if (k) { pn_card_answer(c, k->id, PNE_CARD_KEY_YES, PNE_VIA_KEY, NULL); return true; }
        if (sh == PN_SHEET_MAX) { pn_sheet_set(c, PN_SHEET_MID); show_badge(c); return true; }
        return show_badge(c);
    }
    if (g == PN_G_RIGHT) {
        int64_t last = s->right_at;
        s->right_at = pn_now(c);
        if (sh != PN_SHEET_MID) { pn_sheet_set(c, PN_SHEET_MID); pn_fx(c, PN_HAP_TICK); return true; }
        return s->right_at - last > RIGHT_GAP_MS && show_badge(c);      /* 不亮就当没人要：keys 会振一下「到底了」 */
    }
    return false;
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in)
{
    home_t *s = st;
    if (pn_ov(c) != PN_OV_NONE) return false;
    if (pn_page(c) == PN_PG_APPS) return in->type == PN_IN_BTN && pn_apps_tap(c, in->s);
    if (pn_page(c) != PN_PG_HOME) return false;
    if (in->type == PN_IN_LINK) { talk_link(c, s, in->s); return true; }
    if (in->type != PN_IN_SECONDARY && in->type != PN_IN_CHIP) return false;
    const pn_m_card_t *k = pn_quiet(c) ? NULL : pn_card_top(c);
    if (!k) return false;
    if (pn_card_guarded(c)) pn_fx(c, PN_HAP_EDGE);
    else if (in->type == PN_IN_SECONDARY) pn_card_answer(c, k->id, PNE_CARD_KEY_NO, PNE_VIA_TOUCH, NULL);
    else if (in->a >= 0 && in->a < k->n_chips) pn_card_answer(c, k->id, PNE_CARD_KEY_CHIP, PNE_VIA_TOUCH, k->chips[in->a].key);
    return true;
}

/* ==================== 模块 ==================== */

static cJSON *enc_talk(pn_core_t *c, void *st)
{
    const home_t *s = st;
    cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "items");
    if (!a) { cJSON_Delete(o); return NULL; }
    for (int i = 0; i < s->n; i++) {
        cJSON *j = pn_m_talk_enc(&s->talk[i]);
        if (!j || !cJSON_AddItemToArray(a, j)) { cJSON_Delete(j); cJSON_Delete(o); return NULL; }
    }
    return o;
}

static int init(pn_core_t *c, void *st)
{
    home_t *s = st; const cJSON *e;
    cJSON *o = pn_store_read(c, DOC_TALK);
    cJSON_ArrayForEach(e, cJSON_GetObjectItemCaseSensitive(o, "items")) if (!pn_m_talk_dec(e, &s->tmp) && pn_id_ok(s->tmp.id)) talk_set(s, &s->tmp);
    cJSON_Delete(o);
    pn_store_bind(c, DOC_TALK, enc_talk, s);
    pn_rpc_on(c, PN_OP_TALK_PUT, on_talk_put, s);
    return PN_OK;
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    /* 右键不管在哪一页、哪个弹层按的都记下来，连按回主页时才认得出。手势先到（keys 排在前面），这里后到 */
    if (ev->type == PN_EV_KEY && ev->u.key.key == PN_KEY_RIGHT && !ev->u.key.down) ((home_t *)st)->right_at = pn_now(c);
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    home_t *s = st;
    switch (b->id) {
    case PN_BUS_WIPE:
        pn_timer_stop(c, &s->t_note);
        memset(s, 0, sizeof *s);
        HOME_BLANK(&pn_model(c)->home); HOME_BLANK(&pn_model(c)->list);                  /* 没开着的页，画面数据里也还留着标题、说过的话 */
        pn_touch_page(c, pn_page(c));                                                   /* list 是好几页共用的，正开着哪一页就请它重填 */
        break;
    case PN_BUS_POWER_OFF: pn_timer_stop(c, &s->t_note); return;
    case PN_BUS_PAGE: if (b->n == PN_PG_HOME) s->right_at = pn_now(c); return;         /* 左缘划回来的也算「退一步」 */
    case PN_BUS_TICK_MIN: case PN_BUS_DAY: case PN_BUS_TIME_SET: case PN_BUS_SESSION: case PN_BUS_BOUND: case PN_BUS_CAP: case PN_BUS_SETTINGS:
    case PN_BUS_QUIET: case PN_BUS_REC: case PN_BUS_CALL: case PN_BUS_FS: case PN_BUS_AGENDA: case PN_BUS_CARD: case PN_BUS_ACT: case PN_BUS_BATT: break;
    default: return;
    }
    pn_touch_page(c, PN_PG_HOME); pn_touch_page(c, PN_PG_APPS);
}

const pn_module_t pn_mod_home = {
    .name = "home", .state_size = sizeof(home_t), .pages = 1ULL << PN_PG_HOME | 1ULL << PN_PG_APPS,
    .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = fill,
};
