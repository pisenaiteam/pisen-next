/*
 * pn_fsman.c —— 录音盘：什么时候通电、坏了怎么办、还剩多少、谁能独占它。
 *
 * 几条定死的：
 *   - 只有录音盘线程知道「这一刻挂着没有」（s->up）。核心这边只留一份结论（s->st），由每件活做完时更新。
 *   - 通电、挂载、断电都排在录音盘线程里，和读写按顺序来，所以 pn_sd_job 的 work 跑的时候盘一定挂着。
 *   - 挂不上绝不自动格式化。只有两种情况会格式化：用户在背夹屏上按了确认；解绑和恢复出厂（用户已经确认过）。
 *   - 数字：记录占的地方从索引里加出来，空闲是每件活做完顺手问盘的，所以不用全盘扫。每天空闲时校准一次。
 */
#define PN_TAG "fsman"
#include "pn_fsman_i.h"
#include <string.h>

fsman_t *fsm(pn_core_t *c) { return pn_state(c, &pn_mod_fsman); }
int64_t fsm_secs(pn_core_t *c) { return pn_epoch(c) / 1000; }

static void arm_idle(fsman_t *s);
static void auto_clean(fsman_t *s);
static void mark_bad(fsman_t *s, int err);
static void probe(fsman_t *s);
static void probe_fire(pn_core_t *c, void *a);

/* ==================== 录音盘线程 ==================== */

enum { J_RUN = 0, J_UNMOUNT, J_REMOUNT, J_FORMAT };
typedef struct {
    fsman_t *s; void (*work)(void *); void (*done)(void *); void *arg;
    uint8_t op; bool fresh, space; int r; int32_t up_ms, mnt_ms; uint64_t total, free;
} sdj_t;

static int w_mount(fsman_t *s, const pn_port_t *p, sdj_t *j)
{
    if (s->up) return PN_OK;
    int r = PN_E_IO; int64_t t0 = p->now_ms(p->ctx), t = t0;
    for (int i = 0; i < FS_MOUNT_TRY; i++) {
        t = p->now_ms(p->ctx);
        r = p->fs->mount(p->ctx, PN_VOL_SD);
        if (!r || r == PN_E_CRC) break;                /* 卡是好的、里面的内容认不出来：再试也一样 */
    }
    int64_t now = p->now_ms(p->ctx);
    j->up_ms = (int32_t)(now - t0); j->mnt_ms = (int32_t)(now - t);
    if (!r) s->up = j->fresh = true;
    return r;
}

static void sdj_work(void *v)
{
    sdj_t *j = v; fsman_t *s = j->s; const pn_port_t *p = pn_port(s->c);
    if (j->op == J_UNMOUNT || j->op == J_REMOUNT) {
        if (s->up) {
            j->r = p->fs->unmount(p->ctx, PN_VOL_SD);
            if (j->r == PN_E_STATE) return;            /* 还有文件开着：原样留着，过会儿再说 */
            s->up = false;                             /* 别的错误也当它断开了：下次通电重新认 */
        }
        if (j->op == J_UNMOUNT) return;
    }
    if (j->op == J_FORMAT) {
        j->r = p->fs->format(p->ctx, PN_VOL_SD);
        if (j->r == PN_E_STATE) return;
        s->up = j->fresh = !j->r;
    } else j->r = w_mount(s, p, j);
    if (j->r) return;
    if (j->work) j->work(j->arg);
    j->space = p->fs->space(p->ctx, PN_VOL_SD, &j->total, &j->free) == PN_OK;
}

/* ==================== 核心线程：派活和状态 ==================== */

static void awake(fsman_t *s)
{
    bool on = s->jobs > 0 || s->st == V_ON;            /* 盘通着电就不能让整机睡过去：深睡会直接断它的电 */
    if (on != s->awake) pn_no_sleep(s->c, "fs", s->awake = on);
}

static void set_st(fsman_t *s, fs_vst_t st, int err)
{
    fs_vst_t was = s->st;
    s->st = st; s->err = err;
    if (was == st) return;
    awake(s);
    if ((was == V_ON && st == V_OFF) || (was == V_OFF && st == V_ON)) { fsm_calc(s); return; }      /* 通电断电是家常便饭，不吵别人 */
    fsm_announce(s);
}

static void save(fsman_t *s) { pn_store_dirty(s->c, "fs"); }

/* 一次挂盘（或格式化）的结果 */
static void mounted(fsman_t *s, sdj_t *j)
{
    pn_core_t *c = s->c;
    bool first = s->st != V_OFF && s->st != V_ON;
    if (j->fresh && j->op != J_FORMAT && !s->mounted_once) { s->mounted_once = true; pn_trace(c, PN_T_STORE_MOUNT, true, j->up_ms, j->mnt_ms); }
    if (j->space) { s->total = j->total; s->free = j->free; }
    if (!s->known && !pn_has(c, PN_CAP_SD)) { set_st(s, V_NONE, 0); fsm_submit(s, NULL, NULL, NULL); return; }   /* 平台说没有这个能力：不用它，断电 */
    if (!s->known) { s->known = true; save(s); }
    if (s->fx == FX_NONE || s->fx == FX_CHECK) set_st(s, V_ON, 0);
    else { s->st = V_ON; s->err = 0; awake(s); }
    if (first && s->fx == FX_NONE && !s->off) { s->faults = 0; s->good_at = pn_now(c); s->cal_at = s->good_at + FS_CAL_MS; lib_disk_up(c); }
}

static void unmountable(fsman_t *s, sdj_t *j)
{
    pn_core_t *c = s->c;
    if (!s->mounted_once) { s->mounted_once = true; if (s->known || j->r == PN_E_CRC) pn_trace(c, PN_T_STORE_MOUNT, false, j->r, 0); }
    if (s->fx == FX_WIPE || s->fx == FX_FORMAT) return;                        /* 由那件事自己收场 */
    if (!s->known && j->r != PN_E_CRC) { set_st(s, V_NONE, 0); return; }       /* 从来没见过、也不应答 = 这台没装。有应答但认不出内容 = 有盘，坏了或没格式化过 */
    PN_LOGE(c, "录音盘挂不上：%s", pn_err_name(j->r));
    if (!s->known) { s->known = true; save(s); }
    mark_bad(s, j->r);
}

static void sdj_done(void *v)
{
    sdj_t *j = v; fsman_t *s = j->s; pn_core_t *c = s->c;
    s->jobs--; s->last_r = j->r;
    if (j->op == J_UNMOUNT) {
        if (j->r == PN_E_STATE) s->want_cut = s->st == V_FAULT;
        else if (s->st == V_ON) set_st(s, V_OFF, 0);
    } else if (j->op != J_RUN && j->r == PN_E_STATE) {
        /* 还有文件没关：没挂也没拆，什么都没变。坏着的过一会儿再试 */
        if (j->op == J_REMOUNT && s->st == V_FAULT) pn_timer_start(c, &s->t_retry, FS_HUSH_MS, probe_fire, s);
    } else if (j->r) unmountable(s, j);
    else {
        bool moved = j->space && (j->free != s->free || j->total != s->total);
        mounted(s, j);
        if (moved) { fsm_calc(s); fsm_usage(c); }
    }
    if (j->done) j->done(j->arg);
    pn_del(c, j);
    awake(s);
    arm_idle(s);
}

