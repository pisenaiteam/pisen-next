/*
 * pn_reclib_i.h —— reclib 自己的状态，pn_reclib*.c 和 pn_upload.c 共用。
 */
#pragma once
#include "pn_lib_i.h"

#define LIB_SAVE_MS     800                            /* 多久以内的改动合成一次写（和 pn_store 一样） */
#define LIB_SAVE_AT_ONCE 4                             /* 一次最多派几个文件去写：每派一个核心线程要拷二十几 KB */
#define LIB_UNDO_MS     5000                           /* 停了以后这么久内能撤销续录，过了才告诉手机（docs/07 §7） */
#define LIB_META_MS     30000                          /* 盘上的元数据攒多久补一次。待样机定 */
#define LIB_NEED_MS     3000                           /* 全文这么久没来就再要一次并换说法（docs/03 H02） */
#define LIB_MSG_MS      4000
#define LIB_SEGTABS     3
#define LIB_ACK_WAIT    8                              /* 同时等着核对的段数：手机一次传两段，留余量 */
#define LIB_SAVE_WAIT   4                              /* 同时等着「写进片内再应答」的 */
#define LIB_STALE_MS    60000                          /* 扫完盘这么久还停在「录音中」的旧记录，当它断过电 */
#define LIB_PAGE_ROWS   20                             /* 一次加几行（调研 03 §4.10） */
#define LIB_WIN         40                             /* 列表窗口最多几行（pn_records_vm_t.rows） */
#define LIB_SPARE       8                              /* 索引快满时，先从最近删除里腾出这么多位置 */

typedef struct reclib {
    pn_core_t *c;
    uint32_t gen;                                      /* 清空一次加一：之前派出去的活回来都不算 */
    bool off, held;                                    /* 正在关机；占着「还没收尾」 */
    bool batch;                                        /* 正在一次改很多条 */
    lib_rec_t e[PN_MAX_RECS];
    uint16_t ord[PN_MAX_RECS], n;                      /* 没删的，从新到旧 */
    uint16_t tr[PN_MAX_RECS], n_tr;                    /* 最近删除，后删的在前 */
    lib_sum_t sum[LIB_SUMS + LIB_SUM_TMP];

    /* 片内存盘 */
    struct { bool dirty, busy; } sh[LIB_SHARDS], ssh[LIB_SUM_SHARDS];
    pn_timer_t t_save; uint8_t fails, inflight; bool wiping;
    struct { uint32_t token; char id[PN_S_ID]; } sv[LIB_SAVE_WAIT];             /* 写进片内才应答的操作 */

    /* 段表、等着核对的确认 */
    lib_segs_t segs[LIB_SEGTABS]; char seg_rd[PN_S_ID];                         /* seg_rd：正在读哪一场的 */
    struct { uint32_t token; char id[PN_S_ID]; uint16_t seg; uint32_t crc; } wait[LIB_ACK_WAIT];

    /* 停了以后等 5 秒再说的那一场 */
    char evt_id[PN_S_ID]; pn_timer_t t_evt;

    /* 善后 */
    struct { bool busy; uint8_t fails; uint16_t flag; char id[PN_S_ID]; int64_t meta_at; pn_timer_t t; } jan;                /* flag、id：正在办的是哪一件 */
    /* 扫描 */
    struct { bool on, again, busy; uint8_t fails; struct scan *s; int i; pn_timer_t t, t_stale; } scan;
    char sum_rd[PN_S_ID], sum_no[PN_S_ID];             /* 正在从盘上读哪一场的三句话；刚读过、确实没有的那一场 */

    /* RECORDS */
    int8_t filter; uint16_t from, rows;
    /* RECORD 和 TEXT */
    char msg[PN_S_HEAD], del_id[PN_S_ID]; int ask_no; pn_timer_t t_msg, t_pos;                /* del_id：确认卡上问的是哪一条。ask_no：在这一页按了请手机办的那件，0 = 没有 */
    struct { char id[PN_S_ID]; uint16_t page; bool have, reading, asked, late; lib_text_t t; pn_timer_t tm; } tx;

    struct upload *up;
    union { pn_q_minutes_put_t min; pn_m_todo_t todo; pn_q_upload_ticket_t tk; uint16_t slot[PN_MAX_RECS]; } q;      /* 一次回调里用完就算的大东西，不放栈上 */
} reclib_t;

