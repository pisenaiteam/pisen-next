#include "c6f_flow.h"
#include <stdio.h>
#include "esp_loader.h"
#include "esp_loader_stubs.h"

#define ROM_BPS   115200                /* C6 的 ROM 和复位后的默认波特率 */
#define FAST_BPS  921600
#define EN_LOW_MS 10
#define STRAP_MS  50                    /* 放开复位以后启动脚还要压多久。C712 那颗 1 µF 让复位脚最晚 15.4 ms 才过门限，
                                         * 绑带还要再保持 3 ms，文档要求 ≥ 30（调研 08 §3.16） */
#define SYNC_MS   100
#define SYNC_N    5

typedef struct {
    esp_loader_port_t port;             /* 给 esp-serial-flasher 的那一面 */
    const c6f_hw_t *hw;
    const c6f_src_t *src;
    c6f_res_t *res;
    uint32_t end;                       /* 它的超时钟 */
    bool rescue, quiet, gated;
    uint32_t done, total;
    int pct;
} run_t;

static run_t *of(esp_loader_port_t *p) { return container_of(p, run_t, port); }

/* ---------- esp-serial-flasher 要的回调 ---------- */

static void op_enter(esp_loader_port_t *p)
{
    const c6f_hw_t *hw = of(p)->hw;
    hw->baud(hw->ctx, ROM_BPS);
    hw->boot(hw->ctx, true);
    hw->sleep(hw->ctx, 1);
    hw->en(hw->ctx, true);
    hw->sleep(hw->ctx, EN_LOW_MS);
    hw->en(hw->ctx, false);
    hw->sleep(hw->ctx, STRAP_MS);
    hw->boot(hw->ctx, false);
    hw->rx_drop(hw->ctx);               /* 复位前后的乱码和 ROM 的开场白 */
}

static void op_timer(esp_loader_port_t *p, uint32_t ms) { run_t *r = of(p); r->end = r->hw->now(r->hw->ctx) + ms; }

static uint32_t op_left(esp_loader_port_t *p)
{
    run_t *r = of(p);
    const int32_t d = (int32_t)(r->end - r->hw->now(r->hw->ctx));
    return d > 0 ? (uint32_t)d : 0;
}

static void op_delay(esp_loader_port_t *p, uint32_t ms) { of(p)->hw->sleep(of(p)->hw->ctx, ms); }

static void op_log(esp_loader_port_t *p, esp_loader_log_level_t lv, const char *fmt, va_list ap)
{
    run_t *r = of(p);
    char line[160];
    if (r->quiet) return;
    vsnprintf(line, sizeof line, fmt, ap);
    r->hw->log(r->hw->ctx, line);
}

static esp_loader_error_t op_baud(esp_loader_port_t *p, uint32_t bps)
{
    of(p)->hw->baud(of(p)->hw->ctx, bps);
    return ESP_LOADER_SUCCESS;
}

static esp_loader_error_t op_write(esp_loader_port_t *p, const uint8_t *d, uint16_t n, uint32_t ms)
{
    of(p)->hw->tx(of(p)->hw->ctx, d, n);
    return ESP_LOADER_SUCCESS;
}

static esp_loader_error_t op_read(esp_loader_port_t *p, uint8_t *d, uint16_t n, uint32_t ms)
{
    return of(p)->hw->rx(of(p)->hw->ctx, d, n, ms) == n ? ESP_LOADER_SUCCESS : ESP_LOADER_ERROR_TIMEOUT;
}

static const esp_loader_port_ops_t OPS = {
    .enter_bootloader = op_enter, .start_timer = op_timer, .remaining_time = op_left, .delay_ms = op_delay, .log = op_log,
    .change_transmission_rate = op_baud, .write = op_write, .read = op_read,
};

/* 只把 C6 的 stub 链进来，别的芯片的不要，省 80 KB */
static const esp_stub_t *c6_stub(esp_loader_t *ld, target_chip_t chip, void *ctx) { return chip == ESP32C6_CHIP ? &esp_stub_esp32c6 : NULL; }

/* ---------- 连上、写 ---------- */

static c6f_why_t connect(run_t *r, esp_loader_t *ld, bool stub)
{
    esp_loader_connect_args_t a = { .sync_timeout = SYNC_MS, .trials = SYNC_N };
    esp_loader_init_serial(ld, &r->port);
    const esp_loader_error_t e = stub ? esp_loader_connect_with_stub_provider(ld, &a, c6_stub, NULL) : esp_loader_connect(ld, &a);
    const target_chip_t t = esp_loader_get_target(ld);
    if (t == ESP_UNKNOWN_CHIP) return e == ESP_LOADER_ERROR_INVALID_TARGET ? C6F_NOT_C6 : C6F_NO_ROM;
    return t != ESP32C6_CHIP ? C6F_NOT_C6 : e ? C6F_TALK : C6F_OK;
}

static void step(run_t *r, uint32_t n)
{
    r->done += n;
    const int pct = (int)(r->done * 100ull / r->total);
    if (pct > r->pct) r->hw->pct(r->hw->ctx, r->pct = pct);
}

static c6f_why_t same(run_t *r, esp_loader_t *ld, const c6f_seg_t *g)
{
    const esp_loader_error_t e = esp_loader_flash_verify_known_md5(ld, g->at, g->len, (const uint8_t *)g->md5);
    return !e ? C6F_OK : e == ESP_LOADER_ERROR_INVALID_MD5 ? C6F_VERIFY : C6F_TALK;
}

