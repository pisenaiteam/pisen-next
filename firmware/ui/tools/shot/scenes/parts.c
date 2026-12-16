/* 组件总览：不经过页面，直接把组件摆在顶层。写页面前先来这里看每个组件长什么样；改了组件也先看这几张 */
#include "scene.h"
#include "pn_widgets.h"

static void blank(pn_model_t *m) { page(m, PN_PG_NONE); }

static lv_obj_t *stage(void)
{
    lv_obj_t *o = pn_fill(lv_layer_top(), PN_C_BG, 0);
    pn_at(o, 0, 0, PN_W, PN_H);
    return o;
}

static void cap(lv_obj_t *p, int y, const char *s)
{
    lv_obj_t *l = pn_label(p, PN_T_CAP, PN_C_T3);
    pn_set(l, s);
    pn_mid(l, PN_MARGIN, y, -1);
}

static lv_obj_t *one_btn(lv_obj_t *p, pn_btn_kind_t k, const char *s, int x, int y, int w, uint8_t ic, bool on, bool danger)
{
    lv_obj_t *b = pn_btn(p, k, PN_T_SUB_B);
    pn_btn_vm_t vm;
    btn(&vm, s);
    vm.on = on;
    vm.danger = danger;
    pn_btn_set(b, &vm, ic);
    pn_at(b, x, y, w, PN_BTN_H);
    return b;
}

static void a_btn(void)
{
    static pn_btns_t two, yes, no, big;
    static pn_chips_t ov, pg, lt;
    lv_obj_t *p = stage();
    cap(p, 22, "主钮 / 次钮 / 危险 / 点不了 / 带图标 / 按下");
    one_btn(p, PN_BTN_MAIN, "主钮", 28, 38, 130, 0, true, false);
    one_btn(p, PN_BTN_SUB, "次钮", 170, 38, 130, 0, true, false);
    one_btn(p, PN_BTN_SUB, "删除", 312, 38, 130, 0, true, true);
    one_btn(p, PN_BTN_MAIN, "下一步", 28, 112, 130, 0, false, false);
    one_btn(p, PN_BTN_SUB, "播放", 170, 112, 130, PN_IC_PLAY, true, false);
    lv_obj_t *b = one_btn(p, PN_BTN_MAIN, "按着", 312, 112, 130, 0, true, false);
    pn_on_tap(b, PN_IN_PRIMARY, 0, NULL);
    lv_obj_add_state(b, LV_STATE_PRESSED);

    cap(p, 200, "一排两颗 / 只有一颗就占满 / 次钮最多占六成");
    pn_btn_vm_t y, n, l;
    btn(&y, "加入会议"); btn(&n, "不加入"); btn(&l, "我自己去飞猪上面看看再决定要不要订");
    pn_btns_make(&two, p, PN_BTN_MAIN, PN_BTN_OV, PN_T_SUB_B);
    pn_btns_set(&two, &y, &n, 34, 216, 412, PN_BTN_H, 28, 12);
    pn_btns_make(&yes, p, PN_BTN_MAIN, PN_BTN_OV, PN_T_SUB_B);
    pn_btns_set(&yes, &y, NULL, 34, 290, 200, PN_BTN_H, 28, 12);
    pn_btns_make(&no, p, PN_BTN_MAIN, PN_BTN_OV, PN_T_SUB_B);
    pn_btns_set(&no, NULL, &n, 246, 290, 200, PN_BTN_H, 28, 12);
    pn_btns_make(&big, p, PN_BTN_MAIN, PN_BTN_OV, PN_T_SUB_B);
    pn_btns_set(&big, &y, &l, 34, 364, 412, PN_BTN_H, 28, 12);

    cap(p, 452, "条件：弹层里 / 页面上（放不下能左右滑）/ 浅色卡里");
    pn_chip_vm_t c[5];
    chip(&c[0], "晚 10 分钟出发", false); chip(&c[1], "换成专车", true); chip(&c[2], "拼车", false); chip(&c[3], "大一点的车", false); chip(&c[4], "先不叫", false);
    pn_chips_make(&ov, p, PN_CHIP_OV, 40);
    pn_chips_set(&ov, c, 2, 34, 472, 412);
    pn_chips_make(&pg, p, PN_CHIP_PAGE, 44);
    pn_chips_set(&pg, c, 5, 28, 524, 424);
    lv_obj_t *card = pn_fill(p, PN_C_LIGHT, 20);
    pn_at(card, 28, 580, 424, 56);
    pn_chips_make(&lt, card, PN_CHIP_LIGHT, 44);
    pn_chips_set(&lt, c, 3, 8, 6, 408);
}

