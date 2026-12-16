/*
 * pn_agenda_store.c —— 日程和待办存盘。
 *
 * 300 条待办写成 JSON 有一两百 KB，在核心线程里一次编完要几十毫秒，所以：
 *   - 待办拆成 15 个文件，每个 20 条；一条待办固定住在一个文件里，改一条只重写一个（最多 24 KB）；
 *   - 核心线程只抄一份结构体，变成文字和写盘都在 DATA 线程里，一次一件。
 *
 *   st/todo00.json … todo14.json   {"v":1,"items":[{"x":记号,"t":{待办}}]}
 *   st/todo.json                   {"v":1,"rev":手机第几版,"n":一共几条,"sync":上次对上的时刻}
 *   st/cal.json                    {"v":1,"rev":…,"from":…,"to":…,"items":[{"told":…,"e":{日程}}]}
 *
 * 总表永远最后写。写到一半断电，总表还是旧的版本号，连上手机会从旧版本接着补；
 * 哪个文件坏了，条数对不上，版本号就当 0，手机会重发一整份。
 */
#include "pn_agenda_i.h"
#include <string.h>

#define PN_TAG "agenda"
#define SOON_MS  800                            /* 几次改动合成一次写，同 pn_store */
#define LAZY_MS  30000                          /* 不急的记号攒久一点 */
#define RETRY_MS 5000
#define GIVE_UP  3                              /* 连着几次写不进去，就不再拦着关机和睡觉；之后每分钟试一次 */
#define X_KNOWN  1                              /* 「记号」：手机有这一条；有改动没确认；左移 2 位是哪种改动 */
#define X_CHG    2

typedef struct {
    pn_core_t *c;
    uint32_t gen;
    int      file, r, n;                        /* 写哪个文件、结果、几条 */
    uint32_t rev;
    int64_t  a, b;                              /* 日程：from、to；总表：一共几条、上次对上的时刻 */
    uint8_t  x[AG_SHARD];
    _Alignas(8) char item[];                    /* 待办 pn_m_todo_t × n，或日程 ag_ev_t × n */
} job_t;

static void name_of(char out[PN_S_SHORT], int file)
{
    if (file < AG_SHARDS) pn_fmt(out, PN_S_SHORT, "todo%02d", file); else pn_copy(out, file == AG_F_CAL ? "cal" : "todo", PN_S_SHORT);
}

/* ==================== 写 ==================== */

static void work(void *arg)
{
    job_t *j = arg; const pn_port_t *p = pn_port(j->c);
    cJSON *o = cJSON_CreateObject(), *a;
    bool ok = true;                             /* 内存不够时 cJSON 不报错，只是少几样：不查就会拿残缺的盖掉好的 */
    cJSON_AddNumberToObject(o, "v", 1);
    if (j->file >= AG_SHARDS) cJSON_AddNumberToObject(o, "rev", j->rev);
    if (j->file == AG_F_META) { cJSON_AddNumberToObject(o, "n", (double)j->a); cJSON_AddNumberToObject(o, "sync", (double)j->b); }
    else {
        if (j->file == AG_F_CAL) { cJSON_AddNumberToObject(o, "from", (double)j->a); cJSON_AddNumberToObject(o, "to", (double)j->b); }
        a = cJSON_AddArrayToObject(o, "items");
        for (int i = 0; i < j->n; i++) {
            cJSON *k = cJSON_CreateObject();
            if (j->file == AG_F_CAL) {
                const ag_ev_t *e = (const ag_ev_t *)j->item + i;
                if (e->told) cJSON_AddNumberToObject(k, "told", (double)e->told);
                ok &= cJSON_AddItemToObject(k, "e", pn_m_event_enc(&e->e));
            } else {
                cJSON_AddNumberToObject(k, "x", j->x[i]);
                ok &= cJSON_AddItemToObject(k, "t", pn_m_todo_enc((const pn_m_todo_t *)j->item + i));
            }
            ok &= cJSON_AddItemToArray(a, k);
        }
    }
    char *txt = ok ? cJSON_PrintUnformatted(o) : NULL;
    cJSON_Delete(o);
    if (!txt) j->r = PN_E_NOMEM;
    else {
        char name[PN_S_SHORT], path[PN_S_URL];
        name_of(name, j->file);
        PN_FMT(path, "st/%s.json", name);
        p->fs->mkdirs(p->ctx, PN_VOL_DATA, "st");                           /* 第一次开机和清空之后都没有这个目录 */
        j->r = pn_safe_write(p, PN_VOL_DATA, path, txt, strlen(txt));
    }
    cJSON_free(txt);
}

static void pump(pn_core_t *c, agenda_t *s);
static void on_timer(pn_core_t *c, void *arg) { pump(c, arg); }

static bool todos_dirty(const ag_file_t *f) { for (int i = 0; i < AG_SHARDS; i++) if (f->due[i]) return true; return false; }

