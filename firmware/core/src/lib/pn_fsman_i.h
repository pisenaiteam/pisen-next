/*
 * pn_fsman_i.h —— fsman 自己的状态，pn_fsman.c 和 pn_fsman_page.c 共用。
 */
#pragma once
#include "pn_lib_i.h"

/* ---------- 门限 ---------- */
#define FS_MOUNT_TRY    3                              /* 挂不上时一共试几次（任务书）。平台每试一次自己还会断电重来 */
#define FS_IDLE_MS      10000                          /* 空闲多久卸载断电（docs/07 §8） */
#define FS_AUTO_KB      (100u * 1024)                  /* 空闲不到这么多就自动清（调研 03 §4.8） */
#define FS_AUTO_MORE_KB (20u * 1024)                   /* 一次多清这些，免得录一会儿又触发一遍。待样机定 */
#define FS_LOW_KB       (50u * 1024)                   /* 清完还不到这么多就出卡（调研 03 §4.8） */
#define FS_LOW_OFF_KB   (60u * 1024)                   /* 回到这么多才收卡，免得在线上来回跳 */
#define FS_KEEP_KB      (8u * 1024)                    /* 录音到这里自动存好，算「还能录多久」时先扣掉（调研 03 §4.8） */
#define FS_KB_PER_MIN   180                            /* 一分钟录音多少 KB：24 kbps（docs/07 §7） */
#define FS_MIN_REC_MIN  10                             /* 不到 10 分钟不让开始（docs/03 G02） */
#define FS_EXPORT_S     86400                          /* 导出的文件留 24 小时（调研 03 §4.8） */
#define FS_FAULT_WIN_MS 60000                          /* 多久以内的读写错误算「连着」 */
#define FS_FAULT_REMNT  3                              /* 连着错几次就断电重挂 */
#define FS_REMOUNT_MAX  3                              /* 十分钟里重挂到第几次就标坏 */
#define FS_REMOUNT_WIN  600000
#define FS_HUSH_MS      5000                           /* 叫停回放和传输后最多等多久 */
#define FS_USB_IDLE_S   600                            /* 电脑 10 分钟没读就收回（调研 03 §4.11）。平台来数，这里只写进提示 */
#define FS_CLEAN_MS     8000                           /* fs_clean 最多等多久就先应答：框架 10 秒会判超时 */
#define FS_FILES        32                             /* 导出、日志各列几个文件 */
#define FS_CAL_MS       86400000                       /* 每天校准一次占用 */

typedef enum { V_WAIT = 0 /* 刚开机，还没试挂 */, V_NONE /* 没有盘 */, V_OFF /* 好的，没通电 */, V_ON /* 挂着 */, V_USB /* 电脑用着 */, V_FAULT } fs_vst_t;
typedef enum { FX_NONE = 0, FX_FORMAT, FX_CHECK, FX_USB, FX_WIPE } fs_fx_t;                /* 要独占整个盘的事。这时 pn_sd_job 回 AGAIN */

typedef struct { char name[PN_S_NAME]; uint32_t bytes; int64_t at; } fs_file_t;
typedef struct fsman fsman_t;
typedef void (*fs_next_fn)(fsman_t *s, int r);

struct fsman {
    pn_core_t *c;
    fs_vst_t st; fs_fx_t fx;
    bool up;                                           /* 挂着没有。只有录音盘线程碰 */
    bool known;                                        /* 这台机器见过盘：以后挂不上算坏了，不算没有。存着 */
    bool mounted_once, awake, off;                     /* off：正在关机 */
    int  jobs, err, last_r;                            /* last_r：刚做完的那件活，挂盘或格式化的结果 */
    uint64_t total, free;                              /* 字节，最近一次量的 */
    pn_m_fs_info_t info, sent;
    uint32_t gen;

    int faults, remounts, retries; int64_t fault_at, remount_at, good_at;       /* good_at：上次从「没有、坏了」变成能用是什么时候 */
    bool remounting, want_cut; fs_step_t last_step; int64_t last_step_at;
    pn_timer_t t_idle, t_info, t_hush, t_retry, t_clean, t_off; int64_t cal_at;

    /* 独占的那件事 */
    struct { uint32_t op_id; pn_op_t op; bool fix, screen; int64_t until, t0; fs_next_fn next; int i, n, known, good, bad; char (*ids)[PN_S_ID]; int tries; } x;   /* ids 前 known 个在索引里，后面的是盘上多出来的 */

    /* 清理 */
    struct { bool on; uint32_t token; int n; uint32_t kb; } cl;

    /* 导出和日志 */
    struct { fs_file_t f[FS_FILES]; uint8_t n; uint32_t kb; } dir[2];                       /* 0 导出 1 日志 */
    bool listing, listed;

    /* FILES 页 */
    uint8_t kind; uint16_t from;                       /* 窗口从第几条开始 */
    char msg[PN_S_HEAD]; pn_timer_t t_msg;
    pn_m_card_t card;
};

fsman_t *fsm(pn_core_t *c);
int  fsm_submit(fsman_t *s, void (*work)(void *), void (*done)(void *), void *arg);         /* 不看状态，硬排一件 */
void fsm_calc(fsman_t *s);                             /* 重算 s->info */
void fsm_announce(fsman_t *s);                         /* 状态变了：重算、通知、推给手机 */
const char *fsm_guard(fsman_t *s);                     /* 现在不能动整个盘的原因（协议错误名），NULL = 能 */
const char *fsm_say(const char *wire);                 /* 换成屏上的话 */
int64_t fsm_secs(pn_core_t *c);                        /* 现在几点（秒），没对过时为 0 */
int  fsm_clean_calc(fsman_t *s, uint32_t *kb);         /* 会删几场的声音、几个过期导出，多少 KB */
void fsm_clean_start(fsman_t *s, uint32_t token);
void fsm_ask_format(fsman_t *s, uint32_t op_id, bool broken);
void fsm_ask_check(fsman_t *s, uint32_t op_id, bool fix);
void fsm_ask_usb(fsman_t *s, uint32_t op_id);
void fsm_usb_end(fsman_t *s);
int  fsm_list(fsman_t *s, uint32_t token, uint8_t kind, uint8_t limit, const char *cursor);  /* 去盘上列导出和日志；token 非 0 时列完应答 fs_list */
bool fsm_name_ok(const char *name);                    /* 导出、日志的文件名 */

/* pn_fsman_page.c */
void fsp_init(fsman_t *s);
void fsp_bus(fsman_t *s, const pn_bus_t *b);
bool fsp_intent(fsman_t *s, const pn_intent_t *in);
bool fsp_key(fsman_t *s, pn_gesture_t g);
void fsp_fill(fsman_t *s, pn_model_t *m, pn_page_t pg);
void fsp_msg(fsman_t *s, const char *text);            /* 页上短短提示一句 */
cJSON *fsp_list_rsp(fsman_t *s, uint8_t kind, uint8_t limit, const char *cursor, int *err);
