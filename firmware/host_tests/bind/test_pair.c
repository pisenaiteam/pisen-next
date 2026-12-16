/*
 * test_pair.c —— 配对页 11 个状态和「拒绝陌生手机」弹层：写什么、按键做什么、多久离开（调研 01 §1.4.3、§1.4.23、§3.1，docs/06 BIND-01…23）。
 * 清空的那几屏在 test_wipe.c。
 */
#include "bd.h"

static int st(fake_t *f) { return pg(f)->st; }
static bool key(fake_t *f, bool left) { return fake_gesture(f, left ? PN_G_LEFT : PN_G_RIGHT, 0); }
static void ancs(fake_t *f, int v) { fake_ev(f, (pn_ev_t){ .type = PN_EV_ANCS_STATE, .u.n = v }); }
static void notif(fake_t *f) { fake_ev(f, (pn_ev_t){ .type = PN_EV_ANCS_NOTIF }); }
static int edge(fake_t *f) { return f->sv.fx[PN_HAP_EDGE]; }
static void screen(fake_t *f, pn_screen_t v) { f->sv.screen = v; pn_bus(f->c, PN_BUS_SCREEN, v, NULL); fake_settle(f); }
#define CHECK_STEPS(f, a, b, c) do { const pn_steps_vm_t *v_ = &pg(f)->steps; CHECK_INT(v_->n, 3); CHECK_INT(v_->s[0].st, a); CHECK_INT(v_->s[1].st, b); CHECK_INT(v_->s[2].st, c); } while (0)
#define NOW PN_STEP_NOW
#define OK PN_STEP_DONE
#define TODO PN_STEP_TODO
/* 原型里的叫法换过一轮（调研 01 §0.4）；手机不都是 iPhone */
static void words(const pn_pair_vm_t *v)
{
    const char *all[] = { v->kicker, v->title, v->body, v->foot, v->yes.label, v->no.label, v->steps.s[0].label, v->steps.s[1].label, v->steps.s[2].label, v->steps.s[3].label }; static const char *const NO[] = { "小光", "工牌", "约车", "圆键", "长条键", "令牌", "签名", "BLE" };
    for (size_t i = 0; i < PN_ARRAY_LEN(all); i++) { for (size_t k = 0; k < PN_ARRAY_LEN(NO); k++) if (strstr(all[i], NO[k])) PN_FAIL_("「%s」里有「%s」", all[i], NO[k]); if (v->st != PN_PAIR_ANCS && v->st != PN_PAIR_TEST && v->st != PN_PAIR_DONE && strstr(all[i], "iPhone")) PN_FAIL_("写死了 iPhone：%s", all[i]); }
}

