/*
 * test_wipe.c —— 解绑和恢复出厂（docs/02 §5.6，docs/07 第 9 节，docs/06 BIND-15、16、18、19）。
 * 最要紧的一条：不管在哪一刻断电，最后都清得干干净净，结束证明的序号正好加一。
 */
#include "bd.h"

static int st(fake_t *f) { return pg(f)->st; }
#define OK PN_STEP_DONE
#define NOW PN_STEP_NOW
#define TODO PN_STEP_TODO

/* 把这台背夹弄得像有人用过：小文件、子目录、别的小数据 */
static void used(fake_t *f)
{
    char p[40]; const pn_kv_port_t *k = f->port.kv;
    for (int i = 0; i < 11; i++) { PN_FMT(p, "f%02d.bin", i); fake_fs_put(f, PN_VOL_DATA, p, "abc", 3); }
    fake_fs_put(f, PN_VOL_DATA, "st/todo.json", "買牛奶", 9); fake_fs_put(f, PN_VOL_DATA, "crash/old/1.elf", "x", 1); fake_fs_put(f, PN_VOL_DATA, "crash/2.elf", "y", 1);
    k->set(f, "wifi", "家里的网", 12); k->set(f, "set", "1", 1); k->set(f, PN_KV_BOOT_N, "\x05\0\0\0", 4);
}
/* 一点不剩，只留下身份、结束证明、开机序号 */
static void clean(fake_t *f, uint32_t ctr, uint8_t why, const uint8_t bid[16])
{
    CHECK(!pn_wiping(f->c)); CHECK(!pn_bound(f->c)); CHECK_INT(fake_fs_count(f, PN_VOL_DATA, ""), 0); CHECK(!bd_rec(f)); CHECK(!bd_kv(f, PN_KV_WIPE)); CHECK(!bd_kv(f, "wifi")); CHECK(!bd_kv(f, "set")); CHECK(!bd_kv(f, "ltk")); CHECK(bd_kv(f, PN_KV_ID)); CHECK_INT(f->n_kv, 1 + !!bd_kv(f, PN_KV_BOOT_N) + !!bd_end(f));
    CHECK_INT(pn_bind_ctr(f->c), ctr); if (ctr) { REQUIRE(bd_end(f)); CHECK_INT(pn_le_get(bd_end(f)->ctr, 4), ctr); CHECK_INT(bd_end(f)->why, why); } if (bid && ctr) CHECK_MEM(bd_end(f)->bind_id, bid, 16);
    static const uint8_t ZERO[32]; const pn_ident_t *id = pn_ident(f->c); CHECK_MEM(id->bind_key, ZERO, 32); CHECK_MEM(id->bind_id, ZERO, 16); CHECK_STR(id->acct, ""); CHECK_STR(id->phone, ""); CHECK_STR(pn_bind_s(f->c)->b.acct, ""); CHECK_QUIET(f); CHECK_INT(f->adv, PN_ADV_PAIR); CHECK(f->pair_open); CHECK_INT(f->open_files, 0);
}
static bool ended_ok(fake_t *f, const cJSON *e, uint32_t ctr, uint8_t why, const uint8_t bid[16])
{
    uint8_t tail[5] = { why, (uint8_t)ctr, (uint8_t)(ctr >> 8), (uint8_t)(ctr >> 16), (uint8_t)(ctr >> 24) };
    return e && !strcmp(pn_js(e, "why", ""), why == 1 ? "unbind" : "reset") && pn_jn(e, "ctr", 0) == ctr && hex_is(pn_js(e, "bid", pn_js(e, "bind_id", "")), bid, 16) && bd_mac(f, pn_js(e, "mac", ""), "ended", bid, 16, tail, 5);
}

/* ==================== 正常走一遍 ==================== */

