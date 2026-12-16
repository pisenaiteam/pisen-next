/* 组件：长列表回收、各种行、开关滑条、按钮、条件胶囊、二维码、图标 */
#include "ui_kit.h"

static lv_obj_t *top;      /* 一块盖住整屏的底板，组件摆在它上面 */

static void board(void)
{
    begin();
    go(PN_PG_RECORDS, PN_OV_NONE);                         /* 带菜单栏、没有自己的上下拖动：真的列表就长在这种页里 */
    top = pn_fill(lv_screen_active(), PN_C_BG, 0);
    pn_at(top, 0, 0, PN_W, PN_H);
    lv_obj_set_clickable(top, true);
}

#define N 500
static pn_row_vm_t rows[N];
static pn_rows_t R;

static int32_t row_top(int i)      /* 物理像素 */
{
    int32_t y = 0;
    for (int k = 0; k < i; k++) y += DP(pn_row_h(&rows[k])) + DP(PN_GAP);
    return y;
}

/* 看得见的每一行：内容和位置都要对得上自己的序号，而且正好铺满看得见的那一段 */
static void check_rows(int n, int h)
{
    int32_t y0 = lv_obj_get_scroll_y(R.list);
    int seen = 0;
    char want[32];
    for (uint32_t k = 1; k < lv_obj_get_child_count(R.list); k++) {
        lv_obj_t *o = lv_obj_get_child(R.list, (int32_t)k);
        if (lv_obj_is_hidden(o)) continue;
        int i = atoi(lv_label_get_text(lv_obj_get_child(o, 0)) + strlen("第 "));
        REQUIRE(i >= 0 && i < n);
        snprintf(want, sizeof want, "第 %d 行", i);
        CHECK_STR(lv_label_get_text(lv_obj_get_child(o, 0)), want);
        CHECK_INT(lv_obj_get_style_y(o, 0), row_top(i));
        seen++;
    }
    int expect = 0;
    for (int i = 0; i < n; i++) if (row_top(i) + DP(pn_row_h(&rows[i])) > y0 && row_top(i) < y0 + DP(h)) expect++;
    CHECK_INT(seen, expect);
    CHECK(pn_vlist_alive(R.list) <= 16);
}

static void list(int n, int h, pn_row_kind_t k)
{
    memset(rows, 0, sizeof rows);
    for (int i = 0; i < N; i++) {
        rows[i].kind = (uint8_t)(k != PN_ROW_PLAIN ? k : i % 7 == 0 ? PN_ROW_HEADER : PN_ROW_NAV);
        snprintf(rows[i].title, sizeof rows[i].title, "第 %d 行", i);
        snprintf(rows[i].id, sizeof rows[i].id, "id%d", i);
        rows[i].arg = 1000 + i;
    }
    pn_rows_make(&R, top, 60, h, PN_IN_REC_OPEN);
    pn_rows_set(&R, rows, n, 40, false);
    stage_run(50);
}

PN_TEST(list_recycle)
{
    board();
    list(N, 520, PN_ROW_PLAIN);
    check_rows(N, 520);
    srand(3);
    for (int i = 0; i < 60; i++) {
        lv_obj_scroll_to_y(R.list, rand() % row_top(N), LV_ANIM_OFF);
        check_rows(N, 520);
    }
    lv_obj_scroll_to_y(R.list, 0, LV_ANIM_OFF);
    for (int i = 0; i < 5; i++) { swipe(240, 500, 240, 200); check_rows(N, 520); }
    CHECK(lv_obj_get_scroll_y(R.list) > DP(1000));
    NOTHING();                                             /* 滚列表不许点中行，也不许被当成别的手势 */
    end();
}

PN_TEST(list_keep_and_end)
{
    board();
    list(N, 520, PN_ROW_NAV);
    pn_vlist_on_end(R.list, PN_PG_RECORDS);
    lv_obj_scroll_to_y(R.list, 3000, LV_ANIM_OFF);
    pn_rows_set(&R, rows, N, 40, true);
    CHECK_INT(lv_obj_get_scroll_y(R.list), 3000);
    pn_rows_set(&R, rows, N, 40, false);
    CHECK_INT(lv_obj_get_scroll_y(R.list), 0);
    NOTHING();
    lv_obj_scroll_to_y(R.list, 1000000, LV_ANIM_OFF);
    lv_obj_scroll_by(R.list, 0, 100, LV_ANIM_OFF);
    lv_obj_scroll_by(R.list, 0, -100, LV_ANIM_OFF);
    ONLY(PN_IN_SCROLL_END, PN_PG_RECORDS);                 /* 到底只说一次 */
    /* 正停在最底下时列表变短：滚回能看见东西的地方 */
    pn_rows_set(&R, rows, 2, 40, true);
    CHECK_INT(lv_obj_get_scroll_y(R.list), 0);
    check_rows(2, 520);
    pn_rows_set(&R, rows, 0, 40, true);
    for (uint32_t k = 1; k < lv_obj_get_child_count(R.list); k++) CHECK(lv_obj_is_hidden(lv_obj_get_child(R.list, (int32_t)k)));
    end();
}

