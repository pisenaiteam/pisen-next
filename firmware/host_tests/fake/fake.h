/*
 * fake.h —— 宿主测试用的假平台和假服务。
 *
 *   fake_t *f = fake_new(NULL);
 *   fake_boot(f, PN_BOOT_POWER_ON);          // 建核心、投开机事件、把能做的做完
 *   fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL);
 *   fake_run(f, 5000);                        // 虚拟时间走 5 秒：定时器、工作线程、麦克风、播放都跟着走
 *   CHECK_STR(pn_core_model(f->c)->agenda.empty, "…");
 *   fake_free(f);                             // 有违规（在错的线程里调接口、访问没挂载的盘…）会算失败
 *
 * 时间是虚拟的，测试之间互不影响，同样的输入永远得到同样的结果。
 * 还没写好的模块由 stubs.c 里的弱符号顶着；写好的模块编进来后自动盖掉它们。
 */
#pragma once
#include "pn_internal.h"
#include "pn_test.h"

typedef struct fake fake_t;

/* ==================== 文件系统 ==================== */
typedef enum { FK_MOUNT = 0, FK_UNMOUNT, FK_OPEN, FK_READ, FK_WRITE, FK_SYNC, FK_CLOSE, FK_RENAME, FK_UNLINK, FK_LIST, FK_MKDIR, FK_STAT, FK_FORMAT, FK_OPS } fake_fop_t;
typedef enum {
    FAKE_CUT_SYNCED = 0,    /* 没同步的全丢；没同步过的新文件不存在 */
    FAKE_CUT_TORN,          /* 没同步的部分留下一半，再补 37 字节垃圾；新文件存在但可能是空的 */
} fake_cut_t;
/* 从现在起第 skip+1 次起的 count 次 op 失败。silent = 报成功但内容没写进去（IDF 6.1.0 的 SD 驱动就会这样） */
void fake_fs_fail(fake_t *f, pn_vol_t v, fake_fop_t op, int skip, int count, int err, bool silent);
void fake_fs_put(fake_t *f, pn_vol_t v, const char *path, const void *buf, size_t n);      /* 直接放一个文件 */
const uint8_t *fake_fs_get(fake_t *f, pn_vol_t v, const char *path, size_t *n);            /* 直接看一个文件；没有返回 NULL */
bool fake_fs_has(fake_t *f, pn_vol_t v, const char *path);
int  fake_fs_count(fake_t *f, pn_vol_t v, const char *dir);                                /* 这个目录下有几项 */
void fake_fs_ls(fake_t *f, pn_vol_t v);                                                    /* 打印，调试用 */
void fake_fs_rm_all(fake_t *f, pn_vol_t v);

