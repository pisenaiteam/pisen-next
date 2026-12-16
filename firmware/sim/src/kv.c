/* kv.c —— 小数据（真机是 NVS）：一个键一个文件，先写临时文件再改名，所以断电只会是旧的或新的。
 * 里面有绑定密钥和 Wi-Fi 密码，目录只许自己读，内容绝不进日志和 /state。 */
#include "sim.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;

static int path_of(char out[640], const char *key)
{
    size_t n = strlen(key);
    if (n > 15) sim_bad("小数据的键名超过 15 个字符：%s", key);
    if (!n || n > 15 || key[0] == '.' || strspn(key, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.") != n) return PN_E_ARG;
    snprintf(out, 640, "%s/kv/%s", g_opt.data, key);
    return PN_OK;
}

static int kv_get(void *ctx, const char *key, void *buf, size_t *len)
{
    (void)ctx;
    ON_WORKER();
    char p[640];
    int r = path_of(p, key);
    if (r) return r;
    pthread_mutex_lock(&s_mu);
    size_t n;
    uint8_t *d = sim_read_file(p, &n);
    pthread_mutex_unlock(&s_mu);
    if (!d) return PN_E_NOTFOUND;
    if (n > *len) r = PN_E_TOOBIG;
    else { memcpy(buf, d, n); *len = n; }
    free(d);
    return r;
}

static int kv_set(void *ctx, const char *key, const void *buf, size_t len)
{
    (void)ctx;
    ON_WORKER();
    char p[640];
    int r = path_of(p, key);
    if (r) return r;
    sim_fmode_t m = sim_fault(SIM_P_FLASH);
    if (m == SIM_F_DEAD || m == SIM_F_WEAK || sim_flaky(SIM_P_FLASH)) return PN_E_IO;
    pthread_mutex_lock(&s_mu);
    bool ok = sim_write_file(p, buf, len);
    pthread_mutex_unlock(&s_mu);
    return ok ? PN_OK : PN_E_IO;
}

static int kv_del(void *ctx, const char *key)
{
    (void)ctx;
    ON_WORKER();
    char p[640];
    int r = path_of(p, key);
    if (r) return r;
    pthread_mutex_lock(&s_mu);
    r = unlink(p) ? errno == ENOENT ? PN_E_NOTFOUND : PN_E_IO : PN_OK;
    pthread_mutex_unlock(&s_mu);
    return r;
}

static int kv_wipe(void *ctx, const char *const *keep, size_t n_keep)
{
    (void)ctx;
    ON_WORKER();
    char p[640];
    snprintf(p, sizeof p, "%s/kv", g_opt.data);
    pthread_mutex_lock(&s_mu);
    DIR *d = opendir(p);
    int r = d ? PN_OK : PN_E_IO;
    for (struct dirent *e; d && (e = readdir(d)); ) {
        bool k = e->d_name[0] == '.';
        for (size_t i = 0; i < n_keep && !k; i++) k = !strcmp(keep[i], e->d_name);
        snprintf(p, sizeof p, "%s/kv/%.100s", g_opt.data, e->d_name);
        if (!k && unlink(p)) r = PN_E_IO;
    }
    if (d) closedir(d);
    pthread_mutex_unlock(&s_mu);
    return r;
}

const pn_kv_port_t sim_kv = { .get = kv_get, .set = kv_set, .del = kv_del, .wipe = kv_wipe };

/* ==================== 平台自己读写文件 ==================== */

uint8_t *sim_read_file(const char *abs, size_t *n)
{
    int fd = open(abs, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0) return NULL;
    uint8_t *d = fstat(fd, &st) ? NULL : malloc((size_t)st.st_size + 1);
    size_t at = 0;
    for (ssize_t k; d && at < (size_t)st.st_size && (k = read(fd, d + at, (size_t)st.st_size - at)) > 0; ) at += (size_t)k;
    close(fd);
    if (!d) return NULL;
    d[at] = 0;
    if (n) *n = at;
    return d;
}

bool sim_write_file(const char *abs, const void *buf, size_t n)
{
    char t[700];
    snprintf(t, sizeof t, "%s.tmp~", abs);
    int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    bool ok = true;
    for (size_t at = 0; at < n && ok; ) {
        ssize_t k = write(fd, (const uint8_t *)buf + at, n - at);
        if (k <= 0) ok = false; else at += (size_t)k;
    }
    close(fd);
    ok = ok && !rename(t, abs);
    if (!ok) unlink(t);
    return ok;
}

bool sim_mkdirs(const char *abs)
{
    char p[700];
    snprintf(p, sizeof p, "%s", abs);
    for (char *s = p + 1; ; s++) {
        if (*s != '/' && *s) continue;
        char k = *s;
        *s = 0;
        if (mkdir(p, 0700) && errno != EEXIST) return false;
        *s = k;
        if (!k) return true;
    }
}
