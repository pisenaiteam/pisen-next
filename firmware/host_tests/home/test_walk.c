/*
 * test_walk.c —— 乱走：手机乱发卡、乱按、断线、熄屏、录音、改时间、断电、重启、清空，每走一步把几条铁律对一遍。
 * 别的测试走的是写好的路，这里找没想到的先后次序。出了问题会报种子：PN_SEED=那个数 只走那一条，PN_SEEDS=500 多走几条。
 */
#include "home_util.h"

#define STEPS 1000
static uint32_t g_r;
static int rnd(int n) { g_r ^= g_r << 13; g_r ^= g_r >> 17; g_r ^= g_r << 5; return (int)(g_r % (uint32_t)n); }
static const card_t *st(fake_t *f) { return pn_state(f->c, &pn_mod_card); }

/* 上一步的样子，用来和这一步比 */
typedef struct { char id[PN_S_ID]; uint32_t rev; uint8_t n[PNE_CARD_KEY__N]; } ver_t;      /* 手机收到的：这张卡这一版，每种结局几次 */
static struct {
    char id[PN_MAX_CARDS][PN_S_ID]; int64_t show[PN_MAX_CARDS]; bool seen[PN_MAX_CARDS];
    ver_t v[1200]; int n_v, n_read, n_show, n_bad; bool short_op, moved; uint32_t seed; const char *op;
} g;
#define BAD(...) do { if (g.n_bad++ < 10) { printf("  种子 %u，%s 以后：", g.seed, g.op); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void keep(fake_t *f) { const card_t *s = st(f); for (int i = 0; i < PN_MAX_CARDS; i++) { PN_COPY(g.id[i], s->k[i].used ? s->k[i].m.id : ""); g.show[i] = s->k[i].m.show_at; g.seen[i] = s->k[i].seen; } }
static int had(const char *id) { for (int i = 0; i < PN_MAX_CARDS; i++) if (!strcmp(g.id[i], id)) return i; return -1; }
static void forget_acks(fake_t *f) { g.n_v = 0; g.n_read = f->sv.n_push; }

static void check_cards(fake_t *f)
{
    static const card_slot_t none; const card_t *s = st(f); int counted = 0;
    for (int i = 0; i < PN_MAX_CARDS; i++) {
        const card_slot_t *k = &s->k[i]; int p = k->used ? had(k->m.id) : -1;
        if (!k->used) { if (memcmp(k, &none, sizeof none)) BAD("空格子不干净"); continue; }
        for (int j = 0; j < i; j++) if (s->k[j].used && !strcmp(s->k[j].m.id, k->m.id)) BAD("%s 有两张", k->m.id);
        for (int j = 0; j < s->n_done; j++) if (!strcmp(s->done[j].id, k->m.id)) BAD("%s 又在办又已处理", k->m.id);
        if (p >= 0 && g.seen[p] && !k->seen && k->m.show_at == g.show[p]) BAD("%s 提醒过，又变成没提醒过", k->m.id);
    }
    for (int i = 0; i < s->n_done; i++) counted += s->done[i].counted && s->done[i].at && pn_day(s->done[i].at * 1000, pn_tz(f->c)) == s->day;
    if (!g.moved && s->day && s->count < counted) BAD("说办了 %d 件，「已处理」里就有 %d 件", s->count, counted);
    if (s->chip.on && (!s->t_chip.on || !pn_card_find(f->c, s->chip.id))) BAD("在等条件，却没人会收尾");
    if (s->note[0] && !s->t_note.on) BAD("临时说明没人会收");
}

