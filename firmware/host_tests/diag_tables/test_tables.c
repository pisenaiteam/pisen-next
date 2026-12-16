/* 自检表和埋点编号：查得到、放得下、判得对。 */
#include "pn_test.h"
#include "pn_diag_gen.h"
#include "pn_model.h"
#include <math.h>

static int at(const char *id) { int i = pn_diag_find(id); if (i < 0) printf("  没有这一项：%s\n", id); return i; }

PN_TEST(find_by_id)
{
    for (int i = 0; i < PN_DIAG_N; i++) CHECK_INT(pn_diag_find(PN_DIAG[i].id), i);   /* 顺带查了 id 唯一 */
    CHECK_INT(pn_diag_find("pwr.vbat"), PN_D_PWR_VBAT);
    CHECK_INT(pn_diag_find("mic.ch1.noise"), PN_D_MIC_CH1_NOISE);
    CHECK_INT(pn_diag_find("pwr.vba"), -1);
    CHECK_INT(pn_diag_find(""), -1);
    CHECK_INT(pn_diag_find(NULL), -1);
}

/* 表里的字要原样装得进协议消息和屏上的一行，否则到手机上就被截断了 */
PN_TEST(text_fits)
{
    pn_m_diag_item_t m;
    pn_diag_vm_t *vm = NULL;
    pn_row_vm_t *row = NULL;
    for (int i = 0; i < PN_DIAG_N; i++) {
        const pn_diag_def_t *d = &PN_DIAG[i];
        CHECK(strlen(d->id) < sizeof m.id);
        CHECK(strlen(d->unit) < sizeof m.unit);
        CHECK(strlen(d->why) < sizeof m.why);
        CHECK(strlen(d->name) < sizeof row->title);
        CHECK(d->name[0] && d->why[0]);
        CHECK(!d->ask || (strlen(d->ask) < sizeof m.ask && strlen(d->ask) < sizeof vm->ask_text));
        CHECK(d->ask || d->ask_kind == PN_ASK_PLAIN);
        CHECK(d->ask_kind <= PN_ASK_KEYS);
        CHECK(d->group < PN_DIAG_GROUP_N);
        CHECK(d->layer > PNE_LAYER_NONE && d->layer < PNE_LAYER__N);
        CHECK(d->lo <= d->hi);
        CHECK(d->by != PN_DIAG_BY_HUMAN || d->ask);
    }
    for (int i = 1; i < PNE_LAYER__N; i++) CHECK(PN_LAYER_NAMES[i][0]);
}

PN_TEST(suites)
{
    for (int s = 0; s < PNE_DIAG_SUITE__N; s++) {
        uint8_t out[PN_MAX_DIAG + 1]; bool in[PN_DIAG_N] = { false };
        int n = pn_diag_suite((pn_diag_suite_t)s, out, PN_MAX_DIAG + 1);
        CHECK(n > 0 && n <= PN_MAX_DIAG);
        uint32_t ms = 0;
        for (int k = 0; k < n; k++) {
            const pn_diag_def_t *d = &PN_DIAG[out[k]];
            CHECK(k == 0 || out[k] > out[k - 1]);
            for (int j = 0; j < d->n_needs; j++) CHECK(in[d->needs[j]]);      /* 依赖在套件里，而且已经测过 */
            in[out[k]] = true;
            ms += d->ms;
            if (s == PNE_DIAG_SUITE_QUICK) CHECK(!d->ask);
        }
        if (s == PNE_DIAG_SUITE_QUICK) CHECK(ms <= 1500);                     /* 调研 08 §7.1 */
    }
    uint8_t few[3];
    CHECK_INT(pn_diag_suite(PNE_DIAG_SUITE_FULL, few, 3), 3);                 /* 给几格写几格，不越界 */
}

PN_TEST(pick_adds_needs)
{
    char ids[4][33] = { "disp.red", "sd.speed_w", "no.such", "sd.speed_w" };
    uint8_t out[PN_MAX_DIAG];
    int n = pn_diag_pick(ids, 4, out, PN_MAX_DIAG);
    const int want[] = { at("sd.mount"), at("sd.rw"), at("sd.speed_w"), at("tp.id"), at("disp.bars"), at("disp.red") };
    CHECK_INT(n, 6);
    for (int i = 0; i < n && i < 6; i++) CHECK_INT(out[i], want[i]);
    CHECK_INT(pn_diag_pick(ids + 2, 1, out, PN_MAX_DIAG), 0);
    CHECK_INT(pn_diag_pick(ids, 4, out, 2), 2);
}

