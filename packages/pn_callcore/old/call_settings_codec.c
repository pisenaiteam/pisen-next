/*
 * 电话助手设置的默认值与 JSON 编解码（纯逻辑，宿主可测），见 call_companion.h。
 */
#include <stdio.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "call_companion.h"
#include "call_store.h"

void call_settings_defaults(call_settings_t *s)
{
    memset(s, 0, sizeof(*s));
    snprintf(s->sales_mode, sizeof(s->sales_mode), "probe");
    s->sales_max_turns = 6;
    s->typed_wait_s = 15;
    s->learn_my_calls = true;
    snprintf(s->mode, sizeof(s->mode), "auto");
}

cJSON *call_settings_to_json(const call_settings_t *s)
{
    cJSON *o = cJSON_CreateObject();
    if (!o || !s) {
        return o;
    }
    cJSON_AddStringToObject(o, "sales_mode", s->sales_mode);
    cJSON_AddNumberToObject(o, "sales_max_turns", s->sales_max_turns);
    cJSON_AddNumberToObject(o, "typed_wait_s", s->typed_wait_s);
    cJSON_AddBoolToObject(o, "learn_my_calls", s->learn_my_calls);
    cJSON_AddStringToObject(o, "mode", s->mode);
    cJSON_AddStringToObject(o, "interests", s->interests);
    cJSON_AddStringToObject(o, "voice", s->voice);
    return o;
}

static bool int_in(const cJSON *v, int lo, int hi)
{
    return cJSON_IsNumber(v) && v->valuedouble == (double)(int)v->valuedouble && v->valueint >= lo &&
           v->valueint <= hi;
}

esp_err_t call_settings_apply_json(const cJSON *patch, call_settings_t *inout, const char **err)
{
    call_settings_t s = *inout;
    const cJSON *v;
    *err = NULL;
    if (!cJSON_IsObject(patch)) {
        *err = "bad_field:settings";
        return ESP_ERR_INVALID_ARG;
    }
    if ((v = cJSON_GetObjectItemCaseSensitive(patch, "sales_mode"))) {
        if (!cJSON_IsString(v) || (strcmp(v->valuestring, "probe") && strcmp(v->valuestring, "block"))) {
            *err = "bad_field:sales_mode";
            return ESP_ERR_INVALID_ARG;
        }
        snprintf(s.sales_mode, sizeof(s.sales_mode), "%s", v->valuestring);
    }
    if ((v = cJSON_GetObjectItemCaseSensitive(patch, "sales_max_turns"))) {
        if (!int_in(v, 1, 12)) {
            *err = "bad_field:sales_max_turns";
            return ESP_ERR_INVALID_ARG;
        }
        s.sales_max_turns = (uint8_t)v->valueint;
    }
    if ((v = cJSON_GetObjectItemCaseSensitive(patch, "typed_wait_s"))) {
        if (!int_in(v, 5, 60)) {
            *err = "bad_field:typed_wait_s";
            return ESP_ERR_INVALID_ARG;
        }
        s.typed_wait_s = (uint8_t)v->valueint;
    }
    if ((v = cJSON_GetObjectItemCaseSensitive(patch, "learn_my_calls"))) {
        if (!cJSON_IsBool(v)) {
            *err = "bad_field:learn_my_calls";
            return ESP_ERR_INVALID_ARG;
        }
        s.learn_my_calls = cJSON_IsTrue(v);
    }
    if ((v = cJSON_GetObjectItemCaseSensitive(patch, "mode"))) {
        if (!cJSON_IsString(v) ||
            (strcmp(v->valuestring, "auto") && strcmp(v->valuestring, "typed") && strcmp(v->valuestring, "listen"))) {
            *err = "bad_field:mode";
            return ESP_ERR_INVALID_ARG;
        }
        snprintf(s.mode, sizeof(s.mode), "%s", v->valuestring);
    }
    if ((v = cJSON_GetObjectItemCaseSensitive(patch, "interests"))) {
        if (!cJSON_IsString(v)) {
            *err = "bad_field:interests";
            return ESP_ERR_INVALID_ARG;
        }
        if (call_store_utf8_len(v->valuestring) > CALL_SETTINGS_INTERESTS_CHARS) {
            *err = "too_long:interests";
            return ESP_ERR_INVALID_ARG;
        }
        call_store_utf8_copy(s.interests, sizeof(s.interests), v->valuestring, CALL_SETTINGS_INTERESTS_CHARS);
    }
    if ((v = cJSON_GetObjectItemCaseSensitive(patch, "voice"))) {
        if (!cJSON_IsString(v) || (v->valuestring[0] && !call_store_id_ok(v->valuestring, sizeof(s.voice)))) {
            *err = "bad_field:voice";
            return ESP_ERR_INVALID_ARG;
        }
        snprintf(s.voice, sizeof(s.voice), "%s", v->valuestring);
    }
    *inout = s;
    return ESP_OK;
}

