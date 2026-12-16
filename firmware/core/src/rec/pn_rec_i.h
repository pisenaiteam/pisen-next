/*
 * pn_rec_i.h —— 录音模块内部。只有这个目录和它的测试包含。
 *
 *   pn_rec.c       收音、开、停、标记、备注、字幕、操作；公开的 pn_rec_* 函数
 *   pn_rec_save.c  封页、写盘、封口、收尾
 *   pn_rec_fix.c   断电以后把没封口的救回来
 *   pn_rec_ui.c    MEET、REC、MINUTES 三页
 *   pn_rec_ogg.c   Ogg Opus 封装（纯函数）
 *
 * 一场录音（rec_take_t）：在录 → 停了，收尾（写完、封口、元数据写成 saved，再交给 reclib）→ 文件都好了。
 * 停了 5 秒内能撤销：同一场接着录，开新的一段，留一个 gap 标记。
 *
 * 时间一律按声音算：一包 60 毫秒，第几包就是第几个 60 毫秒。中间停过的不占时间，所以段和段首尾相接，
 * 标记的毫秒数就是播放器里的位置。
 *
 * 名字带 w_ 的函数在录音盘线程里跑，只碰传进来的参数。每件活自己开关文件，活和活之间没有开着的文件。
 *
 * FAT 的改名是先写新名字、再擦旧名字（ff.c 的 f_rename 自己标了这个危险区），断在中间两个名字会指着同一份内容，
 * 删掉哪个都会毁了另一个。所以同一段的 .opus 已经好了，旁边还有别的名字时一律不删，等整场删掉时一起走
 * （pn_reclib_sd.c 的 w_drop_audio、w_move 也是这样处理的）。
 */
#pragma once
#include "../pn_internal.h"
#include "pn_diag_gen.h"
#include "pn_rec_ogg.h"

/* ==================== 节奏和门限 ==================== */
#define REC_PUMP_MS      200                           /* 多久从环里取一次（docs/07 §7） */
#define REC_PAGE_PKTS    17                            /* 一页 1.02 秒（docs/01 D10：一秒一页） */
#define REC_SYNC_PKTS    (2 * REC_PAGE_PKTS)           /* 攒够两页写一次、同步一次：2.04 秒（docs/01 D10）。加上手上没成页的和取包的间隔，断电最多丢约 2.5 秒 */
#define REC_SEG_PKTS     (PN_LIM_REC_SEG_MS / PN_LIM_OPUS_FRAME_MS)      /* 60 秒换一段 */
#define REC_LIMIT_PKTS   (PN_LIM_REC_LIMIT_MS / PN_LIM_OPUS_FRAME_MS)    /* 4 小时换一场（docs/03 G15） */
#define REC_PAGE_BYTES   8192                          /* 一页正文最多多少。24 kbps 时约 3 KB；真超了提前换页，不丢包 */
#define REC_RING_BYTES   65536                         /* 采集线程到核心线程，约 20 秒：核心再忙也到不了 */
#define REC_HOLD_PKTS    (80000 / PN_LIM_OPUS_FRAME_MS)                  /* 盘写不进去时内存里最多攒 80 秒（任务书），约 250 KB。再多就停下并说明 */
#define REC_SLOW_PKTS    (8000 / PN_LIM_OPUS_FRAME_MS) /* 攒到 8 秒还没写进去，页上说一声。待样机定 */
#define REC_MIN_PKTS     (3000 / PN_LIM_OPUS_FRAME_MS) /* 不到 3 秒不存（调研 01 §3.2） */
#define REC_UNDO_MS      5000                          /* 「撤销 · 继续录」（docs/07 §7） */
#define REC_LATE_MS      60000                         /* 停了以后这么久内还收备注：说完一句要等手机转成字。待样机定 */
#define REC_ARM_MS       3100                          /* 按下左键先攒着；满 3 秒松手算取消（调研 03 §3.2），再宽 100 毫秒 */
#define REC_ARM_UP_MS    100                           /* 松手后没人说开始，就丢掉关麦 */
#define REC_DEAF_MS      3000                          /* 这么久没有一包声音，把麦关了重开一次，再没有就停。待样机定 */
#define REC_FLUSH_MS     5000                          /* 左键快按到硬件断电（按满 6–9 秒）：这段时间里每次取包都写盘 */
#define REC_MARKS_MAX    500                           /* 一场最多存多少标记和备注，再按只振不记（调研 03 §3.5） */
#define REC_KEEP_KB      (8u * 1024)                   /* 剩到这么多就自动存好结束（调研 03 §4.8） */
#define REC_KB_PER_MIN   180                           /* 24 kbps（docs/07 §7） */
#define REC_WARN_MIN     15                            /* 只剩这么多分钟时提醒（docs/03 G15） */
#define REC_BATT_MIN     5                             /* 低于它不让开始（docs/07 §7） */
#define REC_BATT_CAP     10                            /* 录着时低于它关字幕（docs/03 G16），回到 +2 再开 */
#define REC_BATT_STOP    3                             /* 到它先存好（docs/03 G16） */
#define REC_RETRY_MS     200                           /* 写失败后先很快地重试两次 */
#define REC_RETRY2_MS    1000                          /* 还不行就报给 fsman，之后一秒试一次 */
#define REC_FAULT_AT     3
#define REC_GIVEUP_MS    120000                        /* 停了以后这么久还写不进去，内存里的不要了，盘上的留给断电恢复那一套去救。待样机定 */
#define REC_JOB_NOTES    16                            /* 一件活最多带几个标记：核心线程拼 JSON 要时间 */

