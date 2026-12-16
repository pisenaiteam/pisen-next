/*
 * pn_lib_i.h —— 记录和录音盘（lib/）内部。只有这个目录和它的测试包含。
 *
 *   pn_fsman.c        录音盘的状态机、pn_sd_job、空间和清理、连电脑、格式化、修复、清空
 *   pn_fsman_page.c   STORAGE、FILES 两页和 fs_* 操作
 *   pn_reclib.c       最多 500 条的索引（片内闪存）、公开的 pn_lib_* 函数、rec_* 操作
 *   pn_reclib_sd.c    录音盘上的记录：扫描、段表、标记、元数据、三句话、全文；善后队列
 *   pn_reclib_page.c  RECORDS、RECORD、TEXT 三页
 *   pn_upload.c       用背夹自己的 Wi-Fi 直传一段
 *   pn_ogg_read.c     从 Ogg 里取 Opus 包
 *   pn_play.c         喇叭：手机发来的声音、本机录音回放
 *
 * 名字带 w_ 的函数在录音盘线程里跑，只碰传进来的参数。
 */
#pragma once
#include "../pn_internal.h"
#include "pn_diag_gen.h"

/* ==================== 容量和门限 ==================== */
#define LIB_SHARD       20                             /* 索引一个文件放几条：一次写盘只拷、只编这么多，核心线程不到 1 ms */
#define LIB_SHARDS      (PN_MAX_RECS / LIB_SHARD)
#define LIB_SUMS        100                            /* 片内留最近多少场的三句话（调研 03 §4.4），更早的从录音盘读 */
#define LIB_SUM_SHARD   10
#define LIB_SUM_SHARDS  (LIB_SUMS / LIB_SUM_SHARD)
#define LIB_SUM_TMP     4                              /* 从录音盘临时读回来的放这里，不写片内 */
#define LIB_WHO         8                              /* 最多几个说话人有名字（协议 minutes_put.spks） */
#define LIB_SEGS        512                            /* 一场最多几段。上限 4 小时 = 240 段，撤销续录、断电恢复会多出几段短的 */
#define LIB_SEG_MAX     (512u * 1024)                  /* 一段最大多少字节（任务书；60 秒 24 kbps 约 180 KB） */
#define LIB_CLUSTER_KB  16                             /* 录音盘一簇，再小的文件也占这么多（plat_store 的 SD_CLUSTER） */
#define LIB_TEXT_ROWS   12                             /* 全文一页几句（协议 text_put.items） */
#define LIB_PAGES_MAX   999                            /* 全文最多几页：文件名 text_NNN */
#define LIB_TRASH_S     (7 * 86400)                    /* 回收站留 7 天（docs/07 §8） */
#define LIB_JSON_MAX    7800                           /* 应答整条不超过 8192，留给外层和转义 */

/* 清空时擦掉一页的画面数据，版本号留着 */
#define LIB_BLANK(vm) do { uint32_t rev_ = (vm)->rev; memset((vm), 0, sizeof *(vm)); (vm)->rev = rev_; } while (0)

/* ==================== 一条记录 ==================== */
enum {                                                 /* 记录上的标志：录音盘上还欠着没办的事。写进索引，断电、忙、交给电脑之后都能接着办 */
    LF_TRASH   = 1 << 0,                               /* 目录要移进回收站 */
    LF_UNTRASH = 1 << 1,                               /* 目录要拿回来 */
    LF_PURGE   = 1 << 2,                               /* 要彻底删：先把这个标志写进闪存，再删目录，最后才删这一条，断在哪一步都能接着删 */
    LF_NOAUDIO = 1 << 3,                               /* 只删声音，文字留着。同样先写标志再动手 */
    LF_META    = 1 << 4,                               /* 盘上的元数据比索引旧 */
    LF_SUM     = 1 << 5,                               /* 盘上的三句话比片内旧 */
    LF_RENAMED = 1 << 6,                               /* 改过名：标题以索引为准，不听盘上的 */
    LF_TODO    = 1 << 7,                               /* 整条转成过待办（闪记、通话），不重复加 */
    LF_TWICE   = 1 << 8,                               /* 盘上有两个名字指着它（挪到一半断过电），删的时候要一起删 */
    LF_OWED    = LF_TRASH | LF_UNTRASH | LF_PURGE | LF_NOAUDIO | LF_META | LF_SUM,
};
typedef struct {
    pn_m_rec_t r;                                      /* r.id 空 = 空槽 */
    char     body[PN_S_BODY];                          /* 闪记、对话、通话的正文。只存在片内 */
    int64_t  key;                                      /* 排序用，秒；见 lib_key */
    int64_t  born;                                     /* 没对过时的时候建的：建的时刻（pn_now），对时后补出时间。不存 */
    int64_t  del;                                      /* 在回收站里：目录名开头那个数（秒；没对过时是 1）。0 = 没删 */
    int64_t  exp;                                      /* 回收站哪天清掉（秒）。0 = 还不知道现在几点 */
    uint32_t akb, tkb;                                 /* 声音、文字在录音盘上各占多少 KB */
    uint32_t mrev;                                     /* 三句话和全文是第几版 */
    uint16_t pages, n_utt, flags;
    uint8_t  pct;                                      /* 手机处理到百分之几。不存 */
    uint16_t chg;                                      /* 改一次加一，看写盘的时候有没有又变。不存 */
    uint64_t ack[LIB_SEGS / 64];                       /* 手机确认收到的段 */
} lib_rec_t;

