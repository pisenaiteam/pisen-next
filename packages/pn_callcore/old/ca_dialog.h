/*
 * AI 电话秘书：对话控制（纯逻辑，不依赖 ESP-IDF，宿主可测：test_host/test_ca_dialog.c）。
 *
 * 2026-10-23 第 1 版（用户反馈「反复问你叫什么名字、不像人」）：
 *   - 本通「已经问过的问题」计数（称呼 / 事由 / 急不急 / 哪边），开场白也算；问满的写进系统提示「不许再问」；
 *   - 「还可以了解的」待问清单；最近两句 AI 实际说出口的话注入系统提示；识别不清、催促、道别话术轮换。
 * 2026-10-23 第 2 版（「意图识别链路活灵活现一点，更有人味」）：
 *   - 模型每轮多给 intent / confidence / caller_mood / next；这里维护意图状态机：
 *       未知 →（把握 ≥ 0.6）猜测 →（同一意图连续两轮，或把握 ≥ 0.85）确认；
 *       已确认后改口：新意图把握 ≥ 0.85 立即改，否则要连续两轮才改；
 *   - 按意图注入说话风格片段、按情绪注入语气、回应词按意图分组轮换（同一通不连用）、
 *     称呼最多提两次、客服腔禁用、按意图定制收尾；时间感（早上 / 中午 / 下午 / 晚上）、机主情境；
 *   - 模型回复的后处理（去重复问句、删客服腔、按意图收尾、换回应词）集中在 ca_dialog_on_reply，
 *     固件与电脑评估脚本共用同一份代码。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CA_Q_NAME = 0,    /* 称呼 */
    CA_Q_PURPOSE,     /* 事由 */
    CA_Q_URGENCY,     /* 急不急 */
    CA_Q_SOURCE,      /* 哪边找他的（意图未知时的轻问） */
    CA_Q_COUNT,
} ca_q_t;

typedef enum {
    CA_INTENT_UNKNOWN = 0,
    CA_INTENT_DELIVERY,   /* 快递外卖 */
    CA_INTENT_SALES,      /* 推销 */
    CA_INTENT_WORK,       /* 工作 */
    CA_INTENT_FRIEND,     /* 亲友 */
    CA_INTENT_SCAM,       /* 诈骗嫌疑 */
    CA_INTENT_OTHER,      /* 其他 */
    CA_INTENT_COUNT,
} ca_intent_t;

typedef enum {
    CA_ISTATE_UNKNOWN = 0,
    CA_ISTATE_GUESS,      /* 猜测：把握 ≥ 0.6 */
    CA_ISTATE_CONFIRMED,  /* 确认：连续两轮一致或把握 ≥ 0.85 */
} ca_istate_t;

typedef enum {
    CA_MOOD_CALM = 0,     /* 平静 */
    CA_MOOD_URGENT,       /* 着急 */
    CA_MOOD_IMPATIENT,    /* 不耐烦 */
    CA_MOOD_FRIENDLY,     /* 友好 */
    CA_MOOD_ANGRY,        /* 愤怒 */
    CA_MOOD_COUNT,
} ca_mood_t;

typedef enum { CA_ACT_LISTEN = 0, CA_ACT_END, CA_ACT_TRANSFER } ca_act_t;

/* 2026-10-30 打字回复与场景人设（架构文档 §4–§7） */
typedef enum {
    CA_MODE_AUTO = 0,     /* AI 代接：对方说完就答 */
    CA_MODE_TYPED,        /* 我来打字：对方说完给候选、等机主打字，超时才自答 */
    CA_MODE_LISTEN,       /* 旁听学习：AI 不开口，只转写 */
    CA_MODE_COUNT,
} ca_mode_t;

typedef enum { CA_SALES_PROBE = 0, CA_SALES_BLOCK } ca_sales_mode_t;   /* 推销：探询（默认）/ 一句谢绝 */

typedef enum {
    CA_SALES_PRODUCT = 0, /* 卖什么 */
    CA_SALES_PRICE,       /* 多少钱 / 怎么收费 */
    CA_SALES_TERMS,       /* 期限 / 条件 */
    CA_SALES_EDGE,        /* 比同类好在哪 */
    CA_SALES_CONTACT,     /* 怎么联系 / 后续 */
    CA_SALES_N,
} ca_sales_item_t;