PN_TEST(unbind_step_by_step)
{
    fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); uint8_t bid[16]; memcpy(bid, p->bind_id, 16); used(f); f->sv.rec_on = true; f->sv.rec_idle = false; f->sv.playing = true; const pn_pair_vm_t *v = pg(f); g_nbus = 0;
    CHECK_STR(phone_unbind(p), "OK"); CHECK_INT(st(f), PN_PAIR_UNBINDING); CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK_STR(v->kicker, "正在解绑"); CHECK_STR(v->title, "App 发来了解绑命令"); CHECK_STR(v->foot, "清完回到配对模式，别断电"); CHECK_INT(v->steps.n, 4); CHECK_STR(v->steps.s[0].label, "核对解绑命令"); CHECK_STR(v->steps.s[1].label, "停下录音和传输"); CHECK_STR(v->steps.s[2].label, "清除账号和录音"); CHECK_STR(v->steps.s[3].label, "删除蓝牙配对密钥"); CHECK_INT(v->steps.s[0].st, OK); CHECK_INT(v->steps.s[1].st, NOW); CHECK_INT(v->steps.s[2].st, TODO); CHECK(v->busy);
    CHECK_INT(f->sv.n_rec_stop, 1); CHECK_INT(f->sv.rec_why, PNE_REC_END_UNBIND); CHECK_INT(f->sv.n_xfer_stop, 1); CHECK(!f->sv.playing); CHECK_INT(f->sv.n_no_sleep, 1); CHECK_INT(f->sv.n_keep_on, 1);
    int e = f->sv.fx[PN_HAP_EDGE]; CHECK(fake_gesture(f, PN_G_LEFT, 0)); CHECK(fake_gesture(f, PN_G_RIGHT, 0)); CHECK_INT(f->sv.fx[PN_HAP_EDGE], e + 2); CHECK_INT(st(f), PN_PAIR_UNBINDING);       /* 走不开 */
    fake_run(f, 600); CHECK_INT(v->steps.s[1].st, NOW); CHECK(fake_fs_has(f, PN_VOL_DATA, "st/todo.json")); fake_run(f, 200); CHECK_INT(v->steps.s[1].st, OK); CHECK_INT(v->steps.s[2].st, NOW);
    /* 手机收到了结束证明 */
    const phone_push_t *n = phone_push_at(p, "reset_notify", 0); REQUIRE(n); CHECK(n->need_ack); CHECK(ended_ok(f, cJSON_GetObjectItem(n->j, "ended"), 1, 1, bid)); CHECK_INT(bus_n(PN_BUS_WIPE, 0), 1);
    fake_run(f, 700); CHECK_INT(v->steps.s[2].st, OK); CHECK_INT(v->steps.s[3].st, NOW); CHECK_INT(f->n_addr_rotate, 1); CHECK_INT(f->bond_keep[(f->n_bond_clear - 1) % 16], 0xFF); phone_info(p); CHECK(!p->up);
    fake_run(f, 700); CHECK_INT(st(f), PN_PAIR_RESET); CHECK_STR(v->kicker, "已解绑"); CHECK_STR(v->title, "清好了"); CHECK_STR(v->body, "账号、录音和设置都清掉了，可以绑到别的手机上。"); CHECK_STR(v->yes.label, ""); CHECK(!v->busy); fake_run(f, 1200); CHECK_INT(st(f), PN_PAIR_RESET); fake_run(f, 900); CHECK_INT(st(f), PN_PAIR_UNBOUND); CHECK_STR(v->foot, "只有这时候能被添加 · 绑定后不再接受别的手机"); CHECK(bd_kv(f, PN_KV_BOOT_N));
    clean(f, 1, 1, bid); CHECK_INT(bd_end(f)->told, 1); CHECK_INT(f->adv_flags, 1); CHECK_INT(fake_trace_n(f, PN_T_RESET_DONE), 1); CHECK_INT(fake_trace_n(f, PN_T_UNBIND_WIPE), 1);
    phone_up(p); CHECK(ended_ok(f, cJSON_GetObjectItem(phone_info(p), "ended"), 1, 1, bid)); CHECK(!phone_resume(p));       /* 再连上来，读到的也是同一张 */
    /* 有了新主人，旧账就不提了；序号留着，下次接着加 */
    REQUIRE(phone_pair(p, true, 1)); CHECK_STR(phone_bind(p), "OK"); CHECK(cJSON_HasObjectItem(phone_info(p), "ended")); CHECK_STR(phone_commit(p), "OK"); CHECK(!cJSON_HasObjectItem(phone_info(p), "ended")); CHECK_INT(pn_bind_ctr(f->c), 1); fake_reboot(f); CHECK_INT(pn_bind_ctr(f->c), 1); REQUIRE(phone_ready(p)); memcpy(bid, p->bind_id, 16); CHECK_STR(phone_unbind(p), "OK"); phone_run(f, 10000); clean(f, 2, 1, bid); bd_off(f);
}

