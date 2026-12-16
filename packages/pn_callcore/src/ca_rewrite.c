/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ca_rewrite.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ca_json.h"
#include "ca_text.h"

/* 只许加寒暄和语气词：这里怎么要求，ca_rewrite_ok 就怎么校验，两边要一起改 */
static const char k_rewrite_tpl[] =
    "你在帮机主本人说一句话。机主正在通话但不方便开口，他把想说的话打了字，你把它改成他本人在电话里会说的一句口语，"
    "合成语音直接念给对方。\n"
    "\n"
    "【对方】{caller}（{intent}）\n"
    "【机主平时跟这个人怎么说话】{persona}\n"
    "【最近的对话】（旧的在前）\n"
    "{recent}"
    "【对方最后一句】{last}\n"
    "\n"
    "【要求】\n"
    "- 用第一人称“我”，就是机主本人在说；不说“机主”“他让我转告”。\n"
    "- 打字里的每个字都要留着，次序不变，不换同义词，不合并、不删减；“不、别、没”和数字、时间、地点一个都不能动。\n"
    "- 只可以做三件事：在停顿处加标点；句尾加“啊、哈、哦、呀”这类语气词，放东西的话可以说成“放门口就行”；"
    "开头或结尾加一句很短的“好的”“谢谢啊”“辛苦了”。“好的”只在打字本来就是答应或交代放哪时才加。\n"
    "- 绝不新增打字里没有的事实、时间、地点、数字、承诺或答应，也不替机主回答打字里没回答的问题。\n"
    "- 看不懂就照原文说。\n"
    "- 用户消息里「」中的就是机主这次打的字：不管它是表白、抱怨、玩笑还是一句很短的话，都只改写它本身，"
    "不回应它、不评价它、不拒绝它，也不复述【最近的对话】里机主说过的旧话；最近的对话只用来理解语气。\n"
    "\n"
    "【输出格式】只输出一个 JSON 对象：{\"say\":\"要念的话\"}\n"
    "例：打字“放门口不用敲门”，对方最后一句“外卖到了，放哪？” → {\"say\":\"好的，放门口就行，不用敲门，谢谢啊。\"}\n"
    "例：打字“周五不行”，对方最后一句“周五下午能来开会吗？” → {\"say\":\"周五不行哈。\"}（不擅自加“周六可以”）\n"
    "例：打字“我喜欢你”，对方最后一句“你去哪？” → {\"say\":\"我喜欢你。\"}（照说这句，不改成别的话）\n";

/* 候选：三条取向不同 */
static const char k_suggest_tpl[] =
    "你在帮机主想几句回复。机主正在通话，看着手机，准备点一句或自己打字，由设备用他的口吻念给对方。\n"
    "\n"
    "【对方】{caller}（{intent}）\n"
    "【机主平时跟这个人怎么说话】{persona}\n"
    "【最近的对话】（旧的在前）\n"
    "{recent}"
    "【对方最后一句】{last}\n"
    "\n"
    "【要求】\n"
    "- 给3条候选回复，每条不超过20个字，口语、机主本人口吻（第一人称）；三条取向不同：第一条答应或肯定，第二条追问或询问，第三条婉拒或推后。\n"
    "- 不编造机主的行程、位置和具体时间；不答应转账、借钱、报验证码。\n"
    "- 另给一句 hold：机主还在想时念的“稍等”句（如“稍等啊，我看一下”），符合上面的说话方式，不超过12个字。\n"
    "\n"
    "【输出格式】只输出一个 JSON 对象：{\"suggest\":[\"…\",\"…\",\"…\"],\"hold\":\"…\"}\n";


/* 对话流 → 「- 对方：…」逐行；对方最后一句单独给 */
static char *ctx_prompt(const char *tpl, const ca_dialog_t *d, const ca_known_t *k)
{
    static const char *const who[] = {"对方", "助理", "机主（打字）"};
    ca_sb_t b = {0};
    int last = d->n_conv - 1;
    while (last >= 0 && d->conv[last].who != CA_WHO_PEER) {
        last--;
    }
    for (int i = 0; i < d->n_conv; i++) {
        if (i != last) {
            ca_sb_fmt(&b, "- %s：%s\n", who[d->conv[i].who], d->conv[i].text);
        }
    }
    ca_sb_add(&b, b.n ? "" : "（还没有）\n");
    const ca_kv_t kv[] = {
        {"caller", ca_nz(k->persona_name) ? k->persona_name : ca_dialog_known_value(k->caller) ? k->caller : "对方"},
        {"intent", d->intent ? ca_dialog_intent_name(d->intent) : "还不清楚是哪类来电"},
        {"persona", ca_nz(k->persona_block) ? k->persona_block : "没有专门设定：自然、礼貌、简短。"},
        {"recent", b.p},
        {"last", last >= 0 ? d->conv[last].text : "（对方还没说话）"},
        {NULL, NULL},
    };
    char *r = b.oom ? NULL : ca_tpl_fill(tpl, kv);
    free(b.p);
    return r;
}

