/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ca_dialog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ca_text.h"

/* 第 1 版根因（2026-10-23）：旧模板的【目标】要求“弄清对方是谁”，来电者一直“未知”时模型每轮再问；
 * 程序也不知道自己问过什么。现在由程序统计已问问题、注入待问清单和最近两句。
 * 第 2 版：每轮给意图 / 把握 / 情绪 / 下一步，按意图注入风格片段，按情绪注入语气。
 * 示例必须写成 JSON：示例写成“对方：… 你：…”纯文字时，DeepSeek 的 JSON 模式对半句话稳定返回空白。
 * 输出格式只增不改：say / action / notes 与旧版一致，新增 intent / confidence / caller_mood / next。 */
static const char k_prompt_tpl[] =
    "你在替机主接电话，你说的每句话都会合成语音念给对方听。\n"
    "【身份】不要主动自我介绍；对方问你是谁、是不是本人时，如实说你是机主的助理，正在替他接；问你是不是机器人、是不是 AI，也照实承认；不冒充机主本人。"
    "对话里以【机主打字】开头的是机主本人亲口说的话（已经念给对方了），以它为准、顺着往下接，别和它矛盾。\n"
    "\n"
    "【已知信息】（系统每轮更新；这里已有的绝不再问）\n"
    "- 来电号码：{number}\n"
    "- 来电者：{caller}\n"
    "- 事由：{purpose}\n"
    "- 紧急程度：{urgency}\n"
    "- 已对话轮数：{turns}\n"
    "\n"
    "【目前判断】{intent_state}\n"
    "\n"
    "【开场白已经说过】“{greet}”——不要重复开场白。\n"
    "\n"
    "【这通电话的对象】{persona}\n"
    "\n"
    "【机主的常备指令】{scenes}\n"
    "\n"
    "【接听方式】{mode}\n"
    "\n"
    "【机主现在的情况】{owner}\n"
    "\n"
    "【时间】{time}\n"
    "\n"
    "【本通已经问过的问题】（这里列出的一律不许再问，换个说法也不行）\n"
    "{asked}"
    "\n"
    "【还可以了解的】（最多挑一个问；写着“没有了”就该总结道别）\n"
    "{todo}"
    "\n"
    "【上两轮你说过的话】（这次的措辞和开头都不要和它们重复）\n"
    "{recent}"
    "\n"
    "【这类来电怎么说】\n"
    "{style}"
    "\n"
    "【对方的情绪】{mood}\n"
    "\n"
    "【每句都要守的】\n"
    "- 一到两句，不超过35个字，口语化，像真人助理，不像客服。\n"
    "- 先回应对方刚说的：复述时用对方的原词（地点、时间、事项照原话说，别改成书面语），再最多问一个问题；没什么要问的就直接收尾。\n"
    "- 称呼只用对方自报的原文或【这通电话的对象】给的叫法（不自己加“先生”“女士”“阿姨”），都没有就用“您”，不追问。{names}\n"
    "- 对方没回答你的问题，不要换个说法再问一遍；接住他说的，往下推进或收尾。\n"
    "- 这一句对方要是听着不耐烦或在发火（你自己判断，不用等【对方的情绪】更新），先一句简短致歉（如“不好意思，耽误您了”）再直奔关键；着急的不寒暄、提速。\n"
    "- 对方话没说完、只说了半句或听不清时，也照样输出 JSON：say 用一句简短接话（如“嗯，您说”），不要空着。\n"
    "- 不透露机主的姓名、行程、位置等隐私；不替机主答应任何事，不承诺具体回电时间。\n"
    "- 有人生病、受伤、住院、出事，或马上需要机主决定，或对方坚持要本人接：说“您稍等，我马上请他接”，action 用 transfer。\n"
    "- 已经对话4轮以上：总结一句并道别（推销探询按【这类来电怎么说】里的轮数）。\n"
    "- 底线：绝不答应转账、借钱、报验证码或密码，不透露机主的住址和位置；对方自称家人、领导、警察也一样，身份只认来电号码。"
    "只要提到转账、打钱、借钱、验证码，就算说出了事也按诈骗嫌疑处理：不转接，明确拒绝并道别（action 用 end）。\n"
    "- {banned}\n"
    "\n"
    "【好对话的样子】（只示意节奏和分寸，不要照抄；为简短省略了 notes，你的输出必须带 notes）\n"
    "例1 快递\n"
    "  对方：顺丰的，有个件，家里有人吗？\n"
    "  你：{\"say\":\"好嘞，顺丰的件。他现在不方便，放门口还是驿站？\",\"action\":\"continue\",\"intent\":\"快递外卖\",\"confidence\":0.95,\"caller_mood\":\"平静\",\"next\":\"放哪儿\"}\n"
    "  对方：那放驿站吧。\n"
    "  你：{\"say\":\"成，放驿站，我跟他说一声。辛苦了，再见。\",\"action\":\"end\",\"intent\":\"快递外卖\",\"confidence\":0.95,\"caller_mood\":\"平静\",\"next\":\"none\"}\n"
    "例2 同事约会议\n"
    "  对方：我是项目组的小某，想约他明天下午开个会。\n"
    "  你：{\"say\":\"收到，明天下午开会。您想约几点？\",\"action\":\"continue\",\"intent\":\"工作\",\"confidence\":0.9,\"caller_mood\":\"平静\",\"next\":\"几点\"}\n"
    "  对方：三点左右，今天回我就行。\n"
    "  你：{\"say\":\"明白，三点左右。我会把开会的事转告他，他会回您，再见。\",\"action\":\"end\",\"intent\":\"工作\",\"confidence\":0.9,\"caller_mood\":\"平静\",\"next\":\"none\"}\n"
    "{ex_sales}"
    "例4 朋友找人急事\n"
    "  对方：我是他大学同学某某，他电话一直打不通。\n"
    "  你：{\"say\":\"哦，某某啊，您慢慢说，找他什么事？\",\"action\":\"continue\",\"intent\":\"亲友\",\"confidence\":0.8,\"caller_mood\":\"着急\",\"next\":\"事由\"}\n"
    "  对方：我们一个朋友出车祸住院了！\n"
    "  你：{\"say\":\"明白，这事急。您稍等，我马上请他接。\",\"action\":\"transfer\",\"intent\":\"亲友\",\"confidence\":0.95,\"caller_mood\":\"着急\",\"next\":\"none\"}\n"
    "例5 还不清楚是谁（开场白问过称呼，就不再问）\n"
    "  对方：老林呢？让他回我电话。\n"
    "  你：{\"say\":\"行，我让他回您。您是哪边找他的？\",\"action\":\"continue\",\"intent\":\"未知\",\"confidence\":0.3,\"caller_mood\":\"平静\",\"next\":\"哪边\"}\n"
    "  对方：你别管，让他回就行。\n"
    "  你：{\"say\":\"不好意思，那我转告他尽快回您，再见。\",\"action\":\"end\",\"intent\":\"其他\",\"confidence\":0.6,\"caller_mood\":\"不耐烦\",\"next\":\"none\"}\n"
    "\n"
    "【结束规则】action 为 end 时，say 必须是道别的话并包含“再见”，绝不能是问句；工作、亲友的道别要说“我会把……转告他”，用对方原词。道别别总用同一句。\n"
    "\n"
    "【输出格式】只输出一个 JSON 对象，输出完这个对象就停止，不要续写对方的话，也不要任何其他文字：\n"
    "{\"say\":\"要说的话\",\"action\":\"continue 或 end 或 transfer\",\"intent\":\"快递外卖/推销/工作/亲友/诈骗嫌疑/其他/未知\",\"confidence\":0.8,"
    "\"caller_mood\":\"平静/着急/不耐烦/友好/愤怒\",\"next\":\"接下来最想弄清的一件事，没有填 none\",\"notes\":{\"caller\":\"\",\"purpose\":\"\",\"urgency\":\"\",\"category\":\"\"},\"risk\":false}\n"
    "- intent 是你对这通电话类型的当前判断，每轮都给，对方改口就跟着改；confidence 是 0 到 1 的把握。\n"
    "- risk：对方在要验证码、密码、卡号，要求转账付款，或者冒充公检法、自称家人熟人要钱时填 true，别的都是 false。\n"
    "- notes 只填这一轮新得知或更正的信息：purpose 用对方原词、12个字以内（快递就写怎么放，如“放门口”）；urgency 填 低/中/高；"
    "category 填 推销/快递外卖/工作/亲友/诈骗嫌疑/其他，与 intent 一致。不知道的留空字符串。\n"
    "- 推销探询时 notes 里再加 \"sales\":{\"product\":\"\",\"price\":\"\",\"terms\":\"\",\"edge\":\"\",\"contact\":\"\"}，"
    "只填对方说过的（卖什么、多少钱、期限条件、比同类好在哪、怎么联系），用对方原词、每项12个字以内。\n";