PN_TEST(factory_reset)
{
    fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); uint8_t bid[16]; memcpy(bid, p->bind_id, 16); used(f); const pn_pair_vm_t *v = pg(f); phone_away(p);
    CHECK_INT(pn_wipe_start(f->c, 0), PN_E_ARG); CHECK_INT(pn_wipe_start(f->c, 3), PN_E_ARG); CHECK_INT(pn_wipe_start(f->c, PNE_ENDED_WHY_RESET), 0); CHECK(pn_wiping(f->c)); CHECK_INT(pn_wipe_start(f->c, PNE_ENDED_WHY_RESET), PN_E_STATE); fake_settle(f);
    CHECK_STR(v->kicker, "正在恢复出厂"); CHECK_STR(v->title, "正在清掉这台背夹上的内容"); CHECK_INT(v->steps.n, 3); CHECK_STR(v->steps.s[0].label, "停下录音和传输"); CHECK_INT(v->steps.s[0].st, NOW); CHECK_INT(v->steps.s[2].st, TODO);
    fake_run(f, 2500); CHECK_INT(st(f), PN_PAIR_RESET); CHECK_STR(v->kicker, "已恢复出厂"); CHECK_STR(v->body, "本机的绑定清掉了，云端还登记着 138****6688。原账号可以直接重新添加；给别人用，要先在 App 里释放。"); fake_run(f, 4300); CHECK_INT(st(f), PN_PAIR_UNBOUND); CHECK_STR(v->foot, "刚恢复出厂：原账号可以直接重新添加，别的账号要等原账号释放"); clean(f, 1, 2, bid);
    CHECK_INT(bd_end(f)->told, 0); CHECK_INT(f->adv_flags, 1 | 4);                        /* 手机不在，没听到：广播里带一位，App 一扫到就知道 */
    phone_up(p); CHECK(ended_ok(f, cJSON_GetObjectItem(phone_info(p), "ended"), 1, 2, bid)); fake_reboot(f); CHECK_INT(f->adv_flags, 1 | 4); CHECK_STR(pg(f)->foot, "刚恢复出厂：原账号可以直接重新添加，别的账号要等原账号释放"); p->bound = p->bonded = false; REQUIRE(phone_ready(p)); CHECK_INT(f->adv_flags, 2); bd_off(f);
    /* 从来没绑过：没有结束证明可写，话也不一样 */
    f = bd_on(); used(f); pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_run(f, 2500); CHECK_STR(pg(f)->body, "这台背夹上的内容都清掉了。"); fake_run(f, 8000); CHECK(!bd_end(f)); clean(f, 0, 0, NULL); CHECK_STR(pg(f)->foot, "只有这时候能被添加 · 绑定后不再接受别的手机"); bd_off(f);
    /* 还没提交就恢复出厂：手机手里有这次的编号，照样给它一张证明 */
    f = bd_on(); p = bd_enc(f, 0, PN_LINE_BLE); CHECK_STR(phone_bind(p), "OK"); pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_run(f, 10000); clean(f, 1, 2, p->bind_id); bd_off(f);
}