/* ==================== 假服务：模块没写好之前，别人怎么配合 ==================== */
typedef struct { cJSON *body; int flags; pn_push_cb_t cb; void *arg; bool done; } fake_push_t;
typedef struct {
    /* 可以随便改的状态 */
    bool linked, usb, bound, quiet, night, no_popup, rec_on, call_on, ai_busy, badge_ready, ext_power, diag_on, ota_on, playing, rec_idle, wiping;
    int  platform, batt, room;
    char rec_id[PN_S_ID]; uint32_t rec_ms; bool rec_tail;                       /* rec_tail：停了，可盘一直写不进去，还没收好尾。这时 rec_idle 是真的，pn_rec_id 仍说是这一场 */
    pn_m_settings_t set; pn_m_call_cfg_t call;                   /* 默认值见 stubs.c，改了要自己发 PN_BUS_SETTINGS */
    pn_ident_t ident;
    pn_m_fs_info_t fs;
    pn_screen_t screen;
    pn_m_event_t ev[16]; int n_ev;                               /* pn_cal_* 从这里找 */
    pn_m_todo_t todo[16]; int n_todo;
    pn_m_card_t card[24]; int n_card;                            /* pn_card_put 放到这里 */
    pn_m_rec_t rec[16]; int n_rec;                               /* pn_lib_add 放到这里 */
    pn_act_t act[32]; int n_act;                                 /* pn_act_do 记到这里，编号 = 下标 + 1 */
    bool act_confirmed[32]; char act_arg[32][PN_S_HEAD];
    pn_m_ride_t ride; bool has_ride;

    /* 记下来的调用 */
    fake_push_t push[512]; int n_push;
    struct { uint8_t who; char head[PN_S_HEAD], text[PN_S_BODY], link[PN_S_SHORT]; } talk[64]; int n_talk;
    struct { uint16_t code; bool ok; int32_t a, b; } trace[1024]; int n_trace;
    struct { char id[PN_S_ID], text[PN_S_HEAD]; bool counted; } result[32]; int n_result;
    struct { char id[PN_S_ID]; uint8_t key, via; char chip[PN_S_SHORT]; } answer[32]; int n_answer;
    struct { uint8_t kind; } play[32]; int n_play; pn_pkt_src_t play_src; void *play_arg;
    int  fx[PN_HAP_COUNT]; pn_haptic_t last_fx;
    pn_led_mode_t led[PN_LED_COUNT];
    pn_confirm_t confirm; bool confirm_on; char confirm_title[PN_S_HEAD], confirm_body[PN_S_BODY], confirm_yes[PN_S_SHORT];
    int  n_wake, n_keep_on, n_no_sleep, n_activity, n_marks, n_rec_start, n_rec_stop, n_off; pn_off_why_t off_why; uint8_t rec_why;
    int  n_reboot, n_wipe, n_kick;
    char last_rec_title[PN_S_TITLE], last_rec_event[PN_S_ID];
    struct { uint8_t conn; size_t n; uint8_t d[600]; } bulk[64]; int n_bulk;       /* pn_bulk_send */
    pn_bulk_rx_fn bulk_rx[2]; pn_bulk_room_fn bulk_room[2]; void *bulk_rx_arg[2], *bulk_room_arg[2];   /* 0 语音 1 文件 */
    struct { bool on, sent; int64_t t0; char req[PN_S_ID]; } voice[4]; int n_voice_open, n_voice_end, n_voice_save, n_voice_replay; bool voice_cancelled; char voice_path[PN_S_URL];
    int voice_fail, voice_save_err, voice_replay_err;                              /* 非 0：开麦失败；存、补发的 done 带着它回来 */
    bool voice_async; pn_voice_done_fn voice_done; void *voice_arg;                /* voice_async：存、补发不马上回，由测试自己调 fake_voice_done */
    struct { uint32_t at, dur; char text[PN_S_LINE]; } note[16]; int n_note, note_err;      /* pn_rec_note；note_err 非 0：不记，直接返回它 */
    char talk_heard[PN_S_BODY], agenda_open[PN_S_ID];                              /* pn_talk_voice 给的字；pn_agenda_open 返回什么 */
    char lib_body[PN_S_BODY];                                                      /* 最近一次 pn_lib_add 的正文 */
    pn_xfer_res_fn xfer_fn[8]; void *xfer_st[8]; bool xfer_busy; int n_xfer_stop, n_send_mem; uint32_t send_mem_size;
    struct { bool on; uint32_t size, off, committed; pn_xfer_sink_fn sink; pn_xfer_gone_fn gone; void *arg; } recv;   /* pn_xfer_recv */
    int  n_settling, n_state_dirty, n_sd_fault, n_rec_flush, n_todos_add, n_ai_key, n_ai_resume, n_notice; pn_gesture_t last_ai_key; bool ai_resume_yes, notice_on, onboarding; uint8_t talk_voice;
    int  n_ride_open, n_price_open, n_pair_done, n_fast; char open_card[PN_S_ID], open_event[PN_S_ID];
    pn_notice_t notice; char notice_title[PN_S_HEAD], notice_body[PN_S_BODY];
    struct { char id[PN_S_ID]; pn_m_segment_t s; } seg[64]; int n_seg;              /* pn_lib_seg */
    pn_sum_t sum; bool has_sum;                                                     /* pn_lib_sum */
    pn_m_net_t net; pn_m_fw_t fw; uint32_t cal_rev, todo_rev, badge_rev;

    /* 操作表 */
    struct { pn_rpc_fn fn; void *st; } op[PN_OP__N];
    struct { uint32_t token; bool used, done; int err; cJSON *rsp; } later[16]; uint32_t next_token;

    /* 页面栈 */
    struct { pn_page_t p; char arg[PN_S_NAME]; } nav[16]; int n_nav;
    pn_sheet_t sheet;
} fake_sv_t;

/* 像手机一样调一个操作（只在用假 rpc 时有效）。返回 data（调用方 cJSON_Delete），可能是 NULL。
 * err 收到「ok」或错误名，例如「bad_field:limit」。会顺带把相关的活做完。 */
