/* fx.h —— 读 protocol/fixtures 里和 App（Dart）共用的样本。测试从工程根目录跑起来，所以路径是相对根目录的。 */
#pragma once
#include "pn_test.h"
#include "base/pn_base.h"

static inline cJSON *fx_load(const char *name)
{
    char path[96]; snprintf(path, sizeof path, "protocol/fixtures/%s.json", name);
    FILE *fp = fopen(path, "rb");
    if (!fp) { PN_FAIL_("打不开 %s", path); return NULL; }
    fseek(fp, 0, SEEK_END); long n = ftell(fp); rewind(fp);
    char *b = malloc((size_t)n + 1); size_t got = fread(b, 1, (size_t)n, fp); fclose(fp);
    b[got] = 0;
    cJSON *j = cJSON_Parse(b);
    if (!j) PN_FAIL_("%s 不是合法的 JSON", path);
    free(b);
    return j;
}
static inline const cJSON *fx_arr(const cJSON *o, const char *k) { const cJSON *a = cJSON_GetObjectItemCaseSensitive(o, k); if (!cJSON_IsArray(a) || !a->child) PN_FAIL_("样本里没有 %s", k); return a; }

/* 一串十六进制 → 字节。每个都单独 malloc 成正好那么大，读过头时内存检查会抓到。用完 free */
typedef struct { uint8_t *d; size_t n; } fx_bytes_t;
static inline fx_bytes_t fx_unhex(const char *h)
{
    fx_bytes_t b = { NULL, h ? strlen(h) / 2 : 0 };
    b.d = malloc(b.n ? b.n : 1);
    if (!h || (b.n && !pn_unhex(b.d, b.n, h))) PN_FAIL_("样本里的十六进制不对：%.40s", h ? h : "(空)");
    return b;
}
static inline fx_bytes_t fx_hex(const cJSON *o, const char *k) { return fx_unhex(pn_js(o, k, NULL)); }
static inline void fx_into(const cJSON *o, const char *k, void *out, size_t n) { if (!pn_unhex(out, n, pn_js(o, k, ""))) PN_FAIL_("样本的 %s 不是 %zu 字节", k, n); }
static inline bool fx_same(const uint8_t *d, size_t n, const char *hex) { fx_bytes_t b = fx_unhex(hex); bool ok = b.n == n && (!n || !memcmp(b.d, d, n)); free(b.d); return ok; }
#define CHECK_HEX(d, n, hex) do { pn_checks++; if (!fx_same((const uint8_t *)(d), (n), (hex))) PN_FAIL_("%s 和样本不一样：%.60s…", #d, (hex)); } while (0)
