/*
 * main.c —— 命令行、一次开机从头到尾、开关机和重启。
 *
 * 重启和关机都是原地重新 exec 自己：所有内存都从头来过，和真机一样，不用担心哪个静态变量没清干净。
 * 跨过去的只有：控制口和蓝牙的监听口、USB 伪终端（路径不能变）、这台背夹以外的东西（world_save）、没断电时的 C6 和它的连接，
 * 后两样写进 <数据目录>/.sim/world.json，用完就删。
 */
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <mach-o/dyld.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "pn_rl.h"
#include "sim_io.h"

#define WORLD_ENV "PN_SIM_WORLD"        /* 有它就是上一世 exec 过来的，值是数据目录那把锁的号 */

sim_opt_t g_opt;
_Thread_local int sim_role = SIM_T_OTHER;

static char **s_argv;
static int s_http = -1, s_ble = -1, s_lock = -1;
static int s_out = -1;                              /* 真正的标准输出，只打印 ready 那一行 */
static int s_http_port, s_ble_port, s_pipe[2], s_boots;
static pid_t s_parent;
static bool s_off;
static const char *s_why = "power_on";
static atomic_int s_go, s_go_why;

static const char *const WHY[] = { "power_on", "wake_deep", "soft", "panic", "wdt", "brownout", "ota" };

/* ==================== 检查器 ==================== */

/* macOS 27 上，检查器出错时会当场去叫 atos 查函数名，一叫就挂住：进程卡死，报告也出不来。
 * 所以只让它打地址，测试库（simlib.caught）事后再翻译。要改回去设环境变量 ASAN_OPTIONS、TSAN_OPTIONS */
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define CHECKER __attribute__((used, visibility("default"))) const char *
CHECKER __asan_default_options(void);
CHECKER __tsan_default_options(void);
CHECKER __asan_default_options(void) { return "symbolize=0"; }
CHECKER __tsan_default_options(void) { return "symbolize=0:history_size=7"; }
#endif

/* ==================== 线程 ==================== */

void sim_bad_thread(const char *fn, const char *want)
{
    fprintf(stderr, "%s 只能在%s里调，现在在 %d\n", fn, want, sim_role);
    abort();
}

typedef struct { const char *name; void *(*fn)(void *); void *arg; } thr_t;
static void *thr_main(void *p)
{
    thr_t t = *(thr_t *)p;
    free(p);
    pthread_setname_np(t.name);
    return t.fn(t.arg);
}

pthread_t sim_thread(const char *name, void *(*fn)(void *), void *arg)
{
    thr_t *t = malloc(sizeof *t);
    *t = (thr_t){ name, fn, arg };
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 8 << 20);
    pthread_t th;
    if (pthread_create(&th, &a, thr_main, t)) { perror("pthread_create"); exit(1); }
    pthread_attr_destroy(&a);
    return th;
}

/* ==================== 开关机 ==================== */

static void poke(void) { (void)!write(s_pipe[1], "", 1); }
static volatile sig_atomic_t s_term;
static void on_term(int n) { s_term = n; poke(); }

void sim_go(sim_go_t what, pn_boot_why_t why)
{
    int none = 0;
    atomic_store(&s_go_why, why);
    if (atomic_compare_exchange_strong(&s_go, &none, what)) { sim_touch(); poke(); }
}
bool sim_going(void) { return atomic_load(&s_go) != 0; }
bool sim_is_off(void) { return s_off; }

void sim_boot_state(cJSON *sim)
{
    cJSON_AddStringToObject(sim, "power", s_off ? "off" : "on");
    cJSON_AddNumberToObject(sim, "boots", s_boots);
    cJSON_AddStringToObject(sim, "boot_why", s_why);
    cJSON_AddNumberToObject(sim, "ble_port", s_ble_port);
    cJSON *a = cJSON_AddArrayToObject(sim, "stubs");
    char t[] = SIM_STUBS;
    for (char *sv, *m = strtok_r(t, " ", &sv); m; m = strtok_r(NULL, " ", &sv)) cJSON_AddItemToArray(a, cJSON_CreateString(m));
}

static void world_path(char p[640]) { snprintf(p, 640, "%s/.sim/world.json", g_opt.data); }

