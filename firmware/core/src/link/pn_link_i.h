/*
 * pn_link_i.h —— 线路内部的接口。只给 link/ 和 bind/ 用，别的目录用 pn_internal.h。
 *
 *   平台事件 ─► conn 拆帧、排队、流控 ─┬─ 0x10 ─► rpc ─► 各模块的操作
 *                                      ├─ 0x12 ─► 语音、文件的收方（pn_bulk_on）
 *                                      ├─ 0x02 0x03 ─► bind
 *                                      └─ 0xF0 ─► softpair（TCP、USB 上替 C6 管配对）
 *   局域网的一条记录先过 lan 解密，再回到 conn。放不放行都问 session。
 *
 * bind 不用管是哪种线路：TCP、USB 上的配对也变成 PN_EV_NUMCMP、PN_EV_LINK_ENC、PN_EV_PAIR_END、
 * PN_EV_REJECTED，和 C6 报上来的一样。
 */
#pragma once
#include "../pn_internal.h"
#include "pn_diag_gen.h"

/* ---------- 尺寸 ---------- */
#define PN_FRAME_BLE_MIN  20        /* ATT 默认 MTU 23 减通知头 3。还不知道 MTU 时用它 */
#define PN_FRAME_OUTER    4096      /* TCP、USB 一帧最多这么多（docs/02 §1） */
#define PN_FRAME_LAN      4096      /* 局域网一条记录里的一帧。协议允许到 16 KiB；再大省不了多少头，却要多占缓冲 */
#define PN_VOICE_PKT_MAX  4096      /* 一个 Opus 包最多多少字节，和 pn_protocol 的 FrameParser 一致 */
#define PN_BIND_MSG_MAX   1024      /* 绑定通道上一条命令最长多少：最长的 bind_req 约 650 字节。没加密的陌生人也能写，不许多占内存 */
#define PN_TX_MSGS        48        /* 一条连接上最多排几条控制消息 */
#define PN_TX_BYTES       65536     /* 和一共多少字节。满了：应答丢掉（手机 3 秒后重问，从旧应答里回），推送回 PN_E_AGAIN */

/* ---------- conn：连接 ---------- */
typedef struct {
    bool     up, bonded;
    bool     enc;                   /* 加密了，而且两边比对过数字 */
    uint8_t  line;                  /* pn_line_t */
    uint16_t max;                   /* 一帧最多多少字节，含 8 字节头 */
    uint32_t gen;                   /* 每次连上加一。派出去的活、晚到的应答用它认「还是不是那一次连接」 */
    uint32_t bad;                   /* 这次连接坏了几帧 */
} pn_conn_t;
const pn_conn_t *pn_conn(pn_core_t *c, unsigned i);                           /* 编号越界时给一条「没连着」的，不会是 NULL */
void pn_conn_close(pn_core_t *c, uint8_t conn, const char *why);              /* 马上不再收它的东西；真正断开以后平台报 LINK_DOWN */
void pn_conn_close_all(pn_core_t *c, const char *why);

/* 某个通道上收到一整条控制消息。txt 末尾不保证有 0，返回后失效 */
typedef void (*pn_chan_fn)(pn_core_t *c, void *st, uint8_t conn, const pn_fhdr_t *h, const char *txt, size_t n);
void pn_conn_on(pn_core_t *c, uint8_t chan, pn_chan_fn fn, void *st);         /* 只有 0x02 0x03 0x10 能登记 */

/* 排一条控制消息。sent 可能在这个函数返回之前就叫。err：0 = 最后一片已经交给线路；PN_E_LINK = 没发完就断了 */
typedef void (*pn_sent_fn)(pn_core_t *c, void *arg, int err);
int  pn_conn_send(pn_core_t *c, uint8_t conn, uint8_t chan, uint8_t flags, uint16_t seq, const char *txt, size_t n, pn_sent_fn sent, void *arg);
int  pn_conn_send_raw(pn_core_t *c, uint8_t conn, uint8_t chan, const char *txt);   /* 不带帧头：0xF0 和「读」的回答。必须一帧装得下 */
/* dev_info、bind_state 的读取内容：蓝牙上交给 C6 代答，TCP、USB 上由 conn 自己答。断线就作废，连上后要重新给 */
int  pn_conn_cache(pn_core_t *c, uint8_t conn, uint8_t chan, const char *txt);