#define REC_MS(pkts)     ((uint32_t)(pkts) * PN_LIM_OPUS_FRAME_MS)
#define REC_VENDOR       "PISEN Next"                  /* 写进 OpusTags，和样本 ogg.json 里一样 */

/* ==================== 一场录音 ==================== */
typedef struct rec_page {                              /* 定了稿、等着写盘的一页 */
    struct rec_page *next;
    uint32_t off, n;                                   /* 在这一段文件里的位置和长度 */
    uint32_t to;                                       /* 写完这页，这场一共落盘多少包 */
    bool     last;                                     /* 这一段的最后一页：写完就封口 */
    pn_m_segment_t seg;                                /* 段号和起点；last 时时长、大小、校验也是对的 */
    uint8_t  d[];
} rec_page_t;

typedef struct rec_note {                              /* 等着落盘的一个标记 */
    struct rec_note *next;
    uint32_t ms, dur_ms;
    uint8_t  kind;                                     /* pne_mark_kind_t */
    char     text[];
} rec_note_t;

typedef enum { TK_LIVE = 0 /* 在录，或者因为通话先停着 */, TK_CLOSING /* 停了，还没写完 */, TK_DONE /* 文件都收好了 */, TK_DROP /* 不要了，等着删 */ } rec_phase_t;

typedef struct rec_take {
    struct rec_take *next;
    rec_phase_t ph;
    pn_m_rec_t  r;                                     /* 编号、标题、开始时间、结束原因。时长、大小、个数在 rec_take_rec() 里现填 */
    char        dir[PN_S_URL];
    int64_t     born;                                  /* 第一包声音是什么时候的（pn_now）。录着的时候才对上时间，靠它倒推 */
    int64_t     stop_at;
    int         part;                                  /* 满 4 小时自动接着录：第几份，从 1 起 */
    bool        known;                                 /* 已经告诉 reclib 有这一场 */
    bool        told;                                  /* 已经告诉它存好了 */
    bool        hurt;                                  /* 有一段没收好，收尾后要走一遍断电恢复 */
    bool        cap_off;                               /* 手机说没有边说边出字的服务：这一场不再开字幕 */

    /* 封装 */
    pn_rec_ogg_t ogg; uint8_t *body;                   /* 手上还没成页的 */
    bool     open;                                     /* 有一段正开着 */
    int      seg;                                      /* 第几段 */
    uint32_t seg_t0, seg_pkts, off, crc;               /* 这一段从哪毫秒开始、多少包、定稿了多少字节、它们的校验 */
    uint32_t pkts, paged, saved;                       /* 这场一共多少包；其中成了页的；其中确认落盘的 */
    uint32_t bytes;                                    /* 封了口的段一共多少字节 */
    int      put; uint32_t put_bytes;                  /* 其中确认落盘的：到第几段、多少字节 */

    /* 写盘 */
    rec_page_t *q, **qt;
    rec_note_t *nq, **nt;
    bool     made, meta;                               /* 目录建了；元数据要写（或重写）一次 */
    bool     push;                                     /* 手上有什么写什么，不用等攒够两页 */
    uint8_t  fails; int64_t retry_at;
    bool     bad;                                      /* 上一次写盘失败了，好了要再报一次成功 */

    /* 标记 */
    uint16_t marks, notes;
    uint16_t n_dots; struct { uint32_t ms; uint8_t note; } dot[PN_MAX_MARKS];  /* 时间线上画的，最新的在后 */

    /* 这场的统计 */
    uint32_t lost;                                     /* 丢了几帧 */
    uint16_t hist[64], n_sync, sync_max;               /* 写盘耗时，8 毫秒一格 */
    bool     first_pkt, first_sync, counted;
} rec_take_t;

