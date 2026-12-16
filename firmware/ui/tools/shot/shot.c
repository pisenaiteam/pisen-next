/*
 * shot.c —— 截图工具：用 LVGL 的软件渲染把每个场景画成 768×1024 的 PNG。
 *   shot -f 字体目录 -o 输出目录 [名字前缀…]     截图，不写前缀就全截
 *   shot -f 字体目录 -l                          列出场景
 *   shot -f 字体目录 -n 200                      连续切 200 次页面和弹层，看内存有没有涨
 *   再加 -r 打开「减少动态效果」、-m 省内存模式、-v 打印发出的意图和每张用了多久
 */
#include "scene.h"
#include "src/libs/lodepng/lodepng.h"
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static pn_ui_t *s_ui;
static pn_ui_cfg_t s_cfg;
static pn_model_t s_m;
static const pn_scene_t *s_sc[512];
static int s_n;
static bool s_verbose;

void pn_scenes_add(const pn_scene_t *s, int n) { for (int i = 0; i < n && s_n < 512; i++) s_sc[s_n++] = &s[i]; }
pn_model_t *shot_model(void) { return &s_m; }
void shot_update(void)
{
    static uint32_t rev = 1u << 30;
    stage_bump(&s_m, ++rev);
    pn_ui_update(s_ui, &s_m);
}

static void on_intent(void *u, const pn_intent_t *in)
{
    (void)u;
    if (s_verbose) printf("  意图 %d a=%d b=%d s=%s\n", in->type, (int)in->a, (int)in->b, in->s);
}

static void start(void)
{
    s_ui = pn_ui_create(&s_cfg);
    if (!s_ui) { fprintf(stderr, "界面起不来，多半是字体目录不对：%s\n", s_cfg.font_dir); exit(1); }
}

static void show(const pn_scene_t *sc)
{
    static uint32_t seq;
    stage_model(&s_m);
    sc->fill(&s_m);
    seq++;
    s_m.nav.page_seq = s_m.nav.ov_seq = seq;
    stage_bump(&s_m, seq);
    pn_ui_update(s_ui, &s_m);
}

static void act(const pn_scene_t *sc) { if (sc->act) sc->act(); }

static void clean(void)
{
    stage_release();
    lv_obj_clean(lv_layer_top());            /* 组件总览是直接摆在顶层的 */
}

static void save(const char *dir, const char *name)
{
    char p[512];
    uint8_t *rgb = malloc(STAGE_W * STAGE_H * 3), *png = NULL;
    size_t n = 0;
    for (int i = 0; i < STAGE_W * STAGE_H; i++) {
        uint16_t c = stage_fb[i];
        rgb[i * 3] = (uint8_t)((c >> 11) * 255 / 31);
        rgb[i * 3 + 1] = (uint8_t)((c >> 5 & 63) * 255 / 63);
        rgb[i * 3 + 2] = (uint8_t)((c & 31) * 255 / 31);
    }
    snprintf(p, sizeof p, "%s/%s.png", dir, name);
    FILE *f = lodepng_encode24(&png, &n, rgb, STAGE_W, STAGE_H) ? NULL : fopen(p, "wb");
    if (!f) { fprintf(stderr, "写不了 %s\n", p); exit(1); }
    fwrite(png, 1, n, f);
    fclose(f);
    lv_free(png);
    free(rgb);
}

static double ms_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

/* 切 n 次。有的等动画走完，有的在动画半路就切走；每个场景隔一轮做一次自己的动作 */
static size_t spin(int n)
{
    start();
    for (int k = 0; k < n; k++) {
        const pn_scene_t *sc = s_sc[k % s_n];
        show(sc);
        stage_run(k % 3 ? 60 : 700);
        if ((k + k / s_n) % 2) { act(sc); clean(); }
    }
    pn_ui_destroy(s_ui);      /* 连界面带字形缓存都拆掉再量，剩下的就是漏的 */
    return stage_heap();
}

static int soak(int n)
{
    size_t a = spin(2 * s_n);  /* 先转两轮，LVGL 自己只涨一次的东西涨完再记账 */
    size_t b = spin(n);
    printf("切换 %d 次（%d 个场景轮着来）：开始 %zu 字节，结束 %zu 字节，相差 %+ld\n", n, s_n, a, b, (long)b - (long)a);
    return b > a;
}

int main(int argc, char **argv)
{
    const char *fonts = NULL, *out = ".";
    int c, nsoak = 0;
    bool list = false, still = false, low = false;
    while ((c = getopt(argc, argv, "f:o:ln:rvm")) != -1) {
        if (c == 'f') fonts = optarg;
        else if (c == 'o') out = optarg;
        else if (c == 'l') list = true;
        else if (c == 'n') nsoak = atoi(optarg);
        else if (c == 'r') still = true;
        else if (c == 'm') low = true;
        else if (c == 'v') s_verbose = true;
        else return 2;
    }
    if (list) { for (int i = 0; i < s_n; i++) puts(s_sc[i]->name); return 0; }
    if (!fonts) { fprintf(stderr, "要用 -f 给字体目录\n"); return 2; }
    setvbuf(stdout, NULL, _IONBF, 0);          /* 不然第一次 printf 会多占 4096，混进漏没漏的账里 */

    s_cfg = (pn_ui_cfg_t){ .disp = stage_init(), .intent = on_intent, .font_dir = fonts, .low_mem = low };
    size_t h0 = stage_heap();
    if (nsoak) return soak(nsoak);

    start();
    int done = 0;
    mkdir(out, 0755);
    for (int i = 0; i < s_n; i++) {
        bool want = optind >= argc;
        for (int k = optind; k < argc; k++) want |= !strncmp(s_sc[i]->name, argv[k], strlen(argv[k]));
        if (!want) continue;
        double t0 = ms_now();
        if (s_verbose) printf("%s\n", s_sc[i]->name);
        show(s_sc[i]);
        if (still) { s_m.sys.reduce_motion = true; shot_update(); }
        stage_run(1600);
        act(s_sc[i]);
        lv_refr_now(NULL);
        save(out, s_sc[i]->name);
        clean();
        stage_run(100);
        if (s_verbose) printf("  %.0f ms，堆 +%zu KB\n", ms_now() - t0, (stage_heap() - h0) / 1024);
        done++;
    }
    printf("%d 张 → %s\n", done, out);
    pn_ui_destroy(s_ui);
    lv_deinit();
    return !done;
}
