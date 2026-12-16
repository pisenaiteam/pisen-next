/* disp_stats.h —— 帧率和慢帧计数。纯 C。只数真的画了东西的刷新。 */
#pragma once
#include <stdint.h>

#define DISP_SLOW_MS 33         /* 一帧超过两个 60 Hz 周期就算慢 */

typedef struct {
    uint32_t frames, slow, max_ms, sum_ms;
    uint32_t win_t0, win_n;     /* 正在数的这一秒 */
    uint16_t fps;               /* 上一个数满的一秒里画了几帧；停了超过 2 秒归零 */
} disp_stats_t;

static inline void disp_stats_frame(disp_stats_t *s, uint32_t t0_ms, uint32_t t1_ms)
{
    uint32_t d = t1_ms - t0_ms;
    s->frames++;
    s->sum_ms += d;
    if (d > s->max_ms) s->max_ms = d;
    if (d > DISP_SLOW_MS) s->slow++;
    if (t1_ms - s->win_t0 >= 2000) { s->win_t0 = t1_ms; s->win_n = 0; s->fps = 0; return; }   /* 停过：从这一帧起重新数 */
    s->win_n++;
    uint32_t w = t1_ms - s->win_t0;
    if (w >= 1000) {
        s->fps = (uint16_t)((s->win_n * 1000 + w / 2) / w);
        s->win_t0 = t1_ms;
        s->win_n = 0;
    }
}

static inline uint16_t disp_stats_fps(const disp_stats_t *s, uint32_t now_ms)
{
    return now_ms - s->win_t0 >= 2000 ? 0 : s->fps;
}