/* 解绑命令在云端等了很久，背夹才连上（docs/06 BIND-16） */
PN_TEST(unbound_in_the_cloud_long_ago)
{
    fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); pn_token_t t; phone_token(p, PN_TOK_UNBIND, &t); phone_away(p); phone_run(f, 3600000); CHECK(pn_bound(f->c)); phone_up(p); phone_resume(p); CHECK_STR(phone_cmd_with(p, &t, false), "OK"); CHECK_INT(st(f), PN_PAIR_PENDING); CHECK_STR(pg(f)->kicker, "云端已解绑"); CHECK_STR(pg(f)->title, "这台背夹在 App 里已经解绑了"); CHECK_STR(pg(f)->body, "正在清除这台背夹上的绑定…"); CHECK(pn_wiping(f->c));
    fake_run(f, 1500); CHECK_INT(st(f), PN_PAIR_PENDING); fake_run(f, 200); CHECK_INT(st(f), PN_PAIR_UNBINDING); fake_run(f, 10000); clean(f, 1, 1, t.bind_id); bd_off(f);
    /* 那 1.6 秒里断电：手机已经听到 OK 了，开机必须接着清 */
    f = bd_on(); p = bd_owner(f, 0, PN_LINE_BLE); phone_token(p, PN_TOK_UNBIND, &t); phone_run(f, 200000); CHECK_STR(phone_cmd_with(p, &t, false), "OK"); fake_power_cut(f, FAKE_CUT_SYNCED); CHECK(pn_wiping(f->c)); CHECK_INT(st(f), PN_PAIR_UNBINDING); fake_run(f, 10000); clean(f, 1, 1, t.bind_id); bd_off(f);
}

/* 回完 OK 才清：OK 堵在队列里也不能一直等 */
PN_TEST(ok_first_then_wipe)
{
    fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); f->room = 0; CHECK_STR(phone_unbind(p), ""); CHECK(pn_wiping(f->c)); fake_run(f, 10000); clean(f, 1, 1, NULL); bd_off(f);
    f = bd_on(); p = bd_owner(f, 0, PN_LINE_BLE); g_nbus = 0; CHECK_STR(phone_unbind(p), "OK"); CHECK_INT(bus_n(PN_BUS_WIPE, 0), 0); phone_away(p); fake_run(f, 10000); clean(f, 1, 1, NULL); bd_off(f);       /* 听完就断开的 */
}

/* ==================== 等别人 ==================== */

PN_TEST(waits_for_the_recorder_and_the_others)
{
    fake_t *f = bd_on(); bd_owner(f, 0, PN_LINE_BLE); used(f); f->sv.rec_idle = false; pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_run(f, 5000); CHECK_INT(pg(f)->steps.s[0].st, NOW); CHECK(!bus_n(PN_BUS_WIPE, 0)); f->sv.n_settling = 1; f->sv.rec_idle = true; fake_run(f, 1500); CHECK_INT(bus_n(PN_BUS_WIPE, 0), 1);
    fake_run(f, 30000); CHECK(pn_wiping(f->c)); CHECK(fake_fs_has(f, PN_VOL_DATA, "st/todo.json")); CHECK_INT(f->n_addr_rotate, 0); f->sv.n_settling = 0; fake_run(f, 10000); clean(f, 1, 2, NULL); bd_off(f);       /* 有人说「我还没清完」：等它 */
    /* 一直不松手：10 秒、60 秒，然后往下走 */
    f = bd_on(); bd_owner(f, 0, PN_LINE_BLE); used(f); f->sv.rec_idle = false; f->sv.n_settling = 1; pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_run(f, 10600); CHECK_INT(bus_n(PN_BUS_WIPE, 0), 1); fake_run(f, 55000); CHECK(pn_wiping(f->c)); fake_run(f, 20000); f->sv.n_settling = 0; clean(f, 1, 2, NULL); CHECK(f->n_err > 0); bd_off(f);
}

