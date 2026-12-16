/*
 * 在 P4 的工具链和官方仿真器里把界面跑一遍。Mac 上看不出来的都在这里看：字库从闪存分区里读、内存全在 PSRAM、
 * FreeType 跑在图形库的两条线程里栈够不够、触摸经 plat_display 进来手势认不认得。场景就是截图工具那一套。
 *
 * 只给仿真器用，不许刷板子：没有电池，板级起动整段跳过了。
 */
#include "bsp.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_private/flash_mmap.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "plat_display.h"
#include "pn_ui_int.h"
#include "pn_ui_p4.h"
#include "scene.h"

/* ---------- 仿真器里没有电池，这几个换掉（CMakeLists.txt 里的 --wrap） ---------- */
int __wrap_bsp_rail(bsp_rail_t r, bool on) { (void)r; (void)on; return PN_OK; }
void __wrap_bsp_load(bsp_load_t what, int v) { (void)what; (void)v; }
void __wrap_bsp_caps_get(bl_caps_t *out) { *out = (bl_caps_t){ .screen_mw = 600, .bright_pct = 100, .screen_ok = true }; }
void __wrap_bsp_on_quiet(bsp_quiet_t what, void (*fn)(void *u), void *u) { (void)what; (void)fn; (void)u; }

static int s_bad;
static void check(bool ok, const char *what) { printf("[%s] %s\n", ok ? "过" : "不过", what); s_bad += !ok; }

/* ---------- 截图工具那边场景要用的几个函数，这里换成真的显示和触摸 ---------- */
static pn_ui_t *s_ui;
static pn_ui_cfg_t s_cfg;
static pn_model_t *s_m;
static const pn_scene_t *s_sc[128];
static int s_n;
static struct { int x0, y0, x1, y1; } s_fin;
static volatile struct { int n; pn_intent_t last; } s_got;

void pn_scenes_add(const pn_scene_t *s, int n) { for (int i = 0; i < n && s_n < 128; i++) s_sc[s_n++] = &s[i]; }
pn_model_t *shot_model(void) { return s_m; }
void shot_update(void)
{
    static uint32_t rev = 1u << 30;
    stage_bump(s_m, ++rev);
    pn_ui_update(s_ui, s_m);
}

/* 场景里的动作是拿着图形库的锁跑的，要等的时候得放开 */
void stage_run(int ms)
{
    plat_display_unlock();
    vTaskDelay(pdMS_TO_TICKS(ms));
    plat_display_lock(-1);
}
void stage_press(int x, int y) { s_fin.x0 = s_fin.x1 = x; s_fin.y0 = s_fin.y1 = y; }
void stage_move(int x, int y) { s_fin.x1 = x; s_fin.y1 = y; }
void stage_release(void)
{
    plat_display_tap(s_fin.x0 * 8 / 5, s_fin.y0 * 8 / 5, s_fin.x1 * 8 / 5, s_fin.y1 * 8 / 5, 160);
    stage_run(400);
}
void stage_tap(int x, int y) { stage_press(x, y); stage_release(); }

/* 触摸那一下不算，只记做了什么 */
static void on_intent(void *u, const pn_intent_t *in)
{
    (void)u;
    if (in->type == PN_IN_TOUCH) return;
    s_got.last = *in;
    s_got.n++;
}

/* ---------- 量 ---------- */
static size_t ram_in(void) { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }
static size_t ram_ps(void) { return heap_caps_get_free_size(MALLOC_CAP_SPIRAM); }

/* up = 给数据的时刻，seen = 从那一刻到第一帧画完：建控件、排版、画都在里面 */
static struct { int64_t t0, up; uint32_t n, seen, sum, max; } s_fr;
static void on_refr(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    if (lv_event_get_code(e) == LV_EVENT_REFR_START) { s_fr.t0 = now; return; }
    uint32_t us = (uint32_t)(now - s_fr.t0);
    if (us < 200) return;                        /* 没有东西要画的空转 */
    if (!s_fr.n++) s_fr.seen = (uint32_t)(now - s_fr.up);
    s_fr.sum += us;
    if (us > s_fr.max) s_fr.max = us;
}
static void report(const char *what)
{
    printf("%s：%u 帧，给数据到第一帧画完 %u us，一帧平均 %u us，最长 %u us\n", what, (unsigned)s_fr.n, (unsigned)s_fr.seen,
           (unsigned)(s_fr.n ? s_fr.sum / s_fr.n : 0), (unsigned)s_fr.max);
}

