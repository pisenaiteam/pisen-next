/*
 * pn_rec_save.c —— 封页、写盘、封口、收尾。
 *
 * 核心线程只拼页、算校验、派活；碰盘的都在 w_ 开头的函数里。同一时刻只派一件活：
 *   建目录和元数据 → 这一段新来的几页写进 .part 并同步、读回 → 封口（整份核对、改名、记一行索引）→ 标记 → 元数据写成 saved
 * 没做成就把页和标记原样放回队头，过一会儿整件重做。每一步重做一遍都不会坏事，所以在哪一步断电、出错都一样处理。
 */
#include "pn_rec_i.h"
#include <stdio.h>
#include <string.h>

#define PN_TAG "rec"
#define IO_BLOCK 4096                                  /* 读回比对一次读多少 */

/* ==================== 小工具 ==================== */

/* 每场、每段的流编号都不同：断电后文件尾巴上可能是别的录音留下的旧页，靠它认出来 */
uint32_t rec_serial(const char *id, int seg) { uint32_t n = (uint32_t)seg; return pn_crc32(pn_crc32(0, id, strlen(id)), &n, sizeof n); }

void rec_seg_path(char out[PN_S_URL], const char *dir, int seg, const char *ext) { pn_fmt(out, PN_S_URL, "%s/seg_%04d.%s", dir, seg, ext); }

size_t rec_line(char *dst, size_t cap, const char *json)
{
    int n = snprintf(dst, cap, "%s#%08x\n", json, (unsigned)pn_crc32(0, json, strlen(json)));
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

bool rec_line_ok(char *line)
{
    char *h = strrchr(line, '#'); unsigned crc;
    if (!h || strlen(h) != 9 || sscanf(h + 1, "%8x", &crc) != 1 || pn_crc32(0, line, (size_t)(h - line)) != crc) return false;
    *h = 0;
    return true;
}

char *rec_meta_json(const pn_m_rec_t *r)
{
    cJSON *j = pn_m_rec_enc(r);
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "schema", "pisen.rec/1");
    cJSON_AddStringToObject(j, "codec", "ogg-opus");
    char *t = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    return t;
}

/* ==================== 录音盘线程：一件活里的几步 ==================== */

int w_rec_load(const pn_port_t *p, const char *path, uint32_t max, uint8_t **buf, uint32_t *n)
{
    pn_stat_t st;
    int r = p->fs->stat_(p->ctx, PN_VOL_SD, path, &st);
    if (r) return r;
    if (st.dir || st.size > max) return PN_E_ARG;
    uint8_t *b = p->alloc(p->ctx, (size_t)st.size + 1);
    if (!b) return PN_E_NOMEM;
    pn_file_t *f = p->fs->open(p->ctx, PN_VOL_SD, path, PN_O_READ);
    if (!f) { p->free(p->ctx, b); return PN_E_IO; }
    uint32_t at = 0;
    while (at < st.size && (r = p->fs->read(p->ctx, f, b + at, st.size - at)) > 0) at += (uint32_t)r;
    p->fs->close(p->ctx, f);
    if (r < 0) { p->free(p->ctx, b); return r; }
    b[at] = 0;
    *buf = b; *n = at;
    return PN_OK;
}

int w_rec_same(const pn_port_t *p, const char *path, uint32_t bytes, uint32_t crc)
{
    pn_file_t *f = p->fs->open(p->ctx, PN_VOL_SD, path, PN_O_READ);
    if (!f) return PN_E_NOTFOUND;
    uint8_t *b = p->alloc(p->ctx, IO_BLOCK);
    int r = b ? PN_OK : PN_E_NOMEM; uint32_t n = 0, k = 0;
    while (b && (r = p->fs->read(p->ctx, f, b, IO_BLOCK)) > 0) { k = pn_crc32(k, b, (size_t)r); n += (uint32_t)r; if (n > bytes) break; }
    if (b) p->free(p->ctx, b);
    p->fs->close(p->ctx, f);
    return r < 0 ? r : n == bytes && k == crc ? PN_OK : PN_E_CRC;
}