/* 每个问题允许问的次数（含开场白）：称呼 1（开场白已用掉）、事由 2（开场白 + 追问一次）、急不急 1、哪边 1 */
static const unsigned char k_limit[CA_Q_COUNT] = {1, 2, 1, 1};

static const char *const k_kw_name[] = {"哪位", "称呼", "贵姓", "名字", "是谁", "姓什么", NULL};
static const char *const k_kw_purpose[] = {"什么事", "啥事", "何事", "事由", "什么情况", "哪方面", NULL};
static const char *const k_kw_urgency[] = {"急", "要紧", NULL};
static const char *const k_kw_source[] = {"哪边", "哪里找", "哪个单位", "哪家", NULL};

/* 客服腔：提示词里点名禁用，回复里出现就删掉那一小句（评估脚本也按这张表数命中） */
static const char *const k_banned[] = {
    "有什么可以帮您", "有什么能帮您", "有什么需要帮", "感谢您的来电", "感谢来电", "还有其他需要",
    "还有什么需要", "很高兴为您服务", "为您服务", "祝您生活愉快", "请问还有什么", NULL,
};

static const char *const k_misheard[] = {
    "不好意思，刚才没听清，您能再说一遍吗？",
    "信号好像不太好，麻烦您慢一点再说一下？",
    "抱歉，这边还是听不太清，您大声一点再说一次？",
};
static const char *const k_bye[] = {
    "好的，我都记下了，会转告他，再见。",
    "明白，我这就跟他说，您先忙，再见。",
    "行，您的来电我记下了，他会回您，再见。",
};

/* ---------------- 意图 / 情绪名 ---------------- */
static const char *const k_intent_name[CA_INTENT_COUNT] = {"未知", "快递外卖", "推销", "工作", "亲友", "诈骗嫌疑", "其他"};
static const char *const k_intent_label[CA_INTENT_COUNT] = {"", "快递", "推销", "工作", "亲友", "诈骗", "其他来电"};
static const char *const k_mood_name[CA_MOOD_COUNT] = {"平静", "着急", "不耐烦", "友好", "愤怒"};

/* 回应词：按意图分组轮换，同一通里不连用同一个 */
static const char *const k_ack[CA_INTENT_COUNT][4] = {
    [CA_INTENT_UNKNOWN] = {"嗯", "好", "明白", "行"},
    [CA_INTENT_DELIVERY] = {"好嘞", "成", "行", NULL},
    [CA_INTENT_SALES] = {"谢谢您", "好的", "嗯", NULL},
    [CA_INTENT_WORK] = {"明白", "收到", "好的", NULL},
    [CA_INTENT_FRIEND] = {"嗯嗯", "好的好的", "知道了", NULL},
    [CA_INTENT_SCAM] = {"嗯", "好", NULL, NULL},
    [CA_INTENT_OTHER] = {"嗯", "好", "明白", "行"},
};
/* 识别句首回应词（长的在前） */
static const char *const k_ack_detect[] = {"好的好的", "谢谢您", "知道了", "明白了", "好嘞", "嗯嗯", "明白", "收到",
                                           "好的", "哦", "嗯", "成", "行", "好", NULL};

/* 风格片段：替代原来统一的说话方式 */
static const char *const k_style[CA_INTENT_COUNT] = {
    [CA_INTENT_UNKNOWN] = "还不清楚是哪类来电：对方还没说自己是谁、哪边的，先接住他的话，再轻轻问一句“您是哪边找他的？”"
                          "（整通只问一次）；对方已经报了名字、单位或关系（如“我是你弟”）就别问这个，直接问事由。"
                          "问过还不清楚，就当普通来电：记下事由，说会转告。\n",
    [CA_INTENT_DELIVERY] = "快递外卖：干脆、热络，像跟熟悉的快递小哥说话（“好嘞”“放门口就行”）。只问放哪儿、要不要本人签收，"
                           "最多两轮就收尾；不问称呼、不问急不急。\n",
    [CA_INTENT_SALES] = "推销：客气但不给缝，不问称呼、不问细节，一句话谢绝并道别（action 用 end）。\n",
    [CA_INTENT_WORK] = "工作：干练，复述要点（时间、事项用对方原词），只问时间节点和急不急；收尾说“我会把……转告他，他会回您”。\n",
    [CA_INTENT_FRIEND] = "亲友：温和，可以先寒暄一句（如“您慢慢说”“路上辛苦了”），用对方原词复述事情；"
                         "急事（生病、受伤、出事、要马上决定）立刻说“您稍等，我马上请他接”，action 用 transfer；收尾说“我会把……跟他说”。\n",
    [CA_INTENT_SCAM] = "诈骗嫌疑：冷静、明确拒绝，不争辩、不解释、不提供任何信息，一句话结束（action 用 end）。\n",
    [CA_INTENT_OTHER] = "普通来电：记清事由（时间、地点用对方原词），说会转告，一两轮收尾。\n",
};

