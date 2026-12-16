/*
 * pn_bind.c —— 我是谁、绑给谁了；dev_info、bind_state、广播什么时候换内容。
 *
 * dev_info 每条连接一份（里面有只给它的挑战数），bind_state 大家一样。
 * 广播：没绑定时是「配对模式」，一轮最多 180 秒，屏亮着才接着开下一轮；绑好了等回连，先快后慢。
 */
#include "pn_bind_i.h"
#include <string.h>

#define PN_TAG "bind"
#define PEND_S        600           /* 待提交最多等多久（docs/02 §5.4 第 7 步） */
#define CLOCK_WAIT_MS 5000          /* 开机后等时钟多久。还没有就算不清，当到期。没有规格出处，待样机定 */
#define FAST_MS       30000         /* 等回连先快多久（docs/02 §1.1） */
#define BATT_MIN      10            /* 低于它不许绑定，广播里也标低电（docs/02 §5.4 第 3 步） */
#define RETRY_MS      100           /* 读取内容没换上，过多久再换 */
#define SKEW_S        60            /* 开机时的钟比存的时候早一点点，算走得慢；早太多就是算不清 */

_Static_assert(sizeof(pn_kv_id_t) == 101 && sizeof(pn_kv_bind_t) == 197 && sizeof(pn_kv_ended_t) == 23, "记录里有空隙，换个编译器就读不出来了");

pn_bind_t *pn_bind_s(pn_core_t *c) { return pn_state(c, &pn_mod_bind); }
#define S pn_bind_t *s = pn_bind_s(c)

const pn_ident_t *pn_ident(pn_core_t *c) { return &pn_bind_s(c)->id; }
bool pn_bound(pn_core_t *c) { return pn_bind_s(c)->id.bound && !pn_wiping(c); }
uint32_t pn_bind_ctr(pn_core_t *c) { return (uint32_t)pn_le_get(pn_bind_s(c)->ended.ctr, 4); }
bool pn_bind_weak(pn_core_t *c) { int b = pn_batt(c); return b >= 0 && b < BATT_MIN && !pn_ext_power(c); }

void pn_dev_mac(pn_core_t *c, const void *msg, size_t n, uint8_t out[32])
{
    const pn_port_t *p = pn_port(c);
    p->crypto->hmac(p->ctx, pn_bind_s(c)->me.secret, 32, msg, n, out);
}

void pn_proof(pn_core_t *c, const char *label, const void *a, size_t an, const void *b, size_t bn, uint8_t out[32])
{
    uint8_t m[PN_PROOF_MAX];
    pn_dev_mac(c, m, pn_proof_msg(m, label, pn_bind_s(c)->id.device_id, a, an, b, bn), out);
}

/* ==================== 读取内容 ==================== */

static void add_hex(cJSON *o, const char *k, const void *d, size_t n)
{
    char h[65];
    pn_hex(h, d, n);
    cJSON_AddStringToObject(o, k, h);
}

static uint8_t bind_st(pn_core_t *c)
{
    S;
    if (pn_wiping(c)) return PNE_BIND_ST_UNBINDING;
    return s->id.bound ? PNE_BIND_ST_BOUND : s->judged && s->b.st == PN_BIND_PENDING ? PNE_BIND_ST_PENDING : PNE_BIND_ST_UNBOUND;
}

