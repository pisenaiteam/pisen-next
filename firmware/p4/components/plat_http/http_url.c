#include "http_url.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "pn_types.h"

static size_t scheme_len(const char *u) { return !strncasecmp(u, "https://", 8) ? 8 : !strncasecmp(u, "http://", 7) ? 7 : 0; }
static size_t origin_len(const char *u) { size_t s = scheme_len(u); return s + strcspn(u + s, "/?#"); }   /* 协议://主机:端口 */

int http_url_next(char *out, size_t cap, const char *cur, const char *loc)
{
    size_t keep;                        /* cur 前面留多少 */
    if (strstr(loc, "://") && strcspn(loc, "/?#") == (size_t)(strstr(loc, "://") - loc) + 1) {
        if (!scheme_len(loc)) return PN_E_LINK;
        keep = 0;
    } else if (!strncmp(loc, "//", 2)) keep = scheme_len(cur) - 2;
    else if (*loc == '/') keep = origin_len(cur);
    else {
        size_t end = strcspn(cur, "?#");
        if (*loc != '?') while (end > origin_len(cur) && cur[end - 1] != '/') end--;
        keep = end;
    }
    bool slash = keep && keep == origin_len(cur) && *loc != '/';     /* http://主机 后面直接接相对路径，补一个 / */
    int n = snprintf(out, cap, "%.*s%s%s", (int)keep, cur, slash ? "/" : "", loc);
    if (n < 0 || (size_t)n >= cap) return PN_E_TOOBIG;
    out[strcspn(out, "#")] = 0;
    return scheme_len(cur) == 8 && scheme_len(out) != 8 ? PN_E_LINK : PN_OK;
}

static void host_port(const char *u, const char **h, size_t *n, unsigned *port)
{
    size_t s = scheme_len(u), e = origin_len(u);
    for (size_t i = s; i < e; i++) if (u[i] == '@') s = i + 1;
    size_t c = e;
    while (c > s && u[c - 1] >= '0' && u[c - 1] <= '9') c--;
    *port = scheme_len(u) == 8 ? 443 : 80;
    if (c > s && c < e && u[c - 1] == ':') { *port = 0; for (size_t i = c; i < e; i++) *port = *port * 10 + (unsigned)(u[i] - '0'); e = c - 1; }
    *h = u + s; *n = e - s;
}

bool http_url_same_origin(const char *a, const char *b)
{
    const char *ha, *hb; size_t na, nb; unsigned pa, pb;
    host_port(a, &ha, &na, &pa); host_port(b, &hb, &nb, &pb);
    return scheme_len(a) == scheme_len(b) && pa == pb && na == nb && !strncasecmp(ha, hb, na);
}

void http_url_log(char *out, size_t cap, const char *url)
{
    size_t s = scheme_len(url), e = origin_len(url), h = s;
    for (size_t i = s; i < e; i++) if (url[i] == '@') h = i + 1;
    snprintf(out, cap, "%.*s%.*s", (int)s, url, (int)strcspn(url + h, "?#"), url + h);
}
