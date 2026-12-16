/* 宿主测试的断言：失败打印位置，最后看 fails */
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(c)) {                                                                                                    \
            fails++;                                                                                                   \
            printf("FAIL %s:%d ", __FILE__, __LINE__);                                                                 \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)
#define DONE(name)                                                                                                     \
    (printf("%s：%d 项检查，%d 项失败\n", name, checks, fails), fails ? 1 : 0)
