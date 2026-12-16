#include "pn_font.h"
#include "pn_adv.h"
#include <stdio.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

/* 汉字的墨迹中心在基线上方约 0.38 em，数字是字高 0.733 em 的一半。按它定基线，字才会落在行的正中间，
 * 不跟着字体自带的上下伸部走（思源黑体那套会让字偏低 0.06 em）。数值从 NotoSansCJKsc 的字形量出来 */
#define INK_CJK 380
#define INK_NUM 367

static const struct { uint8_t face, size; uint16_t lh; /* 行高，百分之一 em */ } T[PN_T_COUNT] = {
    [PN_T_CAP]     = { PN_FACE_REG, 18, 140 },  [PN_T_CAP_B]   = { PN_FACE_BOLD, 18, 140 },
    [PN_T_SUB]     = { PN_FACE_REG, 20, 130 },  [PN_T_SUB_B]   = { PN_FACE_BOLD, 20, 130 },
    [PN_T_SUB_P]   = { PN_FACE_REG, 20, 150 },
    [PN_T_BODY]    = { PN_FACE_REG, 22, 130 },  [PN_T_BODY_B]  = { PN_FACE_BOLD, 22, 130 },
    [PN_T_BODY_P]  = { PN_FACE_REG, 22, 145 },
    [PN_T_MSG]     = { PN_FACE_REG, 24, 135 },  [PN_T_MSG_B]   = { PN_FACE_BOLD, 24, 135 },
    [PN_T_T3]      = { PN_FACE_REG, 28, 124 },  [PN_T_T3_B]    = { PN_FACE_BOLD, 28, 124 },
    [PN_T_T2_B]    = { PN_FACE_BOLD, 30, 128 },
    [PN_T_T1_B]    = { PN_FACE_BOLD, 38, 124 },
    [PN_T_NUM_M]   = { PN_FACE_NUM, 56, 100 },
    [PN_T_NUM_78]  = { PN_FACE_NUM, 78, 100 },  [PN_T_NUM_96]  = { PN_FACE_NUM, 96, 100 },
    [PN_T_NUM_100] = { PN_FACE_NUM, 100, 100 }, [PN_T_NUM_124] = { PN_FACE_NUM, 124, 100 },
    [PN_T_NUM_XL]  = { PN_FACE_NUM, 150, 100 },
};
static const char *const FILES[PN_FACE_COUNT] = { "reg.otf", "bold.otf", "num.otf", "icon.ttf" };

/* 每个字号一组后备，同字号的各字样共用 */
typedef struct { uint16_t size; lv_font_t *reg, *icon, *extra; lv_font_t last; } tail_t;
#define MAX_TAIL 16
#define MAX_ICON 12
static char s_dir[96], s_extra[96];
static lv_font_t *s_type[PN_T_COUNT];
static tail_t s_tail[MAX_TAIL];
static int s_ntail;
static struct { uint16_t size; lv_font_t *f; } s_icon[MAX_ICON];
static int s_nicon;

/* ---------- 一个字多宽 ----------
 * 查表，不去解字形。FreeType 解一个思源黑体的字光一个函数就要 16 KB 栈（psintrp.c 的 cf2_interpT2CharString），
 * 图形库那条线程总共才 16 KB；而且排版要把每个字的宽度都问一遍，全解一遍换页就慢了。
 * 所以只有画图那条线程（栈 32 KB）才去碰字形，别的线程问的时候只给宽度。 */

