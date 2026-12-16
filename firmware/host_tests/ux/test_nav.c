/* test_nav.c —— 页面栈、弹层、菜单栏、整屏提示、开机和关机画面。 */
#include "ux_t.h"

/* ==================== 旁听和假主人 ==================== */

static struct { int32_t n; char s[PN_S_ID]; } pages[256]; static int n_pages, n_power;
static bool take; static pn_gesture_t last_g; static int n_g;
static void hear(pn_core_t *c, void *st, const pn_bus_t *b) { if (b->id == PN_BUS_PAGE && n_pages < 256) { pages[n_pages].n = b->n; PN_COPY(pages[n_pages++].s, b->s); } }
static bool owner(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms) { last_g = g; n_g++; return take; }
static bool power_in(pn_core_t *c, void *st, const pn_intent_t *in) { n_power += in->type == PN_IN_POWER_ASK; return in->type == PN_IN_POWER_ASK; }
/* 排在 nav 后面的模块：screen、nav 办了的不该再传下来，不归它们的要放过来 */
static int n_second, n_leak;
static bool home_in(pn_core_t *c, void *st, const pn_intent_t *in)
{
    static const uint8_t NAV[] = { PN_IN_GO, PN_IN_HOME, PN_IN_TAB, PN_IN_SHEET, PN_IN_PRIMARY, PN_IN_BACK, PN_IN_OV_CLOSE, PN_IN_TOUCH, PN_IN_CC, PN_IN_CC_SUB };
    for (int i = 0; i < (int)PN_ARRAY_LEN(NAV); i++) n_leak += in->type == NAV[i];
    n_second += in->type == PN_IN_SECONDARY;
    return false;
}
/* 第一个初始化的模块就来问 nav、screen、fx：状态还是空的，不能崩 */
static pn_page_t early_page; static bool early_popup;
static int early(pn_core_t *c, void *st)
{
    early_page = pn_page(c); early_popup = pn_can_popup(c);
    (void)pn_page_arg(c); (void)pn_ov(c); (void)pn_sheet(c); (void)pn_onboarding(c); (void)pn_screen(c);
    pn_activity(c); pn_sleep_now(c);
    return 0;
}
const pn_module_t pn_mod_conn = { .name = "conn(假)", .init = early };
const pn_module_t pn_mod_trace = { .name = "ear", .on_bus = hear };
const pn_module_t pn_mod_home = { .name = "home(假)", .pages = 1ULL << PN_PG_HOME, .ovs = 1u << PN_OV_CARD, .on_key = owner, .on_intent = home_in };
const pn_module_t pn_mod_power = { .name = "power(假)", .on_intent = power_in };

static const pn_nav_vm_t *nav(fake_t *f) { return &fake_m(f)->nav; }
static fake_t *start(void) { fake_t *f = up(); n_pages = n_g = n_power = 0; take = false; return f; }
static void in(fake_t *f, pn_intent_type_t t, int32_t a) { fake_in(f, t, a, 0, NULL); }
static void back(fake_t *f) { pn_back(f->c); fake_settle(f); }
static void home(fake_t *f, pn_sheet_t s) { pn_home(f->c, s); fake_settle(f); }

/* ==================== 栈 ==================== */

PN_TEST(push_pop_and_bus)
{
    fake_t *f = start();
    uint32_t seq = nav(f)->page_seq, r0 = fake_m(f)->rev;
    go(f, PN_PG_RECORDS, NULL);
    CHECK(fake_m(f)->rev != r0);                        /* 这一页的主人没编进来，界面也得知道换了页 */
    CHECK_INT(nav(f)->page, PN_PG_RECORDS); CHECK_INT(nav(f)->trans, PN_TR_PUSH); CHECK_INT(nav(f)->page_seq, seq + 1);
    go(f, PN_PG_RECORD, "r261126-1430-7f3a");
    CHECK_STR(pn_page_arg(f->c), "r261126-1430-7f3a");
    CHECK_INT(n_pages, 2); CHECK_INT(pages[1].n, PN_PG_RECORD); CHECK_STR(pages[1].s, "r261126-1430-7f3a");
    go(f, PN_PG_RECORD, "r261126-1430-7f3a");           /* 已经在这一条：不重新建，也不再通知 */
    CHECK_INT(nav(f)->page_seq, seq + 2); CHECK_INT(n_pages, 2);
    go(f, PN_PG_RECORD, "r261126-1500-0001");           /* 换一条就是换一页 */
    CHECK_INT(nav(f)->page_seq, seq + 3); CHECK_INT(n_pages, 3);
    back(f);
    CHECK_STR(pn_page_arg(f->c), "r261126-1430-7f3a"); CHECK_INT(nav(f)->trans, PN_TR_POP);
    back(f); back(f);
    CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_STR(pn_page_arg(f->c), "");
    uint32_t rev = fake_m(f)->rev, s2 = nav(f)->page_seq;
    back(f);                                            /* 到底了：什么都不变 */
    CHECK_INT(nav(f)->page_seq, s2); CHECK_INT(fake_m(f)->rev, rev);
    fake_free(f);
}

PN_TEST(twelve_deep)
{
    fake_t *f = start();
    char id[16];
    for (int i = 0; i < 30; i++) { PN_FMT(id, "r%d", i); go(f, PN_PG_RECORD, id); }
    for (int i = 29; i > 18; i--) { PN_FMT(id, "r%d", i); CHECK_STR(pn_page_arg(f->c), id); back(f); }       /* 留下最近的 11 层 */
    CHECK_INT(pn_page(f->c), PN_PG_HOME);               /* 根还在 */
    fake_free(f);
}

