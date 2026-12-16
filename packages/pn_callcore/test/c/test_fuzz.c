/*
 * 模糊测试，asan + ubsan 下跑：坏 UTF-8、随机拼的话、坏 JSON、乱序的事件。不许崩、不许越界、不许卡住；吐出来的每一条都要合法，
 * 每条命令恰好一个回音，同时只念一句，藏好的隐私不许念出去。
 * 种子固定，失败时打印是第几通，同一个种子能原样重放。换种子、加量：FUZZ_SEED=7 FUZZ_N=50 tool/c_test.sh out test_fuzz
 * 只放第 157 通、把来去都打印出来：FUZZ_SHOW=157
 */
#include "book_util.h"
#include "ca_dialog.h"
#include "ca_extract.h"
#include "ca_reply.h"
#include "ca_rewrite.h"
#include "ca_time.h"
#include "ca_turn.h"
#include "call_addr.h"
#include "call_route.h"
#include "call_session.h"
#include "pn_callcore.h"

#define OWNER_NAME "欧阳明哲"
#define HOME       "幸福里小区9栋1203"

static uint64_t R;
static int ROUND;
static bool SHOW;

/* xorshift64*：各平台结果一样 */
static unsigned rnd(void)
{
    R ^= R >> 12;
    R ^= R << 25;
    R ^= R >> 27;
    return (unsigned)((R * 2685821657736338717ULL) >> 32);
}
static int below(int n) { return (int)(rnd() % (unsigned)n); }
static bool odds(int n) { return !below(n); }
#define PICK(a) ((a)[below((int)(sizeof(a) / sizeof((a)[0])))])

/* ---- 随机的话 ---- */

static const char *const k_words[] = {
    "验证码", "发我一下", "转账", "打五千块", "急用钱", "我是你儿子", "安全账户", "公安局", "涉嫌洗钱", "卡号", "密码是多少", "顺丰", "快递", "美团外卖",
    "放门口", "放驿站", "丰巢", "敲门", "到楼下了", "8号楼", "3单元502", "科技园南路", "取件码", "６６８８", "尾号1234", "一三八零零一三八零零零", "13800138000",
    "贷款", "免年费", "保险", "装修", "开会", "方案", "合同", "三点", "明天下午", "几点", "晚一点", "五点前给您", "我替他答应了", "没问题", "可以", "行", "他在家",
    "他在开会", "他刚出门", "周六打球", "爸住院了", "出车祸", "很急", "不急", "让他接电话", "回我电话", "再见", "挂了", "辛苦了", "您稍等", "您是哪边找他的",
    "您哪位", "什么事", "有什么可以帮您", "您是机器人吗", "我是他本人", "不要", "别", "没", "不", "吗", "呢", "么", "吧", "嗯", "好的", "哦", "他", "你", "您", "我",
    "林工", "张总", "老王", "，", "。", "？", "！", "、", "；", "：", "……", " ", "\n", "\t", "\"", "\\", "{", "}", "[", "]", "{caller}", "{scenes}", "【机主打字】", "【",
    "null", "\\u0000", "\\ud83d", "😀", "👨‍👩‍👧", "e\xcc\x81", "AI", "Hello world", "0", "7", "８", "百", "千", "万", "两", ",", ".", "?", "!", "”", "“",
};

static void put(char *o, size_t cap, size_t *n, const char *s)
{
    size_t l = strlen(s);
    if (*n + l < cap) {
        memcpy(o + *n, s, l + 1);
        *n += l;
    }
}

static void put_cp(char *o, size_t cap, size_t *n, unsigned cp)
{
    char t[5] = "";
    if (cp < 0x80) {
        t[0] = (char)(cp ? cp : 1);
    } else if (cp < 0x800) {
        t[0] = (char)(0xC0 | cp >> 6), t[1] = (char)(0x80 | (cp & 63));
    } else if (cp < 0x10000) {
        t[0] = (char)(0xE0 | cp >> 12), t[1] = (char)(0x80 | (cp >> 6 & 63)), t[2] = (char)(0x80 | (cp & 63));
    } else {
        t[0] = (char)(0xF0 | cp >> 18), t[1] = (char)(0x80 | (cp >> 12 & 63)), t[2] = (char)(0x80 | (cp >> 6 & 63)), t[3] = (char)(0x80 | (cp & 63));
    }
    put(o, cap, n, t);
}

/* 刚好那么大的一块，多读一个字节 asan 就报 */
static char *tight(const char *s)
{
    size_t n = strlen(s) + 1;
    char *t = malloc(n);
    memcpy(t, s, n);
    return t;
}

/* 一段随机的话。bad = 可以是坏的 UTF-8 */
static char *words(bool bad)
{
    static char o[9000];
    size_t n = 0;
    int kind = below(bad ? 12 : 8), len = odds(40) ? 600 : odds(6) ? 60 : 1 + below(14);
    o[0] = '\0';
    if (odds(25)) {
        return tight("");
    }
    for (int i = 0; i < len; i++) {
        if (kind < 6) {
            put(o, sizeof(o), &n, PICK(k_words));
        } else if (kind == 6) {                       /* 任意合法的字 */
            unsigned cp = odds(3) ? rnd() % 0x110000 : 0x4E00 + rnd() % 0x5000;
            put_cp(o, sizeof(o), &n, cp >= 0xD800 && cp < 0xE000 ? 0x3002 : cp);
        } else if (kind == 7) {                       /* 车轱辘话 */
            put(o, sizeof(o), &n, i % 3 ? "放门口就行" : "我跟你说");
        } else if (kind < 10) {                       /* 乱字节 */
            char t[2] = {(char)(1 + below(255)), '\0'};
            put(o, sizeof(o), &n, t);
        } else {                                      /* 好话里掺坏字节 */
            put(o, sizeof(o), &n, PICK(k_words));
            if (n && odds(3)) {
                o[below((int)n)] = (char)(1 + below(255));
            }
        }
    }
    return tight(o);
}

