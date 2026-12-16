/* 字库够不够用：缺的字不出方框；我们自己写死的每一个字都要在字库里 */
#include "ui_kit.h"
#include <dirent.h>
#include <ft2build.h>
#include FT_FREETYPE_H

/* 一路退到了最后一级：那里不看是什么字，一律拿「〓」顶 */
static bool is_geta(const lv_font_t *f, uint32_t cp)
{
    lv_font_glyph_dsc_t g = { 0 };
    return lv_font_get_glyph_dsc(f, &g, cp, 0) && g.box_w && !g.resolved_font->fallback;
}

PN_TEST(missing_glyphs)
{
    begin();
    for (int t = 0; t < PN_T_COUNT; t++) {
        const lv_font_t *f = pn_font((pn_type_t)t);
        lv_font_glyph_dsc_t g = { 0 };
        CHECK(lv_font_get_glyph_dsc(f, &g, 0x20BB7, 0) && !g.is_placeholder && g.adv_w > 0);     /* 𠮷：人名里的扩展汉字 */
        CHECK(is_geta(f, 0x20BB7));
        CHECK(is_geta(f, 0xAC00));                                                              /* 韩文 */
        static const uint32_t GONE[] = { 0x1F600, 0xFE0F, 0x200D, 0x0007, 0xFEFF };
        for (size_t i = 0; i < PN_ARRAY_LEN(GONE); i++) {                                       /* 表情、控制符：不占地方 */
            memset(&g, 0, sizeof g);
            CHECK(lv_font_get_glyph_dsc(f, &g, GONE[i], 0) && !g.is_placeholder && g.adv_w == 0 && g.box_w == 0);
        }
        CHECK(!is_geta(f, u'星') && !is_geta(f, u'麟') && !is_geta(f, '8'));                     /* 粗体没有的字退到常规体 */
    }
    /* 真画一遍：没有字形的那条路也要走到底 */
    lv_obj_t *l = pn_label(lv_screen_active(), PN_T_MSG_B, PN_C_T1);
    pn_set(l, "\xF0\xA0\xAE\xB7野家 \xF0\x9F\x98\x80 한글 ok");
    stage_run(50);
    end();
}

/* 排版用的宽度是查表来的，得和 FreeType 真解出来的一模一样，不然断行和画出来的对不上。
 * 字体里的每一个字、用到的每一种字号都比；汉字全是一个字宽，隔几个抽一个 */
PN_TEST(widths)
{
    static const char *const FILES[] = { FONTS "/reg.otf", FONTS "/bold.otf", FONTS "/num.otf" };
    begin();
    FT_Library lib;
    REQUIRE(!FT_Init_FreeType(&lib));
    int n = 0;
    for (int t = 0; t < PN_T_COUNT; t++) {
        const lv_font_t *f = pn_font((pn_type_t)t);
        uint32_t px = (uint32_t)(uintptr_t)f->user_data >> 2, face = (uintptr_t)f->user_data & 3;      /* pn_font.c 里记的 */
        for (int lv = 0; lv < 2; lv++) {                       /* 先是它自己，再是它退到的常规体 */
            FT_Face a, own;
            REQUIRE(!FT_New_Face(lib, FILES[face], 0, &own));
            REQUIRE(!FT_New_Face(lib, FILES[lv ? PN_FACE_REG : face], 0, &a));
            FT_Set_Pixel_Sizes(a, 0, px);
            FT_UInt gi;
            for (FT_ULong c = FT_Get_First_Char(a, &gi); gi; c = FT_Get_Next_Char(a, c, &gi)) {
                if (c >= 0x3400 && c < 0xA000 && c % 13) continue;
                if (lv && FT_Get_Char_Index(own, c)) continue;
                REQUIRE(!FT_Load_Glyph(a, gi, FT_LOAD_COMPUTE_METRICS | FT_LOAD_NO_AUTOHINT));
                int want = (int)(a->glyph->advance.x >> 6), is = lv_font_get_glyph_width(f, c, 0);
                if (is != want) PN_FAIL_("U+%04lX 在 %u 像素下宽 %d，应为 %d", c, px, is, want);
                n++;
            }
            FT_Done_Face(a);
            FT_Done_Face(own);
        }
    }
    FT_Done_FreeType(lib);
    CHECK(n > 10000);
    end();
}