/* 重新打开读一遍，和手里的比。IDF 6.1.0 的 SD 驱动可能把写失败报成成功（调研 07 §3.1） */
static int w_back(const pn_port_t *p, const char *path, const rec_page_t *g)
{
    pn_file_t *f = p->fs->open(p->ctx, PN_VOL_SD, path, PN_O_READ);
    if (!f) return PN_E_IO;
    uint8_t *b = p->alloc(p->ctx, IO_BLOCK);
    int r = b ? p->fs->seek(p->ctx, f, g->off) : PN_E_NOMEM;
    for (; g && r >= 0; g = g->next)
        for (uint32_t at = 0; at < g->n && r >= 0; at += (uint32_t)r) {
            r = p->fs->read(p->ctx, f, b, PN_MIN((uint32_t)IO_BLOCK, g->n - at));
            if (r == 0 || (r > 0 && memcmp(b, g->d + at, (size_t)r))) r = PN_E_CRC;
        }
    if (b) p->free(p->ctx, b);
    p->fs->close(p->ctx, f);
    return r < 0 ? r : PN_OK;
}

static int w_pages(const pn_port_t *p, const char *path, const rec_page_t *g)
{
    const pn_fs_port_t *fs = p->fs; pn_stat_t st;
    if (g->off) {                                      /* 前面写好的不见了，接着写只会得到一个中间是乱码的文件 */
        int r = fs->stat_(p->ctx, PN_VOL_SD, path, &st);
        if (r) return r;
        if (st.size < g->off) return PN_E_CRC;
    }
    pn_file_t *f = fs->open(p->ctx, PN_VOL_SD, path, g->off ? PN_O_RDWR : PN_O_WRITE);
    if (!f) return PN_E_IO;
    int r = g->off ? fs->seek(p->ctx, f, g->off) : PN_OK;
    for (; g && r >= 0; g = g->next) r = fs->write(p->ctx, f, g->d, g->n);
    if (r >= 0) r = fs->sync(p->ctx, f);
    int e = fs->close(p->ctx, f);
    return r < 0 ? r : e < 0 ? e : PN_OK;
}

int w_rec_take_in(const pn_port_t *p, const char *from, const char *to, uint32_t bytes, uint32_t crc)
{
    int r = w_rec_same(p, from, bytes, crc);
    if (r) return r;
    r = p->fs->rename_(p->ctx, PN_VOL_SD, from, to);
    if (r != PN_E_EXIST || w_rec_same(p, to, bytes, crc) == PN_OK) return r == PN_E_EXIST ? PN_OK : r;         /* 正式的已经是好的：旧名字可能和它是同一份，不删 */
    if ((r = p->fs->unlink_(p->ctx, PN_VOL_SD, to))) return r;
    return p->fs->rename_(p->ctx, PN_VOL_SD, from, to);
}

int w_rec_append(const pn_port_t *p, const char *path, const char *d, size_t n)
{
    const pn_fs_port_t *fs = p->fs; pn_stat_t st; char tail = '\n'; int r;
    char *b = p->alloc(p->ctx, n);
    if (!b) return PN_E_NOMEM;
    for (int round = 0;; round++) {
        uint32_t size = 0;
        if ((r = fs->stat_(p->ctx, PN_VOL_SD, path, &st)) == PN_OK) size = st.size;
        else if (r != PN_E_NOTFOUND) break;
        if (size) {                                    /* 末尾是什么：已经是这几行就不用写了；停在半行上要先换行 */
            pn_file_t *f = fs->open(p->ctx, PN_VOL_SD, path, PN_O_READ);
            if (!f) { r = PN_E_IO; break; }
            size_t k = PN_MIN(n, (size_t)size), at = 0;
            r = fs->seek(p->ctx, f, size - (uint32_t)k);
            while (r >= 0 && at < k && (r = fs->read(p->ctx, f, b + at, k - at)) > 0) at += (size_t)r;
            fs->close(p->ctx, f);
            if (r < 0) break;
            if (at < k) { r = PN_E_IO; break; }
            if (k == n && !memcmp(b, d, n)) { r = PN_OK; break; }
            tail = b[k - 1];
        }
        if (round) { r = PN_E_IO; break; }             /* 写了一遍，读回来不是 */
        pn_file_t *f = fs->open(p->ctx, PN_VOL_SD, path, PN_O_APPEND);
        if (!f) { r = PN_E_IO; break; }
        r = size && tail != '\n' ? fs->write(p->ctx, f, "\n", 1) : PN_OK;
        if (r >= 0) r = fs->write(p->ctx, f, d, n);
        if (r >= 0) r = fs->sync(p->ctx, f);
        int e = fs->close(p->ctx, f);
        if (r >= 0 && e < 0) r = e;
        if (r < 0) break;
    }
    p->free(p->ctx, b);
    return r;
}