/* 从头走到尾，每一屏都看 */
PN_TEST(all_the_way_on_an_iphone)
{
    fake_t *f = bd_on(); fake_cap(f, PN_CAP_ANCS, true); const pn_pair_vm_t *v = pg(f); char code[8];
    CHECK_INT(st(f), PN_PAIR_UNBOUND); CHECK_STR(v->kicker, "配对模式"); CHECK_STR(v->title, "在手机上打开 PISEN App 点「添加设备」"); CHECK_STR(v->body, "包装盒上印着同一个码，扫一下不会认错"); CHECK_STR(v->foot, "只有这时候能被添加 · 绑定后不再接受别的手机"); CHECK_STR(v->qr, "PSN-4E1A-07C2"); CHECK_STR(v->device_id, "PSN-4E1A-07C2"); CHECK_STR(v->yes.label, ""); CHECK_STR(v->no.label, ""); CHECK(!v->busy); words(v);
    CHECK(!key(f, true)); CHECK(!key(f, false)); CHECK_INT(st(f), PN_PAIR_UNBOUND); CHECK_INT(f->sv.n_keep_on, 0);
    phone_t *p = phone_new(f, 0, PN_LINE_BLE); phone_up(p); CHECK_INT(st(f), PN_PAIR_FOUND); CHECK_STR(v->kicker, "有一台手机在连接"); CHECK_STR(v->title, "正在核对这台背夹有没有主人…"); CHECK(v->busy); CHECK_STR(v->qr, ""); words(v); CHECK(!key(f, true)); CHECK_INT(f->sv.n_keep_on, 0);
    int soft = f->sv.fx[PN_HAP_SOFT]; CHECK(!phone_pair(p, true, -1)); CHECK_INT(st(f), PN_PAIR_PASSKEY); CHECK_INT(f->sv.fx[PN_HAP_SOFT], soft + 1); CHECK_STR(v->kicker, "蓝牙配对"); CHECK_STR(v->title, "和手机上显示的一样吗？"); CHECK_STR(v->body, "手机上也会弹出这 6 位数"); PN_FMT(code, "%06u", (unsigned)p->code); CHECK_STR(v->code, code); CHECK_STR(v->yes.label, "一样"); CHECK(v->yes.on); CHECK_STR(v->no.label, "不一样"); CHECK(v->no.on); CHECK(!v->code_ok_here); CHECK_INT(f->sv.n_keep_on, 1); words(v);
    CHECK(key(f, true)); CHECK_INT(st(f), PN_PAIR_PASSKEY); CHECK(v->code_ok_here); CHECK(v->busy); CHECK_STR(v->body, "背夹这边已确认，等你在手机上点「配对」"); CHECK_STR(v->yes.label, ""); CHECK_STR(v->no.label, "不一样"); CHECK_STR(v->code, code); CHECK(!key(f, true)); CHECK_INT(f->n_numcmp, 1); words(v);
    CHECK(phone_pair_rest(p)); CHECK_INT(st(f), PN_PAIR_VERIFY); CHECK_STR(v->kicker, "正在绑定"); CHECK_STR(v->title, "核对你的账号"); CHECK_STR(v->foot, "这次添加 5 分钟内有效，过期要重新添加"); CHECK_STEPS(f, OK, NOW, TODO); CHECK_STR(v->steps.s[0].label, "安全连接"); CHECK_STR(v->steps.s[1].label, "核对你的账号"); CHECK_STR(v->steps.s[2].label, "绑到你的账号"); CHECK_STR(v->code, ""); words(v);
    int e = edge(f); CHECK(key(f, true)); CHECK(key(f, false)); CHECK_INT(edge(f), e + 2); CHECK_INT(st(f), PN_PAIR_VERIFY);       /* 正在办：按什么都不走，只振一下 */
    CHECK_STR(phone_bind(p), "OK"); CHECK_STEPS(f, OK, OK, NOW); int dn = f->sv.fx[PN_HAP_DONE]; CHECK_STR(phone_commit(p), "OK"); CHECK_STEPS(f, OK, OK, OK); CHECK_INT(f->sv.fx[PN_HAP_DONE], dn + 1); CHECK(!v->busy);
    CHECK_STR(phone_login(p), "ok"); CHECK_INT(st(f), PN_PAIR_ANCS); CHECK_STR(v->kicker, "最后一步"); CHECK_STR(v->title, "在 iPhone 上点「允许」"); CHECK_HAS(v->body, "不允许也能用"); CHECK_STR(v->no.label, "先跳过"); CHECK_STR(v->yes.label, ""); CHECK(!key(f, true)); words(v);
    ancs(f, PN_ANCS_READY); CHECK_INT(st(f), PN_PAIR_TEST); CHECK_STR(v->kicker, "测试通知"); CHECK_STR(v->title, "等一条测试通知"); CHECK_STR(v->no.label, "先跳过"); CHECK(v->busy); words(v); notif(f); CHECK_STR(v->title, "收到了"); CHECK_HAS(v->body, "iPhone 的通知能过来了"); CHECK_STR(v->no.label, ""); CHECK(!v->busy); notif(f); fake_run(f, 1900); CHECK_INT(st(f), PN_PAIR_TEST); fake_run(f, 200);
    CHECK_INT(st(f), PN_PAIR_DONE); CHECK_STR(v->title, "绑好了"); CHECK_STR(v->body, "138****6688 · iPhone 15 Pro"); CHECK_STR(v->foot, ""); CHECK_STR(v->yes.label, "回到主页"); CHECK_INT(f->sv.n_keep_on, 0); words(v);
    CHECK_INT(f->sv.n_pair_done, 0); CHECK(key(f, true)); CHECK_INT(f->sv.n_pair_done, 1); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(pn_bind_s(f->c)->pair.st, PN_PAIR_UNBOUND); CHECK_QUIET(f); bd_off(f);
}

