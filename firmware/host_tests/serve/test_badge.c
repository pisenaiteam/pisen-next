/* 我的名片：亮出来、写标签、给对方看、收到的名片 */
#include "serve_test.h"
#include "serve/pn_serve_i.h"
#include "pn_diag_gen.h"

#define V (&fake_m(f)->badge)
#define W (&fake_m(f)->showcard)
#define URL "https://pisen.cc/c/7kq2m9"

static void set(fake_t *f, int rev, const char *more)
{
    static char j[900];
    snprintf(j, sizeof j, "{\"badge\":{\"rev\":%d,\"ready\":true,\"name\":\"林先生\",\"org\":\"PISEN 品胜\",\"title\":\"产品经理\"%s%s}}", rev, *more ? "," : "", more);
    RPC_OK(f, "badge_set", j);
}
static fake_t *ready(void) { fake_t *f = up(); fake_cap(f, PN_CAP_NFC, true); set(f, 3, "\"url\":\"" URL "\",\"nfc\":true"); return f; }
static void show(fake_t *f) { fake_in(f, PN_IN_BADGE_SHOW, 0, 0, NULL); }
static void back(fake_t *f) { fake_in(f, PN_IN_BACK, 0, 0, NULL); }
static void near(fake_t *f, int n) { pn_ev_t e = { .type = PN_EV_NFC_FIELD }; e.u.n = n; fake_ev(f, e); }
static void peer(fake_t *f, const char *id, const char *name, const char *more)
{
    static char j[700];
    snprintf(j, sizeof j, "{\"peer\":{\"id\":\"%s\",\"name\":\"%s\",\"at\":1795673100%s%s}}", id, name, *more ? "," : "", more);
    RPC_OK(f, "badge_evt", j);
}
/* 最后一条 badge_show 说的是不是这样 */
static bool told(fake_t *f, bool on, bool tapped) { const cJSON *p = fake_push(f, "badge_show", -1); return p && pn_jb(p, "on", !on) == on && pn_jb(p, "tapped", false) == tapped; }
static int trace_a(fake_t *f, uint16_t code) { for (int i = f->sv.n_trace - 1; i >= 0; i--) if (f->sv.trace[i].code == code) return f->sv.trace[i].ok ? f->sv.trace[i].a : -1000 + f->sv.trace[i].a; return -9999; }

PN_TEST(show_and_put_away)
{
    fake_t *f = ready(); CHECK_STR(f->nfc, ""); CHECK_INT(f->n_nfc, 1);             /* 开机说一遍「现在该是空的」 */
    CHECK(pn_badge_ready(f->c)); CHECK_INT(pn_badge_rev(f->c), 3);
    show(f); CHECK_INT(pn_page(f->c), PN_PG_BADGE);
    CHECK(V->ready); CHECK_STR(V->name, "林先生"); CHECK_STR(V->org, "PISEN 品胜"); CHECK_STR(V->title, "产品经理"); CHECK_STR(V->url, URL);
    CHECK_STR(V->foot, "让对方用手机碰一碰背夹，或扫上面的码"); CHECK_STR(V->strip_head, ""); CHECK_STR(V->hint, "");
    CHECK_STR(f->nfc, URL); CHECK(told(f, true, false)); CHECK_INT(f->sv.fx[PN_HAP_SOFT], 1);
    CHECK_INT(trace_a(f, PN_T_BADGE_OPEN), 1); CHECK_INT(trace_a(f, PN_T_BADGE_TAG), (int)strlen(URL));
    show(f); CHECK_INT(fake_push_n(f, "badge_show"), 1); CHECK_INT(f->n_nfc, 2);       /* 已经亮着，再说一遍什么都不做 */

    /* 四种都算收起：右键、回主页、自动熄屏、来电 */
    fake_run(f, 7000); back(f); CHECK_STR(f->nfc, ""); CHECK(told(f, false, false)); CHECK_INT(trace_a(f, PN_T_BADGE_CLOSE), 7);
    show(f); CHECK_STR(f->nfc, URL); fake_in(f, PN_IN_HOME, 0, 0, NULL); CHECK_STR(f->nfc, "");
    show(f); CHECK_STR(f->nfc, URL); pn_sleep_now(f->c); fake_settle(f); CHECK_STR(f->nfc, ""); CHECK(told(f, false, false)); pn_home(f->c, PN_SHEET_MIN); pn_wake(f->c, "t"); fake_settle(f); CHECK_STR(f->nfc, "");
    show(f); CHECK_STR(f->nfc, URL); pn_go(f->c, PN_PG_CALL, NULL); fake_settle(f); CHECK_STR(f->nfc, "");
    CHECK_INT(trace_a(f, PN_T_BADGE_OPEN), 4); CHECK_INT(fake_trace_n(f, PN_T_BADGE_CLOSE), 4);
    pn_home(f->c, PN_SHEET_MIN); fake_settle(f); pn_badge_show(f->c, true); fake_settle(f); CHECK_STR(f->nfc, URL); pn_badge_show(f->c, false); fake_settle(f); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_STR(f->nfc, "");
    fake_free(f);
}

