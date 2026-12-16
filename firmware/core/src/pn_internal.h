/*
 * pn_internal.h —— 核心内部：模块怎么写、模块之间能互相叫什么。
 * 只有 core/src 和宿主测试包含它；平台和界面不许包含。
 *
 * 写一个模块：
 *   1. 一个 .c 文件，一个私有状态结构体，一个 const pn_module_t pn_mod_xxx。
 *   2. 在 init 里注册操作（pn_rpc_on）、读存着的数据（pn_store_read）、登记存盘（pn_store_bind）。
 *   3. 别的模块的状态只能通过本文件的函数读；要别人做事就调函数或发 pn_bus，不许碰别人的结构体。
 *   4. 所有回调都在核心线程里，必须很快返回（≤ 5 ms）。慢的事用 pn_job。
 *   5. 改了会影响画面的状态，调 pn_touch_page / pn_touch_ov；框架在画之前才叫你的 fill。进页、开弹层时框架会自动叫一次。
 *   6. 收到 PN_BUS_WIPE：立刻忘掉所有用户数据（日程、待办、卡、通话、录音索引…），停掉自己的定时器和传输。小文件由框架统一删。
 *   7. 时间：判断先后、倒计时用 pn_now（不会跳）；显示和到点提醒用 pn_epoch（可能是 0 = 没对过时，也可能往回跳）。
 *   8. 记日志不许带用户内容（标题、姓名、号码、字幕、地址、密码），只写长度、编号和状态。
 */
