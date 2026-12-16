/*
 * pn_badge.c —— 我的名片：亮出来、写进 NFC 标签、给对方看的大字牌、收到的名片。
 *
 * 「亮着」= 屏真的亮着，而且停在名片页或者给对方看的大名片。从哪条路离开都算收起（docs/06 BADGE-03）。
 * NFC 标签不用电，什么时候都能被人读走，所以默认只在亮着的时候有网址，收起就擦（docs/03 I02）；
 * 用户在 App 里打开 nfc_keep 才留着。标签里现在是什么由平台读出来比对，只写不一样的块、写不进自己重试，
 * 一直写不进就把 PN_CAP_NFC 关掉。所以这里只管说「现在该是什么」，每次开机说一遍，上次断电没擦掉的也就擦掉了。
 */
#define PN_TAG "badge"
#include "pn_serve_i.h"
#include "pn_diag_gen.h"
#include <string.h>

#define PEERS         50                        /* 收到的名片留最近几张 */
#define NEAR_GAP_MS   3000                      /* 手机贴着时场会时有时无，这么久以内只算一次。待样机定 */
#define TAG_RETRY_MS  5000                      /* 平台没收下，过一会儿再说一遍，最多几次 */
#define TAG_TRIES     3
#define TAG_DONE_MS   500                       /* 关机、清空前等它擦完：一次写 150 ms 左右（docs/05 badge.tag） */
#define SIGN_ON_MS    (2 * 60 * 1000)           /* 给对方看：屏一直亮着，这么久没动静就让它照常熄。待样机定 */
#define OPENED_GAP_MS (3600 * 1000)             /* 没亮着时有人打开了名片：往对话里写一句，一小时最多一句 */
#define DOC           "badge"
#define DOC_PEERS     "peers"

typedef struct {
    pn_m_badge_t me;
    pn_m_peer_t  peers[PEERS]; int n_peers;     /* 新的在前 */

    bool     lit, down;                         /* down：正在关机 */
    int64_t  lit_at, near_next, opened_next;    /* 后两个：到这时候才再算一次 */
    uint16_t no, near;                          /* 开机以来第几次亮、这一次被碰了几下 */

    char     strip_head[PN_S_HEAD], strip_sub[PN_S_HEAD]; uint8_t strip_tone;
    bool     news;                              /* 没亮着时收到的，下次亮出来要说一声 */
    int      ask_no; char msg[PN_S_HEAD];       /* 还没做名片：请手机打开做名片那一页 */

    uint8_t  show;                              /* 给对方看的是哪一种，pn_showcard_t */
    bool     over_badge;                        /* 录音牌是从名片上换过来的：录音停了换回名片 */
    bool     held;                              /* 正占着不让屏熄 */
    pn_timer_t t_rest, t_clock;

    char     tag[PN_S_URL]; bool tag_known;     /* 上次告诉平台的内容。开机后、标签没了以后都算不知道 */
    bool     tag_due;                           /* 这次亮出来还没记「写进标签」这一步 */
    int      tries;
    bool     settling;
    pn_timer_t t_tag, t_settle;

    union { pn_q_badge_set_t set; pn_q_badge_evt_t evt; } q;    /* 解码用，不放栈上 */
} badge_t;

static badge_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_badge); }
static bool visible(pn_core_t *c) { pn_screen_t s = pn_screen(c); return s == PN_SCR_DIM || s == PN_SCR_ON; }
static void paint(pn_core_t *c) { pn_touch_page(c, PN_PG_BADGE); pn_touch_page(c, PN_PG_SHOWCARD); }
static void sync(pn_core_t *c, badge_t *s);

/* ==================== NFC 标签 ==================== */

static void on_tag_timer(pn_core_t *c, void *arg) { sync(c, arg); }

