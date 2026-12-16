/*
 * bd.h —— bind/ 的测试共用：真的 link 和 bind，对面是假手机。配对、验签、写记录都真的走一遍，没有捷径。
 */
#pragma once
#include "fake_phone.h"
#include "host_crypto.h"
#include "../link/spy.h"
#include "bind/pn_bind_i.h"

/* 还没绑定，停在配对页。要换平台接口的，先 fake_new、换好、再 bd_boot */
static inline fake_t *bd_boot(fake_t *f) { spy_clear(); fake_boot(f, PN_BOOT_POWER_ON); fake_in(f, PN_IN_GO, PN_PG_PAIR, 0, NULL); return f; }
static inline fake_t *bd_on(void) { return bd_boot(fake_new(NULL)); }
static inline void bd_off(fake_t *f) { phone_free(f); fake_free(f); }
static inline const pn_pair_vm_t *pg(fake_t *f) { return &fake_m(f)->pair; }

/* 连上、比过数字，等着写令牌 */
static inline phone_t *bd_enc(fake_t *f, uint8_t conn, uint8_t line) { phone_t *p = phone_new(f, conn, line); phone_up(p); phone_resume(p); if (!phone_pair(p, true, 1)) PN_FAIL_("没配上对：%s", p->why); return p; }
static inline phone_t *bd_owner(fake_t *f, uint8_t conn, uint8_t line) { phone_t *p = phone_new(f, conn, line); if (!phone_ready(p)) PN_FAIL_("没绑上"); return p; }

/* 直接看小数据里存着什么 */
static inline const void *bd_kv(fake_t *f, const char *k) { for (int i = 0; i < f->n_kv; i++) if (!strcmp(f->kv[i].k, k)) return f->kv[i].d; return NULL; }
static inline const pn_kv_bind_t *bd_rec(fake_t *f) { return bd_kv(f, PN_KV_BIND); }
static inline const pn_kv_ended_t *bd_end(fake_t *f) { return bd_kv(f, PN_KV_ENDED); }

/* 背夹的证明对不对：自己拿存着的设备密钥照 docs/02 §5.3 算一遍 */
static inline bool bd_mac(fake_t *f, const char *hex, const char *label, const void *a, size_t an, const void *b, size_t bn)
{
    const pn_kv_id_t *id = bd_kv(f, PN_KV_ID); uint8_t m[128], want[32], got[32]; size_t n = strlen(label);
    if (!id || !hex || !pn_unhex(got, 32, hex)) return false;
    memcpy(m, label, n); memcpy(m + n, id->device_id, strlen(id->device_id)); n += strlen(id->device_id);
    if (an) memcpy(m + n, a, an);
    if (bn) memcpy(m + n + an, b, bn);
    pn_host_crypto.hmac(NULL, id->secret, 32, m, n + an + bn, want);
    return !memcmp(want, got, 32);
}
static inline bool hex_is(const char *hex, const void *want, size_t n) { uint8_t b[64]; return hex && pn_unhex(b, n, hex) && !memcmp(b, want, n); }
#define CHECK_ST(p, want) CHECK_STR(pn_js(phone_info(p), "st", ""), want)

/* 没有东西还占着：反复折腾以后用 */
#define CHECK_QUIET(f) do { CHECK_INT((f)->sv.n_keep_on, 0); CHECK_INT((f)->sv.n_no_sleep, 0); CHECK_INT((f)->sv.n_settling, 0); } while (0)
