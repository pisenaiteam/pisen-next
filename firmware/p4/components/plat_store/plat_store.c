#include "plat_store.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "bsp.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sd_card.h"
#include "store_err.h"
#include "store_path.h"

#define DATA_BASE  "/data"
#define DATA_LABEL "storage"     /* 分区名，见 p4/partitions.csv */
#define RM_DEPTH   8             /* rmtree 最多往下几层。现在最深的是 rec/月/场/文件（调研 03 §4.4） */
#define RM_BATCH   1024          /* rmtree 一批先记下多少字节的名字再动手删 */

static const char *TAG = "store";

struct pn_file { int fd; pn_vol_t vol; };

/* 每个盘一把递归锁：HTTP 在网络线程里读录音，同时 SD 线程可能要卸载；list 的回调里又会接着调别的函数。
 * 读写不拿锁，靠「有文件开着就不许卸载」。 */
static struct {
    const char *base;
    SemaphoreHandle_t mtx;
    bool mounted;
    atomic_int open;
} s_vol[PN_VOL_COUNT] = { [PN_VOL_DATA] = { .base = DATA_BASE }, [PN_VOL_SD] = { .base = SD_BASE } };

static void lock(pn_vol_t v) { xSemaphoreTakeRecursive(s_vol[v].mtx, portMAX_DELAY); }
static int unlock(pn_vol_t v, int r) { xSemaphoreGiveRecursive(s_vol[v].mtx); return r; }

/* 查路径、锁盘、看挂上没有。返回 PN_OK 时锁还拿着，用 unlock 交回去 */
static int enter(pn_vol_t v, const char *path, char full[STORE_FULL_MAX])
{
    int r = path ? store_path_join(full, s_vol[v].base, path, v == PN_VOL_SD) : PN_OK;
    if (r != PN_OK) return r;
    lock(v);
    return s_vol[v].mounted ? PN_OK : unlock(v, PN_E_STATE);
}

/* ---------- 挂载 ---------- */

/* LittleFS 的两个超级块里，偏移 8 的地方必有 "littlefs"（它的 SPEC.md）。两块都没有 = 从来没格式化成过，没有数据可丢 */
static bool data_never_formatted(void)
{
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, DATA_LABEL);
    if (!p) return false;
    char m[8];
    for (int i = 0; i < 2; i++)
        if (esp_partition_read(p, i * p->erase_size + 8, m, sizeof m) != ESP_OK || !memcmp(m, "littlefs", sizeof m)) return false;
    return true;
}

static int data_mount(void)
{
    const esp_vfs_littlefs_conf_t c = { .base_path = DATA_BASE, .partition_label = DATA_LABEL };
    esp_err_t e = ESP_OK;
    if (data_never_formatted()) {
        ESP_LOGW(TAG, "数据分区是空的，第一次格式化");
        e = esp_littlefs_format(DATA_LABEL);
    }
    if (e == ESP_OK) e = esp_vfs_littlefs_register(&c);
    if (e != ESP_OK) ESP_LOGE(TAG, "数据分区挂不上：%s", esp_err_to_name(e));
    return store_err_esp(e);
}

static int fs_mount(void *ctx, pn_vol_t v)
{
    lock(v);
    if (s_vol[v].mounted) return unlock(v, PN_OK);
    int r = v == PN_VOL_SD ? sd_card_mount() : data_mount();
    s_vol[v].mounted = r == PN_OK;
    if (v == PN_VOL_SD && plat_cap_get(PN_CAP_SD) != s_vol[v].mounted) plat_cap(PN_CAP_SD, s_vol[v].mounted);
    return unlock(v, r);
}

static int fs_unmount(void *ctx, pn_vol_t v)
{
    lock(v);
    if (!s_vol[v].mounted) return unlock(v, PN_OK);
    if (atomic_load(&s_vol[v].open)) return unlock(v, PN_E_STATE);
    s_vol[v].mounted = false;
    return unlock(v, v == PN_VOL_SD ? sd_card_unmount() : store_err_esp(esp_vfs_littlefs_unregister(DATA_LABEL)));
}

static int fs_format(void *ctx, pn_vol_t v)
{
    lock(v);
    if (atomic_load(&s_vol[v].open)) return unlock(v, PN_E_STATE);
    int r;
    if (v == PN_VOL_SD) r = sd_card_format();
    else {
        if (s_vol[v].mounted) esp_vfs_littlefs_unregister(DATA_LABEL);
        r = store_err_esp(esp_littlefs_format(DATA_LABEL));
        if (r == PN_OK) r = data_mount();
    }
    s_vol[v].mounted = r == PN_OK;
    if (v == PN_VOL_SD && plat_cap_get(PN_CAP_SD) != s_vol[v].mounted) plat_cap(PN_CAP_SD, s_vol[v].mounted);
    return unlock(v, r);
}

