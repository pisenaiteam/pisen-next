/*
 * pn_bind_i.h —— bind/ 内部共用。
 *
 *   pn_bind.c    身份、三份记录、dev_info ／ bind_state ／ 广播；pn_mod_bind 的入口
 *   pn_grant.c   手机写来的命令：验令牌、提交、换手机、换密钥、解绑
 *   pn_pair.c    配对页和「拒绝陌生手机」弹层
 *   pn_fac.c     产线写号和锁定
 *   pn_wipe.c    清空。自己是一个模块（pn_mod_wipe）
 *
 * 规矩：记录先写进小数据，写成了再改内存、再回手机。断电以后看到的，和手机听到的是同一件事。
 */
#pragma once
#include "../link/pn_link_i.h"
#include "pn_token.h"

/* ==================== 小数据里的记录。全是字节，没有空隙；第一个字节是版本 ==================== */
#define PN_KV_VER    1
#define PN_KV_ID     "id"
#define PN_KV_BIND   "bind"
#define PN_KV_ENDED  "ended"
#define PN_KV_WIPE   "wipe"

enum { PN_ID_WRITTEN = 1, PN_ID_LOCKED = 2 };
typedef struct { uint8_t ver, flags; char device_id[17], sn[33], hw[17]; uint8_t secret[32]; } pn_kv_id_t;

enum { PN_BIND_NONE = 0, PN_BIND_PENDING, PN_BIND_DONE };
typedef struct {
    uint8_t ver, st, kid;
    uint8_t bind_id[16], key[32], pub[64];      /* pub：本机签发方的公钥，只有 kid 255 时有 */
    char    acct[PN_S_SHORT], phone[PN_S_NAME];
    uint8_t at[8];                              /* 存好的时刻，Unix 秒：待提交只算 10 分钟 */
} pn_kv_bind_t;

/* 结束证明。why 为 0 = 没有要说的，ctr 照样留着：它只增不减，重新绑定也不归零 */
typedef struct { uint8_t ver, why, told, bind_id[16], ctr[4]; } pn_kv_ended_t;

static inline void     pn_le_put(uint8_t *d, uint64_t v, int n) { for (int i = 0; i < n; i++) d[i] = (uint8_t)(v >> (8 * i)); }
static inline uint64_t pn_le_get(const uint8_t *d, int n) { uint64_t v = 0; for (int i = n; i--; ) v = v << 8 | d[i]; return v; }

/* ==================== pn_mod_bind 的状态 ==================== */

struct pn_grant;
typedef struct {                                /* 每条连接一份，连上时重来 */
    uint8_t conn; bool up;
    uint8_t chal[16]; int64_t chal_at;          /* 挑战数和生成的时刻。用过或过期就换新的 */
    uint8_t swap, nb[16]; int64_t swap_end;     /* 换手机、换密钥的窗口。swap = 令牌类型，0 = 没开 */
    uint8_t bad;                                /* 签名命令连着几次不对 */
    struct pn_grant *g; bool sent;              /* 手上正在验的那一条；sent = 已经派给 CPU 线程 */
    pn_timer_t t;
    bool info_due, state_due, note;             /* 读取内容还没换上；bind_state 要不要顺便通知一声 */
} pn_bc_t;

typedef struct {
    uint8_t  st, conn;                          /* st = pn_pair_st_t；正在和哪条连接打交道 */
    uint8_t  how;                               /* 绑定：令牌类型。清空：PNE_ENDED_WHY_xxx */
    uint8_t  step;                              /* 三步、四步里正在办第几步 */
    uint32_t code;
    bool     mine;                              /* 背夹这边按过「一样」 */
    bool     no_ancs, got;                      /* 通知没允许；测试通知到了 */
    bool     lit;                               /* 正占着屏幕常亮 */
    const char *why;                            /* 没绑上的原因，给人看的 */
    char     acct[PN_S_SHORT];                  /* 清完以后那一屏还要说「云端还登记着谁」，说完就抹掉 */
    uint16_t rejects;                           /* 陌生手机试了几次。按过「知道了」从头数 */
    pn_timer_t t;
} pn_pair_t;

typedef struct {
    pn_ident_t    id;                           /* 给别人看的那一份 */
    pn_kv_id_t    me;
    pn_kv_bind_t  b;
    pn_kv_ended_t ended;
    bool          me_new;                       /* 身份是刚推出来的，还没写下去 */

    pn_bc_t       cn[PN_MAX_CONN];
    uint8_t       bad; int64_t ban_end;         /* 绑定令牌连着几次验签不过；到什么时候之前不再验 */
    bool          writing;                      /* 绑定记录正在写：别的先等着 */
    pn_timer_t    go;                           /* 回完「解绑」以后开始清 */

    bool          judged; pn_timer_t pend;      /* 待提交的还剩多久，算清楚了没有 */

    uint8_t       ancs, bonds;                  /* bind_state 里的两个数 */
    pn_timer_t    pub; char state[512], txt[512];

    bool          off;                          /* 要关机了 */
    int64_t       fast_end, pair_end; pn_timer_t round;
    bool          adv_set; uint8_t adv, adv_flags;

    pn_pair_t     pair;
    uint32_t      fac_token; pn_kv_id_t fac;    /* 产线写号：等写完才回 */
} pn_bind_t;