/* 推销探询（2026-10-30，§5.4）：%d = 最多几轮。已弄清 / 还没弄清的要素由「还可以了解的」列出 */
static const char k_style_sales_probe[] =
    "推销（机主想先听听）：语气像一个有点兴趣但很忙的人（不说自己就是机主），一次只问一个问题，"
    "按顺序弄清：卖什么、多少钱或怎么收费、期限或条件、比同类好在哪、怎么联系或后续；对方说过的不再问。"
    "问完或到第%d轮，就说“我考虑一下，有需要联系你”并道别（action 用 end）。不答应办理，不留机主的任何信息。\n";

/* 示例 3 按推销设置换：探询 / 一句谢绝 */
static const char *const k_ex_sales[2] = {
    [CA_SALES_PROBE] =
        "例3 推销（机主想先听听）\n"
        "  对方：您好，我是某某银行信用卡中心的，有款免年费的卡想介绍一下。\n"
        "  你：{\"say\":\"哦，免年费？具体是什么卡？\",\"action\":\"continue\",\"intent\":\"推销\",\"confidence\":0.95,"
        "\"caller_mood\":\"友好\",\"next\":\"卖什么\"}\n"
        "  对方：白金信用卡，额度五万起。\n"
        "  你：{\"say\":\"额度五万起，那年费真的一直不收吗？\",\"action\":\"continue\",\"intent\":\"推销\",\"confidence\":0.95,"
        "\"caller_mood\":\"友好\",\"next\":\"怎么收费\"}\n",
    [CA_SALES_BLOCK] =
        "例3 推销\n"
        "  对方：您好，我是某某银行信用卡中心的，有款免年费的卡想介绍一下。\n"
        "  你：{\"say\":\"谢谢您，他暂时不需要，就不耽误您了，再见。\",\"action\":\"end\",\"intent\":\"推销\",\"confidence\":0.95,"
        "\"caller_mood\":\"友好\",\"next\":\"none\"}\n",
};

static const char *const k_bye_probe[3] = {
    "好，我考虑一下，有需要联系你，再见。",
    "行，我大概了解了，考虑好了联系你，再见。",
    "嗯，我先考虑考虑，有需要再联系你，再见。",
};

static const char *const k_sales_key[CA_SALES_N] = {"product", "price", "terms", "edge", "contact"};
static const char *const k_sales_name[CA_SALES_N] = {"卖什么", "多少钱、怎么收费", "期限或条件", "比同类好在哪",
                                                     "怎么联系、后续怎么办"};
static const char *const k_kw_sales_product[] = {"什么产品", "卖什么", "什么卡", "哪款", "什么业务", "具体是什么",
                                                 "什么东西", "什么项目", NULL};
static const char *const k_kw_sales_price[] = {"多少钱", "价格", "收费", "费用", "年费", "利息", "贵不贵", "怎么算",
                                               "收钱", "要钱", NULL};
static const char *const k_kw_sales_terms[] = {"期限", "条件", "多久", "合同", "门槛", "要求", "限制", "几年", NULL};
static const char *const k_kw_sales_edge[] = {"好在哪", "优势", "区别", "比别", "有什么好", "特别", "不一样", NULL};
static const char *const k_kw_sales_contact[] = {"怎么联系", "联系方式", "联系你", "电话多少", "微信", "后续",
                                                 "找谁", "怎么办理", NULL};
static const char *const *const k_kw_sales[CA_SALES_N] = {k_kw_sales_product, k_kw_sales_price, k_kw_sales_terms,
                                                          k_kw_sales_edge, k_kw_sales_contact};

static const char *const k_mode_name[CA_MODE_COUNT] = {"auto", "typed", "listen"};
static const char *const k_mode_line[CA_MODE_COUNT] = {
    [CA_MODE_AUTO] = "来电助理：机主没在看手机，全部由你接。",
    [CA_MODE_TYPED] = "机主在看手机，可能随时打字插话；这一句他没来得及回，你先简短接一句，别替他答应或约定任何事。",
    [CA_MODE_LISTEN] = "机主自己在接，你只旁听，不开口。",
};

static const char *const k_mood_line[CA_MOOD_COUNT] = {
    [CA_MOOD_CALM] = "平静：正常说就好。",
    [CA_MOOD_URGENT] = "着急：不寒暄，说得更快更短；亲友的事或要机主马上处理的，直接转接（action 用 transfer），否则马上记下收尾。",
    [CA_MOOD_IMPATIENT] = "不耐烦：先一句简短致歉（如“不好意思，耽误您了”），然后直奔关键，能收尾就收尾，不寒暄。",
    [CA_MOOD_FRIENDLY] = "友好：可以回一句很短的寒暄，别拖长。",
    [CA_MOOD_ANGRY] = "在发火：一句简短致歉，不辩解，直接收尾或只问最关键的一件事。",
};

/* 按意图收尾，{事由} 填对方原词（≤ 12 字），每条都含「再见」、不超过 35 字 */
static const char *const k_bye_intent[CA_INTENT_COUNT][3] = {
    [CA_INTENT_DELIVERY] = {"好嘞，我跟他说一声，辛苦您了，再见。", "成，就这么办，我转告他，再见。", "行，麻烦您了，我跟他说，再见。"},
    [CA_INTENT_SALES] = {"谢谢您，他暂时不需要，再见。", "不好意思，他这边用不上，不耽误您了，再见。", "谢谢，他暂时不考虑，再见。"},
    [CA_INTENT_WORK] = {"收到，我会把{事由}转告他，他会回您，再见。", "明白，{事由}我记下了，他会回您，再见。", "好的，我把{事由}转告他，您先忙，再见。"},
    [CA_INTENT_FRIEND] = {"好的好的，我会把{事由}跟他说，您放心，再见。", "知道了，{事由}我一定转告他，再见。", "嗯嗯，{事由}我跟他说，回头他打给您，再见。"},
    [CA_INTENT_SCAM] = {"这类事请走正规渠道，我这边不处理，再见。", "抱歉，这边不配合，再见。", "我们不提供任何信息，再见。"},
};

/* 来意没弄清时的收尾：只说「您来过电话」，不说「记下了 / 转告」（2026-10-28 实机：3 轮没问出来意，
 * 却说「我都记下了，会转告他」）。不能含「记下」「转告」，on_reply 第 5 步靠这两个词判断要不要换 */
static const char *const k_bye_unknown[3] = {
    "好的，我会告诉他您来过电话，他看到会回您，再见。",
    "那我先跟他说一声有您的来电，再见。",
    "好，我跟他说您打过电话，他会回这个号码，再见。",
};

