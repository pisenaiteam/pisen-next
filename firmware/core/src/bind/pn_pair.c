/*
 * pn_pair.c —— 配对页（11 个状态）和「拒绝陌生手机」弹层。画面照调研 01 第 1.4.3、1.4.23、3.1 节。
 *
 *   配对模式 → 有手机在连 → 比数字 → 核对、绑定 → 允许通知 → 测试通知 → 绑好了
 *                                └ 不一样、超时、断线：回配对模式；绑不上：说一句为什么，再回去
 *   换手机走同一条路，只是从「比数字」开始（docs/06 BIND-11）。解绑和恢复出厂也在这一页上走完。
 *
 * 原型里没画的几支都有出口：每个会「等」的状态都有时限，到点一定离开，不会把人卡在这一页。
 */
#include "pn_bind_i.h"
#include <string.h>

#define PN_TAG "pair"
/* 没写出处的都没有规格，待样机定 */
#define FOUND_MS    30000           /* 有手机连上，一直没配对：当它不配了 */
#define NUM_MS      35000           /* C6 自己满 30 秒就报没成（docs/02 §9 同样 30 秒），这里只兜底 */
#define VERIFY_MS   60000           /* 比完数字到绑定办完。中间手机还要告诉云端一声 */
#define WHO_MS      5000            /* 绑好以后等手机开场，才知道是不是 iPhone */
#define ANCS_MS     45000           /* 等用户在 iPhone 上点「允许」 */
#define TEST_MS     10000           /* 等测试通知 */
#define GOT_MS      2000            /* 「收到了」停多久，调研 01 §3.1 */
#define DONE_MS     30000           /* 「绑好了」没人按，多久自己走。停在这一页时别的提醒弹不出来 */
#define FAIL_MS     4000
#define RESET_MS    4200            /* 「已恢复出厂」停多久，调研 01 §3.1 */
#define CLEAN_MS    2000            /* 「已解绑 · 清好了」停多久 */
#define REJECT_LITS 3               /* 没人理的时候，为陌生手机亮屏最多几次：它可能整夜每分钟来试一次 */
#define NOBODY      0xFF

#define S pn_bind_t *s = pn_bind_s(c); pn_pair_t *p = &s->pair

/* ==================== 换状态 ==================== */

static void on_screen(pn_core_t *c, pn_pair_t *p, bool on) { if (on != p->lit) { p->lit = on; pn_keep_on(c, "pair", on); } }

static void go(pn_core_t *c, uint8_t st, uint32_t ms, pn_timer_fn fn)
{
    S;
    p->st = st;
    if (fn) pn_timer_start(c, &p->t, ms, fn, NULL); else pn_timer_stop(c, &p->t);
    /* 有事在办的时候屏不灭。配对模式、有手机在连、绑好了：照常熄 */
    on_screen(c, p, st != PN_PAIR_UNBOUND && st != PN_PAIR_FOUND && st != PN_PAIR_DONE);
    pn_touch_page(c, PN_PG_PAIR);
}

void pn_pair_show(pn_core_t *c) { pn_go(c, PN_PG_PAIR, NULL); pn_wake(c, "pair"); }

/* 回到没事的样子。绑着的时候（换手机没换成）这一页没东西可看，回主页 */
static void idle(pn_core_t *c, void *arg)
{
    S;
    memset(p->acct, 0, sizeof p->acct);
    p->conn = NOBODY; p->how = 0; p->step = 0; p->code = 0; p->why = NULL;
    p->mine = p->no_ancs = p->got = false;
    go(c, PN_PAIR_UNBOUND, 0, NULL);
    if (pn_bound(c) && pn_page(c) == PN_PG_PAIR) pn_home(c, PN_SHEET_MID);
}

static void leave(pn_core_t *c, void *arg) { idle(c, NULL); pn_pair_done(c); }
/* 引导中不替人往下走：下一步要他自己按着 AI 键学 */
static void done(pn_core_t *c, void *arg) { go(c, PN_PAIR_DONE, DONE_MS, pn_onboarding(c) ? NULL : leave); }

