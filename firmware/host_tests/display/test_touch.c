/* CST3530：解帧、校验、换算、丢抬起兜底、重新初始化。假芯片按公开驱动的协议应答 */
#include "pn_test.h"
#include "touch_cst3530.h"

typedef struct {
    bool dead;                  /* 一律不应答 */
    bool rst_high;
    int rst_pulses;
    uint32_t log[256]; int n_log;
    uint32_t last;
    size_t off;                 /* 同一条命令可以分几次读 */
    uint8_t frame[CST_FRAME_MAX];
    uint8_t info[50];
    int acks, modes;
    uint32_t delay_ms;
} chip_t;

static bool c_tx(void *u, const uint8_t *d, size_t n)
{
    chip_t *c = u;
    if (c->dead || !c->rst_high) return false;
    CHECK_INT(n, 4);
    c->last = (uint32_t)d[0] << 24 | (uint32_t)d[1] << 16 | (uint32_t)d[2] << 8 | d[3];
    c->off = 0;
    if (c->n_log < 256) c->log[c->n_log++] = c->last;
    if (c->last == 0xD00002AB) { c->acks++; memset(c->frame, 0, sizeof(c->frame)); }
    if (c->last == 0xD0000100) c->modes++;
    return true;
}
static bool c_rx(void *u, uint8_t *d, size_t n)
{
    chip_t *c = u;
    if (c->dead || !c->rst_high) return false;
    memset(d, 0, n);
    const uint8_t *src = c->last == 0xD0070000 ? c->frame : c->last == 0xD0030000 ? c->info : NULL;
    size_t cap = c->last == 0xD0070000 ? sizeof(c->frame) : sizeof(c->info);
    if (src) { CHECK(c->off + n <= cap); memcpy(d, src + c->off, n); }
    c->off += n;
    return true;
}
static void c_rst(void *u, bool high) { chip_t *c = u; if (!high) { c->rst_pulses++; memset(c->frame, 0, sizeof(c->frame)); } c->rst_high = high; }
static void c_delay(void *u, uint32_t ms) { ((chip_t *)u)->delay_ms += ms; }

typedef struct { uint8_t id, ev; uint16_t x, y; } tp_t;
/* 独立造帧：字节位置照调研 08 §3.6 */
static void put(chip_t *c, int keys, int n, const tp_t *p)
{
    uint8_t *b = c->frame;
    memset(b, 0, sizeof(c->frame));
    b[2] = 0xFF; b[3] = (uint8_t)(keys << 4 | n);
    for (int i = 0; i < keys; i++) { b[4 + 5 * i] = 0x11; b[8 + 5 * i] = 0x17; }
    for (int i = 0; i < n; i++) {
        uint8_t *q = b + 4 + 5 * (keys + i);
        q[0] = (uint8_t)p[i].x; q[1] = (uint8_t)p[i].y; q[2] = 40;
        q[3] = (uint8_t)((p[i].x >> 8) | (p[i].y >> 8) << 4);
        q[4] = (uint8_t)(p[i].ev << 4 | p[i].id);
    }
    unsigned s = 0x55;
    for (int i = 0; i < 5 * (keys + n); i++) s += b[4 + i];
    b[0] = (uint8_t)s; b[1] = (uint8_t)(s >> 8);
}

static void chip_init(chip_t *c, uint16_t res_x, uint16_t res_y)
{
    memset(c, 0, sizeof(*c));
    c->rst_high = true;
    c->info[0] = 0x0E; c->info[1] = 0x22; c->info[2] = 0xCA; c->info[3] = 0xCA;
    c->info[28] = (uint8_t)res_x; c->info[29] = (uint8_t)(res_x >> 8);
    c->info[30] = (uint8_t)res_y; c->info[31] = (uint8_t)(res_y >> 8);
    c->info[32] = 4; c->info[33] = 3; c->info[48] = 12; c->info[49] = 16;
}
static cst_t drv(chip_t *c)
{
    return (cst_t){ .io = { c_tx, c_rx, c_rst, c_delay, c },
                    .map = { .out_w = 768, .out_h = 1024, .res_crossed = true } };
}
static const tp_t down1 = { 1, 1, 384, 512 }, up1 = { 1, 0, 384, 512 };

