/*
 * pn_rec_fix.c —— 断电以后把没封口的录音救回来（docs/07 §7 第 5 条）。
 *
 * 开机后先列出盘上所有录音目录，挑出 reclib 不认识的、还停在「录音中」的、上次没收好的，一场一件活：
 *   .part 里完好的页抄成 .tmp（末页补上结束标志）→ 同步、读回 → 改名 .opus → 补一行索引 → 删 .part → 元数据写成 saved
 * 不在原文件上改。每一步都能重做：救到一半又断电，下次开机从头再来一遍，结果一样。
 * 一段同时有几个名字时先认 .opus，再认 .part，最后才是 .tmp；哪些不能删见 pn_rec_i.h 开头。
 * 录着录着坏掉的那一段（pn_rec_save.c 的 hurt）停了以后也走这里。
 */
#include "pn_rec_i.h"
#include <stdio.h>
#include <string.h>

#define PN_TAG      "rec"
#define FIX_WAIT_MS 1500                               /* 开机后先让界面和连接起来 */
#define FIX_TRIES   5                                  /* 一场试这么多次还不行就先放下。待样机定 */
#define FIX_AGAIN_MS 1000
#define FIX_OWE_MS  60000                              /* 放下的至少隔这么久才再试：盘真坏了的时候，状态也会一直变来变去 */
#define FIX_OWE_MAX 7                                  /* 盘的状态一直不变就自己隔 1、2、4 … 64 分钟各试一回，还不行等状态变了或者下次开机。待样机定 */
#define SEGS_MAX    512                                /* 和 reclib 的段表一样大 */
#define SEG_BYTES   (512u * 1024)                      /* 一段最大（60 秒 24 kbps 约 180 KB） */
#define LINES_BYTES (256u * 1024)                      /* index.jsonl、marks.jsonl 最大 */
#define END_POWER   0xFF

/* ==================== 录音盘线程：列目录 ==================== */
typedef struct {
    rec_t *s; uint32_t gen; const pn_port_t *p; bool ran; int err;
    char (*id)[PN_S_ID]; int n, cap;
    char mon[24][8]; int n_mon; const char *in;        /* 正在看哪个月 */
    char junk[8][2][PN_S_URL]; int n_junk;             /* 删到一半的：现在的名字、原来的名字 */
} scan_t;

static int mon_cb(void *u, const char *name, const pn_stat_t *st)
{
    scan_t *j = u;
    if (st->dir && strlen(name) == 6 && strspn(name, "0123456789") == 6 && j->n_mon < (int)PN_ARRAY_LEN(j->mon)) PN_COPY(j->mon[j->n_mon++], name);
    return 0;
}

static int dir_cb(void *u, const char *name, const pn_stat_t *st)
{
    scan_t *j = u; char d[PN_S_URL], want[PN_S_URL];
    if (!st->dir || strlen(name) >= PN_S_ID) return 0;
    PN_FMT(want, "rec/%s/%s", j->in, name);
    if (!strncmp(name, "x-", 2)) {
        if (j->n_junk < (int)PN_ARRAY_LEN(j->junk) && pn_rec_dir(j->junk[j->n_junk][1], name + 2)) PN_COPY(j->junk[j->n_junk++][0], want);
        return 0;
    }
    if (!pn_rec_dir(d, name) || strcmp(d, want)) return 0;                     /* 编号和月份对不上的不是我们建的 */
    if (j->n == j->cap) {
        int cap = j->cap ? j->cap * 2 : 64; void *x = j->p->alloc(j->p->ctx, (size_t)cap * PN_S_ID);
        if (!x) return 1;
        if (j->id) { memcpy(x, j->id, (size_t)j->n * PN_S_ID); j->p->free(j->p->ctx, j->id); }
        j->id = x; j->cap = cap;
    }
    PN_COPY(j->id[j->n++], name);
    return 0;
}