static void fail(pn_core_t *c, const char *why)
{
    S;
    p->why = why;
    pn_fx(c, PN_HAP_EDGE);
    go(c, PN_PAIR_FAILED, FAIL_MS, idle);
}
static void no_reply(pn_core_t *c, void *arg) { pn_trace(c, PN_T_BIND_VERIFY, false, PN_TW_BIND_NO_REPLY, 0); fail(c, "手机没有回应，在手机上重新添加"); }

/* ==================== 配对 ==================== */

void pn_pair_up(pn_core_t *c, uint8_t conn)
{
    S; uint8_t line = pn_conn(c, conn)->line;
    if (pn_bound(c) || pn_wiping(c) || p->st != PN_PAIR_UNBOUND || (line != PN_LINE_BLE && line != PN_LINE_TCP)) return;
    p->conn = conn;
    go(c, PN_PAIR_FOUND, FOUND_MS, idle);
}

void pn_pair_down(pn_core_t *c, uint8_t conn)
{
    S;
    if (conn != p->conn) return;
    if (p->st == PN_PAIR_PASSKEY || (p->st == PN_PAIR_VERIFY && p->step < 3)) {
        pn_trace(c, PN_T_BIND_VERIFY, false, PN_TW_BIND_LINK_LOST, 0);
        pn_fx(c, PN_HAP_EDGE);
    } else if (p->st != PN_PAIR_FOUND) return;              /* 已经绑好了：照常往下走，该等的各有时限 */
    idle(c, NULL);
}

void pn_pair_num(pn_core_t *c, uint8_t conn, uint32_t code)
{
    S; const pn_bc_t *k = &s->cn[PN_MIN(conn, PN_MAX_CONN - 1)];
    bool swap = pn_swap_open(c, k), other = conn != p->conn && (p->st == PN_PAIR_PASSKEY || p->st == PN_PAIR_VERIFY);
    /* 正在清空；绑着又没开换手机的窗口；另一台正比着数字。屏上只有一组数，混了就会按错 */
    if (pn_wiping(c) || s->off || (pn_bound(c) && !swap) || other) { pn_conn_numcmp(c, conn, false); return; }
    p->conn = conn; p->how = swap ? k->swap : PN_TOK_BIND; p->step = 0;
    p->code = code; p->mine = false;
    go(c, PN_PAIR_PASSKEY, NUM_MS, idle);
    pn_fx(c, PN_HAP_SOFT);
    pn_pair_show(c);
    pn_trace(c, PN_T_BIND_NUM, true, 0, 0);
}

void pn_pair_enc(pn_core_t *c, uint8_t conn)
{
    S;
    if (p->st != PN_PAIR_PASSKEY || conn != p->conn) return;        /* 拿旧配对连回来的，不算在绑定 */
    p->step = 1;
    go(c, PN_PAIR_VERIFY, VERIFY_MS, no_reply);
}

void pn_pair_end(pn_core_t *c, uint8_t conn)
{
    S;
    if (p->st != PN_PAIR_PASSKEY || conn != p->conn) return;
    pn_trace(c, PN_T_BIND_VERIFY, false, p->mine ? PN_TW_BIND_USER_NO : PN_TW_BIND_PAIR_TIMEOUT, 0);
    pn_fx(c, PN_HAP_EDGE);
    idle(c, NULL);
}

void pn_pair_check(pn_core_t *c, uint8_t conn, uint8_t how)
{
    S;
    p->conn = conn; p->how = how; p->step = 1;
    go(c, PN_PAIR_VERIFY, VERIFY_MS, no_reply);
    pn_pair_show(c);
}

void pn_pair_kept(pn_core_t *c, uint8_t conn)
{
    S;
    if (conn != p->conn || p->st != PN_PAIR_VERIFY) return;
    p->step = 2;
    go(c, PN_PAIR_VERIFY, VERIFY_MS, no_reply);
}