typedef enum { CA_WHO_PEER = 0, CA_WHO_AI, CA_WHO_OWNER } ca_who_t;   /* 对方 / AI / 机主（打字） */

#define CA_CONV_N          8      /* 对话流最近几句（改写、候选提示用） */
#define CA_CONV_MAX        160
#define CA_SALES_MAX_TURNS 6      /* 探询默认最多几轮 */
#define CA_SAY_MAX         192    /* 候选、hold 句的缓冲 */
#define CA_SAY_OUT_MAX     1024   /* 改写结果 / 实际念的机主这句（原文最多 200 字 ≈ 800 字节，改写不比它短太多） */
#define CA_REWRITE_MAX_TOKENS 120 /* 改写请求的输出 token 上限（与 tools/callsec/dialog/sim.py 一致）；
                                   * 太长回不完整 → 解析失败 → 原文念，不会丢字 */
#define CA_SUGGEST_N       3
#define CA_SUGGEST_MAX     96     /* 一条候选 ≤ 20 字，留足 UTF-8 */
#define CA_PERSONA_TEXT_MAX 600   /* {persona} 槽位上限 */
#define CA_SCENES_TEXT_MAX 640    /* {scenes} 槽位上限 */
#define CA_SCENE_INDEX_MAX 6      /* 意图未确认前注入的场景索引条数 */
#define CA_EXTRACT_IN_MAX  4096   /* 抽取输入的转写上限（超过取首尾） */
#define CA_TYPED_HOLD_MS   6000   /* typed 模式：对方说完多久没输入就念 hold */
#define CA_TYPED_WAIT_S    15     /* typed 模式默认等多久退回自答 */

typedef struct {
    ca_who_t who;
    char text[CA_CONV_MAX];
} ca_line_t;

#define CA_Q_BIT(q)       (1u << (q))
#define CA_RECENT_N       2
#define CA_RECENT_MAX     160   /* 每句最多字节（UTF-8 边界截断） */
#define CA_CONF_GUESS     0.6f
#define CA_CONF_CONFIRM   0.85f
#define CA_OWNER_CTX_MAX  96    /* 机主情境（NVS callsec_ctx）最多字节 */

typedef struct {
    unsigned char asked[CA_Q_COUNT];      /* 本通问过几次（含开场白） */
    bool greet_asked[CA_Q_COUNT];         /* 开场白里问过 */
    char recent[CA_RECENT_N][CA_RECENT_MAX];   /* 最近说过的话，旧的在前 */
    int n_recent;
    /* 意图状态机 */
    ca_intent_t intent;                   /* 当前采用的意图（UNKNOWN = 还没采用） */
    ca_istate_t istate;
    float conf;                           /* 最近一次采用 / 确认时的把握 */
    int streak;                           /* 当前意图连续被观察到的轮数 */
    ca_intent_t pending;                  /* 已确认后出现的另一个意图（把握不够，等第二轮） */
    ca_mood_t mood;
    char next[48];                        /* 模型说下一步最想弄清的事（none 为空） */
    int switches;                         /* 本通意图改了几次（评估 / 日志用） */
    /* 人味细节 */
    char last_ack[16];                    /* 上一句开头的回应词 */
    unsigned ack_idx;                     /* 回应词轮换位置 */
    int name_mentions;                    /* 本通 AI 叫过对方称呼几次 */
    int replies;                          /* 模型回复轮数 */
    int hour;                             /* 本地小时，-1 = 未对时 */
    unsigned bye_seed;                    /* 收尾话术轮换（跨通话递增） */
    /* 2026-10-30：对话流（对方 / AI / 机主打字，旧的在前；含开场白）、推销探询、机主打字计数 */
    ca_line_t conv[CA_CONV_N];
    int n_conv;
    int owner_lines;                      /* 本通机主打字几句（抽取时判断能不能学） */
    ca_sales_mode_t sales_mode;           /* 默认 PROBE */
    int sales_max_turns;                  /* 默认 CA_SALES_MAX_TURNS */
    unsigned char sales_asked[CA_SALES_N];
    bool sales_known[CA_SALES_N];
    /* 2026-10-30 验收：跨意图硬拦截命中（要验证码 / 密码 / 卡号、要求向账户付款、自称熟人要钱） */
    bool risk;
    char risk_why[48];
} ca_dialog_t;

