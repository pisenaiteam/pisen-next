/*
 * c6.c —— 虚拟 C6，连同它那头的手机。
 *
 * 对 P4 说 pn_rl.h 的消息，和真 C6 一样只搬字节；规矩（谁能配对、陌生手机多久请走、订阅和加密没到位就丢、
 * 控制消息先走、格子用完要等）照 firmware/c6 的 ble.c guard.c txq.c 写，数也取那里的。
 * 对手机是一个 TCP 口，外层和 0xF0 见 docs/02 §1、§9。核心看到的是「蓝牙连接」，所以走的是和真机同一条路。
 *
 * 空口是一条：两条连接、两个方向各按带宽排队，一帧「发完」了才还格子。
 * 所有状态归 s_mu；P4 发来的先进 s_in，那把锁最小（pn_radio_rl 是拿着自己的锁把消息交过来的，不能让它等）。
 */
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "link/pn_outer.h"
#include "pn_internal.h"
#include "pn_rl.h"
#include "sim_io.h"

#define CONNS       PN_RL_CONN_MAX
#define SLOTS       16              /* 每条连接的发送格数，同 TXQ_SLOTS */
#define BONDS       3               /* CONFIG_BT_NIMBLE_MAX_BONDS */
#define NOTIFS      32
#define VALUE_MAX   512             /* 蓝牙一个属性最长这么多 */
#define MTU_DEF     247             /* docs/02 §9 的客户端按 247 来 */
#define KBPS_DEF    60              /* 每秒 60 KB：2M 物理层加长包，iPhone 上的常见值。待样机定 */
#define FAST_MS     30000
#define NUMCMP_MS   30000           /* C6 自己定 60 秒，但蓝牙协议 30 秒没动静就判失败，先到的算 */
#define STRANGER_MS 10000
#define MERGE_MS    60000
#define CLOSE_MS    1000
#define BOOT_MS     300             /* 复位以后多久能说话 */
#define FLAKY_MS    8000            /* flaky：蓝牙每隔这么久掉一次线，C6 每隔这么久自己重启一次 */
#define UP_HOLD     64              /* P4 那边压着这么多条没收走，就先不读手机发来的 */
#define IN_MAX      64
#define BURST_US    100000          /* 落后太多（刚拨快过）时，最多一口气补这么多 */

/* 断开原因：蓝牙 HCI 的编号 */
enum { GONE_TIMEOUT = 0x08, GONE_PHONE = 0x13, GONE_CLIP = 0x16 };

typedef struct frame { struct frame *next; int64_t at; uint8_t chan; uint16_t n; uint8_t d[]; } frame_t;
typedef struct { frame_t *head, *tail; } list_t;
typedef struct { uint16_t n; uint8_t d[VALUE_MAX]; } text_t;

typedef struct {
    int fd;                         /* -1 = 空着 */
    int64_t since;                  /* 陌生手机从这一刻数 10 秒 */
    uint16_t mtu;
    uint8_t subs, profile;
    bool enc, closing, lost;        /* closing：发完就断；lost：对面没了 */
    int bond;
    int64_t numcmp_until, close_at;
    uint32_t code;
    bool phone_ok, clip_ok;
    list_t q[2], late;              /* 等着发的：0 控制 1 大数据；late = 发完了、还在路上（slow 的额外延迟） */
    int queued;
    text_t own[2];                  /* 给这条连接的 dev_info、bind_state */
    pn_outer_t in; uint8_t inbuf[PN_OUTER_BUF];
    uint8_t *out; size_t out_n, out_cap;
} conn_t;

typedef struct up { struct up *next; int64_t at; uint8_t type; uint16_t re, n; uint8_t d[]; } up_t;
typedef struct in { struct in *next; size_t n; uint8_t d[]; } in_t;
typedef struct { uint32_t uid; uint8_t cat, flags; char app[64], title[128], msg[512]; } notif_t;

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER, s_in_mu = PTHREAD_MUTEX_INITIALIZER;
static sim_loop_t s_loop;
static pthread_t s_th;
static atomic_bool s_stop;
static int s_listen = -1;

static in_t *s_in, **s_in_end = &s_in;  static int s_in_n;          /* s_in_mu */

static up_t *s_up, **s_up_end = &s_up;  static int s_up_n;  static int64_t s_up_at, s_retry_at;
static uint16_t s_seq;
static bool s_hello, s_dead;            /* P4 打过招呼了；自己死着 */
static int64_t s_boot_at;               /* 复位中，到这一刻起来 */

static conn_t s_conn[CONNS];
static int s_peer[CONNS];               /* 这个位置上次是哪条配对：断开以后 P4 才说「只留它的」 */
static text_t s_any[2];
static struct { bool used; uint32_t t; uint8_t ltk[16]; } s_bond[BONDS];
static uint32_t s_bond_t;
static uint8_t s_addr[6];
static struct { bool set; uint8_t mode, flags, tail[2]; char name[12]; int64_t until; } s_adv;
static struct { int64_t until; uint8_t conn; } s_win;               /* until：0 关着，INT64_MAX 不限时 */
static uint16_t s_rejects;  static int64_t s_reject_at;

static int s_kbps = KBPS_DEF, s_lag_ms, s_mtu = MTU_DEF;
static int64_t s_refuse_until, s_flaky_at, s_reset_at;
static struct { frame_t *f; conn_t *c; int64_t done_us; int turn; } s_air;      /* 正在空口上的那一帧 */
static int64_t s_rx_free_us;
static uint32_t s_rx_frames, s_tx_frames, s_tx_dropped;

static bool s_clk_ok;  static int64_t s_clk_off;  static uint8_t s_clk_src;     /* 准时钟：Unix 毫秒 − 开机毫秒 */
static int64_t s_alarm[4];
static uint8_t s_batt;  static bool s_nfc;

static struct {
    bool want, deny; uint8_t st; uint32_t uid;
    notif_t n[NOTIFS];
    struct { uint32_t uid; bool pos; int64_t t; } act[20]; uint32_t act_n;
} s_ancs;

static const uint8_t OUT_CH[] = { PN_CH_BIND_EVT, PN_CH_BIND_STATE, PN_CH_CTL_TX, PN_CH_BULK_TX };      /* 能订阅的，位 = 下标 */

/* 管绑定的模块还没写的时候，没人开广播、开配对窗口、点「配对」，模拟器替它做主，线路才测得到。
 * P4 那边明说过怎么办（测试用 /port 叫的）就听它的 */
static bool s_told;
static bool no_bind(void) { return !s_told && strstr(" " SIM_STUBS " ", " bind "); }

/* ==================== 小东西 ==================== */

static int idx(const conn_t *c) { return (int)(c - s_conn); }
static conn_t *live(unsigned i) { return i < CONNS && s_conn[i].fd >= 0 ? &s_conn[i] : NULL; }
static int sub_bit(uint8_t chan) { for (int i = 0; i < (int)sizeof OUT_CH; i++) if (OUT_CH[i] == chan) return i; return -1; }
static int64_t epoch(int64_t now) { return now + s_clk_off; }
static int bonds(void) { int n = 0; for (int i = 0; i < BONDS; i++) n += s_bond[i].used; return n; }
static void sooner(int64_t *next, int64_t t) { if (t && t < *next) *next = t; }

static void put(list_t *l, frame_t *f) { f->next = NULL; if (l->tail) l->tail->next = f; else l->head = f; l->tail = f; }
static frame_t *take(list_t *l) { frame_t *f = l->head; if (f && !(l->head = f->next)) l->tail = NULL; return f; }
static void drop(list_t *l) { for (frame_t *f; (f = take(l)); ) free(f); }

static void path(char p[640]) { snprintf(p, 640, "%s/.sim/c6.json", g_opt.data); }

static void seed(uint8_t out[16])                                   /* 第一次用这个目录时定下，之后不变 */
{
    char p[640];
    size_t n = 0;
    snprintf(p, sizeof p, "%s/.sim/seed", g_opt.data);
    uint8_t *d = sim_read_file(p, &n);
    if (n == 16) memcpy(out, d, 16);
    else { arc4random_buf(out, 16); sim_write_file(p, out, 16); }
    free(d);
}