PN_TEST(judge_limits)
{
    int v = at("pwr.vbat");
    CHECK_INT(pn_diag_judge(v, PNE_DIAG_ST_NONE, 2999.9f), PNE_DIAG_ST_FAIL);
    CHECK_INT(pn_diag_judge(v, PNE_DIAG_ST_NONE, 3000), PNE_DIAG_ST_PASS);
    CHECK_INT(pn_diag_judge(v, PNE_DIAG_ST_PASS, 4300), PNE_DIAG_ST_PASS);
    CHECK_INT(pn_diag_judge(v, PNE_DIAG_ST_PASS, 4300.5f), PNE_DIAG_ST_FAIL);   /* 平台说过了也要复核 */
    CHECK_INT(pn_diag_judge(v, PNE_DIAG_ST_PASS, NAN), PNE_DIAG_ST_FAIL);

    int clk = at("clk.freq");                                                   /* float 装得下 ±100 ppm */
    CHECK_INT(pn_diag_judge(clk, PNE_DIAG_ST_NONE, 32768.0f), PNE_DIAG_ST_PASS);
    CHECK_INT(pn_diag_judge(clk, PNE_DIAG_ST_NONE, 32764.5f), PNE_DIAG_ST_FAIL);
    CHECK_INT(pn_diag_judge(clk, PNE_DIAG_ST_NONE, 32771.5f), PNE_DIAG_ST_FAIL);
    CHECK_INT(pn_diag_judge(at("flash.id"), PNE_DIAG_ST_NONE, 737304.0f), PNE_DIAG_ST_PASS);
    CHECK_INT(pn_diag_judge(at("flash.id"), PNE_DIAG_ST_NONE, 737303.0f), PNE_DIAG_ST_FAIL);

    int t = at("chip.temp");                                                    /* 还没门限：有数就过，没数算坏 */
    CHECK_INT(PN_DIAG[t].basis, PN_DIAG_TBD);
    CHECK(!isfinite(PN_DIAG[t].lo) && !isfinite(PN_DIAG[t].hi));
    CHECK_INT(pn_diag_judge(t, PNE_DIAG_ST_NONE, 61), PNE_DIAG_ST_PASS);
    CHECK_INT(pn_diag_judge(t, PNE_DIAG_ST_NONE, NAN), PNE_DIAG_ST_FAIL);
}

PN_TEST(judge_keeps_platform_verdict)
{
    int v = at("pwr.vbat");
    CHECK_INT(pn_diag_judge(v, PNE_DIAG_ST_ABSENT, 0), PNE_DIAG_ST_ABSENT);
    CHECK_INT(pn_diag_judge(v, PNE_DIAG_ST_SKIP, 0), PNE_DIAG_ST_SKIP);
    CHECK_INT(pn_diag_judge(v, PNE_DIAG_ST_FAIL, 3700), PNE_DIAG_ST_FAIL);
    CHECK_INT(pn_diag_judge(at("led.rec"), PNE_DIAG_ST_NONE, 0), PNE_DIAG_ST_HUMAN);
    CHECK_INT(pn_diag_judge(at("disp.elvss"), PNE_DIAG_ST_PASS, 0), PNE_DIAG_ST_HUMAN);   /* 上下限是给拿表的人看的 */
    CHECK_INT(pn_diag_judge(at("disp.elvss"), PNE_DIAG_ST_ABSENT, 0), PNE_DIAG_ST_ABSENT);
}

PN_TEST(blocked_by)
{
    uint8_t st[PN_DIAG_N] = { 0 };
    int bars = at("disp.bars"), tp = at("tp.id");
    CHECK_INT(pn_diag_blocked_by(tp, st), -1);
    st[tp] = PNE_DIAG_ST_PASS;   CHECK_INT(pn_diag_blocked_by(bars, st), -1);
    st[tp] = PNE_DIAG_ST_ABSENT; CHECK_INT(pn_diag_blocked_by(bars, st), tp);
    st[tp] = PNE_DIAG_ST_FAIL;   CHECK_INT(pn_diag_blocked_by(bars, st), tp);
    st[tp] = PNE_DIAG_ST_SKIP;   CHECK_INT(pn_diag_blocked_by(bars, st), tp);
    st[tp] = PNE_DIAG_ST_PASS;
    st[bars] = PNE_DIAG_ST_HUMAN;                                               /* 人还没答，不拦后面的 */
    CHECK_INT(pn_diag_blocked_by(at("disp.red"), st), -1);
}

