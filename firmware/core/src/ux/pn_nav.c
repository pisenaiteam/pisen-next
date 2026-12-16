/*
 * pn_nav.c —— 眼前是哪一页、哪个弹层；首次引导；整屏提示；开机和关机画面。
 *
 * 页面是一个栈，最底下那层叫「根」：引导没走完是引导页，没绑定是配对页，其余是主页。
 * 开机动画、关机画面、常显盖在栈上面，不进栈：揭开以后还是原来那一页。
 *
 * PN_BUS_PAGE 说的是「用户走到哪一页了」。熄屏、常显不算换页，不发；屏亮没亮看 pn_screen。
 */
#include "pn_ux_i.h"

#define PN_TAG "nav"
#define STORE            "ux"
#define DEPTH            12           /* 调研 01 §1.1：菜单栏切页也压栈，最多留 12 层 */
#define BOOT_MS          2700         /* 开机动画，调研 01 §2.10 */
#define OB_SPOKE_MS      1200         /* 按着说不到这么久，助理会当成太短，调研 01 §2.1 */
#define OB_AI_WAIT_MS    4000         /* 说完以后一直没有结果弹层，等这么久也算学会，调研 01 §1.4.2 */
#define OB_LEARNED_MS    2200         /* 打上勾停多久再走，调研 01 §1.4.2 */
#define OB_OPEN_MS       300          /* 进主页后过这么久展开到平时档，调研 01 §1.4.2 */
#define TAB_DIRECT       100          /* PN_IN_TAB 的 a 从这里起是「直接去哪一页」 */

#define B(p) (1ULL << (p))
/* 用户点亮时留在原地的页，docs/07 第 3 节；整屏提示也得让人看见 */
#define STAY  (B(PN_PG_REC) | B(PN_PG_CALL) | B(PN_PG_PAIR) | B(PN_PG_ONBOARD) | B(PN_PG_DIAG) | B(PN_PG_OTA) | B(PN_PG_SHOWCARD) | B(PN_PG_NOTICE))
/* 触摸不能直接去的页：要么归 nav 自己，要么得由它的主人带着数据打开 */
#define NO_GO (B(PN_PG_NONE) | B(PN_PG_BOOT) | B(PN_PG_DOWN) | B(PN_PG_ONBOARD) | B(PN_PG_PAIR) | B(PN_PG_AOD) | B(PN_PG_NOTICE) | B(PN_PG_SHOWCARD) | B(PN_PG_OTA))
/* 从下面升上来的页 */
#define RISE  (B(PN_PG_REC) | B(PN_PG_MINUTES) | B(PN_PG_CALL) | B(PN_PG_BADGE) | B(PN_PG_SHOWCARD) | B(PN_PG_NOTICE))

static const pn_page_t MENU[] = { PN_PG_INBOX, PN_PG_HOME, PN_PG_AGENDA, PN_PG_RECORDS };       /* 菜单栏从左到右 */

typedef struct { pn_page_t page; char arg[PN_S_NAME]; } level_t;

typedef struct {
    level_t    st[DEPTH]; int n;
    pn_page_t  cover;                 /* 盖在栈上面的：BOOT、DOWN、AOD */
    level_t    down, told;            /* 关机画面的参数；上一次发出去的「走到哪一页」 */
    bool       closing;               /* 收到关机通知了 */
    pn_sheet_t sheet;
    pn_timer_t t_boot, t_dark;

    bool       done, learned, spoke;  /* 引导：走完了；这一步学会了；说过一句了 */
    uint8_t    step;
    pn_timer_t t_step, t_open;

    pn_notice_vm_t note; void (*note_fn)(pn_core_t *c, void *arg); void *note_arg;
} nav_t;

