/*
 * pn_reclib.c —— 记录的索引。最多 500 条，全放内存，片内闪存存一份，开机不用等录音盘就能看。
 *
 * 存在哪：
 *   lib/iNN.json   20 条一个文件，共 25 个。一条一个文件的话 LittleFS 每个至少占 4 KB，500 条就把分区占满了；
 *                  放成一个大文件又有几百 KB，改一个字要全写一遍。
 *   lib/sNN.json   最近 100 场的三句话和待办，10 场一个文件。更早的从录音盘读。
 * 写盘时核心线程只把那 20 条拷出来，编成 JSON 和写文件都在 DATA 线程。
 *
 * 录音盘上的活（目录、元数据、段表、全文）在 pn_reclib_sd.c；这里只改内存里的记录，欠着的事记成 LF_xxx 标志。
 */
#define PN_TAG "reclib"
#include "pn_reclib_i.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#define KEY_NOW (1LL << 40)                            /* 没对过时、这次开机里建的：排在最前面，比任何真实时刻都大 */

reclib_t *lib(pn_core_t *c) { return pn_state(c, &pn_mod_reclib); }
static void save_fire(pn_core_t *c, void *a);
static void hold(reclib_t *l);

/* ==================== 找和排 ==================== */

lib_rec_t *lib_find_e(reclib_t *l, const char *id)
{
    if (!id || !id[0]) return NULL;
    for (int i = 0; i < PN_MAX_RECS; i++) if (l->e[i].r.id[0] == id[0] && !strcmp(l->e[i].r.id, id)) return &l->e[i];
    return NULL;
}
static int slot_of(const reclib_t *l, const lib_rec_t *e) { return (int)(e - l->e); }

static int64_t key_of(const lib_rec_t *e) { return e->r.start >= PN_EPOCH_MIN / 1000 ? e->r.start : e->born ? KEY_NOW + e->born : 0; }
/* a 排在 b 前面：新的在前，同一秒的按编号倒着排（和 App 的假背夹一致，翻页才对得上） */
static bool before(const lib_rec_t *a, const lib_rec_t *b) { return a->key != b->key ? a->key > b->key : strcmp(a->r.id, b->r.id) > 0; }

static void unlist(uint16_t *v, uint16_t *n, uint16_t slot) { for (int i = 0; i < *n; i++) if (v[i] == slot) { memmove(&v[i], &v[i + 1], (size_t)(*n - i - 1) * sizeof *v); (*n)--; return; } }
void lib_order(reclib_t *l, lib_rec_t *e)
{
    uint16_t k = (uint16_t)slot_of(l, e); int i;
    unlist(l->ord, &l->n, k); unlist(l->tr, &l->n_tr, k);
    e->key = key_of(e);
    if (e->del) {
        for (i = 0; i < l->n_tr && l->e[l->tr[i]].del > e->del; i++) { }
        memmove(&l->tr[i + 1], &l->tr[i], (size_t)(l->n_tr - i) * sizeof l->tr[0]); l->tr[i] = k; l->n_tr++;
        return;
    }
    int lo = 0, hi = l->n;
    while (lo < hi) { int m = (lo + hi) / 2; if (before(&l->e[l->ord[m]], e)) lo = m + 1; else hi = m; }
    memmove(&l->ord[lo + 1], &l->ord[lo], (size_t)(l->n - lo) * sizeof l->ord[0]); l->ord[lo] = k; l->n++;
}

/* ==================== 存片内 ==================== */

typedef struct { reclib_t *l; uint32_t gen; int k, r; bool sum; lib_rec_t e[LIB_SHARD]; lib_sum_t s[LIB_SUM_SHARD]; } save_t;

static cJSON *ent_enc(const lib_rec_t *e)
{
    cJSON *o = pn_m_rec_enc(&e->r), *x = o ? cJSON_AddObjectToObject(o, "x") : NULL;
    if (!x) { cJSON_Delete(o); return NULL; }
    if (e->body[0] && strcmp(e->body, e->r.line)) cJSON_AddStringToObject(x, "b", e->body);
    const struct { const char *k; double v; } N[] = { { "d", (double)e->del }, { "x", (double)e->exp }, { "a", e->akb }, { "t", e->tkb }, { "m", e->mrev }, { "p", e->pages }, { "u", e->n_utt }, { "f", e->flags } };
    for (size_t i = 0; i < PN_ARRAY_LEN(N); i++) if (N[i].v != 0) cJSON_AddNumberToObject(x, N[i].k, N[i].v);
    int w = LIB_SEGS / 64; char h[17 * (LIB_SEGS / 64) + 1];
    while (w && !e->ack[w - 1]) w--;
    if (w) { h[0] = 0; for (int i = 0; i < w; i++) { uint8_t b[8]; for (int k = 0; k < 8; k++) b[k] = (uint8_t)(e->ack[i] >> (k * 8)); pn_hex(h + i * 16, b, 8); } cJSON_AddStringToObject(x, "k", h); }
    return o;
}
static bool ent_dec(const cJSON *o, lib_rec_t *e)
{
    const cJSON *x = cJSON_GetObjectItemCaseSensitive(o, "x");
    memset(e, 0, sizeof *e);
    if (pn_m_rec_dec(o, &e->r) || !pn_id_ok(e->r.id)) { memset(e, 0, sizeof *e); return false; }
    PN_COPY(e->body, pn_js(x, "b", lib_on_sd(e) ? "" : e->r.line));
    e->del = (int64_t)pn_jn(x, "d", 0); e->exp = (int64_t)pn_jn(x, "x", 0); e->akb = (uint32_t)pn_jn(x, "a", 0); e->tkb = (uint32_t)pn_jn(x, "t", 0);
    e->mrev = (uint32_t)pn_jn(x, "m", 0); e->pages = (uint16_t)pn_jn(x, "p", 0); e->n_utt = (uint16_t)pn_jn(x, "u", 0); e->flags = (uint16_t)pn_jn(x, "f", 0);
    const char *h = pn_js(x, "k", "");
    for (int i = 0; i < LIB_SEGS / 64 && strlen(h) >= 16; i++, h += 16) { char t[17]; uint8_t b[8]; memcpy(t, h, 16); t[16] = 0; if (!pn_unhex(b, 8, t)) break; for (int k = 0; k < 8; k++) e->ack[i] |= (uint64_t)b[k] << (k * 8); }
    return true;
}

cJSON *lib_sum_enc(const lib_sum_t *s)
{
    cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "lines"), *t = cJSON_AddArrayToObject(o, "todos"), *w = cJSON_AddArrayToObject(o, "who");
    cJSON_AddStringToObject(o, "id", s->id); cJSON_AddNumberToObject(o, "rev", s->rev); cJSON_AddNumberToObject(o, "pages", s->s.pages); cJSON_AddNumberToObject(o, "n_utt", s->s.n_utt);
    for (int i = 0; i < s->s.n_lines; i++) cJSON_AddItemToArray(a, cJSON_CreateString(s->s.lines[i]));
    for (int i = 0; i < s->s.n_todos; i++) cJSON_AddItemToArray(t, pn_m_mtodo_enc(&s->s.todos[i]));
    int nw = LIB_WHO; while (nw && !s->who[nw - 1][0]) nw--;
    for (int i = 0; i < nw; i++) cJSON_AddItemToArray(w, cJSON_CreateString(s->who[i]));
    return o;
}
bool lib_sum_dec(const cJSON *j, lib_sum_t *s)
{
    const cJSON *i; memset(s, 0, sizeof *s);
    PN_COPY(s->id, pn_js(j, "id", ""));
    if (!pn_id_ok(s->id)) { s->id[0] = 0; return false; }
    s->rev = (uint32_t)pn_jn(j, "rev", 0); s->s.pages = (uint16_t)pn_jn(j, "pages", 0); s->s.n_utt = (uint16_t)pn_jn(j, "n_utt", 0);
    cJSON_ArrayForEach(i, cJSON_GetObjectItemCaseSensitive(j, "lines")) if (s->s.n_lines < 3 && cJSON_IsString(i)) PN_COPY(s->s.lines[s->s.n_lines++], i->valuestring);
    cJSON_ArrayForEach(i, cJSON_GetObjectItemCaseSensitive(j, "todos")) if (s->s.n_todos < PN_MAX_MTODOS && !pn_m_mtodo_dec(i, &s->s.todos[s->s.n_todos])) s->s.n_todos++;
    int w = 0; cJSON_ArrayForEach(i, cJSON_GetObjectItemCaseSensitive(j, "who")) if (w < LIB_WHO && cJSON_IsString(i)) PN_COPY(s->who[w++], i->valuestring);
    return true;
}

