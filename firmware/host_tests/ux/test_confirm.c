/* test_confirm.c —— 通用确认：不管怎么没的，问的人都正好收到一次回答。 */
#include "ux_t.h"

typedef struct { int yes, no; pn_core_t *c; void (*then)(pn_core_t *c); } ans_t;
static void on_ans(pn_core_t *c, void *arg, bool yes) { ans_t *a = arg; if (yes) a->yes++; else a->no++; if (a->then) a->then(c); }
static void ask(fake_t *f, ans_t *a, const char *title) { pn_confirm(f->c, &(pn_confirm_t){ .tone = PN_TONE_WARN, .icon = PN_IC_POWER, .title = title, .fn = on_ans, .arg = a }); fake_settle(f); }
static void ask_hold(fake_t *f, ans_t *a) { pn_confirm(f->c, &(pn_confirm_t){ .title = "恢复出厂？", .no = "取消", .hold = true, .hold_text = "按住右键 5 秒恢复出厂", .fn = on_ans, .arg = a }); fake_settle(f); }
static const pn_confirm_vm_t *vm(fake_t *f) { return &fake_m(f)->confirm; }

PN_TEST(words_are_copied)
{
    fake_t *f = up();
    ans_t a = { 0 };
    char kicker[32] = "清理", title[64] = "删掉 3 场录音？", body[64] = "腾出 1.2 GB", hint[64] = "30 天内能找回", yes[16] = "删掉", no[16] = "留着";
    pn_confirm(f->c, &(pn_confirm_t){ .tone = PN_TONE_DANGER, .icon = PN_IC_TRASH, .kicker = kicker, .title = title, .body = body, .hint = hint, .yes = yes, .no = no, .fn = on_ans, .arg = &a });
    memset(kicker, 'x', 31); memset(title, 'x', 63); memset(body, 'x', 63); memset(hint, 'x', 63); memset(yes, 'x', 15); memset(no, 'x', 15);
    fake_settle(f);
    CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM);
    CHECK_STR(vm(f)->kicker, "清理"); CHECK_STR(vm(f)->title, "删掉 3 场录音？"); CHECK_STR(vm(f)->body, "腾出 1.2 GB"); CHECK_STR(vm(f)->hint, "30 天内能找回");
    CHECK_STR(vm(f)->yes.label, "删掉"); CHECK_STR(vm(f)->no.label, "留着");
    CHECK(vm(f)->yes.on); CHECK(vm(f)->no.on); CHECK(vm(f)->yes.danger);
    CHECK_INT(vm(f)->tone, PN_TONE_DANGER); CHECK_INT(vm(f)->icon, PN_IC_TRASH); CHECK(!vm(f)->hold); CHECK_STR(vm(f)->hold_text, "");
    fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(a.yes, 1); CHECK_INT(a.no, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    CHECK_INT(f->hap[PN_HAP_TICK], 1);
    fake_free(f);
}

PN_TEST(defaults_and_long_words)
{
    fake_t *f = up();
    char lg[600] = ""; for (int i = 0; i < 180; i++) strcat(lg, "长");
    pn_confirm(f->c, &(pn_confirm_t){ .title = lg, .body = lg });               /* 没给回调、没给按钮字也不能崩 */
    fake_settle(f);
    CHECK_STR(vm(f)->yes.label, "确定"); CHECK(!vm(f)->yes.danger);
    CHECK_STR(vm(f)->no.label, ""); CHECK(!vm(f)->no.on);                       /* 没给「取消」就只有一颗 */
    CHECK_INT(strlen(vm(f)->title) % 3, 0); CHECK(pn_utf8_valid(vm(f)->title, strlen(vm(f)->title))); CHECK(pn_utf8_valid(vm(f)->body, strlen(vm(f)->body)));
    fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    pn_confirm(f->c, &(pn_confirm_t){ .title = "一" }); dark(f); CHECK_INT(pn_ov(f->c), PN_OV_NONE); pn_wake(f->c, "t");
    pn_confirm(f->c, &(pn_confirm_t){ .hold = true }); fake_settle(f);
    CHECK_STR(vm(f)->yes.label, ""); CHECK(!vm(f)->yes.on); CHECK_STR(vm(f)->hold_text, "按住右键 5 秒"); CHECK(vm(f)->hold);
    fake_press(f, PN_KEY_RIGHT, 100);
    CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    fake_free(f);
}