PN_TEST(phone_comes_near)
{
    fake_t *f = ready(); near(f, 1); CHECK_INT(fake_push_n(f, "badge_show"), 0);
    show(f); int soft = f->sv.fx[PN_HAP_SOFT], act = f->sv.n_activity;
    near(f, 1); CHECK(told(f, true, true)); CHECK_INT(f->sv.fx[PN_HAP_SOFT], soft + 1); CHECK_INT(f->sv.n_activity, act + 1); CHECK_INT(trace_a(f, PN_T_BADGE_NEAR), 1);
    near(f, 0); near(f, 1); fake_run(f, 2900); near(f, 1); CHECK_INT(fake_push_n(f, "badge_show"), 2);      /* 贴着时场一闪一闪，只算一次 */
    fake_run(f, 200); near(f, 1); CHECK_INT(trace_a(f, PN_T_BADGE_NEAR), 2);
    back(f); CHECK_INT(f->sv.trace[f->sv.n_trace - 1].b, 2); fake_run(f, 10000); soft = f->sv.fx[PN_HAP_SOFT]; int n = fake_push_n(f, "badge_show");
    near(f, 1); CHECK_INT(f->sv.fx[PN_HAP_SOFT], soft); CHECK_INT(fake_push_n(f, "badge_show"), n);         /* 收起以后碰了没反应 */
    fake_free(f);
}

PN_TEST(no_badge_yet)
{
    fake_t *f = up(); CHECK(!pn_badge_ready(f->c)); CHECK_INT(pn_badge_rev(f->c), 0);
    fake_cap(f, PN_CAP_NFC, true); show(f); CHECK(!V->ready); CHECK_STR(V->hint, "先在手机 App 里做一张名片"); CHECK_STR(V->foot, "按左键，在手机上打开"); CHECK_STR(f->nfc, "");
    CHECK_INT(fake_push_n(f, "badge_show"), 0); CHECK_INT(fake_trace_n(f, PN_T_BADGE_OPEN), 0);
    CHECK(fake_gesture(f, PN_G_LEFT, 0)); pn_act_t *a = act_last(f, PNE_RUN_OPEN_PHONE); REQUIRE(a); CHECK_STR(act_arg(f, a), "badge"); CHECK_STR(V->foot, "正在手机上打开");
    act_put(f, a, PNE_ACT_ST_RUNNING, true, ""); CHECK_STR(V->foot, "正在手机上打开");
    act_put(f, a, PNE_ACT_ST_NEED_PHONE, true, ""); CHECK_STR(V->foot, "去手机上点一下通知");
    fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_OPEN_PHONE), PNE_ACT_ST_HANDED_OFF, true, ""); CHECK_STR(V->foot, "已在手机上打开");
    fake_gesture(f, PN_G_LEFT, 0); act_put(f, act_last(f, PNE_RUN_OPEN_PHONE), PNE_ACT_ST_UNKNOWN, false, ""); CHECK_STR(V->foot, "没打开，去手机 App 里看看");
    link_to(f, false); fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(V->foot, "手机没连上"); CHECK_INT(act_n(f, PNE_RUN_OPEN_PHONE), 3);
    link_to(f, true); f->sv.n_act = 32; fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(V->foot, "手机正忙，过一会儿再按一次");
    fake_in(f, PN_IN_SHOWCARD, PN_SHOW_BADGE, 0, NULL); CHECK_INT(pn_page(f->c), PN_PG_BADGE);              /* 没有名片，没什么可给人看 */
    set(f, 1, "\"url\":\"" URL "\",\"nfc\":true"); CHECK(V->ready); CHECK_STR(f->nfc, URL); CHECK(told(f, true, false));      /* 正看着这一页，手机上做好了：马上亮出来 */
    RPC_OK(f, "badge_set", "{\"badge\":{\"rev\":2,\"ready\":false}}"); CHECK(!V->ready); CHECK_STR(f->nfc, ""); CHECK(told(f, false, false));
    fake_free(f);
}

