/* 断行：纯计算，字宽用假的——汉字 10，其它 5 */
#include "pn_test.h"
#include "pn_text.h"

static int adv(void *u, uint32_t c, uint32_t next) { return c < 0x2000 ? 5 : 10; }
static char out[2048];
static pn_layout_t L(const char *s, int w, int n) { return pn_text_layout(s, w, n, adv, NULL, out, sizeof out); }

PN_TEST(hanzi_wrap)
{
    pn_layout_t r = L("一二三四五六", 30, 3);
    CHECK_STR(out, "一二三\n四五六");
    CHECK_INT(r.lines, 2);
    CHECK_INT(r.width, 30);
    CHECK(!r.cut);
    CHECK_INT(L("", 30, 3).lines, 0);
    CHECK_STR(out, "");
    CHECK_INT(L("一二\n\n三", 30, 5).lines, 3);
    CHECK_STR(out, "一二\n\n三");
    L("一\r\n二", 30, 5);
    CHECK_STR(out, "一\n二");
}

PN_TEST(punctuation)
{
    L("一二三，四五", 30, 9);
    CHECK_STR(out, "一二\n三，四\n五");            /* 逗号不到行首，带着前一个字一起下来 */
    L("一二「三四」", 30, 9);
    CHECK_STR(out, "一二\n「三\n四」");            /* 开口引号不留在行尾，闭口的不单独起头 */
    L("去机场？」好", 40, 9);
    CHECK_STR(out, "去机\n场？」好");              /* 连着两个闭合标点 */
}

PN_TEST(words_and_numbers)
{
    L("现在14:25见", 40, 9);
    CHECK_STR(out, "现在\n14:25见");
    L("打车¥28.5到", 30, 9);
    CHECK_STR(out, "打车\n¥28.5\n到");
    L("还要 35 分钟", 40, 9);
    CHECK_STR(out, "还要 35\n分钟");               /* 空格可以断，断开后不留 */
    L("abcdefghijkl", 30, 9);
    CHECK_STR(out, "abcdef\nghijkl");              /* 一个词比整行还长：只好硬断 */
    L("一二三四", 3, 2);
    CHECK_STR(out, "一\n…");                       /* 窄到一个字都放不下也要往前走，不许死循环 */
}

PN_TEST(ellipsis)
{
    pn_layout_t r = L("一二三四五六七", 40, 1);
    CHECK_STR(out, "一二三…");
    CHECK(r.cut);
    CHECK_INT(r.width, 40);
    r = L("一二，三四五", 40, 1);
    CHECK_STR(out, "一二…");                       /* 省略号前面不留逗号 */
    CHECK_INT(r.width, 30);
    r = L("一二三四", 40, 1);
    CHECK_STR(out, "一二三四");                    /* 正好放下就不省略 */
    CHECK(!r.cut);
    L("一二三四五六七八九", 40, 2);
    CHECK_STR(out, "一二三四\n五六七…");
    L("一\n二\n三", 40, 2);
    CHECK_STR(out, "一\n二…");
    r = L("一二三四 ", 40, 1);
    CHECK_STR(out, "一二三四");
    CHECK(!r.cut);
    CHECK_INT(r.width, 40);                        /* 行尾空格不算宽度 */
}

/* 模型里的字段是按字节截断的，最后可能只剩半个汉字 */
PN_TEST(half_char)
{
    const char *s = "拜访星河智能 14:30，𠮷野家 ok";
    char cut[64];
    for (size_t n = 0; n <= strlen(s); n++) {
        memcpy(cut, s, n);
        cut[n] = 0;
        L(cut, 10000, 1);
        size_t m = strlen(out);
        CHECK(m <= n && !memcmp(out, s, m));
        CHECK(n - m < 4);
        CHECK((out[m ? m - 1 : 0] & 0xC0) != 0xC0);                          /* 不留半截的首字节 */
        if (m < n && s[m] != ' ') CHECK((s[m] & 0xC0) == 0xC0);              /* 丢掉的正好从一个字的开头算起 */
    }
    L("一\xff二", 100, 1);
    CHECK_STR(out, "一");
    L("一\xe4\xba", 100, 1);
    CHECK_STR(out, "一");
}

/* 随机拼一千段话，看规矩有没有被破坏 */
static const char *const PIECE[] = { "一", "二", "叫车", "会议", "，", "。", "「", "」", "（", "）", " ", "14:25", "¥28", "ok", "AI", "3.5", "？", "·" };

static int u8(const char *p, uint32_t *c)
{
    int n = (uint8_t)*p < 0x80 ? 1 : (uint8_t)*p < 0xE0 ? 2 : 3;
    *c = n == 1 ? (uint8_t)*p : n == 2 ? (*p & 0x1Fu) << 6 | (p[1] & 0x3F) : (*p & 0xFu) << 12 | (p[1] & 0x3Fu) << 6 | (p[2] & 0x3F);
    return n;
}

PN_TEST(random_text)
{
    srand(7);
    for (int round = 0; round < 1000; round++) {
        char s[400] = "";
        int prev = -1;
        for (int i = rand() % 40; i >= 0; i--) {
            int k = rand() % (int)(sizeof PIECE / sizeof *PIECE);
            /* 连着几个标点或几个词中间没有能断的地方，那种只能硬断，另外测过了 */
            if (prev >= 4 && k >= 4) k = rand() % 4;
            strcat(s, PIECE[k]);
            prev = k;
        }
        int w = 80 + rand() % 80, n = 1 + rand() % 6;
        pn_layout_t r = L(s, w, n);
        int lines = 0, widest = 0;
        for (const char *p = out; *p; ) {
            const char *e = strchr(p, '\n');
            if (!e) e = p + strlen(p);
            int lw = 0;
            uint32_t c, first = 0, last = 0;
            for (const char *q = p; q < e; ) { q += u8(q, &c); lw += adv(NULL, c, 0); last = c; if (!first) first = c; }
            CHECK(lw <= w);
            if (lw > widest) widest = lw;
            if (lines) CHECK(first != u'，' && first != u'。' && first != u'」' && first != u'）' && first != u'？' && first != u'·');
            if (*e) CHECK(last != u'「' && last != u'（' && last != ' ');
            lines++;
            p = *e ? e + 1 : e;
        }
        CHECK(r.lines <= n);
        CHECK_INT(r.lines, lines);
        CHECK_INT(r.width, widest);
        /* 去掉空格和换行，内容一个字不能少 */
        char a[400], b[2048];
        size_t na = 0, nb = 0;
        for (const char *p = s; *p; p++) if (*p != ' ') a[na++] = *p;
        for (const char *p = out; *p; p++) if (*p != ' ' && *p != '\n') b[nb++] = *p;
        if (r.cut) { CHECK(nb >= 3 && nb - 3 <= na && !memcmp(a, b, nb - 3)); }
        else CHECK(na == nb && !memcmp(a, b, na));
    }
}

PN_TEST(small_buffer)
{
    for (size_t cap = 6; cap < 40; cap++) {
        char *b = malloc(cap);              /* 放堆上，越界地址检查会报 */
        pn_text_layout("今天下午三点在星河智能开会，记得带上物料清单", 60, 5, adv, NULL, b, cap);
        CHECK(strlen(b) < cap);
        free(b);
    }
}

PN_MAIN()
