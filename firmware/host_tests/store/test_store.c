#include "pn_test.h"
#include <errno.h>
#include <string.h>
#include "esp_err.h"
#include "http_url.h"
#include "jobs_book.h"
#include "ota_book.h"
#include "pn_types.h"
#include "sd_guard.h"
#include "store_err.h"
#include "store_path.h"

/* ---------- 路径 ---------- */

static char s_p[STORE_FULL_MAX];
static int sd(const char *p) { return store_path_join(s_p, "/sd", p, true); }
static int data(const char *p) { return store_path_join(s_p, "/data", p, false); }

PN_TEST(path_ok)
{
    CHECK_INT(sd("rec/202612/r261216-1430-7f3a/seg_0001.opus"), PN_OK); CHECK_STR(s_p, "/sd/rec/202612/r261216-1430-7f3a/seg_0001.opus");
    CHECK_INT(sd("//rec/"), PN_OK); CHECK_STR(s_p, "/sd/rec");
    CHECK_INT(sd(""), PN_OK); CHECK_STR(s_p, "/sd");
    CHECK_INT(sd("/"), PN_OK); CHECK_STR(s_p, "/sd");
    CHECK_INT(data("st/todo.json.tmp"), PN_OK); CHECK_STR(s_p, "/data/st/todo.json.tmp");
    CHECK_INT(data("待办/甲"), PN_OK); CHECK_STR(s_p, "/data/待办/甲");
    CHECK_INT(sd("a..b/.hid/..c"), PN_OK);             /* 名字里带点不算往上走 */
    CHECK_INT(data("a:b"), PN_OK);                     /* 只有 FAT 不许 */
}

PN_TEST(path_bad)
{
    static const char *const BAD[] = { "..", "../data/x", "rec/../../x", "rec/..", "a/./b", ".", "a//b", "a\\b", "a\nb", "a\x7F" };
    for (size_t i = 0; i < PN_ARRAY_LEN(BAD); i++) { CHECK_INT(sd(BAD[i]), PN_E_ARG); CHECK_INT(data(BAD[i]), PN_E_ARG); }
    static const char *const FAT[] = { "a:b", "a*", "a?", "\"a", "<a", "a>", "x/a|b" };
    for (size_t i = 0; i < PN_ARRAY_LEN(FAT); i++) CHECK_INT(sd(FAT[i]), PN_E_ARG);
}

PN_TEST(path_len)
{
    char l[400];
    memset(l, 'x', sizeof l);
    l[STORE_PATH_MAX] = 0; CHECK_INT(data(l), PN_OK); CHECK_INT(strlen(s_p), STORE_PATH_MAX + 6);
    l[STORE_PATH_MAX] = 'x'; l[STORE_PATH_MAX + 1] = 0; CHECK_INT(data(l), PN_E_TOOBIG);
}

/* ---------- 错误码 ---------- */

PN_TEST(err)
{
    CHECK_INT(store_err_errno(ENOENT), PN_E_NOTFOUND); CHECK_INT(store_err_errno(EEXIST), PN_E_EXIST); CHECK_INT(store_err_errno(ENOSPC), PN_E_NOSPACE);
    CHECK_INT(store_err_errno(EIO), PN_E_IO); CHECK_INT(store_err_errno(EACCES), PN_E_STATE); CHECK_INT(store_err_errno(ENFILE), PN_E_STATE);
    CHECK_INT(store_err_errno(ETIMEDOUT), PN_E_TIMEOUT); CHECK_INT(store_err_errno(0), PN_E_IO);    /* 没带原因的失败也得是失败 */
    CHECK_INT(store_err_esp(ESP_OK), PN_OK); CHECK_INT(store_err_esp(ESP_FAIL), PN_E_IO); CHECK_INT(store_err_esp(ESP_ERR_INVALID_CRC), PN_E_CRC);
    CHECK_INT(store_err_esp(ESP_ERR_NOT_FOUND), PN_E_NOTFOUND); CHECK_INT(store_err_esp(0x1503), PN_E_IO);
}

/* ---------- 写失败识别 ---------- */

static bool note(sd_guard_t *g, uint32_t op, uint32_t took, uint32_t r1, bool failed)
{
    const sd_txn_t t = { .opcode = op, .timeout_ms = op == 24 || op == 25 ? 5000 : 1000, .took_ms = took, .r1 = r1, .failed = failed };
    return sd_guard_note(g, &t);
}

PN_TEST(guard_good)
{
    sd_guard_t g = { 0 };
    CHECK(!note(&g, 25, 300, 0x900, false));                        /* 传输态、可以收数据 */
    for (int i = 0; i < 50; i++) CHECK(!note(&g, 13, 0, 0xE00, false));   /* 还在编程 */
    CHECK(!note(&g, 13, 0, 0x900, false));
    CHECK(sd_guard_ok(&g));
}

