/*
 * test_softpair.c —— TCP、USB 上代替配对的 0xF0（docs/02 第 9 节）：两边比数字、拿旧配对回来、拦陌生手机。
 */
#include "lk.h"

static phone_t *tcp(fake_t *f, uint8_t conn) { phone_t *p = lk_phone(f, conn, PN_LINE_TCP); phone_up(p); return p; }
static void lc(phone_t *p, const char *t) { phone_raw(p, PN_CH_LINK, t, strlen(t)); }
static void window(fake_t *f, bool on) { pn_conn_pair_window(f->c, on, 0xFF, on ? 180 : 0); }

PN_TEST(both_say_yes)
{
    fake_t *f = lk_on(); phone_t *p = tcp(f, 0); window(f, true); CHECK(f->pair_open);
    CHECK(!phone_pair(p, true, -1)); CHECK(p->code >= 100000 && p->code <= 999999); CHECK_INT(g_evn[PN_EV_NUMCMP], 1); CHECK_INT(g_evv[PN_EV_NUMCMP], p->code); CHECK(!pn_conn(f->c, 0)->enc);       /* 手机点了，背夹还没按 */
    lc(p, "{\"lc\":\"pair\"}"); CHECK_INT(g_evn[PN_EV_NUMCMP], 1);                          /* 又问一遍：还是那一组，不换数字 */
    pn_conn_numcmp(f->c, 0, true); fake_settle(f); CHECK(p->enc); CHECK(pn_conn(f->c, 0)->enc); CHECK(pn_conn(f->c, 0)->bonded); CHECK_INT(g_evn[PN_EV_LINK_ENC], 1); CHECK_INT(g_evn[PN_EV_PAIR_END], 0); CHECK_INT(pn_conn_sp(f->c)->n_ltk, 1);
    uint8_t k[16]; memcpy(k, p->ltk, 16); lc(p, "{\"lc\":\"pair\"}"); CHECK_MEM(p->ltk, k, 16); CHECK_INT(g_evn[PN_EV_NUMCMP], 1);       /* 已经加密了再问：给同一把 */
    /* 背夹先按、手机后点，也成 */
    phone_t *q = tcp(f, 1); lc(q, "{\"lc\":\"pair\"}"); CHECK(q->code != 0); pn_conn_numcmp(f->c, 1, true); fake_settle(f); CHECK(!q->enc); lc(q, "{\"lc\":\"num_ok\",\"ok\":true}"); CHECK(q->enc); CHECK(memcmp(q->ltk, p->ltk, 16));
    lk_off(f);
}

PN_TEST(somebody_says_no)
{
    fake_t *f = lk_on(); phone_t *p = tcp(f, 0); window(f, true);
    CHECK(!phone_pair(p, false, -1)); CHECK_STR(p->why, "USER_NO"); CHECK_INT(g_evn[PN_EV_PAIR_END], 1); pn_conn_numcmp(f->c, 0, true); fake_settle(f); CHECK(!p->enc);       /* 手机已经说不了，背夹再点一样没有用 */
    uint32_t was = p->code; CHECK(!phone_pair(p, true, -1)); CHECK(p->code != was); pn_conn_numcmp(f->c, 0, false); fake_settle(f); CHECK(!p->enc); CHECK_STR(p->why, "USER_NO"); CHECK_INT(g_evn[PN_EV_PAIR_END], 2);
    lc(p, "{\"lc\":\"num_ok\",\"ok\":true}"); CHECK(!p->enc);                              /* 这一轮已经完了 */
    CHECK(!phone_pair(p, true, -1)); fake_run(f, 29900); CHECK_STR(p->why, ""); fake_run(f, 200); CHECK_STR(p->why, "PAIR_TIMEOUT"); pn_conn_numcmp(f->c, 0, true); fake_settle(f); CHECK(!p->enc); CHECK_INT(g_evn[PN_EV_PAIR_END], 3);
    CHECK(!phone_pair(p, true, -1)); pn_conn_numcmp(f->c, 0, true); fake_settle(f); CHECK(p->enc);
    lk_off(f);
}

PN_TEST(outside_the_window)
{
    fake_t *f = lk_on(); phone_t *p = tcp(f, 0), *q = tcp(f, 1);
    CHECK(!phone_pair(p, true, -1)); CHECK_STR(p->why, "BUSY_BOUND"); f->sv.bound = false; CHECK(!phone_pair(p, true, -1)); CHECK_STR(p->why, "PAIR_TIMEOUT"); CHECK_INT(g_evn[PN_EV_NUMCMP], 0);
    pn_conn_pair_window(f->c, true, 1, 60); CHECK(!phone_pair(p, true, -1)); CHECK_STR(p->why, "PAIR_TIMEOUT"); lc(q, "{\"lc\":\"pair\"}"); CHECK(q->code != 0);       /* 窗口是开给 1 号的 */
    fake_run(f, 60100); CHECK(!phone_pair(q, true, -1)); CHECK_STR(q->why, "PAIR_TIMEOUT");                                                                        /* 到点自己关 */
    window(f, true); phone_away(q); phone_up(q); lc(q, "{\"lc\":\"pair\"}"); CHECK(q->code != 0);
    pn_conn_pair_window(f->c, true, 1, 60); phone_away(q); CHECK(!pn_conn_sp(f->c)->win); phone_up(q); CHECK(!phone_pair(q, true, -1));       /* 给它一个人开的，它走了就作废：换个人来连上也是 1 号 */
    lk_off(f);
}

