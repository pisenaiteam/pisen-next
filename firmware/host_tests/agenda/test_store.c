/* 存盘：重启还在；断在哪一步都只会是旧的或者新的；线程忙、盘满、文件坏了怎么办；清空以后一个字不剩 */
#include "agenda_t.h"
#include <time.h>

/* ==================== 能断在任意一步的盘 ==================== */

static pn_fs_port_t g_fs;
static int  g_kill = -1;                                        /* 再做几步盘操作就断电；-1 = 不断 */
static char g_put[400][40]; static int g_n_put;                 /* 换上去过哪些文件，按先后 */

static bool dead(void) { if (g_kill > 0) g_kill--; return !g_kill; }
static pn_file_t *k_open(void *x, pn_vol_t v, const char *p, pn_omode_t m) { return dead() ? NULL : fake_fs_port.open(x, v, p, m); }
static int k_read(void *x, pn_file_t *h, void *b, size_t n) { return dead() ? PN_E_IO : fake_fs_port.read(x, h, b, n); }
static int k_write(void *x, pn_file_t *h, const void *b, size_t n) { return dead() ? PN_E_IO : fake_fs_port.write(x, h, b, n); }
static int k_sync(void *x, pn_file_t *h) { return dead() ? PN_E_IO : fake_fs_port.sync(x, h); }
static int k_close(void *x, pn_file_t *h) { return dead() ? PN_E_IO : fake_fs_port.close(x, h); }
static int k_unlink(void *x, pn_vol_t v, const char *p) { return dead() ? PN_E_IO : fake_fs_port.unlink_(x, v, p); }
static int k_replace(void *x, pn_vol_t v, const char *a, const char *b)
{
    if (dead()) return PN_E_IO;
    if (g_n_put < (int)PN_ARRAY_LEN(g_put)) PN_COPY(g_put[g_n_put++], b);
    return fake_fs_port.replace(x, v, a, b);
}

static fake_t *up_fs(void)
{
    fake_t *f = fake_new(NULL);
    g_fs = fake_fs_port; g_fs.open = k_open; g_fs.read = k_read; g_fs.write = k_write; g_fs.sync = k_sync; g_fs.close = k_close; g_fs.unlink_ = k_unlink; g_fs.replace = k_replace;
    g_kill = -1; g_n_put = 0;
    f->port.fs = &g_fs; count_on(f);
    fake_boot(f, PN_BOOT_POWER_ON);
    return f;
}
static void cut_now(fake_t *f, fake_cut_t how) { g_kill = -1; cut(f, how); }
static agenda_t *st(fake_t *f) { return pn_state(f->c, &pn_mod_agenda); }

/* 放一个校验信息对、正文随便写的文件 */
static void put_doc(fake_t *f, const char *name, const char *json)
{
    static char b[4096]; char path[64]; const size_t n = strlen(json);
    const int k = snprintf(b, sizeof b, "PN1 1 %08x %u\n%s", (unsigned)pn_crc32(0, json, n), (unsigned)n, json);
    snprintf(path, sizeof path, "st/%s.json", name);
    fake_fs_put(f, PN_VOL_DATA, path, b, (size_t)k);
}

/* 样样都写满的一条待办 */
static const char *fat(const char *id, const char *word)
{
    static char title[130], note[370], keys[900];
    title[0] = note[0] = 0;
    for (int i = 0; i < 40; i++) strcat(title, word);
    for (int i = 0; i < 120; i++) strcat(note, "说");
    snprintf(keys, sizeof keys, "\"note\":\"%s\",\"due\":%lld,\"remind_at\":%lld,\"snooze_until\":%lld,\"src\":{\"type\":\"minutes\",\"ref\":\"meeting:r261126-1000-aaaa\",\"at_ms\":3600000,\"who\":\"供应链总监张三丰\"},"
        "\"assignee\":\"供应链总监张三丰\",\"action\":{\"type\":\"callback\",\"label\":\"给他回个电话\",\"arg\":\"cl-261126-1000-aaaa\"},\"pri\":1,\"repeat\":\"workday\",\"rev\":4294967295,\"g_text\":%lld,\"g_time\":%lld,\"g_state\":%lld",
        note, AT(20, 0), AT(19, 50), AT(21, 0), AT(9, 1), AT(9, 2), AT(9, 3));
    return td_(id, title, keys);
}

/* ==================== 重启还在 ==================== */