PN_TEST(every_way_to_say_no)
{
    fake_t *f = up();
    ans_t a = { 0 };
    ask(f, &a, "一"); fake_press(f, PN_KEY_RIGHT, 100); CHECK_INT(a.no, 1);
    ask(f, &a, "二"); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(a.no, 2);
    ask(f, &a, "三"); fake_in(f, PN_IN_OV_CLOSE, 0, 0, NULL); CHECK_INT(a.no, 3);
    ask(f, &a, "四"); fake_in(f, PN_IN_BACK, 0, 0, NULL); CHECK_INT(a.no, 4);
    ask(f, &a, "五"); pn_ov_close(f->c); fake_settle(f); CHECK_INT(a.no, 5);
    ask(f, &a, "六"); go(f, PN_PG_INBOX, NULL); CHECK_INT(a.no, 6);
    ask(f, &a, "七"); ov(f, PN_OV_CARD); CHECK_INT(a.no, 7); CHECK_INT(pn_ov(f->c), PN_OV_CARD); pn_ov_close(f->c);
    ask(f, &a, "八"); dark(f); CHECK_INT(a.no, 8); pn_wake(f->c, "t"); fake_settle(f);
    ask(f, &a, "九"); pn_home(f->c, PN_SHEET_MID); fake_settle(f); CHECK_INT(a.no, 9);
    CHECK_INT(a.yes, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    ask(f, &a, "十"); fake_in(f, PN_IN_PRIMARY, 0, 0, NULL); CHECK_INT(a.yes, 1); CHECK_INT(a.no, 9);
    fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); CHECK_INT(a.no, 9);                /* 答过以后没有第二次 */
    fake_free(f);
}

PN_TEST(new_one_replaces_old)
{
    fake_t *f = up();
    ans_t a = { 0 }, b = { 0 };
    ask(f, &a, "要关机吗？");
    uint32_t seq = fake_m(f)->nav.ov_seq;
    ask(f, &b, "删掉录音？");
    CHECK_INT(a.no, 1); CHECK_INT(a.yes, 0); CHECK_INT(b.no + b.yes, 0);
    CHECK_STR(vm(f)->title, "删掉录音？"); CHECK(fake_m(f)->nav.ov_seq != seq);
    /* 本来要按给上一个的那一下，不能算成同意下一个 */
    fake_run(f, 500); hap_clear(f);
    fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(b.yes, 0); CHECK_INT(f->hap[PN_HAP_EDGE], 1); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM);
    fake_run(f, 500);
    fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(b.yes, 1); CHECK_INT(a.no, 1);
    fake_free(f);
}

static ans_t next_ans;
static void chain(pn_core_t *c) { pn_confirm(c, &(pn_confirm_t){ .title = "真的要删？", .fn = on_ans, .arg = &next_ans }); }
static void leave(pn_core_t *c) { pn_go(c, PN_PG_STORAGE, NULL); }

PN_TEST(callback_moves_on)
{
    fake_t *f = up();
    next_ans = (ans_t){ 0 };
    ans_t a = { .then = chain }, b = { .then = leave };
    ask(f, &a, "删掉？"); fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(a.yes, 1); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM); CHECK_STR(vm(f)->title, "真的要删？");
    fake_press(f, PN_KEY_LEFT, 100);                    /* 接着问的这一个是他自己按出来的，不用等 */
    CHECK_INT(next_ans.yes, 1); CHECK_INT(a.no, 0);
    ask(f, &b, "去看看？"); fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(pn_page(f->c), PN_PG_STORAGE); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(b.yes, 1); CHECK_INT(b.no, 0);
    fake_free(f);
}

/* 录音中左键是「标记」，唯独这里要的是回答：不然录着音就关不了机 */
PN_TEST(answers_while_recording)
{
    fake_t *f = up();
    ans_t a = { 0 };
    rec(f, true);
    ask(f, &a, "要关机吗？"); fake_press(f, PN_KEY_LEFT, 100);
    CHECK_INT(a.yes, 1); CHECK_INT(f->sv.n_marks, 0);
    fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(f->sv.n_marks, 1);
    fake_free(f);
}