cJSON *call_lan_hello_json(const char *ops_frag, const char *release, const char *mode, const char *device_name,
                           int protocol)
{
    const char *frag = ops_frag ? ops_frag : "";
    size_t n = strlen(frag) + 16;
    char *ops = malloc(n);
    cJSON *o = cJSON_CreateObject();
    if (!ops || !o) {
        free(ops);
        cJSON_Delete(o);
        return NULL;
    }
    snprintf(ops, n, frag[0] ? "[%s,\"hello\"]" : "[%s\"hello\"]", frag);
    cJSON_AddNumberToObject(o, "protocol", protocol);
    cJSON_AddStringToObject(o, "release", release ? release : "");
    cJSON_AddStringToObject(o, "mode", mode ? mode : "");
    cJSON_AddStringToObject(o, "device_name", device_name ? device_name : "");
    cJSON_AddStringToObject(o, "link", "lan");
    cJSON *arr = cJSON_Parse(ops);
    free(ops);
    cJSON_AddItemToObject(o, "ops", arr ? arr : cJSON_CreateArray());
    static const char *const k_pushes[] = {"call_event",   "call_text",       "call_suggest", "call_wait",
                                           "scene_draft",  "report_ready",    "persona_learned", "op_done",
                                           "edit_event",   "card_event",      "journal_event"};
    cJSON_AddItemToObject(o, "pushes", cJSON_CreateStringArray(k_pushes, sizeof(k_pushes) / sizeof(k_pushes[0])));
    return o;
}

cJSON *call_lan_op_done_json(uint32_t op_id, const char *request_op, bool success, const char *error)
{
    cJSON *o = cJSON_CreateObject();
    if (o) {
        cJSON_AddNumberToObject(o, "op_id", op_id);
        cJSON_AddStringToObject(o, "request_op", request_op ? request_op : "");
        cJSON_AddBoolToObject(o, "success", success);
        if (!success) {
            cJSON_AddStringToObject(o, "error", error && error[0] ? error : "error");
        }
    }
    return o;
}

cJSON *call_lan_busy_pending_json(uint32_t op_id)
{
    cJSON *o = cJSON_CreateObject();
    if (o) {
        cJSON_AddBoolToObject(o, "ok", false);
        cJSON_AddStringToObject(o, "error", "busy");
        cJSON_AddBoolToObject(o, "op_pending", true);
        cJSON_AddNumberToObject(o, "op_id", op_id);
    }
    return o;
}

/* 慢操作所有权交接（第 3 轮 N9）：handler 与工作任务各自 CAS 一次，赢的一方拥有该单（负责回包 / 释放） */
bool call_lan_handoff_abandon(atomic_int *state)
{
    int expect = CALL_LAN_OP_WAITING;
    return atomic_compare_exchange_strong(state, &expect, CALL_LAN_OP_ABANDONED);
}

bool call_lan_handoff_complete(atomic_int *state)
{
    int expect = CALL_LAN_OP_WAITING;
    return atomic_compare_exchange_strong(state, &expect, CALL_LAN_OP_DONE);
}
