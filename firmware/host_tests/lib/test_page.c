/* 记录列表、一条记录、听记全文三页：画面上的字、按键、点击 */
#include "lib_t.h"

#define A1 "r261126-1305-00a1"
#define A2 "r261125-0900-00a2"
#define A3 "r261124-0900-00a3"
#define M2 "{\"id\":\"" A1 "\",\"rev\":2,\"title\":\"产品评审\",\"lines\":[\"定了 12 月 8 日出样\",\"外壳改磨砂\",\"下周三再过一遍\"],\"todos\":[{\"idx\":0,\"title\":\"联系打样厂\",\"who\":\"王敏\"},{\"idx\":3,\"title\":\"更新报价\",\"due\":1795750000}],\"pages\":3,\"n_utt\":30,\"spks\":[{\"n\":1,\"name\":\"王敏\"},{\"n\":3,\"name\":\"老陈\"}]}"

static char g_q[4096];
#define Q(...) (PN_FMT(g_q, __VA_ARGS__), g_q)
static const pn_records_vm_t *recs(fake_t *f) { fake_settle(f); return &fake_m(f)->records; }
static const pn_record_vm_t *one(fake_t *f) { fake_settle(f); return &fake_m(f)->record; }
static const pn_text_vm_t *txt(fake_t *f) { fake_settle(f); return &fake_m(f)->text; }
static pn_page_t page(fake_t *f) { return pn_page(f->c); }
static void go(fake_t *f, pn_page_t p, const char *arg) { fake_in(f, PN_IN_GO, p, 0, arg); }
static const pn_row_vm_t *row(const pn_records_vm_t *v, const char *id) { for (int i = 0; i < v->n; i++) if (!strcmp(v->rows[i].id, id)) return &v->rows[i]; return NULL; }
/* 点一行：照界面 row.c 的规矩，PLAIN 点不动；arg 为 0 时发这一页自己的意图 */
static void tap(fake_t *f, const pn_row_vm_t *r) { REQUIRE(r); CHECK(r->kind != PN_ROW_PLAIN && r->kind != PN_ROW_HEADER); CHECK_INT(r->arg, 0); char id[PN_S_NAME]; PN_COPY(id, r->id); fake_in(f, PN_IN_REC_OPEN, 0, 0, id); }
static pn_m_rec_t local(fake_t *f, uint8_t kind, int64_t start, const char *title, const char *body)
{
    pn_m_rec_t r; memset(&r, 0, sizeof r); r.kind = kind; r.start = start; PN_COPY(r.title, title); CHECK_INT(pn_lib_add(f->c, &r, body), PN_OK); fake_settle(f);
    return r;
}
/* 一场录好、三句话也来了的会议 */
static fake_t *boot_meeting(void) { fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 2, .pk = 1000, .title = "周会" }); RPC_OK(f, "minutes_put", M2); RPC_OK(f, "rec_state_put", "{\"id\":\"" A1 "\",\"state\":\"ready\"}"); return f; }
static void text_put(fake_t *f, const char *id, int rev, int pg, int pages, int n, const char *tag)
{
    char *s = malloc(16384); int k = snprintf(s, 16384, "{\"id\":\"%s\",\"rev\":%d,\"page\":%d,\"pages\":%d,\"items\":[", id, rev, pg, pages);
    for (int i = 0; i < n; i++) k += snprintf(s + k, 16384 - (size_t)k, "%s{\"i\":%d,\"t0_ms\":%d,\"spk\":%d,\"text\":\"%s第 %d 句\"%s}", i ? "," : "", pg * 12 + i, (pg * 12 + i) * 61000, i % 4, tag, pg * 12 + i, i == 1 ? ",\"mark\":true" : "");
    snprintf(s + k, 16384 - (size_t)k, "]}"); RPC_OK(f, "text_put", s); free(s);
}

/* ==================== 列表 ==================== */

PN_TEST(rows_say_what_they_are)
{
    fake_t *f = t_boot();
    go(f, PN_PG_RECORDS, NULL); const pn_records_vm_t *v = recs(f);
    CHECK_INT(v->total, 0); CHECK_INT(v->n, 0); CHECK_STR(v->empty, "还没有记录 · 按住左键就能录一段"); CHECK_INT(v->filter, -1); CHECK(!v->more);
    t_add(f, &(t_rec_t){ .id = A1, .segs = 2, .title = "产品评审" });
    pn_m_rec_t m = local(f, PNE_REC_KIND_MEMO, T0 - 7200, "", "记得带样机"), c = local(f, PNE_REC_KIND_CHAT, T0 - 86400, "明天天气", "明天多云，12 到 18 度"), p = local(f, PNE_REC_KIND_CALL, T0 - 2 * 86400, "+86 138-0000-1234", "约了周五三点看样机"), p2 = local(f, PNE_REC_KIND_CALL, T0 - 3 * 86400, "张工 3 号线", "");
    v = recs(f); CHECK_INT(v->total, 5); CHECK_INT(v->n, 5); CHECK_STR(v->empty, ""); CHECK(!v->more);
    /* 从新到旧 */
    const char *want[] = { A1, m.id, c.id, p.id, p2.id }; for (int i = 0; i < 5; i++) CHECK_STR(v->rows[i].id, want[i]);
    const pn_row_vm_t *r = &v->rows[0]; CHECK_STR(r->badge, "纪"); CHECK_STR(r->title, "产品评审"); CHECK_STR(r->sub, "等手机来取 · 13:05"); CHECK_INT(r->kind, PN_ROW_NAV); CHECK_INT(r->icon, PN_IC_DOC); CHECK_INT(r->pct, 0);
    r = &v->rows[1]; CHECK_STR(r->badge, "记"); CHECK_STR(r->title, "记得带样机"); CHECK_STR(r->sub, "闪记 · 12:05");        /* 没起标题的，拿内容当标题 */
    r = &v->rows[2]; CHECK_STR(r->badge, "聊"); CHECK_STR(r->title, "明天天气"); CHECK_STR(r->sub, "对话 · 昨天 14:05");
    r = &v->rows[3]; CHECK_STR(r->badge, "通"); CHECK_STR(r->title, "尾号 1234"); CHECK_STR(r->sub, "通话 · 11月24日");         /* 屏上不露整个号码 */
    CHECK_STR(v->rows[4].title, "张工 3 号线");                                                                              /* 带数字的名字不是号码 */
    /* 筛选 */
    fake_in(f, PN_IN_REC_FILTER, PNE_REC_KIND_CALL, 0, ""); v = recs(f); CHECK_INT(v->filter, PNE_REC_KIND_CALL); CHECK_INT(v->total, 2); CHECK_STR(v->rows[0].id, p.id);
    fake_in(f, PN_IN_REC_FILTER, 9, 0, ""); CHECK_INT(recs(f)->filter, PNE_REC_KIND_CALL); fake_in(f, PN_IN_REC_FILTER, -2, 0, ""); CHECK_INT(recs(f)->filter, PNE_REC_KIND_CALL);
    RPC_OK(f, "rec_remove", Q("{\"id\":\"%s\"}", p.id)); RPC_OK(f, "rec_remove", Q("{\"id\":\"%s\"}", p2.id)); CHECK_STR(recs(f)->empty, "还没有通话"); CHECK_INT(recs(f)->n, 0);
    static const char *const E[] = { "还没有纪要 · 按住左键就能录一段", "还没有闪记 · 按住 AI 键说一句就能记", "还没有对话" };
    RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\"}"); RPC_OK(f, "rec_remove", Q("{\"id\":\"%s\"}", m.id)); RPC_OK(f, "rec_remove", Q("{\"id\":\"%s\"}", c.id)); for (int i = 0; i < 3; i++) { fake_in(f, PN_IN_REC_FILTER, i, 0, ""); CHECK_STR(recs(f)->empty, E[i]); }
    /* 换到别的页再回来，从「全部」开始 */
    go(f, PN_PG_STORAGE, NULL); go(f, PN_PG_RECORDS, NULL); CHECK_INT(recs(f)->filter, -1);
    fake_free(f);
}

