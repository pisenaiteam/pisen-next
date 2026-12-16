/* 一通电话的会话：谁打来的、谁去接、命令回什么、到点做什么 */
#include "session_util.h"

static const cJSON *st(void) { return last("state"); }
static unsigned can(void) { return (unsigned)num(st(), "can"); }
static const cJSON *todo(int i) { return cJSON_GetArrayItem(cJSON_GetObjectItem(last("summary"), "todos"), i); }
static int todos(void) { return cJSON_GetArraySize(cJSON_GetObjectItem(last("summary"), "todos")); }
#define CMD(c, more) ev("\"ev\":\"cmd\",\"cmd\":\"" c "\"" more)

static void ringing(void)
{
    start("\"number\":\"13800004321\"");
    CHECK(IS(str(st(), "phase"), "ringing") && IS(str(st(), "tier"), "stranger"), "%s", str(st(), "tier"));
    CHECK(num(st(), "handoff_ms") == 6000, "陌生来电响 6 秒：%g", num(st(), "handoff_ms"));
    CHECK(can() == 15, "响铃时能接、拒、回短信、交给 AI：%u", can());
    after(5900);
    CHECK(count("phone") == 0, "没到点就动手了");
    after(200);
    CHECK(IS(str(last("phone"), "op"), "handoff") && IS(str(st(), "phase"), "handoff") && can() == 0, "到点交给 AI");
    mark();
    ev("\"ev\":\"active\",\"by\":\"ai\"");
    CHECK(IS(str(st(), "phase"), "ai") && IS(str(st(), "by"), "ai") && can() == 0xF0, "接通：%u", can());
    CHECK(IS(str(last("say"), "text"), "喂，你好，哪位？") && IS(str(last("say"), "kind"), "greeting"), "开场白 %s", str(last("say"), "text"));

    /* 重要的人：25 秒之前 AI 一次都不抢 */
    book("person_put", "\"person\":{\"number\":\"13900000001\",\"name\":\"妈妈\",\"tier\":\"vip\"}");
    start("\"number\":\"13900000001\"");
    CHECK(num(st(), "handoff_ms") == 25000 && IS(str(st(), "name"), "妈妈"), "重要的人 %g", num(st(), "handoff_ms"));
    after(24900);
    CHECK(count("phone") == 0, "抢了重要的人的电话");

    /* 不该倒数的：设置是从不、没有语音服务、微信来电、又来一通、没有转移能力 */
    const char *const no[] = {
        "\"number\":\"13800004321\",\"cfg\":{}",
        "\"number\":\"13800004321\",\"cfg\":{\"answer_when\":\"busy\"}",
        "\"number\":\"13800004321\",\"brain\":false",
        "\"number\":\"13800004321\",\"app\":\"other\"",
        "\"number\":\"13800004321\",\"busy_call\":true",
        "\"number\":\"13800004321\",\"can\":3",
        "\"number\":\"02112345678\",\"cfg\":{\"answer_when\":\"always\",\"relay_no\":\"021-12345678\"}",
    };
    for (int i = 0; i < 7; i++) {
        start(no[i]);
        CHECK(num(st(), "handoff_ms") < 0, "第 %d 种不该倒数", i);
        CHECK((i < 2) == ((can() & 8) != 0), "第 %d 种能不能手动转：%u", i, can());
        after(59000);
        CHECK(count("phone") == 0, "第 %d 种自己动手了", i);
    }
    CHECK(IS(str(st(), "label"), "转给你"), "从自己的云端号码打来：%s", str(st(), "label"));
    start("\"number\":\"13800004321\",\"cfg\":{\"answer_when\":\"busy\"},\"owner\":\"busy\"");
    CHECK(num(st(), "handoff_ms") > 0, "在忙就倒数");
    start("\"number\":\"13800004321\",\"busy_call\":true");
    CHECK(IS(str(st(), "label"), "又来一通"), "%s", str(st(), "label"));

    /* 一直没结果：60 秒收场 */
    start("\"number\":\"13800004321\",\"can\":3");
    mark();
    after(60000);
    CHECK(IS(str(st(), "phase"), "ended") && IS(str(st(), "reason"), "missed"), "60 秒兜底 %s", str(st(), "reason"));
    CHECK(yes(last("summary"), "final") && todos() == 1 && IS(str(todo(0), "title"), "回电 13800004321") && yes(todo(0), "auto"), "没接到记一条回电");
    CHECK(count("ask") == 0, "没说过话不用问模型");
    CHECK(count("done") == 1 && call_session_deadline(S) == -1, "收完了");

    /* 隐藏号码：没法回，不记 */
    start("\"can\":3");
    ev("\"ev\":\"ended\",\"reason\":\"remote\"");
    CHECK(IS(str(st(), "reason"), "missed") && todos() == 0 && IS(str(last("summary"), "outcome"), "未接通"), "隐藏号码");
    start("\"number\":\"13800004321\",\"cfg\":{\"missed_todo\":false}");
    ev("\"ev\":\"ended\",\"reason\":\"remote\"");
    CHECK(todos() == 0, "关了就不记");
}

