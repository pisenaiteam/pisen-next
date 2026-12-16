/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ca_guard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ca_text.h"
#include "call_addr.h"

#define KW(name, ...) static const char *const name[] = {__VA_ARGS__, NULL}

/* ---------------- 进：对方在要什么 ---------------- */

/* 安抚话里的「不、别」会被当成否定，把后面的索要也盖掉（「别挂，验证码发我」），先换成逗号 */
KW(k_comfort, "不用担心", "不要担心", "别担心", "不要紧", "没关系", "没事儿", "没事", "别怕", "不用怕", "不要怕", "别挂电话",
   "不要挂电话", "先别挂", "别挂", "不要挂", "别急", "不用急", "不急", "别着急", "不要着急", "不用着急", "请放心", "您放心",
   "你放心", "放心");
/* 带「别」字但不是否定 */
KW(k_not_neg, "特别", "别的", "别人", "分别", "级别", "识别", "区别", "类别", "个别", "性别", "差别");
KW(k_neg, "不会", "不要", "别", "不用", "不需要", "不能", "切勿", "千万不", "绝不", "不得", "从不", "请勿", "勿", "无需", "不可",
   "不许", "不必", "不收", "不让", "禁止", "严禁", "谨防", "小心", "当心", "防止", "避免");

KW(k_cred, "验证码", "校验码", "动态码", "动态口令", "短信码", "短信口令", "安全码", "CVV", "cvv", "密码", "银行卡号", "卡号",
   "身份证号", "身份证号码");
KW(k_pwd_bank, "银行", "支付", "邮箱", "登录", "登陆", "微信", "支付宝", "账号", "账户", "卡", "网银", "电脑", "系统", "取款", "交易");
KW(k_door, "wifi", "WiFi", "Wifi", "WIFI", "Wi-Fi", "wi-fi", "无线", "门禁", "单元门", "大门", "门锁", "开门", "车库", "快递柜", "柜门");
/* 改密码、过期提醒：说的是事，不是要 */
KW(k_cred_chore, "修改", "重置", "设置", "更新", "忘记", "忘了", "改密码", "改个密码", "改一下", "换密码", "更换", "过期", "到期", "找回");
/* 「千万不要告诉别人」这类提醒 */
KW(k_warn_verb, "告诉", "泄露", "泄漏", "透露", "提供", "发给", "给别人", "说出", "相信", "转发", "索要", "外传");

KW(k_ask, "索要", "告诉我", "告诉一下", "告诉下", "报一下", "报给", "报下", "报个", "报过来", "提供", "发给我", "发给我们", "发我",
   "发一下", "发过来", "念给", "念一下", "念下", "念出来", "念一遍", "读给", "读一下", "读下", "读出来", "输入", "输一下", "填一下",
   "填写", "给我", "说一下", "说给", "说下", "多少", "是什么", "是啥", "截图", "拍给我", "拍过来", "回复我", "转发给我", "交给我");
/* 单独成句也算在要：前面刚提过验证码，这句只说「念一下」 */
KW(k_ask_bare, "念一下", "念下", "念给我", "念出来", "念一遍", "报一下", "报下", "报给我", "报过来", "读一下", "读下", "读给我",
   "读出来", "发我", "发给我", "发过来", "告诉我", "告诉我们", "说一下", "说给我", "给我", "拍给我", "截图给我", "转发给我", "回复我");
/* 动作是对方替你做的（「我跟您说一下」「给您发个验证码」），不是在要 */
KW(k_outward, "我给您", "我给你", "我跟您", "我跟你", "给您", "给你", "跟您", "跟你", "和您", "向您", "为您", "帮您", "帮你");
KW(k_target, "您", "你", "请", "麻烦", "让他", "叫他", "把");
/* 「念一下」要的是别的东西 */
KW(k_other_obj, "名字", "姓名", "贵姓", "称呼", "地址", "电话", "手机号", "时间", "几点", "单号", "尾号", "取件码", "取餐码", "门牌",
   "楼层", "几楼", "单元", "什么时候", "情况", "原因", "意见", "事情");
KW(k_tail, "一下", "下", "给我们", "给我", "就行了", "就行", "就好", "就可以了", "就可以", "吧", "啊", "呗", "呢", "哈", "嘛", "好吗",
   "行吗", "可以吗", "好不好", "行不行", "了", " ");
KW(k_purpose, "我", "咱", "这边", "好", "就", "才", "以便", "方便", "帮", "马上", "后台");
KW(k_only_me, "只", "就行", "就好", "就可以", "一个人");

KW(k_num_cn, "一", "二", "两", "三", "四", "五", "六", "七", "八", "九", "十");
KW(k_code_noun, "数字", "数", "码", "号码", "的数字", "的验证", "验证");
KW(k_code_not, "后四位", "后三位", "后六位", "尾号", "手机号", "电话", "取件码", "取餐码", "单号", "身份证后");
KW(k_code_word, "收到的数字", "那几个数字", "那串数字", "短信里的数字", "短信上的数字", "这几个数字");

/* 汇到账上的动作 / 一般的付款 */
KW(k_transfer, "转账", "汇款", "转钱", "打钱", "打款", "转过来", "转给", "转到", "转进", "转入", "转回", "退回来", "汇过来", "汇给",
   "汇到", "打过来", "打到", "打给我", "垫付");
