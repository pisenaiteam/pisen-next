#include "pn_text.h"
#include <string.h>

/* 取一个字符，返回字节数；坏的或被截断的返回 0 */
static int u8_next(const char *s, uint32_t *cp)
{
    const uint8_t *p = (const uint8_t *)s;
    if (p[0] < 0x80) { *cp = p[0]; return p[0] ? 1 : 0; }
    int n = p[0] >= 0xF0 ? 4 : p[0] >= 0xE0 ? 3 : p[0] >= 0xC2 ? 2 : 0;
    if (!n) return 0;
    uint32_t c = p[0] & (0x7F >> n);
    for (int i = 1; i < n; i++) {
        if ((p[i] & 0xC0) != 0x80) return 0;
        c = c << 6 | (p[i] & 0x3F);
    }
    *cp = c;
    return n;
}

static bool in(uint32_t c, const uint16_t *set, size_t n)
{
    for (size_t i = 0; i < n; i++) if (set[i] == c) return true;
    return false;
}

/* 不许出现在行首 */
static bool no_start(uint32_t c)
{
    static const uint16_t S[] = { u'，', u'。', u'、', u'；', u'：', u'？', u'！', u'）', u'」', u'』', u'》', u'】', u'〉',
        u'〕', u'”', u'’', u'…', u'—', u'·', u'％', u'℃', u'°', u'～', u',', u'.', u';', u':', u'?', u'!', u')', u']', u'}', u'%', u'›' };
    return in(c, S, sizeof S / sizeof S[0]);
}

/* 不许留在行尾 */
static bool no_end(uint32_t c)
{
    static const uint16_t S[] = { u'（', u'「', u'『', u'《', u'【', u'〈', u'〔', u'“', u'‘', u'￥', u'¥', u'(', u'[', u'{', u'$', u'#', u'@' };
    return in(c, S, sizeof S / sizeof S[0]);
}

/* 英文、数字和它们中间的连接符：整串不拆 */
static bool wordy(uint32_t c)
{
    return c > 0x20 && c < 0x250 && c != u'·' && c != 0xA0;
}

static bool can_break(uint32_t p, uint32_t c)
{
    if (p == ' ') return c != ' ' && !no_start(c);
    if (no_start(c) || no_end(p) || c == ' ') return false;
    return !(wordy(p) && wordy(c));
}

#define DOTS "…"

pn_layout_t pn_text_layout(const char *s, int max_w, int max_lines, pn_adv_fn adv, void *u, char *out, size_t cap)
{
    pn_layout_t r = { 0 };
    size_t o = 0;
    const int dots_w = adv(u, 0x2026, 0);
    const char *line = s;
    out[0] = 0;
    while (*line && r.lines < max_lines) {
        bool last = r.lines == max_lines - 1;
        const char *p = line, *end = NULL, *next = NULL, *brk = NULL;   /* 这一行 [line, end)，下一行从 next 开始 */
        const char *fit = line;                                        /* 加上省略号还放得下的位置 */
        uint32_t prev = 0, c = 0;
        int w = 0, w_end = 0, w_brk = 0, w_fit = 0;
        while (1) {
            int n = u8_next(p, &c);
            if (!n) { end = p; next = p + strlen(p); w_end = w; break; }     /* 结束，或末尾半个字 */
            if (c == '\n') { end = p; next = p + 1; w_end = w; break; }
            if (c == '\r') { p += n; continue; }
            if (p > line && can_break(prev, c)) { brk = p; w_brk = w; }
            uint32_t nx = 0;
            u8_next(p + n, &nx);
            int a = adv(u, c, nx);
            /* 行尾的空格不占位置；一个字都没放下时硬放，免得死循环 */
            if (w + a > max_w && c != ' ' && p > line) {
                if (last) { end = NULL; break; }
                if (brk) { end = next = brk; w_end = w_brk; }
                else { end = next = p; w_end = w; }
                break;
            }
            w += a;
            p += n;
            prev = c;
            if (w + dots_w <= max_w) { fit = p; w_fit = w; }
        }
        if (last && (!end || *next)) {      /* 最后一行后面还有字：截到放得下省略号的地方 */
            end = end && w_end + dots_w <= max_w ? end : fit;
            if (end == fit) w_end = w_fit;
            r.cut = true;
            next = line + strlen(line);
        }
        size_t len = (size_t)(end - line);
        while (len && line[len - 1] == ' ') { len--; w_end -= adv(u, ' ', 0); }
        if (r.cut) while (len >= 3 && (!memcmp(line + len - 3, "，", 3) || !memcmp(line + len - 3, "、", 3) || !memcmp(line + len - 3, "。", 3)
                                       || !memcmp(line + len - 3, "；", 3) || !memcmp(line + len - 3, "：", 3))) { len -= 3; w_end -= adv(u, u'，', 0); }
        if (o + len + 5 > cap) { len = 0; next = line + strlen(line); }
        if (r.lines) out[o++] = '\n';
        for (size_t i = 0; i < len; i++) if (line[i] != '\r') out[o++] = line[i];
        if (r.cut) { memcpy(out + o, DOTS, 3); o += 3; w_end += dots_w; }
        out[o] = 0;
        r.lines++;
        if (w_end > r.width) r.width = w_end;
        line = next;
        while (*line == ' ') line++;
    }
    return r;
}

