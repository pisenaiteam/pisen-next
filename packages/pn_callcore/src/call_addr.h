/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 这段文字里有没有地址、楼层、门牌、地标。常备指令用它决定能不能在没弄清对方是谁之前说出去，宁可多判。
 * 由旧固件 call_agent/src/call_addr.c 拆出，2026-12 改过：补了小区、商圈、岗亭一类词，去掉「路上小心」「信号不好」这类误判。
 */
#pragma once
#include <stdbool.h>

bool call_addr_has(const char *text);
