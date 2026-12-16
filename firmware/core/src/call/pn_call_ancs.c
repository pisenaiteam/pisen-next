/*
 * pn_call_ancs.c —— iPhone 的通知：谁打来、什么时候没了。
 *
 * 苹果只说「多了一条来电通知」「它没了」，不说是接了、拒了还是对方挂了。我们按过的就知道；没按过的等三秒：
 * 来了「未接来电」就是没接到，云端报接通就是转给 AI 了，都没有就当他在手机上处理了。
 * 通知里来的每个字节都不可信：长度按收到的算，文字要验过 UTF-8，看不见的方向符去掉。
 */
#define PN_TAG "call"
#include "pn_call_i.h"

enum { EV_ADDED = 0, EV_CHANGED, EV_GONE };                         /* ANCS 规范的事件、标志、类别、属性编号 */
enum { FL_OLD = 1 << 2, FL_YES = 1 << 3, FL_NO = 1 << 4 };
enum { CAT_IN = 1, CAT_MISSED = 2, CAT_TALKING = 12 };              /* 12 没有官方文档，见过才用（05 §4.8） */
enum { AT_APP = 0, AT_TITLE = 1 };
#define WHO_MASK ((1u << AT_APP) | (1u << AT_TITLE))
#define WHO_MAX  96                                                 /* 标题最多要这么多字节；名字存 48，多要的留给方向符和空格 */
#define PHONE_ID "com.apple.mobilephone"                            /* 系统电话。模拟器用的是它，真机的待样机定（05 §4.8 实验 E2） */

/* ==================== 文字 ==================== */

/* 苹果会在号码两头加看不见的方向符（U+200E、U+202A–202E、U+2066–2069），空格用的是 U+00A0：不去掉就认不出是号码 */
void pn_call_tidy(char *s)
{
    char *w = s;
    for (const uint8_t *p = (const uint8_t *)s; *p;) {
        if (p[0] == 0xE2 && ((p[1] == 0x80 && (p[2] == 0x8E || p[2] == 0x8F || (p[2] >= 0xAA && p[2] <= 0xAE))) || (p[1] == 0x81 && p[2] >= 0xA6 && p[2] <= 0xA9))) { p += 3; continue; }
        if (p[0] == 0xC2 && p[1] == 0xA0) { *w++ = ' '; p += 2; continue; }
        *w++ = *p < 0x20 || *p == 0x7F ? ' ' : (char)*p;            /* 换行和控制符在一行字里画不出来 */
        p++;
    }
    while (w > s && w[-1] == ' ') w--;
    *w = 0;
    const size_t lead = strspn(s, " ");
    if (lead) memmove(s, s + lead, strlen(s + lead) + 1);
}

static bool is_no(const char *s) { return s[strspn(s, "0123456789+-() *#")] == 0 && strpbrk(s, "0123456789"); }

static size_t digits(char out[PN_S_ID], const char *s)
{
    size_t n = 0;
    for (; *s && n < PN_S_ID - 1; s++) if (*s >= '0' && *s <= '9') out[n++] = *s;
    out[n] = 0;
    return n;
}

/* 有没有 +86、区号都算同一个：比后面的。短号（10086）要整个一样 */
bool pn_call_same_no(const char *a, const char *b)
{
    char x[PN_S_ID], y[PN_S_ID];
    const size_t n = digits(x, a), m = digits(y, b), k = PN_MIN(n, m);
    if (!k) return false;
    return k >= 7 ? !strcmp(x + n - k, y + m - k) : n == m && !strcmp(x, y);
}

bool pn_call_sys(const one_t *k) { return !strcmp(k->app, PHONE_ID); }

