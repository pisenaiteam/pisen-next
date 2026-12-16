/*
 * pn_ui.c —— 界面框架：接模型、换页面和弹层、管每一页都有的东西。
 *
 * 线程：pn_ui_update 在核心线程里跑，只比对、抄数据，不用等图形库的锁（画面在动时那把锁一等就是一帧，
 * 弹卡时几十毫秒，核心还要管按键和录音）。建控件和改控件都在 apply() 里，由图形库自己的任务来取。
 * 两边之间是 s_mx，只在抄数据的那一下拿着。
 */
#include "pn_ui_int.h"
#include <pthread.h>
#include <string.h>

enum { D_NAV = 1, D_SYS = 2, D_HOLD = 4, D_VIEW = 8 };

typedef struct {
    const pn_view_def_t *def;      /* 模型现在要的那一页 */
    uint32_t seq;
    bool swap, fresh;              /* 要换一页；同一页有新数据 */
    uint8_t *in;                   /* 最近抄来的数据，按最大的那一页留的地方 */
    pn_view_t *live;               /* 屏上的那一页，只有图形库任务碰 */
} slot_t;

struct pn_ui {
    pn_ui_cfg_t cfg;
    lv_obj_t *scr, *prev, *pages, *ovs, *scrim;
    lv_timer_t *timer;
    struct { pn_sys_vm_t sys; pn_nav_vm_t nav; pn_hold_vm_t hold; } in;      /* 和 dirty 一样归 s_mx 管 */
    uint8_t dirty;
    slot_t pg, ov;
    pn_sys_vm_t sys;               /* 从这里往下只有图形库任务碰 */
    pn_nav_vm_t nav;
    pn_hold_vm_t hold;
    pn_tabbar_t tab;
    pn_banner_t ban;
    pn_holdfx_t hfx;
};
static pn_ui_t *U;
static pthread_mutex_t s_mx = PTHREAD_MUTEX_INITIALIZER;

const pn_sys_vm_t *pn_sys(void) { return &U->sys; }
const pn_nav_vm_t *pn_nav(void) { return &U->nav; }
bool pn_low_mem(void) { return U->cfg.low_mem; }
bool pn_motion(void) { return U && !U->sys.reduce_motion; }
pn_view_t *pn_live_page(void) { return U->pg.live; }
pn_view_t *pn_live_overlay(void) { return U->ov.live; }

void pn_send(pn_intent_type_t type, int32_t a, int32_t b, const char *s)
{
    pn_intent_t in = { .type = type, .a = a, .b = b };
    if (s) lv_strlcpy(in.s, s, sizeof in.s);
    U->cfg.intent(U->cfg.u, &in);
}

uint32_t pn_tone(uint8_t tone)
{
    static const uint32_t C[] = { PN_C_T1, PN_C_T2, PN_C_T3, PN_C_A, PN_C_OK, PN_C_AMB, PN_C_DANGER };
    return tone < PN_ARRAY_LEN(C) ? C[tone] : PN_C_T1;
}

/* ================= 核心线程这一侧 ================= */

/* 有新东西返回真。换得比画得快时，后来的直接盖掉还没建的，中间那几页就不建了 */
static bool pull(slot_t *s, const pn_view_def_t *def, uint32_t seq, const pn_model_t *m)
{
    const uint8_t *src = def ? (const uint8_t *)m + def->vm_off : NULL;
    if (def != s->def || seq != s->seq) { s->def = def; s->seq = seq; s->swap = true; }
    else if (!def || !def->vm_size || *(const uint32_t *)s->in == *(const uint32_t *)src) return false;    /* 每个 vm 第一个成员都是 rev */
    if (def) memcpy(s->in, src, def->vm_size);
    return s->fresh = true;
}

static bool copy(void *dst, const void *src, size_t n)
{
    if (!memcmp(dst, src, n)) return false;
    memcpy(dst, src, n);
    return true;
}

