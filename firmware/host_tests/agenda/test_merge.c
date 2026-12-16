/* 待办的合并和「下一次」：拿 protocol/fixtures/todo_merge.json 一条一条比。期望值不是这份代码算的，见 gen_todo_merge.py */
#include "fake.h"
#include "agenda/pn_todo_merge.h"

static cJSON *load(void)
{
    FILE *f = fopen("protocol/fixtures/todo_merge.json", "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
    char *b = calloc(1, (size_t)n + 1);
    size_t got = fread(b, 1, (size_t)n, f);
    fclose(f);
    cJSON *j = got == (size_t)n ? cJSON_Parse(b) : NULL;
    free(b);
    return j;
}

/* 一条样本里的某一边。null 返回 NULL */
static const pn_m_todo_t *side(const cJSON *cs, const char *k, pn_m_todo_t *o)
{
    const cJSON *j = cJSON_GetObjectItem(cs, k);
    if (!cJSON_IsObject(j)) return NULL;
    const char *bad = pn_m_todo_dec(j, o);
    if (bad) { PN_FAIL_("「%s」的 %s 解不开：%s", pn_js(cs, "name", "?"), k, bad); return NULL; }
    return o;
}

static bool equal(const char *name, const pn_m_todo_t *got, const cJSON *want)
{
    cJSON *g = pn_m_todo_enc(got);
    bool ok = cJSON_Compare(g, want, true);
    if (!ok) {
        char *a = cJSON_PrintUnformatted(g), *b = cJSON_PrintUnformatted(want);
        PN_FAIL_("「%s」\n      得到 %s\n      应为 %s", name, a, b);
        free(a); free(b);
    }
    cJSON_Delete(g);
    return ok;
}

PN_TEST(merge_matches_every_case)
{
    cJSON *doc = load();
    REQUIRE(doc);
    int n = 0;
    const cJSON *cs;
    cJSON_ArrayForEach(cs, cJSON_GetObjectItem(doc, "cases")) {
        static pn_m_todo_t b, k, p, out, again;
        const char *name = pn_js(cs, "name", "?");
        const pn_m_todo_t *pb = side(cs, "base", &b), *pk = side(cs, "clip", &k), *pp = side(cs, "phone", &p);
        const cJSON *want = cJSON_GetObjectItem(cs, "expect");
        n++;
        bool keep = pn_todo_merge(&out, pb, pk, pp);
        if (cJSON_IsNull(want)) { if (keep) PN_FAIL_("「%s」不该留着", name); continue; }
        if (!keep) { PN_FAIL_("「%s」应该留着", name); continue; }
        if (!equal(name, &out, want)) continue;
        if (pp) { again = *pp; pn_todo_merge(&again, pb, pk, &again); equal(name, &again, want); }       /* 直接合在手机那份上，结果要一样 */
        /* 合并完发回背夹，两边再合一次不许再变，否则会来回推 */
        pn_todo_merge(&again, &out, &out, &out);
        equal(name, &again, want);
    }
    CHECK(n >= 40);
    cJSON_Delete(doc);
}

PN_TEST(next_matches_every_case)
{
    cJSON *doc = load();
    REQUIRE(doc);
    int n = 0;
    const cJSON *cs;
    cJSON_ArrayForEach(cs, cJSON_GetObjectItem(doc, "repeat")) {
        static pn_m_todo_t t, out;
        const char *name = pn_js(cs, "name", "?");
        if (!side(cs, "todo", &t)) continue;
        const cJSON *want = cJSON_GetObjectItem(cs, "next");
        n++;
        bool has = pn_todo_next(&out, &t, (int64_t)pn_jn(cs, "now", 0), (int)pn_jn(cs, "tz", 0));
        if (cJSON_IsNull(want)) { if (has) PN_FAIL_("「%s」不该有下一次", name); continue; }
        if (!has) { PN_FAIL_("「%s」应该有下一次", name); continue; }
        equal(name, &out, want);
    }
    CHECK(n >= 12);
    cJSON_Delete(doc);
}

/* 每月 31 号：一个月一个月走两遍四年，再看 2100（不是闰年）和 2400（是）。下一次一定是下个月的最后一天：再过一天就是 1 号 */
PN_TEST(every_month_end)
{
    static const int Y[] = { 2026, 2027, 2028, 2029, 2099, 2100, 2101, 2399, 2400, 2401 };
    static pn_m_todo_t t, o; memset(&t, 0, sizeof t);
    PN_COPY(t.id, "td-1"); PN_COPY(t.title, "交房租"); t.repeat = PNE_REPEAT_MONTHLY; t.has = PN_M_TODO_HAS_REPEAT | PN_M_TODO_HAS_DUE | PN_M_TODO_HAS_DONE_AT | PN_M_TODO_HAS_REV;
    for (size_t i = 0; i < PN_ARRAY_LEN(Y); i++) for (int m = 1; m <= 12; m++) {
        pn_tm_t a = { .year = Y[i], .mon = m, .day = 31, .hour = 10 }, r, n;
        t.due = pn_tm_to_epoch(&a, 480) / 1000; pn_tm(t.due * 1000, 480, &a);
        if (a.day != 31) continue;                          /* 这个月没有 31 号 */
        t.done_at = t.snooze_until = t.reminded_at = t.due; t.rev = 7;
        REQUIRE(pn_todo_next(&o, &t, t.due + 60, 480));
        pn_tm(o.due * 1000, 480, &r); pn_tm((o.due + 86400) * 1000, 480, &n);
        if (r.mon != m % 12 + 1 || r.year != Y[i] + (m == 12) || n.day != 1 || r.hour != 10) PN_FAIL_("%d 年 %d 月 31 号的下一次是 %d-%02d-%02d", Y[i], m, r.year, r.mon, r.day);
        CHECK_INT(o.done_at + o.snooze_until + o.reminded_at + o.rev, 0);       /* 上一次的记录一个都不带过来 */
    }
}

/* 样本里没有、但固件自己会走到的 */
PN_TEST(merge_with_nothing)
{
    static pn_m_todo_t o;
    CHECK(!pn_todo_merge(&o, NULL, NULL, NULL));
}

PN_TEST(same_ignores_bookkeeping_only)
{
    static pn_m_todo_t a, b;
    memset(&a, 0, sizeof a);
    PN_COPY(a.id, "td-1"); PN_COPY(a.title, "标题"); a.created_at = a.updated_at = 1765000000; a.has = PN_M_TODO_HAS_DUE; a.due = 5;
    b = a;
    b.rev = 9; b.has |= PN_M_TODO_HAS_REV; b.updated_at++;
    CHECK(pn_todo_same(&a, &b));
    b = a; b.due = 6; CHECK(!pn_todo_same(&a, &b));
    b = a; b.has = 0; CHECK(!pn_todo_same(&a, &b));
    b = a; PN_COPY(b.title, "标"); CHECK(!pn_todo_same(&a, &b));
    b = a; b.src.at_ms = 1; CHECK(!pn_todo_same(&a, &b));
    b = a; PN_COPY(b.action.arg, "x"); CHECK(!pn_todo_same(&a, &b));
}

PN_MAIN()