static void shard_path(char out[PN_S_URL], bool sum, int k) { pn_fmt(out, PN_S_URL, "lib/%c%02d.json", sum ? 's' : 'i', k); }
static void save_work(void *v)
{
    save_t *j = v; const pn_port_t *p = pn_port(j->l->c); char path[PN_S_URL];
    cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "v");
    /* 带上在第几格：三句话和分片都按格子放，读回来要放回原处 */
    if (j->sum) { for (int i = 0; i < LIB_SUM_SHARD; i++) if (j->s[i].id[0]) { cJSON *x = lib_sum_enc(&j->s[i]); cJSON_AddNumberToObject(x, "at", i); cJSON_AddItemToArray(a, x); } }
    else for (int i = 0; i < LIB_SHARD; i++) if (j->e[i].r.id[0]) { cJSON *x = ent_enc(&j->e[i]); if (x) { cJSON_AddNumberToObject(x, "at", i); cJSON_AddItemToArray(a, x); } }
    char *t = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    shard_path(path, j->sum, j->k);
    p->fs->mkdirs(p->ctx, PN_VOL_DATA, "lib");
    j->r = t ? pn_safe_write(p, PN_VOL_DATA, path, t, strlen(t)) : PN_E_NOMEM;
    cJSON_free(t);
}
/* 三句话手机只发一次：回了「收到」就得真的存住，不然应答后马上断电就再也没有了 */
static int rsp_when_saved(reclib_t *l, const lib_rec_t *e, uint32_t token)
{
    for (int i = 0; i < LIB_SAVE_WAIT; i++) if (!l->sv[i].token) {
        l->sv[i].token = token; PN_COPY(l->sv[i].id, e->r.id);
        pn_timer_stop(l->c, &l->t_save); lib_save_soon(l, 1);
        return PN_RPC_LATER;
    }
    return PN_OK;                                      /* 同时来了好几份：多出来的不等 */
}
static void saved_rsp(reclib_t *l, int err)
{
    for (int i = 0; i < LIB_SAVE_WAIT; i++) {
        uint32_t tk = l->sv[i].token; const lib_rec_t *e = tk ? lib_find_e(l, l->sv[i].id) : NULL; const lib_sum_t *s = e ? lib_sum_e(l, e->r.id) : NULL; int k = s ? (int)(s - l->sum) / LIB_SUM_SHARD : LIB_SUM_SHARDS;
        if (!tk || (!err && e && (!lib_saved(l, e) || (k < LIB_SUM_SHARDS && (l->ssh[k].dirty || l->ssh[k].busy))))) continue;
        l->sv[i].token = 0;
        pn_rpc_finish(l->c, tk, err, NULL);            /* 没写进去：照实说，手机会再发一次，同一版重复收没有关系 */
    }
}
static void save_done(void *v)
{
    static const uint32_t WAIT[] = { 1000, 5000, 30000, 60000 };
    save_t *j = v; reclib_t *l = j->l; pn_core_t *c = l->c;
    l->inflight--;
    if (j->gen == l->gen) {
        if (j->sum) { l->ssh[j->k].busy = false; l->ssh[j->k].dirty |= j->r != 0; } else { l->sh[j->k].busy = false; l->sh[j->k].dirty |= j->r != 0; }
        if (j->r) {
            PN_LOGE(c, "索引 %c%02d 没写进去（第 %d 次）：%s", j->sum ? 's' : 'i', j->k, l->fails + 1, pn_err_name(j->r));
            pn_timer_stop(c, &l->t_save); lib_save_soon(l, WAIT[PN_MIN(l->fails, PN_ARRAY_LEN(WAIT) - 1)]);
            if (l->fails < 255) l->fails++;
        } else { l->fails = 0; lib_save_soon(l, LIB_SAVE_MS); lsd_kick(l); }
        saved_rsp(l, j->r);
    }
    pn_del(c, j);
    hold(l);
}
/* 关机时：还有没写完的就占住，写完松开 */
static void hold(reclib_t *l)
{
    bool need = l->inflight > 0;
    for (int i = 0; i < LIB_SHARDS; i++) need |= l->sh[i].dirty;
    for (int i = 0; i < LIB_SUM_SHARDS; i++) need |= l->ssh[i].dirty;
    if (l->off && need != l->held) pn_settling(l->c, "lib", l->held = need);
}
static bool save_one(reclib_t *l, bool sum, int k)
{
    pn_core_t *c = l->c; save_t *j = pn_new(c, sizeof *j);
    if (!j) return false;
    j->l = l; j->gen = l->gen; j->k = k; j->sum = sum;
    if (sum) memcpy(j->s, &l->sum[k * LIB_SUM_SHARD], sizeof j->s); else memcpy(j->e, &l->e[k * LIB_SHARD], sizeof j->e);
    if (pn_job(c, PN_LANE_DATA, save_work, save_done, j)) { pn_del(c, j); return false; }
    if (sum) { l->ssh[k].dirty = false; l->ssh[k].busy = true; } else { l->sh[k].dirty = false; l->sh[k].busy = true; }
    l->inflight++;
    return true;
}
static void save_fire(pn_core_t *c, void *a)
{
    reclib_t *l = a; (void)c;
    if (l->wiping) return;
    for (int k = 0; k < LIB_SHARDS && l->inflight < LIB_SAVE_AT_ONCE; k++) if (l->sh[k].dirty && !l->sh[k].busy && !save_one(l, false, k)) { lib_save_soon(l, 1000); return; }
    for (int k = 0; k < LIB_SUM_SHARDS && l->inflight < LIB_SAVE_AT_ONCE; k++) if (l->ssh[k].dirty && !l->ssh[k].busy && !save_one(l, true, k)) { lib_save_soon(l, 1000); return; }
}
/* 没写的留着；写完一批 save_done 会再来看还有没有 */
void lib_save_soon(reclib_t *l, uint32_t ms)
{
    if (l->wiping) return;
    if (l->off) hold(l);
    if (l->off && !l->fails) ms = 1;                   /* 要关机了，不再攒 */
    else if (l->t_save.on) return;
    for (int k = 0; k < LIB_SHARDS; k++) if (l->sh[k].dirty) { pn_timer_start(l->c, &l->t_save, ms, save_fire, l); return; }
    for (int k = 0; k < LIB_SUM_SHARDS; k++) if (l->ssh[k].dirty) { pn_timer_start(l->c, &l->t_save, ms, save_fire, l); return; }
}
bool lib_saved(const reclib_t *l, const lib_rec_t *e) { int k = slot_of(l, e) / LIB_SHARD; return !l->sh[k].dirty && !l->sh[k].busy; }

/* 开机读回来。只在 init 里，能直接读片内文件 */
static void load(reclib_t *l)
{
    pn_core_t *c = l->c; const pn_port_t *p = pn_port(c); char path[PN_S_URL], *b; size_t n; int bad = 0;
    for (int t = 0; t < 2; t++) for (int k = 0; k < (t ? LIB_SUM_SHARDS : LIB_SHARDS); k++) {
        shard_path(path, t, k);
        int r = pn_safe_read(p, PN_VOL_DATA, path, &b, &n);
        if (r) { if (r != PN_E_NOTFOUND) bad++; continue; }
        cJSON *o = cJSON_ParseWithLength(b, n), *x;
        pn_del(c, b);
        if (!o) { bad++; continue; }
        cJSON_ArrayForEach(x, cJSON_GetObjectItemCaseSensitive(o, "v")) {
            int at = (int)pn_jn(x, "at", -1);
            if (at < 0 || at >= (t ? LIB_SUM_SHARD : LIB_SHARD)) continue;
            if (t) { lib_sum_dec(x, &l->sum[k * LIB_SUM_SHARD + at]); continue; }
            lib_rec_t *e = &l->e[k * LIB_SHARD + at];
            char id[PN_S_ID]; PN_COPY(id, pn_js(x, "id", ""));
            if (lib_find_e(l, id) || !ent_dec(x, e)) continue;
            lib_order(l, e);
            if (e->flags & LF_META) l->jan.meta_at = 1;                          /* 关机前欠着的，扫完盘就补 */
        }
        cJSON_Delete(o);
    }
    if (bad) PN_LOGE(c, "索引有 %d 个文件坏了，等录音盘挂上后补回来", bad);
}

/* ==================== 改一条 ==================== */

bool lib_has_audio(const lib_rec_t *e) { return e->r.segs > 0 && (e->r.audio == PNE_AUDIO_WHERE_CLIP || e->r.audio == PNE_AUDIO_WHERE_BOTH); }
bool lib_phone_has(const lib_rec_t *e) { return e->r.segs > 0 && e->r.acked >= e->r.segs; }
bool lib_rec_now(reclib_t *l, const char *id) { return id[0] && !strcmp(pn_rec_id(l->c), id); }

void lib_audio_fix(lib_rec_t *e)
{
    pn_m_rec_t *r = &e->r; int n = 0, segs = PN_MIN((int)r->segs, LIB_SEGS);
    for (int w = 0; w < LIB_SEGS / 64; w++) {          /* 一次改几百条时这里要快：按字数，不逐段数 */
        int k = segs - w * 64;
        if (k < 64) e->ack[w] &= k > 0 ? (1ULL << k) - 1 : 0;
        n += __builtin_popcountll(e->ack[w]);
    }
    r->acked = (uint16_t)n;
    if (r->state == PNE_REC_STATE_RECORDING) r->audio = PNE_AUDIO_WHERE_CLIP;
    else if (!segs) r->audio = PNE_AUDIO_WHERE_NONE;
    else if (r->audio == PNE_AUDIO_WHERE_CLIP || r->audio == PNE_AUDIO_WHERE_BOTH) r->audio = n >= segs ? PNE_AUDIO_WHERE_BOTH : PNE_AUDIO_WHERE_CLIP;      /* 另外两种 = 背夹上的已经删了，不会自己回来 */
    e->akb = lib_has_audio(e) ? r->bytes / 1024 + (uint32_t)segs * LIB_CLUSTER_KB / 2 : 0;                           /* 每个文件平均浪费半簇 */
    e->tkb = lib_on_sd(e) ? (4u + e->pages + (e->mrev ? 1 : 0)) * LIB_CLUSTER_KB : 0;                                 /* 元数据两份、段表、标记 + 三句话 + 全文每页一个文件 */
}