/* 绑好以后那几步，各种走法都要到「绑好了」 */
static fake_t *until_login(phone_t **p, bool cap, uint8_t platform) { fake_t *f = bd_on(); if (cap) fake_cap(f, PN_CAP_ANCS, true); *p = bd_enc(f, 0, PN_LINE_BLE); (*p)->platform = platform; CHECK_STR(phone_bind(*p), "OK"); CHECK_STR(phone_commit(*p), "OK"); return f; }
static void finish(fake_t *f, bool allowed) { CHECK_INT(st(f), PN_PAIR_DONE); CHECK_STR(pg(f)->foot, allowed ? "" : "通知没允许，之后可以在设置里打开"); bd_off(f); }
PN_TEST(notifications_every_way)
{
    phone_t *p; fake_t *f;
    f = until_login(&p, true, PNE_PLATFORM_ANDROID); CHECK_STR(phone_login(p), "ok"); finish(f, true);                                                                    /* 安卓：没有这两步 */
    f = until_login(&p, false, PNE_PLATFORM_IOS); CHECK_STR(phone_login(p), "ok"); finish(f, true);                                                                       /* 无线芯片还没起来：不等它 */
    f = until_login(&p, true, PNE_PLATFORM_IOS); fake_run(f, 4900); CHECK_INT(st(f), PN_PAIR_VERIFY); fake_run(f, 200); finish(f, true);                                      /* 手机绑完就没声了 */
    f = until_login(&p, true, PNE_PLATFORM_IOS); ancs(f, PN_ANCS_READY); CHECK_STR(phone_login(p), "ok"); CHECK_INT(st(f), PN_PAIR_TEST); fake_run(f, 9900); CHECK_INT(st(f), PN_PAIR_TEST); fake_run(f, 200); finish(f, true);      /* 早就允许了；测试通知一直没来 */
    f = until_login(&p, true, PNE_PLATFORM_IOS); ancs(f, PN_ANCS_DENIED); CHECK_STR(phone_login(p), "ok"); finish(f, false);                                                /* 之前就点过不允许 */
    f = until_login(&p, true, PNE_PLATFORM_IOS); CHECK_STR(phone_login(p), "ok"); ancs(f, PN_ANCS_LOST); CHECK_INT(st(f), PN_PAIR_ANCS); ancs(f, PN_ANCS_DENIED); finish(f, false);
    f = until_login(&p, true, PNE_PLATFORM_IOS); CHECK_STR(phone_login(p), "ok"); fake_run(f, 44000); CHECK_INT(st(f), PN_PAIR_ANCS); fake_run(f, 1100); CHECK_INT(st(f), PN_PAIR_DONE); ancs(f, PN_ANCS_READY); finish(f, true);       /* 45 秒没点；后来点了，那句话收回 */
    f = until_login(&p, true, PNE_PLATFORM_IOS); CHECK_STR(phone_login(p), "ok"); CHECK(key(f, false)); finish(f, false);                                                  /* 先跳过 */
    f = until_login(&p, true, PNE_PLATFORM_IOS); CHECK_STR(phone_login(p), "ok"); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); finish(f, false);                              /* 点屏上那颗也一样 */
    f = until_login(&p, true, PNE_PLATFORM_IOS); ancs(f, PN_ANCS_READY); CHECK_STR(phone_login(p), "ok"); CHECK(!key(f, true)); CHECK(key(f, false)); finish(f, true);
    f = until_login(&p, true, PNE_PLATFORM_IOS); CHECK_STR(phone_login(p), "ok"); phone_away(p); CHECK_INT(st(f), PN_PAIR_ANCS); fake_run(f, 45100); finish(f, false);      /* 人走开了：已经绑好，照样走完 */
}

