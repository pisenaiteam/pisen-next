/*
 * pn_card.c —— 推送卡：收、存、排队、提醒、拍板。规则见 docs/07 第 4 节。
 *
 * 一张卡的一生：
 *   收下（手机 card_put，或背夹自己 pn_card_put）→ 到了 show_at 生效 → 提醒一次 →
 *     办 ／ 不办  进「已处理」，给手机回执
 *     先放着      还在「消息」里；主页上排到没看过的后面，没有别的卡时主页还是显示它
 *     过期        进「错过的」，过了 0 点清掉
 *
 * 生效和过期每次都用现在的时间算，不另外记状态，所以时间往回跳不会弄乱；「提醒过了」是事实，要记住也要存盘。
 * 所有到点的事共用一个一次性定时器，排到最近的那个时刻（pump），熄屏后不会白白把整机叫醒。
 */
#define PN_TAG "card"
#include "pn_card_i.h"
#include "pn_diag_gen.h"
#include <string.h>

#define GUARD_MS     1000                /* 眼前这张刚换，这么久内左键不办事（docs/07 第 4 节第 3 条；原型 next.js:60） */
#define CALM_MS      4000                /* 安静结束后等一会儿再提醒（docs/07 第 4 节第 2 条） */
#define GAP_MS       8000                /* 几张一起到点时，隔多久提醒下一张；先拍了板就马上轮到（调研 01 第 10 节第 3 条：亮屏出卡 8 秒） */
#define POLL_MS      500                 /* 有弹层、正在说话时，隔多久看一次完了没有：弹层关掉没有通知。只在亮屏时用。待样机定 */
#define POLL_DARK_MS 30000               /* 熄屏后不许有比这更密的定时器（docs/07 第 3 节） */
#define CHIP_MS      3000                /* 点了条件，等手机把卡改好的时间；没等到就恢复原样。待样机定 */
#define NOTE_MS      6000                /* 说明文字停多久：和说话的结果卡一样（docs/07 第 6 节） */
#define SNOOZE_S     3600                /* 待办提醒的「晚点再说」，同 PN_SNOOZE_1H */
#define WAIT_MAX_MS  (6 * 3600 * 1000)   /* 定时器一次最多排这么远，到时候再算 */
#define FAR_S        (400LL * 86400)     /* 比这还远的时间当成坏数据：日程最多看一年 */
#define LATEST_S     4102444800LL        /* 没对过时的时候用的上限：2100 年 */

#define DOC_CARDS "cards"                /* 在办的、错过的 */
#define DOC_DONE  "cards_done"           /* 已处理的，和今天办了几件 */
#define X_OWN 1u
#define X_SEEN 2u
#define X_ASIDE 4u
#define X_TOLD 8u
#define X_KNEW 16u
#define X_LATER 32u

/* 不办的时候留下什么话（空 = 照他按的那颗钮上的字写）；按了「办」、手机刚接手时先写什么；没连手机时按了「办」怎么说（卡自己带了 off_text 就用它的） */
static const struct { const char *no, *yes, *off; } SAY[PNE_CARD_KIND__N] = {
    [PNE_CARD_KIND_INFO]    = { NULL, "交给手机去办了", "手机没连上，连上以后再按一次" },
    [PNE_CARD_KIND_JOIN]    = { "不加入 · 会还在日历里", "正在手机上打开", CARD_OFFLINE_JOIN },
    [PNE_CARD_KIND_RIDE]    = { "这次不叫车", "交给手机去办了", "手机没连上，现在叫不了车。连上以后再按一次" },
    [PNE_CARD_KIND_PRICE]   = { "不比了 · 你自己订", "交给手机去办了", "手机没连上，现在查不了价。连上以后再按一次" },
    [PNE_CARD_KIND_TODO]    = { NULL, "交给手机去办了", "手机没连上，连上以后再按一次" },
    [PNE_CARD_KIND_CALL]    = { "不回拨了", "交给手机去拨了", "手机没连上，现在打不出去。连上以后再按一次" },
    [PNE_CARD_KIND_RESUME]  = { "不办了", "正在办", "手机没连上，连上以后再按一次" },
    [PNE_CARD_KIND_OTA]     = { "这次先不升级", "交给手机去办了", "手机没连上，连上以后再升级" },
    [PNE_CARD_KIND_STORAGE] = { "先不管", "看过了", "手机没连上，连上以后再按一次" },
};
#define SAY_OF(kind, f) (SAY[(kind) < PNE_CARD_KIND__N ? (kind) : PNE_CARD_KIND_INFO].f)

static void pump(pn_core_t *c, card_t *s);
static card_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_card); }
static int64_t now_s(pn_core_t *c) { return pn_epoch(c) / 1000; }      /* 卡上的时间都是秒。没对过时为 0 */

/* ==================== 一张卡现在算什么 ==================== */

bool pn_card_kind_on(pn_core_t *c, uint8_t kind)
{
    const pn_m_settings_t *o = pn_set(c);
    switch (kind) {
    case PNE_CARD_KIND_JOIN:  return o->push_join;
    case PNE_CARD_KIND_RIDE:  return o->push_ride;
    case PNE_CARD_KIND_PRICE: return o->push_price;
    case PNE_CARD_KIND_TODO:  return o->push_todo;
    default:                  return true;
    }
}

bool pn_card_expired(const card_slot_t *k, int64_t t) { return k->m.expire_at && t && t >= k->m.expire_at; }
bool pn_card_due(const card_slot_t *k, int64_t t) { return !k->m.show_at || (t && t >= k->m.show_at); }   /* show_at = 0：马上，不用等对时 */
bool pn_card_live(pn_core_t *c, const card_slot_t *k, int64_t t) { return k->used && pn_card_due(k, t) && !pn_card_expired(k, t) && pn_card_kind_on(c, k->m.kind); }

bool pn_card_offline_join(pn_core_t *c, const pn_m_card_t *m)
{
    return !pn_linked(c) && (m->kind == PNE_CARD_KIND_JOIN || m->yes_run == PNE_RUN_DING_JOIN || m->yes_run == PNE_RUN_DING_ACCEPT);
}

/* 没看过的在前，再按急不急、先到点的在前；最后比编号只为了每次排出来都一样 */
static bool before(const card_slot_t *a, const card_slot_t *b)
{
    if (a->aside != b->aside) return b->aside;
    if (a->m.pri != b->m.pri) return a->m.pri < b->m.pri;
    if (a->m.show_at != b->m.show_at) return a->m.show_at < b->m.show_at;
    return strcmp(a->m.id, b->m.id) < 0;
}

static card_slot_t *slot_of(card_t *s, const char *id)
{
    if (id && *id) for (int i = 0; i < PN_MAX_CARDS; i++) if (s->k[i].used && !strcmp(s->k[i].m.id, id)) return &s->k[i];
    return NULL;
}

static int done_of(const card_t *s, const char *id)
{
    if (id && *id) for (int i = s->n_done - 1; i >= 0; i--) if (!strcmp(s->done[i].id, id)) return i;
    return -1;
}

/* 眼前这张。安静时只放行 loud（该出发了）；没连手机时说过「知道了」的入会卡让开，连上再回来 */
static card_slot_t *top(pn_core_t *c, card_t *s)
{
    bool quiet = pn_quiet(c), linked = pn_linked(c);
    int64_t t = now_s(c);
    card_slot_t *best = NULL;
    for (int i = 0; i < PN_MAX_CARDS; i++) {
        card_slot_t *k = &s->k[i];
        if (!pn_card_live(c, k, t) || (quiet && !k->m.loud) || (k->knew && !linked)) continue;
        if (!best || before(k, best)) best = k;
    }
    return best;
}