/* 不随背夹开关机变的：电池和插着的线、坏了的部件、盘多大、周围的热点、空中的快慢 */
static void world_save(cJSON *w) { sim_sys_save(w); sim_fault_save(w); sim_fs_save(w); sim_wifi_save(w); sim_air_save(w); }
static void world_load(const cJSON *w) { sim_sys_load(w); sim_fault_load(w); sim_fs_load_world(w); sim_wifi_load(w); sim_air_load(w); }

/* 把进程换成新的一世。power = 接下来开着还是关着；cold = 整机断过电，C6 也没了 */
static void __attribute__((noreturn)) reborn(bool on, pn_boot_why_t why, bool cold)
{
    char p[640], exe[1024];
    uint32_t n = sizeof exe;
    int m = -1, s = -1;
    sim_usb_fds(&m, &s);
    cJSON *w = cJSON_CreateObject();
    cJSON_AddBoolToObject(w, "on", on);
    cJSON_AddNumberToObject(w, "why", why);
    cJSON_AddNumberToObject(w, "boots", s_boots);
    cJSON_AddNumberToObject(w, "http", s_http);
    cJSON_AddNumberToObject(w, "ble", s_ble);
    cJSON_AddNumberToObject(w, "out", s_out);
    cJSON_AddNumberToObject(w, "usb_m", m);
    cJSON_AddNumberToObject(w, "usb_s", s);
    cJSON_AddBoolToObject(w, "cold", cold);
    world_save(w);
    if (!cold) sim_c6_save(w);
    char *t = cJSON_PrintUnformatted(w);
    world_path(p);
    if (!sim_write_file(p, t, strlen(t))) perror(p);
    fflush(NULL);

    /* 默认全关，只留名单里的；蓝牙上连着的手机也在名单里（c6_save 记了它们的号） */
    for (int fd = 3; fd < 1024; fd++) fcntl(fd, F_SETFD, FD_CLOEXEC);
    int keep[] = { s_http, s_ble, s_lock, s_out, m, s };
    for (size_t i = 0; i < PN_ARRAY_LEN(keep); i++) if (keep[i] >= 0) fcntl(keep[i], F_SETFD, 0);
    const cJSON *c;
    cJSON_ArrayForEach(c, cJSON_GetObjectItem(cJSON_GetObjectItem(w, "c6"), "conns")) fcntl(cJSON_GetObjectItem(c, "fd")->valueint, F_SETFD, 0);

    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    char lock[12];
    snprintf(lock, sizeof lock, "%d", s_lock);
    setenv(WORLD_ENV, lock, 1);
    _NSGetExecutablePath(exe, &n);
    execv(exe, s_argv);
    perror("exec");
    _exit(1);
}

/* ==================== 命令行 ==================== */

static void usage(void)
{
    puts("pn_sim —— PISEN Next 电脑模拟器。用法见 docs/09-模拟器.md\n"
         "  --data 目录          一个目录就是一台背夹（必填）\n"
         "  --http 端口          控制接口，默认系统分配\n"
         "  --ble 端口           当蓝牙用的 TCP 口，默认系统分配\n"
         "  --clock now|none|毫秒  第一次通电时的时间，默认 now；none = 没对过时\n"
         "  --onboard            走首次引导（默认跳过）\n"
         "  --net                允许访问外网（默认只许访问本机）\n"
         "  --pub 编号=十六进制   换公钥：1、2 云端，3 升级包。默认用 protocol/fixtures 里的测试公钥\n"
         "  --die-with-parent    启动它的进程没了，自己也退\n"
         "  --verbose            日志同时打到标准错误");
}

static bool hex64(const char *h, uint8_t out[64])
{
    if (strlen(h) != 128 || strspn(h, "0123456789abcdefABCDEF") != 128) return false;
    for (int i = 0; i < 64; i++) { unsigned v; sscanf(h + i * 2, "%2x", &v); out[i] = (uint8_t)v; }
    return true;
}

static int64_t host_ms(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000; }

