#include "ancs.h"

#include <string.h>

#include "esp_log.h"
#include "nimble/nimble_port.h"

#include "ancs_proto.h"
#include "ancs_uuid.h"
#include "rl.h"

/* 规格里没写期限，这两个数没有依据，待真机调 */
#define ANSWER_MS    5000       /* iPhone 收下取属性的命令以后，最多等这么久把内容发完 */
#define RETRY_MS     2000       /* 协议栈一时没资源，隔多久从头再来 */

#define ERR_GAVE_UP  0xFFFF     /* 没办成，又不是 iPhone 明说的错误 */

enum { CHANGED, DATA, NOTIF, CTRL, N_CHR };
static const ble_uuid_t *const k_chr[N_CHR] = {
    [CHANGED] = BLE_UUID16_DECLARE(0x2A05),         /* 通用属性服务里的「服务变了」 */
    [DATA]    = BLE_UUID128_DECLARE(ANCS_UUID_DATA),
    [NOTIF]   = BLE_UUID128_DECLARE(ANCS_UUID_NOTIF),
    [CTRL]    = BLE_UUID128_DECLARE(ANCS_UUID_CTRL),
};

typedef enum {
    OFF,
    FIND_GATT, LIST_GATT, SUB_CHANGED,              /* 先盯住「服务变了」：这个服务不保证一直在，晚点才放开授权也靠它知道 */
    FIND_ANCS, LIST_ANCS, SUB_DATA, SUB_NOTIF,      /* 数据源要先订阅，不然头几条通知的内容没处收 */
    READY,
    WAITING,                                        /* 没有这个服务或不让订阅，等「服务变了」 */
} step_t;

static const char *TAG = "ancs";

static struct {
    uint16_t   conn;
    bool       enabled;
    step_t     step;
    uint8_t    state;               /* pn_rl_ancs_state_t */
    uint32_t   trip;                /* 每次从头来加一，旧回调靠它认出自己过期了 */
    uint16_t   start, end;          /* 正在看的服务的句柄范围 */
    uint16_t   val[N_CHR], cccd[N_CHR];
    uint8_t    last;                /* 刚数到哪个特征；N_CHR = 不认识的 */

    ancs_q_t   q;
    ancs_cmd_t cmd;                 /* 正在办的那条 */
    bool       busy, wrote, got;    /* 有一条在办；iPhone 收下命令了；内容收完了 */
    ancs_asm_t a;
    uint8_t    out[2400];           /* 三个长属性各 512，其余几个短的，再加每个 3 字节的头 */
} s;

static struct ble_npl_callout s_timer;

static void go(step_t step);

static void report(uint8_t state)
{
    if (state != s.state) {
        s.state = state;
        ESP_LOGI(TAG, "状态 %u", state);
        rl_put(PN_RL_E_ANCS_STATE, &state, 1);
    }
}

static void arm(uint32_t ms)
{
    ble_npl_callout_reset(&s_timer, ble_npl_time_ms_to_ticks32(ms));
}

/* ---------------- 命令：一次只办一条 ---------------- */

/* got = 收到的属性；没开始办的填 NULL */
static void answer(const ancs_cmd_t *c, uint16_t err, const ancs_asm_t *got)
{
    if (c->act) {
        const pn_rl_ancs_result_t r = { .uid = c->uid, .action = c->action, .err = err };
        rl_put(PN_RL_E_ANCS_RESULT, &r, sizeof(r), .re = c->re);
        return;
    }
    const pn_rl_ancs_attr_t r = { .uid = c->uid, .last = 1, .n = got ? got->n : 0 };
    rl_put(PN_RL_E_ANCS_ATTR, &r, sizeof(r), .re = c->re, .data = s.out, .data_len = got ? got->len : 0);
}

static void feed(void);

/* 中途断了，也把已经收完整的那几个属性交出去：来电先有个名字总比什么都没有强 */
static void finish(uint16_t err)
{
    s.busy = false;
    ble_npl_callout_stop(&s_timer);
    answer(&s.cmd, err, s.cmd.act ? NULL : &s.a);
    feed();
}