/* 来电人设渲染进 {persona} 的字段（call_persona 的结构由 call_agent 转过来；空串 / NULL = 没有） */
typedef struct {
    const char *name;                     /* 老张 */
    const char *relation;                 /* 朋友 / 家人 / 同事 / 服务 / 陌生人 */
    const char *call_them;                /* 叫他「张胖」 */
    const char *tone;
    const char *phrases[6];               /* 口头禅 */
    const char *examples[3];              /* 示范句 */
    const char *learned[10];              /* 学到的说法（叫他老张） */
} ca_persona_t;

/* 常备指令（场景）渲染进 {scenes} 的字段 */
typedef struct {
    const char *name;                     /* 外卖放门口 */
    ca_intent_t intent;
    const char *instruction;              /* 我在品味小厨对面，进门右转上4楼，放门口就行，不用敲门 */
    const char *say_example;
    /* 第 2 轮 N5：分字段（都空 = 旧数据）；意图未确认的索引只用 preference，旧数据 has_address 时不进索引 */
    const char *preference;               /* 放门口就行，不用敲门 */
    const char *address;                  /* 品味小厨对面4楼 */
    bool has_address;
} ca_scene_t;

/* 本通已知信息（来自模型每轮 notes 的合并结果）与环境 */
typedef struct {
    const char *number;
    const char *caller, *purpose, *urgency, *category;
    int turns;
    const char *greeting;                 /* 本通实际说的开场白 */
    const char *owner_ctx;                /* 机主情境，可空 */
    int max_turns;                        /* 轮数上限（到了就收尾），0 = 不限 */
    /* 2026-10-30 */
    const ca_persona_t *persona;          /* 命中的人设，NULL = 默认（按意图走 k_style） */
    const ca_scene_t *scene;              /* 意图确认后命中的常备指令，NULL = 没有 */
    const ca_scene_t *scene_index;        /* 意图未确认前注入的已采用场景索引 */
    int n_scene_index;
    ca_mode_t mode;
    /* 固件里人设 / 场景段由 call_persona_prompt_block、call_scene_prompt_block / index_line 现成渲染：
     * 给了就直接用（优先于上面的结构体），persona_name 用于改写提示里的「对方」 */
    const char *persona_block;
    const char *persona_name;
    const char *scene_block;              /* 意图确认且命中时 */
    const char *scene_index_line;         /* 意图未确认前 */
} ca_known_t;

/* 模型一轮回复（call_agent 用 cJSON 解析，评估脚本用 json 解析），缺的字段给 NULL / 负数 */
typedef struct {
    const char *say;
    ca_act_t act;
    const char *intent;
    float confidence;                     /* < 0 = 没给 */
    const char *mood;
    const char *next;
    const char *sales[CA_SALES_N];        /* notes.sales{product,price,terms,edge,contact}，缺的 NULL */
} ca_reply_t;

/* 新一通：清零，并把开场白里问到的问题记为「问过」；hour = 本地小时（-1 未对时） */
void ca_dialog_reset(ca_dialog_t *d, const char *greeting, int hour);
/* AI 说出口一句（不含开场白）：累加问过的问题，记进最近两句，记下开头的回应词 */
void ca_dialog_note_said(ca_dialog_t *d, const char *text);
/* 这句话问了哪些问题（CA_Q_BIT 位或）；只看问句（以？结尾或以 吗/呢/么 收尾的分句） */
unsigned ca_dialog_questions(const char *text);
bool ca_dialog_is_question(const char *text);
bool ca_dialog_exhausted(const ca_dialog_t *d, ca_q_t q);
/* 去掉 text 里问到 mask 中问题的问句小句（原地）；剩下为空则不改，返回 false */
bool ca_dialog_strip(char *text, unsigned mask);
/* 去掉含客服腔的小句（原地）；剩下为空则不改，返回 false */
bool ca_dialog_strip_banned(char *text);
/* text 里客服腔命中几处（评估用） */
int ca_dialog_banned_hits(const char *text);
/* notes 值是否算「已知」（空、未知、不详、无 都不算） */
bool ca_dialog_known_value(const char *v);