/* 协议里可有可无的字段，有值才带 */
static void fix_has(pn_m_rec_t *r)
{
    uint64_t keep = r->has & (PN_M_REC_HAS_END | PN_M_REC_HAS_RECOVERED);
    if (r->state == PNE_REC_STATE_RECORDING) keep = 0;
    r->has = keep | PN_M_REC_HAS_SEGS | PN_M_REC_HAS_BYTES | PN_M_REC_HAS_MARKS | PN_M_REC_HAS_NOTES | PN_M_REC_HAS_AUDIO | PN_M_REC_HAS_ACKED | PN_M_REC_HAS_REV
           | (r->event_id[0] ? PN_M_REC_HAS_EVENT_ID : 0) | (r->line[0] ? PN_M_REC_HAS_LINE : 0) | (r->err[0] ? PN_M_REC_HAS_ERR : 0);
}

void lib_changed(reclib_t *l, lib_rec_t *e, unsigned what)
{
    pn_core_t *c = l->c;
    e->chg++;
    if (what & LC_REV) e->r.rev++;
    lib_audio_fix(e); fix_has(&e->r);
    if ((what & LC_META) && lib_on_sd(e) && !e->del) { e->flags |= LF_META; if (!l->jan.meta_at) l->jan.meta_at = pn_now(c) + LIB_META_MS; what |= LC_SAVE; }
    if (what & LC_SAVE) { l->sh[slot_of(l, e) / LIB_SHARD].dirty = true; lib_save_soon(l, LIB_SAVE_MS); }
    if (!l->batch) pn_bus(c, PN_BUS_REC_CHANGED, 0, e->r.id);
    pn_touch_page(c, PN_PG_RECORDS); pn_touch_page(c, PN_PG_RECORD); pn_touch_page(c, PN_PG_TEXT);
    if ((e->flags & LF_OWED) && !l->batch) lsd_kick(l);
}
/* 一次改很多条：内部通知的队列只有 64 个位置，合起来说一声（s 为空 = 好多条都变了） */
void lib_batch(reclib_t *l, bool on)
{
    l->batch = on;
    if (on) return;
    pn_bus(l->c, PN_BUS_REC_CHANGED, 0, "");
    lsd_kick(l);
}

/* ---------- 三句话 ---------- */

lib_sum_t *lib_sum_e(reclib_t *l, const char *id) { for (int i = 0; i < LIB_SUMS + LIB_SUM_TMP; i++) if (l->sum[i].id[0] && !strcmp(l->sum[i].id, id)) { l->sum[i].used = pn_now(l->c); return &l->sum[i]; } return NULL; }
void lib_sum_dirty(reclib_t *l, const lib_sum_t *s) { int i = (int)(s - l->sum); if (i < LIB_SUMS) { l->ssh[i / LIB_SUM_SHARD].dirty = true; lib_save_soon(l, LIB_SAVE_MS); } }
/* 要一个格子。tmp = 从盘上读回来看一眼的，不占片内的位置 */
lib_sum_t *lib_sum_slot(reclib_t *l, const lib_rec_t *e, bool tmp)
{
    lib_sum_t *s = lib_sum_e(l, e->r.id), *old = NULL; int64_t ok = 0;
    if (s && (tmp || s < &l->sum[LIB_SUMS])) return s;
    if (s) s->id[0] = 0;                               /* 临时格子里有一份：改成正式的 */
    if (tmp) { s = &l->sum[LIB_SUMS]; for (int i = LIB_SUMS + 1; i < LIB_SUMS + LIB_SUM_TMP; i++) if (!l->sum[i].id[0] || (s->id[0] && l->sum[i].used < s->used)) s = &l->sum[i]; goto got; }
    for (int i = 0; i < LIB_SUMS; i++) {
        s = &l->sum[i];
        const lib_rec_t *x = s->id[0] ? lib_find_e(l, s->id) : NULL;
        if (!x) goto got;
        int64_t k = x->key - (lib_on_sd(x) && !(x->flags & LF_SUM) ? 1LL << 41 : 0);                                  /* 盘上已经有一份的先让位，其次才是最旧的 */
        if (!old || k < ok) { old = s; ok = k; }
    }
    s = old;
got:
    memset(s, 0, sizeof *s);
    PN_COPY(s->id, e->r.id); s->used = pn_now(l->c);
    return s;
}

/* ---------- 进和出 ---------- */

void lib_drop(reclib_t *l, lib_rec_t *e)
{
    uint16_t k = (uint16_t)slot_of(l, e); char id[PN_S_ID]; PN_COPY(id, e->r.id);
    lib_sum_t *s = lib_sum_e(l, id);
    if (s) { memset(s, 0, sizeof *s); lib_sum_dirty(l, s); }
    for (int i = 0; i < LIB_SEGTABS; i++) if (!strcmp(l->segs[i].id, id)) l->segs[i].id[0] = 0;
    unlist(l->ord, &l->n, k); unlist(l->tr, &l->n_tr, k);
    memset(e, 0, sizeof *e);
    l->sh[k / LIB_SHARD].dirty = true; lib_save_soon(l, LIB_SAVE_MS);
    if (!l->batch) pn_bus(l->c, PN_BUS_REC_CHANGED, 0, id);
    pn_touch_page(l->c, PN_PG_RECORDS); pn_touch_page(l->c, PN_PG_RECORD);
}

/* 让位：只从索引里拿掉，录音盘上的还在。手机还没有的录音、正在录的、还有事没办完的都不动——
 * 删了但目录还没挪走的也算没办完：索引里没了它，下次扫盘会当它没删过。只有实在没别的可让时才动它 */
static bool can_go(reclib_t *l, const lib_rec_t *e) { return !(lib_has_audio(e) && !lib_phone_has(e)) && e->r.state != PNE_REC_STATE_RECORDING && !(e->flags & LF_OWED) && !lib_rec_now(l, e->r.id); }
static lib_rec_t *victim(reclib_t *l)
{
    for (int i = l->n_tr - 1; i >= 0; i--) if (!(l->e[l->tr[i]].flags & LF_OWED)) return &l->e[l->tr[i]];             /* 最早删的 */
    for (int i = l->n - 1; i >= 0; i--) if (can_go(l, &l->e[l->ord[i]])) return &l->e[l->ord[i]];
    return l->n_tr ? &l->e[l->tr[l->n_tr - 1]] : NULL;
}
bool lib_full(pn_core_t *c) { reclib_t *l = lib(c); return l->n + l->n_tr >= PN_MAX_RECS && !victim(l); }
lib_rec_t *lib_slot(reclib_t *l, const char *id)
{
    if (l->n + l->n_tr >= PN_MAX_RECS) { lib_rec_t *v = victim(l); if (!v) { PN_LOGE(l->c, "索引满了，腾不出位置"); return NULL; } lib_drop(l, v); }
    for (int i = 0; i < PN_MAX_RECS; i++) if (!l->e[i].r.id[0]) { lib_rec_t *e = &l->e[i]; memset(e, 0, sizeof *e); PN_COPY(e->r.id, id); e->born = pn_now(l->c); if (!e->born) e->born = 1; return e; }
    return NULL;
}

void lib_trash_dir(char out[PN_S_URL], const lib_rec_t *e) { pn_fmt(out, PN_S_URL, "trash/%lld_%s", (long long)e->del, e->r.id); }
bool lib_path(char out[PN_S_URL], const lib_rec_t *e)
{
    /* 标志还在 = 目录还没挪过去 */
    if (e->del && !(e->flags & LF_TRASH)) { lib_trash_dir(out, e); return lib_on_sd(e); }
    if (!e->del && (e->flags & LF_UNTRASH)) { pn_fmt(out, PN_S_URL, "trash/%lld_%s", (long long)e->exp, e->r.id); return lib_on_sd(e); }
    return pn_rec_dir(out, e->r.id);
}

/* ==================== 告诉手机 ==================== */

void lib_push_evt(reclib_t *l, const lib_rec_t *e, uint8_t state)
{
    pn_p_rec_evt_t *p = pn_new(l->c, sizeof *p); int fl = PN_P_REC_EVT_FLAGS;
    if (!p) return;
    p->rec = e->r; p->rec.state = state;
    /* 「开始录了」过后再说没有意义：没连着就不说，连上后手机会从 state 和 rec_list 看到 */
    if (state == PNE_REC_STATE_RECORDING && !pn_linked(l->c)) { pn_del(l->c, p); return; }
    pn_push(l->c, pn_p_rec_evt_enc(p), fl, NULL, NULL);
    pn_del(l->c, p);
}
static void evt_fire(pn_core_t *c, void *a)
{
    reclib_t *l = a; (void)c;
    lib_rec_t *e = lib_find_e(l, l->evt_id);
    l->evt_id[0] = 0; pn_timer_stop(c, &l->t_evt);
    if (e && !e->del && e->r.state != PNE_REC_STATE_RECORDING) lib_push_evt(l, e, e->r.state);
}

/* ==================== 公开的函数 ==================== */

