/*
 * test_messages.c —— protocol/fixtures/messages.json：每个操作、每种推送的字段，固件解得开、编得出、坏的认得出。
 * 这份样本由 protocol.json 推出来，App 那侧也跑。加了操作没加进下面的名单，测试会报出来。
 */
#include "fx.h"
#include "pn_internal.h"

#define REQS(X) X(hello) X(auth) X(time_set) X(settings_set) X(locate) X(power) X(cal_sync) X(track_put) X(todo_sync) X(todo_pull) \
    X(card_put) X(card_del) X(talk_put) X(act_put) X(ride_put) X(price_put) X(badge_set) X(badge_evt) X(ai_put) X(play_begin) X(play_end) \
    X(rec_ctl) X(rec_list) X(rec_get) X(rec_ack) X(rec_rename) X(rec_remove) X(rec_state_put) X(minutes_put) X(text_put) X(caption_put) \
    X(upload_ticket) X(mark_put) X(rec_watch) X(fs_list) X(fs_remove) X(fs_restore) X(fs_clean) X(fs_check) X(usb_drive) X(file_open) \
    X(xfer_ack) X(xfer_abort) X(call_put) X(call_line) X(call_options) X(call_alert) X(call_summary) X(call_cmd_done) X(wifi_set) X(wifi_del) \
    X(lan_open) X(ota_begin) X(ota_end) X(diag_start) X(diag_human) X(diag_last) X(evt_pull) X(fac_write) X(fac_key) X(fac_tap)
#define RSPS(X) X(hello) X(auth) X(settings_get) X(settings_set) X(cal_sync) X(todo_sync) X(todo_pull) X(card_list) X(rec_ctl) X(rec_list) X(rec_get) \
    X(rec_ack) X(fs_stat) X(fs_list) X(fs_remove) X(fs_restore) X(fs_clean) X(fs_check) X(fs_format) X(usb_drive) X(file_open) X(wifi_scan) X(wifi_list) \
    X(lan_open) X(ota_begin) X(ota_end) X(diag_start) X(diag_last) X(evt_pull) X(crash_get) X(fac_info) X(fac_write) X(fac_shot)
#define PUSHES(X) X(state, STATE) X(settings_chg, SETTINGS_CHG) X(time_req, TIME_REQ) X(poke, POKE) X(op_done, OP_DONE) X(reject_evt, REJECT_EVT) \
    X(reset_notify, RESET_NOTIFY) X(todo_op, TODO_OP) X(card_ack, CARD_ACK) X(act_do, ACT_DO) X(badge_show, BADGE_SHOW) X(ai_begin, AI_BEGIN) X(ai_end, AI_END) \
    X(ai_undo, AI_UNDO) X(play_evt, PLAY_EVT) X(rec_evt, REC_EVT) X(rec_seg, REC_SEG) X(rec_mark, REC_MARK) X(rec_level, REC_LEVEL) X(text_need, TEXT_NEED) \
    X(mtodo_add, MTODO_ADD) X(upload_done, UPLOAD_DONE) X(fs_evt, FS_EVT) X(xfer_ack, XFER_ACK) X(xfer_end, XFER_END) X(call_evt, CALL_EVT) X(call_cmd, CALL_CMD) \
    X(wifi_evt, WIFI_EVT) X(ota_evt, OTA_EVT) X(diag_item, DIAG_ITEM) X(diag_done, DIAG_DONE) X(evt_batch, EVT_BATCH)

#define X(n) static const char *q_##n(const cJSON *j, void *o) { return pn_q_##n##_dec(j, o); }
REQS(X)
#undef X
#define X(n) static cJSON *r_##n(const void *i) { return pn_r_##n##_enc(i); }
RSPS(X)
#undef X
#define X(n, N) static cJSON *p_##n(const void *i) { return pn_p_##n##_enc(i); }
PUSHES(X)
#undef X

