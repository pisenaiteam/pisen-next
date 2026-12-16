/* fake_fs.c —— 内存里的文件系统。能断电、能写失败、能「报成功但没写进去」。 */
#include "fake.h"
#include <stdarg.h>

struct fnode {
    fnode_t *next; pn_vol_t vol; char path[200]; bool dir, gone; int refs;
    uint8_t *d; uint32_t n, cap;                 /* 现在看到的 */
    uint8_t *s; uint32_t sn; bool sexist;        /* 断电后还在的 */
    int64_t mtime;
};
struct pn_file { fnode_t *nd; uint32_t off; pn_omode_t mode; bool dirty; };

static const char *const OPN[FK_OPS] = { "mount", "unmount", "open", "read", "write", "sync", "close", "rename", "unlink", "list", "mkdir", "stat", "format" };

/* 返回 0 = 正常做，负数 = 该返回的错误，1 = 假装成功 */
static int gate(fake_t *f, pn_vol_t v, fake_fop_t op)
{
    f->fs_ops[op]++;
    if (v == PN_VOL_SD && f->c && f->cur_lane != PN_LANE_SD) fake_bad(f, "在 %s 里碰了录音盘（%s）", f->cur_lane < 0 ? "核心线程" : "别的工作线程", OPN[op]);
    if (v == PN_VOL_DATA && f->c && f->cur_lane < 0) fake_bad(f, "在核心线程里读写片内文件（%s）", OPN[op]);
    for (size_t i = 0; i < PN_ARRAY_LEN(f->fault); i++) {
        if (!f->fault[i].count || f->fault[i].v != v || f->fault[i].op != op) continue;
        if (f->fault[i].skip > 0) { f->fault[i].skip--; continue; }
        f->fault[i].count--;
        return f->fault[i].silent ? 1 : f->fault[i].err;
    }
    if (!f->mounted[v] && op != FK_MOUNT && op != FK_FORMAT) { fake_bad(f, "盘还没挂上就 %s", OPN[op]); return PN_E_STATE; }
    return 0;
}

void fake_fs_fail(fake_t *f, pn_vol_t v, fake_fop_t op, int skip, int count, int err, bool silent)
{
    if (!count) { /* 撤掉同一盘、同一操作的剩余故障注入 */
        for (size_t i = 0; i < PN_ARRAY_LEN(f->fault); i++)
            if (f->fault[i].v == v && f->fault[i].op == op) f->fault[i].count = 0;
        return;
    }
    for (size_t i = 0; i < PN_ARRAY_LEN(f->fault); i++) if (!f->fault[i].count) {
        f->fault[i].v = v; f->fault[i].op = op; f->fault[i].skip = skip; f->fault[i].count = count; f->fault[i].err = err; f->fault[i].silent = silent;
        return;
    }
    fake_bad(f, "注入的故障太多了");
}

static void norm(char out[200], const char *p)
{
    while (*p == '/') p++;
    pn_copy(out, p, 200);
    size_t n = strlen(out);
    while (n && out[n - 1] == '/') out[--n] = 0;
}

static fnode_t *find(fake_t *f, pn_vol_t v, const char *path)
{
    char p[200]; norm(p, path);
    for (fnode_t *n = f->nodes; n; n = n->next) if (!n->gone && n->vol == v && !strcmp(n->path, p)) return n;
    return NULL;
}

static bool has_dir(fake_t *f, pn_vol_t v, const char *path)
{
    char p[200]; norm(p, path);
    if (!*p) return true;
    fnode_t *n = find(f, v, p);
    return n && n->dir;
}

static bool parent_ok(fake_t *f, pn_vol_t v, const char *path)
{
    char p[200]; norm(p, path);
    char *s = strrchr(p, '/');
    if (!s) return true;
    *s = 0;
    return has_dir(f, v, p);
}

static fnode_t *add(fake_t *f, pn_vol_t v, const char *path, bool dir)
{
    fnode_t *n = calloc(1, sizeof *n);
    n->vol = v; n->dir = dir; norm(n->path, path); n->mtime = f->epoch;
    n->next = f->nodes; f->nodes = n;
    return n;
}

static void setn(fnode_t *n, uint32_t len)
{
    if (len > n->cap) { n->cap = len * 2 + 64; n->d = realloc(n->d, n->cap); }
    if (len > n->n) memset(n->d + n->n, 0, len - n->n);
    n->n = len;
}

static void commit(fnode_t *n)
{
    n->s = realloc(n->s, n->n + 1);
    if (n->n) memcpy(n->s, n->d, n->n);
    n->sn = n->n; n->sexist = true;
}

