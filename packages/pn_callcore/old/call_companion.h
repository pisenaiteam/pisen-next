/*
 * 电话助手·通话控制与设置（架构文档 §3.2、§4）。
 *
 * 放在独立组件 call_assist（两种构建都有）而不是 call_agent：ble 构建不引入 call_agent / call_hfp / call_record，
 * 但 system_ui 的操作表和 http_server 的 /api/op 两种构建都要链接这些符号。
 *
 * 分工：
 *   - call_companion_*、call_persona_voice_*：F2 实现，文件放 components/common/call_agent/src/call_companion.c
 *     （call_agent/CMakeLists.txt 已写好「文件存在就编」）。call_assist 里的 src/call_companion_stub.c 只在
 *     「非 callsec 构建」或「call_agent/src/call_companion.c 还不存在」时编，所以 F2 只需新增该文件，不必改 CMake。
 *     桩全部返回 ESP_ERR_NOT_SUPPORTED，操作层翻译成 {"ok":false,"error":"no_callsec"}。
 *   - call_settings_* / call_pair_code / call_local_ip：F1 实现（call_assist/src/call_settings.c，NVS 命名空间 "callagent"）。
 *
 * 错误约定（操作层 hv_call_ops.c 据此填 error）：
 *   ESP_ERR_NOT_SUPPORTED → "no_callsec"；ESP_ERR_INVALID_STATE → "no_call"（不在通话中）；
 *   ESP_ERR_INVALID_ARG → "bad_arg"；其余 → esp_err_to_name。带 *out 的函数也可自己在 *out 里放 {"error":"…"}，优先采用。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- F2 实现（F1 先给桩） */

/* 机主打字（协议 v0.2）：raw=false 经改写再念，raw=true 原文念。≤200 个 UTF-8 字符（超出 too_long，不截断）；
 * 入队即返回 *out = {"accepted":true,"msg_id":n,"queued":k}，进度随 call_text owner 帧（queued/rewriting/speaking/
 * spoken/failed/cancelled）推送。失败 *out = {"error":"too_long|queue_full|no_call|no_mem|busy"}。 */
esp_err_t call_companion_say(const char *text, bool raw, cJSON **out);
/* 机主正在打字（typed 模式）：回退截止至少延到现在 + 10 s，总共不超过对方说完后 30 s。*out = {"deadline_ms":剩余}，
 * 不在等机主时 deadline_ms = 0。不在通话中返回 INVALID_STATE。 */
esp_err_t call_companion_typing(cJSON **out);
/* 模式："auto" | "typed" | "listen"。通话中改本通，否则改默认（写设置）。 */
esp_err_t call_companion_set_mode(const char *mode);
/* 当前通话快照：{phase,number,caller,intent,mood,mode,turn,seq,persona_id,scene_id}（ip、pair_code 由操作层补）。
 * 不在通话中也要返回 ESP_OK 与 phase="idle"（App 用 call_state 验配对码）；返回 NOT_SUPPORTED / INVALID_STATE 时
 * 操作层自己拼 {phase:"idle",mode:<默认模式>}。 */
esp_err_t call_companion_state(cJSON **out);
esp_err_t call_companion_takeover(void);
esp_err_t call_companion_hangup(void);
/* 开场白：≤40 字，"" 恢复默认。F2 存 NVS callagent/opener（键名 "opener"，F1 的 call_settings_opener 读同一个键）。 */
esp_err_t call_companion_opener_set(const char *text);

/* 人设音色：voice_cloud 现无按单次合成指定音色的接口（只有全局 tts_voice），由 F2 决定做法
 * （例如本通 voice_cloud_config_set 临时切换、结束时恢复）。voice 为空或 NULL 时 begin 什么也不做。 */
esp_err_t call_persona_voice_begin(const char *voice);
void call_persona_voice_end(void);

/* ---------------------------------------------------------------- F1 实现：设置（NVS callagent/settings，JSON 串） */

#define CALL_SETTINGS_INTERESTS_CHARS 120
#define CALL_SETTINGS_INTERESTS_LEN   384   /* 120 个汉字的 UTF-8 */