/* docs/02 §5.1 */
static void info_text(pn_core_t *c, const pn_bc_t *k, char *out, size_t cap)
{
    S; const pn_core_cfg_t *g = pn_cfg(c); uint8_t mac[32], st = bind_st(c);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "v", 1);
    cJSON_AddStringToObject(o, "id", s->id.device_id);
    cJSON_AddStringToObject(o, "model", g->model ? g->model : "");
    cJSON_AddStringToObject(o, "hw", s->me.hw[0] ? s->me.hw : g->hw ? g->hw : "");
    cJSON_AddStringToObject(o, "fw", g->fw_p4 ? g->fw_p4 : "");
    cJSON_AddNumberToObject(o, "proto", PN_PROTO_VERSION);
    cJSON_AddStringToObject(o, "st", pn_enum_str(PN_EN_BIND_ST, st));
    add_hex(o, "chal", k->chal, 16);
    pn_proof(c, "info", k->chal, 16, NULL, 0, mac);
    add_hex(o, "auth", mac, 32);
    static const uint8_t ZERO[16];
    if (st != PNE_BIND_ST_UNBOUND && !pn_mem_eq(s->id.bind_id, ZERO, 16)) add_hex(o, "bid", s->id.bind_id, 16);
    if (g->allow_local_issuer && pn_has(c, PN_CAP_LOCAL_ISSUER)) cJSON_AddNumberToObject(o, "li", 1);
    if (s->id.dev) cJSON_AddNumberToObject(o, "dev", 1);
    if (s->ended.why) {
        uint8_t tail[5]; cJSON *e = cJSON_AddObjectToObject(o, "ended");
        cJSON_AddStringToObject(e, "why", pn_enum_str(PN_EN_ENDED_WHY, s->ended.why));
        add_hex(e, "bid", s->ended.bind_id, 16);
        cJSON_AddNumberToObject(e, "ctr", pn_bind_ctr(c));
        pn_proof_ended(tail, s->ended.why, pn_bind_ctr(c));
        pn_proof(c, "ended", s->ended.bind_id, 16, tail, sizeof tail, mac);
        add_hex(e, "mac", mac, 32);
    }
    if (!o || !cJSON_PrintPreallocated(o, out, (int)cap, false)) { PN_LOGE(c, "dev_info 拼不出来"); out[0] = 0; }
    cJSON_Delete(o);
}

static void state_text(pn_core_t *c, char *out, size_t cap)
{
    S; uint8_t st = bind_st(c);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "st", pn_enum_str(PN_EN_BIND_ST, st));
    if (st == PNE_BIND_ST_BOUND) {
        add_hex(o, "bid", s->id.bind_id, 16);
        cJSON_AddStringToObject(o, "acct", s->id.acct);
        cJSON_AddStringToObject(o, "pn", s->id.phone);
    }
    cJSON_AddNumberToObject(o, "ancs", s->ancs == PN_ANCS_READY);
    cJSON_AddNumberToObject(o, "bonds", s->bonds + pn_conn_sp(c)->n_ltk);
    if (!o || !cJSON_PrintPreallocated(o, out, (int)cap, false)) { PN_LOGE(c, "bind_state 拼不出来"); out[0] = 0; }
    cJSON_Delete(o);
}

static void publish(pn_core_t *c, void *arg)
{
    S; bool again = false;
    for (uint8_t i = 0; i < PN_MAX_CONN; i++) {
        pn_bc_t *k = &s->cn[i]; const pn_conn_t *n = pn_conn(c, i);
        if (i == PN_CONN_LAN || !n->up) continue;
        if (k->info_due) {
            info_text(c, k, s->txt, sizeof s->txt);
            k->info_due = pn_conn_cache(c, i, PN_CH_DEV_INFO, s->txt) == PN_E_AGAIN;
        }
        if (k->state_due) k->state_due = pn_conn_cache(c, i, PN_CH_BIND_STATE, s->state) == PN_E_AGAIN;
        if (k->note && !k->state_due) k->note = n->enc && pn_conn_send(c, i, PN_CH_BIND_STATE, 0, 0, s->state, strlen(s->state), NULL, NULL) == PN_E_AGAIN;
        again |= k->info_due || k->state_due || k->note;
    }
    if (again) pn_timer_start(c, &s->pub, RETRY_MS, publish, NULL);
}

/* bind_state 变了才动：先换上读取内容，再通知加密了的那几条 */
static void state_sync(pn_core_t *c)
{
    S;
    state_text(c, s->txt, sizeof s->txt);
    if (!strcmp(s->txt, s->state)) return;
    PN_COPY(s->state, s->txt);
    for (int i = 0; i < PN_MAX_CONN; i++) s->cn[i].state_due = s->cn[i].note = true;
}

void pn_chal_new(pn_core_t *c, pn_bc_t *k)
{
    const pn_port_t *p = pn_port(c);
    p->crypto->random(p->ctx, k->chal, sizeof k->chal);
    k->chal_at = pn_now(c);
    k->info_due = true;
    publish(c, NULL);
}

/* ==================== 广播和配对窗口 ==================== */