static uint64_t used(fake_t *f, pn_vol_t v)
{
    uint64_t u = 0;
    for (fnode_t *n = f->nodes; n; n = n->next) if (!n->gone && n->vol == v && !n->dir) u += (n->n + 4095u) / 4096u * 4096u;
    return u;
}

static int x_mount(void *ctx, pn_vol_t v) { fake_t *f = ctx; int g = gate(f, v, FK_MOUNT); if (g < 0) return g; f->mounted[v] = true; return PN_OK; }
static int x_unmount(void *ctx, pn_vol_t v)
{
    fake_t *f = ctx; int g = gate(f, v, FK_UNMOUNT); if (g < 0) return g;
    for (fnode_t *n = f->nodes; n; n = n->next) if (n->vol == v && n->refs) fake_bad(f, "还有文件没关就卸载：%s", n->path);
    f->mounted[v] = false;
    return PN_OK;
}
static void drop_all(fake_t *f, pn_vol_t v) { for (fnode_t *n = f->nodes; n; n = n->next) if (n->vol == v) { n->gone = true; n->sexist = false; } }
static int x_format(void *ctx, pn_vol_t v) { fake_t *f = ctx; int g = gate(f, v, FK_FORMAT); if (g < 0) return g; drop_all(f, v); f->mounted[v] = true; return PN_OK; }
static int x_space(void *ctx, pn_vol_t v, uint64_t *t, uint64_t *fr)
{
    fake_t *f = ctx;
    if (!f->mounted[v]) return PN_E_STATE;
    uint64_t u = used(f, v);
    if (t) *t = f->cap[v];
    if (fr) *fr = u > f->cap[v] ? 0 : f->cap[v] - u;
    return PN_OK;
}

static pn_file_t *x_open(void *ctx, pn_vol_t v, const char *path, pn_omode_t mode)
{
    fake_t *f = ctx;
    if (gate(f, v, FK_OPEN)) return NULL;
    char p[200]; norm(p, path);
    if (strlen(path) >= sizeof p - 1) { fake_bad(f, "路径太长：%s", path); return NULL; }
    if (v == PN_VOL_SD) for (const char *s = p; *s; s++) if (strchr(":*?\"<>|\\", *s)) { fake_bad(f, "FAT 不许的文件名：%s", p); return NULL; }
    fnode_t *n = find(f, v, p);
    if (n && n->dir) return NULL;
    if (!n) {
        if (mode == PN_O_READ || mode == PN_O_RDWR) return NULL;
        if (!parent_ok(f, v, p)) return NULL;                    /* 上级目录不存在：和真文件系统一样失败 */
        n = add(f, v, p, false);
    } else if (mode == PN_O_WRITE) n->n = 0;
    pn_file_t *h = calloc(1, sizeof *h);
    h->nd = n; h->mode = mode; h->off = mode == PN_O_APPEND ? n->n : 0; h->dirty = mode == PN_O_WRITE;
    n->refs++; f->open_files++;
    if (f->open_files > 8) fake_bad(f, "同时打开了 %d 个文件", f->open_files);
    return h;
}
static int x_read(void *ctx, pn_file_t *h, void *buf, size_t n)
{
    int g = gate(ctx, h->nd->vol, FK_READ); if (g < 0) return g;
    uint32_t left = h->off < h->nd->n ? h->nd->n - h->off : 0;
    if (n > left) n = left;
    if (n) memcpy(buf, h->nd->d + h->off, n);
    h->off += (uint32_t)n;
    return (int)n;
}
static int x_write(void *ctx, pn_file_t *h, const void *buf, size_t n)
{
    fake_t *f = ctx;
    if (h->mode == PN_O_READ) { fake_bad(f, "往只读打开的文件里写：%s", h->nd->path); return PN_E_STATE; }
    int g = gate(f, h->nd->vol, FK_WRITE); if (g < 0) return g;
    if (h->mode == PN_O_APPEND) h->off = h->nd->n;
    if (used(f, h->nd->vol) + n > f->cap[h->nd->vol]) return PN_E_NOSPACE;
    if (h->off + n > h->nd->n) setn(h->nd, h->off + (uint32_t)n);
    if (g == 0 && n) memcpy(h->nd->d + h->off, buf, n);
    else if (n) memset(h->nd->d + h->off, 0xFF, n);              /* 报成功，其实是空块 */
    h->off += (uint32_t)n; h->dirty = true; h->nd->mtime = f->epoch;
    return PN_OK;
}
static int x_seek(void *ctx, pn_file_t *h, uint32_t off) { (void)ctx; h->off = off; return PN_OK; }
static int x_sync(void *ctx, pn_file_t *h) { int g = gate(ctx, h->nd->vol, FK_SYNC); if (g < 0) return g; if (!h->nd->gone) commit(h->nd); h->dirty = false; return PN_OK; }
static int x_close(void *ctx, pn_file_t *h)
{
    fake_t *f = ctx;
    int g = gate(f, h->nd->vol, FK_CLOSE);
    if (g >= 0 && h->dirty && !h->nd->gone) commit(h->nd);
    h->nd->refs--; f->open_files--; free(h);
    return g < 0 ? g : PN_OK;
}