PN_TEST(guard_hidden_timeout)
{
    sd_guard_t g = { 0 };
    CHECK(note(&g, 25, 4999, 0x900, false)); CHECK(!sd_guard_ok(&g));
    g = (sd_guard_t){ 0 };
    CHECK(note(&g, 18, 1000, 0x900, false));                        /* 读也会这样 */
    CHECK(!note(&g, 25, 5000, 0, true));                            /* 驱动自己报了的，不算藏起来的 */
}

PN_TEST(guard_cmd25_lost)
{
    sd_guard_t g = { 0 };
    note(&g, 25, 3, 0, true);                                       /* CMD25 校验错 */
    note(&g, 13, 0, 0x900, false); note(&g, 55, 0, 0x920, false); note(&g, 22, 0, 0x900, false);   /* 之后一切正常 */
    CHECK(!sd_guard_ok(&g));
}

PN_TEST(guard_r1)
{
    static const int BIT[] = { 31, 30, 29, 26, 21, 20, 19 };
    for (size_t i = 0; i < PN_ARRAY_LEN(BIT); i++) {
        sd_guard_t g = { 0 };
        note(&g, 25, 3, 0x900, false); note(&g, 13, 0, 0x900 | 1u << BIT[i], false); note(&g, 13, 0, 0x900, false);   /* 读一次就清掉了，得记住 */
        CHECK(!sd_guard_ok(&g));
    }
    sd_guard_t g = { 0 };
    note(&g, 13, 0, 0x900 | 1u << 22 | 1u << 23, false);            /* 说的是上一条命令 */
    CHECK(sd_guard_ok(&g));
}

PN_TEST(guard_read)
{
    sd_guard_t g = { .rd = true };
    note(&g, 18, 3, 0x900 | 1u << 31, false); CHECK(sd_guard_ok(&g));      /* 读到盘尾会白报越界 */
    note(&g, 13, 0, 0x900 | 1u << 21, false); CHECK(!sd_guard_ok(&g));     /* 卡内纠错失败：读到的是坏数据 */
}

/* ---------- 线程记账 ---------- */

PN_TEST(jobs)
{
    jobs_book_t b = { 0 };
    CHECK(jobs_book_admit(&b, 2)); CHECK(jobs_book_admit(&b, 2)); CHECK(!jobs_book_admit(&b, 2));
    CHECK_INT(b.pending, 2); CHECK_INT(b.rejected, 1);
    jobs_book_start(&b, 100, 130); CHECK_INT(b.max_wait_ms, 30); CHECK_INT(b.busy_since, 130);
    CHECK(!jobs_book_admit(&b, 2));                                 /* 正在做的也占一格 */
    jobs_book_finish(&b, 180); CHECK_INT(b.max_run_ms, 50); CHECK_INT(b.busy_since, 0); CHECK_INT(b.pending, 1); CHECK_INT(b.done, 1);
    CHECK(jobs_book_admit(&b, 2));
    jobs_book_start(&b, 110, 181); CHECK_INT(b.max_wait_ms, 71);
    jobs_book_finish(&b, 182); CHECK_INT(b.max_run_ms, 50); CHECK_INT(b.max_pending, 2);
    jobs_book_start(&b, 0, 0); CHECK(b.busy_since != 0);            /* 开机第 0 毫秒也算在忙 */
}

/* ---------- 升级断点 ---------- */

enum { K64 = 65536, SZ = 300000, AT = 0xA20000 };

/* 照 plat_ota.c 的顺序写一段，擦过的记在 era 里，没擦就写会报出来 */
static bool feed(ota_book_t *b, ota_mark_t *nvs, uint8_t *era, uint32_t n)
{
    uint32_t k = ota_book_erase(b, n);
    CHECK_INT(k % K64, 0); CHECK_INT(b->erased % K64, 0);
    for (uint32_t i = b->erased / K64; i < (b->erased + k) / K64; i++) era[i] = 1;
    for (uint32_t i = b->got / K64; i <= (b->got + n - 1) / K64; i++) if (!era[i]) return false;
    if (ota_book_wrote(b, n)) *nvs = b->m;
    return true;
}

PN_TEST(ota_fresh)
{
    ota_book_t b = { 0 }; ota_mark_t nvs = { 0 }; uint8_t era[8] = { 0 };
    CHECK_INT(ota_book_begin(&b, &nvs, AT, SZ, 0), 0);
    while (b.got < SZ) { uint32_t n = SZ - b.got < 977 ? SZ - b.got : 977; REQUIRE(feed(&b, &nvs, era, n)); }
    CHECK_INT(era[4], 1); CHECK_INT(era[5], 0);                     /* 300000 占 5 块，不多擦 */
    CHECK_INT(nvs.done, 4 * K64); CHECK_INT(nvs.size, SZ); CHECK_INT(nvs.addr, AT);
}