PN_TEST(without_link_or_tag)
{
    fake_t *f = up(); fake_cap(f, PN_CAP_NFC, true); set(f, 1, ""); show(f);
    CHECK_STR(V->name, "林先生"); CHECK_STR(V->url, ""); CHECK_STR(V->foot, ""); CHECK_STR(f->nfc, ""); CHECK_INT(trace_a(f, PN_T_BADGE_TAG), 0);       /* 不画码，也不写「碰一碰」 */
    near(f, 1); CHECK_INT(fake_trace_n(f, PN_T_BADGE_NEAR), 0);
    fake_in(f, PN_IN_SHOWCARD, PN_SHOW_BADGE, 0, NULL); CHECK_STR(W->sub, ""); back(f);
    set(f, 2, "\"url\":\"" URL "\""); CHECK_STR(V->url, URL); CHECK_STR(V->foot, "让对方扫上面的码"); CHECK_STR(f->nfc, "");      /* 用户不要写进标签 */
    set(f, 3, "\"url\":\"" URL "\",\"nfc\":true"); CHECK_STR(f->nfc, URL);
    set(f, 4, "\"url\":\"http://a.cn/x\",\"nfc\":true"); CHECK_STR(f->nfc, "http://a.cn/x"); CHECK_STR(V->url, "http://a.cn/x");      /* 换了链接，码和标签都跟着换 */
    back(f); fake_cap(f, PN_CAP_NFC, false); show(f); CHECK_STR(V->foot, "让对方扫上面的码"); CHECK_INT(trace_a(f, PN_T_BADGE_TAG), -1000 + PN_E_UNSUPPORTED);      /* 标签坏了或没装 */
    fake_in(f, PN_IN_SHOWCARD, PN_SHOW_BADGE, 0, NULL); CHECK_STR(W->sub, "扫码看名片"); back(f);
    fake_cap(f, PN_CAP_NFC, true); CHECK_STR(f->nfc, "http://a.cn/x"); CHECK_STR(V->foot, "让对方用手机碰一碰背夹，或扫上面的码");
    fake_free(f);
}

PN_TEST(tag_keeps_failing)
{
    fake_t *f = ready(); f->nfc_fail = PN_E_IO; int n = f->n_nfc; show(f);
    CHECK_INT(f->n_nfc, n + 1); CHECK_INT(trace_a(f, PN_T_BADGE_TAG), -1000 + PN_E_IO); CHECK_STR(V->url, URL);       /* 二维码照常 */
    near(f, 1); CHECK_INT(fake_trace_n(f, PN_T_BADGE_NEAR), 0);
    fake_run(f, 4900); CHECK_INT(f->n_nfc, n + 1); fake_run(f, 200); CHECK_INT(f->n_nfc, n + 2);
    f->nfc_fail = 0; fake_run(f, 5100); CHECK_STR(f->nfc, URL); CHECK_INT(trace_a(f, PN_T_BADGE_TAG), (int)strlen(URL));
    f->nfc_fail = PN_E_IO; n = f->n_nfc; back(f); fake_run(f, 60000); CHECK_INT(f->n_nfc, n + 3);                     /* 试三次就不试了 */
    f->nfc_fail = 0; fake_cap(f, PN_CAP_NFC, false); fake_cap(f, PN_CAP_NFC, true); CHECK_STR(f->nfc, "");             /* 标签又好了，再说一遍 */
    fake_free(f);
}

