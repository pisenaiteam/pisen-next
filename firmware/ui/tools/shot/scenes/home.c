/* 主页：三档、有卡、没卡、有单、没连手机、录音中、低电、展开的对话。文字照原型（调研 01 §1.4.4，r01/geo/home_*.txt） */
#include "scene.h"

static pn_talk_vm_t *say(pn_model_t *m, uint8_t who, const char *at, const char *text)
{
    pn_talk_vm_t *t = &m->home.talk[m->home.n_talk];
    snprintf(t->id, sizeof t->id, "t%d", m->home.n_talk++);
    t->who = who;
    SET(t->at, at);
    SET(t->text, text);
    return t;
}

static void chat(pn_model_t *m)
{
    say(m, 0, "08:50", "早上好。今天 3 件事：14:30 产品评审，19:00 和 Alex 吃饭，周五去上海");
    say(m, 0, "08:58", "会前 5 分钟叫你入会，晚饭前提醒你叫车，机票我先比着");
    say(m, 1, "", "好");
    say(m, 0, "11:05", "样机照片发给李娜了，那条待办我勾掉了");
    SET(m->home.chat_head, "助理 · 连着你的手机");
    m->home.chat_tone = PN_TONE_T2;
}

static void mid(pn_model_t *m)
{
    chat(m);
    pn_home_vm_t *h = &m->home;
    SET(h->info, "周五 10:00 去上海见王敏，还没订票，我比了 3 个航班");
    h->has_card = true;
    SET(h->card_id, "price");
    SET(h->say, "东航 07:50 ¥620 最合适，09:55 到虹桥");
    btn(&h->yes, "看 3 个方案");
    btn(&h->no, "我自己订");
    chip(&h->chips[h->n_chips++], "只看直飞", false);
    SET(h->pill, "周五去上海还没订票");
}

static void idle(pn_model_t *m)
{
    chat(m);
    m->sys.inbox_n = 0;
    SET(m->home.info, "办好了。到点我来：14:25 叫你入会，18:10 提醒叫车");
    SET(m->home.meta, "今天替你办了 1 件 · 往上拉看今天的对话");
    SET(m->home.pill, "没有要你办的");
}

static void ding(pn_model_t *m)
{
    chat(m);
    pn_home_vm_t *h = &m->home;
    SET(m->sys.clock, "14:25");
    m->sys.inbox_n = 2;
    SET(h->info, "14:30 产品评审，钉钉会议，李娜发起，6 个人");
    h->has_card = true;
    SET(h->card_id, "ding");
    SET(h->say, "现在加入：先回复「参加」，再打开钉钉");
    btn(&h->yes, "加入会议");
    btn(&h->no, "不加入");
}

static void ride(pn_model_t *m)
{
    mid(m);
    m->home.has_status = true;
    m->home.status_tone = PN_TONE_OK;
    SET(m->home.status_head, "车还有 3 分钟到");
    SET(m->home.status_text, "粤B·D2741");
    SET(m->home.pill, "车还有 3 分钟到");
}

static void pay(pn_model_t *m)
{
    ride(m);
    m->home.status_tone = PN_TONE_WARN;
    SET(m->home.status_head, "到了 · ¥38 待付款");
    SET(m->home.status_text, "在滴滴 App 付款");
}

static void unknown(pn_model_t *m)
{
    pay(m);
    SET(m->home.status_head, "叫车结果没确认");
    SET(m->home.status_text, "去滴滴 App 看看有没有这一单");
}

static void low(pn_model_t *m) { mid(m); m->sys.batt = 12; m->sys.low_batt = true; SET(m->sys.chip, "电量 12%"); }

static void nolink(pn_model_t *m)
{
    chat(m);
    m->sys.linked = false;
    SET(m->sys.chip, "未连手机");
    SET(m->home.info, "手机没连上，连上以后我再找你");
    SET(m->home.chat_head, "助理 · 手机没连上");
    m->home.chat_tone = PN_TONE_WARN;
}

static void rec(pn_model_t *m)
{
    idle(m);
    m->sys.recording = true;
    SET(m->sys.rec_clock, "00:12");
    SET(m->home.info, "现在没事。到点我来：14:25 叫你入会，18:10 提醒叫车");
    SET(m->home.meta, "往上拉看今天的对话");
}

static void quiet(pn_model_t *m)
{
    rec(m);
    SET(m->sys.clock, "14:26");
    SET(m->home.info, "开会中，先不打扰你");
    m->home.meta[0] = 0;
    SET(m->home.pill, "先不打扰");
}

static void min_(pn_model_t *m) { mid(m); m->home.sheet = PN_SHEET_MIN; m->sys.batt = 76; }
static void min_ride(pn_model_t *m) { ride(m); m->home.sheet = PN_SHEET_MIN; m->sys.batt = 76; }
static void min_rec(pn_model_t *m) { quiet(m); m->home.sheet = PN_SHEET_MIN; m->sys.batt = 76; SET(m->sys.clock, "14:05"); }
static void min_low(pn_model_t *m) { low(m); m->home.sheet = PN_SHEET_MIN; }
static void max_(pn_model_t *m) { mid(m); m->home.sheet = PN_SHEET_MAX; }

