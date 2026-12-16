/* test_keys.c —— 按键 → 手势。页面和弹层的主人换成会记账的假人。 */
#include "ux_t.h"

/* ==================== 会记账的主人 ==================== */

static struct { pn_gesture_t g; uint32_t ms; } got[256]; static int n_got;
static struct { pn_gesture_t g; uint32_t ms; } ai[256]; static int n_ai;
static bool take; static int n_power_ask;                        /* take：主人要不要接 */

/* 把事件队列塞满，看按键这边会不会丢事。flood_both：两颗一起按满的时候，队列正好满着几次 */
static int flood_both;
static void flood(pn_core_t *c) { pn_ev_t e = { .type = PN_EV_NONE, .t_ms = 1 }; while (pn_core_post(c, &e) == PN_OK) { } }
static bool owner(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms) { if (n_got < 256) { got[n_got].g = g; got[n_got++].ms = ms; } if (g == PN_G_BOTH && flood_both && flood_both--) flood(c); return take; }
static bool power_in(pn_core_t *c, void *st, const pn_intent_t *in) { if (in->type == PN_IN_POWER_ASK) n_power_ask++; return in->type == PN_IN_POWER_ASK; }
const pn_module_t pn_mod_home = { .name = "home(假)", .pages = 1ULL << PN_PG_HOME | 1ULL << PN_PG_INBOX | 1ULL << PN_PG_REC, .ovs = 1u << PN_OV_CARD, .on_key = owner };
const pn_module_t pn_mod_call = { .name = "call(假)", .pages = 1ULL << PN_PG_CALL, .on_key = owner };
const pn_module_t pn_mod_bind = { .name = "bind(假)", .pages = 1ULL << PN_PG_PAIR, .ovs = 1u << PN_OV_REJECT, .on_key = owner };
const pn_module_t pn_mod_diag = { .name = "diag(假)", .pages = 1ULL << PN_PG_DIAG, .on_key = owner };
const pn_module_t pn_mod_power = { .name = "power(假)", .on_intent = power_in };
static bool buzz;                                                /* 办事的人自己振过了 */
void pn_ai_key(pn_core_t *c, pn_gesture_t g, uint32_t ms) { if (n_ai < 256) { ai[n_ai].g = g; ai[n_ai++].ms = ms; } if (buzz && g == PN_G_AI_UP) pn_fx(c, PN_HAP_EDGE); }

/* 录音模块：能让它办不成 */
static int rec_err;
static int rec_do(pn_core_t *c, bool on)
{
    if (buzz) pn_fx(c, PN_HAP_DONE);
    if (rec_err) return rec_err;
    fake_of(c)->sv.rec_on = on;
    pn_bus(c, PN_BUS_REC, on, "r1");
    return PN_OK;
}
int pn_rec_start(pn_core_t *c, const char *title, const char *ev, uint8_t via) { fake_sv_t *s = &fake_of(c)->sv; s->n_rec_start++; PN_COPY(s->last_rec_title, title); PN_COPY(s->last_rec_event, ev); return rec_do(c, true); }
int pn_rec_stop(pn_core_t *c, uint8_t why) { fake_sv_t *s = &fake_of(c)->sv; s->n_rec_stop++; s->rec_why = why; return rec_do(c, false); }
int pn_rec_mark(pn_core_t *c) { fake_of(c)->sv.n_marks++; if (buzz) pn_fx(c, PN_HAP_SOFT); return rec_err; }

static void forget(fake_t *f) { n_got = n_ai = n_power_ask = rec_err = 0; take = buzz = false; hap_clear(f); }
static fake_t *start(void) { fake_t *f = up(); f->sv.set.aod = false; forget(f); return f; }
static int count(pn_gesture_t g) { int n = 0; for (int i = 0; i < n_got; i++) n += got[i].g == g; return n; }
static const pn_hold_vm_t *ring(fake_t *f) { return &fake_m(f)->hold; }
/* 直接投一条带时刻的按键 */
static void key_at(fake_t *f, pn_key_t k, bool down, int64_t t) { f->key[k] = down; pn_ev_t e = { .type = PN_EV_KEY, .t_ms = t }; e.u.key.key = k; e.u.key.down = down; fake_ev(f, e); }

/* ==================== 左键短按 ==================== */

PN_TEST(left_short_goes_to_owner)
{
    fake_t *f = start();
    take = true;
    fake_press(f, PN_KEY_LEFT, 120);
    CHECK_INT(n_got, 1); CHECK_INT(got[0].g, PN_G_LEFT);
    CHECK_INT(f->hap[PN_HAP_TICK], 1);                  /* 主人办了但没振，替它点一下 */
    forget(f);
    fake_press(f, PN_KEY_LEFT, 120);
    CHECK_INT(n_got, 1);
    CHECK_INT(f->hap[PN_HAP_EDGE], 1);                  /* 没人要 */
    forget(f); take = true;
    ov(f, PN_OV_CARD);
    fake_press(f, PN_KEY_LEFT, 999);                    /* 差 1 ms 满一秒，还是短按 */
    CHECK_INT(n_got, 1); CHECK_INT(got[0].g, PN_G_LEFT);
    CHECK_INT(f->sv.n_rec_start, 0);
    fake_free(f);
}

PN_TEST(left_short_in_the_dark)
{
    fake_t *f = start();
    go(f, PN_PG_INBOX, NULL); dark(f);
    CHECK_INT(pn_screen(f->c), PN_SCR_OFF);
    fake_key(f, PN_KEY_LEFT, true);
    CHECK_INT(pn_screen(f->c), PN_SCR_OFF);             /* 按下还不亮，松手才算 */
    fake_run(f, 100);
    fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(pn_screen(f->c), PN_SCR_ON);
    CHECK_INT(n_got, 0);                                /* 到此为止，不办事 */
    CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(pn_sheet(f->c), PN_SHEET_MIN);
    CHECK_INT(f->hap[PN_HAP_TICK], 1); CHECK_INT(hap_n(f), 1);
    fake_free(f);
}