static void w_scan(void *v)
{
    scan_t *j = v; const pn_port_t *p = j->p; char d[PN_S_URL];
    j->ran = true;
    int r = p->fs->list(p->ctx, PN_VOL_SD, "rec", mon_cb, j);
    for (int i = 0; i < j->n_mon && !r; i++) { j->in = j->mon[i]; PN_FMT(d, "rec/%s", j->in); r = p->fs->list(p->ctx, PN_VOL_SD, d, dir_cb, j); }
    for (int i = 0; i < j->n_junk; i++) w_rec_junk(p, j->junk[i][1], j->junk[i][0]);
    j->err = r == PN_E_NOTFOUND ? PN_OK : r < 0 ? r : PN_OK;                   /* 还没录过音，连目录都没有 */
}

/* ==================== 录音盘线程：救一场 ==================== */
typedef struct {
    rec_t *s; uint32_t gen; const pn_port_t *p;
    char id[PN_S_ID], dir[PN_S_URL]; uint8_t end; int tz;
    bool last;                                         /* 最后一次试了 */
    bool ran; int err;                                 /* PN_E_AGAIN：盘没报错，只是要再试一次 */
    bool found, gone, changed;                         /* 有这个目录；整场太短删掉了；这回真的救了东西 */
    uint8_t was;                                       /* 元数据里原来的状态 */
    pn_m_rec_t r; uint32_t kept;                       /* kept：声音一共多少毫秒。中间缺了几段时比 r.dur_ms 少 */
    pn_m_segment_t fresh[8]; int n_fresh;              /* 这回新封的段 */
    uint32_t lost;                                     /* 写坏了、没法要的字节 */
} fix_t;

typedef struct { uint32_t opus, part; bool has_opus, has_part, has_tmp, ok; pn_m_segment_t s; } fseg_t;
typedef struct { fseg_t *v; int top; } flist_t;

static int seg_cb(void *u, const char *name, const pn_stat_t *st)
{
    flist_t *l = u; unsigned n; char ext[8];
    if (st->dir || sscanf(name, "seg_%4u.%5s", &n, ext) != 2 || n < 1 || n > SEGS_MAX) return 0;
    fseg_t *g = &l->v[n];
    if (!strcmp(ext, "opus")) { g->has_opus = true; g->opus = st->size; }
    else if (!strcmp(ext, "part")) { g->has_part = true; g->part = st->size; }
    else if (!strcmp(ext, "tmp")) g->has_tmp = true;
    else return 0;
    l->top = PN_MAX(l->top, (int)n);
    return 0;
}

/* 一个按行存的文件，逐行查校验，对的交给 fn。对不上的行丢掉（断电时写了一半的） */
static int w_lines(const pn_port_t *p, const char *path, void (*fn)(void *u, const cJSON *j), void *u)
{
    uint8_t *b; uint32_t n;
    int r = w_rec_load(p, path, LINES_BYTES, &b, &n);
    if (r) return r == PN_E_NOTFOUND ? PN_OK : r;
    for (uint32_t i = 0; i < n; i++) if (!b[i]) b[i] = '\n';                   /* 断电可能留下一段全零，后面还有好的行 */
    for (char *s = (char *)b, *e; *s; s = e) {
        e = s + strcspn(s, "\n"); if (*e) *e++ = 0;
        if (!rec_line_ok(s)) continue;
        cJSON *j = cJSON_Parse(s);
        if (j) fn(u, j);
        cJSON_Delete(j);
    }
    p->free(p->ctx, b);
    return PN_OK;
}
static void idx_line(void *u, const cJSON *j)
{
    flist_t *l = u; pn_m_segment_t s;
    if (pn_m_segment_dec(j, &s) || s.n < 1 || s.n > SEGS_MAX) return;
    l->v[s.n].s = s;
}
/* 同一时刻同一种的有两行时算一个：手机补回来的备注文字是追加一行（pn_reclib_sd.c 的 mark_line 也这样读） */
typedef struct { pn_m_rec_t *r; int n; uint64_t at[REC_MARKS_MAX]; } fmark_t;
static void mark_line(void *u, const cJSON *j)
{
    fmark_t *k = u; pn_m_mark_t m;
    if (pn_m_mark_dec(j, &m) || (m.kind != PNE_MARK_KIND_MARK && m.kind != PNE_MARK_KIND_NOTE) || k->n == REC_MARKS_MAX) return;
    const uint64_t at = (uint64_t)m.kind << 32 | m.ms;
    for (int i = 0; i < k->n; i++) if (k->at[i] == at) return;
    k->at[k->n++] = at;
    if (m.kind == PNE_MARK_KIND_MARK) k->r->marks++; else k->r->notes++;
}