static int put_new(reclib_t *l, const pn_m_rec_t *r, lib_rec_t **out)
{
    lib_rec_t *e = lib_slot(l, r->id);
    if (!e) return PN_E_NOSPACE;
    e->r = *r; *out = e;
    lib_order(l, e);
    return PN_OK;
}

int pn_lib_put(pn_core_t *c, const pn_m_rec_t *r)
{
    reclib_t *l = lib(c); char dir[PN_S_URL];
    if (l->wiping || pn_wiping(c)) return PN_E_STATE;                          /* 正在清空：晚到的一条都不留 */
    if (!pn_rec_dir(dir, r->id) || r->kind >= PNE_REC_KIND__N || r->state >= PNE_REC_STATE__N) return PN_E_ARG;
    lib_rec_t *e = lib_find_e(l, r->id); bool fresh = !e, live = r->state == PNE_REC_STATE_RECORDING; uint8_t was = e ? e->r.state : PNE_REC_STATE_RECORDING;
    if (r->state == PNE_REC_STATE_TRASHED || r->state == PNE_REC_STATE_DELETED) {                      /* 不要了：太短、取消 */
        if (!e || e->del) return PN_OK;
        e->r.segs = r->segs; e->r.bytes = r->bytes; e->r.state = PNE_REC_STATE_SAVED;
        if (!strcmp(l->evt_id, r->id)) { l->evt_id[0] = 0; pn_timer_stop(c, &l->t_evt); }
        lib_trash_mark(l, e, r->state == PNE_REC_STATE_DELETED ? -1 : 0);
        return PN_OK;
    }
    unsigned what = LC_REV | LC_SAVE;
    if (fresh) { int x = put_new(l, r, &e); if (x) return x; e->r.rev = r->rev; e->r.audio = PNE_AUDIO_WHERE_CLIP; }
    else {
        pn_m_rec_t *m = &e->r;
        if (e->del) return PN_E_STATE;
        /* 录音时 rec 会一直来更新时长：只有时长、大小、标记数变了就不写片内，录音盘上有准的 */
        if (live && was == PNE_REC_STATE_RECORDING && m->segs == r->segs && !strcmp(m->title, r->title) && !strcmp(m->event_id, r->event_id) && m->start == r->start) what = 0;
        if (r->start >= PN_EPOCH_MIN / 1000 || m->start < PN_EPOCH_MIN / 1000) { m->start = r->start; m->clock = r->clock; }          /* 对时后这里补过时间的，别被旧的盖回去 */
        m->kind = r->kind; m->dur_ms = r->dur_ms; m->end = r->end; m->recovered = r->recovered;
        m->segs = r->segs; m->bytes = r->bytes; m->marks = r->marks; m->notes = r->notes; PN_COPY(m->event_id, r->event_id);
        m->has = (m->has & ~(uint64_t)(PN_M_REC_HAS_END | PN_M_REC_HAS_RECOVERED)) | (r->has & (PN_M_REC_HAS_END | PN_M_REC_HAS_RECOVERED));
        if (!(e->flags & LF_RENAMED)) PN_COPY(m->title, r->title); else if (strcmp(m->title, r->title)) what |= LC_META;   /* 录着的时候在手机上改过名：盘上那份是旧的 */
        if (live || was == PNE_REC_STATE_RECORDING) m->state = r->state;       /* 手机已经往后处理了的，不往回退 */
        if (m->audio == PNE_AUDIO_WHERE_NONE && r->segs && (live || was == PNE_REC_STATE_RECORDING)) m->audio = PNE_AUDIO_WHERE_CLIP;
        lib_order(l, e);
    }
    lib_changed(l, e, what);
    if (live) {
        if (!strcmp(l->evt_id, r->id)) { l->evt_id[0] = 0; pn_timer_stop(c, &l->t_evt); }              /* 5 秒内撤销了：当没停过 */
        if (fresh || was != PNE_REC_STATE_RECORDING) lib_push_evt(l, e, PNE_REC_STATE_RECORDING);
    } else if (fresh || was == PNE_REC_STATE_RECORDING) {
        if (l->evt_id[0] && strcmp(l->evt_id, r->id)) evt_fire(c, l);          /* 上一场的还没说，先说掉 */
        if (r->recovered || l->off) lib_push_evt(l, e, e->r.state);            /* 断电恢复的没有撤销这回事；要关机了也等不了 */
        else { PN_COPY(l->evt_id, r->id); pn_timer_start(c, &l->t_evt, LIB_UNDO_MS, evt_fire, l); }
    }
    return PN_OK;
}

int pn_lib_seg(pn_core_t *c, const char *id, const pn_m_segment_t *s)
{
    reclib_t *l = lib(c); lib_rec_t *e = lib_find_e(l, id);
    if (!e || e->del) return PN_E_NOTFOUND;
    if (s->n < 1 || s->n > LIB_SEGS) return PN_E_ARG;
    lib_segs_t *t = lsd_segs(l, id);
    if (t) { t->s[s->n - 1] = *s; t->n = PN_MAX(t->n, s->n); }
    e->ack[(s->n - 1) / 64] &= ~(1ULL << ((s->n - 1) % 64));                    /* 重新封过的要重新传 */
    if (s->n > e->r.segs) { e->r.segs = s->n; e->r.bytes += s->bytes; }
    e->r.dur_ms = PN_MAX(e->r.dur_ms, s->t0_ms + s->dur_ms);
    lib_changed(l, e, LC_SAVE);
    pn_bus(c, PN_BUS_REC_SEG, s->n, id);
    if (pn_linked(c)) { pn_p_rec_seg_t p = { .seg = *s }; PN_COPY(p.id, id); pn_push(c, pn_p_rec_seg_enc(&p), PN_P_REC_SEG_FLAGS, NULL, NULL); }
    return PN_OK;
}

static void new_id(reclib_t *l, char letter, char out[PN_S_ID])
{
    pn_core_t *c = l->c; const pn_port_t *p = pn_port(c); int64_t e = pn_epoch(c); pn_tm_t t; uint8_t h[2];
    do {
        p->crypto->random(p->ctx, h, sizeof h);
        if (e) { pn_tm(e, pn_tz(c), &t); pn_fmt(out, PN_S_ID, "%c%02d%02d%02d-%02d%02d-%02x%02x", letter, t.year % 100, t.mon, t.day, t.hour, t.min, h[0], h[1]); }
        else pn_fmt(out, PN_S_ID, "%c0-%u-%02x%02x", letter, (unsigned)pn_boot_id(c), h[0], h[1]);
    } while (lib_find_e(l, out));
}

int pn_lib_add(pn_core_t *c, pn_m_rec_t *r, const char *body)
{
    static const char LETTER[] = { [PNE_REC_KIND_MEETING] = 'r', [PNE_REC_KIND_MEMO] = 'm', [PNE_REC_KIND_CHAT] = 'c', [PNE_REC_KIND_CALL] = 'p' };
    reclib_t *l = lib(c); int64_t now = pn_epoch(c) / 1000;
    if (l->wiping || pn_wiping(c)) return PN_E_STATE;
    if (r->kind >= PNE_REC_KIND__N || r->kind == PNE_REC_KIND_MEETING) return PN_E_ARG;                /* 听记由 rec 走 pn_lib_put */
    if (!r->id[0]) new_id(l, LETTER[r->kind], r->id);
    if (!pn_id_ok(r->id) || r->id[0] == 'r') return PN_E_ARG;
    if (r->start < PN_EPOCH_MIN / 1000) r->start = now;                        /* 没对过时 = 0，对时后补 */
    r->clock = r->start > 0;
    lib_rec_t *e = lib_find_e(l, r->id); bool fresh = !e;
    if (fresh) { int x = put_new(l, r, &e); if (x) return x; e->r.rev = 0; }
    else if (e->del) return PN_E_STATE;                /* 用户删过的，晚到的更新不能把它弄回来 */
    else { uint32_t rev = e->r.rev; e->r = *r; e->r.rev = rev; lib_order(l, e); }
    if (body && body[0]) PN_COPY(e->body, body);
    else if (!e->body[0]) PN_COPY(e->body, r->line);
    if (!e->r.line[0]) PN_COPY(e->r.line, e->body);
    if (e->r.state == PNE_REC_STATE_RECORDING || e->r.state > PNE_REC_STATE_FAILED) e->r.state = PNE_REC_STATE_READY;
    e->r.audio = PNE_AUDIO_WHERE_NONE;
    lib_changed(l, e, LC_REV | LC_SAVE);
    r->rev = e->r.rev; r->state = e->r.state;
    lib_push_evt(l, e, e->r.state);
    return PN_OK;
}

const pn_m_rec_t *pn_lib_find(pn_core_t *c, const char *id) { const lib_rec_t *e = lib_find_e(lib(c), id); return e && !e->del ? &e->r : NULL; }
const lib_rec_t *lib_get(pn_core_t *c, const char *id) { return lib_find_e(lib(c), id); }
const pn_m_rec_t *pn_lib_last(pn_core_t *c, int kind)
{
    reclib_t *l = lib(c);
    for (int i = 0; i < l->n; i++) if (kind < 0 || l->e[l->ord[i]].r.kind == kind) return &l->e[l->ord[i]].r;
    return NULL;
}
int lib_walk(pn_core_t *c, int from, bool trash, int mask, const lib_rec_t **out)
{
    reclib_t *l = lib(c); const uint16_t *v = trash ? l->tr : l->ord; int n = trash ? l->n_tr : l->n;
    for (int i = PN_MAX(from, 0); i < n; i++) if (mask >> l->e[v[i]].r.kind & 1) { *out = &l->e[v[i]]; return i + 1; }
    return -1;
}

