/*
 * sim.h —— 模拟器内部：各部分对别人开放的函数。一个进程就是一台背夹，所以状态都是各 .c 里的静态变量。
 *
 * 线程：
 *   主线程      信号、爸爸进程死了没有、收尾
 *   核心        pn_core_step + pn_ui_update（core.c）
 *   界面        lv_timer_handler（ui.c）
 *   工人 ×5     pn_lane_t（lanes.c）
 *   c6          虚拟 C6、TCP 当蓝牙（c6.c）
 *   radio       pn_radio_rl 的周期活、断了重来（radio.c）
 *   net         Wi-Fi、局域网直连（net.c）。HTTP 在 w_net 那条工人线程里发
 *   audio usb sys、控制接口（每条连接一个线程）
 *
 * 锁：界面锁在最外面，其次是 pn_radio_rl 的锁，再是各 .c 自己的锁，最里面是时钟和日志的锁。
 * 拿着自己的锁可以投事件、踢别的线程，不许调别的 .c 里会拿锁的函数。
 */
#pragma once
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include "cJSON.h"
#include "pn_core.h"
#include "sim_gen.h"

/* ==================== 命令行 ==================== */
typedef struct {
    char    data[512];                  /* 数据目录，绝对路径 */
    int     http_port, ble_port;        /* 0 = 系统分配 */
    bool    net;                        /* 放开外网 */
    bool    verbose;                    /* 日志同时打到标准错误 */
    bool    die_with_parent;
    bool    onboard;                    /* 走首次引导；默认跳过 */
    int64_t epoch_ms;                   /* 通电时的时间；0 = 没对过时（真机就是这样） */
    uint8_t pub[3][64];                 /* kid 1、2 云端，3 升级包 */
} sim_opt_t;
extern sim_opt_t g_opt;

/* ==================== 线程身份（守住 pn_port.h 的 [核心]/[工人] 约定） ==================== */
enum { SIM_T_OTHER = -2, SIM_T_CORE = -1 /* 0 起是 pn_lane_t */ };
extern _Thread_local int sim_role;
void sim_bad_thread(const char *fn, const char *want) __attribute__((noreturn));
#ifdef NDEBUG
#define ON_CORE()   ((void)0)
#define ON_WORKER() ((void)0)
#else
#define ON_CORE()   do { if (sim_role != SIM_T_CORE) sim_bad_thread(__func__, "核心线程"); } while (0)
/* 建核心的时候可以在核心线程里读写小东西 */
#define ON_WORKER() do { if (sim_role < 0 && !(sim_role == SIM_T_CORE && sim_core_starting())) sim_bad_thread(__func__, "工作线程"); } while (0)
#endif
pthread_t sim_thread(const char *name, void *(*fn)(void *), void *arg);      /* 栈 8 MB：FreeType 和地址检查都费栈 */

/* ==================== 时钟和等待（clock.c） ==================== */
/* 会按「开机后毫秒」等待的线程各有一个。拨快时间靠它知道谁还没忙完、下一件到点的事是什么时候 */
typedef struct sim_loop {
    const char *name;
    bool soft;                          /* 它的到点不拦着拨快（只是顺便看一眼的周期活） */
    int rfd, wfd;
    atomic_bool kicked;
    int64_t until; bool waiting, slow;  /* 归时钟的锁管 */
    struct sim_loop *next;
} sim_loop_t;

void    sim_clock_init(int64_t now_ms);
int64_t sim_now(void);                  /* 开机后的毫秒，含拨快的 */
int64_t sim_real(void);                 /* 电脑的单调钟，毫秒。重新 exec 以后还接得上 */
int64_t sim_epoch(bool *ok);            /* P4 自己的时间 */
void    sim_epoch_set(int64_t epoch_ms);/* 0 = 变成没对过时 */
/* 一件一件到点的事走过去。真花了 max_ms 毫秒还没走完就直接跳到头，*jumped = true。返回走了几步 */
int64_t sim_advance(int64_t ms, int max_ms, bool *jumped);

void sim_loop_init(sim_loop_t *l, const char *name, bool soft);
void sim_loop_kick(sim_loop_t *l);
/* 等到 until、被踢、或者 fds 有动静。只许这个循环自己的线程调 */
void sim_loop_wait(sim_loop_t *l, struct pollfd *fds, int n, int64_t until);
void sim_nap(sim_loop_t *l, int64_t ms);         /* 睡够 ms，中途被踢不醒（踢照样留着） */
void sim_cv_wait(pthread_cond_t *cv, pthread_mutex_t *mu, int ms);