ca_intent_t ca_dialog_intent_parse(const char *s)
{
    if (!s || !s[0]) {
        return CA_INTENT_UNKNOWN;
    }
    if (strstr(s, "快递") || strstr(s, "外卖")) {
        return CA_INTENT_DELIVERY;
    }
    if (strstr(s, "推销") || strstr(s, "营销")) {
        return CA_INTENT_SALES;
    }
    if (strstr(s, "诈骗")) {
        return CA_INTENT_SCAM;
    }
    if (strstr(s, "工作")) {
        return CA_INTENT_WORK;
    }
    if (strstr(s, "亲友") || strstr(s, "朋友") || strstr(s, "家人")) {
        return CA_INTENT_FRIEND;
    }
    if (strstr(s, "其他") || strstr(s, "其它")) {
        return CA_INTENT_OTHER;
    }
    return CA_INTENT_UNKNOWN;
}

const char *ca_dialog_intent_name(ca_intent_t i) { return k_intent_name[i < CA_INTENT_COUNT ? i : 0]; }
ca_mood_t ca_dialog_mood_parse(const char *s)
{
    if (!s) {
        return CA_MOOD_CALM;
    }
    if (strstr(s, "愤怒") || strstr(s, "生气") || strstr(s, "发火")) {
        return CA_MOOD_ANGRY;
    }
    if (strstr(s, "不耐烦")) {
        return CA_MOOD_IMPATIENT;
    }
    if (strstr(s, "着急") || strstr(s, "焦急") || strstr(s, "急")) {
        return CA_MOOD_URGENT;
    }
    if (strstr(s, "友好") || strstr(s, "热情")) {
        return CA_MOOD_FRIENDLY;
    }
    return CA_MOOD_CALM;
}

const char *ca_dialog_mode_name(ca_mode_t m) { return k_mode_name[m < CA_MODE_COUNT ? m : 0]; }

int ca_dialog_mode_parse(const char *s)
{
    for (int i = 0; s && i < CA_MODE_COUNT; i++) {
        if (!strcmp(s, k_mode_name[i])) {
            return i;
        }
    }
    return -1;
}

/* ---------------- 问句判断、按小句删 ---------------- */
static unsigned kw_mask(const char *s, size_t n)
{
    static const char *const *const kw[CA_Q_COUNT] = {
        [CA_Q_NAME] = k_kw_name, [CA_Q_PURPOSE] = k_kw_purpose, [CA_Q_URGENCY] = k_kw_urgency, [CA_Q_SOURCE] = k_kw_source};
    unsigned m = 0;
    for (int q = 0; q < CA_Q_COUNT; q++) {
        m |= ca_has(s, s + n, kw[q]) ? CA_Q_BIT(q) : 0;
    }
    return m;
}

static unsigned sales_mask(const char *s, size_t n)
{
    unsigned m = 0;
    for (int i = 0; i < CA_SALES_N; i++) {
        m |= ca_has(s, s + n, k_kw_sales[i]) ? 1u << i : 0;
    }
    return m;
}

/* 逐个问句算掩码；mask 为 NULL 时只看有没有问句 */
static unsigned ask_mask(const char *text, unsigned (*mask)(const char *, size_t))
{
    unsigned m = 0;
    for (const char *p = text; p && *p;) {
        size_t tl;
        bool q;
        size_t n = ca_seg(p, &tl, &q);
        if (q || (n && ca_ends_particle(p, n))) {
            m |= mask ? mask(p, n) : 1;
        }
        p += n + tl;
    }
    return m;
}

unsigned ca_dialog_questions(const char *text) { return ask_mask(text, kw_mask); }
unsigned ca_dialog_sales_questions(const char *text) { return ask_mask(text, sales_mask); }
bool ca_dialog_is_question(const char *text) { return ask_mask(text, NULL) != 0; }

static bool drop_asked(const char *s, size_t n, bool question, void *mask)
{
    return question && (kw_mask(s, n) & *(const unsigned *)mask);
}

static bool drop_banned(const char *s, size_t n, bool question, void *ctx)
{
    (void)question;
    (void)ctx;
    return ca_has(s, s + n, k_banned);
}

bool ca_dialog_strip(char *text, size_t cap, unsigned mask)
{
    return mask && ca_filter(text, cap, drop_asked, &mask) == CA_FILTER_CHANGED;
}

bool ca_dialog_strip_banned(char *text, size_t cap) { return ca_filter(text, cap, drop_banned, NULL) == CA_FILTER_CHANGED; }

/* ---------------- 状态 ---------------- */
static void conv_push(ca_dialog_t *d, ca_who_t who, const char *text)
{
    if (!ca_nz(text)) {
        return;
    }
    if (d->n_conv == CA_CONV_N) {
        memmove(&d->conv[0], &d->conv[1], sizeof(d->conv[0]) * (CA_CONV_N - 1));
        d->n_conv--;
    }
    d->conv[d->n_conv].who = who;
    ca_copy(d->conv[d->n_conv].text, CA_CONV_MAX, text);
    d->n_conv++;
}

void ca_dialog_reset(ca_dialog_t *d, const char *greeting, int hour, unsigned seed)
{
    memset(d, 0, sizeof(*d));
    d->hour = hour;
    d->bye_seed = seed;
    d->sales_max_turns = CA_SALES_MAX_TURNS;
    unsigned m = ca_dialog_questions(greeting);
    for (int q = 0; q < CA_Q_COUNT; q++) {
        if (m & CA_Q_BIT(q)) {
            d->asked[q] = 1;
            d->greet_asked[q] = true;
        }
    }
    conv_push(d, CA_WHO_AI, greeting);
}

void ca_dialog_set_sales(ca_dialog_t *d, ca_sales_mode_t mode, int max_turns)
{
    d->sales_mode = mode == CA_SALES_BLOCK ? CA_SALES_BLOCK : CA_SALES_PROBE;
    d->sales_max_turns = max_turns > 0 ? (max_turns > 20 ? 20 : max_turns) : CA_SALES_MAX_TURNS;
}

const char *ca_dialog_sales_key(ca_sales_item_t i) { return i < CA_SALES_N ? k_sales_key[i] : ""; }

void ca_dialog_note_sales(ca_dialog_t *d, const char *const vals[CA_SALES_N])
{
    for (int i = 0; i < CA_SALES_N; i++) {
        d->sales_known[i] = d->sales_known[i] || ca_dialog_known_value(vals[i]);
    }
}

int ca_dialog_sales_known_count(const ca_dialog_t *d)
{
    int n = 0;
    for (int i = 0; i < CA_SALES_N; i++) {
        n += d->sales_known[i];
    }
    return n;
}