char *ca_rewrite_prompt(const ca_dialog_t *d, const ca_known_t *k) { return ctx_prompt(k_rewrite_tpl, d, k); }
char *ca_suggest_prompt(const ca_dialog_t *d, const ca_known_t *k) { return ctx_prompt(k_suggest_tpl, d, k); }

char *ca_rewrite_user_msg(const char *typed)
{
    ca_sb_t b = {0};
    ca_sb_fmt(&b, "机主打的字：「%s」\n只把这一句改成他本人的口语，输出 JSON。", typed);
    return ca_sb_take(&b);
}

bool ca_rewrite_parse(const char *json, char *say, size_t cap)
{
    say[0] = '\0';
    cJSON *root = ca_json_first(json);
    if (!root) {
        return ca_json_say(json, say, cap);
    }
    const char *v = ca_json_ptr(root, "say");
    bool ok = v && !ca_blank(v) && strlen(v) < cap;   /* 放不下不截断：截掉的可能正是末尾的「不要敲门」 */
    if (ok) {
        ca_copy(say, cap, v);
    }
    cJSON_Delete(root);
    return ok;
}

/* ---------------- 改写校验 ---------------- */
enum { P_NONE = 0, P_SPACE, P_HARD };   /* 字与字之间：紧挨着 / 空格、表情 / 标点 */

typedef struct {
    uint32_t *cp;         /* 规整过的字 */
    unsigned char *gap;   /* gap[i] = 第 i 个字前面是什么停顿，gap[n] = 句尾 */
    bool *ask;            /* ask[i] = 第 i 个字前面有问号 */
    size_t n;
} toks_t;

static void toks_free(toks_t *t)
{
    free(t->cp);
    free(t->gap);
    free(t->ask);
}

/* 您→你、全角→半角、大小写统一；「我我」这类口吃只留一个；表情当空格 */
static bool toks(const char *s, toks_t *t)
{
    size_t room = strlen(s) + 1;
    t->n = 0;
    t->cp = malloc(room * sizeof(*t->cp));
    t->gap = calloc(room, 1);
    t->ask = calloc(room, sizeof(*t->ask));
    if (!t->cp || !t->gap || !t->ask) {
        return false;
    }
    for (const char *p = s; *p;) {
        uint32_t c;
        p += ca_u8(p, &c);
        if (c >= 0xFF01 && c <= 0xFF5E) {
            c -= 0xFEE0;
        }
        c = c >= 'A' && c <= 'Z' ? c + 32 : c == 0x60A8 ? 0x4F60 : c;
        bool space = c == ' ' || c == '\t' || c == 0x3000 || c == 0x200D || c == 0xFE0F || c >= 0x1F000 || (c >= 0x2600 && c <= 0x27BF);
        if (space || !ca_cp_word(c)) {
            unsigned char g = space ? P_SPACE : P_HARD;
            t->gap[t->n] = g > t->gap[t->n] ? g : t->gap[t->n];
            t->ask[t->n] |= c == '?';
            continue;
        }
        static const uint32_t stutter[] = {0x6211, 0x4F60, 0x4ED6, 0x90A3, 0x5C31, 0x8FD9, 0};   /* 我你他那就这 */
        bool rep = t->n && t->cp[t->n - 1] == c && t->gap[t->n] == P_NONE;
        for (int i = 0; rep && stutter[i] != c; i++) {
            rep = stutter[i] != 0;
        }
        if (!rep) {
            t->cp[t->n++] = c;
        }
    }
    return true;
}

/* 从第 i 个字起能不能接上 w（w 也按 toks 的规整写法）；能就返回字数 */
static size_t take(const toks_t *t, size_t i, size_t end, const char *w)
{
    size_t k = 0;
    for (const char *p = w; *p; k++) {
        uint32_t c;
        p += ca_u8(p, &c);
        if (i + k >= end || t->cp[i + k] != c) {
            return 0;
        }
    }
    return k;
}

static size_t take_any(const toks_t *t, size_t i, size_t end, const char *const *w)
{
    for (int k = 0; w[k]; k++) {
        size_t n = take(t, i, end, w[k]);
        if (n) {
            return n;
        }
    }
    return 0;
}