PN_TEST(replace_and_home)
{
    fake_t *f = start();
    go(f, PN_PG_MEET, NULL); go(f, PN_PG_REC, NULL);
    CHECK_INT(nav(f)->trans, PN_TR_UP);
    pn_replace(f->c, PN_PG_MINUTES, "r1"); fake_settle(f);
    CHECK_INT(pn_page(f->c), PN_PG_MINUTES); CHECK_STR(pn_page_arg(f->c), "r1");
    back(f); CHECK_INT(pn_page(f->c), PN_PG_MEET);      /* 录音页已经被换掉，退不回去 */
    pn_replace(f->c, PN_PG_ABOUT, NULL); fake_settle(f);
    CHECK_INT(nav(f)->trans, PN_TR_FADE);
    back(f); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    pn_replace(f->c, PN_PG_ABOUT, NULL); fake_settle(f);
    back(f); CHECK_INT(pn_page(f->c), PN_PG_HOME);      /* 根不会被换掉 */
    go(f, PN_PG_APPS, NULL); go(f, PN_PG_STORAGE, NULL);
    CHECK_INT(nav(f)->trans, PN_TR_ZOOM);
    ov(f, PN_OV_CARD);
    n_pages = 0;
    home(f, PN_SHEET_MAX);
    CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(pn_sheet(f->c), PN_SHEET_MAX); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(n_pages, 1);
    uint32_t seq = nav(f)->page_seq;
    home(f, PN_SHEET_MID);                              /* 本来就在主页：只动面板 */
    CHECK_INT(nav(f)->page_seq, seq); CHECK_INT(pn_sheet(f->c), PN_SHEET_MID); CHECK_INT(n_pages, 1);
    go(f, PN_PG_HOME, NULL); pn_replace(f->c, PN_PG_HOME, NULL); fake_settle(f);
    CHECK_INT(nav(f)->page_seq, seq); CHECK_INT(pn_sheet(f->c), PN_SHEET_MID);
    pn_sheet_set(f->c, (pn_sheet_t)7); CHECK_INT(pn_sheet(f->c), PN_SHEET_MID);
    fake_free(f);
}

PN_TEST(illegal_pages)
{
    fake_t *f = start();
    static const int NO[] = { PN_PG_NONE, PN_PG_BOOT, PN_PG_ONBOARD, PN_PG_AOD, PN_PG_COUNT, 999, -1 };
    uint32_t seq = nav(f)->page_seq;
    for (int i = 0; i < (int)PN_ARRAY_LEN(NO); i++) { pn_go(f->c, (pn_page_t)NO[i], NULL); pn_replace(f->c, (pn_page_t)NO[i], NULL); fake_settle(f); }
    CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(nav(f)->page_seq, seq); CHECK_INT(n_pages, 0);
    pn_ov_open(f->c, (pn_overlay_t)PN_OV_COUNT); pn_ov_open(f->c, (pn_overlay_t)-1); fake_settle(f);
    CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    ov(f, PN_OV_CARD); ov(f, PN_OV_NONE); CHECK_INT(pn_ov(f->c), PN_OV_CARD);                       /* 关要用 pn_ov_close */
    fake_free(f);
}

PN_TEST(early_callers_do_not_crash)
{
    fake_t *f = start();
    CHECK_INT(early_page, PN_PG_BOOT); CHECK(!early_popup);
    fake_free(f);
}

/* 录完了、挂断了，底下那一层不能再退回去；正开着的由它的主人换走 */
PN_TEST(dead_levels_removed)
{
    fake_t *f = start();
    go(f, PN_PG_REC, NULL); go(f, PN_PG_INBOX, NULL); go(f, PN_PG_CALL, NULL); go(f, PN_PG_AGENDA, NULL);
    rec(f, false); call(f, false);
    CHECK_INT(pn_page(f->c), PN_PG_AGENDA);
    back(f); CHECK_INT(pn_page(f->c), PN_PG_INBOX);
    back(f); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    go(f, PN_PG_REC, NULL); rec(f, false);
    CHECK_INT(pn_page(f->c), PN_PG_REC);
    go(f, PN_PG_PAIR, NULL); back(f); CHECK_INT(pn_page(f->c), PN_PG_REC);          /* 引导早走完了：从配对页退出来就是退一页 */
    go(f, PN_PG_CALL, NULL); call(f, false); CHECK_INT(pn_page(f->c), PN_PG_CALL); CHECK_INT(nav(f)->page, PN_PG_CALL);     /* 正开着的归它的主人换走 */
    fake_free(f);
}

/* ==================== 弹层 ==================== */

PN_TEST(overlays)
{
    fake_t *f = start();
    uint32_t pseq = nav(f)->page_seq, oseq = nav(f)->ov_seq;
    ov(f, PN_OV_CARD);
    CHECK_INT(nav(f)->ov, PN_OV_CARD); CHECK_INT(nav(f)->ov_seq, oseq + 1); CHECK_INT(nav(f)->page_seq, pseq);
    uint32_t vrev = fake_m(f)->card.rev;
    ov(f, PN_OV_CARD);                                  /* 已经开着：只刷新内容 */
    CHECK_INT(nav(f)->ov_seq, oseq + 1); CHECK_INT(fake_m(f)->card.rev, vrev + 1);
    uint32_t r0 = fake_m(f)->rev;
    ov(f, PN_OV_RIDE);                                  /* 它的主人没编进来，界面也得知道换了弹层 */
    CHECK_INT(pn_ov(f->c), PN_OV_RIDE); CHECK_INT(nav(f)->ov_seq, oseq + 2); CHECK(fake_m(f)->rev != r0);
    back(f); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    ov(f, PN_OV_CARD); go(f, PN_PG_INBOX, NULL); CHECK_INT(pn_ov(f->c), PN_OV_NONE);                /* 换页就收掉 */
    ov(f, PN_OV_CARD); go(f, PN_PG_INBOX, NULL); CHECK_INT(pn_ov(f->c), PN_OV_NONE);                /* 去的就是眼前这页也一样 */
    ov(f, PN_OV_AI); CHECK(!nav(f)->dark_under);        /* 亮着的时候叫助理，后面不用黑 */
    pn_ov_close(f->c); pn_ov_close(f->c); fake_settle(f);
    CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(n_pages, 1);
    fake_free(f);
}