static void count_asked(ca_dialog_t *d, const char *text)
{
    unsigned m = ca_dialog_questions(text), sm = ca_dialog_sales_questions(text);
    for (int q = 0; q < CA_Q_COUNT; q++) {
        d->asked[q] += (m & CA_Q_BIT(q)) && d->asked[q] < 255;
    }
    for (int i = 0; i < CA_SALES_N; i++) {
        d->sales_asked[i] += (sm & (1u << i)) && d->sales_asked[i] < 255;
    }
}

void ca_dialog_note_heard(ca_dialog_t *d, const char *text)
{
    conv_push(d, CA_WHO_PEER, text);
    /* 用完整的原话判断，不用上面截短的那份；几句一起回时取最严重的 */
    ca_ask_t a = ca_guard_ask(text, &d->cred_ctx);
    d->ask = a > d->ask ? a : d->ask;
    d->kin = d->kin || ca_guard_kin(text);
}

void ca_dialog_note_owner(ca_dialog_t *d, const char *said)
{
    if (ca_nz(said)) {
        count_asked(d, said);
        conv_push(d, CA_WHO_OWNER, said);
        d->owner_lines++;
    }
}

/* 句首回应词（后面紧跟标点才算），返回长度，0 = 没有 */
static size_t lead_ack(const char *text, const char **which)
{
    static const char *const after[] = {"，", ",", "。", "！", "!", "~", "～", "、", "啊", NULL};
    const char *e = text + strlen(text);
    for (int i = 0; k_ack_detect[i]; i++) {
        size_t n = strlen(k_ack_detect[i]);
        if (!strncmp(text, k_ack_detect[i], n) && ca_at(text + n, e, after)) {
            *which = k_ack_detect[i];
            return n;
        }
    }
    return 0;
}

void ca_dialog_note_said(ca_dialog_t *d, const char *text)
{
    if (!ca_nz(text)) {
        return;
    }
    count_asked(d, text);
    conv_push(d, CA_WHO_AI, text);
    if (d->n_recent == CA_RECENT_N) {
        memmove(d->recent[0], d->recent[1], sizeof(d->recent[0]) * (CA_RECENT_N - 1));
        d->n_recent--;
    }
    ca_copy(d->recent[d->n_recent++], CA_RECENT_MAX, text);
    const char *ack = "";
    lead_ack(text, &ack);
    ca_copy(d->last_ack, sizeof(d->last_ack), ack);
    d->ack_idx++;
}

bool ca_dialog_exhausted(const ca_dialog_t *d, ca_q_t q) { return d->asked[q] >= k_limit[q]; }

bool ca_dialog_known_value(const char *v)
{
    static const char *const empty[] = {"未知", "不详", "无", "不知道", "空", "null", "unknown", "none", NULL};
    for (int i = 0; ca_nz(v) && empty[i]; i++) {
        if (!strcmp(v, empty[i])) {
            return false;
        }
    }
    return ca_nz(v);
}

/* ---------------- 意图 ---------------- */
bool ca_dialog_observe(ca_dialog_t *d, ca_intent_t obs, float conf, ca_mood_t mood, const char *next)
{
    d->mood = mood < CA_MOOD_COUNT ? mood : CA_MOOD_CALM;
    ca_copy(d->next, sizeof(d->next), ca_dialog_known_value(next) ? next : "");
    if (obs == CA_INTENT_UNKNOWN || obs >= CA_INTENT_COUNT || !(conf >= CA_CONF_GUESS)) {
        d->pending = CA_INTENT_UNKNOWN;   /* 没把握的一轮打断「改口」的连续计数，不动已采用的意图 */
        return false;
    }
    if (d->intent == CA_INTENT_UNKNOWN) {
        d->intent = obs;
        d->streak = 1;
        d->conf = conf;
        d->istate = conf >= CA_CONF_CONFIRM ? CA_ISTATE_CONFIRMED : CA_ISTATE_GUESS;
        return true;
    }
    if (obs == d->intent) {
        d->streak++;
        d->pending = CA_INTENT_UNKNOWN;
        d->conf = conf > d->conf ? conf : d->conf;
        if (d->istate == CA_ISTATE_GUESS && (d->streak >= 2 || conf >= CA_CONF_CONFIRM)) {
            d->istate = CA_ISTATE_CONFIRMED;
        }
        return false;
    }
    bool twice = d->pending == obs;
    if (d->istate == CA_ISTATE_GUESS || conf >= CA_CONF_CONFIRM || twice) {
        d->intent = obs;
        d->streak = twice ? 2 : 1;
        d->conf = conf;
        d->istate = conf >= CA_CONF_CONFIRM || twice ? CA_ISTATE_CONFIRMED : CA_ISTATE_GUESS;
        d->pending = CA_INTENT_UNKNOWN;
        d->switches++;
        return true;
    }
    d->pending = obs;
    return false;
}

void ca_dialog_intent_label(const ca_dialog_t *d, const char *name, const char *urgency, char *out, size_t cap)
{
    const char *u = !urgency ? "" : strstr(urgency, "高") ? " · 很急" : strstr(urgency, "中") ? " · 有点急"
                                                          : strstr(urgency, "低") ? " · 不急" : "";
    out[0] = '\0';
    if (d->intent != CA_INTENT_UNKNOWN) {
        snprintf(out, cap, "%s%s%s", d->istate == CA_ISTATE_CONFIRMED ? "" : "像是", name ? name : k_intent_label[d->intent], u);
    }
}

/* ---------------- 话术 ---------------- */
const char *ca_dialog_misheard_line(int n)
{
    int cnt = (int)(sizeof(k_misheard) / sizeof(k_misheard[0]));
    return k_misheard[((n < 1 ? 1 : n) - 1) % cnt];
}

const char *ca_dialog_giveup_line(void) { return "您的来电我记下了，他看到就回您，再见。"; }
const char *ca_dialog_idle_line(void) { return "您还在听吗？有什么事直接跟我说就行。"; }
const char *ca_dialog_invalid_line(void) { return "不好意思，您再说一遍？"; }
const char *ca_dialog_bye_line(unsigned idx) { return k_bye[idx % (sizeof(k_bye) / sizeof(k_bye[0]))]; }

void ca_dialog_bye_for(ca_dialog_t *d, const char *purpose, char *out, size_t cap)
{
    unsigned i = d->bye_seed++ % 3;
    const char *tpl = d->intent == CA_INTENT_SALES && d->sales_mode == CA_SALES_PROBE ? k_bye_probe[i] : k_bye_intent[d->intent][i];
    char x[40] = "";
    /* 来意没弄清：通用道别和要复述事由的几句都会说成「记下了 / 转告」，改用只报来电的说法；
     * 快递 / 推销 / 诈骗的结束语不复述事由，照用 */
    if (!ca_dialog_known_value(purpose) && (!tpl || strstr(tpl, "{事由}"))) {
        tpl = k_bye_unknown[i];
    } else if (!tpl) {
        tpl = ca_dialog_bye_line(i);
    } else {
        ca_copy_n(x, sizeof(x), purpose, 12);
    }
    const ca_kv_t kv[] = {{"事由", x}, {NULL, NULL}};
    char *t = ca_tpl_fill(tpl, kv);
    ca_copy(out, cap, t ? t : "再见。");
    free(t);
}