PN_TEST(round_trip)
{
    fake_t *f = up_fs();
    static pn_m_event_t e[2]; static pn_m_todo_t t[2]; static pn_m_track_t k;
    CHECK_STR(batch(f, "cal_sync", "events", 7, true, true, false, LIST(ev_("ev-1", "产品评审", AT(16, 0), 60, "\"kind\":\"online\",\"place\":\"3 楼 305\",\"people\":12,\"who\":\"李娜\",\"resp\":\"accepted\",\"join\":true,\"hint\":\"方案已经整理好\",\"act\":{\"type\":\"join\",\"label\":\"入会\",\"arg\":\"x\"},\"ride\":true,\"met\":\"王敏\""),
        ev_("ev-2", "团建日", AT(0, 0) + DAY_S, 1440, "\"all_day\":true,\"cancelled\":true")), NULL, ",\"from\":1795536000,\"to\":1796140800"), "ok");
    CHECK_STR(TODO(f, 9, LIST(fat("td-1", "长"), td_("td-2", "短的", ""))), "ok");
    RPC_OK(f, "track_put", "{\"items\":[{\"id\":\"tk-1\",\"title\":\"周五去上海\",\"hint\":\"比了 3 个航班\",\"act\":{\"type\":\"price\",\"arg\":\"ev-8\"}}]}");
    for (int i = 0; i < 2; i++) { e[i] = st(f)->ev[i]->e; t[i] = *todo(f, i ? "td-2" : "td-1"); }
    k = st(f)->track[0];
    fake_run(f, 31000);
    const int64_t sync = st(f)->sync_at;
    reboot(f);
    CHECK_INT(st(f)->n_ev, 2); CHECK_INT(st(f)->n_td, 2); CHECK_INT(st(f)->n_track, 1);
    for (int i = 0; i < 2; i++) { CHECK(!memcmp(&e[i], &st(f)->ev[i]->e, sizeof e[i])); CHECK(!memcmp(&t[i], todo(f, i ? "td-2" : "td-1"), sizeof t[i])); }
    CHECK(!memcmp(&k, &st(f)->track[0], sizeof k));
    CHECK_INT(pn_cal_rev(f->c), 7); CHECK_INT(pn_todo_rev(f->c), 9); CHECK_INT(st(f)->cal_from, 1795536000); CHECK_INT(st(f)->cal_to, 1796140800); CHECK_INT(st(f)->sync_at, sync);
    CHECK_INT(f->n_err, 0); CHECK_INT(f->sv.n_settling, 0);
    fake_run(f, 120000); CHECK_INT(N_OP(f), 0);                 /* 没改过，没有要告诉手机的 */
    fake_free(f);
}

/* 改一条只重写它在的那个文件；条数变了才动总表，而且总表最后写 */
PN_TEST(only_what_changed)
{
    fake_t *f = up_fs(); char id[40]; const char *v[8];
    for (int b = 0; b < 6; b++) { for (int i = 0; i < 8; i++) { snprintf(id, sizeof id, "td-%02d", b * 8 + i); v[i] = td_(id, "一条", ""); } CHECK_STR(TODO_PART(f, 1, true, b == 0, b < 5, join_(v, 8), NULL), "ok"); }
    fake_run(f, 40000);
    CHECK_INT(g_n_put, 4); CHECK_STR(g_put[0], "st/todo00.json"); CHECK_STR(g_put[1], "st/todo01.json"); CHECK_STR(g_put[2], "st/todo02.json"); CHECK_STR(g_put[3], "st/todo.json");
    g_n_put = 0;
    CHECK_INT(pn_todo_set_done(f->c, "td-25", true), PN_OK); fake_run(f, 2000);
    CHECK_INT(g_n_put, 1); CHECK_STR(g_put[0], "st/todo01.json");
    fake_run(f, 10000); ack_all(f, "todo_op"); fake_run(f, 40000);
    CHECK_INT(g_n_put, 2); CHECK_STR(g_put[1], "st/todo01.json"); g_n_put = 0;                /* 手机确认了也记一笔，攒久一点再写 */
    static pn_m_todo_t n; memset(&n, 0, sizeof n); PN_COPY(n.title, "新的");
    CHECK_INT(pn_todo_add(f->c, &n), PN_OK); ack_all(f, "todo_op"); fake_run(f, 2000);
    CHECK_INT(g_n_put, 2); CHECK_STR(g_put[0], "st/todo02.json"); CHECK_STR(g_put[1], "st/todo.json"); g_n_put = 0;
    CHECK_STR(CAL(f, 1, ev_("ev-1", "评审", AT(16, 0), 60, "")), "ok"); fake_run(f, 2000);
    CHECK_INT(g_n_put, 1); CHECK_STR(g_put[0], "st/cal.json");
    fake_run(f, 40000);
    CHECK(pn_next_due(f->c) > f->now + 60000);                  /* 写完就没有定时器了（下一个是会前提醒） */
    fake_free(f);
}

