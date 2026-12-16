#include "ble.h"

#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs.h"
#include "services/bas/ble_svc_bas.h"
#include "services/gap/ble_svc_gap.h"

#include "adv_data.h"
#include "ancs.h"
#include "gatt.h"
#include "guard.h"
#include "hci_ledger.h"
#include "pn_uuid.h"
#include "tap.h"
#include "txq.h"

_Static_assert(BLE_CREDITS == TXQ_SLOTS, "报给 P4 的格数要和实际的一致");
_Static_assert(PN_RL_CONN_MAX == GUARD_CONNS && PN_RL_CONN_MAX == CONFIG_BT_NIMBLE_MAX_CONNECTIONS, "连接数");

void ble_store_config_init(void);       /* NimBLE 没给头文件 */
/* 协议栈内部用的（ble_sm_priv.h）：把这条连接上没做完的配对收掉，见 answer_numcmp() */
void ble_sm_connection_broken(uint16_t handle);

#define CACHE_MAX        512            /* dev_info 上限（docs/02 第 1 节） */
#define NUMCMP_MS        60000          /* 比对等这么久（任务要求）。协议自己 30 秒没动静就先判失败了 */
#define CLOSE_MS         1000           /* 断开前最多等这么久把通知发完。没有依据，待实机调 */
#define TX_RETRY_MS      10             /* 协议栈没内存时隔多久再试 */
#define ADV_RETRY_MS     500
/* 链路层一包最多 251 字节，1M 速率下占 2120 µs（蓝牙核心规范 卷 6 部分 B 4.5.10）。MTU 按两包取整，见 sdkconfig.defaults */
#define LL_OCTETS        251
#define LL_TIME_US       2120
#define FAST_MS          30000          /* docs/02 1.1；苹果 QA1931 也是 20 ms 至少 30 秒 */
#define ADV_FAST         32             /* 20 ms，单位 0.625 ms */
#define ADV_SLOW         1636           /* 1022.5 ms：QA1931 列出的值，说要一点不差才容易被 iPhone 扫到 */

/* 规则出处：苹果技术问答 QA1931（2017-09-26）：间隔取 15 ms 的倍数，最小值 + 15 ≤ 最大值；
 * 最大间隔 ×（延迟 + 1）≤ 2 秒，再乘 3 要小于监督超时；延迟 ≤ 30；超时 2–6 秒。
 * 三档的具体取值没有实测依据，待实机调：
 *   待机：约 1 秒应答一次（docs/调研/09 §3.8）。用「90 ms + 允许跳过 10 次」而不是 990 ms 的长间隔，
 *         两种一样省电，但往手机发、切回快档都不用等 1 秒。
 *   平时 30–60 ms（同上 §4.4）；传大块 15–30 ms。
 * 间隔单位 1.25 ms，超时单位 10 ms。 */
static const struct ble_gap_upd_params k_profile[] = {
    [PN_RL_PROFILE_IDLE]   = { .itvl_min = 60, .itvl_max = 72, .latency = 10, .supervision_timeout = 600 },
    [PN_RL_PROFILE_NORMAL] = { .itvl_min = 24, .itvl_max = 48, .latency = 0,  .supervision_timeout = 600 },
    [PN_RL_PROFILE_BULK]   = { .itvl_min = 12, .itvl_max = 24, .latency = 0,  .supervision_timeout = 600 },
};

/* App 来读的内容。len = 0 表示 P4 没放过 */
typedef struct {
    uint16_t len;
    uint8_t  buf[CACHE_MAX];
} text_t;

typedef struct {
    uint16_t     handle;                /* BLE_HS_CONN_HANDLE_NONE = 这个位置空着 */
    ble_addr_t   peer;                  /* 断开后还留着：P4 可能这时才说「只留它的配对」 */
    bool         peer_valid;
    uint8_t      subs;                  /* 订阅了哪些通知，位 = gatt_val[] 的下标 */
    bool         encrypted, authenticated, bonded;
    bool         pairing;               /* 收到了配对请求，还没结果 */
    bool         closing, closed;
    bool         profile_dirty;
    uint8_t      profile;
    int64_t      numcmp_until, close_at, tx_retry_at;
    txq_t        txq;
    hci_ledger_t ledger;
    text_t       own[2];                /* P4 专门给这条连接放的 dev_info、bind_state */
    text_t       reading[2];            /* 正在读的那份：长读要分好几次来取，中途换了新的也得把旧的读完 */
} conn_t;

