/* httpd.c —— 控制接口的 HTTP 部分：只绑 127.0.0.1，每条连接一个线程。够测试和面板用就行，不是通用服务器。 */
#include "sim.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#define HEAD_MAX 16384
#define BODY_MAX (64u << 20)                        /* 半小时的 PCM 大约 58 MB */

typedef struct { int fd; char b[HEAD_MAX]; size_t n, at; } conn_t;

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_idle = PTHREAD_COND_INITIALIZER;
static int s_active;
static atomic_bool s_stop;

int sim_listen(int fd, int port, int *out_port)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t n = sizeof a;
    if (fd < 0) {
        int one = 1;
        fd = socket(AF_INET, SOCK_STREAM, 0);
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 64)) return -1;
    }
    if (getsockname(fd, (struct sockaddr *)&a, &n)) return -1;
    *out_port = ntohs(a.sin_port);
    return fd;
}

/* ==================== 收 ==================== */

static bool more(conn_t *c)
{
    if (c->at) { memmove(c->b, c->b + c->at, c->n - c->at); c->n -= c->at; c->at = 0; }
    if (c->n == sizeof c->b) return false;
    ssize_t k;
    do k = recv(c->fd, c->b + c->n, sizeof c->b - c->n, 0); while (k < 0 && errno == EINTR);
    if (k <= 0) return false;
    c->n += (size_t)k;
    return true;
}

static bool take(conn_t *c, uint8_t *out, size_t n)
{
    while (n) {
        if (c->at == c->n && !more(c)) return false;
        size_t k = c->n - c->at;
        if (k > n) k = n;
        memcpy(out, c->b + c->at, k);
        c->at += k; out += k; n -= k;
    }
    return true;
}

static bool line(conn_t *c, char *out, size_t cap)
{
    for (size_t i = 0; ; i++) {
        uint8_t ch;
        if (!take(c, &ch, 1)) return false;
        if (ch == '\n') { out[i && out[i - 1] == '\r' ? i - 1 : i] = 0; return true; }
        if (i + 1 >= cap) return false;
        out[i] = (char)ch;
    }
}

static bool put(int fd, const void *p, size_t n)
{
    for (const char *s = p; n; ) {
        ssize_t k = send(fd, s, n, 0);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return false;
        s += k; n -= (size_t)k;
    }
    return true;
}

/* Dart 的 HttpClient 不给长度时按块发，所以两种都要认 */
static bool body(conn_t *c, long len, bool chunked, uint8_t **out, size_t *n)
{
    size_t cap = 0;
    *out = NULL;
    *n = 0;
    if (!chunked) {
        if (len < 0 || (size_t)len > BODY_MAX) return false;
        *out = calloc(1, (size_t)len + 1);
        *n = (size_t)len;
        return take(c, *out, *n);
    }
    for (char l[64]; ; ) {
        if (!line(c, l, sizeof l)) return false;
        size_t k = strtoul(l, NULL, 16);
        if (*n + k > BODY_MAX) return false;
        if (*n + k + 1 > cap) *out = realloc(*out, cap = (*n + k + 1) * 2);
        if (!take(c, *out + *n, k)) return false;
        *n += k;
        (*out)[*n] = 0;
        if (!line(c, l, sizeof l)) return false;                    /* 每块后面的空行；最后一块后面的尾部字段不支持，没人发 */
        if (!k) return true;
    }
}

/* ==================== 一条连接 ==================== */

static const char *reason(int st) { return st == 200 ? "OK" : st == 400 ? "Bad Request" : st == 404 ? "Not Found" : st == 405 ? "Method Not Allowed" : st == 408 ? "Request Timeout" : st == 409 ? "Conflict" : "Error"; }

static bool serve(conn_t *c)
{
    char l[1024];
    sim_req_t q = { 0 };
    if (!line(c, l, sizeof l)) return false;
    char *sp1 = strchr(l, ' '), *sp2 = sp1 ? strchr(sp1 + 1, ' ') : NULL;
    if (!sp2) return false;
    *sp1 = *sp2 = 0;
    char *qm = strchr(sp1 + 1, '?');
    if (qm) { *qm = 0; snprintf(q.query, sizeof q.query, "%s", qm + 1); }
    snprintf(q.method, sizeof q.method, "%s", l);
    snprintf(q.path, sizeof q.path, "%s", sp1 + 1);

    long len = 0;
    bool chunked = false, close_ = false, expect = false;
    for (;;) {
        if (!line(c, l, sizeof l)) return false;
        if (!*l) break;
        if (!strncasecmp(l, "content-length:", 15)) len = strtol(l + 15, NULL, 10);
        else if (!strncasecmp(l, "transfer-encoding:", 18)) chunked = strcasestr(l + 18, "chunked") != NULL;
        else if (!strncasecmp(l, "connection:", 11)) close_ = strcasestr(l + 11, "close") != NULL;
        else if (!strncasecmp(l, "expect:", 7)) expect = true;
    }
    if (expect && !put(c->fd, "HTTP/1.1 100 Continue\r\n\r\n", 25)) return false;
    uint8_t *b;
    if (!body(c, len, chunked, &b, &q.n)) { free(b); return false; }
    q.body = b;

    pthread_mutex_lock(&s_mu);
    s_active++;
    pthread_mutex_unlock(&s_mu);
    sim_rsp_t r = { .status = 200 };
    sim_api(&q, &r);
    char h[600];
    int hn = snprintf(h, sizeof h, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\n%s%s\r\n",
                      r.status, reason(r.status), r.type ? r.type : "application/json; charset=utf-8", r.n, r.extra, close_ ? "Connection: close\r\n" : "");
    bool ok = put(c->fd, h, (size_t)hn) && put(c->fd, r.body, r.n);
    free(r.body);
    free(b);
    pthread_mutex_lock(&s_mu);
    s_active--;
    pthread_cond_broadcast(&s_idle);
    pthread_mutex_unlock(&s_mu);
    return ok && !close_;
}

static void *conn_main(void *arg)
{
    conn_t *c = calloc(1, sizeof *c);
    c->fd = (int)(intptr_t)arg;
    while (!atomic_load(&s_stop) && serve(c)) {}
    close(c->fd);
    free(c);
    return NULL;
}

static void *accept_main(void *arg)
{
    int lfd = (int)(intptr_t)arg;
    while (!atomic_load(&s_stop)) {
        struct pollfd p = { .fd = lfd, .events = POLLIN };
        if (poll(&p, 1, 200) <= 0) continue;
        int fd = accept(lfd, NULL, NULL), one = 1;
        if (fd < 0) continue;
        fcntl(fd, F_SETFD, FD_CLOEXEC);
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        pthread_detach(sim_thread("http", conn_main, (void *)(intptr_t)fd));
    }
    return NULL;
}

void sim_httpd_start(int fd) { pthread_detach(sim_thread("httpd", accept_main, (void *)(intptr_t)fd)); }

void sim_httpd_stop(int ms)
{
    atomic_store(&s_stop, true);
    sim_touch();
    pthread_mutex_lock(&s_mu);
    for (int64_t end = sim_real() + ms; s_active && sim_real() < end; ) sim_cv_wait(&s_idle, &s_mu, 50);
    pthread_mutex_unlock(&s_mu);
}