const pn_sum_t *pn_lib_sum(pn_core_t *c, const char *id)
{
    reclib_t *l = lib(c); lib_sum_t *s = lib_sum_e(l, id);
    if (s) return &s->s;
    const lib_rec_t *e = lib_find_e(l, id);
    if (e && e->mrev && lib_on_sd(e) && strcmp(l->sum_no, id)) lsd_sum_get(l, e);      /* 更早的：去盘上读，读好发 PN_BUS_REC_CHANGED */
    return NULL;
}

static bool todo_one(reclib_t *l, const lib_rec_t *e, int idx, const char *title, const pn_m_mtodo_t *m)
{
    static const struct { uint8_t src; const char *ref; } SRC[] = { [PNE_REC_KIND_MEETING] = { PNE_SRC_TYPE_MINUTES, "meeting" }, [PNE_REC_KIND_MEMO] = { PNE_SRC_TYPE_VOICE, "memo" }, [PNE_REC_KIND_CHAT] = { PNE_SRC_TYPE_VOICE, "memo" }, [PNE_REC_KIND_CALL] = { PNE_SRC_TYPE_CALL, "call" } };
    pn_core_t *c = l->c; pn_m_todo_t *t = &l->q.todo; memset(t, 0, sizeof *t);
    PN_FMT(t->id, "mt-%s-%d", e->r.id + 1, idx);       /* docs/07 §16：手机照同一条规则起编号，两边各加一次也只有一条 */
    if (pn_todo_find(l->c, t->id)) return false;
    PN_COPY(t->title, title);
    t->src.type = SRC[e->r.kind].src; PN_FMT(t->src.ref, "%s:%s", SRC[e->r.kind].ref, e->r.id); t->src.has = PN_M_SRC_HAS_REF;
    if (m && (m->has & PN_M_MTODO_HAS_DUE) && m->due >= PN_EPOCH_MIN / 1000) { t->due = m->due; t->has |= PN_M_TODO_HAS_DUE; }
    if (m && (m->has & PN_M_MTODO_HAS_WHO) && m->who[0]) { PN_COPY(t->assignee, m->who); t->has |= PN_M_TODO_HAS_ASSIGNEE; }
    return pn_todo_add(c, t) >= 0;
}
int pn_lib_todos_add(pn_core_t *c, const char *id)
{
    reclib_t *l = lib(c); lib_rec_t *e = lib_find_e(l, id);
    if (!e || e->del) return 0;
    lib_sum_t *s = lib_sum_e(l, id); int n = 0; pn_p_mtodo_add_t p = { 0 };
    if (s && s->s.n_todos) {
        for (int i = 0; i < s->s.n_todos; i++) {
            pn_m_mtodo_t *m = &s->s.todos[i];
            if ((m->has & PN_M_MTODO_HAS_ADDED) && m->added) continue;
            if (todo_one(l, e, m->idx, m->title, m)) { n++; p.idx[p.n_idx++] = m->idx; }
            else if (!pn_todo_find(c, l->q.todo.id)) continue;                  /* 待办那边没收下：不算加过，还能再点 */
            m->added = true; m->has |= PN_M_MTODO_HAS_ADDED;
        }
        lib_sum_dirty(l, s);
        if (lib_on_sd(e)) e->flags |= LF_SUM;
    } else if (!lib_on_sd(e) && !(e->flags & LF_TODO)) {                         /* 闪记、通话：整条转成一条待办 */
        char t[PN_S_TITLE]; PN_COPY(t, e->r.kind == PNE_REC_KIND_CALL && e->r.title[0] ? e->r.title : e->body[0] ? e->body : e->r.line);
        if (t[0] && (todo_one(l, e, 0, t, NULL) || pn_todo_find(c, l->q.todo.id))) { n = 1; e->flags |= LF_TODO; p.idx[p.n_idx++] = 0; }
    }
    if (n) { PN_COPY(p.id, id); pn_push(c, pn_p_mtodo_add_enc(&p), PN_P_MTODO_ADD_FLAGS, NULL, NULL); }
    lib_changed(l, e, LC_SAVE);
    return n;
}

/* ==================== 给 fsman ==================== */

void lib_use(pn_core_t *c, lib_use_t *u)
{
    reclib_t *l = lib(c); memset(u, 0, sizeof *u);
    for (int i = 0; i < l->n; i++) {
        const lib_rec_t *e = &l->e[l->ord[i]];
        if (!lib_on_sd(e)) { if (e->r.kind == PNE_REC_KIND_CALL) u->n_call++; else u->n_memo++; continue; }
        u->n_rec++; u->rec += e->akb; u->text += e->tkb;
        if (!lib_has_audio(e) || e->r.state == PNE_REC_STATE_RECORDING) continue;
        if (lib_phone_has(e)) { u->n_ack++; u->ack += e->akb; } else u->unsynced++;
    }
    u->n_trash = l->n_tr;
    for (int i = 0; i < l->n_tr; i++) u->trash += l->e[l->tr[i]].akb + l->e[l->tr[i]].tkb;
}

/* 移进回收站或彻底删。del 0 = 现在这个时刻，-1 = 彻底删 */
void lib_trash_mark(reclib_t *l, lib_rec_t *e, int64_t del)
{
    pn_core_t *c = l->c; int64_t now = pn_epoch(c) / 1000; uint8_t st = e->r.state; bool hard = del < 0;
    int64_t old = e->flags & LF_UNTRASH ? e->exp : 0;  /* 刚点了还原，目录还没拿回来：它在回收站里叫这个名字 */
    play_rec_drop(c, e->r.id);
    e->flags &= (uint16_t)~LF_UNTRASH;
    if (hard) {
        if (!e->del) lib_push_evt(l, e, PNE_REC_STATE_DELETED);
        if (!lib_on_sd(e)) { lib_drop(l, e); return; }                           /* 只在片内的，拿掉就没了 */
        if (!e->del) { e->del = old ? old : now ? now : 1; if (!old) e->flags |= LF_TRASH; }       /* LF_TRASH：目录还在 rec/ 里。删的时候两处都删 */
        e->flags |= LF_PURGE;
    } else {
        lib_push_evt(l, e, PNE_REC_STATE_TRASHED);
        e->exp = now ? now + LIB_TRASH_S : 0;
        if (old && !lsd_doing(l, e->r.id, LF_UNTRASH)) e->del = old;             /* 还没拿回来，就不用再挪 */
        else { e->del = now ? now : 1; if (lib_on_sd(e)) e->flags |= LF_TRASH; }
    }
    e->r.state = st;
    lib_order(l, e);
    lib_changed(l, e, LC_REV | LC_SAVE);
}
int lib_delete(pn_core_t *c, const char *id, bool hard)
{
    reclib_t *l = lib(c); lib_rec_t *e = lib_find_e(l, id);
    if (!e || (e->flags & LF_PURGE)) return PN_E_NOTFOUND;
    if (lib_rec_now(l, id)) return PN_E_STATE;
    if (e->del && !hard) return PN_E_NOTFOUND;
    lib_trash_mark(l, e, hard ? -1 : 0);
    return PN_OK;
}
int lib_restore(pn_core_t *c, const char *id)
{
    reclib_t *l = lib(c); lib_rec_t *e = lib_find_e(l, id);
    if (!e || !e->del || (e->flags & LF_PURGE)) return PN_E_NOTFOUND;
    bool still = (e->flags & LF_TRASH) && !lsd_doing(l, id, LF_TRASH);          /* 还没挪走，不用挪回来。正在挪的拦不住，等它挪完再拿回来 */
    e->flags &= (uint16_t)~LF_TRASH;
    if (!still && lib_on_sd(e)) { e->flags |= LF_UNTRASH; e->exp = e->del; }    /* 没删的记录用不着 exp，借它记住回收站里的目录名 */
    if (!(e->flags & LF_UNTRASH)) e->exp = 0;
    e->del = 0;
    lib_order(l, e);
    lib_changed(l, e, LC_REV | LC_SAVE);
    lib_push_evt(l, e, e->r.state);
    return PN_OK;
}

