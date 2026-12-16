/*
 * pn_test.h —— 宿主测试的小框架。每个测试可执行文件一个 main：
 *   PN_TEST(名字) { CHECK(a == b); CHECK_STR(x, "y"); }
 *   PN_MAIN()
 * 失败打印文件和行号，返回非 0。只许在宿主测试里用。
 */
#pragma once
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>

typedef struct pn_test_case { const char *name; void (*fn)(void); struct pn_test_case *next; } pn_test_case_t;
extern pn_test_case_t *pn_tests; extern int pn_checks, pn_fails; extern const char *pn_cur;

#define PN_TEST(n) \
    static void n(void); \
    static pn_test_case_t n##_case = { #n, n, NULL }; \
    __attribute__((constructor)) static void n##_reg(void) { pn_test_case_t **p = &pn_tests; while (*p) p = &(*p)->next; *p = &n##_case; } \
    static void n(void)

#define PN_FAIL_(...) do { pn_fails++; printf("  失败 %s:%d [%s] ", __FILE__, __LINE__, pn_cur); printf(__VA_ARGS__); printf("\n"); } while (0)
#define CHECK(c) do { pn_checks++; if (!(c)) PN_FAIL_("%s", #c); } while (0)
#define CHECK_INT(a, b) do { pn_checks++; long long a_ = (long long)(a), b_ = (long long)(b); if (a_ != b_) PN_FAIL_("%s = %lld，应为 %lld", #a, a_, b_); } while (0)
#define CHECK_STR(a, b) do { pn_checks++; const char *a_ = (a), *b_ = (b); if (!a_ || strcmp(a_, b_)) PN_FAIL_("%s = 「%s」，应为「%s」", #a, a_ ? a_ : "(空)", b_); } while (0)
#define CHECK_HAS(a, b) do { pn_checks++; const char *a_ = (a), *b_ = (b); if (!a_ || !strstr(a_, b_)) PN_FAIL_("%s = 「%s」，应包含「%s」", #a, a_ ? a_ : "(空)", b_); } while (0)
#define CHECK_MEM(a, b, n) do { pn_checks++; if (memcmp((a), (b), (n))) PN_FAIL_("%s 和 %s 的 %d 字节不同", #a, #b, (int)(n)); } while (0)
#define REQUIRE(c) do { pn_checks++; if (!(c)) { PN_FAIL_("%s（后面不再跑）", #c); return; } } while (0)

#define PN_MAIN() \
    pn_test_case_t *pn_tests; int pn_checks, pn_fails; const char *pn_cur = ""; \
    int main(int argc, char **argv) { \
        int n = 0; const char *only = argc > 1 ? argv[1] : NULL; \
        for (pn_test_case_t *t = pn_tests; t; t = t->next) { if (only && !strstr(t->name, only)) continue; pn_cur = t->name; t->fn(); n++; } \
        printf("%d 例 %d 断言 %d 失败\n", n, pn_checks, pn_fails); return pn_fails ? 1 : 0; }
