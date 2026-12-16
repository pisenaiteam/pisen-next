/* 框架：换页、弹层、触摸变意图。坐标是 480×640 的逻辑像素 */
#include "ui_kit.h"
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>

static uint16_t s_was[STAGE_W * STAGE_H];

/* 主页上摆一张建议卡 */
static void home_card(const char *id)
{
    M.home.has_card = true;
    snprintf(M.home.card_id, sizeof M.home.card_id, "%s", id);
    snprintf(M.home.info, sizeof M.home.info, "产品评审改到三点了");
    snprintf(M.home.say, sizeof M.home.say, "要我把车约到两点吗？");
    M.home.yes = (pn_btn_vm_t){ .label = "约车", .on = true };
    M.home.no = (pn_btn_vm_t){ .label = "不用", .on = true };
}

static void card(void)
{
    snprintf(M.card.id, sizeof M.card.id, "c1");
    snprintf(M.card.title, sizeof M.card.title, "改到三点了");
    snprintf(M.card.body, sizeof M.card.body, "产品评审从 14:30 改到 15:00");
    M.card.yes = (pn_btn_vm_t){ .label = "知道了", .on = true };
    M.card.no = (pn_btn_vm_t){ .label = "稍后", .on = true };
}

PN_TEST(create_destroy)
{
    begin();
    CHECK(!pn_ui_create(&(pn_ui_cfg_t){ .disp = s_disp, .intent = on_intent, .font_dir = FONTS }));   /* 只能有一份 */
    end();
    /* 没有字库：起不来，但屏上得有一句话，而且完整地在屏里 */
    CHECK(!pn_ui_create(&(pn_ui_cfg_t){ .disp = s_disp, .intent = on_intent, .font_dir = "没有这个目录" }));
    CHECK(!pn_ui_create(&(pn_ui_cfg_t){ .disp = s_disp, .intent = on_intent, .font_dir = NULL }));
    pn_ui_update(NULL, &M);                                /* 核心不用管有没有界面，照常调 */
    CHECK(!pn_ui_set_extra_font(NULL, FONTS "/reg.otf"));
    stage_run(100);
    int lit = 0, x0 = STAGE_W, x1 = 0;
    for (int i = 0; i < STAGE_W * STAGE_H; i++) {
        if (!stage_fb[i]) continue;
        int x = i % STAGE_W;
        lit++;
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
    }
    CHECK(lit > 5000 && x0 >= DP(PN_MARGIN) && x1 < STAGE_W - DP(PN_MARGIN));
    for (int i = 0; i < 4; i++) {
        begin();
        home_card("a");
        go(PN_PG_HOME, PN_OV_NONE);
        card();
        go(PN_PG_HOME, PN_OV_CARD);
        go(PN_PG_AOD, PN_OV_NONE);
        end();
    }
}

/* 没在重画，就不许有动画在空转：LVGL 会为它每 16 毫秒醒一次 */
static void no_idle_anim(const char *name)
{
    n_flush = 0;
    stage_run(1500);
    if (!n_flush && lv_anim_count_running()) PN_FAIL_("%s：没有东西在动，却有 %d 条动画在跑", name, lv_anim_count_running());
}

/* 每一页、每一种弹层都能建、能换数据、能拆。别人往总表里加的也在内 */
PN_TEST(every_view)
{
    begin();
    for (int p = PN_PG_NONE + 1; p < PN_PG_COUNT; p++) {
        REQUIRE(pn_page_def((pn_page_t)p));
        go((pn_page_t)p, PN_OV_NONE);
        push();
        stage_run(50);
        no_idle_anim(pn_page_def((pn_page_t)p)->name);
    }
    for (int o = PN_OV_NONE + 1; o < PN_OV_COUNT; o++) {
        REQUIRE(pn_overlay_def((pn_overlay_t)o));
        go(PN_PG_HOME, (pn_overlay_t)o);
        push();
        stage_run(50);
        no_idle_anim(pn_overlay_def((pn_overlay_t)o)->name);
    }
    end();
}

/* 换得比画得快：中间那几页不建，最后停在最新的一页 */
PN_TEST(fast_switch)
{
    begin();
    for (uint32_t i = 0; i < 20; i++) {
        M.nav.page = i % 2 ? PN_PG_HOME : PN_PG_AOD;
        M.nav.page_seq = 1000 + i;
        push();
    }
    stage_run(16);
    CHECK(pn_live_page()->def == pn_page_def(PN_PG_HOME));
    end();
}