static bool utf8(const char *s) { return ca_u8_count(s) >= 0; }

/* 输出要写满不越界、收得住尾、没有半个字 */
static void fits(const char *what, const char *out, size_t cap)
{
    const char *z = memchr(out, '\0', cap);
    size_t n = z ? (size_t)(z - out) : cap;
    CHECK(n < cap, "第 %d 轮 %s：没有结尾", ROUND, what);
    CHECK(n >= cap || utf8(out), "第 %d 轮 %s：吐出了坏的 UTF-8", ROUND, what);
}

/* ---- 单个函数 ---- */

static bool drop_some(const char *s, size_t n, bool q, void *ctx)
{
    (void)ctx;
    return q || (n && (s[0] & 1));
}

static void pure(void)
{
    char *a = words(true), *b = words(true);
    size_t cap = odds(3) ? 1 + (size_t)below(12) : 1 + (size_t)below(1500), tl, len, n;
    char *o = malloc(cap), *t;
    bool q, cred = odds(2);
    const char *e = a + strlen(a);

    n = ca_copy_n(o, cap, a, (size_t)below(50));
    fits("ca_copy_n", o, cap);
    CHECK(n == strlen(o), "第 %d 轮 ca_copy_n 报的长度不对", ROUND);
    n = strlen(o);
    (void)ca_cat(o, cap, &n, b);
    fits("ca_cat", o, cap);
    n = ca_collapse_repeats(a, o, cap);
    fits("ca_collapse_repeats", o, cap);
    n = 0;
    for (const char *p = a; *p; n++) {
        len = ca_seg(p, &tl, &q);
        for (const char *c = p; c < p + len;) {
            size_t cl, l = ca_clause(c, p + len, &cl);
            CHECK(l + cl > 0, "第 %d 轮 ca_clause 不往前走", ROUND);
            if (!(l + cl)) {
                break;
            }
            c += l + cl;
        }
        CHECK(len + tl > 0, "第 %d 轮 ca_seg 不往前走", ROUND);
        if (!(len + tl)) {
            break;
        }
        p += len + tl;
    }
    (void)ca_blank(a), (void)ca_ends_mark(a, strlen(a)), (void)ca_ends_particle(a, strlen(a)), (void)ca_mem(a, e, b, strlen(b));
    (void)ca_count_sub(a, b), (void)ca_id_ok(a, cap);

    (void)ca_guard_ask(a, &cred), (void)ca_guard_kin(a), (void)ca_guard_new_digits(a, b);
    const char *secrets[] = {HOME, NULL};
    const ca_say_ctx_t g = {.heard = odds(2) ? b : NULL, .note = odds(3) ? "他在忙" : NULL, .given = odds(3) ? "放门口" : NULL,
                            .owner_said = odds(4) ? b : NULL, .owner_name = odds(2) ? OWNER_NAME : NULL,
                            .owner_call = odds(2) ? "林工" : NULL, .secrets = odds(2) ? secrets : NULL, .note_only = odds(3)};
    ca_copy(o, cap, a);
    (void)ca_guard_say(o, cap, &g);
    fits("ca_guard_say", o, cap);
    t = ca_dup(o, SIZE_MAX);
    if (!g.note_only && ca_guard_say(o, cap, &g) && cap > 400) {
        CHECK(false, "第 %d 轮 ca_guard_say 改过的再查还要改：「%s」→「%s」", ROUND, t, o);
    }
    free(t);
    ca_copy(o, cap, a);
    (void)ca_filter(o, cap, drop_some, NULL);
    fits("ca_filter", o, cap);
    ca_copy(o, cap, a);
    (void)ca_dialog_strip(o, cap, rnd() & 15);
    fits("ca_dialog_strip", o, cap);
    ca_copy(o, cap, a);
    (void)ca_dialog_strip_banned(o, cap);
    fits("ca_dialog_strip_banned", o, cap);
    (void)ca_dialog_questions(a), (void)ca_dialog_is_question(a), (void)ca_dialog_known_value(a);
    (void)ca_dialog_intent_parse(a), (void)ca_dialog_mood_parse(a), (void)ca_dialog_mode_parse(a), (void)ca_dialog_sales_questions(a);
    ca_dialog_greeting(a, below(26) - 1, o, cap);
    fits("ca_dialog_greeting", o, cap);

    if (utf8(a) && !ca_blank(a)) {
        CHECK(ca_rewrite_ok(a, a), "第 %d 轮 一字没改的不该算改坏：%s", ROUND, a);
    }
    (void)ca_rewrite_ok(a, b), (void)ca_is_echo(a, b, odds(2)), (void)ca_turn_check_text(a);
    free(ca_rewrite_user_msg(a));
    (void)call_addr_has(a), (void)call_scene_parcel_hint(a), (void)call_scene_peer_named(a), (void)call_persona_phrase_ok(a);
    (void)call_name_relation(a), (void)call_scene_code(a);
    (void)call_number(a, o, cap);
    fits("call_number", o, cap);
    int64_t at = 0;
    (void)ca_parse_local(a, below(1600) - 800, &at);
    (void)ca_local((int64_t)rnd() * (int)rnd(), below(1600) - 800);
    ca_now_text((int64_t)rnd() * below(4000), below(1600) - 800, o, cap);
    fits("ca_now_text", o, cap);

    ca_sb_t sb = {0};
    ca_sb_add(&sb, a);
    ca_sb_addn(&sb, b, strlen(b));
    ca_sb_fmt(&sb, "%s%d", b, below(99));
    free(ca_sb_take(&sb));
    const ca_kv_t kv[] = {{"caller", b}, {"scenes", "{caller}"}, {NULL, NULL}};
    free(ca_tpl_fill(a, kv));
    t = ca_extract_input(a);
    CHECK(!t || strlen(t) <= CA_EXTRACT_IN_MAX, "第 %d 轮 送给模型的转写太长", ROUND);
    free(t);
    free(a);
    free(b);
    free(o);
}

