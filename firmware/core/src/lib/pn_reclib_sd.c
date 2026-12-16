/*
 * pn_reclib_sd.c —— 录音盘上的记录（格式见 docs/07 §8）。
 *
 *   w_ 开头的在录音盘线程里跑，只碰传进来的参数；lsd_ 开头的在核心线程里派活、收结果。
 *
 * 善后队列：删、还原、清声音、补写元数据这些事不当场办，先在索引里记一个 LF_xxx，再由 lsd_kick 一次办一件。
 * 这样录音中、传输中、盘坏了、给电脑用着、突然断电，都只是「还欠着」，情况好了接着办，不会丢也不会办一半。
 */
#define PN_TAG "reclib"
#include "pn_reclib_i.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#define JSONL_MAX  (512u * 1024)                       /* index.jsonl、marks.jsonl 最大读多少。512 段 × 90 字节、800 个标记 × 400 字节都远小于它 */
#define MARKS_MAX  800                                 /* rec 一场最多存 500 个标记和备注（pn_rec_i.h 的 REC_MARKS_MAX），来电、暂停、断开另算 */
#define SCAN_MAX   1000                                /* 盘上最多认多少场。索引只有 500 条，多出来的是被挤掉的旧记录 */
#define SCAN_BATCH 4                                   /* 一件活读几场的元数据 */
#define MONTHS     120

/* ==================== 录音盘线程：读写文件 ==================== */

static int w_load(const pn_port_t *p, const char *path, uint32_t max, char **buf, uint32_t *n)
{
    pn_stat_t st; int r = p->fs->stat_(p->ctx, PN_VOL_SD, path, &st); uint32_t have = 0;
    *buf = NULL; *n = 0;
    if (r) return r;
    if (st.dir) return PN_E_NOTFOUND;
    if (st.size > max) return PN_E_TOOBIG;
    char *b = p->alloc(p->ctx, (size_t)st.size + 1);
    if (!b) return PN_E_NOMEM;
    pn_file_t *f = p->fs->open(p->ctx, PN_VOL_SD, path, PN_O_READ);
    if (!f) { p->free(p->ctx, b); return PN_E_IO; }
    while (have < st.size) { int g = p->fs->read(p->ctx, f, b + have, (size_t)st.size - have); if (g <= 0) { r = g < 0 ? g : PN_E_IO; break; } have += (uint32_t)g; }
    p->fs->close(p->ctx, f);
    if (r) { p->free(p->ctx, b); return r; }
    b[have] = 0; *buf = b; *n = have;
    return PN_OK;
}

static int w_dir(const pn_port_t *p, const char *dir) { pn_stat_t st; int r = p->fs->stat_(p->ctx, PN_VOL_SD, dir, &st); return r ? r : st.dir ? PN_OK : PN_E_NOTFOUND; }       /* 往里写之前先看目录在不在：不在是被人在电脑上删了，不是盘坏了 */

/* 写一个小文件并读回来比。文件头和 pn_safe_write 一样，读也用它的 */
static int w_file(const pn_port_t *p, const char *path, const char *txt)
{
    char h[48], *b; size_t n = strlen(txt), bn;
    int k = snprintf(h, sizeof h, "PN1 1 %08x %u\n", (unsigned)pn_crc32(0, txt, n), (unsigned)n);
    pn_file_t *f = p->fs->open(p->ctx, PN_VOL_SD, path, PN_O_WRITE);
    if (!f) return PN_E_IO;
    int r = p->fs->write(p->ctx, f, h, (size_t)k);
    if (r >= 0) r = p->fs->write(p->ctx, f, txt, n);
    if (r >= 0) r = p->fs->sync(p->ctx, f);
    int e = p->fs->close(p->ctx, f);
    if (r < 0 || e < 0) return r < 0 ? r : e;
    if (pn_safe_read(p, PN_VOL_SD, path, &b, &bn)) return PN_E_IO;             /* 驱动说写成了，读回来不对（调研 07 §3.1） */
    bool same = bn == n && !memcmp(b, txt, n);
    p->free(p->ctx, b);
    return same ? PN_OK : PN_E_IO;
}
/* 录音盘上只有一份的文件（三句话、全文）怎么写才不怕断电：先写一份 .tmp，再照样写正式的。断在哪一步，两份里总有一份是好的，w_get1 会挑。
 * 不用「写好再改名」：FAT 改名断在中间，两个名字会指着同一份内容，下次再写、再删就会毁掉另一个（pn_rec_i.h 开头） */
static int w_put1(const pn_port_t *p, const char *path, const char *txt)
{
    char tmp[PN_S_URL]; PN_FMT(tmp, "%s.tmp", path);
    int r = w_file(p, tmp, txt);
    if (!r) r = w_file(p, path, txt);
    if (!r) p->fs->unlink_(p->ctx, PN_VOL_SD, tmp);    /* 没删掉也不要紧，两份一样 */
    return r;
}
static cJSON *w_get1(const pn_port_t *p, const char *path, int *err)
{
    char tmp[PN_S_URL], *b; size_t n; int r = pn_safe_read(p, PN_VOL_SD, path, &b, &n);
    if (r == PN_E_NOTFOUND || r == PN_E_CRC) { PN_FMT(tmp, "%s.tmp", path); int x = pn_safe_read(p, PN_VOL_SD, tmp, &b, &n); if (!x || r == PN_E_NOTFOUND) r = x; }
    cJSON *o = r ? NULL : cJSON_ParseWithLength(b, n);
    if (!r) p->free(p->ctx, b);
    *err = r ? r : o ? PN_OK : PN_E_CRC;
    return o;
}

/* 一行：<JSON>#<8 位十六进制 CRC-32>。文字里可能也有 #，认最后一个 */
static cJSON *line_dec(const char *s, size_t n)
{
    size_t i = n;
    while (i && s[i - 1] != '#') i--;
    char h[9]; uint32_t v = 0;
    if (!i || n - i != 8) return NULL;
    memcpy(h, s + i, 8); h[8] = 0;
    for (int k = 0; k < 8; k++) { char c = h[k]; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; if (d < 0) return NULL; v = v << 4 | (uint32_t)d; }
    return pn_crc32(0, s, i - 1) == v ? cJSON_ParseWithLength(s, i - 1) : NULL;
}
static int w_append(const pn_port_t *p, const char *path, cJSON *o, bool nl)
{
    char *t = cJSON_PrintUnformatted(o), tail[12];
    cJSON_Delete(o);
    if (!t) return PN_E_NOMEM;
    pn_file_t *f = p->fs->open(p->ctx, PN_VOL_SD, path, PN_O_APPEND);
    int r = f ? PN_OK : PN_E_IO;
    if (f) {
        int k = snprintf(tail, sizeof tail, "#%08x\n", (unsigned)pn_crc32(0, t, strlen(t)));
        if (nl) r = p->fs->write(p->ctx, f, "\n", 1);  /* 上次断电留下半行：另起一行，别把这一行也带坏 */
        if (r >= 0) r = p->fs->write(p->ctx, f, t, strlen(t));
        if (r >= 0) r = p->fs->write(p->ctx, f, tail, (size_t)k);
        if (r >= 0) r = p->fs->sync(p->ctx, f);
        int e = p->fs->close(p->ctx, f);
        if (r > 0) r = PN_OK;
        if (!r && e < 0) r = e;
    }
    cJSON_free(t);
    return r;
}

/* 把一行行的 JSON 交给 fn。坏行跳过。*torn = 最后一行没写完整 */
static int w_lines(const pn_port_t *p, const char *path, void (*fn)(void *u, const cJSON *o), void *u, bool *torn)
{
    char *b; uint32_t n; int r = w_load(p, path, JSONL_MAX, &b, &n);
    if (torn) *torn = false;
    if (r) return r;
    for (uint32_t i = 0; i < n; ) {
        uint32_t e = i; while (e < n && b[e] != '\n') e++;
        cJSON *o = e > i ? line_dec(b + i, e - i) : NULL;
        if (o) { fn(u, o); cJSON_Delete(o); }
        if (e == n && torn) *torn = true;
        i = e + 1;
    }
    p->free(p->ctx, b);
    return PN_OK;
}

/* ---------- 段表 ---------- */

