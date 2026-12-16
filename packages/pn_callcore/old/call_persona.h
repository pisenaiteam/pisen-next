/*
 * 电话助手·来电人设存储（F1，架构文档 §6）。
 *
 * 一条人设 = 对某个来电人怎么说话：称呼、语气、口头禅、示范句、音色、接听方式。存 <DATA>/call/personas.json：
 *   {"schema":"backclip.persona/0.2","personas":[{…人设…},…]}
 * 单条人设 JSON（App / 推送 / 文件里同一形状）：
 *   {"schema":"backclip.persona/0.2","id":"p_zhang","name":"老张",
 *    "match":{"numbers":["13800001234"],"notes":["张建强"]},
 *    "relation":"friend|family|work|service|stranger","base":"friend",
 *    "call_them":"张胖","self_name":"我","tone":"随意，爱开玩笑，一次一两句",
 *    "phrases":["哈哈行","得嘞"],"examples":["哈哈行，晚上七点体育馆见。"],
 *    "greeting":"喂，张胖？","voice":"Cherry","answer":{"mode":"auto|typed|listen","ring_sec":0},
 *    "disclose":"status|none","learned":[{"text":"叫他老张","from":12,"at":1761800000}],"updated":1761900000}
 *
 * - 内置 6 个模板（warm 亲和 / friend 朋友 / work 工作 / brisk 干脆 / neutral 中性 / calm 冷静），id 即模板名，只读；
 *   用户人设的 base 指向模板，空字段经 call_persona_resolve 继承模板。
 * - ≤64 条；learned ≤10 条（FIFO），App 只能删不能增（persona_put 里 learned 只保留设备已有的条目）。
 * - 号码归一化：去 +86 / 0086 前缀、空格、横线、括号；精确匹配 match.numbers。
 *
 * 线程：同 call_scene（内部锁；写盘函数见 call_store.h）。内存：人设表常驻 PSRAM（64 × 约 3 KB）。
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

#define CALL_PERSONA_SCHEMA        "backclip.persona/0.2"
#define CALL_PERSONA_FILE          "personas.json"
#define CALL_PERSONA_MAX           64
#define CALL_PERSONA_BUILTIN_COUNT 6

#define CALL_PERSONA_NUMBERS_MAX   4
#define CALL_PERSONA_NOTES_MAX     4
#define CALL_PERSONA_PHRASES_MAX   8
#define CALL_PERSONA_EXAMPLES_MAX  4
#define CALL_PERSONA_LEARNED_MAX   10
#define CALL_PERSONA_PROMPT_MAX    600   /* prompt_block 输出上限（字节，含结尾 0 前） */

/* 字段：字符数上限 / 缓冲字节数 */
#define CALL_PERSONA_ID_LEN        24    /* [A-Za-z0-9_-]，空则自动生成 p<n> */
#define CALL_PERSONA_NAME_CHARS    12
#define CALL_PERSONA_NAME_LEN      40
#define CALL_PERSONA_NUMBER_LEN    24    /* 归一化后的数字串（可带开头 +） */
#define CALL_PERSONA_NOTE_CHARS    12
#define CALL_PERSONA_NOTE_LEN      40
#define CALL_PERSONA_TAG_LEN       12    /* relation / base / answer.mode / disclose */
#define CALL_PERSONA_CALL_CHARS    10
#define CALL_PERSONA_CALL_LEN      32    /* call_them / self_name */
#define CALL_PERSONA_TONE_CHARS    40
#define CALL_PERSONA_TONE_LEN      128
#define CALL_PERSONA_PHRASE_CHARS  12
#define CALL_PERSONA_PHRASE_LEN    40
#define CALL_PERSONA_EXAMPLE_CHARS 40
#define CALL_PERSONA_EXAMPLE_LEN   128
#define CALL_PERSONA_GREET_CHARS   30
#define CALL_PERSONA_GREET_LEN     96
#define CALL_PERSONA_VOICE_LEN     32    /* TTS 音色名，ASCII */

typedef struct {
    char text[CALL_PERSONA_PHRASE_LEN];
    uint32_t from;      /* 学自哪通纪要 seq（最近一次） */
    int64_t at;
    uint8_t hits;       /* 在几通电话里出现过（2026-10-30）：≥2 才算稳定口头禅、才注入提示 */
} call_persona_learned_t;

