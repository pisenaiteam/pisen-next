/*
 * 上下电顺序和 ELV 脉冲。
 * 核对用的数直接写字面值（屏规 p12、TPS65632 规 p6/p9–11、调研 08 §3.4、yinchuan325.c），不引用被测代码里的宏，
 * 这样改错步骤表时两边不会一起错。每类规则都配一条「改坏了必须报出来」的反例。
 */
#include "pn_test.h"
#include "disp_plan.h"

typedef struct {
    uint64_t now;
    uint64_t t[DP_ACT_COUNT];           /* 每个动作最近一次发生的时刻 */
    bool did[DP_ACT_COUNT];
    bool v18, v30, tp_rst, tp_on, dsi, video, resx, elv, ui, lit, awake;
    dp_act_t fail_at; bool fail;
    const char *err;
} board_t;

static void bad(board_t *b, const char *why) { if (!b->err) b->err = why; }
#define NEED(c, why) do { if (!(c)) bad(b, why); } while (0)
#define SINCE(a) (b->now - b->t[a])
#define FRAME_US 16529u                 /* 60.5 Hz */

static bool act(void *u, dp_act_t a)
{
    board_t *b = u;
    if (b->fail && a == b->fail_at) return false;
    switch (a) {
    case DP_V18_ON:
        NEED(!b->v30 && !b->resx && !b->tp_rst && !b->tp_on && !b->dsi && !b->elv, "1.8 V 没开之前就有信号或别的电源");
        b->v18 = true; break;
    case DP_V30_ON: NEED(b->v18 && SINCE(DP_V18_ON) >= 550, "3.0 V 早于 1.8 V 稳定"); b->v30 = true; break;
    case DP_TP_RST_HI:
        NEED(b->v18 && b->v30, "没电就放开触摸复位");
        if (!b->tp_rst) NEED(SINCE(DP_V30_ON) >= 8000, "触摸复位低不满 8 ms");
        if (b->tp_rst) return true;
        b->tp_rst = true; break;
    case DP_TP_ON: NEED(b->tp_rst && SINCE(DP_TP_RST_HI) >= 50000, "触摸复位放开不满 50 ms 就访问"); b->tp_on = true; break;
    case DP_TP_OFF: b->tp_on = b->tp_rst = false; break;
    case DP_DSI_ON: NEED(b->v18 && b->v30, "屏没电就给 DSI 上电"); b->dsi = true; break;
    case DP_DSI_OFF: NEED(!b->ui, "图形库还在用就拆 DSI"); b->dsi = b->video = false; break;
    case DP_RESX_HI:
        NEED(b->v18 && b->v30, "没电就放开屏复位");
        NEED(b->dsi && SINCE(DP_DSI_ON) >= 100000, "复位低电平不足 100 ms");
        NEED(SINCE(DP_V18_ON) >= 10000, "屏复位带电保持低不满 10 ms");
        b->resx = true; break;
    case DP_RESX_LO: if (b->awake && b->resx) NEED(b->err || !b->did[DP_SLPIN] || SINCE(DP_SLPIN) >= 100000, "T6"); b->resx = b->awake = b->lit = false; break;
    case DP_INIT: NEED(b->resx && SINCE(DP_RESX_HI) >= 200000, "复位放开不满 200 ms"); break;
    case DP_SLPOUT: NEED(b->did[DP_INIT], "没初始化就退出睡眠"); b->awake = true; break;
    case DP_DISPON: NEED(b->awake && SINCE(DP_SLPOUT) >= 600000, "退出睡眠不足 600 ms"); b->lit = true; break;
    case DP_VIDEO_ON: NEED(b->lit && SINCE(DP_DISPON) >= 500000, "29h 后 500 ms 内不能启动视频"); b->video = true; break;
    case DP_UI_ON: NEED(b->video, "没出视频就接图形库"); b->ui = true; break;
    case DP_UI_OFF: b->ui = false; break;
    case DP_ELV_ON:
        NEED(b->video && SINCE(DP_VIDEO_ON) >= 3 * FRAME_US, "T3：不满 3 帧就开 ELVDD/ELVSS");
        NEED(b->v18 && b->v30 && b->resx, "逻辑没起来就开高压");
        b->elv = true; break;
    case DP_ELV_OFF: b->elv = false; break;
    case DP_DISPOFF: NEED(b->lit, "没亮就关显示"); b->lit = false; break;
    case DP_SLPIN:
        NEED(!b->elv && SINCE(DP_ELV_OFF) >= 200, "CTRL 低不满 200 µs");
        NEED(b->did[DP_DISPOFF] && SINCE(DP_DISPOFF) >= 200000, "关显示不足 200 ms");
        break;
    case DP_V30_OFF:
        NEED(!b->elv && b->did[DP_ELV_OFF] && SINCE(DP_ELV_OFF) >= 200, "高压没关稳就断 3.0 V");
        NEED(!b->resx && SINCE(DP_RESX_LO) >= 1000, "T7：复位拉低不满 1 ms 就断电");
        NEED(!b->tp_rst && !b->tp_on && !b->dsi, "断电时还有信号顶着屏（屏规 p28）");
        b->v30 = false; break;
    case DP_V18_OFF: NEED(!b->v30, "1.8 V 早于 3.0 V 断"); b->v18 = false; break;
    default: bad(b, "不认识的动作");
    }
    b->t[a] = b->now;
    b->did[a] = true;
    return true;
}