PN_TEST(extra_font)
{
    begin();
    go(PN_PG_HOME, PN_OV_NONE);
    CHECK(!pn_ui_set_extra_font(ui, "没有这个文件.ttf"));
    stage_run(50);
    CHECK(pn_ui_set_extra_font(ui, FONTS "/reg.otf"));
    go(PN_PG_AOD, PN_OV_NONE);
    go(PN_PG_HOME, PN_OV_NONE);
    CHECK(pn_ui_set_extra_font(ui, NULL));
    go(PN_PG_AOD, PN_OV_NONE);
    CHECK(pn_ui_set_extra_font(ui, FONTS "/reg.otf"));
    end();                                                     /* 带着它直接拆也不许出错 */
    begin();
    go(PN_PG_HOME, PN_OV_NONE);
    end();
}

/* ---------- 扫源码 ---------- */

static int s_files, s_bad;

/* json 整份看；C 只看引号里的，注释里什么字都可以写 */
static void scan(const char *path, bool json)
{
    FILE *fp = fopen(path, "rb");
    REQUIRE(fp);
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp);
    rewind(fp);
    char *s = calloc(1, (size_t)n + 4);
    CHECK_INT(fread(s, 1, (size_t)n, fp), n);
    fclose(fp);
    const lv_font_t *reg = pn_font(PN_T_MSG);                  /* 粗体没有的会退到它，所以看它就够 */
    enum { CODE, STR, LINE, BLOCK } st = json ? STR : CODE;
    for (char *p = s; *p; ) {
        if (!json) {
            if (st == CODE && p[0] == '/' && p[1] == '/') st = LINE;
            else if (st == CODE && p[0] == '/' && p[1] == '*') st = BLOCK;
            else if (st == LINE && *p == '\n') st = CODE;
            else if (st == BLOCK && p[0] == '*' && p[1] == '/') { st = CODE; p += 2; continue; }
            else if (st == CODE && *p == '\'') { for (p++; *p && *p != '\''; p++) if (*p == '\\') p++; if (*p) p++; continue; }
            else if (st == STR && *p == '\\') { p += 2; continue; }
            else if ((st == CODE || st == STR) && *p == '"') st = st == CODE ? STR : CODE;
        }
        uint8_t b = (uint8_t)*p;
        if (b < 0x80 || st != STR) { p++; continue; }
        int len = b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
        uint32_t cp = b & (0x7Fu >> len);
        for (int i = 1; i < len; i++) cp = cp << 6 | ((uint8_t)p[i] & 0x3F);
        lv_font_glyph_dsc_t g = { 0 };
        lv_font_get_glyph_dsc(reg, &g, cp, 0);
        if (g.adv_w == 0 || is_geta(reg, cp)) { printf("  字库里没有「%.*s」U+%04X：%s\n", len, p, cp, path); s_bad++; }
        p += len;
    }
    free(s);
    s_files++;
}

static void walk(const char *dir)
{
    DIR *d = opendir(dir);
    REQUIRE(d);
    for (struct dirent *e; (e = readdir(d)); ) {
        char p[512];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        size_t n = strlen(p);
        if (e->d_name[0] == '.') continue;
        if (e->d_type == DT_DIR) walk(p);
        else if (n > 2 && (!strcmp(p + n - 2, ".c") || !strcmp(p + n - 2, ".h"))) scan(p, false);
    }
    closedir(d);
}

PN_TEST(our_own_words)
{
    begin();
    walk("firmware/ui/src");
    walk("firmware/core/src");
    scan("protocol/selftest.json", true);
    CHECK(s_files > 40);
    CHECK_INT(s_bad, 0);       /* 有缺的：补进 ui/tools/gen_fonts.py 的 PUNCT，重新生成字体 */
    end();
}

PN_MAIN()
