#include "disp_plan.h"

#define PLAN(name, ...) \
    static const dp_step_t name##_s[] = { __VA_ARGS__ }; \
    const dp_plan_t name = { name##_s, sizeof(name##_s) / sizeof(name##_s[0]) }

/* V3 uses its own rails and ELV sequencer. Keep the LCD reset low for
 * at least 100 ms. The two SSD2828 reset pins are not wired on this board. */
PLAN(dp_rails_on,
    { DP_V18_ON,    1000 },             /* LDO 典型 0.55 ms 起来 */
    { DP_V30_ON,    8000 });

PLAN(dp_probe,
    { DP_TP_RST_HI, 50000 },            /* 复位放开 ≥ 50 ms 才能访问 */
    { DP_TP_ON,     0 });

PLAN(dp_panel_on,
    { DP_DSI_ON,    100000 },           /* yinchuan325.c:102-105 */
    { DP_RESX_HI,   200000 },
    { DP_TP_RST_HI, 0 },
    { DP_INIT,      0 },
    { DP_SLPOUT,    600000 },           /* 11h -> 29h */
    { DP_TP_ON,     0 },
    { DP_DISPON,    500000 },           /* 29h -> HS video */
    { DP_VIDEO_ON,  0 },
    { DP_UI_ON,     67000 },            /* T3 = 3 帧（只给了典型），等 4 帧；第一张画面趁这时候画好 */
    { DP_ELV_ON,    0 });

PLAN(dp_panel_off,
    { DP_UI_OFF,    0 },
    { DP_DISPOFF,   0 },
    { DP_ELV_OFF,   200000 },           /* 28h -> 10h, with ELV off */
    { DP_SLPIN,     100000 },           /* 10h -> standby */
    { DP_RESX_LO,   1500 },             /* T7 ≥ 1 ms；AVDD 跟着掉 */
    { DP_TP_OFF,    0 },                /* 逻辑电源关着时不许往屏上加信号（屏规 p28） */
    { DP_DSI_OFF,   0 },
    { DP_V30_OFF,   500 },
    { DP_V18_OFF,   0 });

/* 先断高压，再断复位；图形库可能要等一会儿才放手，不能让高压等它 */
PLAN(dp_abort,
    { DP_ELV_OFF,   300 },
    { DP_RESX_LO,   1500 },
    { DP_UI_OFF,    0 },
    { DP_TP_OFF,    0 },
    { DP_DSI_OFF,   0 },
    { DP_V30_OFF,   500 },
    { DP_V18_OFF,   0 });

bool dp_run(const dp_plan_t *p, const dp_ops_t *ops, bool strict)
{
    bool ok = true;
    for (uint8_t i = 0; i < p->n; i++) {
        if (!ops->act(ops->u, p->step[i].act)) {
            if (strict) return false;
            ok = false;
        }
        if (p->step[i].wait_us) ops->wait_us(ops->u, p->step[i].wait_us);
    }
    return ok;
}

const uint32_t dp_elv_off_sym = DP_SYM(0, 150, 0, 150);

/* 高 450 µs（第一个上升沿只是使能，不计数；tINIT 最大 400 µs）→ 27 ×（低 10 / 高 10）→ 高 100 µs 锁存（tSTORE 最大 80 µs）。
 * 必须一口气发完：停在 1–4 个沿，ELVSS 会是 −5.4 到 −5.1 V，超过屏的绝对最大值 −5.0 V（TPS65632 规 p10 表 1、屏规 p8） */
void dp_elv_on_syms(uint32_t out[DP_ELV_ON_SYMS])
{
    out[0] = DP_SYM(1, 225, 1, 225);
    for (int i = 1; i <= DP_ELV_EDGES; i++) out[i] = DP_SYM(0, 10, 1, 10);
    out[DP_ELV_ON_SYMS - 1] = DP_SYM(1, 50, 1, 50);
}