/* ==================== 触摸：去哪一页 ==================== */

PN_TEST(menu_bar)
{
    fake_t *f = start();
    in(f, PN_IN_TAB, 1); CHECK_INT(pn_page(f->c), PN_PG_AGENDA); CHECK_INT(nav(f)->trans, PN_TR_PUSH); CHECK_INT(f->hap[PN_HAP_TICK], 1);
    in(f, PN_IN_TAB, 1); CHECK_INT(pn_page(f->c), PN_PG_RECORDS);
    hap_clear(f);
    in(f, PN_IN_TAB, 1); CHECK_INT(pn_page(f->c), PN_PG_RECORDS); CHECK_INT(f->hap[PN_HAP_EDGE], 1);               /* 到头 */
    in(f, PN_IN_TAB, -1); CHECK_INT(pn_page(f->c), PN_PG_AGENDA); CHECK_INT(nav(f)->trans, PN_TR_POP);
    in(f, PN_IN_TAB, 100 + PN_PG_INBOX); CHECK_INT(pn_page(f->c), PN_PG_INBOX); CHECK_INT(nav(f)->trans, PN_TR_FADE);
    uint32_t seq = nav(f)->page_seq;
    in(f, PN_IN_TAB, 100 + PN_PG_INBOX); CHECK_INT(nav(f)->page_seq, seq);                                         /* 点的就是这一页 */
    back(f); CHECK_INT(pn_page(f->c), PN_PG_AGENDA); CHECK_INT(nav(f)->trans, PN_TR_FADE);                         /* 菜单栏换页也能退 */
    go(f, PN_PG_INBOX, NULL); go(f, PN_PG_RECORDS, NULL); back(f); CHECK_INT(pn_page(f->c), PN_PG_INBOX); CHECK_INT(nav(f)->trans, PN_TR_FADE); back(f);
    hap_clear(f); go(f, PN_PG_INBOX, NULL);
    in(f, PN_IN_TAB, -1); CHECK_INT(pn_page(f->c), PN_PG_INBOX); CHECK_INT(f->hap[PN_HAP_EDGE], 1);                /* 左边也到头 */
    in(f, PN_IN_TAB, 100 + PN_PG_HOME); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    go(f, PN_PG_INBOX, NULL); home(f, PN_SHEET_MIN); CHECK_INT(nav(f)->page, PN_PG_HOME); CHECK_INT(nav(f)->trans, PN_TR_FADE);    /* 消息页和主页是并排的，不是「退」 */
    go(f, PN_PG_STORAGE, NULL); home(f, PN_SHEET_MIN); CHECK_INT(nav(f)->page, PN_PG_HOME); CHECK_INT(nav(f)->trans, PN_TR_POP);
    seq = nav(f)->page_seq; back(f); CHECK_INT(nav(f)->page_seq, seq);                                             /* 点主页 = 栈清到底 */
    static const int32_t NO[] = { 0, 2, -2, 99, 100, 100 + PN_PG_SETTINGS, 100 + PN_PG_COUNT, INT32_MAX, INT32_MIN };
    for (int i = 0; i < (int)PN_ARRAY_LEN(NO); i++) in(f, PN_IN_TAB, NO[i]);
    CHECK_INT(nav(f)->page_seq, seq);
    pn_sheet_set(f->c, PN_SHEET_MAX); in(f, PN_IN_TAB, 1); CHECK_INT(pn_page(f->c), PN_PG_HOME);                   /* 展开档没有菜单栏 */
    pn_sheet_set(f->c, PN_SHEET_MID); ov(f, PN_OV_CARD); in(f, PN_IN_TAB, 1); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    pn_ov_close(f->c); go(f, PN_PG_SETTINGS, NULL); in(f, PN_IN_TAB, 1); CHECK_INT(pn_page(f->c), PN_PG_SETTINGS);
    fake_free(f);
}

PN_TEST(go_intent)
{
    fake_t *f = start();
    fake_in(f, PN_IN_GO, PN_PG_RECORD, 0, "r1");
    CHECK_INT(pn_page(f->c), PN_PG_RECORD); CHECK_STR(pn_page_arg(f->c), "r1");
    static const int32_t NO[] = { PN_PG_NONE, PN_PG_BOOT, PN_PG_DOWN, PN_PG_ONBOARD, PN_PG_PAIR, PN_PG_OTA, PN_PG_SHOWCARD, PN_PG_AOD, PN_PG_NOTICE, PN_PG_COUNT, -1, INT32_MAX, INT32_MIN };
    for (int i = 0; i < (int)PN_ARRAY_LEN(NO); i++) { in(f, PN_IN_GO, NO[i]); CHECK_INT(pn_page(f->c), PN_PG_RECORD); }
    in(f, PN_IN_GO, PN_PG_REC); CHECK_INT(pn_page(f->c), PN_PG_RECORD);             /* 横条点晚了，已经录完了 */
    in(f, PN_IN_GO, PN_PG_CALL); CHECK_INT(pn_page(f->c), PN_PG_RECORD);
    rec(f, true); in(f, PN_IN_GO, PN_PG_REC); CHECK_INT(pn_page(f->c), PN_PG_REC);
    call(f, true); in(f, PN_IN_GO, PN_PG_CALL); CHECK_INT(pn_page(f->c), PN_PG_CALL);
    in(f, PN_IN_GO, PN_PG_HOME); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    in(f, PN_IN_CC, 1); CHECK_INT(pn_ov(f->c), PN_OV_CC);
    in(f, PN_IN_GO, PN_PG_SETTINGS); CHECK_INT(pn_page(f->c), PN_PG_SETTINGS); CHECK_INT(pn_ov(f->c), PN_OV_NONE);  /* 控制中心里点齿轮 */
    fake_free(f);
}