static nav_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_nav); }
static pn_nav_vm_t *V(pn_core_t *c) { return &pn_model(c)->nav; }
static level_t *top(nav_t *s) { return &s->st[s->n - 1]; }
static bool is(const level_t *l, pn_page_t p, const char *arg) { level_t k = { .page = p }; PN_COPY(k.arg, arg); return l->page == p && !strcmp(l->arg, k.arg); }

static int menu_at(pn_page_t p)
{
    for (int i = 0; i < (int)PN_ARRAY_LEN(MENU); i++) if (MENU[i] == p) return i;
    return -1;
}

/* ==================== 看 ==================== */

pn_page_t pn_page(pn_core_t *c)
{
    nav_t *s = S(c);
    if (s->cover && s->cover != PN_PG_AOD) return s->cover;
    return s->n ? top(s)->page : PN_PG_BOOT;                /* 还没轮到 nav 初始化，别的模块就来问 */
}

const char *pn_page_arg(pn_core_t *c)
{
    nav_t *s = S(c);
    return s->cover == PN_PG_DOWN ? s->down.arg : s->cover == PN_PG_BOOT || !s->n ? "" : top(s)->arg;
}

pn_overlay_t pn_ov(pn_core_t *c) { return V(c)->ov; }
pn_sheet_t pn_sheet(pn_core_t *c) { return S(c)->sheet; }
bool pn_onboarding(pn_core_t *c) { return !S(c)->done; }
int  pn_nav_step(pn_core_t *c) { nav_t *s = S(c); return s->done ? -1 : s->step; }
bool pn_nav_closed(pn_core_t *c) { nav_t *s = S(c); return s->closing || s->cover == PN_PG_BOOT; }
bool pn_nav_held(pn_core_t *c) { return pn_onboarding(c) || !pn_bound(c) || pn_wiping(c) || pn_ota_on(c) || pn_diag_on(c); }

bool pn_can_popup(pn_core_t *c)
{
    const uint64_t no = B(PN_PG_PAIR) | B(PN_PG_DIAG) | B(PN_PG_OTA) | B(PN_PG_SHOWCARD);
    return !pn_nav_closed(c) && !pn_nav_held(c) && !(no >> pn_page(c) & 1);
}

/* ==================== 改：栈 ==================== */

static void push(nav_t *s, pn_page_t p, const char *arg)
{
    if (s->n == DEPTH) { s->n--; memmove(&s->st[1], &s->st[2], (size_t)(DEPTH - 2) * sizeof s->st[0]); }     /* 满了丢根上面最旧的，根要留着 */
    level_t *l = &s->st[s->n++];
    l->page = p;
    PN_COPY(l->arg, arg);
}

/* 回到最底下。清空的时候绑定还没来得及删，也按没绑定算 */
static void root(pn_core_t *c, nav_t *s)
{
    s->n = 0;
    if (!s->done) {
        push(s, PN_PG_ONBOARD, NULL);
        if (s->step == OB_PAIR) push(s, PN_PG_PAIR, NULL);
    } else push(s, pn_bound(c) && !pn_wiping(c) ? PN_PG_HOME : PN_PG_PAIR, NULL);
}

/* 拿掉这种页；keep_top：正开着的那层不动 */
static bool strip(nav_t *s, pn_page_t p, bool keep_top)
{
    int n = 0, was = s->n;
    for (int i = 0; i < was; i++) if (s->st[i].page != p || (keep_top && i == was - 1)) s->st[n++] = s->st[i];
    s->n = n;
    return n != was;
}

/* ==================== 改：画面。m->nav 只在下面两个函数里写 ==================== */

static void relock(pn_core_t *c, nav_t *s) { V(c)->touch_lock = !s->cover && !V(c)->ov && top(s)->page == PN_PG_SHOWCARD; }

