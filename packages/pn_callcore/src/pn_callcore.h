/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 *
 * 给外面（Dart FFI）用的全部函数，一律用 JSON 文字进出。只有这几个符号导出，别的都藏在库里。
 * 一个句柄同一时刻只能有一个线程在用；不同句柄互不相干，云端一个进程可以同时开很多通。
 */
#pragma once
#include <stdint.h>

#define PN_API   __attribute__((visibility("default"), used))
#define PN_ERR_N 48

/* ---- 配置簿，JSON 见 call_book.h ---- */
/* json = NULL：全新的一份。失败返回 NULL，原因写进 err（PN_ERR_N 字节）：bad_json / bad_schema / no_mem */
PN_API void *pn_book_new(const char *json, int64_t now_s, char *err);
/* 放掉一份引用：还有通话拿着的话，等那通放掉才真的释放。可以在别的线程上调 */
PN_API void pn_book_free(void *book);
PN_API char *pn_book_op(void *book, const char *op, int64_t now_s);
PN_API char *pn_book_json(const void *book);
/* 读入时有几条坏的没要 */
PN_API int32_t pn_book_dropped(const void *book);
/* 六个内置人设，JSON 数组 */
PN_API char *pn_personas(void);

/* ---- 一通电话，JSON 见 call_session.h ---- */
PN_API void *pn_call_new(void *book, const char *start, int64_t now_ms, char *err);
PN_API void pn_call_free(void *call);
/* 收下了返回 NULL；返回的字不用放掉，下一次调用前有效 */
PN_API const char *pn_call_feed(void *call, const char *ev, int64_t now_ms);
PN_API char *pn_call_next(void *call);
PN_API int64_t pn_call_deadline(const void *call);

/* 上面返回 char * 的都用它放掉 */
PN_API void pn_free(void *p);
