#include "fake_c6.h"
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_loader.h"
#include "esp_loader_stubs.h"
#include "esp_rom_crc.h"
#include "mk.h"

/* 烧录库的 SPI、SDIO 两种接法没拷进来（CMakeLists.txt），给链接器两个空的 */
const void *esp_loader_get_spi_ops(void) { return NULL; }
const void *esp_loader_get_sdio_ops(void) { return NULL; }

enum { FLASH_BEGIN = 2, FLASH_DATA, FLASH_END, MEM_BEGIN, MEM_END, MEM_DATA, SYNC, WRITE_REG, READ_REG, SPI_SET_PARAMS,
       SPI_ATTACH = 0x0D, CHANGE_BAUD = 0x0F, FLASH_MD5 = 0x13, SEC_INFO = 0x14, ERASE_REGION = 0xD1, READ_FLASH = 0xD2 };
#define SPI_BASE 0x60003000u

/* ---------- 发给主控：排上队，按波特率算什么时候到 ---------- */

static uint8_t noise(fake_c6_t *f) { return (uint8_t)((f->rnd = f->rnd * 1103515245u + 12345u) >> 16); }
static bool garbled(const fake_c6_t *f) { return f->host_bps != f->chip_bps || (f->fast_bad && f->chip_bps > 115200); }

static void out(fake_c6_t *f, uint8_t b)
{
    if (f->line_us < f->us) f->line_us = f->us;
    f->line_us += 10000000ull / f->chip_bps;
    f->q[f->qt % 16384].at = f->line_us;
    f->q[f->qt++ % 16384].b = garbled(f) ? noise(f) : b;
    if (f->qt - f->qh > 16384) abort();
}

static void slip(fake_c6_t *f, const uint8_t *p, size_t n)
{
    out(f, 0xC0);
    for (size_t i = 0; i < n; i++) {
        if (p[i] == 0xC0) { out(f, 0xDB); out(f, 0xDC); }
        else if (p[i] == 0xDB) { out(f, 0xDB); out(f, 0xDD); }
        else out(f, p[i]);
    }
    out(f, 0xC0);
}

static void say(fake_c6_t *f, const char *s) { while (*s) out(f, (uint8_t)*s++); }

/* 状态 ROM 是 4 个字节，stub 是 2 个 */
static void answer(fake_c6_t *f, uint8_t cmd, uint32_t value, const void *data, size_t n, uint8_t fail)
{
    uint8_t b[128] = { 1, cmd };
    const size_t st = f->mode == M_STUB ? 2 : 4;
    b[2] = (uint8_t)(n + st);
    mk_put32(b + 4, value);
    if (n) memcpy(b + 8, data, n);
    b[8 + n] = fail ? 1 : 0;
    b[9 + n] = fail;
    slip(f, b, 8 + n + st);
}

/* ---------- 闪存：擦成 1，写只能把 1 变 0 ---------- */

static void touch(fake_c6_t *f, uint32_t at, uint32_t n)
{
    if (at > sizeof f->flash || n > sizeof f->flash - at) abort();
    if ((at < 0xF000 && at + n > 0x9000) || at + n > 0x200000) f->outside++;
}

static void erase(fake_c6_t *f, uint32_t at, uint32_t n)
{
    touch(f, at, n);
    for (uint32_t s = at / 4096; s < (at + n + 4095) / 4096; s++) {
        memset(f->flash + s * 4096, 0xFF, 4096);
        f->erases[s]++;
    }
    f->us += (n + 4095) / 4096 * 2000;
}

static void program(fake_c6_t *f, uint32_t at, const uint8_t *p, uint32_t n)
{
    touch(f, at, n);
    for (uint32_t i = 0; i < n; i++) f->flash[at + i] &= p[i];
    if (f->fault == F_FLIP && f->cmds >= f->fault_at && !f->flipped) { f->flash[at + n / 2] ^= 0x10; f->flipped = true; }
}