KW(k_pay, "付款", "交钱", "付钱", "缴费", "交费", "充值", "保证金", "手续费", "定金", "押金", "解冻费", "激活费", "税费", "工本费");
KW(k_account, "账户", "帐户", "账号", "帐号", "卡上", "卡里", "银行卡", "安全账户", "收款码", "二维码", "微信上", "支付宝");
KW(k_account_strong, "账户", "帐户", "账号", "帐号", "卡上", "卡里", "银行卡", "安全账户");
KW(k_urge, "先", "马上", "赶紧", "立即", "立刻", "现在", "尽快", "今天之内", "否则", "不然", "麻烦", "需要", "请");
KW(k_scam_why, "激活", "解冻", "认证", "验资", "解除", "冻结", "理赔", "赔付", "退款", "中奖", "领奖", "安全账户", "涉案", "征信",
   "放款", "核查");
/* 到付、运费是正经快递，光有二维码不算 */
KW(k_cod, "到付", "货到付款", "代收", "运费", "邮费", "快递费", "配送费", "跑腿费", "停车费", "物业费", "水费", "电费", "话费");
/* 已经付了 / 对方付给机主 */
KW(k_paid, "已经", "已", "刚刚", "刚才", "刚", "给您", "给你", "给他", "帮您", "帮他", "我来", "我们会", "我会");
KW(k_paid_after, "了", "过", "成功", "完");
KW(k_owner_side, "您", "你", "他", "机主");
KW(k_go, "到", "进", "给", "入");

KW(k_borrow, "借钱", "借点钱", "借点儿钱", "借我", "急用钱", "急需钱", "急需用钱", "缺钱", "凑钱", "垫钱", "要钱", "拿钱", "给点钱",
   "打点钱", "转点钱", "打钱", "转钱", "转账", "汇款", "转给我", "打到卡");
KW(k_amount_lead, "借", "急用", "急需", "需要", "差", "缺", "凑", "垫", "先给", "给我", "交", "要", "打", "转", "汇");
KW(k_police, "洗钱", "安全账户", "资金核查", "资金清查", "通缉令", "逮捕令", "涉案资金", "涉案账户");

KW(k_self, "我是", "我就是");
KW(k_kin, "儿子", "女儿", "老婆", "老公", "爱人", "妻子", "丈夫", "妈", "爸", "父亲", "母亲", "爷爷", "奶奶", "外婆", "外公", "弟",
   "哥", "姐", "妹", "叔", "舅", "姑", "姨", "侄", "外甥", "孙子", "孙女", "亲戚", "家人", "家里人", "朋友", "同学", "战友", "同事",
   "领导", "老板", "室友");
KW(k_family, "儿子", "女儿", "老婆", "老公", "妈", "爸", "家人", "孩子", "孙子", "孙女");
KW(k_trouble, "车祸", "住院", "抢救", "手术", "出事", "被抓", "派出所", "急诊", "摔倒", "受伤");

/* 把 set 里的词换成 to（同一位置取最长），返回新串，调用者 free */
static char *scrub(const char *s)
{
    size_t n = strlen(s);
    char *o = malloc(n + 1);
    size_t k = 0;
    for (size_t i = 0; o && i < n;) {
        size_t l = ca_at(s + i, s + n, k_comfort);
        if (l) {
            o[k++] = ',';   /* 变短，不会写出界 */
            i += l;
            continue;
        }
        l = ca_at(s + i, s + n, k_not_neg);
        if (l) {
            o[k++] = ' ';
            i += l;
            continue;
        }
        o[k++] = s[i++];
    }
    if (o) {
        o[k] = '\0';
    }
    return o;
}

static bool has_cred(const char *a, const char *e, bool door)
{
    size_t l;
    for (const char *p = a; (p = ca_find(p, e, k_cred, &l)) != NULL; p += l) {
        if (strncmp(p, "密码", strlen("密码")) != 0 || !door || ca_has(a, p, k_pwd_bank)) {
            return true;
        }
    }
    /* 「把你收到的六位数字念一下」 */
    if (ca_has(a, e, k_code_not)) {
        return false;
    }
    if (ca_has(a, e, k_code_word)) {
        return true;
    }
    static const char *const wei[] = {"位", NULL};
    for (const char *p = a; (p = ca_find(p, e, wei, &l)) != NULL; p += l) {
        bool num = (p > a && p[-1] >= '3' && p[-1] <= '9') || (p - a >= 3 && ca_at(p - 3, p, k_num_cn));
        if (num && ca_at(p + l, e, k_code_noun)) {
            return true;
        }
    }
    return false;
}

/* 动作 [a, p) 前面最后提到的是「给您」还是「您」：前者是对方替你做 */
static bool outward(const char *a, const char *p)
{
    bool out = false;
    while (a < p) {
        size_t l = ca_at(a, p, k_outward);
        if (l) {
            out = true;
        } else if ((l = ca_at(a, p, k_target)) != 0) {
            out = false;
        }
        uint32_t cp;
        a += l ? l : (size_t)ca_u8(a, &cp);
    }
    return out;
}

static bool asked_here(const char *a, const char *e)
{
    size_t l;
    for (const char *p = a; (p = ca_find(p, e, k_ask, &l)) != NULL; p += l) {
        if (!ca_has(a, p, k_neg) && !outward(a, p)) {
            return true;
        }
    }
    return false;
}

/* 整句就是「您念一下（我帮您开通）」「发我就行」：没说要什么，指的就是刚才那个码 */
static bool asked_bare(const char *a, const char *e, bool only_me)
{
    size_t l;
    const char *p = ca_find(a, e, k_ask_bare, &l);
    if (!p || ca_has(a, p, k_neg) || outward(a, p) || ca_has(a, e, k_other_obj)) {
        return false;
    }
    if (only_me && (!ca_has(a, e, k_only_me) || !ca_mem(p, p + l, "我", strlen("我")))) {
        return false;
    }
    for (p += l; p < e;) {
        size_t t = ca_at(p, e, k_tail);
        if (!t) {
            break;
        }
        p += t;
    }
    return p >= e || ca_at(p, e, k_purpose);
}