static int submit(fsman_t *s, uint8_t op, void (*work)(void *), void (*done)(void *), void *arg)
{
    sdj_t *j = pn_new(s->c, sizeof *j);
    if (!j) return PN_E_AGAIN;
    j->s = s; j->op = op; j->work = work; j->done = done; j->arg = arg;
    int r = pn_job(s->c, PN_LANE_SD, sdj_work, sdj_done, j);
    if (r) { pn_del(s->c, j); return r; }
    s->jobs++; pn_timer_stop(s->c, &s->t_idle); awake(s);
    return PN_OK;
}
int fsm_submit(fsman_t *s, void (*work)(void *), void (*done)(void *), void *arg) { return submit(s, work || done ? J_RUN : J_UNMOUNT, work, done, arg); }

int fsm_why(pn_core_t *c)
{
    fsman_t *s = fsm(c);
    if (s->st == V_USB || s->st == V_FAULT) return PN_E_STATE;
    if (s->fx) return PN_E_AGAIN;
    return s->st == V_NONE ? PN_E_UNSUPPORTED : PN_OK;
}
bool fsm_ok(pn_core_t *c) { fsman_t *s = fsm(c); return !s->fx && (s->st == V_ON || s->st == V_OFF); }
const char *fsm_wire(pn_core_t *c)
{
    fsman_t *s = fsm(c);
    return !s->fx && (s->st == V_NONE || s->st == V_FAULT) ? PN_ERR_NO_MEDIA : PN_ERR_BUSY;
}

int pn_sd_job(pn_core_t *c, void (*work)(void *arg), void (*done)(void *arg), void *arg)
{
    int r = fsm_why(c);                                /* 还没试挂完（V_WAIT）时照收：排在试挂后面，挂不上 work 就不跑 */
    return r ? r : submit(fsm(c), J_RUN, work, done, arg);
}

/* ---------- 空闲断电 ---------- */

bool fsm_in_use(pn_core_t *c) { return pn_rec_on(c) || !pn_rec_idle(c) || pn_xfer_busy(c); }
static void idle_fire(pn_core_t *c, void *a)
{
    fsman_t *s = a;
    if (s->st != V_ON || s->jobs) return;
    if (fsm_in_use(c) || submit(s, J_UNMOUNT, NULL, NULL, NULL)) arm_idle(s);
}
static void arm_idle(fsman_t *s) { if (!s->jobs && s->st == V_ON && !s->off && s->fx != FX_WIPE) pn_timer_start(s->c, &s->t_idle, FS_IDLE_MS, idle_fire, s); }

/* ---------- 试挂、坏了以后 ---------- */

static void probe_fire(pn_core_t *c, void *a) { (void)c; probe(a); }
/* 试着挂一次。开机、能力变了、坏了以后隔一阵都走这里。坏着的要断电重来：卡锁死了不断电好不了，还挂着就说「挂上了」是骗自己 */
static void probe(fsman_t *s)
{
    if (s->fx || s->off || s->st == V_USB) return;
    if (submit(s, s->st == V_FAULT ? J_REMOUNT : J_RUN, NULL, NULL, NULL)) pn_timer_start(s->c, &s->t_retry, 1000, probe_fire, s);
}

/* 坏了就把它的电断掉，不白耗着；下次再试、检查、清空都是重新上电。有文件没关、线程满了，过会儿再断 */
static void cut(fsman_t *s) { s->want_cut = s->st == V_FAULT && !s->fx && submit(s, J_UNMOUNT, NULL, NULL, NULL); }

static void mark_bad(fsman_t *s, int err)
{
    static const uint32_t WAIT[] = { 30000, 300000, 1800000 };                 /* 自己再试几次就不试了，免得坏盘一直反复通电。待样机定 */
    if ((s->st == V_ON || s->st == V_OFF) && pn_now(s->c) - s->good_at > FS_REMOUNT_WIN) s->retries = 0;     /* 好好用了一阵才坏的，从头算；刚救回来又坏，接着上回算 */
    s->faults = 0;
    set_st(s, V_FAULT, err); cut(s);
    if (err == PN_E_CRC) return;
    if (pn_rec_id(s->c)[0]) pn_timer_start(s->c, &s->t_retry, WAIT[0], probe_fire, s);                    /* 还有声音攒在内存里等着写：rec 停下后只等两分钟，这时别歇久了 */
    else if (s->retries < (int)PN_ARRAY_LEN(WAIT)) pn_timer_start(s->c, &s->t_retry, WAIT[s->retries++], probe_fire, s);
}

static void remount(fsman_t *s);
static void remount_fire(pn_core_t *c, void *a) { (void)c; remount(a); }
static void remount_done(void *a) { fsman_t *s = a; s->faults = 0; s->remounting = false; lib_disk_free(s->c); }
static void remount(fsman_t *s)
{
    pn_core_t *c = s->c;
    if (s->fx || s->off || (s->st != V_ON && s->st != V_OFF)) return;
    /* 正在录、正在传也照拆：他们每次读写都是自己开、自己关，两件活之间没有开着的文件（pn_sd_job 的约定） */
    int64_t now = pn_now(c);
    if (now - s->remount_at > FS_REMOUNT_WIN) s->remounts = 0;
    if (s->remounts >= FS_REMOUNT_MAX) { PN_LOGE(c, "重挂了 %d 次还在出错", s->remounts); mark_bad(s, PN_E_IO); return; }
    if (submit(s, J_REMOUNT, NULL, remount_done, s)) { pn_timer_start(c, &s->t_retry, 1000, remount_fire, s); return; }
    s->remounting = true; s->remounts++; s->remount_at = now;
    pn_trace(c, PN_T_STORE_REMOUNT, true, s->remounts, 0);
}

void fsm_fault(pn_core_t *c, int err, fs_step_t step)
{
    fsman_t *s = fsm(c); int64_t now = pn_now(c);
    if (err == PN_E_NOSPACE) { PN_LOGW(c, "录音盘写满了"); fsm_usage(c); auto_clean(s); return; }
    if (err != PN_E_IO && err != PN_E_TIMEOUT && err != PN_E_CRC) return;      /* 没这个文件、被占用……不是盘的错 */
    if (step != s->last_step || now - s->last_step_at > FS_FAULT_WIN_MS) pn_trace(c, PN_T_STORE_ERR, false, err, step);
    s->last_step = step; s->last_step_at = now;
    if (s->fx || s->remounting || (s->st != V_ON && s->st != V_OFF)) return;                 /* 正在重挂：这是重挂前派出去的活报的，不再算一遍 */
    if (now - s->fault_at > FS_FAULT_WIN_MS) s->faults = 0;
    s->fault_at = now; s->faults++;
    PN_LOGW(c, "录音盘出错（第 %d 次）：%s", s->faults, pn_err_name(err));
    if (s->faults >= FS_FAULT_REMNT) remount(s);
}
/* 外面的人不说是哪一步：录音时多半是写，其余多半是读 */
void pn_sd_fault(pn_core_t *c, int err) { fsm_fault(c, err, pn_rec_on(c) ? FS_OP_WRITE : FS_OP_READ); }