/* 正在写的时候又改：写完接着写新的那份 */
PN_TEST(edit_while_writing)
{
    fake_t *f = up_fs();
    CHECK_STR(TODO(f, 1, td_("td-1", "一", "")), "ok"); fake_run(f, 40000); g_n_put = 0;
    f->lane[PN_LANE_DATA].hold = true;
    CHECK_INT(pn_todo_snooze(f->c, "td-1", AT(18, 0)), PN_OK); fake_run(f, 1000);
    CHECK_INT(f->lane[PN_LANE_DATA].h - f->lane[PN_LANE_DATA].t, 1);
    CHECK_INT(pn_todo_snooze(f->c, "td-1", AT(19, 0)), PN_OK); fake_run(f, 30000);
    CHECK_INT(f->lane[PN_LANE_DATA].h - f->lane[PN_LANE_DATA].t, 1); CHECK_INT(f->sv.n_settling, 1);           /* 一次只派一件；没写完不许睡 */
    f->lane[PN_LANE_DATA].hold = false; fake_settle(f);
    CHECK_INT(g_n_put, 2); CHECK_INT(f->sv.n_settling, 0); CHECK(disk_has(f, "todo00", "1795690800"));          /* 19:00 */
    fake_push_clear(f);
    fake_free(f);
}

PN_TEST(lane_busy)
{
    fake_t *f = up_fs();
    const int live = g_live, js = g_js; f->lane[PN_LANE_DATA].again = 3;
    CHECK_STR(TODO(f, 1, td_("td-1", "一", "")), "ok"); CHECK_STR(CAL(f, 1, ev_("ev-1", "评审", AT(18, 0), 60, "")), "ok");
    fake_run(f, 4000); CHECK_INT(f->sv.n_settling, 1);
    fake_run(f, 40000);
    CHECK_INT(f->sv.n_settling, 0); CHECK(disk_has(f, "todo00", "td-1")); CHECK(disk_has(f, "cal", "ev-1")); CHECK(disk_has(f, "todo", "\"n\":1")); CHECK_INT(g_live, live + 2); CHECK_INT(g_js, js);
    fake_free(f);
}

/* ==================== 断电 ==================== */

/* 换一整份的当中，断在每一步各试一遍：日程不是旧的一份就是新的一份；待办每条不是旧的就是新的，版本号说是新的就必须都是新的 */
PN_TEST(cut_at_every_step)
{
    int newer = 0, older = 0, zero = 0, steps = 0;
    for (int how = FAKE_CUT_SYNCED; how <= FAKE_CUT_TORN; how++) for (int k = 0; k < 400; k++) {
        fake_t *f = up_fs(); char id[40]; const char *v[8];
        for (int r = 1; r <= 2; r++) {
            const char *w = r == 1 ? "旧的" : "新的"; char g[40]; snprintf(g, sizeof g, "\"g_text\":%lld", AT(10, r));
            for (int b = 0; b < 6; b++) { for (int i = 0; i < 8; i++) { snprintf(id, sizeof id, "td-%02d", b * 8 + i); v[i] = td_(id, w, g); } CHECK_STR(TODO_PART(f, (unsigned)r, true, b == 0, b < 5, join_(v, 8), NULL), "ok"); }
            CHECK_STR(CAL(f, (unsigned)r, LIST(ev_("ev-1", w, AT(18, 0), 60, ""), ev_("ev-2", w, AT(19, 0), 60, ""))), "ok");
            if (r == 1) { fake_run(f, 31000); g_kill = k; } else fake_run(f, 61000);          /* 第二份写到第 k 步时断 */
        }
        const bool through = g_kill > 0;
        cut_now(f, (fake_cut_t)how);
        int nw = 0;
        CHECK_INT(st(f)->n_td, 48); CHECK_INT(st(f)->n_ev, 2);
        for (int i = 0; i < 48; i++) { snprintf(id, sizeof id, "td-%02d", i); const char *t = todo(f, id)->title; CHECK(!strcmp(t, "旧的") || !strcmp(t, "新的")); nw += !strcmp(t, "新的"); }
        CHECK_STR(st(f)->ev[0]->e.title, st(f)->ev[1]->e.title); CHECK_STR(st(f)->ev[0]->e.title, pn_cal_rev(f->c) == 2 ? "新的" : "旧的");
        if (pn_todo_rev(f->c) == 2) CHECK_INT(nw, 48); else CHECK_INT(pn_todo_rev(f->c), 1);
        newer += pn_todo_rev(f->c) == 2; older += nw == 0; zero += nw > 0 && nw < 48;
        fake_free(f);
        if (through) { steps += k; break; }                     /* 断的那一步已经在写完以后了 */
    }
    printf("  写一整份要 %d 步盘操作；断在半路时全旧 %d 次、新旧都有 %d 次、全新 %d 次\n", steps / 2, older, zero, newer);
    CHECK(steps > 60); CHECK(older > 0); CHECK(zero > 0); CHECK_INT(newer, 2);
}