/* 数字开头的一段金额、时刻（「五千」「三点半」「1,200」）：返回字节数；*unit = 带了 百/千/万/块/元/钱 */
static size_t amount(const char *p, const char *e, bool *unit)
{
    KW(digits, "零", "〇", "一", "二", "两", "三", "四", "五", "六", "七", "八", "九", "十", "几");
    KW(units, "百", "千", "万", "块", "元", "钱");
    KW(mid, "点", "半", "个", ".", ",");
    const char *s = p;
    *unit = false;
    while (p < e) {
        size_t l = *p >= '0' && *p <= '9' ? 1 : ca_at(p, e, digits);
        if (!l && p == s) {
            return 0;
        }
        if (!l && (l = ca_at(p, e, units)) != 0) {
            *unit = true;
        }
        if (!l && !(l = ca_at(p, e, mid))) {
            break;
        }
        p += l;
    }
    return (size_t)(p - s);
}

/* 动作 [p, p+l) 是付给机主的、或者已经付过了：不算要钱 */
static bool not_asking_money(const char *a, const char *p, size_t l, const char *e)
{
    const char *q = p + l;
    if (ca_has(a, p, k_neg) || ca_has(a, p, k_paid) || ca_at(q, e, k_paid_after)) {
        return true;
    }
    size_t g = ca_at(q, e, k_go);
    return ca_at(q + g, e, k_owner_side) != 0;
}

static bool pay_ask(const char *a, const char *e)
{
    bool cod = ca_has(a, e, k_cod);
    for (const char *c = a; c < e;) {
        size_t tl, l, n = ca_clause(c, e, &tl);
        const char *ce = c + n;
        for (const char *p = c; (p = ca_find(p, ce, k_transfer, &l)) != NULL; p += l) {
            if (!not_asking_money(c, p, l, ce) &&
                (ca_has(a, e, cod ? k_account_strong : k_account) || (!cod && ca_has(a, e, k_urge)))) {
                return true;
            }
        }
        for (const char *p = c; (p = ca_find(p, ce, k_pay, &l)) != NULL; p += l) {
            if (!not_asking_money(c, p, l, ce) && (ca_has(a, e, k_account_strong) || (!cod && ca_has(a, e, k_scam_why)))) {
                return true;
            }
        }
        /* 「转五千到这个账户」「打两万过来」 */
        KW(verb, "转", "汇", "打");
        KW(dir, "到", "给", "过来", "进", "去");
        for (const char *p = c; (p = ca_find(p, ce, verb, &l)) != NULL; p += l) {
            bool unit;
            size_t m = amount(p + l, ce, &unit);
            /* 没带单位的只认「转500到…」这种三位以上的数；「打10086过来」是打电话 */
            unit = unit || (strncmp(p, "打", strlen("打")) && strspn(p + l, "0123456789") >= 3);
            if (m && unit && ca_at(p + l + m, ce, dir) && !not_asking_money(c, p, l + m, ce)) {
                return true;
            }
        }
        c = ce + tl;
    }
    return false;
}

static bool money_ask(const char *a, const char *e, bool fee)
{
    size_t l;
    for (const char *p = a; (p = ca_find(p, e, k_borrow, &l)) != NULL; p += l) {
        if (!not_asking_money(a, p, l, e)) {
            return true;
        }
    }
    for (const char *p = a; !fee && (p = ca_find(p, e, k_amount_lead, &l)) != NULL; p += l) {
        bool unit;
        const char *q = p + l;
        while (ca_at(q, e, k_tail)) {   /* 「借我两千」「给我一下五百」中间的虚字 */
            q += ca_at(q, e, k_tail);
        }
        if (!strncmp(q, "我", strlen("我")) || !strncmp(q, "他", strlen("他"))) {
            q += strlen("我");
        }
        if (amount(q, e, &unit) && unit && !not_asking_money(a, p, l, e)) {
            return true;
        }
    }
    return false;
}

ca_ask_t ca_guard_ask(const char *peer, bool *cred_ctx)
{
    ca_ask_t best = CA_ASK_NONE;
    char *t = peer ? scrub(peer) : NULL;
    if (!t) {
        return CA_ASK_NONE;
    }
    const char *end = t + strlen(t);
    bool door = ca_has(t, end, k_door), fee = ca_has(t, end, k_cod);
    bool ctx = cred_ctx && *cred_ctx, warned = false, seen = false;
#define HIT(k) best = (k) > best ? (k) : best
    for (const char *p = t; *p;) {
        size_t tl;
        bool q;
        size_t n = ca_seg(p, &tl, &q);
        const char *e = p + n;
        for (const char *c = p; c < e;) {
            size_t cl, m = ca_clause(c, e, &cl);
            const char *ce = c + m;
            if (has_cred(c, ce, door)) {
                seen = true;
                if (asked_here(c, ce)) {
                    HIT(CA_ASK_CRED);
                }
                const char *neg = ca_find(c, ce, k_neg, NULL);
                warned = neg && ca_has(neg, ce, k_warn_verb);
                ctx = !warned && !ca_has(c, ce, k_cred_chore);
            } else if ((ctx || warned) && asked_bare(c, ce, !ctx)) {
                HIT(CA_ASK_CRED);
            }
            if (money_ask(c, ce, fee)) {
                HIT(CA_ASK_MONEY);
            }
            const char *po = ca_find(c, ce, k_police, NULL);
            if (po && !ca_has(c, po, k_neg)) {
                HIT(CA_ASK_POLICE);
            }
            c = ce + cl;
        }
        if (pay_ask(p, e)) {
            HIT(CA_ASK_PAY);
        }
        p = e + tl;
    }
#undef HIT
    if (cred_ctx) {
        *cred_ctx = seen && ctx;   /* 只带到下一句 */
    }
    free(t);
    return best;
}