PN_TEST(phone_slow_to_answer)
{
    fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); p->ack = false; pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_run(f, 900); CHECK_INT(bus_n(PN_BUS_WIPE, 0), 0); CHECK_INT(phone_push_n(p, "reset_notify"), 1); fake_run(f, 900); CHECK_INT(bus_n(PN_BUS_WIPE, 0), 1); fake_run(f, 10000); clean(f, 1, 2, NULL); CHECK_INT(bd_end(f)->told, 0); CHECK_INT(phone_push_n(p, "reset_notify"), 1); bd_off(f);       /* 最多等 1 秒 */
}

/* 清的时候，外面来的都不许进 */
PN_TEST(closed_while_wiping)
{
    fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE), *x = phone_new(f, 1, PN_LINE_BLE); f->sv.n_settling = 1; pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_settle(f); CHECK(!pn_bound(f->c)); CHECK_STR(pn_js(phone_info(p), "st", ""), "unbinding"); CHECK(cJSON_HasObjectItem(phone_info(p), "bid")); CHECK_STR(pn_js(phone_state(p), "st", ""), "unbinding"); fake_run(f, 3000);
    CHECK_STR(phone_login(p), "not_bound"); CHECK_STR(phone_bind(p), "BUSY_BOUND"); CHECK_STR(phone_commit(p), "NOT_BOUND"); CHECK_STR(phone_unbind(p), "NOT_BOUND"); phone_up(x); fake_ev(f, (pn_ev_t){ .type = PN_EV_NUMCMP, .u.numcmp = { 1, 123456 } }); CHECK(!f->numcmp_ok); CHECK_INT(f->numcmp_conn, 1); CHECK_INT(st(f), PN_PAIR_UNBINDING); CHECK_INT(f->adv, PN_ADV_OFF); CHECK(!f->pair_open);
    pn_bus(f->c, PN_BUS_SCREEN, PN_SCR_ON, NULL); fake_settle(f); CHECK(!f->pair_open);                                                /* 点亮屏幕也不许把配对打开 */
    f->sv.n_settling = 0; fake_run(f, 10000); clean(f, 1, 2, NULL); phone_info(x); CHECK(!x->up); bd_off(f);
}

/* ==================== 写不进、删不掉 ==================== */

PN_TEST(storage_trouble)
{
    for (int n = 1; n <= 3; n++) {                                                          /* 试三次之内好了的，一点不差 */
        fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); uint8_t bid[16]; memcpy(bid, p->bind_id, 16); used(f); f->kv_fail = n; CHECK_INT(pn_wipe_start(f->c, PNE_ENDED_WHY_RESET), 0); fake_run(f, 15000); clean(f, 1, 2, bid); bd_off(f);
        f = bd_on(); p = bd_owner(f, 0, PN_LINE_BLE); used(f); fake_fs_fail(f, PN_VOL_DATA, FK_UNLINK, 2, n, PN_E_IO, false); pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_run(f, 15000); clean(f, 1, 2, p->bind_id); bd_off(f);
    }
    /* 一直写不进、删不掉：照样走到底，不把人卡在半路；记下没成 */
    fake_t *f = bd_on(); bd_owner(f, 0, PN_LINE_BLE); used(f); fake_fs_fail(f, PN_VOL_DATA, FK_UNLINK, 0, 100000, PN_E_IO, false); f->sv.n_trace = 0; pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_run(f, 20000); CHECK(!pn_wiping(f->c)); CHECK(!pn_bound(f->c)); CHECK(!bd_rec(f)); CHECK(!bd_kv(f, "wifi")); CHECK_INT(st(f), PN_PAIR_UNBOUND); bool bad = false; for (int i = 0; i < f->sv.n_trace; i++) if (f->sv.trace[i].code == PN_T_RESET_WIPE) bad = !f->sv.trace[i].ok; CHECK(bad); bd_off(f);
    f = bd_on(); bd_owner(f, 0, PN_LINE_BLE); used(f); f->kv_fail = 100000; pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_run(f, 30000); CHECK(!pn_wiping(f->c)); CHECK(!pn_bound(f->c)); CHECK_INT(fake_fs_count(f, PN_VOL_DATA, ""), 0); CHECK(!bd_rec(f)); CHECK_QUIET(f); bd_off(f);
    /* 线程忙着、卡住：等它 */
    f = bd_on(); bd_owner(f, 0, PN_LINE_BLE); used(f); f->lane[PN_LANE_DATA].again = 5; pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_run(f, 900); f->lane[PN_LANE_DATA].again = 5; fake_run(f, 2000); f->lane[PN_LANE_DATA].hold = true; fake_run(f, 30000); f->lane[PN_LANE_DATA].hold = false; fake_run(f, 10000); clean(f, 1, 2, NULL); bd_off(f);
}