PN_TEST(state_words)
{
    static const struct { const char *put; const char *on, *off; uint8_t tone; bool busy; int pct; } S[] = {
        { "\"state\":\"uploading\"", "正在传", "连上手机后继续", PN_TONE_ACCENT, true, 0 }, { "\"state\":\"uploading\",\"pct\":42", "正在传 42%", "连上手机后继续", PN_TONE_ACCENT, true, 42 },
        { "\"state\":\"transcribing\"", "正在转成文字", "正在转成文字", PN_TONE_ACCENT, true, 0 }, { "\"state\":\"summarizing\"", "正在整理…", "正在整理…", PN_TONE_ACCENT, true, 0 },
        { "\"state\":\"failed\",\"err\":\"upstream\"", "没整理成，原声在", "没整理成，原声在", PN_TONE_WARN, false, 0 }, { "\"state\":\"ready\"", "", "", PN_TONE_T2, false, 0 },
        /* 手机给的是原因名。要用户去手机上弄的四种各说各的 */
        { "\"state\":\"failed\",\"err\":\"notConfigured\"", "填好语音服务后能整理", "填好语音服务后能整理", PN_TONE_WARN, false, 0 }, { "\"state\":\"failed\",\"err\":\"auth\"", "手机上的服务要重新登录", "手机上的服务要重新登录", PN_TONE_WARN, false, 0 },
        { "\"state\":\"failed\",\"err\":\"denied\"", "手机上的服务没开通", "手机上的服务没开通", PN_TONE_WARN, false, 0 }, { "\"state\":\"failed\",\"err\":\"quota\"", "手机上的服务额度用完了", "手机上的服务额度用完了", PN_TONE_WARN, false, 0 },
    };
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 });
    for (size_t i = 0; i < PN_ARRAY_LEN(S); i++) {
        RPC_OK(f, "rec_state_put", Q("{\"id\":\"" A1 "\",%s}", S[i].put));
        for (int on = 1; on >= 0; on--) {
            f->sv.linked = on; pn_bus(f->c, PN_BUS_SESSION, on, NULL);
            go(f, PN_PG_RECORD, A1); const pn_record_vm_t *v = one(f); const char *want = on ? S[i].on : S[i].off;
            CHECK_STR(v->state, want); CHECK_INT(v->busy, S[i].busy && (on || i >= 2)); CHECK_INT(v->state_tone, v->busy ? PN_TONE_ACCENT : S[i].tone == PN_TONE_WARN ? PN_TONE_WARN : PN_TONE_T2);
            go(f, PN_PG_RECORDS, NULL); const pn_row_vm_t *r = row(recs(f), A1); REQUIRE(r); CHECK_STR(r->sub, Q("%s · 13:05", want[0] ? want : "纪要")); CHECK_INT(r->pct, on ? S[i].pct : 0); CHECK_INT(r->tone, S[i].tone == PN_TONE_ACCENT && !on && i < 2 ? PN_TONE_T2 : S[i].tone);
        }
        f->sv.linked = true;
    }
    /* 刚录好：连着等手机来取；用户关了自动同步就说只存在背夹里；没连就说连上再继续 */
    t_add(f, &(t_rec_t){ .id = A2, .segs = 1, .start = T0 - 60 }); go(f, PN_PG_RECORD, A2); CHECK_STR(one(f)->state, "等手机来取");
    f->sv.set.rec_sync = false; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); CHECK_STR(one(f)->state, "只存在背夹里"); f->sv.linked = false; pn_bus(f->c, PN_BUS_SESSION, 0, NULL); CHECK_STR(one(f)->state, "连上手机后继续"); CHECK_STR(one(f)->foot, "");      /* 还没有文字，不提「改文字」 */
    /* 没同意上云：手机只说「存好了」，为什么停在这里要由背夹说 */
    f->sv.linked = true; f->sv.set.cloud_ok = false; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); CHECK_STR(one(f)->state, "只存在背夹里"); f->sv.set.rec_sync = true; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); CHECK_STR(one(f)->state, "等你在手机上同意转写");
    f->sv.set.rec_sync = false; RPC_OK(f, "rec_ack", Q("{\"id\":\"" A2 "\",\"seg\":1,\"crc32\":%u}", (unsigned)t_seg_crc(f, A2, 1))); CHECK_STR(one(f)->state, "等你在手机上同意转写"); f->sv.set.cloud_ok = f->sv.set.rec_sync = true; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); CHECK_STR(one(f)->state, "等手机整理");
    /* 声音清掉了、没转成文字的：有没有原声要说对 */
    f->sv.linked = true; lib_rec_t *e = lib_find_e(lib(f->c), A1); RPC_OK(f, "rec_state_put", "{\"id\":\"" A1 "\",\"state\":\"failed\"}"); e->r.audio = PNE_AUDIO_WHERE_NONE; go(f, PN_PG_RECORD, A1); CHECK_STR(one(f)->state, "没整理成"); CHECK(!one(f)->main.on); CHECK_STR(one(f)->foot, "声音已经不在了"); e->r.audio = PNE_AUDIO_WHERE_PHONE; go(f, PN_PG_RECORD, A1); CHECK_STR(one(f)->state, "没整理成，原声在");
    go(f, PN_PG_RECORDS, NULL); CHECK_STR(row(recs(f), A1)->sub, "没整理成，原声在 · 13:05 · 声音在手机");
    fake_free(f);
}