/* 用户改的写进去了没有、日程存好了没有：各打一个埋点（docs/05） */
static void report(pn_core_t *c, agenda_t *s, int file, int r)
{
    ag_file_t *f = &s->file;
    if (file == AG_F_CAL && f->synced) {
        pn_trace(c, PN_T_CAL_STORE, !r, r ? r : s->n_ev, r || !s->next_at ? 0 : (int32_t)PN_CLAMP(s->next_at - ag_now(c), 0, INT32_MAX));
        f->synced = false;
    } else if (file < AG_SHARDS && f->edited && (r || !todos_dirty(f))) {
        pn_trace(c, PN_T_TODO_SAVE, !r, r, 0);
        f->edited = false;
    }
}

static void done(void *arg)
{
    job_t *j = arg; pn_core_t *c = j->c; agenda_t *s = pn_state(c, &pn_mod_agenda); ag_file_t *f = &s->file;
    f->busy = false;
    if (j->gen == f->gen) {
        if (j->r) {
            if (f->fails < UINT8_MAX) f->fails++;
            PN_LOGE(c, "第 %d 个文件没写进去（连着第 %d 次）：%s", j->file, f->fails, pn_err_name(j->r));
            f->due[j->file] = pn_now(c) + RETRY_MS;
        } else {
            f->fails = 0;
            if (j->file == AG_F_META) f->n = (int)j->a;
        }
        report(c, s, j->file, j->r);
    }
    pn_del(c, j);
    pump(c, s);
}

static bool start(pn_core_t *c, agenda_t *s, int file)
{
    ag_file_t *f = &s->file; bool cal = file == AG_F_CAL, meta = file == AG_F_META; int n = cal ? s->n_ev : 0;
    if (!cal && !meta) for (int i = 0; i < AG_SHARD; i++) n += s->td[file * AG_SHARD + i].t != NULL;
    job_t *j = pn_new(c, sizeof *j + (size_t)n * (cal ? sizeof(ag_ev_t) : sizeof(pn_m_todo_t)));
    if (!j) return false;
    j->c = c; j->gen = f->gen; j->file = file; j->n = n;
    j->rev = cal ? s->cal_rev : s->todo_rev;
    j->a = cal ? s->cal_from : s->n_td; j->b = cal ? s->cal_to : s->sync_at;
    if (cal) for (int i = 0; i < n; i++) ((ag_ev_t *)j->item)[i] = *s->ev[i];
    else if (!meta) for (int i = 0, k = 0; i < AG_SHARD; i++) {
        const ag_td_t *d = &s->td[file * AG_SHARD + i];
        if (!d->t) continue;
        j->x[k] = (uint8_t)((d->known ? X_KNOWN : 0) | (d->chg != AG_CLEAN ? X_CHG : 0) | d->op << 2);
        ((pn_m_todo_t *)j->item)[k++] = *d->t;
    }
    if (pn_job(c, PN_LANE_DATA, work, done, j)) { pn_del(c, j); return false; }
    f->busy = true; f->due[file] = 0;
    return true;
}

/* 到时间的写一个，写完 done 里接着来；没到时间的把定时器排到最早那个 */
static void pump(pn_core_t *c, agenda_t *s)
{
    ag_file_t *f = &s->file; int64_t now = pn_now(c), next = INT64_MAX;
    for (int i = 0; i < AG_FILES && !f->busy; i++) {
        if (!f->due[i] || (i == AG_F_META && todos_dirty(f))) continue;      /* 总表要等所有待办都写好 */
        if (f->due[i] <= now && !start(c, s, i)) f->due[i] = now + RETRY_MS; /* 线程忙或内存不够，过会儿再来 */
        if (f->due[i]) next = PN_MIN(next, f->due[i]);
    }
    bool left = f->busy || next != INT64_MAX;
    /* 写不进去的时候不留定时器：屏熄了它会每隔几秒把整机叫醒一次。改由每分钟的通知来试 */
    if (f->busy || next == INT64_MAX || f->fails >= GIVE_UP) pn_timer_stop(c, &f->t);
    else pn_timer_start(c, &f->t, (uint32_t)PN_MAX(next - now, 1), on_timer, s);
    bool hold = left && f->fails < GIVE_UP;                                  /* 没写完别关机、别深睡：深睡等于掉电 */
    if (hold != f->holding) { f->holding = hold; pn_settling(c, "agenda", hold); }
}

void ag_store_dirty(pn_core_t *c, agenda_t *s, int file, bool urgent)
{
    ag_file_t *f = &s->file;
    if (ag_closed(c)) return;
    int64_t at = pn_now(c) + (urgent || pn_screen(c) < PN_SCR_DIM ? SOON_MS : LAZY_MS);        /* 屏熄着：早点写完早点睡 */
    bool count = file < AG_SHARDS && f->n != s->n_td && !f->due[AG_F_META];                    /* 条数变了，总表跟着改 */
    if (f->due[file] && f->due[file] <= at && !count) return;                                  /* 已经排上了。同步时一口气会来三百次 */
    if (!f->due[file] || at < f->due[file]) f->due[file] = at;
    if (count) f->due[AG_F_META] = at;
    pump(c, s);
}

