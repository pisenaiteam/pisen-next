#pragma once
#include <stdbool.h>
#include <stdio.h>
#include "plat_audio.h"

extern int t_fail;
#define T(ok, fmt, ...) do { const bool ok_ = (ok); t_fail += !ok_; \
    printf("AUDIO-TEST %s " fmt "\n", ok_ ? "PASS" : "FAIL", ##__VA_ARGS__); } while (0)

/* 测试自己用的编码器：造给喇叭放的 Opus 包 */
void *t_enc_open(int frame_ms, int complexity);
int   t_enc(void *enc, const int16_t *pcm, int n, uint8_t *out, int cap);
void  t_enc_close(void *enc);
void  t_codec_bench(void);
void  t_voice(int16_t *out, int n);                     /* 16 kHz，像说话的声音 */
