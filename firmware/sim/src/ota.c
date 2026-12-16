/*
 * ota.c —— 升级。槽位是 <数据目录>/.sim/ota 里的文件；真的写、真的读回来验、真的换槽和退回。
 * 换槽以后跑的程序当然还是电脑上这一份，变的是版本号和 on_trial。规矩照 p4/components/plat_ota。
 *
 * 版本号从包里读：真的 ESP 镜像，或者开头写着「PNSIM 1.2.3」加换行的任何文件——测试用后一种，几十个字节就能走完全程。
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "host_crypto.h"
#include "sim_io.h"

enum { P4 = 1, C6, RES };
enum { SURE = 0 /* 确认过 */, FRESH /* 装好了，等重启 */, TRIAL /* 正在试运行 */ };
#define BLK    65536u                                               /* 断点只记到整块 */
#define VER0   "0.1.0"                                              /* 出厂固件，同 c6/CMakeLists.txt 的 PROJECT_VER */
#define C6_SLOT_MAX 0x1E0000u

static const uint32_t MAX[] = { 0, 0x480000, 0x200000, 0x300000 };  /* p4/partitions.csv */

/* 存盘的：断电也在 */
static struct { int run, boot, trial; struct { int target, slot; uint32_t size, done; } mark; char ver[4][24]; } s_st = { .ver = { "", VER0, VER0, VER0 } };
/* 这一次的 */
static struct { int target, slot, fd; uint32_t size, got; bool fin; } s = { .fd = -1 };
/* 升级的活都在同一条工人线程里，它自己读不用锁；写，和别的线程来看，要锁 */
static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;

static void path(char p[640], const char *name) { snprintf(p, 640, "%s/.sim/ota/%s", g_opt.data, name); }
static void slot_path(char p[640], int target, int slot)
{
    char n[16];
    snprintf(n, sizeof n, "%s_%d.bin", target == P4 ? "p4" : target == C6 ? "c6" : "res", slot);
    path(p, n);
}

static bool ver_of(int target, int slot, char out[24])
{
    char p[640];
    uint8_t h[80] = { 0 };
    slot_path(p, target, slot);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd < 0 ? 0 : read(fd, h, sizeof h);
    if (fd >= 0) close(fd);
    const char *v = NULL;
    if (n == sizeof h && h[0] == 0xE9 && !memcmp(h + 32, "\x32\x54\xCD\xAB", 4)) v = (char *)h + 48;       /* esp_app_desc_t */
    else if (n > 6 && !memcmp(h, "PNSIM ", 6)) v = (char *)h + 6;
    if (!v) return false;
    snprintf(out, 24, "%.*s", (int)strnlen(v, strcspn(v, "\r\n ")), v);
    return out[0] != 0;
}

static void save(void)
{
    char p[640];
    cJSON *o = cJSON_CreateObject(), *m = cJSON_AddObjectToObject(o, "mark");
    cJSON_AddNumberToObject(o, "run", s_st.run);
    cJSON_AddNumberToObject(o, "boot", s_st.boot);
    cJSON_AddNumberToObject(o, "trial", s_st.trial);
    cJSON_AddStringToObject(o, "c6", s_st.ver[C6]);
    cJSON_AddStringToObject(o, "res", s_st.ver[RES]);
    cJSON_AddNumberToObject(m, "target", s_st.mark.target);
    cJSON_AddNumberToObject(m, "slot", s_st.mark.slot);
    cJSON_AddNumberToObject(m, "size", s_st.mark.size);
    cJSON_AddNumberToObject(m, "done", s_st.mark.done);
    char *t = cJSON_PrintUnformatted(o);
    path(p, "state.json");
    sim_write_file(p, t, strlen(t));
    cJSON_free(t);
    cJSON_Delete(o);
}

static int num(const cJSON *j, const char *k) { const cJSON *v = cJSON_GetObjectItem(j, k); return cJSON_IsNumber(v) ? v->valueint : 0; }

