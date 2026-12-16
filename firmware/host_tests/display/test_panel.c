/* 屏参数表：缺什么就不许上电；亮度编码；帧率统计；按画面内容压亮度 */
#include "pn_test.h"
#include "panel_profile.h"
#include "disp_load.h"
#include "disp_stats.h"

static const panel_cmd_t no_cmd[1];

/* 一份编出来的完整参数，只用来测判断逻辑，不是任何真屏的数 */
static panel_profile_t full(void)
{
    panel_profile_t p = panel_dxq325101;
    p.lane_mbps = 1000;
    p.hsa = 10; p.hbp = 20; p.hfp = 30; p.vsa = 2; p.vbp = 4; p.vfp = 6;
    p.link_fmt = PANEL_FMT_RGB888;
    p.init = (panel_seq_t){ no_cmd, 0 };
    p.bright_bytes = 1; p.bright_max = 255;
    return p;
}

PN_TEST(real_panel_is_not_ready)
{
    char why[256];
    /* SSD2828 file does not specify the porches or the wire pixel format. */
    CHECK_INT(panel_missing(&panel_dxq325101, why, sizeof(why)), 2);
    CHECK_STR(why, "行场时序、像素格式");
    CHECK(!panel_ready(&panel_dxq325101));
    CHECK_INT(panel_dxq325101.hres, 768);
    CHECK_INT(panel_dxq325101.vres, 1024);
    CHECK_INT(panel_dxq325101.lanes, 2);
}

PN_TEST(sd5207_reference_payloads)
{
    const panel_profile_t *p = &panel_dxq325101;
    const uint8_t expected[][5] = {
        {0xF0,3,0xA5,0x0F,0xF0}, {0x6A,1,0x11}, {0x51,2,0x03,0xFF},
        {0x35,1,0}, {0x53,1,0x20},
    };
    CHECK_INT(p->lane_mbps, 850);
    CHECK(p->nonburst_sync_pulses);
    CHECK_INT(p->init.n, 5);
    for (unsigned i=0; i<5 && i<p->init.n; ++i) {
        const panel_cmd_t *c=&p->init.cmds[i];
        CHECK_INT(c->cmd, expected[i][0]);
        CHECK_INT(c->n, expected[i][1]);
        CHECK_INT(c->wait_ms, 0);
        CHECK(c->data && c->n == expected[i][1] && memcmp(c->data,expected[i]+2,c->n)==0);
    }
    CHECK_INT(p->cmd_slpout, 0x11); CHECK_INT(p->cmd_dispon, 0x29);
    CHECK_INT(p->cmd_dispoff, 0x28); CHECK_INT(p->cmd_slpin, 0x10);
    CHECK_INT(p->cmd_bright, 0x51);
    uint8_t bytes[2];
    for (int pct=0;pct<=101;++pct) {
        CHECK_INT(panel_bright(p,(uint8_t)pct,bytes),2);
        CHECK_INT(bytes[0]*256+bytes[1], pct>100 ? 1023 : (pct*1023+50)/100);
    }
}

PN_TEST(full_profile_is_ready) { panel_profile_t p = full(); CHECK(panel_ready(&p)); }