static void advertise(pn_core_t *c)
{
    S; const pn_port_t *p = pn_port(c); int64_t now = pn_now(c); uint8_t tail[2] = { 0 }; char name[16];
    uint8_t m = pn_wiping(c) || s->off ? PN_ADV_OFF
              : s->id.bound ? (pn_linked(c) || now >= s->fast_end ? PN_ADV_SLOW : PN_ADV_FAST)
              : now < s->pair_end ? PN_ADV_PAIR : PN_ADV_OFF;
    uint8_t fl = (uint8_t)((m == PN_ADV_PAIR) | (uint8_t)s->id.bound << 1 | (uint8_t)(s->ended.why && !s->ended.told) << 2 | (uint8_t)pn_bind_weak(c) << 3);
    if (s->adv_set && s->adv == m && s->adv_flags == fl) return;
    pn_dev_id_ok(s->id.device_id, tail);
    PN_FMT(name, "PISEN %02X%02X", tail[0], tail[1]);
    if (p->radio->adv(p->ctx, (pn_adv_t)m, fl, tail, name, m == PN_ADV_PAIR ? PN_LIM_PAIR_WINDOW_S : 0)) return;
    s->adv_set = true; s->adv = m; s->adv_flags = fl;
}

/* 主人认出来了：别的手机留下的配对都清掉。正在换手机时不动，新手机刚配好、还没换钥匙 */
static void bonds_tidy(pn_core_t *c)
{
    S; int i = pn_sess_conn(c);
    for (int k = 0; k < PN_MAX_CONN; k++) if (pn_swap_open(c, &s->cn[k])) return;
    if (i < 0 || s->bonds + pn_conn_sp(c)->n_ltk < 2) return;
    pn_bond_keep(c, (uint8_t)i);
    state_sync(c);
    publish(c, NULL);
}

static bool lit(pn_core_t *c) { pn_screen_t v = pn_screen(c); return v == PN_SCR_ON || v == PN_SCR_DIM; }

static void round_over(pn_core_t *c, void *arg);

/* 开一轮配对：能被搜到，也允许比数字 */
static void round_new(pn_core_t *c)
{
    S;
    if (s->id.bound || pn_wiping(c) || s->off) return;
    s->pair_end = pn_now(c) + PN_LIM_PAIR_WINDOW_S * 1000LL;
    s->adv_set = false;
    pn_conn_pair_window(c, true, 0xFF, PN_LIM_PAIR_WINDOW_S);
    pn_timer_start(c, &s->round, PN_LIM_PAIR_WINDOW_S * 1000u, round_over, NULL);
    advertise(c);
}

static void round_end(pn_core_t *c)
{
    S;
    if (!s->pair_end) return;
    pn_timer_stop(c, &s->round);
    s->pair_end = 0;
    pn_conn_pair_window(c, false, 0xFF, 0);
}

/* 屏亮着 = 有人在看配对页，接着开；没人看就收起来，等下次亮屏 */
static void round_over(pn_core_t *c, void *arg) { round_end(c); if (lit(c)) round_new(c); else advertise(c); }

static void fast(pn_core_t *c) { S; s->fast_end = pn_now(c) + FAST_MS; s->adv_set = false; advertise(c); }

void pn_bind_refresh_info(pn_core_t *c)
{
    S;
    for (int i = 0; i < PN_MAX_CONN; i++) s->cn[i].info_due = true;
    state_sync(c);
    publish(c, NULL);
    advertise(c);
    pn_touch_page(c, PN_PG_PAIR);
}

/* ==================== 绑定记录 ==================== */

static void ident_from(pn_bind_t *s)
{
    s->id.bound = s->b.st == PN_BIND_DONE;
    bool show = s->id.bound || (s->b.st == PN_BIND_PENDING && s->judged);       /* 待提交的：编号给 dev_info 和 hello 用 */
    if (show) { memcpy(s->id.bind_id, s->b.bind_id, 16); memcpy(s->id.bind_key, s->b.key, 32); PN_COPY(s->id.acct, s->b.acct); PN_COPY(s->id.phone, s->b.phone); }
    else { memset(s->id.bind_id, 0, 16); memset(s->id.bind_key, 0, 32); s->id.acct[0] = s->id.phone[0] = 0; }
}

static void late(pn_core_t *c, void *arg) { PN_LOGW(c, "待提交的绑定过期了"); pn_bind_forget(c); }