void pn_ui_update(pn_ui_t *ui, const pn_model_t *m)
{
    if (!ui) return;
    pthread_mutex_lock(&s_mx);
    if (copy(&ui->in.nav, &m->nav, sizeof m->nav)) ui->dirty |= D_NAV;
    if (copy(&ui->in.hold, &m->hold, sizeof m->hold)) ui->dirty |= D_HOLD;
    if (copy(&ui->in.sys, &m->sys, sizeof m->sys)) ui->dirty |= D_SYS;
    if (pull(&ui->pg, pn_page_def(m->nav.page), m->nav.page_seq, m)) ui->dirty |= D_VIEW;
    if (pull(&ui->ov, pn_overlay_def(m->nav.ov), m->nav.ov_seq, m)) ui->dirty |= D_VIEW;
    bool go = ui->dirty;
    pthread_mutex_unlock(&s_mx);
    /* 图形库里只有这一个敢不拿锁就调：它只是把这只表拨到点（写两个 32 位的数），让图形库任务下一轮就来取。
     * 正好撞上那边在跑这只表也丢不了：数据在这之前已经放好，它跑起来先取数据 */
    if (go) lv_timer_ready(ui->timer);
}

/* ================= 图形库任务这一侧 ================= */

static void view_free(pn_view_t *v)
{
    if (!v) return;
    if (v->def->destroy) v->def->destroy(v);
    lv_obj_delete(v->root);
    lv_free(v);
}

/* 视图、数据副本、页面状态一次分配 */
static pn_view_t *view_new(const pn_view_def_t *def, const void *vm)
{
    const size_t a = (sizeof(pn_view_t) + 7) & ~(size_t)7, b = (def->vm_size + 7u) & ~7u;
    pn_view_t *v = lv_malloc_zeroed(a + b + def->st_size);
    LV_ASSERT_MALLOC(v);
    v->def = def;
    v->vm = (uint8_t *)v + a;
    v->st = (uint8_t *)v + a + b;
    memcpy((uint8_t *)v + a, vm, def->vm_size);
    return v;
}

/* 取走暂存区里的数据。要换页返回真，next = 新的那一页（还没建，空 = 只是收起来） */
static bool take(slot_t *s, pn_view_t **next)
{
    bool swap = s->swap;
    if (swap) *next = s->def ? view_new(s->def, s->in) : NULL;
    else if (s->fresh) {
        memcpy((void *)s->live->vm, s->in, s->def->vm_size);
        s->live->why |= PN_WHY_VM;
    }
    s->swap = s->fresh = false;
    return swap;
}

static void page_enter(lv_obj_t *root, pn_trans_t t)
{
    /* 缩放要整屏开一层画布，P4 上一帧要拷 1.5 MB，所以「从 0.9 放大」「缩到 0.98」都只留位移和淡入 */
    switch (t) {
    case PN_TR_PUSH: pn_enter(root, 40, 0, PN_MS_PUSH, 0); break;
    case PN_TR_POP:  pn_enter(root, -34, 0, PN_MS_POP, 0); break;
    case PN_TR_UP:   pn_enter(root, 0, 46, PN_MS_UP, 0); break;
    case PN_TR_ZOOM: pn_enter(root, 0, 14, PN_MS_ZOOM, 0); break;
    case PN_TR_FADE: pn_enter(root, 0, 0, PN_MS_FADE, 0); break;
    case PN_TR_WAKE: pn_enter(root, 0, 0, PN_MS_WAKE, 0); break;
    case PN_TR_NONE: break;
    }
}

static void swap_in(slot_t *s, pn_view_t *v, lv_obj_t *host, bool page)
{
    view_free(s->live);
    s->live = v;
    if (!v) return;
    v->root = pn_box(host);          /* 页面也不画底色：屏幕本身就是黑的，再画一层，淡入时每帧都要整屏混合一遍黑和黑 */
    pn_at(v->root, 0, 0, PN_W, PN_H);
    v->def->create(v);
    v->def->update(v, PN_WHY_FIRST | PN_WHY_VM | PN_WHY_SYS);
    if (page) page_enter(v->root, U->nav.trans);
    else if (!(v->def->flags & PN_VF_STILL)) {
        /* 根上只有一张卡就只动这张卡：动根的话每一帧都要重画整屏，连遮罩带底下的页面 */
        lv_obj_t *o = lv_obj_get_child_count(v->root) == 1 ? lv_obj_get_child(v->root, 0) : v->root;
        pn_enter(o, 0, 46, PN_MS_UP, 0);
    }
}

