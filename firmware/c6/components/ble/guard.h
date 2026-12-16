/* guard.h —— 谁能配对、陌生手机拒绝几次（纯 C，宿主可测）。规则见 docs/02-协议.md 5.5：
 *   窗口关着时不接受新配对；陌生手机连上 10 秒内没被 P4 放行就断开，计一次；60 秒内多次只算一次。
 * 「写入了有效的签名命令」由 P4 判断，判过了会为那条连接打开配对窗口，C6 看窗口就行。 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define GUARD_CONNS        2
#define GUARD_ANY          0xFF
#define GUARD_STRANGER_MS  10000
#define GUARD_MERGE_MS     60000

typedef struct {
    int64_t  window_until;      /* 窗口到什么时候；0 = 关着 */
    uint8_t  window_conn;       /* 只许哪条连接；GUARD_ANY = 谁都行 */
    struct {
        bool    up, known;      /* known = 已绑定过或已加密 */
        int64_t since;
    } c[GUARD_CONNS];
    int64_t  counted_at;
    uint16_t total;
} guard_t;

void guard_connect(guard_t *g, uint8_t conn, bool bonded, int64_t now);
void guard_known(guard_t *g, uint8_t conn);             /* 加密成功 */
void guard_disconnect(guard_t *g, uint8_t conn);
void guard_window(guard_t *g, bool on, uint8_t conn, unsigned seconds, int64_t now);
bool guard_window_open(const guard_t *g, int64_t now);
bool guard_may_pair(const guard_t *g, uint8_t conn, int64_t now);
bool guard_refused(guard_t *g, int64_t now);            /* 拒了一次；返回 true = 累计数加了，要上报 */
int  guard_overstayed(const guard_t *g, int64_t now);   /* 赖着不走的陌生连接，没有返回 -1 */
int64_t guard_next_check(const guard_t *g);             /* 下次该看的时刻；0 = 不用看 */