/* 先改名再删：删到一半断电，剩下的不会被当成一场没封口的录音又救回来 */
int w_rec_drop(const pn_port_t *p, const char *dir, const char *id)
{
    char to[PN_S_URL];
    PN_FMT(to, "%.*s/x-%s", (int)(strlen(dir) - strlen(id) - 1), dir, id);
    int r = p->fs->rename_(p->ctx, PN_VOL_SD, dir, to);
    return r && r != PN_E_NOTFOUND && r != PN_E_EXIST ? r : w_rec_junk(p, dir, to);               /* 没有原名的：上一回改好了名，没删完 */
}

/* 改名改到一半断电会两个名字都在，指着同一个目录：一口气都删掉，中间不许别人用腾出来的地方 */
int w_rec_junk(const pn_port_t *p, const char *dir, const char *junk)
{
    int r = p->fs->rmtree(p->ctx, PN_VOL_SD, junk);
    if (!r || r == PN_E_NOTFOUND) r = p->fs->rmtree(p->ctx, PN_VOL_SD, dir);
    return r == PN_E_NOTFOUND ? PN_OK : r;
}

typedef struct save {
    rec_t *s; uint32_t gen; rec_take_t *t; const pn_port_t *p;
    char dir[PN_S_URL], id[PN_S_ID];
    bool drop, mkdir;
    rec_page_t *pg, *pg_end;                           /* 同一段里连着的几页 */
    rec_note_t *notes, *notes_end; char *lines;        /* 标记，和拼好的几行 */
    char *meta0, *meta1;                               /* 先写的（开始、接着录）、最后写的（停了） */
    bool sealed; char idx[160];
    /* 结果 */
    bool ran, head_bad;                                /* head_bad：这几页没事，是这一段前面写好的坏了或者不见了 */
    int err; uint32_t ms; uint64_t free_;
} save_t;

static void w_save(void *v)
{
    save_t *j = v; const pn_port_t *p = j->p; char part[PN_S_URL], path[PN_S_URL]; uint64_t total;
    j->ran = true;
    if (j->drop) { j->err = w_rec_drop(p, j->dir, j->id); return; }
    if (j->mkdir && (j->err = p->fs->mkdirs(p->ctx, PN_VOL_SD, j->dir))) return;
    if (j->meta0) {
        PN_FMT(path, "%s/meta.%%c.json", j->dir);
        if ((j->err = pn_safe_write(p, PN_VOL_SD, path, j->meta0, strlen(j->meta0)))) return;
    }
    if (j->pg) {
        const pn_m_segment_t *g = &j->pg_end->seg;
        rec_seg_path(part, j->dir, g->n, "part"); rec_seg_path(path, j->dir, g->n, "opus");
        if (!j->sealed || w_rec_same(p, path, g->bytes, g->crc32)) {           /* 已经有正式的了 = 上一回封好了，坏在后面几步 */
            int64_t t0 = p->now_ms(p->ctx);
            j->err = w_pages(p, part, j->pg);
            j->ms = (uint32_t)(p->now_ms(p->ctx) - t0);
            if (!j->err) j->err = j->sealed ? w_rec_take_in(p, part, path, g->bytes, g->crc32) : w_back(p, part, j->pg);
        } else j->err = PN_OK;
        if (j->err) {
            pn_stat_t st;
            if (j->pg->off && j->err == PN_E_CRC && j->sealed) j->head_bad = w_back(p, part, j->pg) == PN_OK;
            else if (j->pg->off && (j->err == PN_E_CRC || j->err == PN_E_NOTFOUND)) j->head_bad = p->fs->stat_(p->ctx, PN_VOL_SD, part, &st) == PN_E_NOTFOUND || (!p->fs->stat_(p->ctx, PN_VOL_SD, part, &st) && st.size < j->pg->off);
            return;
        }
        if (j->sealed) {
            PN_FMT(path, "%s/index.jsonl", j->dir);
            if ((j->err = w_rec_append(p, path, j->idx, strlen(j->idx)))) return;
        }
    }
    if (j->lines) {
        PN_FMT(path, "%s/marks.jsonl", j->dir);
        if ((j->err = w_rec_append(p, path, j->lines, strlen(j->lines)))) return;
    }
    if (j->meta1) {
        PN_FMT(path, "%s/meta.%%c.json", j->dir);
        if ((j->err = pn_safe_write(p, PN_VOL_SD, path, j->meta1, strlen(j->meta1)))) return;
    }
    if (p->fs->space(p->ctx, PN_VOL_SD, &total, &j->free_)) j->free_ = UINT64_MAX;
    j->err = PN_OK;
}

