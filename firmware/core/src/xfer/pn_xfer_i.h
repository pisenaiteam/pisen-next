/*
 * pn_xfer_i.h —— 文件收发（pn_xfer.c）和上行语音（pn_voice.c）之间的两句话。
 *
 * 两个模块共用一条大数据通道。说话等不得：语音还有没发出去的，文件就让着；语音发空了回头叫文件接着发。
 */
#pragma once
#include "pn_internal.h"
#include "pn_diag_gen.h"

bool pn_voice_pending(pn_core_t *c);    /* 有语音包卡在手里没发出去 */
void pn_xfer_kick(pn_core_t *c);        /* 语音发空了，文件可以接着发 */