typedef struct { char id[PN_S_ID]; uint32_t rev; int64_t used; pn_sum_t s; char who[LIB_WHO][PN_S_NAME]; } lib_sum_t;
typedef struct { char id[PN_S_ID]; int64_t used; uint16_t n; pn_m_segment_t s[LIB_SEGS]; } lib_segs_t;                  /* s[i].n = i + 1；bytes 0 = 这一段没有 */
typedef struct { uint16_t page, pages; uint32_t rev; uint8_t n; pn_m_utt_t u[LIB_TEXT_ROWS]; } lib_text_t;

static inline bool lib_acked(const lib_rec_t *e, int seg) { return seg >= 1 && seg <= LIB_SEGS && (e->ack[(seg - 1) / 64] >> ((seg - 1) % 64) & 1); }
static inline bool lib_on_sd(const lib_rec_t *e) { return e->r.id[0] == 'r'; }                                        /* 只有听记在录音盘上有目录 */
bool lib_has_audio(const lib_rec_t *e);                                                                                /* 声音还在背夹上 */
bool lib_phone_has(const lib_rec_t *e);                                                                                /* 每一段手机都确认过 */

/* ==================== fsman 给同目录的人 ==================== */
typedef enum { FS_OP_OPEN = 1, FS_OP_READ, FS_OP_WRITE, FS_OP_SYNC, FS_OP_RENAME, FS_OP_DEL } fs_step_t;               /* 埋点 STORE_ERR 的 b */
void fsm_fault(pn_core_t *c, int err, fs_step_t step);
bool fsm_ok(pn_core_t *c);                             /* 有盘而且是好的（不一定通着电） */
int  fsm_why(pn_core_t *c);                            /* 现在碰不了盘的原因：PN_OK、PN_E_UNSUPPORTED、PN_E_STATE、PN_E_AGAIN */
const char *fsm_wire(pn_core_t *c);                    /* 同上，换成协议里的错误名：no_media 或 busy */
bool fsm_in_use(pn_core_t *c);                         /* 正在录、正在传：别断电，别派不急的活去抢盘 */
void fsm_usage(pn_core_t *c);                          /* 记录占的地方变了：稍后重算一遍数字 */
void fsm_dirs(pn_core_t *c);                           /* 把导出、日志两个目录重新看一遍 */
void fsm_lib_idle(pn_core_t *c);                       /* 善后队列空了：清理可以收尾 */
bool fsm_tight(pn_core_t *c);                          /* 空间到了该自动清的程度，而且用户没关掉自动清理 */