/* ---- 意图 / 情绪 ---- */
ca_intent_t ca_dialog_intent_parse(const char *s);   /* 快递外卖 / 推销 / 工作 / 亲友 / 诈骗嫌疑 / 其他，别的 = 未知 */
const char *ca_dialog_intent_name(ca_intent_t i);     /* 与 notes.category 同名 */
const char *ca_dialog_intent_short(ca_intent_t i);    /* 卡片标题用：快递 / 推销 / 工作 / 亲友 / 诈骗 / 来电 */
ca_mood_t ca_dialog_mood_parse(const char *s);        /* 不认识的 = 平静 */
const char *ca_dialog_mood_name(ca_mood_t m);
/* 一轮观察：更新状态机，返回意图是否变了 */
bool ca_dialog_observe(ca_dialog_t *d, ca_intent_t obs, float conf, ca_mood_t mood, const char *next);
/* 界面标签：「像是快递 · 不急」「工作 · 很急」；还没采用意图时为空串 */
void ca_dialog_intent_label(const ca_dialog_t *d, const char *urgency, char *out, size_t cap);
/* 串口 callai status 用的一行描述 */
void ca_dialog_describe(const ca_dialog_t *d, char *out, size_t cap);

/* 处理模型一轮回复：观察意图、删客服腔、去掉已问满的问句、按意图 / 轮数收尾、换掉连用的回应词。
 * out 是要念的话（cap 至少 CA_RECENT_MAX * 3），返回最终动作。不调用 note_said（固件 say() 里统一记）。 */
ca_act_t ca_dialog_on_reply(ca_dialog_t *d, const ca_known_t *k, const ca_reply_t *r, char *out, size_t cap);

/* ---- 话术 ---- */
const char *ca_dialog_misheard_line(int n);   /* 识别不清：本通第 n 次（从 1 起），轮换 */
const char *ca_dialog_giveup_line(void);      /* 连续识别不清后收尾 */
const char *ca_dialog_idle_line(void);        /* 冷场：整通只问一次 */
const char *ca_dialog_bye_line(unsigned idx); /* 通用道别（含「再见」） */
/* 按当前意图的收尾（工作 / 亲友会复述「我会把 X 转告他」），每次调用轮换 */
void ca_dialog_bye_for(ca_dialog_t *d, const char *purpose, char *out, size_t cap);
/* 时间段：早上 / 中午 / 下午 / 晚上，hour < 0 返回 NULL */
const char *ca_dialog_daypart(int hour);
/* 开场白带时间问候：base 以「您好」开头且已对时时换成「晚上好」等；否则原样 */
void ca_dialog_greeting(const char *base, int hour, char *out, size_t cap);

/* ---- 2026-10-30：对话流、推销探询、人设 / 场景 ---- */
/* 对方一句 FINAL（进对话流，改写 / 候选提示用） */
void ca_dialog_note_heard(ca_dialog_t *d, const char *text);
/* 机主打字一句：typed 原文、said 实际念出去的（改写结果或原文）；问到的问题照样记为问过 */
void ca_dialog_note_owner(ca_dialog_t *d, const char *typed, const char *said);
/* 机主这句写进模型历史时 assistant 一侧的文字：与模型自己的回复同一 JSON 形状
 * {"say":"…","action":"continue","by":"owner"}——历史里混进纯文字的 assistant 轮，DeepSeek JSON 模式下一轮会只回空白 */
