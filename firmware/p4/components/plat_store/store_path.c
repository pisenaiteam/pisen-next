#include "store_path.h"
#include <stdio.h>
#include <string.h>
#include "pn_types.h"

static bool seg_ok(const char *s, size_t n, bool fat)
{
    if (!n || (n <= 2 && s[0] == '.' && s[n - 1] == '.')) return false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7F || c == '\\') return false;
        if (fat && strchr(":*?\"<>|", c)) return false;
    }
    return true;
}

int store_path_join(char out[STORE_FULL_MAX], const char *base, const char *path, bool fat)
{
    while (*path == '/') path++;
    size_t n = strlen(path);
    if (n > STORE_PATH_MAX) return PN_E_TOOBIG;
    while (n && path[n - 1] == '/') n--;
    for (size_t i = 0; i < n; ) {
        const char *q = memchr(path + i, '/', n - i);
        size_t m = q ? (size_t)(q - path) - i : n - i;
        if (!seg_ok(path + i, m, fat)) return PN_E_ARG;
        i += m + 1;
    }
    snprintf(out, STORE_FULL_MAX, n ? "%s/%.*s" : "%s", base, (int)n, path);
    return PN_OK;
}
