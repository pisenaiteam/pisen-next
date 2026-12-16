/*
 * pn_fac.c —— 产线写号和锁定：fac_info、fac_write、fac_lock。只有 USB 上的产线会话叫得到，session 把关。
 *
 * 写号只能写一次。锁定以后 USB 上的产线操作全部关掉，产线会话也开不了，恢复出厂也不会解开。
 * 设备密钥只进不出：应答里只回一个用它算出来的校验，日志里一个字都没有。
 */
#include "pn_bind_i.h"
#include <string.h>

#define PN_TAG "fac"
#define S pn_bind_t *s = pn_bind_s(c)

static bool same(const uint8_t *d, size_t n, uint8_t v) { while (n--) if (*d++ != v) return false; return true; }

static int on_info(pn_core_t *c, void *st, pn_rpc_t *r)
{
    const pn_bind_t *s = st; const uint8_t *a = pn_cfg(c)->fake_mac;
    pn_r_fac_info_t o = { .locked = (s->me.flags & PN_ID_LOCKED) != 0, .fw = *pn_fw(c) };
    PN_COPY(o.device_id, s->me.device_id); PN_COPY(o.sn, s->me.sn); PN_COPY(o.hw, s->me.hw);
    PN_FMT(o.mac_c6, "%02X:%02X:%02X:%02X:%02X:%02X", a[0], a[1], a[2], a[3], a[4], a[5]);
    r->rsp = pn_r_fac_info_enc(&o);
    return r->rsp ? PN_OK : PN_E_NOMEM;
}

/* 写完了才算数、才回。s->fac 是要写的那一份 */
static void answer(pn_core_t *c, int err, cJSON *rsp)
{
    S; uint32_t token = s->fac_token;
    s->fac_token = 0;
    memset(&s->fac, 0, sizeof s->fac);
    pn_rpc_finish(c, token, err, rsp);
}

static void written(pn_core_t *c, void *arg, int err)
{
    S; pn_r_fac_write_t o;
    if (err) { answer(c, PN_E_IO, NULL); return; }
    s->me = s->fac;
    PN_COPY(s->id.device_id, s->me.device_id);
    s->id.dev = false;
    s->adv_set = false;                                     /* 尾号换了，广播的名字也要换 */
    /* 用新密钥把「设备证明」再算一遍：产线工具手里也有这把密钥和刚读到的挑战数，对得上才算真写进去了 */
    pn_proof(c, "info", s->cn[PN_CONN_USB].chal, 16, NULL, 0, o.info_mac);
    pn_bind_refresh_info(c);
    PN_LOGI(c, "写号完成：%s", s->me.device_id);
    answer(c, PN_OK, pn_r_fac_write_enc(&o));
}

static int write_req(pn_core_t *c, pn_rpc_t *r, const pn_q_fac_write_t *q)
{
    S;
    if (!pn_dev_id_ok(q->device_id, NULL)) { r->field = "device_id"; return PN_E_ARG; }
    if (!pn_id_ok(q->sn)) { r->field = "sn"; return PN_E_ARG; }
    if (!pn_id_ok(q->hw)) { r->field = "hw"; return PN_E_ARG; }
    if (same(q->secret, 32, 0) || same(q->secret, 32, 0xFF)) { r->field = "secret"; return PN_E_ARG; }      /* 忘了填，或者读了空闪存 */
    if (s->me.flags & PN_ID_WRITTEN) { r->err = PN_ERR_DENIED; return PN_E_STATE; }
    if (s->fac_token || s->b.st != PN_BIND_NONE || pn_wiping(c)) return PN_E_STATE;     /* 绑着的换了编号，手机就再也认不出它了：先恢复出厂 */
    s->fac = (pn_kv_id_t){ .ver = PN_KV_VER, .flags = PN_ID_WRITTEN };
    PN_COPY(s->fac.device_id, q->device_id); PN_COPY(s->fac.sn, q->sn); PN_COPY(s->fac.hw, q->hw);
    memcpy(s->fac.secret, q->secret, 32);
    int e = pn_kv_put(c, PN_KV_ID, &s->fac, sizeof s->fac, written, NULL);
    if (e) return e;
    s->fac_token = r->token;
    return PN_RPC_LATER;
}

static int on_write(pn_core_t *c, void *st, pn_rpc_t *r)
{
    pn_q_fac_write_t q; PN_DEC(r, fac_write, &q);
    int e = write_req(c, r, &q);
    memset(&q, 0, sizeof q);
    return e;
}

static void locked(pn_core_t *c, void *arg, int err)
{
    S;
    if (err) { answer(c, PN_E_IO, NULL); return; }
    s->me.flags |= PN_ID_LOCKED;
    PN_LOGI(c, "产线已锁定");
    answer(c, PN_OK, NULL);
    pn_conn_usb_ok(c, false);                               /* 应答已经排上了，会先发出去 */
}

static int on_lock(pn_core_t *c, void *st, pn_rpc_t *r)
{
    pn_bind_t *s = st; const pn_port_t *p = pn_port(c);
    if (!(s->me.flags & PN_ID_WRITTEN)) return PN_E_NOTFOUND;       /* 号都没写就锁，这台以后没有任何办法写 */
    if (s->fac_token || pn_wiping(c)) return PN_E_STATE;
    /* 先记「已出厂」再上锁：反过来做，锁上以后这一步没成就没有机会再补了，开机键一碰就亮 */
    int e = p->sys->shipped ? p->sys->shipped(p->ctx) : PN_OK;
    if (e) { PN_LOGE(c, "「已出厂」没记上：%s", pn_err_name(e)); return PN_E_IO; }
    s->fac = s->me;
    s->fac.flags |= PN_ID_LOCKED;
    e = pn_kv_put(c, PN_KV_ID, &s->fac, sizeof s->fac, locked, NULL);
    if (e) return e;
    s->fac_token = r->token;
    return PN_RPC_LATER;
}

void pn_fac_init(pn_core_t *c)
{
    S;
    pn_rpc_on(c, PN_OP_FAC_INFO, on_info, s);
    pn_rpc_on(c, PN_OP_FAC_WRITE, on_write, s);
    pn_rpc_on(c, PN_OP_FAC_LOCK, on_lock, s);
}
