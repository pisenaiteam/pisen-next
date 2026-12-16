/*
 * fs.c —— 两个盘：DATA = <数据目录>/data，SD = <数据目录>/sd，都是电脑上的真文件，随时可以打开看。
 *
 * 断电：真机上没同步过的写入会丢。这里记住每个打开的文件「同步到哪了、同步过的部分被改掉了什么」，
 * 断电时改回去。新建的文件一次都没同步过，断电后就不存在；清空重写的旧文件先挪到一边，第一次同步后才真的扔掉。
 */
#include "sim.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#define PATH_MAX_ 200
#define OPEN_MAX_ 8                                 /* 两个盘加起来，比真机的上限略严 */

typedef struct undo { struct undo *next; uint32_t off, n; uint8_t d[]; } undo_t;
struct pn_file {
    pn_file_t *next;
    pn_vol_t vol;
    pn_omode_t mode;
    int fd;
    char path[PATH_MAX_], keep[64];                 /* keep：被清空的旧内容挪到哪了 */
    bool fresh, dirty;                              /* fresh：新建以后还没同步过 */
    uint32_t off, size, safe;                       /* safe：断电后还剩多少 */
    undo_t *undo;
};

static const char *const DIRNAME[PN_VOL_COUNT] = { "data", "sd" };
static const uint32_t BLOCK[PN_VOL_COUNT] = { 4096, 16384 };        /* 文件最少占这么多，目录也算一块 */

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static pn_file_t *s_open;
static int s_n_open, s_keep_no;
static bool s_mounted[PN_VOL_COUNT], s_usb, s_cut;
static uint64_t s_used[PN_VOL_COUNT];
static uint64_t s_cap[PN_VOL_COUNT] = { 0x1A0000, 480000000 };      /* 分区表里 storage 的大小；4 Gbit 的 SD NAND */

/* ==================== 路径 ==================== */

static int rel(char out[PATH_MAX_], pn_vol_t v, const char *p)
{
    while (*p == '/') p++;
    size_t n = strlen(p);
    while (n && p[n - 1] == '/') n--;
    if (n >= PATH_MAX_) return PN_E_TOOBIG;
    memcpy(out, p, n);
    out[n] = 0;
    for (const char *s = out; *s; ) {               /* 一段一段看：空的、. 和 .. 都不许，免得跑出自己的目录 */
        size_t k = strcspn(s, "/");
        if (!k || (k == 1 && s[0] == '.') || (k == 2 && s[0] == '.' && s[1] == '.')) return PN_E_ARG;
        s += k;
        if (*s) s++;
    }
    for (const char *s = out; *s; s++)
        if ((unsigned char)*s < 32 || *s == '\\' || (v == PN_VOL_SD && strchr(":*?\"<>|", *s))) { sim_bad("文件名里有不许用的字符：%s", out); return PN_E_ARG; }
    return PN_OK;
}

static void abs_of(char out[800], pn_vol_t v, const char *r) { snprintf(out, 800, "%s/%s%s%s", g_opt.data, DIRNAME[v], *r ? "/" : "", r); }
static uint64_t blocks(pn_vol_t v, uint64_t n) { return (n + BLOCK[v] - 1) / BLOCK[v] * BLOCK[v]; }
static bool junk(const char *n) { return !strcmp(n, ".") || !strcmp(n, "..") || !strcmp(n, ".DS_Store") || !strncmp(n, "._", 2); }  /* 访达留下的不算 */

/* 这个路径下面一共占多少；del = 顺手删掉 */
static uint64_t walk(pn_vol_t v, const char *abs, bool del)
{
    struct stat st;
    if (lstat(abs, &st)) return 0;
    uint64_t sum = S_ISDIR(st.st_mode) ? BLOCK[v] : blocks(v, (uint64_t)st.st_size);
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(abs);
        for (struct dirent *e; d && (e = readdir(d)); ) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            char p[1100];
            snprintf(p, sizeof p, "%s/%s", abs, e->d_name);
            uint64_t k = walk(v, p, del);
            if (!junk(e->d_name)) sum += k;
        }
        if (d) closedir(d);
        if (del) rmdir(abs);
    } else if (del) unlink(abs);
    return sum;
}

/* ==================== 故障 ==================== */

typedef enum { OP_META, OP_READ, OP_WRITE } op_t;