PN_TEST(ota_link_drop)
{
    ota_book_t b = { 0 }; ota_mark_t nvs = { 0 }; uint8_t era[8] = { 0 };
    ota_book_begin(&b, &nvs, AT, SZ, 0);
    REQUIRE(feed(&b, &nvs, era, 100000));
    CHECK_INT(ota_book_begin(&b, &nvs, AT, SZ, 100000), 100000);     /* 原地接着写 */
    CHECK_INT(ota_book_erase(&b, 1), 0);                            /* 这一块擦过了，再擦就把前面写的擦没了 */
    CHECK_INT(ota_book_begin(&b, &nvs, AT, SZ, 999999), 100000);     /* 对方说得比实际多，以我们为准 */
    CHECK_INT(ota_book_begin(&b, &nvs, AT, SZ, 90000), K64);         /* 对方要退回去一点：退到块边界，那一块重新擦 */
    CHECK_INT(b.erased, K64); CHECK_INT(ota_book_erase(&b, 1), K64);
}

PN_TEST(ota_reboot)
{
    ota_book_t b = { 0 }; ota_mark_t nvs = { 0 }; uint8_t era[8] = { 0 };
    ota_book_begin(&b, &nvs, AT, SZ, 0);
    REQUIRE(feed(&b, &nvs, era, 200000));
    b = (ota_book_t){ 0 }; memset(era, 0, sizeof era);
    CHECK_INT(ota_book_begin(&b, &nvs, AT, SZ, 200000), 3 * K64);
    REQUIRE(feed(&b, &nvs, era, SZ - 3 * K64)); CHECK_INT(b.got, SZ);
    CHECK_INT(era[0] + era[1] + era[2], 0);                          /* 前三块没动过 */
}

PN_TEST(ota_mismatch)
{
    const ota_mark_t nvs = { AT, SZ, 2 * K64 };
    ota_book_t b = { 0 };
    CHECK_INT(ota_book_begin(&b, &nvs, AT, SZ + 1, 2 * K64), 0);     /* 大小变了，是另一个包 */
    b = (ota_book_t){ 0 }; CHECK_INT(ota_book_begin(&b, &nvs, AT + 0x500000, SZ, 2 * K64), 0);    /* 换了一个槽 */
    b = (ota_book_t){ 0 }; CHECK_INT(ota_book_begin(&b, &nvs, AT, SZ, 0), 0);    /* 要求从头来 */
    CHECK_INT(ota_book_erase(&b, 1), K64);
}

/* ---------- 网址 ---------- */

static char s_u[256];
static const char *next(const char *cur, const char *loc) { int r = http_url_next(s_u, sizeof s_u, cur, loc); return r == PN_OK ? s_u : r == PN_E_LINK ? "LINK" : r == PN_E_TOOBIG ? "TOOBIG" : "?"; }

PN_TEST(url_next)
{
    const char *c = "https://a.example:8443/x/y?q=1";
    CHECK_STR(next(c, "https://b.example/z"), "https://b.example/z");
    CHECK_STR(next(c, "HTTPS://b.example"), "HTTPS://b.example");
    CHECK_STR(next(c, "//b.example/z"), "https://b.example/z");
    CHECK_STR(next(c, "/z?k=v#top"), "https://a.example:8443/z?k=v");
    CHECK_STR(next(c, "z"), "https://a.example:8443/x/z");
    CHECK_STR(next(c, "?p=2"), "https://a.example:8443/x/y?p=2");
    CHECK_STR(next(c, "/go?to=http://c.example/"), "https://a.example:8443/go?to=http://c.example/");   /* 查询串里的网址不算 */
    CHECK_STR(next("https://a.example", "z"), "https://a.example/z");
    CHECK_STR(next("https://a.example?q", "z"), "https://a.example/z");
    CHECK_STR(next(c, "http://a.example/"), "LINK");                 /* 不许降到明文 */
    CHECK_STR(next(c, "ftp://a.example/"), "LINK");
    CHECK_STR(next("http://a.example/", "https://a.example/"), "https://a.example/");
    char l[300]; memset(l, 'x', sizeof l); l[0] = '/'; l[299] = 0;
    CHECK_STR(next(c, l), "TOOBIG");
}

PN_TEST(url_origin)
{
    CHECK(http_url_same_origin("https://A.example/1", "https://a.example:443/2?x"));
    CHECK(http_url_same_origin("http://a.example", "http://u:p@a.example:80/"));
    CHECK(!http_url_same_origin("https://a.example/", "https://b.example/"));
    CHECK(!http_url_same_origin("https://a.example/", "https://a.example:8443/"));
    CHECK(!http_url_same_origin("https://a.example/", "http://a.example/"));
    CHECK(!http_url_same_origin("https://a.example/", "https://a.example.evil/"));
    CHECK(!http_url_same_origin("https://a.example/", "https://a.example@evil.example/"));
}

PN_TEST(url_log)
{
    http_url_log(s_u, sizeof s_u, "https://h.example/a/b?sign=secret#f"); CHECK_STR(s_u, "https://h.example/a/b");
    http_url_log(s_u, sizeof s_u, "https://u:secret@h.example/a"); CHECK_STR(s_u, "https://h.example/a");
    http_url_log(s_u, sizeof s_u, "https://h.example?sign=secret"); CHECK_STR(s_u, "https://h.example");
}

PN_MAIN()