static bool current(const void *trip, const struct ble_gatt_error *e)
{
    /* 断线时所有没办完的都会带着 ENOTCONN 回来，等断线事件一起收拾 */
    return (uint32_t)(uintptr_t)trip == s.trip && e->status != BLE_HS_ENOTCONN;
}

static int on_ctrl_written(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *attr, void *trip)
{
    if (!current(trip, e) || !s.busy) {
        return 0;
    }
    if (e->status != 0) {
        const bool said = e->status >= BLE_HS_ERR_ATT_BASE && e->status < BLE_HS_ERR_ATT_BASE + 0x100;
        finish(said ? (uint16_t)(e->status - BLE_HS_ERR_ATT_BASE) : ERR_GAVE_UP);
    } else if (s.cmd.act || s.got) {
        finish(0);
    } else {
        s.wrote = true;
        arm(ANSWER_MS);
    }
    return 0;
}

static void feed(void)
{
    uint8_t buf[ANCS_GET_MAX];
    if (s.step != READY || s.busy || !ancs_q_take(&s.q, &s.cmd)) {
        return;
    }
    s.busy = true;
    s.wrote = s.got = false;
    size_t n;
    if (s.cmd.act) {
        n = ancs_build_action(buf, s.cmd.uid, s.cmd.action);
    } else {
        n = ancs_build_get(buf, s.cmd.uid, s.cmd.mask, s.cmd.max_len);
        ancs_asm_begin(&s.a, s.cmd.uid, s.cmd.mask, s.out, sizeof(s.out));
    }
    if (ble_gattc_write_flat(s.conn, s.val[CTRL], buf, (uint16_t)n, on_ctrl_written, (void *)(uintptr_t)s.trip) != 0) {
        finish(ERR_GAVE_UP);
    }
}

static void submit(const ancs_cmd_t *c)
{
    ancs_cmd_t out = *c;
    if (s.step != READY || ancs_q_put(&s.q, c, &out) != 0) {
        answer(&out, ERR_GAVE_UP, NULL);    /* 没就绪、放不下，或者挤掉了一条旧的 */
    }
    feed();
}

void ancs_get(const pn_rl_ancs_get_t *g, uint16_t re)
{
    submit(&(const ancs_cmd_t){ .uid = g->uid, .mask = g->mask, .max_len = g->max_len, .re = re });
}

void ancs_act(const pn_rl_ancs_act_t *a, uint16_t re)
{
    submit(&(const ancs_cmd_t){ .act = true, .uid = a->uid, .action = a->action, .re = re });
}

static void on_data(const struct os_mbuf *om)
{
    if (!s.busy || s.cmd.act || s.got) {
        return;                             /* 超时以后才到的，没人要了 */
    }
    ancs_feed_t r = ANCS_MORE;
    for (; om && r == ANCS_MORE; om = SLIST_NEXT(om, om_next)) {
        r = ancs_asm_feed(&s.a, om->om_data, om->om_len);
    }
    if (r == ANCS_BAD && !s.a.head_ok) {
        /* 连开头都不是这一条的：上一条超时之后拖到现在的尾巴，扔掉接着等 */
        ancs_asm_begin(&s.a, s.cmd.uid, s.cmd.mask, s.out, sizeof(s.out));
    } else if (r == ANCS_BAD) {
        finish(ERR_GAVE_UP);
    } else if (r == ANCS_DONE) {
        s.got = true;
        if (s.wrote) {                      /* 不然等 iPhone 收下命令的回音，它没回之前不能写下一条 */
            finish(0);
        }
    }
}

/* ---------------- 找服务、订阅 ---------------- */

static void give_up(uint8_t state)
{
    s.step = WAITING;
    report(state);
}