PN_TEST(window_slides)
{
    fake_t *f = t_boot();
    for (int i = 0; i < 70; i++) { pn_m_rec_t r; memset(&r, 0, sizeof r); r.kind = PNE_REC_KIND_MEMO; r.start = T0 - i * 60; PN_FMT(r.id, "m-%02d", i); pn_lib_add(f->c, &r, Q("第 %d 条", i)); fake_settle(f); fake_push_clear(f); }
    go(f, PN_PG_RECORDS, NULL); const pn_records_vm_t *v = recs(f); CHECK_INT(v->n, 20); CHECK_INT(v->total, 70); CHECK(v->more); CHECK_STR(v->rows[19].id, "m-19");
    fake_in(f, PN_IN_SCROLL_END, PN_PG_RECORDS, 0, ""); v = recs(f); CHECK_INT(v->n, 39); CHECK_STR(v->rows[0].id, "m-00"); CHECK_STR(v->rows[38].id, "m-38"); CHECK(v->more);
    /* 窗口装不下了：整个往下滑，上面留一行回去的路 */
    fake_in(f, PN_IN_SCROLL_END, PN_PG_RECORDS, 0, ""); v = recs(f); CHECK_INT(v->n, 40); CHECK_STR(v->rows[0].title, "看更近的"); CHECK_STR(v->rows[1].id, "m-20"); CHECK_STR(v->rows[39].id, "m-58"); CHECK(v->more);
    fake_in(f, PN_IN_SCROLL_END, PN_PG_RECORDS, 0, ""); v = recs(f); CHECK_INT(v->n, 31); CHECK_STR(v->rows[1].id, "m-40"); CHECK_STR(v->rows[30].id, "m-69"); CHECK(!v->more);
    fake_in(f, PN_IN_SCROLL_END, PN_PG_RECORDS, 0, ""); CHECK_STR(recs(f)->rows[1].id, "m-40");                              /* 到底了不再动 */
    /* 看完一条回来还在原来的地方 */
    tap(f, row(recs(f), "m-45")); CHECK_INT(page(f), PN_PG_RECORD); CHECK_STR(one(f)->id, "m-45"); fake_in(f, PN_IN_BACK, 0, 0, ""); CHECK_INT(page(f), PN_PG_RECORDS); CHECK_STR(recs(f)->rows[1].id, "m-40");
    tap(f, &recs(f)->rows[0]); CHECK_STR(recs(f)->rows[1].id, "m-20"); tap(f, &recs(f)->rows[0]); CHECK_STR(recs(f)->rows[0].id, "m-00"); CHECK_INT(recs(f)->n, 39);
    /* 滑到后面时手机删了一大片：不能停在空白上 */
    fake_in(f, PN_IN_SCROLL_END, PN_PG_RECORDS, 0, ""); fake_in(f, PN_IN_SCROLL_END, PN_PG_RECORDS, 0, ""); CHECK_STR(recs(f)->rows[1].id, "m-40"); for (int i = 30; i < 70; i++) { RPC_OK(f, "rec_remove", Q("{\"id\":\"m-%02d\"}", i)); fake_push_clear(f); } v = recs(f); CHECK_INT(v->n, 30); CHECK_STR(v->rows[0].id, "m-00"); CHECK(!v->more);
    /* 点的那一条刚被手机删了：留在原页，行没了 */
    char gone[PN_S_ID]; PN_COPY(gone, "m-05"); lib_delete(f->c, gone, true); fake_in(f, PN_IN_REC_OPEN, 0, 0, gone); CHECK_INT(page(f), PN_PG_RECORDS); CHECK(!row(recs(f), gone)); CHECK_INT(recs(f)->total, 29);
    go(f, PN_PG_STORAGE, NULL); go(f, PN_PG_RECORDS, NULL); CHECK_INT(recs(f)->n, 20);
    fake_free(f);
}

/* ==================== 一条 ==================== */

PN_TEST(meeting_page)
{
    fake_t *f = boot_meeting(); go(f, PN_PG_RECORDS, NULL); tap(f, row(recs(f), A1));
    const pn_record_vm_t *v = one(f); CHECK_INT(page(f), PN_PG_RECORD); CHECK_STR(v->id, A1); CHECK_INT(v->kind, PN_RK_MEETING);
    CHECK_STR(v->kicker, "纪要 · 13:05 · 2 分钟"); CHECK_STR(v->title, "产品评审"); CHECK_INT(v->n_lines, 3); CHECK_STR(v->lines[0], "定了 12 月 8 日出样"); CHECK_STR(v->lines[2], "下周三再过一遍"); CHECK_STR(v->body, ""); CHECK_STR(v->state, ""); CHECK(!v->busy);
    CHECK_STR(v->main.label, "看全文 · 30 句"); CHECK(v->main.on); CHECK_STR(v->alt.label, "转成待办 · 2"); CHECK(v->alt.on);
    CHECK(v->can_play); CHECK(!v->playing); CHECK_INT(v->dur_ms, 120000); CHECK_STR(v->pos_text, "00:00"); CHECK_STR(v->dur_text, "02:00");
    CHECK_STR(v->foot, "AI 生成 · 改文字去手机");                                                                              /* docs/08 §13：大模型写的要标 */
    /* 左键和白钮是同一件事 */
    CHECK(fake_gesture(f, PN_G_LEFT, 0)); CHECK_INT(page(f), PN_PG_TEXT); fake_in(f, PN_IN_BACK, 0, 0, "");
    /* 手机把声音收齐、背夹清掉以后 */
    for (int i = 1; i <= 2; i++) RPC_OK(f, "rec_ack", Q("{\"id\":\"" A1 "\",\"seg\":%d,\"crc32\":%u}", i, (unsigned)t_seg_crc(f, A1, i))); CHECK_STR(one(f)->foot, "AI 生成 · 改文字去手机");
    cJSON_Delete(t_get(f, "fs_clean", "{\"dry\":false}")); v = one(f); CHECK(!v->can_play); CHECK_STR(v->foot, "AI 生成 · 原声在手机 App · 改文字也去手机"); CHECK_STR(v->dur_text, "");
    fake_in(f, PN_IN_REC_PLAY, 1, 0, A1); CHECK_STR(one(f)->foot, "声音在手机上，去手机听"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); fake_run(f, 4100); CHECK_STR(one(f)->foot, "AI 生成 · 原声在手机 App · 改文字也去手机");
    /* 还没整理出来的：没有三句话就不标，能发到手机 */
    t_add(f, &(t_rec_t){ .id = A2, .segs = 1, .start = T0 - 86400, .title = "", .pk = 500 }); go(f, PN_PG_RECORD, A2); v = one(f); CHECK_STR(v->title, "一段录音"); CHECK_STR(v->kicker, "纪要 · 昨天 14:05 · 30 秒"); CHECK_INT(v->n_lines, 0); CHECK_STR(v->main.label, ""); CHECK(!v->main.on); CHECK_STR(v->alt.label, "发到手机"); CHECK_STR(v->foot, ""); CHECK(!fake_gesture(f, PN_G_LEFT, 0));
    /* 正在录的那一场：没有按钮，不能放 */
    f->sv.rec_on = true; f->sv.rec_idle = false; PN_COPY(f->sv.rec_id, A3); pn_m_rec_t r = { .kind = PNE_REC_KIND_MEETING, .start = T0, .clock = true, .state = PNE_REC_STATE_RECORDING, .dur_ms = 5000 }; PN_COPY(r.id, A3); PN_COPY(r.title, "正在开的会"); pn_lib_put(f->c, &r);
    go(f, PN_PG_RECORD, A3); v = one(f); CHECK_STR(v->state, "录音中"); CHECK(!v->main.on && !v->alt.on); CHECK_STR(v->alt.label, ""); CHECK(!v->can_play); CHECK_STR(v->foot, "");
    fake_free(f);
}