int w_read_seg(const pn_port_t *p, const char *dir, int seg, uint8_t **buf, uint32_t *n)
{
    char path[PN_S_URL], *b; PN_FMT(path, "%s/seg_%04d.opus", dir, seg);
    int r = w_load(p, path, LIB_SEG_MAX, &b, n); *buf = (uint8_t *)b;
    return r;
}
static void seg_line(void *u, const cJSON *o)
{
    lib_segs_t *t = u; pn_m_segment_t s;
    if (pn_m_segment_dec(o, &s) || s.n < 1 || s.n > LIB_SEGS || !s.bytes) return;
    t->s[s.n - 1] = s; t->n = PN_MAX(t->n, s.n);       /* 同一段有两行时听后面的：断电恢复后重新封过 */
}
/* 按段文件现算一行 */
static int w_seg_calc(const pn_port_t *p, const char *dir, int n, uint32_t t0, pn_m_segment_t *s)
{
    uint8_t *b; uint32_t k; ogg_rd_t o;
    int r = w_read_seg(p, dir, n, &b, &k);
    if (r) return r;
    uint8_t *pkt = p->alloc(p->ctx, 1500); uint32_t ms = 0; int g;
    if (!pkt) { p->free(p->ctx, b); return PN_E_NOMEM; }
    ogg_open(&o, b, k);
    while ((g = ogg_next(&o, pkt, 1500)) > 0) ms += ogg_pkt_ms(pkt, g);
    *s = (pn_m_segment_t){ .n = (uint16_t)n, .t0_ms = t0, .dur_ms = ms, .bytes = k, .crc32 = pn_crc32(0, b, k) };
    p->free(p->ctx, pkt); p->free(p->ctx, b);
    return k ? PN_OK : PN_E_NOTFOUND;
}
static int w_segs(const pn_port_t *p, const char *dir, int want, bool fix, lib_segs_t *t, int *added)
{
    char path[PN_S_URL]; bool torn; PN_FMT(path, "%s/index.jsonl", dir);
    int r = w_lines(p, path, seg_line, t, &torn);
    if (r && r != PN_E_NOTFOUND && r != PN_E_TOOBIG) return r;
    uint32_t at = 0;                                   /* 前面各段收在哪儿。中间缺了一段也接着往后排，不能从 0 重来 */
    for (int i = 1; i <= PN_MIN(want, LIB_SEGS); i++) {
        pn_m_segment_t *s = &t->s[i - 1];
        if (s->bytes) { at = PN_MAX(at, s->t0_ms + s->dur_ms); continue; }
        int x = w_seg_calc(p, dir, i, at, s);
        if (x == PN_E_NOTFOUND || x == PN_E_TOOBIG) continue;                    /* 这一段的声音也没有了 */
        if (x) return x;
        t->n = PN_MAX(t->n, (uint16_t)i); at += s->dur_ms;
        if (added) (*added)++;
        if (fix) { x = w_append(p, path, pn_m_segment_enc(s), torn); torn = false; if (x) return x; }
    }
    return PN_OK;
}
int w_read_segs(const pn_port_t *p, const char *dir, int want, bool fix, lib_segs_t *t) { return w_segs(p, dir, want, fix, t, NULL); }

/* ---------- 标记 ---------- */

typedef struct { int n; pn_m_mark_t *m; } marks_t;
static pn_m_mark_t *mark_find(marks_t *v, uint32_t ms, uint8_t kind) { for (int i = 0; i < v->n; i++) if (v->m[i].ms == ms && v->m[i].kind == kind) return &v->m[i]; return NULL; }
/* 同一时刻同一种的后一行盖掉前一行：手机补回来的备注文字就是追加一行，不用改写整个文件，录着音也能写 */
static void mark_line(void *u, const cJSON *o)
{
    marks_t *v = u; pn_m_mark_t *m = &v->m[v->n];
    if (v->n >= MARKS_MAX || pn_m_mark_dec(o, m)) return;
    pn_m_mark_t *x = v->n ? mark_find(v, m->ms, m->kind) : NULL;
    if (x) *x = *m; else v->n++;
}
static int w_marks(const pn_port_t *p, const char *dir, marks_t *v, bool *torn)
{
    char path[PN_S_URL]; PN_FMT(path, "%s/marks.jsonl", dir);
    v->n = 0; v->m = p->alloc(p->ctx, sizeof(pn_m_mark_t) * (MARKS_MAX + 1));
    if (!v->m) return PN_E_NOMEM;
    int r = w_lines(p, path, mark_line, v, torn);
    return r == PN_E_NOTFOUND || r == PN_E_TOOBIG ? PN_OK : r;
}

/* ---------- 元数据 ---------- */

static int w_meta_put(const pn_port_t *p, const char *dir, const pn_m_rec_t *r)
{
    char path[PN_S_URL]; cJSON *o = pn_m_rec_enc(r);
    cJSON_AddStringToObject(o, "schema", "pisen.rec/1"); cJSON_AddStringToObject(o, "codec", "ogg-opus");
    char *t = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (!t) return PN_E_NOMEM;
    PN_FMT(path, "%s/meta.%%c.json", dir);
    int x = pn_safe_write(p, PN_VOL_SD, path, t, strlen(t));
    cJSON_free(t);
    return x;
}
static int w_meta_get(const pn_port_t *p, const char *dir, const char *id, pn_m_rec_t *r)
{
    char path[PN_S_URL], *b; size_t n; PN_FMT(path, "%s/meta.%%c.json", dir);
    int x = pn_safe_read(p, PN_VOL_SD, path, &b, &n);
    if (x) return x;
    cJSON *o = cJSON_ParseWithLength(b, n);
    p->free(p->ctx, b);
    x = !o || pn_m_rec_dec(o, r) || strcmp(r->id, id) ? PN_E_CRC : PN_OK;
    cJSON_Delete(o);
    return x;
}

typedef struct { int all, segs, parts, tmps; uint8_t have[LIB_SEGS / 8]; char tmp[4][PN_S_NAME]; } dir_t;
static int dir_cb(void *u, const char *name, const pn_stat_t *st)
{
    dir_t *d = u; int n = 0, k = 0; size_t len = strlen(name);
    d->all++;
    if (st->dir) return 0;
    if (sscanf(name, "seg_%4d%n", &n, &k) == 1 && k == 8 && n >= 1 && n <= LIB_SEGS) {
        if (!strcmp(name + 8, ".opus") && st->size) { d->segs = PN_MAX(d->segs, n); d->have[(n - 1) / 8] |= (uint8_t)(1u << ((n - 1) % 8)); }
        else if (!strcmp(name + 8, ".part")) d->parts++;
    }
    if (len > 9 && !strcmp(name + len - 9, ".json.tmp") && d->tmps < 4) PN_COPY(d->tmp[d->tmps++], name);      /* 只认自己写的。rec 留下的 seg_xxxx.tmp 可能和 .opus 是同一份内容，不能碰 */
    return 0;
}
/* 元数据两份都坏了：从编号和段文件拼一份出来 */
static void guess(const char *id, int tz, const lib_segs_t *t, pn_m_rec_t *r)
{
    int y, mo, d, h, mi; memset(r, 0, sizeof *r);
    PN_COPY(r->id, id); r->kind = PNE_REC_KIND_MEETING; r->state = PNE_REC_STATE_SAVED; r->end = PNE_REC_END_POWER_LOSS; r->recovered = true;
    r->has = PN_M_REC_HAS_END | PN_M_REC_HAS_RECOVERED; r->audio = PNE_AUDIO_WHERE_CLIP;
    if (sscanf(id, "r%2d%2d%2d-%2d%2d", &y, &mo, &d, &h, &mi) == 5 && mo >= 1 && mo <= 12 && d >= 1 && d <= 31 && h < 24 && mi < 60) {
        pn_tm_t m = { .year = 2000 + y, .mon = mo, .day = d, .hour = h, .min = mi };
        r->start = pn_tm_to_epoch(&m, tz) / 1000; r->clock = r->start >= PN_EPOCH_MIN / 1000;
        if (!r->clock) r->start = 0;
    }
    for (int i = 0; i < t->n; i++) if (t->s[i].bytes) { r->bytes += t->s[i].bytes; r->dur_ms = PN_MAX(r->dur_ms, t->s[i].t0_ms + t->s[i].dur_ms); }
    r->segs = t->n;
    r->has |= PN_M_REC_HAS_SEGS | PN_M_REC_HAS_BYTES | PN_M_REC_HAS_AUDIO;
}

