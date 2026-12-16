/*
 * 宿主测试用的内存版 call_store_io_t（call_scene / call_persona 测试共用）：几个具名“文件”、可控时间、写入计数。
 */
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "call_store.h"

#define MEM_IO_FILES 4
typedef struct {
    char name[32];
    char *data;
    size_t len;
} mem_file_t;

typedef struct {
    mem_file_t f[MEM_IO_FILES];
    int64_t now;
    int writes;
    bool fail_write;
} mem_io_t;

void *call_store_alloc(size_t size)
{
    return calloc(1, size);
}

static mem_file_t *mem_find(mem_io_t *m, const char *name, bool create)
{
    for (int i = 0; i < MEM_IO_FILES; i++) {
        if (m->f[i].name[0] && !strcmp(m->f[i].name, name)) return &m->f[i];
    }
    for (int i = 0; create && i < MEM_IO_FILES; i++) {
        if (!m->f[i].name[0]) {
            snprintf(m->f[i].name, sizeof(m->f[i].name), "%s", name);
            return &m->f[i];
        }
    }
    return NULL;
}

static esp_err_t mem_read(void *ctx, const char *name, char **buf, size_t *len)
{
    mem_file_t *f = mem_find(ctx, name, false);
    if (!f || !f->data) return ESP_ERR_NOT_FOUND;
    *buf = malloc(f->len + 1);
    memcpy(*buf, f->data, f->len);
    (*buf)[f->len] = 0;
    *len = f->len;
    return ESP_OK;
}

static esp_err_t mem_write(void *ctx, const char *name, const char *buf, size_t len)
{
    mem_io_t *m = ctx;
    if (m->fail_write) return ESP_FAIL;
    mem_file_t *f = mem_find(m, name, true);
    free(f->data);
    f->data = malloc(len + 1);
    memcpy(f->data, buf, len);
    f->data[len] = 0;
    f->len = len;
    m->writes++;
    return ESP_OK;
}

static int64_t mem_now(void *ctx)
{
    return ((mem_io_t *)ctx)->now;
}

static call_store_io_t mem_io_make(mem_io_t *m)
{
    call_store_io_t io = {.read = mem_read, .write = mem_write, .now = mem_now, .ctx = m};
    return io;
}

__attribute__((unused)) static void mem_io_set(mem_io_t *m, const char *name, const char *text)
{
    mem_write(m, name, text, strlen(text));
}

__attribute__((unused)) static const char *mem_io_get(mem_io_t *m, const char *name)
{
    mem_file_t *f = mem_find(m, name, false);
    return f ? f->data : NULL;
}

static void mem_io_free(mem_io_t *m)
{
    for (int i = 0; i < MEM_IO_FILES; i++) free(m->f[i].data);
    memset(m, 0, sizeof(*m));
}