PN_TEST(other_kinds)
{
    fake_t *f = t_boot(); pn_m_rec_t m = local(f, PNE_REC_KIND_MEMO, T0 - 300, "", "记得带样机"), c = local(f, PNE_REC_KIND_CHAT, T0 - 400, "明天天气", "明天多云，12 到 18 度"), p = { .kind = PNE_REC_KIND_CALL, .start = T0 - 500, .dur_ms = 75000 };
    PN_COPY(p.title, "13800001234"); pn_lib_add(f->c, &p, "约了周五三点看样机"); fake_settle(f);
    go(f, PN_PG_RECORD, m.id); const pn_record_vm_t *v = one(f); CHECK_INT(v->kind, PN_RK_MEMO); CHECK_STR(v->kicker, "闪记 · 14:00"); CHECK_STR(v->body, "记得带样机"); CHECK_STR(v->main.label, "转成待办"); CHECK_STR(v->alt.label, "发到手机"); CHECK_STR(v->foot, ""); CHECK(!v->can_play); CHECK_INT(v->n_lines, 0);
    go(f, PN_PG_RECORD, c.id); v = one(f); CHECK_INT(v->kind, PN_RK_CHAT); CHECK_STR(v->title, "明天天气"); CHECK_STR(v->body, "明天多云，12 到 18 度"); CHECK_STR(v->main.label, "发到手机"); CHECK_STR(v->alt.label, ""); CHECK_STR(v->foot, "回答由 AI 生成，可能有错");
    go(f, PN_PG_RECORD, p.id); v = one(f); CHECK_INT(v->kind, PN_RK_CALL); CHECK_STR(v->title, "尾号 1234"); CHECK_STR(v->kicker, "通话 · 13:56 · 1 分钟"); CHECK_STR(v->main.label, "回拨"); CHECK_STR(v->alt.label, "转成待办"); CHECK_STR(v->foot, "摘要由 AI 生成，可能有错");
    /* 整个画面里都没有完整号码 */
    cJSON *d = fake_dump(f); char *s = cJSON_PrintUnformatted(d); CHECK(!strstr(s, "13800001234")); CHECK(strstr(s, "尾号 1234")); cJSON_free(s); cJSON_Delete(d);
    /* 次钮在这一页才管；有弹层时让给弹层 */
    pn_ov_open(f->c, PN_OV_CC); fake_in(f, PN_IN_SECONDARY, 0, 0, ""); CHECK_INT(f->sv.n_todo, 0); pn_ov_close(f->c); fake_in(f, PN_IN_SECONDARY, 0, 0, ""); CHECK_INT(f->sv.n_todo, 1);
    fake_free(f);
}

PN_TEST(todos_only_once)
{
    fake_t *f = boot_meeting(); go(f, PN_PG_RECORD, A1); fake_push_clear(f);
    fake_in(f, PN_IN_SECONDARY, 0, 0, ""); CHECK_INT(f->sv.n_todo, 2);
    const pn_m_todo_t *t = pn_todo_find(f->c, "mt-261126-1305-00a1-0"), *t2 = pn_todo_find(f->c, "mt-261126-1305-00a1-3"); REQUIRE(t && t2);                      /* 编号规则：docs/07 §16 */
    CHECK_STR(t->title, "联系打样厂"); CHECK_STR(t->assignee, "王敏"); CHECK_INT(t->src.type, PNE_SRC_TYPE_MINUTES); CHECK_STR(t->src.ref, "meeting:" A1); CHECK(!(t->has & PN_M_TODO_HAS_DUE)); CHECK_INT(t2->due, 1795750000); CHECK_STR(t2->title, "更新报价");
    const cJSON *p = fake_push(f, "mtodo_add", 0); REQUIRE(p); CHECK_STR(pn_js(p, "id", ""), A1); CHECK_INT(t_len(p, "idx"), 2); CHECK_INT(t_i(p, "idx", 0)->valueint, 0); CHECK_INT(t_i(p, "idx", 1)->valueint, 3);
    const pn_record_vm_t *v = one(f); CHECK_STR(v->foot, "加了 2 条待办"); CHECK_STR(v->alt.label, "已转成待办"); CHECK(!v->alt.on); CHECK_INT(f->sv.last_fx, PN_HAP_DONE);
    /* 再按：不重复加，也不再推 */
    fake_in(f, PN_IN_SECONDARY, 0, 0, ""); fake_in(f, PN_IN_REC_TODOS, 0, 0, ""); CHECK_INT(f->sv.n_todo, 2); CHECK_INT(fake_push_n(f, "mtodo_add"), 1); CHECK_STR(one(f)->foot, "都加过了");
    /* 重新整理出来一版：加过的还是加过，多出来的一条能加 */
    RPC_OK(f, "minutes_put", "{\"id\":\"" A1 "\",\"rev\":3,\"title\":\"产品评审\",\"lines\":[\"一\"],\"todos\":[{\"idx\":0,\"title\":\"联系打样厂\"},{\"idx\":3,\"title\":\"更新报价\"},{\"idx\":4,\"title\":\"订会议室\"}],\"pages\":0}"); fake_run(f, 4100); CHECK_STR(one(f)->alt.label, "转成待办 · 1");
    fake_in(f, PN_IN_SECONDARY, 0, 0, ""); CHECK_INT(f->sv.n_todo, 3); CHECK_STR(one(f)->foot, "加了 1 条待办"); CHECK_INT(t_len(fake_push(f, "mtodo_add", 1), "idx"), 1);
    /* 重启后还记得 */
    fake_run(f, 2000); fake_reboot(f); fake_run(f, 1000); go(f, PN_PG_RECORD, A1); CHECK_STR(one(f)->alt.label, "已转成待办");
    /* 手机那边先加过的（added），这边不再加 */
    t_add(f, &(t_rec_t){ .id = A2, .segs = 1, .start = T0 - 90000 }); RPC_OK(f, "minutes_put", "{\"id\":\"" A2 "\",\"rev\":1,\"title\":\"\",\"lines\":[\"一\"],\"todos\":[{\"idx\":0,\"title\":\"甲\",\"added\":true},{\"idx\":1,\"title\":\"乙\"}],\"pages\":0}"); go(f, PN_PG_RECORD, A2); CHECK_STR(one(f)->alt.label, "转成待办 · 1"); CHECK_INT(pn_lib_todos_add(f->c, A2), 1); CHECK(!pn_todo_find(f->c, "mt-261125-0900-00a2-0")); CHECK(pn_todo_find(f->c, "mt-261125-0900-00a2-1") != NULL);
    /* 待办满了：不算加过，腾出地方还能再点 */
    t_add(f, &(t_rec_t){ .id = A3, .segs = 1, .start = T0 - 180000 }); RPC_OK(f, "minutes_put", "{\"id\":\"" A3 "\",\"rev\":1,\"title\":\"\",\"lines\":[\"一\"],\"todos\":[{\"idx\":0,\"title\":\"丙\"}],\"pages\":0}"); int n = f->sv.n_todo; f->sv.n_todo = 16; for (int i = n; i < 16; i++) PN_FMT(f->sv.todo[i].id, "x-%d", i); CHECK_INT(pn_lib_todos_add(f->c, A3), 0); go(f, PN_PG_RECORD, A3); CHECK_STR(one(f)->alt.label, "转成待办 · 1"); f->sv.n_todo = n; CHECK_INT(pn_lib_todos_add(f->c, A3), 1);
    /* 闪记和通话整条转一条；没连手机也能加，连上后照样告诉手机 */
    f->sv.linked = false; fake_push_clear(f); pn_m_rec_t m = local(f, PNE_REC_KIND_MEMO, T0 - 300, "", "记得带样机"), c = local(f, PNE_REC_KIND_CALL, T0 - 200, "王敏", "周五三点"); go(f, PN_PG_RECORD, m.id); CHECK(fake_gesture(f, PN_G_LEFT, 0)); t = pn_todo_find(f->c, Q("mt-%s-0", m.id + 1)); REQUIRE(t); CHECK_STR(t->title, "记得带样机"); CHECK_INT(t->src.type, PNE_SRC_TYPE_VOICE); CHECK_STR(t->src.ref, Q("memo:%s", m.id)); CHECK_STR(one(f)->main.label, "已转成待办"); CHECK(!one(f)->main.on); CHECK(!fake_gesture(f, PN_G_LEFT, 0));
    go(f, PN_PG_RECORD, c.id); fake_in(f, PN_IN_SECONDARY, 0, 0, ""); t = pn_todo_find(f->c, Q("mt-%s-0", c.id + 1)); REQUIRE(t); CHECK_STR(t->title, "王敏"); CHECK_INT(t->src.type, PNE_SRC_TYPE_CALL); CHECK_INT(fake_push_n(f, "mtodo_add"), 2);
    CHECK_INT(pn_lib_todos_add(f->c, "r-none"), 0); CHECK_INT(pn_lib_todos_add(f->c, ""), 0);
    fake_free(f);
}