static void show(pn_core_t *c, nav_t *s, pn_trans_t tr)
{
    pn_nav_vm_t *v = V(c);
    pn_page_t p = s->cover ? s->cover : top(s)->page;
    if (!s->cover || v->page != p) { v->page = p; v->trans = tr; v->page_seq++; }      /* 盖着的时候底下换页，不重画盖子 */
    relock(c, s);
    pn_touch_page(c, p);
    pn_touch_sys(c);
    if (!is(&s->told, pn_page(c), pn_page_arg(c))) {
        s->told.page = pn_page(c);
        PN_COPY(s->told.arg, pn_page_arg(c));
        pn_bus(c, PN_BUS_PAGE, s->told.page, s->told.arg);
    }
    pn_scr_shown(c);
}

static void ob_ai_over(pn_core_t *c, nav_t *s);

static void set_ov(pn_core_t *c, nav_t *s, pn_overlay_t ov)
{
    pn_nav_vm_t *v = V(c);
    pn_overlay_t was = v->ov;
    v->ov = ov;
    v->dark_under = ov == PN_OV_AI && pn_keys_ai_dark(c);
    if (ov) { v->ov_seq++; pn_touch_ov(c, ov); }
    relock(c, s);
    pn_touch_sys(c);
    pn_scr_shown(c);
    /* 放最后：它们会回头再改页面 */
    if (was == PN_OV_CONFIRM && ov != PN_OV_CONFIRM) pn_confirm_gone(c);
    if (was == PN_OV_AI) ob_ai_over(c, s);
}

/* 栈改好了，换到最上面那层：弹层都收掉 */
static void arrive(pn_core_t *c, nav_t *s, pn_trans_t tr)
{
    pn_timer_stop(c, &s->t_dark);
    show(c, s, tr);
    if (V(c)->ov) set_ov(c, s, PN_OV_NONE);
}

/* 已经在这一页了：不重新建，只收掉弹层、刷新内容 */
static void stay(pn_core_t *c, nav_t *s)
{
    pn_timer_stop(c, &s->t_dark);
    pn_touch_page(c, top(s)->page);
    if (V(c)->ov) set_ov(c, s, PN_OV_NONE);
}

/* ==================== 换页 ==================== */

static void ob_go(pn_core_t *c, nav_t *s, int step, pn_trans_t tr);

static bool bad(pn_core_t *c, nav_t *s, pn_page_t p)
{
    if (p > PN_PG_NONE && p < PN_PG_COUNT && !((B(PN_PG_BOOT) | B(PN_PG_ONBOARD) | B(PN_PG_AOD)) >> p & 1)) return s->closing;
    PN_LOGE(c, "去不了的页 %d", (int)p);
    return true;
}

/* 只有 power 会来，而且在 PN_BUS_POWER_OFF 之后：弹层那时已经收掉了，也不会再有新的 */
static void down(pn_core_t *c, nav_t *s, const char *arg)
{
    PN_COPY(s->down.arg, arg);
    s->cover = PN_PG_DOWN;
    show(c, s, PN_TR_FADE);
}

void pn_go(pn_core_t *c, pn_page_t p, const char *arg)
{
    nav_t *s = S(c);
    if (p == PN_PG_DOWN) { down(c, s, arg); return; }
    if (bad(c, s, p)) return;
    if (p == PN_PG_HOME) { pn_home(c, s->sheet); return; }
    if (p == PN_PG_PAIR && !s->done && s->step == OB_HELLO) { ob_go(c, s, OB_PAIR, PN_TR_PUSH); return; }    /* 手机先找过来了：等于按了「开始绑定」 */
    if (is(top(s), p, arg)) { stay(c, s); return; }
    pn_trans_t tr = RISE >> p & 1 ? PN_TR_UP : top(s)->page == PN_PG_APPS ? PN_TR_ZOOM : PN_TR_PUSH;
    push(s, p, arg);
    arrive(c, s, tr);
}