int lib_drop_audio(pn_core_t *c, bool all, uint32_t need, uint32_t *kb)
{
    reclib_t *l = lib(c); int n = 0; uint32_t sum = 0;
    lib_batch(l, true);
    for (int i = l->n - 1; i >= 0 && (all || sum < need); i--) {
        lib_rec_t *e = &l->e[l->ord[i]];
        if (!lib_has_audio(e) || !lib_phone_has(e) || e->r.state == PNE_REC_STATE_RECORDING || lib_rec_now(l, e->r.id)) continue;
        sum += e->akb; n++;
        play_rec_drop(c, e->r.id);
        e->r.audio = PNE_AUDIO_WHERE_PHONE; e->flags |= LF_NOAUDIO;
        lib_changed(l, e, LC_REV | LC_META);
    }
    lib_batch(l, false);
    if (kb) *kb = sum;
    return n;
}
/* 把最近删除抄一份，从最早删的排起。删的时候原来的表会变 */
static int trash_list(reclib_t *l) { for (int i = 0; i < l->n_tr; i++) l->q.slot[i] = l->tr[l->n_tr - 1 - i]; return l->n_tr; }
int lib_empty_trash(pn_core_t *c, bool all, uint32_t need, uint32_t *kb)
{
    reclib_t *l = lib(c); int n = 0, k = trash_list(l); uint32_t sum = 0;
    lib_batch(l, true);
    for (int i = 0; i < k && (all || sum < need); i++) {
        lib_rec_t *e = &l->e[l->q.slot[i]];
        if (e->flags & LF_PURGE) continue;
        sum += e->akb + e->tkb; n++;
        lib_trash_mark(l, e, -1);
    }
    lib_batch(l, false);
    if (kb) *kb = sum;
    return n;
}
int lib_owed(pn_core_t *c, uint16_t flags) { reclib_t *l = lib(c); int n = 0; for (int i = 0; i < PN_MAX_RECS; i++) n += l->e[i].r.id[0] && (l->e[i].flags & flags); return n; }
int lib_ids(pn_core_t *c, char (**ids)[PN_S_ID])
{
    reclib_t *l = lib(c); int n = 0;
    *ids = pn_new(c, (size_t)(l->n + 1) * PN_S_ID);
    for (int i = 0; *ids && i < l->n; i++) if (lib_on_sd(&l->e[l->ord[i]])) PN_COPY((*ids)[n++], l->e[l->ord[i]].r.id);
    return n;
}
/* 格式化过：声音和回收站都没了，三句话和待办还在片内，全文手机里还有 */
void lib_disk_blank(pn_core_t *c)
{
    reclib_t *l = lib(c);
    lib_batch(l, true);
    for (int i = 0; i < PN_MAX_RECS; i++) {
        lib_rec_t *e = &l->e[i];
        if (!e->r.id[0] || !lib_on_sd(e)) continue;
        if (e->del) { lib_drop(l, e); continue; }
        e->r.audio = lib_phone_has(e) ? PNE_AUDIO_WHERE_PHONE : PNE_AUDIO_WHERE_NONE;
        e->flags = (uint16_t)((e->flags & ~(LF_OWED | LF_TWICE)) | (e->mrev && lib_sum_e(l, e->r.id) ? LF_SUM : 0));
        lib_changed(l, e, LC_REV | LC_META);
    }
    for (int i = 0; i < LIB_SEGTABS; i++) l->segs[i].id[0] = 0;
    lib_batch(l, false);
}

/* ==================== 手机操作 ==================== */

static int bad(pn_rpc_t *r, const char *field) { r->field = field; return PN_E_ARG; }
static lib_rec_t *alive(reclib_t *l, const char *id) { lib_rec_t *e = lib_find_e(l, id); return e && !e->del ? e : NULL; }
static size_t jlen(const cJSON *o) { char *t = cJSON_PrintUnformatted(o); size_t n = t ? strlen(t) : 0; cJSON_free(t); return n; }

static int op_list(pn_core_t *c, void *st, pn_rpc_t *r)
{
    reclib_t *l = st; pn_q_rec_list_t q; int mask = 0xFF, n = 0, i = 0; size_t len = 0; bool more = false; char last[PN_S_ID] = "";
    (void)c;
    PN_DEC(r, rec_list, &q);
    if (q.has & PN_Q_REC_LIST_HAS_KIND) { if (!pn_enum_known(PN_EN_REC_KIND, pn_js(r->req, "kind", ""))) return bad(r, "kind"); mask = 1 << q.kind; }
    if (!q.limit) return bad(r, "limit");
    if (q.has & PN_Q_REC_LIST_HAS_CURSOR) {
        while (i < l->n && strcmp(l->e[l->ord[i]].r.id, q.cursor)) i++;
        if (i++ >= l->n) return PN_E_NOTFOUND;         /* 那一条刚被删了：手机从头再来 */
    }
    cJSON *a = cJSON_CreateArray();
    for (; i < l->n; i++) {
        const lib_rec_t *e = &l->e[l->ord[i]];
        if (!(mask >> e->r.kind & 1)) continue;
        if (n >= PN_MIN(q.limit, 10)) { more = true; break; }
        cJSON *o = pn_m_rec_enc(&e->r); size_t k = jlen(o);
        if (n && len + k > LIB_JSON_MAX) { cJSON_Delete(o); more = true; break; }
        cJSON_AddItemToArray(a, o); len += k + 1; n++; PN_COPY(last, e->r.id);
    }
    pn_r_rec_list_t x = { .items = a };
    if (more) { PN_COPY(x.next, last); x.has = PN_R_REC_LIST_HAS_NEXT; }
    r->rsp = pn_r_rec_list_enc(&x);
    return PN_OK;
}

static int op_get(pn_core_t *c, void *st, pn_rpc_t *r)
{
    reclib_t *l = st; pn_q_rec_get_t q;
    PN_DEC(r, rec_get, &q);
    lib_rec_t *e = alive(l, q.id);
    if (!e) return PN_E_NOTFOUND;
    uint16_t sf = q.has & PN_Q_REC_GET_HAS_SEG_FROM ? PN_MAX(q.seg_from, 1) : 1, mf = q.has & PN_Q_REC_GET_HAS_MARK_FROM ? q.mark_from : 0;
    if (!lib_on_sd(e)) {                               /* 闪记、对话、通话没有段和标记 */
        pn_r_rec_get_t *x = pn_new(c, sizeof *x);
        if (!x) return PN_E_NOMEM;
        x->rec = e->r; r->rsp = pn_r_rec_get_enc(x); pn_del(c, x);
        return PN_OK;
    }
    int x = lsd_get(l, e, r->token, sf, mf);
    if (x) r->err = x == PN_E_NOMEM ? NULL : fsm_wire(c);
    return x ? x : PN_RPC_LATER;
}

/* 核对一段。返回 PN_E_NOTFOUND = 段表里没有这一段 */
static int ack_one(reclib_t *l, lib_rec_t *e, const lib_segs_t *t, uint16_t seg, uint32_t crc)
{
    if (seg > t->n || !t->s[seg - 1].bytes) return PN_E_NOTFOUND;
    if (t->s[seg - 1].crc32 != crc) return PN_E_CRC;
    if (lib_acked(e, seg)) return PN_OK;
    e->ack[(seg - 1) / 64] |= 1ULL << ((seg - 1) % 64);
    lib_audio_fix(e);
    lib_changed(l, e, lib_phone_has(e) ? LC_SAVE | LC_META : LC_SAVE);
    return PN_OK;
}
static cJSON *ack_rsp(const lib_rec_t *e) { pn_r_rec_ack_t a = { .acked = e->r.acked }; return pn_r_rec_ack_enc(&a); }
static int op_ack(pn_core_t *c, void *st, pn_rpc_t *r)
{
    reclib_t *l = st; pn_q_rec_ack_t q; int i;
    PN_DEC(r, rec_ack, &q);
    lib_rec_t *e = alive(l, q.id);
    if (!e) return PN_E_NOTFOUND;
    if (q.seg < 1 || q.seg > e->r.segs || q.seg > LIB_SEGS) return bad(r, "seg");
    lib_segs_t *t = lsd_segs(l, q.id);
    if (t) { int x = ack_one(l, e, t, q.seg, q.crc32); if (!x) r->rsp = ack_rsp(e); return x; }
    for (i = 0; i < LIB_ACK_WAIT && l->wait[i].token; i++) { }
    if (i == LIB_ACK_WAIT) return PN_E_AGAIN;
    int x = lsd_segs_load(l, e);
    if (x) { r->err = fsm_wire(c); return x; }
    l->wait[i].token = r->token; l->wait[i].seg = q.seg; l->wait[i].crc = q.crc32; PN_COPY(l->wait[i].id, q.id);
    return PN_RPC_LATER;
}
void lib_ack_done(reclib_t *l, const char *id, int err)
{
    for (int i = 0; i < LIB_ACK_WAIT; i++) {
        if (!l->wait[i].token || strcmp(l->wait[i].id, id)) continue;
        uint32_t tk = l->wait[i].token; l->wait[i].token = 0;
        lib_rec_t *e = alive(l, id); lib_segs_t *t = lsd_segs(l, id);
        int x = err ? err : !e || !t ? PN_E_NOTFOUND : ack_one(l, e, t, l->wait[i].seg, l->wait[i].crc);
        pn_rpc_finish(l->c, tk, x, x ? NULL : ack_rsp(e));
    }
}

static int op_rename(pn_core_t *c, void *st, pn_rpc_t *r)
{
    reclib_t *l = st; pn_q_rec_rename_t q; (void)c;
    PN_DEC(r, rec_rename, &q);
    lib_rec_t *e = alive(l, q.id);
    if (!e) return PN_E_NOTFOUND;
    const char *t = q.title; while (*t == ' ') t++;
    if (!*t) return bad(r, "title");
    if (strcmp(e->r.title, t)) {
        PN_COPY(e->r.title, t); e->flags |= LF_RENAMED;
        lib_changed(l, e, LC_REV | LC_META | LC_SAVE);
        lib_push_evt(l, e, e->r.state);
    }
    return PN_OK;
}

static int op_remove(pn_core_t *c, void *st, pn_rpc_t *r)
{
    (void)st; pn_q_rec_remove_t q;
    PN_DEC(r, rec_remove, &q);
    int x = lib_delete(c, q.id, (q.has & PN_Q_REC_REMOVE_HAS_HARD) && q.hard);
    if (x == PN_E_STATE) r->err = PN_ERR_RECORDING;
    return x;
}