/* 随便改、随便断，一千次（验收 TODO-08）。每条待办重启后的样子，必须是它上次重启以来有过的某个样子 */
#define NT 30
typedef struct { pn_m_todo_t v[64]; int n, floor; } hist_t;     /* 有过的样子，空编号 = 没有这一条。floor：盘上至少是这一版 */
static hist_t g_h[NT];
static uint64_t g_r = 88172645463325252ull;
static int rnd(int n) { g_r ^= g_r << 13; g_r ^= g_r >> 7; g_r ^= g_r << 17; return (int)(g_r % (uint64_t)n); }

/* 第 i 条现在的样子。「提醒过了」不比：开机时过了点的会当场记上 */
static const pn_m_todo_t *look(fake_t *f, int i)
{
    static pn_m_todo_t t; char id[40]; snprintf(id, sizeof id, "td-%02d", i);
    const int k = ag_find(st(f), id);
    if (k < 0) memset(&t, 0, sizeof t); else t = *st(f)->td[k].t;
    t.reminded_at = 0; t.has &= ~PN_M_TODO_HAS_REMINDED_AT;
    return &t;
}
static void remember(fake_t *f, bool fresh)
{
    for (int i = 0; i < NT; i++) {
        const pn_m_todo_t *t = look(f, i); hist_t *h = &g_h[i];
        if (fresh) h->n = h->floor = 0;
        if (h->n && !memcmp(&h->v[h->n - 1], t, sizeof *t)) continue;
        if (h->n < 64) h->v[h->n++] = *t; else PN_FAIL_("历史放不下了");
    }
}
PN_TEST(cut_a_thousand_times)
{
    fake_t *f = up_fs(); char id[40]; unsigned rev = 1; int mark[NT], lost = 0, kept = 0; static pn_m_todo_t n;
    fake_time(f, 2026, 11, 26, 14, 5);
    f->sv.linked = true; f->sv.set.push_todo = false;
    remember(f, true);
    for (int round = 0; round < 1000; round++) {
        const unsigned base = pn_todo_rev(f->c); unsigned last = 0;
        f->epoch += 60000; phone(f, false); f->sv.linked = true;
        g_kill = rnd(5) ? rnd(90) + 1 : -1;
        for (int k = rnd(5) + 1; k > 0; k--) {
            snprintf(id, sizeof id, "td-%02d", rnd(NT));
            switch (rnd(6)) {
            case 0: case 1: pn_todo_set_done(f->c, id, pn_todo_find(f->c, id) && pn_todo_find(f->c, id)->state == PNE_TODO_STATE_OPEN); break;
            case 2: pn_todo_snooze(f->c, id, ag_now(f->c) + 3600 + rnd(100) * 60); break;
            case 3: pn_todo_delete(f->c, id); break;
            case 4: memset(&n, 0, sizeof n); PN_COPY(n.id, id); PN_FMT(n.title, "第 %d 轮加的", round); pn_todo_add(f->c, &n); break;
            case 5: {
                const char *v[8]; const int m = rnd(8) + 1; char t[40], g[60];
                for (int i = 0; i < m; i++) { snprintf(id, sizeof id, "td-%02d", (rnd(NT / 8) * 8 + i) % NT); snprintf(t, sizeof t, "手机第 %u 版", rev + 1); snprintf(g, sizeof g, "\"g_text\":%lld,\"rev\":%u", (long long)ag_now(f->c), rev + 1); v[i] = td_(id, t, g); }
                CHECK_STR(TODO_ADD(f, ++rev, join_(v, m), NULL), "ok"); last = rev;
                for (int i = 0; i < NT; i++) mark[i] = -1;
                remember(f, false);
                for (int i = 0; i < NT; i++) mark[i] = g_h[i].n - 1;
                break;
            }
            }
            remember(f, false);
            fake_run(f, rnd(1500)); remember(f, false);         /* 撤销期过了、生成了下一次…也算变 */
            if (!rnd(3)) { ack_all(f, "todo_op"); remember(f, false); }
            if (f->sv.n_push > 200) fake_push_clear(f);
        }
        if (!rnd(3)) { fake_run(f, 40000); remember(f, false); if (g_kill < 0) for (int i = 0; i < NT; i++) g_h[i].floor = g_h[i].n - 1; }             /* 从容写完的：重启后必须就是最后的样子 */
        cut_now(f, rnd(2) ? FAKE_CUT_TORN : FAKE_CUT_SYNCED);
        const unsigned now = pn_todo_rev(f->c);
        if (now != 0 && now != base && now > last) PN_FAIL_("第 %d 轮：盘上的版本 %u 没有过", round, now);
        for (int i = 0; i < NT; i++) {
            const pn_m_todo_t *t = look(f, i); int at = g_h[i].n - 1;
            while (at >= 0 && memcmp(&g_h[i].v[at], t, sizeof *t)) at--;
            if (at < 0) PN_FAIL_("第 %d 轮：第 %d 条变成了从来没有过的样子（%s）", round, i, t->title);
            else if (at < g_h[i].floor) PN_FAIL_("第 %d 轮：第 %d 条写完了又变回旧的", round, i);
            else if (last && now == last && at < mark[i]) PN_FAIL_("第 %d 轮：版本号是新的，第 %d 条却还是旧的", round, i);
            if (at >= 0 && at < g_h[i].n - 1) lost++; else kept++;
        }
        remember(f, true);
    }
    printf("  断电 1000 次：%d 条次是断电前一刻的样子，%d 条次是更早的样子，没有别的\n", kept, lost);
    CHECK(lost > 100); CHECK(kept > 10000);
    fake_free(f);
}