PN_TEST(delete_asks_first)
{
    fake_t *f = boot_meeting(); go(f, PN_PG_RECORDS, NULL); tap(f, row(recs(f), A1)); fake_push_clear(f);
    /* 手机还没有声音：说重话；选「留着」什么都不变 */
    fake_in(f, PN_IN_REC_DELETE, 0, 0, A1); REQUIRE(f->sv.confirm_on); CHECK_STR(f->sv.confirm_title, "这段录音还没传到手机，要删吗"); CHECK_HAS(f->sv.confirm_body, "7 天"); CHECK_STR(f->sv.confirm_yes, "删除"); CHECK_INT(f->sv.confirm.tone, PN_TONE_DANGER);
    fake_answer(f, false); CHECK(pn_lib_find(f->c, A1)); CHECK_INT(page(f), PN_PG_RECORD); CHECK_INT(f->sv.n_push, 0);
    /* 删除：回到列表，手机收到，目录进回收站 */
    fake_in(f, PN_IN_REC_DELETE, 0, 0, ""); REQUIRE(f->sv.confirm_on); fake_answer(f, true); fake_run(f, 2000); CHECK_INT(page(f), PN_PG_RECORDS); CHECK(!row(recs(f), A1)); const cJSON *p = fake_push(f, "rec_evt", -1); REQUIRE(p); CHECK_STR(pn_js(t_at(p, "rec"), "state", ""), "trashed"); CHECK_INT(t_fs_n(f, "trash"), 1); CHECK(!fake_fs_has(f, PN_VOL_SD, "rec/202611/" A1));
    /* 手机已经有了的：说轻话 */
    t_add(f, &(t_rec_t){ .id = A2, .segs = 1, .start = T0 - 90000 }); RPC_OK(f, "rec_ack", Q("{\"id\":\"" A2 "\",\"seg\":1,\"crc32\":%u}", (unsigned)t_seg_crc(f, A2, 1))); go(f, PN_PG_RECORD, A2); fake_in(f, PN_IN_REC_DELETE, 0, 0, A2); CHECK_STR(f->sv.confirm_title, "删掉这条记录？"); fake_answer(f, false);
    /* 确认卡开着的时候手机先删了：按「删除」不出错 */
    fake_in(f, PN_IN_REC_DELETE, 0, 0, A2); RPC_OK(f, "rec_remove", "{\"id\":\"" A2 "\"}"); fake_answer(f, true); CHECK(!pn_lib_find(f->c, A2));
    /* 正在录的不问、不删；确认卡开着时开始录的也不删 */
    t_add(f, &(t_rec_t){ .id = A3, .segs = 1, .start = T0 - 180000 }); go(f, PN_PG_RECORD, A3); fake_in(f, PN_IN_REC_DELETE, 0, 0, A3); REQUIRE(f->sv.confirm_on); f->sv.rec_on = true; PN_COPY(f->sv.rec_id, A3); fake_answer(f, true); CHECK(pn_lib_find(f->c, A3)); CHECK_STR(one(f)->foot, "正在录，停下再删"); CHECK_INT(page(f), PN_PG_RECORD);
    fake_in(f, PN_IN_REC_DELETE, 0, 0, A3); CHECK(!f->sv.confirm_on); CHECK_STR(one(f)->foot, "正在录，停下再删"); f->sv.rec_on = false;
    /* 不存在的编号 */
    fake_in(f, PN_IN_REC_DELETE, 0, 0, "r-none"); CHECK(!f->sv.confirm_on);
    fake_free(f);
}

/* 请手机办的事后来怎么样了。重新整理没成，别的模块都不会说，只有这一页说 */
static void act_is(fake_t *f, int no, uint8_t st, const char *text) { pn_act_t *a = &f->sv.act[no - 1]; a->no = (uint32_t)no; a->st = st; PN_COPY(a->text, text); pn_bus(f->c, PN_BUS_ACT, no, NULL); fake_settle(f); }
PN_TEST(phone_says_how_it_went)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); t_add(f, &(t_rec_t){ .id = A2, .segs = 1, .start = T0 - 60 }); RPC_OK(f, "rec_state_put", "{\"id\":\"" A1 "\",\"state\":\"failed\"}"); go(f, PN_PG_RECORD, A1);
    fake_gesture(f, PN_G_LEFT, 0); fake_run(f, 4100); CHECK_STR(one(f)->foot, ""); act_is(f, 1, PNE_ACT_ST_RUNNING, "手机正在办"); CHECK_STR(one(f)->foot, ""); act_is(f, 1, PNE_ACT_ST_FAILED, "原声已经不在了，没法再整理。"); CHECK_STR(one(f)->foot, "原声已经不在了，没法再整理。"); fake_run(f, 4100); CHECK_STR(one(f)->foot, "");
    act_is(f, 1, PNE_ACT_ST_FAILED, "又说一遍"); CHECK_STR(one(f)->foot, "");                                                          /* 说过就不再说 */
    fake_gesture(f, PN_G_LEFT, 0); act_is(f, 2, PNE_ACT_ST_SUCCESS, "办好了"); CHECK_STR(one(f)->foot, "手机正在重新整理"); fake_run(f, 4100);
    /* 发到手机：苹果手机在后台打不开页面，要用户点一下通知 */
    fake_in(f, PN_IN_SECONDARY, 0, 0, ""); act_is(f, 3, PNE_ACT_ST_NEED_PHONE, "点一下通知"); CHECK_STR(one(f)->foot, "去手机上点一下通知"); fake_in(f, PN_IN_SECONDARY, 0, 0, ""); act_is(f, 4, PNE_ACT_ST_HANDED_OFF, "已在手机上打开"); CHECK_STR(one(f)->foot, "已在手机上打开");
    /* 换到另一条：上一条的话、上一条的结果都不带过来 */
    go(f, PN_PG_RECORD, A2); CHECK_STR(one(f)->foot, ""); fake_in(f, PN_IN_SECONDARY, 0, 0, ""); go(f, PN_PG_RECORD, A1); act_is(f, 5, PNE_ACT_ST_FAILED, "没打开"); CHECK_STR(one(f)->foot, "");
    fake_free(f);
}

