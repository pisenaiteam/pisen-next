/*
 * bl_fx.h —— 灯和马达的时间序列（纯逻辑）：给「哪种节奏、过了多少毫秒」，回「现在多亮 / 转不转、多久以后再来问」。
 *
 * 三颗灯都是同型号单色灯，做不出白和黄的区别，只能靠位置和节奏（调研 01 §8.3）。
 * 马达是扁平偏心直流马达，占空低了转不起来，强弱做不出来，只靠次数、长短、间隔区分（调研 01 §8.4）。
 */
#pragma once
#include "pn_types.h"

#define BL_LED_FRAME_MS      20     /* 呼吸时多久改一次亮度 */
#define BL_LED_BREATH_MS     1600   /* 录音中；调研 01 §8.3 */
#define BL_LED_RING_MS       1200   /* 来电；pn_types.h 的注释 */
#define BL_LED_BLINK_ON_MS   500    /* 等你按键「慢闪」：原型没给数，待样机定 */
#define BL_LED_BLINK_OFF_MS  1000
#define BL_LED_PULSE_MS      150    /* 闪一下，完了就灭：原型没给数，待样机定 */

#define BL_HAP_GAP_MS        100    /* 两次振动之间至少隔这么久，马达才停稳（调研 08 §3.13，起停时间规格书没给） */

/* 亮度 0–255。*left_ms = 多久以后要再算一次；0 = 以后不会变了 */
uint8_t bl_led_level(pn_led_mode_t mode, uint32_t t_ms, uint32_t *left_ms);

/* 一颗灯。「闪一下」是叠上去的，闪完回到原来的节奏：录音灯正在呼吸时闪一下，不能因此灭掉 */
typedef struct {
    pn_led_mode_t mode;      /* 不会是 PN_LED_PULSE */
    int64_t       start_ms;
    int64_t       pulse_ms;  /* 从什么时候起在闪；0 = 没在闪 */
} bl_led_t;

void    bl_led_set(bl_led_t *l, pn_led_mode_t mode, int64_t now_ms);
uint8_t bl_led_poll(bl_led_t *l, int64_t now_ms, uint32_t *left_ms);

/* 单个波形：现在转不转。*left_ms = 到下一次起停还有多久；0 = 放完了 */
bool bl_hap_on(pn_haptic_t h, uint32_t t_ms, uint32_t *left_ms);

/* 播放器。来电振动是底：别的振动插进来放完一遍，来电接着振，只有 PN_HAP_NONE 能停掉它。
 * 轻点、到底了这两种来得密（滑动、调音量），前一下没停稳就不再加，也不打断别的 */
typedef struct {
    pn_haptic_t cur;         /* 正在放的；PN_HAP_NONE = 没有 */
    bool        ring;
    int64_t     start_ms;
    int64_t     quiet_ms;    /* 从什么时候起没在转 */
} bl_hap_t;

void bl_hap_play(bl_hap_t *p, pn_haptic_t h, int64_t now_ms);
/* 现在转不转。*left_ms = 多久以后再来问；0 = 没事了 */
bool bl_hap_poll(bl_hap_t *p, int64_t now_ms, uint32_t *left_ms);