PN_TEST(start_reads_chip_info)
{
    chip_t c; chip_init(&c, 1024, 768);
    cst_t t = drv(&c);
    CHECK(cst_start(&t, 0));
    CHECK(t.ok);
    CHECK_INT(t.info.chip, 0xCACA220E);
    CHECK_INT(t.info.res_x, 1024); CHECK_INT(t.info.res_y, 768);
    CHECK_INT(t.info.tx, 12); CHECK_INT(t.info.rx, 16);
    CHECK_INT(t.info.fw, 0x0304);
    /* 正常模式：先两次 0400，再 0000、0C00、0100 */
    const uint32_t want[] = { 0xD0000400, 0xD0000400, 0xD0000000, 0xD0000C00, 0xD0000100, 0xD0030000 };
    for (int i = 0; i < 6; i++) CHECK_INT(c.log[i], want[i]);
    CHECK_INT(c.log[c.n_log - 1], 0xD0000100);
}

PN_TEST(no_answer_means_no_touch)
{
    chip_t c; chip_init(&c, 1024, 768); c.dead = true;
    cst_t t = drv(&c);
    CHECK(!cst_start(&t, 0));
    CHECK(!t.ok);
    chip_init(&c, 1024, 768); c.info[2] = 0x12;                 /* 有应答但不是这颗芯片 */
    t = drv(&c);
    CHECK(!cst_start(&t, 0));
}

PN_TEST(press_move_release)
{
    chip_t c; chip_init(&c, 1024, 768);
    cst_t t = drv(&c);
    cst_start(&t, 0);
    int a0 = c.acks;
    put(&c, 0, 1, &down1);
    cst_poll(&t, true, 10);
    CHECK(t.down); CHECK_INT(t.x, 384); CHECK_INT(t.y, 512);
    CHECK_INT(c.acks, a0 + 1);                                  /* 读完一帧必须应答 */
    tp_t mv = { 1, 2, 767, 1023 };
    put(&c, 0, 1, &mv);
    cst_poll(&t, true, 20);
    CHECK(t.down); CHECK_INT(t.x, 767); CHECK_INT(t.y, 1023);
    put(&c, 0, 1, &up1);
    cst_poll(&t, true, 30);
    CHECK(!t.down); CHECK_INT(t.x, 767); CHECK_INT(t.y, 1023);  /* 抬起保留最后的位置 */
    CHECK_INT(t.n.frames, 3); CHECK_INT(t.n.lost, 0);
}

PN_TEST(idle_does_not_touch_the_bus)
{
    chip_t c; chip_init(&c, 1024, 768);
    cst_t t = drv(&c);
    cst_start(&t, 0);
    int n = c.n_log;
    for (int ms = 16; ms < 2000; ms += 16) cst_poll(&t, false, ms);
    CHECK_INT(c.n_log, n);
    cst_poll(&t, false, 2000);
    CHECK_INT(c.n_log, n + 1);
    CHECK_INT(c.log[n], 0xD0040400);
}

PN_TEST(lost_release_after_80ms)
{
    chip_t c; chip_init(&c, 1024, 768);
    cst_t t = drv(&c);
    cst_start(&t, 0);
    put(&c, 0, 1, &down1);
    cst_poll(&t, true, 100);
    CHECK(t.down);
    for (int ms = 116; ms <= 180; ms += 16) { cst_poll(&t, false, ms); CHECK(t.down); }
    cst_poll(&t, false, 181);
    CHECK(!t.down); CHECK_INT(t.n.lost, 1);
    CHECK_INT(t.n.reinit, 0);                                   /* 空帧不算芯片坏 */
}

PN_TEST(second_finger_does_not_steal)
{
    chip_t c; chip_init(&c, 1024, 768);
    cst_t t = drv(&c);
    cst_start(&t, 0);
    put(&c, 0, 1, &down1);
    cst_poll(&t, true, 10);
    const tp_t two[2] = { { 2, 1, 10, 10 }, { 1, 2, 400, 600 } };
    put(&c, 0, 2, two);
    cst_poll(&t, true, 20);
    CHECK(t.down); CHECK_INT(t.x, 400); CHECK_INT(t.y, 600);    /* 还是跟着 1 号手指 */
    const tp_t two_up[2] = { { 2, 2, 10, 10 }, { 1, 0, 400, 600 } };
    put(&c, 0, 2, two_up);
    cst_poll(&t, true, 30);
    CHECK(!t.down);
}