void sim_c6_mac(uint8_t mac[6])
{
    uint8_t s[16];
    seed(s);
    memcpy(mac, (const uint8_t[]){ 0x10, 0xBD, 0xA3, s[0], s[1], s[2] }, 6);
}

/* 配对表和对外地址，相当于 C6 的 NVS。链路密钥只在这个文件和线上出现，不进日志和 /state */
static void save(void)
{
    char p[640], h[33];
    cJSON *o = cJSON_CreateObject(), *a;
    pn_hex(h, s_addr, 6);
    cJSON_AddStringToObject(o, "addr", h);
    a = cJSON_AddArrayToObject(o, "bonds");
    for (int i = 0; i < BONDS; i++) if (s_bond[i].used) { pn_hex(h, s_bond[i].ltk, 16); cJSON_AddItemToArray(a, cJSON_CreateString(h)); }
    char *t = cJSON_PrintUnformatted(o);
    path(p);
    if (!sim_write_file(p, t, strlen(t))) sim_log(PN_LOG_E, "c6", "配对表没存进去");
    cJSON_free(t);
    cJSON_Delete(o);
}

static void new_addr(void) { arc4random_buf(s_addr, 6); s_addr[0] |= 0xC0; }    /* 随机静态地址：最高两位是 1 */

static void load_flash(void)
{
    char p[640];
    path(p);
    uint8_t *t = sim_read_file(p, NULL);
    cJSON *o = t ? cJSON_Parse((char *)t) : NULL;
    const cJSON *a = cJSON_GetObjectItem(o, "addr"), *e;
    int n = 0;
    cJSON_ArrayForEach(e, cJSON_GetObjectItem(o, "bonds")) if (n < BONDS && pn_unhex(s_bond[n].ltk, 16, e->valuestring)) s_bond[n++].used = true;
    if (!cJSON_IsString(a) || !pn_unhex(s_addr, 6, a->valuestring)) { new_addr(); save(); }
    free(t);
    cJSON_Delete(o);
}

/* ==================== 往 P4 说 ==================== */

static void tell_late(int late, uint8_t type, uint16_t re, const void *a, size_t na, const void *b, size_t nb)
{
    up_t *u = malloc(sizeof *u + na + nb);
    int64_t at = sim_now() + late + (sim_fault(SIM_P_C6) == SIM_F_SLOW ? sim_fault_ms(SIM_P_C6) : 0);
    if (at > s_up_at) s_up_at = at;                                 /* 先后不能乱 */
    *u = (up_t){ .at = s_up_at, .type = type, .re = re, .n = (uint16_t)(na + nb) };
    if (na) memcpy(u->d, a, na);
    if (nb) memcpy(u->d + na, b, nb);
    *s_up_end = u; s_up_end = &u->next; s_up_n++;
}
static void tell(uint8_t type, uint16_t re, const void *a, size_t na, const void *b, size_t nb) { tell_late(0, type, re, a, na, b, nb); }
#define SAY(type, ...) tell(type, 0, &__VA_ARGS__, sizeof __VA_ARGS__, NULL, 0)

static void flush_up(int64_t now)
{
    static uint8_t b[PN_RL_MAX];
    s_retry_at = 0;
    while (s_up && s_up->at <= now && (s_hello || s_up->type == PN_RL_E_BOOT)) {
        up_t *u = s_up;
        uint16_t seq = s_seq == 0xFFFF ? 1 : s_seq + 1;
        size_t n = pn_rl_pack(b, sizeof b, u->type, seq, u->re, u->d, u->n, NULL, 0);
        if (n && sim_radio_input(b, n) == PN_E_AGAIN) { s_retry_at = now + 5; return; }
        s_seq = seq;                                                /* 真送出去才编号 */
        if (!(s_up = u->next)) s_up_end = &s_up;
        s_up_n--;
        free(u);
    }
}

static void drop_up(void) { while (s_up) { up_t *u = s_up; s_up = u->next; free(u); } s_up_end = &s_up; s_up_n = 0; }

/* ==================== 往手机说 ==================== */

static void push_out(conn_t *c)
{
    while (c->out_n) {
        ssize_t k = send(c->fd, c->out, c->out_n, 0);
        if (k < 0 && errno == EINTR) continue;
        if (k < 0 && errno == EAGAIN) return;
        if (k <= 0) { c->lost = true; return; }
        memmove(c->out, c->out + k, c->out_n -= (size_t)k);
    }
}

static void phone(conn_t *c, uint8_t chan, const void *d, size_t n)
{
    if (c->out_cap < c->out_n + n + 3) c->out = realloc(c->out, c->out_cap = (c->out_n + n + 3) * 2);
    c->out_n += pn_tcp_wrap(c->out + c->out_n, c->out_cap - c->out_n, chan, d, n);
    push_out(c);
}