static int op_state(pn_core_t *c, void *st, pn_rpc_t *r)
{
    reclib_t *l = st; pn_q_rec_state_put_t q;
    PN_DEC(r, rec_state_put, &q);
    if (!pn_enum_known(PN_EN_REC_STATE, pn_js(r->req, "state", "")) || q.state == PNE_REC_STATE_RECORDING || q.state > PNE_REC_STATE_FAILED) return bad(r, "state");
    if ((q.has & PN_Q_REC_STATE_PUT_HAS_PCT) && q.pct > 100) return bad(r, "pct");
    lib_rec_t *e = alive(l, q.id);
    if (!e) return PN_E_NOTFOUND;
    if (e->r.state == PNE_REC_STATE_RECORDING) return PN_OK;                   /* 边录边传边转是正常的，屏上还是「录音中」 */
    uint8_t pct = q.has & PN_Q_REC_STATE_PUT_HAS_PCT ? q.pct : 0;
    const char *err = q.state == PNE_REC_STATE_FAILED && (q.has & PN_Q_REC_STATE_PUT_HAS_ERR) ? q.err : "";
    if (e->r.state == q.state && !strcmp(e->r.err, err)) {                     /* 只是百分比动了：不写盘 */
        if (e->pct != pct) { e->pct = pct; pn_touch_page(c, PN_PG_RECORDS); pn_touch_page(c, PN_PG_RECORD); pn_bus(c, PN_BUS_REC_CHANGED, 0, e->r.id); }
        return PN_OK;
    }
    e->r.state = q.state; e->pct = pct; PN_COPY(e->r.err, err);
    lib_changed(l, e, LC_SAVE | LC_META);
    return PN_OK;
}

static int op_minutes(pn_core_t *c, void *st, pn_rpc_t *r)
{
    reclib_t *l = st; pn_q_minutes_put_t *q = &l->q.min; const cJSON *x;
    PN_DEC(r, minutes_put, q);
    lib_rec_t *e = alive(l, q->id);
    if (!e) return PN_E_NOTFOUND;
    if (q->pages > LIB_PAGES_MAX) return bad(r, "pages");
    if (q->rev < e->mrev) { PN_LOGW(c, "%s 的三句话是旧的（%u < %u），不收", q->id, (unsigned)q->rev, (unsigned)e->mrev); return PN_OK; }
    lib_sum_t *s = lib_sum_slot(l, e, false);
    bool fresh = q->rev != e->mrev;
    /* 已经转成待办的不因为重新整理又冒出来：编号和标题都没变才算同一条。先从旧的里抄过来，再整个换掉 */
    for (int i = 0; i < q->n_todos; i++) for (int k = 0; k < s->s.n_todos; k++) {
        const pn_m_mtodo_t *o = &s->s.todos[k]; pn_m_mtodo_t *m = &q->todos[i];
        if (o->idx == m->idx && !strcmp(o->title, m->title) && (o->has & PN_M_MTODO_HAS_ADDED) && o->added) { m->added = true; m->has |= PN_M_MTODO_HAS_ADDED; }
    }
    memset(&s->s, 0, sizeof s->s); memset(s->who, 0, sizeof s->who);
    s->rev = q->rev; s->s.pages = q->pages; s->s.n_utt = q->has & PN_Q_MINUTES_PUT_HAS_N_UTT ? q->n_utt : 0;
    for (int i = 0; i < q->n_lines; i++) if (q->lines[i][0]) PN_COPY(s->s.lines[s->s.n_lines++], q->lines[i]);
    for (int i = 0; i < q->n_todos; i++) if (q->todos[i].title[0]) s->s.todos[s->s.n_todos++] = q->todos[i];
    cJSON_ArrayForEach(x, q->spks) { pn_m_spk_t k; if (!pn_m_spk_dec(x, &k) && k.n >= 1 && k.n <= LIB_WHO) PN_COPY(s->who[k.n - 1], k.name); }
    e->mrev = q->rev; e->pages = q->pages; e->n_utt = s->s.n_utt;
    if (q->title[0]) { if (strcmp(e->r.title, q->title)) e->flags |= LF_RENAMED; PN_COPY(e->r.title, q->title); }       /* 手机知道用户改没改过名，以它的为准 */
    if (s->s.n_lines) PN_COPY(e->r.line, s->s.lines[0]);
    if (lib_on_sd(e)) e->flags |= LF_SUM;
    if (fresh && !strcmp(l->tx.id, q->id)) l->tx.have = false;                 /* 正开着的全文是旧的那一版 */
    if (!strcmp(l->sum_no, q->id)) l->sum_no[0] = 0;
    lib_sum_dirty(l, s);
    lib_changed(l, e, LC_REV | LC_SAVE | LC_META);
    return rsp_when_saved(l, e, r->token);
}

static int op_text(pn_core_t *c, void *st, pn_rpc_t *r)
{
    reclib_t *l = st; pn_q_text_put_t q; const cJSON *x;
    PN_DEC(r, text_put, &q);
    if (!q.pages || q.pages > LIB_PAGES_MAX) return bad(r, "pages");
    if (q.page >= q.pages) return bad(r, "page");
    lib_rec_t *e = alive(l, q.id);
    if (!e) return PN_E_NOTFOUND;
    if (q.rev < e->mrev) return PN_OK;                 /* 旧的那一版，晚到了 */
    lib_text_t *t = pn_new(c, sizeof *t);
    if (!t) return PN_E_NOMEM;
    t->page = q.page; t->pages = q.pages; t->rev = q.rev;
    cJSON_ArrayForEach(x, q.items) { if (t->n >= LIB_TEXT_ROWS || pn_m_utt_dec(x, &t->u[t->n])) { pn_del(c, t); return bad(r, "items"); } t->n++; }
    if (e->pages != q.pages) { e->pages = q.pages; lib_changed(l, e, LC_SAVE); }
    lpg_text_got(l, q.id, t);
    int k = lib_on_sd(e) && !fsm_why(c) ? lsd_text_put(l, e, r->token, t) : PN_E_UNSUPPORTED;
    pn_del(c, t);
    if (!k) return PN_RPC_LATER;
    if (k == PN_E_AGAIN || k == PN_E_NOMEM) return k;  /* 没排上：让手机再发一次 */
    return PN_OK;                                      /* 没有盘可存：看的时候再向手机要 */
}

static int op_mark(pn_core_t *c, void *st, pn_rpc_t *r)
{
    reclib_t *l = st; pn_q_mark_put_t q;
    PN_DEC(r, mark_put, &q);
    if (!pn_enum_known(PN_EN_MARK_KIND, pn_js(r->req, "kind", ""))) return bad(r, "kind");
    lib_rec_t *e = alive(l, q.id);
    if (!e || !lib_on_sd(e)) return PN_E_NOTFOUND;
    if (e->r.state != PNE_REC_STATE_RECORDING && q.ms > e->r.dur_ms + 1000) return bad(r, "ms");
    pn_m_mark_t m = { .ms = q.ms, .kind = q.kind, .has = q.text[0] ? PN_M_MARK_HAS_TEXT : 0 }; PN_COPY(m.text, q.text);
    int x = lsd_mark(l, e, r->token, &m);
    if (x) r->err = x == PN_E_NOMEM ? NULL : fsm_wire(c);
    return x ? x : PN_RPC_LATER;
}

/* ---------- 传文件时来问路径 ---------- */

static int res_rec(pn_core_t *c, void *st, const char *id, const char *file, pn_xfer_file_t *out)
{
    reclib_t *l = st; (void)c; char dir[PN_S_URL]; lib_rec_t *e = pn_id_ok(id) ? alive(l, id) : NULL;
    memset(out, 0, sizeof *out); out->vol = PN_VOL_SD;
    if (!pn_id_ok(id) || !file) return PN_E_ARG;
    if (!e || !lib_on_sd(e) || !lib_path(dir, e)) return PN_E_NOTFOUND;
    /* 只给三种文件，名字逐个对，不拿手机给的字符串拼路径 */
    if (!strcmp(file, "index")) PN_FMT(out->path, "%s/index.jsonl", dir);
    else if (!strcmp(file, "marks")) PN_FMT(out->path, "%s/marks.jsonl", dir);
    else if (!strncmp(file, "seg_", 4)) {
        int n = 0, i = 4;
        for (; file[i] && i < 9; i++) { if (!isdigit((unsigned char)file[i])) return PN_E_ARG; n = n * 10 + file[i] - '0'; }
        if (i != 8 || file[i]) return PN_E_ARG;
        if (n < 1 || n > e->r.segs || !lib_has_audio(e)) return PN_E_NOTFOUND;
        PN_FMT(out->path, "%s/seg_%04d.opus", dir, n);
        lib_segs_t *t = lsd_segs(l, id);
        if (t && n <= t->n) out->size = t->s[n - 1].bytes;
    } else return PN_E_ARG;
    return PN_OK;
}
/* 闪记、对话、通话没有单独的文件：正文就在索引里，从内存发 */
static int res_text(reclib_t *l, const char *id, bool call, pn_xfer_file_t *out)
{
    memset(out, 0, sizeof *out);
    if (!pn_id_ok(id)) return PN_E_ARG;
    lib_rec_t *e = alive(l, id);
    if (!e || lib_on_sd(e) || (e->r.kind == PNE_REC_KIND_CALL) != call) return PN_E_NOTFOUND;
    out->vol = PN_VOL_DATA; out->mem = e->body; out->size = (uint32_t)strlen(e->body);
    return PN_OK;
}
static int res_memo(pn_core_t *c, void *st, const char *id, const char *file, pn_xfer_file_t *out) { (void)c; (void)file; return res_text(st, id, false, out); }
static int res_call(pn_core_t *c, void *st, const char *id, const char *file, pn_xfer_file_t *out) { (void)c; (void)file; return res_text(st, id, true, out); }
/* 回收站里的：编号还是原来的编号，目录从索引里查，文件名同样只认三种 */
static int res_trash(pn_core_t *c, void *st, const char *id, const char *file, pn_xfer_file_t *out)
{
    reclib_t *l = st;
    if (!pn_id_ok(id)) return PN_E_ARG;
    lib_rec_t *e = lib_find_e(l, id); char was[PN_S_URL], now[PN_S_URL];
    if (!e || !e->del || (e->flags & LF_PURGE) || !lib_on_sd(e)) return PN_E_NOTFOUND;
    int64_t d = e->del; e->del = 0;                    /* 借用 res_rec 的检查，只换目录 */
    int r = res_rec(c, st, id, file, out);
    e->del = d;
    if (r || !pn_rec_dir(was, id) || !lib_path(now, e)) return r ? r : PN_E_NOTFOUND;
    char tail[PN_S_URL]; PN_COPY(tail, out->path + strlen(was));
    PN_FMT(out->path, "%s%s", now, tail);
    return PN_OK;
}

