/* 长列表：只建看得见的行，滚出去的行收回来接着用。
 * 行的位置按高度累加先算好，所以滚动条长度、跳转都准；内容区靠一个 1 像素的占位撑开 */
#include "../pn_widgets.h"
#include <string.h>

#define POOL 16    /* 一屏最多 640/44 ≈ 14 行，加上下各半行 */

typedef struct {
    const pn_vlist_ops_t *ops;
    void *u;
    int32_t *top;                          /* n+1 个：第 i 行顶端，物理像素；末尾是内容底 */
    int n, cap, gap;
    lv_obj_t *spacer;
    struct { lv_obj_t *o; int idx; uint8_t type; bool stale; } p[POOL];
    int32_t page;
    bool want_end, end_sent;
} vl_t;

static vl_t *of(lv_obj_t *list) { return lv_obj_get_user_data(list); }

static void sync(lv_obj_t *list)
{
    vl_t *v = of(list);
    int32_t y0 = lv_obj_get_scroll_y(list), y1 = y0 + lv_obj_get_style_height(list, 0);
    int a = 0;
    while (a < v->n && v->top[a + 1] - v->gap <= y0) a++;
    int b = a;
    while (b < v->n && v->top[b] < y1) b++;
    /* 先放走出界的 */
    for (int k = 0; k < POOL; k++) if (v->p[k].o && (v->p[k].idx < a || v->p[k].idx >= b)) { v->p[k].idx = -1; pn_show(v->p[k].o, false); }
    for (int i = a; i < b; i++) {
        uint8_t ty = v->ops->type ? v->ops->type(v->u, i) : 0;
        int hit = -1, idle = -1, empty = -1;
        for (int k = 0; k < POOL; k++) {
            if (!v->p[k].o) { if (empty < 0) empty = k; }
            else if (v->p[k].idx == i && v->p[k].type == ty) hit = k;
            else if (v->p[k].idx == i) { v->p[k].idx = -1; pn_show(v->p[k].o, false); }   /* 同一行换了样子，旧的收回去 */
            else if (v->p[k].idx < 0 && v->p[k].type == ty) idle = k;
        }
        if (hit >= 0 && !v->p[hit].stale) continue;
        int k = hit >= 0 ? hit : idle >= 0 ? idle : empty;
        if (k < 0) {                       /* 池子满了但没有同类的：拆一个不用的 */
            for (k = 0; k < POOL && v->p[k].idx >= 0; k++) { }
            if (k == POOL) return;
            lv_obj_delete(v->p[k].o);
            v->p[k].o = NULL;
        }
        if (!v->p[k].o) v->p[k].o = v->ops->make(list, ty, v->u);
        v->p[k].type = ty;
        v->p[k].idx = i;
        v->p[k].stale = false;
        v->ops->bind(v->p[k].o, i, v->u);
        lv_obj_set_y(v->p[k].o, v->top[i]);
        pn_show(v->p[k].o, true);
    }
    if (v->want_end && !v->end_sent && v->n && y0 > 0 && y1 > v->top[v->n] - DP(40)) {
        v->end_sent = true;
        pn_send(PN_IN_SCROLL_END, v->page, 0, NULL);
    }
}

static void on_event(lv_event_t *e)
{
    lv_obj_t *list = lv_event_get_current_target_obj(e);
    if (lv_event_get_code(e) == LV_EVENT_SCROLL) sync(list);
    else if (lv_event_get_code(e) == LV_EVENT_DELETE) { lv_free(of(list)->top); lv_free(of(list)); }
}

lv_obj_t *pn_vlist(lv_obj_t *parent, const pn_vlist_ops_t *ops, void *u, int gap)
{
    lv_obj_t *o = pn_box(parent);
    vl_t *v = lv_malloc_zeroed(sizeof *v);
    v->ops = ops;
    v->u = u;
    v->gap = DP(gap);
    lv_obj_set_user_data(o, v);
    lv_obj_set_scrollable(o, true);
    lv_obj_set_clickable(o, true);
    lv_obj_set_scroll_dir(o, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(o, LV_SCROLLBAR_MODE_OFF);
    v->spacer = pn_box(o);
    lv_obj_set_size(v->spacer, 1, 1);
    lv_obj_add_event_cb(o, on_event, LV_EVENT_ALL, NULL);
    return o;
}

void pn_vlist_set(lv_obj_t *list, int n, int head, int tail, bool keep)
{
    vl_t *v = of(list);
    if (n + 1 > v->cap) {
        lv_free(v->top);
        v->cap = n + 1;
        v->top = lv_malloc(sizeof(int32_t) * (size_t)v->cap);
    }
    v->n = n;
    v->top[0] = DP(head);
    for (int i = 0; i < n; i++) v->top[i + 1] = v->top[i] + DP(v->ops->height(v->u, i)) + v->gap;
    lv_obj_set_y(v->spacer, v->top[n] - (n ? v->gap : 0) + DP(tail) - 1);
    for (int k = 0; k < POOL; k++) v->p[k].stale = true;
    v->end_sent = false;
    /* 自己算最多能滚到哪：LVGL 看的是行现在摆在哪，而旧的行这时候还没挪走 */
    int32_t y = lv_obj_get_scroll_y(list), max = LV_MAX(0, v->top[n] - (n ? v->gap : 0) + DP(tail) - lv_obj_get_style_height(list, 0));
    if (!keep || y > max) lv_obj_scroll_to_y(list, keep ? max : 0, LV_ANIM_OFF);
    sync(list);
}

void pn_vlist_on_end(lv_obj_t *list, int32_t page) { of(list)->want_end = true; of(list)->page = page; }

int pn_vlist_alive(lv_obj_t *list)
{
    int n = 0;
    for (int k = 0; k < POOL; k++) n += of(list)->p[k].o != NULL;
    return n;
}

/* ---------- 通用行 ---------- */

static int rows_h(void *u, int i) { return pn_row_h(&((pn_rows_t *)u)->rows[i]); }
static lv_obj_t *rows_make(lv_obj_t *list, uint8_t type, void *u) { (void)type; (void)u; return pn_row(list); }
static void rows_bind(lv_obj_t *row, int i, void *u) { pn_rows_t *r = u; pn_row_set(row, &r->rows[i], r->tap); }
static const pn_vlist_ops_t ROWS = { .height = rows_h, .make = rows_make, .bind = rows_bind };

void pn_rows_make(pn_rows_t *r, lv_obj_t *parent, int y, int h, pn_intent_type_t tap)
{
    r->tap = tap;
    r->rows = NULL;
    r->list = pn_vlist(parent, &ROWS, r, PN_GAP);
    pn_at(r->list, PN_LIST_X, y, PN_ROW_W, h);
}

void pn_rows_set(pn_rows_t *r, const pn_row_vm_t *rows, int n, int tail, bool keep)
{
    r->rows = rows;
    pn_vlist_set(r->list, n, 0, tail, keep);
}