static void stacks(void)
{
    static const char *const T[] = { "lvgl", "swdraw" };
    for (int i = 0; i < 2; i++) {
        TaskHandle_t t = xTaskGetHandle(T[i]);
        printf("栈 %s 最少剩 %u\n", T[i], t ? (unsigned)uxTaskGetStackHighWaterMark(t) : 0);
    }
}

/* ---------- 倒画面：格式和 plat_display 的测试工程一样，用它的 shot2png.py 转 ---------- */
typedef struct { uint16_t last[PLAT_DISPLAY_W]; uint32_t crc; bool say; char out[PLAT_DISPLAY_W * 6 + 1]; } dump_t;
static bool dump_cb(void *u, uint16_t y, const uint16_t *px, uint16_t n)
{
    dump_t *d = u;
    d->crc = esp_rom_crc32_le(d->crc, (const uint8_t *)px, n * 2);
    if (!d->say) return true;
    if (y && !memcmp(d->last, px, sizeof d->last)) return puts("=") >= 0;
    memcpy(d->last, px, sizeof d->last);
    static const char H[] = "0123456789ABCDEF";
    char *o = d->out;
    for (int i = 0, k; i < n; i += k) {
        for (k = 1; i + k < n && k < 256 && px[i + k] == px[i]; k++) { }
        uint32_t v = (uint32_t)(k - 1) << 16 | px[i];
        for (int b = 20; b >= 0; b -= 4) *o++ = H[v >> b & 15];
    }
    *o = 0;
    return puts(d->out) >= 0;
}

/* 返回画面的校验值；name 非空就把画面倒出来 */
static uint32_t shot(const char *name)
{
    dump_t *d = heap_caps_calloc(1, sizeof *d, MALLOC_CAP_SPIRAM);
    if (!d) return 0;
    d->say = name != NULL;
    if (name) printf("SCENE %s\nSHOT %d %d\n", name, PLAT_DISPLAY_W, PLAT_DISPLAY_H);
    int r = plat_display_shot(dump_cb, d);
    if (name) printf("SHOT END %d %08lX\n", r, (unsigned long)d->crc);
    uint32_t crc = d->crc;
    heap_caps_free(d);
    return crc;
}

/* ---------- 跑 ---------- */
static void start(void)
{
    plat_display_lock(-1);
    s_ui = pn_ui_create(&s_cfg);
    plat_display_unlock();
}

static void stop(void)
{
    plat_display_lock(-1);
    pn_ui_destroy(s_ui);
    s_ui = NULL;
    plat_display_unlock();
}

/* 场景摆上去，等画面停稳。page = 连页面一起换，不然只换弹层；act = 要不要做场景自己的动作 */
static void show_(const pn_scene_t *sc, int ms, bool page, bool act)
{
    static uint32_t seq, s_page;
    plat_display_lock(-1);
    stage_model(s_m);
    sc->fill(s_m);
    s_m->nav.ov_seq = ++seq;
    if (page) s_page = seq;
    s_m->nav.page_seq = s_page;
    stage_bump(s_m, seq);
    memset(&s_fr, 0, sizeof s_fr);
    s_fr.up = esp_timer_get_time();
    pn_ui_update(s_ui, s_m);
    stage_run(ms);
    if (act && sc->act) { sc->act(); stage_run(1000); }        /* 动作里刚摆上去的东西也要等它画完 */
    plat_display_unlock();
}

static void show(const pn_scene_t *sc, int ms, bool act) { show_(sc, ms, true, act); }

static void clean(void)
{
    plat_display_lock(-1);
    lv_obj_clean(lv_layer_top());
    plat_display_unlock();
}

static const pn_scene_t *find(const char *name)
{
    for (int i = 0; i < s_n; i++) if (!strcmp(s_sc[i]->name, name)) return s_sc[i];
    printf("没有场景 %s\n", name);
    abort();
}

