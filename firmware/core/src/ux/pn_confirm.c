/*
 * pn_confirm.c —— 通用确认：关机、恢复出厂、清理、格式化、删除、连电脑。
 *
 * 问一句、收一个是或不是。不管它怎么没的（按了取消、点了旁边、熄屏、被别的弹层顶掉、正在清空），
 * 问的人都一定会收到一次回答，没说「是」就算「不是」。
 */
#include "pn_ux_i.h"

#define PN_TAG "confirm"
#define HOLD_MS    5000           /* 恢复出厂要按住多久，docs/01 的 D15 */
#define GUARD_MS   1000           /* 眼前的弹层刚被换成确认，这么久以内的「是」不算：那一下多半是按给上一个的。调研 01 §2.9 第 1 条 */

typedef struct {
    bool on;                      /* 还没回答 */
    pn_confirm_vm_t vm;
    pn_confirm_fn fn; void *arg;
    int64_t guard;                /* 到这一刻之前不认「是」 */
} confirm_t;

static confirm_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_confirm); }

bool pn_confirm_holding(pn_core_t *c) { confirm_t *s = S(c); return s->on && s->vm.hold; }

void pn_confirm(pn_core_t *c, const pn_confirm_t *q)
{
    confirm_t *s = S(c);
    pn_confirm_fn old = s->on ? s->fn : NULL; void *old_arg = s->arg;
    s->guard = pn_ov(c) ? pn_now(c) + GUARD_MS : 0;
    memset(&s->vm, 0, sizeof s->vm);
    s->vm.tone = q->tone; s->vm.icon = q->icon; s->vm.hold = q->hold;
    PN_COPY(s->vm.kicker, q->kicker);
    PN_COPY(s->vm.title, q->title);
    PN_COPY(s->vm.body, q->body);
    PN_COPY(s->vm.hint, q->hint);
    PN_COPY(s->vm.yes.label, q->yes ? q->yes : q->hold ? "" : "确定");
    PN_COPY(s->vm.no.label, q->no);                             /* 没给就没有这颗：「知道了」那种只要看一眼的。右键、点旁边照样能关 */
    if (q->hold) PN_COPY(s->vm.hold_text, q->hold_text ? q->hold_text : "按住右键 5 秒");
    s->vm.yes.on = !q->hold; s->vm.yes.danger = q->tone == PN_TONE_DANGER;
    s->vm.no.on = s->vm.no.label[0] != 0;
    s->fn = q->fn; s->arg = q->arg;
    s->on = true;
    if (pn_nav_ov_new(c, PN_OV_CONFIRM)) pn_wake(c, "confirm");
    else pn_confirm_gone(c);                                    /* 开机动画、正在关机：问不了，直接算不同意 */
    if (old) old(c, old_arg, false);                            /* 放最后：新的已经摆好了，它回头做什么都不碍事 */
}

static void answer(pn_core_t *c, confirm_t *s, bool yes)
{
    s->on = false;                                              /* 先记下已经答了，关弹层时就不会再补一个「不是」 */
    pn_ov_close(c);
    if (s->fn) s->fn(c, s->arg, yes);
}

void pn_confirm_gone(pn_core_t *c)
{
    confirm_t *s = S(c);
    if (!s->on) return;
    s->on = false;
    if (s->fn) s->fn(c, s->arg, false);
}

static void hold(pn_core_t *c, confirm_t *s, uint32_t ms)
{
    uint16_t v = (uint16_t)(PN_MIN(ms, HOLD_MS) * 1000 / HOLD_MS);
    if (v == s->vm.hold_permille) return;
    s->vm.hold_permille = v;
    pn_touch_ov(c, PN_OV_CONFIRM);
    if (v < 1000) return;
    pn_fx(c, PN_HAP_LONG);
    answer(c, s, true);
}

static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms)
{
    confirm_t *s = st;
    if (!s->on) return false;
    switch (g) {
    case PN_G_LEFT:
        if (s->vm.hold || pn_now(c) < s->guard) pn_fx(c, PN_HAP_EDGE); else answer(c, s, true);
        return true;
    case PN_G_RIGHT: answer(c, s, false); return true;
    case PN_G_HOLD_RIGHT_TICK: hold(c, s, ms); return true;
    case PN_G_HOLD_RIGHT_END: hold(c, s, 0); return true;       /* 没满就归零 */
    default: return false;
    }
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in)
{
    confirm_t *s = st;
    if (in->type != PN_IN_SECONDARY || !s->on) return false;
    answer(c, s, false);
    return true;
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    if (b->id != PN_BUS_WIPE) return;
    /* 问题里可能写着文件名、会议名。nav 先收到清空，弹层已经关了、「不是」已经回过了，这里只剩擦掉 */
    memset(st, 0, sizeof(confirm_t));
    UX_BLANK(&pn_model(c)->confirm);
}

static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov)
{
    const confirm_t *s = st;
    uint32_t rev = m->confirm.rev;
    m->confirm = s->vm;
    m->confirm.rev = rev;
}

const pn_module_t pn_mod_confirm = {
    .name = "confirm", .state_size = sizeof(confirm_t), .ovs = 1u << PN_OV_CONFIRM,
    .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = fill,
};