/* 核心在自己的线程里灌数据，不拿图形库的锁；图形库这边同时在建、在画。最后停在最后给的那一份上 */
static _Atomic bool s_done;
static void *feeder(void *u)
{
    pn_model_t *m = u;
    static const struct { uint8_t p, o; } T[] = { { PN_PG_HOME, PN_OV_NONE }, { PN_PG_HOME, PN_OV_CARD }, { PN_PG_AOD, PN_OV_NONE },
                                                  { PN_PG_RECORDS, PN_OV_AI }, { PN_PG_HOME, PN_OV_CC } };
    for (uint32_t i = 1; i <= 2000; i++) {
        m->nav.page = T[i / 3 % PN_ARRAY_LEN(T)].p;
        m->nav.ov = T[i / 3 % PN_ARRAY_LEN(T)].o;
        m->nav.page_seq = m->nav.ov_seq = 90000 + i / 3;          /* 每换一次，同一页再换两回内容 */
        snprintf(m->home.say, sizeof m->home.say, "第 %u 版", i);
        snprintf(m->card.title, sizeof m->card.title, "第 %u 版", i);
        stage_bump(m, 1u << 20 | i);
        pn_ui_update(ui, m);
        usleep(i % 7 * 100);
    }
    atomic_store(&s_done, true);
    return NULL;
}

PN_TEST(two_threads)
{
    begin();
    home_card("a");
    card();
    pn_model_t *m = malloc(sizeof *m);
    memcpy(m, &M, sizeof *m);
    pthread_t th;
    atomic_store(&s_done, false);
    REQUIRE(!pthread_create(&th, NULL, feeder, m));
    while (!atomic_load(&s_done)) stage_run(20);
    pthread_join(th, NULL);
    stage_run(600);
    CHECK(pn_live_page()->def == pn_page_def(m->nav.page));
    CHECK(m->nav.ov == PN_OV_NONE ? !pn_live_overlay() : pn_live_overlay()->def == pn_overlay_def(m->nav.ov));
    if (m->nav.page == PN_PG_HOME) CHECK_STR(((const pn_home_vm_t *)pn_live_page()->vm)->say, m->home.say);
    free(m);
    end();
}

PN_TEST(tab_bar)
{
    begin();
    go(PN_PG_HOME, PN_OV_NONE);
    lv_obj_t *bar = lv_obj_get_child(lv_screen_active(), 2);
    for (int i = 0; i < 4; i++) { tap_obj(lv_obj_get_child(bar, i)); ONLY(PN_IN_TAB, 100 + (int)PN_TABS[i]); }
    swipe(300, 300, 200, 300); ONLY(PN_IN_TAB, 1);
    swipe(200, 300, 300, 300); ONLY(PN_IN_TAB, -1);
    go(PN_PG_SETTINGS, PN_OV_NONE);
    CHECK(lv_obj_is_hidden(bar));
    end();
}

PN_TEST(page_gestures)
{
    begin();
    go(PN_PG_ABOUT, PN_OV_NONE);
    swipe(10, 320, 120, 320);  ONLY(PN_IN_BACK, 0);
    swipe(240, 630, 240, 520); ONLY(PN_IN_HOME, 0);
    swipe(240, 5, 240, 120);   ONLY(PN_IN_CC, 1);
    go(PN_PG_HOME, PN_OV_CC);
    swipe(240, 620, 240, 520); ONLY(PN_IN_CC, 0);
    end();
}

PN_TEST(home_sheet)
{
    begin();
    home_card("a");
    go(PN_PG_HOME, PN_OV_NONE);
    swipe(240, 420, 240, 330); ONLY(PN_IN_SHEET, PN_SHEET_MAX);
    M.home.sheet = PN_SHEET_MAX; push(); stage_run(500);
    swipe(240, 30, 240, 180);  ONLY(PN_IN_SHEET, PN_SHEET_MID);
    M.home.sheet = PN_SHEET_MID; push(); stage_run(500);
    swipe(240, 420, 240, 520); ONLY(PN_IN_SHEET, PN_SHEET_MIN);
    M.home.sheet = PN_SHEET_MIN; push(); stage_run(500);
    swipe(240, 540, 240, 470); ONLY(PN_IN_SHEET, PN_SHEET_MID);
    M.home.sheet = PN_SHEET_MID; push(); stage_run(500);
    swipe(240, 420, 240, 380); NOTHING();                  /* 拉得不够远，弹回去 */
    swipe(240, 150, 240, 260); ONLY(PN_IN_CC, 1);          /* 从时间那一片往下拉 = 控制中心 */
    end();
}