/* 名字、号码晚到（iPhone 的来电通知先来一条空的） */
static void late_info(void)
{
    start("\"can\":15");
    CHECK(IS(str(st(), "name"), "") && num(st(), "handoff_ms") == 6000, "一开始什么都不知道");
    after(1800);
    mark();
    ev("\"ev\":\"info\",\"number\":\"139 0000 0001\",\"name\":\"老妈\",\"contact\":true");
    CHECK(count("state") == 1 && IS(str(st(), "name"), "老妈") && IS(str(st(), "tier"), "vip"), "补上名字，只推一次");
    CHECK(num(st(), "handoff_ms") == 25000 - 1800, "从响铃那一刻算 25 秒：%g", num(st(), "handoff_ms"));
    mark();
    ev("\"ev\":\"info\",\"number\":\"13900000001\",\"name\":\"老妈\",\"contact\":true");
    CHECK(count("state") == 0, "没变就不推");

    /* 名字栏里是号码 */
    start("\"name\":\"+86 139-0000-0001\",\"contact\":true");
    CHECK(IS(str(st(), "number"), "13900000001") && IS(str(st(), "name"), "妈妈") && IS(str(st(), "tier"), "vip"), "%s %s", str(st(), "number"),
          str(st(), "name"));

    /* 常送东西的号码从号码到的那一刻算；时间再紧也至少留 1 秒 */
    book("person_put", "\"person\":{\"number\":\"13700000002\",\"tier\":\"service\"}");
    start("\"can\":15");
    after(3000);
    ev("\"ev\":\"info\",\"number\":\"13700000002\"");
    CHECK(num(st(), "handoff_ms") == 4000 && IS(str(st(), "label"), "常送东西的号码"), "服务 %g", num(st(), "handoff_ms"));
    start("\"can\":15,\"number\":\"13900000001\"");
    after(20000);
    ev("\"ev\":\"info\",\"number\":\"13800004321\"");
    CHECK(num(st(), "handoff_ms") == 1000, "变短了也留 1 秒：%g", num(st(), "handoff_ms"));
}

