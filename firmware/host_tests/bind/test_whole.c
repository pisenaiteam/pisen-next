/*
 * test_whole.c —— 和别人真的模块合在一起走：真的录音、盘、日程、设置、按键、导航，对面一台假手机。
 * 最要紧的是清空：test_wipe.c 里别的模块是假的，说清完就清完；这里看真的清没清，正录着音、断在哪一刻、盘坏着，都不许留下一个字。
 */
#include "fake_phone.h"
#include "bind/pn_bind_i.h"

#define CAL  "{\"rev\":1,\"full\":true,\"first\":true,\"more\":false,\"events\":[{\"id\":\"ev-1430\",\"title\":\"秘密评审会\",\"start\":1795674600,\"end\":1795678200,\"kind\":\"online\",\"who\":\"李小娜\"}]}"
#define TODO "{\"rev\":1,\"full\":true,\"first\":true,\"more\":false,\"items\":[{\"id\":\"td-1\",\"title\":\"给她买一束花\",\"state\":\"open\",\"created_at\":1795670000,\"updated_at\":1795670000}]}"
static const char *const PRIVATE[] = { "秘密评审会", "李小娜", "给她买一束花", "138****6688", "iPhone 15 Pro" };

static const pn_pair_vm_t *pg(fake_t *f) { return &fake_m(f)->pair; }
static bool leaks(const void *d, size_t n) { for (size_t i = 0; i < PN_ARRAY_LEN(PRIVATE); i++) if (memmem(d, n, PRIVATE[i], strlen(PRIVATE[i]))) return true; return false; }

/* 绑好、回到主页，送来一条日程、一条待办 */
static fake_t *on(phone_t **p)
{
    fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); fake_caps_all(f); fake_run(f, 3500);
    *p = phone_new(f, 0, PN_LINE_BLE); CHECK(phone_ready(*p)); fake_in(f, PN_IN_HOME, 0, 0, NULL); phone_run(f, 2000); PHONE_OK(*p, "cal_sync", CAL); PHONE_OK(*p, "todo_sync", TODO); phone_run(f, 2000);
    return f;
}
static void record(fake_t *f, int64_t ms) { CHECK_INT(pn_rec_start(f->c, "秘密评审会", "ev-1430", 0), 0); phone_run(f, ms); CHECK(fake_fs_count(f, PN_VOL_SD, "") > 0); }
static void off(fake_t *f) { phone_free(f); fake_free(f); }

/* ---------- 还剩什么 ---------- */

typedef struct { fake_t *f; pn_vol_t v; char at[200]; } walk_t;
static int look(void *u, const char *name, const pn_stat_t *st)
{
    walk_t *w = u, k = { w->f, w->v, "" }; size_t n = 0; PN_FMT(k.at, "%s%s%s", w->at, *w->at ? "/" : "", name);
    if (st->dir) { w->f->port.fs->list(w->f, w->v, k.at, look, &k); return 0; }
    const uint8_t *d = fake_fs_get(w->f, w->v, k.at, &n); if (d && leaks(d, n)) PN_FAIL_("%s 里还有主人的东西", k.at);
    return 0;
}
static void clean(fake_t *f, uint32_t ctr)
{
    CHECK(!pn_wiping(f->c)); CHECK(!pn_bound(f->c)); CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK_INT(pg(f)->st, PN_PAIR_UNBOUND); CHECK_INT(pn_bind_ctr(f->c), ctr);
    CHECK_INT(fake_fs_count(f, PN_VOL_SD, ""), 0); walk_t w = { f, PN_VOL_DATA, "" }; f->cur_lane = PN_LANE_DATA; f->port.fs->list(f, PN_VOL_DATA, "", look, &w); f->cur_lane = -1;      /* 片内闪存会马上又记下「盘有多大」这类，看内容不看个数 */
    for (int i = 0; i < f->n_kv; i++) if (strcmp(f->kv[i].k, PN_KV_ID) && strcmp(f->kv[i].k, PN_KV_ENDED) && strcmp(f->kv[i].k, PN_KV_BOOT_N)) PN_FAIL_("小数据里还有 %s", f->kv[i].k);
    char *d = pn_core_dump(f->c); CHECK(!leaks(d, strlen(d))); free(d);
}
static int64_t until_wiped(fake_t *f) { int64_t t = f->now; while (pn_wiping(f->c) && f->now - t < 200000) fake_run(f, 50); return f->now - t; }

PN_TEST(unbind_while_recording)
{
    phone_t *p; fake_t *f = on(&p); record(f, 70000); CHECK(pn_rec_on(f->c)); char *d = pn_core_dump(f->c); CHECK(leaks(d, strlen(d))); free(d);                                  /* 先看到有，后面说没有才算数 */
    CHECK_STR(phone_unbind(p), "OK"); CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK_INT(pg(f)->st, PN_PAIR_UNBINDING); CHECK(!pn_rec_on(f->c)); CHECK(until_wiped(f) < 5000); CHECK_STR(pg(f)->title, "清好了"); CHECK_INT(phone_push_n(p, "reset_notify"), 1); fake_run(f, 5000); clean(f, 1);
    phone_push_clear(p); REQUIRE(phone_ready(p)); phone_run(f, 5000); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(phone_push_n(p, "todo_op"), 0); CHECK_INT(phone_push_n(p, "rec_evt"), 0); CHECK(phone_push_n(p, "state") > 0); off(f);       /* 新主人收不到上一位的任何东西 */
}