#define X(n) { #n, sizeof(pn_q_##n##_t), q_##n },
static const struct { const char *name; size_t size; const char *(*dec)(const cJSON *, void *); } Q[] = { REQS(X) };
#undef X
#define X(n) { #n, sizeof(pn_r_##n##_t), r_##n, 0 },
#define Y(n, N) { #n, sizeof(pn_p_##n##_t), p_##n, PN_P_##N##_FLAGS },
typedef struct { const char *name; size_t size; cJSON *(*enc)(const void *); int flags; } enc_t;
static const enc_t R[] = { RSPS(X) }, P[] = { PUSHES(Y) };

static const char *decode(const char *op, const cJSON *req, void **out)
{
    for (size_t i = 0; i < PN_ARRAY_LEN(Q); i++) if (!strcmp(Q[i].name, op)) { void *o = malloc(Q[i].size); const char *e = Q[i].dec(req, o); if (out) *out = o; else free(o); return e; }
    if (out) *out = NULL;
    if (cJSON_GetArraySize(req) > 1) PN_FAIL_("%s 有参数，名单里却没有它的解码", op);
    return NULL;
}

PN_TEST(every_request_decodes)
{
    cJSON *j = fx_load("messages"); const cJSON *c; REQUIRE(j); int n = 0;
    cJSON_ArrayForEach(c, fx_arr(j, "ops")) {
        const char *op = pn_js(c, "op", ""), *e; int k = pn_op_from(op);
        if (k < 0) { PN_FAIL_("不认识 %s", op); continue; }
        static const char *const STAGE[] = { "session", "open", "bound_or_usb", "usb" };
        CHECK_STR(pn_js(c, "stage", ""), STAGE[PN_OPS[k].stage]);
        if ((e = decode(op, cJSON_GetObjectItemCaseSensitive(c, "req_min"), NULL))) PN_FAIL_("%s 只带必填的解不开：%s", op, e);
        if ((e = decode(op, cJSON_GetObjectItemCaseSensitive(c, "req_full"), NULL))) PN_FAIL_("%s 全带满的解不开：%s", op, e);
        n++;
    }
    CHECK_INT(n, PN_OP__N);
    cJSON_Delete(j);
}

PN_TEST(bad_fields_are_named)
{
    cJSON *j = fx_load("messages"); const cJSON *c; REQUIRE(j); int n = 0;
    cJSON_ArrayForEach(c, fx_arr(j, "bad")) {
        if (pn_jb(c, "lazy", false)) continue;                      /* 大数组由各模块逐个解，见样本的说明 */
        const char *op = pn_js(c, "op", ""), *want = pn_js(c, "field", ""), *e = decode(op, cJSON_GetObjectItemCaseSensitive(c, "req"), NULL);
        if (!e || strcmp(e, want)) PN_FAIL_("%s（%s）回的是 %s，应为 %s", op, pn_js(c, "why", ""), e ? e : "没问题", want);
        pn_checks++; n++;
    }
    CHECK(n > 150);
    cJSON_Delete(j);
}

PN_TEST(lenient_ones_are_taken)
{
    cJSON *j = fx_load("messages"); const cJSON *c; REQUIRE(j);
    cJSON_ArrayForEach(c, fx_arr(j, "lenient")) {
        const cJSON *q = cJSON_GetObjectItemCaseSensitive(c, "req"), *b = cJSON_GetObjectItemCaseSensitive(c, "becomes"), *i; const char *op = pn_js(q, "op", ""); void *o = NULL;
        const char *e = decode(op, q, &o);
        if (e) PN_FAIL_("%s（%s）该收下，却回 %s", op, pn_js(c, "why", ""), e);
        if (!strcmp(op, "rec_list")) CHECK_STR(pn_enum_str(PN_EN_REC_KIND, ((pn_q_rec_list_t *)o)->kind), pn_js(b, "kind", ""));
        if (!strcmp(op, "rec_rename")) CHECK_STR(((pn_q_rec_rename_t *)o)->title, pn_js(b, "title", ""));
        if (!strcmp(op, "fs_restore")) {
            pn_q_fs_restore_t *r = o; int k = 0;
            CHECK_INT(r->n_ids, cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(b, "ids")));
            cJSON_ArrayForEach(i, cJSON_GetObjectItemCaseSensitive(b, "ids")) { CHECK_STR(r->ids[k], i->valuestring); k++; }
        }
        free(o);
    }
    cJSON_Delete(j);
}