typedef struct {
    char sales_mode[8];        /* "probe"（默认，探询）| "block"（1 轮结束） */
    uint8_t sales_max_turns;   /* 1..12，默认 6 */
    uint8_t typed_wait_s;      /* 5..60，默认 15：typed 模式等机主打字的上限 */
    bool learn_my_calls;       /* 默认 true：机主自己接时旁听转写学习 */
    char mode[8];              /* 默认模式 "auto" | "typed" | "listen"，默认 auto */
    char interests[CALL_SETTINGS_INTERESTS_LEN];   /* 「我关心：…」，≤120 字，可空 */
    char voice[32];            /* 电话默认音色（TTS 音色名，如 Cherry / Dylan）；空 = 背夹全局默认。人设设了音色以人设为准（10-30） */
} call_settings_t;

/* 默认值 */
void call_settings_defaults(call_settings_t *s);
/* 读 NVS 到内存（开机调一次；没存过 = 默认值）。 */
esp_err_t call_settings_load(void);
/* 取当前值（内存副本，任意任务可调）。 */
void call_settings_get(call_settings_t *out);
/* 整体写入（校验后存 NVS）。 */
esp_err_t call_settings_set(const call_settings_t *s);

/* 当前生效的开场白（只读，call_settings_get 带出）：NVS callagent/opener，没有则 CONFIG_CALL_AGENT_GREETING。
 * 人设的 greeting 是按来电覆盖，不在这里。返回写入长度。 */
size_t call_settings_opener(char *buf, size_t cap);

/* JSON 编解码（纯逻辑，宿主可测）：
 * to_json → {"sales_mode","sales_max_turns","typed_wait_s","learn_my_calls","mode","interests"}；
 * apply_json：只改 patch 里出现的字段（op call_settings_set 是部分更新），校验失败返回 INVALID_ARG 且 *err 为
 * "bad_field:<名>" / "too_long:interests"，inout 不变。 */
cJSON *call_settings_to_json(const call_settings_t *s);
esp_err_t call_settings_apply_json(const cJSON *patch, call_settings_t *inout, const char **err);

/* ---------------------------------------------------------------- F1 实现：局域网通道 */

/* 局域网 hello（纯 JSON，宿主可测）：{"protocol","release","mode","device_name","link":"lan","ops":[…操作表…,"hello"],
 * "pushes":[…]}。ops_frag = 操作表 JSON 片段（"a","b" 形式，不带方括号）。调用者释放。 */
cJSON *call_lan_hello_json(const char *ops_frag, const char *release, const char *mode, const char *device_name,
                           int protocol);

/* /api/op 慢操作（第 2 轮 N4）：5 s 内没做完的回包 {"ok":false,"error":"busy","op_pending":true,"op_id":n}；
 * 做完推 op_done 的字段 {op_id, request_op, success, error?}（帧外壳占用 op / ok，故不用这两个名字）。调用者释放 */
cJSON *call_lan_busy_pending_json(uint32_t op_id);
/* 慢操作的所有权交接（第 3 轮 N9，纯逻辑、宿主可测）。state 初值 CALL_LAN_OP_WAITING。
 * - handler 等到超时：先把回包要用的字段（op 名、op_id）拷出并构造好回包，再调 abandon；返回 true = 工作任务接管，
 *   handler 此后不得再碰该单（包括请求体）；false = 工作任务已先做完，handler 照常回包并释放。
 * - 工作任务做完调 complete：true = handler 还在等（交回 handler 回包并释放）；false = handler 已放弃，
 *   由工作任务推 op_done 并释放。两边各 CAS 一次，恰好一方拥有。 */
#include <stdatomic.h>
enum { CALL_LAN_OP_WAITING = 0, CALL_LAN_OP_DONE, CALL_LAN_OP_ABANDONED };
bool call_lan_handoff_abandon(atomic_int *state);
bool call_lan_handoff_complete(atomic_int *state);
cJSON *call_lan_op_done_json(uint32_t op_id, const char *request_op, bool success, const char *error);

/* 6 位数字配对码（NVS callagent/pair，首次调用生成；生成失败时返回本次开机的临时码）。永不为 NULL。 */
const char *call_pair_code(void);
/* Wi-Fi STA 的 IPv4 文本（未连上返回 ESP_ERR_INVALID_STATE，buf 写空串）。 */
esp_err_t call_local_ip(char *buf, size_t cap);

#ifdef __cplusplus
}
#endif