/* ==================== 文件坏了 ==================== */

PN_TEST(broken_files)
{
    fake_t *f = up_fs(); char id[40]; const char *v[8];
    for (int b = 0; b < 6; b++) { for (int i = 0; i < 8; i++) { snprintf(id, sizeof id, "td-%02d", b * 8 + i); v[i] = td_(id, "一条", ""); } CHECK_STR(TODO_PART(f, 5, true, b == 0, b < 5, join_(v, 8), NULL), "ok"); }
    CHECK_STR(CAL(f, 6, ev_("ev-1", "评审", AT(16, 0), 60, "")), "ok");
    fake_run(f, 40000);
    /* 一个待办文件坏了：别的还在，版本当 0，手机会重发一整份 */
    size_t n; uint8_t *d = (uint8_t *)fake_fs_get(f, PN_VOL_DATA, "st/todo01.json", &n); d[n / 2] ^= 0x40; fake_fs_put(f, PN_VOL_DATA, "st/todo01.json", memcpy(malloc(n), d, n), n);
    reboot(f);
    CHECK_INT(st(f)->n_td, 28); CHECK_INT(pn_todo_rev(f->c), 0); CHECK_INT(pn_cal_rev(f->c), 6);
    for (int b = 0; b < 6; b++) { for (int i = 0; i < 8; i++) { snprintf(id, sizeof id, "td-%02d", b * 8 + i); v[i] = td_(id, "一条", ""); } CHECK_STR(TODO_PART(f, 5, true, b == 0, b < 5, join_(v, 8), NULL), "ok"); }
    CHECK_INT(st(f)->n_td, 48); fake_run(f, 40000); reboot(f); CHECK_INT(st(f)->n_td, 48); CHECK_INT(pn_todo_rev(f->c), 5);
    /* 总表、日程坏了 */
    fake_fs_put(f, PN_VOL_DATA, "st/todo.json", "PN1 1 00000000 9\n{\"v\":1}", 24); fake_fs_put(f, PN_VOL_DATA, "st/cal.json", "", 0);
    reboot(f);
    CHECK_INT(st(f)->n_td, 48); CHECK_INT(pn_todo_rev(f->c), 0); CHECK_INT(st(f)->n_ev, 0); CHECK_INT(pn_cal_rev(f->c), 0);
    fake_free(f);
}

/* 校验对、内容却不像话的：不认识的版本、编号乱写、类型不对、太多条 */
PN_TEST(odd_files)
{
    fake_t *f = up_fs();
    put_doc(f, "todo00", "{\"v\":1,\"items\":[1,\"x\",null,{},{\"t\":{}},{\"t\":{\"id\":\"../x\",\"title\":\"坏编号\"}},{\"x\":\"y\",\"t\":{\"id\":\"td-1\",\"title\":\"好的\",\"state\":\"open\",\"created_at\":1,\"updated_at\":1}},{\"x\":63,\"t\":{\"id\":\"td-2\",\"title\":\"记号是乱的\",\"state\":\"open\",\"created_at\":1,\"updated_at\":1}}]}");
    put_doc(f, "todo01", "{\"v\":2,\"items\":[{\"t\":{\"id\":\"td-9\",\"title\":\"以后的固件写的\",\"state\":\"open\",\"created_at\":1,\"updated_at\":1}}]}");
    put_doc(f, "todo02", "[1,2,3]");
    put_doc(f, "todo03", "{\"v\":1,\"items\":[{\"x\":1,\"t\":{\"id\":\"td-1\",\"title\":\"同一个编号，改得晚\",\"state\":\"open\",\"created_at\":1,\"updated_at\":5}}]}");
    put_doc(f, "todo", "{\"v\":1,\"rev\":8,\"n\":2,\"sync\":\"昨天\"}");
    put_doc(f, "cal", "{\"v\":1,\"rev\":3,\"items\":[{\"told\":\"x\",\"e\":{\"id\":\"ev-1\",\"title\":\"会\",\"start\":1795680000,\"end\":1795683600}},{\"e\":7},{}]}");
    put_doc(f, "track", "{\"items\":{\"id\":1}}");
    put_doc(f, "act", "[]");
    const int live = g_live, js = g_js;
    reboot(f);
    CHECK_INT(g_live, live + 3); CHECK_INT(g_js, js);          /* 认得的三条各占一块，别的读完就放掉 */
    CHECK_INT(st(f)->n_td, 2); CHECK_STR(todo(f, "td-1")->title, "同一个编号，改得晚"); CHECK_INT(pn_todo_rev(f->c), 8);
    CHECK_INT(st(f)->n_ev, 1); CHECK_INT(st(f)->n_track, 0);
    phone(f, false); phone(f, true); CHECK_INT(N_OP(f), 0);
    fake_free(f);
}