/* ==================== 画面、通知、回执 ==================== */

static void repaint(pn_core_t *c)
{
    pn_touch_page(c, PN_PG_HOME); pn_touch_page(c, PN_PG_INBOX); pn_touch_page(c, PN_PG_INBOX_DONE);
    pn_touch_ov(c, PN_OV_CARD);
}

/* 告诉别的模块：总览的副文案（home）、菜单栏「消息」的角标（screen）、自己先出的入会卡（agenda）都听这个 */
static void tell(pn_core_t *c, const char *id) { S(c)->n_live = pn_card_count(c); pn_bus(c, PN_BUS_CARD, 0, id); repaint(c); }
static void changed(pn_core_t *c, const char *id) { pn_store_dirty(c, DOC_CARDS); tell(c, id); }

static void ack(pn_core_t *c, const char *id, uint32_t rev, uint8_t key, uint8_t via)
{
    pn_p_card_ack_t a = { .rev = rev, .key = key, .at = now_s(c), .via = via };
    PN_COPY(a.id, id);
    int r = pn_push(c, pn_p_card_ack_enc(&a), PN_P_CARD_ACK_FLAGS, NULL, NULL);
    if (r < 0) PN_LOGE(c, "回执没存住：%s", pn_err_name(r));
}

static bool showing(pn_core_t *c, const card_t *s, const char *id) { return pn_ov(c) == PN_OV_CARD && !strcmp(s->open, id); }
static void hide(pn_core_t *c, const card_t *s, const char *id) { if (showing(c, s, id)) pn_ov_close(c); }

static void show(pn_core_t *c, card_t *s, const card_slot_t *k, bool popped)
{
    PN_COPY(s->open, k->m.id);
    s->popped = popped;
    pn_ov_open(c, PN_OV_CARD);
}

static void note_end(pn_core_t *c, void *arg) { card_t *s = arg; s->note_id[0] = s->note[0] = 0; repaint(c); }
static void say(pn_core_t *c, card_t *s, const char *id, const char *text)
{
    PN_COPY(s->note_id, id); PN_COPY(s->note, text);
    pn_timer_start(c, &s->t_note, NOTE_MS, note_end, s);
    repaint(c);
}

static void unsay(card_t *s, const char *id) { if (!strcmp(s->note_id, id)) s->note_id[0] = s->note[0] = 0; }

/* ==================== 条件 ==================== */

static void chip_end(pn_core_t *c, card_t *s) { s->chip.on = false; pn_timer_stop(c, &s->t_chip); }

/* 手机没改成：恢复原样，说一声。不恢复的话，画面上选着「换成专车」，手机那边其实还是快车 */
static void chip_fail(pn_core_t *c, card_t *s)
{
    card_slot_t *k = slot_of(s, s->chip.id);
    chip_end(c, s);
    if (!k) return;
    for (int i = 0; i < k->m.n_chips; i++) k->m.chips[i].sel = s->chip.was[i];
    say(c, s, k->m.id, "手机没回应，条件没改成");
    pn_fx(c, PN_HAP_EDGE);
}
static void chip_late(pn_core_t *c, void *arg) { chip_fail(c, arg); }
static void chip_sent(pn_core_t *c, void *arg, int err)
{
    card_t *s = S(c);
    if (err && s->chip.on && s->chip.gen == (uint32_t)(uintptr_t)arg) chip_fail(c, s);      /* 送到了就接着等改好的卡 */
}

static int do_chip(pn_core_t *c, card_t *s, card_slot_t *k, const char *key, uint8_t via)
{
    int i = 0;
    while (i < k->m.n_chips && strcmp(k->m.chips[i].key, key)) i++;
    if (i >= k->m.n_chips) return PN_E_NOTFOUND;
    if (s->chip.on) { pn_fx(c, PN_HAP_EDGE); return PN_E_AGAIN; }                           /* 上一个还没回话 */
    if (!pn_linked(c)) { say(c, s, k->m.id, "手机没连上，条件改不了"); pn_fx(c, PN_HAP_EDGE); return PN_E_LINK; }
    pn_p_card_ack_t a = { .has = PN_P_CARD_ACK_HAS_CHIP, .rev = k->m.rev, .key = PNE_CARD_KEY_CHIP, .at = now_s(c), .via = via };
    PN_COPY(a.id, k->m.id); PN_COPY(a.chip, key);
    s->chip.on = true; s->chip.gen++;
    PN_COPY(s->chip.id, k->m.id);
    for (int j = 0; j < k->m.n_chips; j++) s->chip.was[j] = k->m.chips[j].sel;
    k->m.chips[i].sel = !k->m.chips[i].sel;                                                 /* 先翻过来给手指一个反应，最后以手机发回来的卡为准 */
    pn_timer_start(c, &s->t_chip, CHIP_MS, chip_late, s);
    repaint(c);
    /* 不进发件箱：断线以后再补发一个「换成专车」，卡早就不是那张了 */
    int r = pn_push(c, pn_p_card_ack_enc(&a), PN_PUSH_ACK, chip_sent, (void *)(uintptr_t)s->chip.gen);
    if (r < 0) { chip_fail(c, s); return r; }
    return PN_OK;
}

/* ==================== 拍板 ==================== */

/* 从在办的里拿掉。k 之后不能再用 */
static void take_out(pn_core_t *c, card_t *s, card_slot_t *k)
{
    char id[PN_S_ID]; PN_COPY(id, k->m.id);
    if (s->chip.on && !strcmp(s->chip.id, id)) chip_end(c, s);
    unsay(s, id);
    hide(c, s, id);
    memset(k, 0, sizeof *k);
    changed(c, id);
}

static void log_del(card_t *s, int i)
{
    memmove(&s->done[i], &s->done[i + 1], sizeof s->done[0] * (size_t)(s->n_done - 1 - i));
    s->n_done--;
}

/* 看一眼就完的不算「替你办了一件」 */
static bool counts(uint8_t kind) { return kind != PNE_CARD_KIND_INFO && kind != PNE_CARD_KIND_STORAGE && kind != PNE_CARD_KIND_OTA; }

typedef enum { TALK_NO = 0, TALK_FACT /* 只补助理那句事实，结果由办事的模块写 */, TALK_ALL /* 再补一行结果 */ } talk_t;

/* 拍板：记进「已处理」，给手机回执，收掉弹层。text 为空就用卡自带的 done_text。k 之后不能再用 */
static void decide(pn_core_t *c, card_t *s, card_slot_t *k, uint8_t key, uint8_t via, const char *text, bool counted, talk_t talk)
{
    const pn_m_card_t *m = &k->m;
    if (s->n_done >= CARD_DONE_MAX) log_del(s, 0);
    card_done_t *d = &s->done[s->n_done++];
    PN_COPY(d->id, m->id); PN_COPY(d->ref, m->ref); PN_COPY(d->done_text, m->done_text);
    PN_COPY(d->title, m->title[0] ? m->title : m->pill);
    PN_COPY(d->text, text && *text ? text : m->done_text[0] ? m->done_text : "办好了");
    d->kind = m->kind; d->key = key; d->own = k->own; d->counted = counted; d->rev = m->rev; d->at = now_s(c); d->show_at = m->show_at;
    if (counted) s->count++;
    pn_store_dirty(c, DOC_DONE);
    if (!k->own && via != PNE_VIA_AUTO) ack(c, m->id, m->rev, key, via);      /* AUTO = 手机自己说已经办了，不用再告诉它 */
    if (talk) pn_talk_add(c, PNE_TALK_WHO_AI, NULL, m->facts[0] ? m->facts : m->pill[0] ? m->pill : m->title, NULL);
    if (talk == TALK_ALL) pn_talk_add(c, PNE_TALK_WHO_SYS, NULL, d->text, NULL);
    take_out(c, s, k);
    if (talk) say(c, s, d->id, d->text);                                       /* 卡没了，主页上说一声刚才那下办成了什么样 */
}