int w_repair(const pn_port_t *p, const char *dir, const char *id, bool fix, int *left)
{
    dir_t *d = p->alloc(p->ctx, sizeof *d); lib_segs_t *t = p->alloc(p->ctx, sizeof *t); pn_m_rec_t *m = p->alloc(p->ctx, sizeof *m); int good = 0, added = 0, r = PN_E_NOMEM;
    if (!d || !t || !m) goto out;
    memset(d, 0, sizeof *d); memset(t, 0, sizeof *t);
    if ((r = p->fs->list(p->ctx, PN_VOL_SD, dir, dir_cb, d)) != 0) goto out;
    for (int i = 0; fix && i < d->tmps; i++) {         /* 断电留下的 .tmp：正式的那份是好的就不要它了；不好就留着，w_get1 会读它 */
        char a[PN_S_URL], b[PN_S_URL], *x; size_t n; PN_FMT(a, "%s/%s", dir, d->tmp[i]); PN_COPY(b, a); b[strlen(b) - 4] = 0;
        if (!pn_safe_read(p, PN_VOL_SD, b, &x, &n)) { p->free(p->ctx, x); p->fs->unlink_(p->ctx, PN_VOL_SD, a); }
    }
    if ((r = w_segs(p, dir, d->segs, fix, t, &added)) != 0) goto out;
    good += added;
    int lost = 0; for (int i = 1; d->segs && i <= t->n; i++) lost += t->s[i - 1].bytes && !(d->have[(i - 1) / 8] >> ((i - 1) % 8) & 1);
    *left += lost > 0;                                 /* 中间少了几段声音，补不回来。一段都没有 = 清理过，不算问题 */
    int x = w_meta_get(p, dir, id, m);
    if (x == PN_E_IO || x == PN_E_TIMEOUT) { r = x; goto out; }
    bool off = !x && m->state != PNE_REC_STATE_RECORDING && d->segs && m->segs != t->n;
    if (x || off) {
        if (x && !d->all) { if (fix) { r = p->fs->rmtree(p->ctx, PN_VOL_SD, dir); good = 1; } else (*left)++; goto out; }      /* 空目录：刚建好就断电了，没有东西可救，收掉 */
        if (x && !t->n) { *left += !d->parts; goto out; }                       /* 一段声音都没有，拼不出来。有没封好的那段时留给 rec 恢复 */
        if (x) guess(id, 480, t, m); else { m->segs = t->n; m->bytes = 0; for (int i = 0; i < t->n; i++) m->bytes += t->s[i].bytes; m->has |= PN_M_REC_HAS_SEGS | PN_M_REC_HAS_BYTES; }
        if (fix && (r = w_meta_put(p, dir, m)) != 0) goto out;
        good++;
    }
    if (!fix) { *left += good; good = 0; }
out:
    p->free(p->ctx, d); p->free(p->ctx, t); p->free(p->ctx, m);
    return r ? r : good;
}

/* ==================== 派活的公共部分 ==================== */

typedef struct {
    reclib_t *l; uint32_t gen, token; bool ran; int r; fs_step_t step;
    char id[PN_S_ID], dir[PN_S_URL]; uint16_t want, sf, mf, page;
    pn_m_rec_t rec; pn_m_mark_t mark; bool added, live;
    cJSON *rsp; lib_segs_t *t; lib_text_t *tx; lib_sum_t *sum;
} one_t;
static void one_del(one_t *j) { pn_core_t *c = j->l->c; pn_del(c, j->t); pn_del(c, j->tx); pn_del(c, j->sum); pn_del(c, j); }
static one_t *one_new(reclib_t *l, const lib_rec_t *e, uint32_t token)
{
    one_t *j = pn_new(l->c, sizeof *j);
    if (!j) return NULL;
    j->l = l; j->gen = l->gen; j->token = token; j->r = PN_E_IO; j->step = FS_OP_READ; PN_COPY(j->id, e->r.id); j->want = e->r.segs; j->rec = e->r;
    j->live = e->r.state == PNE_REC_STATE_RECORDING;
    if (!lib_path(j->dir, e)) { pn_del(l->c, j); return NULL; }
    return j;
}
static int one_go(one_t *j, void (*work)(void *), void (*done)(void *))
{
    int r = pn_sd_job(j->l->c, work, done, j);
    if (r) one_del(j);
    return r;
}
/* 出错就报一声；返回「这件活的结果还算不算数」 */
static bool one_ok(one_t *j) { if (j->ran && j->r) fsm_fault(j->l->c, j->r, j->step); return j->gen == j->l->gen; }

/* ---------- 段表缓存 ---------- */

lib_segs_t *lsd_segs(reclib_t *l, const char *id) { for (int i = 0; i < LIB_SEGTABS; i++) if (l->segs[i].id[0] && !strcmp(l->segs[i].id, id)) { l->segs[i].used = pn_now(l->c); return &l->segs[i]; } return NULL; }
static void segs_keep(reclib_t *l, const char *id, const lib_segs_t *t)
{
    lib_segs_t *s = lsd_segs(l, id);
    if (!s) { s = &l->segs[0]; for (int i = 1; i < LIB_SEGTABS; i++) if (!l->segs[i].id[0] || (s->id[0] && l->segs[i].used < s->used)) s = &l->segs[i]; }
    *s = *t; PN_COPY(s->id, id); s->used = pn_now(l->c);
}
static void segs_work(void *v) { one_t *j = v; j->ran = true; j->r = w_read_segs(pn_port(j->l->c), j->dir, j->want, !j->live, j->t); }
static void segs_done(void *v)
{
    one_t *j = v; reclib_t *l = j->l;
    if (one_ok(j)) {
        if (!strcmp(l->seg_rd, j->id)) l->seg_rd[0] = 0;
        if (!j->r) segs_keep(l, j->id, j->t);
        lib_ack_done(l, j->id, j->r);
        pn_bus(l->c, PN_BUS_REC_CHANGED, 0, j->id);
    }
    one_del(j);
}
int lsd_segs_load(reclib_t *l, const lib_rec_t *e)
{
    if (!strcmp(l->seg_rd, e->r.id)) return PN_OK;     /* 正在读 */
    one_t *j = one_new(l, e, 0);
    if (j) j->t = pn_new(l->c, sizeof *j->t);
    if (!j || !j->t) { if (j) one_del(j); return PN_E_NOMEM; }
    int r = one_go(j, segs_work, segs_done);
    if (!r) PN_COPY(l->seg_rd, e->r.id);
    return r;
}
const lib_segs_t *lib_segs(pn_core_t *c, const char *id)
{
    reclib_t *l = lib(c); lib_segs_t *t = lsd_segs(l, id); lib_rec_t *e = t ? NULL : lib_find_e(l, id);
    if (e && lib_on_sd(e)) lsd_segs_load(l, e);
    return t;
}
bool lib_segs_busy(pn_core_t *c, const char *id) { return !strcmp(lib(c)->seg_rd, id); }

/* ---------- rec_get ---------- */