/* 按着的时候屏被人熄了（还没松手）：松手那一刻他看不见自己在答应什么 */
PN_TEST(goes_dark_under_finger)
{
    fake_t *f = start();
    take = true;
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 100); dark(f); CHECK(!pn_scr_lit(f->c));
    fake_key(f, PN_KEY_LEFT, false); CHECK_INT(n_got, 0); CHECK(pn_scr_lit(f->c)); CHECK_INT(f->hap[PN_HAP_TICK], 1);
    go(f, PN_PG_INBOX, NULL);
    fake_key(f, PN_KEY_RIGHT, true); fake_run(f, 100); dark(f);
    fake_key(f, PN_KEY_RIGHT, false); CHECK_INT(n_got, 0); CHECK(pn_scr_lit(f->c)); CHECK_INT(f->hap[PN_HAP_TICK], 1);
    fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(count(PN_G_LEFT), 1);
    fake_free(f);
}

/* 反过来：摸黑按下，手还没松，来了张卡把屏点亮了。他按的时候什么都没看见：松手不办事，也不把眼前这页换掉 */
PN_TEST(lights_up_under_finger)
{
    static const pn_key_t KEY[] = { PN_KEY_LEFT, PN_KEY_RIGHT };
    fake_t *f = start();
    for (int i = 0; i < (int)PN_ARRAY_LEN(KEY); i++) {
        go(f, PN_PG_INBOX, NULL); dark(f); take = true;
        fake_key(f, KEY[i], true); fake_run(f, 100); pn_wake(f->c, "card"); fake_settle(f); CHECK(pn_scr_lit(f->c));
        fake_key(f, KEY[i], false);
        CHECK_INT(n_got, 0); CHECK_INT(f->hap[PN_HAP_TICK], 1); CHECK_INT(hap_n(f), 1); CHECK(pn_scr_lit(f->c)); CHECK_INT(pn_page(f->c), PN_PG_INBOX);
    }
    fake_free(f);
}

PN_TEST(left_short_while_recording)
{
    fake_t *f = start();
    rec(f, true); forget(f); take = true;
    fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(f->sv.n_marks, 1); CHECK_INT(n_got, 0);   /* 任何页都是标记 */
    CHECK_INT(f->hap[PN_HAP_TICK], 1);
    ov(f, PN_OV_CARD);
    fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(f->sv.n_marks, 2); CHECK_INT(n_got, 0);   /* 任何弹层也是 */
    dark(f);
    CHECK_INT(pn_screen(f->c), PN_SCR_AOD);
    fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(f->sv.n_marks, 3);
    CHECK_INT(pn_screen(f->c), PN_SCR_AOD);             /* 不亮屏 */
    CHECK_INT(f->hap[PN_HAP_TICK], 1);
    fake_free(f);
}

/* 这几样要的是回答，录音中也得按得动，不然关机确认、配对码都按不掉 */
PN_TEST(left_short_answers_first_while_recording)
{
    fake_t *f = start();
    rec(f, true); forget(f); take = true;
    ov(f, PN_OV_REJECT);
    fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(n_got, 1); CHECK_INT(f->sv.n_marks, 0);
    pn_ov_close(f->c); fake_settle(f);
    go(f, PN_PG_CALL, NULL); forget(f); take = true;
    fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(n_got, 1); CHECK_INT(f->sv.n_marks, 0);
    go(f, PN_PG_PAIR, NULL); forget(f); take = true;
    fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(n_got, 1); CHECK_INT(f->sv.n_marks, 0);
    dark(f); forget(f); take = true;
    fake_press(f, PN_KEY_LEFT, 100);                    /* 看不见的时候按，只能是标记 */
    CHECK_INT(n_got, 0); CHECK_INT(f->sv.n_marks, 1);
    fake_free(f);
}

/* 录音模块说办不成：手上要有「不行」的感觉；它自己振过了，就不再添一下 */
PN_TEST(rec_says_no)
{
    fake_t *f = start();
    rec_err = PN_E_IO;
    fake_press(f, PN_KEY_LEFT, 1500);
    CHECK_INT(f->sv.n_rec_start, 1); CHECK_INT(f->hap[PN_HAP_EDGE], 1); CHECK_INT(f->hap[PN_HAP_START], 0);
    rec(f, true); forget(f); rec_err = PN_E_IO;
    fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(f->sv.n_marks, 1); CHECK_INT(f->hap[PN_HAP_EDGE], 1); CHECK_INT(hap_n(f), 1);
    fake_press(f, PN_KEY_LEFT, 1500); CHECK_INT(f->sv.n_rec_stop, 1); CHECK_INT(f->hap[PN_HAP_EDGE], 2); CHECK_INT(f->hap[PN_HAP_END], 0);
    forget(f); buzz = true;
    fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(f->hap[PN_HAP_SOFT], 1); CHECK_INT(hap_n(f), 1);
    fake_press(f, PN_KEY_LEFT, 1500); CHECK_INT(f->hap[PN_HAP_DONE], 1); CHECK_INT(f->hap[PN_HAP_END], 0); CHECK_INT(hap_n(f), 3);
    fake_free(f);
}

/* ==================== 左键按住 ==================== */

PN_TEST(hold_left_starts_and_stops)
{
    fake_t *f = start();
    f->sv.n_ev = 1; PN_COPY(f->sv.ev[0].id, "ev-9"); PN_COPY(f->sv.ev[0].title, "产品评审");
    f->sv.ev[0].start = f->epoch - 600000; f->sv.ev[0].end = f->epoch + 600000;
    fake_key(f, PN_KEY_LEFT, true);
    fake_run(f, 200);
    CHECK_INT(ring(f)->kind, PN_HOLD_NONE);             /* 250 ms 以内不画 */
    uint32_t rev = fake_m(f)->rev;
    fake_run(f, 50); CHECK_INT(ring(f)->kind, PN_HOLD_REC); CHECK_INT(ring(f)->permille, 250); CHECK_INT(fake_m(f)->rev, rev + 1);
    fake_run(f, 50); CHECK_INT(ring(f)->permille, 300); CHECK_INT(fake_m(f)->rev, rev + 2);        /* 每 50 ms 走一格，界面都要知道 */
    fake_run(f, 200);
    CHECK_INT(ring(f)->kind, PN_HOLD_REC); CHECK_INT(ring(f)->permille, 500);
    CHECK_STR(ring(f)->text, "继续按住 · 开始录音"); CHECK_STR(ring(f)->sub, "");
    CHECK_INT(hap_n(f), 0);
    fake_run(f, 500);
    CHECK_INT(f->hap[PN_HAP_TICK], 1);
    CHECK_INT(ring(f)->permille, 1000); CHECK_STR(ring(f)->text, "松开 · 开始录音"); CHECK_STR(ring(f)->sub, "继续按住 → 取消区");
    fake_run(f, 500);
    fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(ring(f)->kind, PN_HOLD_NONE);
    CHECK_INT(count(PN_G_HOLD_LEFT), 1); CHECK_INT(got[0].ms, 1500);       /* 先问过页面的主人 */
    CHECK_INT(f->sv.n_rec_start, 1); CHECK_STR(f->sv.last_rec_title, "产品评审"); CHECK_STR(f->sv.last_rec_event, "ev-9");
    CHECK_INT(f->hap[PN_HAP_START], 1);

    forget(f);
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 600);
    CHECK_INT(ring(f)->kind, PN_HOLD_STOP); CHECK_STR(ring(f)->text, "继续按住 · 结束录音");
    fake_run(f, 600);
    CHECK_STR(ring(f)->text, "松开 · 结束录音");
    fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(f->sv.n_rec_stop, 1); CHECK_INT(f->sv.rec_why, PNE_REC_END_USER);
    CHECK_INT(f->hap[PN_HAP_END], 1); CHECK_INT(f->sv.n_marks, 0);
    fake_free(f);
}