PN_TEST(leaving_the_last_page)
{
    phone_t *p; fake_t *f = until_login(&p, false, PNE_PLATFORM_IOS); CHECK_STR(phone_login(p), "ok"); CHECK_INT(st(f), PN_PAIR_DONE); fake_run(f, 29000); CHECK_INT(f->sv.n_pair_done, 0); fake_run(f, 1100); CHECK_INT(f->sv.n_pair_done, 1); CHECK_INT(pn_page(f->c), PN_PG_HOME); bd_off(f);       /* 没人按，自己走 */
    f = until_login(&p, false, PNE_PLATFORM_IOS); CHECK_STR(phone_login(p), "ok"); pn_go(f->c, PN_PG_CALL, NULL); pn_bus(f->c, PN_BUS_PAGE, PN_PG_CALL, NULL); fake_run(f, 60000); CHECK_INT(f->sv.n_pair_done, 0); CHECK_INT(pn_page(f->c), PN_PG_CALL); bd_off(f);       /* 来电顶掉了：别再把人拉回来 */
    f = fake_new(NULL); f->sv.onboarding = true; bd_boot(f); p = bd_enc(f, 0, PN_LINE_BLE); CHECK_STR(phone_bind(p), "OK"); CHECK_STR(phone_commit(p), "OK"); CHECK_STR(phone_login(p), "ok"); CHECK_STR(pg(f)->yes.label, "下一步：认识按键"); fake_run(f, 600000); CHECK_INT(f->sv.n_pair_done, 0); CHECK(key(f, false)); CHECK_INT(f->sv.n_pair_done, 1); bd_off(f);      /* 引导里下一步要他自己按 */
}

/* ==================== 比数字 ==================== */

PN_TEST(not_the_same)
{
    for (int how = 0; how < 6; how++) {
        fake_t *f = bd_on(); phone_t *p = phone_new(f, 0, PN_LINE_BLE); phone_up(p); CHECK(!phone_pair(p, how != 3, -1)); int e = edge(f);
        if (how == 3) CHECK_INT(st(f), PN_PAIR_UNBOUND); else CHECK_INT(st(f), PN_PAIR_PASSKEY);        /* 3：手机上点了取消 */
        if (how == 0) CHECK(key(f, false));                                                             /* 右键 */
        if (how == 1) fake_in(f, PN_IN_SECONDARY, 0, 0, NULL);                                           /* 点「不一样」 */
        if (how == 2) { CHECK(key(f, true)); CHECK(key(f, false)); CHECK_INT(f->n_close, 1); CHECK_INT(f->last_close, 0); }       /* 按过「一样」又反悔：话已经说出去了，只能断开 */
        if (how == 4) fake_ev(f, (pn_ev_t){ .type = PN_EV_PAIR_END, .u.link = { .conn = 0 } });          /* C6 满 30 秒 */
        if (how == 5) { fake_run(f, 34000); CHECK_INT(st(f), PN_PAIR_PASSKEY); fake_run(f, 1100); }       /* C6 忘了说：自己兜底 */
        CHECK_INT(st(f), PN_PAIR_UNBOUND); CHECK_STR(pg(f)->code, ""); if (how < 2) { CHECK_INT(f->n_numcmp, 1); CHECK(!f->numcmp_ok); } if (how != 5 && how != 3) CHECK_INT(edge(f), e + 1);
        phone_pair_rest(p); CHECK(!p->enc); CHECK(!bd_rec(f)); CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK_INT(f->sv.n_keep_on, 0);
        phone_away(p); phone_up(p); REQUIRE(phone_pair(p, true, 1)); CHECK_STR(phone_bind(p), "OK"); bd_off(f);       /* 马上能再来一次 */
    }
}

PN_TEST(digits)
{
    fake_t *f = bd_on(); phone_t *p = phone_new(f, 0, PN_LINE_BLE); phone_up(p); fake_ev(f, (pn_ev_t){ .type = PN_EV_NUMCMP, .u.numcmp = { 0, 1234 } }); CHECK_STR(pg(f)->code, "001234"); fake_ev(f, (pn_ev_t){ .type = PN_EV_NUMCMP, .u.numcmp = { 0, 0 } }); CHECK_STR(pg(f)->code, "000000"); fake_ev(f, (pn_ev_t){ .type = PN_EV_NUMCMP, .u.numcmp = { 0, 4000000000u } }); CHECK_INT(strlen(pg(f)->code), 6);
    /* 换了一组数，刚才按过的「一样」不算 */
    CHECK(key(f, true)); fake_ev(f, (pn_ev_t){ .type = PN_EV_NUMCMP, .u.numcmp = { 0, 555555 } }); CHECK(!pg(f)->code_ok_here); CHECK_STR(pg(f)->yes.label, "一样"); bd_off(f);
}