/* ---- 随机的 JSON ---- */

static const char *const k_intent[] = {"快递外卖", "推销", "工作", "亲友", "诈骗嫌疑", "其他", "未知", "delivery", "", "吃饭"};

/* 一段文字字段；leak = 偶尔把机主的隐私写进去，看拦不拦得住 */
static void add_text(cJSON *o, const char *k, bool leak)
{
    char *t = leak && odds(6) ? tight(odds(2) ? "他叫" OWNER_NAME "，住" HOME "。" : "您到" HOME "找他。") : words(odds(6));
    cJSON_AddStringToObject(o, k, t);
    free(t);
}

static void add_any(cJSON *o, const char *k)   /* 类型不对的 */
{
    static const double nums[] = {0, -1, 1.5, 1e300, -1e300, 1793000000, 9007199254740993.0, 2147483648.0};
    cJSON_AddItemToObject(o, k, odds(4) ? cJSON_CreateNull() : odds(3) ? cJSON_CreateArray() : odds(3) ? cJSON_CreateObject() : odds(2) ? cJSON_CreateNumber(PICK(nums)) : cJSON_CreateTrue());
}

/* 打印出来，再随机弄坏：截断、改一个字节、前后带字、半角引号换全角 */
static char *spoil(cJSON *o, int rate)
{
    char *t = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    int n = (int)strlen(t);
    if (below(rate)) {
        return t;
    }
    int how = below(4);
    if (how == 0) {
        t[below(n + 1)] = '\0';
    } else if (how == 1 && n) {
        for (int i = 0; i < 1 + below(4); i++) {
            t[below(n)] = (char)(1 + below(255));
        }
    } else {
        ca_sb_t b = {0};
        ca_sb_add(&b, how == 2 ? "好的，结果如下：\n```json\n" : "\n \n");
        ca_sb_add(&b, t);
        ca_sb_add(&b, how == 2 ? "\n```\n希望对你有帮助" : t);
        cJSON_free(t);
        return ca_sb_take(&b);
    }
    return t;
}

static char *reply_json(void)
{
    static const char *const act[] = {"continue", "continue", "continue", "end", "transfer", "hangup", ""};
    static const char *const mood[] = {"平静", "着急", "不耐烦", "友好", "愤怒", "?"};
    static const char *const notes[] = {"caller", "purpose", "urgency", "category"};
    cJSON *o = cJSON_CreateObject(), *n;
    add_text(o, "say", true);
    cJSON_AddStringToObject(o, "action", PICK(act));
    cJSON_AddStringToObject(o, "intent", PICK(k_intent));
    cJSON_AddNumberToObject(o, "confidence", odds(9) ? 1e300 : below(101) / 100.0);
    cJSON_AddStringToObject(o, "caller_mood", PICK(mood));
    add_text(o, "next", false);
    cJSON_AddBoolToObject(o, "risk", odds(12));
    n = cJSON_AddObjectToObject(o, "notes");
    for (int i = 0; i < 4; i++) {
        if (odds(2)) {
            add_text(n, notes[i], i < 2);
        } else if (odds(9)) {
            add_any(n, notes[i]);
        }
    }
    if (odds(4)) {
        cJSON *s = cJSON_AddObjectToObject(n, "sales");
        for (int i = 0; i < CA_SALES_N; i++) {
            add_text(s, ca_dialog_sales_key((ca_sales_item_t)i), false);
        }
    }
    if (odds(9)) {
        cJSON_DeleteItemFromObject(o, odds(2) ? "say" : "action");
        add_any(o, odds(2) ? "say" : "intent");
    }
    return odds(20) ? tight(" \n\n ") : spoil(o, 6);
}

static char *suggest_json(void)
{
    cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "suggest");
    for (int i = below(6); i > 0; i--) {
        char *t = words(odds(6));
        cJSON_AddItemToArray(a, odds(9) ? cJSON_CreateNumber(i) : cJSON_CreateString(t));
        free(t);
    }
    add_text(o, "hold", true);
    return spoil(o, 6);
}