/* ==================== 数字 ==================== */

/* 过了 24 小时、可以删的导出文件：几个，kb 加上它们的大小 */
static int exports_due(fsman_t *s, uint32_t *kb)
{
    int64_t now = fsm_secs(s->c); int n = 0;
    for (int i = 0; now && i < s->dir[0].n; i++) { const fs_file_t *f = &s->dir[0].f[i]; if (f->at >= PN_EPOCH_MIN / 1000 && f->at + FS_EXPORT_S <= now) { n++; *kb += (f->bytes + 1023) / 1024; } }
    return n;
}

void fsm_calc(fsman_t *s)
{
    pn_m_fs_info_t *i = &s->info; lib_use_t u;
    lib_use(s->c, &u);
    static const uint8_t ST[] = { [V_WAIT] = PNE_FS_STATE_OFF, [V_NONE] = PNE_FS_STATE_NONE, [V_OFF] = PNE_FS_STATE_OFF, [V_ON] = PNE_FS_STATE_OK, [V_USB] = PNE_FS_STATE_USB, [V_FAULT] = PNE_FS_STATE_FAULT };
    i->st = s->fx && s->st != V_USB ? PNE_FS_STATE_BUSY : s->st == V_WAIT && !s->known ? PNE_FS_STATE_NONE : ST[s->st];
    bool none = i->st == PNE_FS_STATE_NONE;
    i->total = none ? 0 : (uint32_t)(s->total / 1024);
    i->free = none ? 0 : (uint32_t)(s->free / 1024);
    i->rec = u.rec; i->text = u.text; i->trash = u.trash; i->export = s->dir[0].kb; i->log = s->dir[1].kb;
    i->free_min = i->free > FS_KEEP_KB ? (i->free - FS_KEEP_KB) / FS_KB_PER_MIN : 0;
    i->unsynced = u.unsynced;
    i->cleanable = u.ack; exports_due(s, &i->cleanable);
    i->err[0] = 0; i->has = 0;
    if (i->st == PNE_FS_STATE_FAULT) {
        PN_COPY(i->err, s->err == PN_E_CRC ? "录音盘上的内容认不出来" : s->err == PN_E_NOTFOUND ? "录音盘没有应答" : "录音盘读写出错");
        i->has = PN_M_FS_INFO_HAS_ERR;
    }
}

static bool far_off(uint32_t a, uint32_t b, uint32_t d) { return a > b ? a - b >= d : b - a >= d; }
/* 变得够多才告诉别人：录音时空闲每两秒都在变 */
static bool worth(const pn_m_fs_info_t *a, const pn_m_fs_info_t *b)
{
    static const uint16_t LINE[] = { 120, 15, FS_MIN_REC_MIN, 1 };             /* 跨过这些线时界面上的话会变（docs/03 G02、G15） */
    for (size_t i = 0; i < PN_ARRAY_LEN(LINE); i++) if ((a->free_min < LINE[i]) != (b->free_min < LINE[i])) return true;
    return a->st != b->st || strcmp(a->err, b->err) || a->unsynced != b->unsynced || a->total != b->total || far_off(a->free, b->free, 1024)
        || far_off(a->rec, b->rec, 1024) || far_off(a->text, b->text, 1024) || far_off(a->trash, b->trash, 1) || far_off(a->export, b->export, 1)
        || far_off(a->log, b->log, 1) || far_off(a->cleanable, b->cleanable, 1024) || (!a->cleanable) != (!b->cleanable);
}

void fsm_announce(fsman_t *s)
{
    pn_core_t *c = s->c;
    fsm_calc(s);
    s->sent = s->info;
    save(s);
    pn_bus(c, PN_BUS_FS, 0, NULL);
    pn_touch_page(c, PN_PG_STORAGE); pn_touch_page(c, PN_PG_FILES);
    if (!pn_linked(c)) return;                         /* 手机连上后会问 fs_stat，也会收到 state */
    pn_p_fs_evt_t e = { .info = s->info };
    pn_push(c, pn_p_fs_evt_enc(&e), PN_P_FS_EVT_FLAGS, NULL, NULL);
}

static void info_fire(pn_core_t *c, void *a)
{
    fsman_t *s = a;
    fsm_calc(s);
    if (worth(&s->info, &s->sent)) fsm_announce(s);
    else pn_touch_page(c, PN_PG_STORAGE);
    auto_clean(s);
}
void fsm_usage(pn_core_t *c) { fsman_t *s = fsm(c); if (!s->t_info.on && !s->off) pn_timer_start(c, &s->t_info, 2000, info_fire, s); }
const pn_m_fs_info_t *pn_fs(pn_core_t *c) { return &fsm(c)->info; }

bool pn_fs_can_rec(pn_core_t *c, char *why, size_t cap)
{
    fsman_t *s = fsm(c); const char *t = NULL; char b[PN_S_HEAD];
    if (s->st == V_USB) t = "电脑正在用录音盘，先结束再录";
    else if (s->fx) t = s->fx == FX_CHECK ? "正在检查录音盘，等一会儿" : "录音盘正忙，等一会儿";
    else if (s->st == V_NONE || (s->st == V_WAIT && !s->known)) t = "录音盘不可用，录不了音";
    else if (s->st == V_FAULT) t = "录音盘有问题，去「存储」里修复";
    else if (lib_full(c)) t = "记录存满了，先删掉一些旧的";
    else if (s->total && s->info.free_min < FS_MIN_REC_MIN) { PN_FMT(b, "只剩 %u 分钟，先去「存储」里清理", (unsigned)s->info.free_min); t = b; }
    if (why && cap) pn_copy(why, t ? t : "", cap);
    return !t;
}

/* ==================== 清理 ==================== */

int fsm_clean_calc(fsman_t *s, uint32_t *kb)
{
    lib_use_t u; lib_use(s->c, &u);
    *kb = u.ack;
    return u.n_ack + exports_due(s, kb);
}

typedef struct { fsman_t *s; uint32_t gen; uint8_t kind; int n, gone; char name[FS_FILES][PN_S_NAME]; } rm_t;
static void rm_work(void *v)
{
    rm_t *j = v; const pn_port_t *p = pn_port(j->s->c); char path[PN_S_URL];
    for (int i = 0; i < j->n; i++) { PN_FMT(path, "%s/%s", j->kind ? "log" : "export", j->name[i]); int r = p->fs->unlink_(p->ctx, PN_VOL_SD, path); if (!r || r == PN_E_NOTFOUND) j->gone++; }
}
static void rm_done(void *v) { rm_t *j = v; fsman_t *s = j->s; pn_core_t *c = s->c; if (j->gen == s->gen && j->gone) fsm_list(s, 0, 0, 0, NULL); pn_del(c, j); }
/* 过了 24 小时的导出文件删掉（调研 03 §4.8）。删不成不要紧，下一轮再来 */
static void drop_exports(fsman_t *s)
{
    uint32_t kb = 0; int64_t now = fsm_secs(s->c);
    if (!exports_due(s, &kb) || !fsm_ok(s->c) || fsm_in_use(s->c)) return;
    rm_t *j = pn_new(s->c, sizeof *j);
    if (!j) return;
    j->s = s; j->gen = s->gen;
    for (int i = 0; i < s->dir[0].n; i++) { const fs_file_t *f = &s->dir[0].f[i]; if (f->at >= PN_EPOCH_MIN / 1000 && f->at + FS_EXPORT_S <= now) PN_COPY(j->name[j->n++], f->name); }
    if (pn_sd_job(s->c, rm_work, rm_done, j)) pn_del(s->c, j);
}

