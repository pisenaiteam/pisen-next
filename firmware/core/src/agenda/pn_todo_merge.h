/*
 * pn_todo_merge.h —— 待办的合并，和重复待办的下一次。
 * 纯函数：不碰核心、不看时钟。App（Dart）照同一组样本另写一份，两边结果必须一样，
 * 否则背夹和手机会各留各的。规则见 docs/02-协议.md 第 11 节；样本和逐条说明在 protocol/fixtures/todo_merge.json。
 */
#pragma once
#include "pn_proto_gen.h"

/* base = 两边上次一致时的样子，不知道就传 NULL。clip、phone 可以是 NULL（那一边没有这一条）。
 * out 可以就是 phone（直接合在它上面），不能是另外两个。返回 false = 合并后这一条不该存在，out 不填。 */
bool pn_todo_merge(pn_m_todo_t *out, const pn_m_todo_t *base, const pn_m_todo_t *clip, const pn_m_todo_t *phone);

/* 三组字段、来源、提醒记录都一样。不比 rev 和 updated_at：它们只是记账。 */
bool pn_todo_same(const pn_m_todo_t *a, const pn_m_todo_t *b);

/* 完成了一条重复待办以后，下一次长什么样。now 是完成的时刻（Unix 秒，0 = 没对过时）。
 * 不重复、或者没对过时又没有日期可推，返回 false。 */
bool pn_todo_next(pn_m_todo_t *out, const pn_m_todo_t *t, int64_t now, int tz_min);
