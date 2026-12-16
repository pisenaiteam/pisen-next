#include "touch_cst3530.h"
#include <string.h>

#define CMD_POINTS   0xD0070000u
#define CMD_ACK      0xD00002ABu        /* 读完一帧必须写它，不然芯片不出下一帧 */
#define CMD_INFO     0xD0030000u
#define CMD_HEALTH   0xD0040400u
#define CMD_DEBUG    0xD00001ABu
#define CMD_RAW      0xD0110000u

static bool cmd(cst_t *t, uint32_t c)
{
    uint8_t b[4] = { (uint8_t)(c >> 24), (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c };
    return t->io.tx(t->io.u, b, sizeof(b));
}

static bool query(cst_t *t, uint32_t c, uint8_t *out, size_t n) { return cmd(t, c) && t->io.rx(t->io.u, out, n); }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)le16(p) | (uint32_t)le16(p + 2) << 16; }

size_t cst_frame_len(const uint8_t head[CST_HEAD_LEN])
{
    unsigned n = (head[3] & 0x0Fu) + (head[3] >> 4);    /* 手指 + 按键，按键排在前面 */
    if (n > CST_MAX_POINTS) return 0;
    return n <= 1 ? CST_HEAD_LEN : 4 + 5 * n;
}

cst_rd_t cst_parse(const uint8_t *buf, size_t n, cst_frame_t *out)
{
    memset(out, 0, sizeof(*out));
    size_t need = cst_frame_len(buf);
    if (!need || n < need) return CST_RD_SUM;
    unsigned fingers = buf[3] & 0x0Fu, keys = buf[3] >> 4;
    if (buf[2] != 0xFF || fingers + keys == 0) return CST_RD_IDLE;
    /* 和公开驱动的代码一致：从第 4 字节加起，第 2、3 字节不算进去 */
    uint16_t sum = 0x55;
    for (size_t i = 4; i < 4 + 5 * (fingers + keys); i++) sum = (uint16_t)(sum + buf[i]);
    if (sum != le16(buf)) return CST_RD_SUM;
    for (unsigned i = 0; i < fingers; i++) {
        const uint8_t *p = buf + 4 + 5 * (keys + i);
        out->pt[out->n++] = (cst_pt_t){
            .id = p[4] & 0x0F, .down = (p[4] >> 4) != 0,
            .x = (uint16_t)(p[0] | (p[3] & 0x0F) << 8), .y = (uint16_t)(p[1] | (p[3] & 0xF0) << 4), .pressure = p[2],
        };
    }
    return CST_RD_OK;
}

bool cst_parse_info(const uint8_t b[50], cst_info_t *out)
{
    memset(out, 0, sizeof(*out));
    if (b[2] != 0xCA || b[3] != 0xCA) return false;
    out->chip = le32(b);
    out->keys = b[27];
    out->res_x = le16(b + 28); out->res_y = le16(b + 30);
    out->fw = le32(b + 32); out->project = le32(b + 36);
    out->tx = b[48]; out->rx = b[49];
    return true;
}

static uint16_t scale(uint16_t v, uint16_t from, uint16_t to)
{
    uint32_t r = from ? (uint32_t)v * to / from : v;    /* 芯片没报量程就当成已经是像素 */
    return (uint16_t)(r >= to ? to - 1 : r);
}

void cst_map(const cst_map_t *m, const cst_info_t *info, uint16_t rx, uint16_t ry, uint16_t *x, uint16_t *y)
{
    uint16_t fx = m->res_crossed ? info->res_y : info->res_x;
    uint16_t fy = m->res_crossed ? info->res_x : info->res_y;
    if (m->swap_xy) {
        uint16_t v = rx; rx = ry; ry = v;
        v = fx; fx = fy; fy = v;
    }
    *x = scale(rx, fx, m->out_w);
    *y = scale(ry, fy, m->out_h);
    if (m->mirror_x) *x = (uint16_t)(m->out_w - 1 - *x);
    if (m->mirror_y) *y = (uint16_t)(m->out_h - 1 - *y);
}

static bool normal_mode(cst_t *t)
{
    /* 第一次可能只是把芯片叫醒，没应答不算错 */
    (void)cmd(t, 0xD0000400u);
    t->io.delay_ms(t->io.u, 2);
    return cmd(t, 0xD0000400u) && cmd(t, 0xD0000000u) && cmd(t, 0xD0000C00u) && cmd(t, 0xD0000100u);
}

