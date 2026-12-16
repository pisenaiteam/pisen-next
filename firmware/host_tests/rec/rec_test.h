/* rec_test.h —— 录音的几个测试共用：把盘上的文件当成别人一样拆开，逐包和假麦克风发的比 */
#pragma once
#include "fake.h"
#include "rec/pn_rec_i.h"

typedef struct { uint16_t n; uint8_t d[256]; } pkt_t;
typedef struct {
    bool       has_meta; pn_m_rec_t meta; char schema[24], codec[16];
    int        n_seg; pn_m_segment_t seg[520];
    int        n_mark, n_badline; pn_m_mark_t mark[640]; int mark_dur[640];
    int        n, cap; pkt_t *p;                       /* 全部声音，按先后 */
    int        n_part, n_tmp, n_opus;                  /* 目录里各有几个 */
} tape_t;

/* 测试自己去读盘：装成在录音盘线程里，别算成违规 */
static inline int disk_safe_read(fake_t *f, const char *path, char **b, size_t *n)
{
    int lane = f->cur_lane; bool on = f->mounted[PN_VOL_SD];
    f->cur_lane = PN_LANE_SD; f->mounted[PN_VOL_SD] = true;
    int r = pn_safe_read(&f->port, PN_VOL_SD, path, b, n);
    f->cur_lane = lane; f->mounted[PN_VOL_SD] = on;
    return r;
}

static inline void tape_lines(fake_t *f, const char *path, void (*fn)(tape_t *t, const cJSON *j), tape_t *t)
{
    size_t n; const uint8_t *d = fake_fs_get(f, PN_VOL_SD, path, &n);
    if (!d) return;
    char *s = malloc(n + 1); memcpy(s, d, n); s[n] = 0;
    for (size_t i = 0; i < n; i++) if (!s[i]) s[i] = '\n';
    for (char *p = s, *e; *p; p = e) {
        e = p + strcspn(p, "\n"); if (*e) *e++ = 0;
        cJSON *j = rec_line_ok(p) ? cJSON_Parse(p) : NULL;
        if (j) fn(t, j); else t->n_badline++;
        cJSON_Delete(j);
    }
    free(s);
}
/* 索引只追加：救回来的段排在后面，同一段有两行时听后一行（pn_reclib_sd.c 也是这样读的） */
static inline void tape_seg(tape_t *t, const cJSON *j)
{
    pn_m_segment_t s; int i = t->n_seg;
    if (pn_m_segment_dec(j, &s)) return;
    while (i > 0 && t->seg[i - 1].n > s.n) i--;
    if (i > 0 && t->seg[i - 1].n == s.n) { t->seg[i - 1] = s; return; }
    if (t->n_seg == 520) return;
    memmove(&t->seg[i + 1], &t->seg[i], (size_t)(t->n_seg - i) * sizeof s);
    t->seg[i] = s; t->n_seg++;
}
static inline void tape_mark(tape_t *t, const cJSON *j)
{
    if (t->n_mark >= 640 || pn_m_mark_dec(j, &t->mark[t->n_mark])) return;
    const cJSON *d = cJSON_GetObjectItem(j, "dur_ms");
    t->mark_dur[t->n_mark++] = d ? d->valueint : 0;
}

/* 一段文件：整份都得是好的，校验、大小、时长和索引里写的一样 */
static inline void tape_file(fake_t *f, const char *dir, const char *id, tape_t *t, const pn_m_segment_t *g)
{
    char path[PN_S_URL]; size_t n; pn_rec_ogg_scan_t sc;
    rec_seg_path(path, dir, g->n, "opus");
    const uint8_t *d = fake_fs_get(f, PN_VOL_SD, path, &n);
    if (!d) { PN_FAIL_("索引里有第 %d 段，盘上没有", g->n); return; }
    CHECK_INT(n, g->bytes); CHECK_INT(pn_crc32(0, d, n), g->crc32);
    pn_rec_ogg_scan(d, n, rec_serial(id, g->n), PN_LIM_OPUS_FRAME_MS, &sc);
    CHECK_INT(sc.good, n); CHECK(sc.eos); CHECK_INT(REC_MS(sc.pkts), g->dur_ms);
    pn_rec_ogg_pg_t pg; int page = 0;
    for (size_t at = 0; at < n && pn_rec_ogg_parse(d + at, n - at, &pg) == 1; at += pg.hlen + pg.blen, page++) {
        if (page < 2) continue;                        /* OpusHead、OpusTags */
        const uint8_t *body = d + at + pg.hlen; uint32_t len = 0;
        for (uint32_t i = 27; i < pg.hlen; i++) {
            len += d[at + i];
            if (d[at + i] == 255) continue;
            if (t->n == t->cap) t->p = realloc(t->p, sizeof *t->p * (size_t)(t->cap = t->cap ? t->cap * 2 : 1024));
            t->p[t->n].n = (uint16_t)len; memcpy(t->p[t->n].d, body, PN_MIN(len, 256u)); t->n++;
            body += len; len = 0;
        }
    }
}