PN_TEST(buttons_ask_the_phone)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); RPC_OK(f, "rec_state_put", "{\"id\":\"" A1 "\",\"state\":\"failed\"}"); go(f, PN_PG_RECORD, A1);
    CHECK_STR(one(f)->main.label, "重新整理"); CHECK(fake_gesture(f, PN_G_LEFT, 0)); CHECK_INT(f->sv.n_act, 1); CHECK_INT(f->sv.act[0].run, PNE_RUN_REC_RETRY); CHECK_STR(f->sv.act[0].ref, A1); CHECK(f->sv.act_confirmed[0]); CHECK_STR(one(f)->foot, "手机正在重新整理"); CHECK_INT(f->sv.last_fx, PN_HAP_DONE);
    fake_in(f, PN_IN_REC_RETRY, 0, 0, A1); CHECK_INT(f->sv.n_act, 2); fake_in(f, PN_IN_SECONDARY, 0, 0, ""); CHECK_INT(f->sv.n_act, 3); CHECK_INT(f->sv.act[2].run, PNE_RUN_OPEN_PHONE); CHECK_STR(f->sv.act_arg[2], "rec:" A1); CHECK_STR(one(f)->foot, "到手机上接着看"); fake_in(f, PN_IN_REC_SEND, 0, 0, A1); CHECK_INT(f->sv.n_act, 4);
    pn_m_rec_t p = local(f, PNE_REC_KIND_CALL, T0 - 200, "王敏", "周五三点"); go(f, PN_PG_RECORD, p.id); CHECK(fake_gesture(f, PN_G_LEFT, 0)); CHECK_INT(f->sv.act[4].run, PNE_RUN_CALLBACK); CHECK_STR(f->sv.act[4].ref, p.id); CHECK_STR(one(f)->foot, "手机正在拨号");
    /* 没连手机：每个都说清楚，什么也没发 */
    f->sv.linked = false; pn_bus(f->c, PN_BUS_SESSION, 0, NULL); fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(one(f)->foot, "没连手机，拨不了"); CHECK_INT(f->sv.last_fx, PN_HAP_EDGE); go(f, PN_PG_RECORD, A1); fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(one(f)->foot, "连上手机再整理"); fake_in(f, PN_IN_SECONDARY, 0, 0, ""); CHECK_STR(one(f)->foot, "没连手机，连上再发"); CHECK_INT(f->sv.n_act, 5);
    /* 排不进去：让用户再按 */
    f->sv.linked = true; f->sv.n_act = 32; fake_gesture(f, PN_G_LEFT, 0); CHECK_STR(one(f)->foot, "没发出去，再按一次"); fake_run(f, 4100); CHECK_STR(one(f)->foot, "");
    /* 是手机上的服务没弄好：再整理也没用，带他去手机上弄；弄好了手机报别的状态，按钮跟着变回去 */
    f->sv.n_act = 5; RPC_OK(f, "rec_state_put", "{\"id\":\"" A1 "\",\"state\":\"failed\",\"err\":\"auth\"}"); CHECK_STR(one(f)->main.label, "去手机上看看"); CHECK(fake_gesture(f, PN_G_LEFT, 0)); CHECK_INT(f->sv.n_act, 6); CHECK_INT(f->sv.act[5].run, PNE_RUN_OPEN_PHONE); CHECK_STR(f->sv.act_arg[5], "setup:"); CHECK_STR(one(f)->foot, "到手机上接着弄");
    RPC_OK(f, "rec_state_put", "{\"id\":\"" A1 "\",\"state\":\"transcribing\"}"); CHECK(!one(f)->main.on); RPC_OK(f, "rec_state_put", "{\"id\":\"" A1 "\",\"state\":\"failed\",\"err\":\"timeout\"}"); CHECK_STR(one(f)->main.label, "重新整理");
    /* 不在这一页时，左键不归这里管 */
    go(f, PN_PG_RECORDS, NULL); CHECK(!fake_gesture(f, PN_G_LEFT, 0)); go(f, PN_PG_RECORD, A1); CHECK(!fake_gesture(f, PN_G_RIGHT, 0));
    fake_free(f);
}

/* ==================== 全文 ==================== */

PN_TEST(text_from_phone)
{
    fake_t *f = boot_meeting(); fake_push_clear(f); go(f, PN_PG_RECORD, A1); fake_gesture(f, PN_G_LEFT, 0);
    const pn_text_vm_t *v = txt(f); CHECK_INT(page(f), PN_PG_TEXT); CHECK_STR(v->kicker, "听记全文 · 30 句"); CHECK_STR(v->title, "产品评审"); CHECK_INT(v->pages, 3); CHECK_INT(v->page, 0); CHECK_INT(v->n, 0); CHECK(v->loading); CHECK_STR(v->note, "正在向手机要…");
    const cJSON *p = fake_push(f, "text_need", 0); REQUIRE(p); CHECK_STR(pn_js(p, "id", ""), A1); CHECK_INT((int)pn_jn(p, "page", -1), 0); CHECK_INT(fake_push_n(f, "text_need"), 1);
    /* 3 秒没来：再要一次，换个说法；之后不再催 */
    fake_run(f, 2900); CHECK_INT(fake_push_n(f, "text_need"), 1); fake_run(f, 200); CHECK_INT(fake_push_n(f, "text_need"), 2); CHECK_STR(txt(f)->note, "手机还没回，打开手机上的 App 试试"); fake_run(f, 30000); CHECK_INT(fake_push_n(f, "text_need"), 2);
    text_put(f, A1, 2, 0, 3, 12, ""); v = txt(f); CHECK_INT(v->n, 12); CHECK(!v->loading); CHECK_STR(v->note, "橙线是会上标记过的句子 · 改字和分享去手机");
    CHECK_STR(v->rows[0].at, "00:00"); CHECK_STR(v->rows[0].who, ""); CHECK_STR(v->rows[0].text, "第 0 句"); CHECK(!v->rows[0].mark);                  /* 说话人 0 = 没分过 */
    CHECK_STR(v->rows[1].at, "01:01"); CHECK_STR(v->rows[1].who, "王敏"); CHECK(v->rows[1].mark); CHECK_STR(v->rows[2].who, "说话人 2"); CHECK_STR(v->rows[3].who, "老陈");
    /* 翻页：滚到底要下一页；点页码也行；越界的不理 */
    fake_in(f, PN_IN_SCROLL_END, PN_PG_TEXT, 0, ""); CHECK_INT(fake_push_n(f, "text_need"), 3); CHECK_INT((int)pn_jn(fake_push(f, "text_need", -1), "page", -1), 1); text_put(f, A1, 2, 1, 3, 12, ""); CHECK_INT(txt(f)->page, 1); CHECK_STR(txt(f)->rows[0].text, "第 12 句"); CHECK_STR(txt(f)->rows[11].at, "23:23");
    fake_in(f, PN_IN_REC_TEXT_PAGE, 2, 0, ""); text_put(f, A1, 2, 2, 3, 6, ""); CHECK_INT(txt(f)->n, 6); CHECK_INT(txt(f)->page, 2); int n = fake_push_n(f, "text_need"); fake_in(f, PN_IN_SCROLL_END, PN_PG_TEXT, 0, ""); fake_in(f, PN_IN_REC_TEXT_PAGE, 3, 0, ""); fake_in(f, PN_IN_REC_TEXT_PAGE, -1, 0, ""); fake_in(f, PN_IN_REC_TEXT_PAGE, 2, 0, ""); CHECK_INT(txt(f)->page, 2); CHECK_INT(fake_push_n(f, "text_need"), n);
    /* 看过的已经存在盘上：再看不用找手机要，没连也能看 */
    f->sv.linked = false; pn_bus(f->c, PN_BUS_SESSION, 0, NULL); fake_in(f, PN_IN_REC_TEXT_PAGE, 0, 0, ""); CHECK_INT(txt(f)->n, 12); CHECK_STR(txt(f)->rows[1].who, "王敏"); CHECK_INT(fake_push_n(f, "text_need"), n);
    fake_free(f);
}