/* 元数据两份都坏了：从编号里推出是哪天几点录的（编号里是当地时间） */
static void from_id(const char *id, int tz, pn_m_rec_t *r)
{
    int y, mo, d, h, mi;
    memset(r, 0, sizeof *r);
    PN_COPY(r->id, id); PN_COPY(r->title, "录音");
    r->kind = PNE_REC_KIND_MEETING; r->state = PNE_REC_STATE_RECORDING;
    if (sscanf(id, "r%2d%2d%2d-%2d%2d", &y, &mo, &d, &h, &mi) != 5 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59) return;       /* 没对过时的是 r0-… */
    const pn_tm_t t = { .year = 2000 + y, .mon = mo, .day = d, .hour = h, .min = mi };
    PN_FMT(r->title, "录音 %02d-%02d %02d:%02d", mo, d, h, mi);
    r->start = pn_tm_to_epoch(&t, tz) / 1000; r->clock = true;
}

/* 读元数据。打不开、读不出来可能只是盘一时出错：文件明明在的话先重试几次，别把好好的标题换成猜的 */
static int w_meta(fix_t *j)
{
    const pn_port_t *p = j->p; char path[PN_S_URL]; pn_stat_t st; char *b; size_t n; bool there = false;
    PN_FMT(path, "%s/meta.%%c.json", j->dir);
    int r = pn_safe_read(p, PN_VOL_SD, path, &b, &n);
    if (!r) {
        cJSON *o = cJSON_Parse(b);
        if (!o || pn_m_rec_dec(o, &j->r) || strcmp(j->r.id, j->id)) r = PN_E_CRC;
        cJSON_Delete(o); p->free(p->ctx, b);
        if (!r) return PN_OK;
    } else if (r != PN_E_NOTFOUND && r != PN_E_CRC) return r;
    for (int i = 0; i < 2; i++) { PN_FMT(path, "%s/meta.%c.json", j->dir, 'a' + i); there |= !p->fs->stat_(p->ctx, PN_VOL_SD, path, &st) && st.size; }
    if (there && !j->last) return PN_E_AGAIN;
    from_id(j->id, j->tz, &j->r);
    return PN_OK;
}