static void tag(pn_core_t *c, badge_t *s)
{
    bool wanted = s->me.nfc && s->me.url[0];
    const char *want = wanted && (s->lit || s->me.nfc_keep) ? s->me.url : "";
    int e = PN_OK;
    if (!pn_has(c, PN_CAP_NFC)) {
        s->tag_known = false;
        if (wanted) e = PN_E_UNSUPPORTED;
    } else if (!s->tag_known || strcmp(want, s->tag)) {
        if (s->t_tag.on) return;                                /* 刚失败过，到点再说 */
        e = pn_port(c)->sys->nfc_url(pn_port(c)->ctx, want);
        s->tag_known = !e;
        if (!e) { PN_COPY(s->tag, want); s->tries = 0; }
        else if (++s->tries < TAG_TRIES) pn_timer_start(c, &s->t_tag, TAG_RETRY_MS, on_tag_timer, s);
    }
    if (!s->lit || !s->tag_due) return;
    pn_trace(c, PN_T_BADGE_TAG, !e, e ? e : (int32_t)strlen(want), 0);
    s->tag_due = e != PN_OK && e != PN_E_UNSUPPORTED;           /* 重试成了要再记一次成功 */
}

static void on_settled(pn_core_t *c, void *arg) { ((badge_t *)arg)->settling = false; pn_settling(c, "badge", false); }

/* 就要断电或者清空了：标签里的网址没擦掉就会一直被人读走，等它擦完 */
static void settle(pn_core_t *c, badge_t *s)
{
    if (!pn_has(c, PN_CAP_NFC)) return;
    if (!s->settling) { s->settling = true; pn_settling(c, "badge", true); }
    pn_timer_start(c, &s->t_settle, TAG_DONE_MS, on_settled, s);
}

/* ==================== 亮着没有，给对方看的是哪一种 ==================== */

static void tell(pn_core_t *c, bool on, bool tapped)            /* 手机只拿它显示，没连着就不补 */
{
    pn_p_badge_show_t p = { .on = on, .at = pn_epoch(c) / 1000 };
    if (tapped) { p.tapped = true; p.has = PN_P_BADGE_SHOW_HAS_TAPPED; }
    if (pn_linked(c)) pn_push(c, pn_p_badge_show_enc(&p), PN_P_BADGE_SHOW_FLAGS, NULL, NULL);
}

static void on_rest(pn_core_t *c, void *arg)
{
    badge_t *s = arg;
    if (s->held) { s->held = false; pn_keep_on(c, "badge", false); }
}

static void on_clock(pn_core_t *c, void *arg) { pn_touch_page(c, PN_PG_SHOWCARD); }

/* 大字牌上的内容还对不对：录音停了就不能再写「正在录音」，名片撤了也不能接着亮 */
static void sign(pn_core_t *c, badge_t *s)
{
    bool on = pn_page(c) == PN_PG_SHOWCARD;
    if (on) {
        if (!s->show) s->show = pn_rec_on(c) ? PN_SHOW_REC : PN_SHOW_BADGE;
        if (s->show == PN_SHOW_REC && !pn_rec_on(c)) s->show = s->over_badge ? PN_SHOW_BADGE : PN_SHOW_NONE;
        if (s->show == PN_SHOW_BADGE && !s->me.ready) s->show = PN_SHOW_NONE;
        if (!s->show) {                                         /* 没有能给人看的了：收起牌子。弹层开着时 pn_back 只关弹层，先关掉 */
            pn_ov_close(c);
            pn_back(c);
            on = false;
        }
    }
    on = on && visible(c) && !s->down;
    if (on && !s->t_rest.on && !s->held) {
        s->held = true; pn_keep_on(c, "badge", true);
        pn_timer_start(c, &s->t_rest, SIGN_ON_MS, on_rest, s);
    } else if (!on) { pn_timer_stop(c, &s->t_rest); on_rest(c, s); }
    if (!on || s->show != PN_SHOW_REC) pn_timer_stop(c, &s->t_clock);
    else if (!s->t_clock.on) pn_timer_every(c, &s->t_clock, 1000, on_clock, s);
}