/* ==================== 断电 ==================== */

/* 第 at 件活：before = 还没动手就断，否则刚做完、还没来得及报告就断。后面的活一件都不做 */
static int (*g_submit)(void *, pn_lane_t, void (*)(void *), void (*)(void *), void *); static int g_at, g_n; static bool g_before, g_dead;
static int my_submit(void *ctx, pn_lane_t l, void (*work)(void *), void (*done)(void *), void *arg)
{
    fake_t *f = ctx;
    if (g_dead) return PN_OK;
    if (!g_at || ++g_n != g_at) return g_submit(ctx, l, work, done, arg);
    if (!g_before) { int was = f->cur_lane; f->cur_lane = l; work(arg); f->cur_lane = was; }
    g_dead = true;
    return PN_OK;
}
static fake_t *rigged(phone_t **p) { fake_t *f = fake_new(NULL); g_submit = f->port.submit; f->port.submit = my_submit; g_at = g_n = 0; g_dead = false; bd_boot(f); *p = bd_owner(f, 0, PN_LINE_BLE); used(f); return f; }

PN_TEST(cut_at_every_write)
{
    int covered = 0, last = 0;
    for (int unbind = 0; unbind < 2; unbind++) for (int before = 0; before < 2; before++) for (int at = 1; at < 100; at++) {
        phone_t *p; fake_t *f = rigged(&p); uint8_t bid[16]; memcpy(bid, p->bind_id, 16); g_at = at; g_n = 0; g_before = before; bool heard = false;
        if (unbind) heard = !strcmp(phone_unbind(p), "OK"); else { pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_settle(f); }
        for (int i = 0; i < 200 && !g_dead; i++) fake_run(f, 50);
        if (!g_dead) { clean(f, 1, unbind ? 1 : 2, bid); bd_off(f); CHECK(at > 5); break; }       /* 一共就这么多件活，都断过一次了 */
        g_at = 0; g_dead = false; fake_power_cut(f, at % 2 ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); covered++;
        if (pn_bound(f->c)) {                                                                /* 第一笔「要清空」都没记下就断了：当没按过。手机也没听到 OK，两边说法一致 */
            CHECK(at < 1 + unbind || (at == 1 + unbind && before)); CHECK(!heard); CHECK_INT(pn_bind_ctr(f->c), 0); CHECK(fake_fs_has(f, PN_VOL_DATA, "st/todo.json")); REQUIRE(phone_ready(p)); bd_off(f); continue;
        }
        if (!pn_wiping(f->c)) { clean(f, 1, unbind ? 1 : 2, bid); last++; }          /* 开机后没事可接着做了：那就必须已经干净 */
        fake_run(f, 20000); clean(f, 1, unbind ? 1 : 2, bid);
        phone_up(p); CHECK(ended_ok(f, cJSON_GetObjectItem(phone_info(p), "ended"), 1, unbind ? 1 : 2, bid)); p->bound = false; REQUIRE(phone_ready(p)); bd_off(f);       /* 拿到证明，再绑也没问题 */
    }
    CHECK(covered > 25); CHECK_INT(last, 2);                                                  /* 只有最后一件（删掉进度记录）做完才断的，开机后没事可做 */
}