/* 用户动过手了，什么时候可以提醒下一张：单纯拍板马上轮到；按下去打开了别的画面的，让他先看完 */
static void next_after(pn_core_t *c, card_t *s, uint32_t ms) { s->gap_at = pn_now(c) + ms; pump(c, s); }

typedef enum { GO_DONE, GO_TODO, GO_RESUME, GO_STORAGE, GO_REC, GO_RIDE, GO_PRICE, GO_ACT } go_t;

static bool is_rec(pn_core_t *c, const char *ref) { return ref && *ref && pn_lib_find(c, ref) != NULL; }       /* 一条还在背夹上的记录 */

/* 按「办」走哪条路（docs/07 第 4 节第 5 条） */
static go_t route(pn_core_t *c, const card_slot_t *k)
{
    const pn_m_card_t *m = &k->m;
    if (k->own && m->kind == PNE_CARD_KIND_TODO) return GO_TODO;
    if (m->kind == PNE_CARD_KIND_STORAGE) return GO_STORAGE;
    if (m->kind == PNE_CARD_KIND_RESUME || m->yes_run == PNE_RUN_RESUME_DO) return GO_RESUME;
    switch (m->yes_run) {
    case PNE_RUN_RIDE_ESTIMATE: case PNE_RUN_RIDE_ORDER: return GO_RIDE;       /* 就算写的是下单，也只打开估价：花钱的要再按一次 */
    case PNE_RUN_PRICE_QUERY: case PNE_RUN_PRICE_PICK:   return GO_PRICE;
    case PNE_RUN_NONE: return m->kind == PNE_CARD_KIND_INFO && is_rec(c, m->ref) ? GO_REC : GO_DONE;
    default: return GO_ACT;
    }
}

/* 这条路要不要手机。看一眼就完的（提示、待办）不用；其余就算没写动作，也是手机收到回执以后接着办 */
static bool needs_phone(const card_slot_t *k, go_t g)
{
    if (g == GO_DONE) return !k->own && k->m.kind != PNE_CARD_KIND_INFO && k->m.kind != PNE_CARD_KIND_TODO;
    return g == GO_RESUME || g == GO_RIDE || g == GO_PRICE || g == GO_ACT;
}

static int do_later(pn_core_t *c, card_t *s, card_slot_t *k, uint8_t via)
{
    int64_t t = now_s(c);
    pn_fx(c, PN_HAP_TICK);
    hide(c, s, k->m.id);
    if (!pn_card_due(k, t) || pn_card_expired(k, t)) return PN_OK;             /* 没到点就点开看的：关上就是了，到点照样提醒 */
    k->aside = k->seen = true;
    if (!k->later_sent) { k->later_sent = true; if (!k->own) ack(c, k->m.id, k->m.rev, PNE_CARD_KEY_LATER, via); }
    changed(c, k->m.id);
    next_after(c, s, 0);
    return PN_OK;
}

/* 待办提醒：先拍板再改待办，因为 agenda 改完会来撤这张提醒。没改成（多半刚在手机上删了）就照实写 */
static void do_todo(pn_core_t *c, card_t *s, card_slot_t *k, uint8_t key, uint8_t via, int64_t t)
{
    char id[PN_S_ID], ref[PN_S_ID]; PN_COPY(id, k->m.id); PN_COPY(ref, k->m.ref);
    const char *text = key == PNE_CARD_KEY_YES ? "完成了" : "1 小时后再提醒你";
    decide(c, s, k, key, via, text, false, TALK_FACT);
    int r = key == PNE_CARD_KEY_YES ? pn_todo_set_done(c, ref, true) : pn_todo_snooze(c, ref, t + SNOOZE_S);
    if (r < 0) { text = "没改成，去「我的」里看看"; pn_card_result(c, id, text, false); }
    pn_talk_add(c, PNE_TALK_WHO_SYS, NULL, text, NULL);
    pn_fx(c, r < 0 ? PN_HAP_EDGE : key == PNE_CARD_KEY_YES ? PN_HAP_DONE : PN_HAP_TICK);
    next_after(c, s, 0);
}

static int do_yes(pn_core_t *c, card_t *s, card_slot_t *k, uint8_t via)
{
    char id[PN_S_ID], ref[PN_S_ID]; PN_COPY(id, k->m.id); PN_COPY(ref, k->m.ref);
    uint8_t kind = k->m.kind;
    if (s->chip.on && !strcmp(s->chip.id, id)) { pn_fx(c, PN_HAP_EDGE); return PN_E_AGAIN; }        /* 手机正在改条件：现在办，办的不是他看到的 */
    if (pn_card_expired(k, now_s(c))) { pn_fx(c, PN_HAP_EDGE); return PN_E_STATE; }
    go_t g = route(c, k);
    if (needs_phone(k, g) && !pn_linked(c)) {
        if (pn_card_offline_join(c, &k->m)) {                                  /* 按钮这时是「知道了」。没到点先点开看的不算，到点照样提醒 */
            k->knew = pn_card_due(k, now_s(c));
            return do_later(c, s, k, via);
        }
        say(c, s, id, k->m.off_text[0] ? k->m.off_text : SAY_OF(kind, off));
        pn_fx(c, PN_HAP_EDGE);
        return PN_E_LINK;                                                      /* 卡留着，也不记下来补办：过一会儿再办未必还是他要的 */
    }
    switch (g) {
    case GO_TODO: do_todo(c, s, k, PNE_CARD_KEY_YES, via, 0); return PN_OK;
    case GO_DONE: {
        bool said = k->m.done_text[0];                                         /* 卡没写办完说什么，就只是看过了：不往对话里添一句「知道了」 */
        decide(c, s, k, PNE_CARD_KEY_YES, via, said ? NULL : "知道了", !k->own && counts(kind), said && counts(kind) ? TALK_ALL : TALK_NO);
        pn_fx(c, PN_HAP_DONE);
        next_after(c, s, 0);
        return PN_OK;
    }
    case GO_REC:
        decide(c, s, k, PNE_CARD_KEY_YES, via, "看过了", false, TALK_NO);
        pn_go(c, PN_PG_RECORD, ref);
        break;
    case GO_STORAGE:
        decide(c, s, k, PNE_CARD_KEY_YES, via, SAY_OF(kind, yes), false, TALK_NO);
        pn_go(c, PN_PG_STORAGE, NULL);
        break;
    case GO_RESUME:                                                            /* 办得怎么样由 ai 用 pn_card_result 补上 */
        decide(c, s, k, PNE_CARD_KEY_YES, via, SAY_OF(PNE_CARD_KIND_RESUME, yes), false, TALK_NO);
        pn_ai_resume(c, id, true);
        break;
    case GO_RIDE: case GO_PRICE:                                               /* 只是打开，不算拍板。真下单、选定后由它们调 pn_card_result；退回来就是先放着了 */
        k->via = via; k->seen = k->aside = true;
        pn_store_dirty(c, DOC_CARDS);
        if (g == GO_RIDE) pn_ride_open(c, id, ref[0] ? ref : NULL); else pn_price_open(c, id, ref[0] ? ref : NULL);
        break;
    case GO_ACT: {
        int r = pn_act_do(c, k->m.yes_run, id, ref, "", via == PNE_VIA_KEY || via == PNE_VIA_TOUCH);
        k = slot_of(s, id);
        if (r <= 0) {
            if (k) say(c, s, id, "没发出去，再按一次");
            pn_fx(c, PN_HAP_EDGE);
            return r < 0 ? r : PN_E_INTERNAL;
        }
        /* 先写「交给手机去办了」，不说办好了，也先不算一件（docs/03 的 E04：办成的才算）。有了结果 act 会调 pn_card_result */
        if (k) decide(c, s, k, PNE_CARD_KEY_YES, via, SAY_OF(kind, yes), false, TALK_FACT);
        break;
    }
    }
    pn_fx(c, PN_HAP_TICK);
    next_after(c, s, GAP_MS);
    return PN_OK;
}