/* 首板没屏、没 NFC 线圈、没触点小板、没电池：整机自检跑完一项「不通过」都不该有 */
PN_TEST(bare_first_board)
{
    static const char *const missing[] = { "tp.id", "nfc.field", "pwr.chg_contact", "pwr.batt_in", "key.ai", "spk.loop", "motor.run", "sd.mount" };
    uint8_t list[PN_MAX_DIAG], st[PN_DIAG_N] = { 0 };
    int n = pn_diag_suite(PNE_DIAG_SUITE_FULL, list, PN_MAX_DIAG), fail = 0, skip = 0, absent = 0;
    for (int k = 0; k < n; k++) {
        int i = list[k];
        if (pn_diag_blocked_by(i, st) >= 0) { st[i] = PNE_DIAG_ST_SKIP; skip++; continue; }
        pn_diag_st_t raw = PNE_DIAG_ST_NONE;
        for (size_t m = 0; m < sizeof missing / sizeof *missing; m++) if (!strcmp(PN_DIAG[i].id, missing[m])) raw = PNE_DIAG_ST_ABSENT;
        const pn_diag_def_t *d = &PN_DIAG[i];
        st[i] = pn_diag_judge(i, raw, isfinite(d->lo) ? d->lo : isfinite(d->hi) ? d->hi : 0);
        fail += st[i] == PNE_DIAG_ST_FAIL;
        absent += st[i] == PNE_DIAG_ST_ABSENT;
    }
    CHECK_INT(fail, 0);
    CHECK_INT(absent, 8);
    CHECK(skip > 10);
    CHECK_INT(st[at("disp.bars")], PNE_DIAG_ST_SKIP);                           /* 没屏就绝不会去开高压 */
    CHECK_INT(st[at("disp.dsi")], PNE_DIAG_ST_SKIP);
    CHECK_INT(st[at("sd.rw")], PNE_DIAG_ST_SKIP);
}

/* 会发屏命令、开高压的项，往上追依赖一定追得到 tp.id */
PN_TEST(screen_items_guarded)
{
    int tp = at("tp.id");
    for (int i = 0; i < PN_DIAG_N; i++) {
        if (i == tp || (strncmp(PN_DIAG[i].id, "disp.", 5) && strncmp(PN_DIAG[i].id, "tp.", 3))) continue;
        char id[1][33]; uint8_t out[PN_MAX_DIAG]; bool ok = false;
        snprintf(id[0], sizeof id[0], "%s", PN_DIAG[i].id);
        for (int k = 0, n = pn_diag_pick(id, 1, out, PN_MAX_DIAG); k < n; k++) ok |= out[k] == tp;
        if (!ok) printf("  %s 没有依赖 tp.id\n", PN_DIAG[i].id);
        CHECK(ok);
    }
}

PN_TEST(traces)
{
    CHECK_INT(PN_T_BOOT_START, 0);
    for (int i = 0; i < PN_T__N; i++) {
        REQUIRE(PN_TRACES[i].name);
        CHECK(strlen(PN_TRACES[i].name) < sizeof ((pn_m_evt_t *)0)->n);
        CHECK(PN_TRACES[i].layer > PNE_LAYER_NONE && PN_TRACES[i].layer < PNE_LAYER__N);
        CHECK_INT(pn_trace_find(PN_TRACES[i].name), i);
    }
    CHECK_STR(PN_TRACES[PN_T_REC_DISK].name, "rec.disk");
    CHECK_STR(PN_TRACES[PN_T_LINK_BAD_FRAME].name, "link.bad_frame");
    CHECK_INT(pn_trace_find("ptt.stt"), -1);                                    /* 手机打的，背夹没有编号 */
    CHECK_INT(pn_trace_find(NULL), -1);
    CHECK_INT(PN_TW_BIND_TOKEN_EXPIRED, 1);
    CHECK_INT(PN_TW_WIFI_PSK, 1);
}

PN_MAIN()