void pn_conn_feed(pn_core_t *c, uint8_t conn, uint8_t chan, const uint8_t *d, size_t n);   /* 一帧进来。lan 解密以后从这里进 */
void pn_conn_room(pn_core_t *c);                                              /* 发大数据的路换了或通了：叫语音、文件接着发 */
void pn_conn_voice_new(pn_core_t *c, uint8_t stream);                         /* 手机要用这个流编号放一段新的：以前的序号不算数 */
void pn_conn_lan(pn_core_t *c, bool on);                                      /* lan 叫：对方认出来了 ／ 收摊了 */
void pn_conn_enc(pn_core_t *c, uint8_t conn, bool bonded);                    /* softpair 叫：这条连接算加密了 */

/* 配对。和 C6 的同名命令同义，TCP、USB 由 softpair 照着做 */
void pn_conn_pair_window(pn_core_t *c, bool on, uint8_t conn /* 0xFF 任意 */, uint16_t seconds);
void pn_conn_numcmp(pn_core_t *c, uint8_t conn, bool ok);
void pn_conn_bond_clear(pn_core_t *c, uint8_t keep_conn /* 0xFF 全清 */);
void pn_conn_usb_ok(pn_core_t *c, bool ok);                                   /* 还认不认产线会话：没锁定才认。bind 没说之前不认 */

/* 收到的文字 → JSON。先查 UTF-8 和层数：cJSON 一层一层递归，太深能把 16 KB 的栈吃穿。后面跟着杂字也不收。不合格返回 NULL */
#define PN_JSON_DEPTH 16            /* 协议里最深 6 层 */
cJSON *pn_json_in(const char *txt, size_t n);

/* 小数据排队写：一次只派一件，按先后；线程忙就过会儿再派，不会丢。没写完时占着 pn_settling。
 * buf 抄走，用完抹掉；n = 0 = 删这个键（本来就没有也算成功）。fn 在写完后叫，可为 NULL */
typedef void (*pn_kv_fn)(pn_core_t *c, void *arg, int err);
int  pn_kv_put(pn_core_t *c, const char *key, const void *buf, size_t n, pn_kv_fn fn, void *arg);
struct pn_kvw;
typedef struct { struct pn_kvw *head, *tail; bool busy, held; pn_timer_t t; } pn_kvq_t;   /* 长在 conn 的状态里 */
pn_kvq_t *pn_conn_kvq(pn_core_t *c);

/* ---------- session：会话 ---------- */
int  pn_sess_conn(pn_core_t *c);                                              /* 手机会话在哪条连接上，没有 -1 */
uint8_t pn_sess_platform(pn_core_t *c, uint8_t conn);                         /* 这条连接 hello 时报的平台；没说过 hello 为 OTHER */
/* 这条连接现在能不能做 op。NULL = 放行；否则该回的错误名。op 为负 = 不认识的操作：能说话的才值得告诉它 bad_op */
const char *pn_sess_gate(pn_core_t *c, uint8_t conn, int op, const cJSON *req);
bool pn_sess_bulk_in(pn_core_t *c, uint8_t conn);                             /* 这条连接上的语音、文件收不收 */
int  pn_sess_bulk_out(pn_core_t *c, const uint8_t *frame);                    /* 这一帧大数据走哪条，没有 -1。frame 为 NULL = 平常走哪条 */
/* 这种推送发给谁。to[0] 等确认、会重发；to[1] 是抄送（手机和产线工具同时在时）。返回几个。body 用来看 xfer 编号 */
int  pn_sess_route(pn_core_t *c, const char *type, const cJSON *body, uint8_t to[2]);
void pn_sess_answered(pn_core_t *c, uint8_t conn, pn_op_t op, const cJSON *data);   /* rpc 叫：成功的应答。记下哪个传输是谁要的 */
void pn_sess_void(pn_core_t *c, const char *why);                             /* 绑定换了：现在的会话作废，手机要重新 hello */
void pn_sess_usb(pn_core_t *c, bool on);                                      /* softpair 叫：产线会话开了、关了 */
void pn_sess_gone(pn_core_t *c, uint8_t conn);                                /* conn 叫：断了 */

