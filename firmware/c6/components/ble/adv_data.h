/* adv_data.h —— 拼广播包（docs/02-协议.md 1.1）。纯 C，宿主可测。 */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define ADV_MAX       31        /* 传统广播一包的上限 */
#define ADV_COMPANY   0xFFFF    /* 开发期占位；正式公司号要向蓝牙技术联盟申请，还没办（docs/02 1.1） */
#define ADV_PROTO_VER 1

size_t adv_build(uint8_t out[ADV_MAX], uint8_t status, const uint8_t tail[2]);
/* 名字放不下就截短，并按规范改用「短名字」类型 */
size_t adv_build_rsp(uint8_t out[ADV_MAX], const char *name);