void pn_replace(pn_core_t *c, pn_page_t p, const char *arg)
{
    nav_t *s = S(c);
    if (p == PN_PG_DOWN || p == PN_PG_HOME) { pn_go(c, p, arg); return; }
    if (bad(c, s, p)) return;
    if (is(top(s), p, arg)) { stay(c, s); return; }
    if (s->n > 1) s->n--;                                                       /* 根不能换掉 */
    push(s, p, arg);
    arrive(c, s, RISE >> p & 1 ? PN_TR_UP : PN_TR_FADE);
}

/* 有弹层关弹层，没有就退一页。到底了返回 false */
static bool pop(pn_core_t *c, nav_t *s)
{
    if (s->closing) return true;
    if (V(c)->ov) { pn_ov_close(c); return true; }
    if (s->n <= 1) return false;
    pn_page_t from = top(s)->page;
    s->n--;
    if (from == PN_PG_PAIR && !s->done && s->step == OB_PAIR) { s->step = OB_HELLO; pn_store_dirty(c, STORE); }
    arrive(c, s, menu_at(from) >= 0 && menu_at(top(s)->page) >= 0 ? PN_TR_FADE : PN_TR_POP);
    return true;
}

void pn_back(pn_core_t *c) { pop(c, S(c)); }

void pn_home(pn_core_t *c, pn_sheet_t sheet)
{
    nav_t *s = S(c);
    if (s->closing) return;
    pn_page_t from = top(s)->page;
    root(c, s);
    pn_sheet_set(c, sheet);
    if (top(s)->page == from) stay(c, s);
    else arrive(c, s, menu_at(from) >= 0 ? PN_TR_FADE : PN_TR_POP);
}

void pn_sheet_set(pn_core_t *c, pn_sheet_t sheet)
{
    nav_t *s = S(c);
    if ((unsigned)sheet > PN_SHEET_MAX || sheet == s->sheet) return;
    s->sheet = sheet;
    pn_touch_page(c, PN_PG_HOME);
}

/* ==================== 弹层 ==================== */

bool pn_nav_ov_new(pn_core_t *c, pn_overlay_t ov)
{
    nav_t *s = S(c);
    if (pn_nav_closed(c) || ov <= PN_OV_NONE || ov >= PN_OV_COUNT) return false;
    pn_timer_stop(c, &s->t_dark);
    set_ov(c, s, ov);
    return true;
}

void pn_ov_open(pn_core_t *c, pn_overlay_t ov)
{
    if (V(c)->ov == ov) pn_touch_ov(c, ov); else pn_nav_ov_new(c, ov);
}

static void dark_again(pn_core_t *c, void *arg) { pn_sleep_now(c); }

void pn_ov_close(pn_core_t *c)
{
    nav_t *s = S(c);
    if (!V(c)->ov) return;
    /* 从熄屏里按 AI 键唤起的，看完接着熄。等这一圈转完再熄：关掉它的人可能马上就要换一页、开另一个弹层 */
    if (V(c)->dark_under) pn_timer_start(c, &s->t_dark, 0, dark_again, NULL);
    set_ov(c, s, PN_OV_NONE);
}

/* ==================== 亮、熄（screen 叫） ==================== */

void pn_nav_lit(pn_core_t *c, bool user)
{
    nav_t *s = S(c);
    if (s->cover == PN_PG_AOD) s->cover = PN_PG_NONE;
    bool home = user && !s->cover && !(STAY >> top(s)->page & 1);
    if (home) { root(c, s); s->sheet = PN_SHEET_MIN; }
    show(c, s, PN_TR_WAKE);
    if (home && V(c)->ov) set_ov(c, s, PN_OV_NONE);
}

void pn_nav_dark(pn_core_t *c, bool aod)
{
    nav_t *s = S(c);
    pn_timer_stop(c, &s->t_dark);
    bool swap = aod != (s->cover == PN_PG_AOD);
    s->cover = aod ? PN_PG_AOD : PN_PG_NONE;
    if (swap) show(c, s, aod ? PN_TR_FADE : PN_TR_NONE);
    if (V(c)->ov) set_ov(c, s, PN_OV_NONE);
}

