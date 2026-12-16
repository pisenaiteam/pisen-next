/* 推送卡三张（调研 01 §1.4.19，r01/geo/push_*.txt） */
#include "scene.h"

static void tl(pn_card_vm_t *c, const char *t, const char *l) { SET(c->tl[c->n_tl].t, t); SET(c->tl[c->n_tl++].label, l); }

static void under(pn_model_t *m)
{
    SET(m->sys.clock, "14:08");
    SET(m->home.info, "勿扰中，攒着 1 件，结束再说");
    overlay(m, PN_OV_CARD);
}

static void ding(pn_model_t *m)
{
    under(m);
    pn_card_vm_t *c = &m->card;
    SET(c->kicker, "助理 · 钉钉日历");
    SET(c->more, "还有 1 件");
    SET(c->title, "产品评审 5 分钟后开始");
    SET(c->body, "14:30 钉钉会议，李娜发起，6 人。加入：先回复「参加」，再在手机打开钉钉。");
    tl(c, "14:25", "现在"); tl(c, "14:30", "开始"); tl(c, "15:30", "结束");
    chip(&c->chips[c->n_chips++], "只回复「参加」", false);
    btn(&c->yes, "加入会议");
    btn(&c->no, "不加入");
    SET(c->hint, "左键 ✓ 加入会议 · 右键 × 先放着 · 按住 AI 键改一句");
}

static void price(pn_model_t *m)
{
    under(m);
    pn_card_vm_t *c = &m->card;
    SET(c->kicker, "助理 · 日历 + 飞猪 / 途牛 / 同程");
    SET(c->title, "周五去上海：东航 07:50 ¥620 最合适");
    SET(c->body, "周五 10:00 拜访星河智能的王敏，还没订票。飞猪、途牛、同程各一个方案。");
    tl(c, "07:50", "深圳起飞"); tl(c, "09:55", "虹桥落地"); tl(c, "10:00", "拜访");
    chip(&c->chips[c->n_chips++], "只看直飞", false);
    btn(&c->yes, "看 3 个方案");
    btn(&c->no, "我自己订");
    SET(c->hint, "左键 ✓ 看 3 个方案 · 右键 × 先放着 · 按住 AI 键改一句");
}

static void ride(pn_model_t *m)
{
    under(m);
    pn_card_vm_t *c = &m->card;
    SET(c->kicker, "助理 · 日历 + 高德 + 滴滴");
    SET(c->title, "18:20 出发去晚饭，要叫车吗");
    SET(c->body, "19:00 和 Alex 在鹿港小镇吃饭，相距 9.6 公里，路上约 25 分钟。快车 · 约 ¥38。");
    tl(c, "18:20", "出发"); tl(c, "18:45", "到"); tl(c, "19:00", "晚饭");
    chip(&c->chips[c->n_chips++], "晚 10 分钟出发", false);
    chip(&c->chips[c->n_chips++], "换成专车", true);
    btn(&c->yes, "叫车");
    btn(&c->no, "不用");
    SET(c->hint, "左键 ✓ 叫车 · 右键 × 先放着 · 按住 AI 键改一句");
}

static void plain(pn_model_t *m)      /* 最少：没有时刻、没有条件、只有一颗钮 */
{
    under(m);
    pn_card_vm_t *c = &m->card;
    SET(c->kicker, "助理 · 待办");
    SET(c->title, "物料清单今天要确认");
    SET(c->body, "李娜下午 5 点前要用。");
    btn(&c->yes, "知道了");
}

static void dark(pn_model_t *m) { ding(m); m->nav.dark_under = true; }

PN_SCENES({ "card_ding", ding, NULL }, { "card_price", price, NULL }, { "card_ride", ride, NULL }, { "card_plain", plain, NULL }, { "card_dark", dark, NULL })
