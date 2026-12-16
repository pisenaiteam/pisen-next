/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 一通电话的会话：谁打来的 → 先响本人还是交给 AI → 跟对方说话 → 挂断后的要点和待办。
 * 不联网、不放音、不碰电话：要做的事都作为输出交给宿主，宿主做完再喂回来。由旧固件 call_agent/src/call_agent.c 的
 * 主流程重写（原来和蓝牙、识别、合成、写盘混在一个任务里）。
 *
 * 【开始】{"call_id","backend":"ancs|phone|relay|sim","stage":"ring|ai","app":"system|other","demo",
 *   "number","name","contact":名字是手机电话本给的,"can":位同 docs/02 第 10 节,"cfg":{协议的 call_cfg},
 *   "brain":能不能让 AI 接（没网、没配语音服务 = false）,"remote":对话在云端跑、这里只管来电屏,
 *   "owner":"free|busy|dnd","owner_note":"在开会","free_at":epoch 秒,"busy_call":手上已经有一通,
 *   "ends":宿主知不知道电话什么时候结束（iPhone 通知给不了 = false）,"mode":"auto|typed",
 *   "settings":{只对这一通生效的对话设置},"epoch":现在,"tz_min","seed"}
 *
 * 【喂入】{"ev":…}
 *   info      来电信息或本人状态变了：number name contact can owner owner_note free_at busy_call brain
 *   active    {"by":"owner|ai|guess"} 接通了。guess = 通知没了，猜是本人在手机上接的
 *   ended     {"reason":"remote|local|rejected|missed|handed_over|lost"}
 *   hear      {"text","partial","who":"peer|owner","fail"} 识别出一句；text 空 = 有声音没字；fail = 识别服务出错；who 只在旁听时用
 *   talking   {"on"} 对方开始 / 停止说话
 *   model     {"id","text"} / model_fail {"id"}    对应 ask
 *   said      {"id","ok"}                          对应 say，念完或没念成都要报
 *   op        {"op","ok","err"}                    对应 phone
 *   cmd       {"cmd","arg","drop","raw","cid"}     背夹或手机上按的，cmd 同协议 call_cmd。cid = 打字消息的编号，60 秒内重复的不念第二遍
 *   typing    本人正在打字
 *   link      {"up"}                               宿主自己断网了 / 又通了
 *   note      {"text"}                             挂断后口述的一句，并进纪要
 *   tick      到 deadline 了
 *
 * 【吐出】{"do":…}
 *   state     phase name number label by reason can handoff_ms started dur_ms repeat demo（对应 call_put）+ tier mode listening risk
 *   line      {"seq","who","text","partial","st"} 同 seq 再来 = 更新；text 空 = 撤掉。st 只有本人打的字有
 *   options   {"turn","options","deadline_ms"} 打字模式在等本人；deadline_ms = 0 = 不等了。候选可能晚一点才有
 *   alert     {"reason","deadline_ms"} 请本人接；deadline_ms = 0 = 撤掉
 *   cmd_done  {"cmd","ok","err","seq","cid"}
 *   tip       {"code","text"} 提示本人的一句话
 *   say       {"id","text","voice","who","kind"} 念给对方听    stop_say {"id"}
 *   ask       {"id","kind","tier","messages":[{"role","text"}],"json","max_tokens","temperature","timeout_ms","backup"}
 *             问模型；backup = 上一次没成，换备用模型    cancel_ask {"id"}
 *   phone     {"op":"answer|reject|handoff|hangup|takeover|speaker|listen","on","drop","sms"}
 *   summary   {"final",name label outcome lines todos dur_ms intent risk report transcript stats ops}，先来一份规则拼的，模型整理完再来一份
 *             final 的。ops = 要写进 call_book 的操作
 *   done      可以放掉了（还想接 note 就先留着）
 */
#pragma once
#include <stdint.h>

#include "cJSON.h"
#include "call_book.h"

typedef struct call_session call_session_t;

/* now = 宿主的单调时钟，毫秒。失败返回 NULL：bad_field:<名> / no_mem。book 会多留一份引用，通话中宿主换新的一份也不影响这通 */
call_session_t *call_session_new(call_book_t *book, const cJSON *start, int64_t now, ca_err_t *err);
void call_session_free(call_session_t *s);

/* NULL = 收下了；否则是事件本身不对（bad_field:…）。命令做不了不算这里的错，走 cmd_done */
const char *call_session_feed(call_session_t *s, const cJSON *ev, int64_t now);
/* 下一条输出，调用者 free；没有了返回 NULL */
char *call_session_next(call_session_t *s);
/* 到这个时刻要喂一次 tick，-1 = 不用 */
int64_t call_session_deadline(const call_session_t *s);