/* 别人直接把这个弹层打开、没有问题在等：不能拿上一个的回答去叫人 */
PN_TEST(nothing_to_answer)
{
    fake_t *f = up();
    ans_t a = { 0 };
    ask(f, &a, "删掉？"); fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(a.yes, 1);
    ov(f, PN_OV_CONFIRM);
    fake_press(f, PN_KEY_LEFT, 100); fake_in(f, PN_IN_SECONDARY, 0, 0, NULL); fake_press(f, PN_KEY_RIGHT, 5200);
    CHECK_INT(a.yes, 1); CHECK_INT(a.no, 0);
    fake_press(f, PN_KEY_RIGHT, 100); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(a.no, 0);
    fake_free(f);
}

/* 问着的时候按 AI 键说话：助理的画面把它顶掉，算「不是」 */
PN_TEST(ai_key_takes_over)
{
    fake_t *f = up();
    ans_t a = { 0 };
    ask(f, &a, "要关机吗？");
    fake_key(f, PN_KEY_AI, true); fake_run(f, 600);
    CHECK_INT(f->sv.n_ai_key, 2); CHECK_INT(a.no, 0);
    ov(f, PN_OV_AI); CHECK_INT(a.no, 1); CHECK_INT(a.yes, 0);
    fake_key(f, PN_KEY_AI, false);
    fake_free(f);
}

PN_TEST(hold_five_seconds)
{
    fake_t *f = up();
    ans_t a = { 0 };
    ask_hold(f, &a);
    CHECK(vm(f)->hold); CHECK_STR(vm(f)->hold_text, "按住右键 5 秒恢复出厂"); CHECK_INT(vm(f)->hold_permille, 0);
    fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(a.yes + a.no, 0); CHECK_INT(f->hap[PN_HAP_EDGE], 1);      /* 左键、白钮都不算同意 */
    fake_in(f, PN_IN_PRIMARY, 0, 0, NULL); CHECK_INT(a.yes + a.no, 0);
    fake_key(f, PN_KEY_RIGHT, true); fake_run(f, 2500);
    CHECK_INT(vm(f)->hold_permille, 500);
    fake_run(f, 2400); CHECK_INT(a.yes, 0);
    fake_key(f, PN_KEY_RIGHT, false);
    CHECK_INT(a.yes + a.no, 0); CHECK_INT(vm(f)->hold_permille, 0); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM);        /* 没满：归零，不算取消 */
    hap_clear(f);
    fake_key(f, PN_KEY_RIGHT, true); fake_run(f, 4950); CHECK_INT(a.yes, 0);
    fake_run(f, 100);
    CHECK_INT(a.yes, 1); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(f->hap[PN_HAP_LONG], 1);                   /* 满了立刻办，不等松手 */
    go(f, PN_PG_INBOX, NULL);
    fake_run(f, 500); fake_key(f, PN_KEY_RIGHT, false);
    CHECK_INT(a.yes, 1); CHECK_INT(a.no, 0); CHECK_INT(pn_page(f->c), PN_PG_INBOX);                               /* 松手不再算右键短按 */
    ask_hold(f, &a); CHECK_INT(vm(f)->hold_permille, 0);                                                          /* 下一次从头数 */
    fake_press(f, PN_KEY_RIGHT, 200);
    CHECK_INT(a.no, 1); CHECK_INT(pn_ov(f->c), PN_OV_NONE); CHECK_INT(pn_page(f->c), PN_PG_INBOX);                /* 短按 = 取消，只关弹层 */
    ask(f, &a, "关机？"); CHECK(!vm(f)->hold); CHECK_STR(vm(f)->hold_text, "");                                  /* 上一个的字不留到这一个上 */
    fake_free(f);
}

/* 右键先按着，确认才弹出来：从弹出来算满 5 秒，之前按的不算 */
/* 普通的确认只认短按：右键按多久都不能当成「是」 */
PN_TEST(plain_one_ignores_long_press)
{
    fake_t *f = up();
    ans_t a = { 0 };
    ask(f, &a, "要关机吗？");
    fake_key(f, PN_KEY_RIGHT, true); fake_run(f, 8000);
    CHECK_INT(a.yes + a.no, 0); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM); CHECK_INT(vm(f)->hold_permille, 0);
    fake_key(f, PN_KEY_RIGHT, false);
    CHECK_INT(a.yes + a.no, 0); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM);
    fake_press(f, PN_KEY_RIGHT, 100); CHECK_INT(a.yes, 0); CHECK_INT(a.no, 1);
    fake_free(f);
}