/* ---------- 命令 ---------- */

static uint32_t reg_get(fake_c6_t *f, uint32_t a)
{
    if (a >= SPI_BASE && a < SPI_BASE + sizeof f->spi) return a == SPI_BASE ? 0 : f->spi[(a - SPI_BASE) / 4];
    if (a == 0x40001000) return f->chip_id == 13 ? 0x2CE0806F : 0x1B31506F;
    if (a == 0x600B0844) return 0x01C0DB02;                    /* MAC 里特意放 C0、DB，SLIP 要转义 */
    if (a == 0x600B0848) return 0x0000F0C6;
    return 0;
}

static void reg_set(fake_c6_t *f, uint32_t a, uint32_t v)
{
    if (a < SPI_BASE || a >= SPI_BASE + sizeof f->spi) return;
    f->spi[(a - SPI_BASE) / 4] = v;
    if (a == SPI_BASE && v == 1u << 18 && (f->spi[0x20 / 4] & 0xFF) == 0x9F) f->spi[0x58 / 4] = 0x164020;     /* 4 MB */
}

static void md5(fake_c6_t *f, uint32_t at, uint32_t n)
{
    uint8_t d[16];
    char hex[33];
    if (at > sizeof f->flash || n > sizeof f->flash - at) abort();
    EVP_Digest(f->flash + at, n, d, NULL, EVP_md5(), NULL);
    if (f->fault == F_MD5 && f->cmds >= f->fault_at) d[3] ^= 1;
    f->us += n / 4;                                            /* 大约 4 MB/s */
    if (f->mode == M_STUB) { answer(f, FLASH_MD5, 0, d, 16, 0); return; }
    for (int i = 0; i < 16; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    answer(f, FLASH_MD5, 0, hex, 32, 0);
}

static void start(fake_c6_t *f);

/* 往外读闪存：发一包，等对方回「一共收到多少」（4 个字节，不是命令）再发下一包，最后发全部内容的 MD5 */
static void read_next(fake_c6_t *f)
{
    if (f->rd_sent < f->rd_len) {
        const uint32_t left = f->rd_len - f->rd_sent, k = left < f->rd_block ? left : f->rd_block;
        f->us += k / 4;
        slip(f, f->flash + f->rd_at + f->rd_sent, k);
        f->rd_sent += k;
        return;
    }
    uint8_t d[16];
    EVP_Digest(f->flash + f->rd_at, f->rd_len, d, NULL, EVP_md5(), NULL);
    if (f->fault == F_MD5 && f->cmds >= f->fault_at) d[3] ^= 1;
    slip(f, d, 16);
    f->rd_len = 0;
}

static void command(fake_c6_t *f)
{
    const uint8_t *p = f->pkt, *d = p + 8;
    const bool ack = f->rd_len && f->pkt_n == 4;
    const uint8_t c = ack ? READ_FLASH : p[1];
    if (!ack && (f->pkt_n < 8 || p[0])) return;
    const uint32_t n = ack ? 0 : p[2] | p[3] << 8;
    if (!ack && n != f->pkt_n - 8) return;
    const uint32_t a0 = n >= 4 ? mk_get32(d) : 0, a1 = n >= 8 ? mk_get32(d + 4) : 0, a2 = n >= 12 ? mk_get32(d + 8) : 0, a3 = n >= 16 ? mk_get32(d + 12) : 0;
    const bool stub = f->mode == M_STUB;

    f->cmds++;
    const bool hit = f->fault && f->cmds >= f->fault_at && !f->broken;
    if (f->fault == F_DEAD && f->cmds >= f->fault_at) return;
    if (hit && f->fault == F_REBOOT) { f->broken = true; start(f); return; }
    if (hit && f->fault == F_MUTE1) { f->broken = true; return; }
    if (hit && f->fault == F_ERR1) { f->broken = true; answer(f, c, 0, NULL, 0, 0x06); return; }
    if (hit && f->fault == F_MUTE) return;
    if (hit && f->fault == F_ERR) { answer(f, c, 0, NULL, 0, 0x06); return; }

    if (ack) {
        if (mk_get32(p) == f->rd_sent) read_next(f);
        else f->rd_len = 0;
        return;
    }
    f->rd_len = 0;

    uint8_t fail = 0;
    switch (c) {
    case SYNC:
        for (int i = 0; i < 8; i++) answer(f, c, 0, NULL, 0, 0);
        return;
    case READ_REG: answer(f, c, reg_get(f, a0), NULL, 0, 0); return;
    case WRITE_REG: reg_set(f, a0, a1); break;
    case SEC_INFO: {
        if (f->no_sec_info) { fail = 0x05; break; }
        uint8_t r[20] = { [12] = f->chip_id };
        answer(f, c, 0, r, sizeof r, 0);
        return;
    }
    case MEM_BEGIN:
        if (stub || n != 16) fail = 5;
        f->mem_at = a3;
        break;
    case MEM_DATA: {
        /* 装进来的 stub 要和库里那份逐字节一样 */
        uint8_t sum = 0xEF;
        bool ok = false;
        for (uint32_t i = 16; i < n; i++) sum ^= d[i];
        for (size_t s = 0; s < esp_stub_esp32c6.segment_count; s++) {
            const esp_loader_bin_segment_t *g = &esp_stub_esp32c6.segments[s];
            const uint32_t off = f->mem_at - g->addr;
            ok |= f->mem_at >= g->addr && off <= g->size && a0 <= g->size - off && !memcmp(g->data + off, d + 16, a0);
        }
        if (!ok || a0 != n - 16 || sum != p[4]) { fail = 7; break; }
        f->mem_at += a0;
        f->mem_seen += a0;
        break;
    }
    case MEM_END: {
        uint32_t want = 0;
        for (size_t s = 0; s < esp_stub_esp32c6.segment_count; s++) want += esp_stub_esp32c6.segments[s].size;
        answer(f, c, 0, NULL, 0, 0);
        if (f->mem_seen == want && a1 == esp_stub_esp32c6.header.entrypoint) {
            f->mode = M_STUB;
            slip(f, (const uint8_t *)"OHAI", 4);
        }
        return;
    }
    case SPI_ATTACH: if (n != (stub ? 4 : 8)) fail = 5; break;
    case SPI_SET_PARAMS: if (n != 24 || a1 != 0x400000) fail = 5; break;
    case CHANGE_BAUD:
        answer(f, c, 0, NULL, 0, 0);
        f->us = f->line_us;                                    /* 回完话才换 */
        f->chip_bps = a0;
        return;
    case FLASH_BEGIN:
        if (n != (stub ? 16 : 20) || a1 != (a0 + a2 - 1) / a2) { fail = 5; break; }
        erase(f, a3, a0);
        f->fl_at = a3; f->fl_seq = 0; f->fl_left = a0; f->fl_block = a2;
        break;
    case FLASH_DATA: {
        uint8_t sum = 0xEF;
        for (uint32_t i = 16; i < n; i++) sum ^= d[i];
        if (a0 != n - 16 || sum != p[4]) { fail = 0xC1; break; }
        if (a1 != f->fl_seq || a0 > f->fl_block || a0 > f->fl_left) { fail = 0xC0; break; }
        program(f, f->fl_at, d + 16, a0);
        f->fl_at += a0; f->fl_left -= a0; f->fl_seq++;
        break;
    }
    case FLASH_END: if (f->fl_left) fail = 0xC8; break;
    case ERASE_REGION: if (!stub) { fail = 5; break; } erase(f, a0, a1); break;
    case FLASH_MD5: md5(f, a0, a1); return;
    case READ_FLASH:                                           /* 没对齐的真 stub 认不认不知道，这里一律不认，逼着读的人对齐 */
        if (!stub || n != 16 || !a1 || a3 != 1 || (a0 | a1) % 4 || a0 > sizeof f->flash || a1 > sizeof f->flash - a0) { fail = 5; break; }
        answer(f, c, 0, NULL, 0, 0);
        f->rd_at = a0; f->rd_len = a1; f->rd_sent = 0; f->rd_block = a2;
        read_next(f);
        return;
    default: fail = 0xC3;
    }
    answer(f, c, 0, NULL, 0, fail);
}

static void in(fake_c6_t *f, uint8_t b)
{
    if (f->mode != M_ROM && f->mode != M_STUB) return;         /* 应用不理串口 */
    if (garbled(f)) b = noise(f);
    if (b == 0xC0) {
        if (f->in_pkt && f->pkt_n) { f->in_pkt = false; command(f); }
        else f->in_pkt = true;
        f->pkt_n = 0;
        f->esc = false;
    } else if (f->in_pkt) {
        if (b == 0xDB) { f->esc = true; return; }
        if (f->esc) { b = b == 0xDC ? 0xC0 : 0xDB; f->esc = false; }
        if (f->pkt_n < sizeof f->pkt) f->pkt[f->pkt_n++] = b;
    }
}

/* ---------- 复位、启动 ---------- */

static void boot_app(fake_c6_t *f)
{
    f->mode = M_APP;
    if (!mk_boots(f->flash, 0x8000)) {
        /* 空片的 ROM 会一直刷这一句，正好拿来当噪声 */
        say(f, "invalid header: 0xffffffff\r\ninvalid header: 0xffffffff\r\ninvalid header: 0xffffffff\r\n");
        return;
    }
    say(f, "ESP-ROM:esp32c6-20220919\r\nrst:0x1 (POWERON),boot:0xc (SPI_FAST_FLASH_BOOT)\r\n");
    const int slot = mk_boots(f->flash + 0x20000, 0x1E0000) ? 0 : mk_boots(f->flash + 0x200000, 0x1E0000) ? 1 : -1;
    uint8_t *const o = f->flash + 0xF000;
    if (slot < 0 || mk_get32(o) != UINT32_MAX || mk_get32(o + 4096) != UINT32_MAX) return;
    /* otadata 是空的，又启动得了，引导程序就往里记一条「用的是这个槽」（bootloader_utility.c 的 set_actual_ota_seq） */
    mk_put32(o, (uint32_t)slot + 1);
    mk_put32(o + 24, 2);
    mk_put32(o + 28, esp_rom_crc32_le(UINT32_MAX, o, 4));
}

static void clear(fake_c6_t *f)
{
    f->chip_bps = 115200;
    f->in_pkt = f->esc = false;
    f->pkt_n = f->mem_seen = f->rd_len = 0;
    f->line_us = f->us;
}

/* 启动脚松着时重启：看门狗、掉电、正常复位 */
static void start(fake_c6_t *f) { clear(f); boot_app(f); }

/* 复位放开以后 16 ms 复位脚才过门限（C712 那颗 1 µF），那一刻看启动脚，还要再压住 3 ms 才算数 */
static void advance(fake_c6_t *f, uint64_t to)
{
    if (f->mode == M_STARTING && !f->en_low) {
        if (!f->hold_us && to >= f->sample_us) {
            f->us = f->sample_us;
            if (!f->boot_low) start(f);
            else f->hold_us = f->sample_us + 3000;
        }
        if (f->mode == M_STARTING && f->hold_us && to >= f->hold_us) {
            f->us = f->hold_us;
            clear(f);                                          /* 进下载模式不经过引导程序 */
            if (f->fault == F_MUTE || f->fault == F_ERR) f->broken = f->cmds >= f->fault_at;      /* 复位治好了 */
            f->mode = M_ROM;
            f->qt = f->qh;
            f->line_us = f->us + 40000;                        /* ROM 起来也要时间，开场白在主控放开启动脚以后才到 */
            say(f, "ESP-ROM:esp32c6-20220919\r\nBuild:Sep 19 2022\r\nrst:0x1 (POWERON),boot:0x4 (DOWNLOAD(USB/UART0/SDIO_REI_FEO))\r\nwaiting for download\r\n");
        }
    }
    if (to > f->us) f->us = to;
}

void fc_run(fake_c6_t *f, uint32_t ms) { advance(f, f->us + ms * 1000ull); }
void fc_power(fake_c6_t *f) { start(f); }

/* ---------- 接到 c6f_hw_t ---------- */

static c6f_why_t h_take(void *c)
{
    fake_c6_t *f = c;
    if (f->taken) abort();
    f->taken = !f->take_rc;
    return f->take_rc;
}
static void h_give(void *c) { fake_c6_t *f = c; if (!f->taken) abort(); f->taken = false; f->gives++; }
static c6f_why_t h_gate(void *c) { fake_c6_t *f = c; f->gates++; return f->gate_rc; }
static void h_pct(void *c, int p) { fake_c6_t *f = c; f->pct_back += p <= f->pct; f->pct = p; }
static void h_boot(void *c, bool low) { fake_c6_t *f = c; if (!f->taken) abort(); f->boot_low = low; if (!low && f->mode == M_STARTING && f->hold_us) start(f); }
static void h_en(void *c, bool low)
{
    fake_c6_t *f = c;
    if (!f->taken) abort();
    if (f->en_low && !low) { f->mode = M_STARTING; f->sample_us = f->us + 16000; f->hold_us = 0; }
    if (low) { f->mode = M_HELD; f->qh = f->qt; }
    f->en_low = low;
}
static void h_baud(void *c, uint32_t b) { ((fake_c6_t *)c)->host_bps = b; }
static void h_tx(void *c, const void *p, size_t n)
{
    fake_c6_t *f = c;
    if (!f->taken) abort();
    for (size_t i = 0; i < n; i++) { advance(f, f->us + 10000000ull / f->host_bps); in(f, ((const uint8_t *)p)[i]); }
}
static size_t h_rx(void *c, void *p, size_t n, uint32_t ms)
{
    fake_c6_t *f = c;
    const uint64_t end = f->us + ms * 1000ull;
    size_t k = 0;
    for (; k < n && f->qh != f->qt && f->q[f->qh % 16384].at <= end; k++) {
        advance(f, f->q[f->qh % 16384].at);
        ((uint8_t *)p)[k] = f->q[f->qh++ % 16384].b;
    }
    if (k < n) advance(f, end);
    return k;
}
static void h_drop(void *c) { fake_c6_t *f = c; while (f->qh != f->qt && f->q[f->qh % 16384].at <= f->us) f->qh++; }
static void h_sleep(void *c, uint32_t ms) { fc_run(c, ms); }
static uint32_t h_now(void *c) { return (uint32_t)(((fake_c6_t *)c)->us / 1000) + 0xFFFFF000u; }     /* 让它跑着跑着绕回 */
static void h_log(void *c, const char *s)
{
    fake_c6_t *f = c;
    const size_t k = strlen(f->log);
    snprintf(f->log + k, sizeof f->log - k, "%s\n", s);
}

void fc_hw(fake_c6_t *f, c6f_hw_t *hw)
{
    *hw = (c6f_hw_t){ .ctx = f, .take = h_take, .give = h_give, .gate = h_gate, .pct = h_pct, .boot = h_boot, .en = h_en, .baud = h_baud,
                      .tx = h_tx, .rx = h_rx, .rx_drop = h_drop, .sleep = h_sleep, .now = h_now, .log = h_log };
}

void fc_init(fake_c6_t *f)
{
    memset(f, 0, sizeof *f);
    memset(f->flash, 0xFF, sizeof f->flash);
    f->chip_id = 13;
    f->host_bps = f->chip_bps = 115200;
    f->rnd = 1;
    f->pct = -1;
    start(f);
}