bool cst_start(cst_t *t, int64_t now_ms)
{
    uint8_t b[50];
    bool ok = normal_mode(t);
    if (ok && !t->info.chip) {          /* 量程不会变，重新初始化时不用再读 */
        ok = false;
        for (int i = 0; i < 4 && !ok; i++) ok = query(t, CMD_INFO, b, sizeof(b)) && cst_parse_info(b, &t->info);
        ok = ok && normal_mode(t);
    }
    t->ok = ok;
    t->fails = 0;
    t->down = false;
    t->last_io_ms = now_ms;
    t->st = CST_ST_RUN;
    return ok;
}

static cst_rd_t read_frame(cst_t *t, cst_frame_t *f)
{
    uint8_t b[CST_FRAME_MAX] = { 0 };
    if (!query(t, CMD_POINTS, b, CST_HEAD_LEN)) return CST_RD_IO;
    size_t len = cst_frame_len(b);
    bool io = len <= CST_HEAD_LEN || t->io.rx(t->io.u, b + CST_HEAD_LEN, len - CST_HEAD_LEN);
    cst_rd_t r = io ? cst_parse(b, sizeof(b), f) : CST_RD_IO;
    if (!cmd(t, CMD_ACK)) r = CST_RD_IO;
    return r;
}

static void take(cst_t *t, const cst_frame_t *f, int64_t now_ms)
{
    const cst_pt_t *p = NULL;
    for (uint8_t i = 0; i < f->n && !p; i++)
        if (t->down ? f->pt[i].id == t->id : f->pt[i].down) p = &f->pt[i];
    if (!p) return;                     /* 正在跟的那根手指没在这一帧里：等它回来，或者等超时 */
    t->down = p->down;
    t->id = p->id;
    t->last_pt_ms = now_ms;
    if (p->down) cst_map(&t->map, &t->info, p->x, p->y, &t->x, &t->y);
}

static void fail(cst_t *t, int64_t now_ms)
{
    if (++t->fails < CST_FAILS_MAX) return;
    t->down = false;
    t->n.reinit++;
    t->io.rst(t->io.u, false);
    t->st = CST_ST_RST_LO;
    t->until = now_ms + 10;             /* 复位低 ≥ 8 ms */
}

void cst_poll(cst_t *t, bool irq, int64_t now_ms)
{
    /* 重新初始化分成几段走，不在图形库的任务里一次等 60 ms */
    if (t->st != CST_ST_RUN) {
        if (now_ms < t->until) return;
        switch (t->st) {
        case CST_ST_WAIT:   t->io.rst(t->io.u, false); t->st = CST_ST_RST_LO; t->until = now_ms + 10; break;
        case CST_ST_RST_LO: t->io.rst(t->io.u, true);  t->st = CST_ST_RST_HI; t->until = now_ms + 50; break;
        default:
            if (!cst_start(t, now_ms)) { t->st = CST_ST_WAIT; t->until = now_ms + CST_RETRY_MS; }
            break;
        }
        return;
    }

    if (irq || t->down) {
        cst_frame_t f;
        cst_rd_t r = read_frame(t, &f);
        t->last_io_ms = now_ms;
        if (r == CST_RD_OK) { t->n.frames++; t->fails = 0; take(t, &f, now_ms); }
        else if (r == CST_RD_IDLE) t->fails = 0;
        else {
            if (r == CST_RD_SUM) t->n.bad_sum++; else t->n.io_err++;
            /* 没有中断、只是按着时顺手去读，读到半新不旧的帧不能算芯片坏 */
            if (irq || r == CST_RD_IO) fail(t, now_ms);
        }
    } else if (now_ms - t->last_io_ms >= CST_HEALTH_MS) {
        uint8_t b[4];
        t->last_io_ms = now_ms;
        if (query(t, CMD_HEALTH, b, sizeof(b))) t->fails = 0;
        else { t->n.io_err++; fail(t, now_ms); if (t->st == CST_ST_RUN) t->last_io_ms = now_ms - CST_HEALTH_MS; }
    }
    if (t->down && now_ms - t->last_pt_ms > CST_LOST_MS) { t->down = false; t->n.lost++; }
}

bool cst_raw(cst_t *t, uint8_t *out, size_t n, bool (*wait_irq)(void *u, uint32_t ms))
{
    bool ok = cmd(t, CMD_ACK) && cmd(t, CMD_DEBUG) && wait_irq(t->io.u, 100) && query(t, CMD_RAW, out, n);
    (void)cmd(t, CMD_ACK);
    return normal_mode(t) && ok;
}