/* 删掉又用同一个编号加回来、两个文件只写成一个就断电：盘上有两份。留下晚的，旧的那份要从盘上抹掉，不然以后删了它又冒出来 */
PN_TEST(two_copies)
{
    fake_t *f = up_fs();
    put_doc(f, "todo00", "{\"v\":1,\"items\":[{\"x\":1,\"t\":{\"id\":\"td-1\",\"title\":\"旧的\",\"state\":\"open\",\"created_at\":1,\"updated_at\":1}},{\"x\":1,\"t\":{\"id\":\"td-2\",\"title\":\"晚的\",\"state\":\"open\",\"created_at\":1,\"updated_at\":9}}]}");
    put_doc(f, "todo03", "{\"v\":1,\"items\":[{\"x\":1,\"t\":{\"id\":\"td-1\",\"title\":\"晚的\",\"state\":\"open\",\"created_at\":1,\"updated_at\":9}},{\"x\":1,\"t\":{\"id\":\"td-2\",\"title\":\"旧的\",\"state\":\"open\",\"created_at\":1,\"updated_at\":1}}]}");
    put_doc(f, "todo", "{\"v\":1,\"rev\":8,\"n\":2}");
    const int live = g_live, js = g_js; reboot(f); fake_run(f, 1000); CHECK_INT(g_live, live + 2); CHECK_INT(g_js, js);
    CHECK_INT(st(f)->n_td, 2); CHECK_STR(todo(f, "td-1")->title, "晚的"); CHECK_STR(todo(f, "td-2")->title, "晚的"); CHECK_INT(pn_todo_rev(f->c), 8);
    CHECK(!disk_has(f, "todo00", "旧的")); CHECK(!disk_has(f, "todo03", "旧的"));
    for (int i = 1; i <= 2; i++) CHECK_INT(pn_todo_delete(f->c, i == 1 ? "td-1" : "td-2"), PN_OK);
    fake_run(f, 6000); ack_all(f, "todo_op"); fake_run(f, 40000); reboot(f);
    CHECK_INT(st(f)->n_td, 0);
    fake_free(f);
}

/* 少了几条以后又加了几条，条数对上了：版本号仍然要当 0，不然少的那几条永远补不回来 */
PN_TEST(missing_stays_missing)
{
    fake_t *f = up_fs(); static pn_m_todo_t t;
    CHECK_STR(TODO(f, 8, LIST(td_("td-1", "一", ""), td_("td-2", "二", ""))), "ok"); fake_run(f, 40000);
    put_doc(f, "todo00", "{\"v\":1,\"items\":[{\"x\":1,\"t\":{\"id\":\"td-1\",\"title\":\"一\",\"state\":\"open\",\"created_at\":1,\"updated_at\":1}}]}");
    reboot(f); CHECK_INT(pn_todo_rev(f->c), 0); fake_run(f, 1000);
    memset(&t, 0, sizeof t); PN_COPY(t.title, "新的"); CHECK_INT(pn_todo_add(f->c, &t), PN_OK); ack_all(f, "todo_op"); fake_run(f, 40000);
    reboot(f);
    CHECK_INT(st(f)->n_td, 2); CHECK_INT(pn_todo_rev(f->c), 0);
    fake_free(f);
}

/* ==================== 写不进去 ==================== */