PN_TEST(home_and_sheet_intents)
{
    fake_t *f = start();
    in(f, PN_IN_SHEET, PN_SHEET_MAX);
    CHECK_INT(pn_sheet(f->c), PN_SHEET_MAX); CHECK_INT(f->hap[PN_HAP_SOFT], 1);
    in(f, PN_IN_SHEET, PN_SHEET_MAX); CHECK_INT(f->hap[PN_HAP_SOFT], 1);
    in(f, PN_IN_SHEET, 3); in(f, PN_IN_SHEET, -1); CHECK_INT(pn_sheet(f->c), PN_SHEET_MAX);
    uint32_t hrev = fake_m(f)->home.rev;
    in(f, PN_IN_SHEET, PN_SHEET_MIN); CHECK_INT(pn_sheet(f->c), PN_SHEET_MIN); CHECK_INT(fake_m(f)->home.rev, hrev + 1);
    in(f, PN_IN_SHEET, PN_SHEET_MID);
    ov(f, PN_OV_CARD); in(f, PN_IN_SHEET, PN_SHEET_MIN); CHECK_INT(pn_sheet(f->c), PN_SHEET_MID); pn_ov_close(f->c);        /* 弹层盖着不动 */
    go(f, PN_PG_STORAGE, NULL); in(f, PN_IN_SHEET, PN_SHEET_MIN); CHECK_INT(pn_sheet(f->c), PN_SHEET_MID);          /* 不在主页不动 */
    go(f, PN_PG_INBOX, NULL); back(f); CHECK_INT(pn_page(f->c), PN_PG_STORAGE); CHECK_INT(nav(f)->trans, PN_TR_POP);        /* 从别处进的消息页，退回去是「退」 */
    ov(f, PN_OV_CARD);
    in(f, PN_IN_HOME, 0);
    CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(pn_sheet(f->c), PN_SHEET_MID);
    fake_free(f);
}