static void low_card(fsman_t *s)
{
    pn_core_t *c = s->c; bool have = pn_card_find(c, "ck-storage") != NULL;
    bool known = s->total && (s->st == V_ON || s->st == V_OFF);
    if (have && (!known || s->info.free > FS_LOW_OFF_KB)) { pn_card_drop(c, "ck-storage"); return; }
    if (have || !known || s->info.free > FS_LOW_KB || pn_rec_on(c)) return;
    pn_m_card_t *k = &s->card; int64_t now = fsm_secs(c); char left[PN_S_NAME];
    memset(k, 0, sizeof *k);
    pn_fmt_span(left, sizeof left, s->info.free_min);
    PN_COPY(k->id, "ck-storage"); k->kind = PNE_CARD_KIND_STORAGE; k->pri = 3;
    k->show_at = now; k->expire_at = now ? now + 7 * 86400 : 0;
    PN_COPY(k->pill, "录音快放不下了"); PN_COPY(k->title, "录音快放不下了，连上手机传一下");
    PN_FMT(k->body, "还能录约 %s。有 %u 场只在背夹里，传到手机以后就能清出地方。", left, (unsigned)s->info.unsynced);
    PN_COPY(k->yes, "去看看"); PN_COPY(k->no, "先不管");
    k->has = PN_M_CARD_HAS_BODY | PN_M_CARD_HAS_NO; k->rev = 1;
    if (pn_card_put(c, k) >= 0) pn_trace(c, PN_T_STORE_FULL, true, (int32_t)(s->info.free / 1024), 0);
}

static void clean_end(fsman_t *s)
{
    pn_core_t *c = s->c;
    if (!s->cl.on) return;
    int left = lib_owed(c, LF_NOAUDIO | LF_PURGE); bool over = !left;
    if (!over && !s->cl.token) return;                 /* 没人等着应答：全部办完再算 */
    pn_timer_stop(c, &s->t_clean);
    if (s->cl.token) {                                 /* 到点还没清完：先按清完的报，剩下的接着清，清完会推 fs_evt */
        int n = PN_MAX(s->cl.n - left, 0);
        pn_r_fs_clean_t a = { .n = (uint16_t)n, .freed_kb = s->cl.n ? (uint32_t)((uint64_t)s->cl.kb * (unsigned)n / (unsigned)s->cl.n) : 0 };
        pn_rpc_finish(c, s->cl.token, PN_OK, pn_r_fs_clean_enc(&a));
        s->cl.token = 0;
    }
    if (!over) return;
    s->cl.on = false;
    pn_trace(c, PN_T_STORE_CLEAN, true, (int32_t)(s->cl.kb / 1024), (int32_t)(s->info.free / 1024));
    fsm_calc(s);
    fsm_announce(s);
    if (pn_page(c) == PN_PG_STORAGE && s->cl.n) { char t[PN_S_HEAD], z[PN_S_SHORT]; pn_fmt_size(z, sizeof z, (uint64_t)s->cl.kb * 1024); PN_FMT(t, "清出了 %s", z); fsp_msg(s, t); }
}
static void clean_fire(pn_core_t *c, void *a) { (void)c; clean_end(a); }
void fsm_lib_idle(pn_core_t *c) { fsman_t *s = fsm(c); clean_end(s); low_card(s); }

/* 用户要清理（屏上按过确认，或者手机发的）：手机已经有的声音全删，过期的导出也删。最近删除里的不动，那里另有「全部清掉」 */
void fsm_clean_start(fsman_t *s, uint32_t token)
{
    uint32_t kb = 0, ex = 0; int ne = exports_due(s, &ex), n = lib_drop_audio(s->c, true, 0, &kb);
    drop_exports(s);
    s->cl.on = true; s->cl.token = n ? token : 0; s->cl.n = n + ne; s->cl.kb = kb + ex;              /* 没有声音要删就不用等：叫的人当场应答 */
    if (s->cl.token) pn_timer_start(s->c, &s->t_clean, FS_CLEAN_MS, clean_fire, s);
    if (!n) clean_end(s);
    pn_touch_page(s->c, PN_PG_STORAGE);
}

bool fsm_tight(pn_core_t *c) { fsman_t *s = fsm(c); return s->total && s->info.free <= FS_AUTO_KB + FS_AUTO_MORE_KB && pn_set(c)->auto_clean; }

/* 快满了自己清：先最近删除和过期导出，再从旧到新删手机已经有的声音，够了就停（调研 03 §4.8） */
static void auto_clean(fsman_t *s)
{
    pn_core_t *c = s->c;
    if (!s->total || !fsm_ok(c) || s->cl.on || s->off || pn_wiping(c)) return;
    if (s->info.free > FS_AUTO_KB || fsm_in_use(c)) { low_card(s); return; }
    if (pn_set(c)->auto_clean && !lib_owed(c, LF_NOAUDIO | LF_PURGE)) {
        uint32_t need = FS_AUTO_KB + FS_AUTO_MORE_KB - s->info.free, a = 0, b = 0;
        drop_exports(s);
        int n = lib_empty_trash(c, false, need, &a);
        if (a < need) n += lib_drop_audio(c, false, need - a, &b);
        if (n) { PN_LOGW(c, "空间不多了，自动清 %d 条", n); s->cl.on = true; s->cl.token = 0; s->cl.n = n; s->cl.kb = a + b; return; }
    }
    low_card(s);
}

/* ==================== 导出和日志的列表 ==================== */

bool fsm_name_ok(const char *n)
{
    size_t k = strlen(n);
    if (!k || k >= PN_S_NAME || n[0] == '.') return false;
    for (const char *p = n; *p; p++) if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || strchr("._-", *p))) return false;
    return true;
}