/* ==================== 模块状态 ==================== */
typedef struct rec_fix {
    bool scan, busy;                                   /* 还要扫一遍；有一件活在跑 */
    char (*id)[PN_S_ID]; uint8_t *end;                 /* 等着救的，和它们的结束原因（0xFF = 断电） */
    int  n, cap, at;
    uint8_t fails;
    bool owe; int64_t owe_at; uint8_t owes;            /* 有试了几次都不行、先放下的；什么时候放下的；第几回放下 */
    pn_timer_t t;
} rec_fix_t;

typedef struct rec {
    pn_core_t *c;
    uint32_t gen;                                      /* 清空一次加一：之前派出去的活回来都不算 */
    bool off;                                          /* 要关机了，不再开新的 */
    bool settling;

    /* 收音 */
    uint8_t *ring_mem; pn_ring_t ring;
    bool     mic, armed;                               /* 麦开着；按下左键先攒着 */
    int64_t  mic_at, heard_at, pump_at, flush_until;
    uint32_t tag; bool tag_ok;                         /* 上一包的时间戳，跳了就是丢了 */
    bool     deaf;                                     /* 已经因为没声音重开过一次麦 */
    bool     paused, called;                           /* 本人在接电话，麦关着；这通来电已经打过标记 */
    uint32_t shown_ms;                                 /* 计时只往前走 */
    uint8_t  pkt[PN_REC_OGG_PKT_MAX];

    rec_take_t *takes;                                 /* 从旧到新：在收尾的、正在录的 */
    rec_take_t *cur;                                   /* 正在录的 */
    rec_take_t *last;                                  /* 刚停的：5 秒内能撤销，60 秒内还收备注 */
    bool     can_undo;
    struct save *job;                                  /* 同一时刻只有一件写盘的活 */
    uint32_t free_kb; bool free_ok;                    /* 上次写盘后量的空间 */
    pn_timer_t t_pump, t_arm, t_undo, t_late, t_retry, t_level;
    rec_fix_t fix;

    /* 字幕 */
    struct { int h; bool low; int64_t retry_at, at; char text[PN_S_LINE]; } cap;
    bool     watch;                                    /* 手机在看录音页，要音量 */

    /* 画面 */
    pn_timer_t t_ui;
    bool     owe_page;                                 /* 黑着屏开录的，屏亮了再去录音页 */
    uint8_t  wave[PN_WAVE_N];
    char     meet_why[PN_S_HEAD];                      /* 刚才为什么没开成 */
    struct {
        char id[PN_S_ID]; int64_t since;               /* 从什么时候开始等纪要 */
        uint8_t lines; int64_t line_at;                /* 三句话出到第几句 */
        char why[PN_S_HEAD];                           /* 不是用户自己停的：为什么停 */
    } min;

    union { pn_q_rec_ctl_t ctl; pn_q_caption_put_t cap; pn_p_ai_begin_t ask; pn_m_card_t card; pn_m_rec_t rec; } u;    /* 大结构不放栈上 */
} rec_t;

rec_t *rec_of(pn_core_t *c);

/* pn_rec.c */
int  rec_start(rec_t *s, const char *title, const char *event_id, uint8_t via, const char **wire);     /* wire：没开成时协议里的错误名 */
int  rec_resume(rec_t *s);                                                      /* 撤销，接着录 */
int  rec_check(rec_t *s, const char **wire, char why[PN_S_HEAD]);               /* 现在能不能开始录 */
void rec_halt(rec_t *s, uint8_t end);                                           /* 自己停下来：满了、坏了 */
void rec_take_rec(const rec_take_t *t, uint8_t state, pn_m_rec_t *out);         /* 填成一条记录 */
int  rec_lib_saved(rec_t *s, pn_m_rec_t *r);                                    /* 告诉 reclib 这一场收好了。返回 pn_lib_put 的结果 */
void rec_counted(rec_t *s, rec_take_t *t);                                      /* 撤销期过了、文件也好了：把这场的埋点打掉 */
void rec_info_card(rec_t *s, const char *rec_id, const char *pill, const char *title, const char *body);
void rec_hurt_card(rec_t *s, const char *rec_id, uint32_t kept_ms);             /* 没存全，保住了多少 */
void rec_span(char out[PN_S_SHORT], uint32_t ms);                               /* 「42 秒」「1 小时 5 分」 */