/* 屏上只有一组数：另一台同时来比的，替它回「不一样」 */
PN_TEST(one_at_a_time)
{
    fake_t *f = bd_on(); phone_t *a = phone_new(f, 0, PN_LINE_BLE), *b = phone_new(f, 1, PN_LINE_BLE); phone_up(a); phone_up(b); phone_pair(a, true, -1); char was[8]; PN_COPY(was, pg(f)->code);
    CHECK(!phone_pair(b, true, -1)); CHECK_INT(f->n_numcmp, 1); CHECK(!f->numcmp_ok); CHECK_INT(f->numcmp_conn, 1); CHECK_STR(pg(f)->code, was); CHECK_INT(st(f), PN_PAIR_PASSKEY); phone_away(b); CHECK_INT(st(f), PN_PAIR_PASSKEY);
    CHECK(key(f, true)); CHECK_INT(f->numcmp_conn, 0); CHECK(phone_pair_rest(a) || a->enc); CHECK_STR(phone_bind(a), "OK"); bd_off(f);
}

PN_TEST(found_then_nothing)
{
    fake_t *f = bd_on(); phone_t *p = phone_new(f, 0, PN_LINE_BLE); phone_up(p); CHECK_INT(st(f), PN_PAIR_FOUND); fake_run(f, 29000); CHECK_INT(st(f), PN_PAIR_FOUND); fake_run(f, 1100); CHECK_INT(st(f), PN_PAIR_UNBOUND); phone_away(p); phone_up(p); CHECK_INT(st(f), PN_PAIR_FOUND); int e = edge(f); phone_away(p); CHECK_INT(st(f), PN_PAIR_UNBOUND); CHECK_INT(edge(f), e); bd_off(f);
}

PN_TEST(link_lost_halfway)
{
    fake_t *f = bd_on(); phone_t *p = phone_new(f, 0, PN_LINE_BLE); phone_up(p); phone_pair(p, true, -1); int e = edge(f); phone_away(p); CHECK_INT(st(f), PN_PAIR_UNBOUND); CHECK_INT(edge(f), e + 1);
    phone_up(p); REQUIRE(phone_pair(p, true, 1)); phone_away(p); CHECK_INT(st(f), PN_PAIR_UNBOUND); phone_up(p); REQUIRE(phone_resume(p)); CHECK_STR(phone_bind(p), "OK"); CHECK_INT(st(f), PN_PAIR_VERIFY); phone_away(p); CHECK_INT(st(f), PN_PAIR_UNBOUND);       /* 拿旧配对回来接着绑，屏上也跟着走 */
    phone_up(p); phone_resume(p); CHECK_STR(phone_commit(p), "OK"); CHECK_STEPS(f, OK, OK, OK); phone_away(p); fake_run(f, 5100); CHECK_INT(st(f), PN_PAIR_DONE); bd_off(f);       /* 补一条提交就绑好了 */
}

/* ==================== 绑不上 ==================== */

