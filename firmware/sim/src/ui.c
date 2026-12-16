/*
 * ui.c —— 真界面跑在一块内存屏上：画面、触摸、眼前的字。
 *
 * 图形库的钟用电脑的真时间，不跟着拨快走：动画照常放完，拨一小时也不会把一小时的动画帧全补上。
 */
#include "sim.h"
#include "pn_ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define W 768
#define H 1024
#define STRIP 50                                    /* 和 P4 一样按 50 行一条画，跨条的毛病才看得出来 */
#define STEP_MS 16                                  /* 触摸一步走这么久：界面画得慢时也不漏中间的点 */

static pthread_mutex_t s_lv = PTHREAD_MUTEX_INITIALIZER;            /* 界面锁 */
static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;            /* 下面这些 */
static pthread_cond_t s_cv = PTHREAD_COND_INITIALIZER;              /* 画面变了、手指抬起了、又画完一轮 */
static pthread_cond_t s_go = PTHREAD_COND_INITIALIZER;              /* 叫醒界面线程 */
static uint16_t s_fb[W * H];                                        /* 归界面锁 */
static pn_ui_t *s_ui;
static pthread_t s_th;
static uint32_t s_ver = 1, s_pass;
static pn_screen_t s_screen;
static bool s_kick, s_stop;
static struct { sim_pt_t p[256]; int n, at; int64_t t0; bool on, last, lost; } s_tp;

static uint32_t tick(void) { return (uint32_t)sim_real(); }
static void on_intent(void *u, const pn_intent_t *in) { (void)u; pn_ev_t ev = { .type = PN_EV_INTENT }; ev.u.intent = *in; sim_post(&ev); }

static void bump(void)
{
    pthread_mutex_lock(&s_mu);
    s_ver++;
    pthread_cond_broadcast(&s_cv);
    pthread_mutex_unlock(&s_mu);
}

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    static bool changed;
    const uint16_t *s = (const uint16_t *)px;
    size_t w = (size_t)lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++, s += w) {
        uint16_t *t = &s_fb[y * W + a->x1];
        if (memcmp(t, s, w * 2)) { memcpy(t, s, w * 2); changed = true; }
    }
    if (lv_display_flush_is_last(d) && changed) { changed = false; bump(); }
    lv_display_flush_ready(d);
}

/* ==================== 触摸 ==================== */

static void read_touch(lv_indev_t *i, lv_indev_data_t *d)
{
    static lv_point_t last;
    (void)i;
    pthread_mutex_lock(&s_mu);
    d->state = LV_INDEV_STATE_RELEASED;
    if (s_tp.n) {
        int64_t now = sim_real();
        const sim_pt_t *p = s_tp.p, *e = &s_tp.p[s_tp.n - 1];
        if (!s_tp.on) { s_tp.on = true; s_tp.t0 = now; s_tp.at = 0; }
        else if (s_tp.last) { s_tp.n = 0; pthread_cond_broadcast(&s_cv); }
        else s_tp.at += STEP_MS;
        if (s_tp.n) {
            if (s_tp.at >= e->t) { s_tp.at = e->t; s_tp.last = true; }
            while (p < e && p[1].t < s_tp.at) p++;
            const sim_pt_t *q = p < e ? p + 1 : p;
            int dt = q->t - p->t, k = dt > 0 ? s_tp.at - p->t : 0;
            if (dt <= 0) dt = 1;
            last = (lv_point_t){ p->x + (q->x - p->x) * k / dt, p->y + (q->y - p->y) * k / dt };
            d->state = LV_INDEV_STATE_PRESSED;
            d->continue_reading = !s_tp.last && s_tp.t0 + s_tp.at + STEP_MS <= now;
        }
    }
    d->point = last;
    pthread_mutex_unlock(&s_mu);
}