/* 往现在这一页上盖一张 40 行的列表，每行字都不一样 */
static void long_list(void)
{
    enum { N = 40 };
    static pn_rows_t list;
    pn_row_vm_t *r = heap_caps_calloc(N, sizeof *r, MALLOC_CAP_SPIRAM);
    for (int i = 0; i < N; i++) {
        r[i].kind = PN_ROW_NAV;
        r[i].icon = PN_IC_DOC;
        snprintf(r[i].title, sizeof r[i].title, "第 %d 次产品评审，说到交期和价格", i + 1);
        snprintf(r[i].sub, sizeof r[i].sub, "11月%d日 14:30 · %d 分钟", i % 30 + 1, 20 + i);
    }
    lv_obj_t *bg = pn_fill(pn_live_page()->root, PN_C_BG, 0);
    pn_at(bg, 0, 0, PN_W, PN_H);
    lv_obj_set_clickable(bg, true);
    pn_rows_make(&list, bg, 0, PN_H, PN_IN_REC_OPEN);
    pn_rows_set(&list, r, N, 24, false);
}

static void finger(const char *what, int x0, int y0, int x1, int y1, pn_intent_type_t type, int a)
{
    s_got.n = 0;
    plat_display_lock(-1);
    stage_press(x0, y0);
    stage_move(x1, y1);
    stage_release();
    plat_display_unlock();
    pn_intent_t in = s_got.last;
    bool ok = s_got.n == 1 && in.type == type && in.a == a;
    if (!ok) printf("  收到 %d 个，最后一个 类型 %d a=%d\n", s_got.n, in.type, (int)in.a);
    check(ok, what);
}

/* 切 n 次再全拆掉，返回还剩多少 PSRAM */
static size_t soak(int n)
{
    start();
    for (int k = 0; k < n; k++) {
        show(s_sc[k % s_n], k % 3 ? 60 : 500, false);
        clean();
    }
    stop();
    vTaskDelay(pdMS_TO_TICKS(100));
    return ram_ps();
}