PN_TEST(row_taps)
{
    board();
    list(3, 520, PN_ROW_NAV);
    rows[0].arg = 0;                                       /* 这一页自己的 */
    rows[1].arg = PN_PG_WIFI;                              /* 去那一页 */
    rows[2].arg = -PN_IN_POWER_ASK;                        /* 直接发这条 */
    pn_rows_set(&R, rows, 3, 0, false);
    stage_tap(200, 60 + 40);
    CHECK_STR(got[0].s, "id0");
    ONLY(PN_IN_REC_OPEN, 0);
    stage_tap(200, 60 + 94 + 40);
    CHECK_STR(got[0].s, "id1");
    ONLY(PN_IN_GO, PN_PG_WIFI);
    stage_tap(200, 60 + 188 + 40);
    CHECK_STR(got[0].s, "id2");
    ONLY(PN_IN_POWER_ASK, 0);
    pn_rows_make(&R, top, 60, 520, PN_IN_NONE);            /* 这一页没有自己的意图：只有 arg 说了算 */
    pn_rows_set(&R, rows, 3, 0, false);
    stage_tap(200, 60 + 40); NOTHING();
    stage_tap(200, 60 + 94 + 40);
    ONLY(PN_IN_GO, PN_PG_WIFI);
    rows[0].kind = PN_ROW_SWITCH;
    rows[0].arg = 1000;
    rows[1].kind = PN_ROW_PLAIN;
    rows[2].kind = PN_ROW_HEADER;
    pn_rows_set(&R, rows, 3, 0, false);
    stage_tap(200, 60 + 40);
    CHECK_STR(got[0].s, "id0");
    ONLY(PN_IN_SET_TOGGLE, 1000);
    stage_tap(200, 60 + 92 + 40); NOTHING();               /* 只读的行和分组标题点了没反应 */
    stage_tap(200, 60 + 184 + 20); NOTHING();
    end();
}

PN_TEST(slider_row)
{
    board();
    list(8, 300, PN_ROW_NAV);
    rows[1].kind = PN_ROW_SLIDER;
    rows[1].pct = 20;
    pn_rows_set(&R, rows, 8, 0, false);
    stage_run(50);
    int y = 60 + 92 + 70, x0 = PN_LIST_X + 32 + 368 / 5;
    stage_press(x0, y);
    stage_move(x0 + 184, y + 4);
    stage_release();
    stage_run(200);
    CHECK(n_got >= 2 && n_got <= 4);                       /* 120 毫秒里拖完：按 10 次一秒的上限，中间最多两次，松手补一次 */
    for (int i = 0; i < n_got; i++) { CHECK_INT(got[i].type, PN_IN_SET_VALUE); CHECK_INT(got[i].a, 1001); }
    CHECK(abs(got[n_got - 1].b - 70) <= 2);
    CHECK_INT(lv_obj_get_scroll_y(R.list), 0);
    fresh();
    /* 按住不放时核心回传旧值，不许把钮拽回去 */
    lv_obj_t *s = NULL;
    for (uint32_t i = 1; i < lv_obj_get_child_count(R.list); i++) {
        lv_obj_t *row = lv_obj_get_child(R.list, (int32_t)i);
        for (uint32_t k = 0; k < lv_obj_get_child_count(row); k++) if (lv_obj_check_type(lv_obj_get_child(row, (int32_t)k), &lv_slider_class)) s = lv_obj_get_child(row, (int32_t)k);
    }
    REQUIRE(s);
    stage_press(x0 + 184, y);
    stage_move(x0 + 100, y);
    int held = lv_slider_get_value(s);
    CHECK(abs(held - 47) <= 3);
    rows[1].pct = 70;
    pn_rows_set(&R, rows, 8, 0, true);
    CHECK_INT(lv_slider_get_value(s), held);
    stage_release();
    stage_run(100);
    REQUIRE(n_got > 0);
    CHECK_INT(got[n_got - 1].b, held);                     /* 最后报的就是松手时的值 */
    end();
}

