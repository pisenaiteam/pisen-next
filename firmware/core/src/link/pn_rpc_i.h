/* pn_rpc_i.h —— 只给 pn_rpc.c 和 pn_outbox.c 用。 */
#pragma once
#include "pn_link_i.h"

#define PN_BOX_MAX   64             /* 发件箱最多几条（docs/02 §3、任务书） */
#define PN_BOX_BYTES 65536          /* 和一共多少字节：整份要重写进闪存，不能太大 */

typedef struct { uint32_t id; char *txt; uint16_t n; bool todo; pn_push_cb_t cb; void *arg; } pn_boxit_t;
typedef struct {
    pn_boxit_t it[PN_BOX_MAX]; int n;
    uint32_t bytes, next;
    bool ready;                     /* 这次会话可以倒了：state 已经推过 */
    bool busy;                      /* 第一条发出去了，在等确认。一条一条来，顺序才不会乱 */
    bool stuck;                     /* 重发完也没人应：等手机再说话 */
    bool told;                      /* 「都发完了」这次会话报过了 */
    uint16_t sent;
    pn_timer_t t;
} pn_outbox_t;

pn_outbox_t *pn_rpc_box(pn_core_t *c);
/* 发一条等确认的。txt 抄走。返回 0 以后 cb 一定叫一次：0、PN_E_TIMEOUT、PN_E_LINK、PN_E_STATE（手机说不行） */
int  pn_rpc_track(pn_core_t *c, uint8_t conn, const char *txt, size_t n, pn_push_cb_t cb, void *arg);

void pn_box_init(pn_core_t *c);
int  pn_box_put(pn_core_t *c, const char *type, const char *txt, size_t n, pn_push_cb_t cb, void *arg);
void pn_box_session(pn_core_t *c, bool on);
void pn_box_open(pn_core_t *c);     /* state 推过了，可以倒了 */
void pn_box_heard(pn_core_t *c);    /* 手机说话了 */
void pn_box_wipe(pn_core_t *c);
