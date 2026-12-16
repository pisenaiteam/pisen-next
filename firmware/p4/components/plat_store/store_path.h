/* store_path.h —— 路径检查。纯 C。 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

#define STORE_PATH_MAX 198                     /* 核心给的路径最长多少字节。和宿主假盘同一条线（fake_fs.c 的 x_open） */
#define STORE_FULL_MAX (STORE_PATH_MAX + 10)   /* 再加上盘的前缀 */

/* 把核心给的路径接到盘的前缀后面。带不带开头的 / 都行，空路径就是根目录。
 * 有 . 或 .. 段、空段、反斜杠、控制字符，或者 fat 为真时有 FAT 不许的字符：PN_E_ARG。太长：PN_E_TOOBIG。 */
int store_path_join(char out[STORE_FULL_MAX], const char *base, const char *path, bool fat);