PN_TEST(keep_link_after_closing)
{
    fake_t *f = ready(); set(f, 4, "\"url\":\"" URL "\",\"nfc\":true,\"nfc_keep\":true"); CHECK_STR(f->nfc, URL);
    show(f); back(f); CHECK_STR(f->nfc, URL); near(f, 1); CHECK_INT(fake_trace_n(f, PN_T_BADGE_NEAR), 0);
    set(f, 5, "\"url\":\"" URL "\",\"nfc\":true"); CHECK_STR(f->nfc, "");                                             /* 关掉开关，马上擦 */
    fake_free(f);
}

PN_TEST(bad_input)
{
    fake_t *f = ready(); char j[700], u[200]; memset(u, 'a', sizeof u); memcpy(u, "https://", 8); u[129] = 0;
    RPC_ERR(f, "badge_set", "{}", "bad_field:badge");
    RPC_ERR(f, "badge_set", "{\"badge\":{\"rev\":9,\"ready\":true,\"name\":\"\"}}", "bad_field:name");
    static const char *const BAD[] = { "javascript:alert(1)", "pisen.cc/c/1", "https://a b.cn", "https://a.cn/\\n", "ftp://a.cn" };
    for (int i = 0; i < (int)PN_ARRAY_LEN(BAD); i++) { snprintf(j, sizeof j, "{\"badge\":{\"rev\":9,\"ready\":true,\"name\":\"A\",\"url\":\"%s\"}}", BAD[i]); RPC_ERR(f, "badge_set", j, "bad_field:url"); }
    snprintf(j, sizeof j, "{\"badge\":{\"rev\":9,\"ready\":true,\"name\":\"A\",\"url\":\"%s\"}}", u); RPC_ERR(f, "badge_set", j, "bad_field:url");        /* 129 字节：截短了就是另一个地址 */
    u[128] = 0; snprintf(j, sizeof j, "{\"badge\":{\"rev\":9,\"ready\":true,\"name\":\"A\",\"url\":\"%s\",\"nfc\":true}}", u); RPC_OK(f, "badge_set", j); show(f); CHECK_STR(f->nfc, u); CHECK_STR(V->url, u);
    RPC_ERR(f, "badge_evt", "{\"peer\":{\"id\":\"a\\/b\",\"name\":\"王敏\",\"at\":1}}", "bad_field:peer.id");
    RPC_ERR(f, "badge_evt", "{\"peer\":{\"id\":\"p1\",\"name\":\"\",\"at\":1}}", "bad_field:peer.name");
    RPC_ERR(f, "badge_evt", "{\"peer\":{\"id\":\"p1\",\"name\":\"王敏\",\"at\":-5}}", "bad_field:peer.at");
    RPC_ERR(f, "badge_evt", "{\"peer\":{\"id\":\"p1\",\"name\":\"王敏\",\"at\":1,\"event_id\":\"..\\/..\"}}", "bad_field:peer.event_id");
    RPC_OK(f, "badge_evt", "{}"); CHECK_STR(V->strip_head, ""); CHECK_INT(f->sv.n_talk, 0);
    fake_in(f, PN_IN_SHOWCARD, 99, 0, NULL); CHECK_INT(pn_page(f->c), PN_PG_BADGE);
    fake_free(f);
}

