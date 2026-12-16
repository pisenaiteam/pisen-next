/* serve_test.h —— 叫车、比价、名片、说话四个测试共用的小工具 */
#pragma once
#include "fake.h"

#define T0 1795673100LL                         /* 假平台开机那一刻，Unix 秒：2026-11-26 周四 14:05:00 +08:00 */

static inline int act_n(fake_t *f, uint8_t run) { int n = 0; for (int i = 0; i < f->sv.n_act; i++) n += f->sv.act[i].run == run; return n; }
/* 最后一次办这件事的动作；没有返回 NULL */
static inline pn_act_t *act_last(fake_t *f, uint8_t run) { for (int i = f->sv.n_act - 1; i >= 0; i--) if (f->sv.act[i].run == run) return &f->sv.act[i]; return NULL; }
static inline bool act_ok(fake_t *f, const pn_act_t *a) { return f->sv.act_confirmed[a->no - 1]; }
static inline const char *act_arg(fake_t *f, const pn_act_t *a) { return f->sv.act_arg[a->no - 1]; }
/* 手机回了话（heard）或者一直没回话、由 act 判了结果 */
static inline void act_put(fake_t *f, pn_act_t *a, uint8_t st, bool heard, const char *text)
{
    a->st = st; a->waiting = !heard; PN_COPY(a->text, text);
    pn_bus(f->c, PN_BUS_ACT, (int32_t)a->no, NULL);
    fake_settle(f);
}
/* 手机说没办成，带着原因代码（docs/05 的 svc 表） */
static inline void act_bad(fake_t *f, pn_act_t *a, const char *err, const char *text) { PN_COPY(a->err, err); act_put(f, a, PNE_ACT_ST_FAILED, true, text); }
static inline void link_to(fake_t *f, bool on) { f->sv.linked = on; pn_bus(f->c, PN_BUS_SESSION, on, NULL); fake_settle(f); }
static inline int pokes(fake_t *f) { int n = 0; const cJSON *p; for (int i = 0; (p = fake_push(f, "poke", i)) != NULL; i++) n += !strcmp(pn_js(p, "why", ""), "ride_poll"); return n; }
/* 盘上的小文件开头有一行校验（pn_safe_write 写的）。读的时候跳过；放离谱的内容进去时补一行对的，不然一开始就被当成坏文件扔了 */
static inline cJSON *doc_get(fake_t *f, const char *path)
{
    size_t n = 0; const char *d = (const char *)fake_fs_get(f, PN_VOL_DATA, path, &n), *p = d ? memchr(d, '\n', n) : NULL;
    return p ? cJSON_ParseWithLength(p + 1, n - (size_t)(p + 1 - d)) : NULL;
}
static inline void doc_put(fake_t *f, const char *path, const char *json)
{
    char b[2048]; size_t n = strlen(json);
    int h = snprintf(b, sizeof b, "PN1 1 %08x %u\n%s", (unsigned)pn_crc32(0, json, n), (unsigned)n, json);
    fake_fs_put(f, PN_VOL_DATA, path, b, (size_t)h);
}
static inline fake_t *up(void) { fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); return f; }