static int do_no(pn_core_t *c, card_t *s, card_slot_t *k, uint8_t via)
{
    char id[PN_S_ID], ref[PN_S_ID], text[PN_S_HEAD]; PN_COPY(id, k->m.id); PN_COPY(ref, k->m.ref);
    int64_t t = now_s(c);
    if (t && route(c, k) == GO_TODO) { do_todo(c, s, k, PNE_CARD_KEY_NO, via, t); return PN_OK; }       /* 这颗钮是「晚点再说」：推迟待办，到时候 agenda 会再出一张 */
    pn_fx(c, PN_HAP_TICK);
    if (route(c, k) == GO_RESUME) {
        decide(c, s, k, PNE_CARD_KEY_NO, via, SAY_OF(PNE_CARD_KIND_RESUME, no), false, TALK_NO);
        pn_ai_resume(c, id, false);
    } else {
        uint8_t run = k->m.no_run; const char *said = SAY_OF(k->m.kind, no);
        PN_COPY(text, said ? said : k->m.no[0] ? k->m.no : "不用了");
        /* 回绝会议要手机替他说。没说出去要讲明白，否则他以为对方已经知道了；也不等连上再补 */
        if (run != PNE_RUN_NONE && pn_act_do(c, run, id, ref, "", via == PNE_VIA_KEY || via == PNE_VIA_TOUCH) <= 0)
            PN_COPY(text, run == PNE_RUN_DING_DECLINE ? "不加入 · 没替你回绝，去手机上说一声" : "没办成，去手机上看看");
        k = slot_of(s, id);
        if (k) decide(c, s, k, PNE_CARD_KEY_NO, via, text, false, counts(k->m.kind) ? TALK_ALL : TALK_NO);
    }
    next_after(c, s, 0);
    return PN_OK;
}

/* ==================== 提醒 ==================== */

/* 到时间过期的：告诉手机一声（只一次），正看着它就收起来。昨天错过的今天不用再看，清掉 */
static void expire(pn_core_t *c, card_t *s, int64_t t)
{
    int tz = pn_tz(c);
    for (int i = 0; i < PN_MAX_CARDS; i++) {
        card_slot_t *k = &s->k[i];
        if (!k->used || !pn_card_expired(k, t)) continue;
        if (!k->told) {
            k->told = true;
            if (!k->own) ack(c, k->m.id, k->m.rev, PNE_CARD_KEY_EXPIRE, PNE_VIA_AUTO);
            hide(c, s, k->m.id);
            changed(c, k->m.id);
        }
        if (pn_day(k->m.expire_at * 1000 - 1, tz) != pn_day(t * 1000, tz)) take_out(c, s, k);      /* 正好 0 点过期的算前一天的 */
    }
}

/* 眼前这张换了人，或者同一张的内容改了：一秒内的左键多半是冲着原来那张去的 */
static void front(pn_core_t *c, card_t *s)
{
    const card_slot_t *k = top(c, s);
    const char *id = k ? k->m.id : "";
    uint32_t rev = k ? k->m.rev : 0;
    if (rev == s->front_rev && !strcmp(id, s->front)) return;
    PN_COPY(s->front, id); s->front_rev = rev;
    s->guard_at = pn_now(c) + GUARD_MS;
    repaint(c);
}

static void remind(pn_core_t *c, card_t *s, card_slot_t *k, bool quiet)
{
    enum { HOW_HOME = 0, HOW_WAKE = 1, HOW_POPUP = 2 } how = HOW_HOME;          /* 埋点 card.show 的 a */
    int64_t now = pn_now(c);
    int late = k->held_at ? (int)((now - k->held_at) / 1000) : 0;
    bool lit = pn_screen(c) >= PN_SCR_DIM, is_front = !strcmp(s->front, k->m.id);
    k->seen = true;
    if (showing(c, s, k->m.id)) how = HOW_POPUP;                               /* 到点时他正开着这张看：振一下就行 */
    else if (!quiet) {                                                         /* 安静时只振一下，主页上换成它，不亮屏不弹层 */
        pn_wake(c, "card");
        if (!lit) {                                                            /* 熄屏前留下的弹层没人在看了，别挡着新的提醒 */
            how = HOW_WAKE;
            if (pn_ov(c) != PN_OV_NONE) pn_ov_close(c);
            pn_home(c, PN_SHEET_MID);
        } else if (pn_page(c) != PN_PG_HOME) how = HOW_POPUP;
        else if (pn_sheet(c) == PN_SHEET_MIN) pn_sheet_set(c, PN_SHEET_MID);
        /* 主页上已经有更急的一张：这张在主页看不到，单独弹出来，不然光振一下不知道是什么 */
        if (!is_front) how = HOW_POPUP;
        if (how == HOW_POPUP) show(c, s, k, true);
    }
    s->guard_at = now + GUARD_MS;                                              /* 面板刚升起来，手指可能正要按别的 */
    pn_fx(c, PN_HAP_SOFT);
    pn_trace(c, PN_T_CARD_SHOW, true, how, late);
    changed(c, k->m.id);
}

/* 能提醒就提醒。返回什么时候再来看（pn_now 的时基）；INT64_MAX = 等通知 */
static int64_t try_remind(pn_core_t *c, card_t *s, card_slot_t *k, bool quiet)
{
    int64_t now = pn_now(c);
    if (!pn_bound(c) || !pn_can_popup(c)) return INT64_MAX;                     /* 引导、自检这些都是整页的，走完会有换页通知 */
    if (now < s->gap_at) return s->gap_at;
    if (!quiet) {
        bool lit = pn_screen(c) >= PN_SCR_DIM;
        if (now < s->calm_at) return s->calm_at;
        bool covered = lit && pn_ov(c) != PN_OV_NONE && !showing(c, s, k->m.id);
        if (pn_ai_busy(c) || covered) return now + (lit ? POLL_MS : POLL_DARK_MS);
    }
    remind(c, s, k, quiet);
    s->gap_at = now + GAP_MS;
    return s->gap_at;
}

/* 换了一天：昨天办了几件不算今天的。没对过时就不动（办过的先算今天的）；时间被改到别的日子也算换了一天。不用存盘：开机会再比一次 */
static void day_check(pn_core_t *c, card_t *s)
{
    int64_t e = pn_epoch(c);
    int32_t d = e ? pn_day(e, pn_tz(c)) : 0;
    if (!d || d == s->day) return;
    if (s->day) s->count = 0;
    s->day = d;
}