static const char *TAG = "ble";
static conn_t  s_conn[PN_RL_CONN_MAX];
static text_t  s_any[2];                /* P4 给「任意连接」放的，没有专门的就用它 */
static guard_t s_guard;
static struct ble_npl_callout s_tick;
static bool    s_synced;
static uint32_t s_rx_frames, s_tx_frames, s_tx_dropped;

static struct {
    pn_rl_adv_t cfg;
    uint8_t     on_air;                 /* 现在真正在发的模式 */
    bool        dirty;                  /* 内容或地址变了，要重新开始 */
    int64_t     until, retry_at;
} s_adv;

static uint8_t s_addr[6];               /* 随机静态地址，低字节在前 */
static bool    s_addr_dirty = true;

static void settle(void);

/* ---------------- 小工具 ---------------- */

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static uint8_t idx_of(const conn_t *c) { return (uint8_t)(c - s_conn); }

static conn_t *by_handle(uint16_t handle)
{
    for (int i = 0; i < PN_RL_CONN_MAX; i++) {
        if (s_conn[i].handle == handle) {
            return handle == BLE_HS_CONN_HANDLE_NONE ? NULL : &s_conn[i];
        }
    }
    return NULL;
}

static conn_t *by_index(uint8_t i)
{
    return i < PN_RL_CONN_MAX && s_conn[i].handle != BLE_HS_CONN_HANDLE_NONE ? &s_conn[i] : NULL;
}

static conn_t *free_slot(void)
{
    for (int i = 0; i < PN_RL_CONN_MAX; i++) {
        if (s_conn[i].handle == BLE_HS_CONN_HANDLE_NONE) {
            return &s_conn[i];
        }
    }
    return NULL;
}

static bool is_bonded(const ble_addr_t *peer)
{
    const struct ble_store_key_sec key = { .peer_addr = *peer };
    struct ble_store_value_sec val;
    return ble_store_read_peer_sec(&key, &val) == 0;
}

static void terminate(conn_t *c)
{
    c->closing = false;
    if (!c->closed) {
        c->closed = true;
        ble_gap_terminate(c->handle, BLE_ERR_REM_USER_CONN_TERM);
    }
}

/* ---------------- 发通知 ---------------- */

static void free_node(txq_node_t *n) { rl_free((rl_in_t *)n); }

/* ble_gatts_notify_custom() 自己不查订阅和加密，表里的要求得在这里守住 */
static bool may_notify(const conn_t *c, int i, size_t len)
{
    if (!(c->subs & (1u << i)) || len + 3 > ble_att_mtu(c->handle)) {
        return false;
    }
    switch (i) {
    case GATT_BIND_EVT:
        return true;
    case GATT_BIND_STATE:
        return c->encrypted;
    default:
        return c->encrypted && c->authenticated;
    }
}

static void pump(conn_t *c)
{
    txq_node_t *n;
    c->tx_retry_at = 0;
    while ((n = txq_peek(&c->txq)) != NULL) {
        rl_in_t *m = (rl_in_t *)n;
        const pn_rl_data_t *d = (const void *)m->body;
        const size_t len = m->h.len - sizeof(*d);
        const int i = gatt_notifier(d->chan);
        int rc = BLE_HS_EREJECT;
        if (may_notify(c, i, len)) {
            struct os_mbuf *om = ble_hs_mbuf_from_flat(d + 1, (uint16_t)len);
            rc = om ? ble_gatts_notify_custom(c->handle, gatt_val[i], om) : BLE_HS_ENOMEM;
        }
        if (rc == BLE_HS_ENOMEM) {
            c->tx_retry_at = now_ms() + TX_RETRY_MS;        /* 留在队里，一会儿再试 */
            break;
        }
        txq_pop(&c->txq, rc == 0);
        rl_free(m);
        if (rc == 0) {
            s_tx_frames++;
        } else {
            s_tx_dropped++;
            rl_credit(idx_of(c), 1, 1);
        }
    }
    if (c->closing && c->txq.queued + c->txq.inflight == 0) {
        terminate(c);
    }
}

void ble_tx(rl_in_t *m)
{
    const pn_rl_data_t d = *(const pn_rl_data_t *)m->body;
    conn_t *c = by_index(d.conn);
    if (c == NULL) {
        rl_free(m);             /* 已经断了。P4 收到 DISC 会自己清账，不用还格 */
    } else if (gatt_notifier(d.chan) < 0 || !txq_put(&c->txq, (txq_node_t *)m, d.chan == PN_CHAN_BULK_TX)) {
        ESP_LOGE(TAG, "P4 发错了：通道 0x%02x，占用 %u + %u 格", d.chan, c->txq.queued, c->txq.inflight);
        rl_free(m);
        s_tx_dropped++;
        rl_credit(d.conn, 1, 1);
    } else {
        pump(c);
    }
    settle();
}