bool sim_ui_touch(const sim_pt_t *p, int n)
{
    sim_fmode_t m = sim_fault(SIM_P_TOUCH);
    if (n < 1 || n > (int)PN_ARRAY_LEN(s_tp.p) || m == SIM_F_DEAD || sim_flaky(SIM_P_TOUCH)) return false;
    int64_t end = sim_real() + p[n - 1].t + 10000;
    pthread_mutex_lock(&s_mu);
    while (s_tp.n && sim_real() < end) sim_cv_wait(&s_cv, &s_mu, 100);              /* 上一下还没抬手 */
    bool ok = !s_tp.n && s_screen != PN_SCR_OFF;                                     /* 熄屏时触摸芯片断着电 */
    if (ok) {
        for (int i = 0; i < n; i++) {
            s_tp.p[i] = p[i];
            if (m == SIM_F_NOISY) { s_tp.p[i].x += i % 2 ? 70 : -70; s_tp.p[i].y += 50; }
            if (m == SIM_F_SLOW) s_tp.p[i].t += sim_fault_ms(SIM_P_TOUCH);
        }
        s_tp.on = s_tp.last = false;
        s_tp.n = n;
        s_kick = true;
        pthread_cond_signal(&s_go);
        while (s_tp.n && sim_real() < end) sim_cv_wait(&s_cv, &s_mu, 100);
    }
    pthread_mutex_unlock(&s_mu);
    return ok;
}

/* ==================== 界面线程 ==================== */

static void *run(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&s_lv);
        uint32_t next = lv_timer_handler();
        pthread_mutex_unlock(&s_lv);
        pthread_mutex_lock(&s_mu);
        s_pass++;
        pthread_cond_broadcast(&s_cv);
        bool stop = s_stop;
        if (!stop && !s_kick) sim_cv_wait(&s_go, &s_mu, next < 2 ? 2 : next > 33 ? 33 : (int)next);
        s_kick = false;
        pthread_mutex_unlock(&s_mu);
        if (stop) return NULL;
    }
}

static void wake(void)
{
    pthread_mutex_lock(&s_mu);
    s_kick = true;
    pthread_cond_signal(&s_go);
    pthread_mutex_unlock(&s_mu);
}

bool sim_ui_start(void)
{
    static uint16_t strip[W * STRIP] __attribute__((aligned(64)));
    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(W, H);
    lv_display_set_buffers(d, strip, NULL, sizeof strip, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    lv_indev_t *in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(in, d);
    lv_indev_set_read_cb(in, read_touch);
    s_ui = pn_ui_create(&(pn_ui_cfg_t){ .disp = d, .intent = on_intent, .font_dir = SIM_FONT_DIR });
    if (!s_ui) return false;
    s_th = sim_thread("ui", run, NULL);
    return true;
}

void sim_ui_stop(void)
{
    pthread_mutex_lock(&s_mu);
    s_stop = true;
    pthread_mutex_unlock(&s_mu);
    wake();
    pthread_join(s_th, NULL);
    pn_ui_destroy(s_ui);
    s_ui = NULL;
}

void sim_ui_lock(void) { pthread_mutex_lock(&s_lv); }
void sim_ui_unlock(void) { pthread_mutex_unlock(&s_lv); }
void sim_ui_update(const pn_model_t *m) { pn_ui_update(s_ui, m); wake(); }

void sim_ui_screen(pn_screen_t mode)
{
    pthread_mutex_lock(&s_mu);
    bool change = (mode == PN_SCR_OFF) != (s_screen == PN_SCR_OFF);
    s_screen = mode;
    pthread_mutex_unlock(&s_mu);
    if (change) bump();
}

void sim_ui_settle(void)
{
    pthread_mutex_lock(&s_mu);
    uint32_t want = s_pass + 2;                                     /* 正在画的那一轮可能没赶上最新的模型 */
    for (int64_t end = sim_real() + 3000; (int32_t)(s_pass - want) < 0 && sim_real() < end; ) {
        s_kick = true;
        pthread_cond_signal(&s_go);
        sim_cv_wait(&s_cv, &s_mu, 50);
    }
    pthread_mutex_unlock(&s_mu);
}

/* ==================== 画面 ==================== */

static void chunk(uint8_t **o, const char *type, const uint8_t *d, uint32_t n)
{
    uint8_t *p = *o;
    uint32_t len = __builtin_bswap32(n);
    memcpy(p, &len, 4);
    memcpy(p + 4, type, 4);
    if (n) memcpy(p + 8, d, n);
    uint32_t crc = __builtin_bswap32((uint32_t)crc32(crc32(0, NULL, 0), p + 4, n + 4));
    memcpy(p + 8 + n, &crc, 4);
    *o = p + 12 + n;
}

/* 屏坏了的样子：dead 全黑，weak 很暗，noisy 有竖线 */
static void pixel(uint8_t *o, uint16_t c, int x, sim_fmode_t m)
{
    int r = (c >> 11) * 255 / 31, g = (c >> 5 & 63) * 255 / 63, b = (c & 31) * 255 / 31;
    if (m == SIM_F_WEAK) { r /= 4; g /= 4; b /= 4; }
    if (m == SIM_F_NOISY && x % 97 < 2) { r = 255; g = 0; b = 255; }
    o[0] = (uint8_t)r; o[1] = (uint8_t)g; o[2] = (uint8_t)b;
}

uint8_t *sim_ui_png(uint32_t since, int wait_ms, uint32_t *ver, size_t *n)
{
    pthread_mutex_lock(&s_mu);
    for (int64_t end = sim_real() + wait_ms; s_ver == since && sim_real() < end; ) sim_cv_wait(&s_cv, &s_mu, (int)(end - sim_real()) + 1);
    *ver = s_ver;
    sim_fmode_t m = sim_fault(SIM_P_PANEL);
    bool dark = s_screen == PN_SCR_OFF || m == SIM_F_DEAD;
    pthread_mutex_unlock(&s_mu);

    size_t raw_n = (size_t)H * (1 + W * 3);
    uint8_t *raw = calloc(1, raw_n);
    if (!dark) {
        uint16_t *fb = malloc(sizeof s_fb);
        pthread_mutex_lock(&s_lv);
        memcpy(fb, s_fb, sizeof s_fb);
        pthread_mutex_unlock(&s_lv);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) pixel(raw + (size_t)y * (1 + W * 3) + 1 + x * 3, fb[y * W + x], x, m);
        free(fb);
    }
    uLongf zn = compressBound(raw_n);
    uint8_t *z = malloc(zn), *out = malloc(zn + 100), *o = out;
    compress2(z, &zn, raw, raw_n, 1);
    free(raw);
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    static const uint8_t ihdr[13] = { 0, 0, W >> 8, W & 255, 0, 0, H >> 8, H & 255, 8, 2, 0, 0, 0 };
    memcpy(o, sig, 8);
    o += 8;
    chunk(&o, "IHDR", ihdr, sizeof ihdr);
    chunk(&o, "IDAT", z, (uint32_t)zn);
    chunk(&o, "IEND", NULL, 0);
    free(z);
    *n = (size_t)(o - out);
    return out;
}