static void scrim_exec(void *o, int32_t v)
{
    lv_obj_set_style_bg_opa(o, (lv_opa_t)v, 0);
    pn_show(o, v > 0);
    pn_show(U->pages, v < 255);       /* 后面全黑时底页不用画 */
}

static void scrim_to(int opa)
{
    int from = lv_obj_is_hidden(U->scrim) ? 0 : lv_obj_get_style_bg_opa(U->scrim, 0);
    lv_anim_delete(U->scrim, scrim_exec);
    if (from == opa || !pn_motion() || opa == 255) { scrim_exec(U->scrim, opa); return; }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, U->scrim);
    lv_anim_set_exec_cb(&a, scrim_exec);
    lv_anim_set_values(&a, from, opa);
    lv_anim_set_duration(&a, PN_MS_SCRIM);
    lv_anim_start(&a);
}

void pn_tabbar_shift(int permille)
{
    lv_obj_set_style_translate_y(U->tab.box, DP(110) * permille / 1000, 0);
    lv_obj_set_style_opa(U->tab.box, (lv_opa_t)LV_CLAMP(0, 255 - 357 * permille / 1000, 255), 0);
    pn_show(U->tab.box, permille < 714 && U->pg.live && (U->pg.live->def->flags & PN_VF_TABBAR));
}

static void apply(lv_timer_t *t)
{
    (void)t;
    pn_view_t *npg, *nov;
    pn_touch_attach(U->cfg.disp);              /* 触摸屏可能比界面晚起来 */
    pthread_mutex_lock(&s_mx);
    uint8_t d = U->dirty;
    U->dirty = 0;
    if (d & D_SYS) U->sys = U->in.sys;
    if (d & D_NAV) U->nav = U->in.nav;
    if (d & D_HOLD) U->hold = U->in.hold;
    bool sw_pg = take(&U->pg, &npg), sw_ov = take(&U->ov, &nov);
    pthread_mutex_unlock(&s_mx);
    if (!d) return;

    if (sw_pg) {
        pn_tabbar_shift(0);
        swap_in(&U->pg, npg, U->pages, true);
        pn_touch_swapped(true);
    }
    if (sw_ov) {
        swap_in(&U->ov, nov, U->ovs, false);
        pn_touch_swapped(false);
        /* 卡片正好弹在手指底下时，别让那一下点中它 */
        if (U->ov.live) pn_touch_guard(250);
    }
    slot_t *s[2] = { &U->pg, &U->ov };
    for (int i = 0; i < 2; i++) {
        pn_view_t *v = s[i]->live;
        if (!v || (i ? sw_ov : sw_pg)) continue;
        uint32_t why = v->why | (d & D_SYS ? PN_WHY_SYS : 0);
        v->why = 0;
        if (why) v->def->update(v, why);
    }

    const pn_view_t *pg = U->pg.live, *ov = U->ov.live;
    uint16_t f = pg ? pg->def->flags : 0;
    if (sw_pg || (d & (D_SYS | D_NAV))) {
        bool tabs = f & PN_VF_TABBAR;
        if (tabs || sw_pg) pn_show(U->tab.box, tabs && lv_obj_get_style_opa(U->tab.box, 0) > 0);
        if (tabs) pn_tabbar_set(&U->tab, U->nav.page, U->sys.inbox_n, (f & PN_VF_FADE) != 0);
        else pn_show(U->tab.fade, false);
        pn_banner_set(&U->ban, &U->sys, (f & PN_VF_BANNER) && !ov);
    }
    if (sw_ov || (d & D_NAV)) {
        int o = !ov ? 0 : U->nav.dark_under ? 255 : ov->def->flags & PN_VF_AI_SCRIM ? PN_OPA_SCRIM_AI
              : ov->def->flags & PN_VF_S_SCRIM ? PN_OPA_SCRIM_S : PN_OPA_SCRIM;
        scrim_to(o);
        pn_banner_set(&U->ban, &U->sys, (f & PN_VF_BANNER) && !ov);
    }
    if (d & D_HOLD) pn_holdfx_set(&U->hfx, &U->hold);
}