/* 一段文件里完好的部分抄出来封好。*good = 有能要的。本来就是好的就不重写，直接改名、记索引 */
static int w_rescue(fix_t *j, const char *ext, int n, uint32_t t0, fseg_t *g, bool *good)
{
    const pn_port_t *p = j->p; char from[PN_S_URL], tmp[PN_S_URL], full[PN_S_URL], path[PN_S_URL], js[128], line[160];
    uint8_t *b; uint32_t size; pn_rec_ogg_scan_t sc;
    *good = false;
    rec_seg_path(from, j->dir, n, ext); rec_seg_path(full, j->dir, n, "opus"); rec_seg_path(tmp, j->dir, n, "tmp");
    int r = w_rec_load(p, from, SEG_BYTES, &b, &size);
    if (r) return r;
    pn_rec_ogg_scan(b, size, rec_serial(j->id, n), PN_LIM_OPUS_FRAME_MS, &sc);
    if (!sc.pkts) { j->lost += size; p->free(p->ctx, b); return PN_OK; }
    if (!sc.eos) pn_rec_ogg_set_eos(b + sc.last);
    g->s = (pn_m_segment_t){ .n = (uint16_t)n, .t0_ms = t0, .dur_ms = REC_MS(sc.pkts), .bytes = sc.good, .crc32 = pn_crc32(0, b, sc.good) };
    const bool whole = sc.eos && sc.good == size;
    if (whole && !strcmp(ext, "opus")) r = PN_OK;
    else if (whole && !strcmp(ext, "tmp")) r = w_rec_take_in(p, tmp, full, g->s.bytes, g->s.crc32);
    else {
        j->lost += size - sc.good;
        pn_file_t *f = p->fs->open(p->ctx, PN_VOL_SD, tmp, PN_O_WRITE);
        r = f ? p->fs->write(p->ctx, f, b, sc.good) : PN_E_IO;
        if (f && r >= 0) r = p->fs->sync(p->ctx, f);
        if (f) { int e = p->fs->close(p->ctx, f); if (r >= 0 && e < 0) r = e; }
        if (r >= 0) r = w_rec_take_in(p, tmp, full, g->s.bytes, g->s.crc32);
    }
    p->free(p->ctx, b);
    if (r < 0) return r;
    PN_FMT(js, "{\"n\":%u,\"t0_ms\":%u,\"dur_ms\":%u,\"bytes\":%u,\"crc32\":%u}", (unsigned)n, (unsigned)t0, (unsigned)g->s.dur_ms, (unsigned)g->s.bytes, (unsigned)g->s.crc32);
    rec_line(line, sizeof line, js);
    PN_FMT(path, "%s/index.jsonl", j->dir);
    if ((r = w_rec_append(p, path, line, strlen(line)))) return r;
    if (j->n_fresh < (int)PN_ARRAY_LEN(j->fresh)) j->fresh[j->n_fresh++] = g->s;
    j->changed = *good = true;
    return PN_OK;
}

static int w_fix_segs(fix_t *j, flist_t *l)
{
    const pn_port_t *p = j->p; char path[PN_S_URL]; uint32_t t0 = 0; int r;
    for (int n = 1; n <= l->top; n++) {
        fseg_t *g = &l->v[n]; bool good = g->has_opus && g->s.n && g->s.bytes == g->opus;
        if (!good && g->has_opus && (r = w_rescue(j, "opus", n, t0, g, &good))) return r;                      /* 改好了名，没来得及记索引 */
        if (!good && g->has_part) {                    /* 旁边的 .tmp 是从它抄的，没抄完，会重新写过 */
            if ((r = w_rescue(j, "part", n, t0, g, &good))) return r;
            rec_seg_path(path, j->dir, n, "part");
            if ((r = p->fs->unlink_(p->ctx, PN_VOL_SD, path)) && r != PN_E_NOTFOUND) return r;                 /* 好的那份是另抄的，不和它共用 */
        } else if (!good && g->has_tmp && (r = w_rescue(j, "tmp", n, t0, g, &good))) return r;                 /* 重抄坏了的 .opus，刚删了旧的、还没改名就断电了 */
        if (!good) continue;
        j->r.segs = (uint16_t)n; j->r.bytes += g->s.bytes; j->kept += g->s.dur_ms;
        t0 = PN_MAX(t0, g->s.t0_ms + g->s.dur_ms);
    }
    j->r.dur_ms = t0;
    return PN_OK;
}