PN_TEST(text_offline_then_back)
{
    fake_t *f = boot_meeting(); fake_push_clear(f); f->sv.linked = false; pn_bus(f->c, PN_BUS_SESSION, 0, NULL); go(f, PN_PG_TEXT, A1);
    CHECK_STR(txt(f)->note, "全文在手机上，连上手机再看"); CHECK(!txt(f)->loading); CHECK_INT(f->sv.n_push, 0); fake_run(f, 10000); CHECK_STR(txt(f)->note, "全文在手机上，连上手机再看");
    f->sv.linked = true; pn_bus(f->c, PN_BUS_SESSION, 1, NULL); CHECK_STR(txt(f)->note, "正在向手机要…"); CHECK_INT(fake_push_n(f, "text_need"), 1);
    /* 要到一半又断了、又连上：重新要 */
    f->sv.linked = false; pn_bus(f->c, PN_BUS_SESSION, 0, NULL); CHECK_STR(txt(f)->note, "全文在手机上，连上手机再看"); fake_run(f, 5000); f->sv.linked = true; pn_bus(f->c, PN_BUS_SESSION, 1, NULL); CHECK_STR(txt(f)->note, "正在向手机要…"); CHECK_INT(fake_push_n(f, "text_need"), 2);
    /* 离开这一页就不再催 */
    go(f, PN_PG_RECORDS, NULL); fake_run(f, 10000); CHECK_INT(fake_push_n(f, "text_need"), 2);
    /* 晚来的一页存下来，下次打开直接有 */
    text_put(f, A1, 2, 0, 3, 12, ""); fake_run(f, 500); go(f, PN_PG_TEXT, A1); CHECK_INT(txt(f)->n, 12); CHECK_INT(fake_push_n(f, "text_need"), 2);
    fake_free(f);
}

PN_TEST(text_new_version_while_open)
{
    fake_t *f = boot_meeting(); go(f, PN_PG_TEXT, A1); text_put(f, A1, 2, 0, 3, 12, "旧"); CHECK_STR(txt(f)->rows[0].text, "旧第 0 句"); fake_push_clear(f);
    /* 正开着，手机重新整理出第 3 版：旧的不再显示，去要新的 */
    RPC_OK(f, "minutes_put", "{\"id\":\"" A1 "\",\"rev\":3,\"title\":\"产品评审\",\"lines\":[\"一\"],\"todos\":[],\"pages\":2,\"n_utt\":20}"); fake_run(f, 500); CHECK_INT(txt(f)->n, 0); CHECK_INT(txt(f)->pages, 2); CHECK_INT(fake_push_n(f, "text_need"), 1);
    text_put(f, A1, 2, 0, 3, 12, "旧"); CHECK_INT(txt(f)->n, 0); CHECK_INT(txt(f)->pages, 2);                               /* 晚到的旧版不收 */
    text_put(f, A1, 3, 0, 2, 12, "新"); CHECK_STR(txt(f)->rows[0].text, "新第 0 句");
    /* 同一版再来一遍不闪 */
    uint32_t rev = txt(f)->rev; RPC_OK(f, "minutes_put", "{\"id\":\"" A1 "\",\"rev\":3,\"title\":\"产品评审\",\"lines\":[\"一\"],\"todos\":[],\"pages\":2,\"n_utt\":20}"); fake_run(f, 500); CHECK_INT(txt(f)->n, 12); CHECK(txt(f)->rev >= rev); CHECK_INT(fake_push_n(f, "text_need"), 1);
    /* 盘上那页坏了：不吓人，向手机再要 */
    go(f, PN_PG_RECORDS, NULL); fake_fs_put(f, PN_VOL_SD, "rec/202611/" A1 "/text_000.json", "xx", 2); go(f, PN_PG_TEXT, A1); CHECK_STR(txt(f)->note, "正在向手机要…"); CHECK_INT(fake_push_n(f, "text_need"), 2); CHECK_INT(pn_fs(f->c)->st, PNE_FS_STATE_OK);
    /* 正开着，手机上把它删了 */
    text_put(f, A1, 3, 0, 2, 12, "新"); RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\"}"); CHECK_STR(txt(f)->title, "这条记录不在了"); CHECK_INT(txt(f)->n, 0); CHECK_STR(txt(f)->id, "");
    fake_free(f);
}

PN_TEST(text_when_there_is_none)
{
    fake_t *f = t_boot(); t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); go(f, PN_PG_TEXT, A1); CHECK_STR(txt(f)->note, "没有文字，能听原声"); CHECK(!txt(f)->loading); CHECK_INT(fake_push_n(f, "text_need"), 0);
    RPC_OK(f, "rec_state_put", "{\"id\":\"" A1 "\",\"state\":\"transcribing\"}"); CHECK_STR(txt(f)->note, "正在转成文字");
    /* 开着等：三句话和全文来了，自己去要 */
    RPC_OK(f, "minutes_put", M2); fake_run(f, 100); CHECK_INT(fake_push_n(f, "text_need"), 1); CHECK_STR(txt(f)->note, "正在向手机要…");
    pn_m_rec_t m = local(f, PNE_REC_KIND_MEMO, T0 - 300, "", "记得带样机"); go(f, PN_PG_TEXT, m.id); CHECK_STR(txt(f)->note, "没有文字"); go(f, PN_PG_TEXT, "r-none"); CHECK_STR(txt(f)->title, "这条记录不在了"); go(f, PN_PG_TEXT, ""); CHECK_STR(txt(f)->title, "这条记录不在了");
    /* 没有录音盘（比如坏了）：直接向手机要 */
    for (int i = 0; i < 6; i++) pn_sd_fault(f->c, PN_E_IO); fake_fs_fail(f, PN_VOL_SD, FK_MOUNT, 0, 99, PN_E_IO, false); fake_run(f, 2000); f->sv.rec_on = false; fake_push_clear(f); go(f, PN_PG_TEXT, A1); CHECK_INT(fake_push_n(f, "text_need"), 1); text_put(f, A1, 2, 0, 3, 3, ""); CHECK_INT(txt(f)->n, 3);
    fake_free(f);
}

/* ==================== 别的情况 ==================== */

PN_TEST(gone_while_open)
{
    fake_t *f = boot_meeting(); go(f, PN_PG_RECORDS, NULL); tap(f, row(recs(f), A1)); RPC_OK(f, "rec_remove", "{\"id\":\"" A1 "\"}");
    const pn_record_vm_t *v = one(f); CHECK_STR(v->title, "这条记录不在了"); CHECK_STR(v->foot, "删掉的 7 天内能在「最近删除」里找回"); CHECK_STR(v->id, ""); CHECK_INT(v->n_lines, 0); CHECK(!v->main.on && !v->alt.on && !v->can_play); CHECK_STR(v->main.label, "");
    CHECK(!fake_gesture(f, PN_G_LEFT, 0)); fake_in(f, PN_IN_SECONDARY, 0, 0, ""); fake_in(f, PN_IN_REC_PLAY, 1, 0, A1); fake_in(f, PN_IN_REC_SEEK, 5000, 0, ""); fake_in(f, PN_IN_REC_TEXT, 0, 0, A1); fake_in(f, PN_IN_REC_DELETE, 0, 0, A1); CHECK_INT(page(f), PN_PG_RECORD); CHECK_INT(f->sv.n_act, 0); CHECK(!f->sv.confirm_on); CHECK(!f->play.on);
    /* 手机又把它还原了：画面自己回来 */
    RPC_OK(f, "fs_restore", "{\"ids\":[\"" A1 "\"]}"); CHECK_STR(one(f)->title, "产品评审"); CHECK_INT(one(f)->n_lines, 3);
    fake_free(f);
}