void app_main(void)
{
    nvs_flash_init();
    size_t i0 = ram_in(), p0 = ram_ps();
    check(plat_display_init() == ESP_OK, "屏和图形库起来（无屏模式）");
    size_t i1 = ram_in(), p1 = ram_ps();
    printf("屏和图形库占：片内 %d，PSRAM %d\n", (int)(i0 - i1), (int)(p0 - p1));

    s_m = heap_caps_calloc(1, sizeof *s_m, MALLOC_CAP_SPIRAM);
    printf("模型 %u 字节\n", (unsigned)sizeof *s_m);
    p1 = ram_ps();
    plat_display_lock(-1);
    int64_t t = esp_timer_get_time();
    const char *dir = pn_ui_fonts_mount();
    printf("挂字库 %d us\n", (int)(esp_timer_get_time() - t));
    s_cfg = (pn_ui_cfg_t){ .disp = plat_display_get(), .intent = on_intent, .font_dir = dir };
    lv_display_add_event_cb(s_cfg.disp, on_refr, LV_EVENT_REFR_START, NULL);
    lv_display_add_event_cb(s_cfg.disp, on_refr, LV_EVENT_REFR_READY, NULL);
    plat_display_unlock();
    check(dir != NULL, "字库分区认得");
    t = esp_timer_get_time();
    start();
    printf("起界面 %d us\n", (int)(esp_timer_get_time() - t));
    check(s_ui != NULL, "界面起得来");
    if (!s_ui) goto out;
    printf("界面空着占：片内 %d，PSRAM %d\n", (int)(i1 - ram_in()), (int)(p1 - ram_ps()));
    check(!flash_mmap_remain(), "没有长期映射着的闪存（有的话每次写闪存都会停住两个核）");

    for (int i = 0; i < s_n; i++) {
        show(s_sc[i], 1600, true);
        report(s_sc[i]->name);
        shot(s_sc[i]->name);
        clean();
    }
    stacks();
    printf("界面用过一圈以后占：片内 %d，PSRAM %d\n", (int)(i1 - ram_in()), (int)(p1 - ram_ps()));

    /* 平时最常见的三种动，字形都已经画过一遍 */
    show(find("home_mid"), 1000, false);
    show_(find("card_ding"), 1000, false, false);
    report("量：主页上弹一张卡");
    show(find("home_idle"), 1000, false);
    report("量：换一页");
    show(find("frame_tab_records"), 1000, false);
    plat_display_lock(-1);
    long_list();
    stage_run(600);
    memset(&s_fr, 0, sizeof s_fr);
    s_fr.up = esp_timer_get_time();
    stage_press(240, 500);
    stage_move(240, 150);
    stage_release();
    stage_run(600);
    plat_display_unlock();
    report("量：滚列表");

    /* 触摸：从 plat_display 的假手指进来，和真触摸走同一条路 */
    show(find("home_mid"), 600, false);
    finger("点主钮", 120, 500, 120, 500, PN_IN_PRIMARY, 0);
    finger("拖面板到顶", 240, 420, 240, 180, PN_IN_SHEET, PN_SHEET_MAX);
    show(find("card_ding"), 600, false);
    finger("左缘右划返回", 6, 320, 200, 320, PN_IN_BACK, 0);

    /* 升级字库时界面照常：先抄进 PSRAM，再把分区整个擦掉，拆了重来画出来要一模一样 */
    const pn_scene_t *probe = find("parts_type");
    show(probe, 600, true);
    uint32_t want = shot(NULL);
    clean();
    stop();
    size_t before = ram_ps();
    t = esp_timer_get_time();
    check(pn_ui_fonts_pin(), "字库抄进 PSRAM");
    printf("抄字库 %d us，占 PSRAM %d\n", (int)(esp_timer_get_time() - t), (int)(before - ram_ps()));
    const esp_partition_t *pt = esp_partition_find_first(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, "assets");
    enum { HALF = 65536 };
    uint8_t *half = heap_caps_malloc(HALF, MALLOC_CAP_SPIRAM);
    esp_partition_read(pt, 0, half, HALF);
    check(esp_partition_erase_range(pt, 0, pt->size) == ESP_OK, "擦掉字库分区");
    start();
    show(probe, 600, true);
    check(shot(NULL) == want, "分区擦了，画面一个点都没变");
    clean();
    stop();

    /* 核心线程不拿图形库的锁也能灌：两个核上同时跑，最后停在最后给的那一份上 */
    start();
    show(probe, 600, true);
    clean();
    int64_t most = 0, sum = 0;
    for (int i = 0; i < 1500; i++) {
        stage_model(s_m);
        s_sc[i % 40]->fill(s_m);
        s_m->nav.page_seq = s_m->nav.ov_seq = 1u << 20 | i / 4;
        stage_bump(s_m, 1u << 20 | i);
        t = esp_timer_get_time();
        pn_ui_update(s_ui, s_m);
        t = esp_timer_get_time() - t;
        sum += t;
        if (t > most) most = t;
        if (i % 3 == 0) vTaskDelay(1);
    }
    printf("量：核心给一次数据平均 %d us，最久 %d us\n", (int)(sum / 1500), (int)most);
    show(probe, 1000, true);
    check(shot(NULL) == want, "不拿锁灌 1500 次数据，最后的画面是对的");
    clean();
    stop();

    size_t a = soak(2 * s_n), b = soak(200);
    printf("切 200 次：PSRAM 剩 %u → %u，相差 %d\n", (unsigned)a, (unsigned)b, (int)b - (int)a);
    check(b >= a, "连续切页不漏内存");
    stacks();

    /* 没烧字库的机器；升级字库写到一半断了电的机器：头是好的，后面还空着 */
    plat_display_lock(-1);
    check(pn_ui_fonts_mount() == NULL, "空分区认得出来");
    esp_partition_write(pt, 0, half, HALF);
    check(pn_ui_fonts_mount() == NULL, "写到一半的字库认得出来");
    s_cfg.font_dir = NULL;
    plat_display_unlock();
    start();
    check(s_ui == NULL, "没有字库时界面不起");
    vTaskDelay(pdMS_TO_TICKS(300));
    shot("no_font");
out:
    printf("UI-TEST-DONE 不过 %d 项\n", s_bad);
}