int sim_ui_shot(void **buf, uint32_t *size, uint16_t *w, uint16_t *h)
{
    if (!(*buf = sim_alloc(NULL, sizeof s_fb))) return PN_E_NOMEM;
    sim_ui_settle();
    pthread_mutex_lock(&s_lv);
    memcpy(*buf, s_fb, sizeof s_fb);
    pthread_mutex_unlock(&s_lv);
    *size = sizeof s_fb; *w = W; *h = H;
    return PN_OK;
}

/* ==================== 眼前的字 ==================== */

typedef struct { lv_obj_t *o; lv_area_t a; bool solid; } node_t;
typedef struct { node_t *v; int n, cap; } list_t;
typedef struct {
    char *s;                                        /* 去掉排版加的换行 */
    lv_area_t box, ink;                             /* 看得见的那块；字本身占的那块（去掉行高里的空白） */
    int px, lines;
    bool tap, cut, out, tofu, covered;
    lv_obj_t *o, *hit;
    uint32_t icon;
} text_t;

static void gather(list_t *l, lv_obj_t *o)          /* 按画的先后，后面的盖住前面的 */
{
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    if (lv_obj_is_hidden(o) || lv_obj_get_style_opa_recursive(o, LV_PART_MAIN) < 26) return;
    if (lv_obj_area_is_visible(o, &a)) {
        if (l->n == l->cap) l->v = realloc(l->v, sizeof *l->v * (size_t)(l->cap = l->cap ? l->cap * 2 : 256));
        l->v[l->n++] = (node_t){ o, a, lv_obj_get_style_bg_opa(o, LV_PART_MAIN) >= 250 && lv_obj_get_style_opa_recursive(o, LV_PART_MAIN) >= 250 };
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) gather(l, lv_obj_get_child(o, (int32_t)i));
}

static bool under(const lv_obj_t *o, const lv_obj_t *top) { for (; o; o = lv_obj_get_parent(o)) if (o == top) return true; return false; }
static bool scrolls(const lv_obj_t *o) { for (; o; o = lv_obj_get_parent(o)) if (lv_obj_is_scrollable(o)) return true; return false; }