static void check_screens(fake_t *f)
{
    const card_t *s = st(f); const pn_home_vm_t *h = HOME(f); const pn_m_card_t *k = pn_card_top(f->c); pn_page_t pg = pn_page(f->c); int n = 0, now = 0;
    bool home = pg == PN_PG_HOME && pn_bound(f->c), open = OV(f) == PN_OV_CARD, quiet = pn_quiet(f->c);
    int64_t t = pn_epoch(f->c) / 1000; char held[40];
    for (int i = 0; i < f->sv.n_trace; i++) n += f->sv.trace[i].code == PN_T_CARD_SHOW;
    if (n > g.n_show && g.short_op && !quiet && !open && !(home && h->card_id[0])) BAD("响了，却没东西看");
    g.n_show = n;
    if (home && (!h->info[0] || !h->pill[0])) BAD("主页没话说");
    if (home && k && !quiet && (!h->has_card || strcmp(h->card_id, k->id) || !h->yes.label[0])) BAD("主页没摆出 %s", k->id);
    if (home && !k && h->card_id[0]) BAD("没有卡了，主页还摆着 %s", h->card_id);
    PN_FMT(held, "攒着 %d 件", pn_card_held(f->c));
    if (home && !k && quiet && pn_card_held(f->c) && !pn_card_echo(f->c) && !strstr(h->info, held)) BAD("主页写「%s」，其实%s", h->info, held);
    if (open && (!pn_card_find(f->c, s->open) || strcmp(CARD(f)->id, s->open) || !CARD(f)->title[0] || !CARD(f)->yes.label[0])) BAD("弹层开着，卡没了或者字不对");
    if (pg == PN_PG_INBOX) {
        n = 0;
        for (int i = 0; i < PN_MAX_CARDS; i++) n += s->k[i].used && pn_card_kind_on(f->c, s->k[i].m.kind);
        for (int i = 0; i < BOX(f)->n; i++) now += BOX(f)->rows[i].sect == 0;
        if (n != BOX(f)->n || now != pn_card_count(f->c)) BAD("消息页 %d 行、%d 件等着，应有 %d 行、%d 件", BOX(f)->n, now, n, pn_card_count(f->c));
    }
    if (pg == PN_PG_INBOX_DONE) {
        n = 0;
        for (int i = 0; i < s->n_done; i++) n += !t || !s->done[i].at || pn_day(s->done[i].at * 1000, pn_tz(f->c)) == pn_day(t * 1000, pn_tz(f->c));
        if (n != BOX(f)->n) BAD("已处理 %d 行，应有 %d 行", BOX(f)->n, n);
    }
}

/* 手机收到的结局：同一张卡同一版，每种最多一次；说了办就不会再说不办 */
static void check_acks(fake_t *f)
{
    const card_t *s = st(f);
    for (int i = 0; i < PN_MAX_CARDS; i++) if (s->k[i].used && had(s->k[i].m.id) < 0) for (int j = 0; j < g.n_v; j++) if (!strcmp(g.v[j].id, s->k[i].m.id)) memset(g.v[j].n, 0, sizeof g.v[j].n);       /* 撤了又发来的，从头算 */
    for (; g.n_read < f->sv.n_push; g.n_read++) {
        const cJSON *b = f->sv.push[g.n_read].body; const char *id = pn_js(b, "id", ""); int key = pn_enum_from(PN_EN_CARD_KEY, pn_js(b, "key", "")), i = 0; uint32_t rev = (uint32_t)pn_jn(b, "rev", 0);
        if (strcmp(pn_js(b, "type", ""), "card_ack") || key == PNE_CARD_KEY_CHIP) continue;
        while (i < g.n_v && (strcmp(g.v[i].id, id) || g.v[i].rev != rev)) i++;
        if (i == (int)PN_ARRAY_LEN(g.v)) continue;
        if (i == g.n_v) { memset(&g.v[i], 0, sizeof g.v[i]); PN_COPY(g.v[i].id, id); g.v[i].rev = rev; g.n_v++; }
        if (++g.v[i].n[key] > 1) BAD("%s 第 %u 版回了两次 %s", id, rev, pn_js(b, "key", ""));
        if (key == PNE_CARD_KEY_NO && g.v[i].n[PNE_CARD_KEY_YES]) BAD("%s 说了办，又说不办", id);
    }
}
static void check(fake_t *f) { check_acks(f); check_cards(f); check_screens(f); keep(f); }

static void phone_card(fake_t *f, const char *id)
{
    static const char *const KIND[] = { "info", "join", "ride", "price", "todo", "call", "resume", "ota", "storage" }, *const RUN[] = { "none", "ding_join", "ride_estimate", "price_query", "callback", "ding_accept" };
    static const char *const MORE[] = { "", ",\"chips\":[{\"key\":\"a\",\"label\":\"甲\"},{\"key\":\"b\",\"label\":\"乙\"}]", ",\"done_text\":\"已经办了\",\"no_run\":\"ding_decline\"" };
    int64_t t = f->epoch / 1000, show = rnd(6) ? t + rnd(4000) - 1500 : 0, end = rnd(3) ? (show ? show : t) + 60 + rnd(5000) : 0; char keys[400]; const char *e;
    PN_FMT(keys, "\"pill\":\"有件事\",\"title\":\"有件事要说\",\"yes\":\"好\",\"no\":\"不用\",\"yes_run\":\"%s\",\"loud\":%s,\"ref\":\"ev-%d\"%s", RUN[rnd(6)], rnd(8) ? "false" : "true", rnd(6), MORE[rnd(3)]);
    cJSON_Delete(fake_rpc(f, "card_put", card_js(id, KIND[rnd(9)], rnd(4), show, end, 1 + (unsigned)rnd(5), keys), &e));
}

