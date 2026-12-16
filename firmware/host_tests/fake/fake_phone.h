/*
 * fake_phone.h —— 一台假手机，说的是真协议。对面是真的 link/ 和 bind/：拆帧、配对、签令牌、开场、应答、补发全都走一遍。
 * 单个模块的测试用 fake.h 里的 fake_rpc、fake_push 就够了；要看「手机那头到底收到什么」时用它。
 *
 * 怎么编（bind/ 的配对页要有人按键，所以 link 和 bind 一起编真的；别的目录照自己的需要加）：
 *   pn_core_test(名字 SRCS test_x.c ${CMAKE_SOURCE_DIR}/fake/fake_phone.c MODS link bind 你的目录)
 *
 * 最常见的写法：
 *   fake_t *f = fake_new(NULL);  fake_boot(f, PN_BOOT_POWER_ON);
 *   phone_t *p = phone_new(f, 0, PN_LINE_BLE);
 *   REQUIRE(phone_ready(p));                         // 连上、比数字（两边都点「一样」）、绑定、开场，背夹回到主页
 *
 *   const char *e;  cJSON *r = phone_call(p, "rec_list", "{\"limit\":5}", &e);      // 应答里的 data；e = "ok" 或错误名
 *   CHECK_STR(e, "ok");  cJSON_Delete(r);
 *   PHONE_OK(p, "locate", "{\"on\":true}");          // 只关心成没成
 *   PHONE_ERR(p, "rec_list", "{\"limit\":0}", "bad_field:limit");
 *
 *   CHECK_INT(phone_push_n(p, "state"), 1);          // 背夹推来的。要确认的它自己会回 ok
 *   CHECK_INT(pn_jn(phone_push(p, "state", -1), "batt", 0), 82);
 *
 *   phone_away(p);  phone_run(f, 60000);  CHECK(phone_ready(p));    // 走远一分钟再回来：拿旧配对，不用再比数字
 *   phone_free(f);  fake_free(f);                    // 先它后 fake_free
 *
 * 演各种不顺利：
 *   p->ack = false;                                  // 收到推送不吭声；之后 phone_ack(p, "todo_op", 0, true) 手动回
 *   p->ack_ms = 800;                                 // 过 800 ms 才回。时间要用 phone_run 走，fake_run 不管它
 *   p->lose_in = 1;   p->lose_out = 1;               // 背夹发来的、它发出去的，接下来这几条整条丢在半路
 *   fake_power_cut(f, FAKE_CUT_TORN);                // 背夹断电：它自己会发现断了，再 phone_ready 就是重新连上
 *
 * 换手机：phone_t *n = phone_new(f, 1, PN_LINE_BLE); CHECK_STR(phone_swap(n, p), "OK");
 * 解绑：  CHECK_STR(phone_unbind(p), "OK"); phone_run(f, 10000);
 * 局域网：f->sv.net.st = PNE_WIFI_ST_UP; PN_COPY(f->sv.net.ip, "192.168.1.8"); fake_cap(f, PN_CAP_LAN, true); CHECK_STR(phone_lan(p), "ok");
 * 产线：  phone_t *u = phone_new(f, PN_CONN_USB, PN_LINE_USB); phone_up(u); phone_usb(u); PHONE_OK(u, "fac_info", NULL);
 *
 * 时间是虚拟的：一来一回不花时间，只有等不到回话时才往前走。同一个背夹最多同时挂 4 台。
 */
#pragma once
#include "fake.h"
#include "bind/pn_token.h"

typedef struct { cJSON *j; uint16_t seq; bool need_ack, acked; int again; int64_t at; } phone_push_t;      /* again：同一条又来了几次 */
typedef struct { uint8_t magic, id, conn; bool last; uint32_t at; uint16_t n; uint8_t *d; } phone_bulk_t;  /* at：语音是包序号，文件是偏移。conn 2 = 走的局域网 */
typedef struct phone_in phone_in_t;

