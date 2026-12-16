/*
 * 电话助手小存储公共工具（纯逻辑，宿主可测）：时间、UTF-8 截断。
 */
#include "call_store.h"

#include <string.h>
#include <time.h>

int64_t call_store_now(const call_store_io_t *io)
{
    int64_t t = (io && io->now) ? io->now(io->ctx) : (int64_t)time(NULL);
    return t > 1700000000 ? t : 0;   /* 2023-11 之前视为未对时 */
}

/* UTF-8 首字节对应的字符长度；非法字节按 1 */
static size_t u8_len(unsigned char c)
{
    if (c < 0x80) {
        return 1;
    }
    if ((c & 0xE0) == 0xC0) {
        return 2;
    }
    if ((c & 0xF0) == 0xE0) {
        return 3;
    }
    if ((c & 0xF8) == 0xF0) {
        return 4;
    }
    return 1;
}

size_t call_store_utf8_len(const char *s)
{
    size_t n = 0;
    while (s && *s) {
        size_t k = u8_len((unsigned char)*s);
        for (size_t i = 1; i < k; i++) {
            if (!s[i]) {
                return n + 1;
            }
        }
        s += k;
        n++;
    }
    return n;
}

size_t call_store_utf8_copy(char *dst, size_t cap, const char *src, size_t max_chars)
{
    size_t o = 0, n = 0;
    if (!dst || !cap) {
        return 0;
    }
    while (src && *src && n < max_chars) {
        size_t k = u8_len((unsigned char)*src);
        size_t avail = 0;
        while (avail < k && src[avail]) {
            avail++;
        }
        if (avail < k || o + k + 1 > cap) {
            break;
        }
        memcpy(dst + o, src, k);
        o += k;
        src += k;
        n++;
    }
    dst[o] = 0;
    return n;
}

size_t call_store_append(char *buf, size_t cap, size_t o, const char *s)
{
    if (!buf || !cap || o >= cap) {
        return o;
    }
    call_store_utf8_copy(buf + o, cap - o, s ? s : "", (size_t)-1);
    return o + strlen(buf + o);
}

bool call_store_id_ok(const char *id, size_t cap)
{
    size_t n = 0;
    if (!id || !id[0]) {
        return false;
    }
    for (; id[n]; n++) {
        char c = id[n];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return n < cap;
}
