/*
 * 电话助手·场景（常备指令）存储（F1，架构文档 §5.2）。
 *
 * 一条场景 = 机主给某类来电的可复用指令，例如「外卖放门口，不用敲门」。存 <DATA>/call/scenes.json：
 *   {"schema":"backclip.scene/0.1","scenes":[{…场景…},…]}
 * 单条场景 JSON（App / 推送 / 文件里同一形状）：
 *   {"schema":"backclip.scene/0.1","id":"s3","name":"外卖放门口","intent":"delivery",
 *    "keywords":["外卖","送餐"],"instruction":"……","say_example":"……",
 *    "source":{"seq":12,"learned_at":1761800000,"by":"extract|typed|app"},
 *    "status":"draft|confirmed","uses":3,"last_used":1761900000,"has_address":true}
 * 第 2 轮 N5：另有 "preference"（可复用偏好）与 "address"（地址 / 地标 / 楼层 / 门牌）两个字段，instruction 是显示用全文。
 * has_address = 给了 true、或 address 非空、或旧数据（两个分字段都空）的 instruction / 示例 / 名字里认出地址。
 * 注入：猜测阶段只注入 preference（旧数据 has_address=false 才注入 instruction，true 则不注入）；意图确认且
 * status=confirmed（采用即授权，产品决定）才加 address。不再按关键词剥小句。
 *
 * 上限：≤32 条（含草稿），草稿 ≤8 条，草稿 7 天未采用自动删除（init / list / add_draft 时清理，未对时不清理）。
 * 意图用英文代码 delivery（外卖）/express（快递）/sales/work/friend/scam/other；入参也接受中文名
 * （外卖/快递/推销/工作/亲友/诈骗嫌疑/其他，以及 ca_dialog 的「快递外卖」= delivery）。
 *
 * 线程：内部互斥锁，可在任意任务调用；put/remove/mark_used/add_draft 会整文件写回（见 call_store.h 的写入说明）。
 * 内存：场景表常驻 PSRAM（32 × sizeof(call_scene_t)，约 30 KB）。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "call_store.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CALL_SCENE_SCHEMA        "backclip.scene/0.1"
#define CALL_SCENE_FILE          "scenes.json"
#define CALL_SCENE_MAX           32
#define CALL_SCENE_DRAFT_MAX     8
#define CALL_SCENE_DRAFT_TTL_S   (7 * 24 * 3600)
#define CALL_SCENE_KEYWORDS_MAX  8

/* 字段上限：字符数（UTF-8 字符）与对应的定长缓冲字节数 */
#define CALL_SCENE_ID_LEN        16    /* s<n>，或 App 给的 [A-Za-z0-9_-]，≤15 字节 */
#define CALL_SCENE_NAME_CHARS    20
#define CALL_SCENE_NAME_LEN      64
#define CALL_SCENE_INTENT_LEN    12
#define CALL_SCENE_KEYWORD_CHARS 10
#define CALL_SCENE_KEYWORD_LEN   32
#define CALL_SCENE_INSTR_CHARS   120
#define CALL_SCENE_INSTR_LEN     384
#define CALL_SCENE_EXAMPLE_CHARS 60
#define CALL_SCENE_EXAMPLE_LEN   192
#define CALL_SCENE_BY_LEN        8

/* 提示词里的索引行与常备指令段的上限 */
#define CALL_SCENE_INDEX_ITEMS   6
#define CALL_SCENE_INDEX_CHARS   30

typedef enum {
    CALL_SCENE_DRAFT = 0,
    CALL_SCENE_CONFIRMED = 1,
} call_scene_status_t;

typedef struct {
    char id[CALL_SCENE_ID_LEN];
    char name[CALL_SCENE_NAME_LEN];
    char intent[CALL_SCENE_INTENT_LEN];                       /* 英文代码 */
    char keywords[CALL_SCENE_KEYWORDS_MAX][CALL_SCENE_KEYWORD_LEN];
    uint8_t n_keywords;
    char instruction[CALL_SCENE_INSTR_LEN];                   /* 必填 */
    char say_example[CALL_SCENE_EXAMPLE_LEN];                 /* 可空 */
    uint32_t src_seq;                                         /* source.seq：学自哪通纪要，0 = 无 */
    int64_t learned_at;                                       /* source.learned_at；草稿过期按它算 */
    char src_by[CALL_SCENE_BY_LEN];                           /* source.by：extract | typed | app */
    call_scene_status_t status;
    uint32_t uses;
    int64_t last_used;
    bool has_address;                                         /* 有地址部分（2026-10-30） */
    /* 第 2 轮 N5：分字段。preference = 可复用偏好（放门口不敲门），address = 地址 / 地标 / 楼层 / 门牌；
     * instruction 保留为显示用全文。两个都空 = 旧数据，只能整条用 instruction */
    char preference[CALL_SCENE_INSTR_LEN];
    char address[CALL_SCENE_INSTR_LEN];
} call_scene_t;