void ag_store_all(pn_core_t *c, agenda_t *s) { for (int i = 0; i < AG_FILES; i++) ag_store_dirty(c, s, i, true); }

void ag_store_now(pn_core_t *c, agenda_t *s)
{
    for (int i = 0; i < AG_FILES; i++) if (s->file.due[i]) s->file.due[i] = PN_MAX(pn_now(c), 1);         /* 0 是「不用写」，刚开机时正好是 0 */
    pump(c, s);
}

void ag_store_drop(pn_core_t *c, agenda_t *s)
{
    ag_file_t *f = &s->file;
    memset(f->due, 0, sizeof f->due);
    f->gen++; f->n = 0; f->fails = 0; f->edited = f->synced = false;
    pump(c, s);                                 /* 正在写的那个写完才放手；之后 pn_store 会把整个目录删掉 */
}

/* ==================== 读 ==================== */

static cJSON *open_items(pn_core_t *c, int file, const cJSON **items)
{
    char name[PN_S_SHORT]; name_of(name, file);
    cJSON *o = pn_store_read(c, name);
    if (o && pn_jn(o, "v", 0) != 1) { cJSON_Delete(o); o = NULL; }           /* 以后的固件写的、这一版看不懂：当作没有，手机会重发 */
    *items = o ? cJSON_GetObjectItemCaseSensitive(o, "items") : NULL;
    return o;
}

static void load_todos(pn_core_t *c, agenda_t *s, int file)
{
    const cJSON *a, *j; cJSON *o = open_items(c, file, &a); int i = file * AG_SHARD, end = i + AG_SHARD;
    cJSON_ArrayForEach(j, a) {
        pn_m_todo_t *t = i < end ? pn_new(c, sizeof *t) : NULL; int x = (int)pn_jn(j, "x", 0), k;
        if (!t) break;
        if (pn_m_todo_dec(cJSON_GetObjectItemCaseSensitive(j, "t"), t) || !pn_id_ok(t->id)) { pn_del(c, t); continue; }
        if ((k = ag_find(s, t->id)) >= 0) {     /* 删了又用同一个编号加回来，两个文件只写了一个就断电：留改得晚的那份 */
            const bool stale = t->updated_at <= s->td[k].t->updated_at;
            s->file.due[stale ? file : k / AG_SHARD] = 1;                    /* 另一份要从盘上抹掉，不然以后把它删了，旧的那份又冒出来 */
            if (stale) { pn_del(c, t); continue; }
            pn_del(c, s->td[k].t); memset(&s->td[k], 0, sizeof s->td[k]); s->n_td--;
        }
        ag_td_set(s, i, t);
        s->td[i].known = x & X_KNOWN;
        if (x & X_CHG && x >> 2 < AG_OPS) { s->td[i].chg = AG_EDIT; s->td[i].op = (uint8_t)(x >> 2); s->td[i].seq = ++s->seq; }      /* 不知道手机收到没有，连上再说一遍：它合并几次结果都一样 */
        i++;
    }
    cJSON_Delete(o);
}

static void load_cal(pn_core_t *c, agenda_t *s)
{
    const cJSON *a, *j; cJSON *o = open_items(c, AG_F_CAL, &a);
    cJSON_ArrayForEach(j, a) {
        ag_ev_t *e = s->n_ev < PN_MAX_EVENTS ? pn_new(c, sizeof *e) : NULL;
        if (!e) break;
        if (pn_m_event_dec(cJSON_GetObjectItemCaseSensitive(j, "e"), &e->e) || !pn_id_ok(e->e.id)) { pn_del(c, e); continue; }
        e->told = (int64_t)pn_jn(j, "told", 0);
        s->ev[s->n_ev++] = e;                   /* 存的时候就是排好的 */
    }
    if (o) { s->cal_rev = (uint32_t)pn_jn(o, "rev", 0); s->cal_from = (int64_t)pn_jn(o, "from", 0); s->cal_to = (int64_t)pn_jn(o, "to", 0); }
    cJSON_Delete(o);
}

void ag_store_load(pn_core_t *c, agenda_t *s)
{
    const cJSON *unused; cJSON *o = open_items(c, AG_F_META, &unused);
    for (int f = 0; f < AG_SHARDS; f++) load_todos(c, s, f);
    load_cal(c, s);
    if (o) { s->file.n = (int)pn_jn(o, "n", 0); s->todo_rev = (uint32_t)pn_jn(o, "rev", 0); s->sync_at = (int64_t)pn_jn(o, "sync", 0); }
    cJSON_Delete(o);
    if (s->n_td >= s->file.n) return;
    PN_LOGE(c, "待办少了 %d 条，连上手机重新拿一份", s->file.n - s->n_td);
    s->todo_rev = 0; s->file.due[AG_F_META] = 1;                             /* 记到盘上：再加一条，条数又对上了，就看不出少过 */
}