static void w_fix(void *v)
{
    fix_t *j = v; const pn_port_t *p = j->p; char path[PN_S_URL]; pn_stat_t st; flist_t l = { 0 }; fmark_t *k; int r;
    j->ran = true;
    if ((j->err = p->fs->stat_(p->ctx, PN_VOL_SD, j->dir, &st))) { if (j->err == PN_E_NOTFOUND) j->err = PN_OK; return; }
    j->found = true;
    if ((r = w_meta(j))) { j->err = r; return; }
    j->was = j->r.state;
    j->r.segs = j->r.marks = j->r.notes = 0; j->r.bytes = 0;
    if (!(l.v = p->alloc(p->ctx, (SEGS_MAX + 1) * sizeof *l.v))) { j->err = PN_E_NOMEM; return; }
    memset(l.v, 0, (SEGS_MAX + 1) * sizeof *l.v);
    r = p->fs->list(p->ctx, PN_VOL_SD, j->dir, seg_cb, &l);
    PN_FMT(path, "%s/index.jsonl", j->dir);
    if (r >= 0) r = w_lines(p, path, idx_line, &l);
    if (r >= 0) r = w_fix_segs(j, &l);
    p->free(p->ctx, l.v);
    if (r < 0) { j->err = r; return; }
    if (!(k = p->alloc(p->ctx, sizeof *k))) { j->err = PN_E_NOMEM; return; }
    k->r = &j->r; k->n = 0;
    PN_FMT(path, "%s/marks.jsonl", j->dir);
    r = w_lines(p, path, mark_line, k);
    p->free(p->ctx, k);
    if (r < 0) { j->err = r; return; }
    if (j->was != PNE_REC_STATE_RECORDING && !j->changed && j->end == END_POWER) { j->err = PN_OK; return; }        /* 本来就收好了 */
    if (j->kept < REC_MS(REC_MIN_PKTS)) { j->gone = true; j->err = w_rec_drop(p, j->dir, j->id); return; }
    j->changed = true;
    j->r.state = PNE_REC_STATE_SAVED; j->r.recovered = true;
    if (j->end != END_POWER) j->r.end = j->end; else if (j->was == PNE_REC_STATE_RECORDING) j->r.end = PNE_REC_END_POWER_LOSS;
    j->r.has |= PN_M_REC_HAS_END | PN_M_REC_HAS_RECOVERED | PN_M_REC_HAS_SEGS | PN_M_REC_HAS_BYTES | PN_M_REC_HAS_MARKS | PN_M_REC_HAS_NOTES;
    char *js = rec_meta_json(&j->r);
    PN_FMT(path, "%s/meta.%%c.json", j->dir);
    j->err = js ? pn_safe_write(p, PN_VOL_SD, path, js, strlen(js)) : PN_E_NOMEM;
    if (js) cJSON_free(js);
}

/* ==================== 核心线程 ==================== */

static void fire(pn_core_t *c, void *a) { (void)c; rec_fix_step(a); }
static void again(rec_t *s, uint32_t ms) { pn_timer_start(s->c, &s->fix.t, ms, fire, s); }

static bool live(const rec_t *s, const char *id) { for (const rec_take_t *t = s->takes; t; t = t->next) if (!strcmp(t->r.id, id)) return true; return false; }

void rec_fix_add(rec_t *s, const char *id, uint8_t end)
{
    rec_fix_t *f = &s->fix;
    for (int i = f->at; i < f->n; i++) if (!strcmp(f->id[i], id)) return;
    if (f->n == f->cap) {
        int cap = f->cap ? f->cap * 2 : 8;
        char (*id2)[PN_S_ID] = pn_new(s->c, (size_t)cap * PN_S_ID); uint8_t *end2 = pn_new(s->c, (size_t)cap);
        if (!id2 || !end2) { pn_del(s->c, id2); pn_del(s->c, end2); PN_LOGE(s->c, "内存不够，%s 下次开机再救", id); return; }
        if (f->n) { memcpy(id2, f->id, (size_t)f->n * PN_S_ID); memcpy(end2, f->end, (size_t)f->n); }
        pn_del(s->c, f->id); pn_del(s->c, f->end);
        f->id = id2; f->end = end2; f->cap = cap;
    }
    PN_COPY(f->id[f->n], id); f->end[f->n++] = end;
}

/* 这一场要不要去看看。要的话 *end 是它该写的结束原因 */
static bool wanted(rec_t *s, const char *id, uint8_t *end)
{
    if (live(s, id)) return false;
    const pn_m_rec_t *r = pn_lib_find(s->c, id);
    const bool hurt = r && r->end == PNE_REC_END_ERROR && !r->recovered;       /* 上次盘坏了，没收好尾 */
    *end = hurt ? PNE_REC_END_ERROR : END_POWER;
    return !r || hurt || r->state == PNE_REC_STATE_RECORDING
        || r->end == PNE_REC_END_POWER_LOSS                                    /* 也可能是我们拖久了，reclib 替我们收的尾，盘上还没救过。救过的只看几个小文件，很快 */
        || r == pn_lib_last(s->c, PNE_REC_KIND_MEETING);                       /* 停了又撤销接着录，索引还没来得及改就断电了：它写着「存好了」，盘上不是 */
}