/* ==================== 核心线程：拼页 ==================== */

static void push_page(rec_take_t *t, rec_page_t *g, int pkts, bool last)
{
    g->off = t->off; t->off += g->n;
    t->crc = pn_crc32(t->crc, g->d, g->n);
    t->paged += (uint32_t)pkts; g->to = t->paged;
    g->seg.n = (uint16_t)t->seg; g->seg.t0_ms = t->seg_t0;
    if ((g->last = last)) {
        g->seg.dur_ms = REC_MS(t->seg_pkts); g->seg.bytes = t->off; g->seg.crc32 = t->crc;
        t->bytes += t->off;
        t->open = false;
    }
    g->next = NULL; *t->qt = g; t->qt = &g->next;
}

static bool page_out(rec_t *s, rec_take_t *t, int n, bool last)
{
    rec_page_t *g = pn_new(s->c, sizeof *g + pn_rec_ogg_page_size(&t->ogg, n));
    if (!g) return false;
    g->n = (uint32_t)pn_rec_ogg_page(&t->ogg, n, last, g->d);
    push_page(t, g, n, last);
    return true;
}

static bool seg_begin(rec_t *s, rec_take_t *t)
{
    if (!t->body && !(t->body = pn_new(s->c, REC_PAGE_BYTES))) return false;
    rec_page_t *g = pn_new(s->c, sizeof *g + PN_REC_OGG_HEAD_MAX);
    if (!g) return false;
    t->seg++; t->seg_t0 = REC_MS(t->pkts); t->seg_pkts = 0; t->off = 0; t->crc = 0; t->open = true;
    pn_rec_ogg_begin(&t->ogg, rec_serial(t->r.id, t->seg), PN_LIM_OPUS_FRAME_MS, REC_PAGE_PKTS, t->body, REC_PAGE_BYTES);
    g->n = (uint32_t)pn_rec_ogg_head(&t->ogg, REC_VENDOR, g->d);
    push_page(t, g, 0, false);
    return true;
}

bool rec_save_pkt(rec_t *s, rec_take_t *t, const uint8_t *p, int n)
{
    if (!t->open && !seg_begin(s, t)) return false;
    /* 这一包来了才把上一页定稿：末页要带结束标志，手上总得留着至少一包 */
    if (!pn_rec_ogg_fits(&t->ogg, (size_t)n) && !page_out(s, t, t->ogg.n, false)) return false;
    pn_rec_ogg_add(&t->ogg, p, (size_t)n);
    t->pkts++; t->seg_pkts++;
    return t->seg_pkts < REC_SEG_PKTS || rec_save_seal(s, t);
}

bool rec_save_seal(rec_t *s, rec_take_t *t) { return !t->open || page_out(s, t, t->ogg.n, true); }
bool rec_save_early(rec_t *s, rec_take_t *t) { t->push = true; return !t->open || t->ogg.n < 2 || page_out(s, t, t->ogg.n - 1, false); }