PN_TEST(hold_left_owner_first)
{
    fake_t *f = start();
    take = true;
    fake_press(f, PN_KEY_LEFT, 1200);
    CHECK_INT(count(PN_G_HOLD_LEFT), 1); CHECK_INT(f->sv.n_rec_start, 0);
    fake_free(f);
}

/* 没对过时、不在会上：照样录，标题留空 */
PN_TEST(hold_left_without_time)
{
    fake_t *f = start();
    f->sv.n_ev = 1; PN_COPY(f->sv.ev[0].title, "产品评审"); f->sv.ev[0].start = 0; f->sv.ev[0].end = INT64_MAX;
    f->epoch_ok = false;
    fake_press(f, PN_KEY_LEFT, 1200);
    CHECK_INT(f->sv.n_rec_start, 1); CHECK_STR(f->sv.last_rec_title, ""); CHECK_STR(f->sv.last_rec_event, "");
    fake_free(f);
}

PN_TEST(hold_left_cancel)
{
    fake_t *f = start();
    fake_key(f, PN_KEY_LEFT, true);
    fake_run(f, 3000);
    CHECK_INT(f->hap[PN_HAP_STEP], 1);
    CHECK_INT(ring(f)->kind, PN_HOLD_CANCEL); CHECK_STR(ring(f)->text, "松开 = 取消"); CHECK_STR(ring(f)->sub, "关机：两个键一起按 2 秒");
    fake_run(f, 1000);
    CHECK_INT(ring(f)->permille, 500);
    CHECK_INT(f->sv.n_rec_flush, 0);
    fake_run(f, 1000);
    CHECK_INT(f->hap[PN_HAP_LONG], 1); CHECK_INT(f->sv.n_rec_flush, 1);
    CHECK_INT(ring(f)->permille, 1000);
    fake_run(f, 2000);
    CHECK_INT(f->sv.n_rec_flush, 1);                    /* 只落一次盘 */
    fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(f->sv.n_rec_start, 0); CHECK_INT(n_got, 0);
    CHECK_INT(ring(f)->kind, PN_HOLD_NONE);
    CHECK_INT(f->hap[PN_HAP_TICK], 1);
    fake_press(f, PN_KEY_LEFT, 3000); CHECK_INT(f->sv.n_rec_start, 0);                 /* 圆环写着「松开 = 取消」的那一刻起就是取消 */
    fake_press(f, PN_KEY_LEFT, 2999); CHECK_INT(f->sv.n_rec_start, 1);
    fake_press(f, PN_KEY_LEFT, 999); CHECK_INT(f->sv.n_rec_stop, 0); CHECK_INT(f->sv.n_marks, 1);       /* 转满那一刻起才算按住 */
    fake_press(f, PN_KEY_LEFT, 1000); CHECK_INT(f->sv.n_rec_stop, 1); CHECK_INT(f->sv.n_marks, 1);
    fake_free(f);
}

/* 屏熄着也能摸黑录：不画圆环、不亮屏，只有振动 */
PN_TEST(hold_left_in_the_dark)
{
    fake_t *f = start();
    dark(f);
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 1200);
    CHECK_INT(ring(f)->kind, PN_HOLD_NONE); CHECK_INT(f->hap[PN_HAP_TICK], 1);
    fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(f->sv.n_rec_start, 1); CHECK_INT(n_got, 0);
    CHECK_INT(pn_screen(f->c), PN_SCR_AOD);             /* 录上了就换成录音的常显 */
    CHECK_INT(fake_m(f)->aod.style, 1);
    fake_press(f, PN_KEY_LEFT, 1200);
    CHECK_INT(f->sv.n_rec_stop, 1);
    CHECK_INT(pn_screen(f->c), PN_SCR_OFF);
    fake_free(f);
}

static void blocked(fake_t *f, const char *why)
{
    forget(f); take = true;
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 600);
    CHECK_INT(ring(f)->kind, PN_HOLD_BLOCKED); CHECK_STR(ring(f)->text, why);
    fake_run(f, 800);
    CHECK_INT(f->hap[PN_HAP_EDGE], 1); CHECK_INT(f->hap[PN_HAP_TICK], 0);
    fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(f->sv.n_rec_start, 0); CHECK_INT(n_got, 0);
    CHECK_INT(ring(f)->kind, PN_HOLD_NONE);
}

PN_TEST(hold_left_blocked)
{
    fake_t *f = start();
    f->sv.fs.st = PNE_FS_STATE_OK + 1;                   /* 录音盘不在、坏了、交给电脑了 */
    blocked(f, "存不下了");
    f->sv.fs.st = PNE_FS_STATE_OK;
    f->sv.batt = 4;
    blocked(f, "电量太低，录不了音");
    f->sv.batt = 0;
    blocked(f, "电量太低，录不了音");
    f->sv.ext_power = true;                             /* 接着电源就能录 */
    forget(f);
    fake_press(f, PN_KEY_LEFT, 1200); CHECK_INT(f->sv.n_rec_start, 1);
    rec(f, false);
    f->sv.n_rec_start = 0; f->sv.batt = -1; f->sv.ext_power = false;        /* 没测到电量不拦人 */
    fake_press(f, PN_KEY_LEFT, 1200); CHECK_INT(f->sv.n_rec_start, 1);
    rec(f, false); f->sv.n_rec_start = 0; f->sv.batt = 5;                   /* 正好 5% 还让录 */
    fake_press(f, PN_KEY_LEFT, 1200); CHECK_INT(f->sv.n_rec_start, 1);
    rec(f, false); f->sv.n_rec_start = 0; f->sv.batt = 80;
    call(f, true);
    blocked(f, "通话中不开录音");
    hap_clear(f);
    fake_press(f, PN_KEY_LEFT, 5500);                   /* 录不了也一样会被硬件断电：5 秒那一下照振、照落盘 */
    CHECK_INT(f->hap[PN_HAP_EDGE], 1); CHECK_INT(f->hap[PN_HAP_STEP], 0); CHECK_INT(f->hap[PN_HAP_LONG], 1); CHECK_INT(f->sv.n_rec_flush, 1);
    fake_free(f);
}