/* 白钮 = 左键，左缘右划和点旁边 = 右键 */
PN_TEST(buttons_are_keys)
{
    fake_t *f = start();
    take = true;
    in(f, PN_IN_PRIMARY, 0); CHECK_INT(last_g, PN_G_LEFT); CHECK_INT(f->hap[PN_HAP_TICK], 1);
    rec(f, true);
    in(f, PN_IN_PRIMARY, 0); CHECK_INT(n_g, 2); CHECK_INT(f->sv.n_marks, 0);        /* 录音中点白钮照样办，不是标记 */
    in(f, PN_IN_BACK, 0); CHECK_INT(last_g, PN_G_RIGHT); CHECK_INT(n_g, 3);
    take = false; hap_clear(f);
    in(f, PN_IN_PRIMARY, 0); in(f, PN_IN_BACK, 0); CHECK_INT(f->hap[PN_HAP_EDGE], 2);
    go(f, PN_PG_STORAGE, NULL); ov(f, PN_OV_CARD);
    in(f, PN_IN_OV_CLOSE, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(pn_page(f->c), PN_PG_STORAGE);
    in(f, PN_IN_OV_CLOSE, 0); CHECK_INT(pn_page(f->c), PN_PG_STORAGE);              /* 没有弹层：不能当成退一页 */
    in(f, PN_IN_BACK, 0); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    n_second = 0; in(f, PN_IN_SECONDARY, 0); CHECK_INT(n_second, 1); in(f, PN_IN_BTN, 0); in(f, PN_IN_CHIP, 0); in(f, PN_IN_LINK, 0); in(f, PN_IN_UNDO, 0);
    CHECK_INT(pn_page(f->c), PN_PG_HOME);               /* 不归这里的，放过去 */
    n_leak = 0;
    in(f, PN_IN_PRIMARY, 0); in(f, PN_IN_BACK, 0); in(f, PN_IN_OV_CLOSE, 0); in(f, PN_IN_HOME, 0); in(f, PN_IN_TAB, 1); in(f, PN_IN_GO, PN_PG_SETTINGS); in(f, PN_IN_SHEET, 0); in(f, PN_IN_GO, PN_PG_HOME);
    in(f, PN_IN_SHEET, PN_SHEET_MAX); in(f, PN_IN_SHEET, PN_SHEET_MAX);
    in(f, PN_IN_TOUCH, 0); in(f, PN_IN_CC, 1); in(f, PN_IN_CC_SUB, PN_CC_PHONE); in(f, PN_IN_CC, 0);
    CHECK_INT(n_leak, 0);                               /* 归这里的，到此为止 */
    dark(f); n_second = 0;                              /* 熄着屏点到的东西：只点亮，什么都不办 */
    in(f, PN_IN_SECONDARY, 0); CHECK(pn_scr_lit(f->c)); CHECK_INT(n_second, 0);
    dark(f); in(f, PN_IN_GO, PN_PG_SETTINGS); CHECK(pn_scr_lit(f->c)); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    fake_free(f);
}

/* ==================== 能不能打断、能不能走开 ==================== */

PN_TEST(popup_rules)
{
    fake_t *f = start();
    CHECK(pn_can_popup(f->c));
    static const pn_page_t NO[] = { PN_PG_PAIR, PN_PG_DIAG, PN_PG_OTA, PN_PG_SHOWCARD };
    for (int i = 0; i < 4; i++) { go(f, NO[i], NULL); CHECK(!pn_can_popup(f->c)); home(f, PN_SHEET_MID); CHECK(pn_can_popup(f->c)); }
    dark(f); CHECK(pn_can_popup(f->c));                 /* 熄着能推：推的人自己点亮 */
    f->sv.diag_on = true; CHECK(!pn_can_popup(f->c)); f->sv.diag_on = false;
    f->sv.ota_on = true; CHECK(!pn_can_popup(f->c)); f->sv.ota_on = false;
    f->sv.wiping = true; CHECK(!pn_can_popup(f->c)); f->sv.wiping = false;
    f->sv.bound = false; CHECK(!pn_can_popup(f->c)); f->sv.bound = true;
    bus(f, PN_BUS_POWER_OFF, 0); CHECK(!pn_can_popup(f->c));
    fake_free(f);
}

PN_TEST(held_in_place)
{
    fake_t *f = start();
    go(f, PN_PG_OTA, NULL); f->sv.ota_on = true;
    in(f, PN_IN_HOME, 0); in(f, PN_IN_GO, PN_PG_SETTINGS); in(f, PN_IN_TAB, 1); in(f, PN_IN_CC, 1);
    CHECK_INT(pn_page(f->c), PN_PG_OTA); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    f->sv.ota_on = false;
    in(f, PN_IN_HOME, 0); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    fake_free(f);
}

PN_TEST(touch_lock)
{
    fake_t *f = start();
    CHECK(!nav(f)->touch_lock);
    go(f, PN_PG_SHOWCARD, NULL); CHECK(nav(f)->touch_lock); CHECK_INT(nav(f)->trans, PN_TR_UP);
    in(f, PN_IN_CC, 1); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    ov(f, PN_OV_CONFIRM); CHECK(!nav(f)->touch_lock);   /* 两键弹出关机确认：那是主人自己按的，得能点 */
    pn_ov_close(f->c); fake_settle(f); CHECK(nav(f)->touch_lock);
    back(f); CHECK(!nav(f)->touch_lock);
    fake_free(f);
}

/* ==================== 亮、熄时的页面 ==================== */

PN_TEST(user_light_goes_home)
{
    fake_t *f = start();
    go(f, PN_PG_SETTINGS, NULL); pn_sheet_set(f->c, PN_SHEET_MAX); dark(f);
    n_pages = 0;
    uint32_t seq = nav(f)->page_seq;
    in(f, PN_IN_TOUCH, 0);
    CHECK(pn_scr_lit(f->c)); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(pn_sheet(f->c), PN_SHEET_MIN);
    CHECK_INT(nav(f)->trans, PN_TR_WAKE); CHECK(nav(f)->page_seq != seq); CHECK_INT(n_pages, 1); CHECK_INT(f->hap[PN_HAP_TICK], 1);
    back(f); CHECK_INT(pn_page(f->c), PN_PG_HOME);      /* 栈清空了 */
    static const pn_page_t STAY[] = { PN_PG_REC, PN_PG_CALL, PN_PG_PAIR, PN_PG_DIAG, PN_PG_OTA, PN_PG_SHOWCARD };
    for (int i = 0; i < (int)PN_ARRAY_LEN(STAY); i++) {
        go(f, STAY[i], NULL); dark(f); CHECK(!pn_scr_lit(f->c));
        in(f, PN_IN_TOUCH, 0); CHECK_INT(pn_page(f->c), STAY[i]); CHECK_INT(nav(f)->page, STAY[i]);
        home(f, PN_SHEET_MID);
    }
    fake_free(f);
}

PN_TEST(business_light_keeps_page)
{
    fake_t *f = start();
    f->sv.set.aod = true;
    go(f, PN_PG_SETTINGS, NULL);
    n_pages = 0;
    dark(f);
    CHECK_INT(nav(f)->page, PN_PG_AOD); CHECK_INT(pn_page(f->c), PN_PG_SETTINGS); CHECK_INT(n_pages, 0);           /* 常显盖在上面，不算换页 */
    uint32_t seq = nav(f)->page_seq;
    go(f, PN_PG_ABOUT, NULL);                           /* 盖着的时候底下换页：常显不重画 */
    CHECK_INT(nav(f)->page, PN_PG_AOD); CHECK_INT(nav(f)->page_seq, seq); CHECK_INT(pn_page(f->c), PN_PG_ABOUT); CHECK_INT(n_pages, 1);
    pn_wake(f->c, "ride"); fake_settle(f);
    CHECK_INT(nav(f)->page, PN_PG_ABOUT); CHECK_INT(nav(f)->trans, PN_TR_WAKE); CHECK_INT(n_pages, 1);
    back(f); CHECK_INT(pn_page(f->c), PN_PG_SETTINGS);
    ov(f, PN_OV_CARD); dark(f); CHECK_INT(pn_ov(f->c), PN_OV_NONE);                                                 /* 熄屏收掉弹层 */
    fake_free(f);
}

/* 从熄屏里叫助理，看完接着熄；但办完事去了别处、又开了别的弹层，就别熄 */
PN_TEST(dark_under_moves_on)
{
    fake_t *f = start();
    f->sv.set.aod = false;
    for (int i = 0; i < 3; i++) {
        pn_wake(f->c, "t"); fake_settle(f); dark(f);
        fake_key(f, PN_KEY_AI, true); fake_run(f, 600);
        pn_wake(f->c, "ai"); pn_ov_open(f->c, PN_OV_AI); fake_settle(f);
        CHECK(nav(f)->dark_under);
        fake_key(f, PN_KEY_AI, false);
        pn_ov_close(f->c);
        if (i == 0) pn_go(f->c, PN_PG_AGENDA, NULL);
        if (i == 1) pn_ov_open(f->c, PN_OV_ACT);
        fake_settle(f);
        CHECK(!nav(f)->dark_under);
        CHECK_INT(pn_scr_lit(f->c), i < 2);
    }
    fake_free(f);
}

/* ==================== 整屏提示 ==================== */

static int n_fn; static void on_note(pn_core_t *c, void *arg) { n_fn++; if (arg) pn_notice_end(c); }
static void note(fake_t *f, const char *title, const char *btn, void *end) { pn_notice(f->c, &(pn_notice_t){ .icon = PN_IC_USB, .tone = PN_TONE_ACCENT, .title = title, .body = "这段时间不能录音", .btn = btn, .fn = end ? on_note : NULL, .arg = end }); fake_settle(f); }

PN_TEST(notice)
{
    fake_t *f = start();
    go(f, PN_PG_STORAGE, NULL); dark(f);
    note(f, "电脑正在使用", NULL, NULL);
    const pn_notice_vm_t *v = &fake_m(f)->notice;
    CHECK(pn_scr_lit(f->c)); CHECK_INT(nav(f)->page, PN_PG_NOTICE);
    CHECK_STR(v->title, "电脑正在使用"); CHECK_STR(v->body, "这段时间不能录音"); CHECK_STR(v->main.label, "知道了"); CHECK(v->main.on);
    CHECK_INT(v->icon, PN_IC_USB); CHECK_INT(v->tone, PN_TONE_ACCENT);
    fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(pn_page(f->c), PN_PG_STORAGE); CHECK_INT(nav(f)->page, PN_PG_STORAGE);           /* 没给回调：按了就关 */
    CHECK_INT(f->hap[PN_HAP_TICK], 1); CHECK_INT(f->hap[PN_HAP_EDGE], 0);
    note(f, "一", "停下", NULL); in(f, PN_IN_PRIMARY, 0); CHECK_INT(pn_page(f->c), PN_PG_STORAGE);
    note(f, "二", NULL, NULL); fake_press(f, PN_KEY_RIGHT, 100); CHECK_INT(pn_page(f->c), PN_PG_STORAGE);
    n_fn = 0;
    note(f, "三", "停下", (void *)1); CHECK_STR(v->main.label, "停下");
    uint32_t seq = nav(f)->page_seq, rev = v->rev;
    note(f, "四", "停下", (void *)1);                    /* 同时只有一个：换内容，不叠一层 */
    CHECK_INT(nav(f)->page_seq, seq); CHECK_STR(v->title, "四"); CHECK(v->rev != rev);
    fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(n_fn, 1); CHECK_INT(pn_page(f->c), PN_PG_STORAGE);
    back(f); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    fake_free(f);
}

PN_TEST(notice_buried_and_ended)
{
    fake_t *f = start();
    note(f, "一", NULL, NULL); go(f, PN_PG_CALL, NULL);
    uint32_t seq = nav(f)->page_seq;
    pn_notice_end(f->c); fake_settle(f);
    CHECK_INT(nav(f)->page_seq, seq);                   /* 眼前的通话页不用重新建 */
    CHECK_INT(pn_page(f->c), PN_PG_CALL); back(f); CHECK_INT(pn_page(f->c), PN_PG_HOME);            /* 压在下面的也拿掉 */
    note(f, "二", NULL, NULL); go(f, PN_PG_CALL, NULL); note(f, "三", NULL, NULL);                  /* 压在下面的换到上面来 */
    CHECK_INT(pn_page(f->c), PN_PG_NOTICE); back(f); CHECK_INT(pn_page(f->c), PN_PG_CALL); back(f); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    pn_notice_end(f->c); fake_settle(f); CHECK_INT(pn_page(f->c), PN_PG_HOME);                      /* 没有也能叫 */
    note(f, "四", NULL, NULL); ov(f, PN_OV_CARD); pn_notice_end(f->c); fake_settle(f);
    CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(pn_ov(f->c), PN_OV_CARD);                       /* 上面的弹层不动 */
    pn_ov_close(f->c);
    note(f, "五", NULL, NULL); dark(f); in(f, PN_IN_TOUCH, 0); CHECK_INT(pn_page(f->c), PN_PG_NOTICE);              /* 还没看到就熄了：亮起来还是它 */
    fake_free(f);
}

/* ==================== 开机、关机 ==================== */

PN_TEST(boot_screen)
{
    static const pn_boot_why_t WHY[] = { PN_BOOT_POWER_ON, PN_BOOT_SOFT, PN_BOOT_PANIC, PN_BOOT_WDT, PN_BOOT_BROWNOUT, PN_BOOT_OTA };
    for (int i = 0; i < (int)PN_ARRAY_LEN(WHY); i++) {
        n_pages = n_power = 0;
        fake_t *f = fake_new(NULL);
        fake_boot(f, WHY[i]);
        CHECK_INT(nav(f)->page, PN_PG_BOOT); CHECK_INT(pn_page(f->c), PN_PG_BOOT); CHECK_INT(pn_screen(f->c), PN_SCR_ON);
        CHECK_INT(f->led[PN_LED_LEFT], PN_LED_BREATH);
        CHECK_INT(f->hap[PN_HAP_LONG], WHY[i] == PN_BOOT_POWER_ON); CHECK_INT(hap_n(f), WHY[i] == PN_BOOT_POWER_ON);
        fake_run(f, 1000);
        in(f, PN_IN_TOUCH, 0); in(f, PN_IN_GO, PN_PG_SETTINGS); in(f, PN_IN_CC, 1); in(f, PN_IN_BACK, 0); in(f, PN_IN_HOME, 0); in(f, PN_IN_PRIMARY, 0);
        fake_press(f, PN_KEY_LEFT, 100); ov(f, PN_OV_CARD);
        CHECK_INT(nav(f)->page, PN_PG_BOOT); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK(!pn_can_popup(f->c));
        fake_run(f, 1500); CHECK_INT(nav(f)->page, PN_PG_BOOT);
        fake_run(f, 200);
        CHECK_INT(nav(f)->page, PN_PG_HOME); CHECK_INT(nav(f)->trans, PN_TR_FADE); CHECK_INT(pn_sheet(f->c), PN_SHEET_MIN);
        CHECK_INT(f->led[PN_LED_LEFT], PN_LED_OFF);
        CHECK_INT(n_pages, 2); CHECK_INT(pages[1].n, PN_PG_HOME);
        fake_free(f);
    }
}

/* 开机动画里来了电话：先记着，动画放完就在那一页 */
PN_TEST(page_pushed_during_boot)
{
    fake_t *f = fake_new(NULL);
    fake_boot(f, PN_BOOT_POWER_ON); fake_run(f, 500);
    go(f, PN_PG_CALL, NULL);
    CHECK_INT(nav(f)->page, PN_PG_BOOT);
    fake_run(f, 2500); CHECK_INT(nav(f)->page, PN_PG_CALL); back(f); CHECK_INT(nav(f)->page, PN_PG_HOME);
    fake_free(f);
}

PN_TEST(deep_sleep_wake)
{
    for (int aod = 0; aod < 2; aod++) {
        fake_t *f = fake_new(NULL);
        f->sv.set.aod = aod;
        fake_boot(f, PN_BOOT_WAKE_DEEP); fake_caps_all(f);
        CHECK_INT(pn_screen(f->c), aod ? PN_SCR_AOD : PN_SCR_OFF); CHECK_INT(f->screen, aod ? PN_SCR_AOD : PN_SCR_OFF);
        CHECK_INT(nav(f)->page, aod ? PN_PG_AOD : PN_PG_HOME); CHECK_INT(pn_page(f->c), PN_PG_HOME);
        CHECK_INT(hap_n(f), 0); CHECK_INT(f->led[PN_LED_LEFT], PN_LED_OFF); CHECK(can_sleep(f));       /* 不放动画、不亮、不振，接着能睡 */
        if (aod) in(f, PN_IN_TOUCH, 0); else fake_press(f, PN_KEY_RIGHT, 100);      /* 是按键叫醒的：平台补投一次 TOUCH */
        CHECK(pn_scr_lit(f->c)); CHECK_INT(nav(f)->page, PN_PG_HOME);
        fake_free(f);
    }
}

PN_TEST(power_off)
{
    fake_t *f = start();
    go(f, PN_PG_SETTINGS, NULL); ov(f, PN_OV_CARD);
    bus(f, PN_BUS_POWER_OFF, 0);
    CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(f->led[PN_LED_LEFT], PN_LED_BREATH);
    in(f, PN_IN_HOME, 0); in(f, PN_IN_BACK, 0); go(f, PN_PG_ABOUT, NULL); home(f, PN_SHEET_MID); back(f); note(f, "电量低", NULL, NULL); ov(f, PN_OV_CARD);
    fake_press(f, PN_KEY_RIGHT, 100);
    CHECK_INT(pn_page(f->c), PN_PG_SETTINGS); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(hap_n(f), 0);          /* 存文件的这一会儿什么都不认 */
    pn_replace(f->c, PN_PG_DOWN, "reboot"); pn_wake(f->c, "power"); fake_settle(f);                                 /* power 就是这么叫的 */
    CHECK_INT(nav(f)->page, PN_PG_DOWN); CHECK_INT(pn_page(f->c), PN_PG_DOWN); CHECK_STR(pn_page_arg(f->c), "reboot");
    fake_run(f, 60000); CHECK(pn_scr_lit(f->c)); CHECK_INT(nav(f)->page, PN_PG_DOWN);                               /* 写着「正在关机」的时候不熄 */
    fake_free(f);

    f = start(); f->sv.set.aod = false; rec(f, true); dark(f);                      /* 熄着、录着音的时候手机叫关 */
    bus(f, PN_BUS_POWER_OFF, 0);
    rec(f, false); CHECK_INT(pn_screen(f->c), PN_SCR_AOD);                          /* 录音收尾停了：马上要亮「正在关机」，中间不再黑一下 */
    pn_replace(f->c, PN_PG_DOWN, NULL); pn_wake(f->c, "power"); fake_settle(f);
    CHECK(pn_scr_lit(f->c)); CHECK_INT(nav(f)->page, PN_PG_DOWN); CHECK_STR(pn_page_arg(f->c), "");
    fake_free(f);

    f = start(); go(f, PN_PG_SETTINGS, NULL); n_pages = 0;                          /* 画面先换上了，通知晚一步才到：这中间按什么都不认 */
    pn_replace(f->c, PN_PG_DOWN, NULL); fake_settle(f); fake_press(f, PN_KEY_RIGHT, 100); fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(nav(f)->page, PN_PG_DOWN); CHECK_INT(n_pages, 1); bus(f, PN_BUS_POWER_OFF, 0); CHECK_INT(nav(f)->page, PN_PG_DOWN);
    fake_free(f);

    f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); fake_caps_all(f); fake_run(f, 500);                          /* 开机动画还在放就叫关 */
    bus(f, PN_BUS_POWER_OFF, 0);
    fake_run(f, 5000); CHECK_INT(nav(f)->page, PN_PG_BOOT);                         /* 动画到点了也别把主页露出来 */
    pn_replace(f->c, PN_PG_DOWN, NULL); fake_run(f, 5000); CHECK_INT(nav(f)->page, PN_PG_DOWN); CHECK_INT(f->led[PN_LED_LEFT], PN_LED_BREATH);
    fake_free(f);
}