size_t ca_dialog_owner_history(const char *said, char *out, size_t cap);
/* 推销探询：机主设置（sales_max_turns ≤ 0 用默认 6） */
void ca_dialog_set_sales(ca_dialog_t *d, ca_sales_mode_t mode, int sales_max_turns);
/* 模型 notes.sales 里给的值（NULL / 未知 = 没弄清）；已知的不再清掉 */
void ca_dialog_note_sales(ca_dialog_t *d, const char *const vals[CA_SALES_N]);
const char *ca_dialog_sales_key(ca_sales_item_t i);   /* product / price / terms / edge / contact */
int ca_dialog_sales_known_count(const ca_dialog_t *d);
/* 这句话问到了哪些推销要素（位或 1<<item），只看问句 */
unsigned ca_dialog_sales_questions(const char *text);
/* {persona} / {scenes} / {mode} 槽位文字（宿主测试与 sim 用） */
void ca_dialog_persona_text(const ca_persona_t *p, char *out, size_t cap);
void ca_dialog_scenes_text(const ca_dialog_t *d, const ca_known_t *k, char *out, size_t cap);
void ca_dialog_mode_text(ca_mode_t m, char *out, size_t cap);
const char *ca_dialog_mode_name(ca_mode_t m);          /* auto / typed / listen */
ca_mode_t ca_dialog_mode_parse(const char *s);          /* 不认识的 = auto */
const char *ca_dialog_mode_label(ca_mode_t m);          /* 界面：AI 代接 / 我来打字 / 旁听学习 */
/* 开场白里真问了哪些（与 reset 的判断相同，测试 / 日志用） */
unsigned ca_dialog_greeting_asks(const char *greeting);
/* 固件模板原文（dump_prompt / sim 用） */
const char *ca_dialog_template(void);
const char *ca_dialog_rewrite_template(void);
const char *ca_dialog_suggest_template(void);
const char *ca_dialog_extract_template(void);

/* ---- 打字改写（§4.2）：系统提示 = 固定模板 + 人设 + 最近 4 轮 + 对方最后一句；用户消息 = 机主打字原文 ---- */
size_t ca_dialog_build_rewrite_prompt(const ca_dialog_t *d, const ca_known_t *k, const char *typed, char *out,
                                      size_t cap);
/* 解析 {"say":"…"}：成功且非空返回 true（say_out 为改写文）；否则 false（调用方原文念）。
 * 改写文放不进 cap 时也返回 false（不截断——截掉的可能正是末尾的「不要敲门」） */
bool ca_dialog_parse_rewrite(const char *json, char *say_out, size_t cap);
/* 改写的保守校验（2026-10-30 验收）：改写里出现原文没有的数字、丢了原文里的数字，或否定词（不 / 别 / 没 / 勿 / 甭）
 * 比原文少，判为疑似改了事实 → false（调用方原文念） */
bool ca_dialog_rewrite_keeps_facts(const char *typed, const char *said);
/* 改写请求的用户消息（2026-10-30 实机）：原来把打字原文裸发，「我喜欢你」这类短句被模型当成在跟它说话，
 * 回避后把最近对话里机主的旧话又说了一遍。现在包成「机主打的字：「…」」并重申只改写这一句。返回写入长度 */
size_t ca_dialog_rewrite_user_msg(const char *typed, char *out, size_t cap);
/* 改写是否还在说打字这句话（2026-10-30 实机反例：「我喜欢你」→「我这就过去，你等我一下…」、
 * 「你在干嘛」→「嗯，你说，然后我们去。」）：原文里不同的字（汉字 / 字母数字，去标点空白）至少 60% 出现在改写里，
 * 且改写不超过原文字数 ×2 + 8。否则 false（调用方原文念） */
bool ca_dialog_rewrite_on_topic(const char *typed, const char *said);
/* 对方这句是不是我方刚念出去的话被对方手机收回来的回声（10-30 实机：对方开免提、旁边外放时转写里混进
 * AI / 机主代说的原话）：去标点后与 said 的最长连续相同段 ≥ 6 字，且占对方这句的 60% 以上 → true。
 * 「对，今晚打球」这类简短复述不算回声。 */
bool ca_dialog_is_echo(const char *heard, const char *said);
/* 对方转写去叠词（10-30 实机：「几点的？几点的？几点的？」「那就先这样，那就先这样，那就先。」）：
 * 去标点后紧挨着重复的一段（≥3 字）只留一遍；句尾是前一段开头的半截重复（≥3 字）删掉。
 * 「那那」「谢谢谢谢」这类 2 字以内的叠字不动。out 至少能放下 in；返回写入长度 */
size_t ca_dialog_collapse_repeats(const char *in, char *out, size_t cap);

