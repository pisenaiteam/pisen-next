/*
 * pn_core.h —— 业务核心对外的全部入口。平台（P4、模拟器、测试）和界面只用这一份。
 *
 * 用法（核心线程）：
 *   pn_core_t *c = pn_core_create(&port, &cfg);
 *   pn_core_post(c, &boot_event);
 *   for (;;) {
 *       int64_t next = pn_core_step(c);         // 处理所有事件和到点的定时
 *       if (屏亮着) pn_ui_update(ui, pn_core_model(c));     // 不用锁 LVGL，画面在动时也不会等
 *       等到 next 或者被 kick 叫醒;
 *   }
 */
#pragma once
#include "pn_types.h"
#include "pn_port.h"
#include "pn_event.h"
#include "pn_intent.h"
#include "pn_model.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pn_core pn_core_t;

typedef struct {
    const char *fw_p4, *fw_c6, *fw_res;     /* 版本号；C6 的可以先空，等 PN_EV_RADIO_BOOT */
    const char *hw;                         /* "V3"、"sim" */
    const char *model;                      /* "PN1" */
    bool allow_local_issuer;                /* 认不认手机自己当签发方（kid 255）。给别人用的版本必须为 false */
    uint8_t cloud_pub[2][64];               /* kid 1、2；全 0 = 没有 */
    uint8_t ota_pub[64];                    /* kid 3；全 0 = 没有，拒绝升级 */
    bool skip_onboard;                      /* 测试用 */
    uint8_t fake_mac[6];                    /* 没写过设备 ID 时用它推一个 */
} pn_core_cfg_t;

/* 建核心并读出存着的数据。失败返回 NULL。 */
pn_core_t *pn_core_create(const pn_port_t *port, const pn_core_cfg_t *cfg);
void       pn_core_destroy(pn_core_t *c);

/* 投一个事件。任何线程都行，不许在中断里调。带 data 的事件，所有权交给核心。
 * 队列满返回 PN_E_AGAIN（此时 data 仍归调用方）。 */
int pn_core_post(pn_core_t *c, const pn_ev_t *ev);
int pn_core_post_intent(pn_core_t *c, pn_intent_type_t type, int32_t a, int32_t b, const char *s);

/* 只在核心线程调。返回下一次最晚什么时候要再调（now_ms 的时基）。 */
int64_t pn_core_step(pn_core_t *c);

/* 只在核心线程读。 */
const pn_model_t *pn_core_model(const pn_core_t *c);

/* 截图、自动化测试用：把当前模型写成 JSON（调用方 free）。 */
char *pn_core_dump(const pn_core_t *c);

#ifdef __cplusplus
}
#endif