PN_TEST(every_field_is_required)
{
#define DROP(stmt, name) do { panel_profile_t p = full(); char why[256]; stmt; \
        CHECK_INT(panel_missing(&p, why, sizeof(why)), 1); CHECK_HAS(why, name); } while (0)
    DROP(p.init.cmds = NULL, "初始化命令");
    DROP(p.hsa = 0, "行场时序");
    DROP(p.hbp = 0, "行场时序");
    DROP(p.hfp = 0, "行场时序");
    DROP(p.vsa = 0, "行场时序");
    DROP(p.vbp = 0, "行场时序");
    DROP(p.vfp = 0, "行场时序");
    DROP(p.refresh_dhz = 0, "行场时序");
    DROP(p.link_fmt = PANEL_FMT_UNKNOWN, "像素格式");
    DROP(p.lane_mbps = 0, "通道速率");
    DROP(p.bright_bytes = 0, "亮度");
    DROP(p.bright_bytes = 3, "亮度");
    DROP(p.bright_max = 0, "亮度");
    DROP(p.cmd_slpin = 0, "睡眠");
    /* 填了数，但装不下像素：828 × 1036 × 60.5 Hz × 24 位 / 2 条 ≈ 623 Mbps */
    DROP(p.lane_mbps = 600, "装不下");
    panel_profile_t p = full();
    p.lane_mbps = 623;
    CHECK(panel_ready(&p));
    /* 常显命令没有不拦，只是退成降亮度 */
    CHECK(p.aod_on.cmds == NULL);
}

PN_TEST(missing_list_never_overflows)
{
    for (size_t n = 1; n < 100; n++) {
        char buf[104];
        memset(buf, 0x5A, sizeof(buf));
        CHECK_INT(panel_missing(&panel_dxq325101, buf, n), 2);
        CHECK(memchr(buf, 0, n) != NULL);
        CHECK_INT((uint8_t)buf[n], 0x5A);
    }
}

PN_TEST(pixel_clock)
{
    panel_profile_t p = full();
    CHECK_INT(panel_pclk_khz(&p), 828u * 1036u * 605u / 10000u);
    CHECK_INT(panel_lane_min_mbps(&p), 623);
    p.link_fmt = PANEL_FMT_RGB565;
    CHECK_INT(panel_lane_min_mbps(&p), 416);
}

PN_TEST(brightness_one_byte)
{
    panel_profile_t p = full();
    uint8_t b[2] = { 0xEE, 0xEE };
    CHECK_INT(panel_bright(&p, 0, b), 1);   CHECK_INT(b[0], 0);
    CHECK_INT(panel_bright(&p, 1, b), 1);   CHECK_INT(b[0], 3);
    CHECK_INT(panel_bright(&p, 50, b), 1);  CHECK_INT(b[0], 128);
    CHECK_INT(panel_bright(&p, 100, b), 1); CHECK_INT(b[0], 255);
    CHECK_INT(panel_bright(&p, 200, b), 1); CHECK_INT(b[0], 255);
    CHECK_INT(b[1], 0xEE);
    int last = -1;
    for (int i = 0; i <= 100; i++) { panel_bright(&p, (uint8_t)i, b); CHECK(b[0] > last); last = b[0]; }
}

PN_TEST(brightness_two_bytes)
{
    panel_profile_t p = full();
    uint8_t b[2];
    p.bright_bytes = 2; p.bright_max = 2047;
    CHECK_INT(panel_bright(&p, 100, b), 2); CHECK_INT(b[0], 0x07); CHECK_INT(b[1], 0xFF);   /* 公开驱动发的就是 07 FF */
    CHECK_INT(panel_bright(&p, 50, b), 2);  CHECK_INT(b[0] << 8 | b[1], 1024);
    CHECK_INT(panel_bright(&p, 1, b), 2);   CHECK_INT(b[0] << 8 | b[1], 20);
}

PN_TEST(fps_and_slow_frames)
{
    disp_stats_t s = { 0 };
    uint32_t t = 10000;
    for (int i = 0; i < 180; i++) { disp_stats_frame(&s, t, t + 12); t += 16; }     /* 62.5 帧每秒 */
    CHECK_INT(s.frames, 180);
    CHECK_INT(s.slow, 0);
    CHECK_INT(s.max_ms, 12);
    CHECK(disp_stats_fps(&s, t) >= 61 && disp_stats_fps(&s, t) <= 64);
    disp_stats_frame(&s, t, t + 33);        /* 正好不算慢 */
    disp_stats_frame(&s, t + 40, t + 74);   /* 34 ms 算慢 */
    CHECK_INT(s.slow, 1);
    CHECK_INT(s.max_ms, 34);
    CHECK_INT(disp_stats_fps(&s, t + 5000), 0);     /* 画面停了，帧率归零 */
    uint32_t t2 = t + 60000;
    disp_stats_frame(&s, t2, t2 + 10);
    CHECK_INT(disp_stats_fps(&s, t2 + 20), 0);      /* 隔了很久的第一帧不许拿上一段的数来充 */
    for (int i = 1; i < 60; i++) disp_stats_frame(&s, t2 + i * 33, t2 + i * 33 + 10);
    CHECK_INT(disp_stats_fps(&s, t2 + 60 * 33), 30);
}