/* ==================== 日志（log.c） ==================== */
void   sim_log(pn_log_lv_t lv, const char *tag, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void   sim_log_put(pn_log_lv_t lv, const char *tag, const char *msg);
/* 有人没按约定来（给开着的文件改名、没挂上就读写……）：记一条错误并计数，测试看 sim.violations 应为 0 */
void   sim_bad(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
cJSON *sim_log_json(uint32_t since, int max);
void   sim_log_state(cJSON *sim);

/* ==================== 核心线程（core.c） ==================== */
extern const pn_port_t sim_port;
void sim_core_start(pn_boot_why_t why, bool first_power);
void sim_core_stop(void);               /* 停线程、拆核心。工人要先停 */
bool sim_core_starting(void);
int  sim_post(const pn_ev_t *ev);       /* 任何线程。核心不在时返回 PN_E_STATE */
void sim_post_n(pn_ev_type_t type, int32_t n);
void sim_post_must(const pn_ev_t *ev);  /* 队列满就等，核心不在就算了。不许在核心线程里调 */
void sim_post_cap(pn_cap_t cap, bool on);
void sim_core_kick(void);
bool sim_core_call(void (*fn)(pn_core_t *c, void *arg), void *arg);    /* 到核心线程里跑一下，等它跑完。核心不在或 5 秒没理返回 false */
/* 状态有变化：叫醒正在 /wait 的人 */
void     sim_touch(void);
uint32_t sim_gen(void);
void     sim_gen_wait(uint32_t seen, int ms);
void     sim_core_state(cJSON *sim);            /* 每种事件投过几次 */

/* ==================== 工作线程（lanes.c） ==================== */
void sim_lanes_start(void);
void sim_lanes_stop(void);              /* 把压着的做完再停 */
int  sim_submit(void *ctx, pn_lane_t lane, void (*work)(void *), void (*done)(void *), void *arg);
sim_loop_t *sim_lane_loop(void);        /* 当前工作线程的循环 */

/* ==================== 文件和小数据（fs.c kv.c） ==================== */
extern const pn_fs_port_t sim_fs;
extern const pn_kv_port_t sim_kv;
void sim_fs_init(void);
void sim_fs_cut(void);                  /* 断电：没同步的全丢 */
int  sim_fs_load(pn_vol_t v, const char *path, uint8_t **buf, size_t *n);   /* 平台自己用：整个读进来 */
void sim_fs_usb(bool on);               /* 录音盘交给电脑 / 还回来 */
bool sim_fs_sd_ok(void);                /* 卡插着、没坏 */
void sim_fs_sd_cap(uint64_t bytes);
void sim_fs_sd_space(uint64_t *total, uint64_t *left);
bool sim_fs_mounted(pn_vol_t v);
void sim_fs_state(cJSON *sim);
void sim_fs_save(cJSON *w);
void sim_fs_load_world(const cJSON *w);
bool sim_mkdirs(const char *abs);
bool sim_write_file(const char *abs, const void *buf, size_t n);            /* 先写临时文件再改名 */
uint8_t *sim_read_file(const char *abs, size_t *n);                         /* 末尾补 0；没有返回 NULL */

/* ==================== 故障表（fault.c） ==================== */
typedef enum {
    SIM_P_MIC1 = 0, SIM_P_MIC2, SIM_P_MIC3, SIM_P_MIC4, SIM_P_SPK, SIM_P_SD, SIM_P_FLASH, SIM_P_TOUCH, SIM_P_PANEL,
    SIM_P_NFC, SIM_P_C6, SIM_P_BLE, SIM_P_WIFI, SIM_P_BATT, SIM_P_TEMP, SIM_P_MOTOR, SIM_P_LED,
    SIM_P_KEY_LEFT, SIM_P_KEY_RIGHT, SIM_P_KEY_AI, SIM_P_COUNT
} sim_part_t;
typedef enum { SIM_F_NONE = 0, SIM_F_DEAD, SIM_F_WEAK, SIM_F_NOISY, SIM_F_SLOW, SIM_F_FLAKY, SIM_F_FULL /* 只有 sd */, SIM_F_COUNT } sim_fmode_t;
sim_fmode_t sim_fault(sim_part_t p);
int  sim_fault_ms(sim_part_t p);        /* slow 慢多少毫秒 */
bool sim_flaky(sim_part_t p);           /* 时好时坏：每三次坏一次，固定规律，测试才好写 */
const char *sim_fault_set(const char *part, const char *mode, int ms);      /* 返回 NULL = 成；否则是人话 */
void sim_fault_clear(void);
extern const char *const sim_part_name[SIM_P_COUNT];
extern const char *const sim_fmode_name[SIM_F_COUNT];
void sim_fault_state(cJSON *sim);
void sim_fault_save(cJSON *w);
void sim_fault_load(const cJSON *w);

/* ==================== 界面（ui.c） ==================== */
bool sim_ui_start(void);                /* 建显示器、触摸、界面，起界面线程。false = 字体目录不对 */
void sim_ui_stop(void);
void sim_ui_lock(void);
void sim_ui_unlock(void);
void sim_ui_update(const pn_model_t *m);/* 核心线程 */
void sim_ui_screen(pn_screen_t mode);   /* 屏的模式变了：灭了就不刷 */
uint8_t *sim_ui_png(uint32_t since, int wait_ms, uint32_t *ver, size_t *n);  /* 画面比 since 新了才回 */
cJSON *sim_ui_texts(void);
typedef struct { int x, y, t; } sim_pt_t;
bool sim_ui_touch(const sim_pt_t *p, int n);     /* 等手指抬起才回。false = 屏没感觉到（灭着、触摸坏了） */
bool sim_ui_find(const char *text, int *x, int *y, cJSON **can_tap);         /* 按字找能点的控件 */
int  sim_ui_shot(void **buf, uint32_t *size, uint16_t *w, uint16_t *h);
void sim_ui_settle(void);               /* 等界面把最新的模型画完 */

/* ==================== 整机（sys.c） ==================== */
extern const pn_sys_port_t sim_sys;
void sim_sys_start(void);
void sim_sys_stop(void);
void sim_sys_boot_events(void);         /* 开机后告诉核心：能力位、电池、USB */
const char *sim_sys_key(const char *key, bool down, bool *felt);   /* 返回 NULL = 成；否则是人话。*felt = 键真的通了 */
const char *sim_sys_batt(const cJSON *j);
void sim_sys_thermal(bool on);
void sim_sys_usb(bool in);              /* 电脑的线插上了没有 */
bool sim_sys_usb_in(void);
bool sim_sys_usb_talk(void);            /* 伪终端上有人说话：没拔过就当插上了。返回听不听 */
const char *sim_sys_drive_end(void);    /* 电脑弹出了录音盘 */
const char *sim_sys_nfc_tap(char url[256]);      /* 手机碰一下，读到什么 */
int  sim_sys_key_wait(pn_key_t k, int ms, const atomic_bool *stop);      /* 自检用：等人按一下，返回按了多少毫秒，没按返回 0 */
int  sim_sys_keys_held(void);
pn_screen_t sim_sys_screen(uint8_t *pct);
const char *sim_sys_boot_hold(int ms);           /* 关着机时左键按了这么久 */
typedef struct { int pct, mv, temp_c; bool ext; } sim_batt_t;
sim_batt_t sim_sys_batt_get(void);      /* 量出来的，坏了就是坏的 */
void sim_sys_state(cJSON *sim);
void sim_sys_save(cJSON *w);
void sim_sys_load(const cJSON *w);
void *sim_alloc(void *ctx, size_t n);
void sim_free(void *ctx, void *p);

/* ==================== 开机关机（main.c） ==================== */
typedef enum {
    SIM_GO_CUT = 1,     /* 断电，退出进程 */
    SIM_GO_PULL,        /* 断电，停在关机状态（左键按住 8 秒也是这个） */
    SIM_GO_OFF,         /* 核心自己收好了再关机 */
    SIM_GO_ON,          /* 关着时按开机 */
    SIM_GO_RESET,       /* P4 复位：没同步的丢掉，C6 不受影响 */
    SIM_GO_REBOOT,      /* 核心自己收好了再重启 */
} sim_go_t;
void sim_go(sim_go_t what, pn_boot_why_t why);   /* 交给主线程办，马上返回 */
bool sim_going(void);                   /* 正在办：别再等了，赶紧把应答发出去 */
bool sim_is_off(void);
void sim_boot_state(cJSON *sim);

/* ==================== 控制接口（httpd.c api.c） ==================== */
int  sim_listen(int fd, int port, int *out_port);        /* 在 127.0.0.1 上监听；fd ≥ 0 = 上一世留下的，接着用。失败返回 -1 */
void sim_httpd_start(int fd);
void sim_httpd_stop(int ms);            /* 不再接新的，最多等 ms 让正在办的办完 */

typedef struct {
    char method[8], path[200];
    char query[400];
    const uint8_t *body; size_t n;
} sim_req_t;
typedef struct {
    int status;
    const char *type;                   /* 空 = JSON */
    uint8_t *body; size_t n;            /* 由 httpd 放掉 */
    char extra[160];                    /* 多加的头，每行带 \r\n */
} sim_rsp_t;
void sim_api(const sim_req_t *q, sim_rsp_t *r);          /* 在那条连接自己的线程里跑，可以等 */
const char *sim_poke(const cJSON *q, cJSON *a);          /* /port（poke.c）。返回 NULL = 叫到了；否则是人话 */