static void row(pn_row_vm_t *r, uint8_t kind, uint8_t ic, const char *badge, const char *title, const char *sub, const char *value)
{
    memset(r, 0, sizeof *r);
    r->kind = kind;
    r->icon = ic;
    SET(r->badge, badge);
    SET(r->title, title);
    SET(r->sub, sub);
    SET(r->value, value);
}

static pn_row_vm_t R[12];
static pn_rows_t s_rows;

static void rows(int n) { pn_rows_make(&s_rows, stage(), 8, PN_H - 8, PN_IN_REC_OPEN); pn_rows_set(&s_rows, R, n, 20, false); }

static void a_row(void)
{
    row(&R[0], PN_ROW_HEADER, 0, "", "分组标题", "", "");
    row(&R[1], PN_ROW_NAV, 0, "通", "王敏的未接来电", "14:02 · 通知，点开能看是谁", "");
    row(&R[2], PN_ROW_NAV, PN_IC_WIFI, "", "网络", "", "PISEN-5G");
    row(&R[3], PN_ROW_SWITCH, PN_IC_MOON, "", "勿扰", "开会、睡觉时只攒着", "");
    R[3].on = true;
    row(&R[4], PN_ROW_SWITCH, 0, "", "减少动态效果", "", "");
    row(&R[5], PN_ROW_SLIDER, PN_IC_SUN, "", "亮度", "", "60%");
    R[5].pct = 60;
    row(&R[6], PN_ROW_VALUE, 0, "", "序列号", "", "PN3-2612-00017");
    rows(7);
}

static void a_row2(void)
{
    row(&R[0], PN_ROW_NAV, 0, "记", "和王敏聊新平台的价格和交期，顺便把下周去上海的行程也定了", "昨天 16:20 · 42 分钟 · 已整理出 3 句话和 5 条待办", "");
    row(&R[1], PN_ROW_VALUE, PN_IC_DISK, "", "录音盘还剩多少地方能录多久", "", "约 86 小时 20 分");
    row(&R[2], PN_ROW_NAV, 0, "聊", "传到电脑", "正在传 · 3/12", "");
    R[2].pct = 35;
    row(&R[3], PN_ROW_PLAIN, 0, "", "只读的一行，点不动", "没有箭头", "");
    row(&R[4], PN_ROW_NAV, PN_IC_WARN, "", "麦克风 2 没有声音", "建议返修", "不通过");
    R[4].tone = PN_TONE_WARN;
    row(&R[5], PN_ROW_NAV, 0, "", "没有图标也没有副标题", "", "");
    rows(6);
    lv_obj_add_state(lv_obj_get_child(s_rows.list, 1), LV_STATE_PRESSED);       /* 第一个孩子是撑高度的占位 */
}