static void sync(pn_core_t *c, badge_t *s)                      /* 换页、亮灭屏、名片变了、标签有没有，都来对一遍 */
{
    sign(c, s);
    pn_page_t p = pn_page(c);
    bool on = !s->down && s->me.ready && visible(c) && (p == PN_PG_BADGE || (p == PN_PG_SHOWCARD && s->show == PN_SHOW_BADGE));
    if (on != s->lit) {
        s->lit = on;
        if (on) {
            s->lit_at = pn_now(c); s->near = 0; s->no++; s->tag_due = true;
            if (!s->news) s->strip_head[0] = s->strip_sub[0] = 0;       /* 上一位的事不给这一位看 */
            s->news = false;
            pn_fx(c, PN_HAP_SOFT);
            pn_trace(c, PN_T_BADGE_OPEN, true, s->no, 0);
        } else pn_trace(c, PN_T_BADGE_CLOSE, true, (int32_t)((pn_now(c) - s->lit_at) / 1000), s->near);
        tell(c, on, false);
    }
    tag(c, s);
    paint(c);
}

/* ==================== 手机发来的 ==================== */

static const char *bad_badge(const cJSON *req, const pn_m_badge_t *b)
{
    if (b->ready && !b->name[0]) return "name";
    const char *u = pn_js(cJSON_GetObjectItem(req, "badge"), "url", "");
    if (!*u) return NULL;
    /* 解码会把太长的截短。截过的网址是另一个地址，让人打开了更糟，所以看原文 */
    if (strlen(u) >= sizeof b->url || (strncmp(u, "https://", 8) && strncmp(u, "http://", 7))) return "url";
    for (; *u; u++) if (*u <= ' ' || *u == 0x7f) return "url";
    return NULL;
}

static int on_set(pn_core_t *c, void *st, pn_rpc_t *r)
{
    badge_t *s = st;
    PN_DEC(r, badge_set, &s->q.set);
    const pn_m_badge_t *b = &s->q.set.badge;
    r->field = bad_badge(r->req, b);
    if (r->field) return PN_E_ARG;
    if (!memcmp(b, &s->me, sizeof s->me)) return PN_OK;         /* 每次连上都会再发一遍 */
    s->me = *b;
    s->msg[0] = 0;
    pn_store_dirty(c, DOC);
    sync(c, s);
    pn_touch_page(c, PN_PG_HOME); pn_touch_page(c, PN_PG_APPS); pn_touch_page(c, PN_PG_SETTINGS);      /* 那里写着「先做一张」 */
    return PN_OK;
}

static void strip(badge_t *s, uint8_t tone, const char *head, const char *sub)
{
    PN_COPY(s->strip_head, head); PN_COPY(s->strip_sub, sub); s->strip_tone = tone;
}

static void on_opened(pn_core_t *c, badge_t *s)
{
    if (s->lit) { strip(s, PN_TONE_ACCENT, "对方打开了你的名片", "等对方回递"); paint(c); return; }
    if (pn_now(c) < s->opened_next) return;
    s->opened_next = pn_now(c) + OPENED_GAP_MS;
    pn_talk_add(c, PNE_TALK_WHO_SYS, "有人打开了你的名片", "", NULL);
}