static size_t jlen(const cJSON *o) { char *t = cJSON_PrintUnformatted(o); size_t n = t ? strlen(t) : 0; cJSON_free(t); return n; }
static void get_work(void *v)
{
    one_t *j = v; const pn_port_t *p = pn_port(j->l->c); marks_t m = { 0 };
    j->ran = true;
    j->r = w_read_segs(p, j->dir, j->want, !j->live, j->t);
    if (!j->r) j->r = w_marks(p, j->dir, &m, NULL);
    if (!j->r) {
        /* 整条应答不能超过一条控制消息的上限。段在前、标记在后，装不下的下一页再来 */
        cJSON *sa = cJSON_CreateArray(), *ma = cJSON_CreateArray(), *ro = pn_m_rec_enc(&j->rec); size_t len = jlen(ro); int ns = 0, nm = 0; bool more = false;
        cJSON_Delete(ro);
        for (int i = j->sf; i <= j->t->n; i++) {
            if (!j->t->s[i - 1].bytes) continue;
            cJSON *o = ns < 60 ? pn_m_segment_enc(&j->t->s[i - 1]) : NULL; size_t k = o ? jlen(o) + 1 : 0;
            if (!o || len + k > LIB_JSON_MAX) { cJSON_Delete(o); more = true; break; }
            cJSON_AddItemToArray(sa, o); len += k; ns++;
        }
        for (int i = j->mf; i < m.n; i++) {
            cJSON *o = nm < 40 ? pn_m_mark_enc(&m.m[i]) : NULL; size_t k = o ? jlen(o) + 1 : 0;
            if (!o || len + k > LIB_JSON_MAX) { cJSON_Delete(o); more = true; break; }
            cJSON_AddItemToArray(ma, o); len += k; nm++;
        }
        pn_r_rec_get_t *x = p->alloc(p->ctx, sizeof *x);
        if (x) { memset(x, 0, sizeof *x); x->rec = j->rec; x->segs = sa; x->marks = ma; x->more = more; j->rsp = pn_r_rec_get_enc(x); p->free(p->ctx, x); }
        else { cJSON_Delete(sa); cJSON_Delete(ma); j->r = PN_E_NOMEM; }
    }
    p->free(p->ctx, m.m);
}
static void get_done(void *v)
{
    one_t *j = v;
    if (one_ok(j) && !j->r) segs_keep(j->l, j->id, j->t);
    pn_rpc_finish(j->l->c, j->token, j->r, j->rsp);
    one_del(j);
}
int lsd_get(reclib_t *l, const lib_rec_t *e, uint32_t token, uint16_t sf, uint16_t mf)
{
    one_t *j = one_new(l, e, token);
    if (j) j->t = pn_new(l->c, sizeof *j->t);
    if (!j || !j->t) { if (j) one_del(j); return PN_E_NOMEM; }
    j->sf = sf; j->mf = mf;
    return one_go(j, get_work, get_done);
}

/* ---------- mark_put ---------- */

static void mark_work(void *v)
{
    one_t *j = v; const pn_port_t *p = pn_port(j->l->c); marks_t m; bool torn; char path[PN_S_URL];
    j->ran = true; m.m = NULL;
    j->r = w_dir(p, j->dir);
    if (!j->r) j->r = w_marks(p, j->dir, &m, &torn);
    if (!j->r) {
        j->added = !mark_find(&m, j->mark.ms, j->mark.kind);
        if (j->added && m.n >= MARKS_MAX) j->r = PN_E_NOSPACE;
        else { PN_FMT(path, "%s/marks.jsonl", j->dir); j->step = FS_OP_WRITE; j->r = w_append(p, path, pn_m_mark_enc(&j->mark), torn); }
    }
    p->free(p->ctx, m.m);
}
static void mark_done(void *v)
{
    one_t *j = v; reclib_t *l = j->l; lib_rec_t *e = one_ok(j) ? lib_find_e(l, j->id) : NULL;
    if (e && !j->r && j->added) { if (j->mark.kind == PNE_MARK_KIND_NOTE) e->r.notes++; else if (j->mark.kind == PNE_MARK_KIND_MARK) e->r.marks++; lib_changed(l, e, LC_REV | LC_SAVE | LC_META); }
    pn_rpc_finish(l->c, j->token, j->r, NULL);
    one_del(j);
}
int lsd_mark(reclib_t *l, const lib_rec_t *e, uint32_t token, const pn_m_mark_t *m)
{
    one_t *j = one_new(l, e, token);
    if (!j) return PN_E_NOMEM;
    j->mark = *m;
    return one_go(j, mark_work, mark_done);
}

/* ---------- 全文 ---------- */

static void tput_work(void *v)
{
    one_t *j = v; const pn_port_t *p = pn_port(j->l->c); char path[PN_S_URL]; const lib_text_t *t = j->tx;
    cJSON *o = cJSON_CreateObject(); cJSON_AddNumberToObject(o, "rev", t->rev); cJSON_AddNumberToObject(o, "page", t->page); cJSON_AddNumberToObject(o, "pages", t->pages);
    cJSON *a = cJSON_AddArrayToObject(o, "items");
    for (int i = 0; i < t->n; i++) cJSON_AddItemToArray(a, pn_m_utt_enc(&t->u[i]));
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    PN_FMT(path, "%s/text_%03u.json", j->dir, t->page);
    j->ran = true; j->step = FS_OP_WRITE;
    j->r = s ? w_dir(p, j->dir) : PN_E_NOMEM;
    if (!j->r) j->r = w_put1(p, path, s);
    cJSON_free(s);
}
static void tput_done(void *v) { one_t *j = v; one_ok(j); pn_rpc_finish(j->l->c, j->token, j->r == PN_E_NOTFOUND ? PN_OK : j->r, NULL); one_del(j); }      /* 目录没了就没处存，看的时候再向手机要 */
int lsd_text_put(reclib_t *l, const lib_rec_t *e, uint32_t token, const lib_text_t *t)
{
    one_t *j = one_new(l, e, token);
    if (j) j->tx = pn_new(l->c, sizeof *t);
    if (!j || !j->tx) { if (j) one_del(j); return PN_E_NOMEM; }
    *j->tx = *t;
    return one_go(j, tput_work, tput_done);
}
static void tget_work(void *v)
{
    one_t *j = v; const pn_port_t *p = pn_port(j->l->c); char path[PN_S_URL]; const cJSON *x; lib_text_t *t = j->tx;
    PN_FMT(path, "%s/text_%03u.json", j->dir, j->page);
    j->ran = true;
    cJSON *o = w_get1(p, path, &j->r);
    if (!o) return;
    t->rev = (uint32_t)pn_jn(o, "rev", 0); t->page = j->page; t->pages = (uint16_t)pn_jn(o, "pages", 0);
    cJSON_ArrayForEach(x, cJSON_GetObjectItemCaseSensitive(o, "items")) if (t->n < LIB_TEXT_ROWS && !pn_m_utt_dec(x, &t->u[t->n])) t->n++;
    cJSON_Delete(o);
    if (t->rev < j->mark.ms) j->r = PN_E_NOTFOUND;     /* mark.ms 借来放「要哪一版」：重新整理过，盘上的是旧的 */
}
static void tget_done(void *v)
{
    one_t *j = v; bool ok;
    if (j->r == PN_E_CRC) { ok = j->gen == j->l->gen; } else ok = one_ok(j);    /* 这一页坏了不代表盘坏了，向手机再要一份就是 */
    if (ok) { if (j->r) lpg_text_miss(j->l, j->id, j->page); else lpg_text_got(j->l, j->id, j->tx); }
    one_del(j);
}
int lsd_text_get(reclib_t *l, const lib_rec_t *e, uint16_t page)
{
    one_t *j = one_new(l, e, 0);
    if (j) j->tx = pn_new(l->c, sizeof *j->tx);
    if (!j || !j->tx) { if (j) one_del(j); return PN_E_NOMEM; }
    j->page = page; j->mark.ms = e->mrev;
    return one_go(j, tget_work, tget_done);
}

/* ---------- 更早的三句话 ---------- */

static void sum_work(void *v)
{
    one_t *j = v; char path[PN_S_URL]; PN_FMT(path, "%s/sum.json", j->dir);
    j->ran = true;
    cJSON *o = w_get1(pn_port(j->l->c), path, &j->r);
    if (o && !lib_sum_dec(o, j->sum)) j->r = PN_E_CRC;
    cJSON_Delete(o);
}
static void sum_done(void *v)
{
    one_t *j = v; reclib_t *l = j->l; lib_rec_t *e;
    if (j->gen == l->gen) {
        l->sum_rd[0] = 0;
        if (j->r != PN_E_CRC) one_ok(j);
        if ((e = lib_find_e(l, j->id)) != NULL) {
            if (!j->r && !strcmp(j->sum->id, j->id)) { if (!lib_sum_e(l, j->id)) { lib_sum_t *s = lib_sum_slot(l, e, true); *s = *j->sum; s->used = pn_now(l->c); } }
            else if (j->ran) PN_COPY(l->sum_no, j->id);                         /* 记住没有，免得每画一次就去盘上找一次 */
            pn_bus(l->c, PN_BUS_REC_CHANGED, 0, j->id);
            pn_touch_page(l->c, PN_PG_RECORD);
        }
    }
    one_del(j);
}
int lsd_sum_get(reclib_t *l, const lib_rec_t *e)
{
    if (l->sum_rd[0]) return PN_E_AGAIN;               /* 一次读一份；读完会重画，那时再来要下一份 */
    one_t *j = one_new(l, e, 0);
    if (j) j->sum = pn_new(l->c, sizeof *j->sum);
    if (!j || !j->sum) { if (j) one_del(j); return PN_E_NOMEM; }
    int r = one_go(j, sum_work, sum_done);
    if (!r) PN_COPY(l->sum_rd, e->r.id);
    return r;
}