/* ==================== 手势的默认去处 ==================== */

/* 点一下、按一下总要有手感：办事的人自己振过就不再添 */
static void settle_fx(pn_core_t *c, uint32_t was, bool taken) { if (pn_fx_count(c) == was) pn_fx(c, taken ? PN_HAP_TICK : PN_HAP_EDGE); }

void pn_nav_ok(pn_core_t *c)
{
    uint32_t was = pn_fx_count(c);
    bool taken = pn_dispatch_key(c, PN_G_LEFT, 0);
    settle_fx(c, was, taken);
}

void pn_nav_back(pn_core_t *c)
{
    uint32_t was = pn_fx_count(c);
    bool taken = pn_dispatch_key(c, PN_G_RIGHT, 0) || pop(c, S(c));
    settle_fx(c, was, taken);
}

/* ==================== 首次引导 ==================== */

static cJSON *enc(pn_core_t *c, void *st)
{
    const nav_t *s = st;
    cJSON *j = cJSON_CreateObject();
    cJSON_AddBoolToObject(j, "done", s->done);
    cJSON_AddNumberToObject(j, "step", s->step);
    return j;
}

static void ob_go(pn_core_t *c, nav_t *s, int step, pn_trans_t tr)
{
    pn_timer_stop(c, &s->t_step);
    s->step = (uint8_t)step;
    s->learned = s->spoke = false;
    pn_store_dirty(c, STORE);
    root(c, s);
    arrive(c, s, tr);
}

static void ob_open(pn_core_t *c, void *arg)
{
    nav_t *s = arg;
    if (pn_page(c) == PN_PG_HOME && s->sheet == PN_SHEET_MIN) pn_sheet_set(c, PN_SHEET_MID);
}

static void ob_next(pn_core_t *c, void *arg)
{
    nav_t *s = arg;
    /* 他又对着 AI 键说上了，或者正问着要不要关机：翻页会把弹层冲掉。等它收了再走 */
    if (pn_ov(c)) { pn_timer_start(c, &s->t_step, OB_LEARNED_MS, ob_next, s); return; }
    if (s->step + 1 < OB_STEPS) { ob_go(c, s, s->step + 1, PN_TR_PUSH); return; }
    s->done = true;
    pn_store_dirty(c, STORE);
    pn_home(c, PN_SHEET_MIN);
    pn_timer_start(c, &s->t_open, OB_OPEN_MS, ob_open, s);
}

static void ob_learned(pn_core_t *c, nav_t *s)
{
    s->learned = true;
    pn_fx(c, PN_HAP_DONE);
    pn_touch_page(c, PN_PG_ONBOARD);
    pn_timer_start(c, &s->t_step, OB_LEARNED_MS, ob_next, s);
}

/* 说完一句、结果也看过了（弹层收掉）才算学会。弹层一直没出来也不能把人卡在这一步 */
static void ob_ai_over(pn_core_t *c, nav_t *s) { if (s->spoke && !s->learned) ob_learned(c, s); }
static void ob_ai_late(pn_core_t *c, void *arg) { if (pn_ov(c) != PN_OV_AI) ob_ai_over(c, arg); }

void pn_nav_spoke(pn_core_t *c, uint32_t ms)
{
    nav_t *s = S(c);
    if (pn_nav_step(c) != OB_AI || s->learned || ms < OB_SPOKE_MS) return;
    s->spoke = true;
    pn_timer_start(c, &s->t_step, OB_AI_WAIT_MS, ob_ai_late, s);
}

void pn_pair_done(pn_core_t *c)
{
    nav_t *s = S(c);
    if (!s->done && s->step <= OB_PAIR) ob_go(c, s, OB_AI, PN_TR_PUSH); else pn_home(c, PN_SHEET_MID);
}