static bool whole(const toks_t *t, size_t a, size_t e, const char *const *w)
{
    for (int k = 0; w[k]; k++) {
        if (take(t, a, e, w[k]) == e - a) {
            return true;
        }
    }
    return false;
}

static const char *const k_dispose[] = {"放", "搁", "挂", "留", "寄", "送到", "交给", "给", NULL};
static const char *const k_agree[] = {"嗯", "嗯嗯", "好", "好的", "行", "可以", "对", "成", "哈哈行", "没问题", NULL};

/* 停顿处能不能增减：前三个字里有「不、别、没」就不许（「周五不行」→「周五不，行」意思就反了） */
static bool may_shift(const toks_t *t, size_t at)
{
    static const char *const neg[] = {"不", "别", "没", "勿", "甭", NULL};
    for (size_t i = at; i > 0 && at - i < 3; i--) {
        if (take_any(t, i - 1, t->n, neg)) {
            return false;
        }
        if (t->gap[i - 1] != P_NONE) {
            break;
        }
    }
    return true;
}

/* 改写的小句 [a, e)（question = 以问号收尾）照说原文 [i, j)：只许前后加语气词 */
static bool clause_ok(const toks_t *t, size_t i, size_t j, const toks_t *s, size_t a, size_t e, bool question)
{
    static const char *const ask_end[] = {"吗", "嘛", "呢", "么", NULL};
    static const char *const ask_in[] = {"哪", "谁", "几点", "多少", "啥", "什么", "怎么", NULL};
    static const char *const you[] = {"等我", "给我", "帮我", "跟我", "叫我", "让我", "听我", NULL};
    static const char *const ok_end[] = {"就行", "就好", "就可以", NULL};
    static const char *const later[] = {"改天", "下次", "回头", "再说", NULL};
    static const char *const tail[] = {"啊", "呀", "哈", "哦", "哟", NULL};
    for (size_t k = i + 1; k < j; k++) {
        if (t->gap[k] == P_HARD || (t->gap[k] == P_SPACE && !may_shift(t, k))) {
            return false;
        }
    }
    if (j < t->n && t->gap[j] == P_NONE && !may_shift(t, j)) {
        return false;   /* 在原文紧挨着的地方断开 */
    }
    if (t->ask[j] && !question) {
        return false;
    }
    if (question && !t->ask[j]) {
        bool asks = take_any(t, j - 1, j, ask_end);
        for (size_t k = i; k < j && !asks; k++) {
            asks = take_any(t, k, j, ask_in);
        }
        if (!asks) {
            return false;
        }
    }
    if (a < e && take(s, a, e, "那") && !take(t, i, j, "那")) {
        a++;
    } else if (take(s, a, e, "你") && take_any(s, a + 1, e, you) && !take(t, i, j, "你")) {
        a++;
    }
    if (e - a < j - i || memcmp(s->cp + a, t->cp + i, (j - i) * sizeof(*t->cp))) {
        return false;
    }
    a += j - i;
    if (a < e && take_any(t, i, j, k_dispose)) {
        a += take_any(s, a, e, ok_end);
    }
    if (a < e && j - i >= 2 && take_any(t, j - 2, j, later)) {
        a += take(s, a, e, "吧");
    }
    if (a < e) {
        a += take_any(s, a, e, tail);
    }
    return a == e;
}

/* 原文从 from 开始，能不能一小句一小句地被改写覆盖完 */
static bool covered(const toks_t *t, size_t from, const toks_t *s)
{
    static const char *const thanks[] = {"谢谢", "谢谢啊", "谢谢你", "谢谢你啊", "辛苦了", "辛苦你了", "麻烦你了", NULL};
    static const char *const agree[] = {"好", "好的", "好嘞", "行", "成", "得嘞", "嗯", "嗯嗯", "好的好的", NULL};
    bool agrees = take_any(t, from, t->n, k_dispose) || whole(t, from, t->n, k_agree);
    bool *at = calloc(t->n + 1, sizeof(*at)), *next = calloc(t->n + 1, sizeof(*next));   /* at[i] = 原文前 i 个字已说完 */
    bool ok = false;
    if (at && next) {
        at[from] = true;
        for (size_t a = 0; a < s->n;) {
            size_t e = a + 1;
            while (e < s->n && s->gap[e] == P_NONE) {
                e++;
            }
            bool question = s->ask[e];
            bool extra = !question && (whole(s, a, e, thanks) || (agrees && whole(s, a, e, agree)));
            memset(next, 0, (t->n + 1) * sizeof(*next));
            for (size_t i = from; i <= t->n; i++) {
                if (!at[i]) {
                    continue;
                }
                bool edge = i == from || i == t->n;
                next[i] = next[i] || (extra && (edge || t->gap[i] != P_NONE));
                for (size_t j = i + 1; j <= t->n && j - i <= e - a; j++) {
                    next[j] = next[j] || clause_ok(t, i, j, s, a, e, question);
                }
            }
            bool *x = at;
            at = next;
            next = x;
            a = e;
        }
        ok = at[t->n];
    }
    free(at);
    free(next);
    return ok;
}