typedef struct { fsman_t *s; uint32_t gen, token; uint8_t kind, limit; char cursor[PN_S_NAME]; bool ran; struct { fs_file_t f[FS_FILES]; uint8_t n; uint32_t kb; } dir[2]; int cur; } ls_t;
static int ls_cb(void *u, const char *name, const pn_stat_t *st)
{
    ls_t *j = u;
    if (st->dir || !fsm_name_ok(name)) return 0;
    j->dir[j->cur].kb += PN_MAX((uint32_t)((st->size + 1023) / 1024), (uint32_t)LIB_CLUSTER_KB);
    /* 只留最新的 FS_FILES 个，按时间倒着排 */
    fs_file_t x = { .bytes = (uint32_t)st->size, .at = st->mtime / 1000 }; PN_COPY(x.name, name);
    fs_file_t *f = j->dir[j->cur].f; int n = j->dir[j->cur].n, i = n;
    while (i > 0 && (f[i - 1].at < x.at || (f[i - 1].at == x.at && strcmp(f[i - 1].name, x.name) < 0))) i--;
    if (i >= FS_FILES) return 0;
    if (n < FS_FILES) j->dir[j->cur].n = (uint8_t)++n;
    memmove(&f[i + 1], &f[i], (size_t)(n - 1 - i) * sizeof *f);
    f[i] = x;
    return 0;
}
static void ls_work(void *v)
{
    ls_t *j = v; const pn_port_t *p = pn_port(j->s->c);
    for (j->cur = 0; j->cur < 2; j->cur++) p->fs->list(p->ctx, PN_VOL_SD, j->cur ? "log" : "export", ls_cb, j);      /* 没有这个目录 = 没有文件 */
    j->ran = true;
}
static void ls_done(void *v)
{
    ls_t *j = v; fsman_t *s = j->s; pn_core_t *c = s->c;
    s->listing = false;
    if (j->gen == s->gen && j->ran) { memcpy(s->dir, j->dir, sizeof s->dir); s->listed = true; fsm_calc(s); fsm_usage(c); pn_touch_page(c, PN_PG_FILES); }
    if (j->token) {
        int err = j->ran ? PN_OK : PN_E_IO;
        cJSON *o = j->ran ? fsp_list_rsp(s, j->kind, j->limit, j->cursor, &err) : NULL;
        pn_rpc_finish(c, j->token, err, o);
    }
    pn_del(c, j);
}
int fsm_list(fsman_t *s, uint32_t token, uint8_t kind, uint8_t limit, const char *cursor)
{
    if (!token && s->listing) return PN_OK;
    ls_t *j = pn_new(s->c, sizeof *j);
    if (!j) return PN_E_NOMEM;
    j->s = s; j->gen = s->gen; j->token = token; j->kind = kind; j->limit = limit; PN_COPY(j->cursor, cursor);
    int r = pn_sd_job(s->c, ls_work, ls_done, j);
    if (r) { pn_del(s->c, j); return r; }
    s->listing = true;
    return PN_OK;
}

void fsm_dirs(pn_core_t *c) { fsm_list(fsm(c), 0, 0, 0, NULL); }

/* ==================== 独占整个盘的事 ==================== */

const char *fsm_guard(fsman_t *s)
{
    pn_core_t *c = s->c;
    if (pn_rec_on(c) || !pn_rec_idle(c)) return PN_ERR_RECORDING;
    if (pn_call_on(c)) return PN_ERR_IN_CALL;
    if (s->fx || s->off || pn_ota_on(c) || pn_wiping(c)) return PN_ERR_BUSY;
    return NULL;
}
const char *fsm_say(const char *w)
{
    static const struct { const char *w, *t; } T[] = {
        { PN_ERR_RECORDING, "正在录音，停了再来" }, { PN_ERR_IN_CALL, "正在通话，挂了再来" }, { PN_ERR_NO_MEDIA, "录音盘不可用" },
        { PN_ERR_IO, "录音盘读写出错" }, { PN_ERR_CANCELLED, "已取消" }, { PN_ERR_NOT_SUPPORTED, "这台背夹做不了这个" },
    };
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) if (!strcmp(w, T[i].w)) return T[i].t;
    return "正忙，过一会儿再来";
}

/* 让用着盘的人放手：停回放、停传输，等手上的活做完。录音不归这里叫停，前面已经挡过了；
 * 传着的时候也不让问，能走到这里的是问完以后才开始传的：用户已经点了头，停它 */
static void hush_fire(pn_core_t *c, void *a)
{
    fsman_t *s = a; bool clear = !fsm_in_use(c) && !s->jobs && !s->off;
    if (!clear && !s->off && pn_now(c) < s->x.until) { pn_timer_start(c, &s->t_hush, 100, hush_fire, s); return; }
    fs_next_fn next = s->x.next; s->x.next = NULL;
    if (next) next(s, clear ? PN_OK : PN_E_AGAIN);
}
static void hush(fsman_t *s, uint32_t ms, fs_next_fn next)
{
    pn_play_stop(s->c); pn_xfer_stop_all(s->c);
    pn_timer_stop(s->c, &s->t_idle);
    s->x.next = next; s->x.until = pn_now(s->c) + ms;
    hush_fire(s->c, s);
}

static void x_begin(fsman_t *s, fs_fx_t fx, fs_next_fn next)
{
    s->fx = fx; s->x.t0 = pn_now(s->c); s->x.tries = 0;
    s->cl.on = false;
    fsm_announce(s);
    hush(s, FS_HUSH_MS, next);
}
/* 做完了。text 给手机，也在屏上说一句 */
static void x_end(fsman_t *s, int err, const char *text)
{
    pn_core_t *c = s->c; uint32_t id = s->x.op_id;
    s->fx = FX_NONE; s->x.op_id = 0;
    if (id) pn_op_done(c, id, s->x.op, err, text);
    if (text) fsp_msg(s, text);
    fsm_announce(s);
    arm_idle(s);
    lib_disk_free(c);
}

typedef struct { fsman_t *s; uint32_t op_id; bool flag; } ask_t;
static void ask_no(fsman_t *s, uint32_t op_id, pn_op_t op, int err) { if (op_id) pn_op_done(s->c, op_id, op, err, err == PN_E_CANCELLED ? "在背夹上取消了" : NULL); }
static ask_t *ask_new(fsman_t *s, uint32_t op_id, bool flag) { ask_t *a = pn_new(s->c, sizeof *a); if (a) { a->s = s; a->op_id = op_id; a->flag = flag; } return a; }
/* 问的时候能做，按下去的时候不一定还能做。不能就说清楚 */
static bool ask_go(fsman_t *s, ask_t *a, bool yes, pn_op_t op)
{
    const char *w = yes ? fsm_guard(s) : NULL;
    if (yes && !w) return true;
    ask_no(s, a->op_id, op, yes ? PN_E_STATE : PN_E_CANCELLED);
    if (w) fsp_msg(s, fsm_say(w));
    return false;
}

/* ---------- 格式化 ---------- */