static uint32_t next_cp(const char **s)
{
    const uint8_t *p = (const uint8_t *)*s;
    int n = *p < 0x80 ? 1 : *p < 0xE0 ? 2 : *p < 0xF0 ? 3 : 4;
    uint32_t c = n == 1 ? *p : *p & (0x7F >> n);
    int i = 1;
    for (; i < n && (p[i] & 0xC0) == 0x80; i++) c = c << 6 | (p[i] & 0x3F);
    *s += i;
    return c;
}

static bool is_tofu(const lv_font_t *f, uint32_t c)
{
    lv_font_glyph_dsc_t g;
    if (c < 32) return false;
    if (!lv_font_get_glyph_dsc(f, &g, c, 0)) return true;
    const lv_font_t *r = g.resolved_font;            /* 界面的兜底字体排在最后，没有后备，也没有自己的释放函数 */
    return g.box_w && r && !r->fallback && !r->release_glyph && c != 0x3013;
}

static bool hit_label(text_t *t)                    /* 点这个字，手指碰到的是不是它自己或者它外面那层 */
{
    lv_obj_t *const layer[] = { lv_layer_sys(), lv_layer_top(), lv_screen_active() };
    lv_point_t p = { (t->box.x1 + t->box.x2) / 2, (t->box.y1 + t->box.y2) / 2 };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *h = lv_indev_search_obj(layer[i], &p);
        if (!h || (i < 2 && h == layer[i])) continue;
        t->hit = h;
        return under(t->o, h) && h != lv_screen_active();
    }
    return false;
}

static text_t *texts(int *count)                    /* 拿着界面锁 */
{
    list_t l = { 0 };
    gather(&l, lv_screen_active());
    gather(&l, lv_layer_top());
    gather(&l, lv_layer_sys());
    text_t *t = calloc((size_t)l.n + 1, sizeof *t);
    int n = 0;
    for (int i = 0; i < l.n; i++) {
        lv_obj_t *o = l.v[i].o;
        if (!lv_obj_check_type(o, &lv_label_class)) continue;
        const char *s = lv_label_get_text(o);
        if (!s || !*s || lv_obj_get_style_text_opa(o, LV_PART_MAIN) < 26) continue;
        text_t *x = &t[n++];
        const lv_font_t *f = lv_obj_get_style_text_font(o, LV_PART_MAIN);
        lv_point_t sz;
        lv_area_t c;
        x->o = o;
        x->box = l.v[i].a;
        x->s = calloc(1, strlen(s) + 1);
        x->lines = 1;
        for (const char *p = s; *p; ) {
            const char *q = p;
            uint32_t cp = next_cp(&p);
            if (cp == '\n') { x->lines++; continue; }
            if (cp >= 0xE000 && cp < 0xF000 && !*p && q == s) x->icon = cp - 0xE000;
            else x->tofu |= is_tofu(f, cp);
            strncat(x->s, q, (size_t)(p - q));
        }
        lv_text_get_size(&sz, s, f, lv_obj_get_style_text_letter_space(o, LV_PART_MAIN), lv_obj_get_style_text_line_space(o, LV_PART_MAIN), LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        lv_obj_get_content_coords(o, &c);
        int w = lv_area_get_width(&c), h = lv_area_get_height(&c), lh = lv_font_get_line_height(f), gap = lh / 5;
        lv_text_align_t al = lv_obj_get_style_text_align(o, LV_PART_MAIN);
        x->px = lh;
        x->cut = sz.x > w + 1 || sz.y > h + lh / 4;
        if (sz.x > w) sz.x = w;
        x->ink = c;
        if (al == LV_TEXT_ALIGN_CENTER) x->ink.x1 = c.x1 + (w - sz.x) / 2; else if (al == LV_TEXT_ALIGN_RIGHT) x->ink.x1 = c.x2 - sz.x + 1;
        x->ink.x2 = x->ink.x1 + sz.x - 1;
        x->ink.y1 = c.y1 + gap;
        x->ink.y2 = c.y1 + (sz.y < h ? sz.y : h) - gap;
        if (!scrolls(o)) {
            x->out = x->ink.x1 < 0 || x->ink.x2 >= W || x->ink.y1 < 0 || x->ink.y2 >= H;
            x->cut |= !x->out && (x->ink.x1 < x->box.x1 - 1 || x->ink.x2 > x->box.x2 + 1 || x->ink.y1 < x->box.y1 - 1 || x->ink.y2 > x->box.y2 + 1);
        }
        int mx = (x->box.x1 + x->box.x2) / 2, my = (x->box.y1 + x->box.y2) / 2;
        for (int j = i + 1; j < l.n && !x->covered; j++)
            x->covered = l.v[j].solid && mx >= l.v[j].a.x1 && mx <= l.v[j].a.x2 && my >= l.v[j].a.y1 && my <= l.v[j].a.y2 && !under(l.v[j].o, o);
        x->tap = !x->covered && hit_label(x);
    }
    free(l.v);
    *count = n;
    return t;
}

static void texts_free(text_t *t, int n) { for (int i = 0; i < n; i++) free(t[i].s); free(t); }

static void problem(cJSON *a, const char *kind, const text_t *t, const text_t *other)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "kind", kind);
    cJSON_AddStringToObject(o, "text", t->s);
    if (other) cJSON_AddStringToObject(o, "other", other->s);
    cJSON_AddItemToArray(a, o);
}