static bool parse(int argc, char **argv)
{
    static const struct option L[] = {
        { "data", 1, 0, 'd' }, { "http", 1, 0, 'h' }, { "ble", 1, 0, 'b' }, { "clock", 1, 0, 'c' }, { "onboard", 0, 0, 'o' }, { "net", 0, 0, 'n' },
        { "pub", 1, 0, 'p' }, { "die-with-parent", 0, 0, 'P' }, { "verbose", 0, 0, 'v' }, { "help", 0, 0, '?' }, { 0 },
    };
    const char *data = NULL;
    g_opt.epoch_ms = host_ms();
    hex64(SIM_PUB_1, g_opt.pub[0]);
    hex64(SIM_PUB_2, g_opt.pub[1]);
    hex64(SIM_PUB_3, g_opt.pub[2]);
    for (int c; (c = getopt_long(argc, argv, "", L, NULL)) != -1; ) switch (c) {
    case 'd': data = optarg; break;
    case 'h': g_opt.http_port = atoi(optarg); break;
    case 'b': g_opt.ble_port = atoi(optarg); break;
    case 'c':
        if (!strcmp(optarg, "none")) g_opt.epoch_ms = 0;
        else if (strcmp(optarg, "now")) g_opt.epoch_ms = atoll(optarg);
        break;
    case 'o': g_opt.onboard = true; break;
    case 'n': g_opt.net = true; break;
    case 'p': if (optarg[0] < '1' || optarg[0] > '3' || optarg[1] != '=' || !hex64(optarg + 2, g_opt.pub[optarg[0] - '1'])) return false; break;
    case 'P': g_opt.die_with_parent = true; break;
    case 'v': g_opt.verbose = true; break;
    default: return false;
    }
    if (!data || optind < argc) return false;
    char abs[512];
    if (mkdir(data, 0700) && errno != EEXIST) { perror(data); return false; }
    if (!realpath(data, abs)) { perror(data); return false; }
    snprintf(g_opt.data, sizeof g_opt.data, "%s", abs);
    return true;
}

static int num(const cJSON *w, const char *k, int def) { const cJSON *v = cJSON_GetObjectItem(w, k); return cJSON_IsNumber(v) ? v->valueint : def; }

/* 第几次开机，跟着数据目录走 */
static int count_boot(void)
{
    char p[640], t[16];
    snprintf(p, sizeof p, "%s/.sim/boots", g_opt.data);
    uint8_t *d = sim_read_file(p, NULL);
    int n = d ? atoi((char *)d) + 1 : 1;
    free(d);
    snprintf(t, sizeof t, "%d", n);
    sim_write_file(p, t, strlen(t));
    return n;
}

static void ready(void)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ready", true);
    cJSON_AddNumberToObject(o, "http", s_http_port);
    cJSON_AddNumberToObject(o, "ble", s_ble_port);
    cJSON_AddStringToObject(o, "usb", sim_usb_path());
    cJSON_AddStringToObject(o, "data", g_opt.data);
    cJSON_AddStringToObject(o, "power", s_off ? "off" : "on");
    cJSON_AddNumberToObject(o, "pid", getpid());
    char *t = cJSON_PrintUnformatted(o);
    dprintf(s_out, "%s\n", t);
    free(t);
    cJSON_Delete(o);
}

/* 等到有事要办。关着机时顺便把连上来的蓝牙打发掉 */
static sim_go_t wait_go(void)
{
    for (;;) {
        struct pollfd p[2] = { { .fd = s_pipe[0], .events = POLLIN }, { .fd = s_off ? s_ble : -1, .events = POLLIN } };
        poll(p, 2, g_opt.die_with_parent ? 300 : -1);
        char b[16];
        while (read(s_pipe[0], b, sizeof b) > 0) {}
        if (p[1].revents) { int fd = accept(s_ble, NULL, NULL); if (fd >= 0) close(fd); }
        if (s_term || (g_opt.die_with_parent && getppid() != s_parent)) return 0;
        if (sim_going()) return (sim_go_t)atomic_load(&s_go);
    }
}