void pn_pair_fail(pn_core_t *c, uint8_t conn, const char *code)
{
    static const struct { const char *code, *say; } W[] = {
        { "TOKEN_EXPIRED", "超过 5 分钟了，在手机上重新添加" }, { "TOKEN_REPLAY", "这次添加过期了，在手机上重新添加" },
        { "SIG_BAD", "账号没核对上，在手机上重新添加" }, { "LOW_BATT", "电量太低，先充电再绑定" }, { "STORE_FAIL", "背夹没存下来，在手机上重新添加" },
    };
    S; bool late = p->conn == NOBODY && !pn_bound(c);       /* 这一页等不及已经收了，它才来：照样说一句为什么 */
    if ((conn != p->conn && !late) || pn_wiping(c) || (p->st != PN_PAIR_VERIFY && p->st != PN_PAIR_FOUND && p->st != PN_PAIR_UNBOUND)) return;
    const char *say = "在手机上重新添加一次";
    for (size_t i = 0; i < PN_ARRAY_LEN(W); i++) if (!strcmp(W[i].code, code)) say = W[i].say;
    fail(c, say);
}

/* ==================== 绑好以后：等 iPhone 允许通知 ==================== */

static void test(pn_core_t *c) { S; p->got = false; go(c, PN_PAIR_TEST, TEST_MS, done); }
static void refused(pn_core_t *c, void *arg) { S; p->no_ancs = true; done(c, NULL); }

/* 手机开场了，知道是什么手机了。安卓不走这两步 */
static void who(pn_core_t *c)
{
    S;
    if (p->st != PN_PAIR_VERIFY || p->step < 3) return;
    if (pn_link_platform(c) != PNE_PLATFORM_IOS || !pn_has(c, PN_CAP_ANCS)) { done(c, NULL); return; }
    if (s->ancs == PN_ANCS_READY) test(c);
    else if (s->ancs == PN_ANCS_DENIED) refused(c, NULL);
    else go(c, PN_PAIR_ANCS, ANCS_MS, refused);
}

void pn_pair_ok(pn_core_t *c, uint8_t conn, uint8_t how)
{
    S;
    if (how == PN_TOK_REKEY && p->st != PN_PAIR_VERIFY) return;     /* 连着的时候悄悄换了把钥匙，不用惊动人 */
    p->conn = conn; p->how = how; p->step = 3;
    pn_fx(c, PN_HAP_DONE);
    if (conn == NOBODY) done(c, NULL); else go(c, PN_PAIR_VERIFY, WHO_MS, done);
    pn_pair_show(c);
}

void pn_pair_ancs(pn_core_t *c, int st)
{
    S;
    if (p->st == PN_PAIR_ANCS && st == PN_ANCS_READY) test(c);
    else if (p->st == PN_PAIR_ANCS && st == PN_ANCS_DENIED) refused(c, NULL);
    else if (p->st == PN_PAIR_DONE && st == PN_ANCS_READY) { p->no_ancs = false; pn_touch_page(c, PN_PG_PAIR); }     /* 点晚了，也算允许 */
}

void pn_pair_notif(pn_core_t *c)
{
    S;
    if (p->st != PN_PAIR_TEST || p->got) return;
    p->got = true;
    pn_fx(c, PN_HAP_SOFT);
    go(c, PN_PAIR_TEST, GOT_MS, done);
}

/* ==================== 解绑、恢复出厂 ==================== */

void pn_pair_asked(pn_core_t *c) { go(c, PN_PAIR_PENDING, 0, NULL); pn_pair_show(c); }

static void cleaned(pn_core_t *c, void *arg) { idle(c, NULL); }

void pn_pair_wipe(pn_core_t *c, uint8_t why, pn_wstep_t step)
{
    S; bool unbind = why == PNE_ENDED_WHY_UNBIND;
    if (step == PN_WS_STOP) PN_COPY(p->acct, s->id.bound ? s->id.acct : "");    /* 马上就要抹掉了，最后那一屏还要用一次 */
    p->how = why; p->step = step; p->conn = NOBODY; p->why = NULL;
    if (step != PN_WS_END) { go(c, PN_PAIR_UNBINDING, 0, NULL); pn_pair_show(c); return; }
    pn_fx(c, PN_HAP_DONE);
    go(c, PN_PAIR_RESET, unbind ? CLEAN_MS : RESET_MS, cleaned);
    pn_pair_show(c);
}

/* ==================== 陌生手机 ==================== */