/* ==================== 模块 ==================== */

/* 没对过时的时候建的记录：现在知道几点了，照「过去了多久」补出时间 */
static void on_clock(reclib_t *l)
{
    pn_core_t *c = l->c; int64_t e = pn_epoch(c), now = pn_now(c);
    if (!e) return;
    lib_batch(l, true);
    for (int i = 0; i < PN_MAX_RECS; i++) {
        lib_rec_t *x = &l->e[i];
        if (!x->r.id[0]) continue;
        if (x->r.start < PN_EPOCH_MIN / 1000 && x->born) { x->r.start = (e - (now - x->born)) / 1000; x->r.clock = true; lib_order(l, x); lib_changed(l, x, LC_REV | LC_SAVE | LC_META); }
        if (x->del && !x->exp) { x->exp = e / 1000 + LIB_TRASH_S; lib_changed(l, x, LC_SAVE); }       /* 删的时候不知道几点：从现在起算 7 天 */
    }
    lib_batch(l, false);
}
/* 到期的清掉。时间被往回拨过的，从现在起最多再留 7 天 */
static void expire(reclib_t *l)
{
    int64_t now = pn_epoch(l->c) / 1000; int k = trash_list(l), over = l->n + l->n_tr - (PN_MAX_RECS - LIB_SPARE);
    lib_batch(l, true);
    for (int i = 0; i < k; i++) {
        lib_rec_t *e = &l->e[l->q.slot[i]];
        if (e->flags & LF_PURGE) { over--; continue; }
        if (over > 0 || (now && e->exp && e->exp <= now)) { lib_trash_mark(l, e, -1); over--; }                  /* 索引快满了：先让最早删的走 */
        else if (now && e->exp > now + LIB_TRASH_S) { e->exp = now + LIB_TRASH_S; lib_changed(l, e, LC_SAVE); }
    }
    lib_batch(l, false);
}

static void wipe_work(void *v) { save_t *j = v; const pn_port_t *p = pn_port(j->l->c); j->r = p->fs->rmtree(p->ctx, PN_VOL_DATA, "lib"); if (j->r == PN_E_NOTFOUND) j->r = 0; }
static void wipe_try(pn_core_t *c, void *a);
static void wipe_done(void *v)
{
    save_t *j = v; reclib_t *l = j->l; pn_core_t *c = l->c; int r = j->r;
    pn_del(c, j);
    if (r && ++l->fails < 5) { pn_timer_start(c, &l->t_save, 500, wipe_try, l); return; }
    if (r) PN_LOGE(c, "索引没删干净：%s", pn_err_name(r));
    l->wiping = false; l->fails = 0;
    pn_settling(c, "lib", false);
}
static void wipe_try(pn_core_t *c, void *a)
{
    reclib_t *l = a; save_t *j = pn_new(c, sizeof *j);
    if (j) { j->l = l; if (!pn_job(c, PN_LANE_DATA, wipe_work, wipe_done, j)) return; pn_del(c, j); }
    pn_timer_start(c, &l->t_save, 200, wipe_try, l);
}
static void wipe(reclib_t *l)
{
    pn_core_t *c = l->c; bool again = l->wiping;
    for (int i = 0; i < LIB_ACK_WAIT; i++) if (l->wait[i].token) { uint32_t t = l->wait[i].token; l->wait[i].token = 0; pn_rpc_finish(c, t, PN_E_CANCELLED, NULL); }
    saved_rsp(l, PN_E_CANCELLED);
    pn_timer_t *T[] = { &l->t_save, &l->t_evt, &l->jan.t, &l->scan.t, &l->scan.t_stale, &l->t_msg, &l->t_pos, &l->tx.tm };
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) pn_timer_stop(c, T[i]);
    lsd_wipe(l); up_wipe(l);
    l->gen++;
    memset(l->e, 0, sizeof l->e); memset(l->sum, 0, sizeof l->sum); memset(l->segs, 0, sizeof l->segs); memset(l->sh, 0, sizeof l->sh); memset(l->ssh, 0, sizeof l->ssh);
    memset(&l->q, 0, sizeof l->q); memset(&l->tx, 0, sizeof l->tx);
    l->n = l->n_tr = 0; l->from = 0; l->rows = LIB_PAGE_ROWS; l->evt_id[0] = l->sum_rd[0] = l->sum_no[0] = l->seg_rd[0] = l->msg[0] = l->del_id[0] = 0; l->ask_no = 0;
    l->jan.meta_at = 0; l->jan.fails = l->fails = 0;
    LIB_BLANK(&pn_model(c)->records); LIB_BLANK(&pn_model(c)->record); LIB_BLANK(&pn_model(c)->text);
    pn_touch_page(c, PN_PG_RECORDS); pn_touch_page(c, PN_PG_RECORD); pn_touch_page(c, PN_PG_TEXT);
    if (again) return;                                 /* 上一次还没删完，它会接着删 */
    l->wiping = true;
    pn_settling(c, "lib", true);
    wipe_try(c, l);
}

static int init(pn_core_t *c, void *st)
{
    reclib_t *l = st; l->c = c; l->filter = -1; l->rows = LIB_PAGE_ROWS;
    load(l);
    pn_rpc_on(c, PN_OP_REC_LIST, op_list, l); pn_rpc_on(c, PN_OP_REC_GET, op_get, l); pn_rpc_on(c, PN_OP_REC_ACK, op_ack, l); pn_rpc_on(c, PN_OP_REC_RENAME, op_rename, l);
    pn_rpc_on(c, PN_OP_REC_REMOVE, op_remove, l); pn_rpc_on(c, PN_OP_REC_STATE_PUT, op_state, l); pn_rpc_on(c, PN_OP_MINUTES_PUT, op_minutes, l); pn_rpc_on(c, PN_OP_TEXT_PUT, op_text, l);
    pn_rpc_on(c, PN_OP_MARK_PUT, op_mark, l);
    pn_xfer_on(c, PNE_XFER_SRC_REC, res_rec, l); pn_xfer_on(c, PNE_XFER_SRC_MEMO, res_memo, l); pn_xfer_on(c, PNE_XFER_SRC_CALL, res_call, l); pn_xfer_on(c, PNE_XFER_SRC_TRASH, res_trash, l);
    up_init(l);
    return PN_OK;
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    reclib_t *l = st;
    if (b->id == PN_BUS_WIPE) { wipe(l); return; }
    if (l->wiping) return;
    switch (b->id) {
    case PN_BUS_TIME_SET: on_clock(l); expire(l); pn_touch_page(c, PN_PG_RECORDS); pn_touch_page(c, PN_PG_RECORD); break;
    case PN_BUS_DAY: expire(l); pn_touch_page(c, PN_PG_RECORDS); break;       /* 「昨天」变「前天」 */
    case PN_BUS_POWER_OFF:
        l->off = true;
        if (l->evt_id[0]) evt_fire(c, l);
        pn_timer_stop(c, &l->t_save); save_fire(c, l); hold(l);
        break;
    default: break;
    }
    lsd_bus(l, b); lpg_bus(l, b); up_on_bus(l, b);
}
static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev) { (void)c; if (ev->type == PN_EV_BOOT) { on_clock(st); expire(st); } }
static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in) { (void)c; return lpg_intent(st, in); }
static bool on_key(pn_core_t *c, void *st, pn_gesture_t g, uint32_t ms) { (void)c; (void)ms; return lpg_key(st, g); }
static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov) { (void)c; (void)ov; lpg_fill(st, m, page); }

const pn_module_t pn_mod_reclib = { .name = "reclib", .state_size = sizeof(reclib_t), .pages = 1ULL << PN_PG_RECORDS | 1ULL << PN_PG_RECORD | 1ULL << PN_PG_TEXT,
    .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = on_intent, .on_key = on_key, .fill = fill };