/* ================= 建、拆 ================= */

/* 字库没烧，或者升级时写到一半断了电：界面起不来，至少说一句怎么办。只剩 LVGL 自带的英文，14 像素太小，放大三倍 */
static void say_no_font(lv_display_t *d)
{
    lv_obj_t *s = lv_display_get_screen_active(d);
    lv_obj_clean(s);
    lv_obj_set_style_bg_color(s, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_t *l = lv_label_create(s);
    lv_label_set_text(l, "Font data missing.\nUpdate this device again\nfrom the phone app.");
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_transform_scale(l, 3 * LV_SCALE_NONE, 0);
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
    lv_obj_center(l);
}

pn_ui_t *pn_ui_create(const pn_ui_cfg_t *cfg)
{
    if (U) return NULL;
    if (!cfg->font_dir || !pn_font_init(cfg->font_dir)) { say_no_font(cfg->disp); return NULL; }
    uint32_t pg = 0, ov = 0;
    for (int i = 0; i < PN_PG_COUNT; i++) if (pn_page_def((pn_page_t)i)) pg = LV_MAX(pg, pn_page_def((pn_page_t)i)->vm_size);
    for (int i = 0; i < PN_OV_COUNT; i++) if (pn_overlay_def((pn_overlay_t)i)) ov = LV_MAX(ov, pn_overlay_def((pn_overlay_t)i)->vm_size);
    pg = (pg + 7) & ~7u;
    U = lv_malloc_zeroed(sizeof *U + pg + ov);
    if (!U) return NULL;
    U->pg.in = (uint8_t *)(U + 1);
    U->ov.in = U->pg.in + pg;
    U->cfg = *cfg;
    U->cfg.font_dir = NULL;                       /* 路径已经抄进字体模块，这里不留别人的指针 */
    lv_display_set_theme(cfg->disp, NULL);        /* 样式全是自己给的，默认主题只会白占内存 */

    lv_display_t *was = lv_display_get_default(); /* 新屏幕总是建在默认显示器上 */
    lv_display_set_default(cfg->disp);
    U->prev = lv_screen_active();
    U->scr = lv_obj_create(NULL);
    lv_display_set_default(was);
    lv_obj_set_scrollable(U->scr, false);
    lv_obj_set_style_bg_opa(U->scr, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(U->scr, lv_color_black(), 0);

    /* 从下到上：页面 → 菜单栏 → 录音条 → 遮罩 → 弹层 → 按住圆环（调研 01 §1.1） */
    U->pages = pn_box(U->scr);
    pn_at(U->pages, 0, 0, PN_W, PN_H);
    pn_tabbar_make(&U->tab, U->scr);
    pn_show(U->tab.box, false);
    pn_show(U->tab.fade, false);
    pn_banner_make(&U->ban, U->scr);
    U->scrim = pn_fill(U->scr, PN_C_BLACK, 0);
    pn_at(U->scrim, 0, 0, PN_W, PN_H);
    pn_show(U->scrim, false);
    pn_on_tap(U->scrim, PN_IN_OV_CLOSE, 0, NULL);
    U->ovs = pn_box(U->scr);
    pn_at(U->ovs, 0, 0, PN_W, PN_H);
    pn_holdfx_make(&U->hfx, U->scr);

    U->timer = lv_timer_create(apply, 100, NULL);      /* 平时靠 pn_ui_update 拨它，自己到点只是去看触摸屏起来了没有 */
    lv_screen_load(U->scr);
    return U;
}

void pn_ui_destroy(pn_ui_t *ui)
{
    if (!ui) return;
    pn_touch_detach();
    lv_timer_delete(ui->timer);
    view_free(ui->pg.live);
    view_free(ui->ov.live);
    lv_screen_load(ui->prev);
    lv_obj_delete(ui->scr);
    pn_font_deinit();
    lv_free(ui);
    U = NULL;
}

bool pn_ui_set_extra_font(pn_ui_t *ui, const char *path)
{
    if (!ui) return false;
    if (ui->cfg.low_mem) path = NULL;
    bool ok = pn_font_set_extra(path);
    lv_obj_invalidate(ui->scr);
    return ok;
}