/* ---- 候选（§4.3，typed 模式）：输出 {"suggest":[3],"hold":"…"} ---- */
size_t ca_dialog_build_suggest_prompt(const ca_dialog_t *d, const ca_known_t *k, char *out, size_t cap);
/* 返回候选条数（0–3）；hold 没给时填默认「稍等啊，我看一下。」 */
int ca_dialog_parse_suggest(const char *json, char options[CA_SUGGEST_N][CA_SUGGEST_MAX], char *hold, size_t hold_cap);
const char *ca_dialog_default_hold(void);

/* ---- 结束后抽取（§7）：一个 JSON 三节 {"report":…|null,"scene":…|null,"persona":…|null} ---- */
typedef struct {
    bool present;
    char product[96], price[96], terms[96], pros[160], cons[160];
    int fit;                              /* 0–5 */
    char verdict[16];                     /* 推荐 / 可考虑 / 不需要 */
    char one_line[128];
} ca_report_t;

typedef struct {
    bool present;
    char name[48];
    ca_intent_t intent;
    char keywords[4][24];
    int n_keywords;
    char instruction[200];
    char say_example[128];
    bool has_address;                     /* 有地址 / 楼层 / 门牌 / 地标（模型判断、address 非空、旧式规则取或） */
    char preference[200];                 /* 第 2 轮 N5：可复用偏好 */
    char address[200];                    /* 地址 / 地标 / 楼层 / 门牌 */
} ca_scene_draft_t;

typedef struct {
    bool present;
    char call_them[32];
    char phrases[4][32];
    int n_phrases;
    char tone[64];
} ca_persona_hints_t;

/* transcript = 整通转写（来电方：… / AI：… / 机主：…），超过 CA_EXTRACT_IN_MAX 取首尾；
 * intent = 意图名（推销才要报告）；scenes_index = 现有场景名（换行分隔，可空）；
 * persona_name = 命中的人设名（可空）；interests = 机主「我关心：…」（可空） */
size_t ca_dialog_build_extract_prompt(const char *transcript, const char *intent, const char *scenes_index,
                                      const char *persona_name, const char *interests, char *out, size_t cap);
/* 抽取请求的用户消息（转写首尾截断后的正文） */
size_t ca_dialog_extract_input(const char *transcript, char *out, size_t cap);
/* 解析：缺节 / null / 字段类型不对都容错；返回有几节（0–3），全不是 JSON 返回 -1 */
int ca_dialog_parse_extract(const char *json, ca_report_t *report, ca_scene_draft_t *scene, ca_persona_hints_t *persona);

/* 纪要「## 推销报告」节：节内第一段 ```json 代码块是报告 JSON（F1 的 callrec_get 据此解析），后面是可读的几行 */
size_t ca_dialog_report_md(const ca_report_t *r, char *out, size_t cap);
/* 报告 → JSON 对象（调用者 cJSON_Delete）；推送 / 纪要共用 */
struct cJSON;
struct cJSON *ca_dialog_report_json(const ca_report_t *r);

/* ---- 模型回复容错（2026-10-30）：非法 JSON 不能整段念给对方 ---- */
/* 第一个 JSON 对象：严格解析失败时把字符串外的全角 ，：＂“” 规范化后重试（尾随文字本来就忽略）。调用者 cJSON_Delete */
struct cJSON *ca_dialog_json_parse(const char *text);
/* 仍解析不了：直接抽 "say" 字段的字符串值（也认全角冒号 / 引号）。抽到非空返回 true；放不下返回 false */
bool ca_dialog_say_fallback(const char *text, char *out, size_t cap);
/* 都不行时念的中性兜底句（不念原文） */
const char *ca_dialog_invalid_reply_line(void);

/* 拼本轮系统提示，返回写入字节数；cap 不够时截断并返回 cap（调用方据此告警） */
size_t ca_dialog_build_prompt(const ca_dialog_t *d, const ca_known_t *k, char *out, size_t cap);
/* 系统提示最大长度的保守估计（模板 + 各槽上限），用来分配缓冲 */
size_t ca_dialog_prompt_cap(void);

#ifdef __cplusplus
}
#endif
