/*
 * plat_audio.h —— 四颗麦和喇叭。核心只认 pn_audio_port_t，这里多出来的给 main 接线和自检用。
 *
 *   收音  I2S0 PDM ─► 收音任务（每 10 ms：去直流、剔坏麦、合路、增益）─► 编解码任务（60 ms 一包）─► 各出口
 *   放音  核心 feed ─► 编解码任务（解成 48 kHz）─► 放音任务（音量、限幅）─► I2S1 ─► MAX98357A
 *
 * 边放边听（半双工，调研 05 §4.9；这块板不做回声消除）：
 *   用途            喇叭在说话时
 *   REC  听记       照录。要不要同时放声音由核心决定
 *   ASK  说一句     收到的是静音包，时间照走。声音一停就放开：按住键就要开口，宁可混进一点尾音，不能吃掉第一个字
 *   LISTEN 旁听     同上，放完再等 200 ms 才放开
 *   「说话」指 play_open 放的内容，断流的空当也算；提示音（tone）不压麦。
 *   所以核心要打断 AI 时先 play_stop 再 mic_open，大约 0.1 s 后就是真声音。
 */
#pragma once
#include "plat_common.h"
#include "pau_meas.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 麦或喇叭起不来也返回 ESP_OK，对应的端口函数回 PN_E_UNSUPPORTED，能力位报关 */
esp_err_t plat_audio_init(void);
const pn_audio_port_t *plat_audio_port(void);

/* 这个用途的麦还要被放音压多少毫秒（按已经收到的数据估，后面还有数据来就会变长）。0 = 正在听 */
int plat_audio_mic_held(pn_mic_use_t use);

/* ---------- main 要接的三根线（bsp 那头的函数见 bsp.h） ---------- */
void plat_audio_set_ceiling(int db);                    /* bl_caps_t.vol_db 原样传进来；没人设时是 −6（按屏亮着算） */
void plat_audio_on_speaker(void (*fn)(bool on));        /* 功放开、关时在放音任务里叫你，用来 bsp_load(BSP_LOAD_SPK, on) */
void plat_audio_quiet(void *unused);                    /* 关机、重启、深睡前：声音收掉、功放关掉、麦停掉，最多 200 ms。之后不再接活 */

typedef struct {
    uint32_t in_lost;           /* 收音来不及取，丢了几个 10 ms（时间轴上已补静音）。× 160 = 采样帧数 */
    uint32_t pkt_dropped;       /* 编码来不及，丢了几个 60 ms */
    uint32_t play_starved;      /* 放音等数据断了几次 */
    uint32_t play_lost, play_bad;   /* 收到的「丢包」标记；解不开的包 */
    uint32_t out_late;          /* 放音任务来不及，喇叭空了几个 10 ms */
    uint32_t enc_n, enc_us_avg, enc_us_max;     /* 编一包 60 ms 用多久 */
    uint32_t dec_n, dec_us_avg, dec_us_max;
    uint32_t in_us_max, out_us_max;             /* 收音、放音任务处理一块 10 ms 的最长时间，不含等待 */
    uint8_t  mic_ok;            /* 能用的麦，位 0 = MK1 */
    int8_t   mic_pick;          /* 选中的麦 0–3，−1 = 用的是平均 */
    int8_t   gain_db;
} plat_audio_stats_t;
void plat_audio_stats(plat_audio_stats_t *out);

/* ---------- 自检 ----------
 * 录 ms 毫秒四颗麦的原始数据到 raw4（ms × 16 × 4 个 int16，按 MK1–MK4 交错，没经过任何处理）。
 * stim 不为空就同时放它，录音第一点 = 激励第一点送进放音缓冲的时刻，所以录到的会晚约 40 ms。
 * 会一直等到录完，只在自检线程里调。录完用 pau_meas.h 算。
 * PN_E_AGAIN = 麦或喇叭正在用，停下再测。
 * PN_E_STATE = 现在的供电不许放 stim 这么响（见 plat_audio_set_ceiling），充电或灭屏再测，别判成喇叭坏。 */
int plat_audio_diag_capture(const pau_stim_t *stim, uint32_t ms, int16_t *raw4);

#ifdef __cplusplus
}
#endif