static void commands(void)
{
    /* 接听 */
    start("\"number\":\"13800004321\"");
    CMD("answer", "");
    CHECK(IS(str(last("phone"), "op"), "answer") && num(st(), "handoff_ms") < 0 && count("cmd_done") == 0, "去接，不再倒数");
    ev("\"ev\":\"op\",\"op\":\"answer\",\"ok\":true");
    CHECK(yes(last("cmd_done"), "ok") && IS(str(last("cmd_done"), "cmd"), "answer"), "接听成了");
    ev("\"ev\":\"active\",\"by\":\"owner\"");
    CHECK(IS(str(st(), "phase"), "owner") && can() == ((1 << 4) | (1 << 8) | (1 << 9)), "本人在讲：%u", can());
    CMD("say", ",\"arg\":\"你好\"");
    CHECK(IS(str(last("cmd_done"), "err"), "not_supported"), "本人自己在讲，没什么可代说的");
    T += 61000;
    ev("\"ev\":\"ended\",\"reason\":\"remote\"");
    CHECK(num(st(), "dur_ms") == 61000 && IS(str(last("summary"), "outcome"), "本人接听") && todos() == 0, "本人接的不列待办");
    CMD("hangup", "");
    CHECK(IS(str(last("cmd_done"), "err"), "no_call"), "已经结束");
    mark();
    hear("喂");
    CHECK(count("line") == 0 && count("state") == 0, "收完了，别的都不再理");

    /* 背夹和手机上各按了一次：只做一次，两边都有回音 */
    start("\"number\":\"13800004321\"");
    CMD("answer", "");
    CMD("answer", "");
    CHECK(count("phone") == 1 && count("cmd_done") == 1 && yes(last("cmd_done"), "ok"), "第二下算已经在接了");
    ev("\"ev\":\"op\",\"op\":\"answer\",\"ok\":true");
    ev("\"ev\":\"active\",\"by\":\"owner\"");
    CHECK(count("cmd_done") == 2, "第一下的回音照给");
    CMD("speaker", "");
    CMD("speaker", ",\"arg\":\"off\"");
    CHECK(IS(str(last("cmd_done"), "err"), "busy") && count("phone") == 2, "反着按的要等上一个完");
    CMD("hangup", "");
    CMD("hangup", "");
    CHECK(IS(str(last("cmd_done"), "err"), "call_ending") && count("phone") == 3, "已经在挂了");

    /* 手机说接了，接通的消息没来 */
    start("\"number\":\"13800004321\"");
    CMD("answer", "");
    ev("\"ev\":\"op\",\"op\":\"answer\",\"ok\":true");
    after(5000);
    CHECK(IS(str(st(), "phase"), "owner") && IS(str(st(), "reason"), "guess"), "当作本人接了");

    /* 拒接：没有 AI 可转 */
    start("\"number\":\"13800004321\",\"can\":3");
    CMD("reject", ",\"arg\":\"我在开会\"");
    CHECK(IS(str(last("cmd_done"), "err"), "not_supported") && count("phone") == 0, "这台手机发不了短信");
    mark();
    CMD("reject", "");
    CHECK(IS(str(last("phone"), "op"), "reject") && can() == 0, "拒接");
    CMD("answer", "");
    CHECK(IS(str(last("cmd_done"), "err"), "call_ending"), "已经在拒了");
    ev("\"ev\":\"op\",\"op\":\"reject\",\"ok\":true");
    CHECK(IS(str(last("tip"), "text"), "已拒接，记到待办"), "%s", str(last("tip"), "text"));
    after(5000);
    CHECK(IS(str(st(), "reason"), "rejected") && IS(str(last("summary"), "outcome"), "已拒接") && todos() == 1, "没等到结束的消息也收场");

    start("\"number\":\"13800004321\"");
    CMD("reject", ",\"arg\":\"我在开会\"");
    CHECK(IS(str(last("phone"), "sms"), "我在开会") && count("phone") == 1, "回一条他选的短信");

    /* 拒接没成功：不重试，也不再自动交给 AI（defect：通知编号作废后误拒下一通） */
    start("\"number\":\"13800004321\"");
    CMD("reject", "");
    ev("\"ev\":\"op\",\"op\":\"reject\",\"ok\":false,\"err\":\"0xA2\"");
    CHECK(IS(str(last("cmd_done"), "err"), "0xA2") && IS(str(last("tip"), "text"), "没成功，请在手机上操作"), "%s", str(last("tip"), "text"));
    CHECK(IS(str(st(), "phase"), "ringing") && num(st(), "handoff_ms") < 0 && can() == 15, "还在响，按钮还能按");
    after(40000);
    CHECK(count("phone") == 1, "只试一次");

    /* 动作没有回音 */
    start("\"number\":\"13800004321\"");
    CMD("answer", "");
    after(6000);
    CHECK(IS(str(last("cmd_done"), "err"), "timeout") && count("phone") == 1, "6 秒没回音算失败");

    /* 拒接并让 AI 说一句 */
    start("\"number\":\"13800004321\"");
    CMD("reject", ",\"drop\":true");
    CHECK(IS(str(last("phone"), "op"), "handoff") && yes(last("phone"), "drop"), "转给 AI 只说一句");
    ev("\"ev\":\"active\",\"by\":\"ai\"");
    CHECK(yes(last("cmd_done"), "ok") && IS(str(last("say"), "text"), "他现在不方便接，稍后给您回电，再见。"), "%s", str(last("say"), "text"));
    said();
    CHECK(IS(str(last("phone"), "op"), "hangup"), "说完就挂");
    ev("\"ev\":\"op\",\"op\":\"hangup\",\"ok\":true");
    ev("\"ev\":\"ended\",\"reason\":\"local\"");
    CHECK(IS(str(last("summary"), "outcome"), "已拒接") && todos() == 1 && IS(str(todo(0), "kind"), "callback"), "照样记一条回电");

    /* 手动转、别转 */
    start("\"number\":\"13800004321\",\"cfg\":{}");
    CMD("handoff", "");
    CHECK(IS(str(last("phone"), "op"), "handoff"), "设置是从不，手动也能转");
    CMD("hangup", "");
    CHECK(IS(str(last("cmd_done"), "err"), "busy"), "正在转");
    mark();
    after(15000);
    CHECK(IS(str(last("tip"), "text"), "没转成，已记到待办") && IS(str(last("summary"), "outcome"), "没转成") && todos() == 1, "15 秒没接通");
    start("\"number\":\"13800004321\"");
    CMD("dismiss", "");
    CHECK(num(st(), "handoff_ms") < 0 && yes(last("cmd_done"), "ok"), "这一通别转");
    after(50000);
    CHECK(count("phone") == 0, "说了别转还是转了");
    CMD("silence", "");
    CHECK(yes(last("cmd_done"), "ok") && count("phone") == 0, "只停振动");
    CMD("say", ",\"arg\":\"你好\"");
    CHECK(IS(str(last("cmd_done"), "err"), "no_call"), "还没接");
    CMD("note", "");
    CHECK(IS(str(last("cmd_done"), "err"), "not_supported"), "挂断后的事归宿主");
    CHECK(ev("\"ev\":\"cmd\",\"cmd\":\"dance\"") && IS(ev("\"ev\":\"cmd\",\"cmd\":\"dance\""), "bad_field:cmd"), "不认识的命令");
    CHECK(IS(ev("\"ev\":\"op\",\"op\":\"x\""), "bad_field:op") && IS(ev("\"x\":1"), "bad_field:ev") && IS(ev("\"ev\":\"y\""), "bad_field:ev"), "坏事件");
    CHECK(IS(ev("\"ev\":\"active\",\"by\":\"cat\""), "bad_field:by") && IS(ev("\"ev\":\"said\""), "bad_field:id"), "坏字段");
}