PN_TEST(buttons)
{
    board();
    pn_btns_t b;
    pn_btns_make(&b, top, PN_BTN_MAIN, PN_BTN_SUB, PN_T_SUB_B);
    pn_on_tap(b.yes, PN_IN_PRIMARY, 0, NULL);
    pn_on_tap(b.no, PN_IN_SECONDARY, 0, NULL);
    pn_btn_vm_t y = { .label = "确认", .on = true }, n = { .label = "一二三四五六七八", .on = true }, none = { 0 };
    CHECK_INT(pn_btns_set(&b, &y, &n, 24, 100, 432, 60, 28, 12), 60);
    tap_obj(b.yes); ONLY(PN_IN_PRIMARY, 0);
    tap_obj(b.no); ONLY(PN_IN_SECONDARY, 0);
    CHECK(lv_obj_get_width(b.yes) >= DP(432) * 2 / 5 - DP(12));       /* 次钮再长，主钮也还有四成 */
    y.on = false;
    pn_btns_set(&b, &y, &n, 24, 100, 432, 60, 28, 12);
    tap_obj(b.yes); NOTHING();
    CHECK_INT(pn_btns_set(&b, &none, &n, 24, 100, 432, 60, 28, 12), 60);
    lv_obj_update_layout(top);
    CHECK_INT(lv_obj_get_width(b.no), DP(432));
    CHECK_INT(pn_btns_set(&b, &none, &none, 24, 100, 432, 60, 28, 12), 0);
    CHECK(lv_obj_is_hidden(b.yes) && lv_obj_is_hidden(b.no));
    end();
}

PN_TEST(chips)
{
    board();
    pn_chips_t c;
    pn_chips_make(&c, top, PN_CHIP_OV, 40);
    pn_chip_vm_t v[4] = { { .label = "两点到就行", .sel = true }, { .label = "舒适型" }, { .label = "带行李，后备箱要空" }, { .label = "不拼车" } };
    CHECK_INT(pn_chips_set(&c, v, 4, 24, 100, 300), 40);
    tap_obj(c.c[0]); ONLY(PN_IN_CHIP, 0);
    tap_obj(c.c[1]); ONLY(PN_IN_CHIP, 1);
    CHECK_INT(lv_obj_get_scroll_x(c.row), 0);
    swipe(280, 120, 120, 120);                              /* 放不下的可以左右滑，不会变成换菜单页 */
    CHECK(lv_obj_get_scroll_x(c.row) > 0);
    NOTHING();
    CHECK_INT(pn_chips_set(&c, v, 0, 24, 100, 300), 0);
    end();
}

PN_TEST(qr_code)
{
    board();
    lv_obj_t *q = pn_qr(top, 152, PN_C_BLACK, PN_C_WHITE);
    CHECK(pn_qr_set(q, "https://pisen.example/c/7QK2M9"));
    CHECK(!lv_obj_is_hidden(q));
    CHECK(!pn_qr_set(q, ""));
    CHECK(lv_obj_is_hidden(q));
    /* 模型里网址最长 128 字节，这么长也要编得出来 */
    char url[PN_S_URL];
    memset(url, 'a', sizeof url - 1);
    url[sizeof url - 1] = 0;
    CHECK(pn_qr_set(q, url));
    CHECK(!lv_obj_is_hidden(q));
    end();
}

PN_TEST(icons_all_there)
{
    begin();
    const lv_font_t *f = pn_icon_font(26);
    for (uint32_t i = 1; i < PN_IC_COUNT; i++) {
        lv_font_glyph_dsc_t g = { 0 };
        CHECK(lv_font_get_glyph_dsc(f, &g, PN_ICON_CP(i), 0) && g.resolved_font == f && g.box_w > 4 && g.box_h > 4);
        CHECK_INT(g.adv_w, DP(26));
    }
    end();
}

/* 会动的小零件：看不见就停，露出来接着动，删掉以后什么也不留 */
PN_TEST(moving_parts)
{
    board();
    pn_spinner(top, 24, 3, PN_C_AMB);
    pn_bars(top, 5, 5, 24, 5, PN_C_A);
    pn_think(top, PN_C_T2);
    pn_rings(top, 400, 400, 200, PN_C_A);
    pn_dot(top, 12, PN_C_A, true);
    stage_run(200);
    CHECK_INT(lv_anim_count_running(), 5);
    pn_show(top, false);
    stage_run(50);
    CHECK_INT(lv_anim_count_running(), 0);
    pn_show(top, true);
    stage_run(50);
    CHECK_INT(lv_anim_count_running(), 5);
    lv_obj_t *late = pn_dot(top, 12, PN_C_A, true);
    stage_run(500);
    CHECK(lv_obj_get_style_opa(late, 0) < 255);
    M.sys.reduce_motion = true;
    push();
    stage_run(50);
    CHECK_INT(lv_anim_count_running(), 0);
    CHECK_INT(lv_obj_get_style_opa(late, 0), 255);         /* 停在全亮，不是停在半暗 */
    M.sys.reduce_motion = false;
    push();
    lv_obj_invalidate(top);
    stage_run(50);
    CHECK_INT(lv_anim_count_running(), 6);
    lv_obj_clean(top);
    stage_run(50);
    CHECK_INT(lv_anim_count_running(), 0);
    end();
}

PN_MAIN()