static void on_pump(pn_core_t *c, void *arg) { pump(c, arg); }

/* 谁变了都来这里走一遍：换了一天的清掉、过期的收掉、眼前这张重新选、该提醒的提醒，再把定时器排到下一个有事的时刻 */
static void pump(pn_core_t *c, card_t *s)
{
    day_check(c, s);
    int64_t now = pn_now(c), e = pn_epoch(c), t = e / 1000, at = INT64_MAX;
    bool quiet = pn_quiet(c);
    if (quiet) s->was_quiet = true;
    else if (s->was_quiet) { s->was_quiet = false; s->calm_at = now + CALM_MS; }
    expire(c, s, t);
    front(c, s);
    card_slot_t *k = NULL; int live = 0;
    for (int i = 0; i < PN_MAX_CARDS; i++) {
        card_slot_t *x = &s->k[i];
        if (!x->used) continue;
        if (t && x->m.show_at > t) at = PN_MIN(at, now + x->m.show_at * 1000 - e);
        if (t && x->m.expire_at > t) at = PN_MIN(at, now + x->m.expire_at * 1000 - e);
        if (!pn_card_live(c, x, t)) continue;
        live++;
        if (x->seen) continue;
        if (quiet && !x->m.loud) { if (!x->held_at) x->held_at = now; continue; }       /* 攒着 */
        if (!k || before(x, k)) k = x;
    }
    if (k) { int64_t again = try_remind(c, s, k, quiet); at = PN_MIN(at, again); }
    if (live != s->n_live) tell(c, "");                                         /* 到了点却还没轮到提醒（安静、正开着弹层、刚提醒过别的）：「攒着 N 件」、消息页和角标先跟上 */
    if (at == INT64_MAX) pn_timer_stop(c, &s->t_pump);
    else pn_timer_start(c, &s->t_pump, (uint32_t)PN_CLAMP(at - now, 20, WAIT_MAX_MS), on_pump, s);
}

/* ==================== 收卡 ==================== */

static bool time_ok(int64_t v, int64_t t) { return !v || (v >= PN_EPOCH_MIN && v <= (t ? t + FAR_S : LATEST_S)); }

static bool card_ok(const pn_m_card_t *m, int64_t t)
{
    if (!pn_id_ok(m->id) || (m->ref[0] && !pn_id_ok(m->ref))) return false;
    if (!m->title[0] && !m->pill[0]) return false;                              /* 两句都没有，主页和弹层都是空的 */
    if (!time_ok(m->show_at, t) || !time_ok(m->due_at, t) || !time_ok(m->expire_at, t)) return false;
    return !m->expire_at || m->expire_at > m->show_at;
}

static bool own_id(const char *id) { return !strncmp(id, "ck-", 3) || !strncmp(id, "rm-", 3); }        /* docs/07 第 16 节 */

/* 入会卡两边都会出：手机的还没送到，背夹先照日程出一张。说的是同一个会就只算一张，不问第二遍，也不响第二遍 */
static bool same_meeting(uint8_t kind, const char *ref, const pn_m_card_t *m)
{
    return kind == PNE_CARD_KIND_JOIN && m->kind == kind && m->ref[0] && !strcmp(ref, m->ref);
}

static int answered(const card_t *s, const pn_m_card_t *m, bool own)            /* 这件事拍过板没有：「已处理」里的第几条，-1 = 没有 */
{
    for (int i = s->n_done - 1; i >= 0; i--) {
        const card_done_t *d = &s->done[i];
        if (!strcmp(d->id, m->id) || (d->own != own && same_meeting(d->kind, d->ref, m))) return i;
    }
    return -1;
}

/* 拍过板的事又来一张：真的是新的一次（改期了）才收 */
static bool is_new_round(pn_core_t *c, const card_done_t *d, const pn_m_card_t *m, bool own)
{
    if (own && m->kind == PNE_CARD_KIND_TODO) return m->rev > d->rev || m->show_at != d->show_at;      /* 提醒卡的编号固定，推迟以后换了时刻就是新的一次 */
    if (m->show_at <= d->at) return false;
    /* 说了不办：今天不再提。背夹自己的「存储快满」「录音没存好」看过也一样：事情没解决，条件就一直在，不然刚关掉又弹出来 */
    bool still = own && (m->kind == PNE_CARD_KIND_STORAGE || m->kind == PNE_CARD_KIND_INFO);
    if (d->key != PNE_CARD_KEY_NO && !still) return true;
    return !d->at || pn_day(m->show_at * 1000, pn_tz(c)) != pn_day(d->at * 1000, pn_tz(c));
}

/* 给一个空槽，里面全是 0 */
static card_slot_t *free_slot(pn_core_t *c, card_t *s, int64_t t)
{
    card_slot_t *old = NULL;
    for (int i = 0; i < PN_MAX_CARDS; i++) if (!s->k[i].used) return &s->k[i];
    for (int i = 0; i < PN_MAX_CARDS; i++) if (pn_card_expired(&s->k[i], t) && (!old || s->k[i].m.expire_at < old->m.expire_at)) old = &s->k[i];
    if (old) take_out(c, s, old);                                               /* 满了先挤掉最早错过的 */
    return old;
}

/* 手机的入会卡到了，背夹先出的那张让给它 */
static void take_over(pn_core_t *c, card_t *s, card_slot_t *k, int64_t t)
{
    for (int i = 0; i < PN_MAX_CARDS; i++) {
        card_slot_t *x = &s->k[i];
        if (!x->used || !x->own || !same_meeting(x->m.kind, x->m.ref, &k->m)) continue;
        if (pn_card_due(k, t)) { k->seen |= x->seen; k->aside |= x->aside; }    /* 改到以后去了的不算提醒过 */
        if (showing(c, s, x->m.id)) PN_COPY(s->open, k->m.id);                  /* 他正看着：换成新的，不收走 */
        take_out(c, s, x);
    }
}