/* 摸黑按着想录却录不了：满一秒亮起来，圆环上写着原因 */
PN_TEST(hold_left_blocked_in_the_dark)
{
    fake_t *f = start();
    f->sv.fs.free_min = 2;
    dark(f);
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 900);
    CHECK_INT(pn_screen(f->c), PN_SCR_OFF);
    fake_run(f, 300);
    CHECK_INT(pn_screen(f->c), PN_SCR_ON);
    CHECK_INT(ring(f)->kind, PN_HOLD_BLOCKED); CHECK_STR(ring(f)->text, "存不下了");
    fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(f->sv.n_rec_start, 0); CHECK_INT(ring(f)->kind, PN_HOLD_NONE);
    fake_free(f);
}

static void nothing(fake_t *f)
{
    forget(f); f->sv.n_rec_flush = 0;
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 1500);
    CHECK_INT(ring(f)->kind, PN_HOLD_NONE); CHECK_INT(hap_n(f), 0);
    fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(count(PN_G_HOLD_LEFT), 0); CHECK_INT(f->sv.n_rec_start, 0);
    fake_press(f, PN_KEY_LEFT, 6000);
    CHECK_INT(f->sv.n_rec_flush, 1);                    /* 不许录，硬件照样会断电：该落的盘还得落 */
    CHECK_INT(f->sv.n_rec_start, 0);
}

PN_TEST(hold_left_not_allowed)
{
    fake_t *f = start();
    f->sv.ota_on = true; nothing(f); f->sv.ota_on = false;
    f->sv.diag_on = true; nothing(f); f->sv.diag_on = false;
    go(f, PN_PG_PAIR, NULL); nothing(f);
    fake_free(f);

    f = fake_new(NULL); f->sv.bound = false;             /* 没绑定 */
    fake_boot(f, PN_BOOT_POWER_ON); ready(f);
    CHECK_INT(pn_page(f->c), PN_PG_PAIR);
    nothing(f);
    dark(f); forget(f);
    fake_press(f, PN_KEY_LEFT, 1500);                   /* 按得久也能点亮，不能像坏了一样 */
    CHECK(pn_scr_lit(f->c)); CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK_INT(f->sv.n_rec_start, 0);
    fake_free(f);
}

/* 正按着，录音自己停了（盘满、手机叫停）：松手不能又开一场，也不能按到换上来的那一页 */
PN_TEST(rec_changes_under_finger)
{
    fake_t *f = start();
    rec(f, true); forget(f); take = true;
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 1200);
    CHECK_INT(ring(f)->kind, PN_HOLD_STOP);
    rec(f, false); fake_run(f, 100);
    CHECK_INT(ring(f)->kind, PN_HOLD_NONE);
    fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(f->sv.n_rec_start, 0); CHECK_INT(f->sv.n_rec_stop, 0);
    rec(f, true); forget(f); take = true;
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 20);
    rec(f, false);
    fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(n_got, 0); CHECK_INT(f->sv.n_marks, 0);
    fake_free(f);
}

/* ==================== 时长按事件里的时刻算 ==================== */

PN_TEST(uses_event_time)
{
    fake_t *f = start();
    take = true;
    int64_t t = f->now;
    key_at(f, PN_KEY_LEFT, true, t);
    f->now += 1500; f->epoch += 1500;                   /* 核心忙了一秒半才轮到松开那条 */
    key_at(f, PN_KEY_LEFT, false, t + 300);
    CHECK_INT(count(PN_G_LEFT), 1); CHECK_INT(f->sv.n_rec_start, 0); CHECK_INT(hap_n(f), 1);
    forget(f);
    t = f->now;
    key_at(f, PN_KEY_LEFT, true, t);
    f->now += 5; f->epoch += 5;
    key_at(f, PN_KEY_LEFT, false, t - 100);             /* 比按下还早、比现在还晚的时刻都不能算出怪数 */
    CHECK_INT(count(PN_G_LEFT), 1);
    key_at(f, PN_KEY_LEFT, true, f->now);
    f->now += 5; f->epoch += 5;
    key_at(f, PN_KEY_LEFT, false, f->now + 100000);
    CHECK_INT(count(PN_G_LEFT), 2); CHECK_INT(f->sv.n_rec_start, 0);
    fake_free(f);
}

/* ==================== 右键 ==================== */

PN_TEST(right_short)
{
    fake_t *f = start();
    take = true;
    fake_press(f, PN_KEY_RIGHT, 100);
    CHECK_INT(n_got, 1); CHECK_INT(got[0].g, PN_G_RIGHT); CHECK_INT(f->hap[PN_HAP_TICK], 1);
    forget(f);
    fake_press(f, PN_KEY_RIGHT, 100);
    CHECK_INT(f->hap[PN_HAP_EDGE], 1);                  /* 主页到底了 */
    go(f, PN_PG_INBOX, NULL); ov(f, PN_OV_CARD); forget(f);
    fake_press(f, PN_KEY_RIGHT, 100);
    CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(pn_page(f->c), PN_PG_INBOX);     /* 先关弹层 */
    fake_press(f, PN_KEY_RIGHT, 1499);
    CHECK_INT(pn_page(f->c), PN_PG_HOME);               /* 再退一页 */
    CHECK_INT(f->hap[PN_HAP_TICK], 2);
    go(f, PN_PG_INBOX, NULL); forget(f);
    fake_press(f, PN_KEY_RIGHT, 1500);                  /* 按久了不算 */
    CHECK_INT(pn_page(f->c), PN_PG_INBOX); CHECK_INT(n_got, 0); CHECK_INT(hap_n(f), 0);
    dark(f); forget(f);
    fake_press(f, PN_KEY_RIGHT, 100);
    CHECK(pn_scr_lit(f->c)); CHECK_INT(n_got, 0); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    fake_free(f);
}