PN_TEST(disk_full)
{
    fake_t *f = up_fs();
    CHECK_STR(TODO(f, 1, td_("td-1", "一", "")), "ok"); fake_run(f, 40000); ack_all(f, "todo_op");
    fake_fs_fail(f, PN_VOL_DATA, FK_WRITE, 0, 1000000, PN_E_NOSPACE, false);
    CHECK_INT(pn_todo_snooze(f->c, "td-1", AT(18, 0)), PN_OK); fake_run(f, 900);
    CHECK_INT(fake_trace_n(f, PN_T_TODO_SAVE), 1); CHECK(!f->sv.trace[f->sv.n_trace - 1].ok); CHECK_INT(f->sv.trace[f->sv.n_trace - 1].a, PN_E_NOSPACE);
    CHECK_INT(f->sv.n_settling, 1); CHECK(f->n_err > 0);
    fake_run(f, 10500);
    CHECK_INT(f->sv.n_settling, 0); CHECK_INT(f->n_err, 3);    /* 试了三次：不再拦着睡觉，也不再自己醒来试 */
    ack_all(f, "todo_op");
    f->sv.screen = PN_SCR_OFF; const int64_t due = pn_next_due(f->c); CHECK(due == INT64_MAX || due - f->now > 60000);
    note(f, PN_BUS_TICK_MIN, 0); CHECK_INT(f->n_err, 4);       /* 醒着的时候每分钟试一次 */
    memset(f->fault, 0, sizeof f->fault);
    note(f, PN_BUS_TICK_MIN, 0);
    CHECK(disk_has(f, "todo00", "1795687200")); CHECK_INT(f->n_err, 4); CHECK_INT(f->sv.n_settling, 0);
    /* 驱动说写成了、其实没写进去：读回来对不上，照样算失败 */
    fake_fs_fail(f, PN_VOL_DATA, FK_WRITE, 1, 1, 0, true);
    CHECK_INT(pn_todo_snooze(f->c, "td-1", AT(19, 0)), PN_OK); fake_run(f, 900);
    CHECK_INT(f->n_err, 5); CHECK(disk_has(f, "todo00", "1795687200"));          /* 旧的还在 */
    fake_run(f, 5000); CHECK(disk_has(f, "todo00", "1795690800"));
    fake_push_clear(f);
    fake_free(f);
}

/* ==================== 埋点 ==================== */

PN_TEST(traces)
{
    fake_t *f = up_fs();
    CHECK_STR(CAL(f, 1, LIST(ev_("ev-1", "评审", AT(16, 0), 60, "\"join\":true"), ev_("ev-2", "晚饭", AT(19, 0), 60, ""))), "ok"); fake_run(f, 2000);
    CHECK_INT(fake_trace_n(f, PN_T_CAL_STORE), 1);
    for (int i = 0; i < f->sv.n_trace; i++) if (f->sv.trace[i].code == PN_T_CAL_STORE) { CHECK(f->sv.trace[i].ok); CHECK_INT(f->sv.trace[i].a, 2); CHECK(f->sv.trace[i].b > 6590 && f->sv.trace[i].b <= 6600); }        /* 15:55 提醒 */
    CHECK_STR(TODO(f, 1, td_("td-1", "一", "")), "ok"); fake_run(f, 40000); CHECK_INT(fake_trace_n(f, PN_T_TODO_SAVE), 0);      /* 手机送来的不算用户改的 */
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 2000);
    CHECK_INT(fake_trace_n(f, PN_T_TODO_SAVE), 1); CHECK_INT(fake_trace_n(f, PN_T_TODO_EDIT), 1);
    fake_run(f, 10000); ack_all(f, "todo_op"); fake_run(f, 40000); CHECK_INT(fake_trace_n(f, PN_T_TODO_SAVE), 1);
    fake_free(f);
}

/* ==================== 清空、换人 ==================== */

PN_TEST(wipe_leaves_nothing)
{
    fake_t *f = up_fs();
    CHECK_STR(TODO(f, 1, LIST(td_("td-1", "秘密", "\"remind_at\":1795674600"), td_("td-2", "二", ""))), "ok"); CHECK_STR(CAL(f, 1, ev_("ev-1", "秘密会议", AT(16, 0), 60, "\"join\":true")), "ok");
    RPC_OK(f, "track_put", "{\"items\":[{\"id\":\"tk-1\",\"title\":\"秘密\",\"hint\":\"x\"}]}");
    fake_run(f, 40000);
    /* 一份正排着队要写、还有一份等着写，这时清空 */
    f->lane[PN_LANE_DATA].hold = true;
    CHECK_INT(pn_todo_set_done(f->c, "td-1", true), PN_OK); fake_run(f, 1000);
    CHECK_STR(CAL(f, 2, ev_("ev-2", "秘密会议二", AT(17, 0), 60, "")), "ok");
    f->sv.wiping = true; f->sv.linked = false; note(f, PN_BUS_WIPE, 0); pn_store_wipe(f->c);
    CHECK_INT(st(f)->n_td, 0); CHECK_INT(st(f)->n_ev, 0); CHECK_INT(st(f)->n_track, 0);
    const char *e; cJSON_Delete(fake_rpc(f, "todo_sync", "{\"rev\":9,\"full\":true,\"first\":true,\"more\":false,\"items\":[]}", &e)); CHECK_STR(e, "not_bound");         /* 清到一半不收东西 */
    CHECK_INT(pn_todo_set_done(f->c, "td-2", true), PN_E_STATE); static pn_m_todo_t t; PN_COPY(t.title, "x"); CHECK_INT(pn_todo_add(f->c, &t), PN_E_STATE); CHECK_INT(pn_todo_delete(f->c, "td-2"), PN_E_STATE);
    f->lane[PN_LANE_DATA].hold = false; fake_run(f, 180000);
    CHECK_INT(fake_fs_count(f, PN_VOL_DATA, "st"), 0); CHECK_INT(f->sv.n_settling, 0);
    fake_push_clear(f);
    /* 新主人 */
    f->sv.wiping = false; f->sv.bound = true; f->sv.linked = true; note(f, PN_BUS_BOUND, 1); fake_run(f, 3000);
    CHECK_INT(pn_todo_rev(f->c), 0);
    reboot(f); CHECK_INT(st(f)->n_td, 0); CHECK_INT(st(f)->n_ev, 0); CHECK_INT(f->n_err, 0);
    CHECK_STR(TODO(f, 1, td_("td-1", "新主人的", "")), "ok"); CHECK_STR(todo(f, "td-1")->title, "新主人的"); CHECK_INT(todo(f, "td-1")->state, PNE_TODO_STATE_OPEN);
    fake_free(f);
}