static int fs_space(void *ctx, pn_vol_t v, uint64_t *total, uint64_t *free_)
{
    int r = enter(v, NULL, NULL);
    if (r) return r;
    uint64_t t = 0, f = 0;
    esp_err_t e;
    if (v == PN_VOL_SD) e = esp_vfs_fat_info(SD_BASE, &t, &f);
    else {
        size_t tt = 0, uu = 0;
        e = esp_littlefs_info(DATA_LABEL, &tt, &uu);
        t = tt; f = tt - uu;
    }
    if (total) *total = t;
    if (free_) *free_ = f;
    return unlock(v, store_err_esp(e));
}

/* ---------- 文件 ---------- */

static pn_file_t *fs_open(void *ctx, pn_vol_t v, const char *path, pn_omode_t mode)
{
    static const int FL[] = { [PN_O_READ] = O_RDONLY, [PN_O_WRITE] = O_WRONLY | O_CREAT | O_TRUNC, [PN_O_APPEND] = O_WRONLY | O_CREAT | O_APPEND, [PN_O_RDWR] = O_RDWR };
    char p[STORE_FULL_MAX];
    if (enter(v, path, p)) return NULL;
    pn_file_t *f = malloc(sizeof *f);
    int fd = f ? open(p, FL[mode], 0666) : -1;
    if (fd < 0) { free(f); unlock(v, 0); return NULL; }
    *f = (pn_file_t){ .fd = fd, .vol = v };
    atomic_fetch_add(&s_vol[v].open, 1);
    unlock(v, 0);
    return f;
}

static int fs_read(void *ctx, pn_file_t *f, void *buf, size_t n)
{
    ssize_t k = read(f->fd, buf, n);
    return k < 0 ? store_err_errno(errno) : (int)k;
}

static int fs_write(void *ctx, pn_file_t *f, const void *buf, size_t n)
{
    /* 写满、出错时 FATFS 会先返回写进去的那一部分，再写一次才报原因 */
    for (const uint8_t *p = buf; n; ) {
        ssize_t k = write(f->fd, p, n);
        if (k <= 0) return k ? store_err_errno(errno) : PN_E_IO;
        p += k; n -= (size_t)k;
    }
    return PN_OK;
}

static int fs_seek(void *ctx, pn_file_t *f, uint32_t off) { return lseek(f->fd, (off_t)off, SEEK_SET) < 0 ? store_err_errno(errno) : PN_OK; }
static int fs_sync(void *ctx, pn_file_t *f) { return fsync(f->fd) ? store_err_errno(errno) : PN_OK; }

static int fs_close(void *ctx, pn_file_t *f)
{
    int r = close(f->fd) ? store_err_errno(errno) : PN_OK;
    atomic_fetch_sub(&s_vol[f->vol].open, 1);
    free(f);
    return r;
}

/* ---------- 目录 ---------- */

static bool exists(const char *p) { struct stat st; return stat(p, &st) == 0; }
static bool is_dir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }

static int fs_rename(void *ctx, pn_vol_t v, const char *from, const char *to)
{
    char a[STORE_FULL_MAX], b[STORE_FULL_MAX];
    int r = store_path_join(b, s_vol[v].base, to, v == PN_VOL_SD);
    if (r || (r = enter(v, from, a))) return r;
    if (exists(b)) return unlock(v, PN_E_EXIST);      /* LittleFS 会直接盖掉 */
    return unlock(v, rename(a, b) ? store_err_errno(errno) : PN_OK);
}

static int fs_replace(void *ctx, pn_vol_t v, const char *from, const char *to)
{
    /* FAT 只能先删再改名，中间断电两个名字都没了（IDF fatfs/Kconfig 的说明，调研 03 §4.6）。
     * 录音盘上的元数据用 a / b 两份轮着写，不走这里 */
    if (v == PN_VOL_SD) return PN_E_UNSUPPORTED;
    char a[STORE_FULL_MAX], b[STORE_FULL_MAX];
    int r = store_path_join(b, s_vol[v].base, to, false);
    if (r || (r = enter(v, from, a))) return r;
    return unlock(v, rename(a, b) ? store_err_errno(errno) : PN_OK);
}

static int fs_unlink(void *ctx, pn_vol_t v, const char *path)
{
    char p[STORE_FULL_MAX];
    int r = enter(v, path, p);
    if (r) return r;
    return unlock(v, unlink(p) ? store_err_errno(errno) : PN_OK);
}

