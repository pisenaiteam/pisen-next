/* ux_t.h —— ux 各个测试共用的小工具。 */
#pragma once
#include "fake.h"
#include "ux/pn_ux_i.h"

static inline void hap_clear(fake_t *f) { memset(f->hap, 0, sizeof f->hap); f->last_hap = PN_HAP_NONE; }
static inline int  hap_n(fake_t *f) { int n = 0; for (int i = 1; i < PN_HAP_COUNT; i++) n += f->hap[i]; return n; }
static inline void bus(fake_t *f, pn_bus_id_t id, int32_t n) { pn_bus(f->c, id, n, NULL); fake_settle(f); }
/* 开好机、动画放完、停在主页（或配对页、引导页） */
static inline void ready(fake_t *f) { fake_caps_all(f); fake_run(f, 3000); hap_clear(f); }
static inline fake_t *up(void) { fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); ready(f); return f; }
static inline void dark(fake_t *f) { pn_sleep_now(f->c); fake_settle(f); hap_clear(f); }
static inline void rec(fake_t *f, bool on) { f->sv.rec_on = on; bus(f, PN_BUS_REC, on); }
static inline void call(fake_t *f, bool on) { f->sv.call_on = on; bus(f, PN_BUS_CALL, on); }
static inline void go(fake_t *f, pn_page_t p, const char *arg) { pn_go(f->c, p, arg); fake_settle(f); }
static inline void ov(fake_t *f, pn_overlay_t o) { pn_ov_open(f->c, o); fake_settle(f); }
/* 没有短周期的定时器：除了每分钟的整点，核心至少能睡 30 秒（docs/07 第 3 节） */
static inline bool can_sleep(fake_t *f) { return pn_next_due(f->c) - f->now >= 30000; }
/* 某个模块的内存里还找不找得到这段字 */
static inline bool remembers(fake_t *f, const pn_module_t *m, const char *text) { return memmem(pn_state(f->c, m), m->state_size, text, strlen(text)) != NULL; }