static char *rewrite_json(const char *typed)
{
    cJSON *o = cJSON_CreateObject();
    ca_sb_t b = {0};
    ca_sb_add(&b, odds(2) ? "嗯，" : "");
    ca_sb_add(&b, typed);
    ca_sb_add(&b, odds(2) ? "哈" : odds(4) ? "。13912345678" : "");
    char *t = ca_sb_take(&b);
    cJSON_AddStringToObject(o, "say", t ? t : "");
    free(t);
    return spoil(o, 6);
}

static char *extract_json(void)
{
    static const char *const type[] = {"urgent_callback", "decide", "callback", "do", "inform", "买菜"};
    static const char *const due[] = {"2026-10-26T18:00", "2026-13-45T99:99", "明天", "", "2020-01-01T00:00", "9999-12-31T23:59"};
    cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "summary"), *s;
    for (int i = below(5); i > 0; i--) {
        char *t = words(odds(6));
        cJSON_AddItemToArray(a, cJSON_CreateString(t));
        free(t);
    }
    a = cJSON_AddArrayToObject(o, "todos");
    for (int i = below(5); i > 0; i--) {
        s = cJSON_CreateObject();
        cJSON_AddStringToObject(s, "type", PICK(type));
        cJSON_AddStringToObject(s, "due", PICK(due));
        add_text(s, "title", false), add_text(s, "detail", false), add_text(s, "who", false), add_text(s, "number", false);
        cJSON_AddItemToArray(a, odds(9) ? cJSON_CreateNull() : s);
    }
    if (odds(2)) {
        s = cJSON_AddObjectToObject(o, "report");
        add_text(s, "product", false), add_text(s, "price", false), add_text(s, "one_line", false), add_text(s, "verdict", false);
        odds(3) ? add_any(s, "fit") : add_text(s, "fit", false);
    }
    if (odds(2)) {
        s = cJSON_AddObjectToObject(o, "scene");
        cJSON_AddStringToObject(s, "intent", PICK(k_intent));
        add_text(s, "name", false), add_text(s, "instruction", false), add_text(s, "say_example", false);
        add_text(s, "preference", false), add_text(s, "address", false), add_any(s, "keywords");
    }
    if (odds(2)) {
        s = cJSON_AddObjectToObject(o, "persona");
        a = cJSON_AddArrayToObject(s, "phrases");
        add_text(s, "call_them", false), add_text(s, "tone", false);
        cJSON_AddItemToArray(a, cJSON_CreateString(PICK(k_words)));
    }
    return spoil(o, 6);
}

static void parsers(void)
{
    char *t = below(3) ? odds(2) ? reply_json() : extract_json() : odds(2) ? suggest_json() : words(true), *heard = words(false), *s;
    size_t cap = odds(3) ? 1 + (size_t)below(12) : 1200;
    char *o = malloc(cap), opt[CA_SUGGEST_N][CA_SUGGEST_MAX];
    ca_model_t m;
    ca_extract_t *x = malloc(sizeof(*x));
    cJSON_Delete(ca_json_first(t));
    if (!utf8(t)) {                   /* 坏字节在入口就拦下了，见 pn_callcore.c */
        s = ca_dup(t, SIZE_MAX);
        free(t);
        t = s;
    }
    if (ca_json_say(t, o, cap)) {
        fits("ca_json_say", o, cap);
    }
    if (ca_reply_parse(t, &m) == CA_REPLY_OK) {
        fits("ca_reply_parse", m.say, sizeof(m.say));
    }
    s = ca_reply_history(t, heard, CA_ACT_END);
    cJSON_Delete(J(s ? s : "{}"));
    free(s);
    if (ca_rewrite_parse(t, o, cap)) {
        fits("ca_rewrite_parse", o, cap);
    }
    o[0] = '\0';
    int n = ca_suggest_parse(t, opt, o, cap);
    fits("ca_suggest_parse", o, cap);
    for (int i = 0; i < n; i++) {
        fits("候选", opt[i], CA_SUGGEST_MAX);
    }
    if (ca_extract_parse(t, heard, 480, x)) {
        CHECK(x->n_lines <= CA_LINES_N && x->n_todos <= CA_TODOS_N, "第 %d 轮 抽出来的超了", ROUND);
        for (int i = 0; i < x->n_todos; i++) {
            CHECK(!ca_blank(x->todos[i].title) && utf8(x->todos[i].title), "第 %d 轮 空待办", ROUND);
            CHECK(!ca_guard_new_digits(x->todos[i].number, heard), "第 %d 轮 待办里的号码是编的", ROUND);
        }
    }
    free(x);
    free(o);
    free(heard);
    free(t);
}

/* ---- 配置簿 ---- */

static cJSON *rand_scene(void)
{
    cJSON *s = cJSON_CreateObject(), *a;
    static const char *const ids[] = {"", "s1", "s2", "s9", "坏的 id"}, *const st[] = {"confirmed", "off", "draft", "?"};
    cJSON_AddStringToObject(s, "id", PICK(ids));
    cJSON_AddStringToObject(s, "intent", PICK(k_intent));
    cJSON_AddStringToObject(s, "status", PICK(st));
    add_text(s, "name", false), add_text(s, "instruction", false);
    if (odds(2)) {
        add_text(s, "preference", false), add_text(s, "address", false), add_text(s, "say_example", false);
        a = cJSON_AddArrayToObject(s, "keywords");
        cJSON_AddItemToArray(a, cJSON_CreateString(PICK(k_words)));
    }
    if (odds(9)) {
        add_any(s, odds(2) ? "uses" : "last_used");
    }
    return s;
}