void pn_pair_reject(pn_core_t *c)
{
    S; bool open = pn_ov(c) == PN_OV_REJECT, lit = pn_screen(c) == PN_SCR_ON || pn_screen(c) == PN_SCR_DIM;
    if (!pn_bound(c)) return;
    if (p->rejects < UINT16_MAX) p->rejects++;
    if (open) { pn_touch_ov(c, PN_OV_REJECT); return; }
    /* 不抢别的弹层：用户可能正在挑车、正在说话 */
    if (pn_quiet(c) || !pn_can_popup(c) || pn_ov(c) || (!lit && p->rejects > REJECT_LITS)) return;
    pn_ov_open(c, PN_OV_REJECT);
    pn_wake(c, "reject");
    if (p->rejects == 1) pn_fx(c, PN_HAP_EDGE);             /* 只振第一次，后面只加次数（docs/06 BIND-10） */
}

/* ==================== 按键 ==================== */

static bool reject_key(pn_core_t *c, pn_gesture_t g)
{
    S;
    if (g != PN_G_LEFT && g != PN_G_RIGHT) return false;
    p->rejects = 0;                                         /* 看到了，下次从头数 */
    pn_ov_close(c);
    return true;
}

/* 「不一样」。按过「一样」又反悔的也算：数字对不上还按错了，这台手机就不能放进来 */
static void differ(pn_core_t *c)
{
    S; uint8_t conn = p->conn;
    if (p->mine) pn_conn_close(c, conn, "按过一样又反悔了"); else pn_conn_numcmp(c, conn, false);
    pn_trace(c, PN_T_BIND_VERIFY, false, PN_TW_BIND_USER_NO, 0);
    pn_fx(c, PN_HAP_EDGE);
    idle(c, NULL);
}

bool pn_pair_key(pn_core_t *c, pn_gesture_t g)
{
    S; bool left = g == PN_G_LEFT;
    if (pn_ov(c)) return pn_ov(c) == PN_OV_REJECT && reject_key(c, g);
    if (!left && g != PN_G_RIGHT) return false;
    switch (p->st) {
    case PN_PAIR_PASSKEY:
        if (!left) { differ(c); return true; }
        if (p->mine) return false;
        p->mine = true;
        pn_conn_numcmp(c, p->conn, true);
        pn_touch_page(c, PN_PG_PAIR);
        return true;
    case PN_PAIR_ANCS: if (left) return false; refused(c, NULL); return true;
    case PN_PAIR_TEST: if (left) return false; done(c, NULL); return true;
    case PN_PAIR_DONE: leave(c, NULL); return true;
    case PN_PAIR_FAILED: idle(c, NULL); return true;
    case PN_PAIR_UNBOUND: case PN_PAIR_FOUND: return false;         /* 右键：引导里退回上一步，别处到底了 */
    default: pn_fx(c, PN_HAP_EDGE); return true;                    /* 正在办，按什么都不能离开 */
    }
}

bool pn_pair_intent(pn_core_t *c, const pn_intent_t *in)
{
    if (in->type != PN_IN_SECONDARY || pn_ov(c) || pn_page(c) != PN_PG_PAIR) return false;
    pn_pair_key(c, PN_G_RIGHT);                             /* 次钮在这一页上都是「不一样」「先跳过」，和右键一个意思 */
    return true;
}

void pn_pair_bus(pn_core_t *c, const pn_bus_t *b)
{
    S;
    if (b->id == PN_BUS_SESSION && b->n) who(c);
    else if (b->id == PN_BUS_PAGE && b->n != PN_PG_PAIR && p->st == PN_PAIR_DONE) idle(c, NULL);      /* 来电把这一页顶掉了，不用再回来 */
    else if (b->id == PN_BUS_POWER_OFF) { pn_timer_stop(c, &p->t); on_screen(c, p, false); }
}

/* ==================== 画面 ==================== */

static void btn(pn_btn_vm_t *b, const char *label, bool on) { PN_COPY(b->label, label); b->on = on; }