void pn_bind_adopt(pn_core_t *c, const pn_kv_bind_t *b)
{
    S;
    s->b = *b;
    s->judged = true;
    ident_from(s);
    if (b->st == PN_BIND_PENDING) pn_timer_start(c, &s->pend, PEND_S * 1000u, late, NULL);
    else {
        pn_timer_stop(c, &s->pend);
        round_end(c);
        if (s->ended.why) pn_bind_ended(c, 0, s->ended.bind_id, pn_bind_ctr(c), NULL);      /* 有了新主人，旧账说完了 */
        pn_bus(c, PN_BUS_BOUND, 0, NULL);
        pn_state_dirty(c);
    }
    pn_bind_refresh_info(c);
}

/* 只留这条连接的配对，别的手机以后连不上 */
void pn_bond_keep(pn_core_t *c, uint8_t conn)
{
    S;
    pn_conn_bond_clear(c, conn);
    s->bonds = pn_conn(c, conn)->up && pn_conn(c, conn)->line == PN_LINE_BLE;
}

/* 清完了：从头等人来配 */
void pn_bind_open(pn_core_t *c) { pn_bind_s(c)->pair_end = 0; round_new(c); pn_bind_refresh_info(c); }

void pn_bind_gone(pn_core_t *c)
{
    S;
    pn_timer_stop(c, &s->pend);
    memset(&s->b, 0, sizeof s->b);
    s->judged = false;
    ident_from(s);
    pn_bind_refresh_info(c);
}

void pn_bind_forget(pn_core_t *c)
{
    pn_kv_put(c, PN_KV_BIND, NULL, 0, NULL, NULL);
    pn_bind_gone(c);
}

/* 开机时读到一份待提交的：还剩几分钟。没有时钟就等一会儿，last = 不等了 */
static void judge(pn_core_t *c, bool last)
{
    S;
    if (s->b.st != PN_BIND_PENDING || s->judged) return;
    int64_t now = pn_epoch(c) / 1000, at = (int64_t)pn_le_get(s->b.at, 8);
    if (!now && !last) return;
    int64_t left = now && at && now >= at - SKEW_S ? PN_MIN(at + PEND_S - now, PEND_S) : 0;
    if (left <= 0) { late(c, NULL); return; }
    s->judged = true;
    ident_from(s);
    pn_timer_start(c, &s->pend, (uint32_t)left * 1000u, late, NULL);
    pn_bind_refresh_info(c);
}

static void judge_last(pn_core_t *c, void *arg) { judge(c, true); }

/* ==================== 结束证明 ==================== */

void pn_bind_ended(pn_core_t *c, uint8_t why, const uint8_t bid[16], uint32_t ctr, pn_kv_fn fn)
{
    S;
    s->ended.ver = PN_KV_VER; s->ended.why = why; s->ended.told = !why;
    if (why) memcpy(s->ended.bind_id, bid, 16); else memset(s->ended.bind_id, 0, 16);
    pn_le_put(s->ended.ctr, ctr, 4);
    int r = pn_kv_put(c, PN_KV_ENDED, &s->ended, sizeof s->ended, fn, NULL);
    if (r && fn) fn(c, NULL, r);
}

void pn_bind_told(pn_core_t *c)
{
    S;
    if (!s->ended.why || s->ended.told) return;
    s->ended.told = 1;
    pn_kv_put(c, PN_KV_ENDED, &s->ended, sizeof s->ended, NULL, NULL);
    advertise(c);
}

/* ==================== 模块 ==================== */

static int get(const pn_port_t *p, const char *key, void *buf, size_t want)
{
    size_t n = want; int r = p->kv->get(p->ctx, key, buf, &n);
    if (!r && (n != want || *(uint8_t *)buf != PN_KV_VER)) r = PN_E_CRC;
    if (r) memset(buf, 0, want);
    return r;
}