static cJSON *rand_op(void)
{
    static const char *const ops[] = {"settings_set", "scene_put", "scene_put", "scene_draft", "scene_remove", "scene_used", "persona_put",
                                      "persona_remove", "persona_learn", "persona_suggest", "person_put", "person_put", "person_remove", "call_done",
                                      "call_done", "hotwords_set", "没这个"};
    static const char *const num[] = {"13912345678", "+86 139 1234 5678", "10086", "", "40012345678901234567890123456789", "abc"};
    static const char *const ids[] = {"s1", "s2", "p1", "p2", "d1", "warm", "", "x"}, *const tier[] = {"vip", "known", "service", "block", "", "?"};
    cJSON *o = cJSON_CreateObject(), *s;
    cJSON_AddStringToObject(o, "op", PICK(ops));
    cJSON_AddStringToObject(o, "id", PICK(ids));
    cJSON_AddStringToObject(o, "number", PICK(num));
    add_text(o, "name", false);
    cJSON_AddStringToObject(o, "intent", PICK(k_intent));
    cJSON_AddBoolToObject(o, "risk", odds(4));
    if (odds(2)) {
        cJSON_AddItemToObject(o, "scene", odds(9) ? cJSON_CreateString("x") : rand_scene());
    } else {
        cJSON_AddStringToObject(o, "status", odds(2) ? "confirmed" : "off");
    }
    s = cJSON_AddObjectToObject(o, "person");
    cJSON_AddStringToObject(s, "number", PICK(num));
    cJSON_AddStringToObject(s, "tier", PICK(tier));
    add_text(s, "name", false), add_text(s, "note", false);
    s = cJSON_AddObjectToObject(o, "persona");
    cJSON_AddStringToObject(s, "id", PICK(ids));
    add_text(s, "name", false), add_text(s, "call_them", false), add_text(s, "tone", false), add_text(s, "greeting", false);
    s = cJSON_AddObjectToObject(s, "match");
    cJSON_AddItemToArray(cJSON_AddArrayToObject(s, "numbers"), cJSON_CreateString(PICK(num)));
    s = cJSON_AddObjectToObject(o, "hints");
    add_text(s, "call_them", false), add_text(s, "tone", false);
    cJSON_AddItemToArray(cJSON_AddArrayToObject(s, "phrases"), cJSON_CreateString(PICK(k_words)));
    cJSON_AddStringToObject(s, "call_id", "c1");
    s = cJSON_AddObjectToObject(o, "settings");
    if (odds(2)) {
        add_text(s, "opener", false), add_text(s, "interests", false);
    }
    cJSON_AddBoolToObject(s, "polish", odds(2)), cJSON_AddBoolToObject(s, "tell_address", odds(2));
    if (odds(5)) {
        add_any(s, odds(2) ? "typed_wait_s" : "mode");
    }
    cJSON_AddItemToArray(cJSON_AddArrayToObject(o, "hotwords"), cJSON_CreateString(PICK(k_words)));
    return o;
}

/* 存出去的再读回来一模一样，一条都不丢 */
static void round_trip(call_book_t *b)
{
    char *t = call_book_json(b);
    ca_err_t e = {""};
    call_book_t *c = call_book_new(t, 0, &e);   /* 给了时间会顺手清掉过期草稿，就不是原样了 */
    CHECK(utf8(t), "第 %d 轮 配置里有坏的 UTF-8", ROUND);
    CHECK(c && !c->dropped, "第 %d 轮 自己写的读不回来：%s 丢了 %d 条\n%s", ROUND, e.code, c ? c->dropped : -1, t);
    if (c) {
        char *t2 = call_book_json(c);
        CHECK(!strcmp(t, t2), "第 %d 轮 读回来变了\n%s\n%s", ROUND, t, t2);
        free(t2);
    }
    call_book_free(c);
    free(t);
}

static void books(void)
{
    char err[PN_ERR_N];
    call_book_t *b = pn_book_new(NULL, NOW, err);
    for (int i = 0; i < 25; i++) {
        char *t = spoil(rand_op(), 12), *r = pn_book_op(b, t, odds(9) ? 0 : NOW + i * 86400);
        cJSON_Delete(J(r));
        free(r);
        free(t);
    }
    round_trip(b);
    /* 盘上的坏了几个字节：要么整份不认，要么把好的那些读出来 */
    char *t = call_book_json(b);
    for (int i = 0, n = (int)strlen(t); i < 1 + below(6); i++) {
        t[below(n)] = odds(3) ? '\0' : (char)(32 + below(220));
    }
    call_book_t *c = pn_book_new(t, NOW, err);
    CHECK(c || err[0], "第 %d 轮 读不出来却没说为什么", ROUND);
    if (c) {
        round_trip(c);
    }
    pn_book_free(c);
    pn_book_free(b);
    free(t);
}

/* ---- 一通电话 ---- */

typedef struct {
    call_session_t *s;
    int64_t now;
    int say, ask_id[4];       /* 正在念的、还没回的 */
    char ask_kind[4][12];
    int64_t op[7];            /* 还没回音的动作是什么时候要的，0 = 没有 */
    int cmds, dones;
    bool known;               /* 隐私已经从对方或者本人嘴里说出来了 */
    bool mine;                /* 本人在讲 */
    bool hung, ended, over, more;   /* more = 完了以后又补了一句 */
    char typed[900];
} host_t;
static host_t H;