static void blocked(void)
{
    book("person_put", "\"person\":{\"number\":\"17000000009\",\"tier\":\"block\"}");
    start("\"number\":\"17000000009\"");
    CHECK(IS(str(last("phone"), "op"), "reject") && count("say") == 0 && num(st(), "handoff_ms") < 0, "拉黑的直接拒，不给 AI 接");
    ev("\"ev\":\"op\",\"op\":\"reject\",\"ok\":true");
    CHECK(IS(str(last("tip"), "text"), "已拦下"), "%s", str(last("tip"), "text"));
    ev("\"ev\":\"ended\",\"reason\":\"local\"");
    CHECK(IS(str(last("summary"), "outcome"), "已拦截") && todos() == 0, "不记待办");
    start("\"number\":\"17000000009\",\"can\":0");
    CHECK(count("phone") == 0 && IS(str(st(), "label"), "名单里拦下的号码"), "拒不了就只写明");
    ev("\"ev\":\"ended\",\"reason\":\"remote\"");
    CHECK(todos() == 0, "拉黑的不提醒回电");
}

/* iPhone：接通以后什么都不知道 */
static void no_end_event(void)
{
    start("\"backend\":\"ancs\",\"number\":\"13800004321\",\"can\":515,\"ends\":false");
    ev("\"ev\":\"active\",\"by\":\"guess\"");
    CHECK(IS(str(st(), "phase"), "owner") && IS(str(st(), "reason"), "guess") && num(st(), "started") < 0, "猜是本人接了，不写时长");
    after(15000);
    CHECK(IS(str(st(), "phase"), "ended") && num(st(), "dur_ms") == 0 && IS(str(last("summary"), "outcome"), "已在手机上处理") && todos() == 0, "%s",
          str(last("summary"), "outcome"));
    CHECK(IS(str(st(), "label"), "已在手机上处理"), "%s", str(st(), "label"));

    /* 拒接后运营商转给了云端：15 秒内报接通就改回 AI */
    start("\"backend\":\"ancs\",\"number\":\"13800004321\",\"can\":523,\"ends\":false");
    ev("\"ev\":\"active\",\"by\":\"guess\"");
    after(8000);
    ev("\"ev\":\"active\",\"by\":\"ai\"");
    CHECK(IS(str(st(), "phase"), "ai") && count("say") == 1, "其实转给了 AI");
    ev("\"ev\":\"active\",\"by\":\"guess\"");
    CHECK(IS(str(st(), "phase"), "ai"), "AI 已经接着，再猜是本人接的不算数");

    /* 是我们拒的、转走的，通知当然没了：不能记成「已在手机上处理」，漏了回电 */
    start("\"backend\":\"ancs\",\"number\":\"13800004321\",\"can\":523,\"ends\":false");
    CMD("reject", "");
    ev("\"ev\":\"active\",\"by\":\"guess\"");
    CHECK(yes(last("cmd_done"), "ok") && IS(str(st(), "phase"), "ringing"), "通知没了 = 拒成了");
    after(5000);
    CHECK(IS(str(last("summary"), "outcome"), "已拒接") && todos() == 1, "%s", str(last("summary"), "outcome"));
    start("\"backend\":\"ancs\",\"number\":\"13800004321\",\"can\":523,\"ends\":false");
    CMD("handoff", "");
    ev("\"ev\":\"active\",\"by\":\"guess\"");
    ev("\"ev\":\"op\",\"op\":\"handoff\",\"ok\":true");
    after(15000);
    CHECK(IS(str(last("summary"), "outcome"), "没转成") && todos() == 1, "%s", str(last("summary"), "outcome"));

    /* 猜对了：后来有了准信 */
    start("\"backend\":\"ancs\",\"number\":\"13800004321\",\"can\":523,\"ends\":false");
    ev("\"ev\":\"active\",\"by\":\"guess\"");
    after(8000);
    ev("\"ev\":\"active\",\"by\":\"owner\"");
    ev("\"ev\":\"active\",\"by\":\"ai\"");
    after(60000);
    CHECK(IS(str(st(), "phase"), "owner") && IS(str(st(), "reason"), "none") && count("say") == 0, "%s", str(st(), "phase"));
    start("\"backend\":\"ancs\",\"number\":\"13800004321\",\"can\":1023,\"ends\":false");
    ev("\"ev\":\"active\",\"by\":\"guess\"");
    CMD("hangup", "");
    ev("\"ev\":\"active\",\"by\":\"ai\"");
    CHECK(count("say") == 0, "本人已经按了挂断，AI 别再开口");

    /* 旁听：30 秒没人声问一句，10 秒没答就收 */
    start("\"backend\":\"ancs\",\"number\":\"13800004321\",\"can\":515,\"ends\":false");
    ev("\"ev\":\"active\",\"by\":\"owner\"");
    hear("这句在开旁听之前");
    CHECK(count("line") == 0, "没开旁听不记");
    CMD("listen", "");
    CHECK(IS(str(last("phone"), "op"), "listen") && yes(last("phone"), "on"), "开旁听");
    ev("\"ev\":\"op\",\"op\":\"listen\",\"ok\":true");
    CHECK(yes(st(), "listening"), "在听");
    hear("周五的评审改到下周一上午");
    ev("\"ev\":\"hear\",\"text\":\"好，我通知他们\",\"who\":\"owner\"");
    CHECK(count("line") == 2 && IS(str(last("line"), "who"), "owner") && count("ask") == 0 && count("say") == 0, "只记不说");
    after(29000);
    ev("\"ev\":\"talking\",\"on\":true");
    after(29000);
    CHECK(count("tip") == 0, "有人声就重新算");
    after(1000);
    CHECK(IS(str(last("tip"), "code"), "still_on"), "问一句讲完了吗");
    hear("对了还有一件事");
    after(20000);
    CHECK(IS(str(st(), "phase"), "owner"), "又有人说话：没讲完");
    after(10000);
    CHECK(count("tip") == 2, "再问一次");
    mark();
    after(10000);
    CHECK(IS(str(st(), "phase"), "ended") && ask_of("extract"), "没答就收，去整理");
    answer_ask("extract", "{\"summary\":[\"评审改到下周一上午\"],\"todos\":[{\"type\":\"do\",\"title\":\"通知大家评审改期\"}]}");
    CHECK(todos() == 1 && !yes(todo(0), "auto") && IS(str(todo(0), "title"), "通知大家评审改期"), "旁听到的可以出待办，要本人点头");

    start("\"backend\":\"ancs\",\"number\":\"13800004321\",\"can\":515,\"ends\":false");
    ev("\"ev\":\"active\",\"by\":\"owner\"");
    CMD("listen", "");
    ev("\"ev\":\"op\",\"op\":\"listen\",\"ok\":true");
    hear("你好");
    CMD("listen", ",\"arg\":\"off\"");
    ev("\"ev\":\"op\",\"op\":\"listen\",\"ok\":true");
    CHECK(IS(str(st(), "phase"), "ended") && ask_of("extract"), "不听了就整理");
}