/* ---------- 标签 ---------- */

static int font_adv(void *u, uint32_t cp, uint32_t next) { return lv_font_get_glyph_width(u, cp, next); }

lv_obj_t *pn_label(lv_obj_t *parent, pn_type_t t, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_font(l, pn_font(t), 0);
    lv_obj_set_style_text_color(l, pn_c(color), 0);
    lv_label_set_text(l, "");
    return l;
}

void pn_color(lv_obj_t *label, uint32_t color)
{
    lv_color_t c = pn_c(color);
    if (!lv_color_eq(lv_obj_get_style_text_color(label, 0), c)) lv_obj_set_style_text_color(label, c, 0);
}

/* LVGL 改一次文字就整块重画，没变就别动 */
static void put(lv_obj_t *l, const char *s)
{
    if (strcmp(lv_label_get_text(l), s)) lv_label_set_text(l, s);
}

static char s_buf[1024];   /* 最长的正文 361 字节，最多再插几十个换行 */

void pn_set(lv_obj_t *label, const char *s)
{
    const lv_font_t *f = lv_obj_get_style_text_font(label, 0);
    pn_text_layout(s, INT32_MAX / 2, 1, font_adv, (void *)f, s_buf, sizeof s_buf);
    put(label, s_buf);
}

static int set_para(lv_obj_t *label, const char *s, int32_t w, int max_lines, bool fit)
{
    const lv_font_t *f = lv_obj_get_style_text_font(label, 0);
    pn_layout_t r = pn_text_layout(s, w, max_lines, font_adv, (void *)f, s_buf, sizeof s_buf);
    put(label, s_buf);
    lv_obj_set_size(label, fit ? r.width : w, r.lines * f->line_height);
    return r.lines;
}

int pn_set_w(lv_obj_t *label, const char *s, int32_t w, int max_lines) { return set_para(label, s, w, max_lines, false); }
int pn_set_fit(lv_obj_t *label, const char *s, int32_t max_w, int max_lines) { return set_para(label, s, max_w, max_lines, true); }

int32_t pn_text_w(pn_type_t t, const char *s)
{
    const lv_font_t *f = pn_font(t);
    return pn_text_layout(s, INT32_MAX / 2, 1, font_adv, (void *)f, s_buf, sizeof s_buf).width;
}

int32_t pn_label_h(lv_obj_t *label, int lines) { return lines * lv_font_get_line_height(lv_obj_get_style_text_font(label, 0)); }