PN_TEST(opened_and_given_back)
{
    fake_t *f = ready(); show(f);
    RPC_OK(f, "badge_evt", "{\"opened\":true}"); CHECK_STR(V->strip_head, "对方打开了你的名片"); CHECK_STR(V->strip_sub, "等对方回递"); CHECK_INT(f->sv.n_talk, 0);
    f->sv.n_ev = 1; PN_COPY(f->sv.ev[0].id, "ev-9"); PN_COPY(f->sv.ev[0].title, "周五去上海");
    peer(f, "p1", "王敏", "\"org\":\"星河智能\",\"title\":\"采购总监\",\"event_id\":\"ev-9\"");
    CHECK_STR(V->strip_head, "王敏 回递了名片"); CHECK_STR(V->strip_sub, "星河智能 · 采购总监 · 挂到「周五去上海」"); CHECK_INT(V->strip_tone, PN_TONE_OK); CHECK_INT(f->sv.fx[PN_HAP_DONE], 1);
    CHECK_STR(f->sv.talk[0].head, "王敏 回递了名片"); CHECK_STR(f->sv.talk[0].link, "去手机上看");
    peer(f, "p1", "王敏", "\"org\":\"星河智能\",\"title\":\"采购总监\",\"event_id\":\"ev-9\""); peer(f, "p1", "王敏", "\"title\":\"采购\""); CHECK_INT(f->sv.n_talk, 1); CHECK_INT(f->sv.fx[PN_HAP_DONE], 1);      /* 同一张不再说 */
    back(f); show(f); CHECK_STR(V->strip_head, ""); back(f);                                                          /* 上一位的事不给下一位看 */
    /* 手机不在时对方回的，连上以后才到 */
    RPC_OK(f, "badge_evt", "{\"opened\":true}"); RPC_OK(f, "badge_evt", "{\"opened\":true}"); CHECK_INT(f->sv.n_talk, 2); CHECK_STR(f->sv.talk[1].head, "有人打开了你的名片");
    peer(f, "p2", "李娜", ""); CHECK_INT(f->sv.n_talk, 3); CHECK_STR(f->sv.talk[2].head, "李娜 回递了名片"); CHECK_INT(f->sv.fx[PN_HAP_DONE], 1);
    show(f); CHECK_STR(V->strip_head, "李娜 回递了名片"); CHECK_STR(V->strip_sub, ""); back(f); show(f); CHECK_STR(V->strip_head, "");
    fake_run(f, 3700000); back(f); RPC_OK(f, "badge_evt", "{\"opened\":true}"); CHECK_INT(f->sv.n_talk, 4);
    fake_free(f);
}

static int stored(fake_t *f)
{
    size_t n; const char *d = (const char *)fake_fs_get(f, PN_VOL_DATA, "st/peers.json", &n);
    int k = 0; for (size_t i = 0; d && i + 5 < n; i++) k += !memcmp(d + i, "\"id\":", 5);
    return k;
}

PN_TEST(last_fifty_are_kept)
{
    fake_t *f = ready(); char id[16];
    for (int i = 0; i < 60; i++) { snprintf(id, sizeof id, "p%d", i); peer(f, id, "某人", ""); }
    fake_run(f, 2000); CHECK_INT(stored(f), 50);
    fake_power_cut(f, FAKE_CUT_SYNCED); fake_run(f, 1000); f->sv.n_talk = 0;
    peer(f, "p59", "某人", ""); peer(f, "p10", "某人", ""); CHECK_INT(f->sv.n_talk, 0);       /* 重启也记得收过 */
    peer(f, "p9", "某人", ""); CHECK_INT(f->sv.n_talk, 1); fake_run(f, 2000); CHECK_INT(stored(f), 50);
    fake_free(f);
}