/* ==================== AI 键 ==================== */

PN_TEST(ai_to_helper)
{
    fake_t *f = start();
    fake_key(f, PN_KEY_AI, true);
    CHECK_INT(n_ai, 1); CHECK_INT(ai[0].g, PN_G_AI_DOWN);       /* 按下立刻开麦 */
    fake_run(f, 450); CHECK_INT(n_ai, 1);
    fake_run(f, 100); CHECK_INT(n_ai, 2); CHECK_INT(ai[1].g, PN_G_AI_ARM);
    fake_run(f, 2000); CHECK_INT(n_ai, 2);
    fake_key(f, PN_KEY_AI, false);
    CHECK_INT(n_ai, 3); CHECK_INT(ai[2].g, PN_G_AI_UP); CHECK_INT(ai[2].ms, 2550);
    CHECK_INT(hap_n(f), 0);                             /* 出声、出画面是助理的事 */
    forget(f);
    fake_press(f, PN_KEY_AI, 300);                      /* 碰了一下 */
    CHECK_INT(n_ai, 2); CHECK_INT(ai[1].g, PN_G_AI_UP); CHECK_INT(ai[1].ms, 300);
    CHECK_INT(f->hap[PN_HAP_TICK], 1);
    forget(f); buzz = true;
    fake_press(f, PN_KEY_AI, 300); CHECK_INT(f->hap[PN_HAP_EDGE], 1); CHECK_INT(hap_n(f), 1);
    forget(f);
    int64_t t = f->now;                                 /* 核心忙了 0.7 秒，按下和松开一起轮到：「在说话」不能漏掉 */
    f->now += 700; f->epoch += 700;
    pn_ev_t e = { .type = PN_EV_KEY, .t_ms = t }; e.u.key.key = PN_KEY_AI; e.u.key.down = true; pn_core_post(f->c, &e);
    e.t_ms = t + 650; e.u.key.down = false; fake_ev(f, e);
    CHECK_INT(n_ai, 3); CHECK_INT(ai[1].g, PN_G_AI_ARM); CHECK_INT(ai[2].g, PN_G_AI_UP); CHECK_INT(ai[2].ms, 650);
    fake_free(f);
}

PN_TEST(ai_in_the_dark)
{
    fake_t *f = start();
    go(f, PN_PG_INBOX, NULL); dark(f); forget(f);
    fake_press(f, PN_KEY_AI, 200);
    CHECK(pn_scr_lit(f->c)); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(f->hap[PN_HAP_TICK], 1);
    go(f, PN_PG_INBOX, NULL); dark(f); forget(f);
    fake_key(f, PN_KEY_AI, true); fake_run(f, 600);
    CHECK_INT(ai[1].g, PN_G_AI_ARM);
    pn_wake(f->c, "ai"); pn_ov_open(f->c, PN_OV_AI); fake_settle(f);       /* 助理出「在听」 */
    CHECK(fake_m(f)->nav.dark_under);
    CHECK_INT(pn_page(f->c), PN_PG_INBOX);              /* 从熄屏里叫助理，不回主页 */
    fake_run(f, 1000);
    fake_key(f, PN_KEY_AI, false);
    CHECK_INT(ai[n_ai - 1].g, PN_G_AI_UP); CHECK(fake_m(f)->nav.dark_under);
    pn_ov_close(f->c); fake_settle(f);
    CHECK_INT(pn_screen(f->c), PN_SCR_OFF);             /* 看完接着熄 */
    fake_press(f, PN_KEY_AI, 200); CHECK(pn_scr_lit(f->c));
    ov(f, PN_OV_AI); CHECK(!fake_m(f)->nav.dark_under); /* 键早就松了，这时来的弹层和那次按键无关 */
    pn_ov_close(f->c); fake_settle(f); CHECK(pn_scr_lit(f->c));
    fake_free(f);
}

PN_TEST(ai_sixty_seconds)
{
    fake_t *f = start();
    fake_key(f, PN_KEY_AI, true);
    fake_run(f, 59900); CHECK_INT(n_ai, 2);
    fake_run(f, 200);
    CHECK_INT(n_ai, 3); CHECK_INT(ai[2].g, PN_G_AI_UP); CHECK_INT(ai[2].ms, 60000);
    fake_key(f, PN_KEY_AI, false);
    CHECK_INT(n_ai, 3);                                 /* 真的松手时不再说第二遍 */
    fake_free(f);
}

PN_TEST(ai_owner_first)
{
    fake_t *f = start();
    go(f, PN_PG_CALL, NULL); forget(f); take = true;
    fake_press(f, PN_KEY_AI, 800);
    CHECK_INT(n_ai, 0); CHECK_INT(n_got, 3);
    CHECK_INT(got[0].g, PN_G_AI_DOWN); CHECK_INT(got[1].g, PN_G_AI_ARM); CHECK_INT(got[2].g, PN_G_AI_UP); CHECK_INT(got[2].ms, 800);
    CHECK_INT(hap_n(f), 0);
    dark(f); forget(f); take = true;
    fake_key(f, PN_KEY_AI, true);                       /* 通话中熄了屏：先亮出通话页再给它 */
    CHECK(pn_scr_lit(f->c)); CHECK_INT(pn_page(f->c), PN_PG_CALL); CHECK_INT(n_got, 1);
    fake_key(f, PN_KEY_AI, false);
    CHECK_INT(n_got, 2);
    fake_free(f);
}

static void ai_dead(fake_t *f)
{
    forget(f);
    fake_press(f, PN_KEY_AI, 800);
    CHECK_INT(n_ai, 0); CHECK_INT(hap_n(f), 0);
    dark(f);
    fake_press(f, PN_KEY_AI, 100);
    CHECK_INT(n_ai, 0); CHECK(pn_scr_lit(f->c));        /* 叫不了助理，点亮还是行的 */
    dark(f);
    fake_press(f, PN_KEY_AI, 2000);
    CHECK_INT(n_ai, 0); CHECK(pn_scr_lit(f->c));        /* 按得久也一样 */
}