PN_TEST(every_reason_has_a_sentence)
{
    static const struct { const char *code, *say; } W[] = {
        { "TOKEN_EXPIRED", "超过 5 分钟了，在手机上重新添加" }, { "TOKEN_REPLAY", "这次添加过期了，在手机上重新添加" }, { "SIG_BAD", "账号没核对上，在手机上重新添加" },
        { "LOW_BATT", "电量太低，先充电再绑定" }, { "STORE_FAIL", "背夹没存下来，在手机上重新添加" }, { "NOT_BOUND", "在手机上重新添加一次" },
    };
    for (size_t i = 0; i < PN_ARRAY_LEN(W); i++) {
        fake_t *f = bd_on(); phone_t *p = bd_enc(f, 0, PN_LINE_BLE); pn_token_t t; phone_token(p, PN_TOK_BIND, &t); const char *got = "";
        switch (i) {
        case 0: phone_run(f, 301000); got = phone_bind_with(p, &t, false); break;
        case 1: t.chal[0] ^= 1; got = phone_bind_with(p, &t, false); break;
        case 2: got = phone_bind_with(p, &t, true); break;
        case 3: f->sv.batt = 5; pn_bind_refresh_info(f->c); CHECK_INT(st(f), PN_PAIR_VERIFY); got = phone_bind_with(p, &t, false); break;
        case 4: f->kv_fail = 1; got = phone_bind_with(p, &t, false); break;
        default: got = phone_commit(p); break;
        }
        CHECK_STR(got, W[i].code); const pn_pair_vm_t *v = pg(f); CHECK_INT(st(f), PN_PAIR_FAILED); CHECK_STR(v->kicker, "没绑上"); CHECK_STR(v->title, "这次没绑上，重新来一次"); CHECK_STR(v->body, W[i].say); CHECK_STR(v->yes.label, "知道了"); words(v);
        if (i % 2) CHECK(key(f, i % 4 == 1)); else { fake_run(f, 3900); CHECK_INT(st(f), PN_PAIR_FAILED); fake_run(f, 200); }
        CHECK_INT(st(f), PN_PAIR_UNBOUND); CHECK_INT(f->sv.n_keep_on, 0); if (i == 3) CHECK_STR(v->foot, "电量太低，先充电再绑定"); bd_off(f);
    }
    /* 比完数字，手机那头一直没下文 */
    fake_t *f = bd_on(); phone_t *p = bd_enc(f, 0, PN_LINE_BLE); fake_run(f, 59000); CHECK_INT(st(f), PN_PAIR_VERIFY); fake_run(f, 1100); CHECK_INT(st(f), PN_PAIR_FAILED); CHECK_STR(pg(f)->body, "手机没有回应，在手机上重新添加");
    CHECK_STR(phone_bind(p), "OK"); CHECK_INT(st(f), PN_PAIR_VERIFY); CHECK_STR(phone_commit(p), "OK"); CHECK_STEPS(f, OK, OK, OK); bd_off(f);       /* 晚一点才来：照样绑得上，屏上跟着改口 */
}

/* ==================== 换手机 ==================== */

PN_TEST(swap_goes_straight_to_the_number)
{
    fake_t *f = bd_on(); phone_t *a = bd_owner(f, 0, PN_LINE_BLE), *b = phone_new(f, 1, PN_LINE_BLE); PN_COPY(b->name, "小明的手机"); pn_token_t t; memcpy(b->priv, a->priv, 32); memcpy(b->pub, a->pub, 64); memcpy(b->bind_id, a->bind_id, 16); CHECK_INT(pn_page(f->c), PN_PG_HOME); screen(f, PN_SCR_OFF);
    phone_up(b); CHECK_INT(pn_bind_s(f->c)->pair.st, PN_PAIR_UNBOUND); phone_token(b, PN_TOK_SWAP, &t); CHECK_STR(phone_cmd_with(b, &t, false), "OK"); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_INT(f->sv.screen, PN_SCR_OFF);       /* 命令到了，屏上什么也不说 */
    CHECK(!phone_pair(b, true, -1)); CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK_INT(st(f), PN_PAIR_PASSKEY); CHECK_INT(f->sv.screen, PN_SCR_ON);
    CHECK(key(f, false)); CHECK_INT(pn_page(f->c), PN_PG_HOME); phone_pair_rest(b); CHECK(!b->enc); CHECK(pn_linked(f->c)); CHECK(pn_bound(f->c));                /* 不一样：回主页，旧手机照常用 */
    phone_away(b); CHECK_STR(phone_swap(b, a), "OK"); CHECK_INT(st(f), PN_PAIR_VERIFY); CHECK_STR(pg(f)->kicker, "正在换手机"); CHECK_STEPS(f, OK, OK, OK); CHECK_STR(phone_login(b), "ok"); CHECK_INT(st(f), PN_PAIR_DONE); CHECK_STR(pg(f)->title, "换好了"); CHECK_STR(pg(f)->body, "138****6688 · 小明的手机"); CHECK(key(f, true)); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK_QUIET(f);
    /* 比完数字，新手机没有下文：一分钟后放弃，回主页 */
    phone_t *c = phone_new(f, 0, PN_LINE_BLE); memcpy(c->priv, a->priv, 32); memcpy(c->pub, a->pub, 64); memcpy(c->bind_id, b->bind_id, 16); phone_up(c); phone_token(c, PN_TOK_SWAP, &t); CHECK_STR(phone_cmd_with(c, &t, false), "OK"); REQUIRE(phone_pair(c, true, 1)); CHECK_STR(pg(f)->kicker, "正在换手机"); CHECK_STEPS(f, OK, NOW, TODO); fake_run(f, 64100); CHECK_INT(pn_page(f->c), PN_PG_HOME); CHECK(pn_linked(f->c)); CHECK_QUIET(f); bd_off(f);
}