void sim_ota_init(pn_boot_why_t *why)
{
    char p[640];
    path(p, "");
    sim_mkdirs(p);
    path(p, "state.json");
    uint8_t *t = sim_read_file(p, NULL);
    cJSON *o = t ? cJSON_Parse((char *)t) : NULL;
    if (o) {
        const cJSON *m = cJSON_GetObjectItem(o, "mark");
        s_st.run = num(o, "run"); s_st.boot = num(o, "boot"); s_st.trial = num(o, "trial");
        s_st.mark.target = num(m, "target"); s_st.mark.slot = num(m, "slot"); s_st.mark.size = (uint32_t)num(m, "size"); s_st.mark.done = (uint32_t)num(m, "done");
        snprintf(s_st.ver[C6], 24, "%s", cJSON_GetStringValue(cJSON_GetObjectItem(o, "c6")));
        snprintf(s_st.ver[RES], 24, "%s", cJSON_GetStringValue(cJSON_GetObjectItem(o, "res")));
    }
    free(t);
    cJSON_Delete(o);
    if (s_st.trial) {
        *why = PN_BOOT_OTA;
        if (s_st.trial == FRESH) { s_st.run = s_st.boot; s_st.trial = TRIAL; }
        else {                                                      /* 试运行中又重启了：不管为什么，退回上一版 */
            s_st.run = s_st.boot = !s_st.run;
            s_st.trial = SURE;
            sim_log(PN_LOG_W, "ota", "新固件没确认就重启了，退回上一版");
        }
        save();
    }
    if (!ver_of(P4, s_st.run, s_st.ver[P4])) snprintf(s_st.ver[P4], 24, VER0);       /* 出厂那一份没有文件 */
}

void sim_ota_version(int target, char out[24])
{
    pthread_mutex_lock(&s_mu);
    memcpy(out, s_st.ver[target], 24);
    pthread_mutex_unlock(&s_mu);
}

static void set(int boot, int trial)
{
    pthread_mutex_lock(&s_mu);
    s_st.boot = boot;
    s_st.trial = trial;
    pthread_mutex_unlock(&s_mu);
}
static void set_ver(int target, const char v[24])
{
    pthread_mutex_lock(&s_mu);
    memcpy(s_st.ver[target], v, 24);
    pthread_mutex_unlock(&s_mu);
}

static int forget(void)
{
    if (s.fd >= 0) close(s.fd);
    pthread_mutex_lock(&s_mu);
    memset(&s, 0, sizeof s);
    s.fd = -1;
    pthread_mutex_unlock(&s_mu);
    memset(&s_st.mark, 0, sizeof s_st.mark);
    save();
    return PN_OK;
}

static int o_begin(void *ctx, int target, uint32_t size, uint32_t *off)
{
    (void)ctx;
    ON_WORKER();
    if (target < P4 || target > RES) return PN_E_UNSUPPORTED;
    if (!size) return PN_E_ARG;
    if (size > MAX[target]) return PN_E_TOOBIG;
    if (target == P4 && s_st.trial == TRIAL) return PN_E_STATE;     /* 另一个槽是唯一的退路 */
    int slot = target == P4 ? !s_st.run : 0;
    uint32_t want = off ? *off : 0, have = 0;
    if (s.fd >= 0 && s.target == target && s.size == size) have = s.got;                                 /* 只是断了线，没重启过 */
    else if (s_st.mark.target == target && s_st.mark.slot == slot && s_st.mark.size == size) have = s_st.mark.done;
    uint32_t at = want >= have ? have : want / BLK * BLK;
    char p[640];
    slot_path(p, target, slot);
    if (s.fd >= 0) close(s.fd);
    int fd = open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0 || ftruncate(fd, at)) { if (fd >= 0) close(fd); s.fd = -1; return PN_E_IO; }
    if (target == P4) set(s_st.run, SURE);                          /* 那个槽从现在起是半截的 */
    pthread_mutex_lock(&s_mu);
    s.target = target; s.slot = slot; s.fd = fd; s.size = size; s.got = at; s.fin = false;
    pthread_mutex_unlock(&s_mu);
    s_st.mark.target = target; s_st.mark.slot = slot; s_st.mark.size = size; s_st.mark.done = at / BLK * BLK;
    save();
    if (off) *off = at;
    sim_touch();
    return PN_OK;
}