/* 返回 0 = 正常做；负数 = 该返回的错误。s_mu 不能拿着：慢的盘要睡一会儿 */
static int gate(pn_vol_t v, op_t op)
{
    sim_part_t part = v == PN_VOL_SD ? SIM_P_SD : SIM_P_FLASH;
    if (v == PN_VOL_SD && sim_role != PN_LANE_SD) sim_bad("在%s里碰了录音盘", sim_role == SIM_T_CORE ? "核心线程" : "别的工作线程");
    sim_fmode_t m = sim_fault(part);
    if (m == SIM_F_SLOW && op == OP_WRITE) {
        sim_loop_t *l = sim_lane_loop();
        if (l) sim_nap(l, sim_fault_ms(part)); else usleep((useconds_t)sim_fault_ms(part) * 1000);
    }
    if (m == SIM_F_DEAD || (m == SIM_F_WEAK && op == OP_WRITE) || sim_flaky(part)) return PN_E_IO;
    return PN_OK;
}

static int lock(pn_vol_t v)
{
    pthread_mutex_lock(&s_mu);
    if (s_mounted[v] && !s_cut) return PN_OK;
    if (!s_cut) sim_bad("盘还没挂上就来读写（%s）", DIRNAME[v]);
    pthread_mutex_unlock(&s_mu);
    return PN_E_STATE;
}
static int unlock(int r) { pthread_mutex_unlock(&s_mu); return r; }

static int err_of(int e) { return e == ENOENT || e == ENOTDIR ? PN_E_NOTFOUND : e == EEXIST || e == ENOTEMPTY ? PN_E_EXIST : e == ENOSPC ? PN_E_NOSPACE : e == EISDIR ? PN_E_STATE : PN_E_IO; }

static pn_file_t *open_at(pn_vol_t v, const char *r)                /* r 或它下面有没有开着的文件 */
{
    size_t n = strlen(r);
    for (pn_file_t *f = s_open; f; f = f->next) if (f->vol == v && !strncmp(f->path, r, n) && (!n || !f->path[n] || f->path[n] == '/')) return f;
    return NULL;
}

/* ==================== 挂载 ==================== */

bool sim_fs_sd_ok(void) { return sim_fault(SIM_P_SD) != SIM_F_DEAD; }

static int fs_mount(void *ctx, pn_vol_t v)
{
    (void)ctx;
    ON_WORKER();
    int r = PN_OK;
    if (v == PN_VOL_SD) {
        if (sim_fault(SIM_P_SD) != SIM_F_DEAD) r = gate(v, OP_META);
        else r = PN_E_NOTFOUND;
    }
    char a[800];
    abs_of(a, v, "");
    pthread_mutex_lock(&s_mu);
    if (!r && s_usb && v == PN_VOL_SD) r = PN_E_STATE;
    if (!r && !s_mounted[v]) { s_mounted[v] = true; s_used[v] = walk(v, a, false); }
    pthread_mutex_unlock(&s_mu);
    if (v == PN_VOL_SD) sim_post_cap(PN_CAP_SD, !r);
    return r;
}

static int fs_unmount(void *ctx, pn_vol_t v)
{
    (void)ctx;
    ON_WORKER();
    pthread_mutex_lock(&s_mu);
    if (open_at(v, "")) { sim_bad("还有文件没关就卸载：%s", open_at(v, "")->path); return unlock(PN_E_STATE); }
    s_mounted[v] = false;
    return unlock(PN_OK);
}

static int fs_format(void *ctx, pn_vol_t v)
{
    (void)ctx;
    ON_WORKER();
    if (v == PN_VOL_SD && !sim_fs_sd_ok()) return PN_E_NOTFOUND;
    int r = gate(v, OP_WRITE);
    if (r) return r;
    char a[800];
    abs_of(a, v, "");
    pthread_mutex_lock(&s_mu);
    if (open_at(v, "") || (s_usb && v == PN_VOL_SD)) return unlock(PN_E_STATE);
    walk(v, a, true);
    s_mounted[v] = sim_mkdirs(a);
    s_used[v] = BLOCK[v];
    bool ok = s_mounted[v];
    pthread_mutex_unlock(&s_mu);
    if (v == PN_VOL_SD) sim_post_cap(PN_CAP_SD, ok);
    return ok ? PN_OK : PN_E_IO;
}