PN_TEST(power_cut_while_wiping)
{
    for (int ms = 0; ms < 6000; ms += 230) { phone_t *p; fake_t *f = on(&p); record(f, 65000); CHECK_STR(phone_unbind(p), "OK"); fake_run(f, ms); fake_power_cut(f, ms % 460 ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); fake_caps_all(f); CHECK(!pn_bound(f->c)); fake_run(f, 90000); clean(f, 1); off(f); }
}

/* 录音盘挂不上、删不掉：一样要清掉，也不能因此卡住 */
PN_TEST(disk_in_trouble)
{
    for (int how = 0; how < 3; how++) {
        phone_t *p; fake_t *f = on(&p); record(f, 65000); pn_rec_stop(f->c, PNE_REC_END_USER); phone_run(f, 30000);
        if (how == 0) fake_fs_fail(f, PN_VOL_SD, FK_MOUNT, 0, 100000, PN_E_IO, false); else if (how == 1) fake_fs_fail(f, PN_VOL_SD, FK_UNLINK, 0, 100000, PN_E_IO, false); else fake_cap(f, PN_CAP_SD, false);
        CHECK_STR(phone_unbind(p), "OK"); CHECK(until_wiped(f) < 90000); for (size_t i = 0; i < PN_ARRAY_LEN(f->fault); i++) f->fault[i].count = 0;
        fake_reboot(f); fake_caps_all(f); fake_run(f, 60000); clean(f, 1); off(f);
    }
}

/* 设置 → 恢复出厂 → 右键按住：人真正走的那条路 */
PN_TEST(reset_by_hand)
{
    phone_t *p; fake_t *f = on(&p); fake_in(f, PN_IN_RESET_ASK, 0, 0, NULL); fake_run(f, 300); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM); fake_key(f, PN_KEY_RIGHT, true); fake_run(f, 5600); fake_key(f, PN_KEY_RIGHT, false); until_wiped(f); fake_run(f, 10000); clean(f, 1);
    CHECK_STR(pg(f)->foot, "刚恢复出厂：原账号可以直接重新添加，别的账号要等原账号释放"); off(f);
}

/* ---------- 配对 ---------- */

PN_TEST(out_of_the_box)
{
    static const pn_core_cfg_t G = { .fw_p4 = "0.1.0", .fw_c6 = "", .fw_res = "0.1.0", .hw = "sim", .model = "PN1", .allow_local_issuer = true, .fake_mac = { 1, 2, 3, 4, 5, 6 } };
    fake_t *f = fake_new(&G); fake_boot(f, PN_BOOT_POWER_ON); fake_caps_all(f); fake_run(f, 5000); CHECK(pn_onboarding(f->c)); CHECK_INT(pn_page(f->c), PN_PG_ONBOARD); CHECK(f->pair_open);                       /* 引导第一步还没按，手机就能找到它了 */
    fake_press(f, PN_KEY_LEFT, 80); fake_run(f, 400); CHECK_INT(pn_page(f->c), PN_PG_PAIR); phone_t *p = phone_new(f, 0, PN_LINE_BLE); phone_up(p); CHECK(!phone_pair(p, true, -1)); CHECK_INT(pg(f)->st, PN_PAIR_PASSKEY);
    fake_press(f, PN_KEY_LEFT, 80); fake_run(f, 300); CHECK(phone_pair_rest(p)); CHECK_STR(phone_bind(p), "OK"); CHECK_STR(phone_commit(p), "OK"); CHECK_STR(phone_login(p), "ok"); fake_ev(f, (pn_ev_t){ .type = PN_EV_ANCS_STATE, .u.n = PN_ANCS_READY }); fake_run(f, 11000);
    CHECK_INT(pg(f)->st, PN_PAIR_DONE); CHECK_STR(pg(f)->yes.label, "下一步：认识按键"); fake_press(f, PN_KEY_LEFT, 80); fake_run(f, 500); CHECK_INT(pn_page(f->c), PN_PG_ONBOARD); CHECK(pn_bound(f->c)); off(f);
}

PN_TEST(a_stranger_then_a_new_phone)
{
    phone_t *p; fake_t *f = on(&p); fake_run(f, 120000); CHECK(pn_screen(f->c) < PN_SCR_DIM); fake_ev(f, (pn_ev_t){ .type = PN_EV_REJECTED, .u.n = 1 }); fake_run(f, 200); CHECK_INT(pn_ov(f->c), PN_OV_REJECT); CHECK_INT(pn_screen(f->c), PN_SCR_ON);
    fake_press(f, PN_KEY_LEFT, 80); fake_run(f, 300); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(pn_page(f->c), PN_PG_HOME);
    phone_t *q = phone_new(f, 1, PN_LINE_BLE); PN_COPY(q->name, "新手机"); CHECK_STR(phone_swap(q, p), "OK"); CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK_STR(phone_login(q), "ok"); phone_run(f, 46000); CHECK_INT(pg(f)->st, PN_PAIR_DONE); CHECK_STR(pg(f)->title, "换好了"); phone_run(f, 31000); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK(pn_linked(f->c)); CHECK_STR(pn_ident(f->c)->phone, "新手机");
    char *d = pn_core_dump(f->c); CHECK(strstr(d, "秘密评审会") != NULL); free(d); off(f);       /* 换手机不清东西：还是同一个人 */
}

PN_MAIN()