static void done(int status)
{
    const bool ok = status == 0;
    switch (s.step) {
    case FIND_GATT:
        go(ok ? LIST_GATT : FIND_ANCS);
        break;
    case LIST_GATT:
        go(ok && s.cccd[CHANGED] ? SUB_CHANGED : FIND_ANCS);
        break;
    case SUB_CHANGED:                       /* 订不上也不耽误正事 */
        go(FIND_ANCS);
        break;
    case FIND_ANCS:
        if (ok) {
            report(PN_RL_ANCS_FOUND);
            go(LIST_ANCS);
        } else {
            give_up(PN_RL_ANCS_NONE);
        }
        break;
    case LIST_ANCS:
        if (ok && s.cccd[DATA] && s.cccd[NOTIF] && s.val[CTRL]) {
            go(SUB_DATA);
        } else {
            give_up(PN_RL_ANCS_NONE);
        }
        break;
    case SUB_DATA:
    case SUB_NOTIF:
        if (!ok) {
            give_up(PN_RL_ANCS_DENIED);
        } else if (s.step == SUB_DATA) {
            go(SUB_NOTIF);
        } else {
            s.step = READY;
            report(PN_RL_ANCS_READY);
        }
        break;
    default:
        break;
    }
}

static int on_svc(uint16_t conn, const struct ble_gatt_error *e, const struct ble_gatt_svc *svc, void *trip)
{
    if (!current(trip, e)) {
        return BLE_HS_EAPP;
    }
    if (e->status == 0) {
        s.start = svc->start_handle;
        s.end = svc->end_handle;
    } else {
        done(e->status == BLE_HS_EDONE && s.start != 0 ? 0 : BLE_HS_ENOENT);
    }
    return 0;
}

/* 把服务里的属性从头数一遍：特征的值在前，它的订阅开关（0x2902）跟在后面 */
static int on_attr(uint16_t conn, const struct ble_gatt_error *e, uint16_t first, const struct ble_gatt_dsc *d,
                   void *trip)
{
    if (!current(trip, e)) {
        return BLE_HS_EAPP;
    }
    if (e->status != 0) {
        done(e->status == BLE_HS_EDONE ? 0 : e->status);
        return 0;
    }
    const uint16_t u16 = ble_uuid_u16(&d->uuid.u);
    if (u16 == BLE_ATT_UUID_CHARACTERISTIC) {
        s.last = N_CHR;
    } else if (u16 == BLE_GATT_DSC_CLT_CFG_UUID16) {
        if (s.last < N_CHR) {
            s.cccd[s.last] = d->handle;
        }
    } else {
        for (uint8_t i = 0; i < N_CHR; i++) {
            if (ble_uuid_cmp(&d->uuid.u, k_chr[i]) == 0) {
                s.val[i] = d->handle;
                s.last = i;
            }
        }
    }
    return 0;
}

static int on_sub(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *attr, void *trip)
{
    if (current(trip, e)) {
        done(e->status);
    }
    return 0;
}

static int subscribe(int chr, uint16_t how, ble_gatt_attr_fn *cb)
{
    return ble_gattc_write_flat(s.conn, s.cccd[chr], &how, sizeof(how), cb, (void *)(uintptr_t)s.trip);
}

static void go(step_t step)
{
    void *trip = (void *)(uintptr_t)s.trip;
    int rc = 0;
    s.step = step;
    switch (step) {
    case FIND_GATT:
    case FIND_ANCS:
        s.start = 0;
        rc = ble_gattc_disc_svc_by_uuid(s.conn, step == FIND_GATT ? BLE_UUID16_DECLARE(BLE_GATT_SVC_UUID16)
                                                                  : BLE_UUID128_DECLARE(ANCS_UUID_SVC), on_svc, trip);
        break;
    case LIST_GATT:
    case LIST_ANCS:
        s.last = N_CHR;
        rc = ble_gattc_disc_all_dscs(s.conn, s.start, s.end, on_attr, trip);
        break;
    case SUB_CHANGED:
        rc = subscribe(CHANGED, 2, on_sub);     /* 2 = 指示 */
        break;
    case SUB_DATA:
        rc = subscribe(DATA, 1, on_sub);        /* 1 = 通知 */
        break;
    case SUB_NOTIF:
        rc = subscribe(NOTIF, 1, on_sub);
        break;
    default:
        break;
    }
    if (rc != 0) {
        ESP_LOGW(TAG, "第 %d 步没发出去 %d，一会儿重来", step, rc);
        s.step = WAITING;
        arm(RETRY_MS);
    }
}