static uint64_t left_of(pn_vol_t v)
{
    uint64_t cap = sim_fault(SIM_P_SD) == SIM_F_FULL && v == PN_VOL_SD ? s_used[v] : s_cap[v];
    return s_used[v] < cap ? cap - s_used[v] : 0;
}

static int fs_space(void *ctx, pn_vol_t v, uint64_t *total, uint64_t *free_)
{
    (void)ctx;
    ON_WORKER();
    int r = gate(v, OP_META);
    if (!r) r = lock(v);
    if (r) return r;
    if (total) *total = s_cap[v];
    if (free_) *free_ = left_of(v);
    return unlock(PN_OK);
}

void sim_fs_sd_space(uint64_t *total, uint64_t *left)               /* 自检用：不管挂没挂 */
{
    pthread_mutex_lock(&s_mu);
    *total = s_cap[PN_VOL_SD];
    *left = left_of(PN_VOL_SD);
    pthread_mutex_unlock(&s_mu);
}

/* ==================== 读写 ==================== */

static void stamp(pn_file_t *f)                                     /* 时间按背夹自己的钟，不按电脑的 */
{
    bool ok;
    int64_t e = sim_epoch(&ok);
    struct timeval t[2] = { { ok ? e / 1000 : 0, 0 }, { ok ? e / 1000 : 0, 0 } };
    futimes(f->fd, t);
}

static void settled(pn_file_t *f)                                   /* 现在的内容就是断电后的内容 */
{
    for (undo_t *u; (u = f->undo); ) { f->undo = u->next; free(u); }
    if (f->keep[0]) {
        char a[800];
        snprintf(a, sizeof a, "%s/.sim/keep/%s", g_opt.data, f->keep);
        unlink(a);
        f->keep[0] = 0;
    }
    f->safe = f->size; f->fresh = false;
    if (f->dirty) stamp(f);
    f->dirty = false;
}

static pn_file_t *fs_open(void *ctx, pn_vol_t v, const char *path, pn_omode_t mode)
{
    (void)ctx;
    ON_WORKER();
    char r[PATH_MAX_], a[800], k[800];
    bool make = mode == PN_O_WRITE || mode == PN_O_APPEND;
    if (rel(r, v, path) || !*r || gate(v, make ? OP_WRITE : OP_META) || lock(v)) return NULL;
    abs_of(a, v, r);
    struct stat st;
    bool had = !stat(a, &st);
    if ((had && S_ISDIR(st.st_mode)) || (!had && !make)) { unlock(0); return NULL; }
    if (had && make && open_at(v, r)) sim_bad("同一个文件同时开了两次，还要写：%s", r);
    pn_file_t *f = calloc(1, sizeof *f);
    f->vol = v; f->mode = mode; f->fresh = !had;
    snprintf(f->path, sizeof f->path, "%s", r);
    if (had && mode == PN_O_WRITE) {
        char name[sizeof f->keep];
        snprintf(name, sizeof name, "%d", ++s_keep_no);
        snprintf(k, sizeof k, "%s/.sim/keep/%s", g_opt.data, name);
        if (!rename(a, k)) {
            snprintf(f->keep, sizeof f->keep, "%s", name);
            f->fresh = true;
            s_used[v] -= blocks(v, (uint64_t)st.st_size);
        }
    }
    f->fd = open(a, mode == PN_O_READ ? O_RDONLY | O_CLOEXEC : O_RDWR | O_CLOEXEC | (make ? O_CREAT : 0) | (mode == PN_O_WRITE ? O_TRUNC : 0), 0600);
    if (f->fd < 0) {                                                /* 多半是上级目录不存在 */
        free(f);
        unlock(0);
        return NULL;
    }
    f->size = f->safe = had && mode != PN_O_WRITE ? (uint32_t)st.st_size : 0;
    f->off = mode == PN_O_APPEND ? f->size : 0;
    f->dirty = f->fresh;
    f->next = s_open; s_open = f;
    if (++s_n_open > OPEN_MAX_) sim_bad("同时开了 %d 个文件", s_n_open);
    unlock(0);
    return f;
}

