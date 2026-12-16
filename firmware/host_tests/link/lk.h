/*
 * lk.h —— link/ 的测试共用。这里只编真的 link，绑定关系直接摆在假的 bind 里，不走配对那一套；
 * 配对、换手机、解绑的测试在 host_tests/bind。
 */
#pragma once
#include "fake_phone.h"
#include "spy.h"
#include "link/pn_link_i.h"

static inline fake_t *lk_on(void) { spy_clear(); fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); return f; }
static inline void lk_off(fake_t *f) { phone_free(f); fake_free(f); }

/* 绑好了，手机也存着配对 */
static inline phone_t *lk_phone(fake_t *f, uint8_t conn, uint8_t line)
{
    phone_t *p = phone_new(f, conn, line); pn_ident_t *id = &f->sv.ident;
    memset(id->bind_id, 0x31, 16); memset(id->bind_key, 0x42, 32); f->sv.bound = true;
    memcpy(p->bind_id, id->bind_id, 16); memcpy(p->bind_key, id->bind_key, 32);
    p->bound = true; p->bonded = line == PN_LINE_BLE;
    return p;
}
/* 连上并且加密。TCP、USB 要比一次数字，背夹那边替它点「一样」 */
static inline bool lk_enc(phone_t *p)
{
    phone_up(p);
    if (phone_resume(p)) return true;
    pn_conn_pair_window(p->f->c, true, 0xFF, 180);
    phone_pair(p, true, -1);
    pn_conn_numcmp(p->f->c, p->conn, true); fake_settle(p->f);
    return phone_pair_rest(p);
}
static inline phone_t *lk_in(fake_t *f, uint8_t conn, uint8_t line)
{
    phone_t *p = lk_phone(f, conn, line);
    if (!lk_enc(p)) PN_FAIL_("没加密");
    const char *e = phone_login(p);
    if (strcmp(e, "ok")) PN_FAIL_("没通过校验：%s", e);
    return p;
}

/* 背夹往手机推一条，随便什么内容 */
static inline int lk_push(fake_t *f, const char *type, int flags, pn_push_cb_t cb, void *arg)
{
    cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "type", type);
    return pn_push(f->c, o, flags, cb, arg);
}