void ble_tap_sent(uint16_t handle, const uint8_t *head, size_t have, size_t pkt_len)
{
    conn_t *c = by_handle(handle);
    if (c) {
        ledger_tx(&c->ledger, head, have, pkt_len, gatt_val, GATT_NOTIFIERS);
    }
}

void ble_tap_completed(uint16_t handle, unsigned pkts)
{
    conn_t *c = by_handle(handle);
    if (c) {
        const unsigned n = txq_done(&c->txq, ledger_completed(&c->ledger, pkts));
        if (n) {
            rl_credit(idx_of(c), n, 0);
        }
        pump(c);
        settle();
    }
}

/* ---------------- App 读写 ---------------- */

int ble_on_read(uint16_t handle, uint8_t chan, uint16_t offset, struct os_mbuf *om)
{
    static const char k_wait[] = "{\"v\":1,\"st\":\"wait\"}";
    conn_t *c = by_handle(handle);
    if (c == NULL) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    const int k = chan == PN_CHAN_BIND_STATE;
    text_t *t = &c->reading[k];
    if (offset == 0) {
        *t = c->own[k].len ? c->own[k] : s_any[k];
        if (t->len == 0) {
            t->len = sizeof(k_wait) - 1;
            memcpy(t->buf, k_wait, t->len);
            rl_nudge();         /* App 会一直重读到有内容为止；P4 睡着的话没人来放，得叫醒它 */
        }
    }
    return os_mbuf_append(om, t->buf, t->len) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

int ble_on_write(uint16_t handle, uint8_t chan, struct os_mbuf *om)
{
    static uint8_t s_flat[512];
    conn_t *c = by_handle(handle);
    uint16_t n;
    if (c == NULL) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    if (ble_hs_mbuf_to_flat(om, s_flat, sizeof(s_flat), &n) != 0 || n == 0) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    const pn_rl_data_t d = { idx_of(c), chan };
    if (!rl_put(PN_RL_E_RX, &d, sizeof(d), .data = s_flat, .data_len = n, .wake = chan != PN_CHAN_BULK_RX)) {
        return BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    s_rx_frames++;
    return 0;
}

void ble_cache(uint8_t conn, uint8_t chan, const uint8_t *data, size_t len)
{
    conn_t *c = by_index(conn);
    if ((c == NULL && conn != PN_RL_CONN_ANY) || len > CACHE_MAX ||
        (chan != PN_CHAN_DEV_INFO && chan != PN_CHAN_BIND_STATE)) {
        ESP_LOGW(TAG, "读取内容没放进去：连接 %u 通道 0x%02x，%u 字节", conn, chan, (unsigned)len);
        return;
    }
    text_t *t = &(c ? c->own : s_any)[chan == PN_CHAN_BIND_STATE];
    memcpy(t->buf, data, len);
    t->len = (uint16_t)len;
}

/* ---------------- 广播 ---------------- */

static void adv_halt(void)
{
    if (ble_gap_adv_active()) {
        ble_gap_adv_stop();
    }
    s_adv.on_air = PN_RL_ADV_OFF;
}

static int on_gap(struct ble_gap_event *ev, void *arg);

static int use_addr(void)
{
    const int rc = s_addr_dirty ? ble_hs_id_set_rnd(s_addr) : 0;
    if (rc == 0) {
        s_addr_dirty = false;
    }
    return rc;
}

static int adv_start(uint8_t mode)
{
    uint8_t buf[ADV_MAX];
    int rc = use_addr();
    if (rc == 0) {
        rc = ble_gap_adv_set_data(buf, (int)adv_build(buf, s_adv.cfg.flags, s_adv.cfg.tail));
    }
    if (rc == 0) {
        rc = ble_gap_adv_rsp_set_data(buf, (int)adv_build_rsp(buf, s_adv.cfg.name));
    }
    if (rc == 0) {
        const uint16_t itvl = mode == PN_RL_ADV_SLOW ? ADV_SLOW : ADV_FAST;
        const struct ble_gap_adv_params p = {
            .conn_mode = BLE_GAP_CONN_MODE_UND,
            .disc_mode = BLE_GAP_DISC_MODE_GEN,
            .itvl_min = itvl,
            .itvl_max = itvl,
        };
        rc = ble_gap_adv_start(BLE_OWN_ADDR_RANDOM, NULL, BLE_HS_FOREVER, &p, on_gap, NULL);
    }
    return rc;
}

/* 让实际的广播和想要的一致。两条连接都占满时没法再被连，先停着 */
static void adv_apply(int64_t now)
{
    if (s_adv.until != 0 && now >= s_adv.until) {
        s_adv.until = 0;
        s_adv.cfg.mode = s_adv.cfg.mode == PN_RL_ADV_FAST ? PN_RL_ADV_SLOW : PN_RL_ADV_OFF;
    }
    const uint8_t want = s_synced && free_slot() ? s_adv.cfg.mode : PN_RL_ADV_OFF;
    if ((want == s_adv.on_air && !s_adv.dirty) || now < s_adv.retry_at) {
        return;
    }
    adv_halt();
    s_adv.retry_at = 0;
    s_adv.dirty = false;
    if (want != PN_RL_ADV_OFF) {
        const int rc = adv_start(want);
        if (rc == 0) {
            s_adv.on_air = want;
        } else {
            ESP_LOGW(TAG, "广播没开起来 %d", rc);
            s_adv.retry_at = now + ADV_RETRY_MS;
            s_adv.dirty = true;
        }
    }
}

void ble_adv(const pn_rl_adv_t *a)
{
    const int64_t now = now_ms();
    s_adv.cfg = *a;
    s_adv.cfg.name[sizeof(s_adv.cfg.name) - 1] = 0;
    s_adv.until = a->mode == PN_RL_ADV_FAST ? now + FAST_MS
                : a->mode == PN_RL_ADV_PAIR && a->seconds ? now + a->seconds * 1000 : 0;
    s_adv.retry_at = 0;
    s_adv.dirty = true;
    ble_svc_gap_device_name_set(s_adv.cfg.name);
    settle();
}

/* ---------------- 配对 ---------------- */

static void refused(void)
{
    if (guard_refused(&s_guard, now_ms())) {
        const pn_rl_reject_t r = { .n = s_guard.total };
        rl_put(PN_RL_E_REJECT, &r, sizeof(r));
    }
}

static void pair_failed(conn_t *c, int status)
{
    const pn_rl_pair_end_t e = { .conn = idx_of(c), .status = (int16_t)status };
    rl_put(PN_RL_E_PAIR_END, &e, sizeof(e));
    c->pairing = false;
    c->numcmp_until = 0;
}

void ble_tap_pairing(uint16_t handle)
{
    conn_t *c = by_handle(handle);
    if (c == NULL) {
        return;
    }
    const int64_t now = now_ms();
    if (guard_may_pair(&s_guard, idx_of(c), now)) {
        c->pairing = true;
        return;
    }
    refused();
    /* 窗口关着时协议栈自己会拒绝，这里只管计数。窗口是开给别人的，协议栈就会照常往下配，只能把它断开 */
    if (guard_window_open(&s_guard, now)) {
        terminate(c);
    }
}

static void answer_numcmp(conn_t *c, bool ok)
{
    struct ble_sm_io io = { .action = BLE_SM_IOACT_NUMCMP, .numcmp_accept = ok };
    const int rc = ble_sm_inject_io(c->handle, &io);
    c->numcmp_until = 0;
    if (rc != 0) {
        ESP_LOGW(TAG, "比对结果没交进去 %d", rc);
    }
    if (!ok) {
        /* 协议栈这时只回手机一句「数字不符」，那次配对仍然挂着，30 秒内手机再来配它一声不吭
         * （IDF 6.1 的 ble_sm_inject_io、ble_sm_pair_req_rx）。替它收掉，用户才能马上再试 */
        c->pairing = false;
        ble_sm_connection_broken(c->handle);
    }
}

static void on_passkey(const struct ble_gap_event *ev)
{
    conn_t *c = by_handle(ev->passkey.conn_handle);
    if (c == NULL) {
        return;
    }
    /* 我们报的能力是「能显示、能按是否」，对方要是只有键盘会走成输入六位数，不支持 */
    if (ev->passkey.params.action != BLE_SM_IOACT_NUMCMP) {
        pair_failed(c, BLE_HS_SM_US_ERR(BLE_SM_ERR_AUTHREQ));
        terminate(c);
        return;
    }
    if (!guard_may_pair(&s_guard, idx_of(c), now_ms())) {
        answer_numcmp(c, false);
        refused();
        terminate(c);
        return;
    }
    const pn_rl_numcmp_t n = { .conn = idx_of(c), .code = ev->passkey.params.numcmp };
    rl_put(PN_RL_E_NUMCMP, &n, sizeof(n));
    c->numcmp_until = now_ms() + NUMCMP_MS;
}

void ble_numcmp(uint8_t conn, bool ok)
{
    conn_t *c = by_index(conn);
    if (c == NULL || c->numcmp_until == 0) {
        return;
    }
    answer_numcmp(c, ok);
    if (!ok) {
        pair_failed(c, BLE_HS_SM_US_ERR(BLE_SM_ERR_NUMCMP));    /* 协议栈这时不给事件，自己报 */
    }
    settle();
}

static int on_repeat_pairing(const struct ble_gap_event *ev)
{
    const conn_t *c = by_handle(ev->repeat_pairing.conn_handle);
    struct ble_gap_conn_desc d;
    if (c == NULL || !guard_may_pair(&s_guard, idx_of(c), now_ms()) || ble_gap_conn_find(c->handle, &d) != 0) {
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    }
    ble_store_util_delete_peer(&d.peer_id_addr);
    return BLE_GAP_REPEAT_PAIRING_RETRY;
}

void ble_pair_window(const pn_rl_pair_window_t *w)
{
    guard_window(&s_guard, w->on, w->conn, w->seconds, now_ms());
    settle();
}

void ble_security(uint8_t conn)
{
    const conn_t *c = by_index(conn);
    if (c) {
        ble_gap_security_initiate(c->handle);
    }
}

void ble_bond_clear(uint8_t keep_conn)
{
    const ble_addr_t *keep = NULL;
    if (keep_conn != PN_RL_CONN_ANY) {
        if (keep_conn >= PN_RL_CONN_MAX || !s_conn[keep_conn].peer_valid) {
            ESP_LOGE(TAG, "不知道 %u 号连接是谁，配对表没动", keep_conn);
            return;
        }
        keep = &s_conn[keep_conn].peer;
    }
    ble_addr_t peers[CONFIG_BT_NIMBLE_MAX_BONDS];
    int n = 0;
    adv_halt();                 /* 有广播或扫描在跑时 ble_gap_unpair() 会回「忙」 */
    ble_gap_disc_cancel();
    s_adv.dirty = true;
    ble_store_util_bonded_peers(peers, &n, CONFIG_BT_NIMBLE_MAX_BONDS);
    for (int i = 0; i < n; i++) {
        if (keep == NULL || ble_addr_cmp(&peers[i], keep) != 0) {
            ble_gap_unpair(&peers[i]);      /* 那台手机正连着的话会一起断开 */
        }
    }
    settle();
}

/* ---------------- 连接 ---------------- */

static void apply_profile(conn_t *c)
{
    if (!c->profile_dirty) {
        return;
    }
    const int rc = ble_gap_update_params(c->handle, &k_profile[c->profile]);
    if (rc != BLE_HS_EALREADY) {            /* 上一次还没改完的话，等 CONN_UPDATE 再来 */
        c->profile_dirty = false;
    }
}

void ble_profile(uint8_t conn, uint8_t profile)
{
    conn_t *c = by_index(conn);
    if (c && profile < sizeof(k_profile) / sizeof(k_profile[0])) {
        c->profile = profile;
        c->profile_dirty = true;
        apply_profile(c);
    }
}

void ble_disconnect(uint8_t conn)
{
    conn_t *c = by_index(conn);
    if (c) {
        c->closing = true;
        c->close_at = now_ms() + CLOSE_MS;
        pump(c);
        settle();
    }
}

static void report_conn(const conn_t *c, bool first)
{
    struct ble_gap_conn_desc d;
    if (ble_gap_conn_find(c->handle, &d) == 0) {
        const pn_rl_conn_t e = { idx_of(c), c->bonded, ble_att_mtu(c->handle), d.conn_itvl };
        rl_put(PN_RL_E_CONN, &e, sizeof(e), .first = first);
    }
}

static void report_enc(const conn_t *c, uint8_t key_size, int status, bool first)
{
    const pn_rl_enc_t e = {
        .conn = idx_of(c), .ok = status == 0, .authenticated = c->authenticated, .bonded = c->bonded,
        .key_size = key_size, .status = (int16_t)status,
    };
    rl_put(PN_RL_E_ENC, &e, sizeof(e), .first = first);
}

static void report_sub(const conn_t *c, int i, bool on, bool first)
{
    const pn_rl_sub_t e = { idx_of(c), gatt_notifier_chan(i), on };
    rl_put(PN_RL_E_SUB, &e, sizeof(e), .first = first);
}

static void offer_to_ancs(const conn_t *c)
{
    if (c->handle != BLE_HS_CONN_HANDLE_NONE && c->encrypted && c->authenticated && c->bonded) {
        ancs_secured(c->handle);
    }
}

static void on_connect(const struct ble_gap_event *ev)
{
    s_adv.on_air = PN_RL_ADV_OFF;           /* 被连上，或者没连成，可连接的广播都已经停了 */
    if (ev->connect.status != 0) {
        return;
    }
    conn_t *c = free_slot();
    struct ble_gap_conn_desc d;
    if (c == NULL || ble_gap_conn_find(ev->connect.conn_handle, &d) != 0) {
        ble_gap_terminate(ev->connect.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        return;
    }
    memset(c, 0, sizeof(*c));
    c->handle = ev->connect.conn_handle;
    c->peer = d.peer_id_addr;
    c->peer_valid = true;
    c->bonded = is_bonded(&c->peer);
    guard_connect(&s_guard, idx_of(c), c->bonded, now_ms());
    if (s_adv.cfg.mode == PN_RL_ADV_FAST) {     /* 等的人来了。慢慢播着，第二台仍然连得上 */
        s_adv.cfg.mode = PN_RL_ADV_SLOW;
        s_adv.until = 0;
    }
    ble_gap_set_prefered_le_phy(c->handle, BLE_GAP_LE_PHY_2M_MASK | BLE_GAP_LE_PHY_1M_MASK,
                                BLE_GAP_LE_PHY_2M_MASK | BLE_GAP_LE_PHY_1M_MASK, 0);
    ble_gap_set_data_len(c->handle, LL_OCTETS, LL_TIME_US);     /* 手机不一定会主动提 */
    report_conn(c, false);
}

static void on_disconnect(const struct ble_gap_event *ev)
{
    const uint16_t handle = ev->disconnect.conn.conn_handle;
    conn_t *c = by_handle(handle);
    ancs_disconnected(handle);
    if (c == NULL) {
        return;
    }
    const uint8_t i = idx_of(c);
    const unsigned lost = txq_reset(&c->txq, free_node);
    if (lost) {
        s_tx_dropped += lost;
        rl_credit(i, lost, lost);
    }
    if (c->encrypted && !c->authenticated) {
        ble_store_util_delete_peer(&c->peer);       /* 没比对过数字的配对不留 */
    }
    /* 陌生手机来了又走，不值得把 P4 叫起来 */
    const bool wake = s_guard.c[i].known;
    guard_disconnect(&s_guard, i);
    c->handle = BLE_HS_CONN_HANDLE_NONE;
    const pn_rl_disc_t e = { i, (uint8_t)ev->disconnect.reason };   /* 低 8 位就是 HCI 原因码 */
    rl_put(PN_RL_E_DISC, &e, sizeof(e), .wake = wake);
    for (int k = 0; k < PN_RL_CONN_MAX; k++) {                      /* 另一台够格的话，通知改从它那儿读 */
        offer_to_ancs(&s_conn[k]);
    }
}

static void on_enc_change(const struct ble_gap_event *ev)
{
    conn_t *c = by_handle(ev->enc_change.conn_handle);
    struct ble_gap_conn_desc d;
    if (c == NULL || ble_gap_conn_find(c->handle, &d) != 0) {
        return;
    }
    const int status = ev->enc_change.status;
    c->encrypted = d.sec_state.encrypted;
    c->authenticated = d.sec_state.authenticated;
    if (status != 0) {
        if (c->pairing) {
            pair_failed(c, status);
            if (status == BLE_HS_ETIMEOUT) {
                terminate(c);       /* 30 秒超时后，这条连接上不许再配对，要重新连（核心规范 卷 3 部分 H 3.4） */
            }
        } else if (status != BLE_HS_ENOTCONN) {     /* 连接没了会有 E_DISC，不用再说一遍 */
            report_enc(c, 0, status, false);
        }
        return;
    }
    c->pairing = false;
    c->numcmp_until = 0;
    c->bonded = d.sec_state.bonded;
    c->peer = d.peer_id_addr;               /* 第一次配对后才知道对方的真实地址 */
    report_enc(c, d.sec_state.key_size, 0, false);
    if (c->authenticated && c->bonded) {
        guard_known(&s_guard, idx_of(c));
        offer_to_ancs(c);
    }
}

static void on_subscribe(const struct ble_gap_event *ev)
{
    conn_t *c = by_handle(ev->subscribe.conn_handle);
    for (int i = 0; c && i < GATT_NOTIFIERS; i++) {
        if (gatt_val[i] == ev->subscribe.attr_handle) {
            const bool on = ev->subscribe.cur_notify;
            c->subs = (uint8_t)(on ? c->subs | 1u << i : c->subs & ~(1u << i));
            report_sub(c, i, on, false);
        }
    }
}

static int on_gap(struct ble_gap_event *ev, void *arg)
{
    conn_t *c;
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        on_connect(ev);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        on_disconnect(ev);
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        on_enc_change(ev);
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        on_passkey(ev);
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        return on_repeat_pairing(ev);
    case BLE_GAP_EVENT_SUBSCRIBE:
        on_subscribe(ev);
        break;
    case BLE_GAP_EVENT_MTU:
        c = by_handle(ev->mtu.conn_handle);
        if (c) {
            const pn_rl_mtu_t e = { idx_of(c), ev->mtu.value };
            rl_put(PN_RL_E_MTU, &e, sizeof(e));
        }
        break;
    case BLE_GAP_EVENT_CONN_UPDATE:
        c = by_handle(ev->conn_update.conn_handle);
        if (c) {
            apply_profile(c);
        }
        break;
    case BLE_GAP_EVENT_NOTIFY_RX:
        ancs_notified(ev->notify_rx.conn_handle, ev->notify_rx.attr_handle, ev->notify_rx.om);
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        s_adv.on_air = PN_RL_ADV_OFF;
        break;
    default:
        break;
    }
    settle();
    return 0;
}

/* ---------------- 到点要做的事 ---------------- */

static void sooner(int64_t *next, int64_t t)
{
    if (t != 0 && t != INT64_MAX && (*next == 0 || t < *next)) {
        *next = t;
    }
}

/* 每次有事之后都过一遍：到期的处理掉，再把定时器拨到下一个时刻。平时没有周期性的轮询 */
static void settle(void)
{
    const int64_t now = now_ms();
    int64_t next = 0;

    /* 1 = 一律不接受新配对，已有的配对不受影响；0 = 照常（docs/02 5.5） */
    const bool open = guard_window_open(&s_guard, now);
    ble_hs_cfg.sm_sec_lvl = open ? 0 : 1;
    if (open) {
        sooner(&next, s_guard.window_until);
    }
    for (int i; (i = guard_overstayed(&s_guard, now)) >= 0;) {
        guard_known(&s_guard, (uint8_t)i);      /* 处理过了，别再来一遍 */
        refused();
        terminate(&s_conn[i]);
    }
    sooner(&next, guard_next_check(&s_guard));

    for (int i = 0; i < PN_RL_CONN_MAX; i++) {
        conn_t *c = by_index((uint8_t)i);
        if (c == NULL) {
            continue;
        }
        if (c->numcmp_until != 0 && now >= c->numcmp_until) {
            answer_numcmp(c, false);
            pair_failed(c, BLE_HS_ETIMEOUT);
        }
        if (c->tx_retry_at != 0 && now >= c->tx_retry_at) {
            pump(c);
        }
        if (c->closing && now >= c->close_at) {
            terminate(c);
        }
        sooner(&next, c->numcmp_until);
        sooner(&next, c->tx_retry_at);
        sooner(&next, c->closing ? c->close_at : 0);
    }

    adv_apply(now);
    sooner(&next, s_adv.until);
    sooner(&next, s_adv.retry_at);

    if (next == 0) {
        ble_npl_callout_stop(&s_tick);
    } else {
        ble_npl_callout_reset(&s_tick, ble_npl_time_ms_to_ticks32(next > now ? (uint32_t)(next - now) : 1));
    }
}

static void on_tick(struct ble_npl_event *ev) { settle(); }

/* ---------------- 重报和杂项 ---------------- */

void ble_p4_restarted(void)
{
    s_any[0].len = s_any[1].len = 0;
    for (int i = 0; i < PN_RL_CONN_MAX; i++) {
        conn_t *c = by_index((uint8_t)i);
        if (c == NULL) {
            continue;
        }
        s_tx_dropped += txq_reset(&c->txq, free_node);      /* P4 会按满格重新算，不用还 */
        c->own[0].len = c->own[1].len = 0;
        if (c->numcmp_until != 0) {     /* 屏上的六位数已经没了，没人能确认 */
            answer_numcmp(c, false);
        }
    }
    settle();
}

void ble_report(bool with_gone)
{
    for (int i = 0; i < PN_RL_CONN_MAX; i++) {
        const conn_t *c = by_index((uint8_t)i);
        if (c == NULL) {
            if (with_gone) {
                const pn_rl_disc_t e = { (uint8_t)i, 0 };
                rl_put(PN_RL_E_DISC, &e, sizeof(e), .first = true);
            }
            continue;
        }
        report_conn(c, true);
        const pn_rl_mtu_t m = { (uint8_t)i, ble_att_mtu(c->handle) };
        rl_put(PN_RL_E_MTU, &m, sizeof(m), .first = true);
        struct ble_gap_conn_desc d;
        if (c->encrypted && ble_gap_conn_find(c->handle, &d) == 0) {
            report_enc(c, d.sec_state.key_size, 0, true);
        }
        for (int k = 0; k < GATT_NOTIFIERS; k++) {
            if (c->subs & (1u << k)) {
                report_sub(c, k, true, true);
            }
        }
    }
}

static void save_addr(void)
{
    nvs_handle_t h;
    if (nvs_open("ble", NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_set_blob(h, "addr", s_addr, sizeof(s_addr)) != ESP_OK || nvs_commit(h) != ESP_OK) {
            ESP_LOGE(TAG, "地址没存进去");
        }
        nvs_close(h);
    }
}

static void new_addr(void)
{
    esp_fill_random(s_addr, sizeof(s_addr));
    s_addr[5] |= 0xC0;          /* 随机静态地址：最高两位是 1（蓝牙核心规范 卷 6 部分 B 1.3.2.1） */
    save_addr();
}

void ble_addr_rotate(void)
{
    new_addr();
    s_addr_dirty = true;        /* 下次开始广播时换上 */
}

void ble_battery(uint8_t pct)
{
    ble_svc_bas_battery_level_set(pct);
}

void ble_fill_boot(pn_rl_boot_t *b)
{
    b->credits = BLE_CREDITS;
    int n = 0;
    ble_addr_t peers[CONFIG_BT_NIMBLE_MAX_BONDS];
    ble_store_util_bonded_peers(peers, &n, CONFIG_BT_NIMBLE_MAX_BONDS);
    b->bonds = (uint8_t)n;
    for (int i = 0; i < 6; i++) {
        b->addr[i] = s_addr[5 - i];         /* 高字节在前，和手机上显示的一样 */
    }
}

void ble_fill_stats(pn_rl_stats_t *s)
{
    s->rx_frames = s_rx_frames;
    s->tx_frames = s_tx_frames;
    s->tx_dropped = s_tx_dropped;
    for (int i = 0; i < PN_RL_CONN_MAX; i++) {
        const conn_t *c = by_index((uint8_t)i);
        if (c && ble_gap_conn_rssi(c->handle, &s->rssi) == 0) {
            break;
        }
    }
}

/* ---------------- 启动 ---------------- */

static void on_sync(void)
{
    s_synced = true;
    s_addr_dirty = true;
    use_addr();                 /* 没开广播时也要有地址，自检的扫描要用；没成的话开广播时再来一次 */
    s_adv.dirty = true;
    settle();
}

static void on_reset(int reason)
{
    ESP_LOGE(TAG, "协议栈复位 %d", reason);
    s_synced = false;
    s_adv.on_air = PN_RL_ADV_OFF;
}

static void host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void ble_init(void)
{
    ESP_ERROR_CHECK(nimble_port_init());
    for (int i = 0; i < PN_RL_CONN_MAX; i++) {
        s_conn[i].handle = BLE_HS_CONN_HANDLE_NONE;
    }

    nvs_handle_t h;
    size_t n = sizeof(s_addr);
    esp_err_t e = nvs_open("ble", NVS_READONLY, &h);
    if (e == ESP_OK) {
        e = nvs_get_blob(h, "addr", s_addr, &n);
        nvs_close(h);
    }
    if (e != ESP_OK || n != sizeof(s_addr)) {
        new_addr();
    }

    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    /* docs/02 5.5：只用安全连接、要数字比对、要绑定 */
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_YESNO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_sc_only = 1;
    ble_hs_cfg.sm_sec_lvl = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    gatt_register();
    ble_store_config_init();
    tap_init();
    ble_npl_callout_init(&s_tick, nimble_port_get_dflt_eventq(), on_tick, NULL);
}

void ble_run(void)
{
    nimble_port_freertos_init(host_task);
}