#define FW 768
#define FH 1024
static uint16_t fb[FW * FH];
static void fill(int x0, int y0, int x1, int y1, uint16_t c)
{
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) fb[y * FW + x] = c;
}

PN_TEST(lit_ratio_follows_the_picture)
{
    fill(0, 0, FW, FH, 0);
    CHECK_INT(disp_lit(fb, FW, FH), 0);
    fill(0, 0, FW, FH, 0xFFFF);
    CHECK_INT(disp_lit(fb, FW, FH), 1000);
    fill(0, 0, FW, FH / 2, 0);
    CHECK_INT(disp_lit(fb, FW, FH), 500);                       /* 上半黑 */
    fill(0, 0, FW / 2, FH, 0); fill(FW / 2, 0, FW, FH, 0xFFFF);
    CHECK_INT(disp_lit(fb, FW, FH), 500);                       /* 左半黑 */
    fill(0, 0, FW, FH, (15 << 11) | (31 << 5) | 15);            /* 一半码值的灰，光强只有四分之一左右 */
    CHECK(disp_lit(fb, FW, FH) > 230 && disp_lit(fb, FW, FH) < 250);
    fill(0, 0, FW, FH, 0xF800); uint32_t r = disp_lit(fb, FW, FH);
    fill(0, 0, FW, FH, 0x07E0); uint32_t g = disp_lit(fb, FW, FH);
    fill(0, 0, FW, FH, 0x001F); uint32_t b = disp_lit(fb, FW, FH);
    CHECK_INT(r, b);
    CHECK(r + g + b >= 998 && r + g + b <= 1000);
}

PN_TEST(white_screen_never_runs_at_full_power)
{
    CHECK_INT(disp_mw(1000, 100), 1382);                        /* 屏规 p8 的全白典型值 */
    uint8_t p = disp_cap_pct(1000, 600, 100);                   /* 电量最高那一档的上限 0.60 W */
    CHECK_INT(p, 43);
    CHECK(disp_mw(1000, p) <= 600);
    CHECK_INT(disp_cap_pct(1000, 600, 30), 30);                 /* 本来就不亮，不动它 */
    CHECK_INT(disp_cap_pct(1000, 600, 50), p);                  /* 所以自检「亮度调节」不能用全白：50% 和 100% 会一样亮 */
    fill(0, 0, FW, FH, 0x8410);                                 /* 要用中灰 #808080，从 0 到 100% 都不用压 */
    for (int want = 0; want <= 100; want += 25) CHECK_INT(disp_cap_pct(disp_lit(fb, FW, FH), 600, want), want);
    CHECK_INT(disp_cap_pct(200, 600, 100), 100);                /* 深色界面给满 */
    CHECK_INT(disp_cap_pct(0, 600, 100), 100);
    CHECK_INT(disp_cap_pct(1000, 1, 100), 1);                   /* 再低也不许算成 0：0 会让屏像死了一样 */
    CHECK_INT(disp_cap_pct(1000, 600, 0), 0);
    for (uint32_t lit = 0; lit <= 1000; lit += 7)
        for (uint32_t cap = 100; cap <= 600; cap += 50) CHECK(disp_mw(lit, disp_cap_pct(lit, cap, 100)) <= cap);
}

PN_MAIN()