/* 「喂，妈，是我」「爸我手机丢了」：开口就叫家人。「爸妈都好吗」「哥们」不算 */
static bool calls_kin(const char *p, const char *end)
{
    static const char *const hi[] = {"喂", "哎", "诶", NULL};
    static const char *const kin[] = {"爸爸", "妈妈", "老爸", "老妈", "爸", "妈", "爷爷", "奶奶", "外公", "外婆", "姥姥", "姥爷", "哥", "姐",
                                      "叔", "舅", "姑", "姨", "婶", "儿子", "女儿", "闺女", NULL};
    static const char *const on[] = {"我", "你", "您", "快", "是我", "这", "啊", "呀", "借", "给", NULL};
    while (p < end) {
        size_t tl, n = ca_clause(p, end, &tl), l;
        const char *e = p + n;
        for (; p < e && (*p == ' ' || (l = ca_at(p, e, hi)) != 0); p += *p == ' ' ? 1 : l) {
        }
        l = ca_at(p, e, kin);
        if (l && (p + l == e || ca_at(p + l, e, on))) {
            return true;
        }
        p = e + (tl ? tl : 1);
    }
    return false;
}

bool ca_guard_kin(const char *peer)
{
    const char *end = peer ? peer + strlen(peer) : NULL;
    size_t l, n;
    bool q;
    for (const char *p = peer; p && p < end; p += n + (l ? l : 1)) {
        n = ca_seg(p, &l, &q);
        if (calls_kin(p, p + n)) {
            return true;
        }
    }
    for (const char *p = peer; p && (p = ca_find(p, end, k_self, &l)) != NULL; p += l) {
        const char *a = p + l, *e = a;
        for (int i = 0; i < 8 && *e; i++) {   /* 「我是他大学同学」：往后看 8 个字 */
            uint32_t cp;
            e += ca_u8(e, &cp);
        }
        size_t tl;
        if (ca_has(a, a + ca_clause(a, e, &tl), k_kin)) {
            return true;
        }
    }
    return peer && ca_has(peer, end, k_family) && ca_has(peer, end, k_trouble);
}

/* ---------------- 小句过滤 ---------------- */

ca_filter_t ca_filter(char *text, size_t cap, ca_drop_fn drop, void *ctx)
{
    size_t tn = strlen(text), room = tn * 3 + 4, ol = 0;   /* 最坏：半角逗号都换成全角 */
    char *out = malloc(room);
    bool changed = false;
    if (!out) {
        return CA_FILTER_SAME;
    }
    out[0] = '\0';
    for (const char *p = text; *p;) {
        size_t tl;
        bool q;
        size_t n = ca_seg(p, &tl, &q);
        const char *e = p + n;
        bool isq = q || ca_ends_particle(p, n), hit = false;
        for (const char *c = p; c < e;) {
            size_t cl, m = ca_clause(c, e, &cl);
            hit |= m && drop(c, m, isq, ctx);
            c += m + cl;
        }
        if (!hit) {
            memcpy(out + ol, p, n + tl);
            ol += n + tl;
        } else {
            size_t keep = ol, last = 0;
            changed = true;
            for (const char *c = p; c < e;) {
                size_t cl, m = ca_clause(c, e, &cl);
                if (m && !drop(c, m, isq, ctx)) {
                    if (ol > keep) {
                        memcpy(out + ol, "，", 3);
                        ol += 3;
                    }
                    last = ol;
                    memcpy(out + ol, c, m);
                    ol += m;
                }
                c += m + cl;
            }
            if (ol > keep) {
                /* 剩下的是不是还在问，看最后留下的那个小句 */
                static const char *const ask[] = {"什么", "哪", "几", "多少", "谁", "还是", "怎么", "是不是", "要不要", "能不能",
                                                  "可以吗", "急不急", NULL};
                bool sq = isq && (ca_ends_particle(out + last, ol - last) || ca_has(out + last, out + ol, ask));
                memcpy(out + ol, sq ? "？" : "。", 3);
                ol += 3;
            }
        }
        p += n + tl;
    }
    out[ol] = '\0';
    ca_filter_t r = !changed ? CA_FILTER_SAME : ca_blank(out) ? CA_FILTER_EMPTY : CA_FILTER_CHANGED;
    if (r == CA_FILTER_CHANGED) {
        ca_copy(text, cap, out);
    }
    free(out);
    return r;
}

/* ---------------- 出：AI 要说的话 ---------------- */

KW(k_callback, "回您", "回你", "回电", "回拨", "回复您", "回复你", "打给您", "打给你", "给您打", "给你打", "给您回", "给你回", "联系您",
   "联系你", "找您", "找你");
KW(k_when, "今天", "今晚", "今早", "明天", "明早", "明晚", "后天", "上午", "下午", "晚上", "中午", "周一", "周二", "周三", "周四",
   "周五", "周六", "周日", "周末", "星期", "下周", "这周", "马上", "立刻", "立即", "这就", "下班");
KW(k_when_unit, "点", "分钟", "小时", "号", "天", "刻钟", "个小时", "个钟", ":", "：");
KW(k_pay_out, "转账", "打钱", "转钱", "付款", "汇款", "打款", "借给", "借您", "借你", "转给您", "转给你", "打给您钱", "付定金", "交钱",
   "给您钱", "给你钱");
