/*
 * 电话助手小存储的公共部分（F1，2026-10-30）：场景 call_scene、人设 call_persona 共用。
 *
 * 两个存储都是「整文件 JSON」：开机读一次进 PSRAM，改动后整文件写回。读写经回调注入，
 * 宿主测试用内存实现，设备用 call_store_fat_io()（FAT 数据区 <DATA>/call/）。
 *
 * 线程：存储模块内部有互斥锁，各函数可在任意任务调用；但 write 回调在设备上要写 Flash，
 * call_store_fat_io 的实现会把写入转交给一个临时的内部 RAM 栈任务并等它写完（PSRAM 栈任务不能写 Flash），
 * 所以调用方不必关心自己的栈在哪里；只是不要在通话的实时音频任务里调 put/remove/learn 这类会写盘的函数。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* 读整个文件：成功返回 ESP_OK，*buf 由回调 malloc（调用者 free），*len 为字节数（不含结尾 0，回调保证 buf 以 0 结尾）；
     * 文件不存在返回 ESP_ERR_NOT_FOUND。 */
    esp_err_t (*read)(void *ctx, const char *name, char **buf, size_t *len);
    /* 写整个文件（实现须保证原子替换：先写临时文件再改名）。 */
    esp_err_t (*write)(void *ctx, const char *name, const char *buf, size_t len);
    /* 当前 Unix 秒；未对时返回 0（草稿过期等依赖时间的逻辑在 0 时跳过）。为 NULL 时用 time()。 */
    int64_t (*now)(void *ctx);
    void *ctx;
} call_store_io_t;

/* 常驻数据分配：设备上 PSRAM（heap_caps_calloc MALLOC_CAP_SPIRAM），宿主测试里自己实现为 calloc。free() 释放。 */
void *call_store_alloc(size_t size);

/* 取当前时间（io->now 为空时用 time()，早于 2023-11 视为未对时返回 0）。 */
int64_t call_store_now(const call_store_io_t *io);

/* 设备实现：文件放在 dir 下（不存在就建），写入在内部 RAM 栈临时任务里做。dir 被复制。
 * 只在设备构建里有（src/call_store_fat.c）。 */
esp_err_t call_store_fat_io(const char *dir, call_store_io_t *out);

/* 设备专用：在内部 RAM 栈上执行 fn(arg) 并等它返回。当前任务栈已在内部 RAM 时直接调用；
 * 否则起一个临时任务（stack_bytes，内部 RAM），用完即删。用于写 Flash / NVS（PSRAM 栈任务不能写 Flash），
 * 例如 httpd 任务里的 /api/op。内部 RAM 不够起任务返回 ESP_ERR_NO_MEM（fn 未执行）。 */
esp_err_t call_store_run_internal(void (*fn)(void *arg), void *arg, uint32_t stack_bytes);

/* 按 UTF-8 字符边界截断复制：最多 max_chars 个字符、且不超过 cap-1 字节。返回复制的字符数。 */
size_t call_store_utf8_copy(char *dst, size_t cap, const char *src, size_t max_chars);
/* UTF-8 字符数 */
size_t call_store_utf8_len(const char *s);
/* 往 buf[o..] 追加 s（按 UTF-8 边界截断，保证 0 结尾），返回新的 o。buf 满了就不再追加。 */
size_t call_store_append(char *buf, size_t cap, size_t o, const char *s);
/* id 是否合法：1..cap-1 个 [A-Za-z0-9_-] */
bool call_store_id_ok(const char *id, size_t cap);

#ifdef __cplusplus
}
#endif