bool rec_marked(const rec_take_t *t, uint32_t ms, bool note)
{
    for (int i = t->n_dots; i--;) if (t->dot[i].ms == ms && t->dot[i].note == note) return true;
    return false;
}

void rec_save_note(rec_t *s, rec_take_t *t, uint8_t kind, uint32_t ms, uint32_t dur_ms, const char *text)
{
    size_t k = text ? strlen(text) : 0; const bool is_note = kind == PNE_MARK_KIND_NOTE;
    rec_note_t *n = pn_new(s->c, sizeof *n + k + 1);
    if (!n) { PN_LOGE(s->c, "内存不够，少记一个标记"); return; }
    n->kind = kind; n->ms = ms; n->dur_ms = dur_ms;
    memcpy(n->text, text ? text : "", k + 1);
    *t->nt = n; t->nt = &n->next;
    if ((is_note || kind == PNE_MARK_KIND_MARK) && !rec_marked(t, ms, is_note)) {                /* 同一刻同一种的算一个，读的人也是拿后一行盖掉前一行 */
        if (is_note) t->notes++; else t->marks++;
        if (t->n_dots == PN_MAX_MARKS) memmove(&t->dot[0], &t->dot[1], (size_t)(--t->n_dots) * sizeof t->dot[0]);
        t->dot[t->n_dots].ms = ms; t->dot[t->n_dots++].note = is_note;
    }
    if (t->ph != TK_LIVE) t->meta = true;              /* 停了以后才来的备注：个数变了，元数据也要重写 */
}

/* ==================== 核心线程：派活 ==================== */

static void free_pages(pn_core_t *c, rec_page_t *g) { while (g) { rec_page_t *x = g->next; pn_del(c, g); g = x; } }
static void free_notes(pn_core_t *c, rec_note_t *n) { while (n) { rec_note_t *x = n->next; pn_del(c, n); n = x; } }

static void drop_queue(rec_t *s, rec_take_t *t)
{
    free_pages(s->c, t->q); t->q = NULL; t->qt = &t->q;
    free_notes(s->c, t->nq); t->nq = NULL; t->nt = &t->nq;
}

void rec_take_free(rec_t *s, rec_take_t *t)
{
    rec_take_t **p = &s->takes;
    while (*p && *p != t) p = &(*p)->next;
    if (*p) *p = t->next;
    if (s->last == t) { s->last = NULL; s->can_undo = false; }
    if (s->cur == t) s->cur = NULL;
    drop_queue(s, t);
    pn_del(s->c, t->body);
    pn_del(s->c, t);
}

static void job_free(save_t *j)
{
    pn_core_t *c = j->s->c;
    free_pages(c, j->pg); free_notes(c, j->notes);
    pn_del(c, j->lines);
    if (j->meta0) cJSON_free(j->meta0);
    if (j->meta1) cJSON_free(j->meta1);
    pn_del(c, j);
}

/* 没派成、没做成：原样放回队头 */
static void put_back(save_t *j)
{
    rec_take_t *t = j->t;
    if (j->pg) { if (!t->q) t->qt = &j->pg_end->next; j->pg_end->next = t->q; t->q = j->pg; j->pg = NULL; }
    if (j->notes) { if (!t->nq) t->nt = &j->notes_end->next; j->notes_end->next = t->nq; t->nq = j->notes; j->notes = NULL; }
    if (j->meta0 || j->meta1) t->meta = true;
}

/* 标记拼成几行。只带声音已经落了盘的：断电后救回来的录音里，不该有指到结尾外面的标记 */
static bool take_notes(rec_t *s, save_t *j, uint32_t to_ms, bool all)
{
    rec_take_t *t = j->t; size_t cap = 0, at = 0; int n = 0;
    for (rec_note_t *x = t->nq; x && n < REC_JOB_NOTES && (all || x->ms <= to_ms); x = x->next, n++) { j->notes_end = x; cap += 6 * strlen(x->text) + 120; }     /* 一个字节转义后最多 6 个 */
    if (!n) return true;
    if (!(j->lines = pn_new(s->c, cap + 1))) return false;
    for (rec_note_t *x = t->nq; n; x = x->next, n--) {
        pn_m_mark_t m = { .ms = x->ms, .kind = x->kind };
        if (x->text[0]) { PN_COPY(m.text, x->text); m.has = PN_M_MARK_HAS_TEXT; }
        cJSON *o = pn_m_mark_enc(&m);
        if (x->dur_ms) cJSON_AddNumberToObject(o, "dur_ms", x->dur_ms);       /* 这句备注说了多久，全文页要用；协议里没有这个字段 */
        char *js = cJSON_PrintUnformatted(o);
        if (js) at += rec_line(j->lines + at, cap + 1 - at, js);
        j->lines[at] = 0;
        cJSON_free(js); cJSON_Delete(o);
    }
    j->notes = t->nq; t->nq = j->notes_end->next; j->notes_end->next = NULL;
    if (!t->nq) t->nt = &t->nq;
    return true;
}