PN_TEST(sign_for_others)
{
    fake_t *f = ready(); show(f); int keep = f->sv.n_keep_on;
    CHECK(fake_gesture(f, PN_G_LEFT, 0)); CHECK_INT(pn_page(f->c), PN_PG_SHOWCARD); CHECK_INT(W->kind, PN_SHOW_BADGE); CHECK_STR(W->big, "林先生"); CHECK_STR(W->sub, "碰一碰 · 或扫码"); CHECK_STR(V->url, URL);
    CHECK_STR(f->nfc, URL); CHECK_INT(fake_push_n(f, "badge_show"), 1); CHECK_INT(f->sv.n_keep_on, keep + 1);          /* 一直亮着，中间没有收起过 */
    CHECK(!fake_gesture(f, PN_G_LEFT, 0)); CHECK(!fake_gesture(f, PN_G_RIGHT, 0));
    CHECK(fake_gesture(f, PN_G_AI_DOWN, 0)); CHECK(fake_gesture(f, PN_G_AI_ARM, 500)); CHECK(fake_gesture(f, PN_G_AI_UP, 2000)); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(f->sv.n_voice_open, 0);       /* 屏朝着别人，不说话 */
    fake_run(f, 100000); near(f, 1); fake_run(f, 100000); CHECK_INT(f->sv.n_keep_on, keep + 1); fake_run(f, 21000); CHECK_INT(f->sv.n_keep_on, keep);       /* 两分钟没动静，让屏照常熄 */
    pn_sleep_now(f->c); fake_settle(f); CHECK_STR(f->nfc, ""); CHECK_INT(pn_page(f->c), PN_PG_SHOWCARD);
    pn_wake(f->c, "t"); fake_settle(f); CHECK_STR(f->nfc, URL); CHECK_INT(f->sv.n_keep_on, keep + 1);                   /* 再点亮还在原处 */
    fake_in(f, PN_IN_SHOWCARD, 0, 0, NULL); CHECK_INT(pn_page(f->c), PN_PG_BADGE); CHECK_INT(f->sv.n_keep_on, keep); CHECK_STR(f->nfc, URL);
    fake_gesture(f, PN_G_LEFT, 0); RPC_OK(f, "badge_set", "{\"badge\":{\"rev\":9,\"ready\":false}}"); CHECK_INT(pn_page(f->c), PN_PG_BADGE); CHECK(!V->ready); CHECK_STR(f->nfc, "");       /* 手机上删了名片 */
    fake_free(f);
}

PN_TEST(recording_sign)
{
    fake_t *f = ready(); fake_in(f, PN_IN_SHOWCARD, PN_SHOW_REC, 0, NULL); CHECK_INT(pn_page(f->c), PN_PG_HOME);       /* 没在录，没有牌子 */
    f->sv.rec_on = true; PN_COPY(f->sv.rec_id, "r1"); f->sv.rec_ms = 759000; pn_go(f->c, PN_PG_REC, NULL); fake_settle(f);
    fake_in(f, PN_IN_SHOWCARD, PN_SHOW_REC, 0, NULL); CHECK_INT(W->kind, PN_SHOW_REC); CHECK_STR(W->big, "REC"); CHECK_STR(W->clock, "12:39"); CHECK_STR(W->sub, "正在录音 · Recording");
    CHECK_STR(f->nfc, ""); CHECK_INT(fake_push_n(f, "badge_show"), 0);                                                  /* 这不是名片 */
    f->sv.rec_ms = 760000; fake_run(f, 1000); CHECK_STR(W->clock, "12:40");
    pn_sleep_now(f->c); fake_settle(f); uint32_t rev = W->rev; fake_run(f, 10000); CHECK_INT(W->rev, rev);              /* 屏熄了不再一秒一刷 */
    pn_wake(f->c, "t"); fake_settle(f);
    f->sv.rec_on = false; pn_bus(f->c, PN_BUS_REC, 0, "r1"); fake_settle(f); CHECK_INT(pn_page(f->c), PN_PG_REC); CHECK_INT(f->sv.n_keep_on, 0);       /* 停了就不能再写「正在录音」，回到原来那一页 */
    /* 亮着名片时换过来的，停了换回名片 */
    pn_home(f->c, PN_SHEET_MIN); fake_settle(f); f->sv.rec_on = true; show(f); fake_in(f, PN_IN_SHOWCARD, PN_SHOW_BADGE, 0, NULL); fake_in(f, PN_IN_SHOWCARD, PN_SHOW_REC, 0, NULL); CHECK_INT(W->kind, PN_SHOW_REC); CHECK_STR(f->nfc, "");
    f->sv.rec_on = false; pn_bus(f->c, PN_BUS_REC, 0, "r1"); fake_settle(f); CHECK_INT(pn_page(f->c), PN_PG_SHOWCARD); CHECK_INT(W->kind, PN_SHOW_BADGE); CHECK_STR(W->big, "林先生"); CHECK_STR(W->clock, ""); CHECK_STR(f->nfc, URL);
    fake_free(f);
}