/* 读一场。段和段要首尾相接；hole：中间缺了一块的，位置只许往后 */
static inline tape_t *tape_read_(fake_t *f, const char *id, bool hole)
{
    static tape_t t; char dir[PN_S_URL], path[PN_S_URL], *b; size_t n; uint32_t t0 = 0;
    free(t.p); memset(&t, 0, sizeof t);
    CHECK(pn_rec_dir(dir, id));
    PN_FMT(path, "%s/meta.%%c.json", dir);
    if (!disk_safe_read(f, path, &b, &n)) {
        cJSON *j = cJSON_Parse(b);
        t.has_meta = j && !pn_m_rec_dec(j, &t.meta);
        PN_COPY(t.schema, cJSON_GetStringValue(cJSON_GetObjectItem(j, "schema"))); PN_COPY(t.codec, cJSON_GetStringValue(cJSON_GetObjectItem(j, "codec")));
        cJSON_Delete(j); f->port.free(f->port.ctx, b);
    }
    PN_FMT(path, "%s/index.jsonl", dir); tape_lines(f, path, tape_seg, &t);
    PN_FMT(path, "%s/marks.jsonl", dir); tape_lines(f, path, tape_mark, &t);
    for (int i = 0; i < t.n_seg; i++) {
        if (hole) CHECK(t.seg[i].t0_ms >= t0); else CHECK_INT(t.seg[i].t0_ms, t0);
        if (i) CHECK(t.seg[i].n > t.seg[i - 1].n);
        t0 = t.seg[i].t0_ms + t.seg[i].dur_ms;
        tape_file(f, dir, id, &t, &t.seg[i]);
    }
    for (int i = 1; i <= 512; i++) {
        rec_seg_path(path, dir, i, "part"); t.n_part += fake_fs_has(f, PN_VOL_SD, path);
        rec_seg_path(path, dir, i, "tmp"); t.n_tmp += fake_fs_has(f, PN_VOL_SD, path);
        rec_seg_path(path, dir, i, "opus"); t.n_opus += fake_fs_has(f, PN_VOL_SD, path);
        if (i > t.n_seg + 4 && i > 8) break;
    }
    return &t;
}

static inline tape_t *tape_read(fake_t *f, const char *id) { return tape_read_(f, id, false); }

/* 第 at 包起 n 包，就是这次开麦以后的第 seq 包起 n 包 */
static inline void same(const tape_t *t, int at, int n, uint32_t seq)
{
    uint8_t d[256]; int bad = 0;
    for (int i = 0; i < n; i++) {
        size_t k = fake_pkt(seq + (uint32_t)i, PN_MIC_REC, d);
        if (at + i >= t->n || t->p[at + i].n != k || memcmp(t->p[at + i].d, d, k)) { if (!bad++) PN_FAIL_("第 %d 包不对（应是第 %u 包）", at + i, (unsigned)(seq + (uint32_t)i)); }
    }
    pn_checks++;
}

/* 一场存好了的录音：一次开麦、从第 0 包起，一共 n 包 */
static inline tape_t *tape_ok(fake_t *f, const char *id, int n)
{
    tape_t *t = tape_read(f, id);
    CHECK(t->has_meta); CHECK_STR(t->schema, "pisen.rec/1"); CHECK_STR(t->codec, "ogg-opus");
    CHECK_INT(t->meta.state, PNE_REC_STATE_SAVED); CHECK_INT(t->meta.dur_ms, REC_MS(t->n)); CHECK_INT(t->meta.segs, t->n_seg ? t->seg[t->n_seg - 1].n : 0);
    uint32_t bytes = 0; for (int i = 0; i < t->n_seg; i++) bytes += t->seg[i].bytes;
    CHECK_INT(t->meta.bytes, bytes);
    CHECK_INT(t->n_part, 0); CHECK_INT(t->n_tmp, 0); CHECK_INT(t->n_opus, t->n_seg); CHECK_INT(t->n_badline, 0);
    if (n >= 0) { CHECK_INT(t->n, n); same(t, 0, n, 0); }
    return t;
}

static inline fake_t *rig(void) { fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); fake_run(f, 3000); return f; }
static inline int mic_n(fake_t *f) { return (int)f->mic[PN_MIC_REC].n; }
static inline bool mic_on_(fake_t *f) { return f->mic[PN_MIC_REC].on; }
static inline void bus(fake_t *f, pn_bus_id_t id, int n) { pn_bus(f->c, id, n, NULL); fake_settle(f); }

/* 什么都不剩：没有在收尾的、麦关着、灯灭了、该松开的都松开了 */
static inline void clean(fake_t *f)
{
    rec_t *s = rec_of(f->c);
    CHECK(!s->cur); CHECK(!s->job); CHECK(!s->mic); CHECK(!mic_on_(f)); CHECK(!pn_rec_on(f->c)); CHECK(pn_rec_idle(f->c));
    for (const rec_take_t *t = s->takes; t; t = t->next) CHECK(t == s->last && t->ph == TK_DONE);
    CHECK_INT(f->sv.led[PN_LED_REC], PN_LED_OFF); CHECK_INT(f->sv.n_no_sleep, 0); CHECK_INT(f->sv.n_settling, 0); CHECK_INT(f->open_files, 0);
    CHECK(!s->t_pump.on); CHECK(!s->t_level.on); CHECK(!s->t_retry.on); CHECK(!s->t_arm.on); CHECK(!s->cap.h); CHECK(!f->sv.voice[PN_MIC_LISTEN].on);
}

static inline const char *jstr(const cJSON *j, const char *k) { const char *s = j ? cJSON_GetStringValue(cJSON_GetObjectItem(j, k)) : NULL; return s ? s : ""; }
static inline double jnum(const cJSON *j, const char *k) { const cJSON *v = j ? cJSON_GetObjectItem(j, k) : NULL; return cJSON_IsNumber(v) ? v->valuedouble : -1; }