PN_TEST(five_points_and_keys)
{
    chip_t c; chip_init(&c, 1024, 768);
    cst_frame_t f;
    tp_t p[5];
    for (int i = 0; i < 5; i++) p[i] = (tp_t){ (uint8_t)(i + 1), 1, (uint16_t)(100 * i + 300), (uint16_t)(200 * i + 17) };
    put(&c, 0, 5, p);
    CHECK_INT(cst_frame_len(c.frame), 29);
    CHECK_INT(cst_parse(c.frame, 29, &f), CST_RD_OK);
    CHECK_INT(f.n, 5);
    for (int i = 0; i < 5; i++) { CHECK_INT(f.pt[i].x, p[i].x); CHECK_INT(f.pt[i].y, p[i].y); CHECK_INT(f.pt[i].id, p[i].id); }
    put(&c, 1, 1, p);                                           /* 按键排在手指前面 */
    CHECK_INT(cst_frame_len(c.frame), 14);
    CHECK_INT(cst_parse(c.frame, 14, &f), CST_RD_OK);
    CHECK_INT(f.n, 1); CHECK_INT(f.pt[0].x, 300); CHECK_INT(f.pt[0].y, 17);
    CHECK_INT(cst_parse(c.frame, 9, &f), CST_RD_SUM);           /* 只读了一半 */
    c.frame[3] = 6;                                             /* 点数不像话 */
    CHECK_INT(cst_frame_len(c.frame), 0);
    CHECK_INT(cst_parse(c.frame, 29, &f), CST_RD_SUM);
    c.frame[3] = 0xFF;
    CHECK_INT(cst_parse(c.frame, 29, &f), CST_RD_SUM);
}

PN_TEST(checksum_covers_points_only)
{
    chip_t c; chip_init(&c, 1024, 768);
    cst_frame_t f;
    /* 手算：0x55 + 80 + 00 + 28 + 21 + 11 = 0x12F */
    const uint8_t golden[9] = { 0x2F, 0x01, 0xFF, 0x01, 0x80, 0x00, 0x28, 0x21, 0x11 };
    CHECK_INT(cst_parse(golden, 9, &f), CST_RD_OK);
    CHECK_INT(f.pt[0].x, 384); CHECK_INT(f.pt[0].y, 512); CHECK_INT(f.pt[0].id, 1); CHECK(f.pt[0].down);
    put(&c, 0, 1, &down1);
    for (int i = 0; i < 9; i++) {
        uint8_t b[9];
        memcpy(b, c.frame, 9);
        b[i] ^= 0x04;
        cst_rd_t r = cst_parse(b, 9, &f);
        if (i == 2) CHECK_INT(r, CST_RD_IDLE);                  /* 类型变了，不是坐标帧 */
        else CHECK(r != CST_RD_OK);
    }
    const uint8_t gesture[9] = { 0, 0, 0xF0, 0x01 }, zero[9] = { 0 };
    CHECK_INT(cst_parse(gesture, 9, &f), CST_RD_IDLE);
    CHECK_INT(cst_parse(zero, 9, &f), CST_RD_IDLE);
}

PN_TEST(mapping)
{
    cst_info_t info = { .res_x = 2048, .res_y = 1536 };
    cst_map_t m = { .out_w = 768, .out_h = 1024, .res_crossed = true };
    uint16_t x, y;
    cst_map(&m, &info, 768, 1024, &x, &y);    CHECK_INT(x, 384); CHECK_INT(y, 512);
    cst_map(&m, &info, 0, 0, &x, &y);         CHECK_INT(x, 0);   CHECK_INT(y, 0);
    cst_map(&m, &info, 1536, 2048, &x, &y);   CHECK_INT(x, 767); CHECK_INT(y, 1023);    /* 正好等于量程也不许出界 */
    cst_map(&m, &info, 4095, 4095, &x, &y);   CHECK_INT(x, 767); CHECK_INT(y, 1023);
    m.mirror_x = true;
    cst_map(&m, &info, 0, 1024, &x, &y);      CHECK_INT(x, 767); CHECK_INT(y, 512);
    m.mirror_x = false; m.mirror_y = true;
    cst_map(&m, &info, 0, 0, &x, &y);         CHECK_INT(x, 0);   CHECK_INT(y, 1023);
    /* 芯片的 x 沿屏的竖边：量程跟着轴一起换 */
    m = (cst_map_t){ .out_w = 768, .out_h = 1024, .swap_xy = true, .res_crossed = false };
    cst_map(&m, &info, 1024, 768, &x, &y);    CHECK_INT(x, 384); CHECK_INT(y, 512);
    cst_map(&m, &info, 2047, 0, &x, &y);      CHECK_INT(x, 0);   CHECK_INT(y, 1023);
    info.res_x = info.res_y = 0;                                /* 芯片没报量程：当成像素 */
    m = (cst_map_t){ .out_w = 768, .out_h = 1024 };
    cst_map(&m, &info, 100, 900, &x, &y);     CHECK_INT(x, 100); CHECK_INT(y, 900);
    cst_map(&m, &info, 800, 1100, &x, &y);    CHECK_INT(x, 767); CHECK_INT(y, 1023);
}