/* ==================== 善后队列 ==================== */

typedef struct { reclib_t *l; uint32_t gen; uint16_t flag, chg; bool ran, twice; int r; fs_step_t step; char id[PN_S_ID], from[PN_S_URL], to[PN_S_URL]; char *txt; pn_m_rec_t rec; } jan_t;

typedef struct { int n; char (*name)[16]; } segs_ls_t;
static int segs_ls_cb(void *u, const char *name, const pn_stat_t *st) { segs_ls_t *v = u; if (!st->dir && !strncmp(name, "seg_", 4) && strlen(name) < 16 && v->n < LIB_SEGS + 8) PN_COPY(v->name[v->n++], name); return 0; }
typedef struct { const char *id; int n; char name[4][PN_S_NAME]; } names_t;
static int names_cb(void *u, const char *name, const pn_stat_t *st) { names_t *v = u; const char *m = strchr(name, '_'); if (st->dir && m && !strcmp(m + 1, v->id) && v->n < 4) PN_COPY(v->name[v->n++], name); return 0; }
/* 一场录音在盘上的所有名字一口气删掉。挪进、挪出回收站时断电，两边会都有它、指着同一个目录：只删一边，
 * 另一边就指着已经腾出来、以后归别人用的地方，再去删它会伤到别的录音 */
static int w_purge(const pn_port_t *p, const char *id)
{
    names_t v = { .id = id }; char d[PN_S_URL]; int r = p->fs->list(p->ctx, PN_VOL_SD, "trash", names_cb, &v);
    if (r && r != PN_E_NOTFOUND) return r;
    r = pn_rec_dir(d, id) ? p->fs->rmtree(p->ctx, PN_VOL_SD, d) : PN_OK;
    for (int i = 0; i < v.n && (!r || r == PN_E_NOTFOUND); i++) { PN_FMT(d, "trash/%s", v.name[i]); r = p->fs->rmtree(p->ctx, PN_VOL_SD, d); }
    return r == PN_E_NOTFOUND ? PN_OK : r;
}
static int w_drop_audio(const pn_port_t *p, const char *dir)
{
    segs_ls_t v = { 0, p->alloc(p->ctx, (LIB_SEGS + 8) * 16) }; char path[PN_S_URL];
    if (!v.name) return PN_E_NOMEM;
    int r = p->fs->list(p->ctx, PN_VOL_SD, dir, segs_ls_cb, &v);               /* 先记名字再删：边列边删会漏 */
    for (int i = 0; !r && i < v.n; i++) { PN_FMT(path, "%s/%s", dir, v.name[i]); r = p->fs->unlink_(p->ctx, PN_VOL_SD, path); if (r == PN_E_NOTFOUND) r = PN_OK; }
    p->free(p->ctx, v.name);
    return r;
}
static int w_move(const pn_port_t *p, const char *from, const char *to)
{
    char up[PN_S_URL]; PN_COPY(up, to); char *s = strrchr(up, '/'); if (s) *s = 0;
    int r = p->fs->mkdirs(p->ctx, PN_VOL_SD, up);
    if (!r) r = p->fs->rename_(p->ctx, PN_VOL_SD, from, to);
    return r == PN_E_EXIST ? PN_OK : r;                /* 上次改名改到一半断电，两边都有：它们指着同一块地方，删哪边都会坏另一边，当挪好了 */
}
static void jan_work(void *v)
{
    jan_t *j = v; const pn_port_t *p = pn_port(j->l->c); char path[PN_S_URL];
    j->ran = true; j->step = FS_OP_DEL;
    switch (j->flag) {
    case LF_PURGE: {                                   /* 断在「挪进回收站」前后都有可能：两个地方都删 */
        if (j->twice) { j->r = w_purge(p, j->id); break; }
        int a = p->fs->rmtree(p->ctx, PN_VOL_SD, j->from), b = p->fs->rmtree(p->ctx, PN_VOL_SD, j->to);
        j->r = a && a != PN_E_NOTFOUND ? a : b == PN_E_NOTFOUND ? PN_OK : b; break; }
    case LF_NOAUDIO: j->r = w_drop_audio(p, j->from); break;
    case LF_TRASH: case LF_UNTRASH: j->step = FS_OP_RENAME; j->r = w_move(p, j->from, j->to); break;
    case LF_SUM: j->step = FS_OP_WRITE; PN_FMT(path, "%s/sum.json", j->from); j->r = j->txt ? w_dir(p, j->from) : PN_E_NOMEM; if (!j->r) j->r = w_put1(p, path, j->txt); break;
    default: j->step = FS_OP_WRITE; j->r = w_dir(p, j->from); if (!j->r) j->r = w_meta_put(p, j->from, &j->rec); break;
    }
}
static void jan_fire(pn_core_t *c, void *a) { (void)c; lsd_kick(a); }
static void jan_later(reclib_t *l, uint32_t ms) { if (!l->jan.t.on || l->jan.t.at > pn_now(l->c) + ms) pn_timer_start(l->c, &l->jan.t, ms, jan_fire, l); }      /* 已经约了更早的就不动 */
static void jan_done(void *v)
{
    jan_t *j = v; reclib_t *l = j->l; pn_core_t *c = l->c;
    l->jan.busy = false;
    if (j->ran && j->r) fsm_fault(c, j->r, j->step);
    if (j->gen == l->gen) {
        lib_rec_t *e = lib_find_e(l, j->id); bool ok = j->ran && (!j->r || j->r == PN_E_NOTFOUND);     /* 目录已经不在了 = 没什么可做的 */
        if (!ok) { jan_later(l, 5000u << PN_MIN(l->jan.fails, 6)); if (l->jan.fails < 255) l->jan.fails++; }
        else {
            l->jan.fails = 0;
            if (e) {
                if (j->flag == LF_PURGE) { if (e->flags & LF_PURGE) lib_drop(l, e); }
                else {
                    bool same = j->flag != LF_META && j->flag != LF_SUM ? true : e->chg == j->chg;      /* 写的时候又改了：再写一遍 */
                    if (same) e->flags &= (uint16_t)~j->flag;
                    if (j->flag == LF_UNTRASH && !e->del) e->exp = 0;           /* 挪的时候又被删了的，exp 已经是新的到期时间 */
                    l->sh[(int)(e - l->e) / LIB_SHARD].dirty = true; lib_save_soon(l, LIB_SAVE_MS);
                }
            }
            lsd_kick(l);
        }
    }
    cJSON_free(j->txt);
    pn_del(c, j);
}