static bool invisible(uint32_t c)
{
    return c < 0x20 || (c >= 0x7F && c < 0xA0) || (c >= 0x200B && c <= 0x200F) || (c >= 0x2028 && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F)
        || c == 0x20E3 || (c >= 0x2600 && c <= 0x27BF) || (c >= 0x2B00 && c <= 0x2BFF)
        || (c >= 0xE000 && c <= 0xF8FF) || (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF
        || (c >= 0x1F000 && c < 0x20000) || c >= 0x40000;      /* 中间那段是人名里会有的扩展汉字，按缺字画，不当表情丢掉 */
}

/* 千分之几个字宽。字库里没有的：表情不占位，别的画「〓」，占一格 */
static int units(pn_face_t face, uint32_t c)
{
    if (face == PN_FACE_ICON) return 1000;
    int a = 0, b = (int)(sizeof PN_ADV / sizeof PN_ADV[0]) - 1;
    while (a <= b) {
        int m = (a + b) / 2;
        if (PN_ADV[m][0] == c) return PN_ADV[m][1 + face];
        if (PN_ADV[m][0] < c) a = m + 1; else b = m - 1;
    }
    return invisible(c) ? 0 : 1000;
}

#ifdef ESP_PLATFORM
static bool drawing(void) { return !strcmp(pcTaskGetName(NULL), "swdraw"); }      /* 名字在 LVGL 的 lv_draw_sw.c */
#else
static bool drawing(void) { return true; }                                        /* 电脑上就一条线程 */
#endif

static bool (*s_ft_dsc)(const lv_font_t *f, lv_font_glyph_dsc_t *d, uint32_t c, uint32_t next);

static bool dsc(const lv_font_t *f, lv_font_glyph_dsc_t *d, uint32_t c, uint32_t next)
{
    uint32_t k = (uint32_t)(uintptr_t)f->user_data, px = k >> 2;
    /* 取整和 FreeType 一样（ftobjs.c 的 FT_PIX_ROUND），host_tests/ui/test_words.c 里逐个字比过 */
    int w = (int)(((uint32_t)units((pn_face_t)(k & 3), c) * px * 64 + 500) / 1000 + 32) >> 6;
    if (w && drawing()) {
        if (!s_ft_dsc(f, d, c, next)) return false;
        if (d->is_placeholder) return true;                    /* 这一套没有，图形库会去问后备的 */
    }
    d->adv_w = (uint16_t)w;
    return true;
}

static lv_font_t *open_face(pn_face_t face, const char *path, int px)
{
    lv_font_t *f = lv_freetype_font_create(path, LV_FREETYPE_FONT_RENDER_MODE_BITMAP, (uint32_t)px, LV_FREETYPE_FONT_STYLE_NORMAL);
    if (!f) return NULL;
    f->user_data = (void *)(uintptr_t)((uint32_t)px << 2 | face);
    s_ft_dsc = f->get_glyph_dsc;
    f->get_glyph_dsc = dsc;
    return f;
}

static lv_font_t *open_file(pn_face_t face, int px)
{
    char p[128];
    size_t n = strlen(s_dir);
    /* P4 上目录就是盘符「F:」，资源区按整个名字比对，多一个斜杠就找不到 */
    const char *sep = n && s_dir[n - 1] != ':' && s_dir[n - 1] != '/' ? "/" : "";
    snprintf(p, sizeof p, "%s%s%s", s_dir, sep, FILES[face]);
    return open_face(face, p, px);
}

/* ---------- 兜底字体：哪一套都没有的画「〓」 ---------- */

static bool last_dsc(const lv_font_t *f, lv_font_glyph_dsc_t *d, uint32_t c, uint32_t next)
{
    (void)c;
    const lv_font_t *reg = f->dsc;
    return reg->get_glyph_dsc(reg, d, 0x3013, next);
}

static const void *last_bitmap(lv_font_glyph_dsc_t *d, lv_draw_buf_t *buf)
{
    d->resolved_font = d->resolved_font->dsc;       /* 换成真正持有字形的那一套，释放时才找得到缓存 */
    return d->resolved_font->get_glyph_bitmap(d, buf);
}

/* ---------- 后备链 ---------- */

static void link_tail(tail_t *t)
{
    t->reg->fallback = t->icon;
    t->icon->fallback = t->extra ? t->extra : &t->last;
    if (t->extra) t->extra->fallback = &t->last;
}

static tail_t *tail(int px)
{
    for (int i = 0; i < s_ntail; i++) if (s_tail[i].size == px) return &s_tail[i];
    LV_ASSERT(s_ntail < MAX_TAIL);
    tail_t *t = &s_tail[s_ntail++];
    memset(t, 0, sizeof *t);
    t->size = (uint16_t)px;
    t->reg = open_file(PN_FACE_REG, px);
    t->icon = open_file(PN_FACE_ICON, px);
    if (s_extra[0]) t->extra = open_face(PN_FACE_REG, s_extra, px);
    t->last = *t->reg;
    t->last.dsc = t->reg;
    t->last.fallback = NULL;
    t->last.get_glyph_dsc = last_dsc;
    t->last.get_glyph_bitmap = last_bitmap;
    t->last.release_glyph = NULL;
    link_tail(t);
    return t;
}

bool pn_font_init(const char *dir)
{
    snprintf(s_dir, sizeof s_dir, "%s", dir);
    s_extra[0] = 0;
    /* 四个文件都试开一次：缺一个就整个不起，好过跑到某一页才发现没有图标 */
    for (int i = 0; i < PN_FACE_COUNT; i++) {
        lv_font_t *f = open_file(i, 32);
        if (!f) { LV_LOG_ERROR("字体打不开：%s%s", s_dir, FILES[i]); return false; }
        lv_freetype_font_delete(f);
    }
    return true;
}

const lv_font_t *pn_font(pn_type_t t)
{
    if (s_type[t]) return s_type[t];
    int px = DP(T[t].size), lh = px * T[t].lh / 100;
    lv_font_t *f = open_file(T[t].face, px);
    f->line_height = lh;
    f->base_line = lh / 2 - px * (T[t].face == PN_FACE_NUM ? INK_NUM : INK_CJK) / 1000;
    tail_t *b = tail(px);
    f->fallback = T[t].face == PN_FACE_REG ? b->icon : b->reg;
    s_type[t] = f;
    return f;
}

const lv_font_t *pn_icon_font(int size_lp)
{
    int px = DP(size_lp);
    for (int i = 0; i < s_nicon; i++) if (s_icon[i].size == px) return s_icon[i].f;
    LV_ASSERT(s_nicon < MAX_ICON);
    lv_font_t *f = open_file(PN_FACE_ICON, px);
    f->line_height = px;
    f->base_line = 0;
    s_icon[s_nicon].size = (uint16_t)px;
    s_icon[s_nicon++].f = f;
    return f;
}

int32_t pn_type_lh(pn_type_t t) { return DP(T[t].size) * T[t].lh / 100; }

bool pn_font_set_extra(const char *path)
{
    for (int i = 0; i < s_ntail; i++) {
        tail_t *t = &s_tail[i];
        lv_font_t *old = t->extra;
        t->extra = NULL;
        link_tail(t);
        lv_freetype_font_delete(old);
    }
    s_extra[0] = 0;
    if (!path) return true;
    lv_font_t *probe = open_face(PN_FACE_REG, path, 32);
    if (!probe) return false;
    snprintf(s_extra, sizeof s_extra, "%s", path);
    for (int i = 0; i < s_ntail; i++) {
        s_tail[i].extra = open_face(PN_FACE_REG, s_extra, s_tail[i].size);
        link_tail(&s_tail[i]);
    }
    lv_freetype_font_delete(probe);
    return true;
}

void pn_font_deinit(void)
{
    for (int i = 0; i < PN_T_COUNT; i++) { lv_freetype_font_delete(s_type[i]); s_type[i] = NULL; }
    for (int i = 0; i < s_nicon; i++) lv_freetype_font_delete(s_icon[i].f);
    for (int i = 0; i < s_ntail; i++) {
        lv_freetype_font_delete(s_tail[i].reg);
        lv_freetype_font_delete(s_tail[i].icon);
        lv_freetype_font_delete(s_tail[i].extra);
    }
    s_nicon = s_ntail = 0;
}
