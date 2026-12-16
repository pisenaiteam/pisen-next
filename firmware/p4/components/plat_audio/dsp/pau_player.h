/*
 * pau_player.h —— 放一段话：Opus 包先排队，解成 48 kHz，攒够了再出声，断流补静音。纯 C。
 *
 *   核心线程  open / feed / eof / stop
 *   编解码任务 take() 拿一包 → 解码（锁外）→ put() 放回
 *   放音任务  pull() 每次取 10 ms；event() 取该报告的事件
 *
 * 三边由平台用同一把锁包住，每次只占几十微秒。
 * 直接让 Opus 解出 48 kHz：功放不认 24 kHz 等采样率（功放规 p16），而 Opus 能把 16 kHz 的码流
 * 直接解成 48 kHz，用不着自己再写一段升采样。
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "pn_event.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PAU_OUT_FS          48000
#define PAU_OUT_MS          (PAU_OUT_FS / 1000)
#define PAU_OUT_BLK         (10 * PAU_OUT_MS)  /* 一次取 10 ms */
#define PAU_DEC_MAX         (120 * PAU_OUT_MS) /* Opus 一包最长 120 ms（RFC 6716 §3.2.5） */
#define PAU_PKT_IN_MAX      1500               /* 收到的一包最多多少字节，再大当坏包 */

#define PAU_PLAY_AHEAD_MS   300                /* 攒够这么多才开口。旧值 600，网络稳可以 300（调研 05 §1.4） */
#define PAU_PLAY_AHEAD_STEP 150                /* 每断流一次多攒这么多 */
#define PAU_PLAY_AHEAD_MAX  900
#define PAU_PLAY_WAIT_MS    8000               /* 一直等不到数据就算失败。没查到出处，待联调定 */
#define PAU_PLAY_BAD_MAX    8                  /* 连着这么多包解不开就算失败（约 0.5 s） */
#define PAU_EDGE_MS         5                  /* 声音起落的斜坡，短到听不出、长到没有「咔」 */
#define PAU_FADE_STOP_MS    30                 /* 喊停时渐弱 20–50 ms（调研 08 §3.8） */

typedef struct {
    uint8_t *pk;  uint32_t pk_cap, pk_r, pk_used;       /* 包队列：2 字节长度 + 内容 */
    uint32_t pk_smp;                                    /* 排队的包一共多少点 */
    int16_t *pcm; uint32_t pcm_cap, pcm_r, pcm_used;    /* 解好的声音 */
    uint32_t gen;                                       /* 换一段就加一，旧的解码结果对不上号就扔 */
    bool     busy;                                      /* 有一包拿去解了还没回来 */
    uint32_t last_dur;

    uint8_t  st, id;
    bool     eof, spoke;                                /* spoke = 这一段已经出过声 */
    uint32_t ahead, wait;
    uint16_t bad_run;

    float    env, env_step;
    int16_t  last;                                      /* 最后送出去的一点，硬切时用来消「咔」声 */
    bool     cut;

    struct { uint8_t id, st; } ev[4];
    uint8_t  ev_n;
    uint32_t starves, lost, bad;                        /* 累计：断流次数、丢包、坏包 */
} pau_player_t;

/* 一包 Opus 有多少点（48 kHz），不合法返回 −1。看第一个字节就知道（RFC 6716 §3.1） */
int pau_opus_dur(const uint8_t *pkt, uint32_t n);

void pau_player_init(pau_player_t *p, uint8_t *pk, uint32_t pk_cap, int16_t *pcm, uint32_t pcm_cap);

/* 正在放别的就先切掉（旧的那段报 STOPPED） */
void pau_player_open(pau_player_t *p, uint8_t id);
/* n = 0 表示这里丢了一包，解码器会补一段。满了返回 PN_E_AGAIN */
int  pau_player_feed(pau_player_t *p, uint8_t id, const uint8_t *pkt, uint32_t n);
int  pau_player_eof(pau_player_t *p, uint8_t id);
void pau_player_stop(pau_player_t *p);
int  pau_player_buffered_ms(const pau_player_t *p);

/* 有包要解而且放得下：返回字节数（0 = 丢包，去补），没有返回 −1 */
int  pau_player_take(pau_player_t *p, uint8_t *buf, uint32_t *gen);
void pau_player_put(pau_player_t *p, uint32_t gen, const int16_t *pcm, int n /* ≤ 0 = 解不开 */);

void pau_player_pull(pau_player_t *p, int16_t *dst, int n);       /* 总是填满 n 点，没东西就是静音 */
bool pau_player_event(pau_player_t *p, uint8_t *id, pn_play_st_t *st);
bool pau_player_busy(const pau_player_t *p);                      /* 还有一段没放完 */
bool pau_player_speaking(const pau_player_t *p);                  /* 已经开口、还没说完（断流的空当也算） */

#ifdef __cplusplus
}
#endif