bool lsd_doing(const reclib_t *l, const char *id, uint16_t flag) { return l->jan.busy && l->jan.flag == flag && !strcmp(l->jan.id, id); }
static bool meta_due(reclib_t *l) { return l->jan.meta_at && pn_now(l->c) >= l->jan.meta_at; }
/* 下一件：先腾地方的，再挪目录，最后补写 */
static lib_rec_t *jan_next(reclib_t *l, uint16_t *flag, bool *wait_save)
{
    static const uint16_t SEQ[] = { LF_PURGE, LF_NOAUDIO, LF_TRASH, LF_UNTRASH, LF_SUM, LF_META };
    size_t best = PN_ARRAY_LEN(SEQ); lib_rec_t *pick = NULL; bool due = meta_due(l);
    for (int i = 0; i < PN_MAX_RECS && best; i++) {
        lib_rec_t *e = &l->e[i]; uint16_t f = e->flags & LF_OWED;
        if (!e->r.id[0] || !f || e->r.state == PNE_REC_STATE_RECORDING || lib_rec_now(l, e->r.id)) continue;
        if (!due) f &= (uint16_t)~LF_META;
        if (f & LF_PURGE) f = LF_PURGE;                /* 反正要删，别的不用办了 */
        if ((f & (LF_PURGE | LF_NOAUDIO)) && !lib_saved(l, e)) { *wait_save = true; f &= (uint16_t)~(LF_PURGE | LF_NOAUDIO); }        /* 删不回来的：标志先落了片内再动手 */
        for (size_t k = 0; k < best; k++) if (f & SEQ[k]) { best = k; pick = e; }
    }
    if (pick) *flag = SEQ[best];
    return pick;
}
void lsd_kick(reclib_t *l)
{
    pn_core_t *c = l->c; uint16_t flag = 0; bool wait_save = false;
    if (l->jan.busy || l->off || l->wiping || l->scan.on || l->batch) return;
    if (!fsm_ok(c)) return;                            /* 没有盘、坏了、电脑用着：好了会有 PN_BUS_FS */
    if (fsm_in_use(c)) { if (lib_owed(c, LF_OWED)) jan_later(l, 5000); return; }
    lib_rec_t *e = jan_next(l, &flag, &wait_save);
    if (!e) {
        if (wait_save) { pn_timer_stop(c, &l->t_save); lib_save_soon(l, 1); return; }                  /* 写完会再叫 */
        if (l->jan.meta_at && !meta_due(l)) jan_later(l, (uint32_t)(l->jan.meta_at - pn_now(c)));
        else l->jan.meta_at = 0;
        fsm_lib_idle(c);
        return;
    }
    jan_t *j = pn_new(c, sizeof *j);
    if (!j) { jan_later(l, 1000); return; }
    j->l = l; j->gen = l->gen; j->flag = flag; j->chg = e->chg; j->twice = e->flags & LF_TWICE; PN_COPY(j->id, e->r.id); j->rec = e->r;
    switch (flag) {
    case LF_PURGE: pn_rec_dir(j->from, j->id); lib_trash_dir(j->to, e); break;
    case LF_TRASH: pn_rec_dir(j->from, j->id); lib_trash_dir(j->to, e); break;
    case LF_UNTRASH: lib_path(j->from, e); pn_rec_dir(j->to, j->id); break;
    case LF_SUM: { lib_path(j->from, e); lib_sum_t *s = lib_sum_e(l, j->id); cJSON *o = s ? lib_sum_enc(s) : NULL; j->txt = o ? cJSON_PrintUnformatted(o) : NULL; cJSON_Delete(o);
        if (!s) { e->flags &= (uint16_t)~LF_SUM; pn_del(c, j); jan_later(l, 1); return; }               /* 片内的那份没了，没什么可写 */
        break; }
    default: lib_path(j->from, e); break;
    }
    l->jan.busy = true; l->jan.flag = flag; PN_COPY(l->jan.id, j->id);
    if (pn_sd_job(c, jan_work, jan_done, j)) { l->jan.busy = false; cJSON_free(j->txt); pn_del(c, j); jan_later(l, 1000); }
}

/* ==================== 扫盘：索引和盘上对一遍 ==================== */

typedef struct { char id[PN_S_ID]; int64_t mt, del; bool known; } found_t;       /* known：索引里有它，只是要重读一遍 */
typedef struct { uint16_t slot; char id[PN_S_ID]; bool need, twice; uint8_t hit; int64_t del; } known_t;
typedef struct scan {
    reclib_t *l; uint32_t gen; bool ran; int r; int64_t t0;
    int nm; char mon[MONTHS][8];
    int nf, nk, nt; found_t f[SCAN_MAX]; known_t k[PN_MAX_RECS]; uint16_t todo[SCAN_MAX];
} scan_t;

static bool digits(const char *s, size_t n) { for (size_t i = 0; i < n; i++) if (s[i] < '0' || s[i] > '9') return false; return true; }
static int mon_cb(void *u, const char *name, const pn_stat_t *st) { scan_t *s = u; if (st->dir && strlen(name) == 6 && digits(name, 6) && s->nm < MONTHS) PN_COPY(s->mon[s->nm++], name); return 0; }
static int rec_cb(void *u, const char *name, const pn_stat_t *st)
{
    scan_t *s = u; char d[PN_S_URL];
    if (!st->dir || s->nf >= SCAN_MAX || strlen(name) >= PN_S_ID || !pn_rec_dir(d, name) || strncmp(d + 4, s->mon[s->nm], 6)) return 0;       /* 放错月份的不认 */
    found_t *f = &s->f[s->nf++]; PN_COPY(f->id, name); f->mt = st->mtime; f->del = 0; f->known = false;
    return 0;
}
static int trash_cb(void *u, const char *name, const pn_stat_t *st)
{
    scan_t *s = u; const char *m = strchr(name, '_'); char d[PN_S_URL];
    if (!st->dir || !m || m == name || m - name > 12 || !digits(name, (size_t)(m - name)) || s->nf >= SCAN_MAX || strlen(m + 1) >= PN_S_ID || !pn_rec_dir(d, m + 1)) return 0;
    found_t *f = &s->f[s->nf++]; PN_COPY(f->id, m + 1); f->mt = st->mtime; f->known = false; f->del = strtoll(name, NULL, 10); if (!f->del) f->del = 1;
    return 0;
}
/* 新的在前。同一场有两个名字时 rec/ 里的在前：说不清是删是留的，先当留着 */
static int newer_first(const void *a, const void *b) { const found_t *x = a, *y = b; int r = strcmp(y->id, x->id); return r ? r : (x->del > y->del) - (x->del < y->del); }
static void scan_work(void *v)
{
    scan_t *s = v; const pn_port_t *p = pn_port(s->l->c); char d[PN_S_URL];
    s->ran = true;
    int r = p->fs->list(p->ctx, PN_VOL_SD, "rec", mon_cb, s), n = s->nm;
    if (r == PN_E_NOTFOUND) r = PN_OK;
    for (int i = 0; !r && i < n; i++) { s->nm = i; PN_FMT(d, "rec/%s", s->mon[i]); r = p->fs->list(p->ctx, PN_VOL_SD, d, rec_cb, s); }
    if (!r) { r = p->fs->list(p->ctx, PN_VOL_SD, "trash", trash_cb, s); if (r == PN_E_NOTFOUND) r = PN_OK; }
    s->r = r;
    if (r) return;
    qsort(s->f, (size_t)s->nf, sizeof s->f[0], newer_first);                    /* 索引装不下时先补新的 */
    for (int i = 0; i < s->nf; i++) {
        int k = 0; while (k < s->nk && strcmp(s->k[k].id, s->f[i].id)) k++;
        if (k < s->nk) { s->k[k].twice = s->k[k].hit != 0; if (s->k[k].hit != 1) { s->k[k].hit = s->f[i].del ? 2 : 1; s->k[k].del = s->f[i].del; } if (!s->k[k].need) continue; s->f[i].known = true; }
        s->todo[s->nt++] = (uint16_t)i;
    }
}

/* 把索引里现在有哪些录音抄下来带给录音盘线程去比 */
static scan_t *scan_new(reclib_t *l, bool orphans)
{
    scan_t *s = pn_new(l->c, sizeof *s);
    if (!s) return NULL;
    s->l = l; s->gen = l->gen; s->t0 = pn_now(l->c);
    for (int i = 0; i < PN_MAX_RECS; i++) {
        const lib_rec_t *e = &l->e[i];
        if (!e->r.id[0] || !lib_on_sd(e)) continue;
        known_t *k = &s->k[s->nk++]; k->slot = (uint16_t)i; PN_COPY(k->id, e->r.id);
        k->need = !orphans && !e->born && e->r.state == PNE_REC_STATE_RECORDING;              /* 停没停、录了多长，索引没来得及记：听盘上的 */
    }
    return s;
}