static const char *on_peer(pn_core_t *c, badge_t *s, const pn_m_peer_t *p)
{
    if (!pn_id_ok(p->id)) return "peer.id";
    if (!p->name[0]) return "peer.name";
    if (p->at < 0 || p->at > PN_LATEST_S) return "peer.at";
    if (p->event_id[0] && !pn_id_ok(p->event_id)) return "peer.event_id";
    int i = 0;
    while (i < s->n_peers && strcmp(s->peers[i].id, p->id)) i++;
    bool known = i < s->n_peers;
    if (known && !memcmp(p, &s->peers[i], sizeof *p)) return NULL;
    if (!known) {
        s->n_peers = PN_MIN(s->n_peers + 1, PEERS);
        memmove(&s->peers[1], &s->peers[0], sizeof s->peers[0] * (size_t)(s->n_peers - 1));
        i = 0;
    }
    s->peers[i] = *p;
    pn_store_dirty(c, DOC_PEERS);
    if (known) return NULL;                                     /* 同一张改了几个字，不再说一遍 */

    char head[PN_S_HEAD], sub[PN_S_HEAD];
    const pn_m_event_t *e = p->event_id[0] ? pn_cal_find(c, p->event_id) : NULL;
    PN_FMT(head, "%s 回递了名片", p->name);
    PN_FMT(sub, "%s%s%s", p->org, p->org[0] && p->title[0] ? " · " : "", p->title);
    if (e) { size_t n = strlen(sub); pn_fmt(sub + n, sizeof sub - n, "%s挂到「%s」", n ? " · " : "", e->title); }
    strip(s, PN_TONE_OK, head, sub);
    s->news = !s->lit;
    if (s->lit) pn_fx(c, PN_HAP_DONE);
    const pn_m_btn_t link = { .has = PN_M_BTN_HAS_DO, .label = "去手机上看", .do_ = { .has = PN_M_ACTION_HAS_ARG, .type = PNE_ACTION_TYPE_OPEN_PHONE, .arg = "badge" } };
    pn_talk_add(c, PNE_TALK_WHO_SYS, head, sub, &link);
    paint(c);
    return NULL;
}

static int on_evt(pn_core_t *c, void *st, pn_rpc_t *r)
{
    badge_t *s = st;
    PN_DEC(r, badge_evt, &s->q.evt);
    const pn_q_badge_evt_t *q = &s->q.evt;
    if (q->opened) on_opened(c, s);
    if (q->has & PN_Q_BADGE_EVT_HAS_PEER) r->field = on_peer(c, s, &q->peer);
    return r->field ? PN_E_ARG : PN_OK;
}

/* ==================== 给别的模块 ==================== */

bool pn_badge_ready(pn_core_t *c) { return S(c)->me.ready; }
uint32_t pn_badge_rev(pn_core_t *c) { return S(c)->me.rev; }

void pn_badge_show(pn_core_t *c, bool on)
{
    badge_t *s = S(c);
    pn_page_t p = pn_page(c);
    bool here = p == PN_PG_BADGE || (p == PN_PG_SHOWCARD && s->show == PN_SHOW_BADGE);
    if (on && !here) { s->msg[0] = 0; pn_go(c, PN_PG_BADGE, NULL); }
    else if (!on && here) pn_home(c, PN_SHEET_MIN);
}

/* ==================== 画面 ==================== */

static void fill_badge(pn_core_t *c, const badge_t *s, pn_badge_vm_t *v)
{
    PN_BLANK(v);
    const pn_m_badge_t *b = &s->me;
    v->ready = b->ready;
    if (!b->ready) {
        PN_COPY(v->hint, "先在手机 App 里做一张名片");
        PN_COPY(v->foot, s->msg[0] ? s->msg : pn_linked(c) ? "按左键，在手机上打开" : "");
        return;
    }
    PN_COPY(v->name, b->name); PN_COPY(v->org, b->org); PN_COPY(v->title, b->title); PN_COPY(v->url, b->url);
    PN_COPY(v->strip_head, s->strip_head); PN_COPY(v->strip_sub, s->strip_sub); v->strip_tone = s->strip_tone;
    /* 没有网址就没有码，也没什么可碰的；标签坏了、没装、用户不要，就只说扫码 */
    if (b->url[0]) PN_COPY(v->foot, b->nfc && pn_has(c, PN_CAP_NFC) ? "让对方用手机碰一碰背夹，或扫上面的码" : "让对方扫上面的码");
}