static bool ob_key(pn_core_t *c, nav_t *s, pn_gesture_t g)
{
    switch (g) {
    case PN_G_LEFT:
        if (s->step == OB_HELLO || s->step == OB_READY || s->learned) ob_next(c, s); else pn_fx(c, PN_HAP_EDGE);
        return true;
    case PN_G_RIGHT:                                        /* 上一步。已经绑好了，不退回配对 */
        if (s->step >= OB_LEFT) ob_go(c, s, s->step - 1, PN_TR_POP); else pn_fx(c, PN_HAP_EDGE);
        return true;
    case PN_G_HOLD_LEFT:                                    /* 只有练左键那一步，keys 才会送来 */
        if (!s->learned) ob_learned(c, s);
        return true;
    default: return false;
    }
}

static void fill_onboard(const nav_t *s, pn_onboard_vm_t *v)
{
    static const struct { const char *title, *body, *tip, *btn; } T[OB_STEPS] = {
        [OB_HELLO] = { "你好，我是 PISEN 助理", "贴在手机背面的工作搭子。先把我和你的手机绑在一起。", "", "开始绑定" },
        [OB_PAIR]  = { "", "", "", "" },                    /* 这一步眼前是配对页 */
        [OB_AI]    = { "AI 键", "按住 = 叫 AI，边按边说\n松开就发出去", "现在按住 AI 键，说一句话试试", "" },
        [OB_LEFT]  = { "左键 ✓", "单按 = 确认（卡片上的白色按钮）\n按住到圆环转满 = 录音", "按住左键，等左下角的圆环转满再松开（只演示，不真开录）", "" },
        [OB_READY] = { "准备好了", "有事我会在主页说一句，左键 ✓ 就办。\n右键 × 是先放着、退一步。", "", "进入主页" },
    };
    v->step = s->step;
    v->learned = s->learned;
    v->can_skip = (s->step == OB_AI || s->step == OB_LEFT) && !s->learned;
    PN_COPY(v->title, T[s->step].title);
    PN_COPY(v->body, T[s->step].body);
    PN_COPY(v->tip, s->learned ? "学会了" : T[s->step].tip);
    PN_COPY(v->btn, s->learned ? "下一步" : T[s->step].btn);
}

/* ==================== 整屏提示 ==================== */

void pn_notice(pn_core_t *c, const pn_notice_t *n)
{
    nav_t *s = S(c);
    if (s->closing) return;
    s->note = (pn_notice_vm_t){ .icon = n->icon, .tone = n->tone, .main.on = true };
    PN_COPY(s->note.title, n->title);
    PN_COPY(s->note.body, n->body);
    PN_COPY(s->note.main.label, n->btn && n->btn[0] ? n->btn : "知道了");
    s->note_fn = n->fn; s->note_arg = n->arg;
    strip(s, PN_PG_NOTICE, true);
    pn_go(c, PN_PG_NOTICE, NULL);
    pn_wake(c, "notice");
}

void pn_notice_end(pn_core_t *c)
{
    nav_t *s = S(c);
    bool open = top(s)->page == PN_PG_NOTICE;
    if (strip(s, PN_PG_NOTICE, false) && open) show(c, s, PN_TR_FADE);          /* 上面要是还开着弹层，不动它 */
}

static bool note_key(pn_core_t *c, nav_t *s, pn_gesture_t g)
{
    if (g != PN_G_LEFT) return false;                       /* 右键照常：退一页就是关掉 */
    if (s->note_fn) s->note_fn(c, s->note_arg); else pn_notice_end(c);
    return true;
}

/* ==================== 开机、关机 ==================== */

static void boot_end(pn_core_t *c, void *arg)
{
    nav_t *s = arg;
    pn_led(c, "boot", PN_LED_LEFT, PN_LED_OFF);
    s->cover = PN_PG_NONE;
    show(c, s, PN_TR_FADE);
}