PN_TEST(link_reboot_and_no_clock)
{
    fake_t *f = ready(); show(f); fake_push_clear(f); link_to(f, false); near(f, 1); CHECK_INT(fake_push_n(f, "badge_show"), 0); CHECK_INT(fake_trace_n(f, PN_T_BADGE_NEAR), 1); CHECK_STR(V->url, URL);      /* 手机不在也能亮 */
    link_to(f, true); CHECK(told(f, true, false)); fake_run(f, 2000);
    f->epoch_ok = false; fake_power_cut(f, FAKE_CUT_TORN); CHECK_STR(f->nfc, URL);                                      /* 亮着时断电：标签里还有网址 */
    pn_home(f->c, PN_SHEET_MIN); fake_settle(f); fake_cap(f, PN_CAP_NFC, true); CHECK_STR(f->nfc, ""); CHECK(pn_badge_ready(f->c)); CHECK_INT(pn_badge_rev(f->c), 3);
    f->lane[PN_LANE_DATA].hold = true; show(f); CHECK_STR(V->name, "林先生"); CHECK_INT(pn_jn(fake_push(f, "badge_show", -1), "at", -1), 0);      /* 盘卡着、没对过时，都不影响亮 */
    set(f, 8, "\"url\":\"" URL "/8\",\"nfc\":true"); CHECK_STR(V->url, URL "/8"); f->lane[PN_LANE_DATA].hold = false; fake_run(f, 3000);
    fake_time(f, 2020, 1, 1, 0, 0); CHECK_STR(V->url, URL "/8"); fake_reboot(f); CHECK_INT(pn_badge_rev(f->c), 8);
    fake_free(f);
}

PN_TEST(wipe_and_power_off)
{
    fake_t *f = ready(); peer(f, "p1", "王敏", ""); show(f); fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 2000); CHECK_STR(f->nfc, URL);
    pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f);
    CHECK_STR(f->nfc, ""); CHECK_INT(f->sv.n_settling, 1); fake_run(f, 600); CHECK_INT(f->sv.n_settling, 0); CHECK_INT(f->sv.n_keep_on, 0);
    CHECK(!pn_badge_ready(f->c)); CHECK_INT(pn_badge_rev(f->c), 0); pn_home(f->c, PN_SHEET_MIN); fake_settle(f); show(f); CHECK(!V->ready); CHECK_STR(V->name, ""); CHECK_STR(V->url, ""); CHECK_STR(V->strip_head, ""); back(f);
    f->nfc_fail = PN_E_IO; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); int n = f->n_nfc; fake_run(f, 5100); CHECK_INT(f->n_nfc, n + 1); f->nfc_fail = 0;      /* 没擦掉，再擦 */
    fake_run(f, 20000); set(f, 1, "\"url\":\"" URL "\",\"nfc\":true"); show(f); CHECK_STR(f->nfc, URL);
    pn_bus(f->c, PN_BUS_POWER_OFF, 0, NULL); fake_settle(f); CHECK_STR(f->nfc, ""); CHECK_INT(f->sv.n_settling, 1); fake_run(f, 600); CHECK_INT(f->sv.n_settling, 0);       /* 关机前擦掉，等它擦完 */
    fake_free(f);
    /* 收起时没擦掉、正等着过一会儿再擦，这时关机：不等了，马上再擦 */
    f = ready(); show(f); f->nfc_fail = PN_E_IO; back(f); CHECK_STR(f->nfc, URL); f->nfc_fail = 0; fake_run(f, 1000); CHECK_STR(f->nfc, URL); pn_bus(f->c, PN_BUS_POWER_OFF, 0, NULL); fake_settle(f); CHECK_STR(f->nfc, ""); fake_free(f);
}

PN_TEST(hundred_times)
{
    fake_t *f = ready();
    for (int i = 0; i < 100; i++) {
        show(f); fake_gesture(f, PN_G_LEFT, 0); if (i % 3 == 0) near(f, 1); back(f); back(f); fake_push_clear(f); f->sv.n_trace = 0;
        CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_STR(f->nfc, ""); CHECK_INT(f->sv.n_keep_on, 0);
    }
    int n = f->n_nfc; fake_run(f, 3600000); CHECK_INT(f->n_nfc, n); CHECK_INT(f->sv.n_settling, 0);
    fake_free(f);
}

PN_MAIN()