PN_TEST(ai_not_allowed)
{
    fake_t *f = start();
    f->sv.ota_on = true; ai_dead(f); f->sv.ota_on = false;
    go(f, PN_PG_PAIR, NULL); ai_dead(f);
    f->sv.diag_on = true; go(f, PN_PG_DIAG, NULL);
    forget(f); take = true;
    fake_press(f, PN_KEY_AI, 800);
    CHECK_INT(n_got, 3); CHECK_INT(n_ai, 0);            /* 自检只问自检页 */
    forget(f);
    fake_press(f, PN_KEY_AI, 800);
    CHECK_INT(n_ai, 0);
    f->sv.diag_on = false;                              /* 停在自检页、还没开始测，也不把助理叫出来盖住它 */
    fake_press(f, PN_KEY_AI, 800);
    CHECK_INT(n_ai, 0); CHECK_INT(count(PN_G_AI_DOWN), 2);
    fake_free(f);
    f = fake_new(NULL); f->sv.bound = false; fake_boot(f, PN_BOOT_POWER_ON); ready(f);
    ai_dead(f);
    fake_free(f);
}

/* ==================== 两颗正面键 ==================== */

PN_TEST(both_keys)
{
    fake_t *f = start();
    take = false;
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 700);
    CHECK_INT(ring(f)->kind, PN_HOLD_REC);
    fake_key(f, PN_KEY_RIGHT, true);
    CHECK_INT(ring(f)->kind, PN_HOLD_NONE);             /* 左键自己的圆环马上收掉 */
    fake_run(f, 200); CHECK_INT(ring(f)->kind, PN_HOLD_NONE);       /* 两颗一起碰了一下，还不画 */
    fake_run(f, 800);
    CHECK_INT(ring(f)->kind, PN_HOLD_RESET); CHECK_INT(ring(f)->permille, 500); CHECK_STR(ring(f)->text, "继续按住 · 关机确认");
    CHECK_INT(n_power_ask, 0);
    fake_run(f, 950); CHECK_INT(n_power_ask, 0);        /* 从后按下的那颗算起 */
    fake_run(f, 50); CHECK_INT(n_power_ask, 1);
    CHECK_INT(count(PN_G_BOTH), 1); CHECK_INT(f->hap[PN_HAP_SOFT], 1); CHECK_INT(hap_n(f), 1);
    CHECK_INT(ring(f)->kind, PN_HOLD_NONE);
    fake_run(f, 3000);
    CHECK_INT(n_power_ask, 1);                          /* 一直按着也只问一次 */
    CHECK_INT(f->sv.n_rec_flush, 1);                    /* 左键实打实按了 5 秒 */
    fake_key(f, PN_KEY_LEFT, false); fake_key(f, PN_KEY_RIGHT, false);
    CHECK_INT(count(PN_G_LEFT) + count(PN_G_RIGHT) + count(PN_G_HOLD_LEFT), 0); CHECK_INT(f->sv.n_rec_start, 0);
    fake_free(f);
}

PN_TEST(both_released_early)
{
    fake_t *f = start();
    fake_key(f, PN_KEY_RIGHT, true); fake_run(f, 100);
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 1900);
    fake_key(f, PN_KEY_RIGHT, false);
    CHECK_INT(ring(f)->kind, PN_HOLD_NONE);
    fake_run(f, 1000);
    fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(n_power_ask, 0); CHECK_INT(n_got, 0); CHECK_INT(f->sv.n_rec_start, 0);       /* 剩下那颗松手也不算数 */
    fake_press(f, PN_KEY_RIGHT, 100);
    CHECK_INT(count(PN_G_RIGHT), 1);                    /* 下一次按照常 */
    fake_free(f);
}

PN_TEST(both_cancels_ai_and_wakes)
{
    fake_t *f = start();
    fake_key(f, PN_KEY_AI, true); fake_run(f, 1000);
    fake_key(f, PN_KEY_LEFT, true); fake_key(f, PN_KEY_RIGHT, true);
    CHECK_INT(ai[n_ai - 1].g, PN_G_AI_CANCEL);
    int n = n_ai;
    fake_key(f, PN_KEY_LEFT, false); fake_key(f, PN_KEY_RIGHT, false); fake_key(f, PN_KEY_AI, false);
    CHECK_INT(n_ai, n);                                 /* 作废以后不再有松开 */
    dark(f); forget(f);
    fake_key(f, PN_KEY_AI, true); fake_run(f, 100); fake_key(f, PN_KEY_LEFT, true); fake_key(f, PN_KEY_RIGHT, true); fake_run(f, 100);
    fake_key(f, PN_KEY_AI, false); CHECK(!pn_scr_lit(f->c)); CHECK_INT(hap_n(f), 0);               /* 三颗一把抓，多半是在兜里：不亮 */
    fake_key(f, PN_KEY_LEFT, false); fake_key(f, PN_KEY_RIGHT, false); CHECK(!pn_scr_lit(f->c));
    forget(f);
    fake_key(f, PN_KEY_LEFT, true); fake_key(f, PN_KEY_RIGHT, true); fake_run(f, 1500);
    CHECK(!pn_scr_lit(f->c)); CHECK_INT(ring(f)->kind, PN_HOLD_NONE);
    fake_run(f, 600);
    CHECK(pn_scr_lit(f->c)); CHECK_INT(n_power_ask, 1);
    fake_free(f);
}

PN_TEST(both_owner_first)
{
    fake_t *f = start();
    take = true;
    fake_key(f, PN_KEY_LEFT, true); fake_key(f, PN_KEY_RIGHT, true); fake_run(f, 2100);
    CHECK_INT(count(PN_G_BOTH), 1); CHECK_INT(n_power_ask, 0);      /* 自检页要用这个手势 */
    fake_free(f);
}

/* 事件队列正好满着：关机确认要等一下再来，不能就这么没了；产线命令说忙，不能留下一颗松不开的键 */
PN_TEST(queue_is_full)
{
    fake_t *f = start();
    flood_both = 2;
    fake_key(f, PN_KEY_LEFT, true); fake_key(f, PN_KEY_RIGHT, true); fake_run(f, 2300);
    CHECK_INT(n_power_ask, 1); CHECK_INT(count(PN_G_BOTH), 3); CHECK_INT(f->hap[PN_HAP_SOFT], 1);
    fake_key(f, PN_KEY_LEFT, false); fake_key(f, PN_KEY_RIGHT, false);

    forget(f); take = true;
    flood(f->c);
    RPC_ERR(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"left\",\"ms\":100}", "busy");
    fake_run(f, 200); CHECK(!pn_keys_busy(f->c)); CHECK_INT(n_got, 0);
    RPC_OK(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"left\",\"ms\":100}"); fake_run(f, 200); CHECK_INT(count(PN_G_LEFT), 1);
    fake_free(f);
}

/* ==================== 丢事件、按着键重启 ==================== */