static int mv(fake_t *f, pn_vol_t v, const char *from, const char *to, bool over)
{
    int g = gate(f, v, FK_RENAME); if (g < 0) return g;
    fnode_t *a = find(f, v, from), *b = find(f, v, to);
    char pa[200], pb[200]; norm(pa, from); norm(pb, to);
    if (!a) return PN_E_NOTFOUND;
    if (!parent_ok(f, v, pb)) return PN_E_NOTFOUND;
    if (b) { if (!over) return PN_E_EXIST; if (b->refs) fake_bad(f, "盖掉一个还开着的文件：%s", pb); b->gone = true; b->sexist = false; }
    if (a->refs) fake_bad(f, "给一个还开着的文件改名：%s", pa);
    if (a->dir) {
        size_t k = strlen(pa);
        for (fnode_t *n = f->nodes; n; n = n->next) if (!n->gone && n->vol == v && !strncmp(n->path, pa, k) && n->path[k] == '/') {
            char t[200]; pn_fmt(t, sizeof t, "%s%s", pb, n->path + k); pn_copy(n->path, t, sizeof n->path);
        }
    }
    pn_copy(a->path, pb, sizeof a->path);
    return PN_OK;
}
static int x_rename(void *ctx, pn_vol_t v, const char *a, const char *b) { return mv(ctx, v, a, b, false); }
static int x_replace(void *ctx, pn_vol_t v, const char *a, const char *b)
{
    if (v == PN_VOL_SD) { fake_bad(ctx, "录音盘上不许用 replace：FAT 的改名断电不安全"); return PN_E_UNSUPPORTED; }
    return mv(ctx, v, a, b, true);
}
static int x_unlink(void *ctx, pn_vol_t v, const char *p)
{
    int g = gate(ctx, v, FK_UNLINK); if (g < 0) return g;
    fnode_t *n = find(ctx, v, p);
    if (!n || n->dir) return PN_E_NOTFOUND;
    if (n->refs) fake_bad(ctx, "删一个还开着的文件：%s", n->path);
    n->gone = true; n->sexist = false;
    return PN_OK;
}
static int x_rmtree(void *ctx, pn_vol_t v, const char *p)
{
    fake_t *f = ctx; int g = gate(f, v, FK_UNLINK); if (g < 0) return g;
    char b[200]; norm(b, p); size_t k = strlen(b); bool any = false;
    for (fnode_t *n = f->nodes; n; n = n->next) if (!n->gone && n->vol == v && !strncmp(n->path, b, k) && (n->path[k] == '/' || !n->path[k] || !k)) {
        if (n->refs) fake_bad(f, "删一个还开着的文件：%s", n->path);
        n->gone = true; n->sexist = false; any = true;
    }
    return any ? PN_OK : PN_E_NOTFOUND;
}
static int x_mkdirs(void *ctx, pn_vol_t v, const char *p)
{
    fake_t *f = ctx; int g = gate(f, v, FK_MKDIR); if (g < 0) return g;
    char b[200]; norm(b, p);
    for (char *s = b; ; s++) if (*s == '/' || !*s) {
        char keep = *s; *s = 0;
        if (*b) { fnode_t *n = find(f, v, b); if (!n) { n = add(f, v, b, true); n->sexist = true; } else if (!n->dir) return PN_E_EXIST; }
        *s = keep;
        if (!keep) break;
    }
    return PN_OK;
}
static int x_stat(void *ctx, pn_vol_t v, const char *p, pn_stat_t *st)
{
    int g = gate(ctx, v, FK_STAT); if (g < 0) return g;
    fnode_t *n = find(ctx, v, p);
    if (!n) return PN_E_NOTFOUND;
    if (st) *st = (pn_stat_t){ .size = n->n, .mtime = n->mtime, .dir = n->dir };
    return PN_OK;
}
static int cmp(const void *a, const void *b) { return strcmp((*(fnode_t *const *)a)->path, (*(fnode_t *const *)b)->path); }
static int x_list(void *ctx, pn_vol_t v, const char *p, pn_dir_cb_t cb, void *u)
{
    fake_t *f = ctx; int g = gate(f, v, FK_LIST); if (g < 0) return g;
    char b[200]; norm(b, p); size_t k = strlen(b);
    if (!has_dir(f, v, b)) return PN_E_NOTFOUND;
    fnode_t *v_[2048]; int n_ = 0;
    for (fnode_t *n = f->nodes; n && n_ < 2048; n = n->next) {
        if (n->gone || n->vol != v || (k && (strncmp(n->path, b, k) || n->path[k] != '/'))) continue;
        if (strchr(n->path + (k ? k + 1 : 0), '/')) continue;
        v_[n_++] = n;
    }
    qsort(v_, (size_t)n_, sizeof *v_, cmp);                     /* 固定顺序；真盘上顺序不定，别依赖 */
    for (int i = 0; i < n_; i++) { pn_stat_t st = { v_[i]->n, v_[i]->mtime, v_[i]->dir }; if (cb(u, v_[i]->path + (k ? k + 1 : 0), &st)) break; }
    return PN_OK;
}