static void boot(pn_core_t *c, nav_t *s, pn_boot_why_t why)
{
    if (why == PN_BOOT_WAKE_DEEP) {                         /* 睡醒了接着睡：不亮屏、不放动画。要亮由叫醒它的那件事来亮 */
        s->cover = PN_PG_NONE;
        show(c, s, PN_TR_NONE);
        pn_scr_rest(c);
        return;
    }
    show(c, s, PN_TR_NONE);
    pn_led(c, "boot", PN_LED_LEFT, PN_LED_BREATH);
    if (why == PN_BOOT_POWER_ON) pn_fx(c, PN_HAP_LONG);     /* 是人按开的才振；自己重启的悄悄来 */
    pn_timer_start(c, &s->t_boot, BOOT_MS, boot_end, s);
    pn_scr_user(c);
}

static void quit(pn_core_t *c, nav_t *s)
{
    s->closing = true;
    pn_timer_stop(c, &s->t_boot); pn_timer_stop(c, &s->t_dark); pn_timer_stop(c, &s->t_step); pn_timer_stop(c, &s->t_open);
    if (V(c)->ov) set_ov(c, s, PN_OV_NONE);
    pn_led(c, "boot", PN_LED_LEFT, PN_LED_BREATH);          /* 「正在关机」那一页由 power 换上：存得快就不用先露一下 */
}

static void wipe(pn_core_t *c, nav_t *s)
{
    bool there = top(s)->page == PN_PG_PAIR;                /* bind 已经把「正在解绑」换上来了：接着显示，别重新淡入一遍 */
    pn_timer_stop(c, &s->t_step); pn_timer_stop(c, &s->t_open);
    s->learned = s->spoke = false;
    s->step = OB_PAIR;
    s->sheet = PN_SHEET_MIN;
    s->note = (pn_notice_vm_t){ 0 }; s->note_fn = NULL; s->note_arg = NULL;
    UX_BLANK(&pn_model(c)->notice);
    memset(s->st, 0, sizeof s->st);                         /* 页面参数里有记录、日程的编号 */
    s->n = 0;
    push(s, s->done ? PN_PG_PAIR : PN_PG_ONBOARD, NULL);
    if (!s->done) push(s, PN_PG_PAIR, NULL);
    if (there) stay(c, s); else arrive(c, s, PN_TR_FADE);
}

/* ==================== 触摸 ==================== */

static void tab(pn_core_t *c, nav_t *s, int32_t a)
{
    int at = menu_at(pn_page(c)), to;
    if (at < 0 || V(c)->ov || (pn_page(c) == PN_PG_HOME && s->sheet == PN_SHEET_MAX)) return;      /* 展开档没有菜单栏 */
    if (a >= TAB_DIRECT) { to = menu_at((pn_page_t)(a - TAB_DIRECT)); if (to < 0 || to == at) return; }
    else if (a == 1 || a == -1) to = at + a;
    else return;
    if (to < 0 || to >= (int)PN_ARRAY_LEN(MENU)) { pn_fx(c, PN_HAP_EDGE); return; }
    if (MENU[to] == PN_PG_HOME) root(c, s); else push(s, MENU[to], NULL);
    arrive(c, s, a >= TAB_DIRECT ? PN_TR_FADE : a > 0 ? PN_TR_PUSH : PN_TR_POP);
    pn_fx(c, PN_HAP_TICK);
}