/* 返回 PN_E_STATE = 背夹自己想出的这张不用出了：手机已经出过，或者今天拍过板 */
static int put(pn_core_t *c, card_t *s, const pn_m_card_t *m, bool own)
{
    int64_t t = now_s(c);
    if (!card_ok(m, t)) return PN_E_ARG;
    card_slot_t *k = slot_of(s, m->id);
    if (k ? k->own != own : !own && own_id(m->id)) return PN_E_ARG;             /* 手机不许冒用背夹自己的编号 */
    if (k && !own && m->rev <= k->m.rev) return PN_OK;                          /* 旧的、重复的：当作收下了 */
    if (k && own && !memcmp(m, &k->m, sizeof *m)) return PN_OK;
    int same = done_of(s, m->id), d = k ? -1 : answered(s, m, own);
    if (!k && !own && same >= 0 && m->rev <= s->done[same].rev) return PN_OK;   /* 拍过板的那一版又送来（手机重连会补发）：不再冒出来 */
    bool back = false;
    if (d >= 0 && !is_new_round(c, &s->done[d], m, own)) {
        /* 背夹自己出的入会卡只有一颗「知道了」，那不是不去。手机的到了就安静地放回去，让他还能加入 */
        back = !own && s->done[d].own && s->done[d].key == PNE_CARD_KEY_YES && !(m->expire_at && t >= m->expire_at);
        if (!back) return own ? PN_E_STATE : PN_OK;
    }
    if (!k && own) for (int i = 0; i < PN_MAX_CARDS; i++) if (s->k[i].used && !s->k[i].own && same_meeting(s->k[i].m.kind, s->k[i].m.ref, m)) return PN_E_STATE;
    bool fresh = !k;
    if (!k && !(k = free_slot(c, s, t))) return PN_E_NOSPACE;
    if (same >= 0) { log_del(s, same); pn_store_dirty(c, DOC_DONE); }           /* 一个编号要么在办，要么已处理，不同时出现在两处 */
    /* 同一张改了提醒时刻，是新的一次，要重新提醒；只改内容不重复提醒。待办提醒换了时刻就算，别的要往后挪、而且还没到点才算 */
    bool todo = own && m->kind == PNE_CARD_KIND_TODO;
    if (!fresh && (todo ? m->show_at != k->m.show_at : m->show_at > k->m.show_at && (!t || m->show_at > t))) {
        k->seen = k->aside = k->knew = false;
        k->held_at = 0;
    }
    k->later_sent = false;                                                      /* 换了一版，再「先放着」就再报一次 */
    if (s->chip.on && !strcmp(s->chip.id, m->id)) chip_end(c, s);               /* 等的就是它 */
    unsay(s, m->id);                                                            /* 说的是旧内容 */
    k->m = *m;
    k->used = true; k->own = own;
    if (back) k->seen = k->aside = true;
    if (!pn_card_expired(k, t)) k->told = false;
    if (fresh && !own) take_over(c, s, k, t);
    if (showing(c, s, m->id)) s->guard_at = pn_now(c) + GUARD_MS;               /* 正看着它，字换了 */
    changed(c, m->id);
    return PN_OK;
}

static int waiting(pn_core_t *c, const card_t *s)                              /* 没拍板也没过期的，含没到点的 */
{
    int64_t t = now_s(c); int n = 0;
    for (int i = 0; i < PN_MAX_CARDS; i++) n += s->k[i].used && !pn_card_expired(&s->k[i], t);
    return n;
}

static int on_put(pn_core_t *c, void *st, pn_rpc_t *r)
{
    card_t *s = st;
    const char *bad = pn_q_card_put_dec(r->req, &s->q);
    /* 超长的编号解码时会截短，截完看着是好的，却对不上手机那张。所以查原文 */
    if (!bad && !pn_id_ok(pn_js(cJSON_GetObjectItemCaseSensitive(r->req, "card"), "id", ""))) bad = "card";
    int err = bad ? PN_E_ARG : put(c, s, &s->q.card, false);
    if (err == PN_E_ARG) r->field = bad ? bad : "card";
    pn_trace(c, PN_T_CARD_RECV, !err, err ? err : waiting(c, s), 0);
    if (!err) pump(c, s);
    return err;
}

static int on_del(pn_core_t *c, void *st, pn_rpc_t *r)
{
    card_t *s = st;
    PN_DEC(r, card_del, &s->q_del);
    card_slot_t *k = slot_of(s, s->q_del.id);
    if (!pn_id_ok(pn_js(r->req, "id", "")) || (k && k->own)) { r->field = "id"; return PN_E_ARG; }
    if (!k) return PN_OK;                                                      /* 本来就没有，或已经拍过板：要的结果已经达到 */
    if (!strcmp(s->q_del.why, "done_on_phone")) {                              /* 手机上办掉的也记一笔，不算背夹替他办的 */
        decide(c, s, k, PNE_CARD_KEY_YES, PNE_VIA_AUTO, "在手机上办了", false, TALK_NO);
    } else take_out(c, s, k);
    pump(c, s);
    return PN_OK;
}

static int on_list(pn_core_t *c, void *st, pn_rpc_t *r)
{
    card_t *s = st; int64_t t = now_s(c);
    memset(&s->r_list, 0, sizeof s->r_list);
    for (int i = 0; i < PN_MAX_CARDS; i++)
        if (s->k[i].used && !s->k[i].own && !pn_card_expired(&s->k[i], t)) PN_COPY(s->r_list.ids[s->r_list.n_ids++], s->k[i].m.id);
    r->rsp = pn_r_card_list_enc(&s->r_list);
    return r->rsp ? PN_OK : PN_E_NOMEM;
}

/* ==================== 给别的模块 ==================== */

int pn_card_count(pn_core_t *c)
{
    const card_t *s = S(c); int64_t t = now_s(c); int n = 0;
    for (int i = 0; i < PN_MAX_CARDS; i++) n += pn_card_live(c, &s->k[i], t);
    return n;
}

const pn_m_card_t *pn_card_top(pn_core_t *c) { const card_slot_t *k = top(c, S(c)); return k ? &k->m : NULL; }
const pn_m_card_t *pn_card_find(pn_core_t *c, const char *id) { const card_slot_t *k = slot_of(S(c), id); return k ? &k->m : NULL; }
int pn_card_done_today(pn_core_t *c) { return S(c)->count; }

int pn_card_put(pn_core_t *c, const pn_m_card_t *card)
{
    card_t *s = S(c);
    if (pn_wiping(c)) return PN_E_STATE;                                       /* 别的模块收尾时晚到的，不留给下一位 */
    int r = put(c, s, card, true);
    if (!r) pump(c, s);
    else if (r != PN_E_STATE) PN_LOGW(c, "背夹自己的卡没放进去（第 %d 类）：%s", (int)card->kind, pn_err_name(r));
    return r;
}

void pn_card_drop(pn_core_t *c, const char *id)
{
    card_t *s = S(c); card_slot_t *k = slot_of(s, id);
    if (k) { take_out(c, s, k); pump(c, s); }
}

int pn_card_answer(pn_core_t *c, const char *id, uint8_t key, uint8_t via, const char *chip)
{
    card_t *s = S(c); card_slot_t *k = slot_of(s, id);
    if (!k) return PN_E_NOTFOUND;
    switch (key) {
    case PNE_CARD_KEY_YES:   return do_yes(c, s, k, via);
    case PNE_CARD_KEY_NO:    return do_no(c, s, k, via);
    case PNE_CARD_KEY_LATER: return do_later(c, s, k, via);
    case PNE_CARD_KEY_CHIP:  return do_chip(c, s, k, chip ? chip : "", via);
    default:                 return PN_E_ARG;
    }
}

void pn_card_result(pn_core_t *c, const char *id, const char *text, bool counted)
{
    card_t *s = S(c); card_slot_t *k = slot_of(s, id);
    if (k) {                                                                   /* 叫车、比价：这时才算拍板 */
        decide(c, s, k, PNE_CARD_KEY_YES, k->via, text, counted && counts(k->m.kind), TALK_FACT);
        next_after(c, s, GAP_MS);
        return;
    }
    int i = done_of(s, id);
    if (i < 0) return;
    card_done_t *d = &s->done[i];
    counted = counted && counts(d->kind);
    if (text && *text) PN_COPY(d->text, text); else if (d->done_text[0]) PN_COPY(d->text, d->done_text);
    if (d->key == PNE_CARD_KEY_NO) {
        if (counted && (d->kind == PNE_CARD_KIND_RIDE || d->kind == PNE_CARD_KIND_PRICE)) {                    /* 先说不办，又从「已处理」里点开办成了 */
            d->key = PNE_CARD_KEY_YES;
            if (!d->own) ack(c, d->id, d->rev, PNE_CARD_KEY_YES, PNE_VIA_TOUCH);
        } else counted = false;                                                /* 替他回绝了会议，不算「办了一件」 */
    }
    if (counted != d->counted) {
        d->counted = counted;
        /* 昨天按的、过了零点才有结果的，不动今天的数 */
        if (!d->at || pn_day(d->at * 1000, pn_tz(c)) == s->day) s->count = PN_MAX(0, s->count + (counted ? 1 : -1));
    }
    pn_store_dirty(c, DOC_DONE);
    tell(c, id);
    say(c, s, id, d->text);                                                    /* 没办成的尤其要说：他刚按完，还在等 */
}