static void fill_sign(pn_core_t *c, const badge_t *s, pn_showcard_vm_t *v)
{
    PN_BLANK(v);
    v->kind = s->show;
    if (s->show == PN_SHOW_REC) {
        PN_COPY(v->big, "REC");
        pn_fmt_clock(v->clock, sizeof v->clock, pn_rec_ms(c));
        PN_COPY(v->sub, "正在录音 · Recording");
        return;
    }
    const pn_m_badge_t *b = &s->me;
    PN_COPY(v->big, b->name);
    if (b->url[0]) PN_COPY(v->sub, b->nfc && pn_has(c, PN_CAP_NFC) ? "碰一碰 · 或扫码" : "扫码看名片");
}

static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov)
{
    if (page == PN_PG_SHOWCARD) fill_sign(c, st, &m->showcard);
    if (page) fill_badge(c, st, &m->badge);                     /* 大名片的公司、职务、二维码也从这里取 */
}

/* ==================== 事件、按键、存盘 ==================== */

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    badge_t *s = st;
    if (ev->type != PN_EV_NFC_FIELD || ev->u.n != 1 || !s->lit || !s->tag[0]) return;       /* 收起以后碰了没反应 */
    if (pn_now(c) < s->near_next) return;
    s->near_next = pn_now(c) + NEAR_GAP_MS;
    if (s->near < UINT16_MAX) s->near++;
    pn_fx(c, PN_HAP_SOFT);
    pn_activity(c);
    if (s->held) pn_timer_start(c, &s->t_rest, SIGN_ON_MS, on_rest, s);
    pn_trace(c, PN_T_BADGE_NEAR, true, s->near, 0);
    tell(c, true, true);
}

static void forget(pn_core_t *c, badge_t *s)
{
    memset(&s->me, 0, sizeof s->me);
    memset(s->peers, 0, sizeof s->peers); s->n_peers = 0;
    memset(&s->q, 0, sizeof s->q);
    strip(s, 0, "", ""); s->news = false;
    s->msg[0] = 0; s->ask_no = 0; s->opened_next = 0;
    s->show = PN_SHOW_NONE; s->over_badge = false;
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    badge_t *s = st;
    switch (b->id) {
    case PN_BUS_PAGE: case PN_BUS_SCREEN: case PN_BUS_REC: sync(c, s); break;
    case PN_BUS_CAP:
        if (b->n != PN_CAP_NFC) break;
        s->tag_known = false; s->tries = 0; pn_timer_stop(c, &s->t_tag);
        sync(c, s);
        break;
    case PN_BUS_SESSION:
        if (b->n && s->lit) tell(c, true, false);
        paint(c);
        break;
    case PN_BUS_ACT: {
        const pn_act_t *a = s->ask_no && b->n == s->ask_no ? pn_act_get(c, s->ask_no) : NULL;
        if (!a || a->st == PNE_ACT_ST_ACCEPTED || a->st == PNE_ACT_ST_RUNNING) break;
        bool ok = a->st == PNE_ACT_ST_HANDED_OFF || a->st == PNE_ACT_ST_SUCCESS;
        PN_COPY(s->msg, ok ? "已在手机上打开" : a->st == PNE_ACT_ST_NEED_PHONE ? "去手机上点一下通知" : "没打开，去手机 App 里看看");
        s->ask_no = 0;
        paint(c);
        break;
    }
    case PN_BUS_WIPE:
        forget(c, s);
        PN_BLANK(&pn_model(c)->badge); PN_BLANK(&pn_model(c)->showcard);
        s->tag_known = false;                                   /* 不管记着什么，都再擦一遍 */
        s->tries = 0; pn_timer_stop(c, &s->t_tag);
        sync(c, s);
        settle(c, s);
        break;
    case PN_BUS_POWER_OFF:
        s->down = true;
        s->tries = 0; pn_timer_stop(c, &s->t_tag);              /* 正等着重试也不等了：现在不擦就没机会了 */
        sync(c, s);
        settle(c, s);
        break;
    default: break;
    }
}