static int fs_read(void *ctx, pn_file_t *f, void *buf, size_t n)
{
    (void)ctx;
    ON_WORKER();
    int r = gate(f->vol, OP_READ);
    if (!r) r = lock(f->vol);
    if (r) return r;
    ssize_t k = pread(f->fd, buf, n, f->off);
    if (k > 0) f->off += (uint32_t)k;
    sim_fmode_t m = sim_fault(f->vol == PN_VOL_SD ? SIM_P_SD : SIM_P_FLASH);
    if (m == SIM_F_NOISY) for (ssize_t i = 0; i < k; i += 512) ((uint8_t *)buf)[i] ^= 0x41;    /* 读出来不报错，但内容是坏的 */
    return unlock(k < 0 ? PN_E_IO : (int)k);
}

static int fs_write(void *ctx, pn_file_t *f, const void *buf, size_t n)
{
    (void)ctx;
    ON_WORKER();
    if (f->mode == PN_O_READ) { sim_bad("往只读打开的文件里写：%s", f->path); return PN_E_STATE; }
    int r = gate(f->vol, OP_WRITE);
    if (!r) r = lock(f->vol);
    if (r) return r;
    if (f->mode == PN_O_APPEND) f->off = f->size;
    uint32_t end = f->off + (uint32_t)n, size = end > f->size ? end : f->size;
    uint64_t more = blocks(f->vol, size) - blocks(f->vol, f->size);
    bool full = f->vol == PN_VOL_SD && sim_fault(SIM_P_SD) == SIM_F_FULL;
    if (more && (full || s_used[f->vol] + more > s_cap[f->vol])) return unlock(PN_E_NOSPACE);
    if (f->off < f->safe && n) {                                    /* 改的是同步过的部分：留一份旧的 */
        uint32_t k = (end < f->safe ? end : f->safe) - f->off;
        undo_t *u = malloc(sizeof *u + k);
        u->off = f->off; u->n = k; u->next = f->undo;
        if (pread(f->fd, u->d, k, f->off) == (ssize_t)k) f->undo = u; else free(u);
    }
    if (pwrite(f->fd, buf, n, f->off) != (ssize_t)n) return unlock(err_of(errno));
    f->off = end; f->size = size; f->dirty = true;
    s_used[f->vol] += more;
    return unlock(PN_OK);
}

static int fs_seek(void *ctx, pn_file_t *f, uint32_t off) { (void)ctx; ON_WORKER(); f->off = off; return PN_OK; }

static int fs_sync(void *ctx, pn_file_t *f)
{
    (void)ctx;
    ON_WORKER();
    int r = gate(f->vol, OP_WRITE);
    if (!r) r = lock(f->vol);
    if (r) return r;
    settled(f);
    return unlock(PN_OK);
}

/* 从登记表里拿掉、放掉内存 */
static void drop(pn_file_t *f)
{
    for (pn_file_t **p = &s_open; *p; p = &(*p)->next) if (*p == f) { *p = f->next; s_n_open--; break; }
    for (undo_t *u; (u = f->undo); ) { f->undo = u->next; free(u); }
    close(f->fd);
    free(f);
}

static int fs_close(void *ctx, pn_file_t *f)
{
    (void)ctx;
    ON_WORKER();
    int r = f->dirty ? gate(f->vol, OP_WRITE) : PN_OK;
    pthread_mutex_lock(&s_mu);
    if (!s_cut) {                                                   /* 断电以后已经回到同步过的样子，不许再动 */
        if (!r) settled(f);
        drop(f);
    }
    return unlock(r);
}

/* ==================== 目录 ==================== */

static int move(pn_vol_t v, const char *from, const char *to, bool over)
{
    char a[PATH_MAX_], b[PATH_MAX_], pa[800], pb[800];
    int r = rel(a, v, from);
    if (!r) r = rel(b, v, to);
    if (!r && (!*a || !*b)) r = PN_E_ARG;
    if (!r) r = gate(v, OP_WRITE);
    if (!r) r = lock(v);
    if (r) return r;
    if (open_at(v, a)) sim_bad("给一个还开着的文件改名：%s", a);
    abs_of(pa, v, a);
    abs_of(pb, v, b);
    struct stat st;
    bool had = !lstat(pb, &st);
    if (had && !over) return unlock(PN_E_EXIST);
    if (had && open_at(v, b)) sim_bad("盖掉一个还开着的文件：%s", b);
    if (rename(pa, pb)) return unlock(err_of(errno));
    if (had) s_used[v] -= blocks(v, (uint64_t)st.st_size);
    return unlock(PN_OK);
}
static int fs_rename(void *ctx, pn_vol_t v, const char *from, const char *to) { (void)ctx; ON_WORKER(); return move(v, from, to, false); }
static int fs_replace(void *ctx, pn_vol_t v, const char *from, const char *to)
{
    (void)ctx;
    ON_WORKER();
    if (v == PN_VOL_SD) { sim_bad("录音盘上不许用 replace：FAT 的改名断电不安全"); return PN_E_UNSUPPORTED; }
    return move(v, from, to, true);
}