static void wait_us(void *u, uint32_t us) { ((board_t *)u)->now += us; }

static bool run(board_t *b, const dp_plan_t *p, bool strict)
{
    dp_ops_t o = { act, wait_us, b };
    return dp_run(p, &o, strict);
}

static board_t fresh(void) { return (board_t){ .now = 1000000 }; }
static bool all_off(const board_t *b)
{
    return !(b->v18 || b->v30 || b->tp_rst || b->tp_on || b->dsi || b->video || b->resx || b->elv || b->ui);
}

PN_TEST(cold_boot_then_off_then_wake)
{
    board_t b = fresh();
    CHECK(run(&b, &dp_rails_on, true) && run(&b, &dp_probe, true) && run(&b, &dp_panel_on, true));
    CHECK_STR(b.err ? b.err : "", "");
    CHECK(b.elv && b.ui && b.video && b.tp_on && b.lit);
    uint64_t t0 = b.now;
    CHECK(run(&b, &dp_panel_off, true));
    CHECK_STR(b.err ? b.err : "", "");
    CHECK(all_off(&b));
    printf("  下电 %u us\n", (unsigned)(b.now - t0));
    CHECK_INT(b.now - t0, 302000);

    b.now += 1000000;
    t0 = b.now;
    CHECK(run(&b, &dp_rails_on, true) && run(&b, &dp_panel_on, true));
    CHECK_STR(b.err ? b.err : "", "");
    CHECK(b.elv && b.ui && b.tp_on);
    printf("  再次亮屏 %u us（不含初始化命令和画第一帧）\n", (unsigned)(b.now - t0));
    CHECK_INT(b.now - t0, 1476000);
}

PN_TEST(no_panel_shuts_rails)
{
    board_t b = fresh();
    b.fail = true; b.fail_at = DP_TP_ON;                        /* 0x58 没应答 */
    CHECK(run(&b, &dp_rails_on, true));
    CHECK(!run(&b, &dp_probe, true));
    CHECK(!b.did[DP_DSI_ON] && !b.did[DP_ELV_ON] && !b.did[DP_INIT]);
    run(&b, &dp_abort, false);
    CHECK_STR(b.err ? b.err : "", "");
    CHECK(all_off(&b));
}

PN_TEST(abort_from_every_step)
{
    for (int k = 0; k < DP_ACT_COUNT; k++) {
        board_t b = fresh();
        b.fail = true; b.fail_at = (dp_act_t)k;
        bool ok = run(&b, &dp_rails_on, true) && run(&b, &dp_probe, true) && run(&b, &dp_panel_on, true);
        b.fail = false;
        uint64_t t0 = b.now;
        CHECK(run(&b, &dp_abort, false));
        if (b.err) { printf("  在第 %d 个动作失败后退路出错：%s\n", k, b.err); pn_fails++; }
        CHECK(all_off(&b));
        CHECK(b.t[DP_ELV_OFF] == t0);                           /* 高压第一个断 */
        (void)ok;
    }
}

PN_TEST(abort_keeps_going_when_a_step_fails)
{
    board_t b = fresh();
    run(&b, &dp_rails_on, true); run(&b, &dp_probe, true); run(&b, &dp_panel_on, true);
    b.fail = true; b.fail_at = DP_UI_OFF;
    CHECK(!run(&b, &dp_abort, false));
    CHECK(!b.v18 && !b.v30 && !b.elv && !b.resx);
}

/* 反例：把步骤表改坏，上面那套规则必须报出来。不报就说明规则是空的 */
static const char *mutate(const dp_plan_t *on, int idx, int kind)
{
    static dp_step_t s[16];
    memcpy(s, on->step, on->n * sizeof(s[0]));
    if (kind == 0) s[idx].wait_us = 0;
    else { dp_step_t t = s[idx]; s[idx] = s[idx + 1]; s[idx + 1] = t; }
    dp_plan_t m = { s, on->n };
    board_t b = fresh();
    run(&b, on == &dp_rails_on ? &m : &dp_rails_on, true);
    run(&b, on == &dp_probe ? &m : &dp_probe, true);
    run(&b, on == &dp_panel_on ? &m : &dp_panel_on, true);
    run(&b, on == &dp_panel_off ? &m : &dp_panel_off, true);
    return b.err;
}