static void own_card(fake_t *f)
{
    static const uint8_t K[] = { PNE_CARD_KIND_JOIN, PNE_CARD_KIND_TODO, PNE_CARD_KIND_STORAGE, PNE_CARD_KIND_INFO, PNE_CARD_KIND_RESUME }; int k = rnd(5); char id[16], ref[16];
    PN_FMT(id, "%s-%d", K[k] == PNE_CARD_KIND_TODO ? "rm" : "ck", k * 10 + rnd(3)); PN_FMT(ref, "ev-%d", rnd(6));
    pn_m_card_t m = own(id, K[k], rnd(3) ? f->epoch / 1000 + rnd(900) : 0, ref, "好", rnd(2) ? "不了" : ""); m.rev = 1 + (uint32_t)rnd(3); pn_card_put(f->c, &m); fake_settle(f);
}

/* 好好地重启：该记的一样不少 */
static void restart(fake_t *f)
{
    static card_t was; pn_ov_close(f->c); fake_run(f, 2500); pn_store_flush(f->c); fake_settle(f); was = *st(f); f->sv.n_nav = 0; fake_reboot(f);
    const card_t *s = st(f); int64_t t = pn_epoch(f->c) / 1000;
    for (int i = 0; i < PN_MAX_CARDS; i++) {
        const card_slot_t *a = &was.k[i], *b = NULL; if (!a->used || pn_card_expired(a, t)) continue;
        for (int j = 0; j < PN_MAX_CARDS; j++) if (s->k[j].used && !strcmp(s->k[j].m.id, a->m.id)) b = &s->k[j];
        if (!b) BAD("%s 丢了", a->m.id);
        else if (memcmp(&a->m, &b->m, sizeof a->m) || a->own != b->own || a->aside != b->aside || a->told != b->told || a->knew != b->knew || a->later_sent != b->later_sent || a->seen > b->seen) BAD("%s 和原来不一样", a->m.id);
    }
    if (was.n_done != s->n_done || (was.day == s->day && was.count != s->count)) BAD("已处理 %d 条、%d 件，原来 %d 条、%d 件", s->n_done, s->count, was.n_done, was.count);
}

static void wipe(fake_t *f)
{
    f->sv.wiping = true; f->sv.bound = false; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); pn_store_wipe(f->c); own_card(f); fake_run(f, 2000);
    f->sv.wiping = false; f->sv.bound = true; pn_bus(f->c, PN_BUS_BOUND, 1, NULL); fake_settle(f); if (pn_card_count(f->c) || HOME(f)->n_talk) BAD("清空以后还有东西");
    forget_acks(f);
}