reclib_t *lib(pn_core_t *c);

/* 改了一条记录之后叫：LC_SAVE 存片内，LC_REV 版本加一，LC_META 盘上的元数据也要补 */
enum { LC_SAVE = 1, LC_REV = 2, LC_META = 4 };
void lib_changed(reclib_t *l, lib_rec_t *e, unsigned what);
void lib_batch(reclib_t *l, bool on);                                           /* 一次改很多条的前后各叫一次：合成一条「记录变了」 */
lib_rec_t *lib_find_e(reclib_t *l, const char *id);                             /* 含回收站里的 */
lib_rec_t *lib_slot(reclib_t *l, const char *id);                               /* 要一个空位，满了就腾。腾不出来返回 NULL */
void lib_order(reclib_t *l, lib_rec_t *e);                                      /* 重新排它的位置 */
void lib_drop(reclib_t *l, lib_rec_t *e);                                       /* 从索引里拿掉 */
void lib_trash_mark(reclib_t *l, lib_rec_t *e, int64_t del);
void lib_audio_fix(lib_rec_t *e);                                               /* 按段数、确认数重算 audio、acked、占用 */
bool lib_saved(const reclib_t *l, const lib_rec_t *e);                          /* 这一条已经写进片内了 */
void lib_save_soon(reclib_t *l, uint32_t ms);
void lib_push_evt(reclib_t *l, const lib_rec_t *e, uint8_t state);
lib_sum_t *lib_sum_e(reclib_t *l, const char *id);
lib_sum_t *lib_sum_slot(reclib_t *l, const lib_rec_t *e, bool tmp);
void lib_sum_dirty(reclib_t *l, const lib_sum_t *s);
bool lib_rec_now(reclib_t *l, const char *id);                                  /* 正在录的就是这场，或者它的文件还没收好 */
void lib_trash_dir(char out[PN_S_URL], const lib_rec_t *e);
cJSON *lib_sum_enc(const lib_sum_t *s);
bool lib_sum_dec(const cJSON *j, lib_sum_t *s);

/* pn_reclib_sd.c */
void lsd_bus(reclib_t *l, const pn_bus_t *b);
void lsd_kick(reclib_t *l);                                                     /* 有欠着的就接着办 */
bool lsd_doing(const reclib_t *l, const char *id, uint16_t flag);               /* 这一件已经派出去了，拦不住 */
void lsd_wipe(reclib_t *l);
int  lsd_segs_load(reclib_t *l, const lib_rec_t *e);                            /* 去读段表。读完核对等着的确认、发 PN_BUS_REC_CHANGED */
lib_segs_t *lsd_segs(reclib_t *l, const char *id);                              /* 内存里有就返回 */
int  lsd_get(reclib_t *l, const lib_rec_t *e, uint32_t token, uint16_t seg_from, uint16_t mark_from);
int  lsd_mark(reclib_t *l, const lib_rec_t *e, uint32_t token, const pn_m_mark_t *m);
int  lsd_text_put(reclib_t *l, const lib_rec_t *e, uint32_t token, const lib_text_t *t);
int  lsd_text_get(reclib_t *l, const lib_rec_t *e, uint16_t page);
int  lsd_sum_get(reclib_t *l, const lib_rec_t *e);
void lib_ack_done(reclib_t *l, const char *id, int err);                        /* 段表读好了（或没读成）：答复等着的确认 */

/* pn_upload.c */
void up_init(reclib_t *l);
void up_on_bus(reclib_t *l, const pn_bus_t *b);
void up_wipe(reclib_t *l);

/* pn_reclib_page.c */
void lpg_bus(reclib_t *l, const pn_bus_t *b);
bool lpg_intent(reclib_t *l, const pn_intent_t *in);
bool lpg_key(reclib_t *l, pn_gesture_t g);
void lpg_fill(reclib_t *l, pn_model_t *m, pn_page_t pg);
void lpg_text_got(reclib_t *l, const char *id, const lib_text_t *t);            /* 来了一页（手机发的或盘上读的） */
void lpg_text_miss(reclib_t *l, const char *id, uint16_t page);                 /* 盘上没有这一页 */
