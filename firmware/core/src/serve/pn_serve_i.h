/*
 * pn_serve_i.h —— 叫车、比价、名片、说话四个模块之间的内部接口。只有 serve/ 里的文件包含它。
 */
#pragma once
#include "../pn_internal.h"
#include <string.h>

/* 画面刚换（价格变了、卡刚弹出来），这么久以内按左键只振一下：手指多半是冲着原来那张去的。
 * 和推送卡同一条规矩（docs/07 第 4 节第 3 条）。花钱的事尤其不能让一次手抖办成。 */
#define PN_GUARD_MS 1000

#define PN_LATEST_S 4102444800LL       /* 2100 年，Unix 秒。比这还晚的时间是坏数据 */

/* 眼前是哪一单车、哪一次比价。按住说话时一起发给手机，它才知道「这个」指什么。没有的是空串，不会是 NULL */
typedef struct { const char *act_id, *card_id, *event_id; } pn_serve_ctx_t;
pn_serve_ctx_t pn_ride_ctx(pn_core_t *c);
pn_serve_ctx_t pn_price_ctx(pn_core_t *c);

/* 说话前开着叫车、比价，看完结果把它还回来。重新给一秒保护：在结果卡上连按两下「好」，第二下不许变成确认叫车 */
void pn_ride_back(pn_core_t *c);
void pn_price_back(pn_core_t *c);

/* 说话的结果卡上按了「确认叫车」（order）或「去手机滴滴确认」。seen_at = 那张卡什么时候出来的（pn_now）：
 * 估价是在那之后才变的，说明用户看到的不是现在这个价，只打开叫车弹层让他对着新价格再按一次。
 * card_id：这句话是从「现在办吗」那张卡补发的，叫没叫到写回那张卡；不是的传空串 */
void pn_ride_go(pn_core_t *c, const char *card_id, int64_t seen_at, bool order);
/* 结果卡上按了「确认取消」。卡出来以后这一单又有变化（比如司机刚接单，要付取消费了），或者那张卡没问过（seen_at = 0），
 * 就在叫车弹层里再问一次 */
void pn_ride_cancel(pn_core_t *c, int64_t seen_at);

/* 交给别的模块的编号，空的一律传 NULL */
static inline const char *pn_nz(const char *s) { return s && *s ? s : NULL; }

/* 从存盘文件里取一个编号，写法不对的当没有 */
static inline const char *pn_js_id(const cJSON *o, const char *k) { const char *s = pn_js(o, k, ""); return pn_id_ok(s) ? s : ""; }

/* 手机没办成是因为账号没填、登录过期、没权限、额度用完（docs/05 的 svc 表里算「没配置」的四个）：再试多少次都一样，
 * 左键改成带他去手机上弄。结果里没写是哪一项服务，所以打开的是「连接与授权」总表（docs/02 第 13 节的 setup:，不带名字就是总表） */
#define PN_SETUP_ARG "setup:"
static inline bool pn_need_setup(const pn_act_t *a)
{
    static const char *const ERR[] = { "notConfigured", "auth", "denied", "quota" };
    for (size_t i = 0; i < PN_ARRAY_LEN(ERR); i++) if (!strcmp(a->err, ERR[i])) return true;
    return false;
}

/* 擦掉一份画面数据。rev 归框架，界面靠它看出变没变，要留着 */
#define PN_BLANK(vm) do { uint32_t rev_ = (vm)->rev; memset((vm), 0, sizeof *(vm)); (vm)->rev = rev_; } while (0)

/* 叫车、比价是从推送卡点进来的，什么都没定就退出去 = 先放着（docs/07 第 4 节第 5 条）：卡还留在「消息」里，
 * 手机也要收到一声 card_ack(later)。卡已经拍过板、或者不是从卡上来的：返回 false，照平常关弹层 */
static inline bool pn_put_off(pn_core_t *c, const char *card_id, uint8_t via)
{
    if (!card_id[0] || !pn_card_find(c, card_id)) return false;
    pn_ov_close(c);
    pn_card_answer(c, card_id, PNE_CARD_KEY_LATER, via, NULL);      /* 振动归它 */
    return true;
}