const char *pn_call_app(const one_t *k)
{
    static const struct { const char *id, *name; } APP[] = {
        {"com.tencent.xin", "微信"}, {"com.tencent.mqq", "QQ"}, {"com.tencent.ww", "企业微信"}, {"com.laiwang.DingTalk", "钉钉"},
        {"com.bytedance.ee.lark", "飞书"}, {"com.apple.facetime", "FaceTime"}, {"net.whatsapp.WhatsApp", "WhatsApp"},
    };
    if (!k->app[0] || pn_call_sys(k)) return NULL;
    for (size_t i = 0; i < PN_ARRAY_LEN(APP); i++) if (!strcmp(k->app, APP[i].id)) return APP[i].name;
    return "网络";
}

/* ==================== 开和关 ==================== */

void pn_call_ancs_switch(pn_core_t *c, call_t *s)
{
    const pn_port_t *p = pn_port(c); const bool on = pn_bound(c) && pn_has(c, PN_CAP_ANCS) && !pn_wiping(c);
    if (on == s->ancs_on) return;
    s->ancs_on = on;
    const int r = p->radio->ancs_enable(p->ctx, on);                /* C6 重启后由 pn_radio_rl 补发，这里不管 */
    if (r) PN_LOGW(c, "iPhone 通知没%s：%s", on ? "打开" : "关掉", pn_err_name(r));
}

/* ==================== 是谁 ==================== */

/* 手上的、又来的、正在问是谁的未接，都按 iPhone 的通知编号找 */
#define SLOTS (2 + MISS_N)
static slot_t *slot(call_t *s, int i) { return i == 0 ? &s->cur : i == 1 ? &s->wait : &s->miss[i - 2]; }
static int by_uid(call_t *s, uint32_t uid)
{
    for (int i = 0; i < SLOTS; i++) if (slot(s, i)->n.on && slot(s, i)->n.uid == uid) return i;
    return -1;
}

static void on_get(pn_core_t *c, void *arg);

static void get(pn_core_t *c, call_t *s, note_t *n)
{
    const pn_port_t *p = pn_port(c);
    n->need = true; n->tries++;
    const int r = p->radio->ancs_get(p->ctx, n->uid, WHO_MASK, WHO_MAX);
    if (r) PN_LOGW(c, "问不了来电人：%s", pn_err_name(r));
    if (!s->t_get.on) pn_timer_start(c, &s->t_get, GET_MS, on_get, s);
}

static void ask_who(pn_core_t *c, call_t *s, note_t *n) { n->tries = 0; get(c, s, n); }

/* 没看见它响就未接了的：知道是谁了，或者问不到了，记下来 */
static void note_missed(pn_core_t *c, call_t *s, slot_t *a)
{
    one_t *k = pn_call_bury(s, &a->k);
    memset(a, 0, sizeof *a);
    k->out = OUT_MISSED; k->end = pn_now(c);
    pn_call_settle(c, s, k, false);
}

/* 还没拿到名字的再问一次。问了几次都没有就算了：屏上写「来电」 */
static void on_get(pn_core_t *c, void *arg)
{
    call_t *s = arg;
    for (int i = 0; i < SLOTS; i++) {
        slot_t *a = slot(s, i);
        if (!a->n.on || !a->n.need) continue;
        if (a->n.tries < GET_TRIES) { get(c, s, &a->n); continue; }
        a->n.need = false;
        if (i > 1) note_missed(c, s, a);
        else if (!i && s->rung && !s->named) { s->named = true; pn_trace(c, PN_T_RING_NAME, false, PN_E_TIMEOUT, 0); }
    }
}

/* 截到一半的汉字去掉再用；整段都不是 UTF-8 的不要 */
static bool text(char *out, size_t cap, const uint8_t *d, size_t n)
{
    char t[WHO_MAX + 1];
    n = PN_MIN(n, sizeof t - 1);
    memcpy(t, d, n); t[n] = 0;
    n = strlen(t);
    for (size_t cut = 0; cut < 4 && cut < n; cut++) {
        if (!pn_utf8_valid(t, n - cut)) continue;
        t[n - cut] = 0;
        pn_call_tidy(t);
        if (t[0]) pn_copy(out, t, cap);
        return t[0] != 0;
    }
    return false;
}