/* 边删边读目录，两种文件系统都不保证不漏，所以先记一批名字、关掉目录、再删，删完回头再读 */
static int rm_dir(char *path, int depth)
{
    size_t base = strlen(path);
    char *names = depth < RM_DEPTH ? plat_psram(RM_BATCH) : NULL;
    if (!names) return depth < RM_DEPTH ? PN_E_NOMEM : PN_E_TOOBIG;
    int r = PN_OK;
    for (size_t used = 1; used && r == PN_OK; ) {
        DIR *d = opendir(path);
        if (!d) { r = store_err_errno(errno); break; }
        used = 0;
        for (struct dirent *e; (e = readdir(d)); ) {
            size_t n = strlen(e->d_name) + 2;          /* 首字节记是不是目录 */
            if (used + n > RM_BATCH) break;
            names[used] = e->d_type == DT_DIR;
            memcpy(names + used + 1, e->d_name, n - 1);
            used += n;
        }
        closedir(d);
        for (size_t i = 0; i < used && r == PN_OK; i += strlen(names + i + 1) + 2) {
            if (snprintf(path + base, STORE_FULL_MAX - base, "/%s", names + i + 1) >= (int)(STORE_FULL_MAX - base)) r = PN_E_TOOBIG;
            else if (names[i]) r = rm_dir(path, depth + 1);
            else if (unlink(path)) r = store_err_errno(errno);
            path[base] = 0;
        }
    }
    plat_free(names);
    if (r == PN_OK && rmdir(path)) r = store_err_errno(errno);
    return r;
}

static int fs_rmtree(void *ctx, pn_vol_t v, const char *path)
{
    char p[STORE_FULL_MAX];
    int r = enter(v, path, p);
    if (r) return r;
    if (!strcmp(p, s_vol[v].base)) return unlock(v, PN_E_ARG);      /* 清空整个盘用 format */
    if (!is_dir(p)) return unlock(v, unlink(p) ? store_err_errno(errno) : PN_OK);
    return unlock(v, rm_dir(p, 0));
}

static int fs_mkdirs(void *ctx, pn_vol_t v, const char *path)
{
    char p[STORE_FULL_MAX];
    int r = enter(v, path, p);
    if (r) return r;
    for (char *q = p + strlen(s_vol[v].base); r == PN_OK && q && *q; ) {
        q = strchr(q + 1, '/');
        if (q) *q = 0;
        if (!is_dir(p)) {
            if (mkdir(p, 0777)) r = v == PN_VOL_SD && errno == EACCES ? PN_E_NOSPACE : store_err_errno(errno);   /* FAT 写满时建目录报的是「拒绝」 */
        }
        if (q) *q = '/';
    }
    return unlock(v, r);
}

static void to_stat(const struct stat *s, pn_stat_t *o) { *o = (pn_stat_t){ .size = (uint32_t)s->st_size, .mtime = (int64_t)s->st_mtime * 1000, .dir = S_ISDIR(s->st_mode) }; }

static int fs_stat(void *ctx, pn_vol_t v, const char *path, pn_stat_t *st)
{
    char p[STORE_FULL_MAX];
    struct stat s;
    int r = enter(v, path, p);
    if (r) return r;
    if (stat(p, &s)) return unlock(v, store_err_errno(errno));
    if (st) to_stat(&s, st);
    return unlock(v, PN_OK);
}

static int fs_list(void *ctx, pn_vol_t v, const char *path, pn_dir_cb_t cb, void *u)
{
    char p[STORE_FULL_MAX];
    int r = enter(v, path, p);
    if (r) return r;
    DIR *d = opendir(p);
    if (!d) return unlock(v, store_err_errno(errno));
    size_t base = strlen(p);
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) { r = errno ? store_err_errno(errno) : PN_OK; break; }
        struct stat s;
        pn_stat_t st;
        /* 长到核心自己都打不开的名字，跳过 */
        if (snprintf(p + base, sizeof p - base, "/%s", e->d_name) >= (int)(sizeof p - base)) continue;
        if (stat(p, &s)) { r = store_err_errno(errno); break; }
        to_stat(&s, &st);
        if (cb(u, e->d_name, &st)) break;
    }
    closedir(d);
    return unlock(v, r);
}

static const pn_fs_port_t PORT = {
    .mount = fs_mount, .unmount = fs_unmount, .format = fs_format, .space = fs_space,
    .open = fs_open, .read = fs_read, .write = fs_write, .seek = fs_seek, .sync = fs_sync, .close = fs_close,
    .rename_ = fs_rename, .replace = fs_replace, .unlink_ = fs_unlink, .rmtree = fs_rmtree, .mkdirs = fs_mkdirs, .stat_ = fs_stat, .list = fs_list,
};

const pn_fs_port_t *plat_store_port(void) { return &PORT; }
void plat_store_sd_info(plat_sd_info_t *out) { sd_card_info(out); }

/* 关机、重启、深睡之前。核心应该已经停了录音、关了文件；没关也只能到此为止，同步过的都在 */
static void sd_quiet(void *u)
{
    lock(PN_VOL_SD);        /* 别人正在挂载的话，等它做完 */
    sd_card_stop();
    unlock(PN_VOL_SD, 0);
}

esp_err_t plat_store_init(void)
{
    for (int v = 0; v < PN_VOL_COUNT; v++)
        if (!(s_vol[v].mtx = xSemaphoreCreateRecursiveMutex())) return ESP_ERR_NO_MEM;
    fs_mount(NULL, PN_VOL_DATA);
    esp_err_t e = sd_card_init();
    if (e == ESP_OK) bsp_on_quiet(BSP_QUIET_SD, sd_quiet, NULL);
    return e;
}