typedef struct {
    char id[CALL_PERSONA_ID_LEN];
    char name[CALL_PERSONA_NAME_LEN];
    char numbers[CALL_PERSONA_NUMBERS_MAX][CALL_PERSONA_NUMBER_LEN];
    uint8_t n_numbers;
    char notes[CALL_PERSONA_NOTES_MAX][CALL_PERSONA_NOTE_LEN];
    uint8_t n_notes;
    char relation[CALL_PERSONA_TAG_LEN];     /* friend|family|work|service|stranger，空 = 未设 */
    char base[CALL_PERSONA_TAG_LEN];         /* 内置模板 id，空 = neutral */
    char call_them[CALL_PERSONA_CALL_LEN];
    char self_name[CALL_PERSONA_CALL_LEN];
    char tone[CALL_PERSONA_TONE_LEN];
    char phrases[CALL_PERSONA_PHRASES_MAX][CALL_PERSONA_PHRASE_LEN];
    uint8_t n_phrases;
    char examples[CALL_PERSONA_EXAMPLES_MAX][CALL_PERSONA_EXAMPLE_LEN];
    uint8_t n_examples;
    char greeting[CALL_PERSONA_GREET_LEN];   /* 可含 {caller} 槽位 */
    char voice[CALL_PERSONA_VOICE_LEN];
    char answer_mode[CALL_PERSONA_TAG_LEN];  /* auto|typed|listen，空 = 跟默认设置 */
    int16_t ring_sec;                        /* answer.ring_sec：≥0；-1 = 未设（继承模板 / 默认） */
    char disclose[CALL_PERSONA_TAG_LEN];     /* status|none，空 = status */
    call_persona_learned_t learned[CALL_PERSONA_LEARNED_MAX];
    uint8_t n_learned;
    int64_t updated;
    bool builtin;                            /* 内置模板（只读） */
} call_persona_t;

/*
 * 人设草稿（协议 v0.2，2026-10-30 验收第 1 轮）：通话后学习产出、等机主一键采用的建议，存 personas.json 的 "drafts" 节，
 * ≤8 条、7 天未处理自动删除（未对时不清理）。三种：
 *   kind="call_them"：「以后叫他张胖？」——改已有人设的 call_them（call_persona_learn 产出）；
 *   kind="tone"     ：「跟老张说话换个语气？」——改已有人设的 tone；
 *   kind="new"      ：「要不要为尾号 1234 建人设？」——没命中人设的号码（call_persona_suggest_new 产出）。
 * persona_list 里的草稿固定为 {id, kind, persona_id, number, call_them, tone, created}（存盘另带 title / from）。
 * 采用：persona_put {"id":"d3","status":"confirmed"}；忽略：persona_remove {"id":"d3"}；
 * App 从草稿新建 / 修改人设时 persona_put {"persona":{…},"from_draft":"d3"} 同时消费该草稿。
 */
#define CALL_PERSONA_DRAFT_MAX     8
#define CALL_PERSONA_DRAFT_TTL_S   (7 * 24 * 3600)
#define CALL_PERSONA_TITLE_LEN     96

typedef struct {
    char id[CALL_PERSONA_ID_LEN];            /* d<n> */
    char kind[12];                           /* call_them | tone | new（旧文件的 rename 读入时拆开） */
    char persona_id[CALL_PERSONA_ID_LEN];    /* rename：改哪条 */
    char number[CALL_PERSONA_NUMBER_LEN];    /* new：归一化号码 */
    char call_them[CALL_PERSONA_CALL_LEN];
    char tone[CALL_PERSONA_TONE_LEN];
    char title[CALL_PERSONA_TITLE_LEN];
    uint32_t from;
    int64_t at;
} call_persona_draft_t;

/* 读 personas.json（不存在 = 空表）。io 被复制；可重复调用。 */
esp_err_t call_persona_init(const call_store_io_t *io);

/* {"personas":[…用户人设…],"builtin":[…6 个模板…],"drafts":[…草稿…],"voices":[…可选音色名…]}。*out 调用者释放。 */
esp_err_t call_persona_list(cJSON **out);

/*
 * 新建 / 修改（op persona_put 入参原样传入）：{"persona":{…}}；或 {"id":"d<n>","status":"confirmed"} 采用草稿
 * （rename 改对应人设的 call_them / tone；new 新建「尾号xxxx」人设），成功同样返回 {"persona":{…}}，草稿删除。
 * id 为空或不存在 → 新建（id 为空时生成 p<n>）；已存在 → 整条替换，但 learned 只保留入参里也出现的已有条目
 * （App 只能删、不能增），updated 由设备写。id 与内置模板重名返回 bad_field:id。
 * 成功 *out = {"persona":{…}}；失败 *out = {"error":"bad_schema|bad_field:<名>|too_long:<名>|full|not_found"}。
 */