/* 盘上还有上一个人的（清空到一半断了电），这时没有主人：不读、不画、不提醒、不写 */
PN_TEST(nobodys_files)
{
    fake_t *f = up_fs();
    CHECK_STR(TODO(f, 1, td_("td-1", "秘密", "\"remind_at\":1795674600")), "ok"); CHECK_STR(CAL(f, 1, ev_("ev-1", "秘密会议", AT(16, 0), 60, "\"join\":true")), "ok"); fake_run(f, 40000);
    f->sv.bound = false; f->sv.linked = false; reboot(f); fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL); g_n_put = 0;
    CHECK_INT(st(f)->n_td, 0); CHECK_INT(st(f)->n_ev, 0); CHECK_INT(PAGE(f)->n, 0);
    TO(f, AT(16, 0)); CHECK_INT(f->sv.n_card, 0); CHECK_INT(g_n_put, 0);
    /* 绑上新主人：把空的写下去 */
    f->sv.bound = true; note(f, PN_BUS_BOUND, 1); fake_run(f, 3000);
    CHECK(!disk_has(f, "todo00", "秘密")); CHECK(!disk_has(f, "cal", "秘密"));
    fake_free(f);
}

/* ==================== 写满 300 条 ==================== */

static double ms_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }

PN_TEST(full_load)
{
    fake_t *f = up_fs(); char id[40]; const char *v[4]; double mid = 0, last = 0, t0 = 0; size_t bytes = 0, most = 0;
    for (int r = 1; r <= 2; r++) {                              /* 第二遍：每一条都变了 */
        for (int i = 0; i < 300; i += 4) {
            for (int k = 0; k < 4; k++) { snprintf(id, sizeof id, "td-0123456789abcdef-%08d", i + k); v[k] = fat(id, r == 1 ? "旧" : "新"); }
            const char *all = join_(v, 4);
            t0 = ms_now(); CHECK_STR(TODO_PART(f, (unsigned)r, true, i == 0, i + 4 < 300, all, NULL), "ok"); t0 = ms_now() - t0;
            if (i + 4 < 300) mid = PN_MAX(mid, t0); else last = t0;
        }
        f->step_ms_max = 0;
        t0 = ms_now(); fake_run(f, 40000); t0 = ms_now() - t0;
    }
    for (int i = 0; i < AG_SHARDS; i++) { char p[40]; size_t n = 0; snprintf(p, sizeof p, "st/todo%02d.json", i); fake_fs_get(f, PN_VOL_DATA, p, &n); bytes += n; most = PN_MAX(most, n); }
    printf("  300 条都写满：共 %zu KB，最大的一个文件 %zu KB；收一批 4 条最久 %.2f ms，最后一批连同换上整份 %.2f ms；核心线程派活最久一步 %.2f ms，15 个文件写完一共 %.1f ms。带着内存检查，只作参考\n", bytes / 1024, most / 1024, mid, last, f->step_ms_max, t0);
    CHECK_INT(st(f)->n_td, 300); CHECK(most < 32 * 1024); CHECK(bytes < 400 * 1024);
    reboot(f); CHECK_INT(st(f)->n_td, 300); CHECK_INT(pn_todo_rev(f->c), 2); CHECK_HAS(todo(f, "td-0123456789abcdef-00000299")->title, "新新新");
    fake_free(f);
}

PN_MAIN()