int main(int argc, char **argv)
{
    s_argv = argv;
    s_parent = getppid();
    if (!parse(argc, argv)) { usage(); return 2; }

    char p[640];
    snprintf(p, sizeof p, "%s/.sim", g_opt.data);
    sim_mkdirs(p);
    const char *reb = getenv(WORLD_ENV);
    if (reb) s_lock = atoi(reb);                                    /* 锁不放开再抢：放开的那一瞬别人可能进来 */
    else {
        snprintf(p, sizeof p, "%s/.sim/lock", g_opt.data);
        s_lock = open(p, O_RDWR | O_CREAT, 0600);
        if (s_lock < 0 || flock(s_lock, LOCK_EX | LOCK_NB)) { fprintf(stderr, "%s 正被另一个 pn_sim 用着\n", g_opt.data); return 1; }
    }

    cJSON *w = NULL;
    world_path(p);
    if (reb) { uint8_t *t = sim_read_file(p, NULL); w = t ? cJSON_Parse((char *)t) : NULL; free(t); }
    unlink(p);
    s_off = w && !cJSON_IsTrue(cJSON_GetObjectItem(w, "on"));
    bool cold = !w || cJSON_IsTrue(cJSON_GetObjectItem(w, "cold"));
    pn_boot_why_t why = (pn_boot_why_t)num(w, "why", PN_BOOT_POWER_ON);
    s_out = num(w, "out", -1);
    if (s_out < 0) { s_out = dup(1); dup2(2, 1); }                  /* 图形库会往标准输出打日志，别混进 ready 那一行 */

    if (pipe(s_pipe)) { perror("pipe"); return 1; }
    for (int i = 0; i < 2; i++) { fcntl(s_pipe[i], F_SETFL, O_NONBLOCK); fcntl(s_pipe[i], F_SETFD, FD_CLOEXEC); }
    struct sigaction sa = { .sa_handler = on_term };
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sa.sa_handler = SIG_IGN;
    sigaction(SIGPIPE, &sa, NULL);

    sim_clock_init(0);
    s_http = sim_listen(num(w, "http", -1), g_opt.http_port, &s_http_port);
    s_ble = sim_listen(num(w, "ble", -1), g_opt.ble_port, &s_ble_port);
    if (s_http < 0 || s_ble < 0 || !sim_usb_open(num(w, "usb_m", -1), num(w, "usb_s", -1))) { fprintf(stderr, "端口或伪终端开不了：%s\n", strerror(errno)); return 1; }
    if (w) world_load(w);

    if (!s_off) {
        bool first = access((snprintf(p, sizeof p, "%s/.sim/boots", g_opt.data), p), F_OK) != 0;
        s_boots = count_boot();
        sim_ota_init(&why);
        sim_diag_crash((pn_boot_why_t)num(w, "why", PN_BOOT_POWER_ON));     /* 转储要赶在片内盘挂上之前写好 */
        sim_fs_init();
        s_why = WHY[why];
        if (!sim_ui_start()) { fprintf(stderr, "界面起不来：字体目录 %s 里缺文件\n", SIM_FONT_DIR); return 1; }
        sim_c6_load(cold ? NULL : w);
        sim_radio_init(why == PN_BOOT_WAKE_DEEP ? PN_RL_WAKE_DEEP : why == PN_BOOT_POWER_ON ? PN_RL_WAKE_COLD : PN_RL_WAKE_SOFT);
        sim_lanes_start();
        sim_audio_start();
        sim_sys_start();
        sim_core_start(why, first);
        sim_c6_start(s_ble);
        sim_radio_start();
        sim_usb_start();
        for (int64_t end = sim_real() + 2000; !sim_radio_up() && sim_real() < end; ) sim_gen_wait(sim_gen(), 50);       /* 说「好了」的时候蓝牙就能连；C6 坏着也不死等 */
    } else s_boots = num(w, "boots", 0);
    cJSON_Delete(w);
    sim_httpd_start(s_http);
    ready();

    sim_go_t go = wait_go();
    sim_httpd_stop(1500);                                           /* 让正在办的把应答发出去 */
    switch (go) {
    case SIM_GO_CUT: if (!s_off) sim_fs_cut(); _exit(0);
    case SIM_GO_PULL: if (!s_off) sim_fs_cut(); reborn(false, PN_BOOT_POWER_ON, true);
    case SIM_GO_OFF: reborn(false, PN_BOOT_POWER_ON, true);
    case SIM_GO_ON: reborn(true, (pn_boot_why_t)atomic_load(&s_go_why), true);
    case SIM_GO_RESET: if (!s_off) sim_fs_cut(); sim_c6_stop(); reborn(true, (pn_boot_why_t)atomic_load(&s_go_why), false);
    case SIM_GO_REBOOT: sim_c6_stop(); reborn(true, (pn_boot_why_t)atomic_load(&s_go_why), false);
    }
    if (!s_off) {
        /* 正常收尾：小文件攒 800 毫秒才写一次，先拨快一点让它们写完，再从外往里停 */
        bool jumped;
        sim_advance(1500, 1000, &jumped);
        sim_usb_stop();
        sim_radio_stop();
        sim_c6_stop();
        sim_audio_stop();
        sim_sys_stop();
        sim_lanes_stop();
        sim_core_stop();
        sim_ui_stop();
    }
    return 0;
}