static void save_done(void *v);

static int submit(rec_t *s, rec_take_t *t)
{
    pn_core_t *c = s->c; save_t *j = pn_new(c, sizeof *j);
    if (!j) return PN_E_NOMEM;
    j->s = s; j->gen = s->gen; j->t = t; j->p = pn_port(c); j->err = PN_E_IO; j->free_ = UINT64_MAX;
    PN_COPY(j->dir, t->dir); PN_COPY(j->id, t->r.id);
    int r = PN_E_NOMEM; bool live = t->ph == TK_LIVE;
    if (t->ph == TK_DROP) j->drop = true;
    else {
        j->mkdir = !t->made;
        for (rec_page_t *g = t->q; g && g->seg.n == t->q->seg.n; g = g->next) { j->pg_end = g; if (g->last) break; }
        if (j->pg_end) { j->pg = t->q; t->q = j->pg_end->next; j->pg_end->next = NULL; if (!t->q) t->qt = &t->q; }
        if (j->pg && j->pg_end->last) {
            const pn_m_segment_t *g = &j->pg_end->seg; char js[128];
            j->sealed = true;
            PN_FMT(js, "{\"n\":%u,\"t0_ms\":%u,\"dur_ms\":%u,\"bytes\":%u,\"crc32\":%u}", (unsigned)g->n, (unsigned)g->t0_ms, (unsigned)g->dur_ms, (unsigned)g->bytes, (unsigned)g->crc32);
            rec_line(j->idx, sizeof j->idx, js);
        }
        if (!take_notes(s, j, REC_MS(j->pg ? j->pg_end->to : t->saved), !live && !t->q)) goto no;
        if (t->meta && (live || (!t->q && !t->nq))) {                          /* 停了的要等别的都写完，才能说存好了 */
            rec_take_rec(t, live ? PNE_REC_STATE_RECORDING : PNE_REC_STATE_SAVED, &s->u.rec);
            char *js = rec_meta_json(&s->u.rec);
            if (!js) goto no;
            if (live) j->meta0 = js; else j->meta1 = js;
            t->meta = false;
        }
        t->push = false;
    }
    if (!(r = pn_sd_job(c, w_save, save_done, j))) { s->job = j; return PN_OK; }
no:
    put_back(j);
    t->push = true;
    job_free(j);
    return r;
}

bool rec_save_left(const rec_take_t *t) { return t->q || t->nq || t->meta || t->ph == TK_DROP; }

const char *rec_save_id(const rec_t *s)
{
    if (s->job) return s->job->id;
    for (const rec_take_t *t = s->takes; t; t = t->next) if (rec_save_left(t)) return t->r.id;
    return "";
}

static bool ready(const rec_take_t *t)
{
    if (t->ph != TK_LIVE) return rec_save_left(t);
    if (t->meta || (t->push && (t->q || t->nq)) || t->paged - t->saved >= REC_SYNC_PKTS) return true;
    for (const rec_page_t *g = t->q; g; g = g->next) if (g->last) return true;
    return false;
}

/* 又失败一次。封顶：一直数下去会转回 0。返回是不是头一次 */
static bool miss(rec_t *s, rec_take_t *t)
{
    if (t->fails < UINT8_MAX) t->fails++;
    if (t->fails == REC_FAULT_AT) pn_touch_page(s->c, PN_PG_MINUTES);          /* 停了以后还写不进去，页上要改口 */
    return t->fails == 1;
}