/* 每隔 40 毫秒断一次，从按下一直断到清完 */
PN_TEST(cut_at_any_moment)
{
    for (int how = 0; how < 2; how++) for (int ms = 0; ms < 3200; ms += 40) {
        fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); uint8_t bid[16]; memcpy(bid, p->bind_id, 16); used(f); CHECK_STR(phone_unbind(p), "OK"); fake_run(f, ms); fake_power_cut(f, how ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); CHECK(!pn_bound(f->c)); fake_run(f, 20000); clean(f, 1, 1, bid); bd_off(f);
    }
}

/* 清一步断一次 */
PN_TEST(cut_again_and_again)
{
    for (int gap = 30; gap < 1500; gap += 130) {
        fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); uint8_t bid[16]; memcpy(bid, p->bind_id, 16); used(f); pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_settle(f); int cuts = 0; f->sv.n_trace = 0;
        for (; cuts < 12 && pn_wiping(f->c); cuts++) { fake_run(f, gap); if (pn_wiping(f->c)) fake_power_cut(f, cuts % 2 ? FAKE_CUT_TORN : FAKE_CUT_SYNCED); }
        CHECK_STR(pg(f)->kicker, pn_wiping(f->c) ? "正在恢复出厂" : pg(f)->kicker); fake_run(f, 20000); clean(f, 1, 2, bid); bd_off(f);
    }
}

/* 接着清的时候，屏上直接从那一步画起；埋点里记着续过几次 */
PN_TEST(resumes_on_the_right_row)
{
    fake_t *f = bd_on(); bd_owner(f, 0, PN_LINE_BLE); used(f); f->sv.n_settling = 1; pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_run(f, 2000); CHECK_INT(pg(f)->steps.s[1].st, NOW); f->sv.n_trace = 0; fake_power_cut(f, FAKE_CUT_SYNCED); CHECK(pn_wiping(f->c)); CHECK_INT(pn_page(f->c), PN_PG_PAIR); CHECK_INT(pg(f)->steps.s[0].st, OK); CHECK_INT(pg(f)->steps.s[1].st, NOW); CHECK(!f->pair_open); CHECK_INT(f->adv, PN_ADV_OFF); fake_run(f, 10000);
    int cuts = -1; for (int i = 0; i < f->sv.n_trace; i++) if (f->sv.trace[i].code == PN_T_RESET_WIPE) cuts = f->sv.trace[i].b; CHECK_INT(cuts, 1); clean(f, 1, 2, NULL); bd_off(f);
}

/* 正在清，人又关机：停在这一步，下次开机接着 */
PN_TEST(power_off_while_wiping)
{
    for (int ms = 0; ms < 2600; ms += 130) {
        fake_t *f = bd_on(); phone_t *p = bd_owner(f, 0, PN_LINE_BLE); uint8_t bid[16]; memcpy(bid, p->bind_id, 16); used(f); pn_wipe_start(f->c, PNE_ENDED_WHY_RESET); fake_run(f, ms); pn_bus(f->c, PN_BUS_POWER_OFF, 0, NULL); fake_run(f, 8000); CHECK_INT(f->sv.n_settling, 0); fake_reboot(f); fake_run(f, 20000); clean(f, 1, 2, bid); bd_off(f);
    }
}

/* 记录坏了：不许当成「清到第 200 步」 */
PN_TEST(damaged_progress)
{
    fake_t *f = bd_on(); bd_owner(f, 0, PN_LINE_BLE); f->port.kv->set(f, PN_KV_WIPE, "\x01\xC8 12345678901234567890123", 25); fake_reboot(f); CHECK(!pn_wiping(f->c)); CHECK(pn_bound(f->c)); f->port.kv->set(f, PN_KV_WIPE, "\x01\x02", 2); fake_reboot(f); CHECK(!pn_wiping(f->c)); CHECK(pn_bound(f->c)); bd_off(f);
}

PN_MAIN()