PN_TEST(touch_lock)
{
    begin();
    home_card("a");
    M.nav.touch_lock = true;
    go(PN_PG_HOME, PN_OV_NONE);
    swipe(300, 300, 150, 300);
    swipe(240, 420, 240, 330);
    tap_obj(lv_obj_get_child(lv_obj_get_child(lv_screen_active(), 2), 0));
    CHECK_INT(n_touch, 0);                                 /* 锁着时连「有触摸」都不报，不然会把熄屏计时重置掉 */
    NOTHING();
    end();
}

/* 熄着的时候碰一下只点亮 */
PN_TEST(wake_only)
{
    begin();
    go(PN_PG_AOD, PN_OV_NONE);
    stage_tap(240, 320);
    CHECK_INT(n_touch, 1);
    NOTHING();
    M.sys.screen = PN_SCR_OFF;
    home_card("a");
    go(PN_PG_HOME, PN_OV_NONE);
    tap_obj(lv_obj_get_child(lv_obj_get_child(lv_screen_active(), 2), 0));
    CHECK_INT(n_touch, 1);
    NOTHING();
    end();
}

/* 弹层刚出来的 250 毫秒里不认点击；点遮罩 = 关掉；弹层开着时底下那页的手势不算 */
PN_TEST(overlay_touch)
{
    begin();
    go(PN_PG_HOME, PN_OV_NONE);
    card();
    M.nav.ov = PN_OV_CARD;
    M.nav.ov_seq += 1;
    push();
    stage_run(100);
    stage_tap(240, 100); NOTHING();
    stage_run(400);
    stage_tap(240, 100); ONLY(PN_IN_OV_CLOSE, 0);
    swipe(300, 100, 150, 100); NOTHING();
    swipe(10, 100, 120, 100); ONLY(PN_IN_BACK, 0);
    stage_run(100);
    stage_tap(100, 560); ONLY(PN_IN_PRIMARY, 0);
    stage_tap(400, 560); ONLY(PN_IN_SECONDARY, 0);
    end();
}

/* 手按着的时候底下换了东西，松手不许点中新的 */
PN_TEST(swap_under_finger)
{
    begin();
    home_card("a");
    go(PN_PG_HOME, PN_OV_NONE);
    stage_tap(100, 500); ONLY(PN_IN_PRIMARY, 0);
    stage_press(100, 500);
    push();                                                /* 同一件事，只是刷新了 */
    stage_run(50);
    stage_release(); ONLY(PN_IN_PRIMARY, 0);
    stage_press(100, 500);
    home_card("b");                                        /* 换成另一件事 */
    push();
    stage_run(50);
    stage_release(); NOTHING();
    /* 换了一整页：新页面上正好在手指底下的那颗钮也不许被点中 */
    stage_press(100, 500);
    M.nav.page_seq++;
    push();
    stage_run(400);
    stage_release(); NOTHING();
    stage_tap(100, 500); ONLY(PN_IN_PRIMARY, 0);           /* 位置没找错：再点一下就有 */
    /* 弹出一张卡盖在上面：底下按着的那颗不算 */
    card();
    stage_press(100, 500);
    M.nav.ov = PN_OV_CARD; M.nav.ov_seq++;
    push();
    stage_run(400);
    stage_release(); NOTHING();
    end();
}