static const char *const k_op[] = {"answer", "reject", "handoff", "hangup", "takeover", "speaker", "listen"};

static void all_utf8(const cJSON *o)
{
    for (; o; o = o->next) {
        CHECK(!cJSON_IsString(o) || utf8(o->valuestring), "第 %d 通：%s 里有坏的 UTF-8", ROUND, o->string ? o->string : "");
        all_utf8(o->child);
    }
}

static const char *sv(const cJSON *o, const char *k)
{
    const char *v = cJSON_GetStringValue(cJSON_GetObjectItem(o, k));
    return v ? v : "";
}

static void got(const cJSON *o)
{
    const char *d = sv(o, "do");
    const cJSON *jid = cJSON_GetObjectItem(o, "id");
    int id = cJSON_IsNumber(jid) ? jid->valueint : 0;
    all_utf8(o->child);
    CHECK(!H.over || H.more || !strcmp(d, "cmd_done"), "第 %d 通：都完了又吐出 %s", ROUND, d);
    if (!strcmp(d, "say")) {
        const char *t = sv(o, "text");
        CHECK(!H.say, "第 %d 通：上一句还没念完又来一句", ROUND);
        CHECK(!H.hung && !H.ended, "第 %d 通：都挂了还在说话", ROUND);
        CHECK(!ca_blank(t), "第 %d 通：念的是空的", ROUND);
        CHECK(strcmp(sv(o, "who"), "ai") || H.known || (!strstr(t, OWNER_NAME) && !strstr(t, HOME) && !strstr(t, "1203")),
              "第 %d 通：把隐私说出去了：%s", ROUND, t);
        H.say = id;
    } else if (!strcmp(d, "stop_say")) {
        CHECK(id && id == H.say, "第 %d 通：停的不是正在念的", ROUND);
        H.say = 0;
    } else if (!strcmp(d, "ask")) {
        int i = 0;
        for (int j = 0; j < 4; j++) {
            CHECK(!H.ask_id[j] || strcmp(H.ask_kind[j], sv(o, "kind")), "第 %d 通：%s 上一次还没回又问", ROUND, sv(o, "kind"));
        }
        while (i < 4 && H.ask_id[i]) {
            i++;
        }
        CHECK(i < 4, "第 %d 通：同时问得太多", ROUND);
        CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(o, "messages")) >= 2, "第 %d 通：问得没头没尾", ROUND);
        if (i < 4) {
            H.ask_id[i] = id;
            ca_copy(H.ask_kind[i], sizeof(H.ask_kind[i]), sv(o, "kind"));
        }
    } else if (!strcmp(d, "cancel_ask")) {
        bool hit = false;
        for (int i = 0; i < 4; i++) {
            hit = hit || (id && H.ask_id[i] == id);
            H.ask_id[i] = H.ask_id[i] == id ? 0 : H.ask_id[i];
        }
        CHECK(hit, "第 %d 通：取消了一个没在问的", ROUND);
    } else if (!strcmp(d, "phone")) {
        for (int i = 0; i < 7; i++) {
            if (!strcmp(sv(o, "op"), k_op[i])) {
                CHECK(!H.op[i] || H.now - H.op[i] >= 6000, "第 %d 通：上一个 %s 还没回音又来一个", ROUND, k_op[i]);
                H.op[i] = H.now;
            }
        }
        H.hung = H.hung || !strcmp(sv(o, "op"), "hangup");
    } else if (!strcmp(d, "cmd_done")) {
        H.dones++;
    } else if (!strcmp(d, "state")) {
        CHECK(!H.ended, "第 %d 通：结束以后状态又变", ROUND);
        H.ended = !strcmp(sv(o, "phase"), "ended");
        H.mine = !strcmp(sv(o, "phase"), "owner");
    } else if (!strcmp(d, "summary")) {
        const cJSON *it;
        CHECK(H.ended, "第 %d 通：没结束就出纪要", ROUND);
        cJSON_ArrayForEach(it, cJSON_GetObjectItem(o, "ops"))
        {
            cJSON *r = call_book_op(B, it, NOW);   /* 通话进行中这一份被占着，回 busy；不许崩 */
            cJSON_Delete(r);
        }
    } else if (!strcmp(d, "done")) {
        H.over = true;
        H.more = false;
    } else if (!strcmp(d, "tip")) {
        /* 本人在讲时没挂成：这通还在，云端迟到的「接通」来了 AI 还能开口 */
        H.hung = H.hung && !(H.mine && !strcmp(sv(o, "code"), "hangup_failed"));
    } else {
        CHECK(!strcmp(d, "line") || !strcmp(d, "options") || !strcmp(d, "alert"), "第 %d 通：不认识的输出 %s", ROUND, d);
    }
}

static void feed_text(const char *t)
{
    char *in = tight(t), *o;
    if (SHOW) {
        printf("%8.1f 秒  %.300s\n", (double)H.now / 1000, in);
    }
    (void)pn_call_feed(H.s, in, H.now);
    free(in);
    while ((o = pn_call_next(H.s))) {
        cJSON *j = J(o);
        if (SHOW) {
            printf("             → %.300s\n", o);
        }
        got(j);
        cJSON_Delete(j);
        pn_free(o);
    }
    int64_t d = pn_call_deadline(H.s);
    CHECK(d < 0 || d > H.now, "第 %d 通：到点的时刻不往前走", ROUND);
}