static void phone_lc(conn_t *c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void phone_lc(conn_t *c, const char *fmt, ...)
{
    char t[128];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    phone(c, PN_CH_LINK, t, (size_t)n);
}

/* ==================== iPhone 通知 ==================== */

static void say_notif(const notif_t *n, uint8_t event, uint8_t more)
{
    int same = 0;
    for (int i = 0; i < NOTIFS; i++) same += s_ancs.n[i].uid && s_ancs.n[i].cat == n->cat;
    SAY(PN_RL_E_ANCS_NOTIF, (pn_rl_ancs_notif_t){ event, (uint8_t)(n->flags | more), n->cat, (uint8_t)same, n->uid });
}

static notif_t *find_notif(uint32_t uid) { for (int i = 0; i < NOTIFS; i++) if (uid && s_ancs.n[i].uid == uid) return &s_ancs.n[i]; return NULL; }

static void ancs_settle(void)
{
    bool near = false;
    for (int i = 0; i < CONNS; i++) near |= s_conn[i].fd >= 0 && s_conn[i].enc;
    uint8_t st = !s_ancs.want ? PN_RL_ANCS_NONE : near ? (s_ancs.deny ? PN_RL_ANCS_DENIED : PN_RL_ANCS_READY) : s_ancs.st ? PN_RL_ANCS_LOST : PN_RL_ANCS_NONE;
    if (st == s_ancs.st) return;
    if (near && s_ancs.want) SAY(PN_RL_E_ANCS_STATE, (uint8_t){ PN_RL_ANCS_FOUND });
    s_ancs.st = st;
    SAY(PN_RL_E_ANCS_STATE, (uint8_t){ st });
    if (st == PN_RL_ANCS_READY) for (int i = 0; i < NOTIFS; i++) if (s_ancs.n[i].uid) say_notif(&s_ancs.n[i], 0, 4);   /* 早就在那儿的，iPhone 会带「旧的」标记再说一遍 */
}

static size_t attr(uint8_t *o, uint8_t id, const char *t, size_t max)
{
    size_t n = strlen(t);
    if (n > max) n = max;                                           /* iPhone 按字节截，可能切开半个汉字 */
    o[0] = id; o[1] = (uint8_t)n; o[2] = (uint8_t)(n >> 8);
    memcpy(o + 3, t, n);
    return n + 3;
}

static void ancs_get(const pn_rl_ancs_get_t *g, uint16_t re, int64_t now)
{
    uint8_t b[2048];
    size_t len = 0;
    const notif_t *n = s_ancs.st == PN_RL_ANCS_READY ? find_notif(g->uid) : NULL;
    pn_rl_ancs_attr_t r = { g->uid, 1, 0 };
    char size[12], date[24];
    time_t t = (time_t)(epoch(now) / 1000 + 8 * 3600);
    struct tm tm;
    strftime(date, sizeof date, "%Y%m%dT%H%M%S", gmtime_r(&t, &tm));
    for (uint8_t id = 0; n && id < 8; id++) {
        if (!(g->mask & (1u << id))) continue;
        snprintf(size, sizeof size, "%zu", strlen(n->msg));
        const char *v[8] = { n->app, n->title, "", n->msg, size, date, n->flags & 8 ? (n->cat == 1 ? "接听" : "打开") : "", n->flags & 16 ? (n->cat == 1 ? "拒绝" : "清除") : "" };
        len += attr(b + len, id, v[id], id >= 1 && id <= 3 ? g->max_len : 64);
        r.n++;
    }
    tell(PN_RL_E_ANCS_ATTR, re, &r, sizeof r, b, len);
}

static void ancs_act(const pn_rl_ancs_act_t *a, uint16_t re, int64_t now)
{
    notif_t *n = s_ancs.st == PN_RL_ANCS_READY ? find_notif(a->uid) : NULL;
    bool can = n && (n->flags & (a->action ? 16 : 8));
    const pn_rl_ancs_result_t r = { a->uid, a->action, can ? 0 : n ? 0xA3 : 0xA2 };     /* 苹果定的：A2 参数不对 A3 动作没做成 */
    tell(PN_RL_E_ANCS_RESULT, re, &r, sizeof r, NULL, 0);
    if (!can) return;
    s_ancs.act[s_ancs.act_n % 20].uid = a->uid;
    s_ancs.act[s_ancs.act_n % 20].pos = !a->action;
    s_ancs.act[s_ancs.act_n++ % 20].t = now;
    say_notif(n, 2, 0);                                             /* 接了、拒了，那条通知就没了 */
    n->uid = 0;
}

/* ==================== 配对 ==================== */

static bool win_open(int64_t now) { return now < s_win.until; }
static bool win_for(const conn_t *c) { return s_win.conn == PN_RL_CONN_ANY || s_win.conn == idx(c); }

static void refused(int64_t now)
{
    if (s_rejects && now - s_reject_at < MERGE_MS) return;          /* 一分钟内只算一次 */
    s_reject_at = now;
    s_rejects++;
    SAY(PN_RL_E_REJECT, (pn_rl_reject_t){ s_rejects });
}

static void hang_up(conn_t *c, int64_t now) { c->closing = true; c->close_at = now + CLOSE_MS; }

static void subscribe(conn_t *c, uint8_t chan)                      /* TCP 上没有「订阅」这句话，照 App 在蓝牙上的先后替它订 */
{
    c->subs |= (uint8_t)(1u << sub_bit(chan));
    SAY(PN_RL_E_SUB, (pn_rl_sub_t){ (uint8_t)idx(c), chan, 1 });
}

static void say_ltk(conn_t *c)
{
    char h[33];
    pn_hex(h, s_bond[c->bond].ltk, 16);
    phone_lc(c, "{\"lc\":\"enc\",\"ok\":true,\"ltk\":\"%s\"}", h);
}

static void secured(conn_t *c, int bond)
{
    c->enc = true; c->bond = bond; c->numcmp_until = 0;
    s_peer[idx(c)] = bond;
    s_bond[bond].t = ++s_bond_t;
    say_ltk(c);
    SAY(PN_RL_E_ENC, (pn_rl_enc_t){ .conn = (uint8_t)idx(c), .ok = 1, .authenticated = 1, .bonded = 1, .key_size = 16 });
    for (size_t i = 1; i < sizeof OUT_CH; i++) subscribe(c, OUT_CH[i]);
    ancs_settle();
    sim_touch();
}

static void pair_fail(conn_t *c, const char *why, int status)
{
    c->numcmp_until = 0;
    phone_lc(c, "{\"lc\":\"enc\",\"ok\":false,\"why\":\"%s\"}", why);
    SAY(PN_RL_E_PAIR_END, (pn_rl_pair_end_t){ (uint8_t)idx(c), (int16_t)status });
}

static void both_ok(conn_t *c)
{
    if (!c->phone_ok || !c->clip_ok) return;
    int b = -1;
    for (int i = 0; i < BONDS && b < 0; i++) if (!s_bond[i].used) b = i;
    for (int i = 0; i < BONDS && (b < 0 || s_bond[b].used); i++) {  /* 满了：挤掉最久没来、现在也没连着的 */
        bool here = false;
        for (int k = 0; k < CONNS; k++) here |= s_conn[k].fd >= 0 && s_conn[k].enc && s_conn[k].bond == i;
        if (!here && (b < 0 || s_bond[i].t < s_bond[b].t)) b = i;
    }
    arc4random_buf(s_bond[b].ltk, 16);
    s_bond[b].used = true;
    save();
    secured(c, b);
}

static void pair(conn_t *c, int64_t now)
{
    if (c->enc) { say_ltk(c); return; }
    if (c->numcmp_until) return;                                    /* 还在等两边点头 */
    if (!win_open(now) || !win_for(c)) {
        phone_lc(c, "{\"lc\":\"enc\",\"ok\":false,\"why\":\"%s\"}", bonds() ? "BUSY_BOUND" : "PAIR_TIMEOUT");
        refused(now);
        if (win_open(now)) hang_up(c, now);                         /* 窗口是开给别人的 */
        return;
    }
    c->code = 100000 + arc4random_uniform(900000);
    c->phone_ok = false;
    c->clip_ok = no_bind();
    c->numcmp_until = now + NUMCMP_MS;
    phone_lc(c, "{\"lc\":\"num\",\"code\":%u}", c->code);
    SAY(PN_RL_E_NUMCMP, (pn_rl_numcmp_t){ (uint8_t)idx(c), c->code });
}

static void resume(conn_t *c, const char *hex)
{
    uint8_t k[16];
    if (hex && pn_unhex(k, 16, hex)) for (int i = 0; i < BONDS; i++) if (s_bond[i].used && !memcmp(s_bond[i].ltk, k, 16)) { secured(c, i); return; }
    phone_lc(c, "{\"lc\":\"enc\",\"ok\":false,\"why\":\"NOT_BOUND\"}");
    SAY(PN_RL_E_ENC, (pn_rl_enc_t){ .conn = (uint8_t)idx(c), .status = 0x206 });        /* 对方有钥匙、这边没有 */
}

static void link_ctl(conn_t *c, const uint8_t *d, size_t n, int64_t now)
{
    cJSON *o = cJSON_ParseWithLength((const char *)d, n);
    const cJSON *lc = cJSON_GetObjectItem(o, "lc"), *ltk = cJSON_GetObjectItem(o, "ltk");
    const char *s = cJSON_IsString(lc) ? lc->valuestring : "";
    if (!strcmp(s, "pair")) pair(c, now);
    else if (!strcmp(s, "resume")) resume(c, cJSON_IsString(ltk) ? ltk->valuestring : NULL);
    else if (!strcmp(s, "num_ok") && c->numcmp_until) {
        c->phone_ok = cJSON_IsTrue(cJSON_GetObjectItem(o, "ok"));
        if (c->phone_ok) both_ok(c); else pair_fail(c, "USER_NO", 0x40C);
    }
    cJSON_Delete(o);
}

/* ==================== 连上、断开 ==================== */

static void say_conn(const conn_t *c)
{
    const uint8_t i = (uint8_t)idx(c);
    SAY(PN_RL_E_CONN, (pn_rl_conn_t){ i, 0, 23, 24 });              /* 23 是刚连上的 MTU，跟着就报谈好的 */
    SAY(PN_RL_E_MTU, (pn_rl_mtu_t){ i, c->mtu });
    if (c->enc) SAY(PN_RL_E_ENC, (pn_rl_enc_t){ .conn = i, .ok = 1, .authenticated = 1, .bonded = 1, .key_size = 16 });
    for (size_t k = 0; k < sizeof OUT_CH; k++) if (c->subs & (1u << k)) SAY(PN_RL_E_SUB, (pn_rl_sub_t){ i, OUT_CH[k], 1 });
}

static void hook(conn_t *c, int fd, int64_t now)
{
    int one = 1;
    memset(c, 0, sizeof *c);
    c->fd = fd; c->since = now; c->mtu = (uint16_t)s_mtu; c->bond = -1; c->in.buf = c->inbuf;
    fcntl(fd, F_SETFL, O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
}

static void clear_tx(conn_t *c)
{
    drop(&c->q[0]); drop(&c->q[1]); drop(&c->late);
    if (s_air.f && s_air.c == c) { free(s_air.f); s_air.f = NULL; }
    c->queued = 0;
}

static void gone(conn_t *c, uint8_t reason)
{
    const uint8_t i = (uint8_t)idx(c);
    if (reason == GONE_TIMEOUT) {                                   /* 信号没了：路上的也到不了 */
        const struct linger l = { 1, 0 };
        setsockopt(c->fd, SOL_SOCKET, SO_LINGER, &l, sizeof l);
    }
    close(c->fd);
    c->fd = -1; c->enc = false;
    clear_tx(c);
    free(c->out);
    c->out = NULL; c->out_n = c->out_cap = 0;
    if (s_win.conn == i) s_win.until = 0;                           /* 只给它开的窗口跟着作废 */
    SAY(PN_RL_E_DISC, (pn_rl_disc_t){ i, reason });
    sim_log(PN_LOG_I, "c6", "手机 %u 断开，原因 0x%02x", i, reason);
    ancs_settle();
    sim_touch();
}

static void all_gone(uint8_t reason) { for (int i = 0; i < CONNS; i++) if (s_conn[i].fd >= 0) gone(&s_conn[i], reason); }

/* 现在来一台手机会怎样：1 接 0 先让它等着 −1 连不上 */
static int door(int64_t now)
{
    if (s_dead || sim_fault(SIM_P_BLE) == SIM_F_DEAD || now < s_refuse_until) return -1;
    if (s_boot_at || !s_hello) return 0;                            /* P4 在重启，一会儿就好 */
    if (s_conn[0].fd >= 0 && s_conn[1].fd >= 0) return -1;          /* 两条都占着时不广播 */
    if (no_bind()) return 1;
    return !s_adv.set ? 0 : s_adv.mode == PN_RL_ADV_OFF ? -1 : 1;
}

static void come(int64_t now)
{
    int fd = accept(s_listen, NULL, NULL);
    if (fd < 0) return;
    if (door(now) < 1) { close(fd); return; }
    conn_t *c = s_conn[0].fd < 0 ? &s_conn[0] : &s_conn[1];
    hook(c, fd, now);
    say_conn(c);
    subscribe(c, PN_CH_BIND_EVT);
    if (s_adv.mode == PN_RL_ADV_FAST) { s_adv.mode = PN_RL_ADV_SLOW; s_adv.until = 0; }
    sim_log(PN_LOG_I, "c6", "手机 %d 连上", idx(c));
    sim_touch();
}

/* ==================== 空口 ==================== */

static int64_t cost_us(size_t n)
{
    const sim_fmode_t m = sim_fault(SIM_P_BLE);
    int k = m == SIM_F_WEAK ? (s_kbps + 5) / 6 : s_kbps;
    int again = m == SIM_F_NOISY && !arc4random_uniform(3) ? 4 : 1; /* 有干扰：三帧里有一帧要重发几次，忽快忽慢，但不丢 */
    return (int64_t)(n + 3) * 1000000 * again / (k * 1024);
}
static int lag(void) { return s_lag_ms + (sim_fault(SIM_P_BLE) == SIM_F_SLOW ? sim_fault_ms(SIM_P_BLE) : 0); }
static int64_t busy_from(int64_t last_us, int64_t now_us) { return last_us > now_us ? last_us : last_us > now_us - BURST_US ? last_us : now_us; }

static void on_frame(void *u, uint8_t chan, const uint8_t *d, size_t n)
{
    conn_t *c = u;
    int64_t now = sim_now();
    if (c->closing) return;
    if (chan == PN_CH_LINK) { link_ctl(c, d, n, now); return; }
    if (!n && (chan == PN_CH_DEV_INFO || chan == PN_CH_BIND_STATE)) {                   /* 读 */
        const int k = chan == PN_CH_BIND_STATE;
        const text_t *t = c->own[k].n ? &c->own[k] : &s_any[k];
        static const char WAIT[] = "{\"v\":1,\"st\":\"wait\"}";
        if (k && !c->enc) return;
        phone(c, chan, t->n ? t->d : (const uint8_t *)WAIT, t->n ? t->n : sizeof WAIT - 1);
        return;
    }
    if (!n || (chan != PN_CH_SIGNED_CMD && chan != PN_CH_BIND_REQ && chan != PN_CH_CTL_RX && chan != PN_CH_BULK_RX)) {
        sim_log(PN_LOG_W, "c6", "手机往通道 %02x 写了 %zu 字节，蓝牙上写不了，丢掉", chan, n);
        return;
    }
    if (chan != PN_CH_SIGNED_CMD && !c->enc) return;                /* docs/02 §9：没加密之前丢掉 */
    if (n > c->mtu - 3u) {
        sim_log(PN_LOG_W, "c6", "手机一次写了 %zu 字节，MTU 只有 %u，丢掉", n, c->mtu);
        return;
    }
    const pn_rl_data_t h = { (uint8_t)idx(c), chan };
    s_rx_frames++;
    tell_late(lag(), PN_RL_E_RX, 0, &h, sizeof h, d, n);
}

static void listen_phone(conn_t *c, int64_t now)
{
    uint8_t b[512];                                                 /* 一次少读点，速度才匀 */
    ssize_t k = recv(c->fd, b, sizeof b, 0);
    if (k < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (k <= 0) { c->lost = true; return; }
    s_rx_free_us = busy_from(s_rx_free_us, now * 1000) + cost_us((size_t)k);
    if (pn_tcp_feed(&c->in, b, (size_t)k, on_frame, c)) { sim_log(PN_LOG_W, "c6", "手机 %d 发来的外层不对，断开", idx(c)); c->lost = true; }
}

static bool may_notify(const conn_t *c, const frame_t *f)
{
    int b = sub_bit(f->chan);
    return (c->subs & (1u << b)) && f->n + 3u <= c->mtu && (b == 0 || c->enc);
}

static conn_t *pick(int *cls)                                       /* 控制消息先走，两条连接轮着来 */
{
    for (*cls = 0; *cls < 2; ++*cls) for (int k = 0; k < CONNS; k++) {
        conn_t *c = &s_conn[(s_air.turn + k) % CONNS];
        if (c->fd >= 0 && !c->out_n && c->q[*cls].head) return c;
    }
    return NULL;
}

static void air(int64_t now)
{
    uint16_t sent[CONNS] = { 0 }, lost[CONNS] = { 0 };
    int64_t us = now * 1000;
    for (;;) {
        if (s_air.f) {
            if (s_air.done_us > us) break;
            conn_t *c = s_air.c;
            frame_t *f = s_air.f;
            s_air.f = NULL;
            sent[idx(c)]++;
            c->queued--;
            s_tx_frames++;
            if (lag() || c->late.head) { f->at = now + lag(); if (c->late.tail && c->late.tail->at > f->at) f->at = c->late.tail->at; put(&c->late, f); }
            else { phone(c, f->chan, f->d, f->n); free(f); }
        }
        int cls;
        conn_t *c = pick(&cls);
        if (!c) break;
        frame_t *f = take(&c->q[cls]);
        if (!may_notify(c, f)) { sent[idx(c)]++; lost[idx(c)]++; c->queued--; s_tx_dropped++; free(f); continue; }
        s_air.f = f; s_air.c = c; s_air.turn = idx(c) + 1;
        s_air.done_us = busy_from(s_air.done_us, us) + cost_us(f->n);
    }
    for (uint8_t i = 0; i < CONNS; i++) {
        if (sent[i]) SAY(PN_RL_E_CREDIT, (pn_rl_credit_t){ i, sent[i], lost[i] });
        conn_t *c = &s_conn[i];
        while (c->fd >= 0 && c->late.head && c->late.head->at <= now) { frame_t *f = take(&c->late); phone(c, f->chan, f->d, f->n); free(f); }
    }
}

/* ==================== P4 说的 ==================== */

static void hello(uint16_t re, int64_t now)
{
    up_t *old = s_up;
    s_up = NULL; s_up_end = &s_up; s_up_n = 0; s_up_at = 0;
    s_any[0].n = s_any[1].n = 0;
    for (int i = 0; i < CONNS; i++) {
        conn_t *c = &s_conn[i];
        if (c->fd < 0) continue;
        clear_tx(c);
        c->own[0].n = c->own[1].n = 0;
        if (c->numcmp_until) { c->numcmp_until = 0; phone_lc(c, "{\"lc\":\"enc\",\"ok\":false,\"why\":\"USER_NO\"}"); }  /* 屏上的六位数没了，没人能点头 */
    }
    pn_rl_boot_t b = {
        .proto = PN_RL_VER, .reset_reason = 1, .rtc_xtal32k = sim_fault(SIM_P_C6) != SIM_F_WEAK, .time_valid = s_clk_ok, .epoch_ms = s_clk_ok ? epoch(now) : 0,
        .up_ms = (uint32_t)now, .credits = SLOTS, .bonds = (uint8_t)bonds(),
    };
    memcpy(b.addr, s_addr, 6);
    sim_ota_version(2, b.fw);
    tell(PN_RL_E_BOOT, re, &b, sizeof b, NULL, 0);
    for (int i = 0; i < CONNS; i++) if (s_conn[i].fd >= 0) say_conn(&s_conn[i]);
    SAY(PN_RL_E_ANCS_STATE, (uint8_t){ s_ancs.st });
    while (old) {                                                   /* 积压的放在后面；状态类的刚重报过，不要了 */
        up_t *u = old;
        old = u->next;
        u->next = NULL;
        bool keep = u->type == PN_RL_E_RX || u->type == PN_RL_E_NFC_FD || u->type == PN_RL_E_ALARM || u->type == PN_RL_E_ANCS_NOTIF || u->type == PN_RL_E_REJECT;
        if (keep) { u->at = now; *s_up_end = u; s_up_end = &u->next; s_up_n++; } else free(u);
    }
    s_hello = true;
}

static void bond_clear(uint8_t keep)
{
    int k = keep < CONNS ? s_peer[keep] : -1;
    if (keep != PN_RL_CONN_ANY && (k < 0 || !s_bond[k].used)) { sim_log(PN_LOG_E, "c6", "不知道 %u 号连接是谁，配对表没动", keep); return; }
    for (int i = 0; i < BONDS; i++) {
        if (i == k || !s_bond[i].used) continue;
        memset(&s_bond[i], 0, sizeof s_bond[i]);
        for (int c = 0; c < CONNS; c++) if (s_conn[c].fd >= 0 && s_conn[c].enc && s_conn[c].bond == i) gone(&s_conn[c], GONE_CLIP);
    }
    save();
}

static void diag(const pn_rl_diag_req_t *q, const uint8_t *d, size_t n, uint16_t re)
{
    uint8_t echo[PN_RL_MAX];
    pn_rl_diag_rsp_t r = { .what = q->what, .ok = 1 };
    size_t back = 0;
    switch (q->what) {
    case PN_RL_DIAG_ECHO:
        r.val = (int32_t)n;
        memcpy(echo, d, back = n);
        if (n && sim_fault(SIM_P_C6) == SIM_F_NOISY) echo[n / 2] ^= 0x10;
        break;
    case PN_RL_DIAG_WAKE_PIN: r.val = q->arg != 0; break;
    case PN_RL_DIAG_NFC_FD: r.val = !s_nfc; break;                  /* 这根线低电平有效 */
    case PN_RL_DIAG_BOOT_PIN: r.val = 1; break;
    case PN_RL_DIAG_RTC32K: r.val = sim_fault(SIM_P_C6) == SIM_F_WEAK ? 3192000 : 3276832; break;       /* 单位 0.01 Hz；差 10 ppm */
    case PN_RL_DIAG_TEMP: r.val = (sim_sys_batt_get().temp_c + 11) * 10; break;
    case PN_RL_DIAG_BLE_SCAN: {
        sim_fmode_t m = sim_fault(SIM_P_BLE);
        r.val = m == SIM_F_DEAD ? 0 : m == SIM_F_WEAK ? 1 : 9;
        r.val2 = m == SIM_F_DEAD ? -127 : m == SIM_F_WEAK ? -93 : -52;
        break;
    }
    default: r.ok = 0; break;
    }
    tell(PN_RL_E_DIAG, re, &r, sizeof r, echo, back);
}

static void on_p4(const uint8_t *msg, size_t n, int64_t now)
{
    pn_rl_hdr_t h;
    const uint8_t *b;
    if (!pn_rl_parse(msg, n, &h, &b)) { sim_bad("P4 发给 C6 的消息不合格式，类型 %02x", n > 1 ? msg[1] : 0); return; }
    if (h.type != PN_RL_C_HELLO && !s_hello) return;
    switch (h.type) {
    case PN_RL_C_HELLO: hello(h.seq, now); break;
    case PN_RL_C_TX: {
        conn_t *c = live(b[0]);
        size_t k = h.len - sizeof(pn_rl_data_t);
        if (!c) break;                                              /* 已经断了。P4 收到断开会自己清账 */
        if (sub_bit(b[1]) < 0 || c->queued >= SLOTS) { sim_bad("P4 发错了：通道 %02x，占着 %d 格", b[1], c->queued); SAY(PN_RL_E_CREDIT, (pn_rl_credit_t){ b[0], 1, 1 }); break; }
        frame_t *f = malloc(sizeof *f + k);
        *f = (frame_t){ .chan = b[1], .n = (uint16_t)k };
        memcpy(f->d, b + sizeof(pn_rl_data_t), k);
        put(&c->q[b[1] == PN_CH_BULK_TX], f);
        c->queued++;
        break;
    }
    case PN_RL_C_CACHE: {
        conn_t *c = live(b[0]);
        size_t k = h.len - sizeof(pn_rl_data_t);
        if ((!c && b[0] != PN_RL_CONN_ANY) || k > VALUE_MAX || (b[1] != PN_CH_DEV_INFO && b[1] != PN_CH_BIND_STATE)) break;
        text_t *t = &(c ? c->own : s_any)[b[1] == PN_CH_BIND_STATE];
        memcpy(t->d, b + sizeof(pn_rl_data_t), t->n = (uint16_t)k);
        break;
    }
    case PN_RL_C_ADV: {
        pn_rl_adv_t a;
        memcpy(&a, b, sizeof a);
        s_told = true;
        s_adv.set = true; s_adv.mode = a.mode; s_adv.flags = a.flags;
        memcpy(s_adv.tail, a.tail, 2);
        snprintf(s_adv.name, sizeof s_adv.name, "%.*s", (int)sizeof a.name, a.name);
        s_adv.until = a.mode == PN_RL_ADV_FAST ? now + FAST_MS : a.mode == PN_RL_ADV_PAIR && a.seconds ? now + a.seconds * 1000 : 0;
        break;
    }
    case PN_RL_C_PAIR_WINDOW: {
        pn_rl_pair_window_t w;
        memcpy(&w, b, sizeof w);
        s_told = true;
        for (int i = 0; i < CONNS; i++) if (win_open(now) && win_for(&s_conn[i])) s_conn[i].since = now;   /* 原来被放行的从现在起重新数 10 秒 */
        s_win.conn = w.conn;
        s_win.until = !w.on ? 0 : w.seconds ? now + w.seconds * 1000 : INT64_MAX;
        break;
    }
    case PN_RL_C_NUMCMP: {
        conn_t *c = live(b[0]);
        if (!c || !c->numcmp_until) break;
        c->clip_ok = b[1];
        if (b[1]) both_ok(c); else pair_fail(c, "USER_NO", 0x40C);
        break;
    }
    case PN_RL_C_DISCONNECT: if (live(b[0])) hang_up(live(b[0]), now); break;
    case PN_RL_C_BOND_CLEAR: bond_clear(b[0]); break;
    case PN_RL_C_ADDR_ROTATE: new_addr(); save(); break;
    case PN_RL_C_CONN_PROFILE: if (live(b[0])) live(b[0])->profile = b[1]; break;
    case PN_RL_C_TIME_SET: {
        pn_rl_time_t t;
        memcpy(&t, b, sizeof t);
        s_clk_ok = t.valid && t.epoch_ms >= PN_EPOCH_MIN * 1000;
        s_clk_off = s_clk_ok ? t.epoch_ms - now : 0;
        s_clk_src = t.src;
        break;
    }
    case PN_RL_C_TIME_GET: {
        const pn_rl_time_t t = { s_clk_ok ? epoch(now) : 0, s_clk_ok, s_clk_src };
        tell(PN_RL_E_TIME, h.seq, &t, sizeof t, NULL, 0);
        break;
    }
    case PN_RL_C_ALARM_SET: {
        pn_rl_alarm_t a;
        memcpy(&a, b, sizeof a);
        if (a.id < PN_ARRAY_LEN(s_alarm)) s_alarm[a.id] = a.at_ms;
        break;
    }
    case PN_RL_C_ANCS_ENABLE: s_ancs.want = b[0]; ancs_settle(); break;
    case PN_RL_C_ANCS_GET: { pn_rl_ancs_get_t g; memcpy(&g, b, sizeof g); ancs_get(&g, h.seq, now); break; }
    case PN_RL_C_ANCS_ACT: { pn_rl_ancs_act_t a; memcpy(&a, b, sizeof a); ancs_act(&a, h.seq, now); break; }
    case PN_RL_C_BATT: s_batt = b[0]; break;
    case PN_RL_C_STATS_GET: {
        const pn_rl_stats_t t = { .free_heap = 182000, .min_heap = 151000, .rx_frames = s_rx_frames, .tx_frames = s_tx_frames, .tx_dropped = s_tx_dropped,
            .temp_c = (int8_t)(sim_sys_batt_get().temp_c + 11), .rssi = sim_fault(SIM_P_BLE) == SIM_F_WEAK ? -91 : -54 };
        tell(PN_RL_E_STATS, h.seq, &t, sizeof t, NULL, 0);
        break;
    }
    case PN_RL_C_DIAG: { pn_rl_diag_req_t q; memcpy(&q, b, sizeof q); diag(&q, b + sizeof q, h.len - sizeof q, h.seq); break; }
    default: sim_log(PN_LOG_W, "c6", "没做这一种：%s", pn_rl_name(h.type)); break;
    }
    sim_touch();
}

int sim_c6_rx(const uint8_t *msg, size_t n)
{
    in_t *m = malloc(sizeof *m + n);
    m->next = NULL; m->n = n;
    memcpy(m->d, msg, n);
    pthread_mutex_lock(&s_in_mu);
    bool ok = s_in_n < IN_MAX;
    if (ok) { *s_in_end = m; s_in_end = &m->next; s_in_n++; }
    pthread_mutex_unlock(&s_in_mu);
    if (!ok) { free(m); return PN_E_AGAIN; }
    sim_loop_kick(&s_loop);
    return PN_OK;
}

/* ==================== 到点的事 ==================== */

static void die(bool dead, int64_t now)                             /* 死掉，或者复位一下再起来 */
{
    all_gone(GONE_TIMEOUT);
    drop_up();
    s_hello = false; s_seq = 0; s_up_at = 0;
    memset(&s_adv, 0, sizeof s_adv);
    memset(s_alarm, 0, sizeof s_alarm);
    s_win.until = 0; s_rejects = 0;
    s_clk_ok = false; s_clk_off = 0; s_clk_src = 0;
    s_ancs.want = false; s_ancs.st = PN_RL_ANCS_NONE;
    s_dead = dead;
    s_boot_at = dead ? 0 : now + BOOT_MS;
}

static int64_t stranger_at(const conn_t *c)                         /* 最晚什么时候该请走；0 = 不管 */
{
    if (c->enc || c->closing || no_bind()) return 0;
    int64_t from = win_for(c) && s_win.until > c->since ? s_win.until : c->since;
    return from == INT64_MAX ? 0 : from + STRANGER_MS;
}

static int64_t duties(int64_t now)
{
    int64_t next = INT64_MAX;
    bool c6_dead = sim_fault(SIM_P_C6) == SIM_F_DEAD, ble_dead = sim_fault(SIM_P_BLE) == SIM_F_DEAD;
    if (c6_dead != s_dead) { sim_log(PN_LOG_W, "c6", c6_dead ? "C6 死了" : "C6 活过来了"); die(c6_dead, now); }
    if (s_boot_at && now >= s_boot_at) {
        s_boot_at = 0;
        pn_rl_boot_t b = { .proto = PN_RL_VER, .reset_reason = 1, .rtc_xtal32k = 1, .credits = SLOTS, .bonds = (uint8_t)bonds() };
        memcpy(b.addr, s_addr, 6);
        sim_ota_version(2, b.fw);
        SAY(PN_RL_E_BOOT, b);
    }
    sooner(&next, s_boot_at);
    if (no_bind() && !s_win.until) { s_win.until = INT64_MAX; s_win.conn = PN_RL_CONN_ANY; }
    if (ble_dead) all_gone(GONE_TIMEOUT);

    if (sim_fault(SIM_P_C6) != SIM_F_FLAKY) s_reset_at = 0;
    else if (!s_reset_at) s_reset_at = now + FLAKY_MS;
    else if (now >= s_reset_at) { sim_log(PN_LOG_W, "c6", "C6 自己重启了"); die(false, now); s_reset_at = now + FLAKY_MS; }
    sooner(&next, s_reset_at);

    if (sim_fault(SIM_P_BLE) != SIM_F_FLAKY) s_flaky_at = 0;
    else if (!s_flaky_at) s_flaky_at = now + FLAKY_MS;
    else if (now >= s_flaky_at) { all_gone(GONE_TIMEOUT); s_flaky_at = now + FLAKY_MS; }
    sooner(&next, s_flaky_at);

    if (s_adv.until && now >= s_adv.until) { s_adv.until = 0; s_adv.mode = s_adv.mode == PN_RL_ADV_FAST ? PN_RL_ADV_SLOW : PN_RL_ADV_OFF; sim_touch(); }
    sooner(&next, s_adv.until);

    for (uint8_t i = 0; i < PN_ARRAY_LEN(s_alarm); i++) {
        if (!s_alarm[i] || !s_clk_ok) continue;
        if (epoch(now) >= s_alarm[i]) { s_alarm[i] = 0; SAY(PN_RL_E_ALARM, i); } else sooner(&next, s_alarm[i] - s_clk_off);
    }
    for (int i = 0; i < CONNS; i++) {
        conn_t *c = &s_conn[i];
        if (c->fd >= 0 && c->lost) gone(c, GONE_PHONE);
        if (c->fd >= 0 && c->closing && (now >= c->close_at || (!c->queued && !c->late.head && !c->out_n))) gone(c, GONE_CLIP);
        if (c->fd < 0) continue;
        if (c->numcmp_until && now >= c->numcmp_until) pair_fail(c, "PAIR_TIMEOUT", 13);
        if (stranger_at(c) && now >= stranger_at(c)) { refused(now); hang_up(c, now); sooner(&next, now + 1); }
        sooner(&next, c->numcmp_until);
        sooner(&next, stranger_at(c));
        if (c->closing) sooner(&next, c->close_at);
        if (c->late.head) sooner(&next, c->late.head->at);
    }
    return next;
}

static void *run(void *arg)
{
    (void)arg;
    while (!atomic_load(&s_stop)) {
        struct pollfd p[1 + CONNS];
        pthread_mutex_lock(&s_in_mu);
        in_t *in = s_in;
        s_in = NULL; s_in_end = &s_in; s_in_n = 0;
        pthread_mutex_unlock(&s_in_mu);

        pthread_mutex_lock(&s_mu);
        int64_t now = sim_now();
        while (in) { in_t *m = in; in = m->next; if (!s_dead && !s_boot_at) on_p4(m->d, m->n, now); free(m); }
        duties(now);
        air(now);
        int64_t next = duties(now);                                 /* 发完了才轮到断开，所以再看一遍 */
        flush_up(now);
        if (s_air.f) sooner(&next, (s_air.done_us + 999) / 1000);
        sooner(&next, s_retry_at);
        if (s_up && s_up->at > now) sooner(&next, s_up->at);
        bool ears = s_hello && s_up_n < UP_HOLD;
        int64_t rx_at = (s_rx_free_us + 999) / 1000;
        if (ears && rx_at > now) { sooner(&next, rx_at); ears = false; }
        for (int i = 0; i < CONNS; i++) {
            conn_t *c = &s_conn[i];
            p[i + 1] = (struct pollfd){ .fd = c->fd, .events = (short)((ears ? POLLIN : 0) | (c->out_n ? POLLOUT : 0)) };
            if (!p[i + 1].events) p[i + 1].fd = -1;
        }
        p[0] = (struct pollfd){ .fd = door(now) ? s_listen : -1, .events = POLLIN };
        pthread_mutex_unlock(&s_mu);

        sim_loop_wait(&s_loop, p, 1 + CONNS, next);

        pthread_mutex_lock(&s_mu);
        now = sim_now();
        for (int i = 0; i < CONNS; i++) {
            conn_t *c = &s_conn[i];
            if (c->fd < 0 || c->fd != p[i + 1].fd) continue;
            if (p[i + 1].revents & POLLOUT) push_out(c);
            if (p[i + 1].revents & (POLLIN | POLLHUP | POLLERR)) listen_phone(c, now);
        }
        if (p[0].revents) come(now);
        pthread_mutex_unlock(&s_mu);
    }
    return NULL;
}

/* ==================== 控制接口 ==================== */

static double num(const cJSON *j, const char *k, double def) { const cJSON *v = cJSON_GetObjectItem(j, k); return cJSON_IsNumber(v) ? v->valuedouble : def; }

const char *sim_c6_link(const cJSON *j)
{
    const cJSON *act = cJSON_GetObjectItem(j, "act");
    const char *a = cJSON_IsString(act) ? act->valuestring : "", *e = NULL;
    int64_t ms = (int64_t)num(j, "ms", 0), kbps = (int64_t)num(j, "kbps", KBPS_DEF), mtu = (int64_t)num(j, "mtu", s_mtu);
    pthread_mutex_lock(&s_mu);
    int64_t now = sim_now(), end = ms > 0 ? now + ms : INT64_MAX;
    if (!strcmp(a, "drop")) { all_gone(GONE_TIMEOUT); if (ms > 0) s_refuse_until = end; }
    else if (!strcmp(a, "refuse")) s_refuse_until = end;
    else if (!strcmp(a, "allow")) s_refuse_until = 0;
    else if (!strcmp(a, "slow")) {
        if (kbps < 1 || kbps > 100000 || ms < 0 || mtu < 23 || mtu > 517) e = "kbps 是 1–100000，ms 不小于 0，mtu 是 23–517";
        else { s_kbps = (int)kbps; s_lag_ms = (int)ms; s_mtu = (int)mtu; }
    } else e = "act 只能是 drop refuse allow slow";
    pthread_mutex_unlock(&s_mu);
    sim_loop_kick(&s_loop);
    sim_touch();
    return e;
}

const char *sim_c6_ancs(const cJSON *j, cJSON *out)
{
    static const char *const EV[] = { "added", "modified", "removed" };
    static const char *const CAT[] = { "other", "incoming_call", "missed_call", "voicemail", "social", "schedule", "email", "news", "health", "business", "location", "entertainment", "active_call" };
    static const char *const FLAG[] = { "silent", "important", "old", "positive", "negative" };
    const cJSON *allow = cJSON_GetObjectItem(j, "allow"), *f = cJSON_GetObjectItem(j, "flags"), *x;
    const char *ev = cJSON_GetStringValue(cJSON_GetObjectItem(j, "event")), *cat = cJSON_GetStringValue(cJSON_GetObjectItem(j, "category"));
    const char *title = cJSON_GetStringValue(cJSON_GetObjectItem(j, "title")), *msg = cJSON_GetStringValue(cJSON_GetObjectItem(j, "message")), *app = cJSON_GetStringValue(cJSON_GetObjectItem(j, "app"));
    const char *e = NULL;
    uint32_t uid = (uint32_t)num(j, "uid", 0);
    unsigned k = 0, c = 0, flags = 0;
    if (cJSON_IsBool(allow) && !ev) {                               /* 手机上「共享系统通知」那个开关 */
        pthread_mutex_lock(&s_mu);
        s_ancs.deny = cJSON_IsFalse(allow);
        ancs_settle();
        pthread_mutex_unlock(&s_mu);
        sim_loop_kick(&s_loop);
        cJSON_AddBoolToObject(out, "ok", true);
        return NULL;
    }
    while (k < PN_ARRAY_LEN(EV) && (!ev || strcmp(ev, EV[k]))) k++;
    if (k == PN_ARRAY_LEN(EV)) return "event 只能是 added modified removed，或者给 allow";
    while (cat && c < PN_ARRAY_LEN(CAT) && strcmp(cat, CAT[c])) c++;
    if (c == PN_ARRAY_LEN(CAT)) return "没有这个 category，能填的见 docs/09";
    cJSON_ArrayForEach(x, f) {
        unsigned b = 0;
        while (b < PN_ARRAY_LEN(FLAG) && (!cJSON_IsString(x) || strcmp(x->valuestring, FLAG[b]))) b++;
        if (b == PN_ARRAY_LEN(FLAG)) return "flags 里只能有 silent important old positive negative";
        flags |= 1u << b;
    }
    if (!f && c == 1) flags = 8 | 16;                               /* 来电：能接能拒 */

    pthread_mutex_lock(&s_mu);
    notif_t *n = find_notif(uid);
    bool seen = s_ancs.st == PN_RL_ANCS_READY;
    if (k && !n) e = "没有这个 uid 的通知";
    else if (!k && n) e = "这个 uid 已经有了";
    else if (!k) {
        for (int i = 0; i < NOTIFS && !n; i++) if (!s_ancs.n[i].uid) n = &s_ancs.n[i];
        if (!n) e = "通知太多了（最多 32 条），先移除几条";
        else {
            *n = (notif_t){ .uid = uid ? uid : s_ancs.uid + 1, .cat = (uint8_t)c, .flags = (uint8_t)flags };
            if (n->uid > s_ancs.uid) s_ancs.uid = n->uid;
            snprintf(n->app, sizeof n->app, "%s", app ? app : c <= 3 && c ? "com.apple.mobilephone" : "com.apple.MobileSMS");
        }
    }
    if (!e) {
        if (title) snprintf(n->title, sizeof n->title, "%s", title);
        if (msg) snprintf(n->msg, sizeof n->msg, "%s", msg);
        if (k == 1 && f) n->flags = (uint8_t)flags;
        if (seen) say_notif(n, (uint8_t)k, 0);
        cJSON_AddBoolToObject(out, "ok", true);
        cJSON_AddNumberToObject(out, "uid", n->uid);
        cJSON_AddBoolToObject(out, "seen", seen);                   /* 假 = 背夹现在收不到通知，等它订上了会补 */
        if (k == 2) n->uid = 0;
    }
    pthread_mutex_unlock(&s_mu);
    sim_loop_kick(&s_loop);
    return e;
}

void sim_c6_nfc(bool near_)
{
    pthread_mutex_lock(&s_mu);
    s_nfc = near_;
    SAY(PN_RL_E_NFC_FD, (uint8_t){ near_ });
    pthread_mutex_unlock(&s_mu);
    sim_loop_kick(&s_loop);
}

void sim_c6_kick(void) { sim_loop_kick(&s_loop); }

void sim_c6_reset(void)
{
    pthread_mutex_lock(&s_mu);
    if (!s_dead) die(false, sim_now());
    pthread_mutex_unlock(&s_mu);
    sim_loop_kick(&s_loop);
}

void sim_c6_clock_set(int64_t ms)
{
    pthread_mutex_lock(&s_mu);
    s_clk_ok = ms != 0;
    s_clk_off = ms ? ms - sim_now() : 0;
    pthread_mutex_unlock(&s_mu);
    sim_loop_kick(&s_loop);
}

void sim_c6_state(cJSON *sim)
{
    static const char *const ADV[] = { "off", "pair", "fast", "slow" }, *const ST[] = { "none", "found", "ready", "denied", "lost" }, *const PROF[] = { "idle", "normal", "bulk" };
    char h[16];
    pthread_mutex_lock(&s_mu);
    int64_t now = sim_now();
    cJSON *a = cJSON_AddArrayToObject(sim, "conns");
    for (int i = 0; i < CONNS; i++) {
        const conn_t *c = &s_conn[i];
        if (c->fd < 0) continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "conn", i);
        cJSON_AddNumberToObject(o, "mtu", c->mtu);
        cJSON_AddBoolToObject(o, "enc", c->enc);
        cJSON_AddBoolToObject(o, "pairing", c->numcmp_until != 0);
        cJSON_AddStringToObject(o, "profile", PROF[c->profile % 3]);
        cJSON_AddNumberToObject(o, "queued", c->queued);
        cJSON *s = cJSON_AddArrayToObject(o, "subs");
        for (size_t k = 0; k < sizeof OUT_CH; k++) if (c->subs & (1u << k)) cJSON_AddItemToArray(s, cJSON_CreateNumber(OUT_CH[k]));
        cJSON_AddItemToArray(a, o);
    }
    cJSON_AddNumberToObject(sim, "bonds", bonds());
    cJSON *o = cJSON_AddObjectToObject(sim, "ble");
    cJSON_AddStringToObject(o, "adv", no_bind() ? "stub" : ADV[s_adv.mode % 4]);
    cJSON_AddStringToObject(o, "name", s_adv.name);
    cJSON_AddNumberToObject(o, "flags", s_adv.flags);
    pn_hex(h, s_adv.tail, 2);
    cJSON_AddStringToObject(o, "tail", h);
    pn_hex(h, s_addr, 6);
    cJSON_AddStringToObject(o, "addr", h);
    cJSON_AddBoolToObject(o, "window", win_open(now));
    cJSON_AddNumberToObject(o, "rejects", s_rejects);
    cJSON_AddBoolToObject(o, "refuse", now < s_refuse_until);
    cJSON_AddNumberToObject(o, "kbps", s_kbps);
    cJSON_AddNumberToObject(o, "lag_ms", s_lag_ms);
    cJSON_AddNumberToObject(o, "mtu", s_mtu);
    cJSON_AddNumberToObject(o, "rx_frames", s_rx_frames);
    cJSON_AddNumberToObject(o, "tx_frames", s_tx_frames);
    cJSON_AddNumberToObject(o, "tx_dropped", s_tx_dropped);
    cJSON_AddNumberToObject(o, "batt", s_batt);
    o = cJSON_AddObjectToObject(sim, "c6");
    cJSON_AddBoolToObject(o, "alive", !s_dead && !s_boot_at);
    cJSON_AddBoolToObject(o, "talking", s_hello);
    cJSON_AddBoolToObject(o, "clock_ok", s_clk_ok);
    cJSON_AddNumberToObject(o, "epoch_ms", (double)(s_clk_ok ? epoch(now) : 0));
    cJSON *al = cJSON_AddArrayToObject(o, "alarms");
    for (size_t i = 0; i < PN_ARRAY_LEN(s_alarm); i++) cJSON_AddItemToArray(al, cJSON_CreateNumber((double)s_alarm[i]));
    o = cJSON_AddObjectToObject(sim, "ancs");
    cJSON_AddStringToObject(o, "st", ST[s_ancs.st % 5]);
    cJSON *l = cJSON_AddArrayToObject(o, "uids");
    for (int i = 0; i < NOTIFS; i++) if (s_ancs.n[i].uid) cJSON_AddItemToArray(l, cJSON_CreateNumber(s_ancs.n[i].uid));
    l = cJSON_AddArrayToObject(o, "acts");                          /* 背夹替人按了哪些「接听 / 拒绝」 */
    for (uint32_t i = s_ancs.act_n > 20 ? s_ancs.act_n - 20 : 0; i < s_ancs.act_n; i++) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddNumberToObject(e, "uid", s_ancs.act[i % 20].uid);
        cJSON_AddBoolToObject(e, "positive", s_ancs.act[i % 20].pos);
        cJSON_AddNumberToObject(e, "t", (double)s_ancs.act[i % 20].t);
        cJSON_AddItemToArray(l, e);
    }
    pthread_mutex_unlock(&s_mu);
}

/* ==================== 起停 ==================== */

/* P4 重启时 C6 没断电：连着的手机、钟、广播都还在。没拆完的半帧和没写完的也要带上，不然外层就错位了 */
void sim_c6_save(cJSON *w)
{
    cJSON *o = cJSON_AddObjectToObject(w, "c6"), *a = cJSON_AddArrayToObject(o, "conns");
    int64_t now = sim_now();
    for (int i = 0; i < CONNS; i++) {
        const conn_t *c = &s_conn[i];
        if (c->fd < 0) continue;
        cJSON *e = cJSON_CreateObject();
        cJSON_AddNumberToObject(e, "i", i);
        cJSON_AddNumberToObject(e, "fd", c->fd);
        cJSON_AddNumberToObject(e, "mtu", c->mtu);
        cJSON_AddNumberToObject(e, "subs", c->subs);
        cJSON_AddBoolToObject(e, "enc", c->enc);
        cJSON_AddNumberToObject(e, "bond", c->bond);
        cJSON_AddNumberToObject(e, "ago", (double)(now - c->since));
        size_t n = c->in.w - c->in.r;
        char *h = malloc((n > c->out_n ? n : c->out_n) * 2 + 1);
        pn_hex(h, c->in.buf + c->in.r, n);
        cJSON_AddStringToObject(e, "in", h);
        h[0] = 0;
        if (c->out_n) pn_hex(h, c->out, c->out_n);
        cJSON_AddStringToObject(e, "out", h);
        free(h);
        cJSON_AddItemToArray(a, e);
    }
    cJSON_AddBoolToObject(o, "clk_ok", s_clk_ok);
    cJSON_AddNumberToObject(o, "epoch", (double)epoch(now));
    cJSON_AddNumberToObject(o, "real", (double)sim_real());
    cJSON_AddNumberToObject(o, "adv", s_adv.set ? s_adv.mode : -1);
    cJSON_AddNumberToObject(o, "rejects", s_rejects);
}

/* 空中的快慢跟这台背夹开没开机无关 */
void sim_air_save(cJSON *w)
{
    cJSON *o = cJSON_AddObjectToObject(w, "air");
    cJSON_AddNumberToObject(o, "kbps", s_kbps);
    cJSON_AddNumberToObject(o, "lag", s_lag_ms);
    cJSON_AddNumberToObject(o, "mtu", s_mtu);
}
void sim_air_load(const cJSON *w)
{
    const cJSON *o = cJSON_GetObjectItem(w, "air");
    s_kbps = (int)num(o, "kbps", KBPS_DEF);
    s_lag_ms = (int)num(o, "lag", 0);
    s_mtu = (int)num(o, "mtu", MTU_DEF);
}

void sim_c6_load(const cJSON *w)
{
    const cJSON *o = cJSON_GetObjectItem(w, "c6"), *e;
    int64_t now = sim_now();
    for (int i = 0; i < CONNS; i++) { s_conn[i].fd = -1; s_peer[i] = -1; }
    sim_loop_init(&s_loop, "c6", false);
    load_flash();
    if (!o) { s_clk_ok = g_opt.epoch_ms != 0; s_clk_off = s_clk_ok ? g_opt.epoch_ms - now : 0; return; }
    s_clk_ok = cJSON_IsTrue(cJSON_GetObjectItem(o, "clk_ok"));
    s_clk_off = s_clk_ok ? (int64_t)num(o, "epoch", 0) + sim_real() - (int64_t)num(o, "real", 0) - now : 0;
    s_clk_src = 3;
    int adv = (int)num(o, "adv", -1);
    s_adv.set = adv >= 0;
    s_adv.mode = (uint8_t)(adv > 0 ? adv : 0);
    s_rejects = (uint16_t)num(o, "rejects", 0);
    cJSON_ArrayForEach(e, cJSON_GetObjectItem(o, "conns")) {
        conn_t *c = &s_conn[(int)num(e, "i", 0) % CONNS];
        hook(c, (int)num(e, "fd", -1), now - (int64_t)num(e, "ago", 0));
        c->mtu = (uint16_t)num(e, "mtu", MTU_DEF);
        c->subs = (uint8_t)num(e, "subs", 0);
        c->enc = cJSON_IsTrue(cJSON_GetObjectItem(e, "enc"));
        c->bond = (int)num(e, "bond", -1);
        s_peer[idx(c)] = c->bond;
        const char *in = cJSON_GetStringValue(cJSON_GetObjectItem(e, "in")), *out = cJSON_GetStringValue(cJSON_GetObjectItem(e, "out"));
        if (pn_unhex(c->inbuf, strlen(in) / 2, in)) c->in.w = strlen(in) / 2;
        c->out = malloc((c->out_cap = strlen(out) / 2 + 1));
        if (pn_unhex(c->out, strlen(out) / 2, out)) c->out_n = strlen(out) / 2;
    }
}

void sim_c6_start(int listen_fd)
{
    s_listen = listen_fd;
    fcntl(s_listen, F_SETFL, O_NONBLOCK);
    s_th = sim_thread("c6", run, NULL);
}

void sim_c6_stop(void)
{
    atomic_store(&s_stop, true);
    sim_loop_kick(&s_loop);
    pthread_join(s_th, NULL);
}
