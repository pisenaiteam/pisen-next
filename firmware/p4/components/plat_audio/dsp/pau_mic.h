/*
 * pau_mic.h —— 四颗麦变成一路：高通 → 找出坏麦 → 合路 → 自动增益 → 限幅。
 * 每 10 ms 调一次 pau_mic_run()。纯 C。
 *
 * 合路有两种，按用途选：
 *   平均   「说一句」用。人对着屏说话，声音同时到四颗麦，零延时相加就是对准正前方。
 *   选一路 「听记」「旁听」用。背夹多半平放在桌上，声音从侧面来，四颗麦先后差最多 53.6 mm
 *          （调研 08 §3.7），直接相加会在 4 kHz 附近互相抵消，辅音听不清。
 *          所以挑说话时最响的一颗；换麦的规则照调研 05 §4.9。
 */
#pragma once
#include "pau_dsp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PAU_FS    16000
#define PAU_BLK   160              /* 一块 = 10 ms */
#define PAU_NMIC  4                /* 下标 0–3 = MK1–MK4；0 和 1 同一根数据线，2 和 3 同一根 */

/* ---------- 参数。标「待样机定」的都是先取的起点，没有规格书出处 ---------- */
#define PAU_HPF_HZ          100.0f /* 待样机定。去掉手摸机身和桌面的低频 */
#define PAU_HEALTH_BLKS     10     /* 每 100 ms 判一次坏麦 */
#define PAU_FLAT_N          5      /* 连着 0.5 s 一动不动 = 这根线没数据 */
#define PAU_COPY_N          10     /* 连着 1 s 和同线另一颗一模一样 = 有一颗没工作 */
#define PAU_COPY_MIN_LSB    4.0f   /* 太安静时不判 */
/* 坏麦那一路会照抄同线的另一颗（调研 08 §3.7）。报告给的判据是相减 ≤ 1 LSB；
 * 但麦自身底噪 −91 dBFS(A) 约 0.65 LSB，两颗好麦在安静房间里相减也只有 1 LSB 上下，会误判。
 * 照抄出来的数据应该完全相同，所以收紧到 0.5 LSB，响的时候放宽到 1%。待样机断开 R633 验证。 */
#define PAU_COPY_LSB        0.5f
#define PAU_COPY_RATIO      0.01f
#define PAU_ODD_N           20     /* 连着 2 s 和别的麦差太多 = 坏了或被捂住 */
#define PAU_ODD_DB          12.0f  /* 待样机定 */
#define PAU_ODD_FLOOR_DB    (-75.0f) /* 都比这安静时不判 */
#define PAU_PICK_FIRST_BLKS 200    /* 攒够 2 s 说话声后第一次选麦（调研 05 §4.9） */
#define PAU_PICK_BLKS       100    /* 之后每 1 s 比一次（同上） */
#define PAU_PICK_RATIO      1.995f /* 别的麦要响 3 dB（同上） */
#define PAU_PICK_TIMES      3      /* 而且连续 3 次（同上） */
#define PAU_FLOOR_N         15     /* 底噪 = 最近 1.5 s 里最安静的 10 ms */
#define PAU_VOICE_DB        9.0f   /* 比底噪高这么多才算有人说话。待样机定 */
#define PAU_GAIN_START_DB   26.0f  /* 第一次开麦时的增益。待样机定 */
#define PAU_GAIN_MIN_DB     0.0f
#define PAU_GAIN_FALL_DB_S  20.0f  /* 太响时增益每秒最多降多少；更急的交给限幅 */
#define PAU_MIC_CEIL_DB     (-1.0f)

typedef struct {
    float target_db;               /* 说话声较响的部分调到这个音量 */
    float max_gain_db;
    float rise_db_s;               /* 太轻时增益每秒最多升多少 */
    bool  best;                    /* true = 选一路，false = 平均 */
} pau_profile_t;

/* 下标是 pn_mic_use_t。只编一份声音：同时开几个用途时用编号小的那个的设定（听记优先） */
extern const pau_profile_t PAU_PROFILE[4];

enum { PAU_BAD_FLAT = 1, PAU_BAD_COPY = 2, PAU_BAD_ODD = 4 };

typedef struct {
    const pau_profile_t *pf;
    pau_biquad_t hp[PAU_NMIC];
    bool     fresh;                /* 刚开麦：第一块用来给高通定初值 */

    int16_t  lo[PAU_NMIC], hi[PAU_NMIC];
    float    we[PAU_NMIC], wd[PAU_NMIC / 2];
    int      wn;
    uint8_t  cnt[PAU_NMIC][3];
    uint8_t  bad[PAU_NMIC];        /* PAU_BAD_xxx；0 = 正常 */

    float    wt[PAU_NMIC];         /* 现在的合路权重 */
    float    acc[PAU_NMIC];
    int      acc_n;
    int8_t   pick, lead;           /* 选中的麦；正在领先的麦。-1 = 没有 */
    uint8_t  lead_n;

    float    gain_db, g;
    float    speech_db;            /* 说话声的音量（加增益之前） */
    float    mins[PAU_FLOOR_N], cur_min;
    int      mins_n, mins_i, cur_n;
    bool     active;               /* 这一块有人在说话 */

    pau_lim_t lim;
    float    lv[10];               /* 最近 100 ms 输出的均方 */
    int      lv_i;

    float    x[PAU_NMIC][PAU_BLK], y[PAU_BLK];   /* 草稿。放这里是因为收音任务的栈只有 6 KB */
} pau_mic_t;

void pau_mic_init(pau_mic_t *m);
void pau_mic_start(pau_mic_t *m);                 /* 每次开麦调。坏麦结论和增益沿用上一次的 */
void pau_mic_uses(pau_mic_t *m, uint32_t mask);   /* 1 << pn_mic_use_t 的组合 */

/* raw：160 个时刻 × 4 颗，按 MK1 MK2 MK3 MK4 交错。out：160 点。
 * freeze = 喇叭正在说话：不学习（增益、底噪、选麦都停在原处），声音照常出来。 */
void pau_mic_run(pau_mic_t *m, const int16_t *raw, int16_t *out, bool freeze);

int     pau_mic_level(const pau_mic_t *m);        /* 最近 100 ms 输出的音量，dBFS，最低 −96 */
uint8_t pau_mic_usable(const pau_mic_t *m);       /* 能用的麦，位 0 = MK1。0 = 全坏 */

#ifdef __cplusplus
}
#endif