/* 停下来，没办完的命令都回「没办成」 */
static void stop(void)
{
    ancs_cmd_t c;
    s.trip++;
    s.step = OFF;
    ble_npl_callout_stop(&s_timer);
    if (s.busy) {
        finish(ERR_GAVE_UP);
    }
    while (ancs_q_take(&s.q, &c)) {
        answer(&c, ERR_GAVE_UP, NULL);
    }
}

static void restart(void)
{
    stop();
    memset(s.val, 0, sizeof(s.val));
    memset(s.cccd, 0, sizeof(s.cccd));
    go(FIND_GATT);
}

static void on_timer(struct ble_npl_event *ev)
{
    if (s.step == READY && s.busy) {
        finish(ERR_GAVE_UP);
    } else if (s.step == WAITING) {
        restart();
    }
}

static void on_changed(const struct os_mbuf *om)
{
    uint16_t range[2];
    if (os_mbuf_copydata(om, 0, sizeof(range), range) != 0) {
        return;
    }
    /* 变的是别的服务（比如某个 App 刚注册了一个），不用理 */
    if (s.step == READY && (range[1] < s.start || range[0] > s.end)) {
        return;
    }
    if (s.state == PN_RL_ANCS_READY || s.state == PN_RL_ANCS_FOUND) {
        report(PN_RL_ANCS_LOST);
    }
    restart();
}

/* ---------------- 对外 ---------------- */

void ancs_init(void)
{
    s.conn = BLE_HS_CONN_HANDLE_NONE;
    ble_npl_callout_init(&s_timer, nimble_port_get_dflt_eventq(), on_timer, NULL);
}

void ancs_enable(bool on)
{
    if (on == s.enabled) {
        return;
    }
    s.enabled = on;
    if (s.conn == BLE_HS_CONN_HANDLE_NONE) {
        return;
    }
    if (on) {
        restart();
        return;
    }
    if (s.step == READY) {                  /* 退订，不然 iPhone 会一直往这边发 */
        subscribe(NOTIF, 0, NULL);
        subscribe(DATA, 0, NULL);
    }
    stop();
    report(PN_RL_ANCS_NONE);
}

void ancs_secured(uint16_t conn)
{
    if (s.conn == BLE_HS_CONN_HANDLE_NONE) {
        s.conn = conn;
        if (s.enabled) {
            restart();
        }
    }
}

void ancs_disconnected(uint16_t conn)
{
    if (conn == s.conn) {
        stop();
        s.conn = BLE_HS_CONN_HANDLE_NONE;
        report(PN_RL_ANCS_NONE);
    }
}

void ancs_notified(uint16_t conn, uint16_t attr, const struct os_mbuf *om)
{
    if (conn != s.conn || s.step == OFF) {
        return;
    }
    if (attr == s.val[CHANGED]) {
        on_changed(om);
    } else if (attr == s.val[DATA]) {
        on_data(om);
    } else if (attr == s.val[NOTIF]) {
        uint8_t raw[8];
        pn_rl_ancs_notif_t n;
        if (os_mbuf_copydata(om, 0, sizeof(raw), raw) == 0 && ancs_parse_notif(raw, sizeof(raw), &n)) {
            rl_put(PN_RL_E_ANCS_NOTIF, &n, sizeof(n), .wake = n.event == 0 && n.category == ANCS_CAT_CALL);
        }
    }
}

void ancs_report(void)
{
    rl_put(PN_RL_E_ANCS_STATE, &s.state, 1, .first = true);
}