PN_TEST(chip_dies_and_comes_back)
{
    chip_t c; chip_init(&c, 1024, 768);
    cst_t t = drv(&c);
    cst_start(&t, 0);
    put(&c, 0, 1, &down1);
    cst_poll(&t, true, 10);
    CHECK(t.down);
    c.dead = true;
    int64_t ms = 10;
    for (int i = 0; i < 4; i++) { cst_poll(&t, true, ms += 10); CHECK_INT(t.st, CST_ST_RUN); }
    cst_poll(&t, true, ms += 10);                               /* 连续第 5 次 */
    CHECK_INT(t.st, CST_ST_RST_LO);
    CHECK(!t.down); CHECK(!c.rst_high); CHECK_INT(t.n.reinit, 1); CHECK_INT(t.n.io_err, 5);
    cst_poll(&t, true, ms + 9);  CHECK(!c.rst_high);            /* 复位低满 10 ms 才放开 */
    cst_poll(&t, true, ms += 10); CHECK(c.rst_high);
    cst_poll(&t, true, ms + 49); CHECK_INT(t.st, CST_ST_RST_HI);
    cst_poll(&t, true, ms += 50);                               /* 还是没应答 → 隔 5 秒再来 */
    CHECK_INT(t.st, CST_ST_WAIT); CHECK(!t.ok);
    cst_poll(&t, true, ms + 4999); CHECK_INT(c.rst_pulses, 1);
    c.dead = false;
    cst_poll(&t, false, ms += 5000); CHECK_INT(c.rst_pulses, 2);
    cst_poll(&t, false, ms += 10);
    cst_poll(&t, false, ms += 50);
    CHECK_INT(t.st, CST_ST_RUN); CHECK(t.ok);
    put(&c, 0, 1, &down1);
    cst_poll(&t, true, ms += 10);
    CHECK(t.down);
}

PN_TEST(one_good_frame_clears_the_count)
{
    chip_t c; chip_init(&c, 1024, 768);
    cst_t t = drv(&c);
    cst_start(&t, 0);
    int64_t ms = 0;
    for (int i = 0; i < 40; i++) {
        c.dead = i % 5 != 4;                                    /* 坏四次好一次，永远凑不满五次 */
        put(&c, 0, 1, &down1);
        cst_poll(&t, true, ms += 10);
    }
    CHECK_INT(t.n.reinit, 0); CHECK_INT(t.n.io_err, 32);
}

PN_TEST(bad_checksum_counts)
{
    chip_t c; chip_init(&c, 1024, 768);
    cst_t t = drv(&c);
    cst_start(&t, 0);
    for (int i = 0; i < 5; i++) { put(&c, 0, 1, &down1); c.frame[0] ^= 1; cst_poll(&t, true, 10 + i * 10); }
    CHECK_INT(t.n.bad_sum, 5); CHECK_INT(t.n.reinit, 1); CHECK(!t.down);
}

PN_TEST(silent_death_found_by_health_check)
{
    chip_t c; chip_init(&c, 1024, 768);
    cst_t t = drv(&c);
    cst_start(&t, 0);
    c.dead = true;
    int64_t ms = 0;
    while (ms < 2000 + 16 * 8 && t.st == CST_ST_RUN) cst_poll(&t, false, ms += 16);
    CHECK_INT(t.st, CST_ST_RST_LO);                             /* 没有中断也能在 2 秒多一点发现 */
    CHECK_INT(t.n.reinit, 1);
}

static bool irq_ok(void *u, uint32_t ms) { (void)u; CHECK_INT(ms, 100); return true; }
static bool irq_never(void *u, uint32_t ms) { (void)u; (void)ms; return false; }
PN_TEST(raw_read_returns_to_normal)
{
    chip_t c; chip_init(&c, 1024, 768);
    cst_t t = drv(&c);
    cst_start(&t, 0);
    int n = c.n_log, modes = c.modes;
    uint8_t raw[384];
    CHECK(cst_raw(&t, raw, sizeof(raw), irq_ok));
    const uint32_t want[] = { 0xD00002AB, 0xD00001AB, 0xD0110000, 0xD00002AB };
    for (int i = 0; i < 4; i++) CHECK_INT(c.log[n + i], want[i]);
    CHECK_INT(c.modes, modes + 1);
    CHECK(!cst_raw(&t, raw, sizeof(raw), irq_never));
    CHECK_INT(c.modes, modes + 2);                              /* 失败也要回到正常模式 */
}

PN_MAIN()