/* ---------- rpc ---------- */
/* conn、session 叫：断了，或者手机重新开场（App 被系统杀掉又起来，连接还在，消息号却从 1 重新数）。
 * 旧应答、没办完的请求、等确认的推送都不算数了。keep = 这个消息号的应答留着（正在办的那条 hello），0 = 都不留 */
void pn_rpc_forget(pn_core_t *c, uint8_t conn, uint16_t keep);

/* ---------- softpair：TCP、USB 上的 0xF0 ---------- */
typedef struct {
    uint8_t conn;
    bool on, phone, me; uint32_t code;                                        /* 正在等两边点头；手机点了、背夹按了 */
    bool has_ltk; uint8_t ltk[16];
    pn_timer_t t, kick;
} pn_spc_t;
typedef struct {
    pn_spc_t cn[PN_MAX_CONN];
    bool win, usb_ok; uint8_t win_conn; int64_t win_end;
    uint8_t ltk[2][16]; uint8_t n_ltk;
    uint16_t rejects; int64_t rej_at;
} pn_softpair_t;                                                              /* 长在 conn 的状态里 */
pn_softpair_t *pn_conn_sp(pn_core_t *c);
void pn_sp_init(pn_core_t *c);
void pn_sp_up(pn_core_t *c, uint8_t conn);
void pn_sp_down(pn_core_t *c, uint8_t conn);
void pn_sp_rx(pn_core_t *c, uint8_t conn, const uint8_t *d, size_t n);
void pn_sp_numcmp(pn_core_t *c, uint8_t conn, bool ok);
void pn_sp_bond_clear(pn_core_t *c, uint8_t keep_conn);

/* ---------- lan：局域网直连 ---------- */
bool pn_lan_up(pn_core_t *c);                                                 /* 连上了，而且第一条记录解开了 */
bool pn_lan_grace(pn_core_t *c);                                              /* 蓝牙断了，正在把手上的文件传完 */
int  pn_lan_tx(pn_core_t *c, uint8_t chan, const uint8_t *frame, size_t n);   /* PN_E_AGAIN = 满了 */
void pn_lan_shut(pn_core_t *c, const char *why);                              /* 马上收摊：换了钥匙、清空 */
/* 一条记录，不含前 2 字节长度。明文 = 通道 ‖ 帧。seal 的 out 要 n + 16 字节，open 的要 n - 16；输入输出不许是同一块。返回长度，负数 = 失败 */
int  pn_lan_seal(const pn_port_t *p, const uint8_t key[32], uint64_t ctr, const uint8_t *pt, size_t n, uint8_t *out);
int  pn_lan_open(const pn_port_t *p, const uint8_t key[32], uint64_t ctr, const uint8_t *rec, size_t n, uint8_t *out);
void pn_lan_key(const pn_port_t *p, const uint8_t bind_key[32], const char *label, const uint8_t sid[16], const uint8_t n_app[16], const uint8_t n_clip[16], uint8_t out[32]);
/* 会话校验：H(bind_key, label ‖ a ‖ b ‖ bind_id) */
void pn_sess_mac(const pn_port_t *p, const uint8_t bind_key[32], const char *label, const uint8_t a[16], const uint8_t b[16], const uint8_t bind_id[16], uint8_t out[32]);