PN_TEST(hold_counts_from_when_shown)
{
    fake_t *f = up();
    ans_t a = { 0 }, b = { 0 };
    fake_key(f, PN_KEY_RIGHT, true); fake_run(f, 4000);
    ask_hold(f, &a);
    fake_run(f, 1500); CHECK_INT(a.yes, 0);
    ask_hold(f, &b);                                    /* 中途换了一个，重新数 */
    CHECK_INT(a.no, 1);
    fake_run(f, 4000); CHECK_INT(b.yes, 0);
    fake_run(f, 1200); CHECK_INT(b.yes, 1);
    fake_key(f, PN_KEY_RIGHT, false);
    fake_free(f);
}

PN_TEST(hold_broken_by_both_keys)
{
    fake_t *f = up();
    ans_t a = { 0 };
    ask_hold(f, &a);
    fake_key(f, PN_KEY_RIGHT, true); fake_run(f, 3000);
    fake_key(f, PN_KEY_LEFT, true); fake_run(f, 100);
    CHECK_INT(vm(f)->hold_permille, 0);
    fake_run(f, 1500);
    fake_key(f, PN_KEY_LEFT, false); fake_run(f, 3000); fake_key(f, PN_KEY_RIGHT, false);
    CHECK_INT(a.yes + a.no, 0); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM);
    fake_free(f);
}

PN_TEST(cannot_ask_now)
{
    ans_t a = { 0 };
    fake_t *f = fake_new(NULL);
    fake_boot(f, PN_BOOT_POWER_ON); fake_run(f, 500);
    ask(f, &a, "开机动画里");
    CHECK_INT(a.no, 1); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    ready(f);
    ask(f, &a, "关机前"); bus(f, PN_BUS_POWER_OFF, 0);
    CHECK_INT(a.no, 2); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    ask(f, &a, "正在关机"); CHECK_INT(a.no, 3); CHECK_INT(a.yes, 0);
    fake_free(f);
}

PN_TEST(wakes_the_screen)
{
    fake_t *f = up();
    ans_t a = { 0 };
    dark(f);
    ask(f, &a, "要删吗？");
    CHECK(pn_scr_lit(f->c)); CHECK_INT(pn_ov(f->c), PN_OV_CONFIRM); CHECK_INT(a.no, 0);
    fake_press(f, PN_KEY_LEFT, 100); CHECK_INT(a.yes, 1);
    fake_free(f);
}

PN_TEST(wipe_forgets)
{
    fake_t *f = up();
    ans_t a = { 0 };
    ask(f, &a, "删掉「老张的录音」？");
    CHECK(remembers(f, &pn_mod_confirm, "老张"));
    f->sv.wiping = true; bus(f, PN_BUS_WIPE, 0);
    CHECK_INT(a.no, 1); CHECK_INT(a.yes, 0); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    CHECK(!remembers(f, &pn_mod_confirm, "老张")); CHECK_STR(vm(f)->title, "");
    fake_free(f);
}

PN_TEST(hundred_times)
{
    fake_t *f = up();
    ans_t a = { 0 };
    for (int i = 0; i < 100; i++) {
        if (i % 2) ask(f, &a, "要吗？"); else ask_hold(f, &a);
        switch (i % 4) {
        case 0: fake_press(f, PN_KEY_RIGHT, 100); break;
        case 1: fake_press(f, PN_KEY_LEFT, 100); break;
        case 2: fake_press(f, PN_KEY_RIGHT, 5100); break;
        default: dark(f); pn_wake(f->c, "t"); fake_settle(f); break;
        }
        CHECK_INT(a.yes + a.no, i + 1); CHECK_INT(pn_ov(f->c), PN_OV_NONE);
    }
    CHECK_INT(a.yes, 50);
    fake_run(f, 60000); CHECK(can_sleep(f));
    fake_free(f);
}

PN_MAIN()