PN_TEST(coming_back)
{
    fake_t *f = lk_on(); phone_t *p = tcp(f, 0); window(f, true); CHECK(lk_enc(p)); window(f, false); uint8_t k[16]; memcpy(k, p->ltk, 16);
    phone_away(p); phone_up(p); CHECK(phone_resume(p)); fake_reboot(f); phone_up(p); CHECK(phone_resume(p)); fake_power_cut(f, FAKE_CUT_TORN); phone_up(p); CHECK(phone_resume(p)); CHECK_INT(g_evn[PN_EV_NUMCMP], 1);
    phone_away(p); phone_up(p); p->ltk[3] ^= 1; CHECK(!phone_resume(p)); CHECK_STR(p->why, "NOT_BOUND"); CHECK(!p->bonded); CHECK(!pn_conn(f->c, 0)->enc);
    lc(p, "{\"lc\":\"resume\"}"); lc(p, "{\"lc\":\"resume\",\"ltk\":\"zz\"}"); lc(p, "{\"lc\":\"resume\",\"ltk\":7}"); CHECK(!pn_conn(f->c, 0)->enc); memcpy(p->ltk, k, 16); p->bonded = true; CHECK(phone_resume(p));
    lk_off(f);
}

/* 只记最近两台；清的时候能留一台 */
PN_TEST(two_phones_at_most)
{
    fake_t *f = lk_on(); phone_t *p = tcp(f, 0), *q = tcp(f, 1); window(f, true); CHECK(lk_enc(p)); CHECK(lk_enc(q)); CHECK_INT(pn_conn_sp(f->c)->n_ltk, 2);
    phone_away(q); q->bonded = false; CHECK(lk_enc(q)); CHECK_INT(pn_conn_sp(f->c)->n_ltk, 2); phone_away(p); phone_up(p); CHECK(!phone_resume(p));       /* q 又配了一次，p 那份最老，被挤掉 */
    CHECK(lk_enc(p)); pn_conn_bond_clear(f->c, 0); fake_settle(f); CHECK_INT(pn_conn_sp(f->c)->n_ltk, 1); CHECK_INT(f->bond_keep[0], 0xFF);       /* C6 那边没有这条连接，它那份全清 */
    phone_away(q); phone_up(q); CHECK(!phone_resume(q)); phone_away(p); fake_reboot(f); phone_up(p); CHECK(phone_resume(p));
    pn_conn_bond_clear(f->c, 0xFF); fake_settle(f); CHECK_INT(pn_conn_sp(f->c)->n_ltk, 0); fake_reboot(f); phone_up(p); CHECK(!phone_resume(p)); pn_conn_bond_clear(f->c, 0xFF); CHECK_INT(pn_conn_sp(f->c)->n_ltk, 0);
    lk_off(f);
}

/* 已经绑给别人了，有陌生人来连：10 秒还没加密就请走，一分钟只报一次 */
PN_TEST(strangers)
{
    fake_t *f = lk_on(); phone_t *p = tcp(f, 0); fake_run(f, 9900); CHECK(p->up); CHECK(pn_conn(f->c, 0)->up); fake_run(f, 200); CHECK(!pn_conn(f->c, 0)->up); CHECK_INT(g_evn[PN_EV_REJECTED], 1); CHECK_INT(g_evv[PN_EV_REJECTED], 1);
    phone_up(p); fake_run(f, 10100); CHECK_INT(g_evn[PN_EV_REJECTED], 1); CHECK_INT(f->n_close, 2); fake_run(f, 50000); phone_up(p); fake_run(f, 10100); CHECK_INT(g_evn[PN_EV_REJECTED], 2); CHECK_INT(g_evv[PN_EV_REJECTED], 2); CHECK_INT(f->n_close, 3);
    f->sv.bound = false; phone_up(p); fake_run(f, 60000); CHECK(pn_conn(f->c, 0)->up);       /* 没主人的时候谁都能来 */
    f->sv.bound = true; fake_run(f, 10100); CHECK(!pn_conn(f->c, 0)->up);                    /* 别的手机先绑上了：它就成了陌生人 */
    phone_up(p); pn_conn_pair_window(f->c, true, 0, 60); fake_run(f, 50000); CHECK(pn_conn(f->c, 0)->up); fake_run(f, 20100); CHECK(!pn_conn(f->c, 0)->up);       /* 正在换手机：窗口开着的时候不赶 */
    phone_up(p); pn_conn_pair_window(f->c, true, 0, 60); CHECK(lk_enc(p)); fake_run(f, 100000); CHECK(pn_conn(f->c, 0)->up);
    phone_t *u = phone_new(f, 3, PN_LINE_USB); phone_up(u); fake_run(f, 100000); CHECK(pn_conn(f->c, 3)->up);       /* 线是人插上的，不赶 */
    lk_off(f);
}

PN_TEST(nonsense)
{
    fake_t *f = lk_on(); phone_t *p = tcp(f, 0); window(f, true); int tx = f->n_tx; char big[400]; memset(big, ' ', sizeof big); memcpy(big, "{\"lc\":\"pair\"}", 13);
    static const char *const T[] = { "", "{", "{}", "[]", "{\"lc\":5}", "{\"lc\":\"num_ok\",\"ok\":true}", "{\"lc\":\"usb\"}", "{\"lc\":\"lan\"}", "{\"lc\":\"xx\"}" };
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) lc(p, T[i]);
    phone_raw(p, PN_CH_LINK, big, sizeof big); CHECK_INT(f->n_tx, tx); CHECK(!pn_usb_session(f->c)); CHECK_INT(g_evn[PN_EV_NUMCMP], 0);
    phone_t *u = phone_new(f, 3, PN_LINE_USB); phone_up(u); pn_conn_usb_ok(f->c, true); tx = f->n_tx; phone_usb(u); CHECK(pn_usb_session(f->c)); CHECK_INT(f->n_tx, tx);       /* 文档说 usb 不回话 */
    lk_off(f);
}

PN_MAIN()