typedef struct phone {
    fake_t *f;
    uint8_t conn, line;                 /* 连接编号和线路：0、1 蓝牙（PN_LINE_TCP 也占这两个，是模拟器），3 USB */

    /* 这台手机是谁，连之前随便改 */
    uint16_t max;                       /* 一帧最多多少字节。蓝牙 244，其余 4096 */
    uint8_t  platform, proto;           /* 默认 iPhone、协议 1 */
    char     name[PN_S_NAME], acct[PN_S_SHORT];
    uint8_t  priv[32], pub[64];         /* 它自己当签发方（kid 255）用的钥匙 */
    int64_t  skew_ms;                   /* 手机的钟比背夹的快多少 */

    /* 它记着的，断线、背夹重启都还在 */
    bool     bound, bonded;             /* 绑着这台背夹；系统里存着蓝牙配对 */
    uint8_t  bind_id[16], bind_key[32], ltk[16];

    /* 这次连接 */
    bool     up, enc, in, lan;          /* 连着；加密了；开过场了；局域网通了 */
    uint32_t code;                      /* 正在比的六位数 */
    uint8_t  n_app[16], n_clip[16];
    bool     via_lan;                   /* 置 true 以后它发的请求和大数据走局域网 */

    /* 怎么对待背夹发来的 */
    bool     ack; int ack_ms;           /* 自动确认推送，默认开、马上回 */
    int      lose_in, lose_out, n_lost;

    /* 收到的 */
    phone_push_t *push; int n_push;     /* 推送，按先后。断线也留着，phone_push_clear 清 */
    phone_bulk_t *bulk; int n_bulk;     /* 语音和文件，拼好了一条一个。phone_fetch 取的文件不进这里 */
    cJSON   *evt, *note; int n_evt, n_note;   /* 最近一条 bind_evt、最近一次 bind_state 通知 */
    char     why[24];                   /* 最近一次配对没成的原因（TCP、USB 的 0xF0 才有） */
    int      bad;                       /* 背夹发来的坏帧 */
    phone_in_t *x;
} phone_t;

phone_t *phone_new(fake_t *f, uint8_t conn, uint8_t line);      /* 开机以后再建。钥匙是新生成的 */
void phone_free(fake_t *f);                                     /* 放掉挂在这个背夹上的所有假手机 */
bool phone_ready(phone_t *p);                                   /* 缺什么补什么，直到会话通过校验。没成返回 false 并说明卡在哪一步 */
void phone_run(fake_t *f, int64_t ms);                          /* 走时间，顺便把迟到的确认发出去 */

/* ---------- 一步一步来 ---------- */
void phone_up(phone_t *p);
void phone_away(phone_t *p);                                    /* 走远了：断开，局域网那条也断 */
void phone_ble_away(phone_t *p);                                /* 只有蓝牙断了，局域网还通着 */
const cJSON *phone_info(phone_t *p);                            /* 读 dev_info。读不到返回 NULL。到下一次读之前有效 */
const cJSON *phone_state(phone_t *p);                           /* 读 bind_state，没加密读不到 */
bool phone_resume(phone_t *p);                                  /* 拿旧配对加密。背夹已经不认这份配对了返回 false */
/* 配对：比六位数。mine = 手机上点「配对」；clip = 背夹上按哪颗键：1 一样，0 不一样，-1 还没人按（之后自己按，再 phone_pair_rest） */
bool phone_pair(phone_t *p, bool mine, int clip);
bool phone_pair_rest(phone_t *p);                               /* 背夹上刚按过键：看看成了没有 */
const char *phone_bind(phone_t *p);                             /* 签令牌、写 bind_req。返回 bind_evt 的 code，"" = 没回话 */
const char *phone_commit(phone_t *p);
const char *phone_login(phone_t *p);                            /* hello、auth，核对背夹的证明。"ok"、错误名，或 "bad_clip_mac" */
const char *phone_unbind(phone_t *p);
const char *phone_rekey(phone_t *p);
const char *phone_swap(phone_t *p, const phone_t *old);         /* p 顶替 old。账号相同，所以签发的钥匙也跟着搬过来 */
void phone_usb(phone_t *p);                                     /* 声明产线会话 */