/* ==================== 没绑定、清空 ==================== */

PN_TEST(unbound_home_is_pair)
{
    fake_t *f = fake_new(NULL); f->sv.bound = false;
    fake_boot(f, PN_BOOT_POWER_ON); ready(f);
    CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK(!pn_onboarding(f->c));              /* 不是第一次用：直接去配对 */
    home(f, PN_SHEET_MID); back(f); in(f, PN_IN_HOME, 0); in(f, PN_IN_GO, PN_PG_SETTINGS); in(f, PN_IN_CC, 1); in(f, PN_IN_TAB, 1);
    CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    f->sv.bound = true; bus(f, PN_BUS_BOUND, 0);
    CHECK_INT(pn_page(f->c), PN_PG_PAIR);               /* 「绑好了」那一面还要给人看 */
    pn_pair_done(f->c); fake_settle(f);
    CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(pn_sheet(f->c), PN_SHEET_MID);
    f->sv.bound = false; home(f, PN_SHEET_MID); CHECK_INT(nav(f)->page, PN_PG_PAIR);                /* 主页换成配对页，画面要跟着换 */
    f->sv.bound = true; go(f, PN_PG_HOME, NULL); CHECK_INT(nav(f)->page, PN_PG_HOME);
    go(f, PN_PG_PAIR, NULL); uint32_t seq = nav(f)->page_seq;
    f->sv.bound = false; home(f, PN_SHEET_MID); CHECK_INT(nav(f)->page_seq, seq);                   /* 眼前已经是它：不重新建 */
    back(f); CHECK_INT(nav(f)->page, PN_PG_PAIR);
    fake_free(f);
}