static void scan_next(reclib_t *l);
static void scan_fire(pn_core_t *c, void *a) { (void)c; scan_next(a); }
/* 过了一阵还停在「录音中」的旧记录：rec 没能恢复它。当它断过电，别让它永远卡着 */
static void stale_fire(pn_core_t *c, void *a)
{
    reclib_t *l = a;
    for (int i = 0; i < PN_MAX_RECS; i++) {
        lib_rec_t *e = &l->e[i];
        if (!e->r.id[0] || e->del || e->r.state != PNE_REC_STATE_RECORDING || lib_rec_now(l, e->r.id)) continue;
        e->r.state = PNE_REC_STATE_SAVED; e->r.end = PNE_REC_END_POWER_LOSS; e->r.recovered = true; e->r.has |= PN_M_REC_HAS_END | PN_M_REC_HAS_RECOVERED;
        PN_LOGW(c, "%s 没收好，当断电处理", e->r.id);
        lib_changed(l, e, LC_REV | LC_SAVE | LC_META); lib_push_evt(l, e, e->r.state);
    }
}
static void up_fire(pn_core_t *c, void *a) { (void)a; lib_disk_up(c); }
static void scan_end(reclib_t *l, bool ok)
{
    pn_core_t *c = l->c;
    pn_del(c, l->scan.s); l->scan.s = NULL; l->scan.on = false;
    if (ok) l->scan.fails = 0;
    else if (!l->off && l->scan.fails < 3) { l->scan.fails++; pn_timer_start(c, &l->scan.t, 60000, up_fire, l); }      /* 读到一半出错：过一分钟再来，三次还不行等明天校准 */
    pn_bus(c, PN_BUS_REC_CHANGED, 0, "");
    pn_touch_page(c, PN_PG_RECORDS); pn_touch_page(c, PN_PG_RECORD);
    if (ok && !l->scan.t_stale.on) pn_timer_start(c, &l->scan.t_stale, LIB_STALE_MS, stale_fire, l);
    if (l->scan.again) { l->scan.again = false; lib_disk_up(c); return; }
    lsd_kick(l);
}

/* 列完了：把对不上的改过来 */
static void scan_apply(reclib_t *l, scan_t *s)
{
    pn_core_t *c = l->c; int64_t now = pn_epoch(c) / 1000;
    lib_batch(l, true);
    for (int i = 0; i < s->nk; i++) {
        known_t *k = &s->k[i]; lib_rec_t *e = &l->e[k->slot];
        if (strcmp(e->r.id, k->id) || lib_rec_now(l, k->id) || e->r.state == PNE_REC_STATE_RECORDING || (e->born && e->born >= s->t0)) continue;       /* 列目录以后才建的，没列到不算没有 */
        if (k->twice != !!(e->flags & LF_TWICE)) { e->flags ^= LF_TWICE; lib_changed(l, e, LC_SAVE); }
        if (k->hit == 1 && e->del) { if (!(e->flags & (LF_TRASH | LF_PURGE))) { e->flags |= LF_TRASH; lib_changed(l, e, LC_SAVE); } }                  /* 索引说删了，目录还在原地：重新挪。两边说法不一时，删赢 */
        else if (k->hit == 1) { if (e->flags & LF_UNTRASH) { e->flags &= (uint16_t)~LF_UNTRASH; e->exp = 0; lib_changed(l, e, LC_SAVE); } }
        else if (k->hit == 2 && e->flags & LF_UNTRASH) { if (e->exp != k->del) { e->exp = k->del; lib_changed(l, e, LC_SAVE); } }       /* 还原还没做完。目录名以盘上的为准：还原以后又删过一次、没来得及记就断电的，名字已经变了 */
        else if (k->hit == 2 && !e->del) { e->del = k->del; e->exp = k->del >= PN_EPOCH_MIN / 1000 ? k->del + LIB_TRASH_S : now ? now + LIB_TRASH_S : 0; e->flags &= (uint16_t)~LF_TRASH; lib_order(l, e); lib_changed(l, e, LC_REV | LC_SAVE); }
        else if (k->hit == 2) { if (e->del != k->del || (e->flags & LF_TRASH)) { e->del = k->del; e->flags &= (uint16_t)~LF_TRASH; lib_order(l, e); lib_changed(l, e, LC_SAVE); } }
        else if (e->del) lib_drop(l, e);               /* 回收站里的目录没了，没什么可还原的 */
        else {                                         /* 目录没了：三句话还在片内，声音没了要说出来。欠着的事也不用办了 */
            bool had = lib_has_audio(e), owed = e->flags & LF_OWED;
            e->flags &= (uint16_t)~LF_OWED;
            if (had) e->r.audio = lib_phone_has(e) ? PNE_AUDIO_WHERE_PHONE : PNE_AUDIO_WHERE_NONE;
            if (had || owed) lib_changed(l, e, had ? LC_REV | LC_SAVE : LC_SAVE);
        }
    }
    lib_batch(l, false);
}

/* 索引满了以后被挤掉的旧记录：屏上看不到，按索引算的清理也找不到它，录音盘会被它们慢慢占满。
 * 空间不够时才动，而且只动两种：最近删除里的；每一段手机都确认过的。说不清手机有没有的，留着 */
static int w_evicted(const pn_port_t *p, const char *dir, const found_t *f, pn_m_rec_t *m)
{
    char live[PN_S_URL]; pn_stat_t st;
    if (f->del && pn_rec_dir(live, f->id) && !p->fs->stat_(p->ctx, PN_VOL_SD, live, &st)) return PN_OK;         /* 两边都有它（挪到一半断过电）：按 rec/ 里那份算，轮到它时一起删 */
    int r = f->del ? PN_OK : w_meta_get(p, dir, f->id, m);
    if (r == PN_E_IO || r == PN_E_TIMEOUT) return r;
    if (!f->del && (r || m->state == PNE_REC_STATE_RECORDING || !m->segs || m->acked < m->segs)) return PN_OK;
    return w_purge(p, f->id);
}