static void talk(pn_model_t *m)
{
    idle(m);
    m->home.n_talk = 0;
    say(m, 0, "08:50", "早上好。今天 3 件事：14:30 产品评审，19:00 和 Alex 吃饭，周五去上海");
    say(m, 1, "", "19:30 提醒我给妈妈打电话");
    pn_talk_vm_t *t = say(m, 0, "", "今天 19:30，到点振动一下");
    SET(t->head, "给妈妈打电话");
    SET(t->link, "去「我的」看看");
    say(m, 1, "14:05", "把周五的会改到三点");
    t = say(m, 0, "", "原来是 10:00，王敏那边还没通知");
    SET(t->head, "拜访星河智能改到 15:00");
    t->undone = true;
    say(m, 2, "", "已加入「产品评审」");
    m->home.sheet = PN_SHEET_MAX;
}

static void listen(pn_model_t *m) { talk(m); m->home.voice = 1; }
static void think(pn_model_t *m) { talk(m); m->home.voice = 2; SET(m->home.heard, "明天上午去机场的车帮我订一下"); }

static void many(pn_model_t *m)
{
    mid(m);
    m->home.n_talk = 0;
    char s[64], at[8];
    for (int i = 0; i < PN_MAX_TALK; i++) {
        snprintf(at, sizeof at, "%02d:%02d", 8 + i / 6, i % 6 * 10);
        snprintf(s, sizeof s, i % 3 == 1 ? "第 %d 句，好的" : "第 %d 句：这是一段比较长的话，用来看往上翻的时候接得顺不顺", i + 1);
        say(m, i % 3 == 1, i % 3 ? "" : at, s);
    }
    m->home.sheet = PN_SHEET_MAX;
}

/* 从底下一路往上翻：翻到顶时再建更早的，眼前的内容不许跳 */
static void scroll_up(void) { for (int i = 0; i < 6; i++) { stage_press(240, 200); stage_move(240, 560); stage_release(); stage_run(700); } }
static void drag_half(void) { stage_press(240, 300); stage_move(240, 150); }
static void drag_down(void) { stage_press(240, 300); stage_move(240, 420); }

static void longtext(pn_model_t *m)
{
    mid(m);
    pn_home_vm_t *h = &m->home;
    SET(h->info, "周五上午 10:00 去上海浦东新区张江高科技园区拜访星河智能的王敏和她的三位同事，还没订票，也没订酒店");
    SET(h->say, "东方航空 MU5302 07:50 起飞 ¥1,620 最合适，09:55 落地虹桥 T2，打车过去约 50 分钟，来得及");
    btn(&h->yes, "看另外 12 个方案");
    btn(&h->no, "我自己去飞猪订");
    h->has_status = true;
    h->status_tone = PN_TONE_OK;
    SET(h->status_head, "司机已经到上车点了，等你 5 分钟");
    SET(h->status_text, "白色 比亚迪秦 PLUS · 粤B·D2741Z");
}

/* 生僻字、表情、半个汉字：不许出方框，也不许乱码 */
static void rare(pn_model_t *m)
{
    chat(m);
    SET(m->home.info, "喆堃𠮷龘🎉👍🏻 café·naïve №5 约 3㎡");
    snprintf(m->home.meta, sizeof m->home.meta, "%.32s", "今天替你办了一二三四五六七八九十");     /* 正好切在一个字中间 */
}

static void hold(pn_model_t *m, uint8_t kind, int pm, const char *t, const char *s)
{
    quiet(m);
    m->sys.recording = false;
    SET(m->home.info, "勿扰中，攒着 1 件，结束再说");
    m->sys.inbox_n = 1;
    m->hold.kind = kind;
    m->hold.permille = (uint16_t)pm;
    SET(m->hold.text, t);
    SET(m->hold.sub, s);
}
static void hold_fill(pn_model_t *m) { hold(m, PN_HOLD_REC, 420, "继续按住 · 开始录音", ""); }
static void hold_rec(pn_model_t *m) { hold(m, PN_HOLD_REC, 1000, "松开 · 开始录音", "继续按住 → 取消区"); }
static void hold_cancel(pn_model_t *m) { hold(m, PN_HOLD_CANCEL, 780, "松开 = 取消", "关机：两个键一起按 2 秒"); }
static void hold_pw(pn_model_t *m) { hold(m, PN_HOLD_RESET, 600, "继续按住 · 关机确认", ""); }

PN_SCENES(
    { "home_mid", mid, NULL }, { "home_idle", idle, NULL }, { "home_ding", ding, NULL }, { "home_ride", ride, NULL },
    { "home_pay", pay, NULL }, { "home_unknown", unknown, NULL }, { "home_low", low, NULL }, { "home_nolink", nolink, NULL },
    { "home_rec", rec, NULL }, { "home_quiet", quiet, NULL }, { "home_min", min_, NULL }, { "home_min_ride", min_ride, NULL },
    { "home_min_rec", min_rec, NULL }, { "home_min_low", min_low, NULL }, { "home_max", max_, NULL }, { "home_max_talk", talk, NULL },
    { "home_max_listen", listen, NULL }, { "home_max_think", think, NULL }, { "home_max_many", many, scroll_up },
    { "home_drag_up", mid, drag_half }, { "home_drag_down", mid, drag_down }, { "home_long", longtext, NULL }, { "home_rare", rare, NULL },
    { "hold_fill", hold_fill, NULL }, { "hold_rec", hold_rec, NULL }, { "hold_cancel", hold_cancel, NULL }, { "hold_power", hold_pw, NULL })