static void a_steps(void)
{
    static pn_steps_t s[4];
    static pn_status_t st[3];
    static pn_undo_t u;
    lv_obj_t *p = stage();
    const uint8_t ST[4][4] = { { PN_STEP_NOW, 0, 0, 0 }, { PN_STEP_DONE, PN_STEP_DONE, PN_STEP_NOW, 0 },
                               { PN_STEP_DONE, PN_STEP_WARN, 0, 0 }, { PN_STEP_DONE, PN_STEP_DONE, PN_STEP_DONE, PN_STEP_DONE } };
    const char *const L[4] = { "确认", "下单", "匹配", "已接单" };
    cap(p, 22, "步骤条：刚开始 / 走到第三步 / 第二步没确认 / 全部做完");
    for (int i = 0; i < 4; i++) {
        pn_steps_vm_t vm = { 0 };
        for (int k = 0; k < 4; k++) step(&vm, L[k], ST[i][k]);
        pn_steps_make(&s[i], p);
        pn_steps_set(&s[i], &vm, 34, 42 + i * 74, 412);
    }
    cap(p, 352, "状态条：正常 / 要注意 / 字太长先截后半句");
    for (int i = 0; i < 3; i++) pn_status_make(&st[i], p, PN_MARGIN, 370 + i * 56, PN_W - 2 * PN_MARGIN);
    pn_status_set(&st[0], PN_TONE_OK, "车还有 3 分钟到", "粤B·D2741");
    pn_status_set(&st[1], PN_TONE_WARN, "到了 · ¥38 待付款", "在滴滴 App 付款");
    pn_status_set(&st[2], PN_TONE_OK, "司机已经到上车点了", "白色比亚迪秦 · 粤B·D2741，等你 5 分钟");
    cap(p, 556, "撤销条");
    pn_undo_make(&u, p, 574);
    pn_undo_set(&u, "已完成「确认物料清单，下午 5 点前发给李娜」", 640);
    stage_run(500);
}

static void a_motion(void)
{
    lv_obj_t *p = stage(), *o;
    cap(p, 22, "圆环 / 转圈 / 在听 / 在想 / 呼吸点");
    o = pn_arc(p, 96, 11, PN_C_A, PN_C_HOLD_BG);
    pn_pos(o, 28, 44);
    pn_arc_set(o, 640);
    pn_pos(pn_spinner(p, 40, 3, PN_C_OR), 150, 72);
    pn_pos(pn_bars(p, 5, 5, 24, 5, PN_C_T1), 220, 80);
    o = pn_bars(p, 5, 5, 24, 5, PN_C_A);
    pn_pos(o, 290, 80);
    pn_bars_level(o, 20);
    pn_pos(pn_think(p, PN_C_T2), 356, 88);
    pn_pos(pn_dot(p, 12, PN_C_A, true), 424, 86);
    cap(p, 170, "进度条 / 倒计时线 / 开关 / 滑条");
    o = pn_progress(p, 200, 60, PN_C_A, PN_C_C2);
    pn_pos(o, 28, 190);
    pn_progress_set(o, 450);
    o = pn_line_timer(p, 200, PN_C_T1);
    pn_pos(o, 28, 270);
    pn_line_timer_set(o, 700);
    o = pn_switch(p);
    pn_pos(o, 260, 200);
    pn_switch_set(o, true);
    pn_pos(pn_switch(p), 340, 200);
    o = pn_slider(p, 170);
    pn_pos(o, 260, 268);
    pn_slider_set(o, 70, 0);
    cap(p, 310, "录音波形");
    uint8_t lv[PN_WAVE_N];
    for (int i = 0; i < PN_WAVE_N; i++) lv[i] = (uint8_t)(i < 4 ? 0 : 20 + (i * 37 + i * i * 11) % 80);
    o = pn_wave(p, 424, 70, PN_C_A);
    pn_pos(o, 28, 330);
    pn_wave_set(o, lv);
    cap(p, 430, "二维码");
    lv_obj_t *paper = pn_fill(p, PN_C_PAPER, 16);
    pn_at(paper, 28, 448, 176, 176);
    o = pn_qr(paper, 152, PN_C_PAPER_T, PN_C_PAPER);
    pn_pos(o, 12, 12);
    pn_qr_set(o, "https://pisen.example/c/7QK2M9");
    pn_rings(p, 452, 560, 300, PN_C_A);
}