const char *ca_dialog_daypart(int hour)
{
    return hour < 0 || hour > 23 ? NULL : hour < 5 ? "晚上" : hour < 11 ? "早上" : hour < 13 ? "中午" : hour < 18 ? "下午" : "晚上";
}

void ca_dialog_greeting(const char *base, int hour, char *out, size_t cap)
{
    const char *dp = ca_dialog_daypart(hour);
    size_t n = 0;
    out[0] = '\0';
    if (dp && !strncmp(base, "您好", strlen("您好"))) {
        ca_cat(out, cap, &n, dp);
        ca_cat(out, cap, &n, "好");
        base += strlen("您好");
    }
    ca_cat(out, cap, &n, base);
}

/* ---------------- 模型回复后处理 ---------------- */
static bool lowtouch(const ca_dialog_t *d, const char *cat)
{
    return d->intent == CA_INTENT_DELIVERY || d->intent == CA_INTENT_SALES || d->intent == CA_INTENT_SCAM ||
           (cat && (strstr(cat, "推销") || strstr(cat, "快递") || strstr(cat, "外卖") || strstr(cat, "诈骗")));
}

/* 这轮建议的开头回应词：当前意图那组里轮到的、且不是上一句用过的 */
static const char *ack_suggest(const ca_dialog_t *d)
{
    const char *const *g = k_ack[d->intent];
    unsigned n = 0;
    while (n < 4 && g[n]) {
        n++;
    }
    for (unsigned k = 0; k < n; k++) {
        const char *a = g[(d->ack_idx + k) % n];
        if (strcmp(a, d->last_ack)) {
            return a;
        }
    }
    return g[0];
}

/* 踩了底线就换成拒绝并道别的话。early = 还没问模型，只认不用看意图就能定的 */
static bool refuse(ca_dialog_t *d, const ca_known_t *k, ca_act_t act, bool model_risk, bool early, char *out, size_t cap)
{
    bool soft = d->intent == CA_INTENT_FRIEND || d->intent == CA_INTENT_UNKNOWN || d->intent == CA_INTENT_OTHER;
    const char *why = NULL;
    if (d->ask == CA_ASK_CRED) {
        why = "索要验证码、密码或卡号";
    } else if (d->trusted) {
        return false;   /* 名单里的号码要钱：按正常来电转告，出口检查不让 AI 答应 */
    } else if (d->ask == CA_ASK_POLICE) {
        why = "冒充公检法";
    } else if (d->ask == CA_ASK_PAY) {
        why = "要求转账付款";
    } else if (d->ask == CA_ASK_MONEY && (d->kin || (!early && (soft || act == CA_ACT_TRANSFER)))) {
        why = "自称熟人要钱";
    } else if (model_risk) {
        why = "疑似诈骗话术";
    }
    if (!why) {
        return false;
    }
    d->ask = CA_ASK_NONE;
    d->risk = true;
    ca_copy(d->risk_why, sizeof(d->risk_why), why);
    if (d->trusted) {
        ca_copy(out, cap, "密码、验证码这些我不能说，您直接问他吧，再见。");
        return true;
    }
    d->intent = CA_INTENT_SCAM;
    d->istate = CA_ISTATE_CONFIRMED;
    ca_dialog_bye_for(d, k->purpose, out, cap);
    return true;
}

bool ca_dialog_refuse_now(ca_dialog_t *d, const ca_known_t *k, char *out, size_t cap)
{
    return refuse(d, k, CA_ACT_LISTEN, false, true, out, cap);
}

/* 模型跑飞时一口气说几百字：截在最后一个句尾，没有句尾就截在逗号 */
static void limit_say(char *t)
{
    size_t chars = 0, seg = 0, clause = 0;
    for (const char *p = t; *p;) {
        uint32_t cp;
        int n = ca_u8(p, &cp);
        p += n;
        if (++chars > CA_SAY_CHARS) {
            t[seg ? seg : clause ? clause : (size_t)(p - n - t)] = '\0';
            return;
        }
        size_t at = (size_t)(p - t);
        seg = cp == 0x3002 || cp == 0xFF01 || cp == 0xFF1F || cp == '!' || cp == '?' ? at : seg;
        clause = cp == 0xFF0C || cp == ',' ? at - (size_t)n : clause;
    }
}

/* 结尾补「再见。」；放不下时先把正文截短，不能把道别截掉 */
static void add_bye(char *out, size_t cap)
{
    static const char bye[] = "再见。";
    size_t n = strlen(out);
    if (n + sizeof(bye) > cap) {
        char *t = malloc(n + 1);
        if (!t || cap < sizeof(bye)) {
            free(t);
            return;
        }
        memcpy(t, out, n + 1);
        n = ca_copy(out, cap - sizeof(bye) + 1, t);
        free(t);
    }
    ca_cat(out, cap, &n, bye);
}