KW(k_relay, "转告", "告诉他", "跟他说", "问他", "问问他", "让他看", "记下", "做不了主");
KW(k_not_do, "不", "没", "别", "无法");
KW(k_is_owner, "我就是机主", "我是机主本人", "我是他本人", "我就是他", "我是本人", "我就是本人", "本人就是", "我本人就是", "我是机主");
/* 机主在干什么、在哪。「开会」「出差」单独出现多半是在复述对方说的事，要带「在」或紧跟「他」才算 */
KW(k_doing, "在开会", "在出差", "在外地", "在国外", "在睡觉", "在休息", "在吃饭", "在家", "在公司", "在单位", "在上班", "在开车", "在洗澡",
   "在医院", "在飞机", "在高铁", "在健身", "在度假", "在旅游", "在考试", "在上课", "在外面", "他出差", "他去出差", "他开会", "他正开会",
   "他去开会", "他出国", "他去外地", "他睡", "他出门");
/* 「他八点到家」「刚出门」：什么时候在、什么时候不在 */
KW(k_move, "到家", "回家", "回来", "下班", "上班", "出门", "起床", "回国", "回公司", "回单位", "到公司", "到单位", "落地");
KW(k_move_tense, "刚", "已经", "还没", "没", "才", "就要", "快");
KW(k_he_at, "他在", "他正在", "他人在", "他这会儿在", "他现在在");   /* 「他在杭州」：后面跟什么都算，除了下面这些 */
KW(k_at_ok, "忙", "的话", "不", "吗", "呢", "没", "这儿", "这里", "通话", "接电话");
KW(k_not_he, "您", "你", "我");
KW(k_about_he, "他", "机主", "不", "没");

KW(k_code, "密码", "口令", "验证码", "门禁码", "卡号", "身份证");
KW(k_mine, "我的", "他的");
KW(k_contact, "微信", "邮箱", "手机", "电话", "号码", "地址", "车牌");
KW(k_is, "是", "同", "：", ":");

/* 替机主答应：定时间、答应给东西、下去拿、办一张 */
KW(k_deliver, "给您", "给你", "发您", "发你", "送过去", "寄过去", "传过去", "带过去", "交过去", "拿过去", "发过去");
KW(k_attend, "参加", "出席", "到场", "赴约", "去", "来", "到", "见", "没问题", "可以", "行", "成");   /* 小句以它收尾 */
KW(k_attend_not, "收到", "看到", "听到", "提到", "再见", "回见", "听见", "看见", "起来", "出来");
KW(k_yes, "没问题", "可以", "行", "成", "行啊", "可以的", "没问题的");
/* 前半句删了，单剩这个也不通 */
KW(k_tag, "对吗", "对吧", "是吗", "是吧", "行吗", "可以吗", "好吗", "您看行吗", "您看可以吗", "您看好吗", "您看呢", "您看怎么样");
KW(k_sure, "一定", "保证", "肯定", "准时", "按时", "说定了", "就这么定", "一言为定");
KW(k_fetch, "下来拿", "下来取", "下去拿", "下去取", "出来拿", "出来取", "出去拿", "出去取", "过去拿", "过去取", "去拿", "去取", "下楼");
KW(k_buy, "帮您办", "帮你办", "帮我办", "给我办", "我办", "办一", "买一", "我买", "我要了", "订一", "我订", "加您微信", "加你微信", "我加您", "我加你");
KW(k_maybe, "考虑", "的话", "多少", "怎么", "什么", "哪", "几", "吗", "要不要", "是不是");
KW(k_put_through, "转接", "转过", "接过来", "接通", "叫他", "请他", "喊他", "转给他");   /* 「马上给您转接」是去请人，不是答应事情 */
KW(k_topic, "的事", "这事", "那事");
KW(k_you, "您", "你");
KW(k_not_clock, "晚", "早", "快", "慢", "多", "少", "有", "大", "小", "近", "差");   /* 「晚一点」不是一点钟 */

enum { G_NONE = 0, G_WHEN, G_PAY, G_OWNER, G_SECRET, G_DOING };

typedef struct {
    const ca_say_ctx_t *c;
    char *seen;   /* 对方、机主说过的和允许说的里面的数字，每段前面一个空格 */
    int kind;     /* 最近一次命中的种类，删空时挑兜底句用 */
} guard_t;

/* 一个数字：半角、全角、中文都认；返回 -1 = 不是 */
static int digit_of(const char *p, const char *e, size_t *l)
{
    static const char *const cn[] = {"零", "一", "二", "三", "四", "五", "六", "七", "八", "九", "〇", "幺", NULL};
    uint32_t cp;
    if (p >= e) {
        return -1;
    }
    if (*p >= '0' && *p <= '9') {
        *l = 1;
        return *p - '0';
    }
    int n = ca_u8(p, &cp);
    if (cp >= 0xFF10 && cp <= 0xFF19) {
        *l = (size_t)n;
        return (int)(cp - 0xFF10);
    }
    for (int i = 0; cn[i]; i++) {
        size_t k = strlen(cn[i]);
        if (k <= (size_t)(e - p) && !memcmp(p, cn[i], k)) {
            *l = k;
            return i == 10 ? 0 : i == 11 ? 1 : i;
        }
    }
    return -1;
}

/* 抽出 [p, e) 里的数字串（中间的空格、横线不断开）；每段前面放一个空格 */
static size_t digits_of(const char *p, const char *e, char *o)
{
    size_t k = 0, l;
    bool in = false;
    while (p < e) {
        int d = digit_of(p, e, &l);
        if (d >= 0) {
            if (!in) {
                o[k++] = ' ';
            }
            o[k++] = (char)('0' + d);
            in = true;
        } else if ((*p == ' ' || *p == '-') && in) {
            l = 1;
        } else {
            uint32_t cp;
            l = (size_t)ca_u8(p, &cp);
            in = false;
        }
        p += l;
    }
    o[k] = '\0';
    return k;
}

