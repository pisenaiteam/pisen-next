/*
 * usb.c —— USB 命令串口：一个伪终端，外层帧用核心里的 pn_outer（P4 上也是它）。
 * 电脑上的产线页、tools/pn_usb.py 像开真串口一样打开 <数据目录>/usb。
 *
 * 伪终端看不出「有人打开了」，所以规矩是：对面一说话就当线插上了、串口打开了（真机看 DTR）；
 * POST /usb 拔掉以后说什么都不听，直到再插上。
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <util.h>
#include "link/pn_outer.h"
#include "sim_io.h"

#define OUT_MAX  (32u << 10)
#define STUCK_MS 1000               /* 对面这么久一个字节都不收：没人在看，丢掉，免得下一个打开的人先读到旧话 */

static int s_m = -1, s_s = -1;
static char s_tty[128];
static sim_loop_t s_loop;
static pthread_t s_th;
static atomic_bool s_stop;

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static uint8_t s_out[OUT_MAX];
static size_t s_out_n;
static bool s_want, s_bye;
static pn_outer_t s_in;
static uint8_t s_in_buf[PN_OUTER_BUF];

bool sim_usb_open(int master, int slave)
{
    char p[640];
    if (master < 0) {
        struct termios t;
        if (openpty(&master, &slave, NULL, NULL, NULL)) return false;
        tcgetattr(slave, &t);
        cfmakeraw(&t);                                              /* 不回显、不改换行 */
        tcsetattr(slave, TCSANOW, &t);
    }
    s_m = master; s_s = slave;                                      /* 从端自己也开着：别人关掉以后主端才不会报错，路径也一直有效 */
    if (ttyname_r(slave, s_tty, sizeof s_tty)) return false;
    fcntl(s_m, F_SETFL, O_NONBLOCK);
    fcntl(s_m, F_SETFD, FD_CLOEXEC);
    fcntl(s_s, F_SETFD, FD_CLOEXEC);
    sim_loop_init(&s_loop, "usb", false);
    snprintf(p, sizeof p, "%s/usb", g_opt.data);
    unlink(p);
    return !symlink(s_tty, p);
}
const char *sim_usb_path(void) { return s_tty; }
void sim_usb_fds(int *m, int *s) { *m = s_m; *s = s_s; }

static void on_frame(void *u, uint8_t chan, const uint8_t *d, size_t n)
{
    (void)u;
    pn_ev_t ev = { .type = PN_EV_RX };
    ev.u.rx.conn = PN_CONN_USB; ev.u.rx.chan = chan; ev.u.rx.len = (uint16_t)n;
    if (n) { ev.u.rx.data = malloc(n); memcpy(ev.u.rx.data, d, n); }
    sim_post_must(&ev);
}

static void say(pn_ev_type_t type)
{
    pn_ev_t ev = { .type = type };
    ev.u.link.conn = PN_CONN_USB; ev.u.link.line = PN_LINE_USB;
    sim_post_must(&ev);
}

static void *run(void *arg)
{
    (void)arg;
    uint8_t b[4096];
    int64_t heard = 0, moved = 0;
    bool up = false;
    s_in.buf = s_in_buf;
    while (!atomic_load(&s_stop)) {
        int64_t now = sim_now(), next = INT64_MAX;
        bool ask = false, bye;
        pthread_mutex_lock(&s_mu);
        ssize_t k = s_out_n ? write(s_m, s_out, s_out_n) : 0;
        if (k > 0) { memmove(s_out, s_out + k, s_out_n -= (size_t)k); moved = now; }
        else if (!s_out_n) moved = now;
        else if (now - moved >= STUCK_MS) { s_out_n = 0; tcflush(s_m, TCIOFLUSH); }
        if (s_out_n) next = moved + STUCK_MS;
        if (s_want && s_out_n <= OUT_MAX / 2) { s_want = false; ask = true; }
        bool full = s_out_n > 0;
        bye = s_bye;
        s_bye = false;
        if (bye) s_out_n = 0;
        pthread_mutex_unlock(&s_mu);
        if (ask) say(PN_EV_LINK_ROOM);
        if (bye) s_in.r = s_in.w = 0;
        if (bye && up) { up = false; say(PN_EV_LINK_DOWN); }
        if (s_in.r < s_in.w) {
            if (now - heard >= PN_OUTER_IDLE_MS) pn_usb_idle(&s_in, on_frame, NULL);
            else if (heard + PN_OUTER_IDLE_MS < next) next = heard + PN_OUTER_IDLE_MS;
        }
        struct pollfd p = { .fd = s_m, .events = (short)(POLLIN | (full ? POLLOUT : 0)) };
        sim_loop_wait(&s_loop, &p, 1, next);
        if (!(p.revents & POLLIN)) continue;
        k = read(s_m, b, sizeof b);
        if (k <= 0 || !sim_sys_usb_talk()) continue;
        if (!up) { up = true; say(PN_EV_LINK_UP); }
        heard = sim_now();
        pn_usb_feed(&s_in, b, (size_t)k, on_frame, NULL);
    }
    return NULL;
}

/* ==================== 端口 [核心] ==================== */

int sim_usb_send(uint8_t chan, const void *buf, size_t n)
{
    if (!sim_sys_usb_in()) return PN_E_LINK;
    pthread_mutex_lock(&s_mu);
    size_t k = pn_usb_wrap(s_out + s_out_n, OUT_MAX - s_out_n, chan, buf, n);
    if (k) s_out_n += k; else if (n <= PN_OUTER_MAX) s_want = true;
    pthread_mutex_unlock(&s_mu);
    if (k) sim_loop_kick(&s_loop);
    return k ? PN_OK : n > PN_OUTER_MAX ? PN_E_TOOBIG : PN_E_AGAIN;
}

int sim_usb_room(void)
{
    pthread_mutex_lock(&s_mu);
    int n = sim_sys_usb_in() ? (int)((OUT_MAX - s_out_n) / PN_OUTER_BUF) : 0;
    if (!n) s_want = true;
    pthread_mutex_unlock(&s_mu);
    return n;
}

/* 这一次会话作废（核心要断，或者线拔了）：报一声断开，对面再说话就算重新连上 */
int sim_usb_close(void)
{
    pthread_mutex_lock(&s_mu);
    s_bye = true;
    pthread_mutex_unlock(&s_mu);
    sim_loop_kick(&s_loop);
    return PN_OK;
}

void sim_usb_start(void) { s_th = sim_thread("usb", run, NULL); }
void sim_usb_stop(void)
{
    atomic_store(&s_stop, true);
    sim_loop_kick(&s_loop);
    pthread_join(s_th, NULL);
}