PN_TEST(wipe)
{
    fake_t *f = start();
    go(f, PN_PG_RECORD, "r-secret-1"); note(f, "老张的录音盘", NULL, NULL); pn_sheet_set(f->c, PN_SHEET_MAX); ov(f, PN_OV_CARD);
    CHECK(remembers(f, &pn_mod_nav, "r-secret-1")); CHECK(remembers(f, &pn_mod_nav, "老张"));
    f->sv.wiping = true; bus(f, PN_BUS_WIPE, 0);
    CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(pn_sheet(f->c), PN_SHEET_MIN);
    CHECK(!remembers(f, &pn_mod_nav, "r-secret-1")); CHECK(!remembers(f, &pn_mod_nav, "老张"));
    CHECK(!memmem(fake_m(f), sizeof(pn_model_t), "老张", 6));
    in(f, PN_IN_HOME, 0); back(f); CHECK_INT(pn_page(f->c), PN_PG_PAIR);
    home(f, PN_SHEET_MID); CHECK_INT(pn_page(f->c), PN_PG_PAIR);                    /* 绑定还没删完，也不能露出主页 */
    f->sv.bound = f->sv.wiping = false;
    home(f, PN_SHEET_MID); CHECK_INT(pn_page(f->c), PN_PG_PAIR);
    fake_free(f);

    f = start();                                        /* bind 先换上「正在解绑」再通知大家清空：那一页不能自己淡入自己 */
    go(f, PN_PG_PAIR, NULL); ov(f, PN_OV_CONFIRM);
    uint32_t seq = nav(f)->page_seq; int n = n_pages;
    f->sv.wiping = true; bus(f, PN_BUS_WIPE, 0);
    CHECK_INT(nav(f)->page, PN_PG_PAIR); CHECK_INT(nav(f)->page_seq, seq); CHECK_INT(n_pages, n); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    back(f); CHECK_INT(pn_page(f->c), PN_PG_PAIR);      /* 下面的主页已经没了 */
    fake_free(f);
}