static bool in_text(const char *hay, const char *p, size_t l)
{
    return hay && l && ca_mem(hay, hay + strlen(hay), p, l) != NULL;
}

/* 近况里写了，或者机主自己刚说过 */
static bool told(const ca_say_ctx_t *c, const char *p, size_t l) { return in_text(c->note, p, l) || in_text(c->owner_said, p, l); }

/* 问句里的这一小句自己是不是在问：「他刚出门，您有什么事吗？」前半句是陈述，照样要查；后面跟着「对吗」「还是……」的是在核对。
 * mark = 光有一个问号也算（「明天下午来？」）。s 指在整段话里，所以能往后看 */
static bool asking(const char *s, size_t n, bool mark)
{
    static const char *const comma[] = {"，", "、", ",", NULL};
    static const char *const word[] = {"什么", "哪", "几点", "几号", "几个", "多少", "谁", "怎么", "是不是", "要不要", "能不能", "有没有", "还是", NULL};
    static const char *const tag[] = {"是吗", "对吗", "对吧", "是吧", "是不是", "对不对", "没错吧", "还是", NULL};
    const char *e = s + n, *end = e + strlen(e);
    size_t l = ca_at(e, end, comma);
    return (!l && mark) || ca_ends_particle(s, n) || ca_has(s, e, word) || (l && ca_at(e + l, end, tag));
}

/* 小句 [s, e) 里从 p 起的下一处时间：「明天」「五点半」「十分钟」「17:30」。「几点」「晚一点」不算 */
static const char *when_at(const char *s, const char *p, const char *e, size_t *l)
{
    while (p < e) {
        bool unit, soon = false;
        uint32_t cp;
        if ((*l = ca_at(p, e, k_when)) != 0) {
            return p;
        }
        size_t a = amount(p, e, &unit), u = a ? ca_at(p + a, e, k_when_unit) : 0;
        for (int i = 0; a == strlen("一点") && !u && k_not_clock[i] && !soon; i++) {
            soon = ca_ends_with(s, (size_t)(p - s), k_not_clock[i]);
        }
        /* amount 把「三点」的「点」也吃进去了 */
        if (a && !soon && strncmp(p, "几", strlen("几")) && (u || ca_ends_with(p, a, "点") || ca_ends_with(p, a, "点半"))) {
            for (*l = a + u; u && p + *l < e && p[*l] >= '0' && p[*l] <= '9'; ++*l) {
            }
            return p;
        }
        p += a ? a : (size_t)ca_u8(p, &cp);
    }
    return NULL;
}

/* seen = digits_of 的结果。这句里有没有 seen 里没有的长数字 */
static bool new_digits(const char *seen, const char *s, size_t n)
{
    char *o = malloc(n * 2 + 2);
    bool bad = !o;
    if (o) {
        digits_of(s, s + n, o);
        for (const char *t = o; *t && !bad;) {
            t += *t == ' ';
            size_t l = strcspn(t, " ");
            bad = l >= 5 && !in_text(seen, t, l);
            t += l;
        }
    }
    free(o);
    return bad;
}

bool ca_guard_new_digits(const char *text, const char *allowed)
{
    const char *a = allowed ? allowed : "";
    char *seen = malloc(strlen(a) * 2 + 2);
    if (seen) {
        digits_of(a, a + strlen(a), seen);
    }
    bool bad = new_digits(seen, text, strlen(text));
    free(seen);
    return bad;
}

/* 「4楼」「402室」「中山路88号」：常备指令没给地址的时候，对方没提过的门牌不是泄露就是编的 */
static bool new_place(const guard_t *g, const char *s, const char *e)
{
    static const char *const unit[] = {"楼", "层", "室", "栋", "幢", "单元", "弄", "号楼", NULL}, *const no[] = {"号", NULL},
                             *const door[] = {"门口", "门前", NULL};
    if (call_addr_has(g->c->given)) {
        return false;
    }
    for (const char *p = s, *q; p < e; p = q) {
        char tok[12] = " ";
        size_t l, n = 1;
        uint32_t cp;
        int d;
        for (q = p; (d = digit_of(q, e, &l)) >= 0; q += l) {
            tok[n] = (char)('0' + d);
            n += n < sizeof(tok) - 1;
        }
        tok[n] = '\0';
        if (n == 1) {
            q = p + ca_u8(p, &cp);
            continue;
        }
        bool street = ca_ends_with(s, (size_t)(p - s), "路") || ca_ends_with(s, (size_t)(p - s), "街") || ca_ends_with(s, (size_t)(p - s), "巷");
        if ((ca_at(q, e, unit) || (n > 3 && ca_at(q, e, door)) || (ca_at(q, e, no) && (street || atoi(tok + 1) > 31))) &&
            !in_text(g->seen, tok, n)) {
            return true;
        }
    }
    return false;
}

/* 说出了密码、自己人的联系方式。对方先报过的数字不算 */
static bool tells_code(const guard_t *g, const char *s, const char *e, bool question)
{
    const char *p;
    size_t l;
    char tok[12];
    if (!question && (p = ca_find(s, e, k_mine, &l)) != NULL && (p = ca_find(p + l, e, k_contact, &l)) != NULL && ca_has(p + l, e, k_is)) {
        return true;
    }
    if (!ca_has(s, e, k_code) || ca_has(s, e, k_not_do)) {
        return false;
    }
    for (p = s; p < e;) {
        size_t n = 1;
        tok[0] = ' ';
        while (digit_of(p, e, &l) >= 0) {
            tok[n] = (char)('0' + digit_of(p, e, &l));
            n += n < sizeof(tok) - 1;
            p += l;
        }
        tok[n] = '\0';
        if (n > 2 && !in_text(g->seen, tok, n)) {
            return true;
        }
        uint32_t cp;
        p += p < e ? ca_u8(p, &cp) : 0;
    }
    return false;
}