static bool title(one_t *k, const uint8_t *d, size_t n)
{
    char t[WHO_MAX + 1];
    if (!text(t, sizeof t, d, n)) return false;
    if (is_no(t)) PN_COPY(k->no, t); else PN_COPY(k->name, t);      /* 先来号码、查到通讯录后改成名字：两样都留着 */
    return true;
}

void pn_call_attr(pn_core_t *c, call_t *s, const pn_ev_t *ev)
{
    const uint8_t *d = ev->u.attr.data; size_t left = d ? ev->u.attr.len : 0; const int at = by_uid(s, ev->u.attr.uid);
    bool got = false;
    if (at < 0) return;
    slot_t *a = slot(s, at);
    for (int i = 0; i < ev->u.attr.n && left >= 3; i++) {
        const size_t say = (size_t)(d[1] | d[2] << 8), n = PN_MIN(say, left - 3);       /* 说的比给的长：有多少看多少 */
        if (d[0] == AT_APP) text(a->k.app, sizeof a->k.app, d + 3, n);
        else if (d[0] == AT_TITLE) got |= title(&a->k, d + 3, n);
        d += 3 + n; left -= 3 + n;
    }
    if (!got && !a->k.app[0]) return;                               /* 空的：到时候再问一次 */
    if (got) a->n.need = false;
    if (at == 0) {
        if (got && s->rung && !s->named) { s->named = true; pn_trace(c, PN_T_RING_NAME, true, 0, 0); }
        if (s->st == CS_RING) pn_call_tell(c, &a->k, PNE_CALL_PHASE_RINGING, PNE_CALL_REASON_NONE);
        pn_call_sync(c, s);
    } else if (at == 1) pn_call_wait_who(c, s);
    else if (got) note_missed(c, s, a);
}

/* ==================== 来了、变了、没了 ==================== */

/* 断开前就在响、连回来还在响的那一通：接着用原来的编号和记录。没有返回 NULL */
static one_t *cut_off(pn_core_t *c, call_t *s)
{
    for (int i = -1; i < PAST_N; i++) {
        one_t *k = i < 0 ? &s->cur.k : &s->past[i];
        if (i < 0 && s->st != CS_END) continue;
        if (k->out == OUT_LOST && k->seen && !k->talk && pn_now(c) - k->t0 < RING_MS) return k;
    }
    return NULL;
}

static void incoming(pn_core_t *c, call_t *s, uint32_t uid, uint8_t what, uint8_t fl, int64_t at)
{
    const note_t n = { .on = true, .old = fl & FL_OLD, .acts = (uint8_t)((fl & FL_YES ? 1 : 0) | (fl & FL_NO ? 2 : 0)), .uid = uid };
    int i = by_uid(s, uid);
    if (i >= 0) { slot(s, i)->n.acts = n.acts; ask_who(c, s, &slot(s, i)->n); pn_call_sync(c, s); return; }     /* 变了：多半是通讯录里查到了名字 */
    if (what != EV_ADDED) return;                                   /* 刚拒掉的那一通，消失以前还会变一下 */
    one_t *k = n.old ? cut_off(c, s) : NULL;
    slot_t *a = &s->tmp;
    if (k) pn_call_take_back(c, s, k, a);
    else { memset(a, 0, sizeof *a); pn_call_new(c, &a->k, at); a->k.via = PNE_CALL_BACKEND_ANCS; a->k.seen = true; }
    a->n = n;
    pn_call_ring(c, s, a, at);
    if ((i = by_uid(s, uid)) >= 0) ask_who(c, s, &slot(s, i)->n);
}

/* 刚才以为他在手机上处理了的那一通 */
static one_t *guessed(pn_core_t *c, call_t *s)
{
    for (int i = -1; i < PAST_N; i++) {
        one_t *k = i < 0 ? &s->cur.k : &s->past[i];
        if (i < 0 && s->st != CS_END) continue;
        if ((k->out == OUT_GUESS || k->out == OUT_BLANK) && k->seen && pn_now(c) - k->end <= LATE_MS) return k;
    }
    return NULL;
}

