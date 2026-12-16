/* sys_test.h —— sys/ 几个测试共用的小工具。每个测试程序只有一个 .c，直接把函数放在这里 */
#pragma once
#include "fake.h"
#include "sys/pn_sys_i.h"

/* 一个只负责记内部通知的模块，借用 pn_mod_home 的位置 */
typedef struct { struct { uint8_t id; int32_t n; } b[2048]; int n; } ear_t;
static void ear_bus(pn_core_t *c, void *st, const pn_bus_t *b) { ear_t *e = st; if (e->n < 2048) { e->b[e->n].id = (uint8_t)b->id; e->b[e->n].n = b->n; } e->n++; }
const pn_module_t pn_mod_home = { .name = "ear", .state_size = sizeof(ear_t), .on_bus = ear_bus };

static inline ear_t *ear(fake_t *f) { return pn_state(f->c, &pn_mod_home); }
static inline void ear_clear(fake_t *f) { ear(f)->n = 0; }
static inline int heard(fake_t *f, pn_bus_id_t id) { int k = 0; ear_t *e = ear(f); for (int i = 0; i < PN_MIN(e->n, 2048); i++) k += e->b[i].id == id; return k; }
/* 最后一次收到的 n；没收到过是 -999 */
static inline int heard_n(fake_t *f, pn_bus_id_t id) { ear_t *e = ear(f); for (int i = PN_MIN(e->n, 2048) - 1; i >= 0; i--) if (e->b[i].id == id) return e->b[i].n; return -999; }

static inline fake_t *up(void) { fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); return f; }
static inline void batt(fake_t *f, int pct, bool ext) { pn_ev_t e = { .type = PN_EV_BATT }; e.u.batt.pct = (uint8_t)pct; e.u.batt.mv = (uint16_t)(3300 + pct * 9); e.u.batt.ext = ext; e.u.batt.temp_c = 31; fake_ev(f, e); }
static inline void ev_n(fake_t *f, pn_ev_type_t t, int n) { pn_ev_t e = { .type = t }; e.u.n = n; fake_ev(f, e); }
static inline void radio_boot(fake_t *f, const char *fw, bool time_ok) { pn_ev_t e = { .type = PN_EV_RADIO_BOOT }; PN_COPY(e.u.radio.fw, fw); e.u.radio.time_valid = time_ok; fake_ev(f, e); }
static inline void screen(fake_t *f, pn_screen_t v) { f->sv.screen = v; pn_bus(f->c, PN_BUS_SCREEN, v, NULL); fake_settle(f); }
static inline void link(fake_t *f, bool on) { f->sv.linked = on; pn_bus(f->c, PN_BUS_SESSION, on, NULL); fake_settle(f); }
static inline void bus(fake_t *f, pn_bus_id_t id, int n) { pn_bus(f->c, id, n, NULL); fake_settle(f); }
static inline void wipe(fake_t *f) { f->sv.wiping = true; pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_settle(f); }

static inline const pn_row_vm_t *row(fake_t *f, const char *id) { const pn_list_vm_t *l = &fake_m(f)->list; for (int i = 0; i < l->n; i++) if (!strcmp(l->rows[i].id, id)) return &l->rows[i]; return NULL; }
static inline const char *row_sub(fake_t *f, const char *id) { const pn_row_vm_t *r = row(f, id); return r ? r->sub : "(没有这一行)"; }
static inline const char *row_value(fake_t *f, const char *id) { const pn_row_vm_t *r = row(f, id); return r ? r->value : "(没有这一行)"; }
static inline int row_arg(fake_t *f, const char *id) { const pn_row_vm_t *r = row(f, id); return r ? r->arg : -32768; }

/* 最后一次打这个埋点的 a、ok；没打过返回 false */
static inline bool traced(fake_t *f, uint16_t code, bool *ok, int32_t *a, int32_t *b)
{
    for (int i = PN_MIN(f->sv.n_trace, 1024) - 1; i >= 0; i--) if (f->sv.trace[i].code == code) { if (ok) *ok = f->sv.trace[i].ok; if (a) *a = f->sv.trace[i].a; if (b) *b = f->sv.trace[i].b; return true; }
    return false;
}
static inline int traced_at(fake_t *f, uint16_t code) { for (int i = 0; i < PN_MIN(f->sv.n_trace, 1024); i++) if (f->sv.trace[i].code == code) return i; return -1; }
/* 放一份校验头正确的小文件（格式见 base/pn_safefile.c），内容随便：测「文件没坏，但里面的东西不对」 */
static inline void doc(fake_t *f, const char *path, const char *text)
{
    static char b[4096]; size_t n = strlen(text);
    int k = snprintf(b, sizeof b, "PN1 1 %08x %u\n", (unsigned)pn_crc32(0, text, n), (unsigned)n);
    memcpy(b + k, text, n);
    fake_fs_put(f, PN_VOL_DATA, path, b, (size_t)k + n);
}
static inline const char *file(fake_t *f, const char *path) { static char t[4096]; size_t n = 0; const uint8_t *d = fake_fs_get(f, PN_VOL_DATA, path, &n); if (!d) return ""; n = PN_MIN(n, sizeof t - 1); memcpy(t, d, n); t[n] = 0; return t; }
/* 副文案一行放不放得下：照 firmware/ui/src/w/row.c 的排法算。它现在用 18 号字，字样表（pn_theme.h）给列表副行定的是 20 号，按大的算：
 * 中文一个 20，半角 12，空格 6 */
static inline int text_w(const char *t) { int w = 0; for (const uint8_t *p = (const uint8_t *)t; *p; p++) if ((*p & 0xC0) != 0x80) w += *p == ' ' ? 6 : *p < 0x80 ? 12 : 20; return w; }
static inline void row_fits(const pn_row_vm_t *r)
{
    int right = r->kind == PN_ROW_SWITCH ? 432 - 18 - 64 - 14 : r->kind == PN_ROW_NAV ? 432 - 12 - 22 - 6 : 432 - 18;
    if (r->value[0]) right -= PN_MIN(text_w(r->value), 216) + 14;
    if (r->kind != PN_ROW_HEADER && r->kind != PN_ROW_SLIDER && text_w(r->sub) > right - (r->icon ? 68 : 18)) PN_FAIL_("「%s」下面的「%s」太长，要 %d，只有 %d", r->title, r->sub, text_w(r->sub), right - (r->icon ? 68 : 18));
}
static inline void rows_fit(fake_t *f) { const pn_list_vm_t *l = &fake_m(f)->list; CHECK(l->n > 0); for (int i = 0; i < l->n; i++) row_fits(&l->rows[i]); }
static inline int num(const cJSON *o, const char *k) { return (int)pn_jn(o, k, -999); }
static inline const cJSON *sub(const cJSON *o, const char *k) { return cJSON_GetObjectItemCaseSensitive(o, k); }