typedef struct { reclib_t *l; uint32_t gen; int n, tz; bool ran; struct { found_t f; int r; bool sum, out; pn_m_rec_t m; lib_sum_t s; } it[SCAN_BATCH]; } rd_t;       /* out：索引放不下它 */
static void rd_work(void *v)
{
    rd_t *j = v; const pn_port_t *p = pn_port(j->l->c); char d[PN_S_URL], path[PN_S_URL];
    j->ran = true;
    for (int i = 0; i < j->n; i++) {
        const found_t *f = &j->it[i].f; pn_m_rec_t *m = &j->it[i].m;
        if (f->del) PN_FMT(d, "trash/%lld_%s", (long long)f->del, f->id); else pn_rec_dir(d, f->id);
        if (j->it[i].out) { j->it[i].r = w_evicted(p, d, f, m); continue; }
        int r = w_meta_get(p, d, f->id, m);
        if (r == PN_E_NOTFOUND || r == PN_E_CRC) {     /* 两份都坏：有封好的段就拼一份 */
            dir_t *x = p->alloc(p->ctx, sizeof *x); lib_segs_t *t = p->alloc(p->ctx, sizeof *t);
            if (x && t) {
                memset(x, 0, sizeof *x); memset(t, 0, sizeof *t);
                if (!p->fs->list(p->ctx, PN_VOL_SD, d, dir_cb, x) && x->segs && !w_read_segs(p, d, x->segs, true, t)) { guess(f->id, j->tz, t, m); r = w_meta_put(p, d, m); if (r == PN_E_NOSPACE) r = PN_OK; }
            }
            p->free(p->ctx, x); p->free(p->ctx, t);
        }
        j->it[i].r = r;
        if (r) continue;
        PN_FMT(path, "%s/sum.json", d);
        cJSON *o = w_get1(p, path, &r);
        j->it[i].sum = o && lib_sum_dec(o, &j->it[i].s) && !strcmp(j->it[i].s.id, f->id);
        cJSON_Delete(o);
    }
}
static bool no_room(const reclib_t *l) { return l->n + l->n_tr >= PN_MAX_RECS - LIB_SPARE; }
static void rd_take(reclib_t *l, const found_t *f, const pn_m_rec_t *m, const lib_sum_t *s)
{
    pn_core_t *c = l->c; lib_rec_t *e = lib_find_e(l, f->id);
    if (e && (lib_rec_now(l, f->id) || e->born)) return;                        /* 这次开机里录的，内存里的更准 */
    if (e && !f->known && !(e->flags & LF_TWICE)) { e->flags |= LF_TWICE; lib_changed(l, e, LC_SAVE); }        /* 刚从另一个名字收进来的 */
    if (e) {
        pn_m_rec_t *r = &e->r; bool was = r->state == PNE_REC_STATE_RECORDING;
        /* 怎么录的听盘上的，录完以后的事（标题、状态、确认）看谁的版本新 */
        r->dur_ms = m->dur_ms; r->end = m->end; r->recovered = m->recovered; r->segs = PN_MAX(r->segs, m->segs); r->bytes = PN_MAX(r->bytes, m->bytes); r->marks = m->marks; r->notes = m->notes;
        r->has |= m->has & (PN_M_REC_HAS_END | PN_M_REC_HAS_RECOVERED);
        if (r->start < PN_EPOCH_MIN / 1000) { r->start = m->start; r->clock = m->clock; }
        if (was && m->state != PNE_REC_STATE_RECORDING && m->state <= PNE_REC_STATE_FAILED) r->state = m->state;
        if (!(e->flags & LF_RENAMED) && m->title[0]) PN_COPY(r->title, m->title);
        lib_order(l, e); lib_changed(l, e, LC_SAVE);
        if (was && r->state != PNE_REC_STATE_RECORDING) lib_push_evt(l, e, r->state);                   /* 上次停了，还没来得及告诉手机就关了机 */
        return;
    }
    if (no_room(l)) return;                            /* 装不下：盘上的还在，连电脑能看到 */
    e = lib_slot(l, f->id);
    if (!e) return;
    e->r = *m; e->born = 0; e->del = f->del; e->exp = f->del >= PN_EPOCH_MIN / 1000 ? f->del + LIB_TRASH_S : 0;
    if (e->r.state > PNE_REC_STATE_FAILED) e->r.state = PNE_REC_STATE_SAVED;
    e->r.kind = PNE_REC_KIND_MEETING;
    if (!(m->has & PN_M_REC_HAS_AUDIO)) e->r.audio = PNE_AUDIO_WHERE_CLIP;
    if (m->segs && m->acked >= m->segs) for (int i = 0; i < PN_MIN((int)m->segs, LIB_SEGS); i++) e->ack[i / 64] |= 1ULL << (i % 64);      /* 只确认过一部分的不知道是哪几段，让手机重新确认 */
    if (s) {
        e->mrev = s->rev; e->pages = s->s.pages; e->n_utt = s->s.n_utt;
        if (!lib_sum_e(l, f->id)) { int used = 0; for (int i = 0; i < LIB_SUMS; i++) used += l->sum[i].id[0] != 0; if (used < LIB_SUMS) { lib_sum_t *x = lib_sum_slot(l, e, false); *x = *s; x->used = pn_now(c); lib_sum_dirty(l, x); } }
        if (s->s.n_lines && !e->r.line[0]) PN_COPY(e->r.line, s->s.lines[0]);
    }
    lib_order(l, e); lib_changed(l, e, LC_SAVE);
}
static void rd_done(void *v)
{
    rd_t *j = v; reclib_t *l = j->l; pn_core_t *c = l->c;
    if (j->gen == l->gen && l->scan.on) {
        l->scan.busy = false; int bad = 0;
        lib_batch(l, true);
        for (int i = 0; j->ran && i < j->n; i++) {
            if (!j->it[i].r) { if (!j->it[i].out) rd_take(l, &j->it[i].f, &j->it[i].m, j->it[i].sum ? &j->it[i].s : NULL); }
            else if (j->it[i].r == PN_E_IO || j->it[i].r == PN_E_TIMEOUT) bad = j->it[i].r;
        }
        lib_batch(l, false);
        if (bad) fsm_fault(c, bad, FS_OP_READ);
        if (!j->ran) scan_end(l, false); else scan_next(l);
    }
    pn_del(c, j);
}
/* 读下一批元数据。录音、传文件时让路 */
static void scan_next(reclib_t *l)
{
    pn_core_t *c = l->c; scan_t *s = l->scan.s;
    if (!l->scan.on || l->scan.busy || !s) return;
    bool out = no_room(l);
    if (out && !fsm_tight(c)) while (l->scan.i < s->nt && !s->f[s->todo[l->scan.i]].known) l->scan.i++;           /* 放不下、又不缺地方：不用去读 */
    if (l->scan.i >= s->nt || l->off) { scan_end(l, !l->off); return; }
    if (fsm_in_use(c)) { pn_timer_start(c, &l->scan.t, 5000, scan_fire, l); return; }
    rd_t *j = pn_new(c, sizeof *j); int r = PN_E_NOMEM;
    if (j) {
        j->l = l; j->gen = l->gen; j->tz = pn_tz(c);
        for (int i = l->scan.i; i < s->nt && j->n < SCAN_BATCH; i++, j->n++) { j->it[j->n].f = s->f[s->todo[i]]; j->it[j->n].out = out && !j->it[j->n].f.known; }
        r = pn_sd_job(c, rd_work, rd_done, j);
        if (!r) { l->scan.i += j->n; l->scan.busy = true; return; }
        pn_del(c, j);
    }
    if (r == PN_E_AGAIN || r == PN_E_NOMEM) pn_timer_start(c, &l->scan.t, 1000, scan_fire, l); else scan_end(l, false);
}
static void scan_done(void *v)
{
    scan_t *s = v; reclib_t *l = s->l; pn_core_t *c = l->c;
    if (s->gen != l->gen) { pn_del(c, s); return; }
    l->scan.busy = false; l->scan.s = s; l->scan.i = 0;
    if (!s->ran || s->r) { if (s->r) fsm_fault(c, s->r, FS_OP_READ); scan_end(l, false); return; }
    scan_apply(l, s);
    if (s->nt) PN_LOGI(c, "录音盘上 %d 场，%d 场要读元数据", s->nf, s->nt);
    scan_next(l);
}
void lib_disk_up(pn_core_t *c)
{
    reclib_t *l = lib(c);
    if (l->off || l->wiping) return;
    if (l->scan.on) { l->scan.again = true; return; }
    scan_t *s = scan_new(l, false); int r = s ? pn_sd_job(c, scan_work, scan_done, s) : PN_E_NOMEM;
    if (r) { pn_del(c, s); if (r == PN_E_AGAIN || r == PN_E_NOMEM) pn_timer_start(c, &l->scan.t, 2000, up_fire, l); return; }      /* 别的原因 = 盘用不了，好了 fsman 会再叫 */
    l->scan.on = l->scan.busy = true;
    fsm_dirs(c);
}
void *lib_orphans_new(pn_core_t *c) { return scan_new(lib(c), true); }
void w_orphans(void *o) { scan_work(o); }
int lib_orphans_take(pn_core_t *c, void *o, char (**ids)[PN_S_ID], int n)
{
    scan_t *s = o; int r = !s->ran ? PN_E_IO : s->r, more = 0;
    for (int i = 0; !r && i < s->nt; i++) more += !s->f[s->todo[i]].del;
    if (more) {
        char (*v)[PN_S_ID] = pn_new(c, (size_t)(n + more) * PN_S_ID);
        if (!v) r = PN_E_NOMEM;
        else {
            if (n) memcpy(v, *ids, (size_t)n * PN_S_ID);
            for (int i = 0; i < s->nt; i++) if (!s->f[s->todo[i]].del) PN_COPY(v[n++], s->f[s->todo[i]].id);
            pn_del(c, *ids); *ids = v;
        }
    }
    pn_del(c, s);
    return r ? r : n;
}
void lib_disk_free(pn_core_t *c) { lsd_kick(lib(c)); }

/* ==================== 总线 ==================== */

void lsd_bus(reclib_t *l, const pn_bus_t *b)
{
    if (b->id == PN_BUS_FS || b->id == PN_BUS_SETTINGS) lsd_kick(l);
    else if (b->id == PN_BUS_REC && !b->n) jan_later(l, 1000);                  /* 等 rec 把文件都关好 */
}

void lsd_wipe(reclib_t *l)
{
    pn_del(l->c, l->scan.s);                           /* 列目录的那件还没回来时这里是空的，它回来自己释放；读元数据的不用它 */
    l->scan.s = NULL; l->scan.on = l->scan.busy = l->scan.again = false;
    /* jan.busy 不清：那件活还在录音盘线程里，回来时自己清 */
}
