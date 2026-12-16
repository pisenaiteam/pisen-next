/*
 * rig.h —— 收发测试共用：一份看得出错位的内容、几个文件来源、一台照 docs/02 §7 收文件的假手机。
 * 假的大数据通道只留最近 64 帧，所以每一步最多放 32 帧就看一次。
 */
#pragma once
#include "fake.h"
#include "pn_diag_gen.h"
#include <stdarg.h>

static inline uint8_t at(uint32_t i) { return (uint8_t)((i * 2654435761u) >> 13 ^ i >> 9); }
__attribute__((unused)) static uint8_t *blob(uint32_t n) { uint8_t *b = malloc(n + 1u); for (uint32_t i = 0; i < n; i++) b[i] = at(i); return b; }
__attribute__((unused)) static bool blob_ok(const uint8_t *b, uint32_t from, uint32_t to) { for (uint32_t i = from; i < to; i++) if (b[i] != at(i)) return false; return true; }

/* ---------- 文件来源 ---------- */
static char g_mem[70000]; static uint32_t g_mem_n; static int g_res_err; static uint32_t g_say_size;      /* g_say_size：登记的人说有多大，0 = 不知道 */
__attribute__((unused)) static int res_sd(pn_core_t *c, void *st, const char *id, const char *file, pn_xfer_file_t *out)
{
    if (g_res_err) return g_res_err;
    if (!pn_id_ok(id) || !pn_id_ok(file)) return PN_E_ARG;
    out->vol = PN_VOL_SD; out->size = g_say_size; PN_FMT(out->path, "rec/%s/%s", id, file);
    return PN_OK;
}
__attribute__((unused)) static int res_data(pn_core_t *c, void *st, const char *id, const char *file, pn_xfer_file_t *out) { out->vol = PN_VOL_DATA; PN_FMT(out->path, "crash/%s", id); return PN_OK; }
__attribute__((unused)) static int res_mem(pn_core_t *c, void *st, const char *id, const char *file, pn_xfer_file_t *out) { out->mem = g_mem; out->size = g_mem_n; return PN_OK; }

__attribute__((unused)) static void sources(fake_t *f)
{
    pn_xfer_on(f->c, PNE_XFER_SRC_REC, res_sd, NULL); pn_xfer_on(f->c, PNE_XFER_SRC_CRASH, res_data, NULL); pn_xfer_on(f->c, PNE_XFER_SRC_MEMO, res_mem, NULL);
}
__attribute__((unused)) static fake_t *rig(void)
{
    fake_t *f = fake_new(NULL);
    g_res_err = 0; g_say_size = 0;
    fake_boot(f, PN_BOOT_POWER_ON);
    sources(f);
    f->sv.room = 0;
    return f;
}
/* 全都放开了没有：快档、不睡、收尾、读盘的活 */
#define CLEAN(f) do { CHECK(!pn_xfer_busy((f)->c)); CHECK_INT((f)->sv.n_fast, 0); CHECK_INT((f)->sv.n_no_sleep, 0); CHECK_INT((f)->sv.n_settling, 0); } while (0)

/* ---------- 手机那头 ---------- */
typedef struct { uint8_t id; uint32_t size, from, got, acked, crc; uint8_t *d; int seen, frames, dup, gap; bool last; } rcv_t;

__attribute__((unused)) static const char *ask(fake_t *f, const char *op, const char *fmt, ...)
{
    static const char *err; char t[256]; va_list v;
    va_start(v, fmt); vsnprintf(t, sizeof t, fmt, v); va_end(v);
    cJSON_Delete(fake_rpc(f, op, t, &err));
    return err;
}
/* off < 0 = 不带 */
__attribute__((unused)) static const char *open_at(fake_t *f, rcv_t *r, const char *src, const char *id, const char *file, int64_t off)
{
    const char *err; char t[256]; cJSON *a;
    if (off < 0) PN_FMT(t, "{\"src\":\"%s\",\"id\":\"%s\",\"file\":\"%s\"}", src, id, file);
    else PN_FMT(t, "{\"src\":\"%s\",\"id\":\"%s\",\"file\":\"%s\",\"off\":%lld}", src, id, file, (long long)off);
    memset(r, 0, sizeof *r); r->seen = f->sv.n_bulk;
    a = fake_rpc(f, "file_open", t, &err);
    r->id = (uint8_t)pn_jn(a, "xfer", 0); r->size = (uint32_t)pn_jn(a, "size", 0);
    r->from = r->got = r->acked = off > 0 ? (uint32_t)off : 0; r->d = calloc(1, r->size + 1u);
    cJSON_Delete(a);
    return err;
}
__attribute__((unused)) static void pull(fake_t *f, rcv_t *r)
{
    if (f->sv.n_bulk - r->seen > 64) fake_bad(f, "帧太多，没来得及看：%d", f->sv.n_bulk - r->seen);
    for (; r->seen < f->sv.n_bulk; r->seen++) {
        const uint8_t *d = f->sv.bulk[r->seen % 64].d; const size_t n = f->sv.bulk[r->seen % 64].n; pn_fhdr_t h;
        if (!pn_fhdr_get(d, n, &h) || h.magic != PN_MAGIC_FILE || h.id != r->id) continue;
        const uint32_t off = h.seq | (uint32_t)h.total << 16, k = (uint32_t)n - PN_FRAME_HDR;
        r->frames++;
        if (off > r->got) { r->gap++; continue; }
        if (off < r->got) { r->dup++; continue; }
        if (off + k > r->size) { fake_bad(f, "发过头了：%u + %u > %u", off, k, r->size); return; }
        memcpy(r->d + off, d + PN_FRAME_HDR, k);
        r->crc = pn_crc32(r->crc, d + PN_FRAME_HDR, k); r->got += k; r->last = h.flags & PN_F_LAST;
    }
}
__attribute__((unused)) static const char *ack(fake_t *f, rcv_t *r) { r->acked = r->got; return ask(f, "xfer_ack", "{\"xfer\":%u,\"off\":%u,\"crc32\":%u}", r->id, (unsigned)r->got, (unsigned)r->crc); }
/* 收到 upto 为止，照规矩每半个窗口确认一次 */
__attribute__((unused)) static bool drain(fake_t *f, rcv_t *r, uint32_t upto)
{
    for (int idle = 0; r->got < upto && idle < 100; ) {
        const uint32_t was = r->got;
        fake_bulk_room(f, 32); fake_run(f, 2); pull(f, r);
        if (r->got - r->acked >= PN_LIM_XFER_WINDOW / 2 || (r->last && r->got == r->size)) CHECK_STR(ack(f, r), "ok");
        idle = r->got == was ? idle + 1 : 0;
    }
    return r->got >= upto;
}
__attribute__((unused)) static void bye(rcv_t *r) { free(r->d); r->d = NULL; }