static int o_write(void *ctx, uint32_t off, const void *buf, size_t n)
{
    (void)ctx;
    ON_WORKER();
    if (s.fd < 0 || s.fin || off != s.got) return PN_E_STATE;
    if (n > s.size - off) return PN_E_TOOBIG;
    sim_fmode_t m = sim_fault(SIM_P_FLASH);
    if (m == SIM_F_SLOW) sim_nap(sim_lane_loop(), sim_fault_ms(SIM_P_FLASH));
    if (m == SIM_F_DEAD || m == SIM_F_WEAK || sim_flaky(SIM_P_FLASH) || pwrite(s.fd, buf, n, off) != (ssize_t)n) return PN_E_IO;
    pthread_mutex_lock(&s_mu);
    s.got += (uint32_t)n;
    pthread_mutex_unlock(&s_mu);
    if (s.got / BLK * BLK > s_st.mark.done) { s_st.mark.done = s.got / BLK * BLK; save(); }
    return PN_OK;
}

static int o_finish(void *ctx, const uint8_t want[32])
{
    (void)ctx;
    ON_WORKER();
    if (s.fd < 0) return PN_E_STATE;
    uint8_t b[8192], h[32];
    void *sha = pn_host_crypto.sha256_new(NULL);
    bool ok = s.got == s.size;
    for (uint32_t at = 0; ok && at < s.size; ) {
        ssize_t k = pread(s.fd, b, sizeof b, at);
        if (k <= 0) { ok = false; break; }
        if (sim_fault(SIM_P_FLASH) == SIM_F_NOISY) b[0] ^= 0x41;    /* 读出来的内容是坏的 */
        pn_host_crypto.sha256_add(NULL, sha, b, (size_t)k);
        at += (uint32_t)k;
    }
    pn_host_crypto.sha256_end(NULL, sha, h);
    ok = ok && !memcmp(h, want, 32);
    if (!ok) { forget(); return PN_E_CRC; }                         /* 不知道坏在哪，只能从头来 */
    s.fin = true;
    return PN_OK;
}

static int o_apply(void *ctx)
{
    (void)ctx;
    ON_WORKER();
    if (!s.fin) return PN_E_STATE;
    char v[24] = "";
    bool known = ver_of(s.target, s.slot, v);
    if (s.target != RES && !known) return PN_E_CRC;                 /* 不是能启动的镜像 */
    if (s.target == P4) set(s.slot, FRESH);
    else if (s.target == C6) {
        if (s.size > C6_SLOT_MAX) return PN_E_TOOBIG;
        if (!sim_radio_up()) return PN_E_LINK;
        sim_nap(sim_lane_loop(), 2000);                             /* 传过去。真机十几秒到一分钟 */
        set_ver(C6, v);
        sim_c6_reset();
    } else if (known) set_ver(RES, v);
    forget();
    sim_touch();
    return PN_OK;
}

static int o_abort(void *ctx) { (void)ctx; ON_WORKER(); return forget(); }
static int o_confirm(void *ctx)
{
    (void)ctx;
    ON_WORKER();
    if (s_st.trial == TRIAL) { set(s_st.boot, SURE); save(); sim_touch(); }
    return PN_OK;
}
static bool o_on_trial(void *ctx) { (void)ctx; ON_WORKER(); return s_st.trial == TRIAL; }

const pn_ota_port_t sim_ota = { .begin = o_begin, .write = o_write, .finish = o_finish, .apply = o_apply, .abort = o_abort, .confirm = o_confirm, .on_trial = o_on_trial };

void sim_ota_state(cJSON *sim)
{
    static const char *const T[] = { "confirmed", "ready", "trial" };
    cJSON *o = cJSON_AddObjectToObject(sim, "slots");
    char v[24];
    bool other = ver_of(P4, !s_st.run, v);                          /* run 开机定了就不变 */
    pthread_mutex_lock(&s_mu);
    cJSON_AddNumberToObject(o, "run", s_st.run);
    cJSON_AddNumberToObject(o, "boot", s_st.boot);
    cJSON_AddStringToObject(o, "st", T[s_st.trial]);                /* ready = 装好了，等重启 */
    cJSON_AddStringToObject(o, "p4", s_st.ver[P4]);
    cJSON_AddStringToObject(o, "p4_other", other ? v : "");
    cJSON_AddStringToObject(o, "c6", s_st.ver[C6]);
    cJSON_AddStringToObject(o, "res", s_st.ver[RES]);
    cJSON_AddNumberToObject(o, "target", s.target);
    cJSON_AddNumberToObject(o, "got", s.got);
    cJSON_AddNumberToObject(o, "size", s.size);
    pthread_mutex_unlock(&s_mu);
}