/* 读 scenes.json（不存在 = 空表），清理过期草稿。io 被复制；可重复调用（重新读盘）。 */
esp_err_t call_scene_init(const call_store_io_t *io);

/* {"scenes":[…]}：全部场景（已采用在前，再草稿；各自按 last_used/learned_at 新的在前）。*out 调用者释放。 */
esp_err_t call_scene_list(cJSON **out);

/*
 * 新建 / 修改 / 采用草稿（op scene_put 的入参原样传进来）：
 *   {"scene":{…}}                         新建（id 为空或不存在时自动生成 s<n>）或整条修改（id 已存在）；
 *                                         App 新建默认 status=confirmed、source.by=app；uses/last_used 由设备维护，忽略入参
 *   {"id":"s3","status":"confirmed"}      只改状态（采用草稿 / 退回草稿）
 * 成功 *out = {"scene":{…}}；失败返回 ESP_ERR_INVALID_ARG / ESP_ERR_NO_MEM / ESP_ERR_NOT_FOUND，
 * *out = {"error":"<原因码>"}：bad_schema | bad_field:<名> | too_long:<名> | full | drafts_full | not_found。
 */
esp_err_t call_scene_put(const cJSON *req, cJSON **out);

/* 删除；不存在返回 ESP_ERR_NOT_FOUND。 */
esp_err_t call_scene_remove(const char *id);

/*
 * 匹配：意图确认后调用。只看 status=confirmed 的场景。intent 为外卖或快递（含 ca_dialog 的「快递外卖」）时
 * delivery 与 express 两类都候选：先看 first_utterance（对方第一句，可 NULL）更像快递（快递/顺丰/丰巢/驿站…）
 * 还是外卖（外卖/美团/饿了么/送餐…），类别对得上的优先；再按关键词命中数，再按 last_used 新的优先。
 * 其他意图只看同意图的场景。
 * 命中返回 true 并复制到 *out（out 可 NULL）。不改 uses（办结时调 call_scene_mark_used）。
 */
bool call_scene_match(const char *intent, const char *first_utterance, call_scene_t *out);

/* 按常备指令办结一次：uses++、last_used=now，写盘。 */
esp_err_t call_scene_mark_used(const char *id);

/*
 * 意图未确认前给提示词的一行索引：已采用的场景，≤6 条、每条 ≤30 字，形如
 *   「已有常备指令：外卖（外卖放门口）；快递（不放丰巢放货架）」
 * 没有已采用场景时写空串。返回写入的字节数（不含结尾 0）。
 */
size_t call_scene_index_line(char *buf, size_t cap);

/*
 * 匹配到场景后注入 {scenes} 槽位的常备指令段（§5.2）：
 *   「【常备指令·<name>】<instruction>。可以这样说：「<say_example>」。对方是<意图中文>时直接按此答复并道别，不要再问<…>。」
 * 截断按 UTF-8 边界。返回写入字节数。
 */
size_t call_scene_prompt_block(const call_scene_t *s, char *buf, size_t cap);
/* with_address = false（意图还是猜测）：只用 preference；旧数据 has_address=true 时返回 0（不注入）。
 * with_address = true（意图确认、场景已采用）：preference + 地址；旧数据用 instruction 全文 */
size_t call_scene_prompt_block_ex(const call_scene_t *s, bool with_address, char *buf, size_t cap);

/*
 * 结束后抽取任务产出的草稿（§7）：draft 为单条场景 JSON（status 强制为 draft，source.by 缺省 extract）。
 * 与已有场景同意图且同名、或指令完全相同时不重复建（*out = {"scene":已有,"dup":true}）。
 * 草稿已满 8 条时先删最旧的草稿。成功 *out = {"scene":{…}}。
 */
esp_err_t call_scene_add_draft(const cJSON *draft, cJSON **out);

/* 单条场景 ↔ JSON（推送 scene_draft 帧、App 往返用）。to_json 返回新对象，调用者释放。 */
cJSON *call_scene_to_json(const call_scene_t *s);

/* 意图：英文代码或中文名 → 英文代码（不认识返回 NULL）；英文代码 → 中文名（不认识返回 "其他"）。 */
const char *call_scene_intent_code(const char *intent);
const char *call_scene_intent_label(const char *code);

/* 已登记条数（含草稿）与草稿数；宿主测试与 callai status 用。 */
size_t call_scene_count(size_t *drafts);

/* 释放内存（宿主测试用）。 */
void call_scene_deinit(void);

#ifdef __cplusplus
}
#endif