static void link(void)
{
    start("\"number\":\"13800004321\"");
    after(3000);
    ev("\"ev\":\"link\",\"up\":false");
    CHECK(num(st(), "handoff_ms") < 0 && !(can() & 8), "断网时不倒数、不能转");
    after(8000);
    CHECK(count("phone") == 0, "断网时绝不自动拒");
    ev("\"ev\":\"link\",\"up\":true");
    CHECK(num(st(), "handoff_ms") == 1000, "通了：至少再留 1 秒 %g", num(st(), "handoff_ms"));
    start("\"number\":\"13800004321\"");
    ev("\"ev\":\"link\",\"up\":false");
    after(61000);
    CHECK(IS(str(st(), "reason"), "missed") && todos() == 1, "断着网没接到");
    CMD("answer", "");
    start("\"number\":\"13800004321\"");
    ev("\"ev\":\"link\",\"up\":false");
    CMD("answer", "");
    CHECK(IS(str(last("phone"), "op"), "answer"), "断网照样能接");
}

/* 对话在云端跑：手机这边只管来电屏 */
static void remote(void)
{
    start("\"number\":\"13800004321\",\"remote\":true");
    after(6000);
    ev("\"ev\":\"active\",\"by\":\"ai\"");
    CHECK(IS(str(st(), "phase"), "ai") && count("say") == 0 && count("done") == 1 && call_session_deadline(S) == -1, "交出去就完了");
    hear("喂");
    ev("\"ev\":\"note\",\"text\":\"补一句\"");
    CHECK(count("ask") == 0 && count("line") == 0, "不再理会");
    /* 按了拒接还没回音，网络就转给了 AI：算拒成了，也不能留着那一条的计时一直叫醒 */
    start("\"number\":\"13800004321\",\"remote\":true");
    CMD("reject", "");
    ev("\"ev\":\"active\",\"by\":\"ai\"");
    CHECK(yes(last("cmd_done"), "ok") && count("done") == 1 && call_session_deadline(S) == -1, "%s", str(last("cmd_done"), "err"));
}