static void put_off(rec_t *s)
{
    rec_fix_t *f = &s->fix;
    if (!f->owe && f->owes < UINT8_MAX) f->owes++;     /* 一回里放下好几场只算一次 */
    f->owe = true; f->owe_at = pn_now(s->c);
}

/* reclib 记着「录音中」，盘上却没有这一场：刚说了不要，还没等它记下来就断电了。告诉它没了，不然会一直留着一条空的 */
static void forget(rec_t *s, const scan_t *j)
{
    const pn_m_rec_t *r = pn_lib_last(s->c, PNE_REC_KIND_MEETING);
    if (!r || r->state != PNE_REC_STATE_RECORDING || live(s, r->id)) return;
    for (int i = 0; i < j->n; i++) if (!strcmp(j->id[i], r->id)) return;
    s->u.rec = *r; s->u.rec.state = PNE_REC_STATE_DELETED;
    pn_lib_put(s->c, &s->u.rec);
}

static void scan_done(void *v)
{
    scan_t *j = v; rec_t *s = j->s; pn_core_t *c = s->c; uint8_t end;
    if (j->gen == s->gen) {
        s->fix.busy = false;
        if (j->err) {
            PN_LOGW(c, "列录音目录没成：%s", pn_err_name(j->err));
            if (++s->fix.fails < FIX_TRIES) again(s, FIX_AGAIN_MS * s->fix.fails); else { s->fix.fails = 0; s->fix.scan = false; put_off(s); }
        }
        else {
            s->fix.scan = false; s->fix.fails = 0;
            forget(s, j);
            for (int i = 0; i < j->n; i++) if (wanted(s, j->id[i], &end)) rec_fix_add(s, j->id[i], end);
            if (s->fix.n > s->fix.at) PN_LOGW(c, "盘上 %d 场录音，有 %d 场要看看", j->n, s->fix.n - s->fix.at);
            rec_fix_step(s);
        }
    }
    if (j->id) j->p->free(j->p->ctx, j->id);
    pn_del(c, j);
}

static void saved_card(rec_t *s, const fix_t *j)
{
    char how[PN_S_SHORT], pill[PN_S_HEAD], body[PN_S_BODY];
    rec_span(how, j->kept);
    PN_FMT(pill, "上次录音中断了，已保住 %s", how);
    PN_FMT(body, "录「%s」的时候背夹没电或者重启了，前面的 %s 都在。", j->r.title, how);
    rec_info_card(s, j->id, pill, "上次录音中断了", body);
}

static void fix_done(void *v)
{
    fix_t *j = v; rec_t *s = j->s; pn_core_t *c = s->c; rec_fix_t *f = &s->fix;
    if (j->gen != s->gen) { pn_del(c, j); return; }
    f->busy = false;
    if (j->err) {
        PN_LOGW(c, "%s 没救成：%s", j->id, pn_err_name(j->err));
        pn_trace(c, PN_T_STORE_RECOVER, false, j->err, 0);
        if (j->ran && j->err != PN_E_AGAIN) pn_sd_fault(c, j->err);
        if (++f->fails >= FIX_TRIES) { f->fails = 0; f->at++; put_off(s); }    /* 先放下，别挡着后面的 */
        again(s, FIX_AGAIN_MS);
        pn_del(c, j);
        return;
    }
    f->fails = 0; f->at++;
    const pn_m_rec_t *had = pn_lib_find(c, j->id); bool stuck = had && had->state == PNE_REC_STATE_RECORDING;
    if (j->gone) {
        PN_LOGI(c, "%s 不到 3 秒，不留了", j->id);
        if (had) { j->r.state = PNE_REC_STATE_DELETED; pn_lib_put(c, &j->r); }
    } else if (j->found && (j->changed || stuck)) {
        if (!rec_lib_saved(s, &j->r)) {                /* 不肯收的是用户已经删了的 */
            for (int i = 0; i < j->n_fresh; i++) pn_lib_seg(c, j->id, &j->fresh[i]);
            if (j->end != END_POWER) rec_hurt_card(s, j->id, j->kept);
            else if (j->was == PNE_REC_STATE_RECORDING || (stuck && j->r.recovered)) saved_card(s, j);         /* 后一种：上回元数据都写好了，没来得及说 */
            if (j->changed) pn_trace(c, PN_T_STORE_RECOVER, true, (int32_t)(j->kept / 1000), (int32_t)(j->lost / 3));        /* 24 kbps = 每毫秒 3 字节。没写进盘的那一点谁也不知道有多少 */
            PN_LOGI(c, "%s 救回来 %u 秒，%u 段", j->id, (unsigned)(j->kept / 1000), (unsigned)j->r.segs);
        }
    }
    pn_del(c, j);
    rec_fix_step(s);
}