/* 三步、四步的勾：now 之前的都办完了，now 正在办 */
static void steps(pn_steps_vm_t *v, const char *const *t, int n, int now)
{
    v->n = (uint8_t)n;
    for (int i = 0; i < n; i++) { PN_COPY(v->s[i].label, t[i]); v->s[i].st = i < now ? PN_STEP_DONE : i == now ? PN_STEP_NOW : PN_STEP_TODO; }
}

static void fill_unbound(pn_core_t *c, pn_bind_t *s, pn_pair_vm_t *v)
{
    v->icon = PN_IC_BT;
    PN_COPY(v->kicker, "配对模式");
    PN_COPY(v->title, "在手机上打开 PISEN App 点「添加设备」");
    PN_COPY(v->body, "包装盒上印着同一个码，扫一下不会认错");
    PN_COPY(v->foot, pn_bind_weak(c) ? "电量太低，先充电再绑定"
                   : s->ended.why == PNE_ENDED_WHY_RESET ? "刚恢复出厂：原账号可以直接重新添加，别的账号要等原账号释放"
                   : "只有这时候能被添加 · 绑定后不再接受别的手机");
    PN_COPY(v->qr, s->id.device_id);
}

static void fill_passkey(const pn_pair_t *p, pn_pair_vm_t *v)
{
    v->icon = PN_IC_LINK;
    PN_COPY(v->kicker, "蓝牙配对");
    PN_COPY(v->title, "和手机上显示的一样吗？");
    PN_COPY(v->body, p->mine ? "背夹这边已确认，等你在手机上点「配对」" : "手机上也会弹出这 6 位数");
    PN_FMT(v->code, "%06u", (unsigned)(p->code % 1000000));
    v->code_ok_here = p->mine; v->busy = p->mine;
    if (!p->mine) btn(&v->yes, "一样", true);
    btn(&v->no, "不一样", true);
}

static void fill_verify(const pn_pair_t *p, pn_pair_vm_t *v)
{
    static const char *const T[] = { "安全连接", "核对你的账号", "绑到你的账号" };
    v->icon = PN_IC_LOCK;
    PN_COPY(v->kicker, p->how == PN_TOK_BIND ? "正在绑定" : "正在换手机");
    PN_COPY(v->title, "核对你的账号");
    PN_COPY(v->foot, "这次添加 5 分钟内有效，过期要重新添加");
    steps(&v->steps, T, 3, p->step);
    v->busy = p->step < 3;
}

static void fill_done(pn_core_t *c, const pn_bind_t *s, const pn_pair_t *p, pn_pair_vm_t *v)
{
    v->icon = PN_IC_OK;
    PN_COPY(v->title, p->how == PN_TOK_BIND ? "绑好了" : p->how == PN_TOK_SWAP ? "换好了" : "重新连上了");
    PN_FMT(v->body, "%s%s%s", s->id.acct, s->id.acct[0] && s->id.phone[0] ? " · " : "", s->id.phone);
    if (p->no_ancs) PN_COPY(v->foot, "通知没允许，之后可以在设置里打开");
    btn(&v->yes, pn_onboarding(c) ? "下一步：认识按键" : "回到主页", true);
}

static void fill_wipe(const pn_pair_t *p, pn_pair_vm_t *v)
{
    static const char *const T[] = { "核对解绑命令", "停下录音和传输", "清除账号和录音", "删除蓝牙配对密钥" };
    bool unbind = p->how == PNE_ENDED_WHY_UNBIND;
    v->icon = PN_IC_RESET;
    PN_COPY(v->kicker, unbind ? "正在解绑" : "正在恢复出厂");
    PN_COPY(v->title, unbind ? "App 发来了解绑命令" : "正在清掉这台背夹上的内容");
    PN_COPY(v->foot, "清完回到配对模式，别断电");
    if (unbind) steps(&v->steps, T, 4, p->step); else steps(&v->steps, T + 1, 3, p->step - 1);
    v->busy = true;
}