/* 这台手机忘了背夹、背夹还认着它：走换密钥那条，也要比数字（docs/06 BIND-14） */
PN_TEST(phone_forgot_us)
{
    fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); phone_away(p); p->bonded = false; phone_up(p); CHECK(!phone_resume(p)); pn_token_t t; phone_token(p, PN_TOK_REKEY, &t); CHECK_STR(phone_cmd_with(p, &t, false), "OK"); REQUIRE(phone_pair(p, true, 1)); CHECK_INT(st(f), PN_PAIR_VERIFY);
    char j[300], h[33], k[65]; memset(k, '9', 64); k[64] = 0; pn_hex(h, t.new_id, 16); PN_FMT(j, "{\"k\":\"%s\",\"nb\":\"%s\",\"pn\":\"iPhone 15 Pro\"}", k, h); CHECK_STR(phone_write(p, PN_CH_BIND_REQ, j), "OK"); pn_unhex(p->bind_id, 16, h); pn_unhex(p->bind_key, 32, k); CHECK_STR(phone_login(p), "ok"); CHECK_INT(st(f), PN_PAIR_DONE); CHECK_STR(pg(f)->title, "重新连上了"); bd_off(f);
}

/* ==================== 拒绝陌生手机 ==================== */

static void knock(fake_t *f, int n) { fake_ev(f, (pn_ev_t){ .type = PN_EV_REJECTED, .u.n = n }); }
PN_TEST(stranger)
{
    fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); screen(f, PN_SCR_OFF); int e = edge(f); const pn_confirm_vm_t *v = &fake_m(f)->confirm;
    knock(f, 1); CHECK_INT(pn_ov(f->c), PN_OV_REJECT); CHECK_INT(f->sv.screen, PN_SCR_ON); CHECK_INT(edge(f), e + 1); CHECK_STR(v->kicker, "有一台新手机想连这台背夹"); CHECK_STR(v->title, "没让它配对"); CHECK_STR(v->hint, ""); CHECK_STR(v->body, "这台背夹绑在 138****6688 的账号上，只接受原来那台 iPhone 15 Pro。要换手机，请在原来的 App 里解绑，或在新手机上用「换手机」。"); CHECK_STR(v->yes.label, "知道了"); CHECK_STR(v->no.label, "");
    const cJSON *j = phone_push(p, "reject_evt", 0); CHECK_INT(pn_jn(j, "n", 0), 1); CHECK(pn_jn(j, "at", 0) > 1795673000);                                     /* 自己的手机上也看得到 */
    knock(f, 2); CHECK_INT(edge(f), e + 1); CHECK_STR(v->hint, "已经试了 2 次"); CHECK_INT(phone_push_n(p, "reject_evt"), 2); CHECK_INT(fake_trace_n(f, PN_T_LINK_REJECT), 2);       /* 只加次数，不再振 */
    CHECK(key(f, true)); CHECK_INT(pn_ov(f->c), PN_OV_NONE); knock(f, 3); CHECK_STR(v->hint, ""); CHECK_INT(edge(f), e + 2); CHECK(key(f, false)); CHECK_INT(pn_ov(f->c), PN_OV_NONE);       /* 看过了，从头数 */
    f->sv.screen = PN_SCR_ON; fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); bd_off(f);
}