/* 一次只派一件，正在录的先写 */
void rec_fix_step(rec_t *s)
{
    pn_core_t *c = s->c; rec_fix_t *f = &s->fix; int r;
    if (f->busy || f->t.on || s->off || pn_wiping(c)) return;
    while (f->at < f->n && (live(s, f->id[f->at]) && f->end[f->at] == END_POWER)) f->at++;
    if (f->scan) {
        scan_t *j = pn_new(c, sizeof *j);
        if (!j) { again(s, FIX_AGAIN_MS); return; }
        j->s = s; j->gen = s->gen; j->p = pn_port(c); j->err = PN_E_IO;
        if ((r = pn_sd_job(c, w_scan, scan_done, j))) pn_del(c, j); else f->busy = true;
    } else if (f->at < f->n) {
        fix_t *j = pn_new(c, sizeof *j);
        if (!j) { again(s, FIX_AGAIN_MS); return; }
        j->s = s; j->gen = s->gen; j->p = pn_port(c); j->err = PN_E_IO; j->end = f->end[f->at]; j->tz = pn_tz(c); j->last = f->fails + 1 >= FIX_TRIES;
        PN_COPY(j->id, f->id[f->at]);
        if (!pn_rec_dir(j->dir, j->id)) { pn_del(c, j); f->at++; again(s, 1); return; }
        if ((r = pn_sd_job(c, w_fix, fix_done, j))) pn_del(c, j); else f->busy = true;
    } else {
        f->n = f->at = 0;
        if (!f->owe) f->owes = 0;
        return;
    }
    if (r == PN_E_AGAIN) again(s, FIX_AGAIN_MS);       /* 没盘、坏了：等 PN_BUS_FS、PN_BUS_CAP 再来 */
}

void rec_fix_disk(rec_t *s, bool changed)
{
    rec_fix_t *f = &s->fix; const int64_t past = pn_now(s->c) - f->owe_at;
    const int64_t wait = changed ? FIX_OWE_MS : f->owes > FIX_OWE_MAX ? INT64_MAX : (int64_t)FIX_OWE_MS << (f->owes ? f->owes - 1 : 0);
    if (f->owe && past >= wait) { f->owe = false; f->scan = true; }
    if (changed || f->scan) rec_fix_step(s);
}

void rec_fix_boot(rec_t *s, pn_boot_why_t why)
{
    const pn_m_rec_t *r = pn_lib_last(s->c, PNE_REC_KIND_MEETING);
    if (why == PN_BOOT_WAKE_DEEP && !(r && r->state == PNE_REC_STATE_RECORDING)) return;        /* 深睡醒来：睡之前都收好了，不用每次都把盘通上电 */
    s->fix.scan = true;
    again(s, FIX_WAIT_MS);
}

void rec_fix_wipe(rec_t *s)
{
    rec_fix_t *f = &s->fix;
    pn_timer_stop(s->c, &f->t);
    pn_del(s->c, f->id); pn_del(s->c, f->end);
    memset(f, 0, sizeof *f);
}