static int erase(pn_vol_t v, const char *path, bool tree)
{
    char r[PATH_MAX_], a[800];
    int e = rel(r, v, path);
    if (!e && !*r) e = PN_E_ARG;
    if (!e) e = gate(v, OP_WRITE);
    if (!e) e = lock(v);
    if (e) return e;
    if (open_at(v, r)) sim_bad("删一个还开着的文件：%s", r);
    abs_of(a, v, r);
    struct stat st;
    if (lstat(a, &st)) return unlock(PN_E_NOTFOUND);
    if (S_ISDIR(st.st_mode) && !tree) return unlock(PN_E_STATE);
    s_used[v] -= walk(v, a, true);
    return unlock(PN_OK);
}
static int fs_unlink(void *ctx, pn_vol_t v, const char *path) { (void)ctx; ON_WORKER(); return erase(v, path, false); }
static int fs_rmtree(void *ctx, pn_vol_t v, const char *path) { (void)ctx; ON_WORKER(); return erase(v, path, true); }

static int fs_mkdirs(void *ctx, pn_vol_t v, const char *path)
{
    (void)ctx;
    ON_WORKER();
    char r[PATH_MAX_], a[800];
    int e = rel(r, v, path);
    if (!e) e = gate(v, OP_META);
    if (!e) e = lock(v);
    if (e) return e;
    for (char *s = r; *s; ) {
        s += strcspn(s, "/");
        char c = *s;
        *s = 0;
        abs_of(a, v, r);
        struct stat st;
        if (!stat(a, &st)) { if (!S_ISDIR(st.st_mode)) return unlock(PN_E_EXIST); }
        else if (s_used[v] + BLOCK[v] > s_cap[v]) return unlock(PN_E_NOSPACE);
        else if (mkdir(a, 0700)) return unlock(err_of(errno));
        else s_used[v] += BLOCK[v];
        *s = c;
        if (c) s++;
    }
    return unlock(PN_OK);
}

static pn_stat_t stat_of(const struct stat *s) { return (pn_stat_t){ .size = S_ISDIR(s->st_mode) ? 0 : (uint32_t)s->st_size, .mtime = (int64_t)s->st_mtime * 1000, .dir = S_ISDIR(s->st_mode) }; }

static int fs_stat(void *ctx, pn_vol_t v, const char *path, pn_stat_t *st)
{
    (void)ctx;
    ON_WORKER();
    char r[PATH_MAX_], a[800];
    int e = rel(r, v, path);
    if (!e) e = gate(v, OP_META);
    if (!e) e = lock(v);
    if (e) return e;
    struct stat s;
    abs_of(a, v, r);
    if (stat(a, &s)) return unlock(err_of(errno));
    if (st) *st = stat_of(&s);
    return unlock(PN_OK);
}

static int fs_list(void *ctx, pn_vol_t v, const char *path, pn_dir_cb_t cb, void *u)
{
    (void)ctx;
    ON_WORKER();
    char r[PATH_MAX_], a[800], p[1100];
    int e = rel(r, v, path);
    if (!e) e = gate(v, OP_META);
    if (!e) e = lock(v);
    if (e) return e;
    abs_of(a, v, r);
    unlock(0);                                                      /* 回调里可能接着调别的文件函数 */
    DIR *d = opendir(a);
    if (!d) return err_of(errno);
    for (struct dirent *x; (x = readdir(d)); ) {
        struct stat s;
        snprintf(p, sizeof p, "%s/%s", a, x->d_name);
        if (junk(x->d_name) || stat(p, &s)) continue;
        pn_stat_t st = stat_of(&s);
        if (cb(u, x->d_name, &st)) break;
    }
    closedir(d);
    return PN_OK;
}