pn_bind_t *pn_bind_s(pn_core_t *c);

/* ==================== pn_bind.c ==================== */
void pn_proof(pn_core_t *c, const char *label, const void *a, size_t an, const void *b, size_t bn, uint8_t out[32]);
void pn_chal_new(pn_core_t *c, pn_bc_t *k);                                   /* 换一个挑战数，并把新的 dev_info 放上去 */
void pn_bind_adopt(pn_core_t *c, const pn_kv_bind_t *b);                      /* 记录写好了：内存跟上，告诉大家 */
void pn_bind_forget(pn_core_t *c);                                            /* 待提交的作废 */
void pn_bind_gone(pn_core_t *c);                                              /* 清空用：把内存里的绑定抹掉。小数据由 wipe 删 */
void pn_bind_open(pn_core_t *c);                                              /* 清空用：清完了，重新开始等人来配 */
void pn_bond_keep(pn_core_t *c, uint8_t conn);                                /* 只留这条连接的配对；0xFF 全删 */
void pn_bind_ended(pn_core_t *c, uint8_t why, const uint8_t bid[16], uint32_t ctr, pn_kv_fn fn);   /* 写结束证明 */
void pn_bind_told(pn_core_t *c);                                              /* 手机收到结束证明了 */
uint32_t pn_bind_ctr(pn_core_t *c);
bool pn_bind_weak(pn_core_t *c);                                              /* 不到 10%，又没接电源：不许绑定。和 sys 的「电量低」（15%）是两条线 */

/* ==================== pn_grant.c ==================== */
void pn_grant_init(pn_core_t *c);
void pn_grant_drop(pn_core_t *c, pn_bc_t *k);                                 /* 断了、要清空了：手上那条不办了 */
bool pn_swap_open(pn_core_t *c, const pn_bc_t *k);                            /* 这条连接正开着换手机的窗口 */

/* ==================== pn_pair.c ==================== */
void pn_pair_show(pn_core_t *c);                                              /* 翻到配对页（引导中就是「绑定」那一步）并点亮 */
void pn_pair_up(pn_core_t *c, uint8_t conn);
void pn_pair_down(pn_core_t *c, uint8_t conn);
void pn_pair_num(pn_core_t *c, uint8_t conn, uint32_t code);                  /* 两边比数字 */
void pn_pair_enc(pn_core_t *c, uint8_t conn);
void pn_pair_end(pn_core_t *c, uint8_t conn);                                 /* 配对没成：有一边说不一样，或者超时 */
void pn_pair_check(pn_core_t *c, uint8_t conn, uint8_t how);                  /* 绑定请求到了，正在核对 */
void pn_pair_kept(pn_core_t *c, uint8_t conn);                                /* 核对过了，等手机提交 */
void pn_pair_ok(pn_core_t *c, uint8_t conn /* 0xFF = 记下了，可是手机刚好断了 */, uint8_t how);
void pn_pair_fail(pn_core_t *c, uint8_t conn, const char *code);
void pn_pair_ancs(pn_core_t *c, int st);
void pn_pair_notif(pn_core_t *c);
void pn_pair_asked(pn_core_t *c);                                             /* 云端早就解绑了，命令现在才送到 */
typedef enum { PN_WS_STOP = 1, PN_WS_WIPE, PN_WS_RADIO, PN_WS_END } pn_wstep_t;
void pn_pair_wipe(pn_core_t *c, uint8_t why, pn_wstep_t step);                /* 清空走到哪了 */
void pn_pair_reject(pn_core_t *c);
void pn_pair_bus(pn_core_t *c, const pn_bus_t *b);
bool pn_pair_key(pn_core_t *c, pn_gesture_t g);
bool pn_pair_intent(pn_core_t *c, const pn_intent_t *in);
void pn_pair_fill(pn_core_t *c, pn_model_t *m, pn_page_t page, pn_overlay_t ov);

/* ==================== pn_fac.c ==================== */
void pn_fac_init(pn_core_t *c);

/* ==================== pn_wipe.c ==================== */
/* pn_wipe_start 的两半。先把「要清空」记进小数据，记好了叫 saved；pn_wipe_go 才动手。中间断了电，开机照样会清。
 * 记下的那一刻 pn_wiping 就是真的。返回非 0 = 没排上，saved 不会叫 */
int  pn_wipe_hold(pn_core_t *c, uint8_t why, pn_kv_fn saved, void *arg);
void pn_wipe_go(pn_core_t *c);
void pn_wipe_drop(pn_core_t *c);                                              /* 没记成，当没这回事 */