static int init(pn_core_t *c, void *st)
{
    pn_bind_t *s = st; const pn_port_t *p = pn_port(c); const pn_core_cfg_t *g = pn_cfg(c);
    for (uint8_t i = 0; i < PN_MAX_CONN; i++) s->cn[i].conn = i;
    s->pair.conn = 0xFF;                                    /* 0 是真的连接编号，「还没和谁打交道」不能是 0 */
    int r = get(p, PN_KV_ID, &s->me, sizeof s->me);
    s->me.device_id[sizeof s->me.device_id - 1] = s->me.sn[sizeof s->me.sn - 1] = s->me.hw[sizeof s->me.hw - 1] = 0;
    if (r || !pn_dev_id_ok(s->me.device_id, NULL)) {
        /* 没写过：开发板。编号从蓝牙地址推，钥匙现生成（docs/02 §5.1）。读失败不等于没写过，那种不许往回写，免得盖掉真的 */
        if (r && r != PN_E_NOTFOUND) PN_LOGE(c, "设备身份读不出来：%s", pn_err_name(r));
        memset(&s->me, 0, sizeof s->me);
        s->me.ver = PN_KV_VER;
        static const uint8_t ZERO[6]; uint8_t m[6]; memcpy(m, g->fake_mac, 6);
        if (!memcmp(m, ZERO, 6)) { PN_LOGE(c, "平台没给蓝牙地址，编号改用随机数"); p->crypto->random(p->ctx, m, 6); }       /* 编号会一直存着，不能几块板子都叫 PSN-0000-0000 */
        PN_FMT(s->me.device_id, "PSN-%02X%02X-%02X%02X", m[2], m[3], m[4], m[5]);
        p->crypto->random(p->ctx, s->me.secret, sizeof s->me.secret);
        s->me_new = r == PN_E_NOTFOUND || !r;
    }
    PN_COPY(s->id.device_id, s->me.device_id);
    s->id.dev = !(s->me.flags & PN_ID_WRITTEN);
    r = get(p, PN_KV_BIND, &s->b, sizeof s->b);
    if (r && r != PN_E_NOTFOUND) PN_LOGE(c, "绑定记录读不出来：%s", pn_err_name(r));
    s->b.acct[sizeof s->b.acct - 1] = s->b.phone[sizeof s->b.phone - 1] = 0;
    if (s->b.st > PN_BIND_DONE) memset(&s->b, 0, sizeof s->b);
    get(p, PN_KV_ENDED, &s->ended, sizeof s->ended);
    if (s->ended.why >= PNE_ENDED_WHY__N) s->ended.why = 0;
    ident_from(s);
    pn_conn_usb_ok(c, !(s->me.flags & PN_ID_LOCKED));
    pn_grant_init(c);
    pn_fac_init(c);
    state_text(c, s->state, sizeof s->state);
    return PN_OK;
}

static void boot(pn_core_t *c, pn_boot_why_t why)
{
    S;
    if (s->me_new) { s->me_new = false; pn_kv_put(c, PN_KV_ID, &s->me, sizeof s->me, NULL, NULL); }
    if (s->id.bound && s->ended.why && !pn_wiping(c)) pn_bind_ended(c, 0, s->ended.bind_id, pn_bind_ctr(c), NULL);       /* 上次绑好以后、还没来得及抹掉旧账就断电了 */
    if (pn_cfg(c)->allow_local_issuer) { pn_ev_t e = { .type = PN_EV_CAP, .u.cap = { PN_CAP_LOCAL_ISSUER, true } }; pn_core_post(c, &e); }
    judge(c, false);
    if (s->b.st == PN_BIND_PENDING && !s->judged) pn_timer_start(c, &s->pend, CLOCK_WAIT_MS, judge_last, NULL);
    if (s->id.bound) fast(c);
    else if (why != PN_BOOT_WAKE_DEEP) round_new(c);            /* 睡醒了接着睡的不开：没人在看 */
    else advertise(c);
}

static void link_up(pn_core_t *c, uint8_t i)
{
    S; pn_bc_t *k = &s->cn[i];
    pn_grant_drop(c, k);
    *k = (pn_bc_t){ .conn = i, .up = true, .state_due = true };
    pn_chal_new(c, k);
    pn_pair_up(c, i);
}

