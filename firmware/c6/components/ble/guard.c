#include "guard.h"

static bool covers(const guard_t *g, int conn)
{
    return g->window_conn == GUARD_ANY || g->window_conn == conn;
}

void guard_connect(guard_t *g, uint8_t conn, bool bonded, int64_t now)
{
    g->c[conn].up = true;
    g->c[conn].known = bonded;
    g->c[conn].since = now;
}

void guard_known(guard_t *g, uint8_t conn)
{
    g->c[conn].known = true;
}

void guard_disconnect(guard_t *g, uint8_t conn)
{
    g->c[conn].up = false;
    if (g->window_conn == conn) {
        g->window_until = 0;        /* 只给这条连接开的窗口跟着它走，不能留给下一个占用同一编号的手机 */
    }
}

void guard_window(guard_t *g, bool on, uint8_t conn, unsigned seconds, int64_t now)
{
    /* 窗口提前关掉或换了对象：原来被放行的从现在起重新数 10 秒 */
    for (int i = 0; i < GUARD_CONNS && now < g->window_until; i++) {
        if (covers(g, i)) {
            g->c[i].since = now;
        }
    }
    g->window_conn = conn;
    g->window_until = !on ? 0 : seconds == 0 ? INT64_MAX : now + (int64_t)seconds * 1000;
}

bool guard_window_open(const guard_t *g, int64_t now)
{
    return now < g->window_until;
}

bool guard_may_pair(const guard_t *g, uint8_t conn, int64_t now)
{
    return guard_window_open(g, now) && covers(g, conn);
}

bool guard_refused(guard_t *g, int64_t now)
{
    if (g->total > 0 && now - g->counted_at < GUARD_MERGE_MS) {
        return false;
    }
    g->counted_at = now;
    if (g->total < UINT16_MAX) {
        g->total++;
    }
    return true;
}

/* 这条连接最晚什么时候该断开；0 = 不管它 */
static int64_t deadline(const guard_t *g, int i)
{
    if (!g->c[i].up || g->c[i].known) {
        return 0;
    }
    int64_t from = g->c[i].since;
    if (covers(g, i) && g->window_until > from) {
        from = g->window_until;
    }
    return from == INT64_MAX ? 0 : from + GUARD_STRANGER_MS;
}

int guard_overstayed(const guard_t *g, int64_t now)
{
    for (int i = 0; i < GUARD_CONNS; i++) {
        const int64_t d = deadline(g, i);
        if (d != 0 && now >= d) {
            return i;
        }
    }
    return -1;
}

int64_t guard_next_check(const guard_t *g)
{
    int64_t next = 0;
    for (int i = 0; i < GUARD_CONNS; i++) {
        const int64_t d = deadline(g, i);
        if (d != 0 && (next == 0 || d < next)) {
            next = d;
        }
    }
    return next;
}