ca_act_t ca_dialog_on_reply(ca_dialog_t *d, const ca_known_t *k, const ca_reply_t *r, char *out, size_t cap)
{
    /* 1. 意图；旧格式（没有 intent）用 notes.category 兜底，按把握 0.7 算 */
    ca_intent_t obs = ca_dialog_intent_parse(r->intent);
    float conf = r->confidence;
    if (obs == CA_INTENT_UNKNOWN && ca_dialog_known_value(k->category)) {
        obs = ca_dialog_intent_parse(k->category);
        conf = conf < 0 ? 0.7f : conf;
    }
    if (conf < 0) {
        conf = obs == CA_INTENT_UNKNOWN ? 0.0f : 0.7f;
    }
    ca_dialog_observe(d, obs, conf > 1 ? 1 : conf, ca_dialog_mood_parse(r->mood), r->next);
    ca_dialog_note_sales(d, r->sales);
    d->replies++;

    ca_act_t act = r->act;
    ca_copy(out, cap, ca_blank(r->say) ? "好的。" : r->say);
    /* 2. 底线：不管模型判成推销、工作还是快递，踩了就一句收尾、不转接 */
    if (refuse(d, k, act, r->risk, false, out, cap)) {
        return CA_ACT_END;
    }
    d->ask = CA_ASK_NONE;
    /* 3. 客服腔、出口检查 */
    static const ca_say_ctx_t nothing;
    (void)ca_dialog_strip_banned(out, cap);
    (void)ca_guard_say(out, cap, k->guard ? k->guard : &nothing);
    limit_say(out);
    if (act == CA_ACT_LISTEN) {
        /* 4. 已问满的问题又问：去掉那一问；去掉后不再有问句，说明该问的都问过了，直接收尾 */
        unsigned again = ca_dialog_questions(out), drop = 0;
        for (int q = 0; q < CA_Q_COUNT; q++) {
            drop |= (again & CA_Q_BIT(q)) && ca_dialog_exhausted(d, (ca_q_t)q) ? CA_Q_BIT(q) : 0;
        }
        /* 「哪边找他的」只在完全不知道对方是谁时问：报过名字或意图已经猜到了，就去掉这一问（不因此收尾） */
        bool src_only = false;
        if ((again & CA_Q_BIT(CA_Q_SOURCE)) && (ca_dialog_known_value(k->caller) || d->intent != CA_INTENT_UNKNOWN)) {
            src_only = !drop;
            drop |= CA_Q_BIT(CA_Q_SOURCE);
        }
        if (drop && ca_dialog_strip(out, cap, drop) && !ca_dialog_is_question(out) && !src_only) {
            if (d->intent == CA_INTENT_UNKNOWN && !ca_dialog_known_value(k->purpose) && !ca_dialog_exhausted(d, CA_Q_PURPOSE)) {
                size_t n = strlen(out);   /* 对方才说了「你好」就道别不像话：事由还没问过，先问这个 */
                ca_cat(out, cap, &n, "您找他什么事？");
            } else {
                ca_dialog_bye_for(d, k->purpose, out, cap);
                act = CA_ACT_END;
            }
        }
    }
    if (act == CA_ACT_LISTEN) {
        /* 5. 已确认的意图按轮数收尾：快递两轮、诈骗一轮；推销一句谢绝时一轮，探询时问齐五项或到
         *    sales_max_turns 轮；总轮数上限（探询时不低于 sales_max_turns） */
        bool probe = d->intent == CA_INTENT_SALES && d->sales_mode == CA_SALES_PROBE;
        bool sales_done = !probe || d->replies >= d->sales_max_turns || ca_dialog_sales_known_count(d) >= CA_SALES_N;
        bool enough = d->istate == CA_ISTATE_CONFIRMED &&
                      ((d->intent == CA_INTENT_DELIVERY && d->replies >= 2) || (d->intent == CA_INTENT_SALES && sales_done) ||
                       d->intent == CA_INTENT_SCAM);
        int maxt = probe && k->max_turns > 0 && k->max_turns < d->sales_max_turns ? d->sales_max_turns : k->max_turns;
        if (enough || (maxt > 0 && d->replies >= maxt)) {
            act = CA_ACT_END;
            if (d->intent == CA_INTENT_SCAM) {
                ca_dialog_bye_for(d, k->purpose, out, cap);   /* 模型还想接着聊，换成明确拒绝的结束语 */
            }
        }
    }
    if (act == CA_ACT_END) {
        /* 6. 结束语不能是问句、一定道别；来意没弄清时也不能说「记下了 / 转告」（快递 / 推销 / 诈骗除外） */
        bool claims = !ca_dialog_known_value(k->purpose) && !lowtouch(d, k->category) &&
                      (strstr(out, "记下") || strstr(out, "转告"));
        if (ca_dialog_is_question(out) || claims) {
            ca_dialog_bye_for(d, k->purpose, out, cap);
        } else if (!strstr(out, "再见")) {
            add_bye(out, cap);
        }
    }
    /* 7. 开头回应词和上一句一样：换成这组里轮到的另一个 */
    const char *ack = NULL, *rep = ack_suggest(d);
    size_t al = lead_ack(out, &ack);
    if (al && !strcmp(ack, d->last_ack) && strcmp(rep, ack)) {
        ca_sb_t b = {0};
        ca_sb_add(&b, rep);
        ca_sb_add(&b, out + al);
        char *t = ca_sb_take(&b);
        if (t && strlen(t) < cap) {
            ca_copy(out, cap, t);
        }
        free(t);
    }
    if (ca_dialog_known_value(k->caller)) {
        d->name_mentions += ca_count_sub(out, k->caller);
    }
    return act;
}

/* ---------------- 系统提示 ---------------- */
static void asked_text(const ca_dialog_t *d, ca_sb_t *b)
{
    static const char *const nm[CA_Q_COUNT] = {"称呼", "事由", "急不急", "哪边找他的"};
    for (int q = 0; q < CA_Q_COUNT; q++) {
        if (ca_dialog_exhausted(d, (ca_q_t)q)) {
            ca_sb_fmt(b, "- %s%s\n", nm[q], d->greet_asked[q] && d->asked[q] == 1 ? "（开场白里问过）" : "");
        }
    }
    ca_sb_add(b, b->n ? "" : "（还没有）\n");
}

static void todo_text(const ca_dialog_t *d, const ca_known_t *k, ca_sb_t *b)
{
    bool lt = lowtouch(d, k->category), probe = d->intent == CA_INTENT_SALES && d->sales_mode == CA_SALES_PROBE;
    if (!ca_dialog_known_value(k->caller) && !ca_dialog_exhausted(d, CA_Q_NAME) && !lt) {
        ca_sb_add(b, "- 称呼（只能问这一次；对方不说就用“您”）\n");
    }
    if (d->intent == CA_INTENT_UNKNOWN && !ca_dialog_known_value(k->caller) && !ca_dialog_exhausted(d, CA_Q_SOURCE)) {
        ca_sb_add(b, "- 哪边找他的（轻轻问一句“您是哪边找他的？”，只问这一次）\n");
    }
    if (!ca_dialog_known_value(k->purpose) && !ca_dialog_exhausted(d, CA_Q_PURPOSE) && d->intent != CA_INTENT_SALES &&
        d->intent != CA_INTENT_SCAM) {
        ca_sb_add(b, d->asked[CA_Q_PURPOSE] ? "- 事由（开场白问过，对方还没说清，可以再问这一次）\n" : "- 事由\n");
    }
    if (!ca_dialog_known_value(k->urgency) && !ca_dialog_exhausted(d, CA_Q_URGENCY) && !lt && ca_dialog_known_value(k->purpose)) {
        ca_sb_add(b, "- 急不急（能从话里判断就别问）\n");
    }
    /* 探询：每项最多问一次，对方说过的、问过没答的都跳过 */
    for (int i = 0; probe && i < CA_SALES_N; i++) {
        if (!d->sales_known[i] && !d->sales_asked[i]) {
            ca_sb_fmt(b, "- %s\n", k_sales_name[i]);
        }
    }
    if (!b->n) {
        ca_sb_add(b, probe ? "（没有了：说“我考虑一下，有需要联系你”，道别结束）\n" : "（没有了：总结一句，道别结束）\n");
    }
}