bool pn_card_guarded(pn_core_t *c) { return pn_now(c) < S(c)->guard_at; }

const char *pn_card_note(pn_core_t *c, const char *id)
{
    const card_t *s = S(c);
    return !strcmp(s->note_id, id) ? s->note : NULL;
}

const char *pn_card_echo(pn_core_t *c)
{
    card_t *s = S(c);
    return s->note[0] && !slot_of(s, s->note_id) ? s->note : NULL;
}

int pn_card_held(pn_core_t *c)
{
    const card_t *s = S(c); int64_t t = now_s(c); int n = 0;
    bool rec = pn_rec_on(c);                                                   /* 录音多半就是在开这个会，入会不算「攒着的」（调研 01 第 7 节场景 30） */
    if (pn_quiet(c)) for (int i = 0; i < PN_MAX_CARDS; i++) n += pn_card_live(c, &s->k[i], t) && !s->k[i].m.loud && !(rec && s->k[i].m.kind == PNE_CARD_KIND_JOIN);
    return n;
}

int pn_card_soon(pn_core_t *c, const pn_m_card_t **out, int cap)
{
    const card_t *s = S(c); int64_t t = now_s(c); int n = 0, tz = pn_tz(c);
    if (!t) return 0;
    for (int i = 0; i < PN_MAX_CARDS; i++) {
        const pn_m_card_t *m = &s->k[i].m;
        if (!s->k[i].used || m->show_at <= t || !pn_card_kind_on(c, m->kind) || pn_day(m->show_at * 1000, tz) != pn_day(t * 1000, tz)) continue;
        int j = n < cap ? n++ : cap;                                            /* 插到该在的位置，多出来的掉到队尾外面 */
        while (j > 0 && out[j - 1]->show_at > m->show_at) { if (j < cap) out[j] = out[j - 1]; j--; }
        if (j < cap) out[j] = m;
    }
    return n;
}

const pn_m_card_t *pn_card_kind(pn_core_t *c, uint8_t kind, bool *live)
{
    const card_t *s = S(c); int64_t t = now_s(c);
    const card_slot_t *best = NULL; bool b_live = false;
    for (int i = 0; i < PN_MAX_CARDS; i++) {
        const card_slot_t *k = &s->k[i];
        if (!k->used || k->m.kind != kind || pn_card_expired(k, t) || !pn_card_kind_on(c, kind)) continue;
        bool l = pn_card_due(k, t);
        if (!best || (l && !b_live) || (l == b_live && (l ? before(k, best) : k->m.show_at < best->m.show_at))) { best = k; b_live = l; }
    }
    *live = b_live;
    return best ? &best->m : NULL;
}

void pn_card_open(pn_core_t *c, const char *id)
{
    card_t *s = S(c); card_slot_t *k = slot_of(s, id); int64_t t = now_s(c);
    if (k && !pn_card_expired(k, t)) {
        if (pn_card_due(k, t) && !k->seen) { k->seen = true; changed(c, id); }  /* 他自己看到了，不用再提醒 */
        show(c, s, k, false);
        return;
    }
    int i = k ? -1 : done_of(s, id);
    if (i >= 0) {                                                              /* 已处理的：叫车、比价能回到那张卡，别的没有可看的 */
        card_done_t *d = &s->done[i];
        const char *ref = d->ref[0] ? d->ref : NULL;
        if (d->kind == PNE_CARD_KIND_RIDE) { pn_ride_open(c, d->id, ref); return; }
        if (d->kind == PNE_CARD_KIND_PRICE) { pn_price_open(c, d->id, ref); return; }
        if (is_rec(c, ref)) { pn_go(c, PN_PG_RECORD, ref); return; }
    }
    pn_fx(c, PN_HAP_EDGE);
}

/* ==================== 存盘 ==================== */

static cJSON *enc_cards(pn_core_t *c, void *st)
{
    const card_t *s = st;
    cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "cards");
    if (!a) { cJSON_Delete(o); return NULL; }
    for (int i = 0; i < PN_MAX_CARDS; i++) {
        const card_slot_t *k = &s->k[i];
        if (!k->used) continue;
        cJSON *j = pn_m_card_enc(&k->m);
        uint32_t x = (k->own ? X_OWN : 0) | (k->seen ? X_SEEN : 0) | (k->aside ? X_ASIDE : 0) | (k->told ? X_TOLD : 0) | (k->knew ? X_KNEW : 0) | (k->later_sent ? X_LATER : 0);
        if (!j || !cJSON_AddNumberToObject(j, "x", x) || !cJSON_AddItemToArray(a, j)) { cJSON_Delete(j); cJSON_Delete(o); return NULL; }
    }
    return o;
}

static cJSON *enc_done(pn_core_t *c, void *st)
{
    const card_t *s = st;
    cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "done");
    if (!a || !cJSON_AddNumberToObject(o, "day", s->day) || !cJSON_AddNumberToObject(o, "count", s->count)) { cJSON_Delete(o); return NULL; }
    for (int i = 0; i < s->n_done; i++) {
        const card_done_t *d = &s->done[i];
        cJSON *j = cJSON_CreateObject();
        cJSON_AddStringToObject(j, "id", d->id);
        cJSON_AddStringToObject(j, "ref", d->ref);
        cJSON_AddStringToObject(j, "title", d->title);
        cJSON_AddStringToObject(j, "text", d->text);
        cJSON_AddStringToObject(j, "done_text", d->done_text);
        cJSON_AddStringToObject(j, "kind", pn_enum_str(PN_EN_CARD_KIND, d->kind));
        cJSON_AddStringToObject(j, "key", pn_enum_str(PN_EN_CARD_KEY, d->key));
        cJSON_AddNumberToObject(j, "rev", d->rev);
        cJSON_AddNumberToObject(j, "at", (double)d->at);
        cJSON_AddNumberToObject(j, "show_at", (double)d->show_at);
        cJSON_AddBoolToObject(j, "own", d->own);
        if (!cJSON_AddBoolToObject(j, "n", d->counted) || !cJSON_AddItemToArray(a, j)) { cJSON_Delete(j); cJSON_Delete(o); return NULL; }
    }
    return o;
}

static int64_t num(const cJSON *j, const char *k, double hi) { return (int64_t)PN_CLAMP(pn_jn(j, k, 0), 0, hi); }