bool rec_save_all(const rec_t *s)
{
    if (s->job) return false;
    for (const rec_take_t *t = s->takes; t; t = t->next) if (rec_save_left(t)) return false;
    return true;
}

static void retry(pn_core_t *c, void *a) { (void)c; rec_save_step(a); }

/* 停了很久还写不进去：内存里的不要了，盘上有多少算多少，等盘好了走断电恢复那一套 */
static void give_up(rec_t *s, rec_take_t *t)
{
    pn_core_t *c = s->c;
    PN_LOGE(c, "%s 收不了尾，剩下的不要了", t->r.id);
    if (t->ph != TK_DROP) {
        pn_trace(c, PN_T_REC_STOP, false, PN_E_IO, t->seg);
        t->counted = true;
        rec_hurt_card(s, t->r.id, REC_MS(t->saved));
        if (t->first_sync) {
            drop_queue(s, t);
            t->pkts = t->saved; t->seg = t->put; t->bytes = t->put_bytes;      /* 告诉别人的只算真的在盘上的 */
            t->meta = false; t->hurt = true; t->r.end = PNE_REC_END_ERROR;
            return;
        }
        if (t->known) { rec_take_rec(t, PNE_REC_STATE_DELETED, &s->u.rec); pn_lib_put(c, &s->u.rec); }         /* 一点都没写进去，留着空记录没有用 */
    }
    rec_take_free(s, t);                               /* 盘上要是留了一点，下次开机恢复时会因为太短删掉 */
}

void rec_save_step(rec_t *s)
{
    pn_core_t *c = s->c; int64_t now = pn_now(c), next = 0; bool fix = false;
    for (rec_take_t *t = s->takes, *x; t && !s->job; t = x) {
        x = t->next;
        if (t->ph == TK_DROP && !t->made) { rec_take_free(s, t); continue; }   /* 还没碰过盘 */
        if (!ready(t)) {
            if (t->ph == TK_CLOSING) {                                         /* 文件都收好了 */
                t->ph = TK_DONE;
                if (!t->told) { t->told = true; rec_take_rec(t, PNE_REC_STATE_SAVED, &s->u.rec); rec_lib_saved(s, &s->u.rec); }
                if (t->hurt) {                                                 /* 目录交给救的那边了，这一场不能再接着录、再添东西 */
                    if (s->last == t) { s->last = NULL; s->can_undo = false; }
                    rec_fix_add(s, t->r.id, t->r.end);
                    fix = true;
                }
                rec_counted(s, t);
                rec_ui_state(s);
            }
            if (t->ph == TK_DONE && t != s->last) rec_take_free(s, t);
            continue;
        }
        if (t->retry_at > now) { if (!next || t->retry_at < next) next = t->retry_at; continue; }
        if (t->fails && t->ph != TK_LIVE && now - t->stop_at > REC_GIVEUP_MS) { give_up(s, t); x = s->takes; continue; }
        int r = submit(s, t);
        if (r == PN_OK) break;
        if (r != PN_E_AGAIN && r != PN_E_NOMEM && miss(s, t)) PN_LOGW(c, "录音盘现在写不了：%s", pn_err_name(r));
        t->retry_at = now + (r == PN_E_AGAIN || r == PN_E_NOMEM ? REC_RETRY_MS : REC_RETRY2_MS);
        if (!next || t->retry_at < next) next = t->retry_at;
    }
    if (next && !s->job) pn_timer_start(c, &s->t_retry, (uint32_t)(next - now), retry, s);
    if (s->settling && rec_save_all(s)) { s->settling = false; pn_settling(c, "rec", false); }
    if (fix) rec_fix_step(s);
}

static void synced(rec_t *s, rec_take_t *t, const save_t *j)
{
    uint16_t ms = (uint16_t)PN_MIN(j->ms, 60000u);
    t->hist[PN_MIN(ms / 8, (int)PN_ARRAY_LEN(t->hist) - 1)]++;
    if (t->n_sync < UINT16_MAX) t->n_sync++;
    t->sync_max = PN_MAX(t->sync_max, ms);
    if (!t->first_sync) { t->first_sync = true; pn_trace(s->c, PN_T_REC_DISK, true, ms, 0); }
    t->saved = j->pg_end->to;
}

