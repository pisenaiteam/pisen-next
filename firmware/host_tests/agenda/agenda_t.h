/*
 * agenda_t.h —— 日程、待办、办事的测试共用：一天的时刻、像手机那样发日程和待办、看画面、看推送、看盘上的文件。
 */
#pragma once
#include "fake.h"
#include "agenda/pn_agenda_i.h"

#define AT(h, m)  (1795622400LL + (h) * 3600LL + (m) * 60LL)      /* 2026-11-26（周四）当地几点几分，Unix 秒。测试默认从 14:05 开始 */
#define DAY_S     86400LL
#define PAGE(f)   (&fake_m(f)->agenda)
#define PANEL(f)  (&fake_m(f)->act)
#define JOINV(f)  (&fake_m(f)->join)
#define OV(f)     pn_ov((f)->c)
#define LEFT(f)   fake_gesture((f), PN_G_LEFT, 0)
#define RIGHT(f)  fake_gesture((f), PN_G_RIGHT, 0)
#define TO(f, t)  fake_run((f), (t) * 1000 - (f)->epoch)          /* 走到这个时刻 */
#define NEXT_S(f) ((pn_next_due((f)->c) - (f)->now + (f)->epoch) / 1000)      /* 下一个定时器在什么时刻，Unix 秒 */
#define N_OP(f)   fake_push_n((f), "todo_op")

static inline void phone(fake_t *f, bool on) { f->sv.linked = on; pn_bus(f->c, PN_BUS_SESSION, on, NULL); fake_settle(f); }
static inline void screen(fake_t *f, pn_screen_t s) { f->sv.screen = s; pn_bus(f->c, PN_BUS_SCREEN, (int32_t)s, NULL); fake_settle(f); }
static inline void note(fake_t *f, pn_bus_id_t id, int n) { pn_bus(f->c, id, n, NULL); fake_settle(f); }
static inline fake_t *up(void) { fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); return f; }
static inline fake_t *up_page(void) { fake_t *f = up(); fake_in(f, PN_IN_GO, PN_PG_AGENDA, 0, NULL); return f; }
/* 手机会用 todo_sync 以前，背夹要先把这几条推送确认掉：重启时不许还挂着回调 */
static inline void ack_all(fake_t *f, const char *type) { for (int i = 0; i < f->sv.n_push; i++) if (!f->sv.push[i].done && !strcmp(pn_js(f->sv.push[i].body, "type", ""), type)) { f->sv.push[i].done = true; if (f->sv.push[i].cb) f->sv.push[i].cb(f->c, f->sv.push[i].arg, PN_OK); } fake_settle(f); }

/* ---------- 造一条。keys 写在前面，盖得住后面的默认值 ---------- */
static inline const char *js_(const char *a, const char *keys, const char *b)
{
    static char buf[64][1700]; static int k;
    char *o = buf[k++ % 64];
    snprintf(o, sizeof buf[0], "{%s%s%s,%s}", a, keys && *keys ? "," : "", keys ? keys : "", b);
    return o;
}
static inline const char *ev_(const char *id, const char *title, int64_t start, int min, const char *keys)
{
    char a[300], b[80];
    snprintf(a, sizeof a, "\"id\":\"%s\"", id);
    snprintf(b, sizeof b, "\"start\":%lld,\"end\":%lld", (long long)start, (long long)(start + min * 60));
    char t[700]; snprintf(t, sizeof t, "%s,\"title\":\"%s\"", a, title);
    return js_(t, keys, b);
}
static inline const char *td_(const char *id, const char *title, const char *keys)
{
    char a[80], b[700];
    snprintf(a, sizeof a, "\"id\":\"%s\"", id);
    snprintf(b, sizeof b, "\"title\":\"%s\",\"state\":\"open\",\"created_at\":%lld,\"updated_at\":%lld", title, AT(9, 0), AT(9, 0));
    return js_(a, keys, b);
}

/* ---------- 像手机那样发一批。返回错误名，"ok" = 成了 ---------- */
static char g_req[300 * 1024];
static int g_rev, g_n;                                            /* 上一次回的版本和条数 */
static inline const char *batch(fake_t *f, const char *op, const char *list, unsigned rev, bool full, bool first, bool more, const char *items, const char *del, const char *extra)
{
    const char *e;
    snprintf(g_req, sizeof g_req, "{\"rev\":%u,\"full\":%s,\"first\":%s,\"more\":%s,\"%s\":[%s]%s%s%s%s}", rev, full ? "true" : "false", first ? "true" : "false", more ? "true" : "false",
             list, items ? items : "", del ? ",\"del\":[" : "", del ? del : "", del ? "]" : "", extra ? extra : "");
    cJSON *r = fake_rpc(f, op, g_req, &e);
    if (r) { g_rev = (int)pn_jn(r, "rev", -1); g_n = (int)pn_jn(r, "n", -1); }
    cJSON_Delete(r);
    return e;
}
#define CAL(f, rev, items)                      batch((f), "cal_sync", "events", (rev), true, true, false, (items), NULL, NULL)              /* 一批就是一整份 */
#define CAL_PART(f, rev, full, first, more, items, del) batch((f), "cal_sync", "events", (rev), (full), (first), (more), (items), (del), NULL)
#define CAL_ADD(f, rev, items, del)             batch((f), "cal_sync", "events", (rev), false, true, false, (items), (del), NULL)            /* 一批增量 */
#define TODO(f, rev, items)                     batch((f), "todo_sync", "items", (rev), true, true, false, (items), NULL, NULL)
#define TODO_PART(f, rev, full, first, more, items, del) batch((f), "todo_sync", "items", (rev), (full), (first), (more), (items), (del), NULL)
#define TODO_ADD(f, rev, items, del)            batch((f), "todo_sync", "items", (rev), false, true, false, (items), (del), NULL)