static void vol_work(void *a)
{
    fsman_t *s = a; const pn_port_t *p = pn_port(s->c); char b[96]; bool ok; uint8_t id[8];
    p->crypto->random(p->ctx, id, sizeof id);
    char h[17]; pn_hex(h, id, sizeof id);
    int64_t e = p->epoch_ms(p->ctx, &ok);
    PN_FMT(b, "{\"schema\":\"pisen.vol/1\",\"id\":\"%s\",\"at\":%lld}", h, ok ? (long long)(e / 1000) : 0LL);
    p->fs->mkdirs(p->ctx, PN_VOL_SD, "sys");
    pn_file_t *f = p->fs->open(p->ctx, PN_VOL_SD, "sys/vol.json", PN_O_WRITE);         /* 只是个标签，没写成不影响用 */
    if (!f) return;
    if (p->fs->write(p->ctx, f, b, strlen(b)) >= 0) p->fs->sync(p->ctx, f);
    p->fs->close(p->ctx, f);
}
static void format_done(void *a)
{
    fsman_t *s = a;
    if (s->fx != FX_FORMAT) return;                    /* 中途换成清空了：由清空接着做 */
    if (s->last_r) { if (s->last_r != PN_E_STATE) set_st(s, V_FAULT, PN_E_IO); x_end(s, PN_E_IO, "没格式化成，录音盘可能坏了"); return; }
    s->faults = s->remounts = s->retries = 0;
    s->st = V_ON; s->err = 0;
    memset(s->dir, 0, sizeof s->dir);
    lib_disk_blank(s->c);
    x_end(s, PN_OK, "录音盘清空好了");
}
static void format_go(fsman_t *s, int r)
{
    if (!r) r = submit(s, J_FORMAT, vol_work, format_done, s);
    if (r) x_end(s, PN_E_AGAIN, "录音盘正忙，过一会儿再来");
}
static void format_yes(pn_core_t *c, void *v, bool yes) { ask_t *a = v; fsman_t *s = a->s; if (ask_go(s, a, yes, PN_OP_FS_FORMAT)) { s->x.op_id = a->op_id; s->x.op = PN_OP_FS_FORMAT; x_begin(s, FX_FORMAT, format_go); } pn_del(c, a); }
/* broken：修不好才问的，话要说得不一样 */
void fsm_ask_format(fsman_t *s, uint32_t op_id, bool broken)
{
    ask_t *a = ask_new(s, op_id, false); lib_use_t u; char b[PN_S_BODY];
    if (!a) { ask_no(s, op_id, PN_OP_FS_FORMAT, PN_E_NOMEM); return; }
    lib_use(s->c, &u);
    if (!u.n_rec) PN_COPY(b, "里面没有录音。");
    else if (u.unsynced) PN_FMT(b, "里面 %u 场录音的声音会全部删掉，其中 %u 场还没传到手机，删了找不回来。三句话和待办还在。", u.n_rec, u.unsynced);
    else PN_FMT(b, "里面 %u 场录音的声音会从背夹上删掉，手机里的还在。三句话和待办也还在。", u.n_rec);
    pn_confirm(s->c, &(pn_confirm_t){ .tone = PN_TONE_DANGER, .icon = PN_IC_WARN, .kicker = "录音盘", .title = broken ? "修不好，要清空才能用" : "清空录音盘？", .body = b,
        .yes = "清空", .no = "取消", .fn = format_yes, .arg = a });
}

/* ---------- 检查和修复 ---------- */

typedef struct { fsman_t *s; uint32_t gen; int n, good, bad, r; bool fix, ran, more[4]; char id[4][PN_S_ID]; } chk_t;
static void chk_next(fsman_t *s);
static void chk_work(void *v)
{
    chk_t *j = v; const pn_port_t *p = pn_port(j->s->c); char d[PN_S_URL];
    j->ran = true;
    for (int i = 0; i < j->n && !j->r; i++) {
        if (!pn_rec_dir(d, j->id[i])) continue;
        int bad = 0, r = w_repair(p, d, j->id[i], j->fix, &bad);
        if (r < 0) { if (r != PN_E_NOTFOUND) j->r = r; continue; }
        if (j->more[i] && !bad && !r) { if (j->fix) r = 1; else bad = 1; }     /* 文件都好，只是索引里没有：扫盘时补进去 */
        if (bad) j->bad++; else if (r) j->good++;      /* 按场数说。一段一行地数，长录音会报出几百处 */
    }
}
static void chk_end(fsman_t *s, int err)
{
    char t[PN_S_HEAD]; bool screen = s->x.screen, fix = s->x.fix;
    pn_del(s->c, s->x.ids); s->x.ids = NULL;
    if (err) PN_COPY(t, "没检查完，录音盘读写出错");
    else if (!s->x.good && !s->x.bad) PN_COPY(t, "没发现问题");
    else if (!fix) PN_FMT(t, "有 %d 场录音要修复", s->x.bad);
    else if (!s->x.good) PN_FMT(t, "有 %d 场修不了", s->x.bad);
    else if (s->x.bad) PN_FMT(t, "修好了 %d 场，还有 %d 场修不了", s->x.good, s->x.bad);
    else PN_FMT(t, "修好了 %d 场录音", s->x.good);
    x_end(s, err, t);
    if (!err && fix) lib_disk_up(s->c);                /* 补回来的记录要进索引。放在 x_end 后面：独占着的时候派不进活 */
    if (err && fix && screen && s->st == V_FAULT) fsm_ask_format(s, 0, true);
}
static void chk_done(void *v)
{
    chk_t *j = v; fsman_t *s = j->s; pn_core_t *c = s->c;
    if (j->gen == s->gen && s->fx == FX_CHECK) {
        s->x.good += j->good; s->x.bad += j->bad;
        if (j->r || !j->ran) chk_end(s, j->r ? j->r : PN_E_IO);
        else { pn_touch_page(c, PN_PG_STORAGE); chk_next(s); }
    }
    pn_del(c, j);
}
static void chk_retry(pn_core_t *c, void *a) { (void)c; chk_next(a); }
/* 一次四场：中间隔开，关机、清空能插进来，屏上也有进度 */
static void chk_next(fsman_t *s)
{
    if (s->fx != FX_CHECK) return;
    if (s->x.i >= s->x.n) { chk_end(s, PN_OK); return; }
    chk_t *j = pn_new(s->c, sizeof *j); int i0 = s->x.i;
    if (j) {
        j->s = s; j->gen = s->gen; j->fix = s->x.fix;
        while (j->n < 4 && s->x.i < s->x.n) { j->more[j->n] = s->x.i >= s->x.known; PN_COPY(j->id[j->n++], s->x.ids[s->x.i++]); }
        if (!submit(s, J_RUN, chk_work, chk_done, j)) return;
        pn_del(s->c, j);
    }
    s->x.i = i0;
    pn_timer_start(s->c, &s->t_retry, 500, chk_retry, s);
}
/* 先看盘上有没有索引里没有的录音，再一场一场查 */
typedef struct { fsman_t *s; uint32_t gen; void *o; } orph_t;
static void orph_work(void *v) { w_orphans(((orph_t *)v)->o); }
static void orph_done(void *v)
{
    orph_t *j = v; fsman_t *s = j->s; pn_core_t *c = s->c;
    if (j->gen == s->gen && s->fx == FX_CHECK) {
        int n = lib_orphans_take(c, j->o, &s->x.ids, s->x.known);
        if (n < 0) chk_end(s, n); else { s->x.n = n; chk_next(s); }
    } else pn_del(c, j->o);
    pn_del(c, j);
}
static void chk_go(fsman_t *s, int r)
{
    pn_core_t *c = s->c; orph_t *j = r ? NULL : pn_new(c, sizeof *j);
    if (j) j->o = lib_orphans_new(c);
    if (j && j->o) {
        j->s = s; j->gen = s->gen;
        s->x.i = s->x.good = s->x.bad = 0;
        s->x.known = s->x.n = lib_ids(c, &s->x.ids);
        if (!submit(s, J_RUN, orph_work, orph_done, j)) return;
        pn_del(c, s->x.ids); s->x.ids = NULL;
    }
    if (j) pn_del(c, j->o);
    pn_del(c, j);
    x_end(s, PN_E_AGAIN, "录音盘正忙，过一会儿再来");
}
static void chk_begin(fsman_t *s, uint32_t op_id, bool fix, bool screen)
{
    s->x.op_id = op_id; s->x.op = PN_OP_FS_CHECK; s->x.fix = fix; s->x.screen = screen;
    x_begin(s, FX_CHECK, chk_go);
}
static void chk_yes(pn_core_t *c, void *v, bool yes) { ask_t *a = v; fsman_t *s = a->s; if (ask_go(s, a, yes, PN_OP_FS_CHECK)) chk_begin(s, a->op_id, true, true); pn_del(c, a); }
void fsm_ask_check(fsman_t *s, uint32_t op_id, bool fix)
{
    if (!fix) { chk_begin(s, op_id, false, false); return; }                   /* 只看不改，不用问 */
    ask_t *a = ask_new(s, op_id, true);
    if (!a) { ask_no(s, op_id, PN_OP_FS_CHECK, PN_E_NOMEM); return; }
    pn_confirm(s->c, &(pn_confirm_t){ .tone = PN_TONE_WARN, .icon = PN_IC_DISK, .kicker = "录音盘", .title = "检查并修复？",
        .body = "会把认不出来的录音补回来，不会删录音。检查的时候不能录音。", .yes = "修复", .no = "取消", .fn = chk_yes, .arg = a });
}