PN_TEST(words_without_clock)
{
    fake_t *f = fake_new(NULL); f->epoch_ok = false; fake_boot(f, PN_BOOT_POWER_ON); fake_cap(f, PN_CAP_SD, true); fake_run(f, 3000);
    pn_m_rec_t m = local(f, PNE_REC_KIND_MEMO, 0, "", "没对时的时候说的"); CHECK(!strncmp(m.id, "m0-7-", 5)); go(f, PN_PG_RECORDS, NULL); CHECK_STR(recs(f)->rows[0].sub, "闪记 · 没记下时间");
    t_add(f, &(t_rec_t){ .id = A1, .segs = 1 }); CHECK_STR(row(recs(f), A1)->sub, "等手机来取 · 时间还没对上");                     /* 盘上的记录有时间，背夹不知道现在几点：不说「昨天」 */
    go(f, PN_PG_RECORD, A1); CHECK_STR(one(f)->kicker, "纪要 · 时间还没对上 · 6 秒");
    fake_run(f, 60000); fake_time(f, 2026, 11, 26, 14, 5); go(f, PN_PG_RECORDS, NULL); CHECK_STR(row(recs(f), m.id)->sub, "闪记 · 14:03"); CHECK_STR(row(recs(f), A1)->sub, "等手机来取 · 13:05");
    /* 跨天、时间往回跳：「昨天」跟着变 */
    fake_time(f, 2026, 11, 27, 9, 0); CHECK_STR(row(recs(f), A1)->sub, "等手机来取 · 昨天 13:05"); fake_time(f, 2026, 11, 25, 9, 0); CHECK_STR(row(recs(f), A1)->sub, "等手机来取 · 明天 13:05"); fake_time(f, 2026, 12, 20, 9, 0); CHECK_STR(row(recs(f), A1)->sub, "等手机来取 · 11月26日");
    fake_free(f);
}

/* 没绑定、没连手机：看得了、听得了、删得了，要手机办的说清楚 */
PN_TEST(unbound_still_works)
{
    fake_t *f = fake_new(NULL); f->sv.linked = f->sv.bound = false; fake_boot(f, PN_BOOT_POWER_ON); fake_cap(f, PN_CAP_SD, true); fake_run(f, 3000); t_add(f, &(t_rec_t){ .id = A1, .segs = 1, .pk = 200 });
    go(f, PN_PG_RECORDS, NULL); CHECK_STR(recs(f)->rows[0].sub, "连上手机后继续 · 13:05"); tap(f, &recs(f)->rows[0]); CHECK(one(f)->can_play); CHECK_STR(one(f)->alt.label, "发到手机"); fake_in(f, PN_IN_SECONDARY, 0, 0, ""); CHECK_STR(one(f)->foot, "没连手机，连上再发");
    fake_in(f, PN_IN_REC_PLAY, 1, 0, A1); fake_run(f, 1000); CHECK(one(f)->playing); fake_in(f, PN_IN_REC_DELETE, 0, 0, A1); fake_answer(f, true); fake_run(f, 1000); CHECK(!f->play.on); CHECK_INT(page(f), PN_PG_RECORDS); CHECK_INT(recs(f)->total, 0); CHECK_INT(t_fs_n(f, "trash"), 1);
    fake_free(f);
}

static bool in_vm(fake_t *f, const char *s) { const char *m = (const char *)fake_m(f); size_t k = strlen(s); for (size_t i = 0; i + k <= sizeof(pn_model_t); i++) if (!memcmp(m + i, s, k)) return true; return false; }
PN_TEST(wipe_while_open)
{
    fake_t *f = boot_meeting(); go(f, PN_PG_TEXT, A1); text_put(f, A1, 2, 0, 3, 12, "机密"); CHECK_INT(txt(f)->n, 12);
    pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_run(f, 10000); CHECK_STR(txt(f)->title, "这条记录不在了"); CHECK_INT(txt(f)->n, 0);
    go(f, PN_PG_RECORD, A1); CHECK_STR(one(f)->title, "这条记录不在了"); go(f, PN_PG_RECORDS, NULL); CHECK_INT(recs(f)->total, 0);
    /* 整个画面里都没有原来的字 */
    cJSON *d = fake_dump(f); char *s = cJSON_PrintUnformatted(d); CHECK(!strstr(s, "机密")); CHECK(!strstr(s, "产品评审")); CHECK(!strstr(s, "联系打样厂")); cJSON_free(s); cJSON_Delete(d);
    CHECK_INT(f->sv.n_settling, 0);
    fake_free(f);
    /* 页都关着也一样：画面数据留在内存里，不擦就一直在，以后抓现场会带出去 */
    f = boot_meeting(); text_put(f, A1, 2, 0, 3, 12, "机密"); RPC_OK(f, "rec_rename", "{\"id\":\"" A1 "\",\"title\":\"绝密代号\"}"); go(f, PN_PG_RECORDS, NULL); go(f, PN_PG_RECORD, A1); go(f, PN_PG_TEXT, A1); go(f, PN_PG_STORAGE, NULL); fake_in(f, PN_IN_FS_KIND, PNE_FS_KIND_REC, 0, ""); fake_run(f, 100);
    CHECK_HAS(fake_m(f)->list.rows[0].title, "绝密代号"); fake_in(f, PN_IN_HOME, 0, 0, ""); fake_run(f, 100); CHECK(in_vm(f, "绝密代号")); CHECK(in_vm(f, "机密")); CHECK(in_vm(f, "外壳改磨砂")); uint32_t rev = fake_m(f)->record.rev;
    pn_bus(f->c, PN_BUS_WIPE, 0, NULL); fake_run(f, 10000); CHECK(!in_vm(f, "绝密代号")); CHECK(!in_vm(f, "机密")); CHECK(!in_vm(f, "外壳改磨砂")); CHECK(fake_m(f)->record.rev >= rev); go(f, PN_PG_RECORDS, NULL); CHECK_HAS(recs(f)->empty, "还没有记录");
    fake_free(f);
}

PN_TEST(hundred_rounds)
{
    fake_t *f = boot_meeting(); text_put(f, A1, 2, 0, 3, 12, ""); pn_m_rec_t m = local(f, PNE_REC_KIND_MEMO, T0 - 300, "", "记得带样机"); fake_run(f, 20000); int files = f->open_files, nosleep = f->sv.n_no_sleep;
    for (int i = 0; i < 100; i++) {
        go(f, PN_PG_RECORDS, NULL); fake_in(f, PN_IN_REC_FILTER, i % 5 - 1, 0, ""); fake_in(f, PN_IN_REC_OPEN, 0, 0, i & 1 ? A1 : m.id); fake_in(f, PN_IN_REC_TEXT, 0, 0, A1); fake_in(f, PN_IN_REC_TEXT_PAGE, i % 3, 0, ""); if (i % 7 == 0) fake_in(f, PN_IN_REC_PLAY, 1, 0, A1);
        if (i % 3 == 0) { f->sv.linked = !f->sv.linked; pn_bus(f->c, PN_BUS_SESSION, f->sv.linked, NULL); }
        fake_in(f, PN_IN_REC_DELETE, 0, 0, A1); if (f->sv.confirm_on) fake_answer(f, false);
        fake_run(f, 137); fake_in(f, PN_IN_HOME, 0, 0, ""); fake_push_clear(f);
    }
    fake_run(f, 20000); CHECK_INT(f->open_files, files); CHECK_INT(f->sv.n_no_sleep, nosleep); CHECK_INT(f->sv.n_keep_on, 0); CHECK_INT(f->sv.n_fast, 0); CHECK(!f->play.on); reclib_t *l = lib(f->c); CHECK(!l->t_pos.on && !l->tx.tm.on && !l->t_msg.on); CHECK_INT(l->n, 2);
    f->sv.linked = true; go(f, PN_PG_RECORD, A1); CHECK_INT(one(f)->n_lines, 3); CHECK_STR(one(f)->foot, "AI 生成 · 改文字去手机");
    fake_free(f);
}

PN_MAIN()