PN_TEST(broken_plans_are_caught)
{
    const dp_plan_t *all[] = { &dp_rails_on, &dp_probe, &dp_panel_on, &dp_panel_off };
    for (size_t i = 0; i < 4; i++)
        for (int k = 0; k < all[i]->n; k++) {
            /* 3.0 V 关断后等 0.5 ms 再断 1.8 V 是我们自己留的余量，屏规没有数，不在规则里 */
            if (!all[i]->step[k].wait_us || all[i]->step[k].act == DP_V30_OFF) continue;
            const char *e = mutate(all[i], k, 0);
            if (!e) { printf("  表 %d 第 %d 步的等待去掉了也没报\n", (int)i, k); pn_fails++; }
        }
    CHECK(mutate(&dp_rails_on, 0, 1) != NULL);
    CHECK(mutate(&dp_panel_on, 0, 1) != NULL);
    CHECK(mutate(&dp_panel_off, 2, 1) != NULL);                 /* 高压还开着就进睡眠 */
    CHECK(mutate(&dp_panel_off, 7, 1) != NULL);                 /* 先断 1.8 V */
    CHECK(mutate(&dp_panel_off, 6, 1) != NULL);                 /* DSI 没拆就断电 */
}

/* ---------- 脉冲 ---------- */
typedef struct { int edges; uint32_t first_hi, min_lo, max_lo, min_hi, max_hi, last_hi, total, longest_lo; } wave_t;

/* 按 RMT 的符号格式独立展开：低 15 位时长、第 15 位电平，高半边同样 */
static wave_t decode(const uint32_t *sym, int n, int idle)
{
    struct { int lv; uint32_t us; } seg[128];
    int c = 0;
    seg[c].lv = idle; seg[c].us = 0;
    wave_t w = { 0 };
    for (int i = 0; i < n * 2; i++) {
        uint32_t h = (i & 1) ? sym[i / 2] >> 16 : sym[i / 2] & 0xFFFF;
        int lv = (int)(h >> 15) & 1; uint32_t us = h & 0x7FFF;
        if (us == 0) printf("  时长 0 会被 RMT 当成结束\n"), pn_fails++;
        if (lv != seg[c].lv) { c++; seg[c].lv = lv; seg[c].us = 0; }
        seg[c].us += us;
        w.total += us;
    }
    w.min_lo = w.min_hi = 1u << 30;
    for (int i = 1; i <= c; i++) {
        bool rise = seg[i].lv == 1;
        if (i == 1) { w.first_hi = rise ? seg[i].us : 0; continue; }
        if (rise) {
            w.edges++;
            if (i == c) w.last_hi = seg[i].us;
            else { if (seg[i].us < w.min_hi) w.min_hi = seg[i].us; if (seg[i].us > w.max_hi) w.max_hi = seg[i].us; }
        } else { if (seg[i].us < w.min_lo) w.min_lo = seg[i].us; if (seg[i].us > w.max_lo) w.max_lo = seg[i].us; }
    }
    for (int i = 0; i <= c; i++) if (!seg[i].lv && seg[i].us > w.longest_lo) w.longest_lo = seg[i].us;
    return w;
}

static bool wave_ok(const wave_t *w)
{
    return w->edges == 27 && w->first_hi >= 400 && w->min_lo >= 2 && w->max_lo <= 25 && w->min_hi >= 2 && w->max_hi <= 25 &&
           w->last_hi >= 80;
}

PN_TEST(elv_on_wave)
{
    uint32_t s[DP_ELV_ON_SYMS];
    dp_elv_on_syms(s);
    wave_t w = decode(s, DP_ELV_ON_SYMS, 0);
    CHECK(wave_ok(&w));
    CHECK_INT(w.edges, 27);
    CHECK_INT(w.first_hi, 450);
    CHECK_INT(w.total, 1090);
    CHECK_INT(DP_ELV_ON_SYMS, 29);
    CHECK(DP_ELV_ON_SYMS < 48);             /* P4 一个通道 48 个符号，留一个给结束标记，不用中途补数据 */

    uint32_t m[DP_ELV_ON_SYMS + 1];
    memcpy(m, s, sizeof(s)); m[5] = DP_SYM(0, 1, 1, 10);        /* 低太短 */
    w = decode(m, DP_ELV_ON_SYMS, 0); CHECK(!wave_ok(&w));
    memcpy(m, s, sizeof(s)); m[5] = DP_SYM(0, 10, 1, 30);       /* 高太长 */
    w = decode(m, DP_ELV_ON_SYMS, 0); CHECK(!wave_ok(&w));
    memcpy(m, s, sizeof(s)); m[0] = DP_SYM(1, 150, 1, 150);     /* 还没初始化完就开始数 */
    w = decode(m, DP_ELV_ON_SYMS, 0); CHECK(!wave_ok(&w));
    memcpy(m, s, sizeof(s)); memmove(m + 1, s, sizeof(s)); m[1] = s[1]; m[0] = s[0];  /* 多一个沿 = −2.7 V */
    w = decode(m, DP_ELV_ON_SYMS + 1, 0); CHECK_INT(w.edges, 28); CHECK(!wave_ok(&w));
    memcpy(m, s, sizeof(s)); m[DP_ELV_ON_SYMS - 1] = DP_SYM(1, 20, 1, 20);  /* 锁存不够 */
    w = decode(m, DP_ELV_ON_SYMS, 0); CHECK(!wave_ok(&w));
}

PN_TEST(elv_off_wave)
{
    wave_t w = decode(&dp_elv_off_sym, 1, 1);
    CHECK_INT(w.longest_lo, 300);
    CHECK(w.longest_lo >= 200);
    CHECK_INT(w.edges, 0);
}

PN_MAIN()