#pragma once
#include "pn_core.h"
#include "pn_proto_gen.h"
#include "base/pn_base.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== 基本 ==================== */
const pn_port_t     *pn_port(const pn_core_t *c);
const pn_core_cfg_t *pn_cfg(const pn_core_t *c);
pn_model_t          *pn_model(pn_core_t *c);
int64_t pn_now(pn_core_t *c);                           /* 开机后的毫秒 */
int64_t pn_epoch(pn_core_t *c);                         /* Unix 毫秒；没对过时返回 0 */
int     pn_tz(pn_core_t *c);                            /* 时区，分钟。默认 480 */
void    pn_tz_set(pn_core_t *c, int tz_min);
void   *pn_new(pn_core_t *c, size_t n);                 /* 清零 */
void    pn_del(pn_core_t *c, void *p);
void    pn_log(pn_core_t *c, pn_log_lv_t lv, const char *tag, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
#define PN_LOGE(c, ...) pn_log((c), PN_LOG_E, PN_TAG, __VA_ARGS__)   /* 每个 .c 文件开头 #define PN_TAG "xxx" */
#define PN_LOGW(c, ...) pn_log((c), PN_LOG_W, PN_TAG, __VA_ARGS__)
#define PN_LOGI(c, ...) pn_log((c), PN_LOG_I, PN_TAG, __VA_ARGS__)
bool    pn_has(pn_core_t *c, pn_cap_t cap);              /* 有没有这个能力（平台用 PN_EV_CAP 报上来）。变化时发 PN_BUS_CAP */
uint32_t pn_caps(pn_core_t *c);
int64_t pn_next_due(pn_core_t *c);                      /* 最早一个定时器的时刻（pn_now 的时基）；没有返回 INT64_MAX。pn_power 排唤醒用 */
void    pn_new_id(pn_core_t *c, char out[PN_S_ID], const char *prefix);   /* 「ac-」+ 16 位十六进制随机数 */

/* ==================== 模块 ==================== */
typedef enum {                     /* 模块之间的通知。发出去以后，等当前回调返回才逐个送达 */
    PN_BUS_NONE = 0,
    PN_BUS_TICK_MIN,               /* 每分钟（对过时就卡在整分） */
    PN_BUS_DAY,                    /* 过了当地 0 点，或者日期被改了 */
    PN_BUS_TIME_SET,               /* 时间或时区变了 */
    PN_BUS_SESSION,                /* n = 1 手机会话通过校验，0 断开 */
    PN_BUS_USB_SESSION,            /* n = 1 产线会话 */
    PN_BUS_BOUND,                  /* 绑定完成 */
    PN_BUS_WIPE,                   /* 正在清空：马上停手，丢掉内存里的用户数据，不要再写盘 */
    PN_BUS_CAP,                    /* n = pn_cap_t；s = "1" 有了，"0" 没了 */
    PN_BUS_SETTINGS,               /* n = pn_set_id_t；0 = 整份都可能变了 */
    PN_BUS_QUIET,                  /* n = 1 进入安静（录音、通话、勿扰、夜间），0 结束 */
    PN_BUS_SCREEN,                 /* n = pn_screen_t */
    PN_BUS_PAGE,                   /* n = 新页面 */
    PN_BUS_REC,                    /* n = 1 开始，0 停；s = 录音 id */
    PN_BUS_REC_SEG,                /* n = 段号；s = 录音 id */
    PN_BUS_REC_CHANGED,            /* 记录列表或某条记录变了；s = id */
    PN_BUS_CALL,                   /* n = 1 有通话或来电，0 结束 */
    PN_BUS_FS,                     /* 录音盘状态或空间变了 */
    PN_BUS_AGENDA,                 /* 日程或待办变了 */
    PN_BUS_CARD,                   /* 推送卡变了 */
    PN_BUS_ACT,                    /* n = 动作编号：有新进展 */
    PN_BUS_BATT,                   /* n = 百分比 */
    PN_BUS_WIFI,                   /* n = pn_wifi_st_t */
    PN_BUS_PLAY,                   /* n = pn_play_st_t */
    PN_BUS_POWER_OFF,              /* 就要关机或重启了：收好文件。n = pn_off_why_t，重启时是 PN_OFF_USER */
    PN_BUS_CALL_TALK,              /* n = 1 本人接起来了，0 挂了。只在确实知道时发（安卓；iPhone 不告诉我们）。录音听它停下、接着录（docs/03 G12） */
    PN_BUS_COUNT
} pn_bus_id_t;
typedef struct { pn_bus_id_t id; int32_t n; char s[PN_S_ID]; } pn_bus_t;
void pn_bus(pn_core_t *c, pn_bus_id_t id, int32_t n, const char *s);

/* 按键手势。由 ux/pn_keys.c 识别（时长见 docs/调研 01 §2.1） */
typedef enum {
    PN_G_LEFT = 1,                 /* 左键短按：确认 */
    PN_G_RIGHT,                    /* 右键短按：退一步 */
    PN_G_AI_DOWN,                  /* AI 键刚按下：马上开麦缓存（弹层和页面的主人都不要时，交给 pn_ai_key） */
    PN_G_AI_ARM,                   /* 按满 500 ms：出「在听」 */
    PN_G_AI_UP,                    /* 松开；ms = 按了多久 */
    PN_G_AI_CANCEL,                /* 被双键打断 */
    PN_G_HOLD_LEFT,                /* 左键按住 1–3 秒后松开：开始或结束录音 */
    PN_G_HOLD_RIGHT_TICK,          /* 右键按住：ms = 已经多久，每 50 ms 一次。恢复出厂用 */
    PN_G_HOLD_RIGHT_END,           /* 右键松开 */
    PN_G_BOTH,                     /* 两颗正面键一起按满 2 秒：问要不要关机 */
} pn_gesture_t;

typedef struct pn_module {
    const char *name;
    size_t      state_size;
    uint64_t    pages;                                                        /* 我负责填哪些页：1ULL << PN_PG_xxx */
    uint32_t    ovs;                                                          /* 我负责填哪些弹层：1u << PN_OV_xxx */
    int  (*init)(pn_core_t *c, void *st);                                     /* 返回非 0 = 这个模块停用，别的照跑 */
    void (*on_ev)(pn_core_t *c, void *st, const pn_ev_t *ev);                 /* 平台事件，广播 */
    void (*on_bus)(pn_core_t *c, void *st, const pn_bus_t *b);                /* 内部通知，广播 */
    bool (*on_intent)(pn_core_t *c, void *st, const pn_intent_t *in);         /* true = 我办了，后面的模块不再问 */
    /* 有弹层时手势只给弹层的主人，没有才给当前页的主人。false = 不管，用默认行为（右键退一步，左键弱振） */
    bool (*on_key)(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms);
    /* page、ov 一次只有一个非 0；都为 0 = 填 sys（只有 pn_mod_screen 会收到）。rev 由框架加，不用管。
     * m->nav 由 pn_mod_nav 直接写，m->hold（按住圆环）由 pn_mod_keys 直接写、写完调 pn_touch_sys；这两个不走 fill。 */
    void (*fill)(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov);
} pn_module_t;

void *pn_state(pn_core_t *c, const pn_module_t *m);                           /* 模块拿自己的状态；测试也用 */
bool  pn_dispatch_key(pn_core_t *c, pn_gesture_t g, uint32_t ms);             /* 只给 pn_keys.c 用：交给弹层或页面的主人 */
cJSON *pn_vm_dump(const pn_model_t *m, const char *name);                     /* gen/pn_model_dump.c：某个视图 → JSON */
void  pn_touch_page(pn_core_t *c, pn_page_t p);                               /* 这一页要重画（没开着就忽略） */
void  pn_touch_ov(pn_core_t *c, pn_overlay_t ov);
void  pn_touch_sys(pn_core_t *c);

/* ==================== 定时和派活 ==================== */
typedef void (*pn_timer_fn)(pn_core_t *c, void *arg);
typedef struct pn_timer { struct pn_timer *next; int64_t at; uint32_t every; pn_timer_fn fn; void *arg; bool on; } pn_timer_t;   /* 嵌在模块状态里 */
void pn_timer_start(pn_core_t *c, pn_timer_t *t, uint32_t ms, pn_timer_fn fn, void *arg);        /* 一次。已经在跑就重新计 */
void pn_timer_every(pn_core_t *c, pn_timer_t *t, uint32_t ms, pn_timer_fn fn, void *arg);
void pn_timer_stop(pn_core_t *c, pn_timer_t *t);
/* 派一件慢活。work 在工作线程里跑：不许碰任何模块状态、不许调本文件里除 pn_port 和 pn_safe_* 以外的函数，要用的东西全放进 arg。
 * done 回到核心线程里跑：在这里检查「等的时候情况变了没有」（停了、清空了、换人了），再改状态、释放 arg。
 * 返回 PN_E_AGAIN = 线程忙，没排上（done 不会叫），自己过会儿再来。 */
int  pn_job(pn_core_t *c, pn_lane_t lane, void (*work)(void *arg), void (*done)(void *arg), void *arg);

/* ==================== 存小文件（片内闪存，/st/<名字>.json） ==================== */
typedef cJSON *(*pn_store_enc_fn)(pn_core_t *c, void *st);
cJSON *pn_store_read(pn_core_t *c, const char *name);                         /* 只在 init 里用；没有或坏了返回 NULL */
void   pn_store_bind(pn_core_t *c, const char *name, pn_store_enc_fn enc, void *st);
void   pn_store_dirty(pn_core_t *c, const char *name);                        /* 800 ms 内的多次改动合成一次写 */
void   pn_store_flush(pn_core_t *c);                                          /* 立刻派出所有没写的 */
bool   pn_store_idle(pn_core_t *c);                                           /* 都写完了没有 */
void   pn_store_wipe(pn_core_t *c);                                           /* 清空时：停掉所有未写的，删掉全部小文件 */

/* 可靠地写一个文件 [工人]。DATA：.tmp + 读回 + 改名。SD：a/b 轮流写，path 里用 %c 占位（"rec/x/meta.%c.json"） */
int pn_safe_write(const pn_port_t *p, pn_vol_t v, const char *path, const void *buf, size_t n);
/* 读整个文件 [工人]。返回的内存用 port->free 释放，末尾补 0。 */
int pn_safe_read(const pn_port_t *p, pn_vol_t v, const char *path, char **buf, size_t *n);

/* ==================== 手机操作和推送（link/pn_rpc.c） ==================== */
#define PN_RPC_LATER 1
typedef struct {
    pn_op_t  op;
    uint8_t  conn;
    uint16_t seq;
    const cJSON *req;              /* 处理函数返回后失效 */
    cJSON   *rsp;                  /* 有返回内容就填，所有权归框架 */
    const char *err;               /* 想回具体错误名就填 PN_ERR_xxx；不填按返回码换算 */
    const char *field;             /* 返回 PN_E_ARG 时：哪个字段（pn_q_xxx_dec 的返回值） */
    uint32_t token;                /* 返回 PN_RPC_LATER 时记下它，之后调 pn_rpc_finish */
} pn_rpc_t;
/* 返回 PN_OK、PN_RPC_LATER 或 PN_E_xxx。LATER 之后必须在 10 秒内调 pn_rpc_finish，否则框架替你回 timeout。
 * 更慢的事：先回 op_id（pn_op_new），办完调 pn_op_done。 */
typedef int (*pn_rpc_fn)(pn_core_t *c, void *st, pn_rpc_t *r);
void pn_rpc_on(pn_core_t *c, pn_op_t op, pn_rpc_fn fn, void *st);
void pn_rpc_finish(pn_core_t *c, uint32_t token, int err, cJSON *rsp);
#define PN_DEC(r, name, dst) do { const char *f_ = pn_q_##name##_dec((r)->req, (dst)); if (f_) { (r)->field = f_; return PN_E_ARG; } } while (0)

typedef void (*pn_push_cb_t)(pn_core_t *c, void *arg, int err);               /* 0 = 手机确认了；PN_E_LINK、PN_E_TIMEOUT */
/* body 的所有权归框架（不管成败）。flags 用 PN_P_xxx_FLAGS。
 * 返回 0 = 已经排上：flags 带 ACK 时 cb 一定会叫一次（确认、超时、断线都算）；不带 ACK 时 cb 在发出后叫。
 * 返回负数 = 没发，cb 不会叫。没连着时：KEEP 的存进发件箱（断电也在，重启后再发时 cb 已经没有了），其余返回 PN_E_LINK。 */
int  pn_push(pn_core_t *c, cJSON *body, int flags, pn_push_cb_t cb, void *arg);
uint32_t pn_op_new(pn_core_t *c);                                             /* 慢操作的 op_id */
void pn_op_done(pn_core_t *c, uint32_t op_id, pn_op_t op, int err, const char *text);   /* 推 op_done */
int  pn_outbox_count(pn_core_t *c);
const char *pn_err_wire(int e);                                               /* 返回码 → 协议里的错误名 */

/* ==================== 线路（link/pn_conn.c） ==================== */
bool pn_linked(pn_core_t *c);                                                 /* 手机连着且会话校验过 */
bool pn_usb_session(pn_core_t *c);                                            /* 产线会话开着 */
int  pn_link_platform(pn_core_t *c);                                          /* PNE_PLATFORM_xxx，没连着为 0 */
void pn_link_kick(pn_core_t *c, const char *why);                             /* 断开手机 */
/* 大数据通道：语音和文件。PN_E_AGAIN = 满了，等下一次 on_room。 */
int  pn_bulk_send(pn_core_t *c, const uint8_t *frame, size_t n);              /* 走局域网直连优先，其次蓝牙 */
size_t pn_bulk_max(pn_core_t *c);                                             /* 一帧最多多少字节（含帧头） */
typedef void (*pn_bulk_rx_fn)(pn_core_t *c, void *arg, const pn_fhdr_t *h, const uint8_t *body, uint16_t n);
typedef void (*pn_bulk_room_fn)(pn_core_t *c, void *arg);
/* 登记谁收、谁在有空位时接着发。rx 和 room 可以由两个模块分两次登记（另一个传 NULL）：
 * 语音帧的 rx 归 play，room 归 voice；文件帧两个都归 xfer。 */
void pn_bulk_on(pn_core_t *c, uint8_t magic, pn_bulk_rx_fn rx, pn_bulk_room_fn room, void *arg);
void pn_link_fast(pn_core_t *c, const char *who, bool on);                    /* 谁要大带宽（传文件、说话）：蓝牙切到快档，都不要了再切回来 */
/* 会话里的材料，局域网直连算钥匙用。没有会话返回 false */
bool pn_session_nonces(pn_core_t *c, uint8_t n_app[16], uint8_t n_clip[16]);

/* ==================== 上行语音（xfer/pn_voice.c） ==================== */
/* 句柄 > 0。一个用途同时只有一路；ASK 和 LISTEN 可以并存。攒着的声音放 PSRAM，最多 60 秒，满了丢最旧的。 */
int  pn_voice_open(pn_core_t *c, pn_mic_use_t use);                           /* 开麦，先攒着 */
int  pn_voice_send(pn_core_t *c, int h, pn_p_ai_begin_t *b);                  /* 推 ai_begin（stream、at 由它填），补发攒着的，之后边收边发 */
int  pn_voice_end(pn_core_t *c, int h, bool cancelled);                       /* 关麦，发完剩下的，推 ai_end。cancelled 时直接丢。句柄随即失效 */
uint32_t pn_voice_ms(pn_core_t *c, int h);                                    /* 已经收了多少毫秒 */
int  pn_voice_level(pn_core_t *c, int h);                                     /* 音量 0–100 */
/* 断线时：把攒着的整段存成片内闪存上的一个文件，句柄失效。done(err) 在写完后叫 */
typedef void (*pn_voice_done_fn)(pn_core_t *c, void *arg, int err);
int  pn_voice_save(pn_core_t *c, int h, const char *path, pn_voice_done_fn done, void *arg);
int  pn_voice_replay(pn_core_t *c, const char *path, pn_p_ai_begin_t *b, pn_voice_done_fn done, void *arg);   /* 把存着的发给手机 */

/* ==================== 文件收发（xfer/pn_xfer.c） ==================== */
typedef struct { pn_vol_t vol; char path[PN_S_URL]; const void *mem; uint32_t size; } pn_xfer_file_t;         /* mem 非空 = 从内存发 */
/* 谁的文件谁登记：把 (id, file) 换成真实路径。id 和 file 来自手机，必须先用 pn_id_ok 查过，不许拼出别的目录 */
typedef int (*pn_xfer_res_fn)(pn_core_t *c, void *st, const char *id, const char *file, pn_xfer_file_t *out);
void pn_xfer_on(pn_core_t *c, uint8_t src /* PNE_XFER_SRC_xxx */, pn_xfer_res_fn fn, void *st);
bool pn_xfer_busy(pn_core_t *c);
void pn_xfer_stop_all(pn_core_t *c);
int  pn_xfer_send_mem(pn_core_t *c, void *mem, uint32_t size, uint8_t *xfer);  /* 截图：所有权归它，发完用 pn_del 释放。等手机发 xfer_ack(off=0) 后开始 */
/* 收：手机往背夹发文件（升级包）。sink 每来一块叫一次，返回非 0 就中止；真正写好以后调 pn_xfer_commit，它才往回确认 */
typedef int (*pn_xfer_sink_fn)(pn_core_t *c, void *arg, uint32_t off, const uint8_t *d, uint16_t n, bool last);
typedef void (*pn_xfer_gone_fn)(pn_core_t *c, void *arg, int err);            /* 断了或对方取消了 */
int  pn_xfer_recv(pn_core_t *c, uint32_t size, uint32_t off, pn_xfer_sink_fn sink, pn_xfer_gone_fn gone, void *arg, uint8_t *xfer);
void pn_xfer_commit(pn_core_t *c, uint8_t xfer, uint32_t off);                /* off 之前的都写好了 */
void pn_xfer_recv_end(pn_core_t *c, uint8_t xfer);

/* ==================== 身份和绑定（bind/） ==================== */
typedef struct {
    char    device_id[17];         /* PSN-4E1A-07C2 */
    char    acct[PN_S_SHORT];      /* 138****6688 */
    char    phone[PN_S_NAME];      /* iPhone 15 Pro */
    uint8_t bind_id[16], bind_key[32];
    bool    bound, dev;            /* dev：没写过设备密钥的开发板 */
} pn_ident_t;
const pn_ident_t *pn_ident(pn_core_t *c);
bool pn_bound(pn_core_t *c);
void pn_dev_mac(pn_core_t *c, const void *msg, size_t n, uint8_t out[32]);    /* H(设备密钥, msg) */
void pn_bind_refresh_info(pn_core_t *c);                                      /* dev_info、bind_state、广播状态位重发给 C6 */
int  pn_wipe_start(pn_core_t *c, uint8_t why /* PNE_ENDED_WHY_xxx */);        /* 解绑或恢复出厂 */
bool pn_wiping(pn_core_t *c);

/* ==================== 页面、弹层、屏、反馈（ux/） ==================== */
pn_page_t    pn_page(pn_core_t *c);
pn_overlay_t pn_ov(pn_core_t *c);
const char  *pn_page_arg(pn_core_t *c);                                       /* 进这一页时带的对象 id */
void pn_go(pn_core_t *c, pn_page_t p, const char *arg);                       /* 压一层 */
void pn_replace(pn_core_t *c, pn_page_t p, const char *arg);                  /* 换掉当前层 */
void pn_back(pn_core_t *c);
void pn_home(pn_core_t *c, pn_sheet_t sheet);                                 /* 清空页面栈回主页 */
void pn_ov_open(pn_core_t *c, pn_overlay_t ov);                               /* 已经开着别的就换掉 */
void pn_ov_close(pn_core_t *c);
void pn_sheet_set(pn_core_t *c, pn_sheet_t s);
pn_sheet_t pn_sheet(pn_core_t *c);
bool pn_onboarding(pn_core_t *c);                                             /* 首次引导还没走完 */
void pn_pair_done(pn_core_t *c);                                              /* 配对页按了「下一步」：引导中回引导第 3 步，否则回主页 */
/* 现在能不能打断用户弹东西：引导、配对、自检、升级、关机中、给对方看时不行 */
bool pn_can_popup(pn_core_t *c);

/* 整屏提示（NOTICE 页）：电量太低、过热、录音盘交给电脑了。同时只有一个；fn 在用户按按钮时叫，可为 NULL（默认关掉） */
typedef struct { uint8_t icon, tone; const char *title, *body, *btn; void (*fn)(pn_core_t *c, void *arg); void *arg; } pn_notice_t;
void pn_notice(pn_core_t *c, const pn_notice_t *n);
void pn_notice_end(pn_core_t *c);

typedef void (*pn_confirm_fn)(pn_core_t *c, void *arg, bool yes);
typedef struct {
    uint8_t tone, icon;
    const char *kicker, *title, *body, *hint, *yes, *no;
    bool hold;                     /* 要按住右键 5 秒才算同意 */
    const char *hold_text;
    pn_confirm_fn fn; void *arg;
} pn_confirm_t;
void pn_confirm(pn_core_t *c, const pn_confirm_t *q);                         /* 文字会抄走。同时只有一个，新的顶掉旧的（旧的收到 false） */

pn_screen_t pn_screen(pn_core_t *c);
void pn_wake(pn_core_t *c, const char *why);                                  /* 点亮（不换页） */
void pn_sleep_now(pn_core_t *c);                                              /* 马上熄屏（或进常显） */
void pn_keep_on(pn_core_t *c, const char *who, bool on);                      /* 谁要屏一直亮着 */
void pn_activity(pn_core_t *c);                                               /* 用户动了一下，重新计时 */

void pn_fx(pn_core_t *c, pn_haptic_t h);                                      /* 按设置决定振不振 */
void pn_led(pn_core_t *c, const char *who, pn_led_t led, pn_led_mode_t mode); /* 多个人抢同一颗灯时，后来的优先，OFF 后还给前一个 */

/* ==================== 电源（sys/pn_power.c） ==================== */
int  pn_batt(pn_core_t *c);                                                   /* 百分比，没测到返回 -1 */
bool pn_ext_power(pn_core_t *c);
/* 下面两个接着外部电源一律是假；带回差，电量在门限上来回跳时不会跟着闪。自己拿 pn_batt 去比没有回差 */
bool pn_batt_low(pn_core_t *c);                                               /* 电量低（到 15%，回到 18% 才算好） */
bool pn_batt_crit(pn_core_t *c);                                              /* 只保录音（到 5%，回到 8% 才算好）：放音、传文件、上网这些都停下 */
void pn_power_off(pn_core_t *c, pn_off_why_t why);                            /* 先收好所有文件再断电 */
void pn_power_reboot(pn_core_t *c, const char *why);
void pn_no_sleep(pn_core_t *c, const char *who, bool on);                     /* 谁不许整机进睡眠（录音、传输、升级、USB） */
/* 关机、清空时的「我还没收尾完」。on 和 off 成对；关机最多等 8 秒，清空最多等 60 秒 */
void pn_settling(pn_core_t *c, const char *who, bool on);
bool pn_settled(pn_core_t *c);

/* ==================== 整机状态（sys/pn_state.c、pn_net.c） ==================== */
void pn_state_dirty(pn_core_t *c);                                            /* state 里的东西变了：2 秒内的多次合成一次推 */
void pn_state_fill(pn_core_t *c, pn_p_state_t *out);                          /* state 推送和 state_get 用同一份 */
void pn_state_revs(pn_core_t *c, pn_m_revs_t *out);                           /* auth 应答用：各类数据的版本号 */
const pn_m_fw_t *pn_fw(pn_core_t *c);
/* 第几次开机，从 1 起，每次启动（含深睡醒来）加一，断电、清空都不归零。录音编号 r0-<它>-… 和 auth 应答用。init 里就能叫 */
#define PN_KV_BOOT_N "boot_n"                                                  /* 小数据里的键，清空时要在保留名单里 */
uint32_t pn_boot_id(pn_core_t *c);
const pn_m_net_t *pn_net(pn_core_t *c);                                       /* 背夹自己的 Wi-Fi，总是有值 */
int  pn_net_rows(pn_core_t *c, pn_row_vm_t *rows, int cap);                   /* 存着的和扫到的网络 → 列表行。网络页和控制中心共用 */

/* ==================== 设置（sys/pn_settings.c） ==================== */
const pn_m_settings_t *pn_set(pn_core_t *c);                                  /* 总是填满的，没有缺字段 */
const pn_m_call_cfg_t *pn_set_call(pn_core_t *c);
void pn_set_change(pn_core_t *c, const pn_m_settings_t *patch, const pn_m_call_cfg_t *call);   /* 在背夹上改：存盘、推给手机、发 PN_BUS_SETTINGS */
bool pn_is_night(pn_core_t *c);
bool pn_quiet(pn_core_t *c);                                                  /* 录音中、通话中、勿扰、夜间，任一 */

/* ==================== 日程和待办（agenda/pn_agenda.c） ====================
 * 这一节的时间都是 Unix 秒。pn_epoch() 是毫秒，要先除以 1000 */
const pn_m_event_t *pn_cal_find(pn_core_t *c, const char *id);
const pn_m_event_t *pn_cal_now(pn_core_t *c, int64_t at);                     /* 这个时刻正在开的会 */
const pn_m_event_t *pn_cal_next(pn_core_t *c, int64_t after);                 /* 之后第一件，不含全天的和取消了的 */
int  pn_cal_each(pn_core_t *c, int (*fn)(void *u, const pn_m_event_t *e), void *u);
uint32_t pn_cal_rev(pn_core_t *c);
uint32_t pn_todo_rev(pn_core_t *c);
const pn_m_todo_t *pn_todo_find(pn_core_t *c, const char *id);
int  pn_todo_add(pn_core_t *c, pn_m_todo_t *t);                               /* 补 id 和时间、存盘、推 todo_op */
int  pn_todo_set_done(pn_core_t *c, const char *id, bool done);
int  pn_todo_snooze(pn_core_t *c, const char *id, int64_t until);
int  pn_todo_delete(pn_core_t *c, const char *id);
/* 操作面板上开着的是哪条日程或待办，没开着返回 ""。用户说「把它推到明天九点」指的就是它（ai_begin 的 event_id、todo_id） */
const char *pn_agenda_open(pn_core_t *c);

/* ==================== 推送卡（home/pn_card.c） ==================== */
int  pn_card_count(pn_core_t *c);                                             /* 现在等着拍板的有几张 */
const pn_m_card_t *pn_card_top(pn_core_t *c);                                 /* 主页该显示哪张；没有返回 NULL */
const pn_m_card_t *pn_card_find(pn_core_t *c, const char *id);
int  pn_card_put(pn_core_t *c, const pn_m_card_t *card);                      /* 背夹自己生成的卡也走这里（待办提醒、没办完的话、存储快满） */
/* 返回 PN_E_STATE = 这件事不用再出卡了，不算错：同一个会手机已经出过入会卡，或者这件事今天拍过板（待办提醒换了 show_at 就算新的一次），或者正在清空；
 * PN_E_NOSPACE = 24 张都占着，过会儿再放。 */
void pn_card_drop(pn_core_t *c, const char *id);
int  pn_card_answer(pn_core_t *c, const char *id, uint8_t key /* PNE_CARD_KEY_xxx */, uint8_t via, const char *chip);
void pn_card_result(pn_core_t *c, const char *id, const char *text, bool counted);   /* 办完了：进「已处理」。counted = 算进今天替你办了几件 */
int  pn_card_done_today(pn_core_t *c);

/* ==================== 办事（agenda/pn_act.c） ==================== */
typedef struct {
    uint32_t no; char act_id[PN_S_ID], card_id[PN_S_ID], ref[PN_S_ID];
    uint8_t run, st;               /* PNE_RUN_xxx、PNE_ACT_ST_xxx */
    bool    waiting;               /* 手机还没回过话 */
    int64_t at;
    char    title[PN_S_HEAD], text[PN_S_LINE], err[PN_S_NAME];
} pn_act_t;
/* 请手机办一件事。没连着返回 PN_E_LINK（由调用方决定怎么说）；成功返回动作编号 > 0。 */
int  pn_act_do(pn_core_t *c, uint8_t run, const char *card_id, const char *ref, const char *arg, bool confirmed);
const pn_act_t *pn_act_get(pn_core_t *c, int no);
/* 按一个动作胶囊或按钮：会自己判断是在背夹上办（录音、名片、打开记录）还是请手机办 */
int  pn_act_run(pn_core_t *c, const pn_m_action_t *a, const char *ref);

/* ==================== 叫车、比价、名片（serve/） ==================== */
const pn_m_ride_t *pn_ride(pn_core_t *c);                                     /* 当前这一单；没有返回 NULL */
bool pn_ride_line(pn_core_t *c, char *head, size_t hcap, char *text, size_t tcap, uint8_t *tone);   /* 主页状态行；没有返回 false */
void pn_ride_open(pn_core_t *c, const char *card_id, const char *event_id);   /* 已经有单 = 看这一单；没有 = 请手机估价。card_id、event_id 可为 NULL */
/* 叫车弹层上现在选中的条件（ride.chips 的 key）。act 发 ride_ 开头的动作时放进 act_do.chips。返回几个；-1 = 弹层上没有条件，用卡上的 */
int  pn_ride_chips(pn_core_t *c, char out[PN_MAX_CHIPS][PN_S_SHORT]);
void pn_price_open(pn_core_t *c, const char *card_id, const char *event_id);  /* 有没过期的结果直接看，否则请手机查 */
void pn_badge_show(pn_core_t *c, bool on);
bool pn_badge_ready(pn_core_t *c);
uint32_t pn_badge_rev(pn_core_t *c);

/* ==================== 说话（serve/pn_ai.c）和对话（home/pn_home.c） ==================== */
bool pn_ai_busy(pn_core_t *c);                                                /* 在听、在想、结果卡还开着 */
void pn_ai_key(pn_core_t *c, pn_gesture_t g, uint32_t ms);                    /* keys 把 AI 键的四个手势交过来 */
void pn_ai_resume(pn_core_t *c, const char *card_id, bool yes);               /* card 把「没网时说的那句现在办吗」的回答交过来 */
/* 主页展开档里说话：不盖弹层，直接显示在对话里。voice 0 没有 1 在听 2 在想 */
void pn_talk_voice(pn_core_t *c, uint8_t voice, const char *heard);
void pn_talk_add(pn_core_t *c, uint8_t who, const char *head, const char *text, const pn_m_btn_t *link);
/* 放一段声音。source 是一个包源：每次要一包，返回字节数，0 = 没有更多，PN_E_AGAIN = 稍后 */
typedef int (*pn_pkt_src_t)(pn_core_t *c, void *arg, uint8_t *buf, size_t cap);
int  pn_play(pn_core_t *c, uint8_t kind /* PNE_PLAY_KIND_xxx */, pn_pkt_src_t src, void *arg);   /* 返回 play_id 或负数 */
void pn_play_stop(pn_core_t *c);
bool pn_playing(pn_core_t *c);

/* ==================== 电话（call/） ==================== */
bool pn_call_on(pn_core_t *c);                                                /* 有来电或在通话 */

/* ==================== 录音（rec/pn_rec.c） ==================== */
bool pn_rec_on(pn_core_t *c);
const char *pn_rec_id(pn_core_t *c);                                          /* 正在录的、停了还没收好尾的那场；没有返回 ""。问「这一场收好没有」就看它 */
uint32_t pn_rec_ms(pn_core_t *c);
int  pn_rec_start(pn_core_t *c, const char *title, const char *event_id, uint8_t via);
int  pn_rec_stop(pn_core_t *c, uint8_t why /* PNE_REC_END_xxx */);
int  pn_rec_mark(pn_core_t *c);
int  pn_rec_note(pn_core_t *c, uint32_t at_ms, uint32_t dur_ms, const char *text);    /* 会上的私人备注 */
bool pn_rec_idle(pn_core_t *c);                                               /* 停了而且文件都收好了。停了以后盘一直写不进去时也回真，好让 fsman 能拆下来重挂 */
void pn_rec_flush(pn_core_t *c);                                              /* 马上把手上的写进盘（左键快按到硬件断电时） */

/* ==================== 记录和录音盘（lib/） ==================== */
/* 录音目录：id 是 r261216-1430-7f3a → "rec/202612/r261216-1430-7f3a"；r0-… → "rec/000000/r0-…"。id 不合法返回 false */
bool pn_rec_dir(char out[PN_S_URL], const char *id);
/* 碰录音盘的唯一办法。排上以后保证 work 跑的时候盘是挂着的。返回：PN_OK；PN_E_UNSUPPORTED 没有盘；PN_E_STATE 坏了或交给电脑了；PN_E_AGAIN 忙
 * 排上了却挂不上盘时：work 不跑，done 照样叫一次。所以 arg 里的结果要先填成失败（例如 PN_E_IO），work 跑成了再改；
 * pn_new 给的是 0 = PN_OK，不先填就会把「没跑」当成「成了」。文件要在同一件活里开、里关，谁都不跨活留着（录音每写一次开关一次，传文件每读一块开关一次）：
 * 两件活之间 fsman 随时可能把盘拆下来重挂，有文件没关就拆不掉，卡也救不回来 */
int  pn_sd_job(pn_core_t *c, void (*work)(void *arg), void (*done)(void *arg), void *arg);
void pn_sd_fault(pn_core_t *c, int err);                                      /* 读写失败时报一声，fsman 决定重挂还是标坏 */
/* 加一条没有录音的记录：闪记、对话、通话摘要。r->id 为空时替你起 */
int  pn_lib_add(pn_core_t *c, pn_m_rec_t *r, const char *body);
int  pn_lib_put(pn_core_t *c, const pn_m_rec_t *r);                           /* rec 用：开始、结束、恢复、撤销后更新这一条；没有就加 */
int  pn_lib_seg(pn_core_t *c, const char *id, const pn_m_segment_t *s);       /* rec 用：封好一段。它推 rec_seg */
const pn_m_rec_t *pn_lib_find(pn_core_t *c, const char *id);
const pn_m_rec_t *pn_lib_last(pn_core_t *c, int kind /* -1 任意 */);
/* 三句话和待办。没有返回 NULL。指针到下次改动前有效 */
typedef struct { uint8_t n_lines; char lines[3][PN_S_LINE]; uint8_t n_todos; pn_m_mtodo_t todos[PN_MAX_MTODOS]; uint16_t pages; uint16_t n_utt; } pn_sum_t;   /* n_utt：全文一共几句，0 = 不知道 */
const pn_sum_t *pn_lib_sum(pn_core_t *c, const char *id);
int  pn_lib_todos_add(pn_core_t *c, const char *id);                          /* 会后待办全部转进待办，返回转了几条 */
const pn_m_fs_info_t *pn_fs(pn_core_t *c);                                    /* 录音盘概况，总是有值 */
bool pn_fs_can_rec(pn_core_t *c, char *why, size_t cap);

/* ==================== 自检和埋点（diag/） ==================== */
bool pn_diag_on(pn_core_t *c);
/* 打一个埋点。code = PN_T_xxx（pn_diag_gen.h 生成）。不许放内容：只有数字。 */
void pn_trace(pn_core_t *c, uint16_t code, bool ok, int32_t a, int32_t b);

/* ==================== 升级（ota/） ==================== */
bool pn_ota_on(pn_core_t *c);

/* ==================== 全部模块，按处理顺序 ==================== */
extern const pn_module_t
    pn_mod_store, pn_mod_conn, pn_mod_session, pn_mod_rpc, pn_mod_xfer, pn_mod_voice, pn_mod_lan,
    pn_mod_bind, pn_mod_wipe,
    pn_mod_power, pn_mod_screen, pn_mod_fx, pn_mod_keys, pn_mod_nav, pn_mod_confirm,
    pn_mod_settings, pn_mod_state, pn_mod_net, pn_mod_trace, pn_mod_diag, pn_mod_ota,
    pn_mod_fsman, pn_mod_reclib, pn_mod_rec, pn_mod_play,
    pn_mod_call, pn_mod_agenda, pn_mod_card, pn_mod_act, pn_mod_ride, pn_mod_price, pn_mod_badge, pn_mod_ai, pn_mod_home;

#ifdef __cplusplus
}
#endif