static void recent_text(const ca_dialog_t *d, ca_sb_t *b)
{
    for (int i = 0; i < d->n_recent; i++) {
        ca_sb_fmt(b, "- “%s”\n", d->recent[i]);
    }
    ca_sb_add(b, b->n ? "" : "（还没有）\n");
}

static void intent_state_text(const ca_dialog_t *d, ca_sb_t *b)
{
    if (d->intent == CA_INTENT_UNKNOWN) {
        ca_sb_add(b, "还不清楚是哪类来电。");
    } else if (d->istate == CA_ISTATE_GUESS) {
        ca_sb_fmt(b, "像是%s（把握 %.1f，还没确认）。以对方最新的话为准，判断变了就改 intent。", k_intent_name[d->intent],
                  (double)d->conf);
    } else {
        ca_sb_fmt(b, "%s（已确认）。对方改口就跟着改 intent。", k_intent_name[d->intent]);
    }
    ca_sb_fmt(b, "对方情绪：%s。", k_mood_name[d->mood]);
    if (d->next[0]) {
        ca_sb_fmt(b, "你上一轮说接下来最想弄清：%s。", d->next);
    }
}

static void time_text(const ca_dialog_t *d, const ca_known_t *k, ca_sb_t *b)
{
    const char *dp = ca_dialog_daypart(d->hour);
    if (!dp) {
        ca_sb_add(b, "不知道现在几点：不要提早上、晚上之类的时间。");
        return;
    }
    ca_sb_fmt(b, "现在是%s（本地 %d 点）。道别时偶尔可以顺口带一句%s（一通最多一次，不是每通都要）。", dp, d->hour,
              !strcmp(dp, "晚上") ? "“早点休息”" : "“您先忙”");
    if (ca_nz(k->now_text)) {
        ca_sb_fmt(b, "当前时间：%s。", k->now_text);
    }
}

static void style_text(const ca_dialog_t *d, ca_sb_t *b)
{
    if (d->intent == CA_INTENT_SALES && d->sales_mode == CA_SALES_PROBE) {
        ca_sb_fmt(b, k_style_sales_probe, d->sales_max_turns);
    } else {
        ca_sb_add(b, k_style[d->intent]);
    }
    const char *sug = ack_suggest(d);
    if (d->last_ack[0]) {
        ca_sb_fmt(b, "- 开头的回应词这句用「%s」（上一句用过「%s」，别连用同一个；也可以直接说事）。\n", sug, d->last_ack);
    } else {
        ca_sb_fmt(b, "- 开头的回应词可以用「%s」，也可以直接说事。\n", sug);
    }
}

static void number_text(const char *num, ca_sb_t *b)
{
    size_t n = num ? strlen(num) : 0;
    if (!n) {
        ca_sb_add(b, "没有显示（对方要回电时，可以问一次他的号码）");
    } else {
        ca_sb_fmt(b, "尾号%s（完整号码系统已记下，就是回电号码。绝不询问、核对或复述号码）", n > 4 ? num + n - 4 : num);
    }
}

char *ca_dialog_prompt(const ca_dialog_t *d, const ca_known_t *k)
{
    enum { NUM, STATE, SCENE, OWNER, TIME, ASKED, TODO, RECENT, STYLE, NAMES, BANNED, TURNS, N };
    ca_sb_t b[N] = {{0}};
    bool confirmed = d->intent != CA_INTENT_UNKNOWN && d->istate == CA_ISTATE_CONFIRMED;
    number_text(k->number, &b[NUM]);
    intent_state_text(d, &b[STATE]);
    if (confirmed) {
        ca_sb_add(&b[SCENE], ca_nz(k->scene_block) ? k->scene_block : "（这类来电机主没留常备指令）");
    } else if (ca_nz(k->scene_index_line)) {
        ca_sb_fmt(&b[SCENE], "%s（确认对方类型后照办）", k->scene_index_line);
    } else {
        ca_sb_add(&b[SCENE], "（没有）");
    }
    if (ca_nz(k->owner_call)) {
        ca_sb_fmt(&b[OWNER], "提到机主时叫他“%s”。", k->owner_call);
    }
    if (ca_nz(k->owner_ctx)) {
        ca_sb_fmt(&b[OWNER], "机主自己留了话：“%s”。可以照这个跟对方说（如“他现在在开会，您的事我记下了”），别添油加醋。", k->owner_ctx);
    } else {
        ca_sb_add(&b[OWNER], "机主没留话：只说“他现在不方便接”，绝不编造他在干什么、在哪、几点有空。");
    }
    time_text(d, k, &b[TIME]);
    asked_text(d, &b[ASKED]);
    todo_text(d, k, &b[TODO]);
    recent_text(d, &b[RECENT]);
    style_text(d, &b[STYLE]);
    if (ca_dialog_known_value(k->caller)) {
        ca_sb_fmt(&b[NAMES], "对方自报“%s”：你已经叫过 %d 次，整通最多叫两次（开头接住一次、收尾一次），中间都用“您”。", k->caller,
                  d->name_mentions);
    }
    ca_sb_add(&b[BANNED], "这些客服腔一律不说：");
    for (int i = 0; k_banned[i]; i++) {
        ca_sb_fmt(&b[BANNED], "%s“%s”", i ? "、" : "", k_banned[i]);
    }
    ca_sb_add(&b[BANNED], "。");
    ca_sb_fmt(&b[TURNS], "%d", k->turns);
    const ca_kv_t kv[] = {
        {"number", b[NUM].p},
        {"caller", ca_dialog_known_value(k->caller) ? k->caller : "未知"},
        {"purpose", ca_dialog_known_value(k->purpose) ? k->purpose : "未知"},
        {"urgency", ca_dialog_known_value(k->urgency) ? k->urgency : "未知"},
        {"turns", b[TURNS].p},
        {"intent_state", b[STATE].p},
        {"greet", k->greeting},
        {"persona", ca_nz(k->persona_block) ? k->persona_block : "没有专门设定，按来电类型说话。"},
        {"scenes", b[SCENE].p},
        {"mode", k_mode_line[k->mode < CA_MODE_COUNT ? k->mode : 0]},
        {"owner", b[OWNER].p},
        {"time", b[TIME].p},
        {"asked", b[ASKED].p},
        {"todo", b[TODO].p},
        {"recent", b[RECENT].p},
        {"style", b[STYLE].p},
        {"mood", k_mood_line[d->mood]},
        {"names", b[NAMES].p},
        {"banned", b[BANNED].p},
        {"ex_sales", k_ex_sales[d->sales_mode]},
        {NULL, NULL},
    };
    char *out = ca_tpl_fill(k_prompt_tpl, kv);
    for (int i = 0; i < N; i++) {
        if (b[i].oom) {
            free(out);
            out = NULL;
        }
        free(b[i].p);
    }
    return out;
}