/* 滑到一半换了页或弹出卡：这半截手势不许落到新的上面 */
PN_TEST(swap_mid_swipe)
{
    begin();
    home_card("a");
    card();
    for (int ov = 0; ov < 2; ov++) {
        go(PN_PG_HOME, PN_OV_NONE);
        stage_press(300, 300);
        stage_move(260, 300);
        if (ov) { M.nav.ov = PN_OV_CARD; M.nav.ov_seq++; }
        else M.nav.page_seq++;
        push();
        stage_run(50);
        stage_move(100, 300);
        stage_release(); NOTHING();
    }
    /* 正拖着面板时弹出卡：面板得拖完，不许停在半道上 */
    go(PN_PG_HOME, PN_OV_NONE);
    stage_press(240, 420);
    stage_move(240, 380);
    M.nav.ov = PN_OV_CARD; M.nav.ov_seq++;
    push();
    stage_run(50);
    stage_move(240, 300);
    stage_release(); ONLY(PN_IN_SHEET, PN_SHEET_MAX);
    /* 正拖着面板时这一页重建了：新的停在自己那一档，不跟着手走 */
    go(PN_PG_HOME, PN_OV_NONE);
    stage_press(240, 420);
    stage_move(240, 380);
    M.nav.page_seq++;
    push();
    stage_run(500);
    memcpy(s_was, stage_fb, sizeof s_was);
    stage_move(240, 200);
    stage_release();
    stage_run(500);
    NOTHING();
    CHECK(!memcmp(s_was, stage_fb, sizeof s_was));
    end();
}

/* 按下以后手指滑开再松手，不算点 */
PN_TEST(slide_off)
{
    begin();
    home_card("a");
    go(PN_PG_HOME, PN_OV_NONE);
    stage_press(100, 500);
    stage_move(130, 500);
    stage_release(); NOTHING();
    stage_press(100, 500);
    stage_move(106, 503);
    stage_release(); ONLY(PN_IN_PRIMARY, 0);               /* 抖几像素还算 */
    end();
}

/* 停稳以后不许再刷：常显和平时的主页都靠它省电 */
PN_TEST(quiet_when_still)
{
    begin();
    home_card("a");
    struct { pn_page_t p; pn_overlay_t o; } T[] = { { PN_PG_HOME, PN_OV_NONE }, { PN_PG_HOME, PN_OV_CARD }, { PN_PG_AOD, PN_OV_NONE } };
    card();
    for (int i = 0; i < 3; i++) {
        M.aod.style = 0;
        snprintf(M.aod.big, sizeof M.aod.big, "14:05");
        go(T[i].p, T[i].o);
        n_flush = 0;
        stage_run(5000);
        CHECK_INT(n_flush, 0);
        CHECK_INT(lv_anim_count_running(), 0);
    }
    M.sys.recording = true;                                /* 录音中的常显也不许动 */
    M.aod.style = 1;
    go(PN_PG_AOD, PN_OV_NONE);
    n_flush = 0;
    stage_run(5000);
    CHECK_INT(n_flush, 0);
    CHECK_INT(lv_anim_count_running(), 0);
    end();
}

PN_TEST(reduce_motion)
{
    begin();
    home_card("a");
    M.sys.recording = true;
    M.sys.reduce_motion = true;
    M.nav.trans = PN_TR_PUSH;
    M.nav.page = PN_PG_HOME;
    M.nav.page_seq = 5000;
    push();
    stage_run(16);
    CHECK_INT(lv_anim_count_running(), 0);
    lv_obj_t *r = pn_live_page()->root;
    CHECK_INT(lv_obj_get_style_opa(r, 0), 255);
    CHECK_INT(lv_obj_get_style_translate_x(r, 0), 0);
    M.nav.ov = PN_OV_CARD;
    M.nav.ov_seq = 5000;
    push();
    stage_run(16);
    CHECK_INT(lv_anim_count_running(), 0);
    /* 动画跑到一半时打开开关：正在走的那一下走完，一直转的立刻停，以后不再有新的 */
    M.sys.reduce_motion = false;
    M.nav.ov = PN_OV_NONE;
    M.nav.ov_seq++;
    M.nav.page_seq++;
    push();
    stage_run(60);
    CHECK(lv_anim_count_running() > 0);
    M.sys.reduce_motion = true;
    push();
    stage_run(500);
    CHECK_INT(lv_anim_count_running(), 0);
    r = pn_live_page()->root;
    CHECK_INT(lv_obj_get_style_opa(r, 0), 255);
    CHECK_INT(lv_obj_get_style_translate_x(r, 0), 0);
    end();
}

PN_MAIN()