static void load(pn_core_t *c, card_t *s)
{
    cJSON *o = pn_store_read(c, DOC_CARDS); const cJSON *e;
    int n = 0, bad = 0;
    cJSON_ArrayForEach(e, cJSON_GetObjectItemCaseSensitive(o, "cards")) {
        if (n >= PN_MAX_CARDS) break;
        card_slot_t *k = &s->k[n];
        if (pn_m_card_dec(e, &k->m) || !card_ok(&k->m, 0) || slot_of(s, k->m.id)) { memset(k, 0, sizeof *k); bad++; continue; }
        uint32_t x = (uint32_t)num(e, "x", 255);
        k->used = true; k->own = x & X_OWN; k->seen = x & X_SEEN; k->aside = x & X_ASIDE; k->told = x & X_TOLD; k->knew = x & X_KNEW; k->later_sent = x & X_LATER;
        n++;
    }
    cJSON_Delete(o);
    o = pn_store_read(c, DOC_DONE);
    s->day = (int32_t)num(o, "day", LATEST_S / 86400);
    s->count = (int)num(o, "count", 999);
    cJSON_ArrayForEach(e, cJSON_GetObjectItemCaseSensitive(o, "done")) {
        if (s->n_done >= CARD_DONE_MAX) break;
        card_done_t *d = &s->done[s->n_done];
        PN_COPY(d->id, pn_js(e, "id", "")); PN_COPY(d->ref, pn_js(e, "ref", ""));
        PN_COPY(d->title, pn_js(e, "title", "")); PN_COPY(d->text, pn_js(e, "text", "")); PN_COPY(d->done_text, pn_js(e, "done_text", ""));
        d->kind = (uint8_t)pn_enum_from(PN_EN_CARD_KIND, pn_js(e, "kind", "")); d->key = (uint8_t)pn_enum_from(PN_EN_CARD_KEY, pn_js(e, "key", ""));
        d->rev = (uint32_t)num(e, "rev", UINT32_MAX); d->at = num(e, "at", LATEST_S); d->show_at = num(e, "show_at", LATEST_S);
        d->own = pn_jb(e, "own", false); d->counted = pn_jb(e, "n", false);
        if (pn_id_ok(d->id)) s->n_done++; else bad++;
    }
    cJSON_Delete(o);
    /* 两个文件不是同一刻写的，断电正好卡在中间，同一张卡两边都有：拍过板的那一版别再冒出来；在办的是后来的新一次，就留在办的 */
    for (int i = 0; i < PN_MAX_CARDS; i++) {
        card_slot_t *k = &s->k[i]; int d = k->used ? done_of(s, k->m.id) : -1;
        if (d < 0) continue;
        uint32_t rev = s->done[d].rev;
        if (k->m.rev < rev || (k->m.rev == rev && k->m.show_at <= s->done[d].show_at)) memset(k, 0, sizeof *k); else log_del(s, d);
    }
    if (bad) PN_LOGW(c, "存着的卡有 %d 条读不出来，丢掉了", bad);
}

/* ==================== 模块 ==================== */

static int init(pn_core_t *c, void *st)
{
    card_t *s = st;
    load(c, s);
    pn_store_bind(c, DOC_CARDS, enc_cards, s);
    pn_store_bind(c, DOC_DONE, enc_done, s);
    pn_rpc_on(c, PN_OP_CARD_PUT, on_put, s);
    pn_rpc_on(c, PN_OP_CARD_DEL, on_del, s);
    pn_rpc_on(c, PN_OP_CARD_LIST, on_list, s);
    return PN_OK;
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    if (ev->type == PN_EV_BOOT) pump(c, st);
}

static void stop(pn_core_t *c, card_t *s) { pn_timer_stop(c, &s->t_pump); pn_timer_stop(c, &s->t_chip); pn_timer_stop(c, &s->t_note); }

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    card_t *s = st;
    switch (b->id) {
    case PN_BUS_WIPE: {                                                        /* 不写盘：文件由框架统一删 */
        uint32_t gen = s->chip.gen;
        stop(c, s);
        memset(s, 0, sizeof *s);
        s->chip.gen = gen;                                                     /* 清空前推出去的条件，晚到的回话不能认成后来的 */
        HOME_BLANK(&pn_model(c)->card); HOME_BLANK(&pn_model(c)->inbox);       /* 没开着的页，画面数据里也还留着标题、姓名 */
        if (pn_ov(c) == PN_OV_CARD) pn_ov_close(c);
        repaint(c);
        return;
    }
    case PN_BUS_POWER_OFF: stop(c, s); return;                                  /* 没写的由 store 收尾 */
    case PN_BUS_SESSION:
        if (!b->n && s->chip.on) chip_fail(c, s);
        s->guard_at = pn_now(c) + GUARD_MS;                                     /* 「知道了」和「加入会议」是同一颗钮，别在手指底下换掉 */
        repaint(c);
        break;
    case PN_BUS_SCREEN:
        if (b->n >= PN_SCR_DIM) break;
        if (pn_ov(c) == PN_OV_CARD) pn_ov_close(c);                             /* 没理它就熄了：不算先放着，下次亮屏主页上还是它 */
        s->gap_at = PN_MAX(s->gap_at, pn_now(c) + GAP_MS);                      /* 还有下一张的，别刚熄就又亮 */
        break;
    case PN_BUS_QUIET: if (b->n && s->popped && pn_ov(c) == PN_OV_CARD) pn_ov_close(c); repaint(c); break;      /* 开始录音、来电话了，自己弹的别挡着；安静完了也不再弹第二次 */
    case PN_BUS_DAY: case PN_BUS_TIME_SET: case PN_BUS_SETTINGS: case PN_BUS_REC: repaint(c); break;
    case PN_BUS_TICK_MIN: case PN_BUS_PAGE: case PN_BUS_BOUND: case PN_BUS_CALL: break;
    default: return;
    }
    pump(c, s);
}

static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms)
{
    card_t *s = st;
    if (pn_ov(c) != PN_OV_CARD) return false;                                   /* 消息、已处理两页没有主按钮，左键不管 */
    if (g != PN_G_LEFT && g != PN_G_RIGHT) return false;
    card_slot_t *k = slot_of(s, s->open);
    if (!k) pn_ov_close(c);
    else if (g == PN_G_RIGHT) do_later(c, s, k, PNE_VIA_KEY);
    else if (pn_card_guarded(c)) pn_fx(c, PN_HAP_EDGE);
    else do_yes(c, s, k, PNE_VIA_KEY);
    return true;
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in)
{
    card_t *s = st;
    if (in->type == PN_IN_CARD_OPEN) { pn_card_open(c, in->s); return true; }
    if (in->type == PN_IN_CARD_YES) {                                          /* 消息页行尾的小钮。按的是哪张写在意图里，换行也不会按错，不用防 */
        card_slot_t *k = slot_of(s, in->s);
        if (!k) { pn_fx(c, PN_HAP_EDGE); return true; }
        /* 没办成要说清楚为什么，行里放不下，把卡弹出来说 */
        if (do_yes(c, s, k, PNE_VIA_TOUCH) && pn_ov(c) == PN_OV_NONE && (k = slot_of(s, in->s)) != NULL && !pn_card_expired(k, now_s(c))) show(c, s, k, false);
        return true;
    }
    if (pn_ov(c) != PN_OV_CARD || (in->type != PN_IN_SECONDARY && in->type != PN_IN_CHIP)) return false;
    card_slot_t *k = slot_of(s, s->open);
    if (!k) { pn_ov_close(c); return true; }
    if (pn_card_guarded(c)) pn_fx(c, PN_HAP_EDGE);
    else if (in->type == PN_IN_SECONDARY) do_no(c, s, k, PNE_VIA_TOUCH);
    else if (in->a >= 0 && in->a < k->m.n_chips) do_chip(c, s, k, k->m.chips[in->a].key, PNE_VIA_TOUCH);
    return true;
}

const pn_module_t pn_mod_card = {
    .name = "card", .state_size = sizeof(card_t),
    .pages = 1ULL << PN_PG_INBOX | 1ULL << PN_PG_INBOX_DONE, .ovs = 1u << PN_OV_CARD,
    .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = pn_card_fill,
};