PN_TEST(hundred_times)
{
    fake_t *f = start();
    uint32_t r = 11;
    for (int i = 0; i < 100; i++) {
        for (int j = 0; j < 6; j++) {
            r = r * 1103515245 + 12345;
            switch (r >> 16 & 7) {
            case 0: go(f, PN_PG_RECORD, "r1"); break;
            case 1: in(f, PN_IN_TAB, r >> 20 & 1 ? 1 : -1); break;
            case 2: ov(f, PN_OV_CARD); break;
            case 3: back(f); break;
            case 4: dark(f); break;
            case 5: pn_wake(f->c, "t"); fake_settle(f); break;
            case 6: note(f, "提示", NULL, NULL); break;
            default: in(f, PN_IN_TOUCH, 0); break;
            }
        }
        pn_wake(f->c, "t"); home(f, PN_SHEET_MID);
        CHECK_INT(nav(f)->page, PN_PG_HOME); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK(!nav(f)->dark_under); CHECK(!nav(f)->touch_lock);
        uint32_t seq = nav(f)->page_seq; back(f); CHECK_INT(nav(f)->page_seq, seq);       /* 栈里没剩东西 */
    }
    fake_run(f, 60000); CHECK(!pn_scr_lit(f->c)); CHECK(can_sleep(f));
    fake_free(f);
}

PN_MAIN()