static void bad_start(void)
{
    CHECK(!start("\"call_id\":\"\"") && IS(ERR, "bad_field:call_id"), "%s", ERR);
    CHECK(!start("\"call_id\":\"a b\""), "编号里不许有空格");
    CHECK(!start("\"backend\":\"hfp\"") && IS(ERR, "bad_field:backend"), "%s", ERR);
    CHECK(!start("\"stage\":\"x\"") && IS(ERR, "bad_field:stage"), "%s", ERR);
    CHECK(!start("\"settings\":{\"typed_wait_s\":1}") && IS(ERR, "bad_field:typed_wait_s"), "%s", ERR);
    CHECK(start("\"settings\":{\"typed_wait_s\":30}"), "这一通单独设：%s", ERR);
    CHECK(B->set.typed_wait_s == 15, "不动存着的设置");
    CHECK(!op("settings_set", "\"settings\":{}") && IS(ERR, "busy"), "通话拿着这一份，不许原地改：%s", ERR);
    stop();
    CHECK(op("settings_set", "\"settings\":{}"), "放掉就能改了");
}

int main(void)
{
    fresh();
    ringing();
    stop();
    late_info();
    stop();
    commands();
    stop();
    blocked();
    stop();
    no_end_event();
    link();
    remote();
    bad_start();
    stop();
    call_book_free(B);
    return DONE("call_session");
}