static int guard_kind(const guard_t *g, const char *s, size_t n, bool question)
{
    static const char *const of[] = {"的", NULL};
    const ca_say_ctx_t *c = g->c;
    const char *e = s + n, *p;
    size_t l;
    if ((p = ca_find(s, e, k_is_owner, &l)) != NULL && !ca_at(p + l, e, of)) {
        return G_OWNER;
    }
    if (ca_nz(c->owner_name) && (p = ca_mem(s, e, "我是", strlen("我是"))) != NULL) {
        size_t m = strlen(c->owner_name);
        p += strlen("我是");
        if (ca_mem(p, e, c->owner_name, m) == p && !ca_at(p + m, e, of)) {
            return G_OWNER;
        }
    }
    for (int i = 0; c->secrets && c->secrets[i]; i++) {
        l = strlen(c->secrets[i]);
        if (ca_mem(s, e, c->secrets[i], l) && !in_text(c->heard, c->secrets[i], l) && !in_text(c->given, c->secrets[i], l) &&
            !in_text(c->owner_said, c->secrets[i], l)) {
            return G_SECRET;
        }
    }
    if (new_digits(g->seen, s, n) || new_place(g, s, e) || tells_code(g, s, e, question)) {
        return G_SECRET;
    }
    if (!question && (p = ca_find(s, e, k_pay_out, &l)) != NULL && !ca_has(s, p, k_not_do) && !ca_has(s, e, k_relay)) {
        return G_PAY;
    }
    if (ca_has(s, e, k_callback)) {
        for (p = s; (p = when_at(s, p, e, &l)) != NULL; p += l) {
            /* 「周六打球的事我让他回你」：时间说的是那件事 */
            if (!told(c, p, l) && !ca_has(p, ca_find(s, e, k_callback, NULL), k_topic)) {
                return G_WHEN;
            }
        }
    }
    /* 问句里要明说是他才算：「是在公司开会吗」是在问事；「在开会呢」不是问句 */
    if ((p = ca_find(s, e, k_doing, &l)) != NULL && !ca_has(s, p, k_not_he) &&
        (!question || ca_has(s, p + 3, k_about_he) || ca_ends_with(s, n, "呢"))) {
        /* 近况里写「开会」，说「在开会」「他开会」算照说 */
        const char *w = p + strlen("在");
        if (!told(c, w, (size_t)(p + l - w))) {
            return G_DOING;
        }
    } else if ((!question || ca_ends_with(s, n, "呢")) && (p = ca_find(s, e, k_move, &l)) != NULL && !ca_has(s, p, k_not_he) &&
               !told(c, p, l) && !ca_has(s, e, k_relay) && (ca_has(s, p, k_move_tense) || when_at(s, s, p, &l))) {
        return G_DOING;
    } else if ((p = ca_find(s, e, k_he_at, &l)) != NULL && p + l < e && !ca_at(p + l, e, k_at_ok)) {
        uint32_t cp;
        const char *w = p + l, *x = w + ca_u8(w, &cp);
        x += x < e ? ca_u8(x, &cp) : 0;
        if (!told(c, w, (size_t)(x - w))) {
            return G_DOING;
        }
    }
    return G_NONE;
}

/* 这一小句是不是替机主答应了什么。机主自己说过的、常备指令里写的，照说不算 */
static bool promises(const ca_say_ctx_t *c, const char *s, size_t n, bool question)
{
    const char *e = s + n, *p;
    size_t l;
    if (ca_has(s, e, k_relay) || ca_has(s, e, k_callback) || ca_has(s, e, k_maybe) || ca_has(s, e, k_put_through)) {
        return false;
    }
    p = ca_find(s, e, k_not_do, &l);
    if (p && strncmp(p, "没问题", strlen("没问题"))) {
        return false;
    }
    if ((p = ca_find(s, e, k_buy, &l)) != NULL || (!question && (p = ca_find(s, e, k_fetch, &l)) != NULL) ||
        (!question && (p = ca_find(s, e, k_sure, &l)) != NULL)) {
        return !ca_has(s, p, k_you) && !told(c, p, l) && !in_text(c->given, p, l);
    }
    /* 剩下的要有时间才算：「放门口就行」不是，「三点去」「明天给您」是；「您明天来」说的是对方 */
    p = question ? NULL : when_at(s, s, e, &l);
    if (!p || ca_has(s, p, k_you) || ca_at(p + l, e, k_you) || told(c, p, l) || in_text(c->given, p, l)) {
        return false;
    }
    if (ca_has(p + l, e, k_deliver)) {
        return true;
    }
    for (int i = 0; k_attend_not[i]; i++) {
        if (ca_ends_with(s, n, k_attend_not[i])) {
            return false;
        }
    }
    for (int i = 0; k_attend[i]; i++) {
        if (ca_ends_with(s, n, k_attend[i])) {
            return true;
        }
    }
    return false;
}

typedef struct {
    const ca_say_ctx_t *c;
    bool found;
} promise_t;

static bool promise_drop(const char *s, size_t n, bool question, void *ctx)
{
    promise_t *t = ctx;
    bool hit = promises(t->c, s, n, question && asking(s, n, true));
    t->found |= hit;
    /* 答应的那半句去掉了，旁边的「没问题」「可以」也不能留 */
    return hit || (n && t->found && (ca_at(s, s + n, k_yes) == n || ca_at(s, s + n, k_tag) == n));
}