/* pn_rec_save.c */
bool rec_save_pkt(rec_t *s, rec_take_t *t, const uint8_t *p, int n);            /* 收一包。false = 内存不够 */
bool rec_save_seal(rec_t *s, rec_take_t *t);                                    /* 把正开着的这一段封口 */
bool rec_save_early(rec_t *s, rec_take_t *t);                                   /* 手上的提前成页（留最后一包） */
void rec_save_note(rec_t *s, rec_take_t *t, uint8_t kind, uint32_t ms, uint32_t dur_ms, const char *text);
void rec_save_step(rec_t *s);                                                   /* 有该写的就派一件 */
void rec_save_wipe(rec_t *s);
bool rec_save_left(const rec_take_t *t);                                        /* 还有没写完的 */
bool rec_save_all(const rec_t *s);                                              /* 全都写完了，没有在跑的活 */
const char *rec_save_id(const rec_t *s);                                        /* 正在写盘、还没收好的是哪一场。没有返回 "" */
bool rec_marked(const rec_take_t *t, uint32_t ms, bool note);                   /* 这一刻已经有一个了 */
void rec_take_free(rec_t *s, rec_take_t *t);

/* pn_rec_fix.c */
void rec_fix_boot(rec_t *s, pn_boot_why_t why);
void rec_fix_add(rec_t *s, const char *id, uint8_t end);
void rec_fix_step(rec_t *s);
void rec_fix_disk(rec_t *s, bool changed);                                      /* 放下的再试试。changed：盘的状态变了；不然是每分钟来看一眼 */
void rec_fix_wipe(rec_t *s);

/* pn_rec_ui.c */
void rec_ui_bus(rec_t *s, const pn_bus_t *b);
void rec_ui_state(rec_t *s);                                                    /* 录没录、在哪一页变了：该不该每 100 毫秒刷 */
void rec_ui_live(rec_t *s);                                                     /* 开录了：去录音页 */
void rec_ui_minutes(rec_t *s, const char *id, const char *why, bool wake);      /* 停了：去纪要页。id 空 = 没存；why 非空 = 不是用户停的，或者没存 */
void rec_ui_blocked(rec_t *s, const char *why);                                 /* 没开成：去听记页说明 */
bool rec_ui_intent(rec_t *s, const pn_intent_t *in);
bool rec_ui_key(rec_t *s, pn_gesture_t g);
void rec_ui_fill(rec_t *s, pn_model_t *m, pn_page_t pg);

/* ==================== 录音盘线程里共用的 ==================== */
uint32_t rec_serial(const char *id, int seg);                                   /* 这一段的流编号 */
size_t rec_line(char *dst, size_t cap, const char *json);                       /* 「JSON#校验\n」，返回长度，放不下 0 */
bool rec_line_ok(char *line);                                                   /* 查一行，对就把 # 换成结尾 */
char *rec_meta_json(const pn_m_rec_t *r);                                       /* 元数据文件的正文，cJSON_free 释放 */
void rec_seg_path(char out[PN_S_URL], const char *dir, int seg, const char *ext);
int  w_rec_load(const pn_port_t *p, const char *path, uint32_t max, uint8_t **buf, uint32_t *n);        /* 整个读进来，用 p->free 释放 */
int  w_rec_same(const pn_port_t *p, const char *path, uint32_t bytes, uint32_t crc);    /* 文件在、大小和校验都对 */
int  w_rec_append(const pn_port_t *p, const char *path, const char *lines, size_t n);   /* 加几行，写完读回。已经在末尾了就不再加 */
int  w_rec_take_in(const pn_port_t *p, const char *from, const char *to, uint32_t bytes, uint32_t crc); /* 整份核对过再改成正式的名字 */
int  w_rec_drop(const pn_port_t *p, const char *dir, const char *id);           /* 整场删掉 */
int  w_rec_junk(const pn_port_t *p, const char *dir, const char *junk);         /* 删到一半的接着删完 */