/* ==================== reclib 给同目录的人 ==================== */
typedef struct {
    uint32_t rec, text, trash, ack;                    /* KB。rec 含 ack；ack = 手机已经有、可以清的声音 */
    uint16_t n_rec, n_memo, n_call, n_trash, n_ack, unsynced;
} lib_use_t;
void lib_use(pn_core_t *c, lib_use_t *u);
const lib_rec_t *lib_get(pn_core_t *c, const char *id);                          /* 含回收站里的 */
int  lib_walk(pn_core_t *c, int from, bool trash, int kind_mask, const lib_rec_t **out);   /* 从第 from 个往后找一条（从新到旧），返回它的下一个位置，没有了返回 -1 */
int  lib_delete(pn_core_t *c, const char *id, bool hard);                        /* 进回收站，或者彻底删。PN_E_STATE = 正在录 */
int  lib_restore(pn_core_t *c, const char *id);
int  lib_drop_audio(pn_core_t *c, bool all, uint32_t need_kb, uint32_t *kb);     /* 删手机已经有的声音，从旧到新，凑够 need_kb 为止（all = 全删）。返回几场 */
int  lib_empty_trash(pn_core_t *c, bool all, uint32_t need_kb, uint32_t *kb);    /* 清最近删除，从最早删的起，同上 */
bool lib_full(pn_core_t *c);                                                     /* 500 条全是手机还没有的录音，腾不出位置 */
int  lib_owed(pn_core_t *c, uint16_t flags);                                     /* 还有几条带着这些标志 */
void lib_disk_up(pn_core_t *c);                                                  /* 盘第一次能用了，或者换了一次内容：扫一遍、把欠着的办掉 */
void lib_disk_free(pn_core_t *c);                                                /* 盘空出来了：接着办欠着的 */
void lib_disk_blank(pn_core_t *c);                                               /* 刚格式化过：声音都没了 */
int  lib_ids(pn_core_t *c, char (**ids)[PN_S_ID]);                               /* 修复用：没删的听记的编号，用完 pn_del */
/* 修复用：盘上有、索引里没有的录音目录。new 在核心线程建；w_orphans 在录音盘线程跑；take 在核心线程把编号接到 ids 后面并释放，返回一共几个，负数 = 读写错误 */
void *lib_orphans_new(pn_core_t *c);
void w_orphans(void *o);
int  lib_orphans_take(pn_core_t *c, void *o, char (**ids)[PN_S_ID], int n);
void lib_note(pn_core_t *c, const char *text);                                   /* 记录页上方短短提示一句，几秒后消失 */
bool lib_path(char out[PN_S_URL], const lib_rec_t *e);                           /* 它现在在录音盘的哪个目录：rec/… 或 trash/… */
const char *lib_title(pn_core_t *c, const lib_rec_t *e, char *buf, size_t cap);  /* 没名字时替它说一个 */

/* 修复一场录音（录音盘线程）。返回修好几处，负数 = 读写错误；*left 加上没修好的 */
int  w_repair(const pn_port_t *p, const char *dir, const char *id, bool fix, int *left);

/* ==================== play 给同目录的人 ==================== */
typedef struct { bool on, paused, loading; char id[PN_S_ID]; uint32_t pos_ms, dur_ms; } play_rec_t;
int  play_rec(pn_core_t *c, const char *id, uint32_t pos_ms);                    /* 放一场录音。PN_E_xxx：现在不能出声，why 见 play_why */
void play_rec_pause(pn_core_t *c);                                               /* 停下来，记住位置 */
void play_rec_drop(pn_core_t *c, const char *id);                                /* 这场不放了（删了、离开了）。id NULL = 不管哪场 */
void play_rec_get(pn_core_t *c, play_rec_t *out);
const char *play_why(pn_core_t *c);                                              /* 现在为什么不能放，NULL = 能放 */

/* 读一整段录音（录音盘线程）。返回的内存用 port->free */
int  w_read_seg(const pn_port_t *p, const char *dir, int seg, uint8_t **buf, uint32_t *n);
/* 段表（录音盘线程）：读 index.jsonl；缺的行 fix 时按段文件现算补上。want = 一共该有几段 */
int  w_read_segs(const pn_port_t *p, const char *dir, int want, bool fix, lib_segs_t *t);
/* 段表给 play 用：在内存里就返回，没有就去读，读好后发 PN_BUS_REC_CHANGED */
const lib_segs_t *lib_segs(pn_core_t *c, const char *id);
bool lib_segs_busy(pn_core_t *c, const char *id);                                 /* 正在读 */

/* ==================== Ogg Opus（pn_ogg_read.c） ==================== */
typedef struct { const uint8_t *d; uint32_t n, at; uint16_t seg_i, seg_n; uint32_t body; bool bad; const uint8_t *lace; uint32_t serial; bool begun; } ogg_rd_t;
void ogg_open(ogg_rd_t *o, const void *d, uint32_t n);
/* 取下一个声音包（跳过 OpusHead、OpusTags 和空包）。返回长度，0 = 没有了。包跨段时拷进 buf；cap 放不下的包跳过 */
int  ogg_next(ogg_rd_t *o, uint8_t *buf, uint32_t cap);
uint32_t ogg_pkt_ms(const uint8_t *p, int n);          /* 一个 Opus 包多长（看 TOC 字节），毫秒 */