static c6f_why_t put(run_t *r, esp_loader_t *ld, const c6f_seg_t *g)
{
    if (g->src == C6F_BLANK) {
        if (esp_loader_flash_erase_region(ld, g->at, g->len)) return C6F_TALK;
        step(r, g->len);
        return C6F_OK;
    }
    esp_loader_flash_cfg_t c = { .offset = g->at, .image_size = g->len, .block_size = (uint32_t)r->src->cap, .skip_verify = true };
    if (esp_loader_flash_start(ld, &c)) return C6F_TALK;
    for (uint32_t off = 0; off < g->len; off += c.block_size) {
        const uint32_t n = g->len - off < c.block_size ? g->len - off : c.block_size;
        if (r->src->read(r->src->u, g->src + off, r->src->buf, n)) return C6F_READ;
        if (esp_loader_flash_write(ld, &c, r->src->buf, n)) return C6F_TALK;
        step(r, n);
    }
    return esp_loader_flash_finish(ld, &c) ? C6F_TALK : C6F_OK;
}

static c6f_why_t segment(run_t *r, esp_loader_t *ld, const c6f_seg_t *g)
{
    r->quiet = true;                    /* 不一样是正常的，别让它打「MD5 不符」的错误日志 */
    c6f_why_t w = same(r, ld, g);
    r->quiet = false;
    if (!w) step(r, g->len);
    if (w != C6F_VERIFY) return w;
    if (!r->gated) {
        w = r->hw->gate(r->hw->ctx);
        if (w) return w;
        r->gated = true;
    }
    r->res->wrote += g->len;
    w = put(r, ld, g);
    return w ? w : same(r, ld, g);      /* MD5 是验镜像时算的：这期间读错了、或者镜像被人改了，也会在这里露出来 */
}

static int chip_read(void *u, uint32_t off, void *buf, size_t n) { return esp_loader_flash_read(u, buf, off, (uint32_t)n) ? PN_E_IO : PN_OK; }

/* 应用真的坏了吗。C6 的引导程序会把两个槽都试一遍，有一个完整它就起得来，链路不通就不是应用的事。
 * 和暂存的不是同一版也不许动：暂存的可能正是升级以后跑不起来、C6 自己退回去的那一版，写进去就真的救不回来了。
 * 只认读回来算的 SHA-256，所以完整的那份要整个读一遍，921600 下十几秒 */
static c6f_why_t app_broken(run_t *r, esp_loader_t *ld, const c6f_plan_t *p)
{
    const c6f_src_t chip = { chip_read, ld, r->src->crypto, r->src->buf, r->src->cap };
    for (int i = 0; i < 2; i++) {
        const c6f_why_t w = c6f_img_app(&chip, p->slot[i]);
        if (!w) return C6F_INTACT;
        if (w == C6F_READ) return C6F_TALK;
        if (w == C6F_MEM) return w;
    }
    return C6F_OK;
}

static c6f_why_t session(run_t *r, const c6f_plan_t *plan, uint32_t bps)
{
    esp_loader_t ld;
    r->res->bps = bps;
    r->done = 0;
    c6f_why_t w = connect(r, &ld, true);
    /* 它只管把两头的波特率都改掉，不看通不通。不通的话下一条命令就没有回应 */
    if (!w && bps != ROM_BPS && esp_loader_change_transmission_rate(&ld, bps)) w = C6F_TALK;
    for (int i = 0; !w && i < C6F_SEGS; i++) {
        if (i == C6F_OTADATA && r->rescue) w = app_broken(r, &ld, plan);
        if (!w) w = segment(r, &ld, &plan->seg[i]);
    }
    return w;
}

/* 所有出口都走这里。启动脚在 op_enter 里已经松开，这时复位就是正常启动。
 * 不等 C6 起来：接手的 plat_radio 会自己再复位一次，等够 1 秒 */
static void let_go(const c6f_hw_t *hw)
{
    hw->en(hw->ctx, true);
    hw->sleep(hw->ctx, EN_LOW_MS);
    hw->en(hw->ctx, false);
    hw->give(hw->ctx);
}

c6f_why_t c6f_flow_burn(const c6f_hw_t *hw, const c6f_src_t *src, const c6f_plan_t *plan, bool rescue, c6f_res_t *res)
{
    run_t r = { .port.ops = &OPS, .hw = hw, .src = src, .res = res, .rescue = rescue };
    for (int i = 0; i < C6F_SEGS; i++) r.total += plan->seg[i].len;
    *res = (c6f_res_t){ 0 };
    const uint32_t t0 = hw->now(hw->ctx);
    c6f_why_t w = hw->take(hw->ctx);
    if (w) return w;
    w = session(&r, plan, FAST_BPS);
    if (w == C6F_NO_ROM || w == C6F_TALK || w == C6F_VERIFY) {
        hw->log(hw->ctx, "没走通，用 115200 从头再来一遍");
        w = session(&r, plan, ROM_BPS);
    }
    if (w == C6F_INTACT && res->wrote) {                /* 该补的补好了，应用是完整的：要么本来就没坏，要么上一趟已经写完 */
        step(&r, r.total - r.done);
        w = C6F_OK;
    }
    let_go(hw);
    res->ms = hw->now(hw->ctx) - t0;
    return w;
}

c6f_why_t c6f_flow_probe(const c6f_hw_t *hw, c6f_chip_t *out)
{
    run_t r = { .port.ops = &OPS, .hw = hw };
    esp_loader_t ld;
    c6f_why_t w = hw->take(hw->ctx);
    if (w) return w;
    w = connect(&r, &ld, false);
    if (!w && (esp_loader_get_chip_revision(&ld, &out->rev) || esp_loader_read_mac(&ld, out->mac))) w = C6F_TALK;
    let_go(hw);
    return w;
}
