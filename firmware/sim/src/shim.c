/* shim.c —— 有模块还没写好时，host_tests/fake/stubs.c 里的弱符号顶着，它们要一个 fake_t。全齐以后这个文件不编。 */
#include "fake.h"
#include "sim.h"
#include <stdarg.h>

static fake_t s_f;

fake_t *fake_of(pn_core_t *c)
{
    if (!s_f.c) { s_f.port = sim_port; s_f.c = c; fake_sv_init(&s_f); }
    return &s_f;
}

void fake_bad(fake_t *f, const char *fmt, ...)
{
    char s[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    f->violations++;
    sim_bad("顶着的模块：%s", s);
}

/* 只有测试代码会走到的两个 */
int64_t fake_settle(fake_t *f) { (void)f; return 0; }
void fake_run(fake_t *f, int64_t ms) { (void)f; (void)ms; }

int pn_checks, pn_fails;
const char *pn_cur = "";