bool ca_rewrite_ok(const char *typed, const char *said)
{
    /* 打字里的「跟他说…」是写给助理的，念的时候可以省 */
    static const char *const meta[] = {"我要说", "我想说", "你跟他说", "你跟她说", "你告诉他", "你告诉她", "帮我跟他说", "帮我说", "跟他说",
                                       "跟她说", "告诉他", "告诉她", "就说", NULL};
    if (!typed || !said) {
        return false;
    }
    if (!strcmp(typed, said)) {
        return true;
    }
    toks_t t = {0}, s = {0};
    bool ok = toks(typed, &t) && toks(said, &s) && t.n && s.n;
    if (ok) {
        size_t m = take_any(&t, 0, t.n, meta);
        ok = covered(&t, 0, &s) || (m && m < t.n && covered(&t, m, &s));
    }
    toks_free(&t);
    toks_free(&s);
    return ok;
}

/* ---------------- 候选 ---------------- */
const char *ca_default_hold(void) { return "稍等啊，我看一下。"; }

int ca_suggest_parse(const char *json, char options[CA_SUGGEST_N][CA_SUGGEST_MAX], char *hold, size_t hold_cap)
{
    int n = 0;
    for (int i = 0; i < CA_SUGGEST_N; i++) {
        options[i][0] = '\0';
    }
    ca_copy(hold, hold_cap, ca_default_hold());
    cJSON *root = ca_json_first(json);
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "suggest"), *it;
    cJSON_ArrayForEach(it, arr)
    {
        if (n == CA_SUGGEST_N || !cJSON_IsString(it) || ca_blank(it->valuestring)) {
            continue;
        }
        char tmp[CA_SUGGEST_MAX];
        bool dup = false;
        ca_copy_n(tmp, sizeof(tmp), it->valuestring, CA_SUGGEST_CHARS);
        for (int i = 0; i < n; i++) {
            dup = dup || !strcmp(options[i], tmp);
        }
        if (!dup) {
            memcpy(options[n++], tmp, sizeof(tmp));
        }
    }
    const char *h = ca_json_ptr(root, "hold");
    if (h && !ca_blank(h)) {
        ca_copy_n(hold, hold_cap, h, 30);
    }
    cJSON_Delete(root);
    return n;
}

/* ---------------- 转写整理 ---------------- */
typedef struct {
    uint32_t cp;
    uint16_t at, len;   /* 在原串里的位置 */
    bool keep;
} ch_t;

static ch_t *split(const char *s, size_t *n)
{
    ch_t *c = malloc((strlen(s) + 1) * sizeof(*c));
    *n = 0;
    for (const char *p = s; c && *p;) {
        ch_t *x = &c[(*n)++];
        x->at = (uint16_t)(p - s);
        x->len = (uint16_t)ca_u8(p, &x->cp);
        x->keep = true;
        p += x->len;
    }
    return c;
}

static size_t words(const char *s, uint32_t *seq, size_t max)
{
    size_t n = 0;
    while (*s && n < max) {
        uint32_t cp;
        s += ca_u8(s, &cp);
        if (ca_cp_word(cp)) {
            seq[n++] = cp;
        }
    }
    return n;
}

bool ca_is_echo(const char *heard, const char *said, bool tail)
{
    enum { M = 160 };
    uint32_t a[M], b[M];
    size_t na = heard ? words(heard, a, M) : 0, nb = said ? words(said, b, M) : 0, best = 0, from = 0;
    if (na < 5 || nb < 5) {
        return false;
    }
    uint8_t prev[M + 1] = {0}, cur[M + 1] = {0};   /* 最长连续相同段 */
    for (size_t i = 1; i <= na; i++) {
        for (size_t j = 1; j <= nb; j++) {
            cur[j] = a[i - 1] == b[j - 1] ? (uint8_t)(prev[j - 1] + 1) : 0;
            if (cur[j] > best) {
                best = cur[j];
                from = i - best;
            }
        }
        memcpy(prev, cur, sizeof(prev));
    }
    if (best == na && best * 10 >= nb * 7) {
        return true;       /* 整句都是我方那句的一大段 */
    }
    if (best < 6) {
        return false;
    }
    if (tail) {            /* 后一半：回声又被收了一遍，叠成两三遍，按我方那句算占比 */
        return best * 10 >= na * 6 || (best * 10 >= nb * 8 && na <= nb * 2 + 4);
    }
    /* 「那我放门口还是驿站？」：前面多出来的是他自己的话 */
    static const uint32_t own[] = {0x90A3, 0x54E6, 0x5662, 0x5BF9, 0x662F, 0x6240, 0x55EF, 0x5C31};   /* 那哦噢对是所嗯就 */
    bool reply = false;
    for (size_t i = 0; from > 0 && i < sizeof(own) / sizeof(own[0]); i++) {
        reply = reply || a[0] == own[i];
    }
    return !reply && best * 10 >= na * 8;
}