/* 陌生手机可能整夜每分钟来试一次：没人理，亮三次就不亮了。不打扰、正忙着别的，也不弹 */
PN_TEST(stranger_all_night)
{
    fake_t *f = bd_on(); bd_owner(f, 0, PN_LINE_BLE); int lit = 0;
    for (int i = 1; i <= 10; i++) { pn_ov_close(f->c); screen(f, PN_SCR_OFF); int w = f->sv.n_wake; knock(f, i); lit += f->sv.n_wake != w; CHECK_INT(pn_ov(f->c) == PN_OV_REJECT, i <= 3); }
    CHECK_INT(lit, 3); screen(f, PN_SCR_ON); knock(f, 11); CHECK_INT(pn_ov(f->c), PN_OV_REJECT); CHECK_STR(fake_m(f)->confirm.hint, "已经试了 11 次"); CHECK(key(f, true));       /* 人拿起来了，再来就说一声 */
    f->sv.set.dnd = true; knock(f, 12); CHECK_INT(pn_ov(f->c), PN_OV_NONE); f->sv.set.dnd = false; f->sv.no_popup = true; knock(f, 13); CHECK_INT(pn_ov(f->c), PN_OV_NONE); f->sv.no_popup = false; f->sv.rec_on = true; knock(f, 14); CHECK_INT(pn_ov(f->c), PN_OV_NONE); f->sv.rec_on = false;
    pn_ov_open(f->c, PN_OV_RIDE); knock(f, 15); CHECK_INT(pn_ov(f->c), PN_OV_RIDE); pn_ov_close(f->c); knock(f, 16); CHECK_INT(pn_ov(f->c), PN_OV_REJECT); CHECK_STR(fake_m(f)->confirm.hint, "已经试了 5 次"); bd_off(f);
    f = bd_on(); knock(f, 1); CHECK_INT(pn_ov(f->c), PN_OV_NONE); bd_off(f);                /* 没主人的时候没有陌生手机 */
}

/* 名字里没有账号、手机名也不许留空括号 */
PN_TEST(stranger_when_names_are_missing)
{
    fake_t *f = bd_on(); phone_t *p = phone_new(f, 0, PN_LINE_BLE); p->name[0] = p->acct[0] = 0; phone_up(p); REQUIRE(phone_pair(p, true, 1)); CHECK_STR(phone_bind(p), "OK"); CHECK_STR(phone_commit(p), "OK"); CHECK_STR(phone_login(p), "ok"); CHECK_STR(pg(f)->body, ""); key(f, true); knock(f, 1); CHECK_HAS(fake_m(f)->confirm.body, "这台背夹绑在你的账号上，只接受原来那台手机。"); bd_off(f);
}

/* ==================== 关机、反复 ==================== */

PN_TEST(power_off_on_any_page)
{
    fake_t *f = bd_on(); phone_t *p = phone_new(f, 0, PN_LINE_BLE); phone_up(p); phone_pair(p, true, -1); CHECK_INT(f->sv.n_keep_on, 1); pn_bus(f->c, PN_BUS_POWER_OFF, 0, NULL); fake_settle(f); CHECK_INT(f->sv.n_keep_on, 0); fake_run(f, 100000); CHECK_INT(st(f), PN_PAIR_PASSKEY); fake_ev(f, (pn_ev_t){ .type = PN_EV_NUMCMP, .u.numcmp = { 0, 7 } }); CHECK(!f->numcmp_ok); CHECK_QUIET(f); bd_off(f);
}

PN_TEST(a_hundred_refusals)
{
    fake_t *f = bd_on(); phone_t *p = phone_new(f, 0, PN_LINE_BLE);
    for (int i = 0; i < 100; i++) { phone_up(p); CHECK(!phone_pair(p, true, i % 3 ? 0 : -1)); if (i % 3 == 0) phone_away(p); CHECK_INT(st(f), PN_PAIR_UNBOUND); CHECK_QUIET(f); if (i % 5 == 0) fake_run(f, 10000); }
    CHECK_INT(f->n_kv, 1); REQUIRE(phone_ready(p)); bd_off(f);
}

PN_MAIN()