static void go(pn_core_t *c, const pn_intent_t *in)
{
    if (in->a < 0 || in->a >= PN_PG_COUNT || NO_GO >> in->a & 1) { PN_LOGW(c, "触摸不能去 %d", (int)in->a); return; }
    if ((in->a == PN_PG_REC && !pn_rec_on(c)) || (in->a == PN_PG_CALL && !pn_call_on(c))) return;  /* 顶上的横条点晚了，已经结束了 */
    pn_go(c, (pn_page_t)in->a, in->s);
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in)
{
    nav_t *s = st;
    bool mine = !V(c)->ov && pn_page(c) == PN_PG_ONBOARD;
    switch (in->type) {
    case PN_IN_GO: if (!pn_nav_held(c)) go(c, in); return true;
    case PN_IN_HOME: if (!pn_nav_held(c)) pn_home(c, s->sheet); return true;
    case PN_IN_TAB: if (!pn_nav_held(c)) tab(c, s, in->a); return true;
    case PN_IN_SHEET:
        if (pn_page(c) != PN_PG_HOME || V(c)->ov || in->a < PN_SHEET_MIN || in->a > PN_SHEET_MAX || in->a == (int32_t)s->sheet) return true;
        pn_sheet_set(c, (pn_sheet_t)in->a);
        pn_fx(c, PN_HAP_SOFT);
        return true;
    case PN_IN_PRIMARY: pn_nav_ok(c); return true;
    case PN_IN_BACK: pn_nav_back(c); return true;
    case PN_IN_OV_CLOSE: if (V(c)->ov) pn_nav_back(c); return true;
    case PN_IN_SECONDARY:                                   /* 引导页右上角的「跳过」：只跳过这一步 */
        if (mine && (s->step == OB_AI || s->step == OB_LEFT)) ob_next(c, s);
        return mine;
    default: return false;
    }
}

/* ==================== 模块 ==================== */

static int init(pn_core_t *c, void *st)
{
    nav_t *s = st;
    cJSON *j = pn_store_read(c, STORE);
    bool bound = pn_bound(c);
    /* 文件坏了而手机已经绑着：当作走完了，别把用了很久的人拉回去重新学 */
    s->done = pn_cfg(c)->skip_onboard || pn_jb(j, "done", !j && bound);
    double step = pn_jn(j, "step", OB_HELLO);
    s->step = (uint8_t)PN_CLAMP(step, 0, OB_STEPS - 1);
    cJSON_Delete(j);
    if (bound && s->step < OB_AI) s->step = OB_AI;          /* 绑好了，还没点「下一步」就断电了 */
    if (!bound && s->step > OB_PAIR) s->step = OB_HELLO;
    s->cover = PN_PG_BOOT;
    root(c, s);
    pn_store_bind(c, STORE, enc, s);
    return 0;
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev) { if (ev->type == PN_EV_BOOT) boot(c, st, ev->u.boot.why); }

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    nav_t *s = st;
    switch (b->id) {
    /* 录完了、挂断了，压在下面的那一层不能再退回去。正开着的归它的主人换走 */
    case PN_BUS_REC: if (!b->n) strip(s, PN_PG_REC, true); break;
    case PN_BUS_CALL: if (!b->n) strip(s, PN_PG_CALL, true); break;
    case PN_BUS_BOUND: pn_store_dirty(c, STORE); break;     /* 上次清空把文件删了，重新绑好以后把「引导走完了」补上 */
    case PN_BUS_WIPE: wipe(c, s); break;
    case PN_BUS_POWER_OFF: quit(c, s); break;
    default: break;
    }
}

static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms)
{
    switch (pn_page(c)) {
    case PN_PG_ONBOARD: return ob_key(c, st, g);
    case PN_PG_NOTICE: return note_key(c, st, g);
    default: return true;                                   /* 开机动画、关机画面：什么都不认 */
    }
}

static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov)
{
    const nav_t *s = st;
    if (page == PN_PG_ONBOARD) fill_onboard(s, &m->onboard);
    else if (page == PN_PG_NOTICE) { uint32_t rev = m->notice.rev; m->notice = s->note; m->notice.rev = rev; }
}

const pn_module_t pn_mod_nav = {
    .name = "nav", .state_size = sizeof(nav_t), .pages = B(PN_PG_BOOT) | B(PN_PG_DOWN) | B(PN_PG_ONBOARD) | B(PN_PG_NOTICE),
    .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = fill,
};