/* ---------- 连电脑 ---------- */

static void usb_btn(pn_core_t *c, void *a) { (void)c; fsm_usb_end(a); }
static void usb_handed(void *a)
{
    fsman_t *s = a; pn_core_t *c = s->c; const pn_port_t *p = pn_port(c);
    if (s->fx != FX_USB) return;
    int r = s->last_r == PN_E_STATE ? PN_E_STATE : p->sys->usb_drive(p->ctx, true);        /* STATE = 还有文件没关，没拆下来 */
    if (r) { x_end(s, r, "没连上电脑，过一会儿再来"); return; }
    s->st = V_USB; s->x.t0 = pn_now(c);
    uint32_t id = s->x.op_id; s->x.op_id = 0;
    if (id) pn_op_done(c, id, PN_OP_USB_DRIVE, PN_OK, "已经交给电脑");
    pn_trace(c, PN_T_STORE_USB, true, 1, 0);
    pn_no_sleep(c, "usbdrive", true);
    fsm_announce(s);
    pn_notice(c, &(pn_notice_t){ .icon = PN_IC_USB, .tone = PN_TONE_ACCENT, .title = "电脑正在使用", .body = "电脑上会多出一个盘，只能看和拷。这段时间不能录音，10 分钟没动静会自己收回。",
        .btn = "结束", .fn = usb_btn, .arg = s });
}
static void usb_go(fsman_t *s, int r)
{
    if (!r) r = submit(s, J_UNMOUNT, NULL, usb_handed, s);
    if (r) x_end(s, PN_E_AGAIN, "录音盘正忙，过一会儿再来");
}
static void usb_yes(pn_core_t *c, void *v, bool yes)
{
    ask_t *a = v; fsman_t *s = a->s;
    if (ask_go(s, a, yes, PN_OP_USB_DRIVE)) { s->x.op_id = a->op_id; s->x.op = PN_OP_USB_DRIVE; x_begin(s, FX_USB, usb_go); }
    pn_del(c, a);
}
void fsm_ask_usb(fsman_t *s, uint32_t op_id)
{
    ask_t *a = ask_new(s, op_id, false);
    if (!a) { ask_no(s, op_id, PN_OP_USB_DRIVE, PN_E_NOMEM); return; }
    pn_confirm(s->c, &(pn_confirm_t){ .tone = PN_TONE_ACCENT, .icon = PN_IC_USB, .kicker = "连电脑", .title = "让电脑读录音盘？",
        .body = "这台电脑能看到和拷走背夹里的全部录音，不能改也不能删。这段时间不能录音。", .yes = "连接", .no = "取消", .fn = usb_yes, .arg = a });
}
/* 收回来。电脑只能读，盘上不会变，不用重扫 */
static void usb_back(fsman_t *s)
{
    pn_core_t *c = s->c; const pn_port_t *p = pn_port(c);
    p->sys->usb_drive(p->ctx, false);
    pn_no_sleep(c, "usbdrive", false);
    pn_notice_end(c);
    pn_trace(c, PN_T_STORE_USB, true, 0, (int32_t)((pn_now(c) - s->x.t0) / 1000));
    s->st = V_OFF;
}
void fsm_usb_end(fsman_t *s) { if (s->st == V_USB && s->fx == FX_USB) { usb_back(s); x_end(s, PN_OK, NULL); } }

/* ==================== 清空和关机 ==================== */

static void wipe_go(fsman_t *s, int r);
static void wipe_retry(pn_core_t *c, void *a) { (void)c; wipe_go(a, PN_OK); }
static void wipe_end(fsman_t *s)
{
    s->fx = FX_NONE;
    s->st = !s->known ? V_NONE : s->last_r ? V_OFF : V_ON; s->err = 0;         /* 没清成的当它断着电：下次用的时候再认 */
    s->faults = s->remounts = s->retries = 0;
    memset(s->dir, 0, sizeof s->dir);
    fsm_announce(s); awake(s); arm_idle(s);
    if (s->known) save(s);                             /* 「见过盘」是机器的事，不是用户的数据，清空以后还要 */
    pn_settling(s->c, "fs", false);
}
typedef struct { fsman_t *s; int bad; } wp_t;
static void wipe_tree(void *v)
{
    static const char *const TOP[] = { "rec", "trash", "export", "log", "sys" };
    wp_t *j = v; const pn_port_t *p = pn_port(j->s->c); j->bad = 0;
    for (size_t i = 0; i < PN_ARRAY_LEN(TOP); i++) { int r = p->fs->rmtree(p->ctx, PN_VOL_SD, TOP[i]); if (r && r != PN_E_NOTFOUND) j->bad++; }
}
static void wipe_tree_done(void *v)
{
    wp_t *j = v; fsman_t *s = j->s;
    if (j->bad) PN_LOGE(s->c, "清空：格式化和逐个删都没成");
    pn_del(s->c, j); wipe_end(s);
}
static void wipe_done(void *a)
{
    fsman_t *s = a; pn_core_t *c = s->c;
    if (s->fx != FX_WIPE) return;
    if (!s->last_r) { wipe_end(s); return; }
    if (++s->x.tries < (s->last_r == PN_E_STATE ? 20 : 3)) { pn_timer_start(c, &s->t_hush, 500, wipe_retry, s); return; }      /* 文件还没关完就多等等；盘在闹脾气，再试两次 */
    wp_t *j = pn_new(c, sizeof *j);
    if (j) { j->s = s; j->bad = 1; if (!submit(s, J_RUN, wipe_tree, wipe_tree_done, j)) return; pn_del(c, j); }
    PN_LOGE(c, "清空：录音盘没清成");
    wipe_end(s);
}
/* 用快速格式化而不是逐个删：几百场录音逐个删要几十秒，FAT 上两种都只改目录（调研 03 §4.9）。
 * 用户在恢复出厂或解绑时已经确认过；断在半路，下次开机 wipe 会再走一遍，这里从头再来也没关系 */