PN_TEST(lost_release)
{
    fake_t *f = start();
    take = true;
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 200);
    f->key[PN_KEY_LEFT] = false;                        /* 手松了，事件没来 */
    fake_run(f, 100); CHECK(pn_keys_busy(f->c));        /* 一两眼还不信 */
    fake_run(f, 200); CHECK(!pn_keys_busy(f->c));
    CHECK_INT(n_got, 0); CHECK_INT(ring(f)->kind, PN_HOLD_NONE);
    fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(count(PN_G_LEFT), 1);

    forget(f);
    fake_key(f, PN_KEY_AI, true); fake_run(f, 2000);
    f->key[PN_KEY_AI] = false; fake_run(f, 300);
    CHECK_INT(ai[n_ai - 1].g, PN_G_AI_UP);              /* 话已经说了，照样发出去 */

    forget(f); take = true;
    fake_key(f, PN_KEY_RIGHT, true); f->key[PN_KEY_RIGHT] = false;
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 2500);  /* 右键其实早松了：不能凑成「两颗一起」 */
    CHECK_INT(n_power_ask, 0); CHECK_INT(ring(f)->kind, PN_HOLD_REC);
    fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(count(PN_G_HOLD_LEFT), 1);
    fake_free(f);
}

PN_TEST(two_downs_no_up)
{
    fake_t *f = start();
    take = true;
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 1500);
    CHECK_INT(ring(f)->kind, PN_HOLD_REC);
    fake_key(f, PN_KEY_LEFT, true);                     /* 中间那次松开丢了 */
    CHECK_INT(ring(f)->kind, PN_HOLD_NONE); CHECK_INT(n_got, 0); CHECK_INT(f->sv.n_rec_start, 0);
    fake_run(f, 100); fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(n_got, 1); CHECK_INT(got[0].g, PN_G_LEFT);        /* 按第二次的时长算 */
    fake_key(f, PN_KEY_AI, true); fake_run(f, 900); fake_key(f, PN_KEY_AI, true);
    CHECK_INT(count(PN_G_AI_UP), 1); CHECK_INT(count(PN_G_AI_DOWN), 2);
    fake_key(f, PN_KEY_AI, false);
    fake_free(f);
}

PN_TEST(held_through_boot)
{
    fake_t *f = fake_new(NULL);
    f->key[PN_KEY_LEFT] = true;                         /* 按着左键开机：平台不报按下，只报松开 */
    fake_boot(f, PN_BOOT_POWER_ON); ready(f); forget(f); take = true;
    fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(n_got, 0); CHECK_INT(hap_n(f), 0); CHECK(!pn_keys_busy(f->c));
    fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(n_got, 1);
    fake_free(f);

    f = fake_new(NULL);                                 /* 开机动画里按下的，一直按到动画放完也不算 */
    fake_boot(f, PN_BOOT_POWER_ON); fake_run(f, 2000);
    forget(f); take = true;
    fake_key(f, PN_KEY_LEFT, true); fake_key(f, PN_KEY_AI, true); fake_run(f, 2000);
    CHECK_INT(ring(f)->kind, PN_HOLD_NONE);
    fake_key(f, PN_KEY_LEFT, false); fake_key(f, PN_KEY_AI, false);
    CHECK_INT(n_got, 0); CHECK_INT(n_ai, 0); CHECK_INT(f->sv.n_rec_start, 0);
    fake_free(f);

    f = start(); take = true;                           /* 按着键时整机重启 */
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 500);
    fake_reboot(f);
    f->key[PN_KEY_LEFT] = true; fake_run(f, 3000); forget(f); take = true;
    fake_key(f, PN_KEY_LEFT, false);
    CHECK_INT(n_got, 0); CHECK_INT(f->sv.n_rec_start, 0);
    fake_free(f);
}

PN_TEST(stuck_key)
{
    fake_t *f = start();
    fake_key(f, PN_KEY_RIGHT, true);                    /* 在包里被压住了 */
    fake_run(f, 59000); CHECK(pn_scr_lit(f->c));
    fake_run(f, 40000);
    CHECK(!pn_keys_busy(f->c)); CHECK(!pn_scr_lit(f->c)); CHECK(can_sleep(f));
    forget(f); take = true;
    fake_press(f, PN_KEY_LEFT, 1200);                   /* 卡住的那颗不能把左键变成「两颗一起」 */
    CHECK_INT(f->sv.n_rec_start, 1); CHECK_INT(n_power_ask, 0);
    fake_key(f, PN_KEY_RIGHT, false);
    CHECK_INT(count(PN_G_RIGHT), 0);
    fake_free(f);
}

PN_TEST(bad_key_number)
{
    fake_t *f = start();
    pn_ev_t e = { .type = PN_EV_KEY }; e.u.key.key = (pn_key_t)PN_KEY_COUNT; e.u.key.down = true;
    fake_ev(f, e);
    e.u.key.key = (pn_key_t)200; fake_ev(f, e);
    CHECK(!pn_keys_busy(f->c)); CHECK_INT(n_got, 0); CHECK(pn_next_due(f->c) - f->now > 1000);        /* 没当成真键去盯着 */
    fake_free(f);
}

/* ==================== 产线命令 ==================== */

PN_TEST(fac_key)
{
    fake_t *f = start();
    take = true;
    RPC_OK(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"left\",\"ms\":120}");
    CHECK(pn_keys_busy(f->c));
    RPC_ERR(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"left\",\"ms\":120}", "busy");
    fake_key(f, PN_KEY_RIGHT, true); RPC_ERR(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"right\",\"ms\":120}", "busy"); fake_key(f, PN_KEY_RIGHT, false);      /* 真手指正按着那一颗 */
    fake_run(f, 200); CHECK_INT(n_got, 0);              /* 那一下成了两颗一起按，都作废 */
    RPC_OK(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"left\",\"ms\":120}"); fake_run(f, 200);
    CHECK_INT(n_got, 1); CHECK_INT(got[0].g, PN_G_LEFT);
    RPC_OK(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"right\",\"ms\":0}");
    CHECK_INT(n_got, 2); CHECK_INT(got[1].g, PN_G_RIGHT); CHECK(!pn_keys_busy(f->c));
    RPC_OK(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"ai\",\"ms\":1500}");
    fake_run(f, 1600);                                  /* 没有真手指按着，也不能当成松开的事件丢了 */
    CHECK_INT(count(PN_G_AI_ARM), 1); CHECK_INT(count(PN_G_AI_UP), 1); CHECK_INT(got[n_got - 1].ms, 1500);
    forget(f);
    RPC_OK(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"left\",\"ms\":1200}"); fake_run(f, 1300);
    CHECK_INT(f->sv.n_rec_start, 1);
    fake_press(f, PN_KEY_LEFT, 100);                    /* 用过以后，真手指照常 */
    CHECK_INT(f->sv.n_marks, 1);

    RPC_ERR(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"up\",\"ms\":100}", "bad_field:key");
    RPC_ERR(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"\",\"ms\":100}", "bad_field:key");
    RPC_ERR(f, "fac_key", "{\"op\":\"fac_key\",\"key\":5,\"ms\":100}", "bad_field:key");
    RPC_ERR(f, "fac_key", "{\"op\":\"fac_key\",\"ms\":100}", "bad_field:key");
    RPC_ERR(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"left\"}", "bad_field:ms");
    RPC_ERR(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"left\",\"ms\":-1}", "bad_field:ms");
    RPC_ERR(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"left\",\"ms\":65536}", "bad_field:ms");
    CHECK(!pn_keys_busy(f->c));
    fake_free(f);
}