static void link_down(pn_core_t *c, uint8_t i, int why)
{
    S; pn_bc_t *k = &s->cn[i];
    if (!k->up) return;                                     /* 一次断开报了两遍 */
    pn_grant_drop(c, k);
    *k = (pn_bc_t){ .conn = i };
    pn_pair_down(c, i);
    if (pn_bound(c) && i != PN_CONN_USB && !pn_linked(c)) { pn_trace(c, PN_T_RELINK_ADV, true, why, 0); fast(c); }
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    pn_bind_t *s = st; uint8_t i = ev->u.link.conn; bool mine = i < PN_MAX_CONN && i != PN_CONN_LAN;
    switch (ev->type) {
    case PN_EV_BOOT: boot(c, ev->u.boot.why); break;
    case PN_EV_LINK_UP: if (mine) link_up(c, i); break;
    case PN_EV_LINK_DOWN: if (mine) link_down(c, i, ev->u.link.reason); break;
    case PN_EV_LINK_ENC:
        if (!mine || !pn_conn(c, i)->enc) break;
        if (pn_conn(c, i)->line == PN_LINE_BLE && s->pair.st == PN_PAIR_PASSKEY && s->pair.conn == i && s->bonds < 2) s->bonds++;
        pn_pair_enc(c, i);
        state_sync(c);
        publish(c, NULL);
        break;
    case PN_EV_NUMCMP: pn_pair_num(c, ev->u.numcmp.conn, ev->u.numcmp.code); break;
    case PN_EV_PAIR_END: if (mine) pn_pair_end(c, i); break;
    case PN_EV_REJECTED: {
        pn_p_reject_evt_t b = { .n = (uint16_t)PN_CLAMP(ev->u.n, 0, 65535), .at = pn_epoch(c) / 1000 };
        pn_trace(c, PN_T_LINK_REJECT, true, ev->u.n, 0);
        pn_push(c, pn_p_reject_evt_enc(&b), PN_P_REJECT_EVT_FLAGS, NULL, NULL);      /* 没连着就算了：手机不在，也没人看 */
        pn_pair_reject(c);
        break;
    }
    case PN_EV_RADIO_BOOT:
        s->bonds = ev->u.radio.bonds;
        /* 没绑定却有配对记录：上次配了对、没绑成。不清掉，那台手机会拿旧钥匙来连，谁也说不清为什么连不上 */
        if (s->bonds && s->b.st == PN_BIND_NONE && !pn_wiping(c)) {
            pn_conn_bond_clear(c, 0xFF);
            pn_port(c)->radio->addr_rotate(pn_port(c)->ctx);
            s->bonds = 0;
        }
        s->adv_set = false;
        advertise(c);
        state_sync(c);
        publish(c, NULL);
        break;
    case PN_EV_ANCS_STATE:
        if (ev->u.n != PN_ANCS_LOST) s->ancs = (uint8_t)ev->u.n;        /* 断线时掉的不算「没允许」 */
        state_sync(c);
        publish(c, NULL);
        pn_pair_ancs(c, ev->u.n);
        break;
    case PN_EV_ANCS_NOTIF: pn_pair_notif(c); break;
    default: break;
    }
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    pn_bind_t *s = st;
    switch (b->id) {
    case PN_BUS_TIME_SET: judge(c, false); break;
    case PN_BUS_BATT: advertise(c); break;
    case PN_BUS_SESSION: advertise(c); if (b->n) bonds_tidy(c); break;
    case PN_BUS_CAP:
        if (b->n != PN_CAP_LOCAL_ISSUER) break;
        for (int i = 0; i < PN_MAX_CONN; i++) s->cn[i].info_due = true;
        publish(c, NULL);
        break;
    case PN_BUS_SCREEN:
        if (lit(c) && !s->pair_end) round_new(c);
        break;
    case PN_BUS_WIPE:
        for (int i = 0; i < PN_MAX_CONN; i++) { pn_grant_drop(c, &s->cn[i]); s->cn[i].swap = 0; }
        pn_timer_stop(c, &s->go);
        break;
    case PN_BUS_POWER_OFF:
        s->off = true;
        for (int i = 0; i < PN_MAX_CONN; i++) pn_grant_drop(c, &s->cn[i]);
        pn_timer_stop(c, &s->pend); pn_timer_stop(c, &s->pub);
        round_end(c);
        advertise(c);
        break;
    default: break;
    }
    pn_pair_bus(c, b);
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in) { return pn_pair_intent(c, in); }
static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms) { return pn_pair_key(c, g); }
static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov) { pn_pair_fill(c, m, page, ov); }

const pn_module_t pn_mod_bind = {
    .name = "bind", .state_size = sizeof(pn_bind_t), .pages = 1ULL << PN_PG_PAIR, .ovs = 1u << PN_OV_REJECT,
    .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = fill,
};