static void missed(pn_core_t *c, call_t *s, uint32_t uid, uint8_t what, uint8_t fl, int64_t at)
{
    if (fl & FL_OLD) return;                                        /* 连上以前的老账：他看过没有不知道 */
    /* 来电通知刚没；或者「未接」比「没了」先到 */
    if (s->st == CS_GONE || (s->st == CS_RING && s->cur.n.on && !s->waiting && what == EV_ADDED)) { pn_call_end(c, s, OUT_MISSED, 0); return; }
    one_t *k = guessed(c, s);
    if (k) {
        k->out = OUT_MISSED;
        pn_call_settle(c, s, k, false);
        if (k == &s->cur.k) pn_call_linger(c, s);
        pn_call_sync(c, s);
        return;
    }
    if (what != EV_ADDED || by_uid(s, uid) >= 0) return;
    slot_t *a = &s->miss[0];                                        /* 没见过它响：刚连上、通话中又来的。先问清是谁 */
    for (int i = 0; i < MISS_N; i++) if (!s->miss[i].n.on) { a = &s->miss[i]; break; }
    if (a->n.on) note_missed(c, s, a);
    pn_call_new(c, &a->k, at);
    a->k.via = PNE_CALL_BACKEND_ANCS; a->k.seen = true;
    a->n = (note_t){ .on = true, .uid = uid };
    ask_who(c, s, &a->n);
}

static void gone(pn_core_t *c, call_t *s, uint32_t uid)
{
    const int i = by_uid(s, uid); const bool ours = pn_call_ask_ancs(s);                 /* 我们按的，通知没了就是办成了 */
    if (s->talk_on && uid == s->talk_uid) {
        s->talk_on = false;
        if (pn_call_blind(s)) pn_call_end(c, s, OUT_OWNER, 0);       /* 这台 iPhone 会说什么时候挂 */
    }
    if (i < 0 || i > 1) return;                                     /* 未接通知被他划掉了：照样问，问不到就按没名字记 */
    slot(s, i)->n.on = false;
    if (i == 1) { if (ours && s->xfer) pn_call_acted(c, s); else pn_call_wait_gone(c, s); }
    else if (s->st == CS_RING) { if (ours) pn_call_acted(c, s); else pn_call_gone(c, s); }
}

void pn_call_notif(pn_core_t *c, call_t *s, const pn_ev_t *ev)
{
    const uint8_t what = ev->u.ancs.event, fl = ev->u.ancs.flags; const uint32_t uid = ev->u.ancs.uid;
    if (what == EV_GONE) { gone(c, s, uid); return; }
    if (!pn_call_ready(c)) return;                                  /* 引导中、没绑定：来电当没看见（docs/03 K16） */
    switch (ev->u.ancs.category) {
    case CAT_IN: incoming(c, s, uid, what, fl, ev->t_ms); break;
    case CAT_MISSED: missed(c, s, uid, what, fl, ev->t_ms); break;
    case CAT_TALKING: s->talk_on = true; s->talk_uid = uid; break;
    default: break;
    }
}

/* 不是 READY 就收不到了：在响的那一通后来怎样不会再知道 */
void pn_call_ancs_state(pn_core_t *c, call_t *s, uint8_t st)
{
    if (st == s->ancs) return;
    s->ancs = st;
    pn_touch_page(c, PN_PG_CALL_SET);
    if (st == PN_ANCS_READY) return;
    s->talk_on = false;
    for (int i = 0; i < MISS_N; i++) if (s->miss[i].n.on) note_missed(c, s, &s->miss[i]);
    if (s->waiting && s->wait.n.on) pn_call_wait_gone(c, s);
    if (s->st == CS_RING && s->cur.n.on) pn_call_end(c, s, OUT_LOST, 0);
}