PN_TEST(fac_key_both)
{
    fake_t *f = start();
    RPC_OK(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"left\",\"ms\":2500}");
    RPC_OK(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"right\",\"ms\":2500}");
    fake_run(f, 2600);
    CHECK_INT(n_power_ask, 1);
    fake_free(f);
}

PN_TEST(fac_tap)
{
    fake_t *f = start();
    RPC_OK(f, "fac_tap", "{\"op\":\"fac_tap\",\"x\":100,\"y\":200}");
    CHECK_INT(f->n_tap, 1);
    CHECK_INT(f->tap[0], 100); CHECK_INT(f->tap[1], 200); CHECK_INT(f->tap[2], 100); CHECK_INT(f->tap[3], 200); CHECK_INT(f->tap[4], 60);
    RPC_OK(f, "fac_tap", "{\"op\":\"fac_tap\",\"x\":10,\"y\":900,\"x2\":600,\"y2\":901}");
    CHECK_INT(f->tap[2], 600); CHECK_INT(f->tap[3], 901); CHECK_INT(f->tap[4], 250);
    RPC_OK(f, "fac_tap", "{\"op\":\"fac_tap\",\"x\":10,\"y\":900,\"y2\":100,\"ms\":40}");
    CHECK_INT(f->tap[2], 10); CHECK_INT(f->tap[3], 100); CHECK_INT(f->tap[4], 40);
    RPC_OK(f, "fac_tap", "{\"op\":\"fac_tap\",\"x\":10,\"y\":900,\"y2\":100}");
    CHECK_INT(f->tap[2], 10); CHECK_INT(f->tap[3], 100); CHECK_INT(f->tap[4], 250);       /* 竖着划 */
    RPC_ERR(f, "fac_tap", "{\"op\":\"fac_tap\",\"y\":200}", "bad_field:x");
    RPC_ERR(f, "fac_tap", "{\"op\":\"fac_tap\",\"x\":1,\"y\":70000}", "bad_field:y");
    RPC_ERR(f, "fac_tap", "{\"op\":\"fac_tap\",\"x\":1,\"y\":2,\"ms\":\"a\"}", "bad_field:ms");
    CHECK_INT(f->n_tap, 4);
    fake_free(f);

    f = fake_new(NULL);                                 /* 没有触摸层的平台 */
    static pn_diag_port_t d; d = *f->port.diag; d.tap = NULL; f->port.diag = &d;
    fake_boot(f, PN_BOOT_POWER_ON); ready(f);
    RPC_ERR(f, "fac_tap", "{\"op\":\"fac_tap\",\"x\":1,\"y\":2}", "not_supported");
    fake_free(f);
}

/* ==================== 清空、关机、反复 ==================== */

PN_TEST(wipe_and_off_drop_everything)
{
    static const pn_bus_id_t WHY[] = { PN_BUS_WIPE, PN_BUS_POWER_OFF };
    for (int i = 0; i < 2; i++) {
        fake_t *f = start();
        fake_key(f, PN_KEY_LEFT, true); fake_run(f, 600);
        RPC_OK(f, "fac_key", "{\"op\":\"fac_key\",\"key\":\"ai\",\"ms\":3000}");
        CHECK_INT(ring(f)->kind, PN_HOLD_REC);
        forget(f);
        f->sv.wiping = WHY[i] == PN_BUS_WIPE;
        bus(f, WHY[i], 0);
        CHECK_INT(ring(f)->kind, PN_HOLD_NONE); CHECK(!pn_keys_busy(f->c));
        fake_run(f, 1000); fake_key(f, PN_KEY_LEFT, false);
        fake_press(f, PN_KEY_LEFT, 100); fake_press(f, PN_KEY_AI, 900); fake_press(f, PN_KEY_RIGHT, 100);
        fake_run(f, 3000);
        CHECK_INT(n_got, 0); CHECK_INT(n_ai, 0); CHECK_INT(f->sv.n_rec_start, 0); CHECK_INT(n_power_ask, 0);
        CHECK(!pn_keys_busy(f->c));
        fake_free(f);
    }
}

PN_TEST(hundred_times)
{
    fake_t *f = start();
    uint32_t r = 7;
    for (int i = 0; i < 100; i++) {
        take = i % 3 == 0;
        n_got = n_ai = 0;
        for (int j = 0; j < 3; j++) { r = r * 1103515245 + 12345; pn_key_t k = (pn_key_t)(r >> 16) % PN_KEY_COUNT; fake_key(f, k, (r >> 20) & 1); fake_run(f, (r >> 8) % 900); }
        if (i % 10 == 9) dark(f);
        for (int k = 0; k < PN_KEY_COUNT; k++) fake_key(f, (pn_key_t)k, false);
        CHECK(!pn_keys_busy(f->c)); CHECK_INT(ring(f)->kind, PN_HOLD_NONE);
    }
    rec(f, false); pn_wake(f->c, "t"); pn_home(f->c, PN_SHEET_MIN); fake_settle(f); forget(f); take = true;
    fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(count(PN_G_LEFT), 1); CHECK_INT(n_got, 1);
    fake_run(f, 60000);
    CHECK(!pn_scr_lit(f->c)); CHECK(can_sleep(f));      /* 没有剩下的定时器 */
    fake_free(f);
}

PN_MAIN()