const pn_fs_port_t fake_fs_port = {
    .mount = x_mount, .unmount = x_unmount, .format = x_format, .space = x_space, .open = x_open, .read = x_read, .write = x_write, .seek = x_seek,
    .sync = x_sync, .close = x_close, .rename_ = x_rename, .replace = x_replace, .unlink_ = x_unlink, .rmtree = x_rmtree, .mkdirs = x_mkdirs, .stat_ = x_stat, .list = x_list,
};

void fake_fs_cut(fake_t *f, fake_cut_t how)
{
    for (fnode_t *n = f->nodes; n; n = n->next) {
        n->refs = 0;
        if (n->gone || n->dir) continue;
        if (!n->sexist && how == FAKE_CUT_SYNCED) { n->gone = true; continue; }
        uint32_t keep = n->sexist ? n->sn : 0, tail = 0;
        uint8_t *old = malloc(n->n + 1); if (n->n) memcpy(old, n->d, n->n);
        uint32_t on = n->n;
        if (how == FAKE_CUT_TORN && on > keep) tail = (on - keep) / 2;
        setn(n, 0); setn(n, keep + tail);
        if (keep) memcpy(n->d, n->s, keep);
        if (tail) memcpy(n->d + keep, old + keep, tail);
        if (how == FAKE_CUT_TORN && on > keep) { uint32_t at = n->n; setn(n, at + 37); for (int i = 0; i < 37; i++) n->d[at + (uint32_t)i] = (uint8_t)(0xA5 ^ i * 29); }
        free(old);
        commit(n);
    }
    f->open_files = 0;
    for (int v = 0; v < PN_VOL_COUNT; v++) f->mounted[v] = v == PN_VOL_DATA;
}

/* 测试直接看盘，不算违规 */
void fake_fs_put(fake_t *f, pn_vol_t v, const char *path, const void *buf, size_t n)
{
    char p[200]; norm(p, path);
    for (char *s = p; *s; s++) if (*s == '/') { *s = 0; if (!find(f, v, p)) add(f, v, p, true)->sexist = true; *s = '/'; }
    fnode_t *d = find(f, v, p);
    if (!d) d = add(f, v, p, false);
    setn(d, 0); setn(d, (uint32_t)n);
    if (n) memcpy(d->d, buf, n);
    commit(d);
}
const uint8_t *fake_fs_get(fake_t *f, pn_vol_t v, const char *path, size_t *n)
{
    fnode_t *d = find(f, v, path);
    if (!d || d->dir) return NULL;
    if (n) *n = d->n;
    if (!d->d) setn(d, 0), d->d = calloc(1, 1), d->cap = 1;
    return d->d;
}
bool fake_fs_has(fake_t *f, pn_vol_t v, const char *path) { return find(f, v, path) != NULL; }
int fake_fs_count(fake_t *f, pn_vol_t v, const char *dir)
{
    char b[200]; norm(b, dir); size_t k = strlen(b); int c = 0;
    for (fnode_t *n = f->nodes; n; n = n->next)
        if (!n->gone && n->vol == v && (!k || (!strncmp(n->path, b, k) && n->path[k] == '/')) && !strchr(n->path + (k ? k + 1 : 0), '/')) c++;
    return c;
}
void fake_fs_ls(fake_t *f, pn_vol_t v)
{
    for (fnode_t *n = f->nodes; n; n = n->next) if (!n->gone && n->vol == v) printf("    %s%s  %u 字节（已同步 %u）\n", n->path, n->dir ? "/" : "", n->n, n->sn);
}
void fake_fs_rm_all(fake_t *f, pn_vol_t v) { drop_all(f, v); }