static void fill_clean(const pn_bind_t *s, const pn_pair_t *p, pn_pair_vm_t *v)
{
    v->icon = PN_IC_OK;
    PN_COPY(v->title, "清好了");
    if (p->how == PNE_ENDED_WHY_UNBIND) { PN_COPY(v->kicker, "已解绑"); PN_COPY(v->body, "账号、录音和设置都清掉了，可以绑到别的手机上。"); return; }
    PN_COPY(v->kicker, "已恢复出厂");
    if (s->ended.why != PNE_ENDED_WHY_RESET) PN_COPY(v->body, "这台背夹上的内容都清掉了。");       /* 本来就没绑过 */
    else PN_FMT(v->body, "本机的绑定清掉了，云端还登记着%s%s。原账号可以直接重新添加；给别人用，要先在 App 里释放。", p->acct[0] ? " " : "", p->acct[0] ? p->acct : "原来的账号");
}

static void fill_page(pn_core_t *c, pn_pair_vm_t *v)
{
    S; uint32_t rev = v->rev;
    memset(v, 0, sizeof *v);
    v->rev = rev; v->st = p->st;
    PN_COPY(v->device_id, s->id.device_id);
    switch (p->st) {
    case PN_PAIR_UNBOUND: fill_unbound(c, s, v); break;
    case PN_PAIR_FOUND:
        v->icon = PN_IC_PHONE; v->busy = true;
        PN_COPY(v->kicker, "有一台手机在连接");
        PN_COPY(v->title, "正在核对这台背夹有没有主人…");
        break;
    case PN_PAIR_PASSKEY: fill_passkey(p, v); break;
    case PN_PAIR_VERIFY: fill_verify(p, v); break;
    case PN_PAIR_ANCS:
        v->icon = PN_IC_BELL; v->busy = true;
        PN_COPY(v->kicker, "最后一步");
        PN_COPY(v->title, "在 iPhone 上点「允许」");
        PN_COPY(v->body, "让背夹能显示 iPhone 的通知。不允许也能用，只是背夹上看不到通知。");
        btn(&v->no, "先跳过", true);
        break;
    case PN_PAIR_TEST:
        v->icon = PN_IC_BELL; v->busy = !p->got;
        PN_COPY(v->kicker, "测试通知");
        PN_COPY(v->title, p->got ? "收到了" : "等一条测试通知");
        if (p->got) PN_COPY(v->body, "看到它，说明 iPhone 的通知能过来了");
        else btn(&v->no, "先跳过", true);
        break;
    case PN_PAIR_DONE: fill_done(c, s, p, v); break;
    case PN_PAIR_PENDING:
        v->icon = PN_IC_RESET; v->busy = true;
        PN_COPY(v->kicker, "云端已解绑");
        PN_COPY(v->title, "这台背夹在 App 里已经解绑了");
        PN_COPY(v->body, "正在清除这台背夹上的绑定…");
        break;
    case PN_PAIR_UNBINDING: fill_wipe(p, v); break;
    case PN_PAIR_RESET: fill_clean(s, p, v); break;
    default:
        v->icon = PN_IC_WARN;
        PN_COPY(v->kicker, "没绑上");
        PN_COPY(v->title, "这次没绑上，重新来一次");
        PN_COPY(v->body, p->why);
        btn(&v->yes, "知道了", true);
        break;
    }
}

static void fill_reject(pn_core_t *c, pn_confirm_vm_t *v)
{
    S; uint32_t rev = v->rev; const char *acct = s->id.acct, *phone = s->id.phone;
    memset(v, 0, sizeof *v);
    v->rev = rev; v->tone = PN_TONE_WARN; v->icon = PN_IC_LOCK;
    PN_COPY(v->kicker, "有一台新手机想连这台背夹");
    PN_COPY(v->title, "没让它配对");
    if (p->rejects > 1) PN_FMT(v->hint, "已经试了 %u 次", p->rejects);
    PN_FMT(v->body, "这台背夹绑在%s%s%s的账号上，只接受原来那台%s%s。要换手机，请在原来的 App 里解绑，或在新手机上用「换手机」。",
           *acct ? " " : "你", acct, *acct ? " " : "", *phone ? " " : "手机", phone);
    btn(&v->yes, "知道了", true);
}

void pn_pair_fill(pn_core_t *c, pn_model_t *m, pn_page_t page, pn_overlay_t ov)
{
    if (page == PN_PG_PAIR) fill_page(c, &m->pair);
    else if (ov == PN_OV_REJECT) fill_reject(c, &m->confirm);
}