static void a_icons(void)
{
    lv_obj_t *p = stage();
    for (int i = 1; i < PN_IC_COUNT; i++) {
        int c = (i - 1) % 8, r = (i - 1) / 8;
        pn_pos(pn_icon(p, (uint8_t)i, 36, PN_C_T1), 30 + c * 54, 20 + r * 100);
        char s[8];
        snprintf(s, sizeof s, "%d", i);
        lv_obj_t *l = pn_label(p, PN_T_CAP, PN_C_T3);
        pn_set(l, s);
        pn_mid(l, 48 + c * 54, 76 + r * 100, 0);
    }
}

/* 字样总览：每一档一行，看粗细、行高、数字和汉字对不对得齐 */
static void a_type(void)
{
    static const struct { pn_type_t t; const char *s; } L[] = {
        { PN_T_CAP, "18 今天 14:30 产品评审 · 钉钉会议 ¥38 ✓ ×" }, { PN_T_CAP_B, "18 粗 今天 14:30 产品评审 · 钉钉会议" },
        { PN_T_SUB, "20 今天 14:30 产品评审「参加」" }, { PN_T_SUB_B, "20 粗 今天 14:30 产品评审" },
        { PN_T_BODY, "22 今天 14:30 产品评审" }, { PN_T_BODY_B, "22 粗 今天 14:30 产品评审" },
        { PN_T_MSG, "24 今天 14:30 产品评审" }, { PN_T_MSG_B, "24 粗 今天 14:30 产品评审" },
        { PN_T_T3_B, "28 粗 产品评审 5 分钟后开始" }, { PN_T_T2_B, "30 粗 打开手机" }, { PN_T_T1_B, "38 粗 消息 12" },
    };
    lv_obj_t *p = stage();
    int32_t y = DP(12);
    for (size_t i = 0; i < PN_ARRAY_LEN(L); i++) {
        lv_obj_t *l = pn_label(p, L[i].t, PN_C_T1);
        pn_set(l, L[i].s);
        lv_obj_set_pos(l, DP(PN_MARGIN), y);
        y += pn_type_lh(L[i].t) + DP(8);
    }
    lv_obj_t *n = pn_label(p, PN_T_NUM_M, PN_C_T1), *t = pn_label(p, PN_T_BODY_B, PN_C_T1);
    pn_set(n, "¥38.50");
    lv_obj_set_pos(n, DP(PN_MARGIN), y + DP(6));
    pn_set(t, "56 细数字");
    lv_obj_set_pos(t, DP(240), y + DP(20));
    n = pn_label(p, PN_T_NUM_78, PN_C_T1);
    pn_set(n, "1:02:03");
    lv_obj_set_pos(n, DP(PN_MARGIN), y + DP(70));
}

static void tab_inbox(pn_model_t *m) { page(m, PN_PG_INBOX); }
static void tab_agenda(pn_model_t *m) { page(m, PN_PG_AGENDA); m->sys.inbox_n = 12; }
static void tab_records(pn_model_t *m) { page(m, PN_PG_RECORDS); m->sys.inbox_n = 120; }
static void ban_rec(pn_model_t *m) { page(m, PN_PG_SETTINGS); m->sys.recording = true; SET(m->sys.rec_clock, "12:08"); }
static void ban_call(pn_model_t *m) { ban_rec(m); m->sys.in_call = true; SET(m->sys.call_clock, "02:41"); }

PN_SCENES({ "parts_btn", blank, a_btn }, { "parts_row", blank, a_row }, { "parts_row2", blank, a_row2 }, { "parts_steps", blank, a_steps },
          { "parts_motion", blank, a_motion }, { "parts_icons", blank, a_icons }, { "parts_type", blank, a_type },
          { "frame_tab_inbox", tab_inbox, NULL }, { "frame_tab_agenda", tab_agenda, NULL }, { "frame_tab_records", tab_records, NULL },
          { "frame_rec", ban_rec, NULL }, { "frame_call", ban_call, NULL })