cJSON *sim_ui_texts(void)
{
    sim_ui_settle();
    cJSON *r = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(r, "texts"), *ic = cJSON_AddArrayToObject(r, "icons"), *bad = cJSON_AddArrayToObject(r, "problems");
    pthread_mutex_lock(&s_mu);
    bool off = s_screen == PN_SCR_OFF;
    pthread_mutex_unlock(&s_mu);
    if (off) return r;                                              /* 灭着：眼前什么都没有 */
    pthread_mutex_lock(&s_lv);
    int n;
    text_t *t = texts(&n);
    for (int i = 0; i < n; i++) {
        const text_t *x = &t[i];
        if (x->covered) continue;
        cJSON *o = cJSON_CreateObject();
        if (x->icon) cJSON_AddNumberToObject(o, "icon", x->icon); else cJSON_AddStringToObject(o, "text", x->s);
        cJSON_AddNumberToObject(o, "x", x->box.x1);
        cJSON_AddNumberToObject(o, "y", x->box.y1);
        cJSON_AddNumberToObject(o, "w", lv_area_get_width(&x->box));
        cJSON_AddNumberToObject(o, "h", lv_area_get_height(&x->box));
        cJSON_AddNumberToObject(o, "lines", x->lines);
        cJSON_AddNumberToObject(o, "line_h", x->px);
        cJSON_AddBoolToObject(o, "tap", x->tap);
        cJSON_AddItemToArray(x->icon ? ic : a, o);
        if (x->icon) continue;
        if (x->out) problem(bad, "out", x, NULL);
        if (x->cut) problem(bad, "cut", x, NULL);
        if (x->tofu) problem(bad, "tofu", x, NULL);
        for (int j = i + 1; j < n; j++) {
            const text_t *y = &t[j];
            if (y->covered || y->icon) continue;
            int w = LV_MIN(x->ink.x2, y->ink.x2) - LV_MAX(x->ink.x1, y->ink.x1), h = LV_MIN(x->ink.y2, y->ink.y2) - LV_MAX(x->ink.y1, y->ink.y1);
            if (w > 4 && h > 4) problem(bad, "overlap", x, y);
        }
    }
    texts_free(t, n);
    pthread_mutex_unlock(&s_lv);
    return r;
}

bool sim_ui_find(const char *text, int *x, int *y, cJSON **can_tap)
{
    sim_ui_settle();
    bool ok = false;
    cJSON *a = cJSON_CreateArray();
    pthread_mutex_lock(&s_lv);
    int n;
    text_t *t = texts(&n);
    for (int exact = 1; exact >= 0 && !ok; exact--)                 /* 先找一模一样的，再找包含它的 */
        for (int i = 0; i < n && !ok; i++) {
            if (!t[i].tap || t[i].icon || !(exact ? !strcmp(t[i].s, text) : strstr(t[i].s, text) != NULL)) continue;
            *x = (t[i].box.x1 + t[i].box.x2) / 2;
            *y = (t[i].box.y1 + t[i].box.y2) / 2;
            ok = true;
        }
    for (int i = 0; i < n && !ok; i++) if (t[i].tap && !t[i].icon) cJSON_AddItemToArray(a, cJSON_CreateString(t[i].s));
    texts_free(t, n);
    pthread_mutex_unlock(&s_lv);
    *can_tap = a;
    return ok;
}