/* 几条连起来，中间加逗号 */
static inline const char *join_(const char *const *v, int n)
{
    static char buf[4][20000]; static int k; char *o = buf[k++ % 4]; size_t w = 0;
    o[0] = 0;
    for (int i = 0; i < n; i++) w += (size_t)snprintf(o + w, sizeof buf[0] - w, "%s%s", i ? "," : "", v[i]);
    return o;
}
#define LIST(...) join_((const char *const[]){ __VA_ARGS__ }, (int)(sizeof((const char *const[]){ __VA_ARGS__ }) / sizeof(char *)))

/* ---------- 看 ---------- */
static inline int at_row(fake_t *f, const char *id) { for (int i = 0; i < PAGE(f)->n; i++) if (!strcmp(PAGE(f)->rows[i].id, id)) return i; return -1; }
static inline const pn_agenda_row_t *row(fake_t *f, const char *id) { static const pn_agenda_row_t none; int i = at_row(f, id); return i < 0 ? &none : &PAGE(f)->rows[i]; }
static inline int at_done(fake_t *f, const char *id) { for (int i = 0; i < PAGE(f)->n_done; i++) if (!strcmp(PAGE(f)->done[i].id, id)) return i; return -1; }
static inline const pn_m_todo_t *todo(fake_t *f, const char *id) { static const pn_m_todo_t none; const pn_m_todo_t *t = pn_todo_find(f->c, id); return t ? t : &none; }
static inline const pn_m_card_t *card(fake_t *f, const char *id) { return pn_card_find(f->c, id); }
static inline const cJSON *op_todo(fake_t *f, int nth) { return cJSON_GetObjectItem(fake_push(f, "todo_op", nth), "todo"); }
static inline int btn_at(fake_t *f, const char *label) { for (int i = 0; i < PANEL(f)->n; i++) if (!strcmp(PANEL(f)->btns[i].b.label, label)) return i; return -1; }
#define OP_IS(f, nth, want_what, want_id) do { const cJSON *p_ = fake_push((f), "todo_op", (nth)); CHECK(p_ != NULL); CHECK_STR(pn_js(p_, "what", ""), (want_what)); \
    CHECK_STR(pn_js(cJSON_GetObjectItem(p_, "todo"), "id", ""), (want_id)); CHECK(pn_id_ok(pn_js(p_, "op_id", ""))); } while (0)

/* 盘上的一个 st/ 文件，跳过第一行的文件头。没有返回 NULL。调用方 cJSON_Delete */
static inline cJSON *disk(fake_t *f, const char *name)
{
    char path[64]; size_t n = 0; snprintf(path, sizeof path, "st/%s.json", name);
    const char *d = (const char *)fake_fs_get(f, PN_VOL_DATA, path, &n), *b = d ? memchr(d, '\n', n) : NULL;
    return b ? cJSON_ParseWithLength(b + 1, n - (size_t)(b + 1 - d)) : NULL;
}
/* 这块内存里还有没有这个字：清空以后到处找一遍 */
static inline bool mem_has(const void *p, size_t n, const char *what)
{
    const size_t k = strlen(what);
    for (size_t i = 0; i + k <= n; i++) if (!memcmp((const char *)p + i, what, k)) return true;
    return false;
}
static inline bool disk_has(fake_t *f, const char *name, const char *what)
{
    char path[64]; size_t n = 0, k = strlen(what); snprintf(path, sizeof path, "st/%s.json", name);
    const uint8_t *d = fake_fs_get(f, PN_VOL_DATA, path, &n);
    for (size_t i = 0; d && i + k <= n; i++) if (!memcmp(d + i, what, k)) return true;
    return false;
}
/* 重启前：挂着回调的推送先扔掉（核心没了，回调也跟着没了） */
static inline void reboot(fake_t *f) { fake_settle(f); fake_push_clear(f); fake_reboot(f); }
static inline void cut(fake_t *f, fake_cut_t how) { fake_push_clear(f); fake_power_cut(f, how); }

/* ---------- 数内存：pn_new 的一个数，cJSON 的一个数 ---------- */
static int g_live, g_js;
static inline void *js_alloc(size_t n) { g_js++; return malloc(n); }
static inline void js_free(void *p) { g_js -= p != NULL; free(p); }
static inline void count_on(fake_t *f);
static inline void *cnt_alloc(void *ctx, size_t n) { (void)ctx; g_live++; return calloc(1, n ? n : 1); }
static inline void cnt_free(void *ctx, void *p) { (void)ctx; g_live--; free(p); }
/* 开机之前叫 */
static inline void count_on(fake_t *f) { g_live = g_js = 0; f->port.alloc = cnt_alloc; f->port.free = cnt_free; cJSON_InitHooks(&(cJSON_Hooks){ js_alloc, js_free }); }
static inline fake_t *up_counted(void) { fake_t *f = fake_new(NULL); count_on(f); fake_boot(f, PN_BOOT_POWER_ON); return f; }