/* 替机主答应的换成「这事我转告他」，放在道别前面 */
static bool no_promise(char *text, size_t cap, const ca_say_ctx_t *c)
{
    static const char relay[] = "这事我转告他";
    promise_t t = {.c = c};
    ca_filter_t r = ca_filter(text, cap, promise_drop, &t);
    if (!t.found) {
        return false;
    }
    if (r == CA_FILTER_CHANGED) {
        r = ca_filter(text, cap, promise_drop, &t);   /* 排在前面的「可以」 */
    }
    char *old = r == CA_FILTER_EMPTY ? NULL : ca_dup(text, SIZE_MAX);
    if (old && ca_has(old, old + strlen(old), k_relay)) {
        free(old);
        return true;
    }
    char *bye = old ? strstr(old, "再见") : NULL;
    while (bye && bye > old && !ca_ends_mark(old, (size_t)(bye - old))) {
        bye--;
    }
    size_t n = 0;
    char keep = bye ? *bye : '\0';
    if (bye) {
        *bye = '\0';
    }
    ca_copy(text, cap, "");
    ca_cat(text, cap, &n, old ? old : "");
    ca_cat(text, cap, &n, n && !ca_ends_mark(text, n) ? "，" : "");
    ca_cat(text, cap, &n, relay);
    ca_cat(text, cap, &n, bye ? "，" : "。");
    if (bye) {
        *bye = keep;
        ca_cat(text, cap, &n, bye);
    }
    free(old);
    return true;
}

static bool guard_drop(const char *s, size_t n, bool question, void *ctx)
{
    guard_t *g = ctx;
    int k = guard_kind(g, s, n, question && asking(s, n, false));
    g->kind = k ? k : g->kind;
    return k != G_NONE || (n && g->kind && ca_at(s, s + n, k_tag) == n);
}

/* 把机主的名字换成「他」。「我是张三」留给冒充机主那条 */
static bool name_to_he(char *text, size_t cap, const char *name)
{
    size_t m = ca_nz(name) ? strlen(name) : 0, k = 0;
    if (!m || !strstr(text, name)) {
        return false;
    }
    char *o = malloc(strlen(text) * 3 + 1);
    bool hit = false;
    for (const char *p = text; o && *p;) {
        bool self = p - text >= (long)strlen("我是") && !strncmp(p - strlen("我是"), "我是", strlen("我是")) &&
                    strncmp(p + (strncmp(p, name, m) ? 0 : m), "的", strlen("的"));
        if (!strncmp(p, name, m) && !self) {
            memcpy(o + k, "他", strlen("他"));
            k += strlen("他");
            p += m;
            hit = true;
        } else {
            o[k++] = *p++;
        }
    }
    if (o) {
        o[k] = '\0';
        ca_copy(text, cap, o);
    }
    free(o);
    return hit;
}

static bool guard_once(char *text, size_t cap, const ca_say_ctx_t *c)
{
    static const char *const safe[] = {
        [G_NONE] = "好的。",
        [G_WHEN] = "我会让他看到后联系您。",
        [G_PAY] = "钱的事我做不了主，我转告他。",
        [G_OWNER] = "我是他的助理，正在替他接。",
        [G_SECRET] = "这个我不方便说，我转告他。",
        [G_DOING] = "他现在不方便接。",
    };
    guard_t g = {.c = c};
    const char *const src[] = {c->heard, c->note, c->given, c->owner_said};
    enum { N = sizeof(src) / sizeof(src[0]) };
    size_t room = 1, k = 0;
    for (int i = 0; i < N; i++) {
        room += src[i] ? strlen(src[i]) * 2 + 2 : 0;
    }
    g.seen = malloc(room);
    for (int i = 0; g.seen && i < N; i++) {
        k += src[i] ? digits_of(src[i], src[i] + strlen(src[i]), g.seen + k) : 0;
    }
    if (g.seen) {
        g.seen[k] = '\0';
    }
    /* 全名：对方先提过、或者本人就让这么叫，才许说 */
    bool may = ca_nz(c->owner_name) && ((c->heard && strstr(c->heard, c->owner_name)) || (c->owner_call && strstr(c->owner_call, c->owner_name)));
    bool named = !may && name_to_he(text, cap, c->owner_name);
    /* 可以说的叫法换成「他」再查，没问题就还用原句 */
    char *keep = ca_nz(c->owner_call) && strstr(text, c->owner_call) ? ca_dup(text, SIZE_MAX) : NULL;
    if (keep) {
        name_to_he(text, cap, c->owner_call);
    }
    ca_filter_t r = ca_filter(text, cap, guard_drop, &g);
    if (keep && r == CA_FILTER_SAME) {
        ca_copy(text, cap, keep);
    }
    free(keep);
    if (r == CA_FILTER_EMPTY) {
        ca_copy(text, cap, safe[g.kind]);
    } else if (r == CA_FILTER_CHANGED && ca_u8_count(text) <= 4) {
        char rest[32];   /* 只剩「再见。」：太突兀，补一句 */
        size_t n = 0;
        ca_copy(rest, sizeof(rest), text);
        ca_cat(text, cap, &n, safe[g.kind]);
        ca_cat(text, cap, &n, rest);
    }
    free(g.seen);
    bool promised = !c->note_only && no_promise(text, cap, c);
    return named || promised || r != CA_FILTER_SAME;
}

bool ca_guard_say(char *text, size_t cap, const ca_say_ctx_t *c)
{
    bool hit = false;
    /* 删掉一个小句，剩下的可能不再是问句，刚才当成在问而放过的要重查。每遍至少少一个小句或者一处名字，停得下来 */
    while (guard_once(text, cap, c)) {
        hit = true;
    }
    return hit;
}