static void failed(rec_t *s, rec_take_t *t, save_t *j)
{
    pn_core_t *c = s->c;
    if (miss(s, t)) {
        t->bad = true;
        PN_LOGW(c, "%s 写盘没成：%s", t->r.id, pn_err_name(j->err));
        if (t->ph != TK_DROP) pn_trace(c, j->sealed ? PN_T_REC_SEAL : PN_T_REC_DISK, false, j->err, j->sealed ? j->pg_end->seg.n : 0);
    }
    put_back(j);
    if (j->ran && t->fails >= REC_FAULT_AT) pn_sd_fault(c, j->err);
    t->retry_at = pn_now(c) + (t->fails < REC_FAULT_AT ? REC_RETRY_MS : REC_RETRY2_MS);
}

/* 这一段前面写好的坏了，重写不出来：放过它，先顾后面的。收尾以后按断电恢复那一套去抢救 */
static void skip_seg(rec_t *s, rec_take_t *t, save_t *j)
{
    const int seg = j->pg_end->seg.n; uint32_t to = j->pg_end->to;
    PN_LOGE(s->c, "%s 第 %d 段坏了，收尾后再救", t->r.id, seg);
    free_pages(s->c, j->pg); j->pg = NULL;
    for (rec_page_t *g; (g = t->q) && g->seg.n == seg;) { to = g->to; t->q = g->next; pn_del(s->c, g); }
    if (!t->q) t->qt = &t->q;
    if (t->open && t->seg == seg) { t->open = false; to = t->paged = t->pkts; }                 /* 正录着的就是这一段：从下一包起开新的一段 */
    t->saved = PN_MAX(t->saved, to);
    put_back(j);
    t->hurt = true; t->fails = 0; t->retry_at = 0;
}

static void save_done(void *v)
{
    save_t *j = v; rec_t *s = j->s; pn_core_t *c = s->c; rec_take_t *t = j->t; bool full = false;
    if (j->gen != s->gen) { job_free(j); return; }     /* 清空过了：那一场的内存也已经没了 */
    s->job = NULL;
    if (j->err) {
        full = j->err == PN_E_NOSPACE && t == s->cur;
        if (j->head_bad && t->fails + 1 >= REC_FAULT_AT) skip_seg(s, t, j);
        else failed(s, t, j);
    } else {
        if (t->fails >= REC_FAULT_AT) pn_touch_page(c, PN_PG_MINUTES);
        t->fails = 0; t->retry_at = 0;
        if (j->mkdir) t->made = true;
        if (j->pg) synced(s, t, j);
        if (t->bad) { t->bad = false; if (j->pg && !j->sealed) pn_trace(c, PN_T_REC_DISK, true, (int32_t)j->ms, 0); }
        if (j->sealed) {
            const pn_m_segment_t *g = &j->pg_end->seg;
            t->put = g->n; t->put_bytes += g->bytes;
            pn_trace(c, PN_T_REC_SEAL, true, g->n, (int32_t)g->bytes);
            if (t->known && t->ph != TK_DROP) pn_lib_seg(c, t->r.id, g);
        }
        if (j->free_ != UINT64_MAX) { s->free_kb = (uint32_t)PN_MIN(j->free_ / 1024, (uint64_t)UINT32_MAX); s->free_ok = true; }
        if (j->drop) rec_take_free(s, t);
    }
    job_free(j);
    if (s->cur && (full || (s->free_ok && s->free_kb <= REC_KEEP_KB))) { PN_LOGW(c, "录音盘快满了，先存好停下"); rec_halt(s, PNE_REC_END_STORAGE_FULL); }
    rec_save_step(s);
    rec_fix_step(s);
}

void rec_save_wipe(rec_t *s)
{
    while (s->takes) rec_take_free(s, s->takes);
    s->job = NULL;                                     /* 在跑的那件自己带着要写的东西，回来时只会看到代数不对 */
    pn_timer_stop(s->c, &s->t_retry);
}