static void ask_phone(pn_core_t *c, badge_t *s)                 /* 还没有名片：请手机打开做名片那一页 */
{
    int no = pn_bound(c) ? pn_act_do(c, PNE_RUN_OPEN_PHONE, NULL, NULL, "badge", false) : PN_E_LINK;
    s->ask_no = no > 0 ? no : 0;
    PN_COPY(s->msg, no > 0 ? "正在手机上打开" : no == PN_E_LINK ? "手机没连上" : "手机正忙，过一会儿再按一次");
    pn_fx(c, no > 0 ? PN_HAP_TICK : PN_HAP_EDGE);
    paint(c);
}

static void open_sign(pn_core_t *c, badge_t *s, uint8_t kind)
{
    if (kind == PN_SHOW_REC ? !pn_rec_on(c) : !s->me.ready) { pn_fx(c, PN_HAP_EDGE); return; }
    pn_page_t p = pn_page(c);
    s->over_badge = kind == PN_SHOW_REC && (p == PN_PG_BADGE || (p == PN_PG_SHOWCARD && s->show == PN_SHOW_BADGE));
    s->show = kind;
    pn_fx(c, PN_HAP_TICK);
    if (p == PN_PG_SHOWCARD) sync(c, s); else pn_go(c, PN_PG_SHOWCARD, NULL);
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in)
{
    badge_t *s = st;
    if (in->type == PN_IN_BADGE_SHOW) { pn_badge_show(c, true); return true; }
    if (in->type != PN_IN_SHOWCARD) return false;
    if (in->a == PN_SHOW_BADGE || in->a == PN_SHOW_REC) open_sign(c, s, (uint8_t)in->a);
    else if (pn_page(c) == PN_PG_SHOWCARD) pn_back(c);
    return true;
}

static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms)
{
    badge_t *s = st;
    if (pn_page(c) == PN_PG_BADGE) {
        if (g != PN_G_LEFT) return false;
        if (s->me.ready) open_sign(c, s, PN_SHOW_BADGE); else ask_phone(c, s);
        return true;
    }
    if (g < PN_G_AI_DOWN || g > PN_G_AI_CANCEL) return false;   /* 大字牌上右键收起，左键不办事 */
    if (g == PN_G_AI_ARM) pn_fx(c, PN_HAP_EDGE);                /* 屏正朝着别人，说话的结果不能摆上去：这颗键吞掉 */
    return true;
}

static cJSON *enc(pn_core_t *c, void *st) { return pn_m_badge_enc(&((badge_t *)st)->me); }

static cJSON *enc_peers(pn_core_t *c, void *st)
{
    const badge_t *s = st;
    cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "items");
    for (int i = 0; a && i < s->n_peers; i++) {
        cJSON *p = pn_m_peer_enc(&s->peers[i]);
        if (!cJSON_AddItemToArray(a, p)) { cJSON_Delete(p); a = NULL; }
    }
    if (!a) { cJSON_Delete(o); return NULL; }
    return o;
}

static int init(pn_core_t *c, void *st)
{
    badge_t *s = st;
    pn_rpc_on(c, PN_OP_BADGE_SET, on_set, s);
    pn_rpc_on(c, PN_OP_BADGE_EVT, on_evt, s);
    pn_store_bind(c, DOC, enc, s);
    pn_store_bind(c, DOC_PEERS, enc_peers, s);
    cJSON *o = pn_store_read(c, DOC);
    if (o && pn_m_badge_dec(o, &s->me)) memset(&s->me, 0, sizeof s->me);
    cJSON_Delete(o);
    o = pn_store_read(c, DOC_PEERS);
    const cJSON *p;
    cJSON_ArrayForEach(p, cJSON_GetObjectItem(o, "items")) {
        if (s->n_peers < PEERS && !pn_m_peer_dec(p, &s->peers[s->n_peers]) && pn_id_ok(s->peers[s->n_peers].id)) s->n_peers++;
    }
    cJSON_Delete(o);
    return PN_OK;
}

const pn_module_t pn_mod_badge = {
    .name = "badge", .state_size = sizeof(badge_t), .pages = 1ULL << PN_PG_BADGE | 1ULL << PN_PG_SHOWCARD,
    .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = fill,
};
