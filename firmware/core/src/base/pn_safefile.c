/*
 * pn_safefile.c —— 断电安全地写小文件（docs/01 第 3 节第 7 条）。
 * 文件开头一行校验信息：「PN1 <序号> <crc32> <长度>\n」，后面才是正文。
 * 写完必须关掉重新打开读一遍：IDF 6.1.0 的 SD 驱动可能把写失败报成成功（调研 07 §3.1）。
 */
#include "../pn_internal.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define HDR_MAX 48

static int read_one(const pn_port_t *p, pn_vol_t v, const char *path, uint32_t *seq, char **buf, size_t *n)
{
    pn_file_t *f = p->fs->open(p->ctx, v, path, PN_O_READ);
    if (!f) return PN_E_NOTFOUND;
    char h[HDR_MAX + 1];
    int k = p->fs->read(p->ctx, f, h, HDR_MAX), r = PN_E_CRC;
    char *body = NULL;
    if (k > 0) {
        h[k] = 0;
        char *nl = strchr(h, '\n');
        unsigned s = 0, crc = 0, len = 0;
        if (nl && sscanf(h, "PN1 %u %x %u", &s, &crc, &len) == 3 && len < 4u * 1024 * 1024) {
            size_t skip = (size_t)(nl - h) + 1, have = (size_t)k - skip;
            body = p->alloc(p->ctx, len + 1);
            if (!body) r = PN_E_NOMEM;
            else {
                if (have > len) have = len;
                memcpy(body, nl + 1, have);
                while (have < len) {
                    int g = p->fs->read(p->ctx, f, body + have, len - have);
                    if (g <= 0) break;
                    have += (size_t)g;
                }
                if (have == len && pn_crc32(0, body, len) == crc) { *seq = s; *buf = body; *n = len; body = NULL; r = PN_OK; }
            }
        }
    }
    p->fs->close(p->ctx, f);
    if (body) p->free(p->ctx, body);
    return r;
}

static int write_one(const pn_port_t *p, pn_vol_t v, const char *path, uint32_t seq, const void *buf, size_t n)
{
    char h[HDR_MAX];
    int k = snprintf(h, sizeof h, "PN1 %u %08x %u\n", (unsigned)seq, (unsigned)pn_crc32(0, buf, n), (unsigned)n);
    pn_file_t *f = p->fs->open(p->ctx, v, path, PN_O_WRITE);
    if (!f) return PN_E_IO;
    int r = p->fs->write(p->ctx, f, h, (size_t)k);
    if (r >= 0) r = p->fs->write(p->ctx, f, buf, n);
    if (r >= 0) r = p->fs->sync(p->ctx, f);
    int e = p->fs->close(p->ctx, f);
    if (r < 0) return r;
    if (e < 0) return e;
    /* 读回 */
    uint32_t s; char *back; size_t bn;
    r = read_one(p, v, path, &s, &back, &bn);
    if (r) return r == PN_E_NOMEM ? r : PN_E_IO;
    bool same = s == seq && bn == n && !memcmp(back, buf, n);
    p->free(p->ctx, back);
    return same ? PN_OK : PN_E_IO;
}

static bool ab(const char *path, char a[PN_S_URL], char b[PN_S_URL])
{
    const char *m = strstr(path, "%c");
    if (!m) return false;
    pn_fmt(a, PN_S_URL, "%.*sa%s", (int)(m - path), path, m + 2);
    pn_fmt(b, PN_S_URL, "%.*sb%s", (int)(m - path), path, m + 2);
    return true;
}

int pn_safe_write(const pn_port_t *p, pn_vol_t v, const char *path, const void *buf, size_t n)
{
    char a[PN_S_URL], b[PN_S_URL];
    if (ab(path, a, b)) {
        uint32_t sa = 0, sb = 0; char *x = NULL; size_t k;
        bool ga = read_one(p, v, a, &sa, &x, &k) == PN_OK; if (ga) p->free(p->ctx, x);
        bool gb = read_one(p, v, b, &sb, &x, &k) == PN_OK; if (gb) p->free(p->ctx, x);
        /* 写坏的或旧的那份，永远留着一份好的 */
        bool to_a = !ga || (gb && sb > sa);
        uint32_t seq = PN_MAX(ga ? sa : 0, gb ? sb : 0) + 1;
        return write_one(p, v, to_a ? a : b, seq, buf, n);
    }
    pn_fmt(a, sizeof a, "%s.tmp", path);
    int r = write_one(p, v, a, 1, buf, n);
    if (r) { p->fs->unlink_(p->ctx, v, a); return r; }
    return p->fs->replace(p->ctx, v, a, path);
}

int pn_safe_read(const pn_port_t *p, pn_vol_t v, const char *path, char **buf, size_t *n)
{
    char a[PN_S_URL], b[PN_S_URL];
    uint32_t sa = 0, sb = 0;
    if (!ab(path, a, b)) return read_one(p, v, path, &sa, buf, n);
    char *xa = NULL, *xb = NULL; size_t na = 0, nb = 0;
    int ra = read_one(p, v, a, &sa, &xa, &na), rb = read_one(p, v, b, &sb, &xb, &nb);
    if (ra && rb) return ra == PN_E_NOTFOUND ? rb : ra;
    bool use_a = !ra && (rb || sa > sb);
    if (use_a) { *buf = xa; *n = na; if (!rb) p->free(p->ctx, xb); }
    else { *buf = xb; *n = nb; if (!ra) p->free(p->ctx, xa); }
    return PN_OK;
}