const pn_fs_port_t sim_fs = {
    .mount = fs_mount, .unmount = fs_unmount, .format = fs_format, .space = fs_space, .open = fs_open, .read = fs_read, .write = fs_write,
    .seek = fs_seek, .sync = fs_sync, .close = fs_close, .rename_ = fs_rename, .replace = fs_replace, .unlink_ = fs_unlink, .rmtree = fs_rmtree,
    .mkdirs = fs_mkdirs, .stat_ = fs_stat, .list = fs_list,
};

/* ==================== 平台自己用的 ==================== */

void sim_fs_init(void)
{
    char a[800];
    for (int v = 0; v < PN_VOL_COUNT; v++) { abs_of(a, (pn_vol_t)v, ""); sim_mkdirs(a); }
    snprintf(a, sizeof a, "%s/kv", g_opt.data);
    sim_mkdirs(a);
    snprintf(a, sizeof a, "%s/.sim/keep", g_opt.data);
    walk(PN_VOL_DATA, a, true);                                     /* 上次被强杀时留下的旧内容：新的已经写在原处，这些不要了 */
    sim_mkdirs(a);
    abs_of(a, PN_VOL_DATA, "");
    s_used[PN_VOL_DATA] = walk(PN_VOL_DATA, a, false);
    s_mounted[PN_VOL_DATA] = true;                                  /* 真机上片内盘也是核心起来之前就挂好的 */
}

void sim_fs_cut(void)
{
    pthread_mutex_lock(&s_mu);
    s_cut = true;
    while (s_open) {
        pn_file_t *f = s_open;
        char a[800], k[800];
        abs_of(a, f->vol, f->path);
        if (f->fresh) {
            unlink(a);
            snprintf(k, sizeof k, "%s/.sim/keep/%s", g_opt.data, f->keep);
            if (f->keep[0]) rename(k, a);
        } else if (f->mode != PN_O_READ) {
            for (undo_t *u = f->undo; u; u = u->next) (void)!pwrite(f->fd, u->d, u->n, u->off);
            (void)!ftruncate(f->fd, f->safe);
        }
        drop(f);
    }
    pthread_mutex_unlock(&s_mu);
}

int sim_fs_load(pn_vol_t v, const char *path, uint8_t **buf, size_t *n)
{
    pn_file_t *f = fs_open(NULL, v, path, PN_O_READ);
    if (!f) return PN_E_NOTFOUND;
    *buf = malloc(f->size + 1u);
    int k = fs_read(NULL, f, *buf, f->size);
    fs_close(NULL, f);
    if (k < 0) { free(*buf); return PN_E_IO; }
    *n = (size_t)k;
    return PN_OK;
}

bool sim_fs_mounted(pn_vol_t v) { pthread_mutex_lock(&s_mu); bool m = s_mounted[v]; pthread_mutex_unlock(&s_mu); return m; }
void sim_fs_usb(bool on) { pthread_mutex_lock(&s_mu); s_usb = on; pthread_mutex_unlock(&s_mu); }
void sim_fs_sd_cap(uint64_t bytes) { pthread_mutex_lock(&s_mu); s_cap[PN_VOL_SD] = bytes; pthread_mutex_unlock(&s_mu); }

void sim_fs_save(cJSON *w) { cJSON_AddNumberToObject(w, "sd_cap", (double)s_cap[PN_VOL_SD]); }
void sim_fs_load_world(const cJSON *w) { const cJSON *v = cJSON_GetObjectItem(w, "sd_cap"); if (v) s_cap[PN_VOL_SD] = (uint64_t)v->valuedouble; }

void sim_fs_state(cJSON *sim)
{
    cJSON *o = cJSON_AddObjectToObject(sim, "fs");
    pthread_mutex_lock(&s_mu);
    for (int v = 0; v < PN_VOL_COUNT; v++) {
        cJSON *d = cJSON_AddObjectToObject(o, DIRNAME[v]);
        cJSON_AddBoolToObject(d, "mounted", s_mounted[v]);
        cJSON_AddNumberToObject(d, "used", (double)s_used[v]);
        cJSON_AddNumberToObject(d, "cap", (double)s_cap[v]);
    }
    cJSON_AddBoolToObject(o, "usb", s_usb);
    cJSON_AddNumberToObject(o, "open", s_n_open);
    pthread_mutex_unlock(&s_mu);
}