static void feed(cJSON *ev)
{
    char *t = cJSON_PrintUnformatted(ev);
    cJSON_Delete(ev);
    feed_text(t);
    cJSON_free(t);
}

static cJSON *event(const char *k)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "ev", k);
    return o;
}

/* 走时间。punctual = 到点就喂 tick；不准时 = 宿主睡过去了，一次补上 */
static void go_on(int64_t ms, bool punctual)
{
    int64_t end = H.now + ms;
    for (int n = 0; punctual; n++) {
        int64_t d = pn_call_deadline(H.s);
        CHECK(n < 400, "第 %d 通：一直在叫醒", ROUND);
        if (d < 0 || d > end || n >= 400) {
            break;
        }
        H.now = d;
        feed(event("tick"));
    }
    H.now = end;
    feed(event("tick"));
}

static void answer_ask(void)
{
    int i = below(4);
    if (!H.ask_id[i]) {
        return;
    }
    const char *k = H.ask_kind[i];
    cJSON *e = event(odds(7) ? "model_fail" : "model");
    char *t = !strcmp(k, "reply") ? reply_json() : !strcmp(k, "suggest") ? suggest_json() : !strcmp(k, "rewrite") ? rewrite_json(H.typed) : extract_json();
    char *clean = ca_dup(t, SIZE_MAX);
    cJSON_AddNumberToObject(e, "id", H.ask_id[i]);
    cJSON_AddStringToObject(e, "text", clean);
    free(clean);
    free(t);
    H.ask_id[i] = 0;
    feed(e);
}

static void spoken(cJSON *e, const char *key, char *t)
{
    H.known = H.known || strstr(t, OWNER_NAME) || strstr(t, HOME) || strstr(t, "1203");
    cJSON_AddStringToObject(e, key, t);
    free(t);
}

static void step(void)
{
    static const char *const by[] = {"owner", "ai", "ai", "ai", "guess", "?"};
    static const char *const cmd[] = {"answer", "reject", "handoff", "hangup", "takeover", "say", "say", "say", "mode", "listen", "silence", "note",
                                      "callback", "todo_accept", "dismiss", "speaker"};
    static const char *const arg[] = {"auto", "typed", "listen", "on", "off", "?", ""};
    static const char *const who[] = {"free", "busy", "dnd", "?"};
    cJSON *e;
    switch (below(20)) {
    case 0:
        e = event("info");
        if (odds(2)) {
            cJSON_AddStringToObject(e, "number", odds(2) ? "13912345678" : "02088886666");
        }
        if (odds(2)) {
            add_text(e, "name", false);
            cJSON_AddBoolToObject(e, "contact", odds(2));
        }
        if (odds(3)) {
            cJSON_AddNumberToObject(e, "can", below(1024));
        }
        cJSON_AddStringToObject(e, "owner", PICK(who));
        add_text(e, "owner_note", false);
        odds(6) ? add_any(e, "free_at") : cJSON_AddNumberToObject(e, "free_at", (double)(NOW + below(50000)));
        feed(e);
        break;
    case 1:
        e = event("active");
        cJSON_AddStringToObject(e, "by", PICK(by));
        feed(e);
        break;
    case 2:
        if (odds(6)) {
            e = event("ended");
            cJSON_AddStringToObject(e, "reason", odds(3) ? "lost" : odds(2) ? "remote" : "local");
            feed(e);
        }
        break;
    case 3:
    case 4:
    case 5:
    case 6:
        e = event("hear");
        spoken(e, "text", words(odds(9)));
        cJSON_AddBoolToObject(e, "partial", odds(4));
        cJSON_AddBoolToObject(e, "fail", odds(12));
        cJSON_AddStringToObject(e, "who", odds(3) ? "owner" : "peer");
        feed(e);
        break;
    case 7:
        e = event("talking");
        cJSON_AddBoolToObject(e, "on", odds(2));
        feed(e);
        break;
    case 8:
    case 9:
    case 10:
    case 11:
        answer_ask();
        break;
    case 12:
    case 13:
    case 14:
        if (H.say) {
            e = event("said");
            cJSON_AddNumberToObject(e, "id", odds(12) ? below(50) : H.say);
            cJSON_AddBoolToObject(e, "ok", !odds(8));
            if (cJSON_GetObjectItem(e, "id")->valueint == H.say) {
                H.say = 0;
            }
            feed(e);
        }
        break;
    case 15: {
        int i = below(7);
        if (H.op[i]) {
            H.op[i] = 0;
            e = event("op");
            cJSON_AddStringToObject(e, "op", k_op[i]);
            cJSON_AddBoolToObject(e, "ok", !odds(4));
            add_text(e, "err", false);
            feed(e);
        }
        break;
    }
    case 16: {
        const char *c = PICK(cmd);
        e = event("cmd");
        cJSON_AddStringToObject(e, "cmd", c);
        if (!strcmp(c, "say")) {
            char *t = words(false);
            ca_copy(H.typed, sizeof(H.typed), t);
            spoken(e, "arg", t);
            cJSON_AddStringToObject(e, "cid", odds(3) ? "m1" : odds(2) ? "m2" : "");
            if (odds(2)) {
                cJSON_AddBoolToObject(e, "raw", odds(2));
            }
        } else if (odds(2)) {
            cJSON_AddStringToObject(e, "arg", PICK(arg));
        }
        cJSON_AddBoolToObject(e, "drop", odds(4));
        H.cmds++;
        feed(e);
        break;
    }
    case 17:
        feed(event(odds(2) ? "typing" : "?"));
        break;
    case 18:
        e = event("link");
        cJSON_AddBoolToObject(e, "up", !odds(3));
        feed(e);
        break;
    default: {
        char *t = odds(2) ? words(true) : spoil(event("hear"), 1);   /* 根本不是事件 */
        feed_text(t);
        free(t);
    }
    }
}