/* ---------- 绑定的内容要自己改坏时 ---------- */
void phone_token(phone_t *p, uint8_t typ, pn_token_t *t);       /* 照现在的 dev_info 填一份合法的。编号都是新的随机数 */
size_t phone_token_bytes(const phone_t *p, const pn_token_t *t, uint8_t out[PN_TOK_MAX]);
#define PHONE_SIGNED_MAX (PN_TOK_MAX * 2 + 160)
void phone_sign(phone_t *p, const uint8_t *b, size_t n, bool bad, char out[PHONE_SIGNED_MAX]);    /* 写成 "t":"…","s":"…"。bad = 签名改坏一位 */
const char *phone_bind_with(phone_t *p, const pn_token_t *t, bool bad);       /* 用这份令牌走第一次 bind_req */
const char *phone_cmd_with(phone_t *p, const pn_token_t *t, bool bad);        /* 用这份写 signed_cmd */
const char *phone_write(phone_t *p, uint8_t chan, const char *json);          /* 0x02、0x03 上写一条，等 bind_evt */

/* ---------- 请求和应答 ---------- */
uint16_t phone_ask(phone_t *p, const char *op, const char *json);             /* 发出去不等。返回消息号，0 = 没连着。json 可为 NULL */
bool phone_answer(phone_t *p, uint16_t seq, cJSON **data, const char **err);  /* 这个号的应答到了没有。data 归调用方 */
int  phone_answers(phone_t *p, uint16_t seq);                                 /* 这个号一共收到几次应答 */
void phone_resend(phone_t *p, uint16_t seq);                                  /* 用同一个消息号、同样的内容再发一遍 */
/* 发、等、3 秒没回就重发，最多再发 2 次，和 App 一样。都没回时 err = "no_reply" */
cJSON *phone_call(phone_t *p, const char *op, const char *json, const char **err);
#define PHONE_OK(p, op, json) do { const char *e_; cJSON *r_ = phone_call((p), (op), (json), &e_); CHECK_STR(e_, "ok"); cJSON_Delete(r_); } while (0)
#define PHONE_ERR(p, op, json, want) do { const char *e_; cJSON *r_ = phone_call((p), (op), (json), &e_); CHECK_STR(e_, want); cJSON_Delete(r_); } while (0)
uint16_t phone_text(phone_t *p, uint8_t flags, uint16_t seq, const char *txt, size_t n);          /* 0x10 上发任意一条，不检查写得对不对。seq 0 = 自己编号 */

/* ---------- 推送 ---------- */
int  phone_push_n(const phone_t *p, const char *type);
const cJSON *phone_push(const phone_t *p, const char *type, int nth);         /* 第 nth 条，从 0 数；负数从后往前，-1 = 最后一条。没有返回 NULL */
const phone_push_t *phone_push_at(const phone_t *p, const char *type, int nth);
void phone_ack(phone_t *p, const char *type, int nth, bool ok);               /* 手动确认。ok = false：手机说不行 */
void phone_push_clear(phone_t *p);

/* ---------- 语音和文件 ---------- */
void phone_voice(phone_t *p, uint8_t stream, uint16_t seq, const void *opus, uint16_t n);
void phone_file(phone_t *p, uint8_t xfer, uint32_t off, bool last, const void *d, uint16_t n);    /* 一块。n 大于一帧装得下的会自己切开 */
void phone_bulk_clear(phone_t *p);
/* 取一个文件：file_open、边收边确认、核对 CRC。json 是 file_open 的参数。返回整个文件那么大的内容（用完 free），带 off 续传时前面那段是 0。
 * 失败返回 NULL，err：背夹回的错误名，或 gap 中间丢了一块、bad_hash 整个对不上、stalled 5 秒没动静、link 断了 */
uint8_t *phone_fetch(phone_t *p, const char *json, size_t *n, const char **err);
/* 往背夹发文件（升级包）：xfer、off 来自 ota_begin 的应答。按窗口等背夹的 xfer_ack。返回 "ok"、xfer_end 里的错误名，或 "no_reply"（5 秒没动静、断了） */
const char *phone_send_file(phone_t *p, uint8_t xfer, uint32_t off, const uint8_t *d, uint32_t size);

/* ---------- 局域网直连 ---------- */
const char *phone_lan(phone_t *p);                                            /* lan_open、连上、说第一句。"ok" 或错误名 */
void phone_lan_down(phone_t *p);                                              /* Wi-Fi 那头断了 */
void phone_raw(phone_t *p, uint8_t chan, const void *d, size_t n);            /* 发一帧原样的字节：坏帧、没加密时偷发。走不走局域网看 via_lan */