/* 空结构体编出来：可选的都关着 = 样本的 min，都开着 = 样本的 full。两边的字段名要一个不多、一个不少 */
static void same_keys(const char *what, const char *name, const cJSON *got, const cJSON *want, const cJSON *more)
{
    const cJSON *i;
    cJSON_ArrayForEach(i, want) if (!cJSON_GetObjectItemCaseSensitive(got, i->string)) PN_FAIL_("%s %s 少编了 %s", what, name, i->string);
    cJSON_ArrayForEach(i, got) if (!cJSON_GetObjectItemCaseSensitive(more ? more : want, i->string)) PN_FAIL_("%s %s 多编了 %s", what, name, i->string);
    pn_checks += 2;
}

static void encode(const char *what, const enc_t *t, const cJSON *min, const cJSON *full)
{
    void *o = calloc(1, t->size); cJSON *a = t->enc(o);
    same_keys(what, t->name, a, min, NULL); cJSON_Delete(a);
    /* 第一个成员是 has 的才有可选字段。没有的话 min 和 full 是一样的，不用再试 */
    if (cJSON_GetArraySize(min) != cJSON_GetArraySize(full)) { memset(o, 0xFF, sizeof(uint64_t)); a = t->enc(o); same_keys(what, t->name, a, full, NULL); cJSON_Delete(a); }
    free(o);
}

PN_TEST(responses_have_the_same_fields)
{
    cJSON *j = fx_load("messages"); const cJSON *c; REQUIRE(j); int n = 0;
    cJSON_ArrayForEach(c, fx_arr(j, "ops")) {
        const char *op = pn_js(c, "op", ""); const cJSON *a = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(c, "rsp_min"), "data"), *b = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(c, "rsp_full"), "data");
        const enc_t *t = NULL;
        for (size_t i = 0; i < PN_ARRAY_LEN(R); i++) if (!strcmp(R[i].name, op)) t = &R[i];
        if (!strcmp(op, "state_get")) {                             /* 它返回的就是 state 推送，只是没有 type */
            const cJSON *p = fx_arr(j, "pushes")->child;
            CHECK_STR(pn_js(p, "type", ""), "state"); CHECK_INT(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(p, "full")), cJSON_GetArraySize(b) + 1);
            continue;
        }
        if (!t) { if (b) PN_FAIL_("%s 有返回字段，名单里却没有它的编码", op); continue; }
        if (!b) { PN_FAIL_("%s 的样本没有返回字段", op); continue; }
        encode("应答", t, a, b); n++;
    }
    CHECK_INT(n, PN_ARRAY_LEN(R));
    cJSON_Delete(j);
}

PN_TEST(pushes_have_the_same_fields_and_flags)
{
    cJSON *j = fx_load("messages"); const cJSON *c; REQUIRE(j); int n = 0;
    cJSON_ArrayForEach(c, fx_arr(j, "pushes")) {
        const char *type = pn_js(c, "type", ""); const enc_t *t = NULL;
        for (size_t i = 0; i < PN_ARRAY_LEN(P); i++) if (!strcmp(P[i].name, type)) t = &P[i];
        if (!t) { PN_FAIL_("名单里没有推送 %s", type); continue; }
        if (t->flags != (pn_jb(c, "need_ack", false) ? PN_PUSH_ACK : 0) + (pn_jb(c, "keep", false) ? PN_PUSH_KEEP : 0)) PN_FAIL_("%s 的标志不对：%d", type, t->flags);
        encode("推送", t, cJSON_GetObjectItemCaseSensitive(c, "min"), cJSON_GetObjectItemCaseSensitive(c, "full")); n++;
    }
    CHECK_INT(n, PN_ARRAY_LEN(P));
    cJSON_Delete(j);
}

PN_MAIN()