static bool is_digit(uint32_t cp)
{
    static const uint32_t cn[] = {0x96F6, 0x3007, 0x4E00, 0x5E7A, 0x4E8C, 0x4E24, 0x4E09, 0x56DB, 0x4E94, 0x516D, 0x4E03, 0x516B, 0x4E5D};
    for (size_t i = 0; i < sizeof(cn) / sizeof(cn[0]); i++) {
        if (cp == cn[i]) {
            return true;
        }
    }
    return (cp >= '0' && cp <= '9') || (cp >= 0xFF10 && cp <= 0xFF19);
}

/* w[a..a+len) 和 w[b..b+len) 一样，且不全是数字（「13812341234」里的重复是真的） */
static bool same_run(const ch_t *c, const uint16_t *w, size_t a, size_t b, size_t len)
{
    bool digits = true;
    for (size_t i = 0; i < len; i++) {
        if (c[w[a + i]].cp != c[w[b + i]].cp) {
            return false;
        }
        digits = digits && is_digit(c[w[a + i]].cp);
    }
    return !digits;
}

size_t ca_collapse_repeats(const char *in, char *out, size_t cap)
{
    enum { RUN = 60 };   /* 一段最多比这么长，再长的重复不是叠词 */
    size_t n = 0, m = 0, o = 0;
    out[0] = '\0';
    if (!in || strlen(in) > UINT16_MAX) {
        return 0;
    }
    ch_t *c = split(in, &n);
    uint16_t *w = malloc((n + 1) * sizeof(*w));   /* 留下来的字 */
    if (!c || !w) {
        free(c);
        free(w);
        return ca_copy(out, cap, in);
    }
    bool skip = false, cut_tail = false;
    for (size_t i = 0; i < n; i++) {
        if (!ca_cp_word(c[i].cp)) {
            c[i].keep = !skip && c[i].cp;   /* 删掉的那遍后面的标点也不要；坏字节不要 */
            continue;
        }
        skip = cut_tail = false;
        w[m++] = (uint16_t)i;
        for (size_t len = 3; len <= RUN && 2 * len <= m; len++) {
            if (same_run(c, w, m - 2 * len, m - len, len)) {
                for (size_t k = w[m - len]; k <= i; k++) {
                    c[k].keep = false;
                }
                m -= len;
                skip = cut_tail = true;
                break;
            }
        }
    }
    /* 句尾半截重复（「那就先这样，那就先。」）：尾巴是紧挨在前那段的开头 */
    for (size_t t = m > 3 ? (m - 1) / 2 : 0, done = 0; t >= 3 && !done; t--) {
        size_t k = m - t;
        for (size_t len = t + 1; t <= RUN && len <= k && len <= 2 * t + 2; len++) {
            if (same_run(c, w, k - len, k, t)) {
                for (size_t j = w[k]; j < n; j++) {
                    c[j].keep = false;
                }
                cut_tail = true;
                done = 1;
                break;
            }
        }
    }
    uint32_t last = 0;
    size_t last_len = 0;
    for (size_t i = 0; i < n && o + c[i].len < cap; i++) {
        if (c[i].keep) {
            memcpy(out + o, in + c[i].at, c[i].len);
            o += c[i].len;
            last = c[i].cp;
            last_len = c[i].len;
        }
    }
    out[o] = '\0';
    if (cut_tail && o) {
        if (last == 0xFF0C || last == 0x3001 || last == ',' || last == ' ') {
            o -= last_len;   /* 删到句尾后剩下逗号：换成句号 */
            out[o] = '\0';
            ca_cat(out, cap, &o, "。");
        } else if (ca_cp_word(last)) {
            ca_cat(out, cap, &o, "。");
        }
    }
    free(c);
    free(w);
    return o;
}