#define DO(what, ...) do { g.op = what; __VA_ARGS__; } while (0)
static void step(fake_t *f)
{
    static const uint8_t PAGE[] = { PN_PG_INBOX, PN_PG_INBOX_DONE, PN_PG_APPS, PN_PG_SETTINGS }; char id[16], b[80]; const char *e;
    PN_FMT(id, rnd(5) ? "c-%d" : "ck-%d", rnd(40));
    switch (rnd(36)) {
    case 0: case 1: case 2: case 3: PN_FMT(id, "c-%d", rnd(40)); DO("手机发卡", phone_card(f, id)); break;
    case 4: DO("背夹出卡", own_card(f)); break;
    case 5: PN_FMT(b, "{\"id\":\"%s\"%s}", id, rnd(2) ? ",\"why\":\"done_on_phone\"" : ""); DO("手机撤卡", cJSON_Delete(fake_rpc(f, "card_del", b, &e))); break;
    case 6: case 7: case 8: DO("左键", LEFT(f)); break;
    case 9: case 10: DO("右键", RIGHT(f)); break;
    case 11: DO("点开一张", fake_in(f, PN_IN_CARD_OPEN, 0, 0, id)); break;
    case 12: DO("行尾小钮", fake_in(f, PN_IN_CARD_YES, 0, 0, id)); break;
    case 13: DO("次钮", fake_in(f, PN_IN_SECONDARY, 0, 0, NULL)); break;
    case 14: case 15: DO("点条件", fake_in(f, PN_IN_CHIP, rnd(4) - 1, 0, NULL)); break;
    case 16: DO("断线或连上", phone(f, rnd(3))); break;
    case 17: DO("亮灭屏", screen(f, rnd(2) ? PN_SCR_ON : rnd(2) ? PN_SCR_OFF : PN_SCR_DIM)); break;
    case 18: DO("录音开关", rec(f, rnd(2))); break;
    case 19: DO("勿扰开关", dnd(f, !rnd(3))); break;
    case 20: if (rnd(4)) DO("换页", fake_in(f, PN_IN_GO, PAGE[rnd(4)], 0, NULL)); else DO("回主页", fake_in(f, PN_IN_HOME, 0, 0, NULL)); break;
    case 21: DO("关弹层", pn_ov_close(f->c); fake_settle(f)); break;
    case 22: DO("办事的报结果", pn_card_result(f->c, id, rnd(2) ? "办成了" : NULL, rnd(2)); fake_settle(f)); break;
    case 23: DO("先放着", pn_card_answer(f->c, id, PNE_CARD_KEY_LATER, PNE_VIA_TOUCH, NULL); fake_settle(f)); break;
    case 24: DO("正在说话", f->sv.ai_busy = rnd(2)); break;
    case 25: { bool *const o[] = { &f->sv.set.push_join, &f->sv.set.push_ride, &f->sv.set.push_price, &f->sv.set.push_todo }; *o[rnd(4)] = rnd(3); DO("关掉一类", pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); fake_settle(f)); break; }
    case 26: if (!rnd(5)) { g.moved = true; if (rnd(2)) f->epoch += (rnd(7200) - 3600) * 1000LL; else f->epoch_ok = !f->epoch_ok; DO("改时间", pn_bus(f->c, PN_BUS_TIME_SET, 0, NULL); fake_settle(f)); } break;
    case 27: if (!rnd(5)) { DO("断电", check_acks(f); forget_acks(f); fake_power_cut(f, rnd(2) ? FAKE_CUT_SYNCED : FAKE_CUT_TORN)); keep(f); } else if (!rnd(4)) { DO("重启", restart(f)); keep(f); } break;      /* 断电前 0.8 秒里的事允许忘掉 */
    case 28: if (!rnd(40)) DO("清空", wipe(f)); break;
    case 29: for (int q = 0, nth = 0; q < f->sv.n_push; q++) if (!strcmp(pn_js(f->sv.push[q].body, "type", ""), "card_ack")) { if (!f->sv.push[q].done) { DO("手机回话", fake_push_ack(f, "card_ack", nth, rnd(3) ? PN_OK : PN_E_TIMEOUT)); break; } nth++; } break;
    case 30: case 31: g.short_op = true; DO("慢慢等", for (int z = rnd(200); z > 0; z--) { fake_run(f, 50); check(f); }); break;
    default: DO("等一会儿", fake_run(f, rnd(4) ? rnd(3000) : rnd(900000))); break;
    }
    check(f); g.short_op = false;
    /* 假服务只记得下这么多条，记满前清掉 */
    f->sv.n_act = f->sv.n_talk = f->sv.n_answer = f->sv.n_result = 0;
    if (f->sv.n_trace > 900) f->sv.n_trace = g.n_show = 0;
    if (f->sv.n_push > 400) { fake_push_clear(f); g.n_read = 0; }
}

/* 停下来，灭了屏放一小时：定时器不许比半分钟还密（docs/07 第 3 节），不然背夹睡不着 */
static void rest(fake_t *f)
{
    int n = 0; int64_t last = 0; const card_t *s = st(f);
    g.op = "静置"; f->sv.ai_busy = false; rec(f, false); dnd(f, false); pn_ov_close(f->c); fake_run(f, 600000); screen(f, PN_SCR_OFF);
    for (int i = 0; i < 3600; i++) {
        fake_run(f, 1000); if (s->t_pump.on && s->t_pump.at != last) { last = s->t_pump.at; n++; }
        if (i % 15 == 14 && pn_screen(f->c) >= PN_SCR_DIM) screen(f, PN_SCR_OFF);                   /* 提醒点亮的屏，假的不会自己熄 */
    }
    if (n > 120) BAD("一小时里排了 %d 次定时器", n);
}

PN_TEST(random_walk)
{
    const char *one = getenv("PN_SEED"), *many = getenv("PN_SEEDS"); int from = one ? atoi(one) : 1, n = one ? 1 : many ? atoi(many) : 12;
    for (int i = from; i < from + n; i++) {
        memset(&g, 0, sizeof g); g.seed = (uint32_t)i; g_r = g.seed * 2654435761u + 1; fake_t *f = up();
        for (int k = 0; k < STEPS; k++) step(f);
        rest(f); CHECK_INT(g.n_bad, 0);
        fake_free(f);
    }
}
PN_MAIN()