cJSON *fake_rpc(fake_t *f, const char *op, const char *json, const char **err);
#define RPC_OK(f, op, json) do { const char *e_; cJSON *r_ = fake_rpc((f), (op), (json), &e_); CHECK_STR(e_, "ok"); cJSON_Delete(r_); } while (0)
#define RPC_ERR(f, op, json, want) do { const char *e_; cJSON *r_ = fake_rpc((f), (op), (json), &e_); CHECK_STR(e_, want); cJSON_Delete(r_); } while (0)
/* 第 nth 条（从 0 数）某类型的推送；没有返回 NULL。负数从后往前数，-1 = 最后一条 */
const cJSON *fake_push(fake_t *f, const char *type, int nth);
int  fake_push_n(fake_t *f, const char *type);
void fake_push_ack(fake_t *f, const char *type, int nth, int err);    /* 手机确认了（0）或没确认 */
void fake_push_clear(fake_t *f);
int  fake_trace_n(fake_t *f, uint16_t code);
void fake_bulk_in(fake_t *f, uint8_t magic, const pn_fhdr_t *h, const void *body, uint16_t n);   /* 手机发来一帧语音或文件 */
void fake_bulk_room(fake_t *f, int n);                                /* 大数据通道又能放 n 帧了 */
int  fake_xfer_path(fake_t *f, uint8_t src, const char *id, const char *file, pn_xfer_file_t *out);   /* 问登记过的人：这个文件在哪 */
int  fake_recv(fake_t *f, const uint8_t *d, uint16_t n);              /* 手机发来一块文件（pn_xfer_recv 开着时） */
void fake_recv_gone(fake_t *f, int err);
void fake_answer(fake_t *f, bool yes);                                /* 回答 pn_confirm */
void fake_voice_done(fake_t *f, int err);                             /* voice_async 时：存完了或补发完了 */

/* ==================== 假平台 ==================== */
typedef struct { uint8_t conn, chan; uint16_t n; uint8_t *d; } fake_tx_t;
typedef struct { void (*work)(void *); void (*done)(void *); void *arg; } fake_job_t;
typedef struct fnode fnode_t;

struct fake {
    pn_port_t port;
    pn_core_cfg_t cfg;
    pn_core_t *c;
    int64_t now;                        /* 开机后的毫秒。重启会归零 */
    int64_t epoch; bool epoch_ok;       /* 现在的 Unix 毫秒（跟着 now 走）。默认 2026-11-26 周四 14:05:00 +08:00 */
    uint64_t seed;                      /* 随机数种子，固定 */
    int cur_lane;                       /* 正在哪条工作线程里，-1 = 核心 */
    bool kicked;

    /* 工作线程 */
    struct { fake_job_t q[64]; int h, t; bool hold; int again; } lane[PN_LANE_COUNT];   /* hold：卡住不做；again：接下来几次派活返回 PN_E_AGAIN */

    /* 文件 */
    fnode_t *nodes; bool mounted[PN_VOL_COUNT]; uint64_t cap[PN_VOL_COUNT];
    struct { pn_vol_t v; fake_fop_t op; int skip, count, err; bool silent; } fault[8];
    int fs_ops[FK_OPS]; int open_files;

    /* 小数据 */
    struct { char k[16]; uint8_t d[512]; size_t n; } kv[64]; int n_kv; int kv_fail;

    /* 无线 */
    fake_tx_t tx[4096]; int n_tx;                       /* 发出去的帧，按顺序 */
    void (*on_tx)(fake_t *f, void *u, uint8_t conn, uint8_t chan, const uint8_t *d, size_t n); void *on_tx_u;   /* 接一台假手机 */
    int  room;                                          /* 还能放几帧；默认 1000000 = 不限 */
    char cache[4][2][600];                              /* [conn][0 dev_info 1 bind_state] */
    pn_adv_t adv; uint8_t adv_flags; uint8_t adv_tail[2]; char adv_name[32];
    bool pair_open; uint8_t pair_conn; int n_bond_clear, n_addr_rotate; bool numcmp_ok; int n_numcmp, n_close; uint8_t last_close;
    uint8_t numcmp_conn, bond_keep[16];                 /* 比对结果是给哪条连接的；第 n 次清配对时留着谁（下标 = 次数 % 16，0xFF 全清） */
    pn_profile_t profile[4];
    bool ancs_on; struct { uint32_t uid; uint16_t mask; } ancs_get[16]; int n_ancs_get; struct { uint32_t uid; bool yes; } ancs_act[16]; int n_ancs_act;
    int64_t alarm[8];
    int n_wifi_scan; char wifi_ssid[33], wifi_psk[65]; bool wifi_hidden; int n_wifi_join, n_wifi_leave; bool lan_on; uint16_t lan_ttl;
    int batt_sent;