esp_err_t call_persona_put(const cJSON *req, cJSON **out);

/* 删除用户人设或草稿（id 为草稿 id 时即「忽略这条建议」）；内置模板或不存在返回 ESP_ERR_NOT_FOUND。 */
esp_err_t call_persona_remove(const char *id);

/*
 * 匹配来电：number 归一化后精确匹配 match.numbers；未命中再用 caller_note（来电人备注 / 电话本名，可 NULL）
 * 精确匹配 match.notes。命中返回 true 并复制原始人设（未继承）到 *out（可 NULL）。
 */
bool call_persona_match(const char *number, const char *caller_note, call_persona_t *out);

/* 号码归一化：去 +86/0086、空格、横线、括号、点。返回写入长度；out 至少 CALL_PERSONA_NUMBER_LEN。 */
size_t call_persona_normalize_number(const char *in, char *out, size_t cap);

/* 空字段继承 base 模板（base 空或不认识按 neutral）：tone/phrases/examples/greeting/voice/answer/disclose/self_name。
 * call_them、name、numbers、learned 不继承。effective 可与 p 相同。 */
void call_persona_resolve(const call_persona_t *p, call_persona_t *effective);

/*
 * 注入 {persona} 槽位的人设段（≤CALL_PERSONA_PROMPT_MAX 字节，且不超过 cap-1；按 UTF-8 边界截断，
 * 优先保留称呼、语气、口头禅，再示范句与 learned）。调用方一般先 resolve 再传进来。返回写入字节数。
 */
size_t call_persona_prompt_block(const call_persona_t *p, char *buf, size_t cap);

/*
 * 通话后学习（§6）：hints = 抽取任务的 persona_hints {"call_them":"…","phrases":["…"],"tone":"…","seq":12}。
 * - phrases：与 learned / phrases 去重后追加进 learned（≤10，满了挤掉最旧的）；
 * - call_them 与现值不同、或 tone 不同：不直接改，存一条 kind=rename 草稿（同一人设已有 rename 草稿则覆盖），
 *   F2 据此出卡片 / 推送，采用走 persona_put {id,status:"confirmed"}；
 * *changed = {"persona_id":"…","learned":[新增条目…],"draft":<草稿 JSON>|null}；没有任何变化时 *changed = NULL、返回 ESP_OK。
 * id 不存在或是内置模板返回 ESP_ERR_NOT_FOUND。
 */
esp_err_t call_persona_learn(const char *id, const cJSON *hints, cJSON **changed);

/*
 * 没命中人设的号码、通话里又有机主本人的话时（§6）：存一条 kind=new 草稿「要不要为尾号 1234 建人设？」。
 * hints 同 learn（可 NULL；取 call_them / tone / seq）。号码已有人设返回 ESP_ERR_INVALID_STATE；同号已有 new 草稿则覆盖。
 * 成功 *draft = 草稿 JSON（调用者释放）。
 */
esp_err_t call_persona_suggest_new(const char *number, const cJSON *hints, cJSON **draft);

/* 能不能当口头禅学：含数字、时间、地点、数量、行动承诺（点 / 号 / 楼 / 见 / 明天 / 今晚 / 别迟到…）的不行 */
bool call_persona_phrase_ok(const char *text);

/* 草稿条数（宿主测试 / 诊断） */
size_t call_persona_draft_count(void);

/* 人设可选音色（voice 字段）：voice_cloud 当前用的 qwen3-tts-flash 系统音色名，按服务商文档整理；
 * 设备不逐个校验音色是否可用（voice_cloud 把名字原样传给合成接口），persona_put 只校验名字格式。 */
const char *const *call_persona_voices(size_t *n);

/* 内置模板（idx 0..5），越界返回 NULL；按 id 查模板返回 NULL 表示不认识。 */
const call_persona_t *call_persona_builtin(size_t idx);
const call_persona_t *call_persona_builtin_find(const char *id);

/* 单条人设 → JSON（调用者释放）。 */
cJSON *call_persona_to_json(const call_persona_t *p);

/* 用户人设条数（不含内置）。 */
size_t call_persona_count(void);

/* 释放内存（宿主测试用）。 */
void call_persona_deinit(void);

#ifdef __cplusplus
}
#endif