static void wipe_go(fsman_t *s, int r)
{
    (void)r;                                           /* 等不到别人放手也照清 */
    if (submit(s, J_FORMAT, NULL, wipe_done, s)) pn_timer_start(s->c, &s->t_hush, 200, wipe_retry, s);
}
static void wipe(fsman_t *s)
{
    pn_core_t *c = s->c;
    s->gen++;
    pn_timer_stop(c, &s->t_idle); pn_timer_stop(c, &s->t_info); pn_timer_stop(c, &s->t_retry); pn_timer_stop(c, &s->t_clean); pn_timer_stop(c, &s->t_msg); pn_timer_stop(c, &s->t_hush);
    if (s->st == V_USB) usb_back(s);
    if (s->x.op_id) { pn_op_done(c, s->x.op_id, s->x.op, PN_E_CANCELLED, NULL); s->x.op_id = 0; }
    pn_del(c, s->x.ids); s->x.ids = NULL;
    LIB_BLANK(&pn_model(c)->storage); LIB_BLANK(&pn_model(c)->list); pn_touch_page(c, pn_page(c));        /* 画面数据里还留着标题、文件名。list 是好几页共用的，正开着哪一页就请它重填 */
    memset(&s->cl, 0, sizeof s->cl); memset(s->dir, 0, sizeof s->dir); memset(&s->card, 0, sizeof s->card); s->msg[0] = 0; s->from = 0; s->want_cut = false;
    if (s->fx == FX_WIPE) return;                      /* 已经在清了 */
    pn_settling(c, "fs", true);
    if (s->st == V_NONE || (s->st == V_WAIT && !s->known && !s->jobs)) { wipe_end(s); return; }
    s->fx = FX_WIPE; s->x.tries = 0;
    fsm_calc(s);
    hush(s, FS_HUSH_MS * 2, wipe_go);                  /* 录音由 rec 自己收，等它关完文件 */
}

static void off_fire(pn_core_t *c, void *a)
{
    fsman_t *s = a;
    if (s->st == V_ON && !s->jobs && !fsm_in_use(c) && submit(s, J_UNMOUNT, NULL, NULL, NULL)) { pn_timer_start(c, &s->t_off, 100, off_fire, s); return; }
    if ((s->st == V_ON || s->jobs) && pn_now(c) < s->x.until) { pn_timer_start(c, &s->t_off, 100, off_fire, s); return; }
    pn_settling(c, "fs", false);
}
static void power_off(fsman_t *s)
{
    pn_core_t *c = s->c;
    if (s->off) return;
    if (s->st == V_USB) fsm_usb_end(s);
    s->off = true;                                     /* 不再开新的独占活；正在做的那件等它做完 */
    pn_timer_stop(c, &s->t_idle); pn_timer_stop(c, &s->t_retry); pn_timer_stop(c, &s->t_info);
    s->x.until = pn_now(c) + 7000;                     /* 关机最多等 8 秒（pn_settling），留一秒给别人 */
    pn_settling(c, "fs", true);
    off_fire(c, s);
}

/* ==================== 模块 ==================== */

static cJSON *enc(pn_core_t *c, void *st)
{
    (void)c; fsman_t *s = st; cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "known", s->known);
    cJSON_AddNumberToObject(o, "total", (double)s->total); cJSON_AddNumberToObject(o, "free", (double)s->free);
    cJSON_AddNumberToObject(o, "exp", s->dir[0].kb); cJSON_AddNumberToObject(o, "log", s->dir[1].kb);
    return o;
}

static int init(pn_core_t *c, void *st)
{
    fsman_t *s = st; s->c = c;
    cJSON *j = pn_store_read(c, "fs");
    s->known = pn_jb(j, "known", false);
    s->total = (uint64_t)PN_MAX(pn_jn(j, "total", 0), 0); s->free = (uint64_t)PN_CLAMP(pn_jn(j, "free", 0), 0, (double)s->total);
    s->dir[0].kb = (uint32_t)PN_CLAMP(pn_jn(j, "exp", 0), 0, 4e6); s->dir[1].kb = (uint32_t)PN_CLAMP(pn_jn(j, "log", 0), 0, 4e6);
    cJSON_Delete(j);
    pn_store_bind(c, "fs", enc, s);
    fsp_init(s);
    fsm_calc(s); s->sent = s->info;
    return PN_OK;
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    fsman_t *s = st;
    if (ev->type == PN_EV_BOOT) probe(s);
    else if (ev->type == PN_EV_USB_DRIVE_END || (ev->type == PN_EV_USB && !ev->u.n)) fsm_usb_end(s);
    (void)c;
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    fsman_t *s = st;
    switch (b->id) {
    case PN_BUS_CAP: if (b->n == PN_CAP_SD && b->s[0] == '1' && (s->st == V_NONE || s->st == V_WAIT || s->st == V_FAULT)) probe(s); break;
    case PN_BUS_REC: if (!b->n) fsm_usage(c); break;
    case PN_BUS_SETTINGS: fsm_usage(c); break;
    case PN_BUS_TICK_MIN:
        if (s->want_cut) cut(s);
        if (s->st == V_ON || s->st == V_OFF) {
            uint32_t kb = 0; if (exports_due(s, &kb)) drop_exports(s);
            if (pn_now(c) >= s->cal_at && fsm_ok(c) && !fsm_in_use(c)) { s->cal_at = pn_now(c) + FS_CAL_MS; lib_disk_up(c); }                 /* 一天校准一次 */
        }
        break;
    case PN_BUS_PAGE: if (b->n == PN_PG_STORAGE && s->st == V_FAULT && s->err != PN_E_CRC && !s->fx && !s->jobs) { s->retries = 0; probe(s); } break;       /* 用户来看了，马上再试，不成就从头再来几次 */
    case PN_BUS_WIPE: wipe(s); break;
    case PN_BUS_POWER_OFF: power_off(s); break;
    default: break;
    }
    fsp_bus(s, b);
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in) { (void)c; return fsp_intent(st, in); }
static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms) { (void)c; (void)ms; return fsp_key(st, g); }
static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov) { (void)c; (void)ov; fsp_fill(st, m, page); }

const pn_module_t pn_mod_fsman = { .name = "fsman", .state_size = sizeof(fsman_t), .pages = 1ULL << PN_PG_STORAGE | 1ULL << PN_PG_FILES,
    .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = fill };