    /* 声音。mic_auto：开着麦时每 60 ms 自动来一包 */
    struct { pn_opus_sink_t fn; void *u; bool on; int64_t t0; uint32_t n; } mic[4]; bool mic_auto; int mic_db; int mic_fail;
    struct { bool on, eof; uint8_t id; int pkts; int64_t drained; int lost; } play; int play_fail, vol, n_tone;       /* play.lost：补了几包（feed 的 n = 0） */

    /* 整机 */
    pn_screen_t screen; uint8_t bri; int hap[PN_HAP_COUNT]; pn_haptic_t last_hap; pn_led_mode_t led[PN_LED_COUNT]; bool key[PN_KEY_COUNT];
    int off; pn_off_why_t off_why; int reboots; char reboot_why[32]; pn_sleep_t sleep; int64_t wake_at;
    char nfc[256]; bool usb_drive, usb_attached; int nfc_fail, n_nfc; int n_shipped; bool shipped_fail;       /* n_nfc：写过几次标签（失败的也算） */

    /* 网络请求、升级、自检：不设就用默认 */
    int (*http)(fake_t *f, const pn_http_req_t *q, pn_http_rsp_t *r); int n_http; char http_url[1100]; size_t http_body;
    struct { int target; uint32_t size, got; void *h; bool begun, fin, applied, confirmed, trial; int fail_write; } ota;
    int (*diag)(fake_t *f, const char *id, pn_diag_raw_t *out); int n_diag; pn_crash_t crash; bool has_crash; int n_tap; uint16_t tap[5];

    int n_err; char last_err[200];                      /* 错误级日志 */
    int violations;
    fake_sv_t sv;
    void *user;                                         /* 测试自己用 */
    double step_ms_max;                                 /* 最久的一次 pn_core_step 占了多少毫秒处理器时间（别的程序抢走的不算）。带内存检查会慢几倍；测试自己清零 */
};

fake_t *fake_new(const pn_core_cfg_t *cfg /* NULL = 默认 */);
void fake_boot(fake_t *f, pn_boot_why_t why);
void fake_reboot(fake_t *f);                            /* 正常重启：做完所有活再重来。文件、小数据留着 */
void fake_power_cut(fake_t *f, fake_cut_t how);         /* 断电再上电：没做完的活直接丢 */
void fake_free(fake_t *f);
int64_t fake_settle(fake_t *f);                         /* 不走时间，把能做的都做完。返回核心要的下次醒来时刻 */
void fake_run(fake_t *f, int64_t ms);
void fake_ev(fake_t *f, pn_ev_t ev);                    /* 投事件并 settle */
void fake_in(fake_t *f, pn_intent_type_t type, int32_t a, int32_t b, const char *s);
void fake_key(fake_t *f, pn_key_t k, bool down);        /* 原始按键（要用真的 pn_keys） */
void fake_press(fake_t *f, pn_key_t k, int64_t ms);     /* 按住 ms 再松开 */
bool fake_gesture(fake_t *f, pn_gesture_t g, uint32_t ms);   /* 直接给手势（不经 pn_keys）。返回有没有人接 */
void fake_time(fake_t *f, int y, int mon, int d, int h, int min);    /* 改当地时间并投 PN_EV_TIME */
void fake_cap(fake_t *f, pn_cap_t cap, bool on);
void fake_caps_all(fake_t *f);                          /* 有什么算什么：全部能力打开 */
size_t fake_pkt(uint32_t seq, int use, uint8_t out[256]);    /* 自动麦克风的第 seq 包长什么样，用来核对内容 */
cJSON *fake_dump(fake_t *f);                            /* 当前画面（pn_core_dump）。调用方 cJSON_Delete */
const pn_model_t *fake_m(fake_t *f);
fake_t *fake_of(pn_core_t *c);
void fake_bad(fake_t *f, const char *fmt, ...) __attribute__((format(printf, 2, 3)));      /* 记一次违规 */
void fake_fs_cut(fake_t *f, fake_cut_t how);
extern const pn_fs_port_t fake_fs_port;
void fake_sv_init(fake_t *f);