static void calls(void)
{
    static const char *const backend[] = {"phone", "ancs", "relay", "sim"}, *const mode[] = {"auto", "typed", "listen", "?"};
    static const int gap[] = {0, 10, 300, 1500, 1500, 4000, 9000, 20000, 70000};
    char err[PN_ERR_N], *t;
    cJSON *o = cJSON_CreateObject(), *c;
    cJSON_AddStringToObject(o, "call_id", "c1");
    cJSON_AddStringToObject(o, "backend", PICK(backend));
    cJSON_AddStringToObject(o, "stage", odds(3) ? "ring" : "ai");
    cJSON_AddStringToObject(o, "number", odds(3) ? "" : "13912345678");
    cJSON_AddNumberToObject(o, "can", odds(3) ? below(1024) : 1023);
    cJSON_AddBoolToObject(o, "ends", !odds(4));
    cJSON_AddBoolToObject(o, "drop", odds(12));
    cJSON_AddBoolToObject(o, "remote", odds(15));
    cJSON_AddStringToObject(o, "mode", PICK(mode));
    if (odds(9)) {
        add_any(o, odds(3) ? "epoch" : odds(2) ? "tz_min" : "seed");
    }
    cJSON_AddNumberToObject(o, "epoch", (double)NOW);
    cJSON_AddNumberToObject(o, "tz_min", 480);
    cJSON_AddNumberToObject(o, "seed", below(1000));
    c = cJSON_AddObjectToObject(o, "cfg");
    cJSON_AddStringToObject(c, "answer_when", odds(5) ? "never" : "always");
    cJSON_AddBoolToObject(c, "disclose", odds(2));
    cJSON_AddBoolToObject(c, "keep_audio", odds(4));
    cJSON_AddBoolToObject(c, "missed_todo", odds(2));
    if (odds(2)) {
        c = cJSON_AddObjectToObject(o, "settings");
        cJSON_AddBoolToObject(c, "polish", odds(2)), cJSON_AddBoolToObject(c, "tell_address", odds(2));
        cJSON_AddNumberToObject(c, "typed_wait_s", 5 + below(56));
    }
    t = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    memset(&H, 0, sizeof(H));
    H.now = 1000;
    H.s = pn_call_new(B, t, H.now, err);
    CHECK(H.s, "第 %d 通：开不了头 %s", ROUND, err);
    cJSON_free(t);
    if (!H.s) {
        return;
    }
    feed(event("tick"));
    for (int i = 10 + below(70); i > 0 && !H.over; i--) {
        step();
        if (odds(2)) {
            go_on(PICK(gap), !odds(5));
        }
    }
    /* 不管聊到哪，说了结束就要在有限的时间里收完 */
    cJSON *e = event("link");
    cJSON_AddTrueToObject(e, "up");
    feed(e);
    feed(event("ended"));
    if (odds(2) && H.over) {
        e = event("note");
        H.more = true;
        add_text(e, "text", false);
        feed(e);
    }
    for (int i = 0; i < 6; i++) {
        answer_ask();
    }
    go_on(200000, true);
    CHECK(H.over && pn_call_deadline(H.s) < 0, "第 %d 通：收不了尾", ROUND);
    CHECK(H.cmds == H.dones, "第 %d 通：%d 条命令，%d 个回音", ROUND, H.cmds, H.dones);
    pn_call_free(H.s);
}

int main(void)
{
    const char *seed = getenv("FUZZ_SEED"), *more = getenv("FUZZ_N"), *show = getenv("FUZZ_SHOW");
    uint64_t base = seed ? strtoull(seed, NULL, 10) : 1;
    int n = more ? atoi(more) : 1;
    B = call_book_new(NULL, NOW, NULL);
    CHECK(op("settings_set", "\"settings\":{\"owner_name\":\"" OWNER_NAME "\",\"private\":[\"" HOME "\"]}"), "%s", ERR);
    const struct {
        void (*run)(void);
        int times;
    } k[] = {{pure, 3000}, {parsers, 3000}, {books, 150}, {calls, 1200}};
    for (int i = 0; i < 4; i++) {
        for (ROUND = 0; ROUND < k[i].times * n && fails < 5; ROUND++) {
            if (show && (i < 3 || ROUND != atoi(show))) {
                continue;
            }
            SHOW = show != NULL;
            R = (base * 1000003 + (uint64_t)ROUND) * 0x9E3779B97F4A7C15ULL + (uint64_t)i + 1;
            k[i].run();
        }
    }
    call_book_free(B);
    return DONE("fuzz");
}
